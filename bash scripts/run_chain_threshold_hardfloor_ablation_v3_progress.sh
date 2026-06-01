#!/usr/bin/env bash
set -euo pipefail

# Multichain threshold sensitivity and hard-floor-only ablation.
# Default quick check:
#   7 cases x 3 variants x 1 seed/rngRun pair = 21 runs.
#
# Variants:
#   A0standard   : --scenario=A0,  qThr = case-specific standard threshold
#   A20standard  : --scenario=A20, qThr = case-specific standard threshold
#   A0hardfloor  : --scenario=A0,  qThr = HARDFLOOR_QTHR (default 20000)
#
# Main article use:
#   N_RUNS=30 RUN_LABEL=30run time ./run_chain_threshold_hardfloor_ablation_v2.sh 2>&1 | tee chain_hardfloor_ablation_30run_master.log
#   N_RUNS=50 RUN_LABEL=50run time ./run_chain_threshold_hardfloor_ablation_v2.sh 2>&1 | tee chain_hardfloor_ablation_50run_master.log
#
# Useful options:
#   DRY_RUN=1        only prints/plans combinations and writes manifest
#   OUT_ROOT=...    resumes/continues an existing output directory
#   BASE_SEED=101 RNG_RUN_START=1 controls seed/rngRun pairs
#   INCLUDE_A20_HARDFLOOR=1 adds A20hardfloor as a fourth variant

RELAY_BORROW_BATCH_CAP_BITS=${RELAY_BORROW_BATCH_CAP_BITS:-10240}
HARDFLOOR_QTHR=${HARDFLOOR_QTHR:-20000}
N_RUNS=${N_RUNS:-1}
BASE_SEED=${BASE_SEED:-101}
RNG_RUN_START=${RNG_RUN_START:-1}
RUN_LABEL=${RUN_LABEL:-${N_RUNS}runs}
OUT_ROOT=${OUT_ROOT:-batch_chain_hardfloor_ablation_${RUN_LABEL}_$(date +%Y%m%d_%H%M%S)}
COLLECT_GRAPHS=${COLLECT_GRAPHS:-0}
INCLUDE_A20_HARDFLOOR=${INCLUDE_A20_HARDFLOOR:-0}
RESUME_SKIP_DONE=${RESUME_SKIP_DONE:-1}
DRY_RUN=${DRY_RUN:-0}
QUIET_RUN_OUTPUT=${QUIET_RUN_OUTPUT:-1}
SHOW_PROGRESS_CURRENT=${SHOW_PROGRESS_CURRENT:-1}
RUN_CONTINUE_ON_FAIL=${RUN_CONTINUE_ON_FAIL:-0}
PROGRESS_WIDTH=${PROGRESS_WIDTH:-44}
VERBOSE_PLAN=${VERBOSE_PLAN:-0}

mkdir -p "${OUT_ROOT}"

EXPECTED_MANIFEST="${OUT_ROOT}/expected_runs.csv"
RUN_STATUS="${OUT_ROOT}/run_status.csv"
echo "case_group;test_name;variant;ns3Scenario;chainHops;standardQThr;qThr;hardFloorQThr;appRateToN6;appRateToN8;appRateToN10;seed;rngRun;relayBorrowBatchCapBits" > "${EXPECTED_MANIFEST}"
echo "status;case_group;test_name;variant;ns3Scenario;chainHops;standardQThr;qThr;hardFloorQThr;appRateToN6;appRateToN8;appRateToN10;seed;rngRun;case_dir" > "${RUN_STATUS}"

SEEDS=()
RNG_RUNS=()
for ((i=0; i<N_RUNS; i++)); do
  SEEDS+=( $((BASE_SEED + i)) )
  RNG_RUNS+=( $((RNG_RUN_START + i)) )
done

# Directory labels. The ns-3 --scenario value is mapped inside run_case_variant().
VARIANTS=(A0standard A20standard A0hardfloor)
if [[ "${INCLUDE_A20_HARDFLOOR}" == "1" ]]; then
  VARIANTS+=(A20hardfloor)
