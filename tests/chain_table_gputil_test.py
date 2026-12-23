"""chain_table.py --detail pmc reads the gputil: line (PERF_PROF_GPUTIL): per mille shown as percent, n/a where
Dolphin's GP counters read 0 (util=n/a) or the build has no such line."""
import importlib.util
import os
from pathlib import Path
import tempfile
import unittest

SPEC = importlib.util.spec_from_file_location("chain_table", Path(__file__).resolve().parents[1] / "scripts/chain_table.py")
ct = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(ct)

LOG = """# version 6.0.0 probes trace=0 pmc=1 gputil=1
--- perf frames=100 ---
wall: wall_us=1000000 vblanks=60
gputil: util_pm=987 held_pm=412 xf_pm=150 wait_pm=612 wait_us=612000 clks=243000000 idle=3159000 held=100116000 xfbusy=36450000 ovf=3 verdict=gp
=== chain 1/3 end vblanks=60 rom=Hardware.cue ===
--- perf frames=100 ---
wall: wall_us=1000000 vblanks=60
gputil: util=n/a clks=0 wait_us=1910 wait_pm=1 ovf=0 verdict=n/a
=== chain 2/3 end vblanks=60 rom=Dolphin.cue ===
--- perf frames=100 ---
wall: wall_us=1000000 vblanks=60
=== chain 3/3 end vblanks=60 rom=Old.cue ===
"""


class GpUtilDetail(unittest.TestCase):
    def setUp(self):
        fd, self.path = tempfile.mkstemp(suffix=".log")
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            f.write(LOG)

    def tearDown(self):
        os.unlink(self.path)

    def test_columns(self):
        hw, dol, old = [ct.detail(b, "pmc") for _, _, _, b in ct.games(self.path)]
        self.assertEqual((hw["gputil"], hw["gpheld"], hw["xfbusy"], hw["gpwait"], hw["ovf#"]), (98.7, 41.2, 15.0, 61.2, 3))
        self.assertIsNone(dol["gputil"])          # util=n/a: never a measured 0
        self.assertEqual(dol["gpwait"], 0.1)      # the wait is measured in Dolphin too
        self.assertTrue(all(old[c] is None for c in ("gputil", "gpheld", "xfbusy", "gpwait", "ovf#")))
        self.assertEqual(ct.fmt("gputil", None).strip(), "n/a")


# from hw_card_boot_devwii_1219_p1 (game 2, a PAL disc, FrameRate=3)
PAL = "wall: wall_us=6401316 vblanks=1500 pal=1"
class Speed(unittest.TestCase):
    def test_each_game_at_its_own_video_rate(self):
        pal = ct.parse_block([PAL])
        self.assertAlmostEqual(ct.row(pal, 1500)["speed"], 1500 / 50 / 6.401316)
        self.assertEqual(ct.speed(pal["wall"]), ct.row(pal, 1500)["speed"])
        self.assertAlmostEqual(ct.speed(dict(wall_us=30_000_000, vblanks=1500, pal=1)), 1.0)
        self.assertAlmostEqual(ct.speed(dict(wall_us=10_000_000, vblanks=1798, pal=0)), 3.0, 2)
        self.assertAlmostEqual(ct.speed(dict(wall_us=10_000_000, vblanks=1798)), 3.0, 2)   # a log from before pal=
        self.assertEqual(ct.speed({}), 0.0)


if __name__ == "__main__":
    unittest.main()
