#!/bin/bash
# Generate ablation + v2 jobs for E1 + E2 only
# Protocols: AODV, AOMDV, PMAOMDV, PMAOMDV2, MaxLLT, PMAOMDV2M
# 6 protocols × 4 conditions × 2 experiments × 30 seeds = 1440 jobs

QUEUE=~/pm-aomdv/queue_paper
NS3=~/pm-aomdv/ns3-src/ns-allinone-3.40/ns-3.40
RESULTS=~/pm-aomdv/results/ablation

mkdir -p "$QUEUE" "$RESULTS"
> "$QUEUE/pending.txt"
> "$QUEUE/done.txt"

PROTOS="AODV AOMDV PMAOMDV PMAOMDV2 MaxLLT PMAOMDV2M"
SEEDS=30

# E1: Network Density
for PROTO in $PROTOS; do
  for N in 30 50 80 100; do
    TAG="E1_n${N}"
    for SEED in $(seq 1 $SEEDS); do
      echo "$PROTO $SEED $TAG --nNodes=$N --speedMean=15 --nFlows=15 --nFailed=0 --failFraction=0.5" >> "$QUEUE/pending.txt"
    done
  done
done

# E2: UAV Speed
for PROTO in $PROTOS; do
  for V in 5 10 15 20; do
    TAG="E2_v${V}"
    for SEED in $(seq 1 $SEEDS); do
      echo "$PROTO $SEED $TAG --nNodes=80 --speedMean=$V --nFlows=15 --nFailed=0 --failFraction=0.5" >> "$QUEUE/pending.txt"
    done
  done
done

TOTAL=$(wc -l < "$QUEUE/pending.txt")
echo "Generated $TOTAL jobs (expect 1440)"
echo "Results → $RESULTS"
echo ""
echo "Run with: bash ~/pm-aomdv/run_full_paper.sh --resume"
