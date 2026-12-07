#!/usr/bin/env python3
"""Comparison sheet for the pointer-hand labels (a host aid, not shipped): the Wii Menu's own composed
hands with their player numbers, over ours with our seat labels, at the same size. The Menu's pictures
are read from the local $GAME_LIBRARY/wii_menu_cursors/composed/ (Nintendo's; never in the repo);
ours come from tests/pointer_art_test.c (.runs/pointers/parts/). Run from the repo root; writes
.runs/pointers/label_compare.png. Needs Pillow."""
import os
from PIL import Image, ImageDraw

import tools

WII = os.path.join(tools.get("GAME_LIBRARY"), "wii_menu_cursors", "composed")
OURS = ".runs/pointers/parts"
BG = (128, 128, 128, 255)
POSES = ["point", "open", "grab"]
Z = 3
cell = 72 * Z


def paste(sheet, im, x, y):
    im = im.convert("RGBA").resize((im.width * Z, im.height * Z), Image.NEAREST)
    sheet.alpha_composite(im, (x, y))


rows = [("Wii Menu p%d" % n, os.path.join(WII, "menu_cursor_p%d_%%s.png" % n), True) for n in range(1, 5)]
rows += [("ours \"%d\"" % n, os.path.join(OURS, "ours_d%d_%%d.png" % n), False) for n in range(1, 5)]
rows += [("ours \"%s\"" % l, os.path.join(OURS, "ours_p%d_%%d.png" % i), False)
         for i, l in enumerate(["1A", "1B", "1C", "1D", "2A", "2B", "2C", "2D"], 1)]
cols = 4
per = 3
sheet = Image.new("RGBA", (cell * per * 2 + 40, cell * ((len(rows) + 1) // 2) + 24), BG)
d = ImageDraw.Draw(sheet)
# left column: the Wii's four above, ours 1-4 below; right column: ours 1A..2D
left = rows[0:8]
right = rows[8:]
for col, group in enumerate((left, right)):
    for r, (label, pat, wii) in enumerate(group):
        x0, y0 = 20 + col * (cell * per + 0), 24 + r * cell
        d.text((x0, y0 - 14 if r == 0 else y0), label, fill=(255, 255, 255, 255))
        for i, pose in enumerate(POSES):
            try:
                im = Image.open(pat % (pose if wii else i))
            except FileNotFoundError:
                continue
            if not wii:  # ours are RGB over the Menu's gray already
                im = im.convert("RGBA")
            paste(sheet, im, x0 + i * cell, y0)
sheet.save(".runs/pointers/label_compare.png")
print("wrote .runs/pointers/label_compare.png", sheet.size)
