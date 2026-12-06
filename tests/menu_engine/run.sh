#!/bin/sh
# Builds the menu engine's host test and runs it against the real font.
#
#     sh tests/menu_engine/run.sh            # clang++ if there is one, else g++
#     CXX=g++ sh tests/menu_engine/run.sh
#
# Nothing is written into the repository: the binary goes to a temporary file.
# Exit status: 0 = pass, 1 = a check failed, 2 = the build or font is missing.

set -u

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)

cxx=${CXX:-}
if [ -z "$cxx" ]; then
	if command -v clang++ >/dev/null 2>&1; then cxx=clang++; else cxx=g++; fi
fi

bin=$(mktemp "${TMPDIR:-/tmp}/menu_engine_test.XXXXXX") || exit 2
bin2=$(mktemp "${TMPDIR:-/tmp}/explorer_info_test.XXXXXX") || exit 2
bin3=$(mktemp "${TMPDIR:-/tmp}/recent_list_test.XXXXXX") || exit 2
bin4=$(mktemp "${TMPDIR:-/tmp}/cover_index_test.XXXXXX") || exit 2
bin5=$(mktemp "${TMPDIR:-/tmp}/cover_art_test.XXXXXX") || exit 2
bin6=$(mktemp "${TMPDIR:-/tmp}/menu_pages_test.XXXXXX") || exit 2
bin7=$(mktemp "${TMPDIR:-/tmp}/disc_serial_test.XXXXXX") || exit 2
bin8=$(mktemp "${TMPDIR:-/tmp}/focus_marks_test.XXXXXX") || exit 2
bin9=$(mktemp "${TMPDIR:-/tmp}/pointer_art_test.XXXXXX") || exit 2
bin10=$(mktemp "${TMPDIR:-/tmp}/next_disc_test.XXXXXX") || exit 2
bin11=$(mktemp "${TMPDIR:-/tmp}/m3u_test.XXXXXX") || exit 2
bin12=$(mktemp "${TMPDIR:-/tmp}/psx_analog_test.XXXXXX") || exit 2
bin13=$(mktemp "${TMPDIR:-/tmp}/sub_cache_test.XXXXXX") || exit 2
bin14=$(mktemp "${TMPDIR:-/tmp}/smb_cache_test.XXXXXX") || exit 2
bin15=$(mktemp "${TMPDIR:-/tmp}/config_parse_test.XXXXXX") || exit 2
bin16=$(mktemp "${TMPDIR:-/tmp}/psx_trigger_test.XXXXXX") || exit 2
bin17=$(mktemp "${TMPDIR:-/tmp}/cdimg_util_test.XXXXXX") || exit 2
bin18=$(mktemp "${TMPDIR:-/tmp}/resample_test.XXXXXX") || exit 2
bin19=$(mktemp "${TMPDIR:-/tmp}/ws_file_test.XXXXXX") || exit 2
scratch=$(mktemp -d "${TMPDIR:-/tmp}/recent_list_dir.XXXXXX") || exit 2
trap 'rm -f "$bin" "$bin2" "$bin3" "$bin4" "$bin5" "$bin6" "$bin7" "$bin8" "$bin9" "$bin10" "$bin11" "$bin12" "$bin13" "$bin14" "$bin15" "$bin16" "$bin17" "$bin18" "$bin19"; rm -rf "$scratch"' EXIT

case "$cxx" in *clang*) cc=clang ;; *) cc=gcc ;; esac

# The menu's text cut / fit / wrap (src/ui/libgui/text_fit.c, plain C): the engine links it, and its own test
# checks it against the copies it replaced (ASCII) and on UTF-8 texts.
"$cc" -std=c11 -Wall -Wextra -O0 -D_CRT_SECURE_NO_WARNINGS -c -o "$scratch/text_fit.o" \
	"$root/src/ui/libgui/text_fit.c" || exit 2
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$scratch/text_fit_test" \
	"$root/tests/text_fit_test.c" "$scratch/text_fit.o" || exit 2
