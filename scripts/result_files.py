"""The files a WiiStation run leaves in sd:/wiistation/, and which tool takes each one: one table, so a new file is
added in one place (it used to be six hand-kept lists that drifted apart).

Tags (a row's second field):
  sd     sdimage_collect.py takes it from a Dolphin run's SD image (dolphin_run.sh's collect step)
  lab    wii_lab.py asks the Wii for it after a lab run (RESULTS; this order: perf.log first)
  fail   wii_lab.py fetches it after a run that failed or hung (small files only)
  bench  the frozen bench scripts (bench_achievement_games.py, bench_gameplay.py) back it up, collect it and
         restore it
  clean  wii_clean.py deletes it from the bench Wii's card
  play   the play build (PERF_PLAY) writes it in debuglogs/ (WS_DEBUG_DIR, src/wii/ws_paths.h), not at the root;
         hb.log there is hb_<boot>.log, one per boot (DATED_LOG below): a lab run's WANT debuglogs/hb.log gets
         this boot's (src/wii/play_log.c play_lab_file)
  kept   the play build keeps it across boots, so a run does not empty it
Numbered series (vtl_01.bin ...) are in SERIES. Standard library only: the bench bundles copy this file.

Order: names(tag) and series(tag) give table order, except for a tag written TAG:N, which gives the order of the
N (give every row of such a tag an N). The tools work through their lists one file at a time, so the order is
behavior: the bench scripts restore autoboot.txt FIRST (bench:1: if a later restore fails and raises, the bench
chain must not stay on the card for the next HBC start), and wii_lab.py fetches the small hb.log first from a Wii
that just failed (fail:1). tests/result_files_test.py pins every list.
"""
import re

RESULT_FILES = [   # (name, tags): in the order wii_lab.py asks for them (lab)
    ("perf.log", "sd:1 lab fail:5 bench:2 clean"),
    ("menu.log", "lab clean"),
    ("menu_crumb.log", "lab fail:6 clean"),
    ("vramio.log", "sd:4 lab bench:7 clean play"),
    ("ptrace.log", "sd:2 lab bench:5 clean play"),
    ("atrace.log", "sd:8 lab bench:6 clean play"),
    ("lab.log", "lab fail:3 clean"),
    ("tty.log", "sd:7 lab fail:4 bench:3 clean play"),
    ("dvd.log", "lab fail:2 clean play kept"),
    ("hb.log", "lab fail:1 bench:10 clean play kept"),
    ("play.log", "play kept"),          # the play build's results, its perf.log; there play_<boot>.log, as hb.log
    ("xfb.bin", "sd:9 lab clean"),      # a "dump <vblank>": the TV picture and VRAM then
    ("vram.bin", "sd:11 lab clean play"),
    ("explorer_time.log", "lab clean"), # a -DEXPLORER_TIMING build's explorer and cover times (FileBrowserFrame.cpp)
    ("players.ini", "sd:3"),            # the seats the Players menu wrote when it closed
    ("usbpad.log", "sd:5"),             # the USB Pad Test page's log (scripts/usbpad_read.py)
    ("padtrace.csv", "sd:6 bench:8 clean play"),
    ("pcring.log", "sd:10 clean"),      # the interpreter's PC ring (psxinterpreter.c)
    ("emu.log", "bench:4 clean"),
    ("crumb.log", "bench:9 clean play"),   # perf_prof.c's breadcrumbs ("crumbs" in an input script)
    ("smbtrace.log", "clean"),
    ("quit.log", "clean"),
    # run inputs and stale files
    ("autoboot.txt", "bench:1 clean"),  # bench:1: restored before anything else (see Order above)
    ("autoboot.txt.disabled", "clean"),
    ("autoinput.txt", "clean"),
    ("crashtest.txt", "clean"),
    ("hangtest.txt", "clean"),
    ("settingsRX2022.cfg", "clean"),
]

