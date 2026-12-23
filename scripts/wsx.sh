#!/bin/bash
# wsx.sh -- the short way round the build / run / read loop, for people and for models
# working with a small context: one command per step, one screen of output per step.
#
#   scripts/wsx.sh build debug|release [all|light|ach|speed|min|deep|pmc|hprof|play]  build through the devkitPro shell;
#                                                         prints the DOL and its time, or the errors
#                                                         (play: WiiSXRX_play.dol, Docs/guide/DEBUG_PLAY.md)
#   scripts/wsx.sh run NAME [options]                     one unattended Dolphin run, then its summary
#        --dol debug|play|release|PATH   what to boot (default debug). The DOL is COPIED into the
#                                   run directory first, so a rebuild between queued runs
#                                   cannot change what boots.
#        --secs N                   run length, wall seconds (default 120: short runs are the rule)
#        --input speech|title|FILE  autoinput script: scripts/autoinput/spyro_<name>.txt or a file
#        --set K=V[,K=V...]         settings on top of the base (gpuPlugin=2 FPS=1 PadType1=1 PadAutoAssign=0)
#        --dsp                      DSP sound path: SoundDriver=1 and Dolphin DSP LLE
#        --nodump                   no audio dump
#        --fast                     THE DEFAULT for run (not for chain, menu, state, abstate):
#                                   Dolphin as fast as the PC allows (about 2x): frames and guest
#                                   time are unchanged, and SoundRateControl=0 SoundTempo=0 make
#                                   the audio dump bit-identical to a normal-speed run (with the
#                                   rate control on, two Dolphin runs agree for a minute or two at
#                                   best: skill references/measuring.md, scripts/aq_cmp.py).
#                                   --secs is wall time, so a fast run covers about twice the game.
#                                   The verdict prints no speed for a fast run.
#        --realtime                 normal speed, sound rate control as set: for anything about
#                                   timing (speed, pacing, audio rate control, --dsp sound)
#        --autoboot spyro|bios|none which autoboot file (default spyro)
#        --env VAR=VALUE            extra environment for dolphin_run.sh (CACHE=1, XFB_RAM=1 ...)
#        --card FILE|DIR            put FILE (or the folder DIR) in the card's wiistation/ folder for
#                                   the run (repeatable): the per-game input scripts a chained
#                                   autoboot names, or a settings/ folder with a game's own file
#        --settings FILE            the lines of FILE after the base and --set (a whole settings.ini)
#        --base NAME                the verdict also compares with an earlier run of the same test:
#                                   speed per game, frames and audio
#   scripts/wsx.sh chain NAME CHAINFILE [options]         a chained autoboot (several games, one
#                                   boot) from scripts/chains/; stages the input scripts it names,
#                                   runs until the console powers off, prints scripts/chain_table.py.
#                                   Same options as run, but REAL TIME by default (a chain measures
#                                   speed; --fast to override); --secs is the limit for the whole chain.
#   scripts/wsx.sh state NAME GAME --at V [--rec REC] [--ct 0|1] [options]
#                                   boot GAME (part of its folder name in chains/all.txt, or the game
#                                   of recording REC), play REC if given, and save the game at vblank V
#                                   as save state NAME on the test card (Docs/testing/SAVE_STATES.md)
#   scripts/wsx.sh abstate RUN STATE VBL SETS... [--rec REC] [options]
#                                   one boot: each SETS ("K=V,K=V", or - for none) runs VBL vblanks
#                                   from save state STATE; prints the table. --rec plays REC on.
#   scripts/wsx.sh states [list|make|check] [NAME...] [--force]
#                                   the save-state library (scripts/states.txt): test moments to
#                                   start from with abstate instead of booting and playing there;
#                                   make records missing ones, check loads each twice (same = ok)
#   Every run, chain and menu comparison ENDS with its verdict: "VERDICT NAME: OK|RAN|CHECK|
#                                   NO-RESULTS|DIFFERS | speed per game" and <= 6 lines (where to
#                                   look). Also .runs/NAME/verdict.txt and verdict.json. Read it first.
#                                   run and chain EXIT with it: 0 OK or RAN (a chain with no #expect or
#                                   # verdict: line ran, nothing was judged), 1 CHECK/DIFFERS, 2 NO-RESULTS
#   scripts/wsx.sh wait NAME [--timeout S]                wait for a run started in the background
#                                   and print its verdict (default 540 s; exit 4 = still running)
#   scripts/wsx.sh summary NAME...                        re-read finished runs (run_summary.py)
#   scripts/wsx.sh table NAME [--detail gpu|tex|cpu|lc|pmc|upl]  a chain's per-game table (chain_table.py)
#   scripts/wsx.sh compare A [B] [--detail GROUP] [--explain]  two chains, or one A/B chain's pairs
#                                   (chain_compare.py); --explain adds <= 8 lines on what changed (llm)
#   scripts/wsx.sh abcheck BASE_DOL NEW_DOL [CHAIN]       A/B gate: the chain (default ref_gate2.txt) on both DOLs
#                                   (a base runs once per DOL sha256 + chain content, only when complete;
#                                   .runs/abcache), abcmp.py, cov_gate.py (needs ABC_BASE_REV and ABC_NEW_REV);
#                                   one line SAME / DIFFER (game, vblank, hash) / INCOMPLETE, then a COVERAGE line and a
#                                   last line RESULT: PROVEN (exit 0) | SAME, NOT PROVEN (...) (5) | DIFFER (1) |
#                                   INCOMPLETE (3) | NO COMPARISON (2). PROVEN needs the gate preset (VSG5: per-vblank hashes incl. the audio driver output, plus frm_NN.bin, the hash of every presented frame; run with --env XFB_RAM=1 --set FPS=0) on both DOLs.
#                                   Coverage references are bound EXACTLY: the store measured on ABC_BASE_REV (BASE side) and, with
#                                   ABC_NEW_COV=1, on ABC_NEW_REV (NEW side), each also proven to have taken the gate run's guest path
#                                   (abcmp.py --refcheck). No BASE reference: NOT PROVEN, "run wsx.sh covbase at BASE" or ABC_BASE_COV=1
#                                   (builds it; ABC_*_REV must be commits, not WORKTREE). Each reference costs a cov build + chain run
#                                   (+25 min the first time, cached in $COV_LIB, default $GAME_LIBRARY/cov). Without ABC_NEW_COV, added or rewritten code is NOT PROVEN.
#                                   Minutes long: run_in_background (Docs/testing/TEST_METHOD.md)
#   scripts/wsx.sh covbase [CHAIN]                        coverage reference of CHAIN at HEAD (cov build, chain run, check complete)
#                                   into $COV_LIB/<rev12>_cw_<chain>_<key>/ with bins/ (hit sets, per-vblank record, run
#                                   settings: what abcmp.py --refcheck needs; run once per BASE you want to judge against;
#                                   long: run_in_background; env COV_SECS, COVBASE_REDO=1)
#   scripts/wsx.sh abckey CHAIN                           the chain key (the store name <rev12>_<it>)
#   scripts/wsx.sh triage NAME [question]                condense a run's logs with the local LLM into
#                                   <= 15 lines, saved to .runs/NAME/triage.txt (run_triage.py)
#                                   run/chain/wii_lab/wii_crash_job do this by themselves when a run
#                                   looks wrong (a "triage:" block); WSX_NO_LLM=1 turns that off
#   scripts/wsx.sh frames A B [--crop OUT.png]            two runs' frame dumps, pixel by pixel (frame_compare.py)
#   scripts/wsx.sh menu NAME --dol A.dol [--dol2 B.dol] (--page N | --input FILE | --pointer STEPS) [--secs S] [--set K=V,...] [--pad]
#                                   guarded menu comparison (menu_compare.py): one or two builds,
#                                   every frame kept; Wiimote Source=0 during the run and restored
#                                   byte for byte after. --page compares the first settled frame;
#                                   --input walks frame by frame and warns if the menu never moved.
#                                   --pointer STEPS: scripted Wii Remote pointers (scripts/dsu_pointer.py,
#                                   a DSU server on a free port; only the remotes the steps name are on);
#                                   with --input or alone (a walk); KEEP_FRAMES=1 keeps the frames
#                                   Output: .runs/menu_NAME/ (before_after.png, input.txt)
#   scripts/wsx.sh audio A B [--mono [--tol N]]           two runs' audio dumps, sample by sample (wav_compare.py --exact);
#                                                         --mono: B (SoundOutput=1) == (A.L + A.R) >> 1 at one delay
#                                                         (CPU driver: exact at 0; DSP driver: 576 frames, --tol 1)
#   scripts/wsx.sh test smoke|area NAME|changed [BASE]|release [--list] [--no-wii] [--only ID,..] [--dol PATH]
#                                   the test tiers (scripts/test_tier.py, tests/manifest.toml, Docs/testing/TEST_TIERS.md):
#                                   builds each preset once as build/WiiSXRX_tier_<preset>.dol (WS_DEBUG_NAME; the debug and
#                                   release DOLs stay as they are), runs and judges each test, writes .runs/test_<tier>_<stamp>/
#                                   summary.txt + summary.json; exit 0 PASS (every test PASS, REPORTED, PASS-RERUN or an
#                                   allowed SKIP; release: PASS and REPORTED only), 1 FAIL (a FAIL, NO-RESULTS or WII-LOST),
#                                   5 INCOMPLETE (a RAN, a SKIP not allowed, a PASS-RERUN in release), 2 usage/manifest
#   scripts/wsx.sh test rejudge .runs/test_<tier>_<stamp>   judge a finished tier's runs again (no build, no run)
#   scripts/wsx.sh last                                   summary of the newest run
#   scripts/wsx.sh runs                                   list runs
#
# Runs live in $WSX_RUNS (default <repo>/.runs, gitignored); each holds boot.dol, settings.cfg,
# autoinput.txt, run.info, run.log and everything dolphin_run.sh collects. Several runs in one
# shell line -- `wsx.sh run a ...; wsx.sh run b ...; wsx.sh summary a b` -- give one table.
set -u
REPO="$(cd "$(dirname "$0")/.." && pwd)"
RUNS="${WSX_RUNS:-$REPO/.runs}"
P="$REPO/scripts/runfiles"                # the autoboot, input and settings presets
. "$REPO/scripts/ws_paths.sh"              # WS_BUILD_REL, ws_out: where a build puts its DOLs (build/)
. "$REPO/scripts/tools_env.sh"             # ~/wii-tools.env: DEVKITPRO, PYTHON, GAME_LIBRARY (scripts/tools.py check)
LIB="${GAME_LIBRARY:-}"                   # the game library; save states are in $LIB/states
COV_LIB="${COV_LIB:-${LIB:+$LIB/cov}}"   # durable coverage references <rev12>_cw_<chain>_<key>/cov.json (wsx.sh covbase); "cw" = windowed (audit 9); older unwindowed stores stay, unused
DKP_BASH="${DEVKITPRO:-}/msys2/usr/bin/bash.exe"
cmd="${1:-}"; shift || true

# Only a run of OUR OWN is a reason not to build: the build would take CPU from it. The user's
# own Dolphin, and another project's runs, have their own profile and are not ours to stop for.
dolphin_running() { bash "$REPO/scripts/profile.sh" dolphin-busy ANY; }

# chain_key CHAINFILE: 16 hex digits over everything a chain run takes from the repo: the chain file, every input script
# a game line names (sd:/wiistation/<f> = scripts/autoinput/<f>; the chain is also the autoboot file), the idle input the
# chain run passes, the run drivers (scripts/dolphin_run.sh, scripts/profile.sh), every file of scripts/runfiles/ (the
# settings, input and autoboot presets) and of profiles/template/ (the Dolphin profile each run starts from). abcheck's cache
# and the cov store name use it, so a changed chain, input, driver or profile never matches an older result. A missing
# file is hashed as a "== missing" marker, never left out. wsx.sh itself is not in it (it churns): the settings it writes
# into a run are measured instead (settings.cfg, dolphin-options.txt: abcmp.py --refcheck). The game files themselves are
# not in it: ABC_RERUN_BASE=1 after changing those.
# chain_key is scripts/chain_key.py (one process: the shell version it replaced forked a `cat` for each of about 180 input files, 1 s at full
# speed and 5-7 s on a throttled PC, and is run by every abcheck); abcheck_selftest.py holds a golden key of a synthetic repo.
chain_key() { "$PYTHON" "$REPO/scripts/chain_key.py" "$REPO" "$P" "$1"; }

