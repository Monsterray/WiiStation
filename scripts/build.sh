#!/usr/bin/env bash
# Build WiiStation for Wii. Use setup-devkitpro-windows.sh on Windows (devkitPro's
# pacman packages elsewhere).
#
# Run this from devkitPro's own MSYS2 shell (Start Menu -> devkitPro -> MSys2,
# or msys2_shell.bat in devkitPro's msys2 folder) -- that's what provides `make` and
# the rest of the standard devkitPro environment. A generic Git Bash works
# too as long as `make` is on PATH some other way; devkitPro's own shell is
# the one this is tested against.
#
# Usage:
#   scripts/build.sh              # debug build (WiiSXRX_debug.dol)
#   scripts/build.sh release      # release build (WiiSXRX_Release.dol)
#   scripts/build.sh debug-warn   # debug build with -Wall -Wextra (WARN=1)
#   scripts/build.sh release-warn # release build with -Wall -Wextra (WARN=1)
#   scripts/build.sh clean        # clean all build artifacts
#
# The *-warn variants build with real compiler warnings enabled instead of
# the default fully-quiet (-w) build -- use them when auditing the codebase
# for real bugs; expect several hundred warnings that are legacy-C style
# noise (unused parameters in plugin callbacks, sign-compare, etc.) rather
# than a regression -- see the CWARNFLAGS comment in src/wii/Makefile_Wii_common.mk.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# pwd -P: a checkout reached by an 8.3 name (an 8.3 user folder name, USERNA~1) has no space in pwd, but
# make's CURDIR is the physical path, which MSYS maps to /home/<user name with a space>/...
if [[ "$(cd "$REPO_ROOT" && pwd -P)" == *" "* ]]; then
	# devkitPro's make rules cannot quote CURDIR, so a checkout whose path has a space (the
	# user profile, as the old Temp\opencode worktrees were; worktrees under .claude/worktrees/ need
	# no mirror) builds in a space-free MIRROR of itself:
	# /tmp/wiistation-build-<hash of the path>, one per checkout, kept between builds. tar keeps
	# file times, so make rebuilds only what changed (a one-file edit ~70 s instead of a full
	# ~250 s rebuild every time: 2026-11-09 dev audit). Ignored saves, quarantine and build
	# caches are not copied. Only the outputs of this build are copied back.
	# keyed by the Windows path: MSYS shows the same checkout under its drive (/c), under /home or as an 8.3
	# name depending on how it was reached; cygpath -m of the physical path is one spelling
	physical_root="$(cd "$REPO_ROOT" && pwd -P)"
	if command -v cygpath > /dev/null; then physical_root="$(cygpath -m "$physical_root")"; fi
	task_build="/tmp/wiistation-build-$(printf '%s' "$physical_root" | md5sum | cut -c1-10)"
	if [ "${1:-debug}" = clean ]; then
		rm -rf "$task_build"
		echo "Removed the build mirror $task_build."
		exit 0
	fi
	# mirrors of checkouts that are gone (removed worktrees), and old one-shot snapshots
	for mirror in /tmp/wiistation-build-*; do
		if [ -f "$mirror/.source" ] && [ ! -d "$(cat "$mirror/.source")" ]; then rm -rf "$mirror"; fi
	done
	find /tmp -maxdepth 1 -name 'wiistation-build.*' -mmin +1440 -exec rm -rf {} + 2>/dev/null || true
	mkdir -p "$task_build"
	exec 9> "$task_build/.lock"
	command -v flock > /dev/null && flock 9   # one build per mirror at a time
	printf '%s' "$physical_root" > "$task_build/.source"
	echo "Building in the mirror $task_build (checkout path contains spaces)."
	file_list="$task_build/.files.new"
	git -C "$REPO_ROOT" ls-files --cached --others --exclude-standard -z |
	while IFS= read -r -d '' source_file; do
		if [ -f "$REPO_ROOT/$source_file" ] || [ -L "$REPO_ROOT/$source_file" ]; then
			printf '%s\0' "$source_file"
		fi
	done > "$file_list"
	# files deleted from the checkout since the last build leave the mirror too
	if [ -f "$task_build/.files" ]; then
		comm -23 <(tr '\0' '\n' < "$task_build/.files" | sort) <(tr '\0' '\n' < "$file_list" | sort) |
		while IFS= read -r gone; do rm -f "$task_build/$gone"; done
	fi
	tar -C "$REPO_ROOT" --null -T "$file_list" -cf - | tar -C "$task_build" -xf -
	mv "$file_list" "$task_build/.files"
	# the layout before 2026-11-29 built in Gamecube/ (objects, .d files, DOLs): in a mirror made
	# before the move they stay behind as untracked files, and depbundle.sh would read their .d files
	[ -d "$REPO_ROOT/Gamecube" ] || rm -rf "$task_build/Gamecube"
	# deps/ext (libwupc, ignored) is built once per checkout; without it the mirror fetches it once.
	# -p keeps the times (so make does not rebuild against it), -u copies only what is newer
	[ ! -d "$REPO_ROOT/deps/ext" ] || cp -rpu "$REPO_ROOT/deps/ext" "$task_build/deps/"
	# Official mode's HTTPS stack (scripts/build-ra-https.sh, ignored) likewise: without it the DOL has no secure connection
	if [ -d "$REPO_ROOT/build_ogc3/deps/ra_https" ]; then
		mkdir -p "$task_build/build_ogc3/deps"
		cp -rpu "$REPO_ROOT/build_ogc3/deps/ra_https" "$task_build/build_ogc3/deps/"
	fi
	touch "$task_build/.started"
	bash "$task_build/scripts/build.sh" "$@"
	. "$REPO_ROOT/scripts/ws_paths.sh"
	mkdir -p "$REPO_ROOT/$WS_BUILD_REL"
	for artifact in "$task_build/$WS_BUILD_REL"/*.dol "$task_build/$WS_BUILD_REL"/*.elf; do
		if [ "$artifact" -nt "$task_build/.started" ]; then cp -p "$artifact" "$REPO_ROOT/$WS_BUILD_REL/"; fi
	done
	echo "Build outputs copied to $REPO_ROOT/$WS_BUILD_REL."
	exit 0
fi

# LIBOGC picks the libogc / devkitPPC pair the Makefiles build against:
#   3 (only)    devkitPro's libogc v3 + devkitPPC ($DEVKITPRO/devkitPPC); dependency archives
#               are built in build_ogc3/deps. The old libogc2 / devkitPPC r41-2 build (LIBOGC=2)
#               and its prebuilt libraries were removed in 6.0.0.
LIBOGC="${LIBOGC:-3}"
case "$LIBOGC" in
	3) DEVKITPPC_NAME=devkitPPC ;;
	*) echo "ERROR: LIBOGC=$LIBOGC is gone (removed in 6.0.0); only the default, libogc v3, builds."; exit 1 ;;
esac
export LIBOGC
# Windows: the login shell here carries DEVKITPRO=/opt/devkitpro and may carry the newer pacman
# devkitPPC; inheriting either breaks the build (AGENTS.md "Building"), so they are dropped and
# DEVKITPRO comes from ~/wii-tools.env (scripts/tools.py check).
# macOS/Linux: a set value wins.
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) unset DEVKITPRO DEVKITPPC ;; esac
. "$REPO_ROOT/scripts/tools_env.sh"; need DEVKITPRO "level 1"
export DEVKITPRO
case "$(uname -s)" in
	MINGW*|MSYS*|CYGWIN*) export DEVKITPPC="$DEVKITPRO/$DEVKITPPC_NAME" ;;
	*) export DEVKITPPC="${DEVKITPPC:-$DEVKITPRO/$DEVKITPPC_NAME}" ;;
esac
export PATH="$DEVKITPRO/tools/bin:$DEVKITPPC/bin:$PATH"
OGC_SUFFIX="_ogc2"
DEPS_ROOT="deps"
if [ "$LIBOGC" = 3 ]; then
	OGC_SUFFIX=""
	DEPS_ROOT="build_ogc3/deps"
fi

if [ ! -x "$DEVKITPPC/bin/powerpc-eabi-gcc" ] && [ ! -x "$DEVKITPPC/bin/powerpc-eabi-gcc.exe" ]; then
	echo "$DEVKITPPC_NAME not found at $DEVKITPPC. Use setup-devkitpro-windows.sh on Windows or devkitPro's pacman packages."
	exit 1
fi
if ! command -v make >/dev/null 2>&1; then
	echo "make not found on PATH. Run this from devkitPro's own MSYS2 shell"
	echo "(Start Menu -> devkitPro -> MSys2, or msys2_shell.bat in devkitPro's msys2 folder)."
	exit 1
fi

cd "$REPO_ROOT"
. scripts/ws_paths.sh   # WS_BUILD_REL: where the objects and the DOLs go (build/)

# libogc v3 links two pad libraries that are not committed: libwupc (fetched at its pinned
# commit and patched, deps/wupc.mk) and libwiidrc (source in deps/wiidrc). Build them once.
if [ "$LIBOGC" = 3 ]; then
	[ -f deps/ext/lib/libwupc.a ] || { bash scripts/fetch_deps.sh wupc && make -f deps/wupc.mk; }
	[ -f deps/wiidrc/lib/libwiidrc.a ] || make -C deps/wiidrc
fi

# The version lives in src/wii/version.h and in the HBC meta.xml; warn when they differ.
v_h=$(sed -n 's/^#define WIISTATION_VERSION "\(.*\)"/\1/p' src/wii/version.h)
v_x=$(sed -n 's/.*<version>\(.*\)<\/version>.*/\1/p' release/sd/apps/WiiStation/meta.xml)
[ "$v_h" = "$v_x" ] || echo "warning: version.h says $v_h, meta.xml says $v_x" >&2

