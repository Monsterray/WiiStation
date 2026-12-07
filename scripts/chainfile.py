#!/usr/bin/env python3
"""chainfile.py -- the one parser of a chain file (an autoboot.txt), for every script.

The rules are WiiStation's own (GamecubeMain.cpp chainLoad, config_parse.h config_chain_line):
  - Line 1 is the header: CR/LF cut, nothing else trimmed. "CHAIN" (any case) = a chain; "BIOS" = the BIOS
    shell; anything else is a single game's autoboot: line 1 its folder, line 2 its file.
  - In a chain, a line that is empty (after CR/LF are cut) or starts with '#' is skipped. A line of spaces is
    not empty. Lines split on '\\n' only, and each is cut at its first '\\r'.
  - A game is three of the other lines: "<vblanks> [input] [K=V ...]", its folder, its file (both taken whole).
    The first line splits on spaces and tabs; its first token read as strtoul must be > 0, or that ONE line is
    skipped. State=, DiscPrompt= and SmbBench= are fields of their own; other K=V tokens are settings; a token
    without '=' is the input script (the last one wins). A game cut off by the end of the file is dropped.
  - WiiStation runs the first CHAIN_MAX games; parse() returns every game, `.runs` says if it would run.
  - A line longer than LINE_MAX - 2 bytes (counted before the CR cut) that does not start with '#', read before
    CHAIN_MAX games are complete, makes WiiStation refuse the whole chain ("chain: ERROR"): Chain.errors names it.
  - `#expect REGEX` / `#expect !REGEX` comment lines belong to the next game (tools only: run_verdict.py).

  python scripts/chainfile.py CHAINFILE            one line per game: n, vblanks, device, folder, file, input
  python scripts/chainfile.py --isos AUTOBOOT      the sd:/wiistation/isos/ folders it names, one per line
                                                   (dolphin_run.sh stages these; a missing file prints nothing)
  python scripts/chainfile.py --scripts CHAINFILE  its input scripts under sd:/wiistation/, sorted, one per line (wsx.sh chain);
                                                   exit 2 and the reason when WiiStation would not start it as a chain
Standard library only.
"""
import os
import re
import sys

CHAIN_MAX = 64       # GamecubeMain.cpp: entries past it are dropped
LINE_MAX = 256       # config_parse.h CONFIG_LINE_MAX: fgets buffer, so 254 bytes plus the newline
DEVICES = ("sd", "usb", "smb", "dvd")
ISOS = "sd:/wiistation/isos/"
SCRIPTS = "sd:/wiistation/"
EXPECT = re.compile(r"#expect\s+(!?)(.*\S)")


class Game:
    """One game of a chain (or the single game of an autoboot): see the module rules."""

    def __init__(self, n, line, lineno, vblanks, folder, file, expects=(), expect_lines=()):
        self.n = n                      # 1-based, the number perf.log's end line and the per-game files use
        self.line = line                # the first line as written (CR cut); None for a single autoboot
        self.lineno = lineno            # 1-based line number of the first line in the file
        self.vblanks = vblanks          # None for a single autoboot
        self.folder = folder
        self.file = file
        self.expects = list(expects)    # [("!" or "", regex)]
        self.expect_lines = list(expect_lines)   # the raw "#expect ..." lines, for a tool that writes them again
        self.input = ""
        self.settings = []              # "K=V" tokens in order, without State=/DiscPrompt=/SmbBench=
        self.state = self.discprompt = ""
        self.smbbench = False
        for tok in _tokens(line or "")[1:]:
            low = tok.lower()
            if low.startswith("state="):
                self.state = tok[6:]
            elif low.startswith("discprompt="):
                self.discprompt = tok[11:]
            elif low.startswith("smbbench="):
                self.smbbench = _atoi(tok[9:]) != 0
            elif "=" in tok:
                self.settings.append(tok)
            else:
                self.input = tok

    @property
    def device(self):
        """sd, usb, smb or dvd from the folder line ("" for another prefix)."""
        m = re.match(r"(sd|usb|smb|dvd):/", self.folder.strip())
        return m.group(1) if m else ""

    @property
    def iso(self):
        """The library key of an sd:/wiistation/isos/<key> folder (trailing spaces cut), else None."""
        f = self.folder.strip()
        return f[len(ISOS):] if f.startswith(ISOS) else None

    @property
    def script(self):
        """The input script under sd:/wiistation/ (scripts/autoinput/<name>), or "" for none or another place."""
        return self.input[len(SCRIPTS):] if self.input.startswith(SCRIPTS) else ""

    @property
    def rest(self):
        """The first line after the vblank count (input and settings, as written)."""
        return self.line.split(None, 1)[-1] if self.line else ""

    @property
    def name(self):
        """'<folder name>/<file>'."""
        return os.path.basename(self.folder.rstrip("/")) + "/" + self.file

    @property
    def runs(self):
        """False for a game past CHAIN_MAX: WiiStation drops it."""
        return self.n <= CHAIN_MAX

    def __repr__(self):
        return "Game(%d, %r, %r, %r)" % (self.n, self.line, self.folder, self.file)


