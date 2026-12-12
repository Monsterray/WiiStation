"""Host test of the test runner and its manifest (scripts/test_tier.py, tests/manifest.toml): the manifest is sound, paths
map to the design's areas, and each judgment can come out each way (Docs/testing/TEST_TIERS.md rule 8).
Run: python3 tests/test_tier_test.py"""
import json
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
import test_tier as tt  # noqa: E402

try:
    import tomllib  # noqa: F401
    HAVE_TOML = True
except ImportError:
    HAVE_TOML = False

DIRS = []


def tearDownModule():
    for d in DIRS:
        shutil.rmtree(d, ignore_errors=True)


def run_dir(status="OK", log="", reasons=()):
    d = tempfile.mkdtemp()
    DIRS.append(d)
    Path(d, "verdict.json").write_text(json.dumps(dict(status=status, reasons=list(reasons))))
    Path(d, "perf.log").write_text(
        "# run started x\n# version 6.0.0 probes trace=0 gpu=0 cpu=1 vsig=1 spu=0\n" + log, newline="\n")
    return d


@unittest.skipUnless(HAVE_TOML, "Python 3.11+ (tomllib) reads tests/manifest.toml")
class Manifest(unittest.TestCase):
    def test_loads_sound(self):
        areas, tests = tt.load()
        ids = [t["id"] for t in tests]
        self.assertEqual(len(ids), len(set(ids)))
        self.assertIn("lc_selftest_hw@devwii", ids)
        self.assertIn("lc_selftest_hw@lrwii", ids)

    def test_seeded_tiers(self):
        _, tests = tt.load()
        self.assertEqual({t["id"] for t in tt.select(tests, "smoke")}, {"host", "smoke_chain", "boot_smoke"})
        lc = {t["id"] for t in tt.select(tests, "area", "lc")}
        self.assertEqual(lc, {"lc_identity", "lc_selftest_hw@devwii", "lc_selftest_hw@lrwii", "lc_mask"})
        smb = tt.select(tests, "area", "smb")
        self.assertEqual([t["id"] for t in smb], ["smb_gol"])
        self.assertEqual(smb[0]["judge"], "report")

    def test_problems_are_found(self):
        areas = {"lc": ["src/wii/lc.c"]}
        bad = [dict(id="x y", area=["nope"], tiers=["often"], platform="wii", chain="none.txt", timeout_s=0, colour=1)]
        text = "\n".join(tt.problems(areas, bad))
        for want in ("id must be a word", "unknown field colour", "no area nope", "tiers must be", "platform must be",
                     "no chain scripts/chains/none.txt", "timeout_s"):
            self.assertIn(want, text)
        self.assertEqual(tt.problems(areas, [dict(id="ok", area=["lc"], tiers=["area"], platform="host", cmd="true",
                                                  timeout_s=5)]), [])


@unittest.skipUnless(HAVE_TOML, "Python 3.11+ (tomllib) reads tests/manifest.toml")
class AreaMap(unittest.TestCase):
    def test_design_paths(self):
        areas, _ = tt.load()
        got = tt.areas_for(["src/wii/lc.c", "src/wii/lc.h", "deps/libsmb2/lib/socket.c", "src/wii/fileBrowser/m3u.c",
                            "src/wii/game_load.cpp", "src/core/gte_divider.c", "src/core/psxmem.c", "src/ui/libgui/Image.cpp",
                            "scripts/wsx.sh", "Docs/testing/CHAINS.md"], areas)
        self.assertEqual(got["lc"], ["src/wii/lc.c", "src/wii/lc.h"])
        self.assertEqual(got["smb"], ["deps/libsmb2/lib/socket.c"])
        self.assertEqual(got["cd"], ["src/wii/fileBrowser/m3u.c", "src/wii/game_load.cpp"])
        self.assertEqual(got["cpu"], ["src/core/gte_divider.c", "src/core/psxmem.c"])
        self.assertEqual(got["menu"], ["src/ui/libgui/Image.cpp"])
        self.assertEqual(got["tools"], ["scripts/wsx.sh"])
        self.assertNotIn("Docs/testing/CHAINS.md", sum(got.values(), []))

    def test_glob(self):
        import re
        self.assertTrue(re.fullmatch(tt.glob_re("src/wii/lc.[ch]"), "src/wii/lc.h"))
        self.assertFalse(re.fullmatch(tt.glob_re("src/wii/lc.[ch]"), "src/wii/lc.cpp"))
        self.assertFalse(re.fullmatch(tt.glob_re("src/core/gte*.c"), "src/core/sub/gte.c"))
        self.assertTrue(re.fullmatch(tt.glob_re("deps/wupc*/**"), "deps/wupc_x/a/b.c"))