# PROBES= selects which groups of debug probes the debug build compiles in. The
# profiler as a whole stays on; these turn off the expensive per-primitive and
# per-slice instrumentation, which is what makes a debug build slow to run.
#   PROBES=all    everything (the default, same as before)
#   PROBES=light  no primitive tracing, no GX sample rings -- keeps every counter
#   PROBES=min    also drops the per-slice CPU timing
#   PROBES=speed  light without the vsig RAM hash: bench speed/load numbers (speed +8.2%, light +8.7%, deep +49.7% flat-out time vs release)
#   PROBES=deep   light plus the GPU, GTE and SPU splits and the GP utilisation (chain_table.py --detail)
#   PROBES=pmc    light plus Broadway's performance counters and the GP utilisation (gputil:), no vsig (hardware sessions)
#   PROBES=hprof  light plus the sampling profiler, no vsig: its RAM hash is inlined into
#                 psxRcntUpdate and was 36-40% of every profile (2026-10-21)
#   PROBES="-DPERF_PROF_TRACE=0"   pass your own defines
# The sub-gate comments in src/wii/perf_prof.h say what each group does; Docs/testing/PROBE_COST.md what each
# preset and group costs on the bench Wii (scripts/probe_cost.py).
MAKE_EXTRA=()   # extra make variables of a preset (cov only)
case "${PROBES:-all}" in
	all)   PROBE_DEFINES="" ;;
	light) PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_VSIG_EVERY=60" ;;   # vsig every 60th vblank (VSG7): +0.5% over speed
	ach)   PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_ACHIEVEMENTS=1" ;;   # light + achperf: (evaluation, toast draws)
	# speed: light without the per-vblank RAM hash (the vsig hash at every vblank: +21 load points; light now takes it every 60th vblank, 2026-12-13,
	# Docs/testing/PROBE_COST.md), for bench
	# speed and load numbers. Every other preset keeps vsig for determinism checks; a speed
	# figure from them is low (Tiger Temple: 0.98x deep, 1.00x speed, 2026-10-21).
	speed) PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_VSIG=0" ;;
	min)   PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_CPU=0" ;;
	# deep: every split used to rank the subsystems (Docs/plans/PERFORMANCE_PLAN.md Part A) -- the GPU, the GTE
	# and the SPU split on top of light. What chain_table.py --detail reads. Costs +3% flat-out Wii time over light (PROBE_COST.md).
	deep)  PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_GPUSPLIT=1 -DPERF_PROF_GTE=1 -DPERF_PROF_SPU=1 -DPERF_PROF_GPUTIL=1" ;;
	# gate: light plus the full per-vblank signature (VSG5: every RAM word, all of VRAM, SPU mixer,
	# output hash) for the A/B determinism gate (Docs/testing/TEST_METHOD.md). Slower than light.
	gate)  PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_GATE=1" ;;
	# cov: light plus basic-block coverage of our own code (cov_NN.bin per game, scripts/cov_report.py).
	# Much slower than light (a call per block): never for a timing or hash comparison.
	# GCC drops -fsanitize-coverage at LTO, so the whole build is -fno-lto (and -g1 for line tables:
	# cov_report.py maps blocks with addr2line). Without LTO, three things LTO hid need a fix, all
	# compiled in only for cov: the zstd/lzma archives after libchdr (EXTRA_LIBS), psxmem.c inlines
	# CAST_SetGQR (its asm needs a constant register), and perf_prof.c defines weak stubs for the
	# symbols that dead stores in cdrIsoInit and one unreachable GL call reference.
	# The cov run also records the full per-vblank guest record (VSG5, the same as gate): a coverage reference counts only when
	# that record equals the gate run's, vblank for vblank (abcmp.py --refcheck; Docs/testing/TEST_METHOD_DESIGN.md, "What PROVEN requires").
	cov)   PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_GATE=1 -DPERF_PROF_COV=1 -fsanitize-coverage=trace-pc -fno-lto -g1"
	       MAKE_EXTRA=("EXTRA_LIBS=-lzstd -llzma -lzlibstatic") ;;
	# pmc: light plus Broadway's performance counters and the GP's own (gputil: GP-bound or not), for a hardware session.
	pmc)   PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_VSIG=0 -DPERF_PROF_PMC=1 -DPERF_PROF_GPUTIL=1" ;;
	# hprof: light plus the sampling profiler (src/wii/hprof.c, hprof_NN.bin per game,
	# scripts/hprof_view.py). Uses PMC1, so not with pmc.
	hprof) PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_VSIG=0 -DPERF_PROF_HPROF=1" ;;
	# texcheck: deep plus the texture-cache staleness oracle (gpuTexture.c, "texcheck:" in
	# perf.log): every cache hit is checked against VRAM. Slow; for correctness runs only.
	# Its own test: add -DTEXCHECK_SELFTEST=1 (a custom PROBES list); 1 hit in 64 then gets a
	# changed texel, and texcheck: stale must equal hits/64 (MediEvil, 3600 vblanks: 7834 of
	# 501390). The normal build reads stale=0 there and on bm_trace.txt in both GxMask modes
	# (2026-10-21); the expected split follows upload_semi_flag(), so keep the two in step.
	texcheck) PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_GPUSPLIT=1 -DPERF_PROF_GTE=1 -DPERF_PROF_SPU=1 -DPERF_PROF_GPUTIL=1 -DPERF_PROF_TEXCHECK=1" ;;
	# play: a debug build to play with on a real console (Docs/guide/DEBUG_PLAY.md). light without the
	# per-vblank RAM hash (vsig), no on-screen debug text (the -U come after the Makefile's -D),
	# and the logs in sd:/wiistation/debuglogs/, written by the heartbeat thread
	# (src/wii/play_log.c). Its own output and objects: build/WiiSXRX_play.dol, build/play/.
	# Plus pmc's counters (Broadway's, set 1 by default: IPC, L1 load-miss cycles, mispredicts; the GP's
	# gputil): a few register reads a vblank, a line per perf report, so near zero cost.
	play)  PROBE_DEFINES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_VSIG=0 -DPERF_PROF_PMC=1 -DPERF_PROF_GPUTIL=1 -DPERF_PLAY=1 -UDISP_DEBUG -USHOW_DEBUG" ;;
	*)     PROBE_DEFINES="$PROBES" ;;
