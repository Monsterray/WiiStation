# ws_paths.sh -- where a build puts its output, for the shell scripts (scripts/ws_paths.py is the
# same for the Python ones; src/wii/Makefile_Wii writes there). Source it; it defines:
#
#   WS_BUILD_REL        build: the output folder, relative to a checkout's root. The DOLs and ELFs
#                       (WiiSXRX_debug, WiiSXRX_Release, WiiSXRX_play) lie in it, the objects of
#                       each in build/debug, build/release, build/play.
#   ws_out ROOT KIND EXT   the output file of KIND (debug|release|play) in the checkout ROOT, EXT dol
#                       or elf. A checkout from before the 2026-11-29 layout move (Gamecube/Makefile_Wii,
#                       no src/) has it in Gamecube/; an A/B of an old revision needs that.
#   ws_obj ROOT KIND    the object folder of KIND (same rule).
WS_BUILD_REL=build

ws_out_name() {
	case "$1" in
		release) echo WiiSXRX_Release ;;
		*) echo "WiiSXRX_$1" ;;
	esac
}

ws_legacy_tree() {
	[ ! -f "$1/src/wii/Makefile_Wii" ] && [ -f "$1/Gamecube/Makefile_Wii" ]
}

ws_out() {
	local root="$1" kind="$2" ext="${3:-dol}"
	if ws_legacy_tree "$root"; then
		echo "$root/Gamecube/$(ws_out_name "$kind").$ext"
	else
		echo "$root/$WS_BUILD_REL/$(ws_out_name "$kind").$ext"
	fi
}

ws_obj() {
	local root="$1" kind="$2"
	if ws_legacy_tree "$root"; then
		echo "$root/Gamecube/build_$kind"
	else
		echo "$root/$WS_BUILD_REL/$kind"
	fi
}
