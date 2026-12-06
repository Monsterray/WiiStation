#!/usr/bin/env python3
"""check.py RUN_DIR -- PASS/FAIL per phase and renderer for tests/gpu_fill (see fill_test.c).

RUN_DIR is a chain run of scripts/chains/gpu_fill.txt. Each chained game left one "xfbcol:" line
per vblank in perf.log: the mean Y, Cb, Cr of the picture on the TV. Its seven phases are 40 vblanks
each, anchored on the end of the red one (phase 0) and, for the mixed colour, on the end of the
blue block (see judge).

Phases 0 (full red) and 1 (full blue) calibrate the screen. A mean colour is linear in the
pixels, so a picture that is half one colour and half the other has the mean of the two:
  phases 2 FILLB and 3 MOVE (Micro Machines V3) must equal blue   (fails: red = the fill reached
                the picture being drawn)
  phase 4 HALF  must equal (red + blue) / 2   (fails: (black + blue) / 2 = the next frame's
                background was cleared black instead of in the fill's colour)
  phases 5 ALL and 6 ONCE: the same (red + blue) / 2.
A phase is judged on its steady frames (the first 12 are the transition); every one of them must
be within TOL of the expected colour, so a one-frame flash fails too. Exit code 0 if all pass.
"""
import os
import re
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "scripts"))
from chain_table import END  # noqa: E402

PHASE = 40
SKIP = 12            # frames of a phase not judged: the previous phase's last picture may still show
EDGE_JITTER = 2      # frames the second colour edge may sit off the 3-phase grid
TOL = 6            # per channel, 0-255
START_STEP = 15      # a picture is another colour when a channel moves this far (red, blue and the mix are >= 19 apart)
NAMES = ["RED", "BLUE", "FILLB", "MOVE", "HALF", "ALL", "ONCE"]
N = len(NAMES)
XC = re.compile(r"xfbcol: vbl=(\d+) y=(\d+) cb=(\d+) cr=(\d+)")


def games(perf):
    """[(set, [(y, cb, cr) per vblank])] one entry per chained game, in order"""
    out, cur = [], []
    for line in open(perf, errors="replace"):
        m = XC.search(line)
        if m:
            cur.append(tuple(int(v) for v in m.groups()[1:]))
            continue
        m = END.match(line.rstrip("\r\n"))
        if m:
            out.append((m["set"] or "-", cur))
            cur = []
    return out


def mean(cols):
    return tuple(sum(c[i] for c in cols) / len(cols) for i in range(3))


def far(a, b):
    return max(abs(x - y) for x, y in zip(a, b)) >= START_STEP


def judge(cols):
    """[(phase name, ok, text)] for one game's xfbcol series"""
    if not cols:
        return [("run", False, "no xfbcol lines (the run did not reach the window's end)")]
    t0 = next((i for i, c in enumerate(cols) if far(c, cols[0])), None)
    # The program's first presents can reach the TV a few vblanks late (a chained game also starts
    # on the previous game's last picture), so the grid is anchored on the end of the red phase:
    # the first vblank after the red picture is established whose colour is not red any more.
    t1 = None if t0 is None else next((i for i in range(t0 + SKIP, len(cols))
                                       if far(cols[i], cols[t0 + SKIP])), None)
    if t1 is None or t1 < PHASE or len(cols) < t1 + (N - 1) * PHASE:
        return [("run", False, "the program's pictures never appeared or the run ended early "
                 "(first change at %s, red ends at %s, %d vblanks)" % (t0, t1, len(cols)))]
    # The TV shows the program's vblanks with a jitter of a frame or so (OpenGX on a Wii presents a
    # vblank late or early now and then), so one grid anchored on the red end drifts. The mixed
    # colour starts at a second edge, the end of the blue block (BLUE, FILLB, MOVE); the grid for
    # HALF, ALL and ONCE is anchored on that edge, and MOVE ends there. The block must still be
    # three phases long (within EDGE_JITTER frames), so a missing or doubled phase fails.
    t2 = next((i for i in range(t1 + SKIP, len(cols)) if far(cols[i], cols[t1 + SKIP])), None)
    if t2 is None or abs(t2 - t1 - 3 * PHASE) > EDGE_JITTER or len(cols) < t2 + 3 * PHASE:
        return [("run", False, "the blue block does not end 3 phases after the red one "
                 "(red ends at %d, the mix starts at %s, %d vblanks)" % (t1, t2, len(cols)))]
    steady = ([cols[t1 - PHASE + SKIP: t1]] + [cols[t1 + (k - 1) * PHASE + SKIP: t1 + k * PHASE] for k in (1, 2)]
              + [cols[t1 + 2 * PHASE + SKIP: t2]]
              + [cols[t2 + j * PHASE + SKIP: t2 + (j + 1) * PHASE] for j in range(3)])
    red, blue = mean(steady[0]), mean(steady[1])
    half = tuple((a + b) / 2 for a, b in zip(red, blue))
    want = {0: red, 1: blue, 2: blue, 3: blue, 4: half, 5: half, 6: half}
    out = []
    for k in range(N):
        worst = max(abs(c[i] - want[k][i]) for c in steady[k] for i in range(3))
        got = mean(steady[k])
        out.append((NAMES[k], worst <= TOL,
                    "worst deviation %.0f (limit %d), mean y/cb/cr %s want %s" %
                    (worst, TOL, "/".join("%.0f" % v for v in got), "/".join("%.0f" % v for v in want[k]))))
    return out


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    perf = os.path.join(sys.argv[1], "perf.log")
    if not os.path.isfile(perf):
        sys.exit("no perf.log in %s" % sys.argv[1])
    bad = 0
    gs = games(perf)
    if not gs:
        sys.exit("FAIL: no chained game found in perf.log")
    for sets, cols in gs:
        for name, ok, text in judge(cols):
            print("%s  %-14s %-5s %s" % ("PASS" if ok else "FAIL", sets, name, text))
            bad += not ok
    print("gpu_fill: %s" % ("all phases pass" if not bad else "%d phase(s) FAIL" % bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