"$scratch/text_fit_test" "$root/release/sd/wiistation/fonts/En.dat"
rc=$?

"$cxx" -std=c++11 -Wall -Wextra -Wno-unused-parameter -O0 \
	-o "$bin" \
	"$root/tests/menu_engine_test.cpp" \
	"$root/src/ui/menu/MenuEngine.cpp" "$scratch/text_fit.o" || exit 2

"$bin" "$root/release/sd/wiistation/fonts/En.dat"
rc=$((rc + $?))

# The shared page tables (src/ui/menu/pages/*.h), as the Wii build compiles them, with empty hooks.
"$cxx" -std=c++11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -O0 -o "$bin6" \
	"$root/tests/menu_pages_test.cpp" "$root/src/ui/menu/MenuEngine.cpp" "$scratch/text_fit.o" || exit 2
"$bin6" "$root" "$root/release/sd/wiistation/fonts/En.dat"
rc=$((rc + $?))

# The explorer's format/region/disc-count classifiers (plain C, the code the Wii runs).
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$bin2" \
	"$root/tests/explorer_info_test.c" \
	"$root/src/wii/fileBrowser/explorer_info.c" \
	"$root/src/features/disc/cd_formats.c" || exit 2
"$bin2" "$root/tests/fixtures/explorer"
rc=$((rc + $?))

# The Recent record (recent.ini): add, move to front, cap, damaged and missing files.
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$bin3" \
	"$root/tests/recent_list_test.c" \
	"$root/src/wii/fileBrowser/recent_list.c" \
	"$root/src/wii/ws_file.c" || exit 2
"$bin3" "$scratch"
rc=$((rc + $?))

# The card file helpers (src/wii/ws_file.c): the atomic replace (new, replace, failed write, failed rename, long name,
# recovery), the whole-file read's bounds and NUL, and mkdir -p.
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$bin19" \
	"$root/tests/ws_file_test.c" \
	"$root/src/wii/ws_file.c" || exit 2
"$bin19" "$scratch"
rc=$((rc + $?))

# The memory card load/save sequence per save device and its message table (src/wii/fileBrowser/fileBrowser.c).
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$scratch/mcd_io_test" \
	"$root/tests/mcd_io_test.c" \
	"$root/src/wii/fileBrowser/fileBrowser.c" || exit 2
"$scratch/mcd_io_test"
rc=$((rc + $?))

# Card paths built at run time (src/wii/ws_paths.c): device prefixes, an exact fit, and an overflow that fails with no partial path.
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$scratch/ws_paths_test" \
	"$root/tests/ws_paths_test.c" \
	"$root/src/wii/ws_paths.c" || exit 2
"$scratch/ws_paths_test"
rc=$((rc + $?))

# The cover pack index lookup (binary search of index.txt); the real pack's index too when it is here.
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$bin4" \
	"$root/tests/cover_index_test.c" \
	"$root/src/wii/fileBrowser/cover_index.c" || exit 2
real="${GAME_LIBRARY:-}/cover_pack/covers/index.txt"   # GAME_LIBRARY: ~/wii-tools.env, when exported
if [ -n "${GAME_LIBRARY:-}" ] && [ -f "$real" ]; then "$bin4" "$scratch" "$real"; else "$bin4" "$scratch"; fi
rc=$((rc + $?))

# The serial reader (names, BOOT lines, every image layout, cue/toc/ccd/mds/m3u, PBP DISC_ID).
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$bin7" \
	"$root/tests/disc_serial_test.c" \
	"$root/src/wii/fileBrowser/disc_serial.c" \
	"$root/src/wii/fileBrowser/m3u.c" \
	"$root/src/features/disc/cdimg_util.c" \
	"$root/src/features/disc/cd_formats.c" \
	"$root/src/features/disc/cd_boot.c" || exit 2
