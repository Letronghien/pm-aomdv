#!/usr/bin/env bash
# Push merged results to git:  bash scripts/push_results.sh pilot|full|extra
set -euo pipefail
cd "$(dirname "$0")/.."
MODE="${1:?Usage: push_results.sh pilot|full|extra}"
D="results/$MODE"
[ -f "$D/all_runs.csv" ] || { echo "$D/all_runs.csv is missing: the campaign has not finished"; exit 1; }
git config user.name >/dev/null || git config user.name "Le Trong Hien"
git config user.email >/dev/null || git config user.email "letronghien@iuh.edu.vn"
git add "$D"            # runs/ and push.log are covered by .gitignore
git diff --cached --quiet -- "$D" || git commit -q -m "results: $MODE ($(($(wc -l < "$D/all_runs.csv")-1)) runs)" -- "$D"
git pull -q --rebase
git push -q
[ -z "$(git log origin/HEAD..HEAD --oneline 2>/dev/null)" ] || { echo "Push did not succeed"; exit 1; }
echo "Pushed $D to git"
