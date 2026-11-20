"""ach_cards_check.py: a Local load that shows no card passes only when its own log lines say it loaded the saved set."""
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "scripts"))
import ach_cards_check as cards  # noqa: E402

HASH = "Achievements: disc hash 0123456789abcdef"
CARD = "Achievements: on screen: Local: no saved set / Name lookup failed (curl 6)"
SAVED = "Achievements: Local: set from the card"
WANT = ["Local: no saved set / Name lookup failed (curl 6)"]


def check(log, skippable=(1,)):
    return cards.verdict("t", cards.parse_loads(log), WANT, skippable)


class SkipMustProve(unittest.TestCase):
    def test_shown_card_passes(self):
        self.assertTrue(check(f"{HASH}\n{CARD}\n"))

    def test_no_card_and_no_saved_set_line_fails(self):
        self.assertFalse(check(f"{HASH}\nAchievements: loading\n"))

    def test_no_card_with_saved_set_line_passes(self):
        self.assertTrue(check(f"{HASH}\n{SAVED}\n"))

    def test_saved_set_line_of_another_load_does_not_count(self):
        # load 1 carries the line, load 2 (also skippable) has none: only load 2 may fail
        want = [WANT[0], WANT[0]]
        loads = cards.parse_loads(f"{HASH}\n{SAVED}\n{HASH}\n")
        self.assertFalse(cards.verdict("t", loads, want, skippable=(1, 2)))

    def test_no_card_is_not_skippable_off_hardware(self):
        self.assertFalse(check(f"{HASH}\n{SAVED}\n", skippable=()))

    def test_wrong_card_fails_even_with_saved_set_line(self):
        self.assertFalse(check(f"{HASH}\nAchievements: on screen: Official: no set / x\n{SAVED}\n"))

    def test_load_count_must_match(self):
        self.assertFalse(check(f"{HASH}\n{CARD}\n{HASH}\n{CARD}\n"))


if __name__ == "__main__":
    unittest.main()
