#!/usr/bin/env python3
"""settings_roundtrip.py on the real OPTIONS table: make writes every key settings.ini holds, and check accepts that
file and names each key that is missing, changed, or not settings.ini's (issue #36)."""
import contextlib
import io
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
import settings_roundtrip as rt  # noqa: E402


class RoundTrip(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.given, self.written = (str(pathlib.Path(tmp.name) / n) for n in ("in.ini", "out.ini"))
        with contextlib.redirect_stdout(io.StringIO()):
            rt.make(self.given)
        self.text = pathlib.Path(self.given).read_text()

    def check(self, text):
        pathlib.Path(self.written).write_text(text)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = rt.check(self.given, self.written)
        return rc, out.getvalue().splitlines()[:-1]

    def test_same_file_passes(self):
        self.assertEqual(self.check(self.text), (0, []))

    def test_missing_key(self):
        line = next(ln for ln in self.text.splitlines() if ln.startswith("Player1 "))   # a seat is settings.ini's
        self.assertEqual(self.check(self.text.replace(line + "\n", "")), (1, ["Player1: not written"]))

    def test_changed_value(self):
        rc, out = self.check(self.text + "FPS = 7\n")
        self.assertEqual((rc, len(out)), (1, 1))

    def test_key_of_another_file(self):
        for key in ("PlayersRecent", "PlayersOfficial", "FilterTour"):
            self.assertNotIn(key + " ", self.text)
            self.assertEqual(self.check(self.text + key + " = 1\n"),
                             (1, [key + ": written, but settings.ini should not hold it"]))


if __name__ == "__main__":
    unittest.main()