fi

TOTAL_RUNS=$((7 * ${#VARIANTS[@]} * ${#SEEDS[@]}))
CURRENT_RUN=0
OK_COUNT=0
FAIL_COUNT=0
SKIP_COUNT=0

progress_bar() {
  local current=$1
  local total=$2
  local status="${3:-}"
  local label="${4:-}"
  local width="${PROGRESS_WIDTH:-44}"

  local filled=0
  local empty=0
  local pct=0
  if (( total > 0 )); then
    filled=$(( current * width / total ))
    pct=$(( current * 100 / total ))
  fi
  empty=$(( width - filled ))

  # Clear the current terminal line and redraw a compact progress line.
  printf "\r\033[K["
  if (( filled > 0 )); then printf "%0.s#" $(seq 1 "$filled"); fi
  if (( empty > 0 )); then printf "%0.s-" $(seq 1 "$empty"); fi
  printf "] %3d%% %d/%d | OK=%d FAIL=%d SKIP=%d" "$pct" "$current" "$total" "$OK_COUNT" "$FAIL_COUNT" "$SKIP_COUNT"

  if [[ -n "${status}" ]]; then
    printf " | %s" "${status}"
  fi
  if [[ "${SHOW_PROGRESS_CURRENT}" == "1" && -n "${label}" ]]; then
    printf " | %.90s" "${label}"
  fi
}

progress_newline() {
  printf "\n"
}

copy_if_exists() {
  local pattern="$1" dst_dir="$2"
  local matches=()
  shopt -s nullglob
  matches=( $pattern )
  shopt -u nullglob
  if (( ${#matches[@]} > 0 )); then
    cp "${matches[@]}" "$dst_dir"/ || true
  fi
}

run_is_done() {
  local case_dir="$1" ns3_scenario="$2"
  [[ -f "${case_dir}/run_info.txt" ]] || return 1
  compgen -G "${case_dir}/run_summary_sc-${ns3_scenario}_*.csv" > /dev/null || return 1
  compgen -G "${case_dir}/per_app_summary_sc-${ns3_scenario}_*.csv" > /dev/null || return 1
  return 0
}

record_expected() {
  local case_group="$1" test_name="$2" variant="$3" ns3_scenario="$4" chain_hops="$5" standard_qthr="$6" effective_qthr="$7" rate_n6="$8" rate_n8="$9" rate_n10="${10}" seed="${11}" rng_run="${12}"
  echo "${case_group};${test_name};${variant};${ns3_scenario};${chain_hops};${standard_qthr};${effective_qthr};${HARDFLOOR_QTHR};${rate_n6};${rate_n8};${rate_n10};${seed};${rng_run};${RELAY_BORROW_BATCH_CAP_BITS}" >> "${EXPECTED_MANIFEST}"
}

record_status() {
  local status="$1" case_group="$2" test_name="$3" variant="$4" ns3_scenario="$5" chain_hops="$6" standard_qthr="$7" effective_qthr="$8" rate_n6="$9" rate_n8="${10}" rate_n10="${11}" seed="${12}" rng_run="${13}" case_dir="${14}"
  echo "${status};${case_group};${test_name};${variant};${ns3_scenario};${chain_hops};${standard_qthr};${effective_qthr};${HARDFLOOR_QTHR};${rate_n6};${rate_n8};${rate_n10};${seed};${rng_run};${case_dir}" >> "${RUN_STATUS}"
}

extract_a20_checks() {
  local full_log="$1" case_dir="$2"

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

  {
    echo "A20 quick check for ${full_log}"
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
    echo "Cap violation check; empty output is desired:"
    grep -E "committedBits=([2-9][0-9]{4}|1[1-9][0-9]{4}|[2-9][0-9]{5,})" "${case_dir}/a20_final.log" || true
    grep -E "committedBits=([2-9][0-9]{4}|1[1-9][0-9]{4}|[2-9][0-9]{5,})" "${case_dir}/a20_owner_assist_commit.log" || true
    grep -E "requestedBits=([2-9][0-9]{4}|1[1-9][0-9]{4}|[2-9][0-9]{5,})" "${case_dir}/a20_owner_assist_req.log" || true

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
  } > "${case_dir}/a20_quick_check.txt"
}

variant_to_ns3_scenario() {
  local variant="$1"
  case "$variant" in
    A0standard|A0hardfloor) echo "A0" ;;
    A20standard|A20hardfloor) echo "A20" ;;
    *) echo "Unknown variant: $variant" >&2; exit 2 ;;
  esac
}

variant_to_qthr() {
  local variant="$1" standard_qthr="$2"
  case "$variant" in
    A0standard|A20standard) echo "$standard_qthr" ;;
    A0hardfloor|A20hardfloor) echo "$HARDFLOOR_QTHR" ;;
    *) echo "Unknown variant: $variant" >&2; exit 2 ;;
  esac
}

