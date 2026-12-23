#!/usr/bin/env bash
# Builds the disc image: build/ps1timing/ps1time.bin + .cue (about 740 MB). Needs PSn00bSDK (PSN00BSDK in ~/wii-tools.env)
# and CMake; CMAKE names another cmake than the first one on the PATH.
set -e
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
cd "$here"
. "$root/scripts/tools_env.sh"; need PYTHON "level 2"; need PSN00BSDK "extras"
out="$root/build/ps1timing"
mkdir -p "$out"
export PSN00BSDK_LIBS="$PSN00BSDK/lib/libpsn00b"
export PATH="$PATH:$(cygpath -u "$PSN00BSDK" 2>/dev/null || echo "$PSN00BSDK")/bin"
CMAKE="${CMAKE:-$(ls "$PROGRAMFILES/CMake/bin/cmake.exe" 2>/dev/null || echo cmake)}"
[ -f "$out/silence.wav" ] && [ "$out/silence.wav" -nt mkmedia.py ] || "$PYTHON" mkmedia.py "$(cygpath -m "$out" 2>/dev/null || echo "$out")"
# PadTest DX goes into the program: PADTEST_EXE, else the padtest repo beside this one
padtest="${PADTEST_EXE:-$PADTEST/build/padtest.exe}"
[ -f "$padtest" ] || { echo "no padtest.exe: build the padtest repo and set PADTEST (its folder, ~/wii-tools.env) or PADTEST_EXE" >&2; exit 1; }
cmp -s "$padtest" "$out/padtest.exe" || cp "$padtest" "$out/padtest.exe"
[ -f "$out/build.ninja" ] || "$CMAKE" --preset default -B "$(cygpath -m "$out")" .
"$CMAKE" --build "$(cygpath -m "$out")"
ls -l "$out"/ps1time.*
