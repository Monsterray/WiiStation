#!/usr/bin/env bash
# depbundle.sh SRCDIR OUT: bundle the .d dependency files of the last build of SRCDIR (a checkout) into OUT, for
# depset.py parse. Run it in devkitPro's MSYS2 bash (wsx.sh does: "$DKP_BASH" -lc). A checkout whose path has a space
# builds in a mirror (scripts/build.sh: /tmp/wiistation-build-<md5 of the Windows path, 10 hex digits>); this finds it the
# same way (keep the two in step). OUT: line "#ROOT <build root, Windows form>", then "#D <.d path under the root>" and the
# .d text without whole phony lines (toolchain paths stay: depset.py skips them).
set -eu
src="$(cd "$1" && pwd -P)"; out="$2"
phys="$src"; command -v cygpath > /dev/null && phys="$(cygpath -m "$src")"
if [[ "$src" == *" "* ]]; then root="/tmp/wiistation-build-$(printf '%s' "$phys" | md5sum | cut -c1-10)"; else root="$src"; fi
[ -d "$root" ] || { echo "depbundle: no build root $root" >&2; exit 1; }
rootm="$root"; command -v cygpath > /dev/null && rootm="$(cygpath -m "$root")"
# A checkout after the 2026-11-29 layout move (src/wii/Makefile_Wii) builds in build/; a Gamecube/ in its build root
# holds only untracked output of a build from before the move, whose .d files would name files that are gone.
old=(); [ ! -f "$src/src/wii/Makefile_Wii" ] || old=(-not -path './Gamecube/*')
{
	echo "#ROOT $rootm"
	( cd "$root" && find . -name '*.d' -not -path './deps/ext/*' ${old[@]+"${old[@]}"} | sort ) | while IFS= read -r f; do
		f="${f#./}"
		echo "#D $f"
		# Only whole phony lines ("hdr.h:") are dropped. A line is NEVER dropped for holding a toolchain path: gcc packs several
		# prerequisites on one line, so that also lost repo files on the same line (deps/opengx/utils.h next to a devkitPro header,
		# fourth audit). depset.parse skips toolchain and system paths itself (absolute paths outside the build root).
		grep -v -E '^[^ ].*[^\\]:$|^ *[A-Za-z]?:?/[^ ]*:$' "$root/$f" || true
	done
} > "$out"
echo "depbundle: $(grep -c '^#D ' "$out") .d files from $rootm"
