# Predictive multipath routing for FANETs

NS-3.40 implementation and evaluation of AOMDV, PM-AOMDV and a predictive multipath scheme that repairs routes before their links break.

## Workflow

Edit on Windows, push with VS Code, run on the VM, pull the results back for analysis.

### 1. Windows (VS Code terminal)

```powershell
cd E:\CODE\PM-AOMDV\pm-aomdv
git add fanet-multipath
git commit -m "Describe the change"
git push origin main
```

### 2. VM

First time:

```bash
sudo apt-get update
sudo apt-get install -y git g++ cmake ninja-build tmux python3-pandas python3-scipy python3-matplotlib
git clone https://github.com/Letronghien/pm-aomdv.git ~/fanet
cd ~/fanet/fanet-multipath
bash scripts/install.sh          # separate NS-3 tree in ~/ns3-mp, build, self-test
```

Later: `cd ~/fanet/fanet-multipath && git pull`, and repeat `install.sh` if `src/` changed.

Run everything (simulate, analyse, compress, push, **power off**) inside tmux:

```bash
tmux new -s sim
bash scripts/auto_run.sh pilot   # 3 seeds; then: full (30 seeds)
```

Detach with Ctrl-b d, return with `tmux attach -t sim`, and check progress with `bash scripts/run_campaign.sh status`. Use `--keep-on` to leave the VM running. During the last 2 minutes `sudo shutdown -c` cancels the power-off.

After an interruption repeat the same command; finished runs are skipped. The scripts refuse to run if the source changed without a rebuild, or if the result directory belongs to another code version.

`git push` needs a GitHub personal access token with write access to this repository. Never store the token in a file of the repository.

### 3. Analysis

After `git pull`, `results/<pilot|full>/` contains `report.txt` (summary), `all_runs.csv`, `summary.csv`, `comparisons.csv`, the figures and `raw_*.tar.gz` (individual runs). To repeat the analysis:

```bash
python3 scripts/analyze.py results/full/all_runs.csv
```

## Protocols (`--protocol`)

| Name | Description |
|---|---|
| AODV | stock NS-3 module |
| AOMDV | multipath, shortest path first |
| PMAOMDV | roulette wheel with weights exp(-λ(1 - LLT/l_max)) / hop^β |
| MAXLLT | multipath, largest link lifetime (LLT) first |
| RANDOM | multipath, uniformly random |
| SIGNAL | as PREDICT, but a link is ending when the received power is below a threshold (preemptive routing after Goff et al.); no position data |
| **PREDICT** | **predictive multipath, see below** |

### PREDICT

1. **Path selection:** the shortest path that is predicted to last at least `warnTime` (2 s); if there is none, the longest-lasting path.
2. **Early warning:** a relay whose next link has less than `warnTime` left sends an RWARN message (12 bytes plus a 1-byte type) towards the source, at most once per second and flow. A node on the way that has a lasting alternative switches to it and stops the warning.
3. **Discovery before the break:** the source sends an early RREQ while the old route still carries data. Only the destination answers; the TTL is the current hop count plus 2.
4. **Link filter:** early RREQs received over links with less than `minLinkLlt` (4 s) left are ignored, so that the new route does not reuse an ending link.

Preemptive routing is an established idea in the literature. A paper must compare against it and state the difference before claiming novelty.

## Experiments

| | Variation |
|---|---|
| E0 | light load: 20 nodes, 5 m/s, 3 flows |
| E1 | 30, 50, 80, 100 nodes |
| E2 | 5, 10, (15), 20, 30 m/s |
| E3 | 5, (10), 20, 30 flows |
| E4 | `warnTime` 1, 3, 4 s; R_s 450, 500, 650 m |
| E5 | without early discovery, warnings, link filter or salvaging |
| E6 | GPS error 5, 10, 20 m; Nakagami fading m=3; 8 failed nodes |

`extra` adds the SIGNAL baseline for E0-E3 and E6, E7 (one path per destination) and E8 (signal threshold). It uses the seeds of `full`, so the two result sets can be paired.

Baseline: 50 nodes, 15 m/s, 10 flows, 2000 × 2000 × 200 m, 300 s. Evaluation seeds are 1-30. **Parameters were chosen on seeds from 1001 upwards** (`dev/`), never on evaluation seeds.

## Modelling choices to report

- IEEE 802.11a at 6 Mbps, 20 dBm, Friis; the radio range is about 580 m and the predictor assumes R_s = 550 m.
- At most 3 paths; alternatives are at most 1 hop longer, with distinct next hops and distinct last hops.
- All multipath variants re-send packets dropped by the MAC over a remaining path (at most 3 times).
- Static ARP for all protocols. GPS error is Gaussian noise on the advertised position and velocity.
- Metrics count data packets only, at the application layer. All protocols see the same trajectories and traffic for a given seed; tests are therefore paired, with Holm correction.
- Delay is defined for received packets only: a protocol that delivers more of the difficult packets may show a higher mean delay. Read delay together with PDR.
