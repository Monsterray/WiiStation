"""The play build's dated logs (src/wii/play_log.c: play_<boot>.log, hb_<boot>.log, parts _2 ...): play_logs.py reads
them in time order (its selftest), and a run's results file is the newest boot's (chain_table.results_log).
Run: python3 tests/play_logs_test.py"""
import contextlib
import io
import os
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
import chain_table  # noqa: E402
import play_logs  # noqa: E402
from result_files import dated_logs  # noqa: E402


class PlayLogs(unittest.TestCase):
    def test_selftest(self):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            play_logs.selftest()
        self.assertIn("selftest ok", buf.getvalue())

    def test_dated_logs_hb_apart_from_play(self):
        names = ["hb_20261217-101500.log", "hb_20261217-101500_2.log", "hb_old.log", "hb.log", "play_20261217-101500.log"]
        self.assertEqual(dated_logs(names, "hb"), [("20261217-101500", ["hb_20261217-101500.log", "hb_20261217-101500_2.log"])])

    def run_dir(self, files):
        d = tempfile.mkdtemp()
        Path(d, "debuglogs").mkdir()
        for name, text in files.items():
            Path(d, "debuglogs", name).write_text(text, newline="\n")
        return d

    def test_results_log_is_the_newest_boot(self):
        d = self.run_dir({"play.log": "old\n", "play_20261217-090000.log": "a\n", "play_20261217-101500.log": "b\n"})
        self.assertEqual(chain_table.results_log(d), os.path.join(d, "debuglogs", "play_20261217-101500.log"))

    def test_results_log_joins_a_boots_parts(self):
        d = self.run_dir({"play_20261217-101500.log": "a\n", "play_20261217-101500_2.log": "b\n"})
        p = chain_table.results_log(d)
        self.assertEqual(Path(p).read_text(), "a\nb\n")


if __name__ == "__main__":
    unittest.main()
