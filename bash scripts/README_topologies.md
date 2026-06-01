# Topology Validation Runs

This README describes the main topology-level validation campaigns used for the reserve-aware QoS evaluation in QKDNetSim. It is intended to be placed in the folder that contains the experiment scripts and topology-specific run instructions, not as the main repository README.

The commands below assume that they are executed from the root of the NS-3/QKDNetSim working directory, where the batch scripts and summarization scripts are available.

## Contents

The validation campaigns are organized into three topology groups:

1. **Multichain topology**
   - controlled multi-hop chain scenario,
   - used for hard-floor and threshold sensitivity evaluation,
   - compares static threshold behavior with reserve-aware A20 variants.

2. **Static SECOQC topology**
   - trusted-relay SECOQC-based topology,
   - used for key-fetch sensitivity evaluation,
   - compares A0 static-threshold baseline with the A20 QoS mechanism.

3. **Hybrid SECOQC / GS-LEO topology**
   - SECOQC trusted-relay topology extended with GS-LEO satellite-assisted key supply,
   - used for hybrid terrestrial-satellite validation,
   - evaluates the same A0 vs A20 comparison under satellite-assisted key generation.

Before running the scripts, make sure they are executable:

```bash
chmod +x run_*.sh
chmod +x summarize_*.sh
```

---

## 1. Multichain hard-floor ablation

This campaign runs the multichain topology with 50 runs. It includes the A20 hard-floor variant and stores the complete master log for the batch.

### Run the experiment

```bash
N_RUNS=50 \
INCLUDE_A20_HARDFLOOR=1 \
RUN_LABEL=50run_4variants \
time ./run_chain_threshold_hardfloor_ablation_v3_progress.sh \
2>&1 | tee chain_hardfloor_ablation_50run_4variants_master.log
```

### Summarize the latest batch

```bash
LATEST_HF="$(ls -dt batch_chain_hardfloor_ablation_50run_4variants_* | head -1)"

./summarize_chain_threshold_hardfloor_ablation_v1.sh "$LATEST_HF" \
2>&1 | tee chain_hardfloor_ablation_50run_4variants_summary.log
```

### Expected output

The run script creates a batch directory with a name similar to:

```text
batch_chain_hardfloor_ablation_50run_4variants_<timestamp>/
```

The summarization script creates aggregated result files, usually under a `results_agg/` subfolder inside the batch directory.

---

## 2. Static SECOQC key-fetch sensitivity

This campaign evaluates the static SECOQC trusted-relay topology. It compares the A0 static-threshold baseline with the A20 reserve-aware QoS mechanism for different values of `NumberOfKeyToFetchFromKMS`.

The evaluated key-fetch values are:

```text
2, 3, 5
```

### Basic 50-run campaign

```bash
N_RUNS=50 KEY_FETCH_VALUES="2 3 5" \
./run_secoqc_static_A0_A20_validation_keyfetchsweep_v9_fetch2_3_5_50runs_minimal.sh
```

### Summarize the latest batch

```bash
LATEST_DIR=$(ls -dt batch_secoqc_static_keyfetchsweep_* | head -1)

./summarize_A0_A20_validation_generic_v7_keyfetchsafe.sh "$LATEST_DIR"
```

### Recommended tagged campaign

For final reproducible results, the tagged variant is preferred because the output directory and log names include a clear run label.

```bash
RUN_LABEL=50run_fetch2_3_5_minimal_tags \
N_RUNS=50 KEY_FETCH_VALUES="2 3 5" \
./run_secoqc_static_A0_A20_validation_keyfetchsweep_v10_fetch2_3_5_50runs_minimal_tags.sh
```

### Summarize the tagged batch

```bash
LATEST_DIR=$(ls -dt batch_secoqc_static_keyfetchsweep_50run_fetch2_3_5_minimal_tags_* | head -1)

./summarize_A0_A20_validation_generic_v7_keyfetchsafe.sh "$LATEST_DIR"
```

### Expected output

The run script creates a batch directory with a name similar to:

```text
batch_secoqc_static_keyfetchsweep_50run_fetch2_3_5_minimal_tags_<timestamp>/
```

The summary includes aggregated A0 vs A20 results for all evaluated key-fetch values.

---

## 3. Hybrid SECOQC / GS-LEO key-fetch sensitivity

This campaign evaluates the hybrid SECOQC / GS-LEO topology. It compares A0 and A20 over five hybrid cases and three key-fetch values.

The evaluated key-fetch values are:

```text
2, 3, 5
```

The run is configured in an ultralight logging mode to reduce disk usage during large 50-run batches.

### Run the experiment

```bash
N_RUNS=50 \
KEY_FETCH_VALUES="2 3 5" \
RUN_LABEL=50run_fetch2_3_5 \
KEEP_FULL_LOGS=0 \
KEEP_ONLY_LOGS=0 \
A20_MINIMAL_EVENT_LOGS=1 \
COPY_SKR_CSV=0 \
/usr/bin/time -v ./run_secoqc_hybrid_A0_A20_validation_keyfetchsweep_v3_5cases_fetch2_3_5_50runs_progress_ultralight.sh \
2>&1 | tee hybrid_5cases_keyfetch_2_3_5_50runs_master_ultralight.log
```

### Summarize the latest batch

```bash
LATEST_DIR=$(ls -dt batch_secoqc_hybrid_keyfetchsweep_5cases_50run_fetch2_3_5_* | head -1)

./summarize_A0_A20_validation_generic_v7_keyfetchsafe_hybrid_v1.sh "$LATEST_DIR" \
2>&1 | tee hybrid_5cases_keyfetch_2_3_5_50runs_summary.log
```

### Expected output

The run script creates a batch directory with a name similar to:

```text
batch_secoqc_hybrid_keyfetchsweep_5cases_50run_fetch2_3_5_<timestamp>/
```

The summary includes aggregated A0 vs A20 results for all hybrid cases and all evaluated key-fetch values.

---

## Notes on reproducibility

- Run all commands from the NS-3/QKDNetSim root directory.
- Keep the generated `batch_*` directories together with their `results_agg/` folders.
- The master logs and summary logs are useful for later verification and should be archived with the final results.
- For static SECOQC results, prefer the tagged script variant when preparing data for publication or dissertation tables.
- For hybrid SECOQC / GS-LEO results, the ultralight mode is recommended for 50-run campaigns because it avoids storing unnecessary full logs.

## Typical result folders

```text
batch_chain_hardfloor_ablation_50run_4variants_<timestamp>/
batch_secoqc_static_keyfetchsweep_50run_fetch2_3_5_minimal_tags_<timestamp>/
batch_secoqc_hybrid_keyfetchsweep_5cases_50run_fetch2_3_5_<timestamp>/
```

Each batch directory should contain the raw run outputs and an aggregated `results_agg/` directory after the summarization step.
