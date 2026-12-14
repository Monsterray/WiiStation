"""Host test of vsig_every (PERF_PROF_VSIG_EVERY; preset light records every 60th vblank, VSG7):
python -m unittest tests/vsig_every_test.py

- perf.log's version line names vsig_every; benchdb.py reads it, and a line without it (older builds) reads as 1, so light
  (every 60th) and the older light (every vblank, a much dearer probe) are different presets and never compare.
- run_verdict.py: `vsig` is met by any vsig record, `vsig_per_vblank` only by a record at every vblank (not preset light).
- bit15_cmp.py parted(): the vblank comes from the VSG7 vbl field, not the record's position.
"""
import os
import pathlib
import shutil
import struct
import sys
import tempfile
import unittest

REPO = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
os.environ.setdefault("WSX_BENCHDB", os.devnull)   # importing benchdb names a store; nothing is written here
import benchdb  # noqa: E402
import bit15_cmp  # noqa: E402
import run_verdict as rv  # noqa: E402

GATES = "trace=0 gpu=0 cpu=1 vsig=%d%s gpusplit=%d gte=0 spu=0 pmc=0 hprof=0 texcheck=0 ach=0 play=0"


def head(vsig=1, every=None, gpusplit=0):
    return ("# run started 2026-12-13 10:00:00, build Dec 13 2026 09:00:00\n# version 6.0.0 probes " +
            GATES % (vsig, "" if every is None else " vsig_every=%d" % every, gpusplit) + "\n")


VSG2, VSG7 = 0x56534732, 0x56534737


def write_vsig(path, magic, rows):
    with open(path, "wb") as f:
        f.write(struct.pack(">2I", magic, len(rows)))
        for r in rows:
            f.write(struct.pack(">%dI" % len(r), *r))


class Tmp(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.d, ignore_errors=True)


class Bench(unittest.TestCase):
    def test_line_parses_with_and_without_vsig_every(self):
        v, g = benchdb.probe_line(head(every=60))
        self.assertEqual((v, g["vsig"], g["vsig_every"], g["cpu"]), ("6.0.0", 1, 60, 1))
        v, g = benchdb.probe_line(head())
        self.assertEqual((v, g["vsig"]), ("6.0.0", 1))
        self.assertNotIn("vsig_every", g)
        self.assertEqual(benchdb.probe_line("# run started x, build y\nwall: 1\n"), (None, {}))

    def test_light_split_by_vsig_every(self):
        p = lambda **kw: benchdb.preset_of(benchdb.probe_line(head(**kw))[1])   # noqa: E731
        self.assertEqual(p(every=60), "light")
        self.assertEqual(p(), "light1")            # an older log: every vblank
        self.assertEqual(p(every=1), "light1")
        self.assertEqual(p(every=30), "custom")    # neither cost
        self.assertEqual(p(gpusplit=1), "deep")
        self.assertEqual(p(gpusplit=1, every=1), "deep")
        self.assertEqual(p(vsig=0, every=1), "speed")
        self.assertEqual(p(vsig=0), "speed")


class Needs(Tmp):
    def run_dir(self, text):
        d = tempfile.mkdtemp(dir=self.d)
        pathlib.Path(d, "perf.log").write_text(text + "wall: wall_us=1 vblanks=1\n", newline="\n")
        return d

    def test_vsig_takes_any_record(self):
        for every in (None, 1, 60):
            self.assertEqual(rv.probe_reasons(self.run_dir(head(every=every)), ["vsig"]), [], every)
        self.assertIn("lacks probe vsig", rv.probe_reasons(self.run_dir(head(vsig=0, every=1)), ["vsig"])[0])

    def test_per_vblank_refuses_light(self):
        self.assertEqual(rv.probe_reasons(self.run_dir(head(every=1)), ["vsig_per_vblank"]), [])
        self.assertEqual(rv.probe_reasons(self.run_dir(head()), ["vsig_per_vblank"]), [])   # older log: every vblank
        r = rv.probe_reasons(self.run_dir(head(every=60)), ["vsig_per_vblank"])
        self.assertEqual(len(r), 1)
        self.assertIn("vsig_every=60", r[0])
        r = rv.probe_reasons(self.run_dir(head(vsig=0, every=1)), ["vsig_per_vblank"])
        self.assertIn("lacks probe vsig", r[0])


def vsg7(vbls, part=None):
    """VSG7 rows (ram cycle pc cd cdn jitb cleans ramw vbl); from vblank `part` on, ram differs"""
    return [(v * 3 + (1 if part and v >= part else 0), v * 100, 0x80010000, 0, 0, 0, 0, v, v) for v in vbls]


class Parted(Tmp):
    def pair(self, magic, rows_a, rows_b):
        write_vsig(os.path.join(self.d, "vsig_01.bin"), magic, rows_a)
        write_vsig(os.path.join(self.d, "vsig_02.bin"), magic, rows_b)
        return bit15_cmp.parted(self.d, 1, 2)

    def test_sparse_names_the_gap(self):
        v = range(60, 601, 60)
        self.assertEqual(self.pair(VSG7, vsg7(v), vsg7(v)), "-")
        self.assertEqual(self.pair(VSG7, vsg7(v), vsg7(v, part=200)), "180-240")   # was "4": the record's position
        self.assertEqual(self.pair(VSG7, vsg7(v), vsg7(v, part=1)), "0-60")

    def test_every_vblank(self):
        v = range(1, 101)
        self.assertEqual(self.pair(VSG7, vsg7(v), vsg7(v, part=42)), "42")
        rows = [r[:7] for r in vsg7(v)]
        self.assertEqual(self.pair(VSG2, rows, [r[:7] for r in vsg7(v, part=42)]), "42")
        self.assertEqual(self.pair(VSG2, rows, rows), "-")

    def test_missing_file(self):
        self.assertEqual(bit15_cmp.parted(self.d, 1, 2), "?")


if __name__ == "__main__":
    unittest.main()
