"""Host test of scripts/benchdb.py: python -m unittest tests/benchdb_test.py

The logs are lines of real runs (.runs/hw_smb_ab and .runs/smb_sd_smb, 2026-10-08); the database is in memory.
"""
import os
import pathlib
import shutil
import sys
import tempfile
import time
import unittest
from unittest import mock

REPO = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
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
        with mock.patch.object(benchdb, "DB", ":memory:"):   # never the real store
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

    def one_game(self, name, info, boot):
        """a run in a checkout: its log has a fatal line and no end line, its run.info names a boot file with that first line"""
        file = self.dir / "wt" / ".runs" / "boot files" / "first game.txt"
        file.parent.mkdir(parents=True, exist_ok=True)
        if boot is not None:
            file.write_text(boot + "\n600\nsd:/wiistation/isos/Ape\nApe.cue\n", newline="\n")
        return self.run_dir("wt/.runs/" + name, RUN + STOPPED + FATAL, info % ".runs/boot files/first game.txt")

    DOLPHIN = "dol=debug (WiiSXRX_debug.dol, 2026-10-08 12:39:50) secs=600 input=none.txt autoboot=%s\nsettings: \n"
    WII = "dol=x.dol (x.dol) wii=devwii chain=%s secs=31\nplatform: hardware\n"

    def stopped_in_first(self, info):
        self.assertEqual(self.ingest(self.one_game("r", info, "CHAIN")), 1)
        self.assertEqual(self.rows("SELECT chain, n, game, speed, fatal FROM runs JOIN results ON run_id=id"),
                         [(".runs/boot files/first game.txt", 1, "SCUS94423", None, REASON)])

    def test_chain_stopped_in_its_first_game_dolphin(self):
        self.stopped_in_first(self.DOLPHIN)

    def test_chain_stopped_in_its_first_game_wii(self):
        self.stopped_in_first(self.WII)

    def test_first_game_fatal_with_no_proof_of_a_chain(self):
        self.assertEqual(self.ingest(self.one_game("gone", self.DOLPHIN, None)), 0)          # the boot file is not there any more
        self.assertEqual(self.ingest(self.one_game("single", self.DOLPHIN, "sd:/x")), 0)     # one game's autoboot: line 1 is its folder
        self.assertEqual(self.ingest(self.run_dir("wt/.runs/menu", RUN + STOPPED + FATAL, self.DOLPHIN % "none")), 0)

    def test_chain_that_was_only_cut_off_is_not_a_result(self):   # no fatal line: a killed run
        run = self.one_game("killed", self.DOLPHIN, "CHAIN")
        (pathlib.Path(run) / "perf.log").write_text(RUN + STOPPED, newline="\n")
        self.assertEqual(self.ingest(run), 0)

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

    def lab_run(self, info, log=LOG, name="r"):
        return self.run_dir("tree/.runs/" + name, log, info)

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
        for i, (info, want) in enumerate((("dol=a b/x.dol (x.dol, 2026-10-02 10:00:00) secs=9\n", ("5.2.0", "dol", 1)),
                                         ("dol=a b/x.dol (x.dol, 2026-10-02 09:59:59) secs=9\n", (None, None, 0)),
                                         ("dol=a b/x.dol (x.dol) wii=w\nstarted=2026-10-02 10:00:01 ended=x\n", ("5.2.0", "dol", 1)),
                                         ("dol=a b/x.dol (x.dol) wii=w\nstarted=2026-10-02 09:59:59 ended=x\n", (None, None, 0)),
                                         ("dol=a b/x.dol (x.dol) wii=w\n", (None, None, 0)))):
            self.assertEqual(self.version(self.lab_run(info, log, "r%d" % i)), want, info)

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


