#!/usr/bin/env bash
set -euo pipefail

# Hybrid GS--LEO SECOQC validation batch for article/dissertation experiments.
# Key-fetch sweep, A0 vs A20, progress-only/resume-safe ultra-light version.
#
# Default matrix:
#   5 logical hybrid GS--LEO cases
#   x 3 key-fetch values: 2 3 5
#   x 2 scenarios: A0 A20
#   x 50 seed/rngRun repetitions
#   = 1500 simulation runs
#
# Typical use:
#   N_RUNS=50 KEY_FETCH_VALUES="2 3 5" KEEP_FULL_LOGS=0 KEEP_ONLY_LOGS=0 \
#   ./run_secoqc_hybrid_A0_A20_validation_keyfetchsweep_v3_5cases_fetch2_3_5_50runs_progress_ultralight.sh
#
# Dry-run plan only:
#   DRY_RUN=1 N_RUNS=50 ./run_secoqc_hybrid_A0_A20_validation_keyfetchsweep_v3_5cases_fetch2_3_5_50runs_progress_ultralight.sh
#
# Resume after crash:
#   OUT_ROOT="batch_secoqc_hybrid_keyfetchsweep_5cases_50run_fetch2_3_5_YYYYmmdd_HHMMSS" \
#   RESUME_SKIP_DONE=1 N_RUNS=50 ./run_secoqc_hybrid_A0_A20_validation_keyfetchsweep_v3_5cases_fetch2_3_5_50runs_progress_ultralight.sh

# -----------------------------------------------------------------------------
# User-overridable parameters
# -----------------------------------------------------------------------------
RUN_LABEL=${RUN_LABEL:-50run_fetch2_3_5}
OUT_ROOT=${OUT_ROOT:-"batch_secoqc_hybrid_keyfetchsweep_5cases_${RUN_LABEL}_$(date +%Y%m%d_%H%M%S)"}
mkdir -p "${OUT_ROOT}"

KEY_FETCH_VALUES_STR=${KEY_FETCH_VALUES:-"2 3 5"}
read -r -a KEY_FETCH_VALUES <<< "${KEY_FETCH_VALUES_STR}"

CAP_BITS=${CAP_BITS:-10240}
TRIGGER_BAND_BITS=${TRIGGER_BAND_BITS:-30720}
ENCRYPTION_TYPE=${ENCRYPTION_TYPE:-1}  # 1 = OTP in the current dissertation setup.
N_RUNS=${N_RUNS:-50}
BASE_SEED=${BASE_SEED:-101}
RNG_RUN_START=${RNG_RUN_START:-1}

# Hybrid GS--LEO parameters. Defaults follow the original hybrid runner.
ENABLE_GS_LEO_SKR=${ENABLE_GS_LEO_SKR:-1}
SKR_MODE=${SKR_MODE:-0}
EMIN_DEG=${EMIN_DEG:-12}
SMAX_KBPS=${SMAX_KBPS:-20}
SKR_DT=${SKR_DT:-1}
SKR_FLOOR_BPS=${SKR_FLOOR_BPS:-0}

# Time window for the hybrid validation.
SIM_TIME=${SIM_TIME:-500}
QKD_START_TIME=${QKD_START_TIME:-0}
QKD_STOP_TIME=${QKD_STOP_TIME:-500}
APP_START_TIME=${APP_START_TIME:-100}
APP_STOP_TIME=${APP_STOP_TIME:-440}

# Output/control behavior
QUIET_RUN_OUTPUT=${QUIET_RUN_OUTPUT:-1}      # 1 = only progress in terminal
KEEP_FULL_LOGS=${KEEP_FULL_LOGS:-0}          # 1 = store huge *_full.log files, only for debugging
KEEP_ONLY_LOGS=${KEEP_ONLY_LOGS:-0}          # 1 = store *_only.log filtered debug logs; default 0 to save disk
A20_MINIMAL_EVENT_LOGS=${A20_MINIMAL_EVENT_LOGS:-1}  # 1 = create tiny A20 counter logs instead of large diagnostic logs
COPY_SKR_CSV=${COPY_SKR_CSV:-0}              # 1 = copy results/*_SKR.csv for each run; default 0 to keep dataset small
CLEAN_WORKDIR_AFTER_RUN=${CLEAN_WORKDIR_AFTER_RUN:-1}  # 1 = remove transient results/results_agg after copying summaries
RESUME_SKIP_DONE=${RESUME_SKIP_DONE:-1}      # 1 = skip runs with complete output files
DRY_RUN=${DRY_RUN:-0}                        # 1 = create expected_runs.csv only
COLLECT_GRAPHS=${COLLECT_GRAPHS:-0}          # 1 = copy QKD_*.png and *.plt into case dirs
STOP_ON_FAIL=${STOP_ON_FAIL:-0}              # 1 = stop at first failed simulation

