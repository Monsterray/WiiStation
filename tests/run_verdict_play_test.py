"""A play-build run (build/WiiSXRX_play.dol) writes debuglogs/play.log and no perf.log: its verdict reads play.log
(scripts/chain_table.py results_log) and is not NO-RESULTS. A run with neither file still is (GitHub issue #1).
Run: python3 tests/run_verdict_play_test.py"""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
import chain_table  # noqa: E402
import run_triage  # noqa: E402

WALL = "wall: wall_us=60000000 vblanks=3596 pal=0\n"


def verdict(d):
    p = subprocess.run([sys.executable, "-I", str(SCRIPTS / "run_verdict.py"), d, "--no-write"],
                       capture_output=True, text=True, env={**os.environ, "WSX_NO_LLM": "1"})
    return p.returncode, p.stdout


class PlayLog(unittest.TestCase):
    def play_run(self, text=WALL):
        d = tempfile.mkdtemp()
        Path(d, "debuglogs").mkdir()
        Path(d, "debuglogs", "play.log").write_text(text, newline="\n")
        return d

    def test_results_log_prefers_play_log(self):
        d = self.play_run()
        self.assertEqual(chain_table.results_log(d), os.path.join(d, "debuglogs", "play.log"))
        e = tempfile.mkdtemp()
        self.assertEqual(chain_table.results_log(e), os.path.join(e, "perf.log"))

    def test_play_log_only_has_no_perf_trigger(self):
        r = run_triage.triggers(self.play_run(), 0)
        self.assertFalse([x for x in r if x.startswith("no perf")], r)

    def test_play_log_only_is_ok(self):
        rc, out = verdict(self.play_run())
        self.assertIn(": OK", out)
        self.assertEqual(rc, 0, out)

    def test_play_log_without_wall_line_is_no_results(self):
        rc, out = verdict(self.play_run("boot: ok\n"))
        self.assertIn("NO-RESULTS", out)

    def test_play_log_seconds_count_for_the_audio_check(self):
        self.assertAlmostEqual(run_triage.game_seconds(chain_table.results_log(self.play_run())), 3596 / 59.94)

    def test_empty_run_is_no_results(self):
        rc, out = verdict(tempfile.mkdtemp())
        self.assertIn("NO-RESULTS", out)
        self.assertEqual(rc, 2, out)


if __name__ == "__main__":
    unittest.main()
