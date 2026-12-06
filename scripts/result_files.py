"""The files a WiiStation run leaves in sd:/wiistation/, and which tool takes each one: one table, so a new file is
added in one place (it used to be six hand-kept lists that drifted apart).

Tags (a row's second field):
  sd     sdimage_collect.py takes it from a Dolphin run's SD image (dolphin_run.sh's collect step)
  lab    wii_lab.py asks the Wii for it after a lab run (RESULTS; this order: perf.log first)
  fail   wii_lab.py fetches it after a run that failed or hung (small files only)
  bench  the frozen bench scripts (bench_achievement_games.py, bench_gameplay.py) back it up, collect it and
         restore it
  clean  wii_clean.py deletes it from the bench Wii's card
  play   the play build (PERF_PLAY) writes it in debuglogs/ (WS_DEBUG_DIR, src/wii/ws_paths.h), not at the root
  kept   the play build keeps it across boots, so a run does not empty it
Numbered series (vtl_01.bin ...) are in SERIES. Standard library only: the bench bundles copy this file.
"""
import re

RESULT_FILES = [   # (name, tags): in the order wii_lab.py asks for them
    ("perf.log", "sd lab fail bench clean"),
    ("menu.log", "lab clean"),
    ("menu_crumb.log", "lab fail clean"),
    ("vramio.log", "sd lab bench clean play"),
    ("ptrace.log", "sd lab bench clean play"),
    ("atrace.log", "sd lab bench clean play"),
    ("lab.log", "lab fail clean"),
    ("tty.log", "sd lab fail bench clean play"),
    ("dvd.log", "lab fail clean play kept"),
    ("hb.log", "lab fail bench clean play kept"),
    ("xfb.bin", "sd lab clean"),        # a "dump <vblank>": the TV picture and VRAM then
    ("vram.bin", "sd lab clean play"),
    ("players.ini", "sd"),              # the seats the Players menu wrote when it closed
    ("usbpad.log", "sd"),               # the USB Pad Test page's log (scripts/usbpad_read.py)
    ("padtrace.csv", "sd bench clean play"),
    ("pcring.log", "sd clean"),         # the interpreter's PC ring (psxinterpreter.c)
    ("emu.log", "bench clean"),
    ("crumb.log", "bench"),             # perf_prof.c's breadcrumbs ("crumbs" in an input script)
    ("smbtrace.log", "clean"),
    ("quit.log", "clean"),
    # run inputs and stale files
    ("autoboot.txt", "bench clean"),
    ("autoboot.txt.disabled", "clean"),
    ("autoinput.txt", "clean"),
    ("crashtest.txt", "clean"),
    ("hangtest.txt", "clean"),
    ("settingsRX2022.cfg", "clean"),
]

# (prefix, last number, misses that end it, tags): PREFIX_01.bin ... PREFIX_<last>.bin, one per chained game
SERIES = [
    ("vtl", 64, 1, "sd bench clean"),    # per-vblank timelines (scripts/vtl_view.py)
    ("vsig", 64, 1, "sd bench clean"),   # per-vblank guest signatures (scripts/vsig_cmp.py)
    ("frm", 64, 1, "sd"),                # presented frames (gate and cov builds; scripts/abcmp.py)
    ("cov", 64, 3, "sd"),                # block coverage (PROBES=cov; a game that failed to load leaves a gap)
    ("aq", 64, 1, "sd clean"),           # the output driver's requests (scripts/aq_cmp.py)
    ("xfb", 99, 1, "sd clean"),          # "xfb <vblank>" TV pictures (scripts/xfb2png.py)
    ("hprof", 16, 1, "sd clean"),        # sampling profiles (PROBES=hprof; scripts/hprof_view.py)
    ("vram", 64, 1, "sd bench clean"),   # per-game VRAM snapshots (PadTest DX matrix, perf_prof.c)
]

# The play build's debuglogs/ also holds the numbered and tagged dumps: these patterns besides the "play" names
PLAY_PATTERNS = [r"xfb.*\.bin", r"vram_[gd].*\.bin", r"vtl_\d\d\.bin", r"vsig_\d\d\.bin"]


def names(tag):
    """The single files with TAG, in table order."""
    return [n for n, tags in RESULT_FILES if tag in tags.split()]


def series(tag):
    """[(prefix, last, misses)] of the numbered series with TAG."""
    return [(p, last, miss) for p, last, miss, tags in SERIES if tag in tags.split()]


def bench_names(games):
    """What a frozen bench script backs up, collects and restores for a chain of GAMES games."""
    return names("bench") + [f"{p}_{i:02d}.bin" for p, _, _ in series("bench") for i in range(1, games + 1)]


PLAY_DEBUG_FILE =re.compile("(?:%s)" % "|".join([re.escape(n) for n in names("play")] + PLAY_PATTERNS))   # fullmatch
PLAY_KEPT = tuple("debuglogs/" + n for n in names("kept"))