esac
DEBUG_NAME=debug LIGHTREC=lightrecWithLog
[ "${PROBES:-}" = play ] && DEBUG_NAME=play   # the debug Lightrec, with its asserts: a play session should find its bugs (user, 2026-10-19)
# WS_DEBUG_NAME=NAME (a word): a debug build of its own, build/WiiSXRX_NAME.dol from objects in build/NAME/, so
# WiiSXRX_debug.dol (the DOL movies are recorded with) stays as it is. `wsx.sh test` builds with tier_<preset>.
if [ -n "${WS_DEBUG_NAME:-}" ]; then
	case "$WS_DEBUG_NAME" in *[!A-Za-z0-9_]*|debug|play|release) echo "WS_DEBUG_NAME=$WS_DEBUG_NAME: a word, not debug/play/release"; exit 1 ;; esac
	DEBUG_NAME=$WS_DEBUG_NAME
fi
# WS_RELEASE_NAME=NAME (a word): the same for a release build, build/WiiSXRX_NAME.dol from build/NAME/, so
# WiiSXRX_Release.dol stays as it is (scripts/probe_cost.py builds pc_release).
RELEASE_NAME=Release RELEASE_DIRS=""
if [ -n "${WS_RELEASE_NAME:-}" ]; then
	case "$WS_RELEASE_NAME" in *[!A-Za-z0-9_]*|debug|play|release|Release) echo "WS_RELEASE_NAME=$WS_RELEASE_NAME: a word, not debug/play/release"; exit 1 ;; esac
	RELEASE_NAME=$WS_RELEASE_NAME
	RELEASE_DIRS="TARGET=WiiSXRX_${RELEASE_NAME}${OGC_SUFFIX} BUILD=${RELEASE_NAME}${OGC_SUFFIX}"
