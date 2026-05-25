# QKDNetSim QoS Simulation Examples

This repository contains modified QKDNetSim simulation examples used for the evaluation of Quality of Service (QoS) support in trusted-relay and satellite-assisted Quantum Key Distribution (QKD) networks.

The work builds on QKDNetSim v2, which provides a functional Key Management System (KMS), key-relay support, and ETSI GS QKD 004 / ETSI GS QKD 014 key-delivery interfaces. The added examples focus on finite key buffers, static threshold protection, relay dependence, and controlled buffer-aware relay assistance at the KMS layer.

The main purpose of this repository is to provide reproducible NS-3/QKDNetSim scenarios for comparing a static-threshold baseline with proposed QoS-aware buffer-control mechanisms.

## Main simulation files

The main examples are intended to be placed in the NS-3 `scratch/` directory:

- `scratch/examples_chain_qos_multiapp.cc`  
  Controlled multi-hop chain topology with three application flows. The scenario is useful for studying relay contention, near/mid/far flow behavior, Q-buffer and S-buffer dynamics, and the effect of QoS-aware relay assistance.

- `scratch/examples_secoqc_leo_qos_multiapp.cc`  
  SECOQC-based trusted-relay topology extended with satellite-assisted GS-LEO key supply. The scenario supports single-flow and multi-flow traffic modes and includes a time-varying secure key rate (SKR) model for selected GS-LEO links.

These two files are the primary entry points for the experiments in this repository.

## Deployment

- The code is intended for a working NS-3/QKDNetSim v2 installation.
- The examples should be copied into the `scratch/` directory of the NS-3 working tree.
- The QKDNetSim contrib module and required QKDNetSim patches must be available before running the examples.
- The examples were written for research-oriented simulation runs and generate CSV outputs for later post-processing.

## Installation

If NS-3 and QKDNetSim are already installed, skip directly to the section **Adding the scratch examples**.

### 1. Install required packages

```bash
sudo apt-get update
sudo apt-get install gcc g++ python3 python3-dev mercurial bzr gdb valgrind gsl-bin doxygen graphviz imagemagick -y
sudo apt-get install libboost-all-dev git flex bison tcpdump sqlite sqlite3 -y
sudo apt-get install libsqlite3-dev libxml2 libxml2-dev libgtk2.0-0 libgtk2.0-dev uncrustify -y
sudo apt-get install libcrypto++-dev libcrypto++-doc libcrypto++-utils unzip wget uuid-dev cmake -y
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

## Adding the scratch examples

Copy the two provided simulation files into the NS-3 `scratch/` directory:

```bash
cp examples_chain_qos_multiapp.cc ns-3-dev/scratch/
cp examples_secoqc_leo_qos_multiapp.cc ns-3-dev/scratch/
```

Then move into the NS-3 directory:

```bash
cd ns-3-dev
```

Rebuild if needed:

```bash
./ns3 build
```

## Running the examples

The examples are executed through the NS-3 runner. The file extension `.cc` is not used in the run command.

To print all available command-line parameters:

```bash
./ns3 run "scratch/examples_chain_qos_multiapp --PrintHelp"
./ns3 run "scratch/examples_secoqc_leo_qos_multiapp --PrintHelp"
```

## Example 1: controlled chain QoS scenario

The chain example creates a configurable multi-hop QKD chain. It uses three logical application flows:

- near flow,
- mid flow,
- far flow.

The far flow is the most relay-dependent and is therefore useful for evaluating whether a QoS mechanism can support disadvantaged traffic without removing threshold protection completely.

### Static-threshold baseline

```bash
./ns3 run "scratch/examples_chain_qos_multiapp \
  --scenario=A0 \
  --chainHops=6 \
  --qThr=100352 \
  --qCap=150000 \
  --appRateToN6=20000 \
  --appRateToN8=50000 \
  --appRateToN10=100000 \
  --encryptionType=1 \
  --authenticationType=1 \
  --appStartTime=50 \
  --appStopTime=200 \
  --seed=100 \
  --rngRun=1"
```

### QoS-aware scenario

```bash
./ns3 run "scratch/examples_chain_qos_multiapp \
  --scenario=A20 \
  --chainHops=6 \
  --qThr=100352 \
  --qCap=150000 \
  --relayBorrowBatchCapBits=10240 \
  --appRateToN6=20000 \
  --appRateToN8=50000 \
  --appRateToN10=100000 \
  --encryptionType=1 \
  --authenticationType=1 \
  --appStartTime=50 \
  --appStopTime=200 \
  --seed=100 \
  --rngRun=1"
