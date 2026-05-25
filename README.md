# QKDNetSim QoS Simulation Extension

This repository contains modified QKDNetSim simulation code used for the evaluation of Quality of Service (QoS) support in trusted-relay and satellite-assisted Quantum Key Distribution (QKD) networks.

The work builds on QKDNetSim v2, which provides a functional Key Management System (KMS), key-relay support, and ETSI GS QKD 004 / ETSI GS QKD 014 key-delivery interfaces. The added modifications focus on finite key buffers, static threshold protection, relay dependence, and controlled buffer-aware relay assistance at the KMS layer.

The main purpose of this repository is to provide reproducible NS-3/QKDNetSim scenarios for comparing a static-threshold baseline with QoS-aware buffer-control mechanisms.

## Main contribution

This repository contains two parts:

1. **Modified source-code modules**
   - `src/applications/`
   - `src/qkd/`

2. **Simulation examples**
   - `scratch/examples_chain_qos_multiapp.cc`
   - `scratch/examples_secoqc_leo_qos_multiapp.cc`

The two example files are placed in the NS-3 `scratch/` directory and serve as the main simulation entry points. The modified files in `src/applications/` and `src/qkd/` are required for the QoS mechanisms and tracing support used by the examples. Copying only the files from `scratch/` is therefore not sufficient.

## Repository structure

```text
.
├── README.md
├── scratch/
│   ├── examples_chain_qos_multiapp.cc
│   └── examples_secoqc_leo_qos_multiapp.cc
└── src/
    ├── applications/
    └── qkd/
```

## Main simulation files

The main examples are intended to be placed in the NS-3 `scratch/` directory.

### `examples_chain_qos_multiapp.cc`

This file implements a controlled multi-hop QKD chain topology with multiple application flows. It is useful for studying:

- relay contention,
- near/mid/far flow behavior,
- Q-buffer and S-buffer dynamics,
- static threshold blocking,
- QoS-aware relay assistance,
- per-flow service redistribution.

The far flow is the most relay-dependent flow and is typically used to evaluate whether the proposed mechanism can improve service for disadvantaged paths without breaking protected buffer constraints.

### `examples_secoqc_leo_qos_multiapp.cc`

This file implements a SECOQC-based trusted-relay topology extended with satellite-assisted GS-LEO key supply. It supports both static trusted-relay evaluation and hybrid satellite-terrestrial evaluation.

The scenario includes:

- SECOQC-style trusted-relay topology,
- single-flow and multi-flow traffic modes,
- near/mid/far flow configuration,
- optional time-varying GS-LEO secure key rate (SKR),
- Q-buffer and S-buffer configuration,
- A0 static-threshold baseline,
- A20 buffer-aware relay assistance mechanism,
- CSV output for post-processing.

## Modified source-code folders

The repository also contains modified source files that must replace or extend the corresponding folders in the NS-3/QKDNetSim working tree.

### `src/applications/`

This folder contains modified application-layer and KMS-related code used by the experimental scenarios. The changes are needed for the application flows, KMS interaction, statistics, and output traces used in the QoS evaluation.

### `src/qkd/`

This folder contains modified QKDNetSim/QKD-layer code. The changes are needed for Q-buffer and S-buffer behavior, relay assistance logic, buffer accounting, QoS-related control, and tracing used by the proposed mechanism.

## Deployment

- The code is intended for a working NS-3/QKDNetSim v2 installation.
- The original QKDNetSim installation must be available before applying these modifications.
- The modified `src/applications/` and `src/qkd/` folders must be copied into the NS-3 working tree.
- The two `.cc` examples must be copied into the NS-3 `scratch/` directory.
- The examples generate CSV outputs mainly in `results/` and `results_agg/`.

## Installation

If NS-3 and QKDNetSim are already installed, skip to **Applying the modified source folders**.

### 1. Install required packages

```bash
sudo apt-get update
sudo apt-get install gcc g++ python3 python3-dev mercurial bzr gdb valgrind gsl-bin doxygen graphviz imagemagick -y
sudo apt-get install libboost-all-dev git flex bison tcpdump sqlite sqlite3 -y
sudo apt-get install libsqlite3-dev libxml2 libxml2-dev libgtk2.0-0 libgtk2.0-dev uncrustify -y
sudo apt-get install libcrypto++-dev libcrypto++-doc libcrypto++-utils unzip wget uuid-dev cmake rsync -y
```

### 2. Install NS-3

```bash
git clone -b ns-3.46 https://gitlab.com/nsnam/ns-3-dev.git
cd ns-3-dev
```

### 3. Add QKDNetSim

```bash
cd contrib
git clone -b master https://github.com/QKDNetSim/qkdnetsim
cd ..
```

Check and apply the required QKDNetSim patches:

```bash
git apply --check contrib/qkdnetsim/patches/gnuplot_cc.patches
git apply --check contrib/qkdnetsim/patches/gnuplot_h.patches

git apply contrib/qkdnetsim/patches/gnuplot_h.patches
git apply contrib/qkdnetsim/patches/gnuplot_cc.patches
```

Configure and build NS-3:

```bash
./ns3 configure --enable-mpi --enable-examples
./ns3 build
```

## Applying the modified source folders

Assume the following paths:

```bash
export NS3_HOME=$HOME/ns-3-dev
export QOS_REPO=$PWD
```

Here, `NS3_HOME` points to the NS-3/QKDNetSim working tree and `QOS_REPO` points to this repository.

### 1. Create a backup of the original folders

Before replacing the source files, create a backup:

```bash
mkdir -p "$NS3_HOME/_backup_before_qos_extension"

cp -a "$NS3_HOME/src/applications" \
      "$NS3_HOME/_backup_before_qos_extension/applications"

cp -a "$NS3_HOME/src/qkd" \
      "$NS3_HOME/_backup_before_qos_extension/qkd"
```

### 2. Copy the modified folders

Use this option if you want to overwrite matching files while keeping any unrelated files that may already exist in the target folders:

```bash
rsync -a "$QOS_REPO/src/applications/" "$NS3_HOME/src/applications/"
rsync -a "$QOS_REPO/src/qkd/"          "$NS3_HOME/src/qkd/"
```

If the provided folders are complete replacements and you want the target folders to match this repository exactly, use:

```bash
rsync -a --delete "$QOS_REPO/src/applications/" "$NS3_HOME/src/applications/"
rsync -a --delete "$QOS_REPO/src/qkd/"          "$NS3_HOME/src/qkd/"
```

The `--delete` option removes files from the target folder if they are not present in this repository. Use it only when you are sure that the repository contains the complete intended version of the folders.

### 3. Copy the scratch examples

```bash
cp "$QOS_REPO/scratch/examples_chain_qos_multiapp.cc" \
   "$NS3_HOME/scratch/"

cp "$QOS_REPO/scratch/examples_secoqc_leo_qos_multiapp.cc" \
   "$NS3_HOME/scratch/"
```

### 4. Rebuild NS-3

```bash
cd "$NS3_HOME"

./ns3 clean
./ns3 configure --enable-mpi --enable-examples
./ns3 build
```

## Running the examples

The examples are executed through the NS-3 runner. The `.cc` extension is not used in the run command.

To print all available command-line parameters:

```bash
./ns3 run "scratch/examples_chain_qos_multiapp --PrintHelp"
./ns3 run "scratch/examples_secoqc_leo_qos_multiapp --PrintHelp"
```

## Example 1: controlled chain QoS scenario

Run the static-threshold baseline:

```bash
./ns3 run "scratch/examples_chain_qos_multiapp \
--scenario=A0 \
--chainHops=6 \
--qThr=100352 \
--simTime=500 \
--appStartTime=80 \
--appStopTime=480 \
--encryptionType=1 \
--authenticationType=1 \
--seed=101 \
--rngRun=1"
```

Run the QoS-aware scenario:

```bash
./ns3 run "scratch/examples_chain_qos_multiapp \
--scenario=A20 \
--chainHops=6 \
--qThr=100352 \
--simTime=500 \
--appStartTime=80 \
--appStopTime=480 \
--encryptionType=1 \
--authenticationType=1 \
--relayBorrowBatchCapBits=10240 \
--seed=101 \
--rngRun=1"
```

Useful parameters include:

- `scenario` - selected mechanism, for example `A0` or `A20`.
- `chainHops` - number of QKD hops in the chain.
- `appRateToN6`, `appRateToN8`, `appRateToN10` - application rates for near, mid, and far flows.
- `qThr` - fixed Q-buffer threshold.
- `relayBorrowBatchCapBits` - maximum amount of assisted key material per guarded relay action.
- `seed` and `rngRun` - reproducibility parameters.

## Example 2: SECOQC / GS-LEO QoS scenario

Run the static-threshold baseline in multi-flow mode:

```bash
./ns3 run "scratch/examples_secoqc_leo_qos_multiapp \
--scenario=A0 \
--trafficMode=multi \
--qThr=100352 \
--simTime=500 \
--appStartTime=80 \
--appStopTime=480 \
--encryptionType=1 \
--authenticationType=1 \
--NumberOfKeyToFetchFromKMS=3 \
--seed=101 \
--rngRun=1"
```

Run the QoS-aware scenario in multi-flow mode:

```bash
./ns3 run "scratch/examples_secoqc_leo_qos_multiapp \
--scenario=A20 \
--trafficMode=multi \
--qThr=100352 \
--simTime=500 \
--appStartTime=80 \
--appStopTime=480 \
--encryptionType=1 \
--authenticationType=1 \
--NumberOfKeyToFetchFromKMS=3 \
--relayBorrowBatchCapBits=10240 \
--relayBorrowTriggerBandBits=30720 \
--seed=101 \
--rngRun=1"
```

Run the hybrid GS-LEO scenario with time-varying SKR enabled:

```bash
./ns3 run "scratch/examples_secoqc_leo_qos_multiapp \
--scenario=A20 \
--trafficMode=multi \
--enableGsLeoSkr=true \
--skrMode=0 \
--skrDistanceModel=1 \
--qThr=100352 \
--simTime=500 \
--appStartTime=80 \
--appStopTime=480 \
--encryptionType=1 \
--authenticationType=1 \
--NumberOfKeyToFetchFromKMS=3 \
--relayBorrowBatchCapBits=10240 \
--relayBorrowTriggerBandBits=30720 \
--seed=101 \
--rngRun=1"
```

Useful parameters include:

- `scenario` - selected mechanism, for example `A0`, `A1`, `A2`, `A3`, or `A20`.
- `trafficMode` - `single` or `multi`.
- `enableGsLeoSkr` - enables time-varying GS-LEO secure key rate updates.
- `skrMode` - SKR mode: geometry, constant, ramp, or step.
- `skrDistanceModel` - selected distance-to-SKR model.
- `NumberOfKeyToFetchFromKMS` - number of keys fetched from KMS per application request.
- `qThr`, `qCap`, `qbufMax`, `rbufMax` - buffer configuration.
- `relayBorrowBatchCapBits` and `relayBorrowTriggerBandBits` - A20 bounded assistance settings.

## Output files

The examples generate output mainly in:

```text
results/
results_agg/
```

Typical outputs include:

- application statistics,
- per-flow summaries,
- run-level summaries,
- Q-buffer traces,
- S-buffer traces,
- SKR traces for GS-LEO runs,
- aggregate buffer summaries.

Before a clean run, old outputs can be removed by:

```bash
rm -rf results results_agg
```

## Reproducibility notes

For paired comparisons, run A0 and A20 with the same:

- topology,
- offered load,
- buffer configuration,
- encryption and authentication mode,
- seed,
- `rngRun`,
- application start and stop times.

This makes the comparison between the static-threshold baseline and the QoS-aware mechanism more consistent.

## Authors

Original QKDNetSim is maintained by:

- Department of Telecommunications  
  Faculty of Electrical Engineering  
  University of Sarajevo  
  Sarajevo, Bosnia and Herzegovina

- Department of Telecommunications  
  VSB - Technical University of Ostrava  
  Ostrava, Czech Republic

Main original QKDNetSim developers:

- Emir Dervisevic
- Miroslav Voznak
- Miralem Mehic

QoS simulation extension and experimental scenarios:

- Filip Lauterbach  
  VSB - Technical University of Ostrava  
  Ostrava, Czech Republic

## Cite

If you use QKDNetSim, please cite the relevant QKDNetSim publications:

- Dervisevic, E., Voznak, M. and Mehic, M., 2024. Large-Scale Quantum Key Distribution Network Simulator. Journal of Optical Communications and Networking, doi: https://www.doi.org/10.1364/JOCN.503356
- Dervisevic, E., Tankovic, A., Kaljic, E., Voznak, M. and Mehic, M., 2025. Design of a Key Management System for Efficient Key Supply in Quantum Key Distribution Networks. Journal of Optical Communications and Networking, doi: https://www.doi.org/10.1364/JOCN.577670
- Dervisevic, E., Tankovic, A., Fazel, E., Kompella, R., Fazio, P., Voznak, M. and Mehic, M., 2025. Quantum Key Distribution Networks - Key Management: A Survey. ACM Computing Surveys, 57(10), pp. 1-36, doi: https://www.doi.org/10.1145/3730575
- Mehic, M., Dervisevic, E., Burdiak, P., Lipovac, V., Fazio, P. and Voznak, M., 2024. Emulation of Quantum Key Distribution Networks. IEEE Network, 39(1), pp. 116-123, doi: https://www.doi.org/10.1109/MNET.2024.3398404
- Mehic, M., Dervisevic, E., Fazio, P. and Voznak, M., 2025. Virtual Quantum Key Distribution Network Ecosystem: The National Czech QKD Network. IEEE Network, 39(3), pp. 173-179, doi: https://www.doi.org/10.1109/MNET.2025.3540705

## Acknowledgment

Original QKDNetSim development was supported by research projects listed in the official QKDNetSim documentation. This repository extends QKDNetSim for experimental research on QoS support in trusted-relay and satellite-assisted QKD networks.