# cov_tree_clean DIR: 0 when the checkout DIR is exactly its HEAD's source (no tracked file other than .md differs, and no untracked,
# non-ignored file that can change the DOL: scripts/build.sh copies those into the build and the Makefile wildcards compile them);
# else 1, with the reason on stdout.
cov_tree_clean() {
	local d="$1" dirty untr urc
	dirty=$(git -C "$d" status --porcelain --untracked-files=no | grep -v -E '\.md$' || true)
	if [ -n "$dirty" ]; then echo "tracked files differ from HEAD (commit or stash first, the cov DOL must be HEAD's source):"; echo "$dirty" | head -5; return 1; fi
	untr=$("$PYTHON" "$REPO/scripts/cov_gate.py" --untracked --repo "$d"); urc=$?
	if [ "$urc" -ne 0 ]; then echo "untracked files that can change the DOL (the build copies them; commit, remove or ignore them, the cov DOL must be HEAD's source):"; echo "$untr" | head -5; return 1; fi
	return 0
}

# cov_ref_make REV SRCDIR CF CB CBK: the ONE way a coverage reference is made (covbase at HEAD, abcheck's ABC_NEW_COV=1 for NEW).
# REV = full commit sha, SRCDIR = a checkout whose HEAD is REV and whose tree is clean. Builds the cov DOL in SRCDIR
# (`wsx.sh build debug cov`, run with SRCDIR's own wsx.sh), runs the chain on it alone, checks every game finished
# (abcmp.py --complete --cov), indexes the ELF, writes $COV_LIB/<rev12>_cw_<CBK>/{cov.json,idx.json,bins/} with the build's
# dependency set (depbundle.sh + depset.py, stored as "build_deps"). A store that already exists is reused (COVBASE_REDO=1 remakes it).
# Prints progress on stdout; returns 0 ok, 1 build/index failed, 2 refused (tree not clean, other run going), 3 chain did not finish.
# Test hook: COV_BUILD_CMD replaces the build command (run in SRCDIR); the self-tests use it to fail without a toolchain.
# One maker at a time: two would run Dolphins side by side and share a run folder (seen 2026-11-21: interleaved output, a
# half-written idx.json). The lock is the folder $COV_LIB/.making with the maker's Windows PID in it, built whole and renamed
# into place (no moment without a PID); a lock whose process is gone is taken over. Reusing an existing store takes no lock.
cov_ref_make() {
	local store="$COV_LIB/${1:0:12}_cw_$5" rc
	if [ -f "$store/cov.json" ] && [ -z "${COVBASE_REDO:-}" ]; then cov_ref_make_locked "$@"; return; fi
	if [ -n "${COV_LOCK_HELD:-}" ]; then cov_ref_make_locked "$@"; return; fi   # the caller took the lock before it touched the tree (abc_cov_make)
	cov_lock_take || return 2
	cov_ref_make_locked "$@"; rc=$?
	cov_lock_release
	return $rc
}
# cov_lock_take / cov_lock_release: the one lock of the makers (covbase, abcheck's cov maker). The lock must be taken BEFORE anything
# touches the tree a build runs in (abc_cov_make checks out the covnew worktree): a refused second maker must leave it alone.
# The lock is built WHOLE and put in place by one rename: the maker writes its Windows PID into a folder of its own, `.making.new.<PID>`, and
# `mv -T`s that to `.making`. `mv -T` onto an existing non-empty folder fails, so of several makers exactly one gets the lock, and a lock with
# no PID in it cannot exist (audit 12: a maker killed between `mkdir .making` and the PID write left one, and every later maker refused it for
# ever). A killed maker leaves at most (a) a `.making.new.<PID>` folder, which blocks nobody (each maker has a name of its own; the folders of dead
# PIDs, and any older than a day, are pruned by the next maker), (b) a lock with its PID, which is taken over as below, (c) a grave and no lock
# (killed in a takeover): the next maker's rename finds `.making` free. Every state is one the next maker resolves; none needs a person.
# Takeover of a lock whose process is gone (or which holds no readable PID: this code never makes one, so it is a leftover of the older method or
# of a person, never a maker in progress): the lock folder is renamed to a name that belongs to that one dead lock, `.making.dead.<PID>.<mtime of
# its pid file>`, then our own lock is renamed into place. `mv -T` renames only onto a name that is free, so of several makers that saw the
# same dead lock exactly one wins: the others find the grave already there. The move always starts from `.making`, whatever lock stands there;
# so what protects the winner's new lock from a slow maker with the old view is ONLY that the grave still exists (that maker computes the same
# grave name). Therefore the winner's own grave is never pruned while it protects the lock, and a grave is aged from the day it was made (touch
# after the move; mv keeps the mtime of the dead lock, which may be older). A maker that does move a lock it did not mean to checks the PID
# inside and puts it back. Between the grave and the new lock `.making` is free: a maker that takes it there wins, and we refuse (our rename fails).
# Accepted residue: a maker killed between the move and the `touch` leaves a grave with the dead lock's old mtime, which a later maker may prune
# at once; that only matters to a slow maker that has been stalled across two lock lifetimes with a view older than both (and then its move
# still ends in the put-back check). The graves are never reused; the ones made more than a day ago are pruned. The PID is matched exactly:
# field 2 of tasklist's CSV line (a plain grep would match 1234 in 51234).
cov_pid_alive() {   # WINPID: 0 when a process with exactly that PID runs
	tasklist //FO CSV //NH //FI "PID eq $1" 2>/dev/null | awk -F'","' -v p="$1" 'BEGIN{r=1} $2==p {r=0} END{exit r}'
}
cov_lock_take() {
	# every store write takes this lock first: with no COV_LIB (and no GAME_LIBRARY) it would be the root folder
	[ -n "$COV_LIB" ] || { echo "coverage store: set GAME_LIBRARY (python scripts/tools.py setup) or COV_LIB" >&2; return 2; }
	local l="$COV_LIB/.making" me n w wn t g d p
	mkdir -p "$COV_LIB"
	me=$(cat "/proc/$$/winpid" 2>/dev/null || echo "$$")
	n="$l.new.$me"
	for d in "$l".new.*; do   # the unfinished locks of makers that were killed (a live maker's folder, ours too, is left alone)
		[ -d "$d" ] && [ "$d" != "$n" ] || continue
		p=${d##*.}
		if [[ "$p" =~ ^[0-9]+$ ]] && cov_pid_alive "$p"; then continue; fi
		rm -rf "$d"
	done
	find "$COV_LIB" -maxdepth 1 -name '.making.new.*' ! -path "$n" -mtime +0 -exec rm -rf {} + 2>/dev/null
	rm -rf "$n"   # an old folder of this PID (reused)
	if ! { mkdir "$n" && echo "$me" > "$n/pid"; } 2>/dev/null; then
		rm -rf "$n"
		echo "cov reference: could not write the PID into the lock $n"; return 2
	fi
	if ! mv -T "$n" "$l" 2>/dev/null; then   # held, or a leftover
		w=$(cat "$l/pid" 2>/dev/null)
		if [[ "$w" =~ ^[0-9]+$ ]] && cov_pid_alive "$w"; then
			rm -rf "$n"
			echo "cov reference: another one is being made (lock $l, Windows PID $w); wait for it, or remove the folder if no wsx.sh is running"; return 2
		fi
		wn=none; [[ "$w" =~ ^[0-9]+$ ]] && wn=$w
		t=$(stat -c %Y "$l/pid" 2>/dev/null || stat -c %Y "$l" 2>/dev/null)
		echo "cov reference: taking over the lock of PID $wn (no longer running)"
		g="$l.dead.$wn.${t:-0}"
		if [ -z "$t" ] || ! mv -T "$l" "$g" 2>/dev/null; then rm -rf "$n"; echo "cov reference: lock $l was taken over by another maker just now"; return 2; fi
		touch "$g" 2>/dev/null   # the grave ages from now, not from the dead lock's mtime
		if [ "$(cat "$g/pid" 2>/dev/null)" != "$w" ]; then   # not the lock we saw (it was replaced while we looked): put it back
			mv -T "$g" "$l" 2>/dev/null
			rm -rf "$n"
			echo "cov reference: lock $l was taken by another maker just now"; return 2
		fi
		if ! mv -T "$n" "$l" 2>/dev/null; then rm -rf "$n"; echo "cov reference: lock $l was taken by another maker just now"; return 2; fi
		find "$COV_LIB" -maxdepth 1 -name '.making.dead.*' ! -path "$g" -mtime +0 -exec rm -rf {} + 2>/dev/null   # never our own grave
	fi
	return 0
}
cov_lock_release() { rm -rf "$COV_LIB/.making"; }
cov_ref_make_locked() {
	local rev="$1" src="$2" cf="$3" cb="$4" cbk="$5" r12 store dol elf n bun ra
	r12=${rev:0:12}; store="$COV_LIB/${r12}_cw_${cbk}"
	[ "$(git -C "$src" rev-parse HEAD)" = "$rev" ] || { echo "cov reference: $src is not at $r12"; return 2; }
	cov_tree_clean "$src" || return 2
	if [ -f "$store/cov.json" ] && [ -z "${COVBASE_REDO:-}" ]; then echo "cov reference: $store/cov.json exists (COVBASE_REDO=1 remakes it)"; return 0; fi
	if dolphin_running; then echo "cov reference: one of our runs is going; it needs the PC alone"; return 2; fi
	mkdir -p "$RUNS/dols"
	dol="$RUNS/dols/COV_${r12}.dol"; elf="$RUNS/dols/COV_${r12}.elf"; bun="$RUNS/dols/COV_${r12}.deps.txt"
	# The cov DOL of a revision does not depend on the chain: a retry after a failed or cut-off chain run, or the quick chain after
	# the full one at the same revision, reuses it (3-6 min saved). It is reused only when the file that stamps it (written right after
	# a build whose tree was verified clean and at REV, below) names exactly this REV, and its ELF and dependency set are there;
	# COVBASE_REDO=1 always rebuilds.
	if [ -z "${COVBASE_REDO:-}" ] && [ -f "$dol" ] && [ -f "$elf" ] && [ -f "$bun" ] && [ "$(cat "$dol.rev" 2>/dev/null)" = "$rev" ]; then
		echo "cov reference: reusing the cov DOL already built from $r12 ($dol)"
	else
		rm -f "$dol.rev"; nht=1; [ -z "${WSX_COV_HOSTTEST:-}" ] || nht=""
		# the build's own host tests (10 s) ran when the gate DOLs were built; a cov build adds only instrumentation (WSX_COV_HOSTTEST=1 keeps them)
		if [ -n "${COV_BUILD_CMD:-}" ]; then
			( cd "$src" && eval "$COV_BUILD_CMD" ) || { echo "cov reference: cov build failed ($COV_BUILD_CMD)"; return 1; }
		else
			WSX_NO_HOSTTEST="$nht" WSX_RUNS="$RUNS" bash "$src/scripts/wsx.sh" build debug cov || { echo "cov reference: cov build failed in $src"; return 1; }
		fi
		# the tree must still be exactly REV's source after the build (and before the store is written): a checkout or an edit during the
		# build (another session in the same folder) would make the DOL something other than REV; write nothing then
		if [ "$(git -C "$src" rev-parse HEAD)" != "$rev" ] || ! cov_tree_clean "$src" > /dev/null 2>&1; then
			echo "cov reference: $src changed during the build (HEAD is not $r12, or the tree is not clean): no reference written"; return 2
		fi
		cp "$(ws_out "$src" debug dol)" "$dol" && cp "$(ws_out "$src" debug elf)" "$elf" || { echo "cov reference: the cov build left no DOL/ELF in $(dirname "$(ws_out "$src" debug dol)")"; return 1; }
		# the build's dependency set: the .d files of the build just made (the same sources as the gate DOLs, one configuration)
		"$DKP_BASH" -lc "bash '$(cygpath -m "$REPO")/scripts/depbundle.sh' '$(cygpath -m "$src")' '$(cygpath -m "$bun")'" || { echo "cov reference: depbundle.sh failed (no dependency set)"; return 1; }
		echo "$rev" > "$dol.rev"
	fi
	n="covbase_${r12}_cw_${cbk}"
	bash "$0" chain "$n" "$cf" --dol "$dol" --fast --secs "${COV_SECS:-3000}" --env XFB_RAM=1 --set FPS=0 || true
	if ! "$PYTHON" "$REPO/scripts/abcmp.py" --complete --cov "$RUNS/$n"; then
		echo "cov reference: the chain run $RUNS/$n did not finish every game: no reference written (COV_SECS=${COV_SECS:-3000} was the limit)"; return 3
	fi
	"$PYTHON" "$REPO/scripts/cov_report.py" index "$elf" "$RUNS/dols/COV_${r12}.idx.json" || return 1
	mkdir -p "$store"
	ra=0; grep -q 'achievement_seed' "$bun" && ra=1   # the HTTPS stack is built only with build_ogc3/deps/ra_https; ra_transport.c then includes tests/achievement_seed.c
	"$PYTHON" "$REPO/scripts/cov_report.py" dump "$RUNS/dols/COV_${r12}.idx.json" "$RUNS/$n" --out "$store/cov.json" --rev "$rev" --repo "$REPO" \
		--dol-sha "$(sha256sum "$dol" | cut -c1-16)" --chain-name "$cb" --key "$cbk" --run "$n" --deps "$bun" --ra-https "$ra" || return 1
	# bins/: the hit sets, and what `abcmp.py --refcheck` needs to show the reference ran the same guest path as the gate run it
	# stands for: the per-vblank record, the three run-input files, the state lines of perf.log (not the whole log)
	mkdir -p "$store/bins"
	cp "$RUNS/$n"/cov_*.bin "$RUNS/$n"/vsig_*.bin "$RUNS/$n"/frm_*.bin "$RUNS/$n/chain.txt" "$RUNS/$n/settings.cfg" "$RUNS/$n/dolphin-options.txt" "$RUNS/$n/autoinput.txt" "$store/bins/" 2>/dev/null
	grep -a -E '^(state:|statefp:|statecheck:)' "$RUNS/$n/perf.log" > "$store/bins/perf.log" 2>/dev/null
	echo "cov reference: $cbk at $r12 in $store"
	return 0
}

# The summarise/compare steps below are Python. Plain `python` does not exist in the
# devkitPro MSYS2 bash on a stock machine, so PYTHON comes from ~/wii-tools.env. Building needs only DEVKITPRO.
if [ "$cmd" = build ]; then need DEVKITPRO "level 1"; else need PYTHON "level 2"; fi

# The automatic triage after a run (run_triage.py --auto: only when the run looks wrong, a
# "triage:" block of <= 10 lines). It never changes this script's exit code; WSX_NO_LLM=1 is off.
auto_triage() {
	[ -n "${WSX_NO_LLM:-}" ] && return 0
	"$PYTHON" "$REPO/scripts/run_triage.py" --auto "$1" || true
}

# The last lines of every run, chain and menu comparison: "VERDICT NAME: OK|RAN|CHECK|NO-RESULTS|
# DIFFERS | speed per game" and at most 6 lines under it (run_verdict.py), also in
# RUN_DIR/verdict.txt and verdict.json. Read it before any log. Pass rules for sets of runs: `wsx.sh test` (TEST_TIERS.md),
# which judges each test on top of this verdict. verdict DIR [BASE] [args...];
# BASE is a run name or directory (--base): speed, frames and audio against that run.
# Returns run_verdict.py's code, which `run` and `chain` exit with (issue #44): 0 OK or RAN (a chain with no
# #expect / # verdict: line: it ran, nothing was judged), 1 CHECK or DIFFERS, 2 NO-RESULTS.
verdict() {
	local d="$1" b="${2:-}"; shift 2 || shift $#
	if [ -n "$b" ] && [ ! -d "$b" ]; then b="$RUNS/$b"; fi
	"$PYTHON" "$REPO/scripts/run_verdict.py" "$d" ${b:+--base "$b"} "$@"
}

# menu: put the profile's WiimoteNew.ini back from its backup and check it by checksum. The
# menu branch sets MENU_INI, MENU_BAK and MENU_SHA (the checksum of the original) before it
# changes anything, and this runs on every way out of the script (trap EXIT).
menu_restore_ini() {
	[ -n "${MENU_BAK:-}" ] && [ -e "$MENU_BAK" ] || return 0
	if cp -f "$MENU_BAK" "$MENU_INI" && [ "$(sha256sum "$MENU_INI" | cut -d' ' -f1)" = "$MENU_SHA" ]; then
		rm -f "$MENU_BAK"; echo "WiimoteNew.ini restored (sha256 ${MENU_SHA:0:12}...)"
	else
		echo "WARNING: WiimoteNew.ini is not restored; the original is in $MENU_BAK"
	fi
}

case "$cmd" in
build)
	mode="${1:-debug}"; probes="${2:-light}"
	if dolphin_running && [ -z "${FORCE:-}" ]; then
		echo "one of our runs is going: a build now would skew its timing (FORCE=1 to build anyway)"; exit 2
	fi
	mkdir -p "$RUNS"
	# LIBOGC=2 (environment): the old libogc2 build, outputs WiiSXRX_*_ogc2.dol (scripts/build.sh)
	sfx=""; [ "${LIBOGC:-3}" = 2 ] && sfx="_ogc2"
	log="$RUNS/build_${WS_DEBUG_NAME:-${WS_RELEASE_NAME:-$mode}}$sfx.log"
	case "$mode" in
		# WS_DEBUG_NAME=NAME: build/WiiSXRX_NAME.dol from build/NAME/ (scripts/build.sh), WiiSXRX_debug.dol untouched
		debug*)   [ -n "${WS_RELEASE_NAME:-}" ] && { echo "WS_RELEASE_NAME is for release builds"; exit 2; }
		          dn=debug; [ "$probes" = play ] && dn=play; [ -n "${WS_DEBUG_NAME:-}" ] && dn=$WS_DEBUG_NAME
		          out="$WS_BUILD_REL/WiiSXRX_$dn$sfx.dol"; env="LIBOGC=${LIBOGC:-3} PROBES='$probes' WS_DEBUG_NAME='${WS_DEBUG_NAME:-}'" ;;   # quoted: a custom list of -D flags has spaces
		# WS_RELEASE_NAME=NAME: build/WiiSXRX_NAME.dol from build/NAME/, WiiSXRX_Release.dol untouched (scripts/probe_cost.py)
		release*) [ -n "${WS_DEBUG_NAME:-}" ] && { echo "WS_DEBUG_NAME is for debug builds"; exit 2; }
		          out="$WS_BUILD_REL/WiiSXRX_${WS_RELEASE_NAME:-Release}$sfx.dol"; env="LIBOGC=${LIBOGC:-3} WS_RELEASE_NAME='${WS_RELEASE_NAME:-}'" ;;
		*) echo "build debug|release"; exit 2 ;;
	esac
	# The menu's host tests (engine layout, page tables, explorer, covers) run before every build; a failure stops it.
	# WSX_NO_HOSTTEST=1 skips them.
	# Since 2026-12-12 (issue #42) that is tests/run_all.sh: the C/C++ suites, the achievements under ASan (WSL) and
	# every Python unittest, about a minute; before, only menu_engine/run.sh ran and a red Python test went unseen.
	if [ -z "${WSX_NO_HOSTTEST:-}" ]; then
		PYTHON="${PYTHON:-}" bash "$REPO/tests/run_all.sh" > "$RUNS/hosttest.log" 2>&1
		hrc=$?
		if [ $hrc -ne 0 ]; then
			echo "HOST TESTS FAILED (exit $hrc, WSX_NO_HOSTTEST=1 skips): see $RUNS/hosttest.log"
			grep -E '^(FAIL|ERROR|BUILD FAILED|FAILED)' "$RUNS/hosttest.log" | head -12; grep -E '^(SKIP|run_all: )' "$RUNS/hosttest.log"; exit 1
		fi
		grep -E '^(SKIP|run_all: )' "$RUNS/hosttest.log"   # every skip with its reason, then the total
	fi
	before=$(stat -c %Y "$REPO/$out" 2>/dev/null || echo 0)
	# a gate or cov DOL carries the id of the source tree it is built from (scripts/srctree.py): abcheck checks it against ABC_*_REV
	srctree=""; case "$probes" in gate|cov) srctree=$("$PYTHON" "$REPO/scripts/srctree.py" tree WORKTREE --repo "$REPO" 2>/dev/null) ;; esac
	"$DKP_BASH" -lc "cd '$(cygpath -m "$REPO")' && $env bash scripts/build.sh $mode" > "$log" 2>&1
	rc=$?
	after=$(stat -c %Y "$REPO/$out" 2>/dev/null || echo 0)
	if [ $rc -ne 0 ] || [ "$after" = "$before" ]; then
		echo "BUILD FAILED ($mode, exit $rc, dol unchanged: $([ "$after" = "$before" ] && echo yes || echo no)); first errors:"
		grep -n -B1 -A4 -E "error:|Error [0-9]|undefined reference" "$log" | head -30
		echo "(full log: $log)"; exit 1
	fi
	# an edit made while the build ran: the DOL may hold either tree, so no stamp (a stamp must be the tree the DOL was compiled from)
	if [ -n "$srctree" ]; then
		srctree2=$("$PYTHON" "$REPO/scripts/srctree.py" tree WORKTREE --repo "$REPO" 2>/dev/null)
		if [ "$srctree2" != "$srctree" ]; then
			echo "BUILD NOT STAMPED: the source tree changed while the build ran (before $srctree, after ${srctree2:-unreadable}); $out has no stamp. Do not edit source files during a build; build again."
			exit 1
		fi
	fi
	if [ -n "$srctree" ]; then "$PYTHON" "$REPO/scripts/srctree.py" stamp "$REPO/$out" "$srctree" || { echo "BUILD FAILED (the source stamp could not be written to $out)"; exit 1; }; fi
	case "$probes" in gate|cov) [ -n "$srctree" ] || echo "warning: no source tree id: $out has no stamp and abcheck will not call it PROVEN" ;; esac
	w=$(grep -c "warning:" "$log")
	echo "built $out $(date -d @"$after" +%T 2>/dev/null) ($w warnings, log $log)"
	grep -E "warning:" "$log" | grep -E "ratectl|sdl\.c|cube\.c|oldGpuFps|perf_prof" | head -5
	;;

