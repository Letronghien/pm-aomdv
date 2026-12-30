#!/usr/bin/env bash
# Run the simulation campaign. After an interruption repeat the same command: finished runs are skipped.
#   bash scripts/run_campaign.sh pilot      # 3 seeds
#   bash scripts/run_campaign.sh full       # 30 seeds
#   bash scripts/run_campaign.sh extra      # 30 seeds: signal-strength baseline and single-path variants
#   bash scripts/run_campaign.sh status
#   JOBS=7 SEEDS=30 bash scripts/run_campaign.sh full
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
MODE="${1:-pilot}"
if [ "$MODE" = status ]; then
  for m in pilot full extra; do d="$HERE/results/$m"
    if [ -f "$d/jobs.txt" ]; then echo "$m: $( { find "$d/runs" -name '*.csv' 2>/dev/null || true; } | wc -l) / $(wc -l < "$d/jobs.txt") runs done, $( { find "$d/runs" -name '*.err' -size +0 2>/dev/null || true; } | wc -l) error files"; fi
  done; exit 0
fi
case "$MODE" in pilot) S=3;; full|extra) S=30;; *) echo "Usage: pilot | full | extra | status"; exit 1;; esac
SEEDS="${SEEDS:-$S}"
JOBS="${JOBS:-$(( $(nproc) > 1 ? $(nproc) - 1 : 1 ))}"
OUT="${OUT:-$HERE/results/$MODE}"
[ -f "$HERE/.bin" ] || { echo "Run scripts/install.sh first"; exit 1; }
HASH="$(bash "$HERE/scripts/srchash.sh")"
[ "$HASH" = "$(cat "$HERE/.built")" ] || { echo "The source code changed since the last build. Run scripts/install.sh again"; exit 1; }
mkdir -p "$OUT/runs"
if [ -f "$OUT/.srchash" ] && [ "$(cat "$OUT/.srchash")" != "$HASH" ]; then
  echo "$OUT holds results of a different code version. Rename it and run again, so that versions are not mixed."; exit 1
fi
echo "$HASH" > "$OUT/.srchash"
export BIN="$(cat "$HERE/.bin")" OUT
export LD_LIBRARY_PATH="$(dirname "$(dirname "$BIN")")/lib:${LD_LIBRARY_PATH:-}"

