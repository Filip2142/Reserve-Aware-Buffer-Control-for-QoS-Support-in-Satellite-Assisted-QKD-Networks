#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ge 1 ]]; then
  OUT_ROOT="$1"
else
  LATEST_DIR="$(ls -dt batch_secoqc_hybrid_keyfetchsweep_* batch_secoqc_static_keyfetchsweep_* batch_runs_* 2>/dev/null | head -1 || true)"
  if [[ -n "${LATEST_DIR}" ]]; then
    OUT_ROOT="${LATEST_DIR}"
  else
    OUT_ROOT="batch_runs"
  fi
fi

SUMMARY_DIR="${OUT_ROOT}/_summary"
SCEN_BASE="A0"
SCEN_TEST="A20"

mkdir -p "${SUMMARY_DIR}"

echo "Použitá vstupní složka: ${OUT_ROOT}"
echo "Výstupní summary složka: ${SUMMARY_DIR}"
echo "Porovnání: ${SCEN_BASE} vs ${SCEN_TEST}"

python3 - "$OUT_ROOT" "$SUMMARY_DIR" "$SCEN_BASE" "$SCEN_TEST" <<'PY'
import csv
import re
import sys
from pathlib import Path
from collections import defaultdict

out_root = Path(sys.argv[1])
summary_dir = Path(sys.argv[2])
SCEN_BASE = sys.argv[3]
SCEN_TEST = sys.argv[4]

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

def to_int_like(x):
    v = to_float(x)
    return None if v is None else int(round(v))

def fmt_num(v):
    if v is None:
        return ""
    if abs(v - round(v)) < 1e-9:
        return str(int(round(v)))
    return f"{v:.12g}"

def fmt_delta(new, old):
    if new is None or old is None:
        return ""
    return fmt_num(new - old)

def fmt_pct_delta(new, old):
    if new is None or old is None or abs(old) < 1e-12:
        return ""
    return f"{((new - old) / old) * 100.0:.6g}"

def fmt_reduction_pct(new, old):
    """Percent improvement for metrics where lower is better, e.g. blockedRatio."""
    if new is None or old is None or abs(old) < 1e-12:
        return ""
    return f"{((old - new) / old) * 100.0:.6g}"

def flow_role(flow_name: str):
    name = str(flow_name).lower()
    if "near" in name:
        return "near"
    if "mid" in name:
        return "mid"
    if "far" in name:
        return "far"
    return "unknown"

def direction_text(delta):
    if delta is None:
        return ""
    if delta > 0:
        return "zlepšil"
    if delta < 0:
        return "zhoršil"
    return "beze změny"

def num(row, col):
    return to_float(row.get(col))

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

