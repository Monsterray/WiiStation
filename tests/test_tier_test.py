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


def run_dir(status="OK", log="", reasons=(), compare=()):
    d = tempfile.mkdtemp()
    DIRS.append(d)
    Path(d, "verdict.json").write_text(json.dumps(dict(status=status, reasons=list(reasons), compare=list(compare))))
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
        self.assertEqual({t["id"] for t in tt.select(tests, "smoke")}, {"host", "release_no_probes", "smoke_chain", "boot_smoke"})
        cost = next(t for t in tests if t["id"] == "probe_cost")
        self.assertEqual((cost["platform"], cost["judge"], cost["tiers"], cost.get("build")), ("devwii", "report", ["release"], None))
        lc = {t["id"] for t in tt.select(tests, "area", "lc")}
        self.assertEqual(lc, {"lc_identity", "lc_selftest_hw@devwii", "lc_selftest_hw@lrwii", "lc_frames_hw", "lc_mask",
                              "vsig_hash"})
        smb = {t["id"]: t for t in tt.select(tests, "area", "smb")}
        self.assertEqual(set(smb), {"smb_cache", "smb_gol", "smb_bytes", "smb_bytes_hw", "smb_reconnect", "smb_reconnect_hw",
                                    "smb_mount_timing@lrwii", "smb_mount_timing@devwii", "smb_latency@lrwii",
                                    "smb_latency@devwii", "smb_stream", "smb_stream_ctr"})
        self.assertEqual(smb["smb_gol"]["judge"], "report")
        self.assertEqual((smb["smb_stream"]["platform"], smb["smb_stream"]["smb_ref"], smb["smb_stream"]["rerun_on_fail"]),
                         ("lrwii", "stream", True))
        self.assertEqual(smb["smb_stream_ctr"]["judge"], "report")
        ident = next(t for t in tests if t["id"] == "lc_identity")
        self.assertEqual(ident["expect_a"], ["^lc: mask=0 "])   # side A really ran with the cache off
        frames = next(t for t in tests if t["id"] == "lc_frames_hw")
        self.assertEqual((frames["platform"], frames["same_dumps"], tt.dump_lines(frames["chain"], 1)), ("devwii", [1, 2], 4))

    def test_tier_builds_never_touch_the_standard_dols(self):
        _, tests = tt.load()
        for t in tests:
            if t["platform"] in ("devwii", "lrwii") and t.get("cmd"):   # builds its own DOLs: pc_release, pc_<preset>
                self.assertNotIn("build", t, t["id"])
                self.assertIn("probe_cost.py", t["cmd"], t["id"])
            elif t["platform"] != "host":
                self.assertEqual(t["build"].split()[0], "debug", t["id"])
                self.assertNotIn(tt.dol_name(t["build"]), ("debug", "play", "release"))
        self.assertEqual(tt.dol_name("debug gate"), "tier_gate")
        self.assertEqual(tt.dol_name("debug"), "tier_light")

    def test_problems_are_found(self):
        areas = {"lc": ["src/wii/lc.c"]}
        bad = [dict(id="x y", area=["nope"], tiers=["often"], platform="wii", chain="none.txt", timeout_s=0, color=1)]
        text = "\n".join(tt.problems(areas, bad))
        for want in ("id must be a word", "unknown field color", "no area nope", "tiers must be", "platform must be",
                     "no chain scripts/chains/none.txt", "timeout_s"):
            self.assertIn(want, text)
        self.assertEqual(tt.problems(areas, [dict(id="ok", area=["lc"], tiers=["area"], platform="host", cmd="true",
                                                  timeout_s=5)]), [])
        wii = dict(area=["lc"], tiers=["area"], platform="devwii", build="debug light", timeout_s=5)
        text = "\n".join(tt.problems(areas, [dict(wii, id="a", build="release", chain="lc_selftest.txt"),
                                             dict(wii, id="b", chain="lc_selftest.txt", same_dumps=[1, 2]),   # no dump lines
                                             dict(wii, id="c", chain="lc_frames.txt", same_dumps=[1, 3]),     # no game 3
                                             dict(wii, id="d", chain="lc_frames.txt", expect_a=["^x"])]))
        self.assertIn("a: build is a debug build", text)
        self.assertIn("b: same_dumps", text)
        self.assertIn("c: same_dumps", text)
        self.assertIn("d: expect_a is for the first run of an ab pair", text)
        self.assertEqual(tt.problems(areas, [dict(wii, id="ok", chain="lc_frames.txt", same_dumps=[1, 2])]), [])
        # a Wii cmd test (probe_cost) has no build and no chain; a dolphin + Wii mix is refused
        nobuild = {k: v for k, v in wii.items() if k != "build"}
        self.assertEqual(tt.problems(areas, [dict(nobuild, id="ok", cmd="true")]), [])
        text = "\n".join(tt.problems(areas, [dict(wii, id="e", cmd="true"),
                                             dict(nobuild, id="f", cmd="true", platform=["dolphin", "devwii"])]))
        self.assertIn("e: a Wii cmd test builds its own DOLs: no build", text)
        self.assertIn("f: cmd is for host, dolphin and Wii tests (not a mix)", text)

    def test_record_chains_are_refused_in_judged_tests(self):
        # Q6 (2026-12-12): run records stay in scripts/chains with a `#record` line; a judged test may not name one
        areas = {"lc": ["src/wii/lc.c"]}
        wii = dict(area=["lc"], tiers=["area"], platform="devwii", build="debug light", timeout_s=5)
        self.assertTrue(tt.is_record(os.path.join(tt.REPO, "scripts", "chains", "lc34.txt")))
        self.assertFalse(tt.is_record(os.path.join(tt.REPO, "scripts", "chains", "lc_selftest.txt")))
        for chain in ("lc34.txt", "lc_mdec_ab.txt", "lc5_ape_def.txt", "lc_wii_speed_off.txt"):
            text = "\n".join(tt.problems(areas, [dict(wii, id="r", chain=chain)]))
            self.assertIn("r: scripts/chains/%s is a run record" % chain, text)
            self.assertIn("is a run record", "\n".join(tt.problems(areas, [dict(wii, id="r", chain=chain, judge="verdict")])))
            self.assertEqual(tt.problems(areas, [dict(wii, id="r", chain=chain, judge="report")]), [])
        d = tempfile.mkdtemp()
        try:   # the marker is a whole line: a comment that mentions #record is not one
            os.makedirs(os.path.join(d, "scripts", "chains"))
            for name, text in (("m.txt", "CHAIN\n#record\n60\nsd:/x\ny.cue\n"), ("c.txt", "CHAIN\n# not a #record\n60\nsd:/x\ny.cue\n")):
                with open(os.path.join(d, "scripts", "chains", name), "w", newline="\n") as f:
                    f.write(text)
            self.assertIn("run record", "\n".join(tt.problems(areas, [dict(wii, id="m", chain="m.txt")], repo=d)))
            self.assertEqual(tt.problems(areas, [dict(wii, id="c", chain="c.txt")], repo=d), [])
        finally:
            shutil.rmtree(d, ignore_errors=True)
        _, tests = tt.load()   # the manifest itself names no record in a judged test (load() would raise)
        self.assertTrue(all(t.get("judge") == "report" or not tt.is_record(os.path.join(tt.REPO, "scripts", "chains", t["chain"]))
                            for t in tests if t.get("chain")))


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
        self.assertEqual(got["docs"], ["Docs/testing/CHAINS.md"])
        self.assertEqual(tt.areas_for(["src/core/psxmem.h", "src/core/ppc/ppc.c", "src/wii/fileBrowser/smb2dev.h"], areas),
                         {"cpu": ["src/core/psxmem.h", "src/core/ppc/ppc.c"], "smb": ["src/wii/fileBrowser/smb2dev.h"]})

    def test_every_tracked_file_has_an_area(self):
        areas, _ = tt.load()
        files = tt.git_lines("ls-files")
        if not files:
            self.skipTest("not a git checkout")
        self.assertTrue(any(f.startswith("src/") for f in files) and any(f.startswith("deps/") for f in files))
        lost = tt.unmapped(files, areas)
        self.assertEqual(lost, [], "tracked files that map to no area: add them to [area.*].paths in tests/manifest.toml")

    def test_changed_plan(self):
        areas, tests = tt.load()
        untested = tt.untested_areas()
        self.assertIn("docs", untested)
        picked, extra, lost = tt.changed_plan(["src/wii/lc.c", "Docs/testing/CHAINS.md"], areas, tests, untested)
        self.assertIn("lc_frames_hw", {t["id"] for t in picked})
        self.assertEqual(lost, [])
        self.assertEqual([(e["id"], e["allowed"]) for e in extra], [("area_docs", True)])
        self.assertEqual(tt.tier_result([dict(status="PASS")] + extra, "area"), "PASS")
        # a file no area claims: printed and one SKIP that is not allowed, so the tier is INCOMPLETE, never PASS
        picked, extra, lost = tt.changed_plan(["src/wii/lc.c", "newdir/thing.c"], areas, tests, untested)
        self.assertEqual(lost, ["newdir/thing.c"])
        self.assertEqual(extra[-1]["id"], "unmapped")
        self.assertIn("newdir/thing.c", extra[-1]["reason"])
        self.assertEqual(tt.tier_result([dict(status="PASS")] + extra, "area"), "INCOMPLETE")
        # an area with no tests and no `untested`: not allowed either
        _, extra, _ = tt.changed_plan(["x.c"], {"bare": ["x.c"]}, tests, {})
        self.assertEqual([(e["id"], e["allowed"]) for e in extra], [("area_bare", False)])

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

    # run_verdict.py's reason and audio_silence.judge's compare lines, as a share-vs-card chain writes them
    WORSE = ["audio: a share game is audibly worse than its card control, or played no XA"]
    SIL = "audio: Game of Life, The: share %d audible silences >20 ms (guest 1, host 0; 0/0/0/1/0 by x ms) vs card 0%s"

    def test_report_measurement_over_the_reference_is_reported(self):
        t = dict(id="t", judge="report")
        st, why = tt.judge(t, run_dir("CHECK", reasons=self.WORSE, compare=[self.SIL % (5, " -- WORSE")]))
        self.assertEqual(st, "REPORTED")
        self.assertIn("share 5 audible silences", why)
        self.assertEqual(tt.judge(t, run_dir("OK", compare=[self.SIL % (0, "")]))[0], "REPORTED")

    def test_report_correctness_checks_stay_judged(self):
        t = dict(id="t", judge="report")
        expect = "chain game 1: perf.log or its messages in tty.log lacks /^smbmnt: rounds=5 errors=0/"   # a failed #expect
        st, why = tt.judge(t, run_dir("CHECK", reasons=self.WORSE + [expect], compare=[self.SIL % (5, " -- WORSE")]))
        self.assertEqual(st, "FAIL")
        self.assertIn("smbmnt: rounds=5 errors=0", why)
        self.assertNotIn("audibly worse", why)
        self.assertEqual(tt.judge(t, run_dir("CHECK", reasons=["fatal: code=3"]))[0], "FAIL")
        self.assertEqual(tt.judge(dict(t, expect=["^lcdma: ok"]), run_dir("OK", "lcdma: fail\n", compare=[self.SIL % (0, "")]))[0],
                         "FAIL")
        for v in ("NO-RESULTS", "WII-LOST"):
            self.assertEqual(tt.judge(t, run_dir(v, compare=[self.SIL % (0, "")]))[0], v)

    def test_report_without_its_measurement_is_no_results(self):
        t = dict(id="t", judge="report")
        st, why = tt.judge(t, run_dir("OK"))
        self.assertEqual(st, "NO-RESULTS")
        self.assertIn("nothing measured", why)
        self.assertEqual(tt.judge(t, run_dir("RAN"))[0], "NO-RESULTS")
        gone = "audio: Game of Life, The: no XA played (share): nothing to judge"
        self.assertEqual(tt.judge(t, run_dir("CHECK", reasons=self.WORSE, compare=[gone]))[0], "NO-RESULTS")

    def test_judged_test_still_fails_on_the_silence_rule(self):
        self.assertEqual(tt.judge(dict(id="t"), run_dir("CHECK", reasons=self.WORSE, compare=[self.SIL % (5, " -- WORSE")]))[0],
                         "FAIL")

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
        ta = dict(t, expect_a=["^lc: mask=0 "])   # side A must show the cache off
        self.assertEqual(tt.judge(ta, b, ab=(0, "SAME", "ok", run_dir("RAN", "lc: mask=0 | stores=0\n")))[0], "PASS")
        self.assertEqual(tt.judge(ta, b, ab=(0, "SAME", "ok", run_dir("RAN", "lc: mask=3 | stores=0\n")))[0], "FAIL")
        st, why = tt.judge(ta, b, ab=(0, "SAME", "ok", a))
        self.assertEqual((st, why[:6]), ("NO-RESULTS", "run A:"))

    def test_same_dumps(self):
        t = dict(id="t", chain="lc_frames.txt", same_dumps=[1, 2], expect=["^lc: mask=0 ", "^lc: mask=3 "])
        log = "lc: mask=0 | x\nlc: mask=3 spu-gauss@0000+2048 | x\n"
        names = tt.dump_files(1, 4)
        self.assertEqual(names[:4], ["vram_g01.bin", "xfb_g01.bin", "vram_g01_d02.bin", "xfb_g01_d02.bin"])
        same = lambda f: f.replace("_g01", "_g02")
        d = run_dir("RAN", log)   # game 2 wrote what game 1 wrote
        for g1 in tt.dump_files(1, 4):
            body = xfb_bytes(seed=len(g1)) if g1.startswith("xfb") else b"vram " + g1.encode().replace(b"_g01", b"")
            Path(d, g1).write_bytes(body)
            Path(d, same(g1)).write_bytes(body)
        self.assertEqual(tt.judge(t, d), ("PASS", "8 dump pairs identical"))
        Path(d, "vram_g02_d03.bin").write_bytes(b"vram vram_d03.biX")
        st, why = tt.judge(t, d)
        self.assertEqual(st, "FAIL")
        self.assertIn("vram_g01_d03.bin and vram_g02_d03.bin differ", why)
        Path(d, "vram_g02_d03.bin").write_bytes(Path(d, "vram_g01_d03.bin").read_bytes())
        Path(d, "xfb_g02_d03.bin").write_bytes(xfb_bytes(seed=len("xfb_g01_d03.bin"), poke=[(300, 200)]))
        st, why = tt.judge(t, d)
        self.assertEqual(st, "FAIL")   # no xfb_mask: every pixel counts
        self.assertIn("xfb_g01_d03.bin / xfb_g02_d03.bin: differs at x=300 y=200", why)
        os.remove(os.path.join(d, "xfb_g02_d03.bin"))
        st, why = tt.judge(t, d)
        self.assertEqual(st, "NO-RESULTS")
        self.assertIn("no dump xfb_g02_d03.bin", why)
        Path(d, "xfb_g02_d03.bin").write_bytes(b"")   # an empty file is no dump either
        self.assertEqual(tt.judge(t, d)[0], "NO-RESULTS")
        e = run_dir("RAN", "lc: mask=3 x\n")   # the cache-off side is not in the log
        self.assertEqual(tt.judge(t, e)[0], "FAIL")

    def test_fps_overlay_mask(self):
        box = tt.overlay_box(640, 480)
        x0, y0, x1, y1 = box
        # the overlay's two lines (drawGX.c y 35 and 60, x 10) are inside, the game's picture below is not
        self.assertTrue(x0 <= 10 and y0 <= 35 and y1 >= 60 + 12 and y1 <= 100 and x1 < 640, box)
        # the first devwii run's overlay differences (2026-12-12): rows 36-68, x 18-311
        self.assertTrue(x0 <= 18 and x1 > 311 and y0 <= 36 and y1 > 68, box)
        self.assertEqual(tt.overlay_box(640, 240)[1::2], (int(35 * 240 / 480) - 2, -(-(60 + 12) * 240 // 480) + 2))
        base = xfb_bytes(seed=7)
        inside = xfb_bytes(seed=7, poke=[(x0 + 20, y0 + 5), (x1 - 1, y1 - 1)])
        self.assertEqual(tt.xfb_diff(base, base, "fps_overlay"), (None, ""))
        st, why = tt.xfb_diff(base, inside, "fps_overlay")
        self.assertIsNone(st)
        self.assertIn("2 pixels differ inside the fps_overlay box", why)
        self.assertEqual(tt.xfb_diff(base, inside, None)[0], "FAIL")   # no mask: the same bytes fail
        # the negative cases: one pixel just outside the box on each side is a FAIL
        for x, y in ((x1, y0 + 5), (x0 + 20, y1), (x0 + 20, 300), (639, 479)):
            st, why = tt.xfb_diff(base, xfb_bytes(seed=7, poke=[(x0 + 20, y0 + 5), (x, y)]), "fps_overlay")
            self.assertEqual(st, "FAIL", (x, y))
            self.assertIn("differs at x=%d y=%d, outside the fps_overlay box" % (x, y), why)
        # a dump of the wrong size, or a header that does not match it, is NO-RESULTS; another picture size is FAIL
        self.assertEqual(tt.xfb_diff(base, base[:-2], "fps_overlay")[0], "NO-RESULTS")
        self.assertEqual(tt.xfb_diff(base[:6], base, "fps_overlay")[0], "NO-RESULTS")
        self.assertEqual(tt.xfb_diff(base, xfb_bytes(h=240), "fps_overlay")[0], "FAIL")
        # in a test: the mask is named, applied to xfb pairs only
        t = dict(id="t", chain="lc_frames.txt", same_dumps=[1, 2], xfb_mask="fps_overlay")
        d = run_dir("RAN")
        for g1 in tt.dump_files(1, 4):
            Path(d, g1).write_bytes(xfb_bytes(seed=3) if g1.startswith("xfb") else b"vram")
            Path(d, g1.replace("_g01", "_g02")).write_bytes(
                xfb_bytes(seed=3, poke=[(x0 + 30, y0 + 10)]) if g1.startswith("xfb") else b"vram")
        st, why = tt.judge(t, d)
        self.assertEqual(st, "PASS")
        self.assertIn("4 xfb pairs differ inside it", why)
        Path(d, "vram_g02_d02.bin").write_bytes(b"vraX")   # VRAM has no mask
        self.assertEqual(tt.judge(t, d)[0], "FAIL")

    def test_overlay_lines_are_the_code(self):
        """The box follows these draw calls and formats: a change to one of them must change OVERLAY_LINES too."""
        root = SCRIPTS.parent
        draw = (root / "src/plugins/gpu/soft/drawGX.c").read_text(errors="replace")
        self.assertIn("IplFont_drawString(10,35,fpsInfo, 1.0, false);", draw)
        self.assertIn("IplFont_drawString(10,(24*i+60),text[i], 0.5, false);", draw)
        self.assertIn('"FPS %.1f  VPS %.2f  %d%%"', (root / "src/plugins/gpu/soft/oldGpuFps.c").read_text(errors="replace"))
        self.assertIn('"%dKB MEM1 (%dKB / %dKB MEM2)"', (root / "src/wii/DEBUG.c").read_text(errors="replace"))
        self.assertIn("pjL = -104; pjR = 744;", (root / "src/ui/libgui/IPLFont.cpp").read_text(errors="replace"))
        self.assertEqual([ln[:3] for ln in tt.OVERLAY_LINES], [(10, 35, 1.0), (10, 60, 0.5)])
        self.assertTrue(tt.font_advances(), "no release/sd/wiistation/fonts/*.dat")


def xfb_bytes(w=640, h=480, seed=0, poke=()):
    """An xfb dump (8-byte header w, h, then YUYV) with a pattern; poke = pixels (x, y) to change."""
    import struct
    px = bytearray((i * 7 + seed) & 0xFF for i in range(w * h * 2))
    for x, y in poke:
        px[(y * w + x) * 2] ^= 0x55
    return struct.pack(">II", w, h) + bytes(px)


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

    def test_reported_passes_every_tier(self):
        r = lambda *s: [dict(status=x) for x in s]
        for tier in ("smoke", "area", "release"):
            self.assertEqual(tt.tier_result(r("PASS", "REPORTED", "REPORTED"), tier), "PASS")
            self.assertEqual(tt.tier_result(r("PASS", "REPORTED", "NO-RESULTS"), tier), "FAIL")
            self.assertEqual(tt.tier_result(r("REPORTED", "RAN"), tier), "INCOMPLETE")

    def run_twice(self, first, second, t=None):
        """with_rerun over a fake run that returns `first`, then `second` (status, reason)"""
        t = t or dict(id="t", rerun_on_fail=True)
        left, names = [first, second], []

        def fake(t, suffix=""):
            names.append(suffix)
            st, why = left.pop(0)
            return dict(status=st, reason=why, run=os.path.join("runs", "run" + suffix))
        return tt.with_rerun(fake, t), names

    def test_fail_then_pass_is_pass_rerun(self):
        r, names = self.run_twice(("FAIL", "planted"), ("PASS", ""))
        self.assertEqual((r["status"], names, r["runs"]),
                         ("PASS-RERUN", ["", "_r2"], [os.path.join("runs", "run"), os.path.join("runs", "run_r2")]))
        self.assertIn("run 1 FAIL [run]: planted", r["reason"])
        self.assertIn("[run_r2]", r["reason"])
        rows = [dict(status="PASS"), r]
        self.assertEqual(tt.tier_result(rows, "area"), "PASS")
        self.assertEqual(tt.tier_result(rows, "smoke"), "PASS")
        self.assertEqual(tt.tier_result(rows, "release"), "INCOMPLETE")   # a release passes first time

    def test_no_rerun_without_the_field_or_after_other_no_results(self):
        r, names = self.run_twice(("FAIL", "x"), ("PASS", ""), t=dict(id="t"))
        self.assertEqual((r["status"], names), ("FAIL", [""]))
        r, names = self.run_twice(("NO-RESULTS", "no verdict.json"), ("PASS", ""))
        self.assertEqual((r["status"], names), ("NO-RESULTS", [""]))
        r, names = self.run_twice(("PASS", ""), ("FAIL", "x"))
        self.assertEqual((r["status"], names), ("PASS", [""]))


if __name__ == "__main__":
    unittest.main()
