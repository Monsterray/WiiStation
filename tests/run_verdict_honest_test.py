"""Honest verdicts (issue #44, scripts/run_verdict.py): a chain with nothing to judge is RAN, not OK; a probe the test
needs that the build lacks is NO-RESULTS; under --base a dump on one side only is NO-RESULTS, not silence.
Each rule has its negative case (rule 8 of Docs/testing/TEST_TIERS.md). Run: python3 tests/run_verdict_honest_test.py"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
import run_verdict as rv  # noqa: E402

HEAD = "# run started 2026-12-12 10:00:00, build Dec 12 2026 09:00:00\n" \
       "# version 6.0.0 probes trace=0 gpu=0 cpu=1 vsig=%d gpusplit=0 gte=0 spu=0 pmc=0 hprof=0 texcheck=0 ach=0 play=0\n"
CHAIN = "CHAIN\n# a test chain\n%s1800\nsd:/wiistation/isos/A\nA.cue\n"


def perf(vsig=1, extra=""):
    return (HEAD % vsig) + "--- perf (test) ---\nwall: wall_us=30000000 vblanks=1800 pal=0\n" + extra + \
        "=== chain 1/1 end vblanks=1800 at=2026-12-12T10:00:30 rom=A.cue ===\n"


DIRS = []


def tearDownModule():
    for d in DIRS:
        shutil.rmtree(d, ignore_errors=True)


def run(chain_extra="", log=None, frames=0, wav=False):
    d = tempfile.mkdtemp()
    DIRS.append(d)
    Path(d, "chain.txt").write_text(CHAIN % chain_extra, newline="\n")
    Path(d, "perf.log").write_text(perf() if log is None else log, newline="\n")
    Path(d, "dolphin.rc").write_text("0\n")
    Path(d, "run.info").write_text("env: FAST=1\n")
    if frames:
        Path(d, "frames").mkdir()
        for i in range(frames):
            Path(d, "frames", "framedump_%d.png" % i).write_bytes(b"x")
    if wav:
        Path(d, "x_dspdump1.wav").write_bytes(b"RIFF")
    return d


def verdict(d, *args):
    p = subprocess.run([sys.executable, "-I", str(SCRIPTS / "run_verdict.py"), d, "--no-write", *args],
                       capture_output=True, text=True, env={**os.environ, "WSX_NO_LLM": "1"})
    return p.returncode, p.stdout


class Honest(unittest.TestCase):
    def test_chain_without_expectations_is_ran(self):
        rc, out = verdict(run())
        self.assertIn(": RAN", out)
        self.assertEqual(rc, 0, out)

    def test_chain_with_a_met_expectation_is_ok(self):
        rc, out = verdict(run("#expect ^wall:\n"))
        self.assertIn(": OK", out)
        self.assertEqual(rc, 0, out)

    def test_unmet_expectation_is_check(self):
        rc, out = verdict(run("#expect ^lcdma: ok\n"))
        self.assertIn(": CHECK", out)
        self.assertEqual(rc, 1, out)

    def test_needed_probe_present_is_ok(self):
        rc, out = verdict(run("# verdict: needs vsig\n"))
        self.assertIn(": OK", out)
        self.assertEqual(rc, 0, out)

    def test_needed_probe_off_is_no_results(self):
        rc, out = verdict(run("# verdict: needs vsig\n", log=perf(vsig=0)))
        self.assertIn(": NO-RESULTS", out)
        self.assertIn("lacks probe vsig", out)
        self.assertEqual(rc, 2, out)

    def test_needs_argument_and_unknown_probe(self):
        rc, out = verdict(run(), "--needs", "vsig,lcdma")
        self.assertIn(": NO-RESULTS", out)
        self.assertIn("lcdma=absent", out)

    def test_no_probe_line_is_no_results_when_needed(self):
        rc, out = verdict(run(log=perf().split("\n", 2)[2]), "--needs", "vsig")
        self.assertIn(": NO-RESULTS", out)
        self.assertIn("no probe line", out)

    def test_base_dump_on_one_side_is_no_results(self):
        rc, out = verdict(run(frames=2), "--base", run())
        self.assertIn(": NO-RESULTS", out)
        self.assertIn("frames: only the new run", out)
        rc, out = verdict(run(), "--base", run(wav=True))
        self.assertIn(": NO-RESULTS", out)
        self.assertIn("audio: only the base run", out)
        self.assertEqual(rc, 2, out)

    def test_one_sided_dump_keeps_a_check(self):
        rc, out = verdict(run("#expect ^lcdma: ok\n", frames=2), "--base", run())
        self.assertIn(": CHECK", out)   # the worse verdict stays
        self.assertIn("also NO-RESULTS: frames: only the new run", out)   # and the gap is said
        self.assertEqual(rc, 1, out)

    def test_base_with_no_dumps_says_so(self):
        rc, out = verdict(run(), "--base", run())
        self.assertIn("not compared: frames, audio", out)
        self.assertIn(": RAN", out)

    def test_probe_gates_parse(self):
        self.assertEqual(rv.probe_gates(run())["vsig"], 1)
        self.assertIsNone(rv.probe_gates(run(log="stack: x\n" + perf().split("\n", 2)[2])))

    def test_exit_codes(self):
        self.assertEqual({s: rv.EXIT[s] for s in ("OK", "RAN", "CHECK", "DIFFERS", "NO-RESULTS", "WII-LOST")},
                         {"OK": 0, "RAN": 0, "CHECK": 1, "DIFFERS": 1, "NO-RESULTS": 2, "WII-LOST": 3})

    def test_base_with_other_pads_says_so(self):   # issue #77
        ports = "ports: 0:%s 1:0/1 | avail G=0000 C=0000 N=0000 W=%s P=0000 D=0000 H=0000\n"
        none, remote = (run(log=perf(extra=ports % x)) for x in (("0/0", "0000"), ("2/0", "1000")))
        self.assertIn("pads differ: game 1", verdict(remote, "--base", none)[1])
        self.assertNotIn("pads differ", verdict(none, "--base", run(log=perf(extra=ports % ("0/0", "0000"))))[1])

    def test_a_game_that_is_not_in_the_folder(self):   # issue #75; the lines of run mdf_nope2
        d = run(log=HEAD % 1 + "=== chain 1/1 end vblanks=0 rom=Nope.mdf {PadAutoAssign=1} ===\n")
        Path(d, "tty.log").write_text("autoboot: Nope.mdf is not in the folder\n")
        rc, out = verdict(d)
        self.assertIn("no perf block for game 1: tty.log: autoboot: Nope.mdf is not in the folder", out)
        self.assertEqual(rc, 2, out)

    def test_faults_are_check_for_chain_and_menu(self):   # issue #54; the lines of run menu_f3_four_a
        fault = "31:47:803 Core\\PowerPC\\MMU.cpp:1228 W[MASTER]: Warning: Invalid read from 0x00000000, PC = 0x802b18d8."
        for n, status, code in ((0, "OK", 0), (4, "CHECK", 1)):
            log = "faults in dolphin.log: %d\n%s" % (n, fault + "\n" if n else "")
            chain, menu = run("#expect ^wall:\n"), tempfile.mkdtemp()
            DIRS.extend((menu, menu + "_a"))
            Path(menu + "_a").mkdir()
            for d in (chain, menu + "_a"):
                Path(d, "run.log").write_text(log)
            for d, args in ((chain, ()), (menu, ("--menu-rc", "0"))):
                rc, out = verdict(d, *args)
                self.assertIn(": " + status, out)
                self.assertEqual(rc, code, out)
                self.assertEqual("faults in dolphin.log: 4" in out, bool(n), out)

    def test_a_gp_stall_is_a_fault_unless_the_script_asked_for_it(self):   # issue #74; the lines of run gp3_abort
        for where, end, status in (("test", "answers", "OK"), ("chain-dump", "answers", "CHECK"),
                                   ("test", "is still stopped", "CHECK")):
            lines = "gpstall: at=%s ms=2000 cpsr=001a\ngpstall: after the reset the GP %s, high=245760\n" % (where, end)
            self.assertIn(": " + status, verdict(run("#expect ^wall:\n", log=perf(extra=lines)))[1])


if __name__ == "__main__":
    unittest.main()
