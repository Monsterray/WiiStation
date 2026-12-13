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


def cd_rows(n=100, per=2, skew=0, poke=None, stop=None):
    """n vblanks reading `per` sectors each from vblank skew on (to vblank stop): (ram, cycle, pc, cd, cdn, 0, 0); poke = a
    sector count whose hash is wrong"""
    rows, h, cdn = [], 0, 0
    for v in range(n):
        if v >= skew and (stop is None or v < stop):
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

    def test_s1_share_game_must_read_enough_of_the_card_game(self):
        chain = CHAIN.replace("100", "300")
        st, why = sc.same_cd(run(a=cd_rows(n=300, stop=100), b=cd_rows(n=300), chain=chain), 1, 2)   # 200 of 600: 33%
        self.assertEqual(st, "NO-RESULTS")
        self.assertIn("the share game 1 read 200 sectors, the card game 2 600 (33%); at least 40%", why)
        st, why = sc.same_cd(run(a=cd_rows(n=300, stop=125), b=cd_rows(n=300), chain=chain), 1, 2)   # 250 of 600: 42%
        self.assertIsNone(st, why)
        self.assertIn("share read 250 of the card's 600 sectors", why)


RECON = "CHAIN\n100\nsmb:/%s\nSome Game.cue\n100\nsmb:/%s\nSome Game.cue\n" % (SHARE, SHARE)


def drop_run(a, b, line="smbdrop: vblank=28 at=30 pending=1 fd=1 ret=0"):
    """an S3 run: game 1 (a) has the smbdrop line, game 2 (b) has none"""
    return run(line + "\n" + end(1) + end(2), a=a, b=b, chain=RECON)


class SameCdAfterDrop(unittest.TestCase):
    """S3: the bytes compared must include those the dropped game got after the drop (the reconnect's)."""

    def test_reads_after_the_drop_pass(self):
        st, why = sc.same_cd(drop_run(cd_rows(), cd_rows()), 1, 2)
        self.assertIsNone(st, why)
        self.assertIn("70 of them after the drop at vblank 30 (sector 60)", why)

    def test_no_reads_after_the_drop_fails(self):
        st, why = sc.same_cd(drop_run(cd_rows(stop=30), cd_rows()), 1, 2)   # every match is before the drop
        self.assertEqual(st, "FAIL")
        self.assertIn("after the drop at vblank 30 (sector 60) game 1 read 0 more sectors, game 2 (no drop) 140", why)

    def test_all_matches_before_the_drop_do_not_pass(self):
        # the dropped game reads on, the other game stops: nothing after the drop to compare
        st, why = sc.same_cd(drop_run(cd_rows(), cd_rows(stop=30)), 1, 2)
        self.assertEqual(st, "NO-RESULTS")
        self.assertIn("only 0 sector counts in common after the drop", why)
        st, why = sc.same_cd(drop_run(cd_rows(), cd_rows(), "smbdrop: vblank=90 at=90 pending=0 fd=1 ret=0"), 1, 2)
        self.assertEqual(st, "NO-RESULTS")   # a drop too late: 10 counts after it

    def test_older_line_without_at_uses_vblank(self):
        st, why = sc.same_cd(drop_run(cd_rows(), cd_rows(), "smbdrop: vblank=40 fd=1 ret=0"), 1, 2)
        self.assertIsNone(st, why)
        self.assertIn("60 of them after the drop at vblank 40 (sector 80)", why)


def sector_bytes(s):
    return bytes(((s * 7 + i * 13) ^ (s >> 3)) & 0xFF for i in range(2352))


def windows(n, extra=(), start=100):
    """n reads the way Game of Life streams: windows of 4 sectors, each starting 3 on (190334-190337, back to 190335 ...);
    a window whose number is in extra reads one sector more before the seek back (the drive delivered it in time)"""
    out, s, w = [], start, 0
    while len(out) < n:
        out += list(range(s, s + 4 + (w in extra)))
        s, w = s + 3, w + 1
    return out[:n]


