#!/usr/bin/env python3
"""Where the menu drew each Wii Remote hand: the measurement behind dsu_pointer.py's calibration.

  pointer_calib.py RUN_DIR [--every N] [--from F] [--to T] [--csv OUT]
  pointer_calib.py RUN_DIR --steps POINTER.txt --log RUN.pointer.log [--screenmode N]

RUN_DIR is a `wsx.sh menu --pointer` run kept with KEEP_FRAMES=1 (.runs/menu_NAME_a). Every Nth
frame is searched for hands: pixels that differ from the background (the per-pixel median of
frames across the run, so a moving hand drops out) and are the hand's white fill or black
outline. Each blob the size of a hand gives one hotspot, in menu pixels (640x480; the dump is
stretched to 824 wide, so x is scaled back). The hotspot is the built-in point pose's (12, 7)
at scale 1.04 (src/ui/libgui/resources/Hand.bin): the fingertip's centre, 2 art pixels below its
top, so hotspot = (tip centre x - 0.9, tip top y + 2.1) in menu pixels, good to about 1 px.

Output: one line per stretch of frames where the hands stayed put (a plateau):
  frames A-B  hand1 x,y  [hand2 x,y ...]
in order, so the stretches line up with the step file's aim/stick steps. With --steps and --log
(the menu run's pointer.txt and <run>.pointer.log, in .runs/menu_NAME/), each aim/stick step is
matched by wall clock instead: the frames written (file time) from 0.4 s after the step until
the next step, and the line gives the step, the target and the hands' median position:
  t  remote  aim X,Y | stick SX,SY   hands x,y [x,y]   (error dx,dy for an aim)
"""
import statistics
import argparse
import os
import re
import sys

import numpy as np
from PIL import Image

MENU_W, MENU_H = 640, 480


def frame_list(run):
    d = os.path.join(run, "frames")
    fs = [f for f in os.listdir(d) if re.match(r"framedump_\d+\.png$", f)]
    fs.sort(key=lambda f: int(re.findall(r"\d+", f)[0]))
    return [(int(re.findall(r"\d+", f)[0]), os.path.join(d, f)) for f in fs]


def load(path):
    return np.asarray(Image.open(path).convert("RGB"), dtype=np.int16)


def blobs(mask, min_px=150):
    """Connected components (4-neighbour) of a boolean mask: [(ys, xs)] of those >= min_px."""
    h, w = mask.shape
    seen = np.zeros_like(mask, dtype=bool)
    out = []
    pts = np.argwhere(mask)
    for y0, x0 in pts:
        if seen[y0, x0]:
            continue
        stack, ys, xs = [(y0, x0)], [], []
        seen[y0, x0] = True
        while stack:
            y, x = stack.pop()
            ys.append(y)
            xs.append(x)
            for ny, nx in ((y - 1, x), (y + 1, x), (y, x - 1), (y, x + 1)):
                if 0 <= ny < h and 0 <= nx < w and mask[ny, nx] and not seen[ny, nx]:
                    seen[ny, nx] = True
                    stack.append((ny, nx))
        if len(ys) >= min_px:
            out.append((np.array(ys), np.array(xs)))
    return out


def hotspots(img, bg, screenmode=0):
    """Hand hotspots in menu pixels. ScreenMode 1/2 draws the menu 848 wide (x -104..744)."""
    h, w, _ = img.shape
    sx = (848 if screenmode else MENU_W) / w
    x0 = -104 if screenmode else 0
    sy = MENU_H / h
    diff = np.abs(img - bg).sum(axis=2) > 60
    white = img.min(axis=2) > 215
    dark = img.max(axis=2) < 70
    mask = diff & (white | dark)
    # the outline and the fill can part where the antialiased edge is neither: join them
    grown = mask.copy()
    for dy in (-2, -1, 1, 2):
        grown |= np.roll(mask, dy, axis=0)
    for dx in (-2, -1, 1, 2):
        grown |= np.roll(mask, dx, axis=1)
    found = []
    for ys, xs in blobs(grown):
        keep = mask[ys, xs]
        ys, xs = ys[keep], xs[keep]
        if len(ys) < 100:
            continue
        bw, bh = xs.max() - xs.min() + 1, ys.max() - ys.min() + 1
        if not (25 <= bw * sx <= 60 and 30 <= bh * sy <= 70):
            continue          # not hand sized (a tooltip, text)
        top = ys.min()
        tip = xs[ys <= top + 3]
        cx = (tip.min() + tip.max() + 1) / 2 * sx - 0.9 + x0
        cy = top * sy + 2.1
        found.append((round(cx, 1), round(cy, 1)))
    return sorted(found)


