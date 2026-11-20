#!/usr/bin/env bash
# mmv3_race.sh [RUN_NAME]: Micro Machines V3 in a race, 300 vblanks from the save state mmv3_4800
# (scripts/states.txt; about 15 s), three pictures of the TV; xfb_flat.py fails a picture that is
# one flat colour. DOL=path boots another DOL than the debug build. Needs the game in the library.
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
NAME="${1:-mmv3_race}"
cd "$ROOT"
bash scripts/wsx.sh abstate "$NAME" mmv3_4800 300 - --rec mmv3_race_check --fast --env XFB_RAM=1 ${DOL:+--dol "$DOL"} || true
python scripts/xfb_flat.py ".runs/$NAME"
