"""Host test of scripts/benchdb.py: python -m unittest tests/benchdb_test.py

The logs are lines of real runs (.runs/hw_smb_ab and .runs/smb_sd_smb, 2026-10-08); the database is in memory.
"""
import os
import pathlib
import sys
import tempfile
import time
import unittest
from unittest import mock

REPO = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
os.environ["WSX_BENCHDB"] = ":memory:"   # before the import: never the real store
import benchdb  # noqa: E402

RUN = "# run started 2026-10-08 12:51:55, build Oct  8 2026 12:39:42\n"
GAME = """--- perf frames=4 ---
fixes: dwActFixes=00008000 cdrom=SCUS94423
wall: wall_us=9916017 vblanks=600 pal=0 nested=15399
inside: limit_us=6847996 limit=556 target=1666 spu_us=236763 spu=7350 hw_us=242819 hw=1845238 hw_gpu_us=157699
mem2map: arena2_used_kb=0 of 1883 | lightrec_code_kb=167 peak=167 of 1536 | mem1_min_kb=2371
"""
END1 = "=== chain 1/3 end vblanks=600 set=CdPrefetch=0 at=2026-10-08T12:52:05 rom=.cue ===\n"
END2 = "=== chain 2/3 end vblanks=600 at=2026-10-08T12:52:17 rom=Ape Escape [U] [SCUS-94423].cue ===\n"
STOPPED = """--- perf frames=0 ---
fixes: dwActFixes=00008000 cdrom=SCUS94423
wall: wall_us=2756 vblanks=0 pal=0 nested=0
mem2map: arena2_used_kb=0 of 1883 | lightrec_code_kb=0 peak=167 of 1536 | mem1_min_kb=2371
"""
REASON = "code=0x82 pc=800a3660 cycle=952 vblank=0 Lightrec: fault 6 at 800a3660 (block 00000000)"
FATAL = "fatal: " + REASON + "\n"


class Case(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = pathlib.Path(tmp.name).resolve()
        self.db = benchdb.connect()
        self.addCleanup(self.db.close)

    def run_dir(self, name, log, info=None):
        d = self.dir / name
        d.mkdir(parents=True, exist_ok=True)
        (d / "perf.log").write_text(log, newline="\n")
        if info is not None:
            (d / "run.info").write_text(info, newline="\n")
        return str(d)

    def ingest(self, run, **kw):
        return benchdb.ingest(self.db, run, quiet=True, **kw)

    def rows(self, query, *args):
        return [tuple(r) for r in self.db.execute(query, args)]


class Fatal(Case):
    def test_game_with_no_end_line_gets_its_own_row(self):
        self.ingest(self.run_dir("r", RUN + GAME + END1 + GAME + END2 + STOPPED + FATAL))
        self.assertEqual(self.rows("SELECT n, game, vblanks, speed, mem1_min_kb, fatal FROM results WHERE n=3"),
                         [(3, "SCUS94423", 0, None, 2371, REASON)])
        self.assertEqual(self.rows("SELECT n, game, round(speed, 2), fatal FROM results WHERE n<3 ORDER BY n"),
                         [(1, ".cue", 1.01, None), (2, "Ape Escape", 1.01, None)])   # the games before it ran to their end

    def test_line_before_an_end_line_is_that_game(self):
        self.assertEqual(benchdb.fatals(END1 + FATAL + END2), {2: REASON})

    def test_first_line_is_the_cause(self):
        self.assertEqual(benchdb.fatals(END1 + FATAL + "fatal: code=0x83 later\n"), {2: REASON})

    def test_clean_run_has_none(self):
        self.ingest(self.run_dir("r", RUN + GAME + END1 + GAME + END2))
        self.assertEqual(self.rows("SELECT count(*), count(fatal) FROM results"), [(2, 0)])


def dol(version, build="Oct  8 2026 12:39:42"):
    """The strings a DOL carries: the credits line, and perf_prof.c's __DATE__ and __TIME__."""
    date, clock = build.rsplit(" ", 1)
    return b"\0".join(s.encode() for s in ("WiiStation " + version, date, clock, "1.12.6")) + b"\0"


class Version(Case):
    LOG = RUN + GAME + END1

    def version(self, run):
        self.ingest(run)
        return self.rows("SELECT version, version_src, dol_sha1 IS NOT NULL FROM runs WHERE path=?", run)[0]

    def lab_run(self, info, log=LOG):
        return self.run_dir("tree/.runs/r", log, info)

    def dol_file(self, name, data, when=None):
        f = self.dir / "tree" / name
        f.parent.mkdir(parents=True, exist_ok=True)
        f.write_bytes(data)
        if when:
            t = time.mktime(time.strptime(when, "%Y-%m-%d %H:%M:%S"))
            os.utime(f, (t, t))

    def test_named_dol_of_that_build(self):   # vb_5_9_lib20: a 5.9 DOL rebuilt while the tree was at 5.17
        self.dol_file(".runs/verbench/5.9_debug.dol", dol("5.9.4"))
        run = self.lab_run("dol=.runs/verbench/5.9_debug.dol (5.9_debug.dol) wii=192.0.2.1 chain=x.txt secs=434\n")
        self.assertEqual(self.version(run), ("5.9.4", "dol", 1))

    def test_dol_rebuilt_since_the_run_is_not_read(self):
        self.dol_file("build/WiiSXRX_debug.dol", dol("6.0.0", "Dec 20 2026 09:00:00"))
        self.assertEqual(self.version(self.lab_run("dol=debug (WiiSXRX_debug.dol) wii=192.0.2.1\n")), (None, None, 0))

    def test_log_without_a_build_time_goes_by_the_file_time(self):
        log = GAME + END1
        self.dol_file("a b/x.dol", dol("5.2.0"), "2026-10-02 10:00:00")
        for info, want in (("dol=a b/x.dol (x.dol, 2026-10-02 10:00:00) secs=9\n", ("5.2.0", "dol", 1)),
                           ("dol=a b/x.dol (x.dol, 2026-10-02 09:59:59) secs=9\n", (None, None, 0)),
                           ("dol=a b/x.dol (x.dol) wii=w\nstarted=2026-10-02 10:00:01 ended=x\n", ("5.2.0", "dol", 1)),
                           ("dol=a b/x.dol (x.dol) wii=w\nstarted=2026-10-02 09:59:59 ended=x\n", (None, None, 0)),
                           ("dol=a b/x.dol (x.dol) wii=w\n", (None, None, 0))):
            self.assertEqual(self.version(self.lab_run(info, log)), want, info)

    def test_best_evidence_wins(self):
        with mock.patch.object(benchdb, "version_at", {"019eb6a": "5.7.0"}.get):
            run = self.lab_run("env: AUDIO_DUMP=0  commit: 019eb6a+dirty\n")
            self.assertEqual(self.version(run), ("5.7.0", "commit", 0))
            pathlib.Path(run, "boot.dol").write_bytes(dol("5.8.0"))
            self.assertEqual(self.version(run), ("5.8.0", "dol", 1))
            pathlib.Path(run, "perf.log").write_text(RUN + "# version 5.17.0 probes vsig=0\n" + GAME + END1)
            self.assertEqual(self.version(run), ("5.17.0", "log", 1))

    def test_unknown_has_no_source(self):   # version.h did not exist at that commit; the build date is not a guess
        with mock.patch.object(benchdb, "version_at", lambda sha: None):
            self.assertEqual(self.version(self.lab_run("env:  commit: 65a1018\n")), (None, None, 0))


if __name__ == "__main__":
    unittest.main()
