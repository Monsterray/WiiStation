#!/usr/bin/env python3
"""Builds src/ui/libgui/resources/Hand.bin, the built-in pointer hands, from the Homebrew Channel's
recolor-ready hand art (GPL v2): <pose>_base.png, <pose>_mask.png, <pose>_shade_alpha.png.

    python scripts/make_pointer_art.py HAND_RECOLOR_DIR

HAND_RECOLOR_DIR: .runs/hand_recolor in an hbc-reborn checkout. Needs PIL and numpy. Only that GPL art goes in;
the Wii Menu's art is never put in this repository.

Format (read by PointerArt.c pa_load_builtin): "HND1", draw scale x1000 (u32), then per pose in the order
point, open, grab: w, h, hx, hy, lx, ly, lh, lw (u16, big endian) and w*h*4 bytes g, a, m, s.
"""
import os
import struct
import sys

import numpy as np
from PIL import Image

if len(sys.argv) < 2:
    sys.exit("usage: make_pointer_art.py HAND_RECOLOR_DIR (.runs/hand_recolor in an hbc-reborn checkout)")
SRC = sys.argv[1]
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "ui", "libgui", "resources", "Hand.bin")
X0, X1, Y0, Y1 = 36, 76, 40, 96      # the crop of the 96x96 art: 40x56, the old cursor's size
SCALE = 1.04                         # the hand is 50 px tall in the art; 52 on the menu, like the Wii Menu's
# pointing positions in the 96x96 art: the fingertip, the middle of the open hand, the middle of the fist
HOT = {"point": (48, 47), "open": (56, 66), "fist": (56, 74)}
# the seat label: centre on the palm (96x96 art), digit height and widest width, in canvas pixels
LABEL = {"point": (56, 74), "open": (56, 73), "fist": (56, 71)}
LABEL_H, LABEL_W = 13, 22


def plane(pose, name):
    return np.asarray(Image.open(os.path.join(SRC, f"{pose}_{name}.png")))


blob = b"HND1" + struct.pack(">I", int(SCALE * 1000))
for pose in ("point", "open", "fist"):
    base, mask, shade = plane(pose, "base"), plane(pose, "mask"), plane(pose, "shade_alpha")
    assert int(abs(base[..., 0].astype(int) - base[..., 2]).max()) == 0, "base must be gray"
    for name, a in (("base", base[..., 3]), ("shade", shade)):
        ys, xs = np.nonzero(a > 2)
        out = xs.min() < X0 or xs.max() >= X1 or ys.min() < Y0 or ys.max() >= Y1
        print(pose, name, "bbox", xs.min(), xs.max(), ys.min(), ys.max(), "CLIPPED" if out else "ok")
    px = np.dstack([base[..., 0], base[..., 3], mask, shade])[Y0:Y1, X0:X1]
    h, w = px.shape[:2]
    hx, hy = HOT[pose]
    lx, ly = LABEL[pose]
    blob += struct.pack(">HHHHHHHH", w, h, hx - X0, hy - Y0, lx - X0, ly - Y0, LABEL_H, LABEL_W) + px.astype(np.uint8).tobytes()
with open(OUT, "wb") as f:
    f.write(blob)
print("wrote", os.path.normpath(OUT), len(blob), "bytes")
