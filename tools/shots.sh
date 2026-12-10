#!/bin/sh
# Render PNG screenshots of fixed states with the SHOTS developer build under Wine (SHOTS=1 ./build.sh first).
set -eu
cd "$(dirname "$0")/.."
export WINEPREFIX=${WINEPREFIX:-$HOME/.wine-pc} WINEDEBUG=-all
mkdir -p shots
[ $# -gt 0 ] || set -- main adjust alarm world single
for s in "$@"; do
  xvfb-run -a wine build/PreciseClock-shots.exe --shot "Z:$(pwd | tr / '\\')\\shots\\$s.png" "$s" 2>/dev/null
done
