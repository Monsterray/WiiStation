#!/usr/bin/env bash
# instant_trigger_check.sh [wsx.sh run options]
#
# Instant Trigger in Dolphin with real input: PadTest DX once with the setting On and once Off
# (one CHAIN boot), while the DSU pad (scripts/dsu_pad.py) holds L at 0.3 of its travel. The
# game must see L1 with the setting On and not with it Off (scripts/instant_trigger_check.py).
# Uses its own Dolphin profile; the ROM goes on this run's card only (as padtest_dx.sh). About a minute.
set -e
REPO="$(cd "$(dirname "$0")/.." && pwd)"
RUNS="${WSX_RUNS:-$REPO/.runs}"
. "$(dirname "${BASH_SOURCE[0]}")/tools_env.sh"; need PYTHON "level 2"; need PADTEST "extras"
rom="$PADTEST/build"
for f in padtest.bin padtest.cue; do [ -f "$rom/$f" ] || { echo "instant_trigger_check.sh: no $rom/$f" >&2; exit 2; }; done
name=instant_trigger
mkdir -p "$RUNS/$name.rom/Tests/PadTestDX"
cp "$rom/padtest.bin" "$rom/padtest.cue" "$RUNS/$name.rom/Tests/PadTestDX/"
export WSX_EXTRA_ISOS="$RUNS/$name.rom"
chain="$RUNS/$name.chain.txt"
"$PYTHON" "$REPO/scripts/instant_trigger_check.py" chain "$chain"
if bash "$REPO/scripts/profile.sh" dolphin-busy ANY; then echo "a Dolphin is running on one of this repo's profiles"; exit 2; fi
pname="it_$name"
bash "$REPO/scripts/profile.sh" rm "$pname" >/dev/null 2>&1 || true
prof=$(bash "$REPO/scripts/profile.sh" new "$pname") || exit 2
bash "$REPO/scripts/profile.sh" lock "$pname" "instant_trigger" $$ || exit 2
export WSX_PROFILE="$pname" WSX_LOCK_HELD=1
cleanup() {
	[ -n "${DSU_PID:-}" ] && kill "$DSU_PID" 2>/dev/null
	bash "$REPO/scripts/profile.sh" unlock "$pname" $$ >/dev/null 2>&1
	[ -n "${KEEP_PROFILE:-}" ] || rm -rf "$prof"
}
trap cleanup EXIT
trap 'exit 130' INT TERM
"$PYTHON" "$REPO/scripts/dsu_pad.py" profile "$prof" >/dev/null
"$PYTHON" "$REPO/scripts/dsu_pad.py" serve >/dev/null 2>&1 &
DSU_PID=$!
sleep 1
"$PYTHON" "$REPO/scripts/dsu_pad.py" set "L=0.3"
rm -rf "$RUNS/$name"
bash "$REPO/scripts/wsx.sh" chain "$name" "$chain" --secs 120 "$@" > "$RUNS/$name.out" 2>&1 || true
"$PYTHON" "$REPO/scripts/instant_trigger_check.py" judge "$RUNS/$name"
