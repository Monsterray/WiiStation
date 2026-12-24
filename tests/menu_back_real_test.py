#!/usr/bin/env python3
"""The judges of scripts/menu_back_real.py on tty.log texts, without a Dolphin: which logs pass and which fail."""
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
import menu_back_real as mbr  # noqa: E402

KEY = 'KD src=0 dir=2 sel=0 shown=1 on="Restart Game"\n'


class Judge(unittest.TestCase):
    def judge(self, analyze, text, *args):
        with tempfile.TemporaryDirectory() as d:
            tty = pathlib.Path(d) / "tty.log"
            tty.write_text(text)
            return analyze(tty, *args)

    def pb(self, text):
        return self.judge(mbr.analyze_pb, text, "shared_pad_focus")


class SharedPadFocus(Judge):
    """issue #37: "FS shown=" is logged on a change only, so its first line may be on either side of the page's"""
    TP = "TP page=20\nEF frame=5 sub=0 back=0\n"

    def test_state_logged_before_the_page_opened(self):
        self.assertEqual(self.pb("FS shown=0\n" + self.TP + KEY + "FS shown=1\n" + KEY), (True, "events ['FS 0', 'FS 1']"))

    def test_state_logged_after_the_page_opened(self):
        self.assertTrue(self.pb(self.TP + "FS shown=0\n" + KEY + "FS shown=1\n" + KEY)[0])

    def test_focus_that_settles_before_the_first_key(self):
        self.assertTrue(self.pb("FS shown=1\n" + self.TP + "FS shown=0\n" + KEY + "FS shown=1\n")[0])

    def test_failures(self):
        for name, text in (("lit before the key", "FS shown=1\n" + self.TP + KEY),
                           ("the key did not light it", "FS shown=0\n" + self.TP + KEY),
                           ("it went out again", "FS shown=0\n" + self.TP + KEY + "FS shown=1\nFS shown=0\n"),
                           ("no key arrived", "FS shown=0\n" + self.TP),
                           ("a pointer B nobody pressed", "FS shown=0\n" + self.TP + KEY + "FS shown=1\nPB why=pressed chan=0\n"),
                           ("empty log", "")):
            with self.subTest(name):
                self.assertFalse(self.pb(text)[0])


if __name__ == "__main__":
    unittest.main()
