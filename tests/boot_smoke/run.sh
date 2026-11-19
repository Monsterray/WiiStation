#!/usr/bin/env bash
# run.sh [RUN_NAME]: the boot smoke test in Dolphin. One boot, four games through the real BIOS
# (scripts/chains/boot_smoke.txt, about 4 minutes fast); check.py judges the TV pictures and the
# per-game dump files. DOL=path boots another DOL than the debug build. Needs the games in the library.
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
NAME="${1:-boot_smoke}"
cd "$ROOT"
bash scripts/wsx.sh chain "$NAME" boot_smoke.txt --fast --secs 280 --env XFB_RAM=1 ${DOL:+--dol "$DOL"} || true
python tests/boot_smoke/check.py ".runs/$NAME"
