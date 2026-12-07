#!/usr/bin/env bash
# The achievements host tests (src/features/achievements, tests/ach*_test.c, tests/achievement*_test.c) under ASan
# and UBSan: needs a C compiler with the sanitizers (gcc or clang on Linux or in WSL; CC= picks one).
# tests/run_all.sh runs it (in WSL on Windows). The objects, then the programs, build and run at the same time; each
# engine test has its own folder. Output per program, in the order below.
set -euo pipefail
cd "$(dirname "$0")/.."
task_dir=$(mktemp -d)
trap 'rm -rf "$task_dir"' EXIT
cc=${CC:-cc}
san=(-std=c99 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer)
engine=(-Ideps/rcheevos/include src/features/achievements/achievements.c src/features/disc/cd_formats.c src/wii/ws_file.c)
waitall() { local p; for p in "$@"; do wait "$p"; done; }   # set -e: the first failed job ends the script

# Upstream's parser uses null-based member-offset expressions which Clang UBSan
# diagnoses. Keep it unmodified; ASan covers upstream, both sanitizers cover our glue.
mkdir "$task_dir/obj"
pids=()
for source in deps/rcheevos/src/runtime/*.c deps/rcheevos/src/util/*.c; do
  "$cc" -std=c99 -O1 -g -Wall -Wextra -Werror -fsanitize=address -fno-omit-frame-pointer -Ideps/rcheevos/include \
    -c "$source" -o "$task_dir/obj/$(basename "${source%.c}").o" &
  pids+=($!)
done
waitall "${pids[@]}"

# prog NAME ENGINE DIR SOURCE...: build NAME from SOURCE (with the achievements engine and rcheevos when ENGINE=1),
# run it (with its own folder as the argument when DIR=1), output to NAME.log, status to NAME.rc
prog() {
  local name=$1 eng=$2 dir=$3 r=0; shift 3
  {
    if [ "$eng" = 1 ]; then "$cc" "${san[@]}" "${engine[@]}" "$@" "$task_dir"/obj/*.o -lm -o "$task_dir/$name"
    else "$cc" "${san[@]}" "$@" -o "$task_dir/$name"; fi &&
    if [ "$dir" = 1 ]; then mkdir "$task_dir/$name.d" && UBSAN_OPTIONS=halt_on_error=1 "$task_dir/$name" "$task_dir/$name.d"
    else UBSAN_OPTIONS=halt_on_error=1 "$task_dir/$name"; fi
  } > "$task_dir/$name.log" 2>&1 || r=$?
  echo $r > "$task_dir/$name.rc"
}
names=()
run() { names+=("$1"); prog "$@" & }

# the engine: sets, unlocks, the journal
run test 1 1 tests/achievements_test.c
# Miis as players: who earns, the journal's key column, the union, states of other players, the cap
run players_test 1 1 tests/achievements_players_test.c
# Official mode with Local players: the Miis besides the Official one earn rc_client's set into the Local journal
run ra_test 1 1 tests/achievements_ra_test.c
# which account file a game load logs in with, and the names of the RetroAchievements Local journal
run account_test 0 0 tests/ach_account_test.c
# the progress pop-up rule (only a new 10 % step, the first reading is the baseline) and the unlock pictures' file names
run progress_test 0 0 tests/ach_progress_test.c
# badge pictures: the name check and the RGBA8 -> RGB5A3 tiling (src/features/achievements/ach_badge_conv.h)
run badge_test 0 0 tests/ach_badge_test.c
# the clock: an HTTP Date header and the time zone learnt from it (tests/achievement_clock.c)
run clock_test 0 0 tests/achievement_clock.c tests/achievement_clock_learn_test.c
# Local mode (RetroAchievements' set, nothing sent): Guest and every seated Mii earn into the Local journal, the players change in play
run local_test 1 1 tests/achievements_local_test.c
# Local mode's request rules (only downloads may leave) and the card's copy of the set (src/features/achievements/ach_ra_cache.h)
run ra_cache_test 0 0 tests/ach_ra_cache_test.c
# Official mode with no Local player: the page names the Mii that plays Official (it said Guest)
run official_alone_test 1 1 tests/achievements_official_alone_test.c
# Local leaderboards: the file format (src/features/achievements/ach_boards.h: exact bytes, in-place improve, cut-short record, 30000 records)
run boards_test 0 1 tests/ach_boards_test.c
# ... and in the engine: every seated Mii keeps its best, LowerIsBetter, the pop-up, the book's table
run engine_boards_test 1 1 tests/achievements_boards_test.c
# the failure cards: the kind from rc_client's result code, and every card text fits at the menu font's real widths
run cards_test 0 0 -Ideps/rcheevos/include tests/ach_cards_test.c
wait

failed=()
for n in "${names[@]}"; do
  echo "== $n"; cat "$task_dir/$n.log"
  [ "$(cat "$task_dir/$n.rc")" = 0 ] || failed+=("$n")
done
if [ ${#failed[@]} -gt 0 ]; then echo "achievements: ${#failed[@]} of ${#names[@]} programs FAILED: ${failed[*]}"; exit 1; fi
echo "achievements: ${#names[@]} programs, 0 failed"