def by_step(a):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import dsu_pointer
    steps = dsu_pointer.parse(a.steps)
    epoch = None
    with open(a.log) as f:
        for line in f:
            m = re.search(r"epoch ([0-9.]+)", line)
            if m:
                epoch = float(m.group(1))
    if epoch is None:
        sys.exit(f"{a.log}: no 'Dolphin connected ... (epoch N)' line")
    frames = frame_list(a.run)
    times = [(os.path.getmtime(p), k, p) for k, p in frames]
    sample = [load(p) for _, p in frames[::max(1, len(frames) // 80)]]
    bg = np.median(np.stack(sample), axis=0).astype(np.int16)
    ends = [s[0] for s in steps[1:]] + [steps[-1][0] + 1.0]
    grid = {}
    for (t, remote, action, args), t_next in zip(steps, ends):
        if action not in ("aim", "move", "stick") or t_next - t - a.settle < 0.1:
            continue
        lo, hi = epoch + t + a.settle, epoch + t_next - 0.05
        picked = [p for mt, k, p in times if lo <= mt <= hi][::2]
        found = [hotspots(load(p), bg, a.screenmode) for p in picked]
        n = statistics.mode([len(h) for h in found]) if found else 0
        found = [h for h in found if len(h) == n]
        hands = [(statistics.median(h[i][0] for h in found), statistics.median(h[i][1] for h in found))
                 for i in range(n)] if found else []
        text = "  ".join(f"{x:.1f},{y:.1f}" for x, y in hands) or "none"
        err = ""
        if action == "stick" and len(hands) == 1:
            x, y = hands[0]
            grid[args] = ((x + 104) * 640 / 848 if a.screenmode else x, y)   # menu -> ir pixels
        if action in ("aim", "move") and hands:
            best = min(hands, key=lambda h: (h[0] - args[0]) ** 2 + (h[1] - args[1]) ** 2)
            err = f"   error {best[0] - args[0]:+.1f},{best[1] - args[1]:+.1f}"
        print(f"{t:7.2f}  remote={remote}  {action} {args[0]:g},{args[1]:g}   frames {len(picked)}  hands {text}{err}")
    if a.write_cal:
        write_cal(grid, a.write_cal)
    return 0


def fill(vals):
    """Missing entries (None) of one row or column, extended linearly from the nearest two."""
    known = [i for i, v in enumerate(vals) if v is not None]
    if len(known) < 2:
        return None
    out = list(vals)
    for i, v in enumerate(vals):
        if v is None:
            near = sorted(known, key=lambda k: abs(k - i))[:2]
            (i0, i1) = sorted(near)
            out[i] = vals[i0] + (vals[i1] - vals[i0]) * (i - i0) / (i1 - i0)
    return out


def write_cal(grid, path):
    """The stick grid's ir positions as dsu_pointer_cal.json; off-screen points are extended
    from their row (or column) neighbours."""
    import json
    xs = sorted({k[0] for k in grid}) if grid else []
    ys = sorted({k[1] for k in grid}) if grid else []
    if len(xs) < 2 or len(ys) < 2:
        sys.exit("--write-cal needs a stick= grid (2+ values on each axis)")
    out = {"sx": xs, "sy": ys}
    for n, key in ((0, "irx"), (1, "iry")):
        rows = [[grid[(x, y)][n] if (x, y) in grid else None for x in xs] for y in ys]
        filled = [fill(r) for r in rows]
        for j, r in enumerate(filled):    # a row with too few points: from the columns
            if r is None:
                filled[j] = [fill([rr[i] if rr else None for rr in filled])[j] for i in range(len(xs))]
        out[key] = [[round(v, 2) for v in r] for r in filled]
    out["measured"] = len(grid)
    with open(path, "w", newline="\n") as f:
        json.dump(out, f, indent=None)
        f.write("\n")
    print(f"{path}: {len(xs)}x{len(ys)} grid, {len(grid)} points measured")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("run")
    ap.add_argument("--every", type=int, default=6)
    ap.add_argument("--from", dest="start", type=int, default=0)
    ap.add_argument("--to", type=int, default=10**9)
    ap.add_argument("--csv")
    ap.add_argument("--steps")
    ap.add_argument("--log")
    ap.add_argument("--screenmode", type=int, default=0)
    ap.add_argument("--write-cal", help="write the stick grid's measurement as dsu_pointer_cal.json")
    ap.add_argument("--settle", type=float, default=0.4, help="seconds after a step before its frames count")
    a = ap.parse_args()
    if a.steps:
        return by_step(a)
    frames = [(k, p) for k, p in frame_list(a.run) if a.start <= k <= a.to][::a.every]
    if len(frames) < 10:
        sys.exit("too few frames (keep them with KEEP_FRAMES=1)")
    sample = [load(p) for _, p in frames[::max(1, len(frames) // 60)]]
    bg = np.median(np.stack(sample), axis=0).astype(np.int16)
    rows = []
    for k, p in frames:
        rows.append((k, hotspots(load(p), bg, a.screenmode)))
    if a.csv:
        with open(a.csv, "w") as f:
            for k, hs in rows:
                f.write(f"{k}," + ",".join(f"{x},{y}" for x, y in hs) + "\n")
    # plateaus: consecutive samples with the same hands (within 1.5 px)
    same = lambda u, v: len(u) == len(v) and all(abs(p[0] - q[0]) <= 1.5 and abs(p[1] - q[1]) <= 1.5  # noqa: E731
                                                  for p, q in zip(u, v))
    start = 0
    for i in range(1, len(rows) + 1):
        if i == len(rows) or not same(rows[i][1], rows[start][1]):
            if i - start >= 3 and rows[start][1]:
                hs = rows[i - 1][1]
                print(f"frames {rows[start][0]}-{rows[i - 1][0]}  " + "  ".join(f"{x:.1f},{y:.1f}" for x, y in hs))
            start = i


if __name__ == "__main__":
    sys.exit(main())