"$bin7" "$scratch" "$root/tests/disc_name_samples.tsv" "$root/tests/disc_path_cases.tsv"
rc=$((rc + $?))

# The SYSTEM.CNF boot line and the one serial rule of the emulator and the browser (cd_boot.c).
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$scratch/cd_boot_test" \
	"$root/tests/cd_boot_test.c" \
	"$root/src/features/disc/cd_boot.c" || exit 2
"$scratch/cd_boot_test" "$root/tests/cd_boot_samples.tsv" "$root/tests/game_id_samples.tsv"
rc=$((rc + $?))

# The disc format table (the old lists must still be in it, .cbin, short names) and cd_path_with_ext.
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$scratch/cd_formats_test" \
	"$root/tests/cd_formats_test.c" \
	"$root/src/features/disc/cd_formats.c" || exit 2
"$scratch/cd_formats_test"
rc=$((rc + $?))

# The per-controller menu markers: player number, label and color of each seat.
"$cc" -std=c11 -Wall -Wextra -O2 -o "$bin8" "$root/tests/focus_marks_test.c" || exit 2
"$bin8"
rc=$((rc + $?))

# The seat arithmetic (virtual controllers 0..25 under every port type): script ports, multitap slots, LEDs, menu
# markers, the light gun's channel, against tests/seats_golden.txt: from the shipped code and from the expressions
# seats.h replaced. Every function that holds a seat number is cut out of the sources here, whole; from a function
# too big to run on the PC, the one line, as a real_* function. A line that is no longer found fails the build.
seats_src() { if [ "$1" = "${seats_mut:-}" ]; then echo "$scratch/seats_mut_src"; else echo "$root/$1"; fi; }
seats_build() {
	{ f=$(seats_src src/wii/PadSSSPSX.c)
	  sed -n -e '/^static void pad_note_show(const int pad, const char \*what, const int on_screen)$/,/^}$/p' \
	         -e '/^static int script_port(int pad)$/,/^}$/p' -e '/^static int script_has(int pad)$/,/^}$/p' \
	         -e '/^static int mirror_src(int pad)$/,/^}$/p' "$f"
	  sed -n -e '/^static void UpdateState (const int pad)/,/^}$/s|^[[:space:]]*else if (\(.*\))[[:space:]]*/\* port 1, or its multitap.s slot A \*/$|static int real_fastf(int Control) { return \1; }|p' \
	         -e '/^unsigned char SSS_PortStart (/,/^}$/s/^[[:space:]]*const int base = \(.*\);$/static int real_base_start(int port) { return \1; }/p' \
	         -e '/^unsigned char SSS_PortByte (/,/^}$/s/^[[:space:]]*const int base = \(.*\);$/static int real_base_byte(int port) { return \1; }/p' "$f"
	  f=$(seats_src src/wii/PlugPAD.c)
	  sed -n -e '/^void manual_assign_controllers(void)$/,/^}$/p' -e '/^unsigned char pad_unplug\[2\];$/p' \
	         -e '/^#define PAD_UNPLUG_VBLANKS /p' -e '/^void set_port_type(int port, int type)$/,/^}$/p' \
	         -e '/^int pad_gun_chan(int wv)$/,/^}$/p' -e '/^void assign_controller(int wv, controller_t\* type, int wp){$/,/^}$/p' \
	         -e '/^int pad_menu_seat(int kind, int chan, char label\[4\])$/,/^}$/p' "$f"
	  sed -n -e '/^void auto_assign_controllers(void)$/,/^}$/{
/if(padType\[i\] == PADTYPE_MULTITAP){[[:space:]]*$/,/} else[[:space:]]*$/s/^[[:space:]]*slots\[nslots++\] = \(.*\);$/static int real_auto_slot(int i, int s) { return \1; }/p
s/^[[:space:]]*int v = slots\[i\], s = \(.*\);$/static int real_decode(int v) { return \1; }/p
s/^[[:space:]]*int sp = \(.*\);$/static int real_auto_sp(int i) { return \1; }/p
}' "$f"
	  sed -n '/^const char \*players_official(void)$/,/^}$/p' "$(seats_src src/features/players/players.c)"
	  sed -n -e '/^static int padList(int \*list)$/,/^}$/p' -e '/^static int padPort(int vc)$/,/^}$/p' \
	         "$(seats_src src/ui/menu/ConfigureButtonsFrame.cpp)"
	  sed -n '/^int seatPort(int seat) {.*}$/p' "$(seats_src src/ui/menu/PlayersFrame.cpp)"
	} > "$scratch/seats_extract.c"
	"$cc" -std=c11 -Wall -Wextra -Werror=implicit-function-declaration -O2 -D_CRT_SECURE_NO_WARNINGS -I"$scratch" \
		${seats_mut:+-w} -o "$scratch/seats_test" "$root/tests/seats_test.c"
}
seats_mut=; seats_build || exit 2
"$scratch/seats_test" "$root/tests/seats_golden.txt"
rc=$((rc + $?))
# Each call site changed in a copy of its file: the table has to differ (the first one is the 2026-12 audit's).
n=0 caught=0
for m in 'src/wii/PadSSSPSX.c|/^static int mirror_src/,/^}$/s/seat_base(0)/seat_base(1)/' \
         'src/wii/PadSSSPSX.c|/^static void pad_note_show/,/^}$/s/seat_slot(pad)/seat_port(pad)/' \
         'src/wii/PadSSSPSX.c|/^static void UpdateState/,/^}$/s/Control == seat_base(0)/Control == seat_base(1)/' \
         'src/wii/PadSSSPSX.c|/^unsigned char SSS_PortStart/,/^}$/s/seat_base(port)/seat_base(0)/' \
         'src/wii/PadSSSPSX.c|/^unsigned char SSS_PortByte/,/^}$/s/seat_base(port)/seat_base(1)/' \
         'src/wii/PlugPAD.c|/^void manual_assign_controllers/,/^}$/s/seat_is_tap(i) &&/seat_is_coop(i) \&\&/' \
         'src/wii/PlugPAD.c|/^void set_port_type/,/^}$/s/seat_base(port)/seat_base(0)/' \
         'src/wii/PlugPAD.c|/^void assign_controller/,/^}$/s/seat_led(wv)/seat_slot(wv)/' \
         'src/wii/PlugPAD.c|/^void auto_assign_controllers/,/^}$/s/seat_base(i) + s/seat_base(0) + s/' \
         'src/wii/PlugPAD.c|/^void auto_assign_controllers/,/^}$/s/s = seat_slot(v)/s = seat_port(v)/' \
         'src/wii/PlugPAD.c|/^void auto_assign_controllers/,/^}$/s/padType\[seat_port(i)\]/padType[0]/' \
         'src/features/players/players.c|/^const char \*players_official/,/^}$/s/seat_base(0)/seat_base(1)/' \
         'src/ui/menu/ConfigureButtonsFrame.cpp|/^static int padList/,/^}$/s/seat_base(p) + k/seat_base(0) + k/' \
         'src/ui/menu/ConfigureButtonsFrame.cpp|/^static int padPort/,/^}$/s/seat_port(vc)/seat_slot(vc)/' \
         'src/ui/menu/PlayersFrame.cpp|s/return seat_port(seat);/return seat_slot(seat);/'; do
	n=$((n + 1)); seats_mut=${m%%|*}
	sed "${m#*|}" "$root/$seats_mut" > "$scratch/seats_mut_src"
	if cmp -s "$root/$seats_mut" "$scratch/seats_mut_src"; then echo "seats mutant $n ($m) changes nothing: update run.sh"; rc=$((rc + 1)); continue; fi
	if ! seats_build; then echo "seats mutant $n ($m) does not build: update run.sh"; rc=$((rc + 1)); continue; fi
	if "$scratch/seats_test" "$root/tests/seats_golden.txt" > "$scratch/mut.txt"; then echo "FAIL: seats_test does not catch mutant $n: $m"; rc=$((rc + 1)); else caught=$((caught + 1)); fi
