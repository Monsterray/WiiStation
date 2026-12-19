"""Host test of the share-versus-card audio verdict (scripts/audio_silence.py), on perf.logs written
the way a chain run writes them: python -m unittest tests/audio_silence_test.py

The verdict must be able to fail: a share with more audible silences than its card control, a pair
that played no XA, and a build with no silence line each say CHECK."""
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
import audio_silence  # noqa: E402

CHAIN = """CHAIN
# a test chain
2400 BiosDevice=1
smb:/Modding Systems/PSX/ROMs/Game of Life, The (USA)
Game of Life, The (USA).cue
2400 BiosDevice=1
sd:/wiistation/isos/Game of Life, The
Game of Life, The (USA).cue
"""


def block(xa, guest=(0,) * 5, host=(0,) * 5, silence=True):
    line = ""
    if silence:
        line = "silence: min_ms=20 total=%d guest=%d host=%d guest_hist=%s host_hist=%s\n" % (
            sum(guest) + sum(host), sum(guest), sum(host), "/".join(map(str, guest)), "/".join(map(str, host)))
    return "--- perf (test) ---\nxa: sectors=%d starts=1\n%s" % (xa, line)


def perf_log(*games):
    out = ""
    for i, b in enumerate(games, 1):
        out += b + "=== chain %d/%d end vblanks=2400 set=BiosDevice=1 at=2026-11-19T00:00:00 rom=Game of Life, The (USA).cue ===\n" % (i, len(games))
    return out


class SilenceTest(unittest.TestCase):
    def verdict(self, *games, allow=1):
        with tempfile.TemporaryDirectory() as d:
            run = pathlib.Path(d)
            (run / "chain.txt").write_text(CHAIN)
            (run / "perf.log").write_text(perf_log(*games))
            return audio_silence.judge(audio_silence.silences(str(run)), allow)

    def test_chain_devices(self):
        self.assertEqual(audio_silence.chain_devices(CHAIN), ["smb", "sd"])

    def test_a_share_as_audible_as_the_card_is_ok(self):
        status, lines = self.verdict(block(900, guest=(1, 0, 0, 0, 0)), block(900, guest=(1, 0, 0, 0, 0)))
        self.assertEqual(status, "OK", lines)

    def test_one_stray_silence_is_allowed_but_not_two(self):
        self.assertEqual(self.verdict(block(900, guest=(1, 0, 0, 0, 0)), block(900))[0], "OK")
        status, lines = self.verdict(block(900, guest=(2, 0, 0, 0, 0)), block(900))
        self.assertEqual(status, "CHECK")
        self.assertIn("WORSE", lines[0])

    def test_guest_gaps_and_host_dry_runs_are_one_figure(self):
        status, lines = self.verdict(block(900, guest=(0, 1, 0, 0, 0), host=(1, 0, 0, 1, 0)), block(900))
        self.assertEqual(status, "CHECK")
        self.assertIn("share 3 audible silences", lines[0])
        self.assertIn("guest 1, host 2", lines[0])
        self.assertIn("1/1/0/1/0", lines[0])

    def test_no_xa_is_not_a_pass(self):
        for share, card in ((0, 900), (900, 0)):
            status, lines = self.verdict(block(share), block(card))
            self.assertEqual(status, "CHECK", lines)
            self.assertIn("no XA played", lines[0])

    def test_a_build_without_the_probe_is_not_a_pass(self):
        status, lines = self.verdict(block(900, silence=False), block(900, silence=False))
        self.assertEqual(status, "CHECK", lines)

    def test_a_chain_without_a_pair_has_nothing_to_say(self):
        with tempfile.TemporaryDirectory() as d:
            run = pathlib.Path(d)
            (run / "chain.txt").write_text("CHAIN\n1800\nsd:/wiistation/isos/X\nX.cue\n")
            (run / "perf.log").write_text(perf_log(block(900)))
            self.assertEqual(audio_silence.judge(audio_silence.silences(str(run))), ("OK", []))


if __name__ == "__main__":
    unittest.main()
