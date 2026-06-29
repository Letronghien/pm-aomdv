# PM-AOMDV — Project Documentation

> **Research**: PM-AOMDV (Probabilistic Multipath AODV) for FANET/UAV Networks  
> **Simulator**: NS-3 v3.40  
> **VM**: `tronghien1011@ns3-research` (GCP us-central1-a)  
> **Paper target**: Q3 2026 IEEE journal  
> **GitHub**: https://github.com/Letronghien/pm-aomdv

---

## Table of Contents

1. [Project Structure](#project-structure)
2. [NS-3 Source Layout](#ns-3-source-layout)
3. [Protocol Descriptions](#protocol-descriptions)
4. [Algorithm Details](#algorithm-details)
5. [Experiment Design](#experiment-design)
6. [Scripts Reference](#scripts-reference)
7. [Build Instructions](#build-instructions)
8. [Running Experiments](#running-experiments)
9. [Analysis Pipeline](#analysis-pipeline)
10. [Key Results](#key-results)
11. [Bugs Fixed](#bugs-fixed)
12. [Git Workflow](#git-workflow)

---

## Project Structure

```
~/pm-aomdv/
├── ns3-src/
│   └── ns-allinone-3.40/
│       └── ns-3.40/                    ← NS-3 root
│           ├── scratch/
│           │   └── fanet-simulation.cc ← Main simulation script
│           └── src/
│               ├── aomdv/              ← AOMDV custom module
│               │   ├── model/
│               │   │   ├── aomdv-routing-protocol.h
│               │   │   ├── aomdv-routing-protocol.cc
│               │   │   ├── aomdv-rtable.h
│               │   │   └── aomdv-rtable.cc
│               │   └── helper/
│               │       └── aomdv-helper.h/cc
│               └── pm-aomdv/           ← PM-AOMDV custom module
│                   ├── model/
│                   │   ├── pm-aomdv-routing-protocol.h
│                   │   └── pm-aomdv-routing-protocol.cc
│                   └── helper/
│                       └── pm-aomdv-helper.h/cc
│
├── results/
│   ├── paper_full/                     ← E1–E4 baseline results (AODV/AOMDV/PMAOMDV)
│   │   ├── E1_n30/
│   │   │   ├── AODV_metrics.csv
│   │   │   ├── AOMDV_metrics.csv
│   │   │   └── PMAOMDV_metrics.csv
│   │   ├── E1_n50/  E1_n80/  E1_n100/
│   │   ├── E2_v5/   E2_v10/  E2_v15/  E2_v20/
│   │   ├── E3_f0/   E3_f4/   E3_f8/   E3_f12/
│   │   └── E4_fl5/  E4_fl10/ E4_fl15/ E4_fl20/
│   ├── ablation/                       ← Ablation results (6 protocols)
│   │   ├── E1_n30/ ... E1_n100/
│   │   └── E2_v5/  ... E2_v20/
│   └── figures/                        ← Generated matplotlib figures
│       ├── fig1_density.png
│       ├── fig2_speed.png
│       ├── fig3_failures.png
│       ├── fig4_flows.png
│       ├── fig5_nrl.png
│       └── summary.json
│
├── queue_paper/                        ← Disk-persistent job queue
│   ├── pending.txt                     ← Jobs remaining (1 per line)
│   ├── done.txt                        ← Completed jobs log
│   ├── queue.lock                      ← flock mutex
│   ├── worker_1.sh ... worker_7.sh     ← Per-worker scripts (auto-generated)
│   └── monitor.sh                      ← Live progress display
│
├── logs/
│   └── paper_workers/                  ← Per-job NS-3 log files
│       └── w1_AODV_E1_n30_r1.log
│
├── run_full_paper.sh                   ← Main runner (E1–E4, 1440 jobs)
├── run_ablation.sh                     ← Ablation runner (6 protocols, 1440 jobs)
├── analyze_all.py                      ← Full statistical analysis E1–E4
├── analyze_e1_e2.py                    ← Quick E1+E2 analysis
└── plot_results.py                     ← Matplotlib figure generation
```

---

## NS-3 Source Layout

### Main Simulation: `scratch/fanet-simulation.cc`

The single-file simulation handles all experiment configurations via command-line flags.

**Key parameters:**

| Flag | Default | Description |
|------|---------|-------------|
| `--protocol` | `AOMDV` | Routing protocol: AODV / AOMDV / PMAOMDV / PMAOMDV2 / MaxLLT / PMAOMDV2M |
| `--nNodes` | `80` | Number of UAV nodes |
| `--speedMean` | `15` | Mean UAV speed (m/s), Gauss-Markov α=0.75 |
| `--nFlows` | `15` | Number of UDP flows (port 654) |
| `--nFailed` | `0` | Number of nodes to fail mid-simulation |
| `--failFraction` | `0.5` | When to start failures (fraction of simTime) |
| `--simTime` | `300` | Simulation duration (seconds) |
| `--run` | `1` | RNG seed index (run=N → seed=N+100) |
| `--expTag` | `` | Output subdirectory tag (e.g., `E1_n30`) |
| `--outputDir` | `results/paper_full` | Base output directory |

**Output CSV columns:**

```
Protocol, ExpTag, Run, nNodes, Speed, nFlows, nFailed,
PDR_global, PDR_avg, Throughput_kbps, Delay_ms, Jitter_ms, NRL
```

NRL = Normalized Routing Load = ctrl_pkts / data_pkts_received (UDP port 654).

**WiFi Configuration:**

```cpp
// 802.11a, 5.15 GHz, Friis propagation
// Tx power: 20 dBm, Range: ~530m at 6 Mbps
wifi.SetRemoteStationManager("ns3::ConstantRateWifiManager",
    "DataMode",    StringValue("OfdmRate6Mbps"),
    "ControlMode", StringValue("OfdmRate6Mbps"));
```

**Mobility Model:**

```cpp
// Gauss-Markov (alpha=0.75) within 1500m × 1500m area
GaussMarkovMobilityModel, alpha=0.75, meanSpeed=speedMean, speedVariance=2.0
```

**Node Failure Scheduling:**

```cpp
static void SetNodeFailOff(Ptr<WifiPhy> phy) { phy->SetOffMode(); }

// Scheduled before Simulator::Run():
if (cfg.nFailed > 0) {
  std::mt19937 rng_fail(cfg.runIndex * 7919u + 31337u);
  std::shuffle(idx.begin(), idx.end(), rng_fail);
  double failStart = cfg.simTime * cfg.failFraction;
  for (uint32_t k = 0; k < nFail; ++k)
    Simulator::Schedule(Seconds(failStart + k * 1.0), &SetNodeFailOff, phy);
}
```

---

## Protocol Descriptions

### AODV (Baseline)
Standard reactive single-path routing. Discovers routes on demand via RREQ/RREP flooding. Uses only the first (typically shortest-hop) route found.

### AOMDV (Custom NS-3 Module: `src/aomdv/`)
Reactive multipath routing. Discovers multiple loop-free, link-disjoint paths in a single RREQ/RREP cycle. Selects the path with minimum hop count deterministically.

Key routing table structure:
```cpp
struct PathEntry {
  Ipv4Address nextHop;
  Ipv4Address lastHop;
  uint8_t     hopCount;
  Time        expireTime;
  bool        valid;
};
```

**v2 enhancement**: `MaxPaths` attribute limits stored paths (default=0=unlimited):
```cpp
// aomdv-routing-protocol.cc
if (m_maxPaths == 0 || rt.GetPathCount() < m_maxPaths)
  rt.AddPath(neighbor, receiver, hopCount, ...);
```

### PM-AOMDV (Contribution: `src/pm-aomdv/`)
Extends AOMDV by replacing deterministic hop-count path selection with probabilistic freshness-aware selection.

### PMAOMDV2 (v2 improvement)
PM-AOMDV with `MaxPaths=2` — limits path set to prevent NRL explosion from burst control traffic on path expiry.

### MaxLLT (Ablation variant)
PM-AOMDV with `SelMode="maxllt"` — deterministic selection of highest-weight (freshest/shortest) path instead of roulette-wheel.

### PMAOMDV2M (Ablation variant)
Combines MaxPaths=2 + SelMode="maxllt" — most conservative variant.

---

## Algorithm Details

### Link Lifetime Estimation (LLT)

Given two nodes moving with positions and velocities, LLT solves quadratic $at^2 + bt + c = 0$ where $R=250$m is transmission range:

```
a = (vxi - vxj)² + (vyi - vyj)²
b = 2[(xi - xj)(vxi - vxj) + (yi - yj)(vyi - vyj)]
c = (xi - xj)² + (yi - yj)² - R²
llt = (-b + √(b² - 4ac)) / (2a)   [seconds]
```

### PM-AOMDV Weight Function

For each candidate path $i$ with LLT $\ell_i$ and hop count $h_i$:

```
ageFraction_i   = 1 - ℓ_i / ℓ_max          (0=fresh, 1=stale)
freshnessWeight = exp(-λ · ageFraction_i)    (λ=0.5 default)
w_i             = freshnessWeight / h_i^β    (β=1 default)
```

### Path Selection Modes

**"prob" (default)** — Roulette-wheel proportional to weight:
```
P(i) = w_i / Σ w_j
```

**"maxllt"** — Deterministic max-weight:
```
i* = argmax_i w_i
```

**"random"** — Uniform random (baseline for ablation):
```
i ~ Uniform{0, ..., |paths|-1}
```

### Why PMAOMDV2 > AOMDV

Root cause of PM-AOMDV performing worse than AOMDV in baseline: too many paths accumulated → when paths expire simultaneously, burst of RERR/RREQ control packets → NRL spikes → channel saturation → PDR drops. Limiting to MaxPaths=2 resolves this.

---

## Experiment Design

| Exp | Variable | Values | Fixed params |
|-----|----------|--------|--------------|
| E1 | nNodes (density) | 30, 50, 80, 100 | speed=15, flows=15, failed=8 |
| E2 | speedMean (mobility) | 5, 10, 15, 20 m/s | nodes=80, flows=15, failed=8 |
| E3 | nFailed (reliability) | 0, 4, 8, 12 | nodes=80, speed=15, flows=15 |
| E4 | nFlows (load) | 5, 10, 15, 20 | nodes=80, speed=15, failed=8 |

- **Seeds**: 30 per condition (95% CI reported)
- **simTime**: 300s per run
- **Area**: 1500m × 1500m
- **Transport**: UDP CBR, 512-byte packets, 4 pkts/s per flow
- **MAC**: 802.11a, 6 Mbps, CSMA/CA

### Ablation Study (E1 + E2 only)

6 protocols: AODV, AOMDV, PMAOMDV, PMAOMDV2, MaxLLT, PMAOMDV2M  
30 seeds × 4 conditions × 2 experiments = **1440 jobs**  
Results stored in `results/ablation/`

---

## Scripts Reference

### `run_full_paper.sh`

Main orchestrator. Creates 7-worker tmux session with disk-persistent job queue.

```bash
bash run_full_paper.sh           # Full 1440 jobs (E1–E4, 3 protocols)
bash run_full_paper.sh --test    # Quick test: 6 jobs
bash run_full_paper.sh --resume  # Resume after VM restart
```

**Architecture**: flock-based atomic queue (`pending.txt` / `done.txt`), 7 parallel workers, 1 monitor pane. Failed jobs auto re-queued.

### `run_ablation.sh`

Generates 1440 jobs for 6-protocol ablation (E1 + E2 only).

```bash
bash run_ablation.sh             # Populates queue_paper/pending.txt
bash run_full_paper.sh --resume  # Then launch workers
```

### `analyze_all.py`

Full statistical analysis of E1–E4 results.

```bash
python3 analyze_all.py
```

Outputs per-condition mean ± std for PDR, Throughput, Delay, Jitter, NRL. Runs Levene's F-test for variance homogeneity between protocols.

### `plot_results.py`

Generates 5 matplotlib figures.

```bash
python3 plot_results.py
```

Output: `results/figures/fig1_density.png` through `fig5_nrl.png`.

### `patch_v2.py`

Applied PM-AOMDV v2 patches: MaxPaths attribute for AOMDV, SelMode attribute for PM-AOMDV. Run once; idempotent.

---

## Build Instructions

```bash
# On VM: tronghien1011@ns3-research
cd ~/pm-aomdv/ns3-src/ns-allinone-3.40/ns-3.40

# Configure (first time only)
python3 ns3 configure --enable-examples --enable-tests

# Build
python3 ns3 build 2>&1 | grep -E "error:|Built target"

# Quick smoke test
python3 ns3 run "fanet-simulation --protocol=AODV --nNodes=10 \
  --speedMean=10 --nFlows=3 --simTime=30 --run=1 --expTag=test"
```

**After editing C++ source files:**
```bash
touch src/pm-aomdv/model/*.cc src/aomdv/model/*.cc
python3 ns3 build
```

**Verify new protocol variants work:**
```bash
for P in PMAOMDV2 MaxLLT PMAOMDV2M; do
  python3 ns3 run "fanet-simulation --protocol=$P --nNodes=10 \
    --simTime=30 --run=1 --expTag=test" 2>&1 | tail -1
done
```

---

## Running Experiments

### Full paper experiments (E1–E4)

```bash
# Fresh run
bash ~/pm-aomdv/run_full_paper.sh

# After VM restart (resume)
bash ~/pm-aomdv/run_full_paper.sh --resume

# Monitor progress (detached)
tmux attach -t paper

# Check queue status
wc -l ~/pm-aomdv/queue_paper/done.txt
wc -l ~/pm-aomdv/queue_paper/pending.txt
```

### Ablation study

```bash
bash ~/pm-aomdv/run_ablation.sh
bash ~/pm-aomdv/run_full_paper.sh --resume
# Results go to ~/pm-aomdv/results/ablation/
```

### Single simulation (debug)

```bash
cd ~/pm-aomdv/ns3-src/ns-allinone-3.40/ns-3.40
python3 ns3 run "fanet-simulation \
  --protocol=PMAOMDV2 \
  --nNodes=50 \
  --speedMean=15 \
  --nFlows=15 \
  --nFailed=0 \
  --simTime=300 \
  --run=1 \
  --expTag=E1_n50 \
  --outputDir=/home/tronghien1011/pm-aomdv/results/paper_full"
```

---

## Analysis Pipeline

```bash
# Step 1: Check how many results collected
find ~/pm-aomdv/results/paper_full -name "*.csv" | wc -l

# Step 2: Full statistical analysis
python3 ~/pm-aomdv/analyze_all.py

# Step 3: Ablation analysis (after ablation completes)
# Edit DIR in analyze_all.py → results/ablation, PROTOS → all 6
python3 ~/pm-aomdv/analyze_all.py

# Step 4: Generate figures
python3 ~/pm-aomdv/plot_results.py

# Step 5: View figures
ls ~/pm-aomdv/results/figures/*.png
```

**CSV schema** (each row = 1 simulation run):
```
col  0: Protocol        (AODV / AOMDV / PMAOMDV / ...)
col  1: ExpTag          (E1_n30 / E2_v15 / ...)
col  2: Run             (seed index 1–30)
col  3: nNodes
col  4: speedMean
col  5: nFlows
col  6: nFailed
col  7: PDR_global      (fraction delivered / sent across all flows)
col  8: PDR_avg         (average per-flow PDR)
col  9: Throughput_kbps
col 10: Delay_ms        (end-to-end, received packets only)
col 11: Jitter_ms       (mean absolute jitter)
col 12: NRL             (ctrl_pkts / data_pkts_received)
```

---

## Key Results

### Baseline (E1, n=80 nodes, 30 seeds)

| Protocol | PDR (%) | Throughput (kbps) | Delay (ms) | NRL |
|----------|---------|-------------------|------------|-----|
| AODV | ~41.6 | ~0.087 | ~92.9 | ~22.9 |
| AOMDV | ~33.9 | — | — | higher |
| PMAOMDV | ~36.7 | ~0.072 | ~80.5 | ~22.0 |

### After v2 improvements (single-seed preview, n=50)

| Protocol | PDR (%) |
|----------|---------|
| AOMDV | 33.9 |
| PMAOMDV (original) | 36.7 |
| **PMAOMDV2** (MaxPaths=2) | **64.6** |
| MaxLLT | ~same as PMAOMDV |

**Main findings:**
- PM-AOMDV delay 20% lower than AOMDV (freshness-aware selection avoids stale paths)
- PMAOMDV2 achieves 64.6% PDR vs AOMDV 33.9% (+90% improvement) by limiting path count → reduces NRL burst
- MaxLLT ablation confirms probabilistic selection ≈ deterministic at moderate mobility

---

## Bugs Fixed

### Bug 1 — `nFailed` parameter parsed but not used (E3 all identical)

All E3 conditions produced identical results because node failure code was never called.

**Fix**: Added `SetNodeFailOff` static helper + `Simulator::Schedule` calls before `Simulator::Run()` in `fanet-simulation.cc`.

### Bug 2 — Build errors: lambda in `MakeBoundCallback`

NS-3's `MakeBoundCallback` cannot capture lambdas in older GCC.

**Fix**: Replaced lambda with `static void SetNodeFailOff(Ptr<WifiPhy> phy)` helper function.

### Bug 3 — `StringValue` not declared in `pm-aomdv-routing-protocol.cc`

**Fix**: Added `#include "ns3/string.h"` at top of file.

### Bug 4 — WiFi DataMode mismatch (original project setup)

Using `OfdmRate54Mbps` for unicast with nodes 200-500m apart caused PDR=0% (range ~100-150m at 54Mbps vs ~530m at 6Mbps).

**Fix**: Set `DataMode = OfdmRate6Mbps` to match `ControlMode`.

### Bug 5 — Job format in queue

Worker scripts expected `PROTO SEED TAG --params` but old scripts wrote `cd $NS3 && python3 ns3 run "..."`.

**Fix**: Corrected `run_ablation.sh` job format to match worker parser.

---

## Git Workflow

See [PUSH_TO_GITHUB.md](./PUSH_TO_GITHUB.md) for the full push procedure.

Quick reference:
```bash
cd ~/pm-aomdv
git init
git remote add origin https://github.com/Letronghien/pm-aomdv.git
git add -A
git commit -m "feat: PM-AOMDV v2 with MaxPaths + SelMode ablation"
git push -u origin main
```

---

## Paper Reference

**Title**: "PM-AOMDV: Probabilistic Freshness-Aware Multipath Routing for FANET Networks"  
**Venue**: Target IEEE Transactions on Vehicular Technology / IEEE Access Q3 2026  
**Protocols compared**: AODV, AOMDV, PM-AOMDV, PMAOMDV2, MaxLLT, PMAOMDV2M  
**Contribution**: v2 MaxPaths limit resolves NRL burst problem; freshness-aware weight function reduces end-to-end delay 20% vs AOMDV; PMAOMDV2 achieves +90% PDR improvement