```

Useful parameters for this example include:

| Parameter | Meaning |
|---|---|
| `scenario` | Scenario variant, e.g. `A0` for static baseline or `A20` for the QoS-aware mechanism. |
| `chainHops` | Number of QKD hops in the chain. |
| `qThr` | Fixed Q-buffer threshold in bits. |
| `qCap` | Maximum Q-buffer threshold cap in bits. |
| `appRateToN6` | Near-flow application rate in bps. |
| `appRateToN8` | Mid-flow application rate in bps. |
| `appRateToN10` | Far-flow application rate in bps. |
| `relayBorrowBatchCapBits` | Maximum bounded relay-assistance amount per guarded action. |
| `seed` | Random seed. |
| `rngRun` | NS-3 random run number. |

## Example 2: SECOQC / GS-LEO QoS scenario

The SECOQC-LEO example uses an 18-node trusted-relay topology. It extends the terrestrial SECOQC-like setting with GS-LEO key-supply behavior and a time-varying SKR model. It can be used either in `single` traffic mode or in `multi` traffic mode with near, mid, and far flows.

### Static-threshold baseline

```bash
./ns3 run "scratch/examples_secoqc_leo_qos_multiapp \
  --scenario=A0 \
  --trafficMode=multi \
  --enableGsLeoSkr=1 \
  --NumberOfKeyToFetchFromKMS=3 \
  --qThr=100000 \
  --qCap=150000 \
  --relayBorrowBatchCapBits=10240 \
  --relayBorrowTriggerBandBits=30720 \
  --appRateNear=20000 \
  --appRateMid=50000 \
  --appRateFar=200000 \
  --encryptionType=1 \
  --authenticationType=1 \
  --seed=100 \
  --rngRun=1"
```

### QoS-aware scenario

```bash
./ns3 run "scratch/examples_secoqc_leo_qos_multiapp \
  --scenario=A20 \
  --trafficMode=multi \
  --enableGsLeoSkr=1 \
  --NumberOfKeyToFetchFromKMS=3 \
  --qThr=100000 \
  --qCap=150000 \
  --relayBorrowBatchCapBits=10240 \
  --relayBorrowTriggerBandBits=30720 \
  --appRateNear=20000 \
  --appRateMid=50000 \
  --appRateFar=200000 \
  --encryptionType=1 \
  --authenticationType=1 \
  --seed=100 \
  --rngRun=1"
