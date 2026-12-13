"""Host test of the share tests' judges (scripts/smb_check.py, tests/manifest.toml area smb): each judgment passes on a
good run and fails on a planted difference (Docs/testing/TEST_TIERS.md rule 4), and a missing line, file or reference is
NO-RESULTS. Run: python3 tests/smb_check_test.py"""
import json
import os
import random
import shutil
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
import smb_check as sc  # noqa: E402
import test_tier as tt  # noqa: E402

DIRS = []
SHARE = "Modding Systems/PSX/ROMs/Some Game"


def tearDownModule():
    for d in DIRS:
        shutil.rmtree(d, ignore_errors=True)


def tmp():
    d = tempfile.mkdtemp()
    DIRS.append(d)
    return d


CHAIN = ("CHAIN\n100 SmbBench=1\nsmb:/%s\nSome Game.cue\n100\nsd:/wiistation/isos/Some Game\nSome Game.cue\n" % SHARE)


def end(n):
    return "=== chain %d/2 end vblanks=100 set=x at=y rom=Some Game.cue ===\n" % n


def vsig(rows):
    """a VSG2 file: ram, cycle, pc, cd, cdn, jitb, cleans per vblank"""
    return struct.pack(">2I", 0x56534732, len(rows)) + b"".join(struct.pack(">7I", *r) for r in rows)


def cd_rows(n=100, per=2, skew=0, poke=None):
    """n vblanks reading `per` sectors each from vblank skew on: (ram, cycle, pc, cd, cdn, 0, 0); poke = a sector count
    whose hash is wrong"""
    rows, h, cdn = [], 0, 0
    for v in range(n):
        if v >= skew:
            for _ in range(per):
                cdn += 1
                h = (h * 16777619 + cdn) & 0xFFFFFFFF
        rows.append((v + skew, v, 0x80010000, h ^ (1 if cdn == poke else 0), cdn, 0, 0))
    return rows


def run(perf="", a=None, b=None, chain=CHAIN):
    d = tmp()
    Path(d, "chain.txt").write_text(chain, newline="\n")
    Path(d, "perf.log").write_text("# run started x\n# version 6.0.0 probes vsig=1\n" + perf, newline="\n")
    Path(d, "verdict.json").write_text(json.dumps(dict(status="OK", reasons=[])))
    if a is not None:
        Path(d, "vsig_01.bin").write_bytes(vsig(a))
    if b is not None:
        Path(d, "vsig_02.bin").write_bytes(vsig(b))
    return d


class SameCd(unittest.TestCase):
    def test_same_bytes_on_other_timing_pass(self):
        st, why = sc.same_cd(run(a=cd_rows(), b=cd_rows(skew=3)), 1, 2)   # the share game reads 3 vblanks later
        self.assertIsNone(st, why)
        self.assertIn("ram/cycle/pc part at vblank 1 (not judged", why)

    def test_planted_difference_fails(self):
        st, why = sc.same_cd(run(a=cd_rows(), b=cd_rows(poke=60)), 1, 2)
        self.assertEqual(st, "FAIL")
        self.assertIn("after 60 sectors", why)

    def test_missing_short_or_sparse_is_no_results(self):
        self.assertEqual(sc.same_cd(run(a=cd_rows()), 1, 2)[0], "NO-RESULTS")            # no vsig_02
        self.assertEqual(sc.same_cd(run(a=cd_rows(), b=cd_rows(n=90)), 1, 2)[0], "NO-RESULTS")   # game 2 cut off
        st, why = sc.same_cd(run(a=cd_rows(per=0), b=cd_rows(per=0)), 1, 2)   # nothing read
        self.assertEqual(st, "NO-RESULTS")
        self.assertIn("sector counts in common", why)

    def test_through_the_runner(self):
        t = dict(id="t", chain="smb_reconnect.txt", same_cd=[1, 2])
        self.assertEqual(tt.judge(t, run(a=cd_rows(), b=cd_rows()))[0], "PASS")
        self.assertEqual(tt.judge(t, run(a=cd_rows(), b=cd_rows(poke=10)))[0], "FAIL")


def bench_lines(data, start, reqs, req, crc=None, size=None, fail=0):
    with tempfile.TemporaryFile() as f:
        f.write(data)
        good = sc.bench_sum(f, len(data), start, reqs, req)
    return ('smbbench: file="%s/Some Game.bin" size=%d pump_poll_ms=5\n' % (SHARE, size or len(data)) +
            "smbbench: round=1 depth=4 req=%d n=%d fail=%d kibs=1 p50_ms=1 p90_ms=1 max_ms=1 hist_ms=<20/<40/<80/<160/<320/more:"
            "1/0/0/0/0/0 recvs=1 recv_ms=1 recv_kib=1 wait_ms=1 elapsed_ms=1 start=%d reqs=%d bytes=%d crc=%08x\n"
            % (req, reqs, fail, start, reqs, reqs * req, good if crc is None else crc))