run)
	name="${1:-}"; shift || true
	[ -n "$name" ] || { echo "run NAME [options]"; exit 2; }
	dol="debug"; secs=120; input="speech"; sets=""; dsp=""; dump=1; aboot="spyro"; extra=(); cards=(); fast=1; setfile=""; base=""
	while [ $# -gt 0 ]; do
		case "$1" in
			--base) base="$2"; shift 2 ;;
			--dol) dol="$2"; shift 2 ;;
			--secs) secs="$2"; shift 2 ;;
			--input) input="$2"; shift 2 ;;
			--set) sets="${sets:+$sets,}$2"; shift 2 ;;
			--dsp) dsp=1; shift ;;
			--nodump) dump=0; shift ;;
			--fast) fast=1; shift ;;
			--realtime) fast=""; shift ;;
			--autoboot) aboot="$2"; shift 2 ;;
			--env) extra+=("$2"); shift 2 ;;
			--card) cards+=("$2"); shift 2 ;;
			--settings) setfile="$2"; shift 2 ;;
			*) echo "unknown option $1"; exit 2 ;;
		esac
	done
	[ -z "$setfile" ] || [ -f "$setfile" ] || { echo "no such settings file: $setfile"; exit 2; }
	case "$dol" in
		debug|play|release) dolsrc="$(ws_out "$REPO" "$dol")" ;;
		*)       dolsrc="$dol" ;;
	esac
	[ -f "$dolsrc" ] || { echo "no such dol: $dolsrc"; exit 2; }
	case "$input" in
		speech|title) insrc="$REPO/scripts/autoinput/spyro_$input.txt" ;;
		*) insrc="$input" ;;
	esac
	[ -f "$insrc" ] || { echo "no such input script: $insrc"; exit 2; }
	case "$aboot" in
		spyro) ab="$P/autoboot_spyro.txt" ;;
		bios)  ab="$P/autoboot_bios.txt" ;;
		none)  ab="" ;;
		*)     ab="$aboot" ;;
	esac
	# Unthrottled, the Wii's clock runs 30x and more ahead of the PC's network: a share's mount uses up the boot guard's
	# 90 guest seconds in about 3 real ones, and the run ends in the loader (issue #48). A share game runs in real time.
	if [ -n "$fast" ] && [ -n "$ab" ] && grep -q '^smb:/' "$ab"; then
		fast=""; echo "note: --fast dropped: $(basename "$ab") has a game on the share (smb:/), and the network does not run faster with Dolphin"
	fi
	dir="$RUNS/$name"; mkdir -p "$dir"
	cp "$dolsrc" "$dir/boot.dol"
	cp "$insrc" "$dir/autoinput.txt"
	rm -rf "$dir/card" "$dir/frames"
	# what the last run under this name collected: a result this run does not produce must not stay behind
	rm -f "$dir"/*.log "$dir"/vram*.bin "$dir"/vram*.png "$dir"/xfb*.bin "$dir"/*.wav
	rm -f "$dir"/vsig_*.bin "$dir"/frm_*.bin "$dir"/vtl_*.bin "$dir"/cov_*.bin "$dir"/aq_*.bin "$dir"/cds_*.bin   # per-game files: a stale vsig_20.bin of a longer run would be read as a game of this one
	rm -f "$dir/dolphin.rc" "$dir/triage.txt" "$dir/verdict.json" "$dir/verdict.txt"
	date +%s > "$dir/running"   # until run_verdict.py writes verdict.json (wsx.sh wait)
	for c in "${cards[@]:-}"; do [ -n "$c" ] && mkdir -p "$dir/card" && cp -r "$c" "$dir/card/"; done
	{
		printf 'gpuPlugin = 2\nFPS = 1\nPadType1 = 1\nPadAutoAssign = 0\n'
		[ -n "$dsp" ] && printf 'SoundDriver = 1\n'
		[ -n "$fast" ] && printf 'SoundRateControl = 0\nSoundTempo = 0\n'   # before --set, which may override
		[ -n "$sets" ] && echo "$sets" | tr ',' '\n' | sed -E 's/^ *([^= ]+) *= *(.*)$/\1 = \2/'
		[ -n "$setfile" ] && cat "$setfile"
	} > "$dir/settings.cfg"
	envline="AUDIO_DUMP=$dump${dsp:+ DSP_LLE=1}${fast:+ FAST=1}${extra[@]:+ ${extra[*]}}"
	{
		echo "dol=$dol ($(basename "$dolsrc"), $(stat -c %y "$dolsrc" | cut -c1-19)) secs=$secs input=$(basename "$insrc") autoboot=$aboot"
		echo "settings: $(grep -v -E '^(gpuPlugin|FPS|PadType1|PadAutoAssign) ' "$dir/settings.cfg" | tr '\n' ' ')"
		echo "env: $envline  commit: $(git -C "$REPO" rev-parse --short HEAD 2>/dev/null)$(git -C "$REPO" diff --quiet 2>/dev/null || echo '+dirty')"
	} > "$dir/run.info"
	echo "run $name: $(head -1 "$dir/run.info")"
	if [ "$dump" = 1 ]; then export AUDIO_DUMP=1; else unset AUDIO_DUMP; fi
	[ -n "$dsp" ] && export DSP_LLE=1
	[ -n "$fast" ] && export FAST=1
	for e in "${extra[@]:-}"; do [ -n "$e" ] && export "$e"; done
	DOL="$dir/boot.dol" bash "$REPO/scripts/dolphin_run.sh" "$dir" "$secs" "$dir/autoinput.txt" "$dir/settings.cfg" ${ab:+"$ab"} > "$dir/run.log" 2>&1   # quoted: a checkout path with spaces
	rc=$?
	echo "$rc" > "$dir/dolphin.rc"
	grep -E "refusing|no such|STOPPED: dolphin.log|faults in dolphin.log: [1-9]|PANIC|Unknown instruction" "$dir/run.log" | head -5
	[ $rc -ne 0 ] && echo "dolphin_run.sh exit $rc (see $dir/run.log)"
	"$PYTHON" "$REPO/scripts/run_summary.py" "$dir"
	st=$?
	if [ -z "${WSX_TRIAGE_DEFER:-}" ]; then   # a chain does these once, at its end
		auto_triage "$dir"
		verdict "$dir" "$base"
		st=$?   # the verdict's code, not run_summary.py's (issue #44)
	fi
	exit $st
	;;

chain)
	# A chain file names its input scripts as sd:/wiistation/<file>; each is scripts/autoinput/<file>.
	name="${1:-}"; cf="${2:-}"; shift 2 || { echo "chain NAME CHAINFILE [options]"; exit 2; }
	[ -f "$cf" ] || cf="$REPO/scripts/chains/$cf"
	[ -f "$cf" ] || { echo "no such chain file: $cf"; exit 2; }
	# chainfile.py --scripts: the input scripts; exit 2 with the reason for a file WiiStation would not start as a chain
	# (first line not CHAIN: a blocking message box, measured 2026-10-17; a data line over 254 bytes: no chain at all)
	scripts=$("$PYTHON" "$REPO/scripts/chainfile.py" --scripts "$cf") || { echo "$scripts"; exit 2; }
	cardargs=()
	for f in $scripts; do
		[ -f "$REPO/scripts/autoinput/$f" ] || { echo "chain names sd:/wiistation/$f: no scripts/autoinput/$f"; exit 2; }
		cardargs+=(--card "$REPO/scripts/autoinput/$f")
	done
	WSX_TRIAGE_DEFER=1 bash "$0" run "$name" --realtime --autoboot "$cf" --input "$P/autoinput_none.txt" --nodump --env FRAMES_DUMP=False ${cardargs[@]+"${cardargs[@]}"} "$@" | grep -v "^  "
	[ "$cf" -ef "$RUNS/$name/chain.txt" ] || cp "$cf" "$RUNS/$name/chain.txt"   # run_verdict.py reads its `#expect` lines
	"$PYTHON" "$REPO/scripts/chain_table.py" "$RUNS/$name"   # its code (0 whenever perf.log has chain lines) is not the result
	"$PYTHON" "$REPO/scripts/benchdb.py" ingest "$RUNS/$name" >/dev/null 2>&1   # bench.sqlite in the baselines store (WS_BASELINES)
	auto_triage "$RUNS/$name"
	base=""; prev=""; for x in "$@"; do [ "$prev" = --base ] && base="$x"; prev="$x"; done
	verdict "$RUNS/$name" "$base"
	exit $?   # the verdict's code (issue #44)
	;;

state)
	# Save a game at a vblank: a one-game chain whose input script is "state save NAME V", plus
	# the pad lines of a recording if one is given. The state stays on the test card.
	name="${1:-}"; game="${2:-}"; shift 2 || { echo "state NAME GAME --at V [--rec REC] [--ct 0|1]"; exit 2; }
	at=""; rec=""; ct=0; rest=()
	while [ $# -gt 0 ]; do
		case "$1" in
			--at) at="$2"; shift 2 ;;
			--rec) rec="$2"; shift 2 ;;
			--ct) ct="$2"; shift 2 ;;
			*) rest+=("$1"); shift ;;
		esac
	done
	[ -n "$at" ] || { echo "state: --at VBLANK is needed"; exit 2; }
	if [ -n "$rec" ]; then
		rf="$REPO/scripts/autoinput/${rec}_play.txt"
		[ -f "$rf" ] || { echo "no recording $rf"; exit 2; }
		folder=$(sed -n 's/^# folder: //p' "$rf" | tr -d '\r'); cue=$(sed -n 's/^# cue: //p' "$rf" | tr -d '\r')
		c=$(sed -n 's/^# chain line: .*ControllerType=\([0-9]\).*/\1/p' "$rf" | tr -d '\r'); ct=${c:-$ct}
	else
		hit=$(tr -d '\r' < "$REPO/scripts/chains/all.txt" | grep -n '^sd:/wiistation/isos/' | grep -i -F -- "$game")
		[ "$(printf '%s' "$hit" | grep -c .)" = 1 ] || { echo "\"$game\" must match one game in scripts/chains/all.txt"; exit 2; }
		folder=${hit#*:}; cue=$(tr -d '\r' < "$REPO/scripts/chains/all.txt" | sed -n "$(( ${hit%%:*} + 1 ))p")
	fi
	mkdir -p "$RUNS/state_$name"
	sf="$REPO/scripts/autoinput/_state_$name.txt"
	{ echo "state save $name $at"; [ -n "$rec" ] && grep -v '^#' "$rf"; } > "$sf"
	printf 'CHAIN\n%s sd:/wiistation/_state_%s.txt PadAutoAssign=1 ControllerType=%s\n%s\n%s\n' \
		"$((at + 30))" "$name" "$ct" "$folder" "$cue" > "$RUNS/state_$name/chain.txt"
	bash "$0" chain "state_$name" "$RUNS/state_$name/chain.txt" --secs $((at / 30 + 200)) ${rest[@]+"${rest[@]}"} > /dev/null
	rm -f "$sf"
	grep -a "^state:" "$RUNS/state_$name/perf.log"
	need GAME_LIBRARY "level 2"; card="$LIB/states"   # promoted from each run's card when it ends (dolphin_run.sh)
	[ -f "$card/$name.txt" ] && sed -n '1,8p' "$card/$name.txt"
	;;

abstate)
	# Several settings from one saved moment, in one boot: a chain line per SETS, each loading
	# the state (State=NAME) and running VBL vblanks from it.
	run="${1:-}"; st="${2:-}"; vbl="${3:-}"; shift 3 || { echo "abstate RUN STATE VBL SETS... [--rec REC]"; exit 2; }
	need GAME_LIBRARY "level 2"; card="$LIB/states"   # promoted from each run's card when it ends (dolphin_run.sh)
	[ -f "$card/$st.txt" ] || { echo "no save state $st on the test card ($card); make it with wsx.sh state"; exit 2; }
	folder=$(sed -n 's/^# folder: //p' "$card/$st.txt" | tr -d '\r'); cue=$(sed -n 's/^# cue: //p' "$card/$st.txt" | tr -d '\r')
	rec=""; sets=(); rest=()
	while [ $# -gt 0 ]; do
		case "$1" in
			--rec) rec="$2"; shift 2 ;;
			--fast|--realtime|--nodump|--dsp) rest+=("$1"); shift ;;   # options without a value
			--*) rest+=("$1" "$2"); shift 2 ;;
			*) sets+=("$1"); shift ;;
		esac
	done
	[ ${#sets[@]} -gt 0 ] || { echo "abstate: give at least one SETS (\"K=V,K=V\" or -)"; exit 2; }
	# Every group ends with a fingerprint of the machine (statefp), so the groups can be
	# compared: the same settings twice must give the same line.
	sv=$(sed -n 's/^# vblank: //p' "$card/$st.txt" | tr -d '\r')
	ai="$REPO/scripts/autoinput/_abstate_$run.txt"
	{ echo "statefp $((sv + vbl - 1))"; [ -n "$rec" ] && grep -v '^#' "$REPO/scripts/autoinput/${rec}_play.txt"; } > "$ai"
	pad=""
	if [ -n "$rec" ]; then   # the recording's pad type
		c=$(sed -n 's/^# chain line: .*ControllerType=\([0-9]\).*/\1/p' "$REPO/scripts/autoinput/${rec}_play.txt" | tr -d '\r')
		[ -n "$c" ] && pad=" ControllerType=$c"
	fi
	mkdir -p "$RUNS/$run"
	cf="$RUNS/$run.chain.txt"; echo CHAIN > "$cf"
	for s in "${sets[@]}"; do
		kv=""; [ "$s" != "-" ] && kv=" $(echo "$s" | tr ',' ' ')"
		printf '\n%s sd:/wiistation/_abstate_%s.txt PadAutoAssign=1%s State=%s%s\n%s\n%s\n' "$vbl" "$run" "$pad" "$st" "$kv" "$folder" "$cue" >> "$cf"
	done
	rm -rf "$RUNS/$run"
	bash "$0" chain "$run" "$cf" --secs $(( ${#sets[@]} * (vbl / 30 + 90) )) ${rest[@]+"${rest[@]}"}
	rm -f "$ai"
	grep -a "^state:\|^statefp:" "$RUNS/$run/perf.log"
	;;
states)
	# The save-state library, scripts/states.txt: list it, make the missing states, or check
	# that each still loads the same way twice (states NAME... limits it to those).
	sub="${1:-list}"; shift || true
	case "$sub" in list|make|check) ;; *) echo "states [list|make|check] [NAME...] [--force] [--dol D]"; exit 2 ;; esac
	force=""; names=(); rest=()
	while [ $# -gt 0 ]; do
		case "$1" in
			--force) force=1; shift ;;
			--dol) rest+=(--dol "$2"); shift 2 ;;
			--*) echo "states: unknown option $1"; exit 2 ;;
			*) names+=("$1"); shift ;;
		esac
	done
	card="$LIB/states"   # promoted from each run's card when it ends (dolphin_run.sh)
	lib=$(tr -d '\r' < "$REPO/scripts/states.txt" | grep -v -E '^[[:space:]]*(#|$)')
	for n in "${names[@]:-}"; do
		[ -z "$n" ] || echo "$lib" | awk -v n="$n" '$1 == n { f = 1 } END { exit !f }' || { echo "no state $n in scripts/states.txt"; exit 2; }
	done
	src=0
	while read -r st rec at what; do
		if [ ${#names[@]} -gt 0 ] && ! printf '%s\n' "${names[@]}" | grep -qx -- "$st"; then continue; fi
		case "$sub" in
		list)
			if [ -f "$card/$st.st" ]; then
				printf '%-15s ok       vbl %-6s saved %s, build %s: %s\n' "$st" "$at" \
					"$(sed -n 's/^# saved: //p' "$card/$st.txt" | tr -d '\r')" "$(sed -n 's/^# build: //p' "$card/$st.txt" | tr -d '\r')" "$what"
			else
				printf '%-15s MISSING  vbl %-6s %s (states make %s)\n' "$st" "$at" "$what" "$st"
			fi ;;
		make)
			if [ -f "$card/$st.st" ] && [ -z "$force" ]; then echo "$st: on the card already (--force re-makes it)"; continue; fi
			echo "$st: playing $rec to vblank $at (--fast) ..."
			rm -f "$card/$st.st" "$card/$st.txt"
			bash "$0" state "$st" "$rec" --at "$at" --rec "$rec" --fast ${rest[@]+"${rest[@]}"} < /dev/null | grep -a "^state:" | tail -1
			if [ -f "$card/$st.st" ]; then echo "$st: made"; else echo "$st: NOT MADE (see $RUNS/state_$st)"; src=1; fi ;;
		check)
			[ -f "$card/$st.st" ] || { echo "$st: MISSING (states make $st)"; src=1; continue; }
			# two chain lines from the same state, 300 vblanks each: the fingerprints must match
			bash "$0" abstate "check_$st" "$st" 300 - - ${rest[@]+"${rest[@]}"} < /dev/null > "$RUNS/check_$st.out" 2>&1
			fp=$(grep -a '^statefp:' "$RUNS/check_$st/perf.log" 2>/dev/null)
			# a line can end a vblank before its statefp: then the "state: game=N ram= vram= pc= cycle="
			# line every chain line ends with is the fingerprint
			[ "$(printf '%s' "$fp" | grep -c .)" = 2 ] || fp=$(grep -a '^state: game=[0-9]* ram=' "$RUNS/check_$st/perf.log" 2>/dev/null | sed 's/game=[0-9]* //')
			if [ "$(printf '%s' "$fp" | grep -c .)" != 2 ]; then echo "$st: DOES NOT LOAD ($(printf '%s' "$fp" | grep -c .) of 2 fingerprints; $RUNS/check_$st.out)"; src=1
			elif [ "$(printf '%s\n' "$fp" | sort -u | wc -l)" != 1 ]; then echo "$st: LOADS DIFFERENTLY twice: $(printf '%s\n' "$fp" | sort -u | tr '\n' '|')"; src=1
			else echo "$st: same twice ($(printf '%s\n' "$fp" | head -1 | sed 's/^state[a-z]*: *//' | cut -c1-50))"; fi ;;
		esac
	done <<< "$lib"
	exit $src
	;;