def reads_run(reads_a, reads_b, perf="", poke=None, per=2, vblanks=100, chain=RECON):
    """a run with vsig_NN.bin and cds_NN.bin of two games reading these sectors, `per` a vblank; poke = (game, read
    index): that read gets other bytes"""
    d = run(perf, chain=chain)
    for g, reads in ((1, reads_a), (2, reads_b)):
        rows, recs, h, cdn = [], [], 0, 0
        for v in range(vblanks):
            for _ in range(per):
                if cdn < len(reads):
                    s = reads[cdn]
                    b = sector_bytes(s) if poke != (g, cdn) else bytes(2352)
                    hs = sc.fnv(b)
                    h ^= s
                    for x in b:
                        h = ((h ^ x) * 16777619) & 0xFFFFFFFF
                    recs.append((s, hs, v + 1))
                    cdn += 1
            rows.append((v, v, 0x80010000, h, cdn, 0, 0))
        Path(d, "vsig_%02d.bin" % g).write_bytes(vsig(rows))
        Path(d, "cds_%02d.bin" % g).write_bytes(struct.pack(">2I", sc.CDS_MAGIC, len(recs))
                                                 + b"".join(struct.pack(">3I", *r) for r in recs))
    return d


def library_with(sectors):
    """a $GAME_LIBRARY with games/Some Game/Some Game.cue naming one .bin of these many sectors"""
    lib = tmp()
    g = Path(lib, "games", "Some Game")
    g.mkdir(parents=True)
    Path(g, "Some Game.cue").write_text('FILE "Some Game.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')
    Path(g, "Some Game.bin").write_bytes(b"".join(sector_bytes(s) for s in range(sectors)))
    return lib


