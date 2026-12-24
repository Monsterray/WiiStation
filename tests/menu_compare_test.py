#!/usr/bin/env python3
"""menu_compare.diff sees a change on the buttons at the top left (issue #35) and still ignores the spinning logo."""
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
import menu_compare as mc  # noqa: E402
from PIL import Image  # noqa: E402

SIZE = (824, 480)   # a frame dump


class Diff(unittest.TestCase):
    def changed(self, box):
        a, b = Image.new("RGB", SIZE), Image.new("RGB", SIZE)
        b.paste((255, 255, 255), box)
        return mc.diff(a, b)

    def test_top_left_counts(self):
        self.assertEqual(self.changed((20, 20, 120, 60)), (4000, 255))

    def test_logo_does_not(self):
        for x0, y0, x1, y1 in mc.masks_for(*SIZE):
            self.assertEqual(self.changed((max(x0, 0), max(y0, 0), x1, y1)), (0, 0))


if __name__ == "__main__":
    unittest.main()