class Chain:
    """kind: "chain", "bios", "single" or "empty"; header: line 1 (CR cut); games: [Game]; errors: [str]."""

    def __init__(self, kind, header, games, errors):
        self.kind, self.header, self.games, self.errors = kind, header, games, errors


def _tokens(line):
    """strtok(line, " \\t"): spaces and tabs only."""
    return [t for t in re.split(r"[ \t]+", line) if t]


def _atoi(s):
    m = re.match(r"\s*[+-]?\d+", s)
    return int(m.group(0)) if m else 0


def _strtoul(tok):
    """strtoul(tok, NULL, 10) for a token without spaces: the leading digits (a sign allowed), else 0."""
    m = re.match(r"([+-]?)(\d+)", tok)
    if not m:
        return 0
    v = int(m.group(2))
    return (-v) % (1 << 32) if m.group(1) == "-" else v


def read_bytes(data, errors="replace"):
    """A Chain from the bytes of a chain/autoboot file."""
    raw = data.split(b"\n")
    if raw and raw[-1] == b"":
        raw.pop()   # the newline that ends the last line starts no line of its own
    lines = [r.split(b"\r", 1)[0].decode("utf-8", errors) for r in raw]
    if not lines:
        return Chain("empty", "", [], [])
    header = lines[0]
    if header.upper() == "BIOS":
        return Chain("bios", header, [], [])
    if header.upper() != "CHAIN":
        file = lines[1] if len(lines) > 1 else ""
        games = [Game(1, None, 1, None, header, file)] if header and file else []
        return Chain("single", header, games, [])
    games, errors, pend, pend_raw, i = [], [], [], [], 1

    def data_line():
        """(line number, text) of the next line that is not empty or a comment, or (None, None)."""
        nonlocal i
        while i < len(lines):
            n, t, r = i + 1, lines[i], raw[i]
            i += 1
            m = EXPECT.match(t)
            if m:
                pend.append((m.group(1), m.group(2)))
                pend_raw.append(t)
            # config_chain_line checks the length before it cuts the CR, so a long line that starts with '\r' is
            # refused too; it stops reading after CHAIN_MAX games, so a long line past them refuses nothing
            if len(r) > LINE_MAX - 2 and not r.startswith(b"#") and len(games) < CHAIN_MAX:
                errors.append("line %d is longer than %d characters: WiiStation refuses the chain" % (n, LINE_MAX - 2))
            if t.startswith("#") or not t:
                continue
            return n, t
        return None, None

    while True:
        n, first = data_line()
        if first is None:
            break
        toks = _tokens(first)
        vbl = _strtoul(toks[0]) if toks else 0
        if not vbl:
            continue
        exp, exp_raw = pend[:], pend_raw[:]
        del pend[:], pend_raw[:]
        _, folder = data_line()
        _, file = data_line()
        if file is None:
            break
        games.append(Game(len(games) + 1, first, n, vbl, folder, file, exp, exp_raw))
    return Chain("chain", header, games, errors)


def read(path, errors="replace"):
    """A Chain from a file."""
    with open(path, "rb") as f:
        return read_bytes(f.read(), errors)


def parse(path):
    """The games of a chain (or single autoboot) file: [Game]."""
    return read(path).games


def main(argv):
    sys.stdout.reconfigure(encoding="utf-8", newline="\n")   # read by bash: the file's own bytes, no CR on Windows
    if len(argv) == 2 and argv[0] == "--scripts":
        c = read(argv[1])
        if c.kind != "chain":
            print("%s: the first line is not CHAIN -- WiiStation would sit on a blocking message box (measured 2026-10-17)" % argv[1])
            return 2
        if c.errors:
            print("\n".join("%s: %s" % (argv[1], e) for e in c.errors))
            return 2
        for s in sorted({g.script for g in c.games if g.script}):
            print(s)
        return 0
    if len(argv) == 2 and argv[0] == "--isos":
        try:
            games = parse(argv[1])
        except OSError:
            return 0
        for g in games:
            if g.iso:
                print(g.iso)
        return 0
    if len(argv) != 1:
        sys.exit(__doc__)
    c = read(argv[0])
    print("kind %s, %d game(s)" % (c.kind, len(c.games)))
    for e in c.errors:
        print("ERROR " + e)
    for g in c.games:
        print("%3d %6s %-4s %s | %s | %s" % (g.n, g.vblanks, g.device, g.folder, g.file, g.input))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
