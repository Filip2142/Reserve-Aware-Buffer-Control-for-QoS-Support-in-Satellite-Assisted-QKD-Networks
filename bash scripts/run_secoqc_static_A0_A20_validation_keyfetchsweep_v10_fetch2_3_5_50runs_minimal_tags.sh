#!/usr/bin/env bash
set -euo pipefail

# Static SECOQC-based A0 vs A20 validation batch.
# Minimal-storage version for the 50-run key-fetch sweep with compact A20 tag traces.
#
# Default matrix:
#   5 static SECOQC cases
#   x 3 key-fetch values: 2 3 5
#   x 2 scenarios: A0 A20
#   x 50 seed/rngRun repetitions
#   = 1500 simulation runs
#
# Main goal:
#   keep only files needed by the summary scripts and safety checks.
#   do NOT store huge full ns-3 logs by default.
#
# Typical use:
#   N_RUNS=50 KEY_FETCH_VALUES="2 3 5" \
#   ./run_secoqc_static_A0_A20_validation_keyfetchsweep_v9_fetch2_3_5_50runs_minimal.sh
#
# Dry-run plan only:
#   DRY_RUN=1 N_RUNS=50 ./run_secoqc_static_A0_A20_validation_keyfetchsweep_v9_fetch2_3_5_50runs_minimal.sh
#
# Resume after crash:
#   OUT_ROOT="batch_secoqc_static_keyfetchsweep_50run_fetch2_3_5_YYYYmmdd_HHMMSS" \
#   RESUME_SKIP_DONE=1 N_RUNS=50 ./run_secoqc_static_A0_A20_validation_keyfetchsweep_v9_fetch2_3_5_50runs_minimal.sh
#
# Debug mode with full logs:
#   SAVE_FULL_LOG=1 N_RUNS=1 KEY_FETCH_VALUES="2" ./run_....sh

# -----------------------------------------------------------------------------
# User-overridable parameters
# -----------------------------------------------------------------------------
RUN_LABEL=${RUN_LABEL:-50run_fetch2_3_5_minimal}
OUT_ROOT=${OUT_ROOT:-"batch_secoqc_static_keyfetchsweep_${RUN_LABEL}_$(date +%Y%m%d_%H%M%S)"}
mkdir -p "${OUT_ROOT}"

KEY_FETCH_VALUES_STR=${KEY_FETCH_VALUES:-"2 3 5"}
read -r -a KEY_FETCH_VALUES <<< "${KEY_FETCH_VALUES_STR}"

CAP_BITS=${CAP_BITS:-10240}
TRIGGER_BAND_BITS=${TRIGGER_BAND_BITS:-30720}
ENCRYPTION_TYPE=${ENCRYPTION_TYPE:-1}
N_RUNS=${N_RUNS:-50}
BASE_SEED=${BASE_SEED:-101}
RNG_RUN_START=${RNG_RUN_START:-1}

# Output/control behavior
RESUME_SKIP_DONE=${RESUME_SKIP_DONE:-1}
DRY_RUN=${DRY_RUN:-0}
STOP_ON_FAIL=${STOP_ON_FAIL:-0}

# Minimal-storage controls
SAVE_FULL_LOG=${SAVE_FULL_LOG:-0}          # 0 = do not keep huge full logs; 1 = keep full ns-3 log
KEEP_FILTERED_LOG=${KEEP_FILTERED_LOG:-0}  # 0 = delete filtered A20/debug log after quick check; 1 = keep it
KEEP_TAG_LOGS=${KEEP_TAG_LOGS:-1}            # 1 = keep small per-tag A20 logs needed for begin/done/final counters
KEEP_TAIL_LOG=${KEEP_TAIL_LOG:-0}          # 0 = delete short tail log for OK runs; 1 = keep it
TAIL_LINES=${TAIL_LINES:-120}              # small run tail saved temporarily or on failure
COLLECT_GRAPHS=${COLLECT_GRAPHS:-0}        # 1 = copy QKD_*.png and *.plt into case dirs; default 0