run_case_variant() {
  local case_group="$1" variant="$2" chain_hops="$3" standard_qthr="$4" rate_n6="$5" rate_n8="$6" rate_n10="$7" seed="$8" rng_run="$9"

  local ns3_scenario
  ns3_scenario="$(variant_to_ns3_scenario "$variant")"

  local effective_qthr
  effective_qthr="$(variant_to_qthr "$variant" "$standard_qthr")"

  local test_name="${case_group}_seed${seed}_run${rng_run}"
  local case_dir="${OUT_ROOT}/${test_name}/${variant}"
  mkdir -p "${case_dir}"

  local prefix
  prefix="$(echo "${variant}_${test_name}" | tr '[:upper:]' '[:lower:]')"
  local full_log="${case_dir}/${prefix}_full.log"
  local only_log="${case_dir}/${prefix}_only.log"

  record_expected "${case_group}" "${test_name}" "${variant}" "${ns3_scenario}" "${chain_hops}" "${standard_qthr}" "${effective_qthr}" "${rate_n6}" "${rate_n8}" "${rate_n10}" "${seed}" "${rng_run}"

  local progress_label="${test_name}/${variant} sc=${ns3_scenario} qThr=${effective_qthr} seed=${seed} rng=${rng_run}"

  if [[ "${DRY_RUN}" == "1" ]]; then
    if [[ "${VERBOSE_PLAN}" == "1" ]]; then
      progress_newline
      echo "PLAN: ${test_name} / ${variant} -> scenario=${ns3_scenario}, qThr=${effective_qthr}, seed=${seed}, rngRun=${rng_run}"
    fi
    record_status "PLANNED" "${case_group}" "${test_name}" "${variant}" "${ns3_scenario}" "${chain_hops}" "${standard_qthr}" "${effective_qthr}" "${rate_n6}" "${rate_n8}" "${rate_n10}" "${seed}" "${rng_run}" "${case_dir}"
    CURRENT_RUN=$((CURRENT_RUN + 1))
    progress_bar "${CURRENT_RUN}" "${TOTAL_RUNS}" "PLAN" "${progress_label}"
    return 0
  fi

  if [[ "${RESUME_SKIP_DONE}" == "1" ]] && run_is_done "${case_dir}" "${ns3_scenario}"; then
    record_status "SKIPPED_DONE" "${case_group}" "${test_name}" "${variant}" "${ns3_scenario}" "${chain_hops}" "${standard_qthr}" "${effective_qthr}" "${rate_n6}" "${rate_n8}" "${rate_n10}" "${seed}" "${rng_run}" "${case_dir}"
    SKIP_COUNT=$((SKIP_COUNT + 1))
    CURRENT_RUN=$((CURRENT_RUN + 1))
    progress_bar "${CURRENT_RUN}" "${TOTAL_RUNS}" "SKIP" "${progress_label}"
    return 0
  fi

  rm -rf results results_agg
  rm -f QKD_*.png *.plt buffers_*.csv qkd_*.tr qkd_*.xml qkd_*.pcap 2>/dev/null || true

  progress_bar "${CURRENT_RUN}" "${TOTAL_RUNS}" "RUNNING $((CURRENT_RUN + 1))/${TOTAL_RUNS}" "${progress_label}"

  local run_rc=0
  set +e
  if [[ "${QUIET_RUN_OUTPUT}" == "1" ]]; then
    stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp \
--scenario=${ns3_scenario} \
--chainHops=${chain_hops} \
--qThr=${effective_qthr} \
--appStartTime=15 \
--encryptionType=1 \
--appRateToN6=${rate_n6} \
--appRateToN8=${rate_n8} \
--appRateToN10=${rate_n10} \
--seed=${seed} \
--rngRun=${rng_run} \
--relayBorrowBatchCapBits=${RELAY_BORROW_BATCH_CAP_BITS}" > "${full_log}" 2>&1
    run_rc=$?
  else
    progress_newline
    stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp \
--scenario=${ns3_scenario} \
--chainHops=${chain_hops} \
--qThr=${effective_qthr} \
--appStartTime=15 \
--encryptionType=1 \
--appRateToN6=${rate_n6} \
--appRateToN8=${rate_n8} \
--appRateToN10=${rate_n10} \
--seed=${seed} \
--rngRun=${rng_run} \
--relayBorrowBatchCapBits=${RELAY_BORROW_BATCH_CAP_BITS}" 2>&1 | tee "${full_log}"
    run_rc=$?
  fi
  set -e

  if (( run_rc != 0 )); then
    record_status "FAILED_${run_rc}" "${case_group}" "${test_name}" "${variant}" "${ns3_scenario}" "${chain_hops}" "${standard_qthr}" "${effective_qthr}" "${rate_n6}" "${rate_n8}" "${rate_n10}" "${seed}" "${rng_run}" "${case_dir}"
    FAIL_COUNT=$((FAIL_COUNT + 1))
    CURRENT_RUN=$((CURRENT_RUN + 1))
    progress_bar "${CURRENT_RUN}" "${TOTAL_RUNS}" "FAIL rc=${run_rc}" "${progress_label}"
    if [[ "${RUN_CONTINUE_ON_FAIL}" == "1" ]]; then
      return 0
    fi
    progress_newline
    echo "Chyba simulace. Plný log je zde: ${full_log}"
    exit "${run_rc}"
  fi

  grep -E "\[A20-|\[A18-|\[A17-|\[A16-|\[A13-|\[A11-|\[SRC-WINNER-|\[SBUF-DIAG" "${full_log}" > "${only_log}" || true

  if [[ -f results/relay_borrow_trace.csv ]]; then
    cp results/relay_borrow_trace.csv "${case_dir}/relay_borrow_trace_${variant}_${test_name}.csv"
  fi

  if [[ "${ns3_scenario}" == "A20" ]]; then
    extract_a20_checks "${full_log}" "${case_dir}"
  fi

  copy_if_exists "results_agg/run_summary_sc-${ns3_scenario}_*.csv" "${case_dir}"
  copy_if_exists "results_agg/per_app_summary_sc-${ns3_scenario}_*.csv" "${case_dir}"
  copy_if_exists "results_agg/buffers_aggregate_summary_sc-${ns3_scenario}_*.csv" "${case_dir}"

  if [[ "${COLLECT_GRAPHS}" == "1" ]]; then
    copy_if_exists "QKD_*.png" "${case_dir}"
    copy_if_exists "*.plt" "${case_dir}"
  fi

  {
    echo "case_group=${case_group}"
    echo "test_name=${test_name}"
    echo "variant=${variant}"
    echo "ns3Scenario=${ns3_scenario}"
    echo "topology=chain"
    echo "chainHops=${chain_hops}"
    echo "standardQThr=${standard_qthr}"
    echo "qThr=${effective_qthr}"
    echo "hardFloorQThr=${HARDFLOOR_QTHR}"
    echo "appRateToN6=${rate_n6}"
    echo "appRateToN8=${rate_n8}"
    echo "appRateToN10=${rate_n10}"
    echo "seed=${seed}"
    echo "rngRun=${rng_run}"
    echo "relayBorrowBatchCapBits=${RELAY_BORROW_BATCH_CAP_BITS}"
  } > "${case_dir}/run_info.txt"

  record_status "DONE" "${case_group}" "${test_name}" "${variant}" "${ns3_scenario}" "${chain_hops}" "${standard_qthr}" "${effective_qthr}" "${rate_n6}" "${rate_n8}" "${rate_n10}" "${seed}" "${rng_run}" "${case_dir}"

  OK_COUNT=$((OK_COUNT + 1))
  CURRENT_RUN=$((CURRENT_RUN + 1))
  progress_bar "${CURRENT_RUN}" "${TOTAL_RUNS}" "OK" "${progress_label}"
}

