#!/usr/bin/env python3
"""Writes small PBP and CBN/CISO images for container_ab_test.c, and the list it reads.

    python tests/container_ab_fixtures.py OUTDIR [LIBRARY]      (tests/menu_engine/run.sh does this)

The repository has no small disc image, so the volume is made here: 61 raw 2352-byte MODE2 sectors (an ISO 9660
PVD at 16, a two-sector root directory at 20-21 with SYSTEM.CNF in the second sector, SYSTEM.CNF at 30) and the
other sectors text (deflates well) or random bytes (does not: those blocks are stored as they are). 61 sectors is
not a whole number of 16-sector PBP blocks. Each image is a few hundred KB at most and is written to OUTDIR only.

OUTDIR/list.tsv gets one line per image: path, the serial both readers must give ('-': only that they agree).
With LIBRARY (the game library, e.g. C:/wiistation-lib/games), every .pbp/.cbn/.cbin under LIBRARY/Formats is
added with '-'; those are big real images, read where they are and never copied.
"""
import os
import random
import struct
import sys
import zlib

SECTORS = 61


def bcd(n):
    return (n // 10) << 4 | n % 10


def msf(lba):
    lba += 150
    return lba // 4500, lba // 75 % 60, lba % 75


def raw_sector(lba, data):
    """a MODE2 form 1 frame: sync, header (BCD MSF, mode 2), subheader twice, 2048 data bytes, EDC/ECC left zero"""
    m, s, f = msf(lba)
    fr = bytearray(2352)
    fr[0:12] = b"\0" + b"\xff" * 10 + b"\0"
    fr[12:16] = bytes((bcd(m), bcd(s), bcd(f), 2))
    fr[16:24] = b"\0\0\x08\0\0\0\x08\0"
    fr[24:24 + 2048] = data
    return bytes(fr)


def dirrec(name, lba, size, flags=0):
    n = len(name)
    ln = 33 + n + (1 - n % 2)
    r = bytearray(ln)
    r[0] = ln
    struct.pack_into("<I", r, 2, lba)
    struct.pack_into(">I", r, 6, lba)
    struct.pack_into("<I", r, 10, size)
    struct.pack_into(">I", r, 14, size)
    r[25] = flags
    r[32] = n
    r[33:33 + n] = name
    return bytes(r)


def volume(serial):
    """the 61 sectors of a volume whose SYSTEM.CNF boots cdrom:\\<serial>;1"""
    rnd = random.Random(serial)
    sec = []
    for i in range(SECTORS):
        if i % 5 == 3:
            sec.append(bytearray(rnd.getrandbits(8) for _ in range(2048)))
        else:
            sec.append(bytearray((b"WiiStation container test, sector %04d. " % i) * 60)[:2048])
    cnf = b"BOOT = cdrom:\\" + serial.encode() + b";1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFFF0\r\n"
    pvd = bytearray(2048)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    pvd[8:40] = b"PLAYSTATION".ljust(32)
    struct.pack_into("<I", pvd, 80, SECTORS)
    root = dirrec(b"\0", 20, 2 * 2048, 2)
    pvd[156:156 + len(root)] = root
    sec[16] = pvd
    d0 = bytearray(2048)
    at = 0
    for r in (dirrec(b"\0", 20, 4096, 2), dirrec(b"\1", 20, 4096, 2), dirrec(b"OTHER.DAT;1", 40, 2048)):
        d0[at:at + len(r)] = r
        at += len(r)
    sec[20] = d0
    d1 = bytearray(2048)
    r = dirrec(b"SYSTEM.CNF;1", 30, len(cnf))
    d1[0:len(r)] = r
    sec[21] = d1
    sec[30] = bytearray(cnf.ljust(2048, b"\0"))
    return [raw_sector(i, bytes(s)) for i, s in enumerate(sec)]


def deflate(raw, level=9):
    c = zlib.compressobj(level, zlib.DEFLATED, -15)
    return c.compress(raw) + c.flush()


# ---- PBP ----

def psisoimg(frames, stored_all=False):
    """a PSISOIMG00 section: TOC at 0x800, block index at 0x4000, data at 0x100000"""
    toc = bytearray()
    m, s, f = msf(len(frames))
    toc += bytes((0x41, 0, 0xA0, 0, 0, 0, 0, 1, 0x20, 0))			# first track 1
    toc += bytes((0x41, 0, 0xA1, 0, 0, 0, 0, 1, 0, 0))				# last track 1
    toc += bytes((0x41, 0, 0xA2, 0, 0, 0, 0, bcd(m), bcd(s), bcd(f)))	# lead-out
    toc += bytes((0x41, 0, 0x01, 0, 0, 0, 0, 0, 2, 0))				# track 1 at 00:02:00
    index, data = bytearray(), bytearray()
    for b in range(0, len(frames), 16):
        raw = b"".join(frames[b:b + 16])
        raw += bytes(16 * 2352 - len(raw))
        z = raw if stored_all else deflate(raw)
        if len(z) >= len(raw):
            z = raw				# a block that does not shrink is stored as it is
        index += struct.pack("<II", len(data), len(z)) + bytes(24)
        data += z
    img = bytearray(b"PSISOIMG00".ljust(0x800, b"\0"))
    img += toc
    img += bytes(0x4000 - len(img))
    img += index
    img += bytes(0x100000 - len(img))
    return bytes(img + data)


def pbp(sections, multi=False):
    head = bytearray(0x28)
    head[0:4] = b"\0PBP"
    struct.pack_into("<I", head, 4, 0x10000)
    for k in range(2, 9):
        struct.pack_into("<I", head, 4 * k, 0x28)		# empty PARAM.SFO, icons, ...: all at 0x28
    psar = 0x1000
    struct.pack_into("<I", head, 0x24, psar)
    out = bytearray(head) + bytes(psar - len(head))
    if not multi:
        return bytes(out + sections[0])
    title = bytearray(b"PSTITLEIMG000000".ljust(0x400, b"\0"))
    at = 0x400
    for k, s in enumerate(sections):
        struct.pack_into("<I", title, 0x200 + 4 * k, at)
        at += len(s)
    return bytes(out + title + b"".join(sections))


# ---- CISO ----

def ciso(frames, align=0, head_field=24):
    """blocks + 1 index entries; the random-data sectors (every 5th) stored as they are, the plain bit set, as a
    CISO writer stores a block that does not shrink enough (an aligned stored block keeps its padding: align 5)"""
    blocks = []
    for i, fr in enumerate(frames):
        z = deflate(fr)
        blocks.append((fr, True) if len(z) >= len(fr) or i % 5 == 3 else (z, False))
    count = len(frames) + 1
    head = 24 + 4 * count
    unit = 1 << align
    at = (head + unit - 1) // unit * unit
    idx, body = [], bytearray(bytes(at - head))
    for data, stored in blocks:
        idx.append((at >> align) | (0x80000000 if stored else 0))
        body += data
        at += len(data)
        pad = (unit - at % unit) % unit
        body += bytes(pad)
        at += pad
    idx.append(at >> align)
    h = b"CISO" + struct.pack("<IQIBBH", head_field, len(frames) * 2352, 2352, 1, align, 0)
    return h + struct.pack("<%dI" % len(idx), *idx) + bytes(body)


def main():
    if len(sys.argv) not in (2, 3):
        print(__doc__)
        return 2
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    a = volume("SLUS_005.06")
    b = volume("SCUS_944.23")
    # KNOWN: a divergence found by this test and not fixed yet (the test checks it is still there; remove the
    # note when a reader is changed). align5: a stored block's index span includes its padding to 32 bytes
    # (2352 + 16); cdriso reads the span and uses the first 2352 bytes, disc_serial's ciso_frame wants the span to
    # be exactly the block size and fails the sector. The library's CBNs are align 0, where the two agree.
    KNOWN = "disc_serial ciso_frame fails a stored block padded by the index alignment; cdriso reads it"
    images = [
        ("deflate.pbp", pbp([psisoimg(a)]), "SLUS00506", None),
        ("stored.pbp", pbp([psisoimg(a, stored_all=True)]), "SLUS00506", None),
        ("two discs.pbp", pbp([psisoimg(b), psisoimg(a)], multi=True), "SCUS94423", None),
        ("align0.cbn", ciso(a), "SLUS00506", None),
        ("align2.cbn", ciso(a, align=2), "SLUS00506", None),
        ("align5.cbn", ciso(a, align=5), "SLUS00506", KNOWN),
        ("header size 0.cbn", ciso(b, head_field=0), "SCUS94423", None),
    ]
    rows = []
    for name, data, serial, known in images:
        p = os.path.join(out, name)
        with open(p, "wb") as f:
            f.write(data)
        rows.append("%s\t%s%s\n" % (p.replace("\\", "/"), serial, "\t" + known if known else ""))
    if len(sys.argv) == 3:
        top = os.path.join(sys.argv[2], "Formats")
        for d, _, files in sorted(os.walk(top)):
            for fn in sorted(files):
                if fn.lower().endswith((".pbp", ".cbn", ".cbin")):
                    rows.append("%s\t-\n" % os.path.join(d, fn).replace("\\", "/"))
    with open(os.path.join(out, "list.tsv"), "w", encoding="utf-8", newline="\n") as f:
        f.writelines(rows)
    return 0


if __name__ == "__main__":
    sys.exit(main())