done
echo "seats mutants: $caught of $n caught"
seats_mut=

# The pointer hands: the built-in ones, and the Wii Menu's from its local cursor.ash (SKIPs when it is not on
# this PC; that file is Nintendo's and is never in the repository). Contact sheets go to .runs/pointers/.
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -I "$root/src/ui/libgui" -o "$bin9" \
	"$root/tests/pointer_art_test.c" "$root/src/ui/libgui/PointerArt.c" || exit 2
(cd "$root" && mkdir -p .runs/pointers/parts && "$bin9")
rc=$((rc + $?))
# The next-disc lookup (the other discs of the playing game; real library names, the share's layout).
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$bin10" \
	"$root/tests/next_disc_test.c" \
	"$root/src/wii/fileBrowser/next_disc.c" \
	"$root/src/features/disc/cd_formats.c" || exit 2
"$bin10"
rc=$((rc + $?))

# The .m3u playlist parser (BOM, line ends, comments, slashes, device and relative paths, limits).
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$bin11" \
	"$root/tests/m3u_test.c" \
	"$root/src/wii/fileBrowser/m3u.c" || exit 2
"$bin11" "$scratch"
rc=$((rc + $?))

# cdriso.c's pure helpers: the case-blind extension check, the .cue FILE line and where its file is looked for,
# a line reader that never splits a line, 64-bit sector offsets and file sizes (G1-G6 of ROM_TEST_PLAN.md).
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$bin17" \
	"$root/tests/cdimg_util_test.c" \
	"$root/src/features/disc/cdimg_util.c" || exit 2
