#!/usr/bin/env python3
"""cds_cmp.py: every CD sector two chained games got, against each other and against the disc image.

  cds_cmp.py RUN A B [--image BIN]   cds_AA.bin and cds_BB.bin of RUN (debug builds with vsig, perf_prof.c)
  cds_cmp.py RUN A --image BIN       one game against the image only

cds_NN.bin, "CDS1": u32 magic, u32 n, then n records of 3 big-endian u32: the sector (ISOreadTrack's, the image
offset / 2352 for a single-file image), an FNV-1a of its 2352 bytes, the vblank (vsig's 1-based vblank). Where vsig's
running cd hashes of two games part (smb_check.py same-cd), this says which read parted and how: another sector
number (the guest asked for another sector), or the same sector with other bytes. With --image (a single-track
.bin; the library copy) each read that does not hold the image's bytes is listed, with what it holds instead when
that is recognizable: zeros, or the bytes of a sector within +-SHIFT_RANGE of it (an offset shift or a stale block).
Exit 0 every read matches (the image, or the other game where both read the same sector), 1 a mismatch, 2 no file.
Standard library only.
"""
import argparse
import os
import struct
import sys

SECTOR = 2352
SHIFT_RANGE = 64
MAGIC = 0x43445331
LIST_MAX = 20


def fnv(b):
    h = 2166136261
    for x in b:
        h = ((h ^ x) * 16777619) & 0xFFFFFFFF
    return h


def load(run, g):
    path = os.path.join(run, 'cds_%02d.bin' % g)
    try:
        d = open(path, 'rb').read()
    except OSError:
        return None
    if len(d) < 8 or struct.unpack('>I', d[:4])[0] != MAGIC:
        return None
    n = min(struct.unpack('>I', d[4:8])[0], (len(d) - 8) // 12)
    return [struct.unpack('>3I', d[8 + 12 * i:20 + 12 * i]) for i in range(n)]


class Image:
    def __init__(self, path):
        self.f = open(path, 'rb')
        self.cache = {}

    def hash(self, sector):
        if sector not in self.cache:
            self.f.seek(sector * SECTOR)
            b = self.f.read(SECTOR)
            self.cache[sector] = fnv(b) if len(b) == SECTOR else None
        return self.cache[sector]


ZERO = fnv(bytes(SECTOR))


def what_is(img, sector, h):
    if h == ZERO:
        return 'zeros'
    for d in range(1, SHIFT_RANGE + 1):
        for s in (sector - d, sector + d):
            if s >= 0 and img.hash(s) == h:
                return 'the bytes of sector %d (%+d)' % (s, s - sector)
    return 'unknown bytes'


def against_image(name, recs, img):
    bad = [(i, r) for i, r in enumerate(recs) if img.hash(r[0]) != r[1]]
    print('%s: %d reads, %d do not hold the image\'s bytes' % (name, len(recs), len(bad)))
    for i, (s, h, v) in bad[:LIST_MAX]:
        print('  read %d (count %d) vblank %d sector %d: %s' % (i, i + 1, v, s, what_is(img, s, h)))
    return len(bad)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('run')
    ap.add_argument('a', type=int)
    ap.add_argument('b', type=int, nargs='?')
    ap.add_argument('--image', help='the single-track .bin the games read (library copy)')
    a = ap.parse_args()
    ra = load(a.run, a.a)
    rb = load(a.run, a.b) if a.b else []
    if ra is None or rb is None:
        print('no readable cds_NN.bin in %s' % a.run)
        return 2
    fail = 0
    if a.b:
        first = next((i for i in range(min(len(ra), len(rb))) if ra[i][:2] != rb[i][:2]), None)
        print('game %d: %d reads, game %d: %d reads' % (a.a, len(ra), a.b, len(rb)))
        if first is None:
            print('the same sectors with the same bytes for all %d reads both have' % min(len(ra), len(rb)))
        else:
            x, y = ra[first], rb[first]
            kind = 'other bytes for the same sector' if x[0] == y[0] else 'another sector'
            print('first parting: read %d (count %d): game %d sector %d hash %08x vblank %d, game %d sector %d hash %08x '
                  'vblank %d: %s' % (first, first + 1, a.a, x[0], x[1], x[2], a.b, y[0], y[1], y[2], kind))
            # the same sector read in both games with other bytes, anywhere
            seen = {}
            for s, h, _ in rb:
                seen.setdefault(s, set()).add(h)
            diff = [(i, r) for i, r in enumerate(ra) if r[0] in seen and r[1] not in seen[r[0]]]
            print('reads of game %d whose sector game %d read with other bytes: %d' % (a.a, a.b, len(diff)))
            for i, (s, h, v) in diff[:LIST_MAX]:
                print('  read %d (count %d) vblank %d sector %d' % (i, i + 1, v, s))
            fail |= bool(diff)
    if a.image:
        img = Image(a.image)
        fail |= bool(against_image('game %d' % a.a, ra, img))
        if a.b:
            fail |= bool(against_image('game %d' % a.b, rb, img))
    return 1 if fail else 0


if __name__ == '__main__':
    sys.exit(main())
