"""Host test of scripts/benchdb.py: python -m unittest tests/benchdb_test.py

The logs are lines of real runs (.runs/hw_smb_ab and .runs/smb_sd_smb, 2026-10-08); the database is in memory.
"""
import os
import pathlib
import sys
import tempfile
import unittest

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


if __name__ == "__main__":
    unittest.main()
