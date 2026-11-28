"""scripts/wsversion.py: 5.x and 6.x versions parse from version.h text and from a DOL's credits line, a DOL's other
versions (the HBC agent's, libraries') are never taken for WiiStation's, and runs_prune.py groups a 6.0.0 run by its
minor version, not by day (it matched only 4.x/5.x before). Run: python3 tests/wsversion_test.py"""
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
import runs_prune  # noqa: E402
import wsversion  # noqa: E402


def header(v):
    return ('#ifndef WIISTATION_VERSION_H\n#define WIISTATION_VERSION_H\n'
            '#define WIISTATION_VERSION "%s"\n#endif\n' % v)


def dol(v, front=b"\x001.12.6\x00\x001.6.55\x00"):
    return b"\x00" * 64 + front + b"WiiStation " + v.encode() + b"\n\x00" + b"\x00" * 64


class Header(unittest.TestCase):
    def test_5x_and_6x(self):
        for v in ("5.1.0", "5.19.0", "6.0.0", "6.12.3", "10.0.0"):
            self.assertEqual(wsversion.parse_header(header(v)), v)

    def test_no_line(self):
        self.assertIsNone(wsversion.parse_header("#define WIISTATION_VERSION_H\n"))
        self.assertIsNone(wsversion.parse_header(""))

    def test_the_checkout(self):
        with tempfile.TemporaryDirectory() as t:
            Path(t, "Gamecube").mkdir()
            Path(t, "Gamecube", "version.h").write_text(header("6.0.0"), newline="\n")
            self.assertEqual(wsversion.from_header(t), "6.0.0")
            Path(t, "Gamecube", "version.h").write_text("/* nothing */\n")
            self.assertRaises(ValueError, wsversion.from_header, t)
        self.assertRegex(wsversion.from_header(), r"^\d+\.\d+\.\d+$")   # this repo's version.h


class Dol(unittest.TestCase):
    def test_5x_and_6x(self):
        for v in ("5.9.3", "5.19.0", "6.0.0"):
            self.assertEqual(wsversion.from_dol(dol(v)), v)

    def test_gamecube_build(self):
        self.assertEqual(wsversion.from_dol(b"\x00CubeStation 6.0.0\n\x00"), "6.0.0")

    def test_other_versions_are_not_wiistations(self):
        self.assertIsNone(wsversion.from_dol(b"\x001.12.6\x00\x005.0.1\x00\x006.0.0\x00"))

    def test_path(self):
        with tempfile.TemporaryDirectory() as t:
            Path(t, "boot.dol").write_bytes(dol("6.0.0"))
            self.assertEqual(wsversion.from_dol(Path(t, "boot.dol")), "6.0.0")

    def test_minor(self):
        self.assertEqual(wsversion.minor("6.0.0"), "6.0")
        self.assertEqual(wsversion.minor("5.19.2"), "5.19")


class Prune(unittest.TestCase):
    """runs_prune.version (read only: nothing is pruned)"""
    def version(self, data):
        with tempfile.TemporaryDirectory() as t:
            run = Path(t, "r")
            run.mkdir()
            (run / "run.info").write_text("x\n")
            if data is not None:
                (run / "boot.dol").write_bytes(data)
            return runs_prune.version(run, cache={})

    def test_6x_is_a_minor_version(self):
        self.assertEqual(self.version(dol("6.0.0")), "6.0")

    def test_5x_still(self):
        self.assertEqual(self.version(dol("5.19.0")), "5.19")

    def test_no_dol_or_no_version_is_a_day(self):
        self.assertTrue(self.version(None).startswith("day "))
        self.assertTrue(self.version(b"\x00" * 100).startswith("day "))


if __name__ == "__main__":
    unittest.main()