class SameSectors(unittest.TestCase):
    """same_cd with cds_NN.bin: per sector, whatever order the guest asked for them in (tt1212_210641_smb_reconnect_hw)."""

    def test_one_more_sector_before_a_seek_back_passes(self):
        """The LRWii FAIL of 2026-12-12: the same sectors with the same bytes, but one game read one sector more in one
        window, so from there on the running hash parts. Per sector it is the same disc."""
        d = reads_run(windows(200), windows(200, extra={30}))
        os.remove(os.path.join(d, "cds_01.bin"))
        st, why = sc.same_cd(d, 1, 2, lib="")   # the running hash alone: the false FAIL
        self.assertEqual(st, "FAIL", why)
        st, why = sc.same_cd(reads_run(windows(200), windows(200, extra={30})), 1, 2, lib="")
        self.assertIsNone(st, why)
        self.assertIn("read order parts at read 125 (sector 193 against 194; not judged", why)

    def test_other_bytes_for_a_sector_both_read_fail(self):
        st, why = sc.same_cd(reads_run(windows(200), windows(200, extra={30}), poke=(2, 150)), 1, 2, lib="")
        self.assertEqual(st, "FAIL")
        self.assertIn("disc bytes differ: sector", why)

    def test_one_game_reading_a_sector_twice_with_other_bytes_fails(self):
        st, why = sc.same_cd(reads_run(windows(200), windows(200), poke=(1, 4)), 1, 2, lib="")   # read 5 = sector 103 again
        self.assertEqual(st, "FAIL")
        self.assertIn("game 1 read sector 103 twice with other bytes (reads 4 and 5", why)

    def test_library_copy(self):
        lib = library_with(400)
        st, why = sc.same_cd(reads_run(windows(200), windows(200)), 1, 2, lib=lib)
        self.assertIsNone(st, why)
        self.assertIn("every read of games 1 and 2 the library copy's bytes", why)
        # a sector only game 1 read, with other bytes: no other game to compare with, the library copy catches it
        a = windows(200)
        a[199] = 390
        st, why = sc.same_cd(reads_run(a, windows(200), poke=(1, 199)), 1, 2, lib=lib)
        self.assertEqual(st, "FAIL")
        self.assertIn("game 1 read 200 (vblank 100): sector 390 does not hold the library copy's bytes", why)

    def test_drop_counts_checked_reads_after_it(self):
        line = "smbdrop: vblank=28 at=30 pending=1 fd=1 ret=0\n" + end(1) + end(2)
        st, why = sc.same_cd(reads_run(windows(200), windows(200), perf=line), 1, 2, lib="")
        self.assertIsNone(st, why)
        self.assertIn("140 checked reads after the drop at vblank 30 (read 60)", why)
        st, why = sc.same_cd(reads_run(windows(60), windows(200), perf=line), 1, 2, lib="")   # game 1 stops at the drop
        self.assertEqual(st, "FAIL")
        self.assertIn("game 1 read 0 more sectors, game 2 (no drop) 140: the disc did not come after the reconnect", why)
        st, why = sc.same_cd(reads_run(windows(200), windows(60), perf=line), 1, 2, lib="")
        self.assertEqual(st, "NO-RESULTS")
        self.assertIn("only 1 checked reads after the drop", why)   # sector 145: game 1 starts its next window on game 2's last read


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

    def test_report_reports_the_factor_and_judges_the_rest(self):
        """judge = "report" (S2, S4): over the reference's factor is REPORTED, a mount round in error or a missing line
        is not"""
        old, sc.library = sc.library, lambda: self.lib
        self.addCleanup(setattr, sc, "library", old)
        sc.make_ref("mount", "lrwii", [run(MNT % (0, c) + end(1)) for c in (2000, 2200, 2400)], self.lib)
        sc.make_ref("latency", "devwii", [run(lat_lines([10] * 9 + [p]) + end(1)) for p in (20, 30, 40)], self.lib)
        mnt = dict(id="s2", judge="report", smb_ref="mount", platform="lrwii")
        st, why = tt.judge(mnt, run(MNT % (0, 9000) + end(1)))   # 4x the median: only the factor
        self.assertEqual(st, "REPORTED", why)
        self.assertIn("over the reference (reported): game 1: connect p90 9000 us > 2.0 x the lrwii median", why)
        self.assertEqual(tt.judge(mnt, run(MNT % (0, 2000) + end(1))), ("REPORTED", "mount rounds within 2.0x of lrwii's "
                                                                     "medians: connect 2 ms login 40 ms list 30 ms stat 5 ms open 8 ms"))
        st, why = tt.judge(mnt, run(MNT % (2, 2000) + end(1)))   # a round in error is a failed check, not a measurement
        self.assertEqual((st, why), ("FAIL", "game 1: 2 mount rounds in error (smbmnt: lines)"))
        self.assertEqual(tt.judge(mnt, run("wall: x\n" + end(1)))[0], "NO-RESULTS")
        self.assertEqual(tt.judge(dict(mnt, judge="verdict"), run(MNT % (0, 9000) + end(1)))[0], "FAIL")   # judged: a FAIL
        lat = dict(id="s4", judge="report", smb_ref="latency", platform="devwii")
        self.assertEqual(tt.judge(lat, run(lat_lines([10] * 9 + [200]) + end(1)))[0], "REPORTED")
        self.assertEqual(tt.judge(lat, run("wall: x\n" + end(1)))[0], "NO-RESULTS")

    def test_histogram_shows_the_delayed_ack_steps(self):
        h, cl = sc.histogram([12, 15, 41, 44, 205, 400])
        self.assertEqual(h, "10-19:2 40-49:2 200-209:1 300+:1")
        self.assertEqual(cl, "35-49 ms: 2, 190-229 ms: 1")


STREAM_CHAIN = ("CHAIN\n# verdict: audio off\n60 B=1 SmbBench=1\nsmb:/%s\nSome Game.cue\n2400 B=1\nsmb:/%s\nSome Game.cue\n"
                "2400 B=1\nsd:/wiistation/isos/Some Game\nSome Game.cue\n" % (SHARE, SHARE))