class Identity(Case):
    LOG = RUN + GAME + END1
    INFO = "env:  commit: 019eb6a\n"

    def setUp(self):
        super().setUp()
        (self.dir / "lib/baselines").mkdir(parents=True)  # missing, the in-repo baselines/ of a checkout stands in for it
        for name, value in (("main_checkout", lambda: str(self.dir / "main")), ("version_at", lambda sha: "5.7.0")):
            patch = mock.patch.object(benchdb, name, value)
            patch.start()
            self.addCleanup(patch.stop)
        env = mock.patch.dict(os.environ, WS_BASELINES=str(self.dir / "lib/baselines"))
        env.start()
        self.addCleanup(env.stop)

    def ids(self):
        return [i for i, in self.rows("SELECT id FROM runs ORDER BY id")]

    def aged(self, name, seconds, info=INFO, log=LOG):
        """A run directory whose log was written that many seconds after the first."""
        run = self.run_dir(name, log, info)
        os.utime(os.path.join(run, "perf.log"), (1e9 + seconds,) * 2)
        return run

    def test_id_is_where_the_run_is(self):
        for path, want in (("main/.runs/a", ".runs/a"), ("main/.claude/worktrees/gp-util/.runs/a", "wt/gp-util/a"),
                           ("elsewhere/ws-small/.runs/t/a", "wt/ws-small/t/a"), ("lib/baselines/a", "baselines/a"),
                           ("lib/run_archive/2026-11-27/ab-fast/runs/a", "archive/2026-11-27/ab-fast/a"),
                           ("lib/run_archive/2026-12-06/ws-small/a", "archive/2026-12-06/ws-small/a")):
            self.assertEqual(benchdb.run_id(str(self.dir / path)), want)

    def test_main_checkout_is_the_same_from_every_worktree(self):
        mock.patch.stopall()
        with mock.patch.object(benchdb, "git", lambda *a: "ws/.git"):
            benchdb.main_checkout.cache_clear()
            self.addCleanup(benchdb.main_checkout.cache_clear)
            self.assertEqual(benchdb.main_checkout.__wrapped__(), "ws")

    def test_same_name_in_two_checkouts_is_two_runs(self):
        other = self.LOG.replace("12:51:55", "13:00:00")
        third = self.LOG.replace("12:51:55", "14:00:00")
        self.ingest(self.run_dir("main/.runs/a", self.LOG))
        self.ingest(self.run_dir("x/wt1/.runs/a", other))
        moved = self.run_dir("y/wt1/.runs/a", third)   # a worktree of the same name
        self.ingest(moved)
        self.assertEqual(self.ids(), sorted([".runs/a", "wt/wt1/a", moved.replace("\\", "/")]))

    def test_copy_is_stored_once_whatever_the_order(self):
        run = self.aged("main/.runs/a", 0)
        copies = [self.aged("lib/baselines/a_2026", 50, info=None), self.aged("main/.runs/stale", 60)]
        for order in ([run] + copies, copies + [run]):
            self.db.execute("DELETE FROM runs")
            self.db.commit()
            for r in order:
                self.ingest(r)
            self.assertEqual(self.ids(), [".runs/a"])
            self.assertEqual(self.rows("SELECT count(*) FROM results"), [(1,)])
            self.assertEqual(benchdb.resolve(self.db, "baselines/a_2026"), ".runs/a")

    def test_equal_numbers_are_not_the_same_run(self):
        release = END1   # a release build's log: only the end lines, equal in every run of the chain
        for name in ("main/.runs/rel_1", "main/.runs/rel_2"):
            self.ingest(self.run_dir(name, release))
        self.ingest(self.run_dir("main/.runs/a", self.LOG))
        self.ingest(self.run_dir("main/.runs/b", self.LOG.replace("wall_us=9916017", "wall_us=9916018")))   # started the same second
        self.assertEqual(self.ids(), [".runs/a", ".runs/b", ".runs/rel_1", ".runs/rel_2"])

    def test_archived_run_replaces_its_worktree_run(self):
        for name, log in (("a", self.LOG), ("rel", END1)):
            run = self.run_dir("x/wt1/.runs/" + name, log, self.INFO)
            pathlib.Path(run, "boot.dol").write_bytes(dol("5.8.0"))
            self.ingest(run, note="kept")
            shutil.rmtree(run)
            self.ingest(self.run_dir("lib/run_archive/2026-12-06/wt1/" + name, log, self.INFO))   # without boot.dol
            self.assertEqual(benchdb.resolve(self.db, "wt/wt1/" + name), "archive/2026-12-06/wt1/" + name)
        self.assertEqual(self.rows("SELECT id, version, version_src, note FROM runs ORDER BY id"),
                         [("archive/2026-12-06/wt1/" + n, "5.8.0", "dol", "kept") for n in ("a", "rel")])

    def test_reused_name_replaces_and_inherits_nothing(self):
        run = self.run_dir("main/.runs/a", self.LOG)
        self.ingest(run, note="first")
        self.run_dir("main/.runs/a", self.LOG.replace("12:51:55", "13:00:00"))
        self.ingest(run)
        self.assertEqual(self.rows("SELECT id, started, note FROM runs"), [(".runs/a", "2026-10-08 13:00:00", None)])

    def test_resolve(self):
        for name in ("main/.runs/a", "x/wt1/.runs/a", "x/wt1/.runs/b", "x/wt1/.runs/c", "x/wt2/.runs/c"):
            self.ingest(self.run_dir(name, END1))
        for name, want in ((".runs/a", ".runs/a"), ("a", ".runs/a"), ("b", "wt/wt1/b"), ("wt2/c", "wt/wt2/c")):
            self.assertEqual(benchdb.resolve(self.db, name), want)
        for name, why in (("c", "more than one run: wt/wt1/c wt/wt2/c"), ("nope", "not in the database")):
            with self.assertRaisesRegex(SystemExit, why):
                benchdb.resolve(self.db, name)

    def test_migrate(self):
        here = self.run_dir("lib/run_archive/2026-11-27/w/runs/a", self.LOG, self.INFO)
        gone = str(self.dir / "x/wt1/.runs/g")
        for i, path in (("former/a", here), (".runs/g", gone)):
            self.db.execute("INSERT INTO runs (id, path, version, version_src, commit_sha) VALUES (?,?,'5.17.0','date','date:46107763')",
                            (i, path))
            self.db.execute("INSERT INTO results (run_id, n, game, speed) VALUES (?, 1, 'g', 0.5)", (i,))
        self.db.commit()
        want = [("archive/2026-11-27/w/a", "5.7.0", "commit", "019eb6a", 1.01), ("wt/wt1/g", None, None, None, 0.5)]
        for _ in range(2):   # the second time changes nothing
            benchdb.migrate(self.db)
            self.assertEqual(self.rows("SELECT id, version, version_src, commit_sha, round(speed, 2) FROM runs "
                                       "JOIN results ON run_id=id ORDER BY id"), want)
            self.assertEqual(benchdb.resolve(self.db, ".runs/g"), "wt/wt1/g")
        self.assertEqual(self.rows("PRAGMA foreign_key_check"), [])


if __name__ == "__main__":
    unittest.main()
