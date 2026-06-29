#!/usr/bin/env bash
# =============================================================================
# run_full_paper.sh — PM-AOMDV QoS Paper Parallel Runner
#
# 4 experiments × 3 protocols × 30 seeds = 1,440 jobs total
# 7 workers song song trong tmux, queue lưu disk (resume được)
#
# E1 — Density  : nNodes    = {30, 50, 80, 100}   (speed=15, flows=15, failed=8)
# E2 — Speed    : speedMean = {5, 10, 15, 20} m/s  (nodes=80, flows=15, failed=8)
# E3 — Failures : nFailed   = {0, 4, 8, 12}        (nodes=80, speed=15, flows=15)
# E4 — Flows    : nFlows    = {5, 10, 15, 20}       (nodes=80, speed=15, failed=8)
#
# Sử dụng:
#   bash run_full_paper.sh --test      # 6 seeds × E1_n80 × AOMDV+PMAOMDV
#   bash run_full_paper.sh             # full 1440 jobs (~12h overnight)
#   bash run_full_paper.sh --resume    # tiếp tục nếu VM bị tắt giữa chừng
# =============================================================================

set -euo pipefail

HOME_DIR="/home/tronghien1011"
PROJECT_DIR="$HOME_DIR/pm-aomdv"
NS3_ROOT="$PROJECT_DIR/ns3-src/ns-allinone-3.40/ns-3.40"
RESULTS_DIR="$PROJECT_DIR/results/paper_full"
QUEUE_DIR="$PROJECT_DIR/queue_paper"
LOGS_DIR="$PROJECT_DIR/logs/paper_workers"

N_WORKERS=7
SESSION="paper"
TEST_MODE=false
RESUME=false
SIMTIME=300

while [[ $# -gt 0 ]]; do
  case $1 in
    --test)   TEST_MODE=true; shift ;;
    --resume) RESUME=true;    shift ;;
    *) echo "Unknown arg: $1"; exit 1 ;;
  esac
done

G='\033[0;32m'; B='\033[0;34m'; C='\033[0;36m'
Y='\033[1;33m'; R='\033[0;31m'; N='\033[0m'; BOLD='\033[1m'

