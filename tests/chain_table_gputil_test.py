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


# from hw_card_boot_devwii_1219_p1 (game 2, a PAL disc, FrameRate=3) and a run with a GameCube pad and a Wii Remote
PAL = "wall: wall_us=6401316 vblanks=1500 pal=1"
PORTS = "ports: 0:1/0 1:2/0 2:1/0 3:1/1 4:1/2 5:1/3 6:1/0 7:1/1 8:1/2 9:1/3 | avail G=1000 C=0000 N=0000 W=%s P=0000 D=0000 H=0000"
CARRY = "carry: fc=0 rc0=0/0/0/0 rc1=0/0/0/0 rc2=0/0/0/0 spu=0/0/0000/000000/00000000 sio=0005/0000/0/0 pad1=%s gc=1 av=1 | rcntfire=%d,29,44747,63640"


def game(n, wall=PAL, w="1000", pad1="1/G", fire=44747):
    return "\n".join(("--- perf frames=1800 ---", wall, PORTS % w, CARRY % (pad1, fire),
                      "=== chain %d/2 end vblanks=1500 rom=A.cue ===" % n, ""))


class Speed(unittest.TestCase):
    def test_each_game_at_its_own_video_rate(self):
        pal = ct.parse_block([PAL])
        self.assertAlmostEqual(ct.row(pal, 1500)["speed"], 1500 / 50 / 6.401316)
        self.assertEqual(ct.speed(pal["wall"]), ct.row(pal, 1500)["speed"])
        self.assertAlmostEqual(ct.speed(dict(wall_us=30_000_000, vblanks=1500, pal=1)), 1.0)
        self.assertAlmostEqual(ct.speed(dict(wall_us=10_000_000, vblanks=1798, pal=0)), 3.0, 2)
        self.assertAlmostEqual(ct.speed(dict(wall_us=10_000_000, vblanks=1798)), 3.0, 2)   # a log from before pal=
        self.assertEqual(ct.speed({}), 0.0)


class Pads(unittest.TestCase):
    def differ(self, a, b):
        with tempfile.TemporaryDirectory() as d:
            logs = [Path(d, n) for n in "ab"]
            for p, text in zip(logs, (a, b)):
                p.write_text(text, encoding="utf-8")
            return ct.pads_differ(*logs)

    def test_same_pads(self):   # the rest of the carry: line is timing, not pads
        self.assertEqual(self.differ(game(1) + game(2), game(1, fire=1) + game(2, fire=2)), [])

    def test_a_remote_in_one_run(self):
        self.assertEqual(self.differ(game(1) + game(2), game(1) + game(2, w="0000")), [2])
        self.assertEqual(self.differ(game(1) + game(2), game(1, pad1="0/-") + game(2)), [1])

    def test_a_game_only_one_run_reached(self):
        self.assertEqual(self.differ(game(1) + game(2), game(1)), [])


if __name__ == "__main__":
    unittest.main()
