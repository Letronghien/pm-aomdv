#!/usr/bin/env bash
# Download NS-3.40 into its own directory, add the aomdvmp module, build and self-test.
#   bash scripts/install.sh [NS-3 directory, default ~/ns3-mp]
# Other NS-3 trees on the machine are not touched.
set -euo pipefail
NS3="${1:-$HOME/ns3-mp}"
HERE="$(cd "$(dirname "$0")/.." && pwd)"
if [ ! -e "$NS3" ]; then
  git clone -q --depth 1 -b ns-3.40 https://github.com/nsnam/ns-3-dev-git "$NS3"
fi
[ "$(tr -d '[:space:]' < "$NS3/VERSION")" = "3.40" ] || { echo "NS-3 3.40 is required in $NS3"; exit 1; }
mkdir -p "$NS3/src/aomdvmp"
cp -r "$HERE/src/aomdvmp/." "$NS3/src/aomdvmp/"
cp "$HERE/src/fanet-mp.cc" "$HERE/src/aomdvmp-check.cc" "$NS3/scratch/"
cd "$NS3"
python3 ns3 configure -d optimized --enable-modules "aodv;aomdvmp;wifi;mobility;applications;internet"
echo "Building (10-20 minutes the first time)..."
python3 ns3 build fanet-mp aomdvmp-check > "$HERE/build.log" 2>&1 || { tail -30 "$HERE/build.log"; exit 1; }
BIN=$(ls "$NS3"/build/scratch/ns3*-fanet-mp-optimized)
CHECK=$(ls "$NS3"/build/scratch/ns3*-aomdvmp-check-optimized)
export LD_LIBRARY_PATH="$NS3/build/lib:${LD_LIBRARY_PATH:-}"
"$CHECK"
"$BIN" --protocol=PREDICT --simTime=60 --checkLoops=1 --out=- 2>&1 >/dev/null | tail -1
echo "$BIN" > "$HERE/.bin"
bash "$HERE/scripts/srchash.sh" > "$HERE/.built"
echo "Installed. Next: bash scripts/auto_run.sh pilot"