# =============================================================================
# Tạo job queue — lưu vào disk
# Job format: PROTOCOL RUN EXPTAG --param1=v1 --param2=v2 ...
# =============================================================================
generate_jobs() {
  local JOBS_FILE="$QUEUE_DIR/pending.txt"
  local DONE_FILE="$QUEUE_DIR/done.txt"
  local PROTOS=("AODV" "AOMDV" "PMAOMDV")
  local SEEDS=30

  # Default params
  local DEF_NODES=80
  local DEF_SPEED=15
  local DEF_FLOWS=15
  local DEF_FAILED=8
  local DEF_FAILFRAC=0.5

  mkdir -p "$QUEUE_DIR" "$RESULTS_DIR" "$LOGS_DIR"
  touch "$QUEUE_DIR/queue.lock"

  if [[ "$RESUME" == true && -f "$JOBS_FILE" ]]; then
    local P=$(wc -l < "$JOBS_FILE")
    local D=$(wc -l < "$DONE_FILE" 2>/dev/null || echo 0)
    echo -e "${Y}[RESUME]${N} Còn ${P} jobs pending, đã xong ${D}"
    return
  fi

  > "$JOBS_FILE"
  > "$DONE_FILE"

  if [[ "$TEST_MODE" == true ]]; then
    for PROTO in AOMDV PMAOMDV; do
      for RUN in 1 2 3; do
        echo "$PROTO $RUN E1_n80 --nNodes=80 --speedMean=15 --nFlows=15 --nFailed=8 --failFraction=0.5" >> "$JOBS_FILE"
      done
    done
    echo -e "${Y}[TEST]${N} 6 jobs tạo xong"
    return
  fi

  local COUNT=0

  # ── E1: Network Density ────────────────────────────────────────────────────
  for N in 30 50 80 100; do
    TAG="E1_n${N}"
    for PROTO in "${PROTOS[@]}"; do
      for RUN in $(seq 1 $SEEDS); do
        echo "$PROTO $RUN $TAG --nNodes=$N --speedMean=$DEF_SPEED --nFlows=$DEF_FLOWS --nFailed=$DEF_FAILED --failFraction=$DEF_FAILFRAC" >> "$JOBS_FILE"
        COUNT=$((COUNT+1))
      done
    done
  done

  # ── E2: Mobility Speed ─────────────────────────────────────────────────────
  for V in 5 10 15 20; do
    TAG="E2_v${V}"
    for PROTO in "${PROTOS[@]}"; do
      for RUN in $(seq 1 $SEEDS); do
        echo "$PROTO $RUN $TAG --nNodes=$DEF_NODES --speedMean=$V --nFlows=$DEF_FLOWS --nFailed=$DEF_FAILED --failFraction=$DEF_FAILFRAC" >> "$JOBS_FILE"
        COUNT=$((COUNT+1))
      done
    done
  done

  # ── E3: Node Failure Rate ──────────────────────────────────────────────────
  for F in 0 4 8 12; do
    TAG="E3_f${F}"
    for PROTO in "${PROTOS[@]}"; do
      for RUN in $(seq 1 $SEEDS); do
        echo "$PROTO $RUN $TAG --nNodes=$DEF_NODES --speedMean=$DEF_SPEED --nFlows=$DEF_FLOWS --nFailed=$F --failFraction=$DEF_FAILFRAC" >> "$JOBS_FILE"
        COUNT=$((COUNT+1))
      done
    done
  done

  # ── E4: Traffic Load ───────────────────────────────────────────────────────
  for FL in 5 10 15 20; do
    TAG="E4_fl${FL}"
    for PROTO in "${PROTOS[@]}"; do
      for RUN in $(seq 1 $SEEDS); do
        echo "$PROTO $RUN $TAG --nNodes=$DEF_NODES --speedMean=$DEF_SPEED --nFlows=$FL --nFailed=$DEF_FAILED --failFraction=$DEF_FAILFRAC" >> "$JOBS_FILE"
        COUNT=$((COUNT+1))
      done
    done
  done

  echo -e "${G}[QUEUE]${N} $COUNT jobs → $JOBS_FILE"
  echo -e "  E1 (density) : $((4*3*SEEDS)) jobs  [nodes: 30/50/80/100]"
  echo -e "  E2 (speed)   : $((4*3*SEEDS)) jobs  [speed: 5/10/15/20 m/s]"
  echo -e "  E3 (failures): $((4*3*SEEDS)) jobs  [nFailed: 0/4/8/12]"
  echo -e "  E4 (flows)   : $((4*3*SEEDS)) jobs  [flows: 5/10/15/20]"
  echo -e "  Total: ${Y}$COUNT jobs${N} | $N_WORKERS workers | simTime=${SIMTIME}s | ~12h"
}

# =============================================================================
# Worker script — viết ra disk, chạy độc lập
# =============================================================================
write_worker() {
  local WID=$1
  cat > "$QUEUE_DIR/worker_${WID}.sh" << WEOF
#!/usr/bin/env bash
WID=$WID
NS3_ROOT="/home/tronghien1011/pm-aomdv/ns3-src/ns-allinone-3.40/ns-3.40"
RESULTS_DIR="/home/tronghien1011/pm-aomdv/results/paper_full"
QUEUE_DIR="/home/tronghien1011/pm-aomdv/queue_paper"
LOGS_DIR="/home/tronghien1011/pm-aomdv/logs/paper_workers"
JOBS_FILE="\$QUEUE_DIR/pending.txt"
DONE_FILE="\$QUEUE_DIR/done.txt"
LOCK="\$QUEUE_DIR/queue.lock"
SIMTIME=$SIMTIME

G='\033[0;32m'; R='\033[0;31m'; Y='\033[1;33m'; C='\033[0;36m'; N='\033[0m'

echo -e "\${C}[W\${WID}]\${N} Start @ \$(date '+%H:%M:%S')"
cd "\$NS3_ROOT"

DONE_LOCAL=0
FAIL_LOCAL=0

while true; do
  # Lấy 1 job atomic với flock
  JOB=\$(
    flock -x "\$LOCK" bash -c '
      LINE=\$(head -1 "'\$JOBS_FILE'" 2>/dev/null)
      [[ -n "\$LINE" ]] && sed -i "1d" "'\$JOBS_FILE'" && echo "\$LINE"
    '
  )
  [[ -z "\$JOB" ]] && break

  # Parse: PROTOCOL RUN EXPTAG --extra_args...
  PROTO=\$(echo "\$JOB" | awk '{print \$1}')
  RUN=\$(  echo "\$JOB" | awk '{print \$2}')
  TAG=\$(  echo "\$JOB" | awk '{print \$3}')
  EXTRA=\$(echo "\$JOB" | cut -d' ' -f4-)

  REMAINING=\$(wc -l < "\$JOBS_FILE" 2>/dev/null || echo 0)
  DONE_TOTAL=\$(wc -l < "\$DONE_FILE" 2>/dev/null || echo 0)

  echo -e "\${C}[W\${WID}]\${N} \${Y}\${PROTO}\${N} \${TAG} run=\${RUN}  (q=\${REMAINING} done=\${DONE_TOTAL})"

  LOG="\$LOGS_DIR/w\${WID}_\${PROTO}_\${TAG}_r\${RUN}.log"
  mkdir -p "\$LOGS_DIR"
  T0=\$(date +%s)

  python3 ns3 run \
    "fanet-simulation \
     --protocol=\$PROTO \
     --run=\$RUN \
     --expTag=\$TAG \
     --simTime=\$SIMTIME \
     --outputDir=\$RESULTS_DIR \
     \$EXTRA" \
    > "\$LOG" 2>&1
  STATUS=\$?

  ELAPSED=\$(( \$(date +%s) - T0 ))

  if [[ \$STATUS -eq 0 ]]; then
    # Ghi vào done.txt → lưu disk
    flock -x "\$LOCK" bash -c "echo '\$JOB \$(date +%s)' >> '\$DONE_FILE'"
    DONE_LOCAL=\$((DONE_LOCAL+1))
    echo -e "\${G}[W\${WID}] ✓\${N} \${PROTO} \${TAG} r\${RUN} (\${ELAPSED}s)"
  else
    FAIL_LOCAL=\$((FAIL_LOCAL+1))
    echo -e "\${R}[W\${WID}] ✗\${N} \${PROTO} \${TAG} r\${RUN} FAIL → re-queue"
    # Đặt lại vào cuối queue để retry khi resume
    flock -x "\$LOCK" bash -c "echo '\$JOB' >> '\$JOBS_FILE'"
  fi
done

echo -e "\${G}[W\${WID}]\${N} Done: \${DONE_LOCAL} OK / \${FAIL_LOCAL} fail @ \$(date '+%H:%M:%S')"
WEOF
  chmod +x "$QUEUE_DIR/worker_${WID}.sh"
}

