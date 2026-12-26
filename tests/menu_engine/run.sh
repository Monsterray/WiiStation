#!/bin/sh
# Builds and runs the host tests (tests/*_test.c, tests/*_test.cpp and the Python ports named below) against the code
# the Wii runs. tests/run_all.sh runs it with the Python unittests, and `wsx.sh build` runs run_all.sh before every build.
#
#     sh tests/menu_engine/run.sh            # clang/clang++ if there is one, else gcc/g++
#     CXX=g++ sh tests/menu_engine/run.sh
#     JOBS=1 sh tests/menu_engine/run.sh     # one suite after another (default: all suites at once)
#     sh tests/menu_engine/run.sh seats m3u  # only these suites
#
# Each suite builds into its own folder of one temporary folder and runs in the background. When all have ended, the
# output of each is printed in the order of SUITES, then one line per failed suite, the parts that were skipped (a
# line that starts with SKIP, with the reason) and the total. Nothing is written into the repository except
# .runs/pointers/ (pointer_art's contact sheets). GAME_LIBRARY and PS1_TESTS come from the environment or
# ~/wii-tools.env (scripts/tools.py); the parts that need them say SKIP without them.
# Exit status: 0 = pass, 1 = a check failed, 2 = a build failed or the font is missing.

set -u

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)

cxx=${CXX:-}
if [ -z "$cxx" ]; then
	if command -v clang++ >/dev/null 2>&1; then cxx=clang++; else cxx=g++; fi
fi
case "$cxx" in *clang*) cc=clang ;; *) cc=gcc ;; esac
CF="-std=c11 -Wall -Wextra -O2 -D_CRT_SECURE_NO_WARNINGS"
font="$root/release/sd/wiistation/fonts/En.dat"
[ -f "$font" ] || { echo "no menu font: $font"; exit 2; }

for cand in python python3; do
	if command -v "$cand" >/dev/null 2>&1 && "$cand" -c "import sys; sys.exit(sys.version_info < (3, 8))" 2>/dev/null; then pyt=$cand; break; fi
done
pyt=${pyt:-}
tool() {   # tool NAME: the path from the environment or ~/wii-tools.env, or nothing
	eval "v=\${$1:-}"
	[ -n "$v" ] || [ -z "$pyt" ] || v=$("$pyt" "$root/scripts/tools.py" "$1" 2>/dev/null) || v=
	echo "$v"
}
GAME_LIBRARY=$(tool GAME_LIBRARY)
PS1_TESTS=$(tool PS1_TESTS)
CHTDB=$(tool CHTDB)
pack="$GAME_LIBRARY/cover_pack/covers"

scratch=$(mktemp -d "${TMPDIR:-/tmp}/hosttests.XXXXXX") || exit 2
trap 'rm -rf "$scratch"' EXIT

# The menu's text cut / fit / wrap (src/ui/libgui/text_fit.c, plain C): the engine links it, and its own test checks it
# against the copies it replaced (ASCII) and on UTF-8 texts. Built once, before the suites start.
tfo="$scratch/text_fit.o"
"$cc" -std=c11 -Wall -Wextra -O0 -D_CRT_SECURE_NO_WARNINGS -c -o "$tfo" "$root/src/ui/libgui/text_fit.c" || exit 2

# Every suite is a function t_NAME. It runs in a subshell with $d, its own empty folder, and returns 0 (pass),
# 1 (a check failed) or 2 (its build failed).

t_text_fit() {
	"$cc" $CF -o "$d/t" "$root/tests/text_fit_test.c" "$tfo" || nobuild
	"$d/t" "$font"
}

# The font's text conversion on the stack (src/ui/libgui/wide_text.h) against the new[] copy it replaced.
t_wide_text() {
	"$cc" $CF -o "$d/t" "$root/tests/wide_text_test.c" || nobuild
	"$d/t"
}

t_menu_engine() {
	"$cxx" -std=c++11 -Wall -Wextra -Wno-unused-parameter -O0 -o "$d/t" \
		"$root/tests/menu_engine_test.cpp" "$root/src/ui/menu/MenuEngine.cpp" "$tfo" || nobuild
	"$d/t" "$font"
}

# The shared page tables (src/ui/menu/pages/*.h), as the Wii build compiles them, with empty hooks.
t_menu_pages() {
	"$cxx" -std=c++11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -O0 -o "$d/t" \
		"$root/tests/menu_pages_test.cpp" "$root/src/ui/menu/MenuEngine.cpp" "$tfo" || nobuild
	"$d/t" "$root" "$font"
}

# The menu's colors are names in src/ui/libgui/MenuColors.h: no GXColor written with numbers anywhere else in
# src/ui/menu or src/ui/libgui (the list goes through a file, relative to the root: the root can have spaces, and a
# Windows build of the test cannot open the shell's MSYS-style paths).
t_menu_colors() {
	"$cc" $CF -o "$d/t" "$root/tests/menu_colors_test.c" || nobuild
	(cd "$root" && find src/ui/menu src/ui/libgui -type f \( -name '*.c' -o -name '*.cpp' -o -name '*.h' \)) | sort > "$d/files.txt"
	"$d/t" "$root" "$d/files.txt"
}

# The explorer's format/region/disc-count classifiers (plain C, the code the Wii runs).
t_explorer_info() {
	"$cc" $CF -o "$d/t" "$root/tests/explorer_info_test.c" \
		"$root/src/wii/fileBrowser/explorer_info.c" "$root/src/features/disc/cd_formats.c" || nobuild
	"$d/t" "$root/tests/fixtures/explorer"
}

