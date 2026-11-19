#!/usr/bin/env bash
# run.sh [RUN_NAME] (DOL=path boots another DOL than the debug build, to show a failure on older code): build tests/gpu_fill with PSn00bSDK, run it through WiiStation in Dolphin
# (one boot, OpenGX and Soft Fast) and check the picture of every phase: check.py prints
# PASS/FAIL per phase and renderer. Needs PSn00bSDK (C:\PSn00bSDK) and the debug DOL.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
NAME="${1:-gpu_fill}"
CMAKE="${CMAKE:-/c/Program Files/CMake/bin/cmake.exe}"
export PSN00BSDK_LIBS="${PSN00BSDK_LIBS:-C:\PSn00bSDK\lib\libpsn00b}"
export PATH="$PATH:/c/PSn00bSDK/bin"
# PSn00bSDK's link step runs through cmd.exe, which fails on a path with a space ("Access is
# denied"): build in the 8.3 form of the temp folder.
BUILD="$(cygpath -d "${TEMP:-/tmp}")/gpu_fill_build"
CARD="$ROOT/.runs/gpu_fill_card/gpu_fill"
[ -f "$BUILD/build.ninja" ] || "$CMAKE" -S "$HERE" -B "$BUILD" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$PSN00BSDK_LIBS/cmake/sdk.cmake" -DCMAKE_BUILD_TYPE=Debug \
    -DPSN00BSDK_TC= -DPSN00BSDK_TARGET=mipsel-none-elf >/dev/null
"$CMAKE" --build "$BUILD" >/dev/null
mkdir -p "$CARD" && cp "$BUILD/gpu_fill.exe" "$CARD/gpu_fill.exe"
cd "$ROOT"
bash scripts/wsx.sh chain "$NAME" gpu_fill.txt --card "$CARD" --secs 120 --env XFB_RAM=1 ${DOL:+--dol "$DOL"} || true
python "$HERE/check.py" ".runs/$NAME"