class Judge(unittest.TestCase):
    T = dict(id="t", expect=["^lcdma: ok .*qend=0 "])

    def test_expect_met(self):
        self.assertEqual(tt.judge(self.T, run_dir("RAN", "lcdma: ok qpeak=1 qend=0 bad_words=0\n")), ("PASS", ""))

    def test_expect_wrong_is_fail(self):
        self.assertEqual(tt.judge(self.T, run_dir("RAN", "lcdma: fail qpeak=0 qend=1 bad_words=3\n"))[0], "FAIL")

    def test_expect_no_line_is_no_results(self):
        st, why = tt.judge(self.T, run_dir("RAN", "wall: x\n"))
        self.assertEqual(st, "NO-RESULTS")
        self.assertIn('no "lcdma:" line', why)

    def test_ran_without_rules_stays_ran(self):
        self.assertEqual(tt.judge(dict(id="t"), run_dir("RAN"))[0], "RAN")
        self.assertEqual(tt.judge(dict(id="t"), run_dir("OK"))[0], "PASS")

    def test_verdict_failures_pass_through(self):
        for v, want in (("CHECK", "FAIL"), ("DIFFERS", "FAIL"), ("NO-RESULTS", "NO-RESULTS"), ("WII-LOST", "WII-LOST")):
            self.assertEqual(tt.judge(self.T, run_dir(v, "lcdma: ok qend=0 \n"))[0], want)
        empty = tempfile.mkdtemp()
        DIRS.append(empty)
        self.assertEqual(tt.judge(self.T, empty)[0], "NO-RESULTS")   # no verdict.json

    def test_report_is_never_judged(self):
        t = dict(id="t", judge="report")
        self.assertEqual(tt.judge(t, run_dir("CHECK", reasons=["audio: WORSE"]))[0], "RAN")
        self.assertEqual(tt.judge(t, run_dir("OK"))[0], "RAN")
        self.assertEqual(tt.judge(t, run_dir("NO-RESULTS"))[0], "NO-RESULTS")

    def test_needs_probes(self):
        self.assertEqual(tt.judge(dict(id="t", needs_probes=["vsig"]), run_dir("RAN"))[0], "PASS")
        self.assertEqual(tt.judge(dict(id="t", needs_probes=["pmc"]), run_dir("RAN"))[0], "NO-RESULTS")

    def test_cmd_exit(self):
        self.assertEqual(tt.judge(dict(id="t"), None, cmd_rc=0)[0], "PASS")
        self.assertEqual(tt.judge(dict(id="t"), None, cmd_rc=1)[0], "FAIL")
        self.assertEqual(tt.judge(dict(id="t"), run_dir("RAN"), cmd_rc=2)[0], "NO-RESULTS")

    def test_ab(self):
        a = run_dir("RAN")
        t = dict(id="t", expect=["^lc: mask=3 "])
        b = run_dir("RAN", "lc: mask=3 spu-gauss@0000+2048\n")
        self.assertEqual(tt.judge(t, b, ab=(0, "SAME", "ok", a))[0], "PASS")
        self.assertEqual(tt.judge(t, b, ab=(1, "DIFFER game 2", "ok", a))[0], "FAIL")
        self.assertEqual(tt.judge(t, b, ab=(3, "INCOMPLETE", "ok", a))[0], "NO-RESULTS")
        self.assertEqual(tt.judge(t, b, ab=(0, "SAME", "light build: no vram", a))[0], "NO-RESULTS")
        self.assertEqual(tt.judge(t, b, ab=(0, "SAME", "ok", run_dir("NO-RESULTS")))[0], "NO-RESULTS")


class Tier(unittest.TestCase):
    def test_result(self):
        r = lambda *s: [dict(status=x, allowed=(x == "SKIP")) for x in s]
        self.assertEqual(tt.tier_result(r("PASS", "PASS"), "smoke"), "PASS")
        self.assertEqual(tt.tier_result(r("PASS", "SKIP"), "smoke"), "PASS")
        self.assertEqual(tt.tier_result(r("PASS", "SKIP"), "release"), "INCOMPLETE")
        self.assertEqual(tt.tier_result(r("PASS", "RAN"), "area"), "INCOMPLETE")
        for bad in ("FAIL", "NO-RESULTS", "WII-LOST"):
            self.assertEqual(tt.tier_result(r("PASS", "RAN", bad), "area"), "FAIL")
        self.assertEqual(tt.tier_result([dict(status="SKIP", allowed=False)], "smoke"), "INCOMPLETE")


if __name__ == "__main__":
    unittest.main()