# The Recent record (recent.ini): add, move to front, cap, damaged and missing files.
t_recent_list() {
	"$cc" $CF -o "$d/t" "$root/tests/recent_list_test.c" \
		"$root/src/wii/fileBrowser/recent_list.c" "$root/src/wii/ws_file.c" || nobuild
	mkdir "$d/w" && "$d/t" "$d/w"
}

# The card file helpers (src/wii/ws_file.c): the atomic replace (new, replace, failed write, failed rename, long name,
# recovery), the whole-file read's bounds and NUL, and mkdir -p.
t_ws_file() {
	"$cc" $CF -o "$d/t" "$root/tests/ws_file_test.c" "$root/src/wii/ws_file.c" || nobuild
	mkdir "$d/w" && "$d/t" "$d/w"
}

# The BIOS pick at a game load (src/wii/bios_pick.c) and the files known by content (src/wii/bios_id.c, rcheevos' MD5,
# a cache written with ws_file.c) on a fake BIOS folder: regions, priorities, fallbacks, the cache, the game's own BIOS.
t_bios_pick() {
	"$cc" $CF -I"$root/tests/host/shim" -o "$d/t" "$root/tests/bios_pick_test.c" "$root/src/wii/bios_pick.c" \
		"$root/src/wii/bios_id.c" "$root/src/wii/ws_file.c" "$root/deps/rcheevos/src/util/md5.c" || nobuild
	mkdir "$d/w" && "$d/t" "$d/w"
}

# The memory card load/save sequence per save device and its message table (src/wii/fileBrowser/fileBrowser.c).
t_mcd_io() {
	"$cc" $CF -o "$d/t" "$root/tests/mcd_io_test.c" "$root/src/wii/fileBrowser/fileBrowser.c" || nobuild
	"$d/t"
}

# A memory card goes only to the file it was loaded from (src/core/sio.c): settings, device or disc changed in the game,
# no file yet, an unreadable file, a chain's cards; the discs' old cards joined into the game's one (mcd_join.c).
t_card_file() {
	"$cc" -std=gnu11 -w -O1 -D_CRT_SECURE_NO_WARNINGS -Dfopen=disk_fopen -Drename=disk_rename -Dremove=disk_remove \
		-I"$root/tests/host/shim" -I"$root/deps/libchdr/deps/zlib-1.3.1" -o "$d/t" \
		"$root/tests/card_file_test.c" "$root/src/core/sio.c" "$root/src/core/mcd_writer.c" "$root/src/core/mcd_join.c" \
		"$root/src/wii/fileBrowser/fileBrowser.c" "$root/src/wii/ws_file.c" || nobuild
	mkdir "$d/w" && "$d/t" "$d/w"
}

# The card writer (src/core/mcd_writer.c, with the real ws_file.c): a card changed during its write, writes that fail,
# the retry times, the flush, a write that is cut off; a card file that cannot be read.
t_mcd_writer() {
	"$cc" $CF -o "$d/t" "$root/tests/mcd_writer_test.c" || nobuild
	mkdir "$d/w" && "$d/t" "$d/w"
}

# Card paths built at run time (src/wii/ws_paths.c): device prefixes, an exact fit, and an overflow that fails with no
# partial path.
t_ws_paths() {
	"$cc" $CF -o "$d/t" "$root/tests/ws_paths_test.c" "$root/src/wii/ws_paths.c" || nobuild
	"$d/t"
}

# The controller button files (src/wii/buttonfiles.c): names, saving and loading every slot.
t_button_files() {
	"$cc" $CF -o "$d/t" "$root/tests/button_files_test.c" "$root/src/wii/buttonfiles.c" "$root/src/wii/ws_paths.c" || nobuild
	(cd "$d" && ./t)
}

# The cover pack index lookup (binary search of index.txt); the real pack's index too when it is here.
t_cover_index() {
	"$cc" $CF -o "$d/t" "$root/tests/cover_index_test.c" "$root/src/wii/fileBrowser/cover_index.c" || nobuild
	mkdir "$d/w"
	if [ -f "$pack/index.txt" ]; then "$d/t" "$d/w" "$pack/index.txt"
	else echo "SKIP cover_index on the real pack: no ${GAME_LIBRARY:+$pack/}index.txt${GAME_LIBRARY:- (GAME_LIBRARY not set)}"; "$d/t" "$d/w"; fi
}

# Decoding a cover (stb_image, JPEG and PNG) into the explorer's RGB5A3 slot; the real pack's covers when it is here.
t_cover_art() {
	"$cc" $CF -o "$d/t" "$root/tests/cover_art_test.c" "$root/src/features/cover_art/cover_art.c" || nobuild
	if [ -f "$pack/index.txt" ]; then "$d/t" "$pack"
	else echo "SKIP cover_art on the real covers: no ${GAME_LIBRARY:+$pack/}index.txt${GAME_LIBRARY:- (GAME_LIBRARY not set)}"; "$d/t"; fi
}

# The screenshot thumbnail pack (src/wii/shot_pack.c): names, the index, the header's checks, a file cut short, a
# damaged record, slot reuse and the folder listing, on files in a scratch folder.
t_shot_pack() {
	"$cc" $CF -I"$root/tests/host/shim" -o "$d/t" "$root/tests/shot_pack_test.c" "$root/src/wii/shot_pack.c" || nobuild
	mkdir "$d/w" && "$d/t" "$d/w"
}

