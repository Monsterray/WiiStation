#!/usr/bin/env bash
# Build card_io.exe with PSn00bSDK ($PSN00BSDK, ~/wii-tools.env) into $CARD_IO_BUILD (default: the
# 8.3 form of the temp folder, /card_io_build); the last line printed is the path of card_io.exe.
# The build folder must have no space in its path: PSn00bSDK's elf2x step fails with "Access is
# denied" in one. CMake: $CMAKE, else the Windows CMake (scripts/tools_env.sh psn00bsdk_env).
set -e
cd "$(dirname "$0")"
. ../../scripts/tools_env.sh
psn00bsdk_env
BUILD="${CARD_IO_BUILD:-$(cygpath -d "${TEMP:-/tmp}")/card_io_build}"
"$CMAKE" -G Ninja -S . -B "$BUILD" -DCMAKE_TOOLCHAIN_FILE="$PSN00BSDK_LIBS/cmake/sdk.cmake" \
	-DCMAKE_BUILD_TYPE=Release -DPSN00BSDK_TC= -DPSN00BSDK_TARGET=mipsel-none-elf -Wno-dev >/dev/null
"$CMAKE" --build "$BUILD"
echo "$BUILD/card_io.exe"