fi
# Makefile_Wii's names, overridden for the play build so it sits beside WiiSXRX_debug.dol
DEBUG_DIRS="TARGET=WiiSXRX_${DEBUG_NAME}${OGC_SUFFIX} BUILD=${DEBUG_NAME}${OGC_SUFFIX} LIGHTREC_LIB=$LIGHTREC"
[ -n "$PROBE_DEFINES" ] && echo "probe gates: $PROBE_DEFINES"

# make compares timestamps, not compiler flags, so changing PROBES on its own rebuilds
# nothing and you silently get the previous build back. Remember what the objects were
# compiled with and clean when it changes.
PROBE_STAMP="$WS_BUILD_REL/${DEBUG_NAME}${OGC_SUFFIX}/.probe_defines"
# Debug builds only: a release build does not use the gates, and cleaning the debug tree
# from it threw away WiiSXRX_debug.dol whenever the last debug build had PROBES set.
if [ "${1:-debug}" != "${1#debug}" ] && [ -d "$WS_BUILD_REL/${DEBUG_NAME}${OGC_SUFFIX}" ] && [ "$(cat "$PROBE_STAMP" 2>/dev/null)" != "$PROBE_DEFINES" ]; then
	echo "probe gates changed since the last build -- cleaning so the change takes effect"
	make -C src/wii -f Makefile_Wii $DEBUG_DIRS clean >/dev/null 2>&1 || true
