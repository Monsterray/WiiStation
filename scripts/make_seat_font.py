#!/usr/bin/env python3
"""Builds src/ui/libgui/resources/SeatFont.bin: the glyphs of the seat labels drawn on the pointer
hands ("1".."8", "A".."D", "-", "P" for a Co-Op player's "P1".."P8", and "G", "W", "U" for the ids of
a controller with no seat, "GC1", "W2", "WU3", "U4", "GP": FocusMarks.h mark_source_label), from Selawik Bold (SIL OFL 1.1, release/sd/wiistation/fonts/OFL-Selawik.txt,
https://github.com/microsoft/Selawik). It is made to sit beside the Wii Menu's player numbers: heavy,
rounded strokes. No Nintendo font or glyph is used; only the weight and size were compared.

    python scripts/make_seat_font.py [selawkb.ttf]   (default: .runs/fonts_src/sel/selawkb.ttf in this checkout)

Needs Pillow. The font file is not in the repository (the glyph atlas is a modified version of it, so the
Reserved Font Name is not used for the .bin).

Format (PointerArt.c pa_font_load): "SGL0", count (u8), then per glyph: ch, w, h, yoff, adv (u8 each)
and w*h bytes of coverage. Height is SEAT_H (34) for every capital and digit: 2x the 17 px the Wii
Menu's numbers are in its 64 px textures; PointerArt resamples it to the size a hand needs.
"""
import os
import struct
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

TTF = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".runs", "fonts_src", "sel", "selawkb.ttf")
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "ui", "libgui", "resources", "SeatFont.bin")
CHARS = "12345678ABCD-PGWU"   # added at the end: the glyphs before stay byte for byte (PaFont holds PA_FONT_MAX, 24)
SEAT_H = 34         # glyph height in the stored 2x grid
SS = 4              # supersample
BOLD = 7            # extra stroke, in supersampled pixels, split on both sides
ROUND = 2.2         # blur radius before the threshold: rounds the corners


def glyph(ch):
    # find the size whose bold digit "1" is SEAT_H*SS tall after the extra stroke
    size = 100
    f = ImageFont.truetype(TTF, size)
    box = f.getbbox("1")
    size = int(size * (SEAT_H * SS - BOLD) / (box[3] - box[1]))
    f = ImageFont.truetype(TTF, size)
    pad = 24
    img = Image.new("L", (f.getbbox(ch)[2] + 2 * pad, size * 2), 0)
    ImageDraw.Draw(img).text((pad, pad), ch, font=f, fill=255)
    img = img.filter(ImageFilter.MaxFilter(BOLD | 1))
    img = img.filter(ImageFilter.GaussianBlur(ROUND)).point(lambda v: 255 if v > 128 else 0)
    img = img.filter(ImageFilter.GaussianBlur(1.0))
    return img


def main():
    one = glyph("1")
    top = one.getbbox()[1]              # the cap line, taken from "1"
    rows = []
    for ch in CHARS:
        im = glyph(ch)
        x0, y0, x1, y1 = im.getbbox()
        # the supersample is SS times the stored grid
        gw, gh = max(1, round((x1 - x0) / SS)), max(1, round((y1 - y0) / SS))
        g = im.crop((x0, y0, x1, y1)).resize((gw, gh), Image.LANCZOS)
        rows.append((ch, g, round((y0 - top) / SS)))
    blob = b"SGL0" + bytes([len(rows)])
    for ch, g, yoff in rows:
        adv = g.width + 3
        blob += bytes([ord(ch), g.width, g.height, yoff, adv]) + g.tobytes()
    with open(OUT, "wb") as f:
        f.write(blob)
    print("wrote", os.path.normpath(OUT), len(blob), "bytes;", ", ".join(f"{c}:{g.width}x{g.height}" for c, g, _ in rows))


main()
