#!/usr/bin/env bash
# padtest_dx.sh [--settings | --remotes] [--cells a,b,..] [--frames] [--rom DIR] [-v] [wsx.sh run options]
#
# The controller matrix: PadTest DX (github.com/Monsterray/padtest, built in
# the PADTEST checkout) once per controller setup -- ports None / GameCube pad / Multitap,
# multitap slots filled or empty, ControllerType 0/1/2, and a multitap -> pad -> multitap
# switch while the ROM runs -- all in ONE Dolphin boot (a CHAIN autoboot), then one PASS/FAIL
# line per cell from what the ROM received (scripts/padtest_dx.py; `padtest_dx.py cells`
# lists them). About two minutes.
#   --settings the controller settings instead (scripts/padtest_settings.py: PadAssign, Auto, AnalogAuto,
#              PadMirror, Co-Op, rumble, light guns, button slots, a pad unplugged in the game), 59 cells, about eight minutes; debug build
#   --remotes  Wii Remotes, Nunchuk and Classic Controller through libogc's WPAD (the wm_ cells of padtest_settings.py),
#              played by fake remotes ($FAKE_WIIMOTE, wii-bench's fake_wiimote.py); 18 cells, three minutes; debug build
#   --cells    only these cells (comma list of names)
#   --frames   also dump Dolphin frames, to .runs/padtest_dx/frames
#   --rom DIR  folder with padtest.bin + padtest.cue. Default $PADTEST/build (~/wii-tools.env).
#   -v         print what each cell's ROM received, not just the verdict
# Other options go to wsx.sh run (e.g. --dol release). The ROM goes on this run's card only
# (a copy in .runs/padtest_dx.rom), never the library or the shared SD folder.
set -e
REPO="$(cd "$(dirname "$0")/.." && pwd)"
RUNS="${WSX_RUNS:-$REPO/.runs}"
cells=""; rom=""; extra=(); verbose=""; name=padtest_dx; judge=padtest_dx.py
while [ $# -gt 0 ]; do
	case "$1" in
		--settings) name=padtest_settings; judge=padtest_settings.py ;;
		--remotes) name=padtest_remotes; judge=padtest_settings.py ;;
		--cells) cells="$2"; shift ;;
		--frames) extra+=(--env FRAMES_DUMP=True --env KEEP=100000) ;;
		--rom) rom="$2"; shift ;;
		-v) verbose=-v ;;
		*) extra+=("$1") ;;
	esac
	shift
done
. "$(dirname "${BASH_SOURCE[0]}")/tools_env.sh"; need PYTHON "level 2"   # ~/wii-tools.env
[ -n "$rom" ] || { need PADTEST "extras"; rom="$PADTEST/build"; }
[ -f "$rom/padtest.bin" ] || { echo "padtest_dx.sh: no such ROM $rom/padtest.bin (--rom DIR)" >&2; exit 2; }
[ -f "$rom/padtest.cue" ] || { echo "padtest_dx.sh: no such ROM $rom/padtest.cue (--rom DIR)" >&2; exit 2; }
# This build of the ROM is the PadTestDX game for the run: WSX_EXTRA_ISOS wins over the library's copy.
mkdir -p "$RUNS" "$RUNS/$name.rom/Tests/PadTestDX"
cp "$rom/padtest.bin" "$rom/padtest.cue" "$RUNS/$name.rom/Tests/PadTestDX/"
export WSX_EXTRA_ISOS="$RUNS/$name.rom"
chain="$RUNS/$name.chain.txt"
if [ $judge = padtest_settings.py ]; then
	mkdir -p "$RUNS/$name.card/buttons"
	"$PYTHON" "$REPO/scripts/$judge" buttons "$RUNS/$name.card/buttons/gamecube.cfg"
	extra+=(--set PadAutoAssign=0 --card "$RUNS/$name.card/buttons" --set 'Coop1Buttons1="L1 Cross Up LStick"' --set 'Coop2Buttons1="R2 Square Start RStick"')
	[ $name != padtest_remotes ] || cells="${cells:-remotes}"
	remotes="$RUNS/$name.remotes.txt"
	"$PYTHON" "$REPO/scripts/$judge" remotes "$remotes" "$cells"
	if [ -s "$remotes" ] && [ ! -f "${FAKE_WIIMOTE:-}" ]; then
		echo "NO-RESULTS: FAKE_WIIMOTE (${FAKE_WIIMOTE:-not set}) names no fake_wiimote.py, so nothing ran (SETUP.md)"
		exit 2
	fi
	# Four emulated Wii Remotes with no host device: they answer, and nobody touches them
	[ -s "$remotes" ] || for i in 1 2 3 4; do DOLPHIN_ARGS="${DOLPHIN_ARGS:-} -C Wiimote.Wiimote$i.Source=1"; done
	export DOLPHIN_ARGS
