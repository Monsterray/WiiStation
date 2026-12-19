#!/usr/bin/env bash
# Every host test of the repository, all at once (no Wii, no Dolphin):
#   - the C/C++ host tests and the Python ports they name (tests/menu_engine/run.sh, which `wsx.sh build` runs too);
#   - the achievements tests under ASan/UBSan (scripts/test-achievements.sh; in WSL on Windows);
#   - scripts/settings_check.py (the settings table against SETTINGS.md and example_settings.ini);
#   - every Python unittest module (tests/*_test.py, tests/test_*.py), one process each.
# Then one line per suite, the skipped parts with their reasons, and the total.
#
#     bash tests/run_all.sh        (-v: print every suite's output, not only a failed one's)
#
# Exit status: 0 = every suite passed, 1 = one failed (its output is printed).
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
verbose=0; [ "${1:-}" = -v ] && verbose=1
for cand in ${PYTHON:+"$PYTHON"} python python3; do   # PYTHON (~/wii-tools.env, wsx.sh build) first
	if command -v "$cand" >/dev/null 2>&1 && "$cand" -c "import sys; sys.exit(sys.version_info < (3, 8))" 2>/dev/null; then py=$cand; break; fi
done
[ -n "${py:-}" ] || { echo "run_all: needs python 3.8+ on PATH or in PYTHON"; exit 1; }
if [ "$py" = "${PYTHON:-}" ]; then   # the suites that look for python on PATH (menu_engine/run.sh) find the same one
	pdir=$(dirname "$py"); command -v cygpath >/dev/null 2>&1 && pdir=$(cygpath -u "$pdir")
	PATH="$pdir:$PATH"; export PATH
fi
out=$(mktemp -d "${TMPDIR:-/tmp}/run_all.XXXXXX") || exit 1
trap 'rm -rf "$out"' EXIT
ms() { echo $(( $(date +%s%N) / 1000000 )); }
start=$(ms)

suites=()
job() {   # job NAME COMMAND...: run in the background; NAME.log gets the output, NAME.rc "status milliseconds"
	local name=$1 t0; shift
	suites+=("$name")
	( t0=$(ms); "$@" > "$out/$name.log" 2>&1; echo "$? $(( $(ms) - t0 ))" > "$out/$name.rc" ) &
}

job c_host sh "$root/tests/menu_engine/run.sh"

ach() {
	if [ "$(uname -s)" = Linux ]; then bash "$root/scripts/test-achievements.sh"; return; fi
	if command -v wsl >/dev/null 2>&1 && command -v cygpath >/dev/null 2>&1 &&
	   wsl -e sh -c 'command -v cc >/dev/null' >/dev/null 2>&1; then
		wsl -e bash -c "cd \"\$(wslpath -u '$(cygpath -m "$root")')\" && bash scripts/test-achievements.sh"; return
	fi
	echo "SKIP achievements (ASan/UBSan): no Linux or WSL C compiler"
}
job achievements ach
job settings_check "$py" "$root/scripts/settings_check.py"   # the settings table against SETTINGS.md and example_settings.ini

# run.sh already runs these as scripts (disc_serial_py under both text encodings)
in_c_host=" disc_serial_py_test disc_serial_test release_skeleton_test "
cd "$root/tests" || exit 1
seen=" "
for f in *_test.py test_*.py; do   # test_x_test.py matches both patterns: once
	m=${f%.py}
	case "$in_c_host$seen" in *" $m "*) continue ;; esac
	seen="$seen$m "
	job "py_$m" "$py" -m unittest -v "$m"
done
wait

pass=0 fail=0 tests=0 slow=0 slowest=
for s in "${suites[@]}"; do
	read -r st took < "$out/$s.rc"
	[ "$took" -gt $slow ] && slow=$took slowest=$s
	case $s in
		py_*) what=$(grep -E '^Ran [0-9]+ test' "$out/$s.log" | sed 's/^Ran \([0-9]*\) tests*.*/\1 tests/')
		      [ -n "$what" ] || { what="no Ran line"; [ "$st" = 0 ] && st=1; }
		      n=${what% tests}; case $n in *[!0-9]*|'') ;; *) tests=$((tests + n)) ;; esac ;;
		c_host) what=$(grep '^host tests: ' "$out/$s.log" | sed 's/^host tests: //; s/ passed.*//') ;;
		achievements) what=$(grep -E '^achievements: |^SKIP' "$out/$s.log" | tail -1 | sed 's/^achievements: //') ;;
		settings_check) what=$(grep '^settings: ' "$out/$s.log" | sed 's/^settings: //') ;;
	esac
	if [ "$st" = 0 ]; then
		pass=$((pass + 1)); line="ok  "
		[ $verbose = 1 ] && cat "$out/$s.log"
	else
		fail=$((fail + 1)); line="FAIL"
		echo "==== $s (exit $st)"; cat "$out/$s.log"; echo "===="
	fi
	printf '%s  %-34s %-28s %5.1f s\n' "$line" "$s" "${what:-}" "$(awk -v t="$took" 'BEGIN { print t / 1000 }')"
done
# skipped parts and tests, each with its reason, and their number in the total (a skip is a result, not a pass:
# Docs/testing/TEST_TIERS.md rule 2)
{ grep -h '^SKIP' "$out"/*.log | sort -u
  grep -h "\.\.\. skipped '" "$out"/py_*.log | sed "s/^\([a-z_0-9]*\) (\([a-z_0-9]*\)\.[^)]*) \.\.\. skipped '\(.*\)'$/SKIP \2.\1: \3/"
} > "$out/skips.txt"
cat "$out/skips.txt"
skips=$(grep -c '^SKIP' "$out/skips.txt")
awk -v p=$pass -v f=$fail -v n=$tests -v k=$skips -v t=$(( $(ms) - start )) -v s="$slowest" -v st=$slow 'BEGIN {
	printf "run_all: %d of %d suites passed, %d Python tests, %d skipped (%.1f s; slowest %s %.1f s)\n", p, p + f, n, k, t / 1000, s, st / 1000 }'
[ $fail = 0 ]
