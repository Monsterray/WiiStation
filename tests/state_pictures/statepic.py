"""The picture a WiiStation save state carries (src/core/misc.c statePicWrite), as a PNG.

    python tests/state_pictures/statepic.py STATE.st [OUT.png]

A state is a gzip stream: 32 bytes of header, one byte of Config.HLE, then 128 x 96 RGB (36,864 bytes).
Prints whether the picture is all zeros (a state from an older build, or a renderer with no picture),
how much of it is one colour, and what the picture alone costs compressed at gzip's level 6 (the level
SaveState writes with), against the same number of zeros.
"""
import gzip
import struct
import sys
import zlib
from collections import Counter

W, H = 128, 96
PIC = W * H * 3


def png(path, rgb, w, h):
    raw = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    st = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else st + ".png"
    with gzip.open(st, "rb") as f:
        head = f.read(33)
        rgb = f.read(PIC)
    if len(rgb) != PIC:
        sys.exit(f"{st}: cut short ({len(rgb)} picture bytes)")
    name = head[:32].split(bytes(1))[0].decode("latin-1")
    print(f"{st}: header {name!r}")
    if not any(rgb):
        print("  picture: all zeros (no picture)")
    px = Counter(rgb[i:i + 3] for i in range(0, PIC, 3))
    col, n = px.most_common(1)[0]
    print(f"  one colour: {100 * n // (W * H)}% (#{col.hex()}), {len(px)} colours")
    print(f"  compressed alone (level 6): {len(zlib.compress(rgb, 6))} bytes; zeros: {len(zlib.compress(bytes(PIC), 6))} bytes")
    png(out, rgb, W, H)
    print(f"  png: {out}")


if __name__ == "__main__":
    main()
