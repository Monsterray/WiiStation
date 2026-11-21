"""run_triage.py's "audio is exact silence" trigger: it judges a run only when the game ran long enough to
have played something. A run that stops in a menu or after a few seconds of game (state_box, a fast
single run) has a silent dump that is right (2026-11-20: such runs came out CHECK). Run:
python3 tests/run_triage_silence_test.py"""
import importlib.util
import struct
import sys
import tempfile
import unittest
import wave
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
SPEC = importlib.util.spec_from_file_location("run_triage", SCRIPTS / "run_triage.py")
rt = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(rt)

RATE = 8000


def wav(path, seconds, tone_from=None):
    """A stereo 16-bit dump: exact zeros, with a tone from tone_from (seconds) on when given."""
    frames = bytearray()
    for i in range(int(seconds * RATE)):
        v = 0 if tone_from is None or i < tone_from * RATE else (6000 if i % 2 else -6000)
        frames += struct.pack("<hh", v, v)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(bytes(frames))


def perf(vblanks, pal=0):
    return ("state: game=1\nwall: wall_us=%d vblanks=%d pal=%d nested=0\n" % (vblanks * 16683, vblanks, pal))


def audio_reasons(dump_s, perf_text, tone_from=None):
    with tempfile.TemporaryDirectory() as d:
        wav(Path(d, "x_dspdump.wav"), dump_s, tone_from)
        if perf_text is not None:
            Path(d, "perf.log").write_text(perf_text, newline="\n")
        return [r for r in rt.triggers(d, 0) if r.startswith("audio:")]


class Silence(unittest.TestCase):
    def test_game_that_ran_silent_is_flagged(self):
        r = audio_reasons(40, perf(60 * 30))   # 30 s of game, a 40 s dump of zeros
        self.assertEqual(len(r), 1)
        self.assertIn("exact silence", r[0])

    def test_state_box_shape_is_not(self):
        # sr_state_box, 11-20: a 16 s dump of zeros and 299 vblanks (5 s) of game
        self.assertEqual(audio_reasons(16, perf(299)), [])

    def test_run_that_stopped_in_a_menu_is_not(self):
        self.assertEqual(audio_reasons(30, "no game block here\n"), [])
        self.assertEqual(audio_reasons(30, None), [])

    def test_game_time_counts_every_game_of_a_chain(self):
        self.assertEqual(len(audio_reasons(60, perf(60 * 12) + perf(60 * 12))), 1)

    def test_pal_rate(self):
        with tempfile.TemporaryDirectory() as d:
            Path(d, "perf.log").write_text(perf(1000, pal=1), newline="\n")
            self.assertAlmostEqual(rt.game_seconds(str(Path(d, "perf.log"))), 20.0)

    def test_audible_game_is_not_flagged(self):
        self.assertEqual(audio_reasons(40, perf(60 * 30), tone_from=5), [])


if __name__ == "__main__":
    unittest.main()
