#!/usr/bin/env bash
# Everything on the VM: simulate -> analyse -> compress -> push to git -> POWER OFF.
#   bash scripts/auto_run.sh pilot|full [--keep-on]
# --keep-on: do not power off at the end.
# The VM also powers off after an error (to save cost); data stay on disk and the same command resumes.
# The power-off can be cancelled for 2 minutes:  sudo shutdown -c
set -uo pipefail
cd "$(dirname "$0")/.."
MODE="${1:-}"; KEEP="${2:-}"
case "$MODE" in pilot|full) ;; *) echo "Usage: auto_run.sh pilot|full [--keep-on]"; exit 1;; esac
case "$KEEP" in ""|--keep-on) ;; *) echo "Unknown option: $KEEP"; exit 1;; esac

# ---- checks while the user is still present; a failure here does NOT power off ----
bad=0
[ -f .bin ] || { echo "MISSING: not installed. Run: bash scripts/install.sh"; bad=1; }
[ -f .built ] && [ "$(cat .built)" != "$(bash scripts/srchash.sh)" ] && { echo "MISSING: the source changed. Run again: bash scripts/install.sh"; bad=1; }
python3 -c "import pandas, scipy, matplotlib" 2>/dev/null || { echo "MISSING: sudo apt-get install -y python3-pandas python3-scipy python3-matplotlib"; bad=1; }
GIT_TERMINAL_PROMPT=0 git push --dry-run -q 2>/dev/null || { echo "MISSING: git push is not authorised (or git pull is needed first)"; bad=1; }
if [ -z "$KEEP" ]; then sudo -n true 2>/dev/null || { echo "MISSING: sudo asks for a password, so the VM cannot power itself off"; bad=1; }; fi
[ $bad = 0 ] || { echo "Not started. Fix the items above and run again."; exit 1; }

D="results/$MODE"; mkdir -p "$D"; LOG="$D/auto_run.log"
say() { echo "$(date '+%F %T')  $*" | tee -a "$LOG"; }

say "START $MODE"
sim=1
for attempt in 1 2 3; do
  if bash scripts/run_campaign.sh "$MODE" 2>&1 | tee -a "$LOG"; then sim=0; break; fi
  say "Attempt $attempt: some runs are missing"
done
[ $sim = 0 ] && say "SIMULATION: done" || say "SIMULATION: INCOMPLETE, see missing.txt"

if [ -f "$D/all_runs.csv" ]; then
  if python3 scripts/analyze.py "$D/all_runs.csv" > "$D/report.txt" 2>&1; then say "ANALYSIS: done"; else say "ANALYSIS: ERROR, see report.txt"; fi
fi
if tar czf "$D/raw_$MODE.tar.gz" -C "$D" runs && tar tzf "$D/raw_$MODE.tar.gz" > /dev/null; then
  say "COMPRESSION: done ($(du -h "$D/raw_$MODE.tar.gz" | cut -f1))"
else say "COMPRESSION: ERROR"; fi

pushed=1
for attempt in 1 2 3; do
  if GIT_TERMINAL_PROMPT=0 bash scripts/push_results.sh "$MODE" 2>&1 | tee -a "$D/push.log"; then pushed=0; break; fi
  sleep 20
done
[ $pushed = 0 ] && echo "GIT PUSH: done" || echo "GIT PUSH: ERROR. The data are still on the VM disk in fanet-multipath/$D"

if [ -n "$KEEP" ]; then echo "Finished, the VM stays on (--keep-on)."; exit $((sim + pushed)); fi
sync
echo "The VM powers OFF in 2 minutes. Cancel: sudo shutdown -c"
sudo shutdown -h +2