```

Useful parameters for this example include:

| Parameter | Meaning |
|---|---|
| `scenario` | Scenario variant, e.g. `A0`, `A1`, `A2`, `A3`, or `A20`. |
| `trafficMode` | `single` or `multi`. |
| `enableGsLeoSkr` | Enables time-varying GS-LEO secure key rate on selected post-processing links. |
| `NumberOfKeyToFetchFromKMS` | Number of keys fetched from KMS per application request. |
| `qThr` | Fixed Q-buffer threshold in bits. |
| `qCap` | Maximum Q-buffer threshold cap in bits. |
| `qbufMax` | Configured Q-buffer maximum size in bits. |
| `rbufMax` | Configured relay S-buffer maximum size in bits. |
| `relayBorrowBatchCapBits` | Per-hop A20 borrowing cap in bits. |
| `relayBorrowTriggerBandBits` | A20 trigger band above the Q-buffer threshold. |
| `appRateNear` | Near-flow application rate in bps. |
| `appRateMid` | Mid-flow application rate in bps. |
| `appRateFar` | Far-flow or single-flow application rate in bps. |
| `skrMode` | SKR mode: `0=geometry`, `1=const`, `2=ramp`, `3=step`. |
| `skrDistanceModel` | Distance-to-SKR model used when `skrMode=0`. |
| `seed` | Random seed. |
| `rngRun` | NS-3 random run number. |

## Scenario meaning

The most important scenarios are:

| Scenario | Meaning |
|---|---|
| `A0` | Static-threshold baseline. The Q-buffer threshold protects the remaining key material, but this may block relay-dependent flows. |
| `A1` | Adaptive threshold based on KAI without EWMA. |
| `A2` | Adaptive threshold based on KAI and EWMA. |
| `A3` | No-threshold reference scenario. |
| `A20` | Proposed QoS-aware mechanism with source-side flow ranking, path feasibility logic, bounded relay assistance, protected buffer floor, and ACK-based completion. |

Some development variants may still be present in the source code. For normal validation and comparison, the recommended pair is usually `A0` versus `A20`.

## Output files

The examples generate CSV outputs mainly in the following directories:

```bash
results/
results_agg/
```

Typical output files include:

| Output | Description |
|---|---|
| `results_agg/run_summary_*.csv` | Run-level summary with aggregate service and QoS statistics. |
| `results_agg/per_app_summary_*.csv` | Per-application / per-flow summary. Useful for near, mid, and far flow comparison. |
| `results/app_stats_*.csv` | Application-level packet and key-use statistics. |
| `results/buf_traces_*_Mq.csv` | Q-buffer level traces. |
| `results/buf_traces_*_Mthr.csv` | Q-buffer threshold traces. |
| `results/sbuf_traces_*_Mq.csv` | S-buffer level traces. |
| `results/*_SKR.csv` | GS-LEO secure key rate trace, generated by the SECOQC-LEO example. |

Before a clean experiment, old outputs can be removed with:

```bash
rm -f results/*.csv results_agg/*.csv
```

## Notes for reproducible runs

For paired comparisons, use the same `seed` and `rngRun` for both compared scenarios. For example, compare:

```bash
--scenario=A0  --seed=100 --rngRun=1
--scenario=A20 --seed=100 --rngRun=1
```

This keeps the stochastic part of the simulation aligned and makes the A20-A0 difference easier to evaluate.

For multi-run validation, vary `rngRun` while keeping the same parameter set. Example:

```bash
for r in $(seq 1 10); do
  ./ns3 run "scratch/examples_secoqc_leo_qos_multiapp --scenario=A0  --trafficMode=multi --NumberOfKeyToFetchFromKMS=3 --seed=100 --rngRun=$r"
  ./ns3 run "scratch/examples_secoqc_leo_qos_multiapp --scenario=A20 --trafficMode=multi --NumberOfKeyToFetchFromKMS=3 --seed=100 --rngRun=$r"
done
```

## Authors

Original QKDNetSim is maintained by:

- Department of Telecommunications, Faculty of Electrical Engineering, University of Sarajevo, Bosnia and Herzegovina
- Department of Telecommunications, VSB - Technical University of Ostrava, Czech Republic

Original QKDNetSim main developers:

- Emir Dervisevic
- Miroslav Voznak
- Miralem Mehic

Experimental QoS scenarios and modified simulation examples:

- Filip Lauterbach, VSB - Technical University of Ostrava

## Cite

If you use QKDNetSim, please cite the relevant original QKDNetSim publications:

- Dervisevic, E., Voznak, M. and Mehic, M., 2024. Large-Scale Quantum Key Distribution Network Simulator. *Journal of Optical Communications and Networking*. DOI: https://www.doi.org/10.1364/JOCN.503356
- Dervisevic, E., Tankovic, A., Kaljic, E., Voznak, M. and Mehic, M., 2025. Design of a Key Management System for Efficient Key Supply in Quantum Key Distribution Networks. *Journal of Optical Communications and Networking*. DOI: https://www.doi.org/10.1364/JOCN.577670
- Dervisevic, E., Tankovic, A., Fazel, E., Kompella, R., Fazio, P., Voznak, M. and Mehic, M., 2025. Quantum Key Distribution Networks - Key Management: A Survey. *ACM Computing Surveys*, 57(10), pp. 1-36. DOI: https://www.doi.org/10.1145/3730575
- Mehic, M., Dervisevic, E., Burdiak, P., Lipovac, V., Fazio, P. and Voznak, M., 2024. Emulation of Quantum Key Distribution Networks. *IEEE Network*, 39(1), pp. 116-123. DOI: https://www.doi.org/10.1109/MNET.2024.3398404
- Mehic, M., Dervisevic, E., Fazio, P. and Voznak, M., 2025. Virtual Quantum Key Distribution Network Ecosystem: The National Czech QKD Network. *IEEE Network*, 39(3), pp. 173-179. DOI: https://www.doi.org/10.1109/MNET.2025.3540705

## Acknowledgment

This repository is derived from QKDNetSim research infrastructure. The modified examples are intended for academic evaluation of QoS mechanisms in QKD networks, especially in relay-dependent and satellite-assisted scenarios.