# (prefix, last number, misses that end it, tags): PREFIX_01.bin ... PREFIX_<last>.bin, one per chained game
SERIES = [
    ("vtl", 64, 1, "sd bench:2 clean"),  # per-vblank timelines (scripts/vtl_view.py)
    ("vsig", 64, 1, "sd bench:3 clean"), # per-vblank guest signatures (scripts/vsig_cmp.py)
    ("frm", 64, 1, "sd"),                # presented frames (gate and cov builds; scripts/abcmp.py)
    ("cov", 64, 3, "sd"),                # block coverage (PROBES=cov; a game that failed to load leaves a gap)
    ("aq", 64, 1, "sd clean"),           # the output driver's requests (scripts/aq_cmp.py)
    ("cds", 64, 1, "sd clean"),          # every CD sector a game got, hashed (scripts/cds_cmp.py)
    ("xfb", 99, 1, "sd clean"),          # "xfb <vblank>" TV pictures (scripts/xfb2png.py)
    ("hprof", 16, 1, "sd clean"),        # sampling profiles (PROBES=hprof; scripts/hprof_view.py)
    ("vram", 64, 1, "sd bench:1 clean"), # per-game VRAM snapshots (PadTest DX matrix, perf_prof.c)
]

# The play build's debuglogs/ also holds the numbered and tagged dumps: these patterns besides the "play" names
PLAY_PATTERNS = [r"xfb.*\.bin", r"vram_[gd].*\.bin", r"vtl_\d\d\.bin", r"vsig_\d\d\.bin"]


def _rank(tags, tag):
    """None when TAGS lacks TAG; else its N of TAG:N, 0 for a plain TAG."""
    for t in tags.split():
        name, _, n = t.partition(":")
        if name == tag:
            return int(n) if n else 0
    return None


def _ordered(rows, tag):
    """The rows (key, tags) with TAG: by their TAG:N, table order between equal ones (see Order)."""
    hits = [(_rank(tags, tag), i, key) for i, (key, tags) in enumerate(rows) if _rank(tags, tag) is not None]
    return [key for _, _, key in sorted(hits)]


def names(tag):
    """The single files with TAG (see Order)."""
    return _ordered(RESULT_FILES, tag)


def series(tag):
    """[(prefix, last, misses)] of the numbered series with TAG (see Order)."""
    return _ordered([((p, last, miss), tags) for p, last, miss, tags in SERIES], tag)


def bench_names(games):
    """What a frozen bench script backs up, collects and restores for a chain of GAMES games."""
    return names("bench") + [f"{p}_{i:02d}.bin" for p, _, _ in series("bench") for i in range(1, games + 1)]


# The play build's text logs: one per boot and kind, named by the boot (src/wii/play_log.c): play_20261217-101500.log,
# its next parts play_20261217-101500_2.log ...; with no clock on the Wii play_boot000001.log. hb_<same>.log alike.
DATED_LOG = re.compile(r"(play|hb)_(\d{8}-\d{6}|boot\d+)(?:_(\d+))?\.log")   # fullmatch


def dated_logs(names, kind):
    """The play build's KIND ('play' or 'hb') logs among NAMES (file names), by boot, oldest first:
    [(stamp, [part names in order])]. Dated boots come before clockless ones (play_boot<N>), as on the Wii."""
    boots = {}
    for n in names:
        m = DATED_LOG.fullmatch(n)
        if m and m.group(1) == kind:
            boots.setdefault(m.group(2), []).append((int(m.group(3) or 1), n))
    key = lambda s: (1, int(s[4:])) if s.startswith("boot") else (0, s)
    return [(s, [n for _, n in sorted(boots[s])]) for s in sorted(boots, key=key)]


PLAY_DEBUG_FILE =re.compile("(?:%s)" % "|".join([re.escape(n) for n in names("play")] + PLAY_PATTERNS))   # fullmatch
DEBUGLOGS = "debuglogs"   # the play build's folder under sd:/wiistation (WS_DEBUGLOGS, src/wii/ws_paths.h)
PLAY_KEPT = tuple(f"{DEBUGLOGS}/{n}" for n in names("kept"))
