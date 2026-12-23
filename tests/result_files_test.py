"""Host test of the one result-file table (scripts/result_files.py): python tests/result_files_test.py

Every list derived from it is pinned here, members AND order, as the hand-kept lists were before the table
(develop be9e054e). The order is behavior: the bench scripts restore one file at a time and raise on the first
failure, so autoboot.txt goes first (a bench chain left on the card runs at the next HBC start); wii_lab.py fetches
the small hb.log first from a Wii that just failed. A change here must be a deliberate one.
Also pinned: what wii_clean.py deletes from a card listing (doomed()), and which files the play build keeps in
debuglogs/."""
import os
import pathlib
import sys
import unittest

REPO = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import result_files  # noqa: E402
import sdimage_collect  # noqa: E402
import wii_clean  # noqa: E402
import wii_lab  # noqa: E402

BENCH = ["autoboot.txt", "perf.log", "tty.log", "emu.log", "ptrace.log", "atrace.log", "vramio.log", "padtrace.csv",
         "crumb.log", "hb.log"]


class Lists(unittest.TestCase):
    def test_wii_lab(self):
        self.assertEqual(wii_lab.RESULTS, ["perf.log", "menu.log", "menu_crumb.log", "vramio.log", "ptrace.log", "atrace.log",
                                           "lab.log", "tty.log", "dvd.log", "hb.log", "xfb.bin", "vram.bin",
                                           "explorer_time.log"])
        self.assertEqual(wii_lab.AFTER_FAILURE, ["hb.log", "dvd.log", "lab.log", "tty.log", "perf.log", "menu_crumb.log"])
        self.assertEqual(set(wii_lab.PLAY_KEPT), {"debuglogs/hb.log", "debuglogs/dvd.log", "debuglogs/play.log"})

    def test_bench(self):
        self.assertEqual(result_files.bench_names(1), BENCH + ["vram_01.bin", "vtl_01.bin", "vsig_01.bin"])
        self.assertEqual(result_files.bench_names(13),
                         BENCH + [f"{k}_{i:02d}.bin" for k in ("vram", "vtl", "vsig") for i in range(1, 14)])
        self.assertEqual(result_files.bench_names(13)[0], "autoboot.txt")

    def test_sdimage_collect(self):
        self.assertEqual(sdimage_collect.SINGLE, ["perf.log", "ptrace.log", "players.ini", "vramio.log", "usbpad.log",
                                                  "padtrace.csv", "tty.log", "atrace.log", "xfb.bin", "pcring.log", "vram.bin"])
        self.assertEqual(sdimage_collect.SERIES, [("vtl", 64, 1), ("vsig", 64, 1), ("frm", 64, 1), ("cov", 64, 3), ("aq", 64, 1), ("cds", 64, 1),
                                                  ("xfb", 99, 1), ("hprof", 16, 1), ("vram", 64, 1)])

    def test_wii_clean_lists(self):
        self.assertEqual(sorted(wii_clean.LOGS), sorted(["perf.log", "hb.log", "dvd.log", "tty.log", "lab.log", "atrace.log",
                                                         "ptrace.log", "vramio.log", "menu.log", "menu_crumb.log", "pcring.log",
                                                         "emu.log", "crumb.log", "smbtrace.log", "padtrace.csv", "quit.log",
                                                         "explorer_time.log"]))
        self.assertEqual(sorted(wii_clean.DUMPS), sorted(["vram_*.bin", "vsig_*.bin", "vtl_*.bin", "hprof_*.bin", "aq_*.bin",
                                                          "cds_*.bin", "xfb_*.bin"]))

    def test_ranked_tags_rank_every_row(self):
        """A tag written TAG:N somewhere has an N on every row (a plain one would sort first)."""
        for rows in (result_files.RESULT_FILES, [(p, tags) for p, _, _, tags in result_files.SERIES]):
            tags = [t for _, ts in rows for t in ts.split()]
            for ranked in {t.split(":")[0] for t in tags if ":" in t}:
                self.assertNotIn(ranked, tags, ranked)


