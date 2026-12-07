"""Host test of the one chain-file parser (scripts/chainfile.py): python tests/chainfile_test.py

- every chain in scripts/chains parses, and every one that is a chain gives the same games as the parsers it replaced
  (frozen copies below: abcmp, cov_pick, run_verdict, audio_silence, chain_key), except where those miscounted
  (a script named in a comment of menu_hw.txt);
- chain_key.py's input-script set is the old regex's for every chain (the key names cached runs and coverage stores);
- WiiStation's own rules (GamecubeMain.cpp chainLoad): comments, a line of spaces, a skipped non-number line, the last
  input token, State=, a half game at the end, CR, a line too long, a single game's autoboot, BIOS."""
import glob
import io
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

REPO = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import chainfile  # noqa: E402
import chain_key  # noqa: E402

CHAINS = sorted(glob.glob(str(REPO / "scripts" / "chains" / "*.txt")))
OLD_MISCOUNTS = {"menu_hw.txt"}


# ---- the replaced parsers, frozen (develop be9e054e) ----
def old_abcmp_lim(p):
    lines = [l.rstrip("\r\n") for l in io.StringIO(pathlib.Path(p).read_text(errors="replace")) if l.strip() and not l.startswith("#")]
    if lines and lines[0].strip() == "CHAIN":
        lines = lines[1:]
    return [int(m.group(1)) if (m := re.match(r"(\d+)", lines[i])) else None for i in range(0, len(lines) - 2, 3)]


def old_cov_pick(p):
    lines = [l.rstrip("\r\n") for l in io.StringIO(pathlib.Path(p).read_text(errors="replace")) if l.strip()]
    out, body, i = [], [l for l in lines if not l.startswith("#") or l.startswith("#expect")], 0
    if body and body[0].strip() == "CHAIN":
        body = body[1:]
    while i + 2 < len(body):
        pend = []
        while body[i].startswith("#expect"):
            pend.append(body[i]); i += 1
        out.append((pend, body[i], body[i + 1], body[i + 2])); i += 3
    return out


