"""mkmedia.py OUTDIR: writes the disc's sound files, TONE.XA and tone.wav.

TONE.XA: 3000 sectors of 2336 bytes. Every 8th is XA sound (file 1, channel 1, 37.8 kHz stereo, a tone
that is never silent), as a game interleaves it at double speed; the others are data sectors (form 2)
that start with their own number, so the program can tell a lost sector. tone.wav is audio track 2.
"""
import math
import pathlib
import struct
import sys

SECTORS = 3000


def xa_sound(pos):
    """18 sound groups of 8 units x 28 samples, 4 bit, filter 0, left and right the same"""
    out = bytearray()
    for _ in range(18):
        out += bytes([2] * 16)      # filter 0, shift 2: a step of 7 is 7168
        units = []
        for u in range(4):
            units.append([round(7 * math.sin(2 * math.pi * (pos + i) / 36)) & 15 for i in range(28)])
            pos += 28
        for i in range(28):
            out += bytes(units[u][i] * 0x11 for u in range(4))
    return bytes(out), pos


def main():
    out = pathlib.Path(sys.argv[1])
    xa, pos = bytearray(), 0
    for n in range(SECTORS):
        if n % 8 == 0:
            sound, pos = xa_sound(pos)
            sub, body = bytes([1, 1, 0x64, 0x01]), sound
        else:
            sub, body = bytes([1, 1, 0x28, 0]), struct.pack("<I", n)
        xa += sub * 2 + body.ljust(2324, b"\0") + bytes(4)
    (out / "tone.xa").write_bytes(xa)

    pcm = b"".join(struct.pack("<hh", v, v) for v in
                   (round(8000 * math.sin(2 * math.pi * i / 42)) for i in range(44100 * 20)))
    (out / "tone.wav").write_bytes(b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt " + struct.pack(
        "<IHHIIHH", 16, 1, 2, 44100, 176400, 4, 16) + b"data" + struct.pack("<I", len(pcm)) + pcm)


main()