# The serial reader (names, BOOT lines, every image layout, cue/toc/ccd/mds/m3u, PBP DISC_ID), and with it the discs that
# share a memory card (card_set.c).
t_disc_serial() {
	"$cc" $CF -o "$d/t" "$root/tests/disc_serial_test.c" \
		"$root/src/wii/fileBrowser/disc_serial.c" "$root/src/wii/fileBrowser/m3u.c" \
		"$root/src/features/disc/cdimg_util.c" "$root/src/features/disc/cd_formats.c" \
		"$root/src/features/disc/cd_boot.c" "$root/src/wii/card_set.c" "$root/src/wii/fileBrowser/next_disc.c" || nobuild
	mkdir "$d/w" && "$d/t" "$d/w" "$root/tests/disc_name_samples.tsv" "$root/tests/disc_path_cases.tsv"
}

# The SYSTEM.CNF boot line and the one serial rule of the emulator and the browser (cd_boot.c).
t_cd_boot() {
	"$cc" $CF -o "$d/t" "$root/tests/cd_boot_test.c" "$root/src/features/disc/cd_boot.c" || nobuild
	"$d/t" "$root/tests/cd_boot_samples.tsv" "$root/tests/game_id_samples.tsv"
}

# The disc format table (the old lists must still be in it, .cbin, short names) and cd_path_with_ext.
t_cd_formats() {
	"$cc" $CF -o "$d/t" "$root/tests/cd_formats_test.c" "$root/src/features/disc/cd_formats.c" || nobuild
	"$d/t"
}

# The per-controller menu markers: player number, label and color of each seat.
t_focus_marks() {
	"$cc" $CF -o "$d/t" "$root/tests/focus_marks_test.c" || nobuild
	"$d/t"
}

# The in-game menu button of every controller (src/wii/gc_input/menu_open.h): a press opens once, a button held
# across the return to the game needs a release, Home counts unless a seated controller's mapping uses it.
t_menu_open() {
	"$cc" $CF -o "$d/t" "$root/tests/menu_open_test.c" || nobuild
	"$d/t"
}

