"""Checks a screenshot thumbnail pack (src/wii/shot_pack.h) against the PNGs beside it.

    python scripts/shot_pack_check.py SCREENSHOTS_DIR [ID]       (the card's folder: its thumbs/<ID>.pak)
    python scripts/shot_pack_check.py PACK                       (the PNGs beside it)
    python scripts/shot_pack_check.py .runs/shotpack_dolphin/screenshots/THUMBS_SCUS94228.pak

Reads SCREENSHOTS_DIR/thumbs/<ID>.pak (every pack there without ID): the header's check, the order of the
entries, each record's sum, and each record against its PNG boxed down to 128 x 96 the way the Wii does it
(cover_art_decode_rgb, then 5 bits a channel widened to 8): they must be equal byte for byte. Prints one line per
entry and a total; exit status 1 when anything differs.
"""
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image

HEAD, MAX, W, H = 8192, 1022, 128, 96
REC = W * H * 3
NOREC = 0xFFFF


def fnv(h, data):
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def rec_sum(rgb):
    words = np.frombuffer(rgb, dtype=">u4")
    h = 2166136261
    for w in words.tolist():
        h = ((h ^ w) * 16777619) & 0xFFFFFFFF
    return h


def boxed(png):
    """The PNG as the Wii's thumbnail: each pixel the floor of its box's mean, then c5(v >> 3)."""
    px = np.asarray(Image.open(png).convert("RGB"), dtype=np.uint32)
    h, w = px.shape[:2]
    out = np.zeros((H, W, 3), dtype=np.uint8)
    for y in range(H):
        y0, y1 = y * h // H, (y + 1) * h // H
        y1 = max(y1, y0 + 1)
        for x in range(W):
            x0, x1 = x * w // W, (x + 1) * w // W
            x1 = max(x1, x0 + 1)
            box = px[y0:y1, x0:x1].reshape(-1, 3)
            out[y, x] = box.sum(axis=0) // len(box)
    v = out >> 3
    return ((v << 3) | (v >> 2)).astype(np.uint8).tobytes()


def check(pak, folder, gid):
    data = pak.read_bytes()
    bad = 0
    if len(data) < HEAD or data[:4] != b"WSTP" or data[4] != 1:
        print(f"{pak}: not a pack ({len(data)} bytes)")
        return 1
    count, nxt, nrec, chk = struct.unpack(">HHHI", data[6:16])
    want = fnv(fnv(2166136261, data[:12]), data[16:16 + count * 8])
    print(f"{pak.name}: {len(data)} bytes, count={count} next={nxt} nrec={nrec} check={'ok' if chk == want else 'BAD'}")
    bad += chk != want
    last = 0
    for i in range(count):
        num, rec, s = struct.unpack(">HHI", data[16 + i * 8:24 + i * 8])
        png = folder / f"{gid}_{num}.png"
        line = f"  {gid}_{num}: rec={'-' if rec == NOREC else rec}"
        if num <= last:
            line += " ORDER"
            bad += 1
        last = num
        if rec != NOREC:
            rgb = data[HEAD + rec * REC:HEAD + (rec + 1) * REC]
            if len(rgb) != REC or rec_sum(rgb) != s:
                line += " SUM BAD"
                bad += 1
            elif not png.exists():
                line += " (no PNG)"
            else:
                ref = boxed(png)
                diff = sum(a != b for a, b in zip(rgb, ref))
                line += " equal to the PNG" if not diff else f" DIFFERS in {diff} of {REC} bytes"
                bad += diff != 0
        print(line)
    return bad


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    arg = Path(sys.argv[1])
    if arg.is_file():   # a pack itself: its PNGs beside it (a Dolphin run's screenshots/THUMBS_<ID>.pak)
        folder, paks = arg.parent, [arg]
    else:
        folder = arg
        paks = [arg / "thumbs" / f"{sys.argv[2]}.pak"] if len(sys.argv) > 2 else sorted((arg / "thumbs").glob("*.pak"))
    if not paks or not all(p.exists() for p in paks):
        print(f"no pack in {folder / 'thumbs'}")
        return 1
    bad = sum(check(p, folder, p.stem.split("_", 1)[1] if p.stem.upper().startswith("THUMBS_") else p.stem)
              for p in paks)
    print("shot_pack_check:", "OK" if not bad else f"{bad} problems")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
