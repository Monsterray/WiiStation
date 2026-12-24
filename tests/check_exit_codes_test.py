#!/usr/bin/env python3
"""The accuracy checks never pass on a run that did not happen (issue #91): softgpu_check.sh, ps1tests_check.py and
ps1tests_gpu_check.py on made-up runs, by their exit codes. 0 pass, 1 worse, 2 usage, 4 not run. The two Python checks
run in this process (main() returns the exit code); one real process each shows that the code comes out."""
import contextlib
import io
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

REPO = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import ps1tests_check  # noqa: E402
import ps1tests_gpu_check  # noqa: E402
import tools  # noqa: E402
from PIL import Image  # noqa: E402


class Case(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = pathlib.Path(tmp.name).resolve()

    def write(self, path, data):
        f = self.dir / path
        f.parent.mkdir(parents=True, exist_ok=True)
        f.write_bytes(data if isinstance(data, bytes) else data.encode())
        return f.parent.as_posix()

    def run_tool(self, cmd, env, code, says=""):
        p = subprocess.run(cmd, env=env, capture_output=True, text=True, errors="replace")
        self.assertEqual(p.returncode, code, p.stdout + p.stderr)
        self.assertIn(says, p.stdout)


class Ps1Tests(Case):
    """a check against the PS1's own results: the subclass names the tool's module (TOOL) and its folder in PS1_TESTS (REF)"""

    def check(self, code, *args, says="", ps1="ps1"):
        out = io.StringIO()
        with mock.patch.multiple(self.TOOL, PS1_TESTS=str(self.dir / ps1), REF=str(self.dir / ps1 / self.REF)), \
                mock.patch.object(sys, "argv", [self.TOOL.__file__, *args]), contextlib.redirect_stdout(out):
            got = self.TOOL.main()
        self.assertEqual(got, code, out.getvalue())
        self.assertIn(says, out.getvalue())

    def check_without_ps1_tests(self, run):
        self.check(4, run, ps1="nosuch")
        env = {k: v for k, v in os.environ.items() if k != "PS1_TESTS"}
        env.update(HOME=str(self.dir), USERPROFILE=str(self.dir))   # no wii-tools.env there
        self.run_tool([sys.executable, self.TOOL.__file__, run], env, 4, says="PS1_TESTS is not set")


class Console(Ps1Tests):
    TOOL, REF = ps1tests_check, "ref"
    A, B = "timers\none: 1\ntwo: 2\n", "dma/x\nthree: 3\n"

    def setUp(self):
        super().setUp()
        self.write("ps1/ref/timers.psx.log", self.A)
        self.write("ps1/ref/dma_x.psx.log", self.B)
        self.same = self.write("same/tty.log", self.A + self.B)
        self.known = self.write("known/tty.log", self.A.replace("2", "9") + self.B)
        self.other = self.write("other/tty.log", self.A.replace("1", "9") + self.B)
        self.part = self.write("part/tty.log", self.A)
        self.none = self.write("none/perf.log", "")

    def test_one_run_is_judged_against_the_ps1(self):
        self.check(0, self.same)
        self.check(1, self.known)

    def test_with_a_base_only_new_differences_fail(self):
        self.check(0, self.known, self.known)
        self.check(0, self.known, self.same)
        self.check(1, self.same, self.known)
        self.check(1, self.known, self.other, says="1 lines worse")   # as many wrong lines, but another one

    def test_a_line_of_another_test_does_not_count(self):   # also when --test leaves the other test out
        run = self.write("mixed/tty.log", "timers\none: 1\n" + self.B + "two: 2\n")
        self.check(1, run)
        self.check(1, run, "--test", "timers")

    def test_not_run(self):
        self.check(4, self.part, says="NOT RUN: no output of dma_x in part")
        self.check(0, self.part, "--test", "timers")
        self.check(4, self.part, self.same)
        self.check(4, self.none, says="no tty.log")
        self.check(4, self.same, "--test", "nosuch")
        self.check(4, self.same, "--ref", str(self.dir / "nosuch"))

    def test_usage(self):
        self.check(2)
        self.check(2, self.same, "--nosuch")

    def test_no_ps1_tests(self):
        self.check_without_ps1_tests(self.same)


class Gpu(Ps1Tests):
    TOOL, REF = ps1tests_gpu_check, "bin/gpu"
    END = "=== chain %d/2 end vblanks=600 set=gpuPlugin=0,ChainDump=1 rom=%s.exe ===\n"

    def setUp(self):
        super().setUp()
        self.write("ps1/bin/gpu/mask-bit/psx.log", "gpu/mask-bit\npass - a\npass - b\n")
        ref = self.dir / "ps1/bin/gpu/clipping/vram.png"
        ref.parent.mkdir(parents=True)
        Image.new("RGB", (1024, 512)).save(ref)

    def make(self, name, wrong_px=0, lines="ab", games=2, vram=True):
        self.write(name + "/perf.log", "".join([self.END % (1, "mask-bit"), self.END % (2, "clipping")][:games]))
        if vram:
            px = [0x7FFF] * wrong_px + [0] * (1024 * 512 - wrong_px)
            self.write(name + "/vram_02.bin", struct.pack("<%dH" % len(px), *px))
        return self.write(name + "/tty.log", "gpu/mask-bit\n" + "".join("pass - %s\n" % c for c in lines))

    def test_pass_rule(self):
        good, bad, worse = self.make("good"), self.make("bad", 3), self.make("worse", 4)
        self.check(0, good)
        self.check(1, bad, says="clipping [gpuPlugin=0]: FAIL 3px")
        self.check(0, bad, bad)
        self.check(0, bad, good)
        self.check(1, bad, worse)
        self.check(1, good, self.make("lines", lines="a"))

    def test_not_run(self):
        good = self.make("good")
        self.check(4, self.make("cut", games=1), says="only 1 of the chain's 2 games ended")
        self.check(4, good, self.make("dump", vram=False), says="NO VRAM")
        self.check(4, self.write("empty/perf.log", ""))
        self.check(4, str(self.dir / "nosuch"))
        self.check_without_ps1_tests(good)

    def test_usage(self):
        self.check(2)


class Fingerprints(Case):
    CUES = ("Spyro the Dragon [NTSC-U] [SCUS-94228]", "Crash Bandicoot 3 - Warped [U] [SCUS-94244]", "Crash Bash [U] [SCUS-94570]",
            "Ape Escape [U] [SCUS-94423]", "Final Fantasy VII [U] [Disc 1] [SCUS-94163]", "Gex (USA)")

    def make(self, name, drop=0, vram="1"):
        """a run of the six games under plugin 1, without the last `drop` lines of its log"""
        lines = []
        for i, cue in enumerate(self.CUES):
            lines += ["statefp: vblank %d: ram 0 vram %s cycle %d" % (v, vram, i) for v in (600, 1200, 2370)]
            lines.append("=== chain %d/6 end vblanks=2400 set=PadAutoAssign=1,gpuPlugin=1 rom=%s.cue ===" % (i + 1, cue))
        return self.write(name + "/perf.log", "\n".join(lines[:len(lines) - drop]) + "\n")

    def check(self, code, *args, says=""):
        self.run_tool([tools.git_bash(), (REPO / "scripts/softgpu_check.sh").as_posix(), *args, "--plugins", "1"],
                      dict(os.environ, WS_BASELINES=self.dir.as_posix()), code, says)

    def test_whole_run(self):
        run = self.make("run")
        self.check(2, "--compare", "b", "--from", run, says="no baseline")
        self.check(0, "--save", "b", "--from", run, says="saved 18 fingerprints")
        self.check(0, "--compare", "b", "--from", run, says="IDENTICAL: all 18")
        self.check(1, "--compare", "b", "--from", self.make("other", vram="2"))

    def test_partial_run_is_not_saved(self):
        for drop in (1, 4):   # the last game's end line is missing, the last game is
            with self.subTest(drop):
                self.check(4, "--save", "p", "--from", self.make("part", drop), says="Gex (USA).cue with gpuPlugin=1 has 0 of 3")
        self.check(4, "--save", "p", "--from", str(self.dir / "nosuch"))
        self.assertFalse((self.dir / "softgpu" / "p.txt").exists())


if __name__ == "__main__":
    unittest.main()