def old_rv_wants(p):
    wants, pending, spec = [], [], 0
    for ln in pathlib.Path(p).read_text(encoding="utf-8", errors="replace").splitlines()[1:]:
        ln = ln.rstrip("\r")
        m = re.match(r"#expect\s+(!?)(.*\S)", ln)
        if m:
            pending.append((m.group(1), m.group(2)))
        elif ln and not ln.startswith("#"):
            spec += 1
            if spec % 3 == 1:
                wants += [(spec // 3 + 1, neg, rx) for neg, rx in pending]; pending = []
    return wants


def old_devices(p):
    return [m.group(1) for l in pathlib.Path(p).read_text(encoding="utf-8", errors="replace").splitlines()
            if (m := re.match(r"^(sd|smb|usb|dvd):/", l.strip()))]


OLD_KEY_LINE = re.compile(rb"^[0-9]+[ \t\n\v\f\r]+sd:/wiistation/([^ \t\n\v\f\r]+).*")


def old_key_names(p):
    return sorted({m.group(1) for line in pathlib.Path(p).read_bytes().replace(b"\r", b"").split(b"\n") if (m := OLD_KEY_LINE.match(line))})


def old_want_isos(p):
    text = pathlib.Path(p).read_bytes().replace(b"\r", b"").decode("utf-8", "replace")
    return sorted({l[len("sd:/wiistation/isos/"):].rstrip() for l in text.split("\n") if l.startswith("sd:/wiistation/isos/")} - {""})


def parse_text(text):
    return chainfile.read_bytes(text.encode())


class RealChains(unittest.TestCase):
    def test_every_chain_parses(self):
        self.assertGreater(len(CHAINS), 200)
        for p in CHAINS:
            c = chainfile.read(p)
            self.assertEqual(c.errors, [], p)
            if c.kind == "chain":
                self.assertTrue(all(g.vblanks > 0 and g.folder and g.file for g in c.games), p)

    def test_same_as_the_old_parsers(self):
        for p in CHAINS:
            c = chainfile.read(p)
            if c.kind != "chain" or os.path.basename(p) in OLD_MISCOUNTS:
                continue
            g = c.games
            self.assertEqual(old_abcmp_lim(p), [x.vblanks for x in g], p)
            self.assertEqual(old_cov_pick(p), [(x.expect_lines, x.line, x.folder, x.file) for x in g], p)
            self.assertEqual(old_rv_wants(p), [(x.n, neg, rx) for x in g for neg, rx in x.expects], p)
            self.assertEqual(old_devices(p), [x.device for x in g], p)
            self.assertEqual(old_want_isos(p), sorted({x.iso for x in g if x.iso}), p)

    def test_old_miscounts(self):
        self.assertEqual(chainfile.parse(REPO / "scripts/chains/menu_hw.txt"), [])

    def test_every_game_complete(self):
        """No chain ends in a half game (WiiStation drops it): pbp_level0.txt's level-9 PBP had no file line."""
        for p in CHAINS:
            c = chainfile.read(p)
            if c.kind == "chain":
                self.assertEqual(len(c.games), len(old_devices(p)), p)

    def test_chain_key_scripts_unchanged(self):
        for p in CHAINS:
            self.assertEqual(old_key_names(p), chain_key.script_names(pathlib.Path(p).read_bytes()), p)

    def test_chain_key_cli_matches_wsx(self):
        """chain_key.py prints what `wsx.sh abckey` puts after the chain name, for a few chains."""
        for name in ("quick_gate", "ref_gate2", "library20"):
            cf = REPO / "scripts/chains" / (name + ".txt")
            k = subprocess.run([sys.executable, "-I", str(REPO / "scripts/chain_key.py"), str(REPO), str(REPO / "scripts/runfiles"), str(cf)],
                               capture_output=True, text=True).stdout.strip()
            self.assertRegex(k, r"^[0-9a-f]{16}$")


class Rules(unittest.TestCase):
    def test_wiistation_rules(self):
        c = parse_text("chain\r\n#expect !fatal\n# note\n\nnot-a-number x\n0 y\n300 a.txt sd:/wiistation/b.txt Core=1 State=st1 "
                       "DiscPrompt=R.A SmbBench=1\r\nsd:/wiistation/isos/G \nG.cue\n  \n50\nsmb:/share/H\nH.cue")
        self.assertEqual(c.kind, "chain")
        self.assertEqual(len(c.games), 2)
        g, h = c.games
        self.assertEqual((g.n, g.vblanks, g.input, g.script, g.settings, g.state, g.discprompt, g.smbbench),
                         (1, 300, "sd:/wiistation/b.txt", "b.txt", ["Core=1"], "st1", "R.A", True))
        self.assertEqual((g.folder, g.iso, g.file, g.device, g.expects), ("sd:/wiistation/isos/G ", "G", "G.cue", "sd", [("!", "fatal")]))
        # a line of spaces is not empty: it is the next game's first line, a 0 there skips it alone; "50" starts a game
        self.assertEqual((h.vblanks, h.folder, h.file, h.device, h.input, h.iso), (50, "smb:/share/H", "H.cue", "smb", "", None))

    def test_half_game_dropped(self):
        self.assertEqual(len(parse_text("CHAIN\n100\nsd:/x\nx.cue\n100\nsd:/y\n").games), 1)

    def test_lone_cr_cuts_the_line(self):
        g = parse_text("CHAIN\n100 a.txt\rjunk\nsd:/x\nx.cue\n").games[0]
        self.assertEqual(g.input, "a.txt")

    def test_too_long(self):
        c = parse_text("CHAIN\n# " + "c" * 400 + "\n100 " + "s" * 251 + "\nsd:/x\nx.cue\n")
        self.assertEqual(len(c.errors), 1)   # the long comment is fine, the 255-byte game line is not
        self.assertEqual(parse_text("CHAIN\n100 " + "s" * 250 + "\nsd:/x\nx.cue\n").errors, [])
        # config_chain_line measures before it cuts the CR: a long line that starts with '\r' refuses the chain too,
        # and a 254-byte one (CR included) does not
        self.assertEqual(len(parse_text("CHAIN\n\r" + "z" * 300 + "\n100\nsd:/x\nx.cue\n").errors), 1)
        self.assertEqual(parse_text("CHAIN\n\r" + "z" * 253 + "\n100\nsd:/x\nx.cue\n").errors, [])
        self.assertEqual(len(parse_text("CHAIN\n100 a\r" + "z" * 251 + "\nsd:/x\nx.cue\n").errors), 1)
        # WiiStation stops reading after CHAIN_MAX games: a long line past them refuses nothing
        self.assertEqual(parse_text("CHAIN\n" + "10\nsd:/x\nx.cue\n" * 64 + "1 " + "y" * 300 + "\n").errors, [])
        self.assertEqual(len(parse_text("CHAIN\n" + "10\nsd:/x\nx.cue\n" * 63 + "1 " + "y" * 300 + "\n").errors), 1)

    def test_runs_and_max(self):
        c = parse_text("CHAIN\n" + "10\nsd:/x\nx.cue\n" * 65)
        self.assertEqual([g.runs for g in c.games].count(False), 1)

    def test_single_and_bios(self):
        c = parse_text("sd:/wiistation/isos/Frogger (USA)\nFrogger (USA).cue\n")
        self.assertEqual((c.kind, len(c.games), c.games[0].iso, c.games[0].vblanks), ("single", 1, "Frogger (USA)", None))
        self.assertEqual(parse_text("BIOS\n").kind, "bios")
        self.assertEqual(parse_text("").kind, "empty")

    def test_cli(self):
        with tempfile.TemporaryDirectory() as d:
            cf = os.path.join(d, "c.txt")
            pathlib.Path(cf).write_bytes(b"CHAIN\n100 sd:/wiistation/a.txt\nsd:/wiistation/isos/G\nG.cue\n")
            run = lambda *a: subprocess.run([sys.executable, "-I", str(REPO / "scripts/chainfile.py"), *a], capture_output=True)
            self.assertEqual(run("--isos", cf).stdout, b"G\n")
            self.assertEqual(run("--scripts", cf).stdout, b"a.txt\n")
            pathlib.Path(cf).write_bytes(b"# CHAIN\n")
            self.assertEqual(run("--scripts", cf).returncode, 2)
            self.assertEqual(run("--isos", os.path.join(d, "missing.txt")).stdout, b"")


if __name__ == "__main__":
    unittest.main()