SCENARIOS=(A0 A20)
CASE_COUNT=5
TOTAL_RUNS=$((CASE_COUNT * ${#KEY_FETCH_VALUES[@]} * ${#SCENARIOS[@]} * N_RUNS))
CURRENT_RUN=0
OK_COUNT=0
FAIL_COUNT=0
SKIP_COUNT=0
DRY_COUNT=0

EXPECTED_CSV="${OUT_ROOT}/expected_runs.csv"
STATUS_CSV="${OUT_ROOT}/run_status.csv"

# Tags kept from ns-3 output when SAVE_FULL_LOG=0.
KEEP_REGEX="\[A20-|\[A18-|\[A17-|\[A16-|\[A13-|\[A11-|\[SRC-WINNER-|\[SBUF-DIAG|\[LEO-FLOW|\[SECOQC-LEO-CMD|NS_FATAL|assert|Assert|ERROR|Error|error|Traceback|terminate|Segmentation|exception|Exception"

# -----------------------------------------------------------------------------
# Helpers
# -----------------------------------------------------------------------------
init_csv_files() {
  if [[ ! -f "${EXPECTED_CSV}" ]]; then
    echo "index;case_group;scenario;key_fetch;qThr;appRateNear;appRateMid;appRateFar;seed;rngRun;test_name;case_dir" > "${EXPECTED_CSV}"
  fi
  if [[ ! -f "${STATUS_CSV}" ]]; then
    echo "timestamp;index;status;exit_code;case_group;scenario;key_fetch;seed;rngRun;test_name;case_dir" > "${STATUS_CSV}"
  fi
}

progress_bar() {
  local current=$1 total=$2 label=${3:-""} width=44
  local filled=$(( current * width / total ))
  local empty=$(( width - filled ))
  local pct=0
  if (( total > 0 )); then pct=$(( current * 100 / total )); fi

  printf "\r["
  if (( filled > 0 )); then printf "%0.s#" $(seq 1 "$filled"); fi
  if (( empty > 0 )); then printf "%0.s-" $(seq 1 "$empty"); fi
  printf "] %3d%% | done=%d/%d | OK=%d FAIL=%d SKIP=%d" \
    "$pct" "$current" "$total" "$OK_COUNT" "$FAIL_COUNT" "$SKIP_COUNT"
  if [[ -n "${label}" ]]; then printf " | %s" "${label:0:90}"; fi
}

copy_if_exists() {
  local pattern="$1" dst_dir="$2"
  if compgen -G "$pattern" > /dev/null; then
    cp $pattern "$dst_dir"/ || true
  fi
}

has_glob() {
  local pattern="$1"
  compgen -G "$pattern" > /dev/null
}

is_done() {
  local case_dir="$1" scenario="$2"
  [[ -s "${case_dir}/run_info.txt" ]] || return 1
  has_glob "${case_dir}/run_summary_sc-${scenario}_*.csv" || return 1
  has_glob "${case_dir}/per_app_summary_sc-${scenario}_*.csv" || return 1
  has_glob "${case_dir}/buffers_aggregate_summary_sc-${scenario}_*.csv" || return 1
  if [[ "${scenario}" == "A20" ]]; then
    [[ -s "${case_dir}/a20_quick_check.txt" ]] || return 1
  fi
  return 0
}

append_expected() {
  local idx="$1" case_group="$2" scenario="$3" key_fetch="$4" qthr="$5" near="$6" mid="$7" far="$8" seed="$9" rng_run="${10}" test_name="${11}" case_dir="${12}"
  echo "${idx};${case_group};${scenario};${key_fetch};${qthr};${near};${mid};${far};${seed};${rng_run};${test_name};${case_dir}" >> "${EXPECTED_CSV}"
}

append_status() {
  local idx="$1" status="$2" exit_code="$3" case_group="$4" scenario="$5" key_fetch="$6" seed="$7" rng_run="$8" test_name="$9" case_dir="${10}"
  echo "$(date '+%Y-%m-%d %H:%M:%S');${idx};${status};${exit_code};${case_group};${scenario};${key_fetch};${seed};${rng_run};${test_name};${case_dir}" >> "${STATUS_CSV}"
}

count_lines_matching() {
  local pattern="$1" file="$2"
  if [[ -f "$file" ]]; then
    grep -c "$pattern" "$file" || true
  else
    echo 0
  fi
}

count_cap_violations_from_file() {
  local cap_bits="$1" file="$2"
  python3 - "$cap_bits" "$file" <<'PY'
import re
import sys
from pathlib import Path
cap = int(sys.argv[1])
path = Path(sys.argv[2])
rx = re.compile(r"committedBits=([0-9]+)")
count = 0
if path.exists():
    with path.open("r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            for m in rx.finditer(line):
                if int(m.group(1)) > cap:
                    count += 1
print(count)
PY
}

extract_a20_checks_minimal() {
  local filtered_log="$1" case_dir="$2" cap_bits="$3" key_fetch="$4"

  # Keep small per-tag logs. They are tiny compared with full ns-3 logs and
  # preserve the transaction-stage counters needed by the summary scripts.
  grep "A20-PATH-TXN-SOURCE-BEGIN" "${filtered_log}" > "${case_dir}/a20_begin.log" || true
  grep "A20-PATH-BORROW-DONE-SOURCE" "${filtered_log}" > "${case_dir}/a20_done.log" || true
  grep "A20-PATH-TXN-FINAL" "${filtered_log}" > "${case_dir}/a20_final.log" || true
  grep "A20-PATH-BORROW-REQ-FAIL" "${filtered_log}" > "${case_dir}/a20_req_fail.log" || true
  grep "A20-PATH-BORROW-STALE-STAGE-DROP" "${filtered_log}" > "${case_dir}/a20_stale_drop.log" || true
  grep "A20-STALE-STAGE-SIDEEFFECT-SKIP" "${filtered_log}" > "${case_dir}/a20_stale_sideeffect_skip.log" || true
  grep "A20-RELAY-ASSIST-SEND-BLOCK" "${filtered_log}" > "${case_dir}/a20_assist_send_block.log" || true
  grep "A20-RELAY-ASSIST-SERVE-BLOCK" "${filtered_log}" > "${case_dir}/a20_assist_serve_block.log" || true
  grep "A20-COMMIT-CAP" "${filtered_log}" > "${case_dir}/a20_commit_cap.log" || true
  grep "A11-OWNER-ASSIST-REQ" "${filtered_log}" > "${case_dir}/a20_owner_assist_req.log" || true
  grep "A11-OWNER-ASSIST-COMMIT" "${filtered_log}" > "${case_dir}/a20_owner_assist_commit.log" || true
  grep "A20-FLOOR-BREACH" "${filtered_log}" > "${case_dir}/a20_floor_breach.log" || true
  grep "A20-HARD-FLOOR" "${filtered_log}" > "${case_dir}/a20_hard_floor_guard.log" || true
  grep "A20-QBUF-SERVE-BLOCK" "${filtered_log}" > "${case_dir}/a20_qbuf_serve_block.log" || true
  grep "propagatedRemainingBits=0" "${filtered_log}" > "${case_dir}/a20_zero_prop.log" || true

  local begin_count done_count final_count req_fail_count stale_drop_count stale_skip_count
  local send_block_count serve_block_count commit_cap_count owner_req_count owner_commit_count
  local floor_breach_count hard_floor_guard_count qbuf_serve_block_count cap_violation_count zero_prop_count

  begin_count=$(wc -l < "${case_dir}/a20_begin.log")
  done_count=$(wc -l < "${case_dir}/a20_done.log")
  final_count=$(wc -l < "${case_dir}/a20_final.log")
  req_fail_count=$(wc -l < "${case_dir}/a20_req_fail.log")
  stale_drop_count=$(wc -l < "${case_dir}/a20_stale_drop.log")
  stale_skip_count=$(wc -l < "${case_dir}/a20_stale_sideeffect_skip.log")
  send_block_count=$(wc -l < "${case_dir}/a20_assist_send_block.log")
  serve_block_count=$(wc -l < "${case_dir}/a20_assist_serve_block.log")
  commit_cap_count=$(wc -l < "${case_dir}/a20_commit_cap.log")
  owner_req_count=$(wc -l < "${case_dir}/a20_owner_assist_req.log")
  owner_commit_count=$(wc -l < "${case_dir}/a20_owner_assist_commit.log")
  floor_breach_count=$(wc -l < "${case_dir}/a20_floor_breach.log")
  hard_floor_guard_count=$(wc -l < "${case_dir}/a20_hard_floor_guard.log")
  qbuf_serve_block_count=$(wc -l < "${case_dir}/a20_qbuf_serve_block.log")
  zero_prop_count=$(wc -l < "${case_dir}/a20_zero_prop.log")

  # Match the old full-log method: cap violations are checked mainly in FINAL
  # and OWNER_ASSIST_COMMIT lines that contain committedBits=...
  cap_violation_count=$(count_cap_violations_from_file "${cap_bits}" "${case_dir}/a20_final.log")
  local cap_violation_owner
  cap_violation_owner=$(count_cap_violations_from_file "${cap_bits}" "${case_dir}/a20_owner_assist_commit.log")
  cap_violation_count=$((cap_violation_count + cap_violation_owner))

  {
    echo "A20 quick check"
    echo "relayBorrowBatchCapBits=${cap_bits}"
    echo "NumberOfKeyToFetchFromKMS=${key_fetch}"
    echo

    echo "Per-tag line counts:"
    wc -l \
      "${case_dir}/a20_begin.log" \
      "${case_dir}/a20_done.log" \
      "${case_dir}/a20_final.log" \
      "${case_dir}/a20_req_fail.log" \
      "${case_dir}/a20_stale_drop.log" \
      "${case_dir}/a20_stale_sideeffect_skip.log" \
      "${case_dir}/a20_assist_send_block.log" \
      "${case_dir}/a20_assist_serve_block.log" \
      "${case_dir}/a20_commit_cap.log" \
      "${case_dir}/a20_owner_assist_req.log" \
      "${case_dir}/a20_owner_assist_commit.log" \
      "${case_dir}/a20_floor_breach.log" \
      "${case_dir}/a20_hard_floor_guard.log" \
      "${case_dir}/a20_qbuf_serve_block.log" \
      "${case_dir}/a20_zero_prop.log"

    echo
    echo "Counters:"
    echo "a20_begin_count=${begin_count}"
    echo "a20_done_count=${done_count}"
    echo "a20_final_count=${final_count}"
    echo "a20_req_fail_count=${req_fail_count}"
    echo "a20_stale_drop_count=${stale_drop_count}"
    echo "a20_stale_sideeffect_skip_count=${stale_skip_count}"
    echo "a20_assist_send_block_count=${send_block_count}"
    echo "a20_assist_serve_block_count=${serve_block_count}"
    echo "a20_commit_cap_count=${commit_cap_count}"
    echo "a20_owner_assist_req_count=${owner_req_count}"
    echo "a20_owner_assist_commit_count=${owner_commit_count}"
    echo "a20_floor_breach_count=${floor_breach_count}"
    echo "a20_hard_floor_guard_count=${hard_floor_guard_count}"
    echo "a20_qbuf_serve_block_count=${qbuf_serve_block_count}"
    echo "cap_violation_count=${cap_violation_count}"
    echo "propagated_zero_count=${zero_prop_count}"
    echo
    echo "Expected safe values:"
    echo "cap_violation_count=0"
    echo "propagated_zero_count=0"
    echo "a20_floor_breach_count=0"
  } > "${case_dir}/a20_quick_check.txt"

  # Keep only counts by default if requested. For maximum compatibility with the
  # existing summary scripts, KEEP_TAG_LOGS defaults to 1.
  if [[ "${KEEP_TAG_LOGS}" != "1" ]]; then
    rm -f \
      "${case_dir}/a20_begin.log" \
      "${case_dir}/a20_done.log" \
      "${case_dir}/a20_final.log" \
      "${case_dir}/a20_req_fail.log" \
      "${case_dir}/a20_stale_drop.log" \
      "${case_dir}/a20_stale_sideeffect_skip.log" \
      "${case_dir}/a20_assist_send_block.log" \
      "${case_dir}/a20_assist_serve_block.log" \
      "${case_dir}/a20_commit_cap.log" \
      "${case_dir}/a20_owner_assist_req.log" \
      "${case_dir}/a20_owner_assist_commit.log" \
      "${case_dir}/a20_floor_breach.log" \
      "${case_dir}/a20_hard_floor_guard.log" \
      "${case_dir}/a20_qbuf_serve_block.log" \
      "${case_dir}/a20_zero_prop.log" || true
  fi

  if [[ "${KEEP_FILTERED_LOG}" == "1" ]]; then
    cp "${filtered_log}" "${case_dir}/a20_filtered_only.log" || true
  fi
}

run_ns3_case_minimal() {
  local scenario="$1" qthr="$2" rate_near="$3" rate_mid="$4" rate_far="$5" seed="$6" rng_run="$7" key_fetch="$8" filtered_log="$9" tail_log="${10}" full_log="${11}"

  local ns3_cmd="examples_secoqc_leo_qos_multiapp \
--scenario=${scenario} \
--trafficMode=multi \
--enableGsLeoSkr=0 \
--relayBorrowBatchCapBits=${CAP_BITS} \
--relayBorrowTriggerBandBits=${TRIGGER_BAND_BITS} \
--NumberOfKeyToFetchFromKMS=${key_fetch} \
--simTime=900 \
--qkdStopTime=900 \
--appStartTime=80 \
--appStopTime=880 \
--encryptionType=${ENCRYPTION_TYPE} \
--qThr=${qthr} \
--appRateNear=${rate_near} \
--appRateMid=${rate_mid} \
--appRateFar=${rate_far} \
--seed=${seed} \
--rngRun=${rng_run}"

  set +e
  if [[ "${SAVE_FULL_LOG}" == "1" ]]; then
    stdbuf -oL -eL ./ns3 run "${ns3_cmd}" > "${full_log}" 2>&1
    local rc=$?
    grep -E "${KEEP_REGEX}" "${full_log}" > "${filtered_log}" || true
    tail -n "${TAIL_LINES}" "${full_log}" > "${tail_log}" || true
  else
    stdbuf -oL -eL ./ns3 run "${ns3_cmd}" 2>&1 \
      | tee >(grep -E "${KEEP_REGEX}" > "${filtered_log}" || true) \
      | tail -n "${TAIL_LINES}" > "${tail_log}"
    local rc=${PIPESTATUS[0]}
  fi
  set -e
  return "${rc}"
}

run_case() {
  local case_group="$1" scenario="$2" qthr="$3" rate_near="$4" rate_mid="$5" rate_far="$6" seed="$7" rng_run="$8" key_fetch="$9"

  CURRENT_RUN=$((CURRENT_RUN + 1))

  local test_name="${case_group}_fetch${key_fetch}_seed${seed}_run${rng_run}"
  local case_dir="${OUT_ROOT}/${test_name}/${scenario}"
  local prefix
  prefix="$(echo "${scenario}_${test_name}" | tr '[:upper:]' '[:lower:]')"
  local filtered_tmp="${case_dir}/${prefix}_filtered.tmp"
  local tail_log="${case_dir}/${prefix}_tail.log"
  local full_log="${case_dir}/${prefix}_full.log"
  local label="${scenario} ${test_name}"

  append_expected "${CURRENT_RUN}" "${case_group}" "${scenario}" "${key_fetch}" "${qthr}" "${rate_near}" "${rate_mid}" "${rate_far}" "${seed}" "${rng_run}" "${test_name}" "${case_dir}"

  if [[ "${DRY_RUN}" == "1" ]]; then
    DRY_COUNT=$((DRY_COUNT + 1))
    progress_bar "${CURRENT_RUN}" "${TOTAL_RUNS}" "DRY ${label}"
    return 0
  fi

  if [[ "${RESUME_SKIP_DONE}" == "1" ]] && is_done "${case_dir}" "${scenario}"; then
    SKIP_COUNT=$((SKIP_COUNT + 1))
    append_status "${CURRENT_RUN}" "SKIP_DONE" "0" "${case_group}" "${scenario}" "${key_fetch}" "${seed}" "${rng_run}" "${test_name}" "${case_dir}"
    progress_bar "${CURRENT_RUN}" "${TOTAL_RUNS}" "SKIP ${label}"
    return 0
  fi

  mkdir -p "${case_dir}"
  rm -f "${filtered_tmp}" "${tail_log}" "${full_log}" "${case_dir}/a20_filtered_only.log" "${case_dir}/a20_quick_check.txt" 2>/dev/null || true

  rm -rf results results_agg
  rm -f QKD_*.png *.plt buffers_*.csv qkd_*.tr qkd_*.xml qkd_*.pcap 2>/dev/null || true

  progress_bar "${CURRENT_RUN}" "${TOTAL_RUNS}" "RUN ${label}"

  local exit_code=0
  if run_ns3_case_minimal "${scenario}" "${qthr}" "${rate_near}" "${rate_mid}" "${rate_far}" "${seed}" "${rng_run}" "${key_fetch}" "${filtered_tmp}" "${tail_log}" "${full_log}"; then
    exit_code=0
  else
    exit_code=$?
  fi

  if [[ -f results/relay_borrow_trace.csv ]]; then
    cp results/relay_borrow_trace.csv "${case_dir}/relay_borrow_trace_${scenario}_${test_name}.csv"
  fi

  copy_if_exists "results_agg/run_summary_sc-${scenario}_*.csv" "${case_dir}"
  copy_if_exists "results_agg/per_app_summary_sc-${scenario}_*.csv" "${case_dir}"
  copy_if_exists "results_agg/buffers_aggregate_summary_sc-${scenario}_*.csv" "${case_dir}"

  if [[ "${scenario}" == "A20" && -f "${filtered_tmp}" ]]; then
    extract_a20_checks_minimal "${filtered_tmp}" "${case_dir}" "${CAP_BITS}" "${key_fetch}"
  fi

  if [[ "${COLLECT_GRAPHS}" == "1" ]]; then
    copy_if_exists "QKD_*.png" "${case_dir}"
    copy_if_exists "*.plt" "${case_dir}"
  fi

  {
    echo "case_group=${case_group}"
    echo "test_name=${test_name}"
    echo "scenario=${scenario}"
    echo "topology=secoqc_static"
    echo "trafficMode=multi"
    echo "enableGsLeoSkr=0"
    echo "qThr=${qthr}"
    echo "appRateNear=${rate_near}"
    echo "appRateMid=${rate_mid}"
    echo "appRateFar=${rate_far}"
    echo "seed=${seed}"
    echo "rngRun=${rng_run}"
    echo "encryptionType=${ENCRYPTION_TYPE}"
    echo "relayBorrowBatchCapBits=${CAP_BITS}"
    echo "relayBorrowTriggerBandBits=${TRIGGER_BAND_BITS}"
    echo "NumberOfKeyToFetchFromKMS=${key_fetch}"
    echo "exitCode=${exit_code}"
    echo "minimalStorage=1"
    echo "saveFullLog=${SAVE_FULL_LOG}"
  } > "${case_dir}/run_info.txt"

  local status="OK"
  if [[ "${exit_code}" != "0" ]]; then
    status="FAIL_NS3"
  elif ! is_done "${case_dir}" "${scenario}"; then
    status="FAIL_MISSING_OUTPUT"
  fi

  if [[ "${status}" == "OK" ]]; then
    if [[ "${KEEP_TAIL_LOG}" != "1" ]]; then rm -f "${tail_log}" || true; fi
    if [[ "${KEEP_FILTERED_LOG}" != "1" ]]; then rm -f "${filtered_tmp}" || true; fi
    if [[ "${SAVE_FULL_LOG}" != "1" ]]; then rm -f "${full_log}" || true; fi
    OK_COUNT=$((OK_COUNT + 1))
  else
    mv -f "${filtered_tmp}" "${case_dir}/failed_filtered.log" 2>/dev/null || true
    FAIL_COUNT=$((FAIL_COUNT + 1))
  fi

  rm -rf results results_agg
  rm -f QKD_*.png *.plt buffers_*.csv qkd_*.tr qkd_*.xml qkd_*.pcap 2>/dev/null || true

  append_status "${CURRENT_RUN}" "${status}" "${exit_code}" "${case_group}" "${scenario}" "${key_fetch}" "${seed}" "${rng_run}" "${test_name}" "${case_dir}"
  progress_bar "${CURRENT_RUN}" "${TOTAL_RUNS}" "${status} ${label}"

  if [[ "${status}" != "OK" && "${STOP_ON_FAIL}" == "1" ]]; then
    echo
    echo "ERROR: ${status} for ${label}; stopping because STOP_ON_FAIL=1"
    exit 2
  fi
}

run_case_all_seeds_for_fetch() {
  local case_group="$1" qthr="$2" near="$3" mid="$4" far="$5" key_fetch="$6"
  for ((i=0; i<N_RUNS; i++)); do
    local seed=$((BASE_SEED + i))
    local rng=$((RNG_RUN_START + i))
    for scenario in "${SCENARIOS[@]}"; do
      run_case "${case_group}" "${scenario}" "${qthr}" "${near}" "${mid}" "${far}" "${seed}" "${rng}" "${key_fetch}"
    done
  done
}

run_case_all_fetch_values() {
  local case_group="$1" qthr="$2" near="$3" mid="$4" far="$5"
  for key_fetch in "${KEY_FETCH_VALUES[@]}"; do
    run_case_all_seeds_for_fetch "${case_group}" "${qthr}" "${near}" "${mid}" "${far}" "${key_fetch}"
  done
}

# -----------------------------------------------------------------------------
# Main
# -----------------------------------------------------------------------------
init_csv_files

LAST_SEED=$((BASE_SEED + N_RUNS - 1))
LAST_RNG=$((RNG_RUN_START + N_RUNS - 1))

cat <<INFO
Output folder: ${OUT_ROOT}
Topology: SECOQC static multi
Scenarios: ${SCENARIOS[*]}
N_RUNS: ${N_RUNS}
Seed/rngRun pairs: ${N_RUNS} pairs (${BASE_SEED}/${RNG_RUN_START} to ${LAST_SEED}/${LAST_RNG})
KEY_FETCH_VALUES: ${KEY_FETCH_VALUES[*]}
CAP_BITS: ${CAP_BITS}
TRIGGER_BAND_BITS: ${TRIGGER_BAND_BITS}
ENCRYPTION_TYPE: ${ENCRYPTION_TYPE}
RESUME_SKIP_DONE: ${RESUME_SKIP_DONE}
DRY_RUN: ${DRY_RUN}
SAVE_FULL_LOG: ${SAVE_FULL_LOG}
KEEP_FILTERED_LOG: ${KEEP_FILTERED_LOG}
KEEP_TAG_LOGS: ${KEEP_TAG_LOGS}
KEEP_TAIL_LOG: ${KEEP_TAIL_LOG}
COLLECT_GRAPHS: ${COLLECT_GRAPHS}
Total runs: ${TOTAL_RUNS}
INFO

progress_bar 0 "${TOTAL_RUNS}" "start"
echo

run_case_all_fetch_values "S1_q100352_farheavy"        100352  20000  50000 100000
run_case_all_fetch_values "S2_q80384_farheavy"          80384  20000  50000 100000
run_case_all_fetch_values "S3_q100352_balanced"        100352  50000  50000  50000
run_case_all_fetch_values "S4_q100352_aggressive_nm"   100352 150000 150000  50000
run_case_all_fetch_values "S5_q100352_highload_far"    100352  50000 100000 150000

echo
if [[ "${DRY_RUN}" == "1" ]]; then
  echo "DRY RUN complete. Plan: ${EXPECTED_CSV}"
else
  echo "Done. Results: ${OUT_ROOT}"
  echo "OK=${OK_COUNT}, FAIL=${FAIL_COUNT}, SKIP=${SKIP_COUNT}"
  echo "Status: ${STATUS_CSV}"
  echo "Summary command:"
  echo "./summarize_A0_A20_validation_generic_v7_keyfetchsafe.sh ${OUT_ROOT}"
fi

if (( FAIL_COUNT > 0 )); then
  exit 2
fi
