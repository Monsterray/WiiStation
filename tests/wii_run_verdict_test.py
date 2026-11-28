"""wii_run.py's own outcomes (the job was not queued, never finished, the Wii did not come back) go through
run_verdict.write_verdict: the VERDICT line it prints and verdict.txt / verdict.json say the same status.
No queue, no Wii: the queue calls are faked. Run: python3 tests/wii_run_verdict_test.py"""
import contextlib
import importlib.util
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
os.environ["WSX_NO_LLM"] = "1"


def load(name):
    spec = importlib.util.spec_from_file_location(name, SCRIPTS / (name + ".py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


rv = load("run_verdict")
wr = load("wii_run")
REAL_RUN, REAL_POPEN = subprocess.run, subprocess.Popen


class FakeWait:
    """the queue's `wait JOB`: returns the job's tail at once"""
    def __init__(self, out):
        self.out, self.returncode = out, None

    def communicate(self, timeout=None):
        self.returncode = 0
        return self.out, ""

    def kill(self):
        pass


class WiiRunVerdict(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.repo = Path(self.tmp.name)
        self.chain = self.repo / "c.txt"
        self.chain.write_text("CHAIN\n300\nsd:/wiistation/isos/A\nA.cue\n", newline="\n")

    def tearDown(self):
        self.tmp.cleanup()

    def run_wii_run(self, fake_run, popen_out="", waiter=None, clock=None):
        argv = ["wii_run.py", "t4", str(self.chain)]
        out = io.StringIO()
        waiter = waiter or FakeWait(popen_out)
        with mock.patch.object(wr, "REPO", self.repo), mock.patch.object(wr, "queue", lambda: "wiibench.py"), \
                mock.patch.object(sys, "argv", argv), mock.patch.object(wr.subprocess, "run", fake_run), \
                mock.patch.object(wr.subprocess, "Popen",
                                  lambda cmd, *a, **k: waiter if "wait" in cmd else REAL_POPEN(cmd, *a, **k)), \
                mock.patch.object(wr, "time", clock or wr.time), \
                contextlib.redirect_stdout(out):
            rc = wr.main()
        d = self.repo / ".runs" / "t4"
        txt = (d / "verdict.txt").read_text(encoding="utf-8")
        js = json.loads((d / "verdict.json").read_text(encoding="utf-8"))
        shown = [ln for ln in out.getvalue().splitlines() if ln.startswith("VERDICT ")]
        return rc, shown, txt, js

    def test_not_queued_is_no_results_in_the_files_too(self):
        def fake_run(cmd, *a, **k):
            return subprocess.CompletedProcess(cmd, 1, "", "queue refused\n")
        rc, shown, txt, js = self.run_wii_run(fake_run)
        self.assertEqual(rc, 2)
        self.assertEqual(shown, ["VERDICT t4: NO-RESULTS | the job was not queued"])
        self.assertEqual(txt.splitlines()[0], shown[0])
        self.assertEqual(js["status"], "NO-RESULTS")
        self.assertEqual(js["name"], "t4")

    def test_wii_lost_after_the_job_overrides_the_run_verdict(self):
        def fake_run(cmd, *a, **k):
            if "add" in cmd:
                return subprocess.CompletedProcess(cmd, 0, "J1 queued\n", "")
            # run_verdict.py (the real one, not REPO's) on the run folder with no perf.log: NO-RESULTS
            return REAL_RUN([cmd[0], str(SCRIPTS / "run_verdict.py")] + cmd[2:], *a, **k)
        rc, shown, txt, js = self.run_wii_run(fake_run, "job J1: the Wii did not come back to HBC\n")
        self.assertEqual(rc, 3)
        self.assertEqual(len(shown), 1, shown)   # one VERDICT line on the screen, not run_verdict's and then ours
        self.assertTrue(shown[0].startswith("VERDICT t4: WII-LOST | the Wii did not come back to HBC (job J1"), shown)
        self.assertEqual(txt.splitlines()[0], shown[0])
        self.assertIn("  results: NO-RESULTS", txt)
        self.assertEqual(js["status"], "WII-LOST")

    def test_wii_lost_writes_no_other_verdict_first(self):
        """run_verdict.py runs with --no-write for a lost Wii: until the WII-LOST verdict, the run folder has no
        verdict.json (and keeps `running`), so a `wsx.sh wait` at that moment cannot exit 1 or 2 instead of 3."""
        d = self.repo / ".runs" / "t4"
        d.mkdir(parents=True)
        (d / "running").write_text("1")
        seen, written = [], []

        def fake_run(cmd, *a, **k):
            if "add" in cmd:
                return subprocess.CompletedProcess(cmd, 0, "J1 queued\n", "")
            p = REAL_RUN([cmd[0], str(SCRIPTS / "run_verdict.py")] + cmd[2:], *a, **k)
            seen.append(("--no-write" in cmd, (d / "verdict.json").exists(), (d / "verdict.txt").exists(),
                         (d / "running").exists()))
            return p

        real_write = wr.write_verdict

        def spy(rd, status, *a, **k):
            written.append(status)
            return real_write(rd, status, *a, **k)

        with mock.patch.object(wr, "write_verdict", spy):
            rc, shown, txt, js = self.run_wii_run(fake_run, "job J1: the Wii did not come back to HBC\n")
        self.assertEqual(seen, [(True, False, False, True)])   # run_verdict ran, wrote nothing, left `running`
        self.assertEqual(written, ["WII-LOST"])                 # the one verdict.json
        self.assertEqual((rc, js["status"]), (3, "WII-LOST"))
        self.assertIn("  results: NO-RESULTS", txt)
        self.assertFalse((d / "running").exists())

    def test_job_never_finished_is_wii_lost(self):
        """the queue's `wait` never returns: past the limit the job is cancelled and the verdict is WII-LOST"""
        calls = []

        class Hung(FakeWait):
            killed = False

            def communicate(self, timeout=None):
                raise subprocess.TimeoutExpired("wait", timeout)

            def kill(self):
                Hung.killed = True

        def fake_run(cmd, *a, **k):
            calls.append(cmd)
            if "add" in cmd:
                return subprocess.CompletedProcess(cmd, 0, "J7 queued\n", "")
            return subprocess.CompletedProcess(cmd, 0, "", "")

        ticks = iter([0.0, 10.0 ** 6])   # t0, then a moment far past the limit
        clock = mock.Mock(monotonic=lambda: next(ticks))
        rc, shown, txt, js = self.run_wii_run(fake_run, waiter=Hung(""), clock=clock)
        self.assertEqual(rc, 3)
        self.assertEqual(shown, ["VERDICT t4: WII-LOST | queue job J7 unfinished: `wiibench.py status`, no force restart"])
        self.assertEqual(txt.splitlines()[0], shown[0])
        self.assertEqual((js["name"], js["status"]), ("t4", "WII-LOST"))
        self.assertTrue(Hung.killed)
        self.assertTrue(any("cancel" in c and "J7" in c for c in calls), calls)
        self.assertFalse(any("run_verdict.py" in str(c) for c in calls))   # nothing came back to judge


class WriteVerdict(unittest.TestCase):
    def test_files_match_the_printed_line(self):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t, "r1")
            d.mkdir()
            (d / "running").write_text("1")
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                rc = rv.write_verdict(str(d) + "/", "WII-LOST", "queue job J unfinished", ["  a", "  b"], rc=None)
            self.assertEqual(rc, 3)
            self.assertEqual(out.getvalue(), (d / "verdict.txt").read_text(encoding="utf-8"))
            self.assertEqual(out.getvalue().splitlines()[0], "VERDICT r1: WII-LOST | queue job J unfinished")
            js = json.loads((d / "verdict.json").read_text(encoding="utf-8"))
            self.assertEqual((js["name"], js["status"], js["rc"]), ("r1", "WII-LOST", None))
            self.assertFalse((d / "running").exists())

    def test_no_write_prints_the_same_and_writes_nothing(self):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t, "r2")
            d.mkdir()
            (d / "running").write_text("1")
            cmd = [sys.executable, str(SCRIPTS / "run_verdict.py"), str(d)]
            dry = REAL_RUN(cmd + ["--no-write"], capture_output=True, text=True)
            self.assertEqual(sorted(p.name for p in d.iterdir()), ["running"])
            real = REAL_RUN(cmd, capture_output=True, text=True)
            self.assertEqual((dry.returncode, dry.stdout), (real.returncode, real.stdout))
            self.assertEqual(real.stdout, (d / "verdict.txt").read_text(encoding="utf-8"))
            self.assertTrue((d / "verdict.json").exists())
            self.assertFalse((d / "running").exists())


if __name__ == "__main__":
    unittest.main()