# The seat arithmetic (virtual controllers 0..25 under every port type): script ports, multitap slots, LEDs, menu
# markers, the light gun's channel, against tests/seats_golden.txt: from the shipped code and from the expressions
# seats.h replaced. Every function that holds a seat number is cut out of the sources here, whole; from a function
# too big to run on the PC, the one line, as a real_* function. A line that is no longer found fails the build.
seats_src() { if [ "$1" = "$mf" ]; then echo "$mc"; else echo "$root/$1"; fi; }
seats_build() {   # seats_build DIR [FILE COPY]: build DIR/seats_test, with FILE (from the root) read from COPY
	sd=$1 mf=${2:-} mc=${3:-}
	{ f=$(seats_src src/wii/PadSSSPSX.c)
	  sed -n -e '/^static void pad_note_show(const int pad, const char \*what, const int on_screen)$/,/^}$/p' \
	         -e '/^static int script_port(int pad)$/,/^}$/p' -e '/^static int script_has(int pad)$/,/^}$/p' \
	         -e '/^static int mirror_src(int pad)$/,/^}$/p' "$f"
	  sed -n -e '/^static void UpdateState (const int pad)/,/^}$/s|^[[:space:]]*else if (\(.*\))[[:space:]]*/\* port 1, or its multitap.s slot A \*/$|static int real_fastf(int Control) { return \1; }|p' \
	         -e '/^unsigned char SSS_PortStart (/,/^}$/s/^[[:space:]]*const int base = \(.*\);$/static int real_base_start(int port) { return \1; }/p' \
	         -e '/^unsigned char SSS_PortByte (/,/^}$/s/^[[:space:]]*const int base = \(.*\);$/static int real_base_byte(int port) { return \1; }/p' "$f"
	  f=$(seats_src src/wii/PlugPAD.c)
	  sed -n -e '/^static int port1_first(void)$/,/^}$/p' -e '/^void manual_assign_controllers(void)$/,/^}$/p' -e '/^unsigned char pad_unplug\[2\];$/p' \
	         -e '/^#define PAD_UNPLUG_VBLANKS /p' -e '/^void set_port_type(int port, int type)$/,/^}$/p' \
	         -e '/^int pad_gun_chan(int wv)$/,/^}$/p' -e '/^void assign_controller(int wv, controller_t\* type, int wp){$/,/^}$/p' \
	         -e '/^int pad_menu_vc(int kind, int chan)$/,/^}$/p' \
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
	} > "$sd/seats_extract.c"
	"$cc" -std=c11 -Wall -Wextra -Werror=implicit-function-declaration -O2 -D_CRT_SECURE_NO_WARNINGS -I"$sd" \
		${mf:+-w} -o "$sd/seats_test" "$root/tests/seats_test.c"
}
t_seats() {
	seats_build "$d" || nobuild
	"$d/seats_test" "$root/tests/seats_golden.txt"; r=$?
	# Each call site changed in a copy of its file: the table has to differ (the first one is the 2026-12 audit's).
	# The mutants build and run at the same time, each in its own folder.
	n=0
	for m in 'src/wii/PadSSSPSX.c|/^static int mirror_src/,/^}$/ s/seat_base(0)/seat_base(1)/' \
	         'src/wii/PadSSSPSX.c|/^static void pad_note_show/,/^}$/ s/seat_slot(pad)/seat_port(pad)/' \
	         'src/wii/PadSSSPSX.c|/^static void UpdateState/,/^}$/ s/Control == seat_base(0)/Control == seat_base(1)/' \
	         'src/wii/PadSSSPSX.c|/^unsigned char SSS_PortStart/,/^}$/ s/seat_base(port)/seat_base(0)/' \
	         'src/wii/PadSSSPSX.c|/^unsigned char SSS_PortByte/,/^}$/ s/seat_base(port)/seat_base(1)/' \
	         'src/wii/PlugPAD.c|/^void manual_assign_controllers/,/^}$/ s/seat_is_tap(i) &&/seat_is_coop(i) \&\&/' \
	         'src/wii/PlugPAD.c|/^void set_port_type/,/^}$/ s/seat_base(port)/seat_base(0)/' \
	         'src/wii/PlugPAD.c|/^void assign_controller/,/^}$/ s/seat_led(wv)/seat_slot(wv)/' \
	         'src/wii/PlugPAD.c|/^void auto_assign_controllers/,/^}$/ s/seat_base(i) + s/seat_base(0) + s/' \
	         'src/wii/PlugPAD.c|/^void auto_assign_controllers/,/^}$/ s/s = seat_slot(v)/s = seat_port(v)/' \
	         'src/wii/PlugPAD.c|/^void auto_assign_controllers/,/^}$/ s/ + port1_first()//' \
	         'src/wii/PlugPAD.c|/^static int port1_first/,/^}$/ s/ && padType\[0\] != PADTYPE_COOP//' \
	         'src/wii/PlugPAD.c|/^void auto_assign_controllers/,/^}$/ s/padType\[seat_port(i)\]/padType[0]/' \
	         'src/features/players/players.c|/^const char \*players_official/,/^}$/ s/seat_base(0)/seat_base(1)/' \
	         'src/ui/menu/ConfigureButtonsFrame.cpp|/^static int padList/,/^}$/ s/seat_base(p) + k/seat_base(0) + k/' \
	         'src/ui/menu/ConfigureButtonsFrame.cpp|/^static int padPort/,/^}$/ s/seat_port(vc)/seat_slot(vc)/' \
	         'src/ui/menu/PlayersFrame.cpp|s/return seat_port(seat);/return seat_slot(seat);/'; do
		n=$((n + 1))
		( md="$d/m$n"; f=${m%%|*}; mkdir "$md"
		  sed "${m#*|}" "$root/$f" > "$md/src"
		  if cmp -s "$root/$f" "$md/src"; then echo "seats mutant $n ($m) changes nothing: update run.sh"; exit; fi
		  seats_build "$md" "$f" "$md/src" || { echo "seats mutant $n ($m) does not build: update run.sh"; exit; }
		  if "$md/seats_test" "$root/tests/seats_golden.txt" > "$md/out.txt"; then echo "FAIL: seats_test does not catch mutant $n: $m"; exit; fi
		  : > "$md/caught" ) > "$d/m$n.log" 2>&1 &
	done
	wait
	caught=0 i=0
	while [ $i -lt $n ]; do i=$((i + 1)); cat "$d/m$i.log"; [ -f "$d/m$i/caught" ] && caught=$((caught + 1)); done
	echo "seats mutants: $caught of $n caught"
	[ $r -eq 0 ] && [ $caught -eq $n ]
}

# The pointer hands: the built-in ones, and the Wii Menu's from its local cursor.ash (SKIPs when it is not on this
# PC; that file is Nintendo's and is never in the repository). Contact sheets go to .runs/pointers/.
t_pointer_art() {
	"$cc" $CF -I "$root/src/ui/libgui" -o "$d/t" "$root/tests/pointer_art_test.c" "$root/src/ui/libgui/PointerArt.c" || nobuild
	(cd "$root" && mkdir -p .runs/pointers/parts .runs/pointers/seats && GAME_LIBRARY="$GAME_LIBRARY" "$d/t")
}

# The next-disc lookup (the other discs of the playing game; real library names, the share's layout).
t_next_disc() {
	"$cc" $CF -o "$d/t" "$root/tests/next_disc_test.c" \
		"$root/src/wii/fileBrowser/next_disc.c" "$root/src/features/disc/cd_formats.c" || nobuild
	"$d/t"
}

# Which file of a folder an autoboot names (exact name, the sheet of a hidden data file, part of a name).
t_autoboot_match() {
	"$cc" $CF -o "$d/t" "$root/tests/autoboot_match_test.c" \
		"$root/src/wii/fileBrowser/autoboot_match.c" "$root/src/features/disc/cd_formats.c" || nobuild
	"$d/t"
}

# The .m3u playlist parser (BOM, line ends, comments, slashes, device and relative paths, limits).
t_m3u() {
	"$cc" $CF -o "$d/t" "$root/tests/m3u_test.c" "$root/src/wii/fileBrowser/m3u.c" || nobuild
	mkdir "$d/w" && "$d/t" "$d/w"
}

# cdriso.c's pure helpers: the case-blind extension check, the .cue FILE line and where its file is looked for,
# a line reader that never splits a line, 64-bit sector offsets and file sizes (G1-G6 of ROM_TEST_PLAN.md).
t_cdimg_util() {
	"$cc" $CF -o "$d/t" "$root/tests/cdimg_util_test.c" "$root/src/features/disc/cdimg_util.c" || nobuild
	mkdir "$d/w" && "$d/t" "$d/w"
}