def write_csv(path: Path, rows, headers):
    with path.open("w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=headers, delimiter=";")
        writer.writeheader()
        for row in rows:
            writer.writerow({h: row.get(h, "") for h in headers})

def write_union_csv(path: Path, rows, headers_union):
    base = ["test_name", "scenario", "case_dir", "source_file"]
    headers = base + sorted([h for h in headers_union if h not in base])
    write_csv(path, rows, headers)

def count_lines(path: Path):
    if not path.exists():
        return 0
    with path.open("r", encoding="utf-8", errors="ignore") as f:
        return sum(1 for _ in f)

def grep_count(path: Path, pattern: str):
    if not path.exists():
        return 0
    rx = re.compile(pattern)
    with path.open("r", encoding="utf-8", errors="ignore") as f:
        return sum(1 for line in f if rx.search(line))

def read_run_info(case_dir: Path):
    info_path = case_dir / "run_info.txt"
    out = {}
    if not info_path.exists():
        return out
    with info_path.open("r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            line = line.strip()
            if "=" in line:
                k, v = line.split("=", 1)
                out[k.strip()] = v.strip()
    return out

def cap_from_case_dir(case_dir: Path):
    info = read_run_info(case_dir)
    cap = to_int_like(info.get("relayBorrowBatchCapBits"))
    if cap is not None:
        return cap
    m = re.search(r"_cap(\d+)(?:_|$)", case_dir.parent.name)
    return int(m.group(1)) if m else 10240

def key_fetch_from_case_dir(case_dir: Path):
    info = read_run_info(case_dir)
    val = to_int_like(info.get("NumberOfKeyToFetchFromKMS"))
    if val is not None:
        return val
    m = re.search(r"_fetch(\d+)(?:_|$)", case_dir.parent.name)
    return int(m.group(1)) if m else 3

def trigger_band_from_case_dir(case_dir: Path):
    info = read_run_info(case_dir)
    val = to_int_like(info.get("relayBorrowTriggerBandBits"))
    if val is not None:
        return val
    m = re.search(r"_band(\d+)(?:_|$)", case_dir.parent.name)
    return int(m.group(1)) if m else 30720

def cap_violation_count(path: Path, cap_bits: int):
    if not path.exists():
        return 0
    rx = re.compile(r"committedBits=([0-9]+)")
    cnt = 0
    with path.open("r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            for m in rx.finditer(line):
                if int(m.group(1)) > cap_bits:
                    cnt += 1
    return cnt

def flow_priority(flow_name: str):
    role = flow_role(flow_name)
    if role == "near":
        return 1.0
    if role == "mid":
        return 2.0
    if role == "far":
        return 3.0
    return 1.0

def flow_sort_key(flow_name: str):
    order = {
        "chain_near": 0, "chain_mid": 1, "chain_far": 2,
        "leo_near": 0, "leo_mid": 1, "leo_far": 2,
    }
    return (order.get(flow_name, 999), flow_name)

# ------------------------------------------------------------
# Load CSV files from case dirs
# ------------------------------------------------------------
run_rows_all = []
per_rows_all = []
buf_rows_all = []
run_headers_union = set()
per_headers_union = set()
buf_headers_union = set()

case_dirs = sorted([p for p in out_root.glob("*/A*") if p.is_dir()])

for case_dir in case_dirs:
    test_name = case_dir.parent.name
    scenario = case_dir.name

    run_csv = find_one(case_dir, "run_summary_sc-*.csv")
    per_csv = find_one(case_dir, "per_app_summary_sc-*.csv")
    buf_csv = find_one(case_dir, "buffers_aggregate_summary_sc-*.csv")

    if run_csv:
        headers, rows = read_csv_rows(run_csv)
        run_headers_union.update(headers)
        for row in rows:
            row = dict(row)
            row.update({"test_name": test_name, "scenario": scenario, "case_dir": str(case_dir), "source_file": run_csv.name})
            run_rows_all.append(row)

    if per_csv:
        headers, rows = read_csv_rows(per_csv)
        per_headers_union.update(headers)
        for row in rows:
            row = dict(row)
            row.update({"test_name": test_name, "scenario": scenario, "case_dir": str(case_dir), "source_file": per_csv.name})
            per_rows_all.append(row)

    if buf_csv:
        headers, rows = read_csv_rows(buf_csv)
        buf_headers_union.update(headers)
        for row in rows:
            row = dict(row)
            row.update({"test_name": test_name, "scenario": scenario, "case_dir": str(case_dir), "source_file": buf_csv.name})
            buf_rows_all.append(row)

write_union_csv(summary_dir / "run_level_all.csv", run_rows_all, run_headers_union)
write_union_csv(summary_dir / "per_flow_all.csv", per_rows_all, per_headers_union)
write_union_csv(summary_dir / "buffers_all.csv", buf_rows_all, buf_headers_union)

# ------------------------------------------------------------
# Detect flow label column
# ------------------------------------------------------------
candidate_app_cols = [
    "flowLabel", "flow_label", "appName", "app_name", "flowName", "flow_name",
    "label", "name", "app", "flow"
]
app_col = next((c for c in candidate_app_cols if c in per_headers_union), None)

# ------------------------------------------------------------
# Topology totals by scenario
# ------------------------------------------------------------
per_group = defaultdict(list)
for row in per_rows_all:
    per_group[(row["test_name"], row["scenario"])].append(row)

topology_totals_rows = []
for (test_name, scenario), rows in sorted(per_group.items()):
    total_served = 0.0
    total_app_bytes = 0.0
    total_app_bits = 0.0
    total_relay_borrowed = 0.0
    total_borrow_events = 0.0
    total_packets = 0.0
    seen = defaultdict(bool)

    for r in rows:
        v = num(r, "servedKeyBits")
        if v is not None:
            total_served += v; seen["served"] = True
        b = app_bytes_received(r)
        if b is not None:
            total_app_bytes += b; seen["bytes"] = True
        bits = app_bits_received(r)
        if bits is not None:
            total_app_bits += bits; seen["bits"] = True
        rb = num(r, "relayBorrowedBits")
        if rb is not None:
            total_relay_borrowed += rb; seen["borrowed"] = True
        ev = num(r, "borrowEventsCount")
        if ev is not None:
            total_borrow_events += ev; seen["events"] = True
        pk = num_any(r, ["appDataPacketsReceived", "rxPackets", "receivedPackets"])
        if pk is not None:
            total_packets += pk; seen["packets"] = True

    topology_totals_rows.append({
        "test_name": test_name,
        "scenario": scenario,
        "flowCount": str(len(rows)),
        "totalServedKeyBits": fmt_num(total_served) if seen["served"] else "",
        "totalAppDataBytesReceived": fmt_num(total_app_bytes) if seen["bytes"] else "",
        "totalAppDataBitsReceived": fmt_num(total_app_bits) if seen["bits"] else "",
        "totalAppDataPacketsReceived": fmt_num(total_packets) if seen["packets"] else "",
        "totalRelayBorrowedBits": fmt_num(total_relay_borrowed) if seen["borrowed"] else "",
        "totalBorrowEventsCount": fmt_num(total_borrow_events) if seen["events"] else "",
    })

topology_totals_headers = [
    "test_name", "scenario", "flowCount", "totalServedKeyBits",
    "totalAppDataBytesReceived", "totalAppDataBitsReceived", "totalAppDataPacketsReceived",
    "totalRelayBorrowedBits", "totalBorrowEventsCount"
]
write_csv(summary_dir / "topology_totals_by_scenario.csv", topology_totals_rows, topology_totals_headers)

# ------------------------------------------------------------
# Topology total comparison A0 vs A20
# ------------------------------------------------------------
totals_by_test = defaultdict(dict)
for row in topology_totals_rows:
    totals_by_test[row["test_name"]][row["scenario"]] = row

total_metrics = [
    "totalServedKeyBits", "totalAppDataBytesReceived", "totalAppDataBitsReceived",
    "totalAppDataPacketsReceived", "totalRelayBorrowedBits", "totalBorrowEventsCount"
]

total_compare_rows = []
for test_name, scen_map in sorted(totals_by_test.items()):
    a0 = scen_map.get(SCEN_BASE)
    a20 = scen_map.get(SCEN_TEST)
    if not a0 or not a20:
        continue
    out = {"test_name": test_name, "flowCount": a20.get("flowCount", a0.get("flowCount", ""))}
    for m in total_metrics:
        a0v = to_float(a0.get(m)); a20v = to_float(a20.get(m))
        out[f"{m}_{SCEN_BASE}"] = a0.get(m, "")
        out[f"{m}_{SCEN_TEST}"] = a20.get(m, "")
        out[f"{m}_delta_{SCEN_TEST}_minus_{SCEN_BASE}"] = fmt_delta(a20v, a0v)
        out[f"{m}_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}"] = fmt_pct_delta(a20v, a0v)
    total_compare_rows.append(out)

total_compare_headers = ["test_name", "flowCount"]
for m in total_metrics:
    total_compare_headers += [
        f"{m}_{SCEN_BASE}", f"{m}_{SCEN_TEST}",
        f"{m}_delta_{SCEN_TEST}_minus_{SCEN_BASE}",
        f"{m}_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}",
    ]
write_csv(summary_dir / f"topology_total_bits_compare_{SCEN_BASE}_vs_{SCEN_TEST}.csv", total_compare_rows, total_compare_headers)

# ------------------------------------------------------------
# Run-level comparison
# ------------------------------------------------------------
run_by_test = defaultdict(dict)
for row in run_rows_all:
    run_by_test[row["test_name"]][row["scenario"]] = row

run_metrics = ["appAvailabilityMin", "appAvailabilityJain", "appBlockedRatioMean", "goodputBps"]
run_compare_rows = []
for test_name, scen_map in sorted(run_by_test.items()):
    a0 = scen_map.get(SCEN_BASE)
    a20 = scen_map.get(SCEN_TEST)
    if not a0 or not a20:
        continue
    out = {"test_name": test_name}
    for m in run_metrics:
        a0v = to_float(a0.get(m)); a20v = to_float(a20.get(m))
        out[f"{m}_{SCEN_BASE}"] = a0.get(m, "")
        out[f"{m}_{SCEN_TEST}"] = a20.get(m, "")
        out[f"{m}_delta_{SCEN_TEST}_minus_{SCEN_BASE}"] = fmt_delta(a20v, a0v)
        out[f"{m}_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}"] = fmt_pct_delta(a20v, a0v)

    total_row = next((r for r in total_compare_rows if r["test_name"] == test_name), None)
    if total_row:
        for m in ["totalServedKeyBits", "totalAppDataBitsReceived", "totalRelayBorrowedBits", "totalBorrowEventsCount"]:
            for suffix in [f"_{SCEN_BASE}", f"_{SCEN_TEST}", f"_delta_{SCEN_TEST}_minus_{SCEN_BASE}", f"_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}"]:
                out[f"{m}{suffix}"] = total_row.get(f"{m}{suffix}", "")
    run_compare_rows.append(out)

run_compare_headers = ["test_name"]
for m in run_metrics:
    run_compare_headers += [
        f"{m}_{SCEN_BASE}", f"{m}_{SCEN_TEST}",
        f"{m}_delta_{SCEN_TEST}_minus_{SCEN_BASE}", f"{m}_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}",
    ]
for m in ["totalServedKeyBits", "totalAppDataBitsReceived", "totalRelayBorrowedBits", "totalBorrowEventsCount"]:
    run_compare_headers += [
        f"{m}_{SCEN_BASE}", f"{m}_{SCEN_TEST}",
        f"{m}_delta_{SCEN_TEST}_minus_{SCEN_BASE}", f"{m}_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}",
    ]
write_csv(summary_dir / f"run_level_compare_{SCEN_BASE}_vs_{SCEN_TEST}.csv", run_compare_rows, run_compare_headers)

# ------------------------------------------------------------
# Per-flow raw values and comparison
# ------------------------------------------------------------
per_flow_values_rows = []
served_pivot_rows = []
per_compare_rows = []

if app_col is not None:
    metric_cols = [
        "servedKeyBits", "availability", "blockedRatio", "relayBorrowedBits",
        "borrowEventsCount", "appDataBytesReceived", "appDataBitsReceived"
    ]

    for row in sorted(per_rows_all, key=lambda r: (r.get("test_name", ""), flow_sort_key(str(r.get(app_col, "")).strip()), r.get("scenario", ""))):
        flow_name = str(row.get(app_col, "")).strip()
        out = {"test_name": row.get("test_name", ""), "scenario": row.get("scenario", ""), app_col: flow_name, "case_dir": row.get("case_dir", "")}
        for m in metric_cols:
            if m == "appDataBitsReceived":
                out[m] = fmt_num(app_bits_received(row))
            elif m == "appDataBytesReceived":
                out[m] = fmt_num(app_bytes_received(row))
            else:
                out[m] = row.get(m, "")
        per_flow_values_rows.append(out)

    write_csv(
        summary_dir / "per_flow_values_by_scenario.csv",
        per_flow_values_rows,
        ["test_name", "scenario", app_col] + metric_cols + ["case_dir"]
    )

    grouped = defaultdict(dict)
    for row in per_rows_all:
        flow_name = str(row.get(app_col, "")).strip()
        grouped[(row["test_name"], flow_name)][row["scenario"]] = row

    for (test_name, flow_name), scen_map in sorted(grouped.items(), key=lambda x: (x[0][0], flow_sort_key(x[0][1]))):
        a0 = scen_map.get(SCEN_BASE)
        a20 = scen_map.get(SCEN_TEST)
        if not a0 and not a20:
            continue

        out = {"test_name": test_name, app_col: flow_name}
        for scen, row in [(SCEN_BASE, a0), (SCEN_TEST, a20)]:
            out[f"servedKeyBits_{scen}"] = "" if row is None else row.get("servedKeyBits", "")
            out[f"availability_{scen}"] = "" if row is None else row.get("availability", "")
            out[f"blockedRatio_{scen}"] = "" if row is None else row.get("blockedRatio", "")
            out[f"relayBorrowedBits_{scen}"] = "" if row is None else row.get("relayBorrowedBits", "")
            out[f"borrowEventsCount_{scen}"] = "" if row is None else row.get("borrowEventsCount", "")
            out[f"appDataBitsReceived_{scen}"] = "" if row is None else fmt_num(app_bits_received(row))

        a0_served = to_float(out.get(f"servedKeyBits_{SCEN_BASE}"))
        a20_served = to_float(out.get(f"servedKeyBits_{SCEN_TEST}"))
        out[f"servedKeyBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}"] = fmt_delta(a20_served, a0_served)
        out[f"servedKeyBits_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}"] = fmt_pct_delta(a20_served, a0_served)
        out["servedDirection"] = direction_text(None if a0_served is None or a20_served is None else a20_served - a0_served)
        served_pivot_rows.append(out)

        if a0 and a20:
            cmp = {"test_name": test_name, app_col: flow_name}
            for m in ["servedKeyBits", "availability", "blockedRatio", "relayBorrowedBits", "borrowEventsCount"]:
                a0v = to_float(a0.get(m)); a20v = to_float(a20.get(m))
                cmp[f"{m}_{SCEN_BASE}"] = a0.get(m, "")
                cmp[f"{m}_{SCEN_TEST}"] = a20.get(m, "")
                cmp[f"{m}_delta_{SCEN_TEST}_minus_{SCEN_BASE}"] = fmt_delta(a20v, a0v)
                cmp[f"{m}_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}"] = fmt_pct_delta(a20v, a0v)
            cmp["servedDirection"] = out["servedDirection"]

            a0_bits = app_bits_received(a0); a20_bits = app_bits_received(a20)
            cmp[f"appDataBitsReceived_{SCEN_BASE}"] = fmt_num(a0_bits)
            cmp[f"appDataBitsReceived_{SCEN_TEST}"] = fmt_num(a20_bits)
            cmp[f"appDataBitsReceived_delta_{SCEN_TEST}_minus_{SCEN_BASE}"] = fmt_delta(a20_bits, a0_bits)
            cmp[f"appDataBitsReceived_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}"] = fmt_pct_delta(a20_bits, a0_bits)
            cmp["goodputDirection"] = direction_text(None if a0_bits is None or a20_bits is None else a20_bits - a0_bits)
            per_compare_rows.append(cmp)

    served_pivot_headers = [
        "test_name", app_col,
        f"servedKeyBits_{SCEN_BASE}", f"servedKeyBits_{SCEN_TEST}",
        f"servedKeyBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}", f"servedKeyBits_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}", "servedDirection",
        f"availability_{SCEN_BASE}", f"availability_{SCEN_TEST}",
        f"blockedRatio_{SCEN_BASE}", f"blockedRatio_{SCEN_TEST}",
        f"relayBorrowedBits_{SCEN_BASE}", f"relayBorrowedBits_{SCEN_TEST}",
        f"borrowEventsCount_{SCEN_BASE}", f"borrowEventsCount_{SCEN_TEST}",
        f"appDataBitsReceived_{SCEN_BASE}", f"appDataBitsReceived_{SCEN_TEST}",
    ]
    write_csv(summary_dir / "served_keys_by_flow_and_scenario.csv", served_pivot_rows, served_pivot_headers)

    per_compare_headers = [
        "test_name", app_col,
        f"servedKeyBits_{SCEN_BASE}", f"servedKeyBits_{SCEN_TEST}", f"servedKeyBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}", f"servedKeyBits_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}", "servedDirection",
        f"availability_{SCEN_BASE}", f"availability_{SCEN_TEST}", f"availability_delta_{SCEN_TEST}_minus_{SCEN_BASE}", f"availability_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}",
        f"blockedRatio_{SCEN_BASE}", f"blockedRatio_{SCEN_TEST}", f"blockedRatio_delta_{SCEN_TEST}_minus_{SCEN_BASE}", f"blockedRatio_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}",
        f"relayBorrowedBits_{SCEN_BASE}", f"relayBorrowedBits_{SCEN_TEST}", f"relayBorrowedBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}", f"relayBorrowedBits_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}",
        f"borrowEventsCount_{SCEN_BASE}", f"borrowEventsCount_{SCEN_TEST}", f"borrowEventsCount_delta_{SCEN_TEST}_minus_{SCEN_BASE}", f"borrowEventsCount_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}",
        f"appDataBitsReceived_{SCEN_BASE}", f"appDataBitsReceived_{SCEN_TEST}", f"appDataBitsReceived_delta_{SCEN_TEST}_minus_{SCEN_BASE}", f"appDataBitsReceived_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}", "goodputDirection",
    ]
    write_csv(summary_dir / f"per_flow_compare_{SCEN_BASE}_vs_{SCEN_TEST}.csv", per_compare_rows, per_compare_headers)
    write_csv(summary_dir / f"per_flow_compare_compact_{SCEN_BASE}_vs_{SCEN_TEST}.csv", per_compare_rows, per_compare_headers)
else:
    write_csv(summary_dir / "per_flow_values_by_scenario.csv", [], ["error"])
    write_csv(summary_dir / "served_keys_by_flow_and_scenario.csv", [], ["error"])

# ------------------------------------------------------------
# Per-flow QoS gain and targeted-flow summaries
# These outputs make the A20 effect clearer than aggregate +% only:
# - per_flow_qos_gain_summary.csv: relative per-flow gains/losses
# - targeted_qos_gain_summary.csv: which flow received/benefited most
# ------------------------------------------------------------
qos_gain_rows = []
target_gain_rows = []

if app_col is not None and per_compare_rows:
    for row in per_compare_rows:
        test_name = row.get("test_name", "")
        flow_name = row.get(app_col, "")

        served_a0 = to_float(row.get(f"servedKeyBits_{SCEN_BASE}"))
        served_a20 = to_float(row.get(f"servedKeyBits_{SCEN_TEST}"))
        avail_a0 = to_float(row.get(f"availability_{SCEN_BASE}"))
        avail_a20 = to_float(row.get(f"availability_{SCEN_TEST}"))
        blocked_a0 = to_float(row.get(f"blockedRatio_{SCEN_BASE}"))
        blocked_a20 = to_float(row.get(f"blockedRatio_{SCEN_TEST}"))
        appbits_a0 = to_float(row.get(f"appDataBitsReceived_{SCEN_BASE}"))
        appbits_a20 = to_float(row.get(f"appDataBitsReceived_{SCEN_TEST}"))
        borrowed_a20 = to_float(row.get(f"relayBorrowedBits_{SCEN_TEST}"))
        events_a20 = to_float(row.get(f"borrowEventsCount_{SCEN_TEST}"))

        served_delta = None if served_a0 is None or served_a20 is None else served_a20 - served_a0
        avail_delta = None if avail_a0 is None or avail_a20 is None else avail_a20 - avail_a0
        blocked_delta = None if blocked_a0 is None or blocked_a20 is None else blocked_a20 - blocked_a0
        appbits_delta = None if appbits_a0 is None or appbits_a20 is None else appbits_a20 - appbits_a0

        qos_gain_rows.append({
            "test_name": test_name,
            app_col: flow_name,
            "flowRole": flow_role(flow_name),
            f"servedKeyBits_{SCEN_BASE}": fmt_num(served_a0),
            f"servedKeyBits_{SCEN_TEST}": fmt_num(served_a20),
            f"servedKeyBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}": fmt_num(served_delta),
            "servedKeyBits_gainPct": fmt_pct_delta(served_a20, served_a0),
            f"availability_{SCEN_BASE}": fmt_num(avail_a0),
            f"availability_{SCEN_TEST}": fmt_num(avail_a20),
            f"availability_delta_{SCEN_TEST}_minus_{SCEN_BASE}": fmt_num(avail_delta),
            "availability_gainPct": fmt_pct_delta(avail_a20, avail_a0),
            f"blockedRatio_{SCEN_BASE}": fmt_num(blocked_a0),
            f"blockedRatio_{SCEN_TEST}": fmt_num(blocked_a20),
            f"blockedRatio_delta_{SCEN_TEST}_minus_{SCEN_BASE}": fmt_num(blocked_delta),
            "blockedRatio_reductionPct": fmt_reduction_pct(blocked_a20, blocked_a0),
            f"appDataBitsReceived_{SCEN_BASE}": fmt_num(appbits_a0),
            f"appDataBitsReceived_{SCEN_TEST}": fmt_num(appbits_a20),
            f"appDataBitsReceived_delta_{SCEN_TEST}_minus_{SCEN_BASE}": fmt_num(appbits_delta),
            "appDataBitsReceived_gainPct": fmt_pct_delta(appbits_a20, appbits_a0),
            f"relayBorrowedBits_{SCEN_TEST}": fmt_num(borrowed_a20),
            f"borrowEventsCount_{SCEN_TEST}": fmt_num(events_a20),
            "servedDirection": direction_text(served_delta),
            "appBitsDirection": direction_text(appbits_delta),
        })

    qos_gain_headers = [
        "test_name", app_col, "flowRole",
        f"servedKeyBits_{SCEN_BASE}", f"servedKeyBits_{SCEN_TEST}", f"servedKeyBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}", "servedKeyBits_gainPct",
        f"availability_{SCEN_BASE}", f"availability_{SCEN_TEST}", f"availability_delta_{SCEN_TEST}_minus_{SCEN_BASE}", "availability_gainPct",
        f"blockedRatio_{SCEN_BASE}", f"blockedRatio_{SCEN_TEST}", f"blockedRatio_delta_{SCEN_TEST}_minus_{SCEN_BASE}", "blockedRatio_reductionPct",
        f"appDataBitsReceived_{SCEN_BASE}", f"appDataBitsReceived_{SCEN_TEST}", f"appDataBitsReceived_delta_{SCEN_TEST}_minus_{SCEN_BASE}", "appDataBitsReceived_gainPct",
        f"relayBorrowedBits_{SCEN_TEST}", f"borrowEventsCount_{SCEN_TEST}",
        "servedDirection", "appBitsDirection",
    ]
    write_csv(summary_dir / "per_flow_qos_gain_summary.csv", qos_gain_rows, qos_gain_headers)

    by_test = defaultdict(list)
    for r in qos_gain_rows:
        by_test[r["test_name"]].append(r)

    for test_name, rows in sorted(by_test.items()):
        def val(r, c):
            return to_float(r.get(c))

        target_by_borrowed = max(rows, key=lambda r: val(r, f"relayBorrowedBits_{SCEN_TEST}") or 0.0)
        target_by_served_gain = max(
            rows,
            key=lambda r: val(r, f"servedKeyBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}")
            if val(r, f"servedKeyBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}") is not None else -1e30
        )
        target_by_appbits_gain = max(
            rows,
            key=lambda r: val(r, f"appDataBitsReceived_delta_{SCEN_TEST}_minus_{SCEN_BASE}")
            if val(r, f"appDataBitsReceived_delta_{SCEN_TEST}_minus_{SCEN_BASE}") is not None else -1e30
        )

        far_row = next((r for r in rows if r.get("flowRole") == "far"), None)
        mid_row = next((r for r in rows if r.get("flowRole") == "mid"), None)
        near_row = next((r for r in rows if r.get("flowRole") == "near"), None)

        def pick(r, c):
            return "" if r is None else r.get(c, "")

        target_gain_rows.append({
            "test_name": test_name,
            "targetByBorrowedFlow": target_by_borrowed.get(app_col, ""),
            "targetByBorrowedRole": target_by_borrowed.get("flowRole", ""),
            "targetBorrowedBits": target_by_borrowed.get(f"relayBorrowedBits_{SCEN_TEST}", ""),
            "targetBorrowEvents": target_by_borrowed.get(f"borrowEventsCount_{SCEN_TEST}", ""),
            "targetServedGainPct": target_by_borrowed.get("servedKeyBits_gainPct", ""),
            "targetAvailabilityDelta": target_by_borrowed.get(f"availability_delta_{SCEN_TEST}_minus_{SCEN_BASE}", ""),
            "targetBlockedReductionPct": target_by_borrowed.get("blockedRatio_reductionPct", ""),
            "targetAppBitsGainPct": target_by_borrowed.get("appDataBitsReceived_gainPct", ""),
            "maxServedGainFlow": target_by_served_gain.get(app_col, ""),
            "maxServedGainRole": target_by_served_gain.get("flowRole", ""),
            "maxServedGainPct": target_by_served_gain.get("servedKeyBits_gainPct", ""),
            "maxAppBitsGainFlow": target_by_appbits_gain.get(app_col, ""),
            "maxAppBitsGainRole": target_by_appbits_gain.get("flowRole", ""),
            "maxAppBitsGainPct": target_by_appbits_gain.get("appDataBitsReceived_gainPct", ""),
            "nearServedGainPct": pick(near_row, "servedKeyBits_gainPct"),
            "midServedGainPct": pick(mid_row, "servedKeyBits_gainPct"),
            "farServedGainPct": pick(far_row, "servedKeyBits_gainPct"),
            "nearAvailabilityDelta": pick(near_row, f"availability_delta_{SCEN_TEST}_minus_{SCEN_BASE}"),
            "midAvailabilityDelta": pick(mid_row, f"availability_delta_{SCEN_TEST}_minus_{SCEN_BASE}"),
            "farAvailabilityDelta": pick(far_row, f"availability_delta_{SCEN_TEST}_minus_{SCEN_BASE}"),
            "nearBorrowedBits": pick(near_row, f"relayBorrowedBits_{SCEN_TEST}"),
            "midBorrowedBits": pick(mid_row, f"relayBorrowedBits_{SCEN_TEST}"),
            "farBorrowedBits": pick(far_row, f"relayBorrowedBits_{SCEN_TEST}"),
        })

    target_gain_headers = [
        "test_name",
        "targetByBorrowedFlow", "targetByBorrowedRole", "targetBorrowedBits", "targetBorrowEvents",
        "targetServedGainPct", "targetAvailabilityDelta", "targetBlockedReductionPct", "targetAppBitsGainPct",
        "maxServedGainFlow", "maxServedGainRole", "maxServedGainPct",
        "maxAppBitsGainFlow", "maxAppBitsGainRole", "maxAppBitsGainPct",
        "nearServedGainPct", "midServedGainPct", "farServedGainPct",
        "nearAvailabilityDelta", "midAvailabilityDelta", "farAvailabilityDelta",
        "nearBorrowedBits", "midBorrowedBits", "farBorrowedBits",
    ]
    write_csv(summary_dir / "targeted_qos_gain_summary.csv", target_gain_rows, target_gain_headers)
else:
    write_csv(summary_dir / "per_flow_qos_gain_summary.csv", [], ["error"])
    write_csv(summary_dir / "targeted_qos_gain_summary.csv", [], ["error"])

# ------------------------------------------------------------
# A20 safety summary from logs
# ------------------------------------------------------------
safety_rows = []
for case_dir in sorted(out_root.glob("*/A20")):
    full_logs = sorted(case_dir.glob("*_full.log"))
    full_log = full_logs[0] if full_logs else None
    cap_bits = cap_from_case_dir(case_dir)
    key_fetch = key_fetch_from_case_dir(case_dir)
    trigger_band = trigger_band_from_case_dir(case_dir)
    row = {"test_name": case_dir.parent.name, "scenario": "A20", "case_dir": str(case_dir),
           "relayBorrowBatchCapBits": str(cap_bits),
           "relayBorrowTriggerBandBits": str(trigger_band),
           "NumberOfKeyToFetchFromKMS": str(key_fetch)}
    row["begin_count"] = str(count_lines(case_dir / "a20_begin.log"))
    row["done_count"] = str(count_lines(case_dir / "a20_done.log"))
    row["final_count"] = str(count_lines(case_dir / "a20_final.log"))
    row["req_fail_count"] = str(count_lines(case_dir / "a20_req_fail.log"))
    row["floor_breach_count"] = str(count_lines(case_dir / "a20_floor_breach.log") if (case_dir / "a20_floor_breach.log").exists() else (grep_count(full_log, r"A20-FLOOR-BREACH") if full_log else 0))
    row["hard_floor_guard_count"] = str(count_lines(case_dir / "a20_hard_floor_guard.log") if (case_dir / "a20_hard_floor_guard.log").exists() else (grep_count(full_log, r"A20-HARD-FLOOR") if full_log else 0))
    row["qbuf_serve_block_count"] = str(count_lines(case_dir / "a20_qbuf_serve_block.log") if (case_dir / "a20_qbuf_serve_block.log").exists() else (grep_count(full_log, r"A20-QBUF-SERVE-BLOCK") if full_log else 0))
    row["cap_violation_count"] = str(
        cap_violation_count(case_dir / "a20_final.log", cap_bits)
        + cap_violation_count(case_dir / "a20_owner_assist_commit.log", cap_bits)
    )
    row["propagated_zero_count"] = str(grep_count(case_dir / "a20_owner_assist_req.log", r"propagatedRemainingBits=0"))
    safety_rows.append(row)

safety_headers = [
    "test_name", "scenario", "relayBorrowBatchCapBits", "relayBorrowTriggerBandBits", "NumberOfKeyToFetchFromKMS",
    "begin_count", "done_count", "final_count", "req_fail_count",
    "floor_breach_count", "hard_floor_guard_count", "qbuf_serve_block_count",
    "cap_violation_count", "propagated_zero_count", "case_dir"
]
write_csv(summary_dir / "a20_safety_summary.csv", safety_rows, safety_headers)

# ------------------------------------------------------------
# Safety-constrained improvement summary
# This combines aggregate gains, targeted-flow gain, and safety counters.
# It is useful directly for dissertation tables.
# ------------------------------------------------------------
safety_by_test = {r["test_name"]: r for r in safety_rows}
target_by_test = {r["test_name"]: r for r in target_gain_rows}
total_by_test = {r["test_name"]: r for r in total_compare_rows}

safety_constrained_rows = []
for test_name in sorted(set(total_by_test) | set(target_by_test) | set(safety_by_test)):
    total = total_by_test.get(test_name, {})
    target = target_by_test.get(test_name, {})
    safety = safety_by_test.get(test_name, {})
    safety_constrained_rows.append({
        "test_name": test_name,
        "totalServedKeyBitsGainPct": total.get(f"totalServedKeyBits_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}", ""),
        "totalAppDataBitsGainPct": total.get(f"totalAppDataBitsReceived_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}", ""),
        "totalRelayBorrowedBits_A20": total.get(f"totalRelayBorrowedBits_{SCEN_TEST}", ""),
        "totalBorrowEvents_A20": total.get(f"totalBorrowEventsCount_{SCEN_TEST}", ""),
        "relayBorrowBatchCapBits": safety.get("relayBorrowBatchCapBits", ""),
        "relayBorrowTriggerBandBits": safety.get("relayBorrowTriggerBandBits", ""),
        "NumberOfKeyToFetchFromKMS": safety.get("NumberOfKeyToFetchFromKMS", ""),
        "targetByBorrowedFlow": target.get("targetByBorrowedFlow", ""),
        "targetByBorrowedRole": target.get("targetByBorrowedRole", ""),
        "targetServedGainPct": target.get("targetServedGainPct", ""),
        "targetAvailabilityDelta": target.get("targetAvailabilityDelta", ""),
        "targetBlockedReductionPct": target.get("targetBlockedReductionPct", ""),
        "targetAppBitsGainPct": target.get("targetAppBitsGainPct", ""),
        "farServedGainPct": target.get("farServedGainPct", ""),
        "farAvailabilityDelta": target.get("farAvailabilityDelta", ""),
        "begin_count": safety.get("begin_count", ""),
        "done_count": safety.get("done_count", ""),
        "final_count": safety.get("final_count", ""),
        "req_fail_count": safety.get("req_fail_count", ""),
        "floor_breach_count": safety.get("floor_breach_count", ""),
        "cap_violation_count": safety.get("cap_violation_count", ""),
        "propagated_zero_count": safety.get("propagated_zero_count", ""),
    })

safety_constrained_headers = [
    "test_name",
    "totalServedKeyBitsGainPct", "totalAppDataBitsGainPct",
    "totalRelayBorrowedBits_A20", "totalBorrowEvents_A20",
    "relayBorrowBatchCapBits", "relayBorrowTriggerBandBits", "NumberOfKeyToFetchFromKMS",
    "targetByBorrowedFlow", "targetByBorrowedRole",
    "targetServedGainPct", "targetAvailabilityDelta", "targetBlockedReductionPct", "targetAppBitsGainPct",
    "farServedGainPct", "farAvailabilityDelta",
    "begin_count", "done_count", "final_count", "req_fail_count",
    "floor_breach_count", "cap_violation_count", "propagated_zero_count",
]
write_csv(summary_dir / "safety_constrained_improvement_summary.csv", safety_constrained_rows, safety_constrained_headers)

# ------------------------------------------------------------
# Terminal summary
# ------------------------------------------------------------
print("\n============================================================")
print("Souhrn vytvořen")
print("============================================================")
print(f"Výstupní složka: {summary_dir}")
print(f"run_level_all.csv                                      : {len(run_rows_all)} řádků")
print(f"per_flow_all.csv                                       : {len(per_rows_all)} řádků")
print(f"buffers_all.csv                                        : {len(buf_rows_all)} řádků")
print(f"run_level_compare_{SCEN_BASE}_vs_{SCEN_TEST}.csv       : {len(run_compare_rows)} řádků")
print(f"per_flow_compare_{SCEN_BASE}_vs_{SCEN_TEST}.csv        : {len(per_compare_rows)} řádků")
print(f"per_flow_values_by_scenario.csv                         : {len(per_flow_values_rows)} řádků")
print(f"served_keys_by_flow_and_scenario.csv                    : {len(served_pivot_rows)} řádků")
print(f"per_flow_qos_gain_summary.csv                           : {len(qos_gain_rows)} řádků")
print(f"targeted_qos_gain_summary.csv                           : {len(target_gain_rows)} řádků")
print(f"safety_constrained_improvement_summary.csv              : {len(safety_constrained_rows)} řádků")
print(f"topology_totals_by_scenario.csv                        : {len(topology_totals_rows)} řádků")
print(f"topology_total_bits_compare_{SCEN_BASE}_vs_{SCEN_TEST}.csv : {len(total_compare_rows)} řádků")
print(f"a20_safety_summary.csv                                  : {len(safety_rows)} řádků")
print(f"detekovaný flow sloupec                                : {app_col if app_col else 'nenalezen'}")

print(f"\nRychlý přehled run-level delta ({SCEN_TEST} - {SCEN_BASE}) [service-first]:")
for row in run_compare_rows:
    print(
        f"  {row['test_name']}: "
        f"minAvail={row.get(f'appAvailabilityMin_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}, "
        f"Jain={row.get(f'appAvailabilityJain_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}, "
        f"blocked={row.get(f'appBlockedRatioMean_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}, "
        f"goodput={row.get(f'goodputBps_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}, "
        f"totalServedBits={row.get(f'totalServedKeyBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}, "
        f"totalAppBits={row.get(f'totalAppDataBitsReceived_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}"
    )

print(f"\nRychlý přehled celkových bitů podle topologie ({SCEN_TEST} - {SCEN_BASE}):")
for row in total_compare_rows:
    print(
        f"  {row['test_name']}: "
        f"servedKeyBits {row.get(f'totalServedKeyBits_{SCEN_BASE}','')} -> {row.get(f'totalServedKeyBits_{SCEN_TEST}','')} "
        f"(delta {row.get(f'totalServedKeyBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}, {row.get(f'totalServedKeyBits_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}','')}%), "
        f"appDataBits {row.get(f'totalAppDataBitsReceived_{SCEN_BASE}','')} -> {row.get(f'totalAppDataBitsReceived_{SCEN_TEST}','')} "
        f"(delta {row.get(f'totalAppDataBitsReceived_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}, {row.get(f'totalAppDataBitsReceived_deltaPct_{SCEN_TEST}_vs_{SCEN_BASE}','')}%), "
        f"borrowedBits={row.get(f'totalRelayBorrowedBits_{SCEN_TEST}','')}, "
        f"borrowEvents={row.get(f'totalBorrowEventsCount_{SCEN_TEST}','')}"
    )

if app_col and per_flow_values_rows:
    print("\nRychlý přehled servedKeyBits podle flow a scénáře:")
    current_test = None
    for row in sorted(per_flow_values_rows, key=lambda r: (r.get("test_name", ""), flow_sort_key(str(r.get(app_col, "")).strip()), r.get("scenario", ""))):
        test_name = row.get("test_name", "")
        if test_name != current_test:
            print(f"  {test_name}:")
            current_test = test_name
        print(
            f"    {row.get(app_col, '')} / {row.get('scenario', '')}: "
            f"servedKeyBits={row.get('servedKeyBits','')}, "
            f"availability={row.get('availability','')}, "
            f"blockedRatio={row.get('blockedRatio','')}, "
            f"relayBorrowedBits={row.get('relayBorrowedBits','')}, "
            f"borrowEvents={row.get('borrowEventsCount','')}, "
            f"appDataBitsReceived={row.get('appDataBitsReceived','')}"
        )

if per_compare_rows:
    print(f"\nRychlý přehled per-flow delta ({SCEN_TEST} - {SCEN_BASE}) [served-first]:")
    current_test = None
    for row in per_compare_rows:
        test_name = row["test_name"]
        if test_name != current_test:
            print(f"  {test_name}:")
            current_test = test_name
        flow_name = row.get(app_col, "")
        print(
            f"    {flow_name}: "
            f"served {row.get(f'servedKeyBits_{SCEN_BASE}','')} -> {row.get(f'servedKeyBits_{SCEN_TEST}','')} "
            f"(delta {row.get(f'servedKeyBits_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}, {row.get('servedDirection','')}), "
            f"avail {row.get(f'availability_{SCEN_BASE}','')} -> {row.get(f'availability_{SCEN_TEST}','')} "
            f"(delta {row.get(f'availability_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}), "
            f"blocked {row.get(f'blockedRatio_{SCEN_BASE}','')} -> {row.get(f'blockedRatio_{SCEN_TEST}','')} "
            f"(delta {row.get(f'blockedRatio_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}), "
            f"borrowed={row.get(f'relayBorrowedBits_{SCEN_TEST}','')}, "
            f"events={row.get(f'borrowEventsCount_{SCEN_TEST}','')}, "
            f"appBits {row.get(f'appDataBitsReceived_{SCEN_BASE}','')} -> {row.get(f'appDataBitsReceived_{SCEN_TEST}','')} "
            f"(delta {row.get(f'appDataBitsReceived_delta_{SCEN_TEST}_minus_{SCEN_BASE}','')}, {row.get('goodputDirection','')})"
        )

if target_gain_rows:
    print("\nTarget-flow QoS gain summary [hlavní interpretace A20]:")
    for row in target_gain_rows:
        print(
            f"  {row['test_name']}: "
            f"target={row.get('targetByBorrowedFlow','')} ({row.get('targetByBorrowedRole','')}), "
            f"targetServedGain={row.get('targetServedGainPct','')}%, "
            f"targetAvailDelta={row.get('targetAvailabilityDelta','')}, "
            f"targetBlockedReduction={row.get('targetBlockedReductionPct','')}%, "
            f"targetAppBitsGain={row.get('targetAppBitsGainPct','')}%, "
            f"farServedGain={row.get('farServedGainPct','')}%, "
            f"borrowedBits={row.get('targetBorrowedBits','')}"
        )

if safety_constrained_rows:
    print("\nSafety-constrained improvement summary [do tabulky v dizertaci]:")
    for row in safety_constrained_rows:
        print(
            f"  {row['test_name']}: "
            f"totalServedGain={row.get('totalServedKeyBitsGainPct','')}%, "
            f"totalAppGain={row.get('totalAppDataBitsGainPct','')}%, "
            f"cap={row.get('relayBorrowBatchCapBits','')}, "
            f"fetch={row.get('NumberOfKeyToFetchFromKMS','')}, "
            f"target={row.get('targetByBorrowedFlow','')}, "
            f"targetServedGain={row.get('targetServedGainPct','')}%, "
            f"floorBreach={row.get('floor_breach_count','')}, "
            f"capViolation={row.get('cap_violation_count','')}, "
            f"reqFail={row.get('req_fail_count','')}"
        )

if safety_rows:
    print("\nA20 safety summary:")
    for row in safety_rows:
        print(
            f"  {row['test_name']}: "
            f"cap={row.get('relayBorrowBatchCapBits','')}, "
            f"fetch={row.get('NumberOfKeyToFetchFromKMS','')}, "
            f"begin={row['begin_count']}, done={row['done_count']}, final={row['final_count']}, "
            f"reqFail={row['req_fail_count']}, floorBreach={row['floor_breach_count']}, "
            f"capViolation={row['cap_violation_count']}, propagatedZero={row['propagated_zero_count']}"
        )

print("============================================================\n")
PY


# ------------------------------------------------------------
# Extra dissertation-oriented aggregation across seeds/rngRun
# ------------------------------------------------------------
python3 - "$SUMMARY_DIR" <<'PY2'
import csv
import re
import statistics as stats
import sys
from pathlib import Path
from collections import defaultdict, Counter

summary_dir = Path(sys.argv[1])


def read_csv(path):
    if not path.exists():
        return [], []
    with path.open('r', encoding='utf-8', errors='ignore', newline='') as f:
        reader = csv.DictReader(f, delimiter=';')
        return reader.fieldnames or [], list(reader)


def write_csv(path, rows, headers):
    with path.open('w', encoding='utf-8', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=headers, delimiter=';')
        writer.writeheader()
        for r in rows:
            writer.writerow({h: r.get(h, '') for h in headers})


def f(x):
    if x is None:
        return None
    s = str(x).strip().replace(',', '.')
    if s == '':
        return None
    try:
        return float(s)
    except ValueError:
        return None


def fmt(x):
    if x is None:
        return ''
    if abs(x - round(x)) < 1e-9:
        return str(int(round(x)))
    return f'{x:.6g}'


def mean(vals):
    vals = [v for v in vals if v is not None]
    return None if not vals else sum(vals) / len(vals)


def stdev(vals):
    vals = [v for v in vals if v is not None]
    return '' if len(vals) < 2 else fmt(stats.stdev(vals))


def group_name(test_name):
    # Removes suffixes such as _seed101_run1 or _seed-101_run-1 if present.
    return re.sub(r'_seed-?\d+_run-?\d+$', '', str(test_name))

def fetch_from_group(case_group):
    m = re.search(r'_fetch(\d+)(?:_|$)', str(case_group))
    return m.group(1) if m else ''

def cap_from_group(case_group):
    m = re.search(r'_cap(\d+)(?:_|$)', str(case_group))
    return m.group(1) if m else ''

# 1) Safety-constrained improvement averaged by logical case
_, sci = read_csv(summary_dir / 'safety_constrained_improvement_summary.csv')
num_cols = [
    'totalServedKeyBitsGainPct', 'totalAppDataBitsGainPct',
    'totalRelayBorrowedBits_A20', 'totalBorrowEvents_A20',
    'targetServedGainPct', 'targetAvailabilityDelta',
    'targetBlockedReductionPct', 'targetAppBitsGainPct',
    'farServedGainPct', 'farAvailabilityDelta',
]
count_cols = ['begin_count', 'done_count', 'final_count', 'req_fail_count', 'floor_breach_count', 'cap_violation_count', 'propagated_zero_count']
by_case = defaultdict(list)
for r in sci:
    by_case[group_name(r.get('test_name',''))].append(r)

rows = []
for case, items in sorted(by_case.items()):
    out = {'case_group': case, 'n_runs': str(len(items)),
           'NumberOfKeyToFetchFromKMS': fetch_from_group(case),
           'relayBorrowBatchCapBits': cap_from_group(case)}
    target_roles = [r.get('targetByBorrowedRole','') for r in items if r.get('targetByBorrowedRole','')]
    target_flows = [r.get('targetByBorrowedFlow','') for r in items if r.get('targetByBorrowedFlow','')]
    out['dominantTargetRole'] = Counter(target_roles).most_common(1)[0][0] if target_roles else ''
    out['dominantTargetFlow'] = Counter(target_flows).most_common(1)[0][0] if target_flows else ''
    for c in num_cols:
        vals = [f(r.get(c)) for r in items]
        out[c + '_mean'] = fmt(mean(vals))
        out[c + '_stdev'] = stdev(vals)
        valid = [v for v in vals if v is not None]
        out[c + '_min'] = fmt(min(valid)) if valid else ''
        out[c + '_max'] = fmt(max(valid)) if valid else ''
    for c in count_cols:
        vals = [f(r.get(c)) for r in items]
        out[c + '_sum'] = fmt(sum(v for v in vals if v is not None))
        out[c + '_max'] = fmt(max([v for v in vals if v is not None], default=0.0))
    rows.append(out)

headers = ['case_group','n_runs','NumberOfKeyToFetchFromKMS','relayBorrowBatchCapBits','dominantTargetFlow','dominantTargetRole']
for c in num_cols:
    headers += [c + '_mean', c + '_stdev', c + '_min', c + '_max']
for c in count_cols:
    headers += [c + '_sum', c + '_max']
write_csv(summary_dir / 'safety_constrained_improvement_mean_by_case.csv', rows, headers)

# 2) Per-flow QoS gains averaged by logical case and flow
_, qg = read_csv(summary_dir / 'per_flow_qos_gain_summary.csv')
flow_col = 'flowLabel' if qg and 'flowLabel' in qg[0] else ('appId' if qg and 'appId' in qg[0] else None)
qg_num = ['servedKeyBits_gainPct','availability_delta_A20_minus_A0','blockedRatio_reductionPct','appDataBitsReceived_gainPct','relayBorrowedBits_A20','borrowEventsCount_A20']
rows2 = []
if flow_col:
    grp = defaultdict(list)
    for r in qg:
        grp[(group_name(r.get('test_name','')), r.get(flow_col,''), r.get('flowRole',''))].append(r)
    for (case, flow, role), items in sorted(grp.items()):
        out = {'case_group': case, flow_col: flow, 'flowRole': role, 'n_runs': str(len(items)),
               'NumberOfKeyToFetchFromKMS': fetch_from_group(case),
               'relayBorrowBatchCapBits': cap_from_group(case)}
        for c in qg_num:
            vals = [f(r.get(c)) for r in items]
            out[c + '_mean'] = fmt(mean(vals))
            out[c + '_stdev'] = stdev(vals)
            valid = [v for v in vals if v is not None]
            out[c + '_min'] = fmt(min(valid)) if valid else ''
            out[c + '_max'] = fmt(max(valid)) if valid else ''
        rows2.append(out)
    headers2 = ['case_group', flow_col, 'flowRole', 'n_runs', 'NumberOfKeyToFetchFromKMS', 'relayBorrowBatchCapBits']
    for c in qg_num:
        headers2 += [c + '_mean', c + '_stdev', c + '_min', c + '_max']
    write_csv(summary_dir / 'per_flow_qos_gain_mean_by_case.csv', rows2, headers2)

# 3) Baseline A0 problem indicators by logical case
_, pfv = read_csv(summary_dir / 'per_flow_values_by_scenario.csv')
flow_col2 = 'flowLabel' if pfv and 'flowLabel' in pfv[0] else ('appId' if pfv and 'appId' in pfv[0] else None)
rows3 = []
rows4 = []
if flow_col2:
    grp = defaultdict(list)
    for r in pfv:
        if r.get('scenario') == 'A0':
            grp[(group_name(r.get('test_name','')), r.get(flow_col2,''))].append(r)
    flow_means = defaultdict(list)
    for (case, flow), items in sorted(grp.items()):
        av = mean([f(r.get('availability')) for r in items])
        br = mean([f(r.get('blockedRatio')) for r in items])
        sk = mean([f(r.get('servedKeyBits')) for r in items])
        ab = mean([f(r.get('appDataBitsReceived')) for r in items])
        rb = mean([f(r.get('relayBorrowedBits')) for r in items])
        ev = mean([f(r.get('borrowEventsCount')) for r in items])
        role = 'near' if 'near' in flow.lower() else ('mid' if 'mid' in flow.lower() else ('far' if 'far' in flow.lower() else 'unknown'))
        row = {
            'case_group': case, flow_col2: flow, 'flowRole': role, 'n_runs': str(len(items)),
            'NumberOfKeyToFetchFromKMS': fetch_from_group(case),
            'relayBorrowBatchCapBits': cap_from_group(case),
            'availability_A0_mean': fmt(av), 'blockedRatio_A0_mean': fmt(br),
            'servedKeyBits_A0_mean': fmt(sk), 'appDataBitsReceived_A0_mean': fmt(ab),
            'relayBorrowedBits_A0_mean': fmt(rb), 'borrowEventsCount_A0_mean': fmt(ev),
        }
        rows3.append(row)
        flow_means[case].append((flow, role, av, br, sk, ab))
    write_csv(summary_dir / 'baseline_A0_problem_by_case_flow.csv', rows3,
              ['case_group', flow_col2, 'flowRole','n_runs','NumberOfKeyToFetchFromKMS','relayBorrowBatchCapBits','availability_A0_mean','blockedRatio_A0_mean','servedKeyBits_A0_mean','appDataBitsReceived_A0_mean','relayBorrowedBits_A0_mean','borrowEventsCount_A0_mean'])

    for case, vals in sorted(flow_means.items()):
        avs = [v[2] for v in vals if v[2] is not None]
        if not avs:
            continue
        worst = min(vals, key=lambda x: x[2] if x[2] is not None else 1e30)
        best = max(vals, key=lambda x: x[2] if x[2] is not None else -1e30)
        far = next((v for v in vals if v[1] == 'far'), None)
        near = next((v for v in vals if v[1] == 'near'), None)
        far_near_ratio = None
        if far and near and far[2] is not None and near[2] not in (None, 0):
            far_near_ratio = far[2] / near[2]
        rows4.append({
            'case_group': case,
            'NumberOfKeyToFetchFromKMS': fetch_from_group(case),
            'relayBorrowBatchCapBits': cap_from_group(case),
            'worstFlow': worst[0], 'worstFlowRole': worst[1], 'worstAvailability_A0': fmt(worst[2]),
            'bestFlow': best[0], 'bestFlowRole': best[1], 'bestAvailability_A0': fmt(best[2]),
            'availabilitySpread_A0': fmt((best[2] - worst[2]) if best[2] is not None and worst[2] is not None else None),
            'farToNearAvailabilityRatio_A0': fmt(far_near_ratio),
        })
    write_csv(summary_dir / 'baseline_A0_problem_indicators_by_case.csv', rows4,
              ['case_group','NumberOfKeyToFetchFromKMS','relayBorrowBatchCapBits','worstFlow','worstFlowRole','worstAvailability_A0','bestFlow','bestFlowRole','bestAvailability_A0','availabilitySpread_A0','farToNearAvailabilityRatio_A0'])

print('\nDodatečné průměrování přes seed/rngRun vytvořeno:')
print('  safety_constrained_improvement_mean_by_case.csv :', len(rows), 'řádků')
print('  per_flow_qos_gain_mean_by_case.csv              :', len(rows2), 'řádků')
print('  baseline_A0_problem_by_case_flow.csv            :', len(rows3), 'řádků')
print('  baseline_A0_problem_indicators_by_case.csv      :', len(rows4), 'řádků')
PY2


# ------------------------------------------------------------
# Priority-weighted served-key utility aggregation
# Useful for QoS interpretation when near/mid/far priorities are 1/2/3.
# ------------------------------------------------------------
python3 - "$SUMMARY_DIR" <<'PY3'
import csv
import re
import sys
from pathlib import Path
from collections import defaultdict

summary_dir = Path(sys.argv[1])

def read_csv(path):
    if not path.exists():
        return [], []
    with path.open('r', encoding='utf-8', errors='ignore', newline='') as f:
        reader = csv.DictReader(f, delimiter=';')
        return reader.fieldnames or [], list(reader)

def write_csv(path, rows, headers):
    with path.open('w', encoding='utf-8', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=headers, delimiter=';')
        writer.writeheader()
        for r in rows:
            writer.writerow({h: r.get(h, '') for h in headers})

def f(x):
    if x is None:
        return None
    s = str(x).strip().replace(',', '.')
    if s == '':
        return None
    try:
        return float(s)
    except ValueError:
        return None

def fmt(x):
    if x is None:
        return ''
    if abs(x - round(x)) < 1e-9:
        return str(int(round(x)))
    return f'{x:.6g}'

def group_name(test_name):
    return re.sub(r'_seed-?\d+_run-?\d+$', '', str(test_name))

def fetch_from_group(case_group):
    m = re.search(r'_fetch(\d+)(?:_|$)', str(case_group))
    return m.group(1) if m else ''

def cap_from_group(case_group):
    m = re.search(r'_cap(\d+)(?:_|$)', str(case_group))
    return m.group(1) if m else ''

def role(flow):
    flow = str(flow).lower()
    if 'near' in flow:
        return 'near'
    if 'mid' in flow:
        return 'mid'
    if 'far' in flow:
        return 'far'
    return 'unknown'

def priority(flow):
    r = role(flow)
    return {'near': 1.0, 'mid': 2.0, 'far': 3.0}.get(r, 1.0)

headers, rows = read_csv(summary_dir / 'per_flow_values_by_scenario.csv')
flow_col = 'flowLabel' if 'flowLabel' in headers else ('flow_label' if 'flow_label' in headers else None)
if flow_col is None:
    for cand in ['appName','app_name','flowName','flow_name','label','name','app','flow']:
        if cand in headers:
            flow_col = cand
            break

out_rows = []
if flow_col:
    grouped = defaultdict(list)
    for r in rows:
        grouped[(group_name(r.get('test_name','')), r.get('scenario',''))].append(r)
    cases = sorted(set(k[0] for k in grouped))
    for case in cases:
        a0 = grouped.get((case, 'A0'), [])
        a20 = grouped.get((case, 'A20'), [])
        def utility(items):
            total = 0.0
            weight_sum = 0.0
            served_sum = 0.0
            for r in items:
                served = f(r.get('servedKeyBits'))
                if served is None:
                    continue
                p = priority(r.get(flow_col, ''))
                total += p * served
                weight_sum += p
                served_sum += served
            return total, weight_sum, served_sum
        u0, w0, s0 = utility(a0)
        u1, w1, s1 = utility(a20)
        gain = None if abs(u0) < 1e-12 else ((u1 - u0) / u0) * 100.0
        raw_gain = None if abs(s0) < 1e-12 else ((s1 - s0) / s0) * 100.0
        out_rows.append({
            'case_group': case,
            'NumberOfKeyToFetchFromKMS': fetch_from_group(case),
            'relayBorrowBatchCapBits': cap_from_group(case),
            'priorityModel': 'near=1, mid=2, far=3',
            'priorityWeightedServed_A0': fmt(u0),
            'priorityWeightedServed_A20': fmt(u1),
            'priorityWeightedServed_delta': fmt(u1-u0),
            'priorityWeightedServed_gainPct': fmt(gain),
            'rawTotalServed_A0': fmt(s0),
            'rawTotalServed_A20': fmt(s1),
            'rawTotalServed_gainPct': fmt(raw_gain),
        })
headers_out = [
    'case_group','NumberOfKeyToFetchFromKMS','relayBorrowBatchCapBits','priorityModel',
    'priorityWeightedServed_A0','priorityWeightedServed_A20','priorityWeightedServed_delta','priorityWeightedServed_gainPct',
    'rawTotalServed_A0','rawTotalServed_A20','rawTotalServed_gainPct'
]
write_csv(summary_dir / 'priority_weighted_served_gain_by_case.csv', out_rows, headers_out)
print('  priority_weighted_served_gain_by_case.csv       :', len(out_rows), 'řádků')
PY3
