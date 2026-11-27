"""Chain `#expect` lines (scripts/run_verdict.py expectations): a verdict fails on a perf.log that lacks what a step
expects, and passes on one that has it. Run: python3 tests/run_verdict_expect_test.py"""
import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
SPEC = importlib.util.spec_from_file_location("run_verdict", SCRIPTS / "run_verdict.py")
rv = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(rv)

CHAIN = """CHAIN
# a comment
#expect discprompt: swap to Disc \\d ok
#expect !FAILED
6000 in.txt Set=1
sd:/wiistation/isos/A
A.cue
6000 in.txt
sd:/wiistation/isos/B
B.cue
#expect discwatch: windows=[1-9]\\d* armed=\\d+ requests=0
3000 in.txt
sd:/wiistation/isos/C
C.cue
"""


def end(n, total=3):
    return "=== chain %d/%d end vblanks=100 at=2026-11-19T10:00:00 rom=x ===" % (n, total)


def verdict(perf, chain=CHAIN):
    with tempfile.TemporaryDirectory() as d:
        Path(d, "chain.txt").write_text(chain, newline="\n")
        if perf is not None:
            Path(d, "perf.log").write_text("\n".join(perf) + "\n", newline="\n")
        return rv.expectations(d)


GOOD = ["discprompt: swap to Disc 3 ok", end(1), "no expectations here", end(2),
        "discwatch: windows=12 armed=0 requests=0", end(3)]


class Expect(unittest.TestCase):
    def test_all_met(self):
        self.assertEqual(verdict(GOOD), [])

    def test_missing_line_names_game_and_regex(self):
        bad = ["discprompt: kept Disc 1", end(1)] + GOOD[2:]
        r = verdict(bad)
        self.assertEqual(len(r), 1)
        self.assertIn("game 1", r[0])
        self.assertIn("lacks", r[0])

    def test_forbidden_line_found(self):
        bad = ["discprompt: swap to Disc 2 ok", "discprompt: swap to Disc 3 FAILED", end(1)] + GOOD[2:]
        self.assertEqual([("game 1" in x and "has" in x) for x in verdict(bad)], [True])

    def test_lines_belong_to_their_own_game(self):
        # game 3's expectation is met only by a line in game 2's part: not enough
        bad = GOOD[:3] + ["discwatch: windows=12 armed=0 requests=0", end(2), end(3)]
        r = verdict(bad)
        self.assertEqual(len(r), 1)
        self.assertIn("game 3", r[0])

    def test_request_raised_fails(self):
        bad = GOOD[:4] + ["discwatch: windows=12 armed=4 requests=1", end(3)]
        self.assertEqual(len(verdict(bad)), 1)

    def test_unfinished_game_cannot_be_checked(self):
        r = verdict(GOOD[:3])
        self.assertEqual(len(r), 1)
        self.assertIn("game 3 did not finish", r[0])

    def test_no_perf_log(self):
        self.assertEqual(len(verdict(None)), 3)

    def test_chain_without_expectations(self):
        self.assertEqual(verdict(None, "CHAIN\n6000 in.txt\nsd:/a\nA.cue\n"), [])


MISSING = """CHAIN
#expect Missing track file
300
sd:/wiistation/isos/MissingTrack
padtest.cue
300
sd:/wiistation/isos/Tests/PadTest
padtest.cue
"""


def failed_load_run(tty):
    """a run of MISSING: game 1 failed to load (end vblanks=0), game 2 ran"""
    d = tempfile.mkdtemp()
    Path(d, "chain.txt").write_text(MISSING, newline="\n")
    Path(d, "perf.log").write_text("=== chain 1/2 end vblanks=0 at=2026-11-20T20:11:21 rom=padtest.cue ===\n"
                                   "wall: 5\n=== chain 2/2 end vblanks=300 at=2026-11-20T20:11:28 rom=padtest.cue ===\n",
                                   newline="\n")
    if tty is not None:
        Path(d, "tty.log").write_text(tty, newline="\n")
    return d


class SkippedMessage(unittest.TestCase):
    MSG = "message (chain 1, not shown): Missing track file: padtest (Track 1).bin Searched in: sd:/x/\n"

    def test_message_in_tty_log_meets_the_expectation(self):
        d = failed_load_run(self.MSG)
        self.assertEqual(rv.expectations(d), [])
        self.assertEqual(rv.expected_load_failures(d), {1})

    def test_no_message_fails_and_the_missing_block_stays_a_fault(self):
        d = failed_load_run("could not open: x\n")
        self.assertEqual(len(rv.expectations(d)), 1)
        self.assertEqual(rv.expected_load_failures(d), set())

    def test_another_games_message_does_not_count(self):
        d = failed_load_run(self.MSG.replace("chain 1", "chain 2"))
        self.assertEqual(len(rv.expectations(d)), 1)


SET = """CHAIN
#expect Achievements: loaded \\d+ for SLUS00506\\b
300
sd:/a
A.cue
#expect Missing track file
300
sd:/b
B.cue
#expect Achievements: loaded \\d+ for SCUS94227\\b
#expect !Achievements: loaded \\d+ for SLUS00506
300
sd:/c
C.cue
"""