# The same file again with a real POSIX gcc (WSL), when there is one: the Windows build above seeks with
# _fseeki64, but the Wii build seeks with fseeko/ftello (the #else branch of cdimg_util.c). This run compiles and
# runs that branch, 2.44 GiB sparse file included. On Linux, the build above is that build already.
t_cdimg_util_posix() {
	if ! command -v wsl >/dev/null 2>&1 || ! command -v cygpath >/dev/null 2>&1; then
		echo "SKIP cdimg_util POSIX (fseeko) run: no WSL (on Linux, cdimg_util is that run)"; return 0
	fi
	if ! wsl -e sh -c 'command -v gcc >/dev/null' >/dev/null 2>&1; then
		echo "SKIP cdimg_util POSIX (fseeko) run: no gcc in WSL"; return 0
	fi
	wroot=$(cygpath -m "$root")
	wsl -e sh -c "cd \"\$(wslpath -u '$wroot')\" && o=\$(mktemp -d) && gcc -std=gnu11 -Wall -Wextra -O2 -o \$o/t tests/cdimg_util_test.c src/features/disc/cdimg_util.c && \$o/t \$o; r=\$?; rm -rf \$o; exit \$r"
}

# The analog-stick maths and every controller driver's conversion (src/wii/gc_input/psx_analog.h, the code the Wii runs).
t_psx_analog() {
	lm=-lm; "$cc" -dumpmachine 2>/dev/null | grep -q msvc && lm=   # clang for Windows has math in its runtime
	"$cc" $CF -o "$d/t" "$root/tests/psx_analog_test.c" $lm || nobuild
	"$d/t"
}

# Instant Trigger's latch (src/wii/gc_input/psx_trigger.h): off = the click alone, the threshold, the hysteresis band.
t_psx_trigger() {
	"$cc" $CF -o "$d/t" "$root/tests/psx_trigger_test.c" || nobuild
	"$d/t"
}

# USB HID pads (src/wii/HidController/hid_layout.c): descriptors, reports, the automatic layout, and every shipped
# controller ini read the old way.
t_hid_layout() {
	"$cc" $CF -o "$d/t" "$root/tests/hid_layout_test.c" "$root/src/wii/HidController/hid_layout.c" || nobuild
	"$d/t" "$root"/release/sd/wiistation/controllers/[0-9A-F]*.ini
}

# The .sub read cache (sub_cache.c) against direct reads of every sector, window reads, a failed window, a fetcher ahead of the game.
t_sub_cache() {
	"$cc" $CF -I"$root/tests/host/ogc_stub" -o "$d/t" "$root/tests/sub_cache_test.c" "$root/src/features/disc/sub_cache.c" || nobuild
	"$d/t"
}

# The card-removal thread's pauses (card_watch.c): they nest, so a card save in a game does not start it again.
t_card_watch() {
	"$cc" $CF -I"$root/tests/host/ogc_stub" -I"$root/tests/host/shim" -o "$d/t" "$root/tests/card_watch_test.c" "$root/src/wii/fileBrowser/card_watch.c" || nobuild
	"$d/t"
}

# Which block of the share cache to reuse (smb_cache.h): the order of the rule, and a replay that fails on the old rule.
t_smb_cache() {
	"$cc" $CF -o "$d/t" "$root/tests/smb_cache_test.c" || nobuild
	"$d/t"
}

# The settings and chain file readers (config_parse.h): a line longer than the buffer, a comment as long as a chain wants.
t_config_parse() {
	"$cc" $CF -o "$d/t" "$root/tests/config_parse_test.c" || nobuild
	"$d/t"
}

# The Players page's recent list (src/features/players/players_recent.h).
t_players_recent() {
	"$cc" $CF -o "$d/t" "$root/tests/players_recent_test.c" || nobuild
	"$d/t"
}

# The soft GPU's dither table (src/plugins/gpu/soft/dither5.h) against the formula it replaced.
t_dither() {
	"$cc" $CF -o "$d/t" "$root/tests/dither_test.c" || nobuild
	"$d/t"
}

# The LockedCache bits beyond the live regions (src/wii/lc.h, issue #43): dropped and reported, never on.
t_lc_mask() {   # with src/wii/lc.c itself: lc_configure() and lc_report() (libogc stand-ins in tests/host/ogc_stub)
	"$cc" $CF -I"$root/tests/host/ogc_stub" -o "$d/t" "$root/tests/lc_mask_test.c" "$root/src/wii/lc.c" || nobuild
	"$d/t" "$d/lc_report.txt"
}

# The per-vblank signature's RAM hashes (src/wii/vsig_hash.c) and lc.c's lc_stream that feeds them on the Wii.
t_vsig_hash() {
	"$cc" $CF -I"$root/tests/host/ogc_stub" -o "$d/t" "$root/tests/vsig_hash_test.c" "$root/src/wii/vsig_hash.c" "$root/src/wii/lc.c" || nobuild
	"$d/t"
}

# A command queue for every Wii Remote slot on libogc 3.1.0 (src/wii/wpad_queue.c, issue #40): libogc's queue
# function, lwp_queue and the MEM2 arena are modelled in the test (which includes the source), the headers
# in tests/host/ogc_stub.
t_wpad_queue() {
	"$cc" $CF -I"$root/tests/host/ogc_stub" -o "$d/t" "$root/tests/wpad_queue_test.c" || nobuild
	"$d/t"
}