table)
	n="$1"; shift; "$PYTHON" "$REPO/scripts/chain_table.py" "$RUNS/$n" "$@"
	;;
compare)
	explain=""; a=(); names=()
	for x in "$@"; do
		case "$x" in
			--explain) explain=1 ;;
			--*|gpu|tex|cpu|lc|pmc) a+=("$x") ;;
			*) a+=("$RUNS/$x"); names+=("$RUNS/$x") ;;
		esac
	done
	if [ -z "$explain" ]; then
		"$PYTHON" "$REPO/scripts/chain_compare.py" "${a[@]}"
	else
		# the table, then the reading under it (run_triage.py --explain: both tables and run.info)
		out=$("$PYTHON" "$REPO/scripts/chain_compare.py" "${a[@]}"); st=$?
		printf '%s\n' "$out"
		tf="$(mktemp)"; printf '%s\n' "$out" > "$tf"
		"$PYTHON" "$REPO/scripts/run_triage.py" --explain "$tf" "${names[@]}" || true
		rm -f "$tf"
		exit $st
	fi
	;;
triage)
	n="${1:-}"; shift || true
	[ -n "$n" ] || { echo "triage NAME [question]"; exit 2; }
	d="$RUNS/$n"; [ -d "$d" ] || d="$n"
	[ -d "$d" ] || { echo "no run $n"; exit 2; }
	"$PYTHON" "$REPO/scripts/run_triage.py" "$d" "$@"
	;;
