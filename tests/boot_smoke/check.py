#!/usr/bin/env python3
"""check.py RUN_DIR -- PASS/FAIL for tests/boot_smoke (the run of scripts/chains/boot_smoke.txt).

Games 1-3 (the Game of Life, SpongeBob SuperSponge, Toy Story 2) look black when something is wrong
with the first presents: each game passes when one of its five TV pictures (xfb_NN.bin, numbered on
through the chain) is not a single colour. Game 4 (Chef's Luv Shack) waits on PRESS START: its last
picture must differ from its title picture, or Start did not get past it.
Every game also leaves its two scheduled dumps (scripts/autoinput/boot_smoke.txt: "dump" lines;
vram_gNN.bin, vram_gNN_d02.bin and the xfb files) as files of its own, not one game's over another's.
The debug overlay is about 2% of a picture, so 95% of one colour is a picture with nothing on it.
Exit code 0 if everything passes.
"""
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "scripts"))
from xfb_flat import dominant  # noqa: E402

GAMES, PICS = 3, 5      # the games that once looked black; pictures each
CHEF_PICS = 4           # the title is the second, the last is after Start
MAX_FLAT = 0.95
DUMPS = 2               # "dump" lines per game in boot_smoke.txt
MIN_DIFF = 10.0         # mean YUYV byte difference (0-255) between two pictures that are not the same


def xfb(run, n):
    return os.path.join(run, "xfb_%02d.bin" % n)


def pixels(path):
    b = open(path, "rb").read()
    w, h = struct.unpack(">II", b[:8])
    return np.frombuffer(b[8:8 + w * h * 2], dtype=np.uint8).astype(np.int16)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    run = sys.argv[1]
    bad = 0

    def say(ok, text):
        nonlocal bad
        bad += not ok
        print("%s  %s" % ("PASS" if ok else "FAIL", text))

    need = GAMES * PICS + CHEF_PICS
    missing = [n for n in range(1, need + 1) if not os.path.isfile(xfb(run, n))]
    if missing:
        say(False, "pictures missing: xfb_%s (an `xfb` line, --env XFB_RAM=1; did the chain finish?)" % ", xfb_".join("%02d" % n for n in missing))
        sys.exit(1)
    for g in range(GAMES):
        shares = [(n, dominant(xfb(run, n))) for n in range(g * PICS + 1, (g + 1) * PICS + 1)]
        n, s = min(shares, key=lambda x: x[1])
        say(s <= MAX_FLAT, "game %d: the least flat picture, xfb_%02d, has %.0f%% in its most common colour (limit %.0f%%)" % (g + 1, n, s * 100, MAX_FLAT * 100))
    title, last = GAMES * PICS + 2, need
    d = float(np.abs(pixels(xfb(run, title)) - pixels(xfb(run, last))).mean())
    say(d >= MIN_DIFF, "game %d (Chef): the last picture differs from the title by %.1f (limit %.1f)" % (GAMES + 1, d, MIN_DIFF))
    for g in range(1, GAMES + 2):
        files = ["%s_g%02d%s.bin" % (kind, g, "" if k == 1 else "_d%02d" % k) for k in range(1, DUMPS + 1) for kind in ("vram", "xfb")]
        gone = [f for f in files if not os.path.isfile(os.path.join(run, f)) or os.path.getsize(os.path.join(run, f)) == 0]
        say(not gone, "game %d: dump files %s%s" % (g, "all there" if not gone else "missing or empty: ", ", ".join(gone)))
    print("boot_smoke: %s" % ("all pass" if not bad else "%d check(s) FAIL" % bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