# =============================================================================
# Monitor script — hiển thị progress real-time
# =============================================================================
write_monitor() {
  cat > "$QUEUE_DIR/monitor.sh" << 'MEOF'
#!/usr/bin/env bash
QUEUE_DIR="/home/tronghien1011/pm-aomdv/queue_paper"
RESULTS_DIR="/home/tronghien1011/pm-aomdv/results/paper_full"

G='\033[0;32m'; B='\033[0;34m'; C='\033[0;36m'
Y='\033[1;33m'; R='\033[0;31m'; N='\033[0m'; BOLD='\033[1m'

START_TIME=$(date +%s)
clear

while true; do
  PENDING=$(wc -l < "$QUEUE_DIR/pending.txt" 2>/dev/null || echo 0)
  DONE=$(   wc -l < "$QUEUE_DIR/done.txt"    2>/dev/null || echo 0)
  TOTAL=$((PENDING + DONE))
  [[ $TOTAL -eq 0 ]] && TOTAL=1
  PCT=$((DONE * 100 / TOTAL))
  FILLED=$((PCT * 36 / 100))
  BAR=$(  printf '%*s' "$FILLED"          '' | tr ' ' '█')
  EMPTY=$(printf '%*s' "$((36-FILLED))"   '' | tr ' ' '░')

  NOW=$(date +%s)
  ELAPSED_S=$((NOW - START_TIME))

  tput cup 0 0
  printf "${BOLD}${C}══════  PM-AOMDV Paper Runner | %s  ══════${N}\n" "$(date '+%H:%M:%S')"
  printf "  Progress : [${G}%s${N}%s] ${Y}%d%%${N}  (%d/%d jobs)\n" \
         "$BAR" "$EMPTY" "$PCT" "$DONE" "$TOTAL"

  # ETA
  printf "  Elapsed  : %dh %dm\n" "$((ELAPSED_S/3600))" "$(( (ELAPSED_S%3600)/60 ))"
  if [[ $DONE -gt 5 ]]; then
    ETA_S=$(( PENDING * ELAPSED_S / DONE ))
    printf "  ETA      : ~%dh %dm remaining\n" "$((ETA_S/3600))" "$(( (ETA_S%3600)/60 ))"
  else
    printf "  ETA      : calculating...\n"
  fi
  echo ""

  # Bảng kết quả live (tổng hợp từ CSV đã lưu)
  printf "${BOLD}  %-10s %-12s %7s %9s %9s %8s %5s${N}\n" \
         "Protocol" "Exp" "PDR%" "Tput(kbps)" "Delay(ms)" "Jit(ms)" "Runs"
  echo "  ──────────────────────────────────────────────────────────────────"

  for PROTO in AODV AOMDV PMAOMDV; do
    CSVS=$(find "$RESULTS_DIR" -name "${PROTO}_metrics.csv" 2>/dev/null | head -20)
    if [[ -n "$CSVS" ]]; then
      STATS=$(echo "$CSVS" | xargs awk -F',' '
        /^(AODV|AOMDV|PMAOMDV)/ {
          pdr+=$8; tput+=$10; delay+=$11; jit+=$12; c++
        }
        END {
          if(c>0) printf "%.1f %.4f %.2f %.2f %d\n",
            pdr/c*100, tput/c, delay/c, jit/c, c
        }')
      if [[ -n "$STATS" ]]; then
        read PDR TPUT DELAY JIT RUNS <<< "$STATS"
        printf "  %-10s %-12s %6.1f%% %9.4f %9.2f %8.2f %5d\n" \
               "$PROTO" "all" "$PDR" "$TPUT" "$DELAY" "$JIT" "$RUNS"
      fi
    fi
  done

  echo ""
  echo -e "  ${B}Queue : $QUEUE_DIR/pending.txt  |  done.txt${N}"
  echo -e "  ${B}Data  : $RESULTS_DIR/EXPTAG/${N}"
  echo -e "  ${Y}Ctrl+B D${N} detach  |  ${Y}tmux attach -t paper${N} resume"

  [[ $PENDING -eq 0 && $DONE -gt 0 ]] && {
    echo -e "\n  ${G}${BOLD}✓ TẤT CẢ $DONE JOBS HOÀN TẤT!${N}"
    echo -e "  Chạy: python3 ~/pm-aomdv/analyze_paper.py"
    break
  }

  sleep 15
done
MEOF
  chmod +x "$QUEUE_DIR/monitor.sh"
}

# =============================================================================
# Launch tmux session
# =============================================================================
launch_tmux() {
  tmux kill-session -t "$SESSION" 2>/dev/null || true
  sleep 1

  # Pane 0: monitor
  tmux new-session -d -s "$SESSION" -x 240 -y 60 \
    "bash $QUEUE_DIR/monitor.sh; echo 'Monitor done'; read"

  tmux rename-window -t "$SESSION:0" "paper-sim"

  # Pane 1: Worker 1 (split bên dưới)
  tmux split-window -t "$SESSION:0" -v -p 65 \
    "bash $QUEUE_DIR/worker_1.sh; echo '[W1 DONE]'; read"

  # Workers 2-7 (split ngang, tiled)
  for W in 2 3 4 5 6 7; do
    tmux split-window -t "$SESSION:0" -h \
      "bash $QUEUE_DIR/worker_${W}.sh; echo '[W${W} DONE]'; read"
    tmux select-layout -t "$SESSION:0" tiled
  done

  tmux select-pane -t "$SESSION:0.0"
  echo -e "${G}[TMUX]${N} Session '${SESSION}' sẵn sàng ($((N_WORKERS+1)) panes)"
}

# =============================================================================
# Main
# =============================================================================
main() {
  local MODE=$([[ "$TEST_MODE" == true ]] && echo "TEST (6 jobs)" || echo "FULL (1440 jobs)")
  echo -e "\n${C}════════════════════════════════════════════════════${N}"
  echo -e "${C}  PM-AOMDV Paper Runner — $MODE${N}"
  echo -e "${C}  E1(density)+E2(speed)+E3(failures)+E4(flows)${N}"
  echo -e "${C}  $N_WORKERS workers | simTime=${SIMTIME}s | disk-persistent${N}"
  echo -e "${C}════════════════════════════════════════════════════${N}\n"

  command -v tmux &>/dev/null || sudo apt-get install -y tmux

  generate_jobs

  echo -e "${B}[SETUP]${N} Viết worker scripts..."
  for W in $(seq 1 $N_WORKERS); do write_worker "$W"; done
  write_monitor

  launch_tmux

  echo ""
  echo -e "  ${Y}Attach :${N} tmux attach -t $SESSION"
  echo -e "  ${Y}Detach :${N} Ctrl+B  D"
  echo -e "  ${Y}Resume :${N} bash run_full_paper.sh --resume"
  echo -e "  ${Y}Monitor:${N} tail -f $QUEUE_DIR/done.txt | wc -l"
  echo ""
  sleep 2
  tmux attach -t "$SESSION"
}

main "$@"
