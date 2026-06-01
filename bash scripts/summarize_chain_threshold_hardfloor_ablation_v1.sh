#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ge 1 ]]; then
  OUT_ROOT="$1"
else
  LATEST_DIR="$(ls -dt batch_chain_hardfloor_ablation_* 2>/dev/null | head -1 || true)"
  if [[ -n "${LATEST_DIR}" ]]; then
    OUT_ROOT="${LATEST_DIR}"
  else
    echo "ERROR: Nebyla zadána vstupní složka a nebyla nalezena batch_chain_hardfloor_ablation_*" >&2
    exit 1
  fi
fi

SUMMARY_DIR="${OUT_ROOT}/_summary"
mkdir -p "${SUMMARY_DIR}"

echo "Použitá vstupní složka: ${OUT_ROOT}"
echo "Výstupní summary složka: ${SUMMARY_DIR}"
echo "Ablation: A0standard vs A20standard vs A0hardfloor"

python3 - "$OUT_ROOT" "$SUMMARY_DIR" <<'PY'
import csv
import re
import sys
import statistics as stats
from pathlib import Path
from collections import defaultdict, Counter

out_root = Path(sys.argv[1])
summary_dir = Path(sys.argv[2])

VARIANTS = ["A0standard", "A20standard", "A0hardfloor", "A20hardfloor"]

# ------------------------------------------------------------
# Helpers
# ------------------------------------------------------------
def detect_delimiter(path: Path):
    try:
        sample = path.read_text(encoding="utf-8", errors="ignore")[:4096]
    except FileNotFoundError:
        return ";"
    counts = {";": sample.count(";"), ",": sample.count(","), "\t": sample.count("\t")}
    return max(counts, key=counts.get) if max(counts.values()) > 0 else ";"

def read_csv_rows(path: Path):
    delim = detect_delimiter(path)
    with path.open("r", encoding="utf-8", errors="ignore", newline="") as f:
        reader = csv.DictReader(f, delimiter=delim)
        rows = list(reader)
        headers = reader.fieldnames or []
    return headers, rows

def read_run_info(case_dir: Path):
    info = {}
    p = case_dir / "run_info.txt"
    if p.exists():
        for line in p.read_text(encoding="utf-8", errors="ignore").splitlines():
            if "=" in line:
                k, v = line.split("=", 1)
                info[k.strip()] = v.strip()
    return info

def find_one(case_dir: Path, pattern: str):
    matches = sorted(case_dir.glob(pattern))
    return matches[0] if matches else None

def to_float(x):
    if x is None:
        return None
    s = str(x).strip().replace(",", ".")
    if s == "":
        return None
    try:
        return float(s)
    except ValueError:
        return None

def fmt(v):
    if v is None:
        return ""
    if abs(v - round(v)) < 1e-9:
        return str(int(round(v)))
    return f"{v:.6g}"

def mean(vals):
    vals = [v for v in vals if v is not None]
    return None if not vals else sum(vals) / len(vals)

def stdev(vals):
    vals = [v for v in vals if v is not None]
    return None if len(vals) < 2 else stats.stdev(vals)

def pct(new, old):
    if new is None or old is None or abs(old) < 1e-12:
        return None
    return ((new - old) / old) * 100.0

def delta(new, old):
    if new is None or old is None:
        return None
    return new - old

def reduction_pct(new, old):
    if new is None or old is None or abs(old) < 1e-12:
        return None
    return ((old - new) / old) * 100.0

def num_any(row, cols):
    for c in cols:
        if c in row:
            v = to_float(row.get(c))
            if v is not None:
                return v
    return None

def app_bits_received(row):
    bits = num_any(row, ["appDataBitsReceived", "appDataBitsRx", "rxBits", "receivedBits"])
    if bits is not None:
        return bits
    b = num_any(row, ["appDataBytesReceived", "appDataBytesRx", "rxBytes", "receivedBytes"])
    return None if b is None else b * 8.0

def app_bytes_received(row):
    return num_any(row, ["appDataBytesReceived", "appDataBytesRx", "rxBytes", "receivedBytes"])

def count_lines(path: Path):
    if not path.exists():
        return 0
    return sum(1 for _ in path.open("r", encoding="utf-8", errors="ignore"))