def stream_run(share, card=0, p50=28, xa=500, long_share=None, slow=0, bench=True, samples=()):
    """an S5 run: game 1 the SmbBench gate (16 KB 1-in-flight p50 `p50` ms, twice; `samples`: per round, the request
    times of its "smbbench_ms:" line), game 2 the share with `share` silences (long_share of them 100-249 ms, the rest
    20-49) and `slow` of 10 traced replies at 150 ms, game 3 the card"""
    ls = share if long_share is None else long_share
    g1 = "".join("smbbench_ms: round=%d depth=1 req=16384 %s\n" % (i + 1, ",".join(map(str, ms))) for i, ms in enumerate(samples))
    g1 += ("smbbench: round=%d depth=1 req=16384 n=50 fail=0 kibs=400 p50_ms=%d p90_ms=1 max_ms=1 start=0 reqs=1 bytes=1 crc=0\n"
           % (1, p50) + "smbbench: round=2 depth=1 req=16384 n=50 fail=0 kibs=400 p50_ms=%d p90_ms=1 start=0\n" % p50) if bench else ""
    tr = "".join("smbtr: #%d +0ms sec=0 len=16384 far pend=0 lat=%dms ev=-\n" % (i, 150 if i < slow else 30) for i in range(10))
    blk = lambda n, s, l: ("--- perf\nxa: sectors=%d\nsilence: min_ms=20 total=%d guest=%d host=0 guest_hist=%d/0/%d/0/0 "
                           "host_hist=0/0/0/0/0\n=== chain %d/3 end vblanks=2400 set=B=1 at=x rom=Some Game.cue ===\n"
                           % (xa, s, s, s - l, l, n))
    log = (g1 + "--- perf\nxa: sectors=0\n=== chain 1/3 end vblanks=60 set=B=1,SmbBench=1 at=x rom=Some Game.cue ===\n"
           + tr + blk(2, share, ls) + blk(3, card, 0))
    return run(log, chain=STREAM_CHAIN)


