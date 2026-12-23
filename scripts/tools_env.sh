# Source this (bash): it loads ~/wii-tools.env (NAME="path" lines; scripts/tools.py setup writes it)
# without overriding a variable that is already set, then offers `need NAME LEVEL`: stop with
# one line when NAME is unset. DEVKITPRO is made an MSYS path (cygpath -u); a stale
# DEVKITPRO of a login shell (a folder that is not there) is dropped first.
_te="${WII_TOOLS_ENV:-$HOME/wii-tools.env}"
if [ -n "${DEVKITPRO:-}" ] && [ ! -d "$DEVKITPRO" ]; then unset DEVKITPRO; fi
if [ -f "$_te" ]; then
	while IFS='=' read -r _k _v; do
		case "$_k" in ''|\#*) continue ;; esac
		_v="${_v%$'\r'}"; _v="${_v#\"}"; _v="${_v%\"}"
		[ -n "${!_k:-}" ] || export "$_k=$_v"
	done < "$_te"
fi
unset _te _k _v
[ -z "${DEVKITPRO:-}" ] || DEVKITPRO="$(cygpath -u "$DEVKITPRO" 2>/dev/null || echo "$DEVKITPRO")"
# the devkitPro shell has no python3: use the PYTHON of wii-tools.env
command -v python3 >/dev/null 2>&1 || python3() { "${PYTHON:-python}" "$@"; }
need() {   # need NAME "level 2"
	[ -n "${!1:-}" ] || { echo "$1 is not set: run python scripts/tools.py setup (SETUP.md, $2)" >&2; exit 2; }
}
dolphin_dirs() {   # sets DOLPHIN_BASE (the folder of $DOLPHIN, with User/Load) and DOLPHIN_DIR (what WiiStation runs)
	need DOLPHIN "level 2"
	if [ -z "${DOLPHIN_BASE:-}" ]; then
		DOLPHIN_BASE="$(dirname "$(cygpath -u "$DOLPHIN" 2>/dev/null || echo "$DOLPHIN")")"
	fi
	# Dolphin 2609: the Dolphin-2609 folder beside the base, whose User folder is a junction to the base's.
	if [ -z "${DOLPHIN_DIR:-}" ]; then
		DOLPHIN_DIR="$(dirname "$DOLPHIN_BASE")/Dolphin-2609"
		[ -d "$DOLPHIN_DIR" ] || DOLPHIN_DIR="$DOLPHIN_BASE"
	fi
}
psn00bsdk_env() {   # PSn00bSDK builds: exports PSN00BSDK_LIBS, puts $PSN00BSDK/bin on PATH, sets CMAKE
	need PSN00BSDK "extras"
	local sdk
	sdk="$(cygpath -m "$PSN00BSDK" 2>/dev/null || echo "$PSN00BSDK")"
	export PSN00BSDK_LIBS="${PSN00BSDK_LIBS:-$sdk/lib/libpsn00b}"
	export PATH="$PATH:$(cygpath -u "$sdk" 2>/dev/null || echo "$sdk")/bin"
	# the Windows CMake: devkitPro's MSYS cmake comes first on PATH there and cannot drive native Ninja
	if [ -z "${CMAKE:-}" ]; then
		CMAKE="$(cygpath -u "${PROGRAMFILES:-}" 2>/dev/null)/CMake/bin/cmake.exe"
		[ -n "${PROGRAMFILES:-}" ] && [ -x "$CMAKE" ] || CMAKE=cmake
	fi
}