"$bin17" "$scratch"
rc=$((rc + $?))

# The same file again with a real POSIX gcc (WSL), when there is one: the Windows build above seeks with
# _fseeki64, but the Wii build seeks with fseeko/ftello (the #else branch of cdimg_util.c). This run compiles and
# runs that branch, 2.44 GiB sparse file included. Skipped, and said so, where WSL has no gcc.
if command -v wsl >/dev/null 2>&1 && command -v cygpath >/dev/null 2>&1 &&
   wsl -e sh -c 'command -v gcc >/dev/null' >/dev/null 2>&1; then
	wroot=$(cygpath -m "$root")
	wsl -e sh -c "cd \"\$(wslpath -u '$wroot')\" && gcc -std=gnu11 -Wall -Wextra -O2 -o /tmp/cdimg_util_posix tests/cdimg_util_test.c src/features/disc/cdimg_util.c && /tmp/cdimg_util_posix /tmp; r=\$?; rm -f /tmp/cdimg_util_posix; exit \$r"
	rc=$((rc + $?))
else
	echo "cdimg_util: POSIX (fseeko) run skipped, no gcc in WSL"
fi

# The analog-stick maths and every controller driver's conversion (src/wii/gc_input/psx_analog.h, the code the Wii runs).
lm=-lm; "$cc" -dumpmachine 2>/dev/null | grep -q msvc && lm=   # clang for Windows has math in its runtime
"$cc" -std=c11 -Wall -Wextra -O2 -o "$bin12" "$root/tests/psx_analog_test.c" $lm || exit 2
"$bin12"
rc=$((rc + $?))

# Instant Trigger's latch (src/wii/gc_input/psx_trigger.h): off = the click alone, the threshold, the hysteresis band.
"$cc" -std=c11 -Wall -Wextra -O2 -o "$bin16" "$root/tests/psx_trigger_test.c" || exit 2
"$bin16"
rc=$((rc + $?))


