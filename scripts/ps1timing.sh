#!/usr/bin/env bash
# ps1timing.sh [NAME] [wsx.sh chain options, e.g. --dol X]
#
# Runs the PS1 timing test disc (tests/ps1timing; built first if there is no image) in WiiStation under
# Dolphin, then prints its numbers beside the kept references (tests/ps1timing/ref/*.txt). About 13 minutes.
set -e
REPO="$(cd "$(dirname "$0")/.." && pwd)"
RUNS="${WSX_RUNS:-$REPO/.runs}"
name="${1:-ps1timing}"; shift || true
. "$REPO/scripts/tools_env.sh"; need PYTHON "level 2"   # ~/wii-tools.env
rom="$REPO/build/ps1timing"
[ -f "$rom/ps1time.bin" ] || bash "$REPO/tests/ps1timing/build.sh"
mkdir -p "$RUNS/$name.rom/Tests/PS1Time"
cp "$rom/ps1time.bin" "$rom/ps1time.cue" "$RUNS/$name.rom/Tests/PS1Time/"
export WSX_EXTRA_ISOS="$RUNS/$name.rom"
bash "$REPO/scripts/wsx.sh" chain "$name" "$REPO/scripts/chains/ps1timing.txt" --secs 1100 --fast --set gpuPlugin=0 "$@" || true
rm -rf "$RUNS/$name.rom"
refs=()
for r in "$REPO"/tests/ps1timing/ref/*.txt; do [ -f "$r" ] && refs+=("$r"); done
"$PYTHON" "$REPO/scripts/ps1timing.py" ${refs[@]+"${refs[@]}"} "$RUNS/$name"