def grep_count(path: Path, pattern: str):
    if not path or not path.exists():
        return 0
    rx = re.compile(pattern)
    with path.open("r", encoding="utf-8", errors="ignore") as f:
        return sum(1 for line in f if rx.search(line))

def case_group_from_test(test_name):
    return re.sub(r"_seed-?\d+_run-?\d+$", "", str(test_name))

def flow_role(flow_name: str):
    s = str(flow_name).lower()
    if "near" in s:
        return "near"
    if "mid" in s:
        return "mid"
    if "far" in s:
        return "far"
    return "unknown"

def flow_sort_key(flow_name: str):
    role = flow_role(flow_name)
    order = {"near": 0, "mid": 1, "far": 2, "unknown": 99}
    return (order.get(role, 99), str(flow_name))

def write_csv(path: Path, rows, headers):
    with path.open("w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fieldnames=headers, delimiter=";")
        w.writeheader()
        for r in rows:
            w.writerow({h: r.get(h, "") for h in headers})

def write_union_csv(path: Path, rows, base_headers):
    keys = set()
    for r in rows:
        keys.update(r.keys())
    headers = base_headers + sorted(k for k in keys if k not in base_headers)
    write_csv(path, rows, headers)

# ------------------------------------------------------------
# Load outputs
# ------------------------------------------------------------
run_rows_all = []
per_rows_all = []
buf_rows_all = []
case_dirs = sorted([p for p in out_root.glob("*/A*") if p.is_dir()])

for case_dir in case_dirs:
    test_name = case_dir.parent.name
    variant = case_dir.name
    info = read_run_info(case_dir)
    case_group = info.get("case_group", case_group_from_test(test_name))
    ns3_scenario = info.get("ns3Scenario", "")

    meta = {
        "case_group": case_group,
        "test_name": test_name,
        "variant": variant,
        "ns3Scenario": ns3_scenario,
        "case_dir": str(case_dir),
        "standardQThr": info.get("standardQThr", ""),
        "qThr": info.get("qThr", ""),
        "hardFloorQThr": info.get("hardFloorQThr", ""),
        "chainHops": info.get("chainHops", ""),
        "appRateToN6": info.get("appRateToN6", ""),
        "appRateToN8": info.get("appRateToN8", ""),
        "appRateToN10": info.get("appRateToN10", ""),
        "seed": info.get("seed", ""),
        "rngRun": info.get("rngRun", ""),
    }

    run_csv = find_one(case_dir, "run_summary_sc-*.csv")
    per_csv = find_one(case_dir, "per_app_summary_sc-*.csv")
    buf_csv = find_one(case_dir, "buffers_aggregate_summary_sc-*.csv")

    if run_csv:
        headers, rows = read_csv_rows(run_csv)
        for row in rows:
            rr = dict(row)
            rr.update(meta)
            rr["source_file"] = run_csv.name
            run_rows_all.append(rr)
    if per_csv:
        headers, rows = read_csv_rows(per_csv)
        for row in rows:
            rr = dict(row)
            rr.update(meta)
            rr["source_file"] = per_csv.name
            per_rows_all.append(rr)
    if buf_csv:
        headers, rows = read_csv_rows(buf_csv)
        for row in rows:
            rr = dict(row)
            rr.update(meta)
            rr["source_file"] = buf_csv.name
            buf_rows_all.append(rr)

write_union_csv(summary_dir / "run_level_all.csv", run_rows_all, ["case_group", "test_name", "variant", "ns3Scenario", "case_dir", "source_file"])
write_union_csv(summary_dir / "per_flow_all.csv", per_rows_all, ["case_group", "test_name", "variant", "ns3Scenario", "case_dir", "source_file"])
write_union_csv(summary_dir / "buffers_all.csv", buf_rows_all, ["case_group", "test_name", "variant", "ns3Scenario", "case_dir", "source_file"])

candidate_app_cols = ["flowLabel", "flow_label", "appName", "app_name", "flowName", "flow_name", "label", "name", "app", "flow"]
all_per_headers = set()
for r in per_rows_all:
    all_per_headers.update(r.keys())
app_col = next((c for c in candidate_app_cols if c in all_per_headers), None)

# ------------------------------------------------------------
# Variant totals
# ------------------------------------------------------------
per_group = defaultdict(list)
for r in per_rows_all:
    per_group[(r["case_group"], r["test_name"], r["variant"])].append(r)

totals = []
for (case_group, test_name, variant), rows in sorted(per_group.items()):
    total_served = sum((to_float(r.get("servedKeyBits")) or 0.0) for r in rows)
    total_relay_borrowed = sum((to_float(r.get("relayBorrowedBits")) or 0.0) for r in rows)
    total_borrow_events = sum((to_float(r.get("borrowEventsCount")) or 0.0) for r in rows)
    total_app_bits = sum((app_bits_received(r) or 0.0) for r in rows)
    total_app_bytes = sum((app_bytes_received(r) or 0.0) for r in rows)
    total_packets = sum((num_any(r, ["appDataPacketsReceived", "rxPackets", "receivedPackets"]) or 0.0) for r in rows)
    first = rows[0] if rows else {}
    totals.append({
        "case_group": case_group,
        "test_name": test_name,
        "variant": variant,
        "flowCount": str(len(rows)),
        "chainHops": first.get("chainHops", ""),
        "standardQThr": first.get("standardQThr", ""),
        "qThr": first.get("qThr", ""),
        "hardFloorQThr": first.get("hardFloorQThr", ""),
        "totalServedKeyBits": fmt(total_served),
        "totalAppDataBitsReceived": fmt(total_app_bits),
        "totalAppDataBytesReceived": fmt(total_app_bytes),
        "totalAppDataPacketsReceived": fmt(total_packets),
        "totalRelayBorrowedBits": fmt(total_relay_borrowed),
        "totalBorrowEventsCount": fmt(total_borrow_events),
    })

write_csv(summary_dir / "hardfloor_variant_totals_by_run.csv", totals,
          ["case_group", "test_name", "variant", "flowCount", "chainHops", "standardQThr", "qThr", "hardFloorQThr",
           "totalServedKeyBits", "totalAppDataBitsReceived", "totalAppDataBytesReceived", "totalAppDataPacketsReceived", "totalRelayBorrowedBits", "totalBorrowEventsCount"])

# ------------------------------------------------------------
# Run-level pivot/ablation comparison
# ------------------------------------------------------------
run_by_key = defaultdict(dict)
for r in run_rows_all:
    run_by_key[(r["case_group"], r["test_name"])][r["variant"]] = r

total_by_key = defaultdict(dict)
for r in totals:
    total_by_key[(r["case_group"], r["test_name"])][r["variant"]] = r

run_metrics = ["appAvailabilityMin", "appAvailabilityJain", "appBlockedRatioMean", "goodputBps"]
total_metrics = ["totalServedKeyBits", "totalAppDataBitsReceived", "totalRelayBorrowedBits", "totalBorrowEventsCount"]

compare_rows = []
for key in sorted(set(total_by_key) | set(run_by_key)):
    case_group, test_name = key
    out = {"case_group": case_group, "test_name": test_name}
    totals_map = total_by_key.get(key, {})
    runs_map = run_by_key.get(key, {})
    for v in VARIANTS:
        tr = totals_map.get(v, {})
        rr = runs_map.get(v, {})
        for m in total_metrics:
            out[f"{m}_{v}"] = tr.get(m, "")
        for m in run_metrics:
            out[f"{m}_{v}"] = rr.get(m, "")

    def tv(metric, variant):
        return to_float(out.get(f"{metric}_{variant}"))

    for m in total_metrics + run_metrics:
        out[f"{m}_gainPct_A20standard_vs_A0standard"] = fmt(pct(tv(m, "A20standard"), tv(m, "A0standard")))
        out[f"{m}_gainPct_A0hardfloor_vs_A0standard"] = fmt(pct(tv(m, "A0hardfloor"), tv(m, "A0standard")))
        out[f"{m}_gainPct_A20standard_vs_A0hardfloor"] = fmt(pct(tv(m, "A20standard"), tv(m, "A0hardfloor")))
        out[f"{m}_delta_A20standard_minus_A0standard"] = fmt(delta(tv(m, "A20standard"), tv(m, "A0standard")))
        out[f"{m}_delta_A0hardfloor_minus_A0standard"] = fmt(delta(tv(m, "A0hardfloor"), tv(m, "A0standard")))
        out[f"{m}_delta_A20standard_minus_A0hardfloor"] = fmt(delta(tv(m, "A20standard"), tv(m, "A0hardfloor")))

    compare_rows.append(out)

compare_headers = ["case_group", "test_name"]
for v in VARIANTS:
    for m in total_metrics + run_metrics:
        compare_headers.append(f"{m}_{v}")
for m in total_metrics + run_metrics:
    compare_headers += [
        f"{m}_gainPct_A20standard_vs_A0standard",
        f"{m}_gainPct_A0hardfloor_vs_A0standard",
        f"{m}_gainPct_A20standard_vs_A0hardfloor",
        f"{m}_delta_A20standard_minus_A0standard",
        f"{m}_delta_A0hardfloor_minus_A0standard",
        f"{m}_delta_A20standard_minus_A0hardfloor",
    ]
write_csv(summary_dir / "hardfloor_ablation_compare_by_run.csv", compare_rows, compare_headers)

# Mean by case
by_case = defaultdict(list)
for r in compare_rows:
    by_case[r["case_group"]].append(r)

mean_rows = []
mean_num_cols = [h for h in compare_headers if h not in ("case_group", "test_name")]
for case, items in sorted(by_case.items()):
    out = {"case_group": case, "n_runs": str(len(items))}
    for c in mean_num_cols:
        vals = [to_float(r.get(c)) for r in items]
        valid = [v for v in vals if v is not None]
        out[c + "_mean"] = fmt(mean(valid))
        out[c + "_stdev"] = fmt(stdev(valid)) if len(valid) >= 2 else ""
        out[c + "_min"] = fmt(min(valid)) if valid else ""
        out[c + "_max"] = fmt(max(valid)) if valid else ""
    mean_rows.append(out)

mean_headers = ["case_group", "n_runs"]
for c in mean_num_cols:
    mean_headers += [c + "_mean", c + "_stdev", c + "_min", c + "_max"]
write_csv(summary_dir / "hardfloor_ablation_mean_by_case.csv", mean_rows, mean_headers)

# ------------------------------------------------------------
# Per-flow comparison
# ------------------------------------------------------------
per_flow_rows = []
if app_col:
    grp = defaultdict(dict)
    for r in per_rows_all:
        flow = str(r.get(app_col, "")).strip()
        grp[(r["case_group"], r["test_name"], flow)][r["variant"]] = r

    for (case_group, test_name, flow), mp in sorted(grp.items(), key=lambda x: (x[0][0], x[0][1], flow_sort_key(x[0][2]))):
        out = {"case_group": case_group, "test_name": test_name, "flow": flow, "flowRole": flow_role(flow)}
        for v in VARIANTS:
            r = mp.get(v, {})
            out[f"servedKeyBits_{v}"] = r.get("servedKeyBits", "")
            out[f"availability_{v}"] = r.get("availability", "")
            out[f"blockedRatio_{v}"] = r.get("blockedRatio", "")
            out[f"relayBorrowedBits_{v}"] = r.get("relayBorrowedBits", "")
            out[f"borrowEventsCount_{v}"] = r.get("borrowEventsCount", "")
            out[f"appDataBitsReceived_{v}"] = fmt(app_bits_received(r)) if r else ""

        def fv(metric, variant):
            return to_float(out.get(f"{metric}_{variant}"))

        for m in ["servedKeyBits", "availability", "blockedRatio", "appDataBitsReceived"]:
            out[f"{m}_gainPct_A20standard_vs_A0standard"] = fmt(pct(fv(m, "A20standard"), fv(m, "A0standard")))
            out[f"{m}_gainPct_A0hardfloor_vs_A0standard"] = fmt(pct(fv(m, "A0hardfloor"), fv(m, "A0standard")))
            out[f"{m}_gainPct_A20standard_vs_A0hardfloor"] = fmt(pct(fv(m, "A20standard"), fv(m, "A0hardfloor")))
            out[f"{m}_delta_A20standard_minus_A0standard"] = fmt(delta(fv(m, "A20standard"), fv(m, "A0standard")))
            out[f"{m}_delta_A0hardfloor_minus_A0standard"] = fmt(delta(fv(m, "A0hardfloor"), fv(m, "A0standard")))
            out[f"{m}_delta_A20standard_minus_A0hardfloor"] = fmt(delta(fv(m, "A20standard"), fv(m, "A0hardfloor")))
        per_flow_rows.append(out)

per_flow_headers = ["case_group", "test_name", "flow", "flowRole"]
for v in VARIANTS:
    for m in ["servedKeyBits", "availability", "blockedRatio", "relayBorrowedBits", "borrowEventsCount", "appDataBitsReceived"]:
        per_flow_headers.append(f"{m}_{v}")
for m in ["servedKeyBits", "availability", "blockedRatio", "appDataBitsReceived"]:
    per_flow_headers += [
        f"{m}_gainPct_A20standard_vs_A0standard",
        f"{m}_gainPct_A0hardfloor_vs_A0standard",
        f"{m}_gainPct_A20standard_vs_A0hardfloor",
        f"{m}_delta_A20standard_minus_A0standard",
        f"{m}_delta_A0hardfloor_minus_A0standard",
        f"{m}_delta_A20standard_minus_A0hardfloor",
    ]
write_csv(summary_dir / "hardfloor_per_flow_compare_by_run.csv", per_flow_rows, per_flow_headers)

# Mean per flow by case
pf_grp = defaultdict(list)
for r in per_flow_rows:
    pf_grp[(r["case_group"], r["flow"], r["flowRole"])].append(r)

pf_mean_rows = []
pf_num_cols = [h for h in per_flow_headers if h not in ("case_group", "test_name", "flow", "flowRole")]
for (case, flow, role), items in sorted(pf_grp.items(), key=lambda x: (x[0][0], flow_sort_key(x[0][1]))):
    out = {"case_group": case, "flow": flow, "flowRole": role, "n_runs": str(len(items))}
    for c in pf_num_cols:
        vals = [to_float(r.get(c)) for r in items]
        valid = [v for v in vals if v is not None]
        out[c + "_mean"] = fmt(mean(valid))
        out[c + "_stdev"] = fmt(stdev(valid)) if len(valid) >= 2 else ""
        out[c + "_min"] = fmt(min(valid)) if valid else ""
        out[c + "_max"] = fmt(max(valid)) if valid else ""
    pf_mean_rows.append(out)

pf_mean_headers = ["case_group", "flow", "flowRole", "n_runs"]
for c in pf_num_cols:
    pf_mean_headers += [c + "_mean", c + "_stdev", c + "_min", c + "_max"]
write_csv(summary_dir / "hardfloor_per_flow_mean_by_case.csv", pf_mean_rows, pf_mean_headers)

# ------------------------------------------------------------
# A20 safety summary
# ------------------------------------------------------------
safety_rows = []
for case_dir in sorted(out_root.glob("*/A20*")):
    if not case_dir.is_dir():
        continue
    full_logs = sorted(case_dir.glob("*_full.log"))
    full_log = full_logs[0] if full_logs else None
    info = read_run_info(case_dir)
    row = {
        "case_group": info.get("case_group", case_group_from_test(case_dir.parent.name)),
        "test_name": case_dir.parent.name,
        "variant": case_dir.name,
        "begin_count": str(count_lines(case_dir / "a20_begin.log")),
        "done_count": str(count_lines(case_dir / "a20_done.log")),
        "final_count": str(count_lines(case_dir / "a20_final.log")),
        "req_fail_count": str(count_lines(case_dir / "a20_req_fail.log")),
        "floor_breach_count": str(count_lines(case_dir / "a20_floor_breach.log") if (case_dir / "a20_floor_breach.log").exists() else (grep_count(full_log, r"A20-FLOOR-BREACH") if full_log else 0)),
        "hard_floor_guard_count": str(count_lines(case_dir / "a20_hard_floor_guard.log") if (case_dir / "a20_hard_floor_guard.log").exists() else (grep_count(full_log, r"A20-HARD-FLOOR") if full_log else 0)),
        "qbuf_serve_block_count": str(count_lines(case_dir / "a20_qbuf_serve_block.log") if (case_dir / "a20_qbuf_serve_block.log").exists() else (grep_count(full_log, r"A20-QBUF-SERVE-BLOCK") if full_log else 0)),
        "cap_violation_count": str(grep_count(case_dir / "a20_final.log", r"committedBits=([2-9][0-9]{4}|1[1-9][0-9]{4}|[2-9][0-9]{5,})") + grep_count(case_dir / "a20_owner_assist_commit.log", r"committedBits=([2-9][0-9]{4}|1[1-9][0-9]{4}|[2-9][0-9]{5,})")),
        "propagated_zero_count": str(grep_count(case_dir / "a20_owner_assist_req.log", r"propagatedRemainingBits=0")),
        "case_dir": str(case_dir),
    }
    safety_rows.append(row)

write_csv(summary_dir / "a20_safety_summary.csv", safety_rows,
          ["case_group", "test_name", "variant", "begin_count", "done_count", "final_count", "req_fail_count", "floor_breach_count", "hard_floor_guard_count", "qbuf_serve_block_count", "cap_violation_count", "propagated_zero_count", "case_dir"])

# Safety mean by case
sgrp = defaultdict(list)
for r in safety_rows:
    sgrp[(r["case_group"], r["variant"])].append(r)

smean_rows = []
for (case, variant), items in sorted(sgrp.items()):
    out = {"case_group": case, "variant": variant, "n_runs": str(len(items))}
    for c in ["begin_count", "done_count", "final_count", "req_fail_count", "floor_breach_count", "hard_floor_guard_count", "qbuf_serve_block_count", "cap_violation_count", "propagated_zero_count"]:
        vals = [to_float(r.get(c)) for r in items]
        valid = [v for v in vals if v is not None]
        out[c + "_sum"] = fmt(sum(valid)) if valid else "0"
        out[c + "_max"] = fmt(max(valid)) if valid else "0"
    smean_rows.append(out)

write_csv(summary_dir / "a20_safety_mean_by_case.csv", smean_rows,
          ["case_group", "variant", "n_runs", "begin_count_sum", "begin_count_max", "done_count_sum", "done_count_max", "final_count_sum", "final_count_max", "req_fail_count_sum", "req_fail_count_max", "floor_breach_count_sum", "floor_breach_count_max", "hard_floor_guard_count_sum", "hard_floor_guard_count_max", "qbuf_serve_block_count_sum", "qbuf_serve_block_count_max", "cap_violation_count_sum", "cap_violation_count_max", "propagated_zero_count_sum", "propagated_zero_count_max"])

# ------------------------------------------------------------
# Terminal summary
# ------------------------------------------------------------
print("\n============================================================")
print("Souhrn vytvořen")
print("============================================================")
print(f"Výstupní složka: {summary_dir}")
print(f"run_level_all.csv                         : {len(run_rows_all)} řádků")
print(f"per_flow_all.csv                          : {len(per_rows_all)} řádků")
print(f"buffers_all.csv                           : {len(buf_rows_all)} řádků")
print(f"hardfloor_variant_totals_by_run.csv       : {len(totals)} řádků")
print(f"hardfloor_ablation_compare_by_run.csv     : {len(compare_rows)} řádků")
print(f"hardfloor_ablation_mean_by_case.csv       : {len(mean_rows)} řádků")
print(f"hardfloor_per_flow_compare_by_run.csv     : {len(per_flow_rows)} řádků")
print(f"hardfloor_per_flow_mean_by_case.csv       : {len(pf_mean_rows)} řádků")
print(f"a20_safety_summary.csv                    : {len(safety_rows)} řádků")
print(f"a20_safety_mean_by_case.csv               : {len(smean_rows)} řádků")
print(f"detekovaný flow sloupec                   : {app_col if app_col else 'nenalezen'}")

print("\nHard-floor ablation quick view:")
for r in compare_rows:
    print(
        f"  {r['test_name']}: "
        f"A20std_vs_A0std servedGain={r.get('totalServedKeyBits_gainPct_A20standard_vs_A0standard','')}%, "
        f"A0hardfloor_vs_A0std servedGain={r.get('totalServedKeyBits_gainPct_A0hardfloor_vs_A0standard','')}%, "
        f"A20std_vs_A0hardfloor servedGain={r.get('totalServedKeyBits_gainPct_A20standard_vs_A0hardfloor','')}%, "
        f"minAvail deltas: A20std-A0std={r.get('appAvailabilityMin_delta_A20standard_minus_A0standard','')}, "
        f"A0hardfloor-A0std={r.get('appAvailabilityMin_delta_A0hardfloor_minus_A0standard','')}"
    )

print("\nA20 safety summary:")
for r in safety_rows:
    print(
        f"  {r['test_name']} / {r['variant']}: "
        f"begin={r['begin_count']}, done={r['done_count']}, final={r['final_count']}, "
        f"reqFail={r['req_fail_count']}, floorBreach={r['floor_breach_count']}, "
        f"capViolation={r['cap_violation_count']}, propagatedZero={r['propagated_zero_count']}"
    )
print("============================================================\n")
PY