DEBUG_GREP_PATTERN='\[A20-|\[A18-|\[A17-|\[A16-|\[A13-|\[A11-|\[SRC-WINNER-|\[SBUF-DIAG|\[LEO-FLOW|\[SECOQC-LEO-CMD'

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
  local pct=$(( current * 100 / total ))

  printf "\r["
  if (( filled > 0 )); then printf "%0.s#" $(seq 1 "$filled"); fi
  if (( empty > 0 )); then printf "%0.s-" $(seq 1 "$empty"); fi
  printf "] %3d%% | done=%d/%d | OK=%d FAIL=%d SKIP=%d" \
    "$pct" "$current" "$total" "$OK_COUNT" "$FAIL_COUNT" "$SKIP_COUNT"
  if [[ -n "${label}" ]]; then
    printf " | %s" "${label:0:90}"
  fi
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

count_cap_violations() {
  local cap_bits="$1"
  shift

  python3 - "$cap_bits" "$@" <<'PY'
import re
import sys
from pathlib import Path

cap = int(sys.argv[1])
paths = [Path(p) for p in sys.argv[2:]]
rx = re.compile(r"committedBits=([0-9]+)")
count = 0
for path in paths:
    if not path.exists():
        continue
    with path.open("r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            for m in rx.finditer(line):
                if int(m.group(1)) > cap:
                    count += 1
print(count)
PY
}

extract_a20_checks() {
  local full_log="$1" case_dir="$2" cap_bits="$3" key_fetch="$4"

  grep "A20-PATH-TXN-SOURCE-BEGIN" "${full_log}" > "${case_dir}/a20_begin.log" || true
  grep "A20-PATH-BORROW-DONE-SOURCE" "${full_log}" > "${case_dir}/a20_done.log" || true
  grep "A20-PATH-TXN-FINAL" "${full_log}" > "${case_dir}/a20_final.log" || true
  grep "A20-PATH-BORROW-REQ-FAIL" "${full_log}" > "${case_dir}/a20_req_fail.log" || true
  grep "A20-PATH-BORROW-STALE-STAGE-DROP" "${full_log}" > "${case_dir}/a20_stale_drop.log" || true
  grep "A20-STALE-STAGE-SIDEEFFECT-SKIP" "${full_log}" > "${case_dir}/a20_stale_sideeffect_skip.log" || true
  grep "A20-RELAY-ASSIST-SEND-BLOCK" "${full_log}" > "${case_dir}/a20_assist_send_block.log" || true
  grep "A20-RELAY-ASSIST-SERVE-BLOCK" "${full_log}" > "${case_dir}/a20_assist_serve_block.log" || true
  grep "A20-COMMIT-CAP" "${full_log}" > "${case_dir}/a20_commit_cap.log" || true
  grep "A11-OWNER-ASSIST-REQ" "${full_log}" > "${case_dir}/a20_owner_assist_req.log" || true
  grep "A11-OWNER-ASSIST-COMMIT" "${full_log}" > "${case_dir}/a20_owner_assist_commit.log" || true
  grep "A20-FLOOR-BREACH" "${full_log}" > "${case_dir}/a20_floor_breach.log" || true
  grep "A20-HARD-FLOOR" "${full_log}" > "${case_dir}/a20_hard_floor_guard.log" || true
  grep "A20-QBUF-SERVE-BLOCK" "${full_log}" > "${case_dir}/a20_qbuf_serve_block.log" || true

  local cap_violation_count
  cap_violation_count=$(count_cap_violations "${cap_bits}" "${case_dir}/a20_final.log" "${case_dir}/a20_owner_assist_commit.log")

  {
    echo "A20 quick check for ${full_log}"
    echo "relayBorrowBatchCapBits=${cap_bits}"
    echo "NumberOfKeyToFetchFromKMS=${key_fetch}"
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
      "${case_dir}/a20_qbuf_serve_block.log"

    echo
    echo "Cap violation check for committedBits > ${cap_bits}; zero is desired:"
    echo "cap_violation_count=${cap_violation_count}"

    echo
    echo "propagatedRemainingBits=0 check; empty output is desired:"
    grep "propagatedRemainingBits=0" "${case_dir}/a20_owner_assist_req.log" || true

    echo
    echo "Hard-floor breach check; empty output is desired:"
    cat "${case_dir}/a20_floor_breach.log" || true

    echo
    echo "Counters:"
    printf "a20_floor_breach_count="; wc -l < "${case_dir}/a20_floor_breach.log"
    printf "a20_hard_floor_guard_count="; wc -l < "${case_dir}/a20_hard_floor_guard.log"
    printf "a20_qbuf_serve_block_count="; wc -l < "${case_dir}/a20_qbuf_serve_block.log"
    printf "cap_violation_count="; echo "${cap_violation_count}"
  } > "${case_dir}/a20_quick_check.txt"
}

ensure_a20_stream_filter() {
  local filter_script="${OUT_ROOT}/_a20_stream_filter.py"
  if [[ -s "${filter_script}" ]]; then
    echo "${filter_script}"
    return 0
  fi

  cat > "${filter_script}" <<'PYFILTER'
#!/usr/bin/env python3
import re
import sys
from pathlib import Path

case_dir = Path(sys.argv[1])
cap_bits = int(sys.argv[2])
key_fetch = sys.argv[3]
quiet = sys.argv[4] == "1"
case_dir.mkdir(parents=True, exist_ok=True)

files = {
    "begin": case_dir / "a20_begin.log",
    "done": case_dir / "a20_done.log",
    "final": case_dir / "a20_final.log",
    "req_fail": case_dir / "a20_req_fail.log",
    "stale_drop": case_dir / "a20_stale_drop.log",
    "stale_sideeffect": case_dir / "a20_stale_sideeffect_skip.log",
    "assist_send_block": case_dir / "a20_assist_send_block.log",
    "assist_serve_block": case_dir / "a20_assist_serve_block.log",
    "commit_cap": case_dir / "a20_commit_cap.log",
    "owner_req_zero": case_dir / "a20_owner_assist_req.log",
    "owner_commit_cap_violation": case_dir / "a20_owner_assist_commit.log",
    "floor_breach": case_dir / "a20_floor_breach.log",
    "hard_floor": case_dir / "a20_hard_floor_guard.log",
    "qbuf_serve_block": case_dir / "a20_qbuf_serve_block.log",
    "tail": case_dir / "a20_stream_tail.log",
}

# Truncate/create files. Lines are intentionally minimal so the files stay tiny.
handles = {k: p.open("w", encoding="utf-8", errors="ignore") for k, p in files.items()}
committed_rx = re.compile(r"committedBits=([0-9]+)")
prop_zero_rx = re.compile(r"propagatedRemainingBits=0")

# Small rolling tail for debugging if a run fails. Kept bounded.
tail = []
TAIL_N = 80

def w(name, msg):
    handles[name].write(msg + "\n")

try:
    for line in sys.stdin:
        s = line.rstrip("\n")
        tail.append(s)
        if len(tail) > TAIL_N:
            tail.pop(0)

        if not quiet:
            print(s, flush=True)

        if "A20-PATH-TXN-SOURCE-BEGIN" in s:
            w("begin", "A20-PATH-TXN-SOURCE-BEGIN")
        if "A20-PATH-BORROW-DONE-SOURCE" in s:
            w("done", "A20-PATH-BORROW-DONE-SOURCE")
        if "A20-PATH-TXN-FINAL" in s:
            m = committed_rx.search(s)
            w("final", f"A20-PATH-TXN-FINAL committedBits={m.group(1)}" if m else "A20-PATH-TXN-FINAL")
        if "A20-PATH-BORROW-REQ-FAIL" in s:
            w("req_fail", "A20-PATH-BORROW-REQ-FAIL")
        if "A20-PATH-BORROW-STALE-STAGE-DROP" in s:
            w("stale_drop", "A20-PATH-BORROW-STALE-STAGE-DROP")
        if "A20-STALE-STAGE-SIDEEFFECT-SKIP" in s:
            w("stale_sideeffect", "A20-STALE-STAGE-SIDEEFFECT-SKIP")
        if "A20-RELAY-ASSIST-SEND-BLOCK" in s:
            w("assist_send_block", "A20-RELAY-ASSIST-SEND-BLOCK")
        if "A20-RELAY-ASSIST-SERVE-BLOCK" in s:
            w("assist_serve_block", "A20-RELAY-ASSIST-SERVE-BLOCK")
        if "A20-COMMIT-CAP" in s:
            m = committed_rx.search(s)
            w("commit_cap", f"A20-COMMIT-CAP committedBits={m.group(1)}" if m else "A20-COMMIT-CAP")
        if "A11-OWNER-ASSIST-REQ" in s and prop_zero_rx.search(s):
            w("owner_req_zero", "A11-OWNER-ASSIST-REQ propagatedRemainingBits=0")
        if "A11-OWNER-ASSIST-COMMIT" in s:
            # Store only cap violations, not every commit line.
            vals = [int(m.group(1)) for m in committed_rx.finditer(s)]
            for v in vals:
                if v > cap_bits:
                    w("owner_commit_cap_violation", f"A11-OWNER-ASSIST-COMMIT committedBits={v}")
        if "A20-FLOOR-BREACH" in s:
            w("floor_breach", "A20-FLOOR-BREACH")
        if "A20-HARD-FLOOR" in s:
            w("hard_floor", "A20-HARD-FLOOR")
        if "A20-QBUF-SERVE-BLOCK" in s:
            w("qbuf_serve_block", "A20-QBUF-SERVE-BLOCK")
finally:
    handles["tail"].write("\n".join(tail))
    if tail:
        handles["tail"].write("\n")
    for h in handles.values():
        h.close()
PYFILTER
  chmod +x "${filter_script}"
  echo "${filter_script}"
}

write_a20_quick_check_from_logs() {
  local case_dir="$1" cap_bits="$2" key_fetch="$3"

  # Ensure all expected files exist, even if there were zero events.
  for f in \
    a20_begin.log a20_done.log a20_final.log a20_req_fail.log \
    a20_stale_drop.log a20_stale_sideeffect_skip.log \
    a20_assist_send_block.log a20_assist_serve_block.log \
    a20_commit_cap.log a20_owner_assist_req.log a20_owner_assist_commit.log \
    a20_floor_breach.log a20_hard_floor_guard.log a20_qbuf_serve_block.log; do
    : > /dev/null
    [[ -f "${case_dir}/${f}" ]] || : > "${case_dir}/${f}"
  done

  local cap_violation_count
  cap_violation_count=$(count_cap_violations "${cap_bits}" "${case_dir}/a20_final.log" "${case_dir}/a20_owner_assist_commit.log")

  {
    echo "A20 quick check for ${case_dir}"
    echo "mode=ultralight_minimal_event_logs"
    echo "relayBorrowBatchCapBits=${cap_bits}"
    echo "NumberOfKeyToFetchFromKMS=${key_fetch}"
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
      "${case_dir}/a20_qbuf_serve_block.log"

    echo
    echo "Cap violation check for committedBits > ${cap_bits}; zero is desired:"
    echo "cap_violation_count=${cap_violation_count}"

    echo
    echo "propagatedRemainingBits=0 count; zero is desired:"
    printf "propagated_zero_count="; wc -l < "${case_dir}/a20_owner_assist_req.log"

    echo
    echo "Hard-floor breach count; zero is desired:"
    printf "a20_floor_breach_count="; wc -l < "${case_dir}/a20_floor_breach.log"

    echo
    echo "Counters:"
    printf "a20_hard_floor_guard_count="; wc -l < "${case_dir}/a20_hard_floor_guard.log"
    printf "a20_qbuf_serve_block_count="; wc -l < "${case_dir}/a20_qbuf_serve_block.log"
    printf "cap_violation_count="; echo "${cap_violation_count}"
  } > "${case_dir}/a20_quick_check.txt"
}

run_ns3_case() {
  local scenario="$1" qthr="$2" rate_near="$3" rate_mid="$4" rate_far="$5" seed="$6" rng_run="$7" key_fetch="$8" full_log="$9" only_log="${10}" case_dir="${11}"

  local ns3_cmd="examples_secoqc_leo_qos_multiapp \
--scenario=${scenario} \
--trafficMode=multi \
--enableGsLeoSkr=${ENABLE_GS_LEO_SKR} \
--skrMode=${SKR_MODE} \
--eminDeg=${EMIN_DEG} \
--smaxKbps=${SMAX_KBPS} \
--skrDt=${SKR_DT} \
--skrFloorBps=${SKR_FLOOR_BPS} \
--relayBorrowBatchCapBits=${CAP_BITS} \
--relayBorrowTriggerBandBits=${TRIGGER_BAND_BITS} \
--NumberOfKeyToFetchFromKMS=${key_fetch} \
--simTime=${SIM_TIME} \
--qkdStartTime=${QKD_START_TIME} \
--qkdStopTime=${QKD_STOP_TIME} \
--appStartTime=${APP_START_TIME} \
--appStopTime=${APP_STOP_TIME} \
--encryptionType=${ENCRYPTION_TYPE} \
--qThr=${qthr} \
--appRateNear=${rate_near} \
--appRateMid=${rate_mid} \
--appRateFar=${rate_far} \
--seed=${seed} \
--rngRun=${rng_run}"

  # Full-log mode: only for debugging. It can be very large.
  if [[ "${KEEP_FULL_LOGS}" == "1" ]]; then
    if [[ "${QUIET_RUN_OUTPUT}" == "1" ]]; then
      if stdbuf -oL -eL ./ns3 run "${ns3_cmd}" > "${full_log}" 2>&1; then
        return 0
      else
        return $?
      fi
    else
      set +e
      stdbuf -oL -eL ./ns3 run "${ns3_cmd}" 2>&1 | tee "${full_log}"
      local rc=${PIPESTATUS[0]}
      set -e
      return ${rc}
    fi
  fi

  # Optional filtered log mode. Still can be large, so default is KEEP_ONLY_LOGS=0.
  if [[ "${KEEP_ONLY_LOGS}" == "1" ]]; then
    set +e
    if [[ "${QUIET_RUN_OUTPUT}" == "1" ]]; then
      stdbuf -oL -eL ./ns3 run "${ns3_cmd}" 2>&1 | grep -E "${DEBUG_GREP_PATTERN}" > "${only_log}"
      local rc=${PIPESTATUS[0]}
    else
      stdbuf -oL -eL ./ns3 run "${ns3_cmd}" 2>&1 | tee /dev/stderr | grep -E "${DEBUG_GREP_PATTERN}" > "${only_log}"
      local rc=${PIPESTATUS[0]}
    fi
    set -e
    return ${rc}
  fi

  # Ultra-light mode: store no *_full.log and no *_only.log.
  # For A20, create tiny counter logs directly from the stream.
  set +e
  if [[ "${scenario}" == "A20" && "${A20_MINIMAL_EVENT_LOGS}" == "1" ]]; then
    local filter_script
    filter_script=$(ensure_a20_stream_filter)
    stdbuf -oL -eL ./ns3 run "${ns3_cmd}" 2>&1 | python3 "${filter_script}" "${case_dir}" "${CAP_BITS}" "${key_fetch}" "${QUIET_RUN_OUTPUT}"
    local rc=${PIPESTATUS[0]}
  else
    if [[ "${QUIET_RUN_OUTPUT}" == "1" ]]; then
      stdbuf -oL -eL ./ns3 run "${ns3_cmd}" > /dev/null 2>&1
      local rc=$?
    else
      stdbuf -oL -eL ./ns3 run "${ns3_cmd}" 2>&1
      local rc=$?
    fi
  fi
  set -e
  return ${rc}
}

run_case() {
  local case_group="$1" scenario="$2" qthr="$3" rate_near="$4" rate_mid="$5" rate_far="$6" seed="$7" rng_run="$8" key_fetch="$9"

  CURRENT_RUN=$((CURRENT_RUN + 1))

  local test_name="${case_group}_fetch${key_fetch}_seed${seed}_run${rng_run}"
  local case_dir="${OUT_ROOT}/${test_name}/${scenario}"
  local prefix
  prefix="$(echo "${scenario}_${test_name}" | tr '[:upper:]' '[:lower:]')"
  local full_log="${case_dir}/${prefix}_full.log"
  local only_log="${case_dir}/${prefix}_only.log"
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

  # Remove old heavy logs if the run is repeated.
  rm -f "${full_log}" "${only_log}" 2>/dev/null || true

  # Clean transient ns-3 output from the working directory before each run.
  rm -rf results results_agg
  rm -f QKD_*.png *.plt buffers_*.csv qkd_*.tr qkd_*.xml qkd_*.pcap 2>/dev/null || true

  progress_bar "${CURRENT_RUN}" "${TOTAL_RUNS}" "RUN ${label}"
  if [[ "${QUIET_RUN_OUTPUT}" != "1" ]]; then
    echo
  fi

  local exit_code=0
  if run_ns3_case "${scenario}" "${qthr}" "${rate_near}" "${rate_mid}" "${rate_far}" "${seed}" "${rng_run}" "${key_fetch}" "${full_log}" "${only_log}" "${case_dir}"; then
    exit_code=0
  else
    exit_code=$?
  fi

  if [[ "${KEEP_FULL_LOGS}" == "1" && -f "${full_log}" ]]; then
    grep -E "${DEBUG_GREP_PATTERN}" "${full_log}" > "${only_log}" || true
  fi

  if [[ -f results/relay_borrow_trace.csv ]]; then
    cp results/relay_borrow_trace.csv "${case_dir}/relay_borrow_trace_${scenario}_${test_name}.csv"
  fi

  if [[ "${COPY_SKR_CSV}" == "1" ]]; then
    copy_if_exists "results/*_SKR.csv" "${case_dir}"
  fi

  copy_if_exists "results_agg/run_summary_sc-${scenario}_*.csv" "${case_dir}"
  copy_if_exists "results_agg/per_app_summary_sc-${scenario}_*.csv" "${case_dir}"
  copy_if_exists "results_agg/buffers_aggregate_summary_sc-${scenario}_*.csv" "${case_dir}"

  if [[ "${scenario}" == "A20" ]]; then
    if [[ "${KEEP_FULL_LOGS}" == "1" && -f "${full_log}" ]]; then
      extract_a20_checks "${full_log}" "${case_dir}" "${CAP_BITS}" "${key_fetch}"
    elif [[ "${KEEP_ONLY_LOGS}" == "1" && -f "${only_log}" ]]; then
      extract_a20_checks "${only_log}" "${case_dir}" "${CAP_BITS}" "${key_fetch}"
    else
      write_a20_quick_check_from_logs "${case_dir}" "${CAP_BITS}" "${key_fetch}"
    fi
  fi

  if [[ "${COLLECT_GRAPHS}" == "1" ]]; then
    copy_if_exists "QKD_*.png" "${case_dir}"
    copy_if_exists "*.plt" "${case_dir}"
  fi

  {
    echo "case_group=${case_group}"
    echo "test_name=${test_name}"
    echo "scenario=${scenario}"
    echo "topology=secoqc_hybrid_gsleo"
    echo "trafficMode=multi"
    echo "enableGsLeoSkr=${ENABLE_GS_LEO_SKR}"
    echo "skrMode=${SKR_MODE}"
    echo "eminDeg=${EMIN_DEG}"
    echo "smaxKbps=${SMAX_KBPS}"
    echo "skrDt=${SKR_DT}"
    echo "skrFloorBps=${SKR_FLOOR_BPS}"
    echo "simTime=${SIM_TIME}"
    echo "qkdStartTime=${QKD_START_TIME}"
    echo "qkdStopTime=${QKD_STOP_TIME}"
    echo "appStartTime=${APP_START_TIME}"
    echo "appStopTime=${APP_STOP_TIME}"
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
    echo "KEEP_FULL_LOGS=${KEEP_FULL_LOGS}"
    echo "KEEP_ONLY_LOGS=${KEEP_ONLY_LOGS}"
    echo "A20_MINIMAL_EVENT_LOGS=${A20_MINIMAL_EVENT_LOGS}"
    echo "COPY_SKR_CSV=${COPY_SKR_CSV}"
    echo "exitCode=${exit_code}"
  } > "${case_dir}/run_info.txt"

  if [[ "${KEEP_FULL_LOGS}" != "1" ]]; then
    rm -f "${full_log}" 2>/dev/null || true
  fi
  if [[ "${KEEP_ONLY_LOGS}" != "1" ]]; then
    rm -f "${only_log}" 2>/dev/null || true
  fi

  if [[ "${CLEAN_WORKDIR_AFTER_RUN}" == "1" ]]; then
    rm -rf results results_agg
    rm -f QKD_*.png *.plt buffers_*.csv qkd_*.tr qkd_*.xml qkd_*.pcap 2>/dev/null || true
  fi

  local status="OK"
  if [[ "${exit_code}" != "0" ]]; then
    status="FAIL_NS3"
  elif ! is_done "${case_dir}" "${scenario}"; then
    status="FAIL_MISSING_OUTPUT"
  fi

  if [[ "${status}" == "OK" ]]; then
    OK_COUNT=$((OK_COUNT + 1))
  else
    FAIL_COUNT=$((FAIL_COUNT + 1))
  fi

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

cat <<EOF
Výstupní složka: ${OUT_ROOT}
Topologie: SECOQC hybrid GS-LEO multi
Scénáře: ${SCENARIOS[*]}
N_RUNS: ${N_RUNS}
Seed/rngRun páry: ${N_RUNS} párů (${BASE_SEED}/${RNG_RUN_START} až ${LAST_SEED}/${LAST_RNG})
KEY_FETCH_VALUES: ${KEY_FETCH_VALUES[*]}
Hybrid: enableGsLeoSkr=${ENABLE_GS_LEO_SKR}, skrMode=${SKR_MODE}, eminDeg=${EMIN_DEG}, smaxKbps=${SMAX_KBPS}, skrDt=${SKR_DT}, skrFloorBps=${SKR_FLOOR_BPS}
Time: sim=${SIM_TIME}, qkd=${QKD_START_TIME}-${QKD_STOP_TIME}, app=${APP_START_TIME}-${APP_STOP_TIME}
CAP_BITS: ${CAP_BITS}
TRIGGER_BAND_BITS: ${TRIGGER_BAND_BITS}
ENCRYPTION_TYPE: ${ENCRYPTION_TYPE}
QUIET_RUN_OUTPUT: ${QUIET_RUN_OUTPUT}
KEEP_FULL_LOGS: ${KEEP_FULL_LOGS}
KEEP_ONLY_LOGS: ${KEEP_ONLY_LOGS}
A20_MINIMAL_EVENT_LOGS: ${A20_MINIMAL_EVENT_LOGS}
COPY_SKR_CSV: ${COPY_SKR_CSV}
CLEAN_WORKDIR_AFTER_RUN: ${CLEAN_WORKDIR_AFTER_RUN}
RESUME_SKIP_DONE: ${RESUME_SKIP_DONE}
DRY_RUN: ${DRY_RUN}
Celkový počet běhů: ${TOTAL_RUNS}
EOF

progress_bar 0 "${TOTAL_RUNS}" "start"
echo

run_case_all_fetch_values "H1_q100352_farheavy_otp_gsleo_lowload"       100352  2000  5000  8000
run_case_all_fetch_values "H2_q80384_farheavy_otp_gsleo_lowload"         80384  2000  5000  8000
run_case_all_fetch_values "H3_q100352_balanced_otp_gsleo_lowload"       100352  5000  5000  5000
run_case_all_fetch_values "H4_q100352_aggressive_nm_otp_gsleo_lowload"  100352  8000  8000  3000
run_case_all_fetch_values "H5_q100352_highload_far_otp_gsleo_lowload"   100352  5000  8000 12000

echo
if [[ "${DRY_RUN}" == "1" ]]; then
  echo "DRY RUN hotovo. Plán najdeš v: ${EXPECTED_CSV}"
else
  echo "Hotovo. Výsledky najdeš v: ${OUT_ROOT}"
  echo "OK=${OK_COUNT}, FAIL=${FAIL_COUNT}, SKIP=${SKIP_COUNT}"
  echo "Status: ${STATUS_CSV}"
  echo "Summary spusť: ./summarize_A0_A20_validation_generic_v7_keyfetchsafe_hybrid_v1.sh ${OUT_ROOT}"
fi

if (( FAIL_COUNT > 0 )); then
  exit 2
fi