frames)
	a="$1"; b="$2"; shift 2; "$PYTHON" "$REPO/scripts/frame_compare.py" "$RUNS/$a" "$RUNS/$b" "$@"
	;;
audio)
	wa=$(ls "$RUNS/$1"/*dspdump1.wav 2>/dev/null | head -1); wb=$(ls "$RUNS/$2"/*dspdump1.wav 2>/dev/null | head -1)
	[ -n "$wa" ] && [ -n "$wb" ] || { echo "no *dspdump1.wav in both runs (run them without --nodump)"; exit 2; }
	# --mono [--tol N]: B is A's chain with SoundOutput=1; B.L == B.R == (A.L + A.R) >> 1 at one delay (wav_compare.py)
	mode=(--exact); [ "${3:-}" = --mono ] && mode=("${@:3}")
	"$PYTHON" "$REPO/scripts/wav_compare.py" "$wa" "$wb" "${mode[@]}" | tail -4; exit "${PIPESTATUS[0]}"
	;;

menu)
	# A guarded menu comparison (scripts/menu_compare.py): one or two DOLs, each photographed
	# (--page N) or walked (--input FILE) with every frame kept. The emulated Wiimotes are off
	# (Source=0) for the whole comparison, because an aimed pointer is drawn and hovers a
	# button (a focus the keys did not put there), and their WiimoteNew.ini is put back byte for
	# byte however the script ends.
	name="${1:-}"; shift || true
	[ -n "$name" ] || { echo "menu NAME --dol A.dol [--dol2 B.dol] (--page N | --input FILE | --pointer STEPS) [--secs S] [--set K=V,...] [--settings FILE] [--pad] [--sd DIR]"; exit 2; }
	dolA=""; dolB=""; page=""; input=""; secs=20; msets=""; mpad=""; msd=""; mptr=""; msetfile=""
	while [ $# -gt 0 ]; do
		case "$1" in
			--set) msets="${msets:+$msets,}$2"; shift 2 ;;   # settings for the run
			--settings) msetfile="$2"; shift 2 ;;   # a whole settings.ini after the base and --set (e.g. one a run saved)
			--sd) msd="$2"; shift 2 ;;   # files for the card: DIR's contents go to sd:/wiistation/
			--pad) mpad=1; shift ;;   # a GameCube pad on port 1 (scripts/dsu_pad.py): pages that need a controller
			--pointer) mptr="$2"; shift 2 ;;   # Wii Remote pointer steps (scripts/dsu_pointer.py)
			--dol) dolA="$2"; shift 2 ;;
			--dol2) dolB="$2"; shift 2 ;;
			--page) page="$2"; shift 2 ;;
			--input) input="$2"; shift 2 ;;
			--secs) secs="$2"; shift 2 ;;
			*) echo "unknown option $1"; exit 2 ;;
		esac
	done
	[ -f "$dolA" ] || { echo "menu: --dol A.dol needed (an existing file)"; exit 2; }
	[ -z "$dolB" ] || [ -f "$dolB" ] || { echo "no such dol: $dolB"; exit 2; }
	if { [ -n "$page" ] && [ -n "$input" ]; } || [ -z "$page$input$mptr" ]; then
		echo "menu: give exactly one of --page N or --input FILE (--pointer STEPS may stand alone)"; exit 2
	fi
	if [ -n "$mptr" ]; then
		[ -f "$mptr" ] || { echo "no such pointer step file: $mptr"; exit 2; }
		mremotes=$("$PYTHON" "$REPO/scripts/dsu_pointer.py" remotes "$mptr") || exit 2
		mmode=$(printf '%s\n' "$msets" | tr ',' '\n' | sed -n 's/^ScreenMode=//p' | tail -1)
	fi
	if [ -n "$page" ]; then
		case "$page" in *[!0-9]*) echo "menu: --page needs a number"; exit 2 ;; esac
	fi
	[ -z "$input" ] || [ -f "$input" ] || { echo "no such walk file: $input"; exit 2; }
	# The menu gets its own profile, made from the template for this command only. Its
	# WiimoteNew.ini is the one changed; the child runs use it (WSX_PROFILE) and do not take
	# the lock, which this command holds (WSX_LOCK_HELD). Removed at the end (KEEP_PROFILE=1 keeps it).
	mname="menu_$name"
	if dolphin_running; then echo "a Dolphin is running on one of this repo's profiles: the menu run waits for none"; exit 2; fi
	bash "$REPO/scripts/profile.sh" rm "$mname" >/dev/null 2>&1   # an earlier menu run's leftovers
	prof=$(bash "$REPO/scripts/profile.sh" new "$mname") || exit 2
	bash "$REPO/scripts/profile.sh" lock "$mname" "menu:$name" $$ || exit 2
	export WSX_PROFILE="$mname" WSX_LOCK_HELD=1
	if [ -n "$msd" ]; then cp -r "$msd"/. "$prof/Load/WiiSDSync/wiistation/" || exit 2; fi
	MENU_INI="$prof/Config/WiimoteNew.ini"; MENU_BAK="$MENU_INI.menu-backup"
	[ -f "$MENU_INI" ] || { echo "no $MENU_INI in the template"; exit 2; }
	MENU_SHA=$(sha256sum "$MENU_INI" | cut -d' ' -f1)
	cp -f "$MENU_INI" "$MENU_BAK" || { echo "cannot write $MENU_BAK"; exit 2; }
	if [ -n "$mpad" ]; then
		# Wii64's way to give Dolphin a pad with no keyboard or focus: a DSU (cemuhook) server
		# feeding GC pad 1. Configure Buttons was only ever photographed with no controller,
		# so its labels were empty and the ANALOG combo's overflow went unseen (2026-10-22).
		"$PYTHON" "$REPO/scripts/dsu_pad.py" profile "$prof" >/dev/null || exit 2
		"$PYTHON" "$REPO/scripts/dsu_pad.py" serve >/dev/null 2>&1 &
		DSU_PID=$!
		msets="${msets:+$msets,}PadAutoAssign=1"
	fi
	menu_cleanup() {
		[ -n "${DSU_PID:-}" ] && kill "$DSU_PID" 2>/dev/null
		[ -n "${PTR_PID:-}" ] && kill "$PTR_PID" 2>/dev/null
		menu_restore_ini
		bash "$REPO/scripts/profile.sh" unlock "$mname" $$ >/dev/null 2>&1
		[ -n "${KEEP_PROFILE:-}" ] || rm -rf "$prof"
	}
	trap menu_cleanup EXIT
	trap 'exit 130' INT TERM
	"$PYTHON" "$REPO/scripts/menu_compare.py" ini-off "$MENU_INI" || exit 1
	out="$RUNS/menu_$name"; mkdir -p "$out"
	rm -f "$out/verdict.json" "$out/verdict.txt"; date +%s > "$out/running"
	if [ -n "$page" ]; then
		printf 'menupage %s\n' "$page" > "$out/input.txt"; flag=(--page)
	elif [ -n "$input" ]; then
		cp -f "$input" "$out/input.txt"; flag=(--input "$out/input.txt")
	else   # pointer steps alone: a walk with no keys
		printf '# pointer walk: %s\n' "$mptr" > "$out/input.txt"; flag=(--input "$out/input.txt")
	fi
	if [ -n "$mptr" ]; then
		# Only the remotes the steps use are on (Source=1), each on its own pad of one DSU server
		# on a free UDP port, so parallel runs never share one. The server starts per run (menu_run).
		cp -f "$mptr" "$out/pointer.txt"
		mport=$("$PYTHON" "$REPO/scripts/dsu_pointer.py" port) || exit 2
		"$PYTHON" "$REPO/scripts/dsu_pointer.py" profile "$prof" --port "$mport" --remotes "$mremotes" > /dev/null || exit 2
	fi
	inp="$out/input.txt"
	menu_env=KEEP=100000; [ -z "${MENU_NOFRAMES:-}" ] || menu_env=FRAMES_DUMP=False   # MENU_NOFRAMES=1: no frames, so tty.log flushes sooner (focus probes)
	menu_run() {   # menu_run RUN DOL: every frame kept (KEEP), no audio dump
		if [ -n "$mptr" ]; then   # a fresh step clock per run: it starts when this Dolphin connects
			"$PYTHON" "$REPO/scripts/dsu_pointer.py" serve --port "$mport" --steps "$out/pointer.txt" \
				--screenmode "${mmode:-0}" --log "$out/$1.pointer.log" &
			PTR_PID=$!
		fi
		bash "$0" run "$1" --realtime --dol "$2" --autoboot none --input "$inp" --secs "$secs" --nodump --env "$menu_env" ${msets:+--set "$msets"} ${msetfile:+--settings "$msetfile"} > "$out/$1.log" 2>&1
		echo "run $1: exit $? (log $out/$1.log)"
		if [ -n "${PTR_PID:-}" ]; then
			kill "$PTR_PID" 2>/dev/null; wait "$PTR_PID" 2>/dev/null; PTR_PID=""
			echo "pointer $1: log $out/$1.pointer.log"
		fi
	}
	menu_run "menu_${name}_a" "$dolA"
	cmp_args=("$RUNS/menu_${name}_a")
	if [ -n "$dolB" ]; then
		menu_run "menu_${name}_b" "$dolB"
		cmp_args+=("$RUNS/menu_${name}_b")
	fi
	# A 16:9 run (ScreenMode != 0) draws the menu squeezed: the logo masks must follow it.
	case ",$msets," in *,ScreenMode=[1-9]*) flag+=(--wide) ;; esac
	"$PYTHON" "$REPO/scripts/menu_compare.py" compare "${cmp_args[@]}" --out "$out" "${flag[@]}"
	rc=$?
	# Frames are ~1 GB a run: dropped after the compare (before_after images stay); KEEP_FRAMES=1 keeps them.
	[ -n "${KEEP_FRAMES:-}" ] || rm -rf "${cmp_args[@]/%//frames}"
	verdict "$out" "" --menu-rc "$rc"
	exit $?   # the verdict's code: a guest fault is CHECK although the pictures are the same (issue #54)
	;;

abckey)
	# abckey CHAIN: the chain key abcheck uses (chain file, input scripts, run drivers, runfiles, profile template); the store name is <rev12>_cw_<chain>_<key>
	cf="${1:-}"; [ -f "$cf" ] || cf="$REPO/scripts/chains/$cf"
	[ -f "$cf" ] || { echo "abckey CHAIN"; exit 2; }
	echo "$(basename "$cf" .txt)_$(chain_key "$cf")"
	;;

abcheck)
	# A/B gate (Docs/testing/TEST_METHOD.md): run CHAIN on BASE_DOL and on NEW_DOL, then abcmp.py, then cov_gate.py.
	# A run is reused only when it is COMPLETE (every chain game has an end state and a full vsig: abcmp.py
	# --complete); its pointer .runs/abcache/<dolsha>_<chain>_<key>.run names the run, and the key is the sha256
	# of the chain file and the input scripts it names (chain_key), so a changed chain never matches an older run.
	# An incomplete run is never cached and runs again next time.
	#   abcheck BASE_DOL NEW_DOL [CHAIN]     CHAIN default ref_gate2.txt (scripts/chains/)
	# env: ABC_SECS (wall limit per chain run, default 1500); ABC_BASE_REV and ABC_NEW_REV (git revisions the
	# coverage check diffs, e.g. the base commit and HEAD; WORKTREE = uncommitted edits; BOTH are required for the
	# coverage judgment, there is no default); ABC_RERUN_BASE=1 runs both DOLs again even when cached.
	# ABC_PARALLEL=0 runs BASE and NEW one after the other; the default (1) runs the two at once (two Dolphins, 17% to 44% faster, Docs/testing/TEST_METHOD_DESIGN.md).
	# Coverage references (exact binding, Docs/testing/TEST_METHOD_DESIGN.md): the store $COV_LIB/<rev12>_cw_<chain>_<key>/ (cov.json + bins/) whose cov.json
	# revision is EXACTLY the revision it stands for (ABC_BASE_REV for the base side, ABC_NEW_REV for the new side): no nearby
	# revision, no ranking. A reference is also accepted only when `abcmp.py --refcheck` shows it ran the same guest path as the
	# gate run it stands for (same run settings byte for byte, equal per-vblank record), else NOT PROVEN with the reason.
	# BASE reference missing: "COVERAGE: not judged: no reference for BASE <rev12>"; ABC_BASE_COV=1 makes it (like ABC_NEW_COV=1,
	# below, with the same maker). ABC_NEW_COV=1 measures the NEW side too: every code line a change adds or rewrites is judged
	# against the coverage of a cov build of exactly ABC_NEW_REV. Both need a commit (WORKTREE is refused, exit 2). A reference is
	# made (cov build 3-6 min + the chain run ~12-25 min) in $REPO when that revision is its clean HEAD, else in the worktree
	# ${COV_WT:-<repo>-covnew} (created once, `git worktree add --detach`, then checked out there), and only after a SAME verdict.
	# Without ABC_NEW_COV a change that adds or rewrites code is never PROVEN (new side not measured).
	# Caches: .runs/abcache (runs, pointers, details, .cov.txt).
	# The LAST LINE is the one answer and the exit code follows it: RESULT: PROVEN exit 0 (SAME on every chain game, the gate
	# preset VSG5 (presented frames and driver output included, overlay off) in both runs, every changed line with code ran in the reference, no changed file outside the method, and each DOL stamped
	# with the source tree of its own ABC_*_REV, scripts/srctree.py); RESULT: SAME, NOT PROVEN (reason) exit 5; DIFFER 1; INCOMPLETE 3;
	# NO COMPARISON 2 (usage, or an abcmp tool error). Nothing but PROVEN exits 0.
	#   abcheck --quick BASE_DOL NEW_DOL [CHAIN]   the routine check: CHAIN default quick_gate.txt (about 10 games, a
	# third of the full chain's gate time). A chain file with a `#quick` line is ALWAYS quick, whatever its name or the flag. Quick
	# never prints a bare PROVEN and never exits 0 (Docs/testing/TEST_METHOD.md):
	#   RESULT: SAME (quick, N games) - not a proof                                   exit 6  (same records; coverage is never judged in
	#                                                                                          quick mode, ABC_BASE_COV / ABC_NEW_COV are ignored)
	#   RESULT: SAME, NOT PROVEN (quick, N games; reason)   exit 5 (light/gate mix, no picture in the record, inputs differ, same DOL)
	#   RESULT: DIFFER (quick, N games; a real difference) exit 1;  RESULT: INCOMPLETE (quick, N games) exit 3
	# Quick runs are cached and stored apart from the full chain's (the chain name and the hash of the chain file are in every key).
	quick=""
	if [ "${1:-}" = "--quick" ]; then quick=1; shift; fi
	bdol="${1:-}"; ndol="${2:-}"; chain="${3:-}"
	if [ -z "$chain" ]; then if [ -n "$quick" ]; then chain=quick_gate.txt; else chain=ref_gate2.txt; fi; fi
	[ -f "$bdol" ] && [ -f "$ndol" ] || { echo "abcheck [--quick] BASE_DOL NEW_DOL [CHAIN]"; exit 2; }
	cf="$chain"; [ -f "$cf" ] || cf="$REPO/scripts/chains/$chain"
	[ -f "$cf" ] || { echo "no such chain file: $chain"; exit 2; }
	if tr -d '\r' < "$cf" | grep -q -x '#quick[[:space:]]*'; then quick=1; fi   # the chain says it is quick: it can never be a proof
	cb=$(basename "$cf" .txt); ac="$RUNS/abcache"; mkdir -p "$ac"
	ck=$(chain_key "$cf"); cbk="${cb}_${ck}"
	bsha=$(sha256sum "$bdol" | cut -c1-16); nsha=$(sha256sum "$ndol" | cut -c1-16)
	[ "$bsha" != "$nsha" ] || echo "note: both DOLs are byte-identical (sha $bsha)" >&2
	# Resolve both revisions to full commit shas ONCE, here (audit 6): a name like HEAD or a branch can move during a 30-minute run, and
	# cov_gate, --find and the cov makers must all see the same commit. From here ABC_BASE_REV / ABC_NEW_REV hold the shas (WORKTREE
	# stays as it is: it is the uncommitted tree, never a reference). A revision that is no commit ends the run before any DOL runs.
	nfull=""; bfull=""
	for side in NEW BASE; do
		if [ "$side" = NEW ]; then flag="${ABC_NEW_COV:-}"; srev="${ABC_NEW_REV:-}"; else flag="${ABC_BASE_COV:-}"; srev="${ABC_BASE_REV:-}"; fi
		if [ -n "$flag" ] && { [ -z "$srev" ] || [ "$srev" = WORKTREE ]; }; then   # ABC_*_COV: the side must be a commit (not WORKTREE, not unset)
			echo "abcheck: ABC_${side}_COV=1 needs ABC_${side}_REV to be a commit (got '$srev'): the cov build must be of exactly the $side revision, so uncommitted edits (WORKTREE) cannot be measured; commit the change first"; exit 2
		fi
		if [ -n "$srev" ] && [ "$srev" != WORKTREE ]; then
			full=$(git -C "$REPO" rev-parse --verify --quiet "${srev}^{commit}") || { echo "abcheck: ABC_${side}_REV '$srev' is not a commit of $REPO"; exit 2; }
			if [ "$side" = NEW ]; then ABC_NEW_REV="$full"; else ABC_BASE_REV="$full"; fi
			if [ -n "$flag" ]; then if [ "$side" = NEW ]; then nfull="$full"; else bfull="$full"; fi; fi
		fi
	done
	bfull=""; case "${ABC_BASE_REV:-}" in ""|WORKTREE) ;; *) bfull="$ABC_BASE_REV" ;; esac   # the base revision, resolved, for the messages and the exact lookup
	# What each DOL was built from (the stamp `wsx.sh build debug gate|cov` writes) against the tree of the revision it stands for. Read now,
	# before the runs: the checkout can change in 30 minutes. A side that does not match, or a DOL with no stamp, can not be PROVEN.
	stampwhy=""
	if [ -n "${ABC_BASE_REV:-}" ] && [ -n "${ABC_NEW_REV:-}" ]; then
		for side in BASE NEW; do
			if [ "$side" = NEW ]; then sdol="$ndol"; srev="$ABC_NEW_REV"; else sdol="$bdol"; srev="$ABC_BASE_REV"; fi
			sst=$("$PYTHON" "$REPO/scripts/srctree.py" read "$sdol" 2>/dev/null)
			stree=$("$PYTHON" "$REPO/scripts/srctree.py" tree "$srev" --repo "$REPO" 2>/dev/null)
			sr12="${srev:0:12}"
			if [ -z "$stree" ]; then w="the source tree of $side revision $sr12 could not be read"
			elif [ -z "$sst" ]; then w="$side DOL has no source stamp (rebuild it with wsx.sh build debug gate or cov)"
			elif [ "$sst" != "$stree" ]; then w="$side DOL was built from source tree ${sst:0:12}, not from $sr12 (tree ${stree:0:12}): a stale DOL, rebuild it"
			else w=""; fi
			[ -z "$w" ] || stampwhy="${stampwhy:+$stampwhy; }$w"
		done
	fi
	# The HTTPS stack (build_ogc3/deps/ra_https) is ignored by git, so the stamps cannot see it: two DOLs with equal stamps can still be
	# two configurations (GitHub issue #3). Said now; the result line below refuses PROVEN for it (with the cov references too).
	if hw=$("$PYTHON" "$REPO/scripts/srctree.py" https "$bdol" "$ndol"); then :; else
		[ -z "$hw" ] || echo "abcheck: note: $hw" >&2
	fi
	# abc_cov_make REVFULL SIDE: print the cov.json of the reference for REVFULL in $COV_LIB, making it when it is not there (the same
	# maker for BASE and NEW: cov_ref_make); progress on stderr, 1 on failure
	# The lock ($COV_LIB/.making) is taken BEFORE the worktree is created or checked out (audit 6: a refused second abcheck used to
	# switch the covnew tree under a running build); reusing an existing store takes no lock.
	abc_cov_make() {
		local rfull="$1" side="$2" r12 store rc
		r12="${rfull:0:12}"; store="$COV_LIB/${r12}_cw_${cbk}"
		if [ -f "$store/cov.json" ] && [ -z "${COVBASE_REDO:-}" ]; then echo "$store/cov.json"; return 0; fi
		cov_lock_take >&2 || return 1
		if [ -f "$store/cov.json" ] && [ -z "${COVBASE_REDO:-}" ]; then cov_lock_release; echo "$store/cov.json"; return 0; fi   # made while we waited
		COV_LOCK_HELD=1 abc_cov_make_locked "$@"; rc=$?
		cov_lock_release
		return $rc
	}
	abc_cov_make_locked() {
		local rfull="$1" side="$2" r12 store w head wts
		r12="${rfull:0:12}"; store="$COV_LIB/${r12}_cw_${cbk}"
		head=$(git -C "$REPO" rev-parse HEAD)
		if [ "$head" = "$rfull" ] && cov_tree_clean "$REPO" > /dev/null 2>&1; then
			w="$REPO"
		else
			w="${COV_WT:-$(dirname "$REPO")/$(basename "$REPO")-covnew}"
			if [ ! -e "$w/.git" ]; then
				git -C "$REPO" worktree add --detach "$w" "$rfull" >&2 || return 1
				wts="$HOME/.claude/hooks/worktree_scope.py"   # a new worktree needs its own MCP scoping (the user's rule)
				if [ -z "${WSX_NO_WT_SCOPE:-}" ] && [ -f "$wts" ]; then "$PYTHON" -I "$wts" "$w" >&2 || true; fi
			fi
			git -C "$w" checkout -q --detach "$rfull" >&2 || return 1
			# the HTTPS stack is ignored by git: without this copy the reference is built without it while the gate DOLs (built in
			# $REPO) have it (issue #3); the same copy build.sh makes into its mirror
			if [ -d "$REPO/build_ogc3/deps/ra_https" ]; then
				mkdir -p "$w/build_ogc3/deps" && cp -rpu "$REPO/build_ogc3/deps/ra_https" "$w/build_ogc3/deps/" >&2 || return 1
			fi
		fi
		echo "abcheck: making the $side coverage reference of ${r12} in $w (about 20-25 min; reused next time)" >&2
		cov_ref_make "$rfull" "$w" "$cf" "$cb" "$cbk" >&2 || return 1
		[ -f "$store/cov.json" ] || return 1
		echo "$store/cov.json"
	}
	# abc_refcheck COVJSON RUN: 0 when the reference (its bins/) stands for the gate run RUN (abcmp.py --refcheck); else 1 and refwhy says why
	abc_refcheck() {
		refwhy=$("$PYTHON" "$REPO/scripts/abcmp.py" --refcheck "$(dirname "$1")/bins" "$RUNS/$2" 2>&1) && [ "$refwhy" = ok ] && return 0
		return 1
	}
	secs="${ABC_SECS:-1500}"
	abrun() {  # DOL SHA -> prints the run name; runs it unless a COMPLETE one is cached
		local n="abc_${2}_${cbk}"
		if [ -f "$ac/${2}_${cbk}.run" ] && [ -z "${ABC_RERUN_BASE:-}" ] && [ -d "$RUNS/$n" ] && [ ! -e "$RUNS/$n/running" ] \
			&& "$PYTHON" "$REPO/scripts/abcmp.py" --complete "$RUNS/$n" >/dev/null 2>&1; then
			echo "$n"; return 0
		fi
		rm -f "$ac/${2}_${cbk}.run"
		bash "$0" chain "$n" "$cf" --dol "$1" --fast --secs "$secs" --env XFB_RAM=1 --set FPS=0 > "$ac/$n.log" 2>&1
		if "$PYTHON" "$REPO/scripts/abcmp.py" --complete "$RUNS/$n" > "$ac/$n.complete" 2>&1; then
			echo "$n" > "$ac/${2}_${cbk}.run"
		else
			echo "note: run $n is incomplete ($(cat "$ac/$n.complete")); not cached" >&2
		fi
		echo "$n"
	}
	# BASE and NEW run at the same time unless ABC_PARALLEL=0 (two Dolphins, each on its own profile and run folder; a cached BASE just returns).
	# Each abrun prints its run name into a file of its own; the records are the same bytes as a serial run's (see Docs/testing/TEST_METHOD_DESIGN.md).
	if [ "${ABC_PARALLEL:-1}" != 0 ] && [ "$nsha" != "$bsha" ]; then
		pf="$ac/.par.$$"
		abrun "$bdol" "$bsha" > "$pf.b" & pb=$!
		abrun "$ndol" "$nsha" > "$pf.n" & pn=$!
		wait "$pb"; wait "$pn"
		brun=$(tail -n 1 "$pf.b"); nrun=$(tail -n 1 "$pf.n"); rm -f "$pf.b" "$pf.n"
		echo "base run $brun ($(basename "$bdol"), sha $bsha)" >&2
	else
		brun=$(abrun "$bdol" "$bsha"); echo "base run $brun ($(basename "$bdol"), sha $bsha)" >&2
		if [ "$nsha" = "$bsha" ]; then nrun="$brun"; else nrun=$(abrun "$ndol" "$nsha"); fi
	fi
	echo "new run  $nrun ($(basename "$ndol"), sha $nsha)" >&2
	# The run inputs of the two gate runs must be the same bytes (audit 6): each run is compared with its own cov reference, never with
	# the other, and a cached BASE run can come from an older wsx.sh or other settings. A difference is NOT PROVEN, not a rerun of BASE
	# (a rerun is 25 minutes and hides that the cache was stale); ABC_RERUN_BASE=1 reruns both DOLs when that is what you want.
	inpfail=""
	if [ "$nrun" != "$brun" ]; then
		for f in settings.cfg dolphin-options.txt autoinput.txt; do
			if [ ! -f "$RUNS/$brun/$f" ] || [ ! -f "$RUNS/$nrun/$f" ]; then inpfail="BASE and NEW gate runs: $f is missing in one of them, the run inputs cannot be compared; ABC_RERUN_BASE=1 runs both again"; break; fi
			if ! cmp -s "$RUNS/$brun/$f" "$RUNS/$nrun/$f"; then inpfail="BASE and NEW gate runs took different run inputs ($f differs); ABC_RERUN_BASE=1 runs both again"; break; fi
		done
		[ -z "$inpfail" ] || echo "COVERAGE: not judged: $inpfail"
	fi
	det="$ac/${bsha}_${nsha}_${cbk}"
	"$PYTHON" "$REPO/scripts/abcmp.py" "$RUNS/$brun" "$RUNS/$nrun" --quiet > "$det.txt" 2>&1
	vline=$("$PYTHON" "$REPO/scripts/abcmp.py" "$RUNS/$brun" "$RUNS/$nrun" --verdict)
	rc=$?
	echo "$vline"
	echo "(details: $det.txt)" >&2
	# the coverage judgment: covrc 0 = every changed line ran in the reference (the only value that can prove), anything else
	# is "not proven" and covwhy says why. Each side's reference is the store measured on EXACTLY that side's revision (cov_gate.py
	# --find; ABC_BASE_COV=1 / ABC_NEW_COV=1 make a missing one, after a SAME verdict), and it must pass `abcmp.py --refcheck` against
	# the gate run it stands for (BASE ref vs the BASE run, NEW ref vs the NEW run): same run settings, equal per-vblank guest record.
	covrc=6; covwhy=""; ncfail=""; ncargs=(); covf=""; same=""
	[ "$rc" -eq 0 ] && [[ "$vline" == SAME* ]] && [ -z "$inpfail" ] && same=1   # no cov reference is made for a pair that cannot be PROVEN anyway
	if [ -n "$quick" ]; then   # quick: the gate runs only, no coverage lookup and no reference made (ABC_BASE_COV / ABC_NEW_COV are ignored)
		echo "COVERAGE: not judged (quick mode: gate runs only; the full check judges coverage)"; covwhy="coverage not judged (quick mode)"
	elif [ -z "${ABC_BASE_REV:-}" ] || [ -z "${ABC_NEW_REV:-}" ]; then
		echo "COVERAGE: not judged (set ABC_BASE_REV and ABC_NEW_REV)"; covwhy="coverage not judged: ABC_BASE_REV and ABC_NEW_REV are not set"
	else
		covf=$("$PYTHON" "$REPO/scripts/cov_gate.py" --find "$cbk" "$ABC_BASE_REV" --repo "$REPO" "$COV_LIB" 2> "$det.find.txt")
		cat "$det.find.txt" >&2
		# the base reference on demand, only after a SAME verdict (a DIFFER or INCOMPLETE run does not need the long measurement)
		if [ -z "$covf" ] && [ -n "${ABC_BASE_COV:-}" ] && [ -n "$same" ]; then
			if covf=$(abc_cov_make "$bfull" BASE) && [ -n "$covf" ]; then
				echo "(base-side coverage reference: $covf)" >&2
			else
				covf=""; ncfail="base-side coverage could not be made for ${bfull:0:12} (ABC_BASE_COV=1; see the messages above)"
			fi
		fi
		if [ -z "$covf" ]; then
			b12="${bfull:0:12}"; [ -n "$b12" ] || b12="$ABC_BASE_REV"
			echo "COVERAGE: not judged: no reference for BASE $b12; run \`wsx.sh covbase\` at BASE (or ABC_BASE_COV=1)"
			covwhy="coverage not judged: no reference for BASE $b12; run wsx.sh covbase at BASE (or ABC_BASE_COV=1)"
		elif ! abc_refcheck "$covf" "$brun"; then
			echo "COVERAGE: not judged: the BASE coverage reference does not stand for the BASE gate run ($covf): $refwhy"
			covwhy="the BASE coverage reference does not stand for the BASE gate run: $refwhy"; covrc=7
		else
			# the new side: only after a SAME verdict
			if [ -n "$nfull" ] && [ -n "$same" ]; then
				if ncov=$(abc_cov_make "$nfull" NEW) && [ -n "$ncov" ]; then
					if abc_refcheck "$ncov" "$nrun"; then
						ncargs=(--new-cov "$ncov"); echo "(new-side coverage reference: $ncov)" >&2
					else
						ncfail="the NEW coverage reference does not stand for the NEW gate run: $refwhy"
					fi
				else
					ncfail="new-side coverage could not be made for ${nfull:0:12} (ABC_NEW_COV=1; see the messages above)"
				fi
			fi
			"$PYTHON" "$REPO/scripts/cov_gate.py" "$ABC_BASE_REV" "$ABC_NEW_REV" --base-cov "$covf" ${ncargs[@]+"${ncargs[@]}"} --repo "$REPO" > "$det.cov.txt" 2>&1
			covrc=$?
			# the COVERAGE line and every note, NOT PROVEN / NOT EXERCISED / PARTLY and OUTSIDE line: none is lost
			grep -E '^COVERAGE|^OUTSIDE|^ignored|^host-side|^  note:|^  source binding|^  (base|new-side) reference used|NOT |PARTLY' "$det.cov.txt" || tail -n 3 "$det.cov.txt"
			echo "(coverage reference: $covf; details: $det.cov.txt)" >&2
			case $covrc in
				0) ;;
				3) covwhy="changed code the reference did not fully run, or changed files outside the method (see COVERAGE lines)"
				   if grep -q 'host-side code: the record' "$det.cov.txt"; then covwhy="host-side code: the record cannot see its effect; $covwhy"; fi ;;
				4) covwhy="$(grep -m1 '^COVERAGE' "$det.cov.txt" | sed 's/^COVERAGE: //' | cut -c1-160)" ;;
				5) covwhy="$(grep -m1 '^COVERAGE' "$det.cov.txt" | sed -e 's/^COVERAGE: not judged (\(.*\))$/coverage not judged: \1/' | cut -c1-260)" ;;
				*) covwhy="the coverage gate failed (exit $covrc), see $det.cov.txt" ;;
			esac
		fi
	fi
	# one overall verdict, last line. Exit 0 only for PROVEN: 0 PROVEN, 1 DIFFER, 3 INCOMPLETE, 5 SAME but NOT PROVEN, 2 no comparison.
	# quick mode: qn = the games of the chain; gw = the reasons from the gate part (everything but the coverage judgment). A quick SAME
	# with a gate reason is `SAME, NOT PROVEN` (5); a quick SAME with a coverage reason only is `SAME (quick) - not a proof` (6).
	qn=""; gw=""
	[ -z "$quick" ] || qn=$("$PYTHON" "$REPO/scripts/abcmp.py" --ngames "$RUNS/$brun")
	case "$rc" in
		0)
			case "$vline" in
				SAME*) ;;
				*) covrc=9; covwhy="abcmp exited 0 without a SAME verdict ($vline)"; gw="$covwhy" ;;
			esac
			# PROVEN needs the per-vblank VRAM/SPU/output hashes (VSG5 incl. the presented frames and the driver output, preset gate) in BOTH runs: without them a change that only
			# alters VRAM, SPU or the audio output can pass as SAME
			pres=$("$PYTHON" "$REPO/scripts/abcmp.py" "$RUNS/$brun" "$RUNS/$nrun" --preset 2>&1)
			if [ "$pres" != ok ]; then covrc=7; covwhy="$pres${covwhy:+; $covwhy}"; gw="$pres${gw:+; $gw}"; fi
			if [ -n "$ncfail" ]; then covrc=7; covwhy="$ncfail${covwhy:+; $covwhy}"; fi
			if [ -n "$inpfail" ]; then covrc=7; covwhy="$inpfail${covwhy:+; $covwhy}"; gw="$inpfail${gw:+; $gw}"; fi
			# a DOL not built from the source of its revision says nothing about that revision (a stale NEW DOL passes every run check)
			if [ -n "$stampwhy" ]; then covrc=7; covwhy="$stampwhy${covwhy:+; $covwhy}"; gw="$stampwhy"; fi
			# both DOLs (and the cov references that judged them) must have the same HTTPS configuration (issue #3; srctree.py https)
			httpswhy=$("$PYTHON" "$REPO/scripts/srctree.py" https "$bdol" "$ndol" "${covf:--}" "${ncargs[1]:--}")
			if [ -n "$httpswhy" ]; then covrc=7; covwhy="$httpswhy${covwhy:+; $covwhy}"; gw="$httpswhy${gw:+; $gw}"; fi
			if [ -n "$quick" ]; then   # never PROVEN, never exit 0
				if [ -n "$gw" ]; then echo "RESULT: SAME, NOT PROVEN (quick, $qn games; $gw)"; exit 5; fi
				echo "(a quick check only: the full proof is \`wsx.sh abcheck BASE_DOL NEW_DOL\` on ref_gate2.txt)"
				echo "RESULT: SAME (quick, $qn games) - not a proof"; exit 6
			fi
			if [ "$covrc" -eq 0 ]; then echo "RESULT: PROVEN"; exit 0; fi
			echo "RESULT: SAME, NOT PROVEN ($covwhy)"; exit 5 ;;
		1)
			case "$vline" in
				DIFFER*) if [ -n "$quick" ]; then echo "RESULT: DIFFER (quick, $qn games; a real difference)"; else echo "RESULT: DIFFER"; fi; exit 1 ;;
				*) echo "RESULT: NO COMPARISON (abcmp exited 1 without a DIFFER verdict: ${vline:-no output})"; exit 2 ;;
			esac ;;
		3) if [ -n "$quick" ]; then echo "RESULT: INCOMPLETE (quick, $qn games)"; else echo "RESULT: INCOMPLETE"; fi; exit 3 ;;
		*)
			case "$vline" in
				"NO COMPARISON"*) echo "RESULT: $vline" ;;
				*) echo "RESULT: NO COMPARISON (abcmp exit $rc${vline:+: $vline})" ;;
			esac
			exit 2 ;;
	esac
	;;

covbase)
	# covbase [CHAIN]: make the coverage reference of CHAIN (default ref_gate2.txt) at the current HEAD, and keep it in
	# $COV_LIB/<rev12>_cw_<chain>_<key>/ (outside the worktree): build the cov DOL, run the chain on it alone,
	# check every game finished (abcmp.py --complete --cov), index the ELF, write cov.json + idx.json. Run it once when
	# BASE has moved on (abcheck uses only a reference measured on exactly BASE, or builds it with ABC_BASE_COV=1). About 6 min build + the chain
	# (about 20 min on a cov build): run_in_background. env: COV_SECS (wall limit, default 3000), COVBASE_REDO=1 (remake an
	# existing one). Needs a clean tree (tracked files other than .md, and no untracked non-ignored file that can change the DOL): the DOL must be HEAD's source.
	chain="${1:-ref_gate2.txt}"
	cf="$chain"; [ -f "$cf" ] || cf="$REPO/scripts/chains/$chain"
	[ -f "$cf" ] || { echo "covbase [CHAIN]   (no such chain file: $chain)"; exit 2; }
	cb=$(basename "$cf" .txt); cbk="${cb}_$(chain_key "$cf")"
	rev=$(git -C "$REPO" rev-parse HEAD) || exit 2
	# the one shared maker (cov_ref_make, above): clean-tree and untracked checks, build, chain run, completeness check, index, store
	cov_ref_make "$rev" "$REPO" "$cf" "$cb" "$cbk"
	exit $?
	;;

wait)
	# Block until run NAME (a run, a chain, or menu NAME) has its verdict, then print it. For a
	# run started in the background: no `sleep N; tail` loops. Exit 0 OK/RAN, 1 CHECK/DIFFERS,
	# 2 NO-RESULTS or no such run, 3 ended without a verdict or WII-LOST (wii_run.py), 4 still running at --timeout.
	name="${1:-}"; shift || true
	[ -n "$name" ] || { echo "wait NAME [--timeout SECONDS]   (default 540: under a 10-minute tool limit)"; exit 2; }
	to=540; [ "${1:-}" = --timeout ] && to="${2:-540}"
	d="$RUNS/$name"
	[ -d "$d" ] || [ ! -d "$RUNS/menu_$name" ] || d="$RUNS/menu_$name"
	t0=$(date +%s); settled=""
	while :; do
		now=$(date +%s)
		if [ -f "$d/verdict.json" ] && [ ! -e "$d/running" ]; then
			# a verdict from before this wait may be an earlier run of the same name whose
			# successor has not written its "running" mark yet: look once more, 3 s later
			if [ -n "$settled" ] || [ $(( now - $(stat -c %Y "$d/verdict.json") )) -lt $(( now - t0 + 2 )) ]; then
				cat "$d/verdict.txt"
				case "$(sed -n 's/.*"status": "\([A-Z-]*\)".*/\1/p' "$d/verdict.json")" in
					OK|RAN) exit 0 ;; CHECK|DIFFERS) exit 1 ;; WII-LOST) exit 3 ;; *) exit 2 ;;
				esac
			fi
			settled=1; sleep 3; continue
		fi
		if [ -f "$d/dolphin.rc" ] && [ ! -f "$d/verdict.json" ] && [ $(( now - $(stat -c %Y "$d/dolphin.rc") )) -gt 180 ]; then
			echo "VERDICT $name: ENDED WITHOUT A VERDICT (Dolphin exit $(cat "$d/dolphin.rc"); the wsx.sh that ran it stopped early)"
			tail -5 "$d/run.log" 2>/dev/null
			exit 3
		fi
		if [ ! -d "$d" ] && [ $(( now - t0 )) -ge 60 ]; then echo "wait: no run $name in $RUNS"; exit 2; fi
		if [ $(( now - t0 )) -ge "$to" ]; then
			echo "wait: $name still running after ${to} s (call wait again; it picks up where the run is)"
			grep -a "^=== chain" "$d/perf.log" 2>/dev/null | tail -1
			exit 4
		fi
		sleep 5
	done
	;;