ALL="AODV AOMDV PMAOMDV MAXLLT PREDICT"
MAIN="AODV AOMDV PMAOMDV PREDICT"
CORE="AODV AOMDV PREDICT"
gen() {
  local s p n v f
  for s in $(seq 1 "$SEEDS"); do
    j() { local tag=$1 p=$2; shift 2; set -- "${tag}__${p}__s${s}" "--tag=$tag" "--protocol=$p" "--seed=$s" "$@"; echo "$*"; }
    # E0: light load
    for p in $MAIN; do j E0 $p --nNodes=20 --speed=5 --nFlows=3 --area=1200; done
    # E1: density. E1_n50 is also the 15 m/s point of E2, the 10-flow point of E3 and the baseline of E4-E6
    for n in 30 50 80 100; do for p in $ALL; do j E1_n$n $p --nNodes=$n --speed=15 --nFlows=10; done; done
    j E1_n50 RANDOM
    # E2: speed
    for v in 5 10 20 30; do for p in $ALL; do j E2_v$v $p --speed=$v; done; done
    # E3: traffic load
    for f in 5 20 30; do for p in $MAIN; do j E3_f$f $p --nFlows=$f; done; done
    # E4: sensitivity of the predictive method
    j E4_warn1 PREDICT --warnTime=1 --minLinkLlt=2
    j E4_warn3 PREDICT --warnTime=3 --minLinkLlt=6
    j E4_warn4 PREDICT --warnTime=4 --minLinkLlt=8
    for r in 450 500 650; do j E4_range$r PREDICT --linkRange=$r; done
    # E5: ablation
    j E5_noproactive PREDICT --proactive=0
    j E5_nowarning PREDICT --warning=0
    j E5_nofilter PREDICT --minLinkLlt=0
    for p in AOMDV PREDICT; do j E5_nosalvage $p --salvage=0; done
    # E6: robustness to non-ideal conditions
    j E6_gps5 PREDICT --posError=5 --velError=0.5
    j E6_gps10 PREDICT --posError=10 --velError=1
    j E6_gps20 PREDICT --posError=20 --velError=2
    for p in $CORE; do j E6_fading3 $p --nakagami=3; j E6_fail8 $p --nFailed=8; done
  done
}
gen_extra() {
  # Same conditions and seeds as "full", so that the runs can be paired with it.
  local s n v f
  for s in $(seq 1 "$SEEDS"); do
    j() { local tag=$1 p=$2; shift 2; set -- "${tag}__${p}__s${s}" "--tag=$tag" "--protocol=$p" "--seed=$s" "$@"; echo "$*"; }
    j E0 SIGNAL --nNodes=20 --speed=5 --nFlows=3 --area=1200
    for n in 30 50 80 100; do j E1_n$n SIGNAL --nNodes=$n --speed=15 --nFlows=10; done
    for v in 5 10 20 30; do j E2_v$v SIGNAL --speed=$v; done
    for f in 5 20 30; do j E3_f$f SIGNAL --nFlows=$f; done
    j E6_fading3 SIGNAL --nakagami=3
    j E6_fail8 SIGNAL --nFailed=8
    # E7: one path per destination
    for p in AOMDV PREDICT; do j E7_single_n50 $p --maxPaths=1; j E7_single_v30 $p --speed=30 --maxPaths=1; done
    # E8: sensitivity of the signal threshold, given as free-space distance
    for d in 460 490 550; do j E8_sig$d SIGNAL --sigDist=$d; done
    # link check: must reproduce the runs of "full" exactly
    if [ "$s" -le 3 ]; then for p in AOMDV PREDICT; do j E1_n50 $p --nNodes=50 --speed=15 --nFlows=10; done; fi
  done
}
if [ "$MODE" = extra ]; then gen_extra > "$OUT/jobs.txt"; else gen > "$OUT/jobs.txt"; fi
one() {
  local name=$1; shift
  local f="$OUT/runs/$name.csv"
  [ -s "$f" ] && return 0
  if "$BIN" "$@" --out=- > "$f.tmp" 2> "$f.err" && [ "$(wc -l < "$f.tmp")" = 2 ]; then
    rm -f "$f.err"; mv "$f.tmp" "$f"
  else
    echo "ERROR: $name (see $f.err)"
  fi
}
export -f one
TOTAL=$(wc -l < "$OUT/jobs.txt"); T0=$(date +%s)
echo "$(date '+%F %T')  $TOTAL runs, $JOBS in parallel, results in $OUT"
tr '\n' '\0' < "$OUT/jobs.txt" | xargs -0 -P "$JOBS" -I{} bash -c 'one $1' _ {}
# merge exactly the listed runs, in a fixed order
python3 - "$OUT" <<'PY'
import sys, pathlib
def float_or(x):
    try:
        return float(x)
    except (TypeError, ValueError):
        return x
out = pathlib.Path(sys.argv[1]); head = None; rows = []; missing = []
for line in (out / "jobs.txt").read_text().splitlines():
    f = out / "runs" / (line.split()[0] + ".csv")
    if not f.exists():
        missing.append(line.split()[0]); continue
    h, r = f.read_text().splitlines()
    head = head or h
    assert h == head, f"header mismatch: {f}"
    got = dict(zip(h.split(","), r.split(",")))
    want = dict(a[2:].split("=", 1) for a in line.split()[1:])
    bad = [k for k, v in want.items() if got.get(k) != v and float_or(got.get(k)) != float_or(v)]
    if bad:
        sys.exit(f"WRONG DATA: {f} does not match {bad} in jobs.txt; delete the file and run again")
    rows.append(r)
(out / "all_runs.csv").write_text("\n".join([head] + rows) + "\n")
(out / "missing.txt").write_text("\n".join(missing) + ("\n" if missing else ""))
print(f"Merged {len(rows)} runs, {len(missing)} missing")
if missing:
    sys.exit("INCOMPLETE: see missing.txt and runs/*.err, then repeat this command")
PY
{ echo "finished: $(date -Is)"; echo "last_session_seconds: $(( $(date +%s) - T0 ))"; echo "seeds: $SEEDS"
  echo "source_hash: $HASH"; echo "git_commit: $(git -C "$HERE" rev-parse HEAD 2>/dev/null || echo none)"
  echo "host: $(nproc) CPU, $(uname -sr)"; echo "compiler: $(c++ --version | head -1)"; } > "$OUT/PROVENANCE.txt"
echo "Next: bash scripts/push_results.sh $MODE"
