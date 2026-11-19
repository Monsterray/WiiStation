#!/usr/bin/env python3
"""xfb_flat.py RUN_DIR [--max-flat F] -- PASS/FAIL per xfb_NN.bin picture: is it one flat colour?

The pictures are what an input script's "xfb <vblank>" lines saved (run with --env XFB_RAM=1 under
Dolphin). Y, Cb and Cr are cut into 16 levels; a picture fails when one such colour covers more than
--max-flat (default 0.9) of it, as a wiped frame does (the Micro Machines V3 race that was all dark
red; the debug build's text on top is under 2% of the picture). Exit code 0 if every picture passes,
1 if one fails, 2 if the run has no pictures.
"""
import glob
import os
import struct
import sys

import numpy as np


def dominant(path):
    """the share of the picture in its most common 16-level colour; an XFB dump is width and
    height (u32 BE), then YUYV"""
    b = open(path, "rb").read()
    w, h = struct.unpack(">II", b[:8])
    px = np.frombuffer(b[8:8 + w * h * 2], dtype=np.uint8).reshape(h, w // 2, 4)
    q = (px[..., 0] // 16).astype(np.int32) * 256 + (px[..., 1] // 16) * 16 + px[..., 3] // 16
    return float(np.bincount(q.ravel()).max()) / q.size


def main():
    args = sys.argv[1:]
    limit = 0.9
    if "--max-flat" in args:
        i = args.index("--max-flat")
        limit = float(args[i + 1])
        del args[i:i + 2]
    if len(args) != 1:
        sys.exit(__doc__)
    files = sorted(glob.glob(os.path.join(args[0], "xfb_[0-9][0-9].bin")))
    if not files:
        print("no xfb_NN.bin in %s (an `xfb <vblank>` line in the input script, --env XFB_RAM=1)" % args[0])
        sys.exit(2)
    bad = 0
    for f in files:
        d = dominant(f)
        ok = d <= limit
        bad += not ok
        print("%s  %s  the most common colour covers %.0f%% (limit %.0f%%)" % ("PASS" if ok else "FAIL", os.path.basename(f), d * 100, limit * 100))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
