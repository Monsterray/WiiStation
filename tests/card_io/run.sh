#!/bin/bash
# The HLE BIOS memory card against the real BIOS: builds the card_io PS-X EXE, runs it on both
# BIOSes in Dolphin (scripts/chains/card_io.txt) and checks the results (check.py).
#   bash tests/card_io/run.sh [NAME] [--dol PATH]      (NAME defaults to card_io)
set -e
T=$(cd "$(dirname "$0")" && pwd); R=$(cd "$T/../.." && pwd)
. "$R/scripts/tools_env.sh"                       # PYTHON, GAME_LIBRARY from ~/wii-tools.env
NAME="${1:-card_io}"; [ "$#" -gt 0 ] && shift
EXE="$(bash "$T/build.sh")"; EXE="${EXE##*$'\n'}"   # build.sh's last line: the path of card_io.exe
mkdir -p "$GAME_LIBRARY/games/Tests/card_io"
cp "$EXE" "$GAME_LIBRARY/games/Tests/card_io/"
# A state saved again is not promoted to the library when the guest clock is behind the file's
# date (dolphin_run.sh copies with cp -u): start from none, or the check reads the last run's.
rm -f "$GAME_LIBRARY"/states/card_io_*
bash "$R/scripts/wsx.sh" chain "$NAME" card_io.txt --secs 250 "$@" >/dev/null || true
"$PYTHON" -I "$T/check.py" "$NAME"
