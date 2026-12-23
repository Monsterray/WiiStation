"""frame_pace.py VTL_NN.BIN [--win VBLANKS]

How evenly a run showed its frames, from the per-vblank timeline (vtl_NN.bin, perf_prof.c):
per window the speed, load, picture rate, the share of pictures that came 1, 2, 3, 4+ emulated
vblanks after the last (30 fps = 2, 20 fps = 3), and how many of the "2" pictures were late on
the Wii's clock (over 1.25 x their time). A picture that is late in emulated vblanks is the
game's own frame drop (a PS1 has it too, if its CPU/GPU work is timed right); one late only on the Wii's
clock is ours. The video rate (PAL 50) is the game's in the perf.log beside the file; without one, NTSC. Times are per vblank record, so a late picture is known to +-1 vblank.
"""
import os
import re
import sys
from chain_table import games, results_log, vbl_hz
from vtl_view import load


def video_rate(path):
    """vblanks per second of the game vtl_NN.bin is about: its wall: line in the run's results log"""
    n, log = re.search(r"vtl_(\d+)\.bin$", path), results_log(os.path.dirname(path) or ".")
    walls = {g: b.get("wall", {}) for g, _, _, b in games(log)} if n and os.path.isfile(log) else {}
    return vbl_hz(walls.get(int(n.group(1)), {}) if n else {})


def rows(path, win, hz):
    r = load(path)
    t, last_v, last_t, out = 0.0, None, 0.0, {}
    for v, x in enumerate(r):
        t += x[0]
        o = out.setdefault(v // win, dict(n=0, wall=0.0, idle=0.0, pres=0, iv=[0] * 5, late=0, worst=0.0, slow=0, jit=0.0))
        o["n"] += 1; o["wall"] += x[0]; o["idle"] += x[3]; o["pres"] += x[5]; o["jit"] += x[6]
        o["slow"] += x[0] > 1.05 * 1000 / hz and x[3] == 0
        if x[5]:
            if last_v is not None:
                d = v - last_v
                o["iv"][min(d, 4)] += 1
                w = t - last_t
                if d == 2 and w > 1.25 * 2 * 1000 / hz:
                    o["late"] += 1
                if d == 2:
                    o["worst"] = max(o["worst"], w)
            last_v, last_t = v, t
    return out


def main():
    a = sys.argv[1:]
    if not a or a[0].startswith("-"):
        sys.exit(__doc__)
    win = int(a[a.index("--win") + 1]) if "--win" in a else 600
    hz = video_rate(a[0])
    print("  vblank  speed  load%   fps |  1vbl  2vbl  3vbl  4+vbl | late2 worst2_ms slowvbl jit_ms")
    for k, o in sorted(rows(a[0], win, hz).items()):
        iv = o["iv"]
        print(f"{k * win:8d}  {o['n'] / hz * 1000 / o['wall']:5.3f}  {100 * (1 - o['idle'] / o['wall']):5.1f} {o['pres'] * hz / o['n']:5.1f} |"
              f" {iv[1]:5d} {iv[2]:5d} {iv[3]:5d} {iv[4]:5d}  | {o['late']:5d} {o['worst']:8.1f} {o['slow']:7d} {o['jit']:6.1f}")


if __name__ == "__main__":
    main()