# The GTE's UNR divider (src/core/gte_divider.c).
t_gte_divider() {
	"$cc" $CF -o "$d/t" "$root/tests/gte_divider_test.c" || nobuild
	"$d/t"
}

# gte.c against a real PS1: the gte-fuzz log of the ps1-tests (PS1_TESTS), through the interpreter's transfers and
# Lightrec's. NOOP=1 (the commands not run) must fail: the harness can see a difference.
t_gte_fuzz() {
	if [ -z "$PS1_TESTS" ] || [ ! -f "$PS1_TESTS/tests.zip" ]; then
		echo "SKIP gte_fuzz: no ps1-tests tests.zip${PS1_TESTS:+ in $PS1_TESTS}${PS1_TESTS:- (PS1_TESTS not set)}"; return 0
	fi
	unzip -o -q -j "$PS1_TESTS/tests.zip" gte-fuzz/gte_valid_0xc0ffee_50.log -d "$d" || nobuild
	"$cc" -O1 -w -I"$root" -I"$root/tests/gte_ab/shim" -include "$root/tests/gte_ab/shim/gctypes.h" -o "$d/t" \
		"$root/tests/gte_fuzz/gte_fuzz.c" "$root/src/core/gte.c" "$root/src/core/gte_divider.c" || nobuild
	"$d/t" "$d/gte_valid_0xc0ffee_50.log" i > "$d/i.txt"; ri=$?
	"$d/t" "$d/gte_valid_0xc0ffee_50.log" l > "$d/l.txt"; rl=$?
	if [ $ri -ne 0 ] || [ $rl -ne 0 ]; then cat "$d/i.txt" "$d/l.txt"; else tail -1 "$d/i.txt"; tail -1 "$d/l.txt"; fi
	if NOOP=1 "$d/t" "$d/gte_valid_0xc0ffee_50.log" i > "$d/noop.txt"; then echo "FAIL: gte_fuzz passes with NOOP=1"; return 1; fi
	[ $ri -eq 0 ] && [ $rl -eq 0 ]
}

# The texture invalidation rule (src/plugins/gpu/gles/texInval.h) against the old rule, every case.
t_texinval() {
	"$cc" $CF -o "$d/t" "$root/tests/texinval_test.c" || nobuild
	"$d/t"
}

# The GPU DMA list walk every renderer uses (src/plugins/gpu/lib/gpu_list.h): ends and circles.
t_gpu_list() {
	"$cc" $CF -o "$d/t" "$root/tests/gpu_list_test.c" || nobuild
	"$d/t"
}

# Which texture writes wait for the GPU (deps/opengx/tex_epoch.h): none too few, and one per new scene.
t_tex_epoch() {
	"$cc" $CF -o "$d/t" "$root/tests/tex_epoch_test.c" || nobuild
	"$d/t"
}

# The sub-texture block tiler (deps/opengx/tile_rgb5a3.h) against the loop it replaced.
t_tile_rgb5a3() {
	"$cc" $CF -o "$d/t" "$root/tests/tile_rgb5a3_test.c" || nobuild
	"$d/t"
}

# The XA ADPCM zigzag filter (src/plugins/dfsound/xa_zigzag.h) against the reference.
t_xa_zigzag() {
	"$cc" $CF -o "$d/t" "$root/tests/xa_zigzag_test.c" || nobuild
	"$d/t"
}

# The OpenGX CLUT keys (gpuClutKey.h), and the size of the sub-texture cache entry: EXLong and
# textureSubCacheEntryS are cut out of the sources, so the test checks the real ones.
t_clut_key() {
	{ sed -n '/^typedef union EXLongTag$/,/^} EXLong;$/p' "$root/src/plugins/gpu/gles/gpuExternals.h"
	  sed -n '/^typedef struct textureSubCacheEntryTagS$/,/^} textureSubCacheEntryS;$/p' "$root/src/plugins/gpu/gles/gpuTexture.c"
	} > "$d/clut_types.h"
	grep -q '} EXLong;' "$d/clut_types.h" && grep -q '} textureSubCacheEntryS;' "$d/clut_types.h" ||
		{ echo "clut_key: EXLong or textureSubCacheEntryS not found in the sources: update run.sh"; return 2; }
	"$cc" $CF -I"$d" -o "$d/t" "$root/tests/clut_key_test.c" || nobuild
	"$d/t"
}