test)
	"$PYTHON" "$REPO/scripts/test_tier.py" "$@"
	exit $?
	;;

summary)
	dirs=(); for n in "$@"; do [ -d "$n" ] && dirs+=("$n") || dirs+=("$RUNS/$n"); done
	"$PYTHON" "$REPO/scripts/run_summary.py" "${dirs[@]}"
	;;

last)
	d=$(ls -td "$RUNS"/*/ 2>/dev/null | head -1)
	[ -n "$d" ] && "$PYTHON" "$REPO/scripts/run_summary.py" "$d" || echo "no runs in $RUNS"
	;;

runs)
	ls -t "$RUNS" 2>/dev/null | grep -v '\.log$' | while read -r n; do
		printf '%-28s %s\n' "$n" "$(head -1 "$RUNS/$n/run.info" 2>/dev/null)"
	done
	;;

*)
	sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//'
	;;
esac

# Housekeeping after a run or a chain (user, 2026-10-19: .runs reached 58 GB): past
# WSX_RUNS_MAX_GB (default 15) thin old runs with runs_prune.py (every run keeps its text;
# landmarks in .runs/LANDMARKS.txt and the last 2 days stay whole) and remove orphaned Dolphin
# profiles. Not inside a chain's own runs; WSX_RUNS_MAX_GB=0 turns it off.
case "$cmd" in
run|chain)
	if [ -z "${WSX_TRIAGE_DEFER:-}" ] && [ "${WSX_RUNS_MAX_GB:-15}" != 0 ] && [ -d "$REPO/.runs" ]; then
		mb=$(du -sm "$REPO/.runs" 2>/dev/null | cut -f1)
		if [ "${mb:-0}" -gt $(( ${WSX_RUNS_MAX_GB:-15} * 1024 )) ]; then
			echo "housekeeping: .runs is ${mb} MB (over ${WSX_RUNS_MAX_GB:-15} GB): thinning old runs"
			"$PYTHON" "$REPO/scripts/runs_prune.py" --apply | tail -1
			bash "$REPO/scripts/profile.sh" gc >/dev/null 2>&1
		fi
	fi
	;;
esac