class SetLine(unittest.TestCase):
    """"Achievements: loaded N for ID" is in tty.log only: it belongs to the game counted by "Loaded CD Image:"
    lines, a skipped message naming its own game."""

    def run_of(self, tty):
        d = tempfile.mkdtemp()
        Path(d, "chain.txt").write_text(SET, newline="\n")
        Path(d, "perf.log").write_text(
            "=== chain 1/3 end vblanks=300 at=2026-11-20T20:11:21 rom=a ===\n"
            "=== chain 2/3 end vblanks=0 at=2026-11-20T20:11:22 rom=b ===\n"
            "=== chain 3/3 end vblanks=300 at=2026-11-20T20:11:28 rom=c ===\n", newline="\n")
        Path(d, "tty.log").write_text(tty, newline="\n")
        return rv.expectations(d)

    GOOD = ("Loaded CD Image: a\nAchievements: loaded 1 for SLUS00506 (0 earned)\n"
            "message (chain 2, not shown): Missing track file: b.cbn\n"
            "Loaded CD Image: c\nAchievements: loaded 4 for SCUS94227 (0 earned)\n")

    def test_each_game_gets_its_own_set_line(self):
        self.assertEqual(self.run_of(self.GOOD), [])

    def test_wrong_set_fails(self):
        r = self.run_of(self.GOOD.replace("SCUS94227", "SCUS99999"))
        self.assertEqual(len(r), 1)
        self.assertIn("game 3", r[0])

    def test_set_of_another_game_is_a_forbidden_line_found(self):
        r = self.run_of(self.GOOD.replace("SCUS94227", "SLUS00506"))
        self.assertEqual(sorted(x[:12] for x in r), ["chain game 3"] * 2)

    def test_no_set_line_fails(self):
        r = self.run_of(self.GOOD.replace("Achievements: loaded 1 for SLUS00506 (0 earned)\n", ""))
        self.assertEqual([x[:12] for x in r], ["chain game 1"])


def menu_verdict(script, report):
    with tempfile.TemporaryDirectory() as d:
        Path(d, "autoinput.txt").write_text(script, newline="\n")
        return rv.menu_expectations(d, report)


class MenuExpect(unittest.TestCase):
    WALK = "#expect share_rc=-114\\b\nmenupage 71\nmenukeys 150 B\n"
    REPORT = "menu walk: ok=1 pages=1 last_page=71 keys=1 frames=252 end=script end"

    def test_cancel_reported(self):
        self.assertEqual(menu_verdict(self.WALK, self.REPORT + " share_rc=-114"), [])

    def test_timeout_or_open_is_not_a_cancel(self):
        for rc in ("-113", "0", "-1140"):   # the share did not answer, mounted, a different code
            self.assertEqual(len(menu_verdict(self.WALK, self.REPORT + " share_rc=" + rc)), 1)

    def test_report_without_the_page_71_field(self):
        self.assertEqual(len(menu_verdict(self.WALK, self.REPORT)), 1)

    def test_no_script_no_expectations(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(rv.menu_expectations(d, self.REPORT), [])


class RunExpect(unittest.TestCase):
    """A single run: the input script's `#expect` lines against perf.log (the state_box.txt check)."""
    SCRIPT = "#expect save: states=1 .*loadbar_draws=[1-9]\\d*\n1 0000\n"

    def check(self, save_line, script=SCRIPT, menu_log=False):
        with tempfile.TemporaryDirectory() as d:
            Path(d, "autoinput.txt").write_text(script, newline="\n")
            Path(d, "perf.log").write_text("x: 1\n" + save_line + "\n", newline="\n")
            if menu_log:
                Path(d, "menu.log").write_text("menu walk: ok=1\n")
            return rv.expectations(d)

    def test_box_drawn(self):
        self.assertEqual(self.check("save: states=1 save_us=9 loadbar_draws=9"), [])

    def test_box_never_drawn(self):   # the regression: showBar without open
        self.assertEqual(len(self.check("save: states=1 save_us=9 loadbar_draws=0")), 1)

    def test_press_leaked_to_the_page_below(self):   # a second save from the dismissing A
        self.assertEqual(len(self.check("save: states=2 save_us=9 loadbar_draws=9")), 1)

    def test_negated_and_menu_walk(self):
        self.assertEqual(len(self.check("save: states=1", "#expect !save:\n")), 1)
        self.assertEqual(self.check("save: states=0", menu_log=True), [])   # a menu walk's lines are for its report


class ChainGames(unittest.TestCase):
    """A run whose chain names games but whose result is a menu walk never started its chain (ss_gol, 11-20:
    a 264-character comment line made WiiStation refuse the file, and the run ended OK as a menu walk)."""

    def count(self, chain):
        with tempfile.TemporaryDirectory() as d:
            if chain is not None:
                Path(d, "chain.txt").write_text(chain, newline="\n")
            return rv.chain_games(d)

    def test_games_counted(self):
        self.assertEqual(self.count(CHAIN), 3)

    def test_menu_walk_names_none(self):
        self.assertEqual(self.count("CHAIN\n# no games: a menu walk\n"), 0)
        self.assertEqual(self.count(None), 0)

    def test_menu_walk_with_games_is_check(self):
        with tempfile.TemporaryDirectory() as d:
            Path(d, "chain.txt").write_text(CHAIN, newline="\n")
            Path(d, "menu.log").write_text("menu walk: ok=1 pages=0 last_page=0 keys=0 frames=120 end=script end\n", newline="\n")
            p = subprocess.run([sys.executable, "-I", str(SCRIPTS / "run_verdict.py"), d],
                               capture_output=True, text=True, env={**os.environ, "WSX_NO_LLM": "1"})
        self.assertIn("CHECK", p.stdout)
        self.assertIn("chain did not start", p.stdout)


if __name__ == "__main__":
    unittest.main()
