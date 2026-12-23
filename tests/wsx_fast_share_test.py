"""wsx.sh run and chain on a game from the share run in real time, --fast or not (issue #48): the script itself, in a
copy of scripts/ whose dolphin_run.sh only notes FAST. Run: python3 tests/wsx_fast_share_test.py"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import tools  # noqa: E402

BASH = tools.git_bash()


@unittest.skipUnless(BASH, "no Git bash (scripts/tools.py)")
class FastShare(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.repo = Path(cls.tmp.name)
        shutil.copytree(ROOT / "scripts", cls.repo / "scripts", ignore=shutil.ignore_patterns("__pycache__", "chains", "ps1timing"))
        (cls.repo / "scripts/dolphin_run.sh").write_text('echo "FAST=${FAST:-0}"\n', newline="\n")
        (cls.repo / "x.dol").write_bytes(b"")

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_wsx(self, device):
        (self.repo / "boot.txt").write_text("%s:/wiistation/isos/A\nA.cue\n" % device, newline="\n")
        env = {k: v for k, v in os.environ.items() if k not in ("FAST", "WSX_RUNS")}
        p = subprocess.run([BASH, "scripts/wsx.sh", "run", device, "--fast", "--dol", "x.dol", "--autoboot", "boot.txt"], cwd=self.repo,
                           env={**env, "WSX_NO_LLM": "1", "PYTHON": sys.executable}, capture_output=True, text=True, errors="replace")
        run = self.repo / ".runs" / device
        return p.stdout, (run / "run.log").read_text().strip(), (run / "settings.cfg").read_text()

    def test_card_game_stays_fast(self):
        out, fast, settings = self.run_wsx("sd")
        self.assertEqual(fast, "FAST=1", out)
        self.assertNotIn("--fast dropped", out)
        self.assertIn("SoundRateControl = 0", settings)

    def test_share_game_runs_in_real_time(self):
        out, fast, settings = self.run_wsx("smb")
        self.assertEqual(fast, "FAST=0", out)
        self.assertIn("note: --fast dropped: boot.txt has a game on the share", out)
        self.assertNotIn("SoundRateControl", settings)


if __name__ == "__main__":
    unittest.main()