fi
# Objects are LTO bytecode, and a newer GCC of the same major version links an older one's without
# a word but misreads its per-function target options: devkitPPC r51 (GCC 16.2) linking r50's
# objects emitted dlmzb, a PPC440 instruction Broadway lacks, and the build hung the bench Wii at
# start-up (2026-10-28). Remember the compiler and libogc each object tree was built with; on a
# change, drop the objects (rm, not make clean: the DOL stays until the relink replaces it).
TOOL_ID="$("$DEVKITPPC/bin/powerpc-eabi-gcc" --version | head -n 1) $(grep -h '_V_STRING' "$DEVKITPRO/libogc/include/ogc/libversion.h" 2>/dev/null)"
case "${1:-debug}" in
	debug*) OBJ_DIR="$WS_BUILD_REL/${DEBUG_NAME}${OGC_SUFFIX}" ;;
	release*) OBJ_DIR="$WS_BUILD_REL/${WS_RELEASE_NAME:-release}${OGC_SUFFIX}" ;;
	*) OBJ_DIR= ;;
esac
if [ -n "$OBJ_DIR" ] && [ -d "$OBJ_DIR" ] && [ "$(cat "$OBJ_DIR/.toolchain" 2>/dev/null)" != "$TOOL_ID" ]; then
	echo "toolchain changed since $OBJ_DIR was built -- rebuilding its objects"
	find "$OBJ_DIR" -name '*.o' -delete
fi
# A source file that moved to another folder leaves a .d file whose first prerequisite is the old
# path, and make stops with "No rule to make target" (gui2/ -> src/wii and src/ui/i18n, 2026-12-06).
# Drop each .d whose source is gone, and its object, so make builds the object from the new place.
# One awk for every .d: a fork per file costs seconds in MSYS.
if [ -n "$OBJ_DIR" ] && [ -d "$OBJ_DIR" ]; then
	awk 'FNR == 1 { t = $0; sub(/^[^:]*: */, "", t); sub(/ *\\$/, "", t); if (t != "") { split(t, a, " "); print FILENAME "\t" a[1]; nextfile } next }
	     FNR == 2 { split($0, a, " "); print FILENAME "\t" a[1]; nextfile }' "$OBJ_DIR"/*.d 2>/dev/null |
	while IFS=$'\t' read -r dep src; do
		if [ -n "$src" ] && [ ! -e "$src" ]; then
			echo "$src is gone -- rebuilding $(basename "${dep%.d}").o"
			rm -f "$dep" "${dep%.d}.o"
		fi
	done || true   # no .d yet: awk fails on the unexpanded glob (set -e, pipefail)
fi
# The profiling OpenGX takes the same gates, and the debug and play builds share it: its own
# stamp, so switching between them rebuilds it.
OGX_STAMP="$DEPS_ROOT/opengx/obj_prof.defines"
if [ "${1:-debug}" != "${1#debug}" ] && [ "$(cat "$OGX_STAMP" 2>/dev/null)" != "$PROBE_DEFINES" ]; then
	rm -rf "$DEPS_ROOT"/opengx/obj_prof
