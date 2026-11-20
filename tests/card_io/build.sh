#!/usr/bin/env bash
# Build card_io.exe with PSn00bSDK (C:\PSn00bSDK) into $CARD_IO_BUILD (default C:/psn00b-build/card_io).
# The build folder must have no space in its path: PSn00bSDK's elf2x step fails with "Access is
# denied" in one. Uses the Windows CMake by path: devkitPro's MSYS cmake comes first on PATH and
# cannot drive native Ninja.
set -e
cd "$(dirname "$0")"
CMAKE="${CMAKE:-/c/Program Files/CMake/bin/cmake.exe}"
BUILD="${CARD_IO_BUILD:-C:/psn00b-build/card_io}"
export PSN00BSDK_LIBS="${PSN00BSDK_LIBS:-C:\PSn00bSDK\lib\libpsn00b}"
export PATH="$PATH:/c/PSn00bSDK/bin"
"$CMAKE" -G Ninja -S . -B "$BUILD" -DCMAKE_TOOLCHAIN_FILE="$PSN00BSDK_LIBS/cmake/sdk.cmake" \
	-DCMAKE_BUILD_TYPE=Release -DPSN00BSDK_TC= -DPSN00BSDK_TARGET=mipsel-none-elf -Wno-dev >/dev/null
"$CMAKE" --build "$BUILD"
echo "$BUILD/card_io.exe"
