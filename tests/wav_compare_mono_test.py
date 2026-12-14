"""Host test of wav_compare.py --mono (the Mono output's proof against a stereo run, `wsx.sh audio A B --mono`):
python -m unittest tests/wav_compare_mono_test.py

The check must be able to fail: a mono dump played at half speed (each stereo frame read as two mono samples, the
old iDisStereo trap), one with L != R, one off by one sample, an empty one and one at another rate each fail it."""
import array
import contextlib
import io
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
import wav_compare  # noqa: E402


def dump(frames, rate=48000):
    s = array.array("h")
    for l, r in frames:
        s.append(l); s.append(r)
    return {"path": "x", "ch": 2, "rate": rate, "frames": len(frames), "truncated": False, "samples": s}


def stereo(n=4000):
    out, v = [], 12345
    for i in range(n):
        v = (v * 1103515245 + 12345) & 0xFFFFFFFF
        l = ((v >> 8) & 0xFFFF) - 32768
        r = ((v >> 3) & 0xFFFF) - 32768
        out.append((l, r))
    out[0] = (32767, 32767); out[1] = (-32768, -32768); out[2] = (-1, -2)   # full scale, an odd negative sum
    return out


def run(a, b):
    with contextlib.redirect_stdout(io.StringIO()) as o:
        rc = wav_compare.mono_of(a, b)
    return rc, o.getvalue()


class MonoCheck(unittest.TestCase):
    def setUp(self):
        self.st = stereo()
        self.mono = [((l + r) >> 1, (l + r) >> 1) for l, r in self.st]

    def test_exact_mono_passes(self):
        rc, out = run(dump(self.st), dump(self.mono))
        self.assertEqual(rc, 0, out)
        self.assertEqual(self.mono[2], (-2, -2))          # rounds down, as downmix.h does

    def test_half_speed_fails(self):
        # the old trap: the DSP reads two mono samples per stereo frame, so the stream is twice as long
        slow = []
        for l, r in self.st:
            m = (l + r) >> 1
            slow += [(m, m), (m, m)]
        rc, out = run(dump(self.st), dump(slow))
        self.assertEqual(rc, 1, out)

    def test_channels_differ_fails(self):
        bad = list(self.mono); bad[100] = (bad[100][0], bad[100][0] ^ 1)
        rc, out = run(dump(self.st), dump(bad))
        self.assertEqual(rc, 1, out)

    def test_truncating_divide_fails(self):
        trunc = [(int((l + r) / 2), int((l + r) / 2)) for l, r in self.st]
        rc, out = run(dump(self.st), dump(trunc))
        self.assertEqual(rc, 1, out)

    def test_shorter_run_is_judged_on_the_overlap(self):
        # runs stop at a wall-clock kill: a shorter mono dump that matches all the way passes, with the lengths shown
        rc, out = run(dump(self.st), dump(self.mono[:-100]))
        self.assertEqual(rc, 0, out)
        self.assertIn("lengths differ", out)

    def test_dsp_delay_found(self):
        # the DSP path's mono starts one AESND chunk (576 frames) late: same samples, one constant delay
        late = [(0, 0)] * 576 + self.mono
        rc, out = run(dump(self.st), dump(late))
        self.assertEqual(rc, 0, out)
        self.assertIn("B lags A by 576 frames", out)

    def test_tolerance(self):
        off = [(v + 1, v + 1) if i % 7 == 0 and v < 32767 else (v, v) for i, (v, _) in enumerate(self.mono)]
        rc, out = run(dump(self.st), dump(off))
        self.assertEqual(rc, 1, out)
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(wav_compare.mono_of(dump(self.st), dump(off), tol=1), 0)
        # a tolerance never excuses L != R
        lr = list(self.mono); lr[50] = (lr[50][0], lr[50][0] + (1 if lr[50][0] < 32767 else -1))
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(wav_compare.mono_of(dump(self.st), dump(lr), tol=1), 1)

    def test_empty_fails(self):
        rc, out = run(dump(self.st), dump([]))
        self.assertEqual(rc, 1, out)

    def test_rate_differs_fails(self):
        rc, out = run(dump(self.st), dump(self.mono, rate=32000))
        self.assertEqual(rc, 1, out)


if __name__ == "__main__":
    unittest.main()
