"""Host test of the Wii guard (no Wii): python -m unittest tests/wii_guard_test.py

The production Wii (.200) is refused by bench_wii, wii_lab.py, wii_install.py (without --production)
and is not a wii_run.py target; the LRWii (.243) is a normal bench Wii (2026-11-21): accepted by all of
them, with its own WiiStation port (4301), and wii_run.py --wii lrwii queues on `lrwii`. Nothing here
touches a Wii: the first hbc call of an install is a fake that stops it, wii_lab stops at its DOL check,
wii_run's queue call is a fake."""
import contextlib
import io
import os
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

os.environ.pop("WII_PROTECTED", None)   # the guard under test is the built-in one
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
import wii_install  # noqa: E402
import wii_lab  # noqa: E402
import wii_run  # noqa: E402
import wii_targets as T  # noqa: E402

PROD, LR, DEV = "192.168.8.200", "192.168.8.243", "192.168.8.213"


class Stop(Exception):
    pass


def run_main(main, argv, env=None):
    """main() with argv; returns (SystemExit message or None, stdout)."""
    out = io.StringIO()
    e = {"WII_BENCH_JOB_START": "1"}
    e.update(env or {})
    with mock.patch.dict(os.environ, e), mock.patch.object(sys, "argv", ["x"] + argv), \
            contextlib.redirect_stdout(out):
        try:
            main()
        except SystemExit as x:
            return str(x.code), out.getvalue()
    return None, out.getvalue()


class BenchWii(unittest.TestCase):
    def setUp(self):
        p = mock.patch.dict(os.environ, {"WII_BENCH_JOB_START": "1"})
        p.start()
        self.addCleanup(p.stop)

    def test_production_refused(self):
        self.assertTrue(T.is_production(PROD))
        with self.assertRaises(SystemExit) as r:
            T.bench_wii("t", PROD)
        self.assertIn("PRODUCTION", str(r.exception.code))
        with mock.patch.dict(os.environ, {"WII_BENCH_IP": PROD}), self.assertRaises(SystemExit):
            T.bench_wii("t")

    def test_lrwii_accepted(self):
        self.assertFalse(T.is_production(LR))
        self.assertNotIn(LR, T.PROTECTED_WIIS)
        self.assertEqual(T.bench_wii("t", LR), LR)
        with mock.patch.dict(os.environ, {"WII_BENCH_IP": LR}):
            self.assertEqual(T.bench_wii("t"), LR)
        self.assertEqual(T.bench_wii("t", DEV), DEV)


class Lab(unittest.TestCase):
    def lab(self, wii, extra=()):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        chain, dol = pathlib.Path(d.name, "c.txt"), pathlib.Path(d.name, "boot.dol")
        chain.write_text("CHAIN\n")
        dol.write_bytes(b"lab_settings.ini")
        # a fake "no HBC": wii_lab stops there, after every check on the Wii and the options, before any I/O
        with mock.patch.object(wii_lab, "hbc_ready", lambda *a: False), \
                mock.patch.object(wii_lab, "RUN_DIR", None), mock.patch.object(wii_lab, "REPO", pathlib.Path(d.name)):
            return run_main(wii_lab.main, ["t", str(chain), "--dol", str(dol), "--wii", wii,
                                                 *[a.replace("CHAIN", str(chain)) for a in extra]])[0]

    def test_production_refused(self):
        self.assertIn("PRODUCTION", self.lab(PROD))

    def test_lrwii_accepted_with_its_port_and_no_card_restrictions(self):
        self.assertIn("no Homebrew Channel", self.lab(LR))   # got past the Wii check
        self.assertIn("no Homebrew Channel", self.lab(LR, ["--put", "CHAIN=fixture.txt"]))
        self.assertIn("no Homebrew Channel", self.lab(LR, ["--set", "Achievements=1"]))
        self.assertIn("no Homebrew Channel", self.lab(LR, ["--send-isos"]))


class Install(unittest.TestCase):
    def install(self, argv, env):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        dol = pathlib.Path(d.name, "boot.dol")
        dol.write_bytes(b"dol")
        seen, real = [], wii_install.subprocess.run

        def fake(cmd, *a, **k):
            if not any("hbc.py" in str(c) for c in cmd):   # git, for the version stamp: as it is
                return real(cmd, *a, **k)
            seen.append(cmd)
            raise Stop

        with mock.patch.object(wii_install.subprocess, "run", fake), \
                mock.patch.object(T, "hbc_tool", lambda: "hbc.py"):   # the submodule need not be checked out
            try:
                msg = run_main(wii_install.main, ["--dol", str(dol), *argv], env)[0]
            except Stop:
                msg = None
        return msg, seen

    def test_production_refused_without_flag(self):
        msg, seen = self.install([], {"WII_BENCH_IP": PROD})
        self.assertIn("PRODUCTION", msg)
        self.assertEqual(seen, [])

    def test_production_flag_never_in_a_queue_job(self):
        msg, seen = self.install(["--production"], {})
        self.assertIn("directly", msg)
        self.assertEqual(seen, [])

    def test_lrwii_is_a_queued_bench_install(self):
        msg, seen = self.install(["--lrwii"], {})
        self.assertIsNone(msg)
        self.assertTrue(seen)
        self.assertEqual(seen[0][seen[0].index("--wii") + 1], LR)


class Run(unittest.TestCase):
    def queued(self, argv):
        calls = []

        def fake(cmd, *a, **k):
            calls.append(cmd)
            return mock.Mock(returncode=1, stdout="", stderr="")   # "not queued": main stops

        with tempfile.TemporaryDirectory() as d, mock.patch.object(wii_run.subprocess, "run", fake), \
                mock.patch.object(wii_run, "queue", lambda: "wiibench.py"), \
                mock.patch.object(wii_run, "REPO", pathlib.Path(d)), \
                mock.patch.object(sys, "argv", ["wii_run.py", "n", "--menu", "m.txt", *argv]), \
                contextlib.redirect_stdout(io.StringIO()):
            wii_run.main()
        return calls[0]

    def test_default_is_devwii(self):
        c = self.queued([])
        self.assertEqual(c[c.index("--wii") + 1], "devwii")
        self.assertNotIn(LR, c)
        self.assertNotIn("--port", c)

    def test_lrwii(self):
        c = self.queued(["--wii", "lrwii"])
        self.assertEqual(c[c.index("--wii") + 1], "lrwii")
        i = c.index("wii_lab.py" if "wii_lab.py" in c else "scripts/wii_lab.py")
        lab = c[i:]
        self.assertEqual(lab[lab.index("--wii") + 1], LR)
        self.assertEqual(lab[lab.index("--port") + 1], "4301")

    def test_production_not_a_target(self):
        for bad in (["--wii", PROD], ["--wii", "production"], ["--port", "4300"]):
            with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                self.queued(bad)


if __name__ == "__main__":
    unittest.main()