run_case_all_variants() {
  local case_group="$1" chain_hops="$2" standard_qthr="$3" rate_n6="$4" rate_n8="$5" rate_n10="$6"
  for i in "${!SEEDS[@]}"; do
    local seed="${SEEDS[$i]}" rng="${RNG_RUNS[$i]}"
    for variant in "${VARIANTS[@]}"; do
      run_case_variant "${case_group}" "${variant}" "${chain_hops}" "${standard_qthr}" "${rate_n6}" "${rate_n8}" "${rate_n10}" "${seed}" "${rng}"
    done
  done
}

LAST_SEED_INDEX=$((${#SEEDS[@]} - 1))
echo "Výstupní složka: ${OUT_ROOT}"
echo "Topologie: multichain"
echo "Ablation varianty: ${VARIANTS[*]}"
echo "Seed/rngRun páry: ${#SEEDS[@]} párů (${SEEDS[0]}/${RNG_RUNS[0]} až ${SEEDS[$LAST_SEED_INDEX]}/${RNG_RUNS[$LAST_SEED_INDEX]})"
echo "relayBorrowBatchCapBits: ${RELAY_BORROW_BATCH_CAP_BITS}"
echo "HARDFLOOR_QTHR: ${HARDFLOOR_QTHR}"
echo "BASE_SEED/RNG_RUN_START: ${BASE_SEED}/${RNG_RUN_START}"
echo "RESUME_SKIP_DONE: ${RESUME_SKIP_DONE}"
echo "DRY_RUN: ${DRY_RUN}"
echo "QUIET_RUN_OUTPUT: ${QUIET_RUN_OUTPUT}"
echo "RUN_CONTINUE_ON_FAIL: ${RUN_CONTINUE_ON_FAIL}"
echo "Manifest očekávaných běhů: ${EXPECTED_MANIFEST}"
echo "Status běhů: ${RUN_STATUS}"
echo "Celkem běhů: ${TOTAL_RUNS}"
progress_bar 0 "${TOTAL_RUNS}" "READY" ""
progress_newline

# Main dissertation multichain cases.
run_case_all_variants "C1_H6_q80384_farheavy"       6  80384  20000  50000 100000
run_case_all_variants "C2_H6_q100352_farheavy"      6 100352  20000  50000 100000
run_case_all_variants "C3_H4_q80384_farheavy"       4  80384  20000  50000 100000
run_case_all_variants "C4_H6_q80384_farstress"      6  80384  20000  50000 120000
run_case_all_variants "C5_H8_q100352_longmidlow"    8 100352 100000 100000  50000
run_case_all_variants "C6_H8_q80384_longmidlow"     8  80384 150000 150000  50000
run_case_all_variants "C7_H10_q100352_longmidlow"  10 100352 150000 150000  50000

progress_newline
echo "Hotovo."
echo "Výsledky najdeš v: ${OUT_ROOT}"
echo "Summary spusť: ./summarize_chain_threshold_hardfloor_ablation_v1.sh ${OUT_ROOT}"
echo "Manifest: ${EXPECTED_MANIFEST}"
echo "Status: ${RUN_STATUS}"