class Crc(unittest.TestCase):
    def setUp(self):
        self.lib = tmp()
        os.makedirs(os.path.join(self.lib, "games", "Some Game"))
        self.data = random.Random(7).randbytes(200000)
        Path(self.lib, "games", "Some Game", "Some Game.bin").write_bytes(self.data)

    def test_the_library_copy_passes_and_wraps(self):
        # 7 requests of 32 KB from 150000: the second wraps to 0 (182768 + 32768 > 200000), as bench_pattern does
        log = bench_lines(self.data, 150000, 7, 32768) + end(1) + end(2)
        st, why = sc.crc(run(log), self.lib)
        self.assertIsNone(st, why)
        with tempfile.TemporaryFile() as f:
            f.write(self.data)
            s = sc.bench_sum(f, len(self.data), 150000, 2, 32768)
        want = (zlib.crc32(self.data[150000:182768], 150000) + zlib.crc32(self.data[0:32768], 0)) & 0xFFFFFFFF
        self.assertEqual(s, want)

    def test_planted_byte_fails(self):
        bad = bytearray(self.data)
        bad[1000] ^= 1
        st, why = sc.crc(run(bench_lines(bytes(bad), 0, 3, 16384) + end(1) + end(2)), self.lib)
        self.assertEqual(st, "FAIL")
        self.assertIn("share sum", why)

    def test_other_file_failures_or_no_results(self):
        self.assertEqual(sc.crc(run(bench_lines(self.data, 0, 3, 16384, size=123) + end(1) + end(2)), self.lib)[0], "FAIL")
        self.assertEqual(sc.crc(run(bench_lines(self.data, 0, 3, 16384, fail=1) + end(1) + end(2)), self.lib)[0], "FAIL")
        self.assertEqual(sc.crc(run(bench_lines(self.data, 0, 3, 16384) + end(1) + end(2)), tmp())[0], "NO-RESULTS")
        self.assertEqual(sc.crc(run("wall: x\n" + end(1) + end(2)), self.lib)[0], "NO-RESULTS")
        old = bench_lines(self.data, 0, 3, 16384).replace(" start=0 reqs=3 bytes=49152 crc=", " x=")
        self.assertEqual(sc.crc(run(old + end(1) + end(2)), self.lib)[0], "NO-RESULTS")   # a build before crc=


MNT = ("smbmnt: rounds=5 errors=%d connect_p90_us=%d login_p90_us=40000 list_p90_us=30000 stat_p90_us=5000 "
       "open_p90_us=8000 n=40 stat_n=100\n")


def lat_lines(ms):
    return "smbbench_ms: round=1 depth=1 req=16384 %s\nsmbbench_ms: round=1 depth=4 req=16384 900,900\n" % ",".join(map(str, ms))


class Refs(unittest.TestCase):
    def setUp(self):
        self.lib = tmp()

    def test_mount(self):
        self.assertEqual(sc.judge_ref("mount", "lrwii", run(MNT % (0, 2000) + end(1)), self.lib)[0], "NO-RESULTS")   # no ref
        refs = [run(MNT % (0, c) + end(1)) for c in (2000, 2200, 2400)]
        path, ref = sc.make_ref("mount", "lrwii", refs, self.lib)
        self.assertTrue(path.endswith(os.path.join("refs", "smb_mount", "lrwii.json")))
        self.assertEqual((ref["n"], ref["stats"]["connect"]["median"]), (3, 2200))
        self.assertEqual(ref["provenance"]["wii"], "lrwii")
        self.assertIsNone(sc.judge_ref("mount", "lrwii", run(MNT % (0, 4400) + end(1)), self.lib)[0])
        st, why = sc.judge_ref("mount", "lrwii", run(MNT % (0, 4401) + end(1)), self.lib)   # just over 2x
        self.assertEqual(st, "FAIL")
        self.assertIn("connect p90 4401 us", why)
        self.assertEqual(sc.judge_ref("mount", "lrwii", run(MNT % (1, 2000) + end(1)), self.lib)[0], "FAIL")   # a round failed
        self.assertEqual(sc.judge_ref("mount", "lrwii", run("wall: x\n" + end(1)), self.lib)[0], "NO-RESULTS")
        self.assertEqual(sc.judge_ref("mount", "devwii", run(MNT % (0, 2000) + end(1)), self.lib)[0], "NO-RESULTS")   # other Wii

    def test_latency(self):
        refs = [run(lat_lines([10] * 9 + [p90]) + end(1)) for p90 in (20, 30, 40)]
        _, ref = sc.make_ref("latency", "devwii", refs, self.lib)
        self.assertEqual(ref["stats"]["p90_16k"]["median"], 30)
        self.assertIsNone(sc.judge_ref("latency", "devwii", run(lat_lines([10] * 9 + [45]) + end(1)), self.lib)[0])
        self.assertEqual(sc.judge_ref("latency", "devwii", run(lat_lines([10] * 9 + [46]) + end(1)), self.lib)[0], "FAIL")
        self.assertEqual(sc.judge_ref("latency", "devwii", run("wall: x\n" + end(1)), self.lib)[0], "NO-RESULTS")

    def test_histogram_shows_the_delayed_ack_steps(self):
        h, cl = sc.histogram([12, 15, 41, 44, 205, 400])
        self.assertEqual(h, "10-19:2 40-49:2 200-209:1 300+:1")
        self.assertEqual(cl, "35-49 ms: 2, 190-229 ms: 1")


class Manifest(unittest.TestCase):
    def test_fields_are_checked(self):
        areas = {"smb": ["x"]}
        base = dict(area=["smb"], tiers=["area"], build="debug light", timeout_s=5, chain="smb_bytes.txt")
        text = "\n".join(tt.problems(areas, [dict(base, id="a", platform="dolphin", same_cd=[1, 1]),
                                             dict(base, id="b", platform="dolphin", smb_crc=1),
                                             dict(base, id="c", platform="dolphin", smb_ref="mount"),
                                             dict(base, id="d", platform="lrwii", smb_ref="speed")]))
        for want in ("a: same_cd", "b: smb_crc", "c: smb_ref", "d: smb_ref"):
            self.assertIn(want, text)
        self.assertEqual(tt.problems(areas, [dict(base, id="ok", platform=["lrwii", "devwii"], smb_ref="latency",
                                                  same_cd=[1, 2], smb_crc=True)]), [])


if __name__ == "__main__":
    unittest.main()