# The output stage's rate control (src/plugins/dfsound/resample.c, resample_set_ppm): the A/B test method cannot see
# it (gate builds pin the ratio). The same test is the only real check of resample.c (cov_gate.py says NOT PROVEN for
# any change there), so it must catch mutants of the lines that only matter at another ratio: each of these changes
# one line and the test has to FAIL on it.
t_resample() {
	"$cc" -std=c11 -Wall -Wextra -O2 -o "$d/t" "$root/tests/resample_test.c" || nobuild   # it sets _CRT_SECURE_NO_WARNINGS
	"$d/t" "$root"; r=$?
	n=0 bad=0
	for m in 's/n < max_out/n < 560/' \
	         's/int chunk = frames > CHUNK_IN ? CHUNK_IN : frames;/int chunk = frames > 527 ? 527 : frames;/' \
	         's/phase += st;/phase += SINC;/' \
	         's/st = step;/st = SINC;/'; do
		n=$((n + 1)); md="$d/m$n"; mkdir "$md"
		sed "$m" "$root/src/plugins/dfsound/resample.c" > "$md/resample_mut.c"
		if cmp -s "$root/src/plugins/dfsound/resample.c" "$md/resample_mut.c"; then echo "resample mutant $n ($m) changes nothing: update run.sh"; bad=$((bad + 1)); continue; fi
		"$cc" -std=c11 -w -O2 -I"$md" -I"$root/src/plugins/dfsound" -DRESAMPLE_SRC='"resample_mut.c"' -o "$md/t" "$root/tests/resample_test.c" || nobuild
		if "$md/t" "$root" > "$md/out.txt"; then echo "FAIL: resample_test does not catch mutant $n: $m"; bad=$((bad + 1)); else echo "resample mutant $n caught ($(tail -1 "$md/out.txt" | cut -d: -f1))"; fi
	done
	[ $r -eq 0 ] && [ $bad -eq 0 ]
}

# The Mono output's mix (src/plugins/dfsound/downmix.h), used by both sound drivers. Mutants: C's truncating divide
# (rounds odd negative sums the other way) and a 16-bit sum (wraps at full scale) must both fail the test.
t_downmix() {
	"$cc" $CF -o "$d/t" "$root/tests/downmix_test.c" || nobuild
	"$d/t"; r=$?
	n=0 bad=0
	for m in 's/(l + r) >> 1/(l + r) \/ 2/' 's/(l + r) >> 1/(short)(l + r) >> 1/'; do
		n=$((n + 1)); md="$d/m$n"; mkdir "$md"
		sed "$m" "$root/src/plugins/dfsound/downmix.h" > "$md/downmix_mut.h"
		if cmp -s "$root/src/plugins/dfsound/downmix.h" "$md/downmix_mut.h"; then echo "downmix mutant $n ($m) changes nothing: update run.sh"; bad=$((bad + 1)); continue; fi
		"$cc" -std=c11 -w -O2 -I"$md" -DDOWNMIX_H='"downmix_mut.h"' -o "$md/t" "$root/tests/downmix_test.c" || nobuild
		if "$md/t" > "$md/out.txt"; then echo "FAIL: downmix_test does not catch mutant $n: $m"; bad=$((bad + 1)); else echo "downmix mutant $n caught"; fi
	done
	[ $r -eq 0 ] && [ $bad -eq 0 ]
}

# Centered labels: the ink of every label lands within 1 px of the centre it is given (needs Pillow).
t_menu_text_center() {
	[ -n "$pyt" ] || { echo "SKIP menu_text_center: no python 3.8+ on PATH"; return 0; }
	"$pyt" -c "import PIL" 2>/dev/null || { echo "SKIP menu_text_center: no Pillow (pip install pillow)"; return 0; }
	"$pyt" "$root/tests/menu_text_center.py" --scales 1.0,0.75,0.5 > "$d/center.txt"; crc=$?
	tail -1 "$d/center.txt"
	echo "0 checks failed: menu_text_center exit $crc" | grep -q "^0 checks failed: .* exit 0$"
}

# The PC's port of the serial rule (scripts/disc_serial.py): the same SYSTEM.CNF and name samples as the C tests above,
# then every image layout and format, real deflate included; under both text encodings of the interpreter (names and
# sheets are read as bytes, so the answer must not depend on it).
t_disc_serial_py() {
	[ -n "$pyt" ] || { echo "SKIP disc_serial_py: no python 3.8+ on PATH"; return 0; }
	r=0
	"$pyt" "$root/tests/disc_serial_py_test.py" || r=1
	PYTHONUTF8=0 "$pyt" "$root/tests/disc_serial_py_test.py" > "$d/py_utf8_0.txt" || { cat "$d/py_utf8_0.txt"; r=1; }
	PYTHONUTF8=1 "$pyt" "$root/tests/disc_serial_py_test.py" > "$d/py_utf8_1.txt" || { cat "$d/py_utf8_1.txt"; r=1; }
	"$pyt" "$root/tests/disc_serial_test.py" > "$d/ds.txt" 2>&1 || { cat "$d/ds.txt"; echo "FAIL: tests/disc_serial_test.py"; r=1; }
	return $r
}

# release/sd has every folder the sources name under sd:/wiistation/ (a folder added without a .keep fails here),
# no file the Wii writes, and no .keep that would reach a card.
t_release_skeleton() {
	[ -n "$pyt" ] || { echo "SKIP release_skeleton: no python 3.8+ on PATH"; return 0; }
	if "$pyt" -I "$root/tests/release_skeleton_test.py" > "$d/skeleton.txt" 2>&1; then
		echo "release_skeleton: 0 failed"
	else
		cat "$d/skeleton.txt"; echo "FAIL: tests/release_skeleton_test.py"; return 1
	fi
}