class Stream(unittest.TestCase):
    """S5 smb_stream: the link gate, k extra silences from the stored reference, the >= 100 ms counts reported."""

    def setUp(self):
        self.lib = tmp()
        _, self.ref = sc.make_ref("stream", "lrwii", [stream_run(x) for x in (1, 0, 0, 19)], self.lib)
        self.old = sc.library
        sc.library = lambda: self.lib

    def tearDown(self):
        sc.library = self.old

    def test_reference_keeps_k_floor_and_values(self):
        self.assertEqual((self.ref["k"], self.ref["min_kibs"], self.ref["extra_per_run"]), (2, 380, [1, 0, 0, 19]))
        self.assertEqual(self.ref["stats"]["extra"]["max"], 19)
        self.assertEqual(self.ref["provenance"]["wii"], "lrwii")

    def test_within_k_passes_and_reports_long_silences(self):
        r = stream_run(2, long_share=1, slow=3)
        st, why = sc.judge_ref("stream", "lrwii", r, self.lib)
        self.assertIsNone(st, why)
        self.assertIn("link 571 KiB/s", why)
        self.assertIn(">= 100 ms: share 1 card 0; share replies >= 100 ms: 3 of 10", why)
        f = json.loads(Path(r, "smb_stream.json").read_text())
        self.assertEqual((f["status"], f["kibs"], f["pairs"][0]["extra"], f["pairs"][0]["long_share"]), ("PASS", 571, 2, 1))

    def test_planted_three_extra_fails(self):
        st, why = sc.judge_ref("stream", "lrwii", stream_run(3, card=0), self.lib)
        self.assertEqual(st, "FAIL")
        self.assertIn("more than 2 extra", why)
        self.assertIsNone(sc.judge_ref("stream", "lrwii", stream_run(5, card=3), self.lib)[0])   # +2 over a noisy card

    def test_k_comes_from_the_reference(self):
        path = sc.ref_path("stream", "lrwii", self.lib)
        Path(path).write_text(json.dumps(dict(self.ref, k=0, min_kibs=600)))
        self.assertEqual(sc.judge_ref("stream", "lrwii", stream_run(1, p50=20), self.lib)[0], "FAIL")
        self.assertEqual(sc.judge_ref("stream", "lrwii", stream_run(0, p50=28), self.lib)[0], "NO-RESULTS")   # 571 < 600

    def test_link_rate_is_the_median_of_every_request(self):
        # rounds of 10 requests at 49 ms and 30 at 28 ms: every request's median is 28 ms (571 KiB/s); the median of the two
        # rounds' p50s would be 38.5 ms (415 KiB/s)
        r = stream_run(0, p50=40, samples=([49] * 10, [28] * 30))
        self.assertEqual(sc.link_rate(r), (571, 28))
        self.assertEqual(sc.link_rate(stream_run(0, p50=40)), (400, 40))   # no smbbench_ms lines: the rounds' p50s

    def test_slow_link_missing_gate_or_audio_is_no_results(self):
        st, why = sc.judge_ref("stream", "lrwii", stream_run(9, p50=140), self.lib)
        self.assertEqual(st, "NO-RESULTS")
        self.assertIn("link too slow: 114 KiB/s", why)
        self.assertEqual(sc.judge_ref("stream", "lrwii", stream_run(0, bench=False), self.lib)[0], "NO-RESULTS")
        self.assertEqual(sc.judge_ref("stream", "lrwii", stream_run(0, xa=0), self.lib)[0], "NO-RESULTS")
        self.assertEqual(sc.judge_ref("stream", "devwii", stream_run(0), self.lib)[0], "NO-RESULTS")   # no devwii reference

    def runner(self, runs):
        """with_rerun over a fake run_wii that hands out these run folders in order, judged by the real judge"""
        t = dict(id="smb_stream", platform="lrwii", chain="smb_stream.txt", smb_ref="stream", rerun_on_fail=True)
        left, names = list(runs), []

        def fake(t, out, dol, stamp, suffix=""):
            names.append(suffix)
            d = left.pop(0)
            st, why = tt.judge(t, d)
            return dict(status=st, reason=why, run=d)
        return tt.with_rerun(fake, t, "out", "x.dol", "s"), names

    def test_rerun_fail_twice_is_fail(self):
        r, names = self.runner([stream_run(3), stream_run(4)])
        self.assertEqual((r["status"], names), ("FAIL", ["", "_r2"]))
        self.assertIn("failed twice", r["reason"])
        self.assertEqual(len(r["runs"]), 2)

    def test_rerun_fail_then_pass_is_pass_rerun(self):
        a, b = stream_run(3), stream_run(1)
        r, _ = self.runner([a, b])
        self.assertEqual(r["status"], "PASS-RERUN")
        self.assertIn("passed on the rerun after a FAIL", r["reason"])
        self.assertIn(os.path.basename(a), r["reason"])
        self.assertIn(os.path.basename(b), r["reason"])
        self.assertEqual(r["runs"], [a, b])
        self.assertEqual(tt.tier_result([r], "area"), "PASS")
        self.assertEqual(tt.tier_result([r], "release"), "INCOMPLETE")

    def test_slow_link_reruns_once(self):
        a, b = stream_run(9, p50=140), stream_run(1)
        r, names = self.runner([a, b])
        self.assertEqual((r["status"], names, r["runs"]), ("PASS-RERUN", ["", "_r2"], [a, b]))
        self.assertIn("passed on the rerun after the link was too slow", r["reason"])
        self.assertIn("run 1 NO-RESULTS [%s]: link too slow: 114 KiB/s" % os.path.basename(a), r["reason"])
        r, names = self.runner([stream_run(9, p50=140), stream_run(0, p50=140)])
        self.assertEqual((r["status"], names), ("NO-RESULTS", ["", "_r2"]))
        self.assertTrue(r["reason"].startswith("link too slow twice"), r["reason"])
        r, names = self.runner([stream_run(9, p50=140), stream_run(4)])   # slow, then over k: the rerun's FAIL
        self.assertEqual((r["status"], names), ("FAIL", ["", "_r2"]))

    def test_slow_link_text_is_what_the_runner_matches(self):
        st, why = sc.judge_ref("stream", "lrwii", stream_run(0, p50=140), self.lib)
        self.assertEqual(st, "NO-RESULTS")
        self.assertIn(tt.LINK_SLOW, why)

    def test_report_stream_over_k_is_reported(self):
        t = dict(id="ctr", judge="report", smb_ref="stream", platform="lrwii")
        st, why = tt.judge(t, stream_run(5, card=0))
        self.assertEqual(st, "REPORTED", why)
        self.assertIn("over the reference (reported)", why)

    def test_pass_is_not_rerun(self):
        r, names = self.runner([stream_run(0)])
        self.assertEqual((r["status"], names), ("PASS", [""]))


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
        self.assertEqual(tt.problems(areas, [dict(base, id="s5", platform="lrwii", smb_ref="stream", rerun_on_fail=True)]), [])
        self.assertIn("e: rerun_on_fail = true", "\n".join(tt.problems(areas, [dict(base, id="e", platform="lrwii",
                                                                                  rerun_on_fail=2)])))


if __name__ == "__main__":
    unittest.main()