# The .sub read cache (sub_cache.c) against direct reads of every sector, window reads, a failed window.
"$cc" -std=c11 -Wall -Wextra -O2 -o "$bin13" \
	"$root/tests/sub_cache_test.c" \
	"$root/src/features/disc/sub_cache.c" || exit 2
"$bin13"
rc=$((rc + $?))

# Which block of the share cache to reuse (smb_cache.h): the order of the rule, and a replay that fails on the old rule.
"$cc" -std=c11 -Wall -Wextra -O2 -o "$bin14" "$root/tests/smb_cache_test.c" || exit 2
"$bin14"
rc=$((rc + $?))

# The settings and chain file readers (config_parse.h): a line longer than the buffer, a comment as long as a chain wants.
"$cc" -std=c11 -Wall -Wextra -O2 -o "$bin15" "$root/tests/config_parse_test.c" || exit 2
"$bin15"
rc=$((rc + $?))

# Decoding a cover (stb_image, JPEG and PNG) into the explorer's RGB5A3 slot; the real pack's covers when it is here.
"$cc" -std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS -o "$bin5" \
	"$root/tests/cover_art_test.c" \
	"$root/src/features/cover_art/cover_art.c" || exit 2
if [ -f "$real" ]; then "$bin5" "$(dirname "$real")"; else "$bin5"; fi
rc=$((rc + $?))
# The output stage's rate control (src/plugins/dfsound/resample.c, resample_set_ppm): the A/B test method cannot see it (gate builds pin the ratio).
"$cc" -std=c11 -Wall -Wextra -O2 -o "$bin18" "$root/tests/resample_test.c" || exit 2
"$bin18" "$root"
rc=$((rc + $?))
# The same test is the only real check of src/plugins/dfsound/resample.c (cov_gate.py says NOT PROVEN for any change there), so it must catch mutants
# of the lines that only matter at another ratio: each of these changes one line and the test has to FAIL on it.
n=0
for m in 's/n < max_out/n < 560/' \
         's/int chunk = frames > CHUNK_IN ? CHUNK_IN : frames;/int chunk = frames > 527 ? 527 : frames;/' \
         's/phase += st;/phase += SINC;/' \
         's/st = step;/st = SINC;/'; do
	n=$((n + 1))
	sed "$m" "$root/src/plugins/dfsound/resample.c" > "$scratch/resample_mut.c"
	if cmp -s "$root/src/plugins/dfsound/resample.c" "$scratch/resample_mut.c"; then echo "resample mutant $n ($m) changes nothing: update run.sh"; rc=$((rc + 1)); continue; fi
	"$cc" -std=c11 -w -O2 -I"$scratch" -I"$root/src/plugins/dfsound" -DRESAMPLE_SRC='"resample_mut.c"' -o "$bin18" "$root/tests/resample_test.c" || exit 2
	if "$bin18" "$root" > "$scratch/mut.txt"; then echo "FAIL: resample_test does not catch mutant $n: $m"; rc=$((rc + 1)); else echo "resample mutant $n caught ($(tail -1 "$scratch/mut.txt" | cut -d: -f1))"; fi
done

# Centered labels: the ink of every label lands within 1 px of the centre it is given (needs Pillow).
py=$(command -v python || command -v python3)
if [ -n "$py" ] && "$py" -c "import PIL" 2>/dev/null; then
	"$py" "$root/tests/menu_text_center.py" --scales 1.0,0.75,0.5 > "$scratch/center.txt"; crc=$?
	tail -1 "$scratch/center.txt"; echo "0 checks failed: menu_text_center exit $crc" | grep -q "^0 checks failed: .* exit 0$" || rc=$((rc + 1))