fi
"$PYTHON" "$REPO/scripts/$judge" chain "$chain" "$cells"
# Wall time: Dolphin runs the ROM at about full speed; the chain's own loads add ~3 s a cell
vbl=$(awk '/^[0-9]+ sd:/ {s += $1; n++} END {print s, n}' "$chain")
secs=$(( ${vbl% *} / 50 + ${vbl#* } * 5 + 60 ))
rm -rf "$RUNS/$name"
if [ -s "${remotes:-}" ]; then
	# Four emulated remotes played by fake_wiimote.py: it needs the profile before Dolphin starts, so this run
	# makes its own. It writes the profile's input files, prints Dolphin's settings, then follows dolphin.log.
	pname="pts_$$"
	prof=$(WSX_STATES_ONLY=- bash "$REPO/scripts/profile.sh" new "$pname") || exit 2
	bash "$REPO/scripts/profile.sh" lock "$pname" "$name" $$ || exit 2
	cleanup() {
		[ -z "${FW_PID:-}" ] || kill "$FW_PID" 2>/dev/null || true
		bash "$REPO/scripts/profile.sh" unlock "$pname" $$ >/dev/null 2>&1 || true
		[ -n "${KEEP_PROFILE:-}" ] || rm -rf "$prof"
	}
	trap cleanup EXIT
	trap 'exit 130' INT TERM
	export WSX_PROFILE="$pname" WSX_LOCK_HELD=1 WSX_STATES_ONLY=-
	: > "$RUNS/$name.fw.out"   # not the settings of the run before: the loop below would read them
	"$PYTHON" "$FAKE_WIIMOTE" --profile "$(cygpath -m "$prof")" --remotes 4 --log "$(cygpath -m "$prof")/Logs/dolphin.log" \
		--script "$(cygpath -m "$remotes")" --stay > "$RUNS/$name.fw.out" 2> "$RUNS/$name.fw.err" &
	FW_PID=$!
	# Its settings, the last one Wiimote4.Source: 2 s were too short on a busy PC (2026-12-27)
	for _ in $(seq 60); do grep -q 'Wiimote4.Source=1' "$RUNS/$name.fw.out" && break; sleep 1; done
	while IFS= read -r s; do DOLPHIN_ARGS="${DOLPHIN_ARGS:-} -C $s"; done < <(tr -d '\r' < "$RUNS/$name.fw.out" | grep -E '^[A-Za-z]+\.[A-Za-z0-9]+\.[A-Za-z0-9]+=')
	[[ "$DOLPHIN_ARGS" == *Wiimote4.Source=1* ]] || { echo "NO-RESULTS: fake_wiimote.py did not start: $(head -3 "$RUNS/$name.fw.err")"; exit 2; }
	export DOLPHIN_ARGS
fi
t0=$(date +%s)
bash "$REPO/scripts/wsx.sh" chain "$name" "$chain" --secs "$secs" ${extra[@]+"${extra[@]}"} > "$RUNS/$name.out" 2>&1 || true
echo "dolphin: $(( $(date +%s) - t0 )) s for ${vbl#* } cells, ${vbl% *} vblanks (log $RUNS/$name.out)"
# It stops with a message when a line it waits for never came; the cells after that got no input
[ ! -s "$RUNS/$name.fw.err" ] || [ -z "${FW_PID:-}" ] || echo "fake Wii Remotes stopped: $(head -3 "$RUNS/$name.fw.err")"
"$PYTHON" "$REPO/scripts/$judge" judge "$RUNS/$name" "$cells" $verbose