fi

# The five dependency archives (opengx, zstd, lzma, zlibstatic, chdr) build
# to their own deps/*/lib directories; src/wii/Makefile_Wii links against
# those paths directly via -L, so no "make install" step is needed here.
# lightrec (deps/lightrec) and, since 2026-09-30, GNU Lightning (deps/lightning) are built here;
# the prebuilt liblightning.a still in devkitPPC-r41-2/powerpc-eabi/lib is no longer linked
# (deps/lightning/lib comes first in the -L list).
# The Wii Makefiles make the .elf depend only on its own objects, not
# on the dependency archives, so an edit confined to e.g. deps/opengx rebuilds
# libOpengx.a but never relinks -- and elf2dol then regenerates a fresh-looking
# .dol from the stale .elf. Drop the .elf when any archive is newer than it.
relink_if_deps_newer() {
	local elf="$1" a
	[ -f "$elf" ] || return 0
	for a in "$DEPS_ROOT"/*/lib/*.a; do
		if [ "$a" -nt "$elf" ]; then
			echo "$a is newer than $elf -- forcing relink"
			rm -f "$elf"
			return 0
		fi
	done
}

case "${1:-debug}" in
	debug)
		# PROBE_DEFINES reaches the profiling OpenGX library too: its per-draw probes are
		# gated like the plugin's, and a library built with other gates than the plugin
		# reads state the plugin never writes.
		make opengx.a $LIGHTREC.a lightning.a zstd.a lzma.a zlibstatic.a chdrstatic.a hbcagent.a smb2.a PROBE_DEFINES="$PROBE_DEFINES"
		printf '%s' "$PROBE_DEFINES" > "$OGX_STAMP"
		relink_if_deps_newer $WS_BUILD_REL/WiiSXRX_${DEBUG_NAME}${OGC_SUFFIX}.elf
		make -C src/wii -f Makefile_Wii $DEBUG_DIRS EXTRA_CFLAGS="$PROBE_DEFINES" ${MAKE_EXTRA[@]+"${MAKE_EXTRA[@]}"}
		mkdir -p $WS_BUILD_REL/${DEBUG_NAME}${OGC_SUFFIX} && printf '%s' "$PROBE_DEFINES" > "$PROBE_STAMP"
		echo "Output: $WS_BUILD_REL/WiiSXRX_${DEBUG_NAME}${OGC_SUFFIX}.dol"
		;;
	debug-warn)
		make opengx.a lightrecWithLog.a lightning.a zstd.a lzma.a zlibstatic.a chdrstatic.a hbcagent.a smb2.a
		relink_if_deps_newer $WS_BUILD_REL/WiiSXRX_debug${OGC_SUFFIX}.elf
		make -C src/wii -f Makefile_Wii WARN=1
		echo "Output: $WS_BUILD_REL/WiiSXRX_debug${OGC_SUFFIX}.dol"
		;;
	release)
		make opengx.a lightrecNoLog.a lightning.a zstd.a lzma.a zlibstatic.a chdrstatic.a hbcagent.a smb2.a
		relink_if_deps_newer $WS_BUILD_REL/WiiSXRX_${RELEASE_NAME}${OGC_SUFFIX}.elf
		make -C src/wii -f Makefile_Wii_Release $RELEASE_DIRS
		echo "Output: $WS_BUILD_REL/WiiSXRX_${RELEASE_NAME}${OGC_SUFFIX}.dol"
		;;
	release-warn)
		make opengx.a lightrecNoLog.a lightning.a zstd.a lzma.a zlibstatic.a chdrstatic.a hbcagent.a smb2.a
		relink_if_deps_newer $WS_BUILD_REL/WiiSXRX_Release${OGC_SUFFIX}.elf
		make -C src/wii -f Makefile_Wii_Release WARN=1
		echo "Output: $WS_BUILD_REL/WiiSXRX_Release${OGC_SUFFIX}.dol"
		;;
	clean)
		make clean
		;;
	*)
		echo "Usage: $0 [debug|release|debug-warn|release-warn|clean]"
		exit 1
		;;
esac
# Reached only when the build succeeded (set -e): the objects now match this toolchain.
if [ -n "$OBJ_DIR" ]; then mkdir -p "$OBJ_DIR"; printf '%s' "$TOOL_ID" > "$OBJ_DIR/.toolchain"; fi