fi
# The PC's port of the serial rule (scripts/disc_serial.py): the same SYSTEM.CNF and name samples as the C tests above,
# then every image layout and format, real deflate included.
for cand in python python3; do
	if command -v "$cand" >/dev/null 2>&1 && "$cand" -c "import sys; sys.exit(sys.version_info < (3, 8))" 2>/dev/null; then pyt=$cand; break; fi
done
if [ -n "${pyt:-}" ]; then
	"$pyt" "$root/tests/disc_serial_py_test.py"
	rc=$((rc + $?))
	# the reader must not depend on the interpreter's text encoding (names and sheets are read as bytes)
	PYTHONUTF8=0 "$pyt" "$root/tests/disc_serial_py_test.py" > "$scratch/py_utf8_0.txt" || { cat "$scratch/py_utf8_0.txt"; rc=$((rc + 1)); }
	PYTHONUTF8=1 "$pyt" "$root/tests/disc_serial_py_test.py" > "$scratch/py_utf8_1.txt" || { cat "$scratch/py_utf8_1.txt"; rc=$((rc + 1)); }
	"$pyt" "$root/tests/disc_serial_test.py" >/dev/null 2>&1 || { echo "FAIL: tests/disc_serial_test.py"; rc=$((rc + 1)); }
	# release/sd has every folder the sources name under sd:/wiistation/ (a folder added without a .keep fails here),
	# no file the Wii writes, and no .keep that would reach a card
	if "$pyt" -I "$root/tests/release_skeleton_test.py" > "$scratch/skeleton.txt" 2>&1; then
		echo "release_skeleton: 0 failed"
	else
		cat "$scratch/skeleton.txt"; echo "FAIL: tests/release_skeleton_test.py"; rc=$((rc + 1))
	fi
	# The explorer's PBP/CBN readers (disc_serial.c) against the emulator's (cdriso.c, copied out by cdriso_extract.py)
	# on the same images: small generated ones, and the library's real .pbp/.cbn when it is on this PC.
	# Not $LIB: the Windows linker reads that variable.
	games="${GAME_LIBRARY:-C:/wiistation-lib}/games"
	if [ -d "$games/Formats" ]; then set -- "$games"; else echo "container_ab: library images skipped ($games/Formats not found)"; set --; fi
	z="$root/deps/libchdr/deps/zlib-1.3.1"
	mkdir -p "$scratch/zlib" "$scratch/cab"
	if "$pyt" "$root/tests/cdriso_extract.py" "$root/src/core/cdriso.c" "$scratch/cdriso_containers.c" &&
	   "$pyt" "$root/tests/container_ab_fixtures.py" "$scratch/cab" "$@" &&
	   (for c in inflate inftrees inffast adler32 crc32 zutil; do
		"$cc" -std=gnu11 -w -O2 -D_CRT_SECURE_NO_WARNINGS -I"$z" -c "$z/$c.c" -o "$scratch/zlib/$c.o" || exit 1
	    done) &&
	   "$cc" -std=gnu11 -Wall -Wextra -Wno-sign-compare -Wno-unused-parameter -O2 -D_CRT_SECURE_NO_WARNINGS \
		-I"$root/src/features/disc" -I"$z" -o "$scratch/container_ab_test" \
		"$root/tests/container_ab_test.c" "$scratch/cdriso_containers.c" \
		"$root/src/wii/fileBrowser/m3u.c" "$root/src/features/disc/cdimg_util.c" "$root/src/features/disc/cd_formats.c" "$root/src/features/disc/cd_boot.c" "$scratch"/zlib/*.o; then
		"$scratch/container_ab_test" "$scratch/cab/list.tsv" > "$scratch/cab.txt"; crc=$?
		grep -v "^same " "$scratch/cab.txt"
		rc=$((rc + crc))
	else
		echo "FAIL: container_ab_test did not build"; rc=$((rc + 1))
	fi
else
	echo "disc_serial_py: SKIPPED (no python 3.8+ on PATH)"
fi
exit $((rc != 0))	# a sum of failure counts can wrap to 0 at 256