# The explorer's PBP/CBN readers (disc_serial.c) against the emulator's (cdriso.c, copied out by cdriso_extract.py)
# on the same images: small generated ones, and the library's real .pbp/.cbn when it is on this PC.
t_container_ab() {
	[ -n "$pyt" ] || { echo "SKIP container_ab: no python 3.8+ on PATH"; return 0; }
	games="$GAME_LIBRARY/games"
	if [ -n "$GAME_LIBRARY" ] && [ -d "$games/Formats" ]; then set -- "$games"
	else echo "SKIP container_ab on the library's images: no ${GAME_LIBRARY:+$games/}Formats${GAME_LIBRARY:- (GAME_LIBRARY not set)}"; set --; fi
	z="$root/deps/libchdr/deps/zlib-1.3.1"
	mkdir "$d/zlib" "$d/cab"
	for c in inflate inftrees inffast adler32 crc32 zutil; do
		"$cc" -std=gnu11 -w -O2 -D_CRT_SECURE_NO_WARNINGS -I"$z" -c "$z/$c.c" -o "$d/zlib/$c.o" &
	done
	"$pyt" "$root/tests/cdriso_extract.py" "$root/src/core/cdriso.c" "$d/cdriso_containers.c" || { wait; return 2; }
	"$pyt" "$root/tests/container_ab_fixtures.py" "$d/cab" "$@" || { wait; return 2; }
	wait
	"$cc" -std=gnu11 -Wall -Wextra -Wno-sign-compare -Wno-unused-parameter -O2 -D_CRT_SECURE_NO_WARNINGS \
		-I"$root/src/features/disc" -I"$z" -o "$d/t" \
		"$root/tests/container_ab_test.c" "$d/cdriso_containers.c" \
		"$root/src/wii/fileBrowser/m3u.c" "$root/src/features/disc/cdimg_util.c" "$root/src/features/disc/cd_formats.c" \
		"$root/src/features/disc/cd_boot.c" "$d"/zlib/inflate.o "$d"/zlib/inftrees.o "$d"/zlib/inffast.o \
		"$d"/zlib/adler32.o "$d"/zlib/crc32.o "$d"/zlib/zutil.o || nobuild
	"$d/t" "$d/cab/list.tsv" > "$d/cab.txt"; crc=$?
	grep -v "^same " "$d/cab.txt"
	return $crc
}

# The cheat engine and the DuckStation .cht reader (src/features/cheats): every code type on a fake RAM, a fixture
# file, the enabled list; with CHTDB (a duckstation/chtdb checkout) every file of it is indexed and parsed.
t_cheats() {
	"$cc" $CF -o "$d/t" "$root/tests/cheats/cheats_test.c" \
		"$root/src/features/cheats/cheats.c" "$root/src/features/cheats/cheats_cht.c" || nobuild
	mkdir "$d/w"
	if [ -n "$CHTDB" ] && [ -d "$CHTDB/cheats" ]; then
		find "$CHTDB/cheats" "$CHTDB/patches" -name '*.cht' 2>/dev/null | sort > "$d/cht.txt"
		"$d/t" "$root/tests/cheats/fixtures" "$d/w" "$d/cht.txt"
	else
		"$d/t" "$root/tests/cheats/fixtures" "$d/w"
	fi
}

SUITES="text_fit wide_text menu_engine menu_pages menu_colors explorer_info recent_list ws_file bios_pick mcd_io card_file mcd_writer ws_paths button_files cover_index
disc_serial cd_boot cd_formats focus_marks menu_open seats pointer_art next_disc autoboot_match m3u cdimg_util cdimg_util_posix psx_analog
psx_trigger hid_layout sub_cache card_watch smb_cache config_parse players_recent dither lc_mask vsig_hash wpad_queue gte_divider gte_fuzz texinval gpu_list tex_epoch tile_rgb5a3 xa_zigzag
clut_key cover_art shot_pack resample downmix menu_text_center disc_serial_py release_skeleton container_ab cheats"
[ $# -gt 0 ] && SUITES="$*"

ms() { echo $(( $(date +%s%N) / 1000000 )); }
nobuild() { : > "$scratch/$suite.nobuild"; exit 2; }   # in a suite (its own subshell): the build failed
run_one() {   # run_one NAME: the suite in its folder; NAME.log gets the output, NAME.rc "status milliseconds"
	d="$scratch/$1"; mkdir "$d"; t0=$(ms)
	( suite=$1; "t_$1" ) > "$d.log" 2>&1
	echo "$? $(( $(ms) - t0 ))" > "$d.rc"
}
start=$(ms)
for s in $SUITES; do
	command -v "t_$s" >/dev/null 2>&1 || { echo "no suite $s (SUITES in $0)"; exit 2; }
	if [ "${JOBS:-}" = 1 ]; then run_one "$s"; else run_one "$s" & fi
done
wait

n=0 failed="" built=1 slow=0 slowest=
for s in $SUITES; do cat "$scratch/$s.log"; done
echo "----"
for s in $SUITES; do
	n=$((n + 1)); read -r st took < "$scratch/$s.rc"
	[ "$took" -gt $slow ] && slow=$took slowest=$s
	case $st in
		0) ;;
		*) if [ -f "$scratch/$s.nobuild" ]; then failed="$failed $s"; built=0; echo "BUILD FAILED: $s"; continue; fi
		   failed="$failed $s"; echo "FAILED: $s (exit $st, ${took} ms)" ;;
	esac
done
grep -h '^SKIP' "$scratch"/*.log | sort -u
nf=$(echo $failed | wc -w)
awk -v p=$((n - nf)) -v n=$n -v t=$(( $(ms) - start )) -v s="$slowest" -v st=$slow \
	'BEGIN { printf "host tests: %d of %d suites passed (%.1f s; slowest %s %.1f s)\n", p, n, t / 1000, s, st / 1000 }'
[ $built -eq 1 ] || exit 2
[ -z "$failed" ]