# a card listing: everything a run leaves, what must stay, and look-alikes
CARD = ["perf.log", "menu.log", "menu_crumb.log", "vramio.log", "ptrace.log", "atrace.log", "lab.log", "tty.log", "dvd.log",
        "hb.log", "xfb.bin", "vram.bin", "players.ini", "usbpad.log", "padtrace.csv", "pcring.log", "emu.log", "crumb.log",
        "smbtrace.log", "quit.log", "autoboot.txt", "autoboot.txt.disabled", "autoinput.txt", "crashtest.txt", "hangtest.txt",
        "settingsRX2022.cfg", "settings.ini", "lab_settings.ini", "play.log", "x.log", "foo.csv", "none.txt", "state.bin",
        "vram_01.bin", "vram_g01.bin", "vram_d1.bin", "vtl_01.bin", "vtl_99.bin", "vsig_01.bin", "aq_01.bin", "hprof_01.bin",
        "xfb_01.bin", "xfb_g02.bin", "frm_01.bin", "cov_01.bin", "xfb.bin.bak", "vram.bin.old", "hb.log.1",
        "debuglogs", "debuglogs/hb.log", "debuglogs/dvd.log", "debuglogs/vram_01.bin", "debuglogs/xfb_01.bin"]
DOOMED = ["aq_01.bin", "atrace.log", "autoboot.txt", "autoboot.txt.disabled", "autoinput.txt", "crashtest.txt", "crumb.log", "dvd.log",
          "emu.log", "hangtest.txt", "hb.log", "hprof_01.bin", "lab.log", "menu.log", "menu_crumb.log", "none.txt",
          "padtrace.csv", "pcring.log", "perf.log", "ptrace.log", "quit.log", "settingsRX2022.cfg", "smbtrace.log", "tty.log",
          "vram.bin", "vram_01.bin", "vram_d1.bin", "vram_g01.bin", "vramio.log", "vsig_01.bin", "vtl_01.bin", "vtl_99.bin",
          "xfb.bin", "xfb_01.bin", "xfb_g02.bin"]


class Clean(unittest.TestCase):
    def test_doomed(self):
        self.assertTrue((REPO / "scripts/autoinput/none.txt").is_file())   # an input-script copy: deleted
        self.assertEqual(wii_clean.doomed({n: 1 for n in CARD}), DOOMED)

    def test_doomed_debuglogs(self):
        """The play build's debuglogs/ (issue #2): the same run files go; what it keeps across boots stays."""
        dbg = ["play.log", "play_old.log", "hb.log", "hb_old.log", "dvd.log", "vtl_20261019-153000.bin", "crumb.log",
               "tty.log", "ptrace.log", "vtl_01.bin", "vsig_01.bin", "vram_g01.bin", "xfb_01.bin", "x.log"]
        self.assertEqual(wii_clean.doomed_debuglogs({n: 1 for n in dbg}),
                         ["crumb.log", "ptrace.log", "tty.log", "vram_g01.bin", "vsig_01.bin", "vtl_01.bin", "xfb_01.bin"])


class PlayBuild(unittest.TestCase):
    def test_debug_files(self):
        play = [n for n in CARD if wii_lab.PLAY_DEBUG_FILE.fullmatch(n)]
        self.assertEqual(play, ["vramio.log", "ptrace.log", "atrace.log", "tty.log", "dvd.log", "hb.log", "xfb.bin", "vram.bin",
                                "padtrace.csv", "crumb.log", "play.log", "vram_g01.bin", "vram_d1.bin", "vtl_01.bin", "vtl_99.bin", "vsig_01.bin",
                                "xfb_01.bin", "xfb_g02.bin"])


if __name__ == "__main__":
    os.chdir(REPO)
    unittest.main()
