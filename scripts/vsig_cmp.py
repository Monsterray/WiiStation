"""vsig_cmp.py A/vsig_NN.bin B/vsig_NN.bin

Compares two runs' per-vblank guest signatures (src/wii/perf_prof.c vsig: a hash of every
8th word of guest RAM, the cycle count and the PC at each vblank) and prints the first
vblank where they differ, with a few vblanks of context. Two runs of the same game, build
and input must agree everywhere; the first difference is where the guests parted.

VSG2 files also carry what the host fed the guest: a hash of every CD sector read so far
and their count (cd, cdn), Lightrec's blocks compiled (jitb) and code-buffer cleans
(cleans). Those are compared too, and the first vblank where each part differs is named,
so a run can say whether the CD data, the JIT or the guest itself parted first. A VSG1
file compares on ram/cycle/pc only. VSG3 (build preset gate) adds ramf (every RAM word),
vram, spu and out; VSG4 added xfb (the front XFB sampled by VI phase, host timed); VSG5 has drv
(a hash of what the audio driver stored) and frm (frames issued so far) instead. Two files of
different formats are compared on the fields both have, by name. The frame files frm_NN.bin
(FRM2: seq, issue vblank, hash, cfg, kind per picture) next to the vsig files are compared too:
the frame counts and the first differing frame. VSG6 (light builds) is VSG2 plus ramw, a hash of
every RAM word (src/wii/vsig_hash.h), so a change in a word the 8th-word sample skips shows at its
vblank too. The layout is in abcmp.py.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cliutil import need, req_file  # noqa: E402
import abcmp  # noqa: E402   the binary layout (VSG_FORMATS, FRM_FIELDS, load_frm) lives there, in one place


def load(path):
    d = open(path, "rb").read()
    magic, n = struct.unpack(">2I", d[:8])
    if magic not in abcmp.VSG_FORMATS:
        sys.exit(f"{path}: not a VSG1..VSG6 file")
    fields = abcmp.VSG_FORMATS[magic][1]
    k = len(fields)
    n = min(n, (len(d) - 8) // (4 * k))
    return fields, [struct.unpack(f">{k}I", d[8 + 4 * k * i:8 + 4 * k * (i + 1)]) for i in range(n)]


def frames(pa, pb):
    """the frame files next to the two vsig files (frm_NN.bin beside vsig_NN.bin): the count and the first differing frame"""
    fa = abcmp.load_frm(os.path.join(os.path.dirname(pa), os.path.basename(pa).replace("vsig_", "frm_")))
    fb = abcmp.load_frm(os.path.join(os.path.dirname(pb), os.path.basename(pb).replace("vsig_", "frm_")))
    if fa is None or fb is None:
        print("frames: no readable frm file next to %s" % (pa if fa is None else pb))
        return
    d = abcmp.frm_diff(fa, fb)
    print("frames: A %d, B %d: %s" % (len(fa), len(fb), "the same" if d is None else
          "first difference: frame %d (issued at vblank %d): %s" % (d["seq"], d["vbl"], "/".join(d["parts"]))))
    if d:
        i = next((j for j in range(min(len(fa), len(fb))) if fa[j] != fb[j]), min(len(fa), len(fb)))
        for tag, f in (("A", fa), ("B", fb)):
            if i < len(f):
                print("  %s " % tag + " ".join("%s=%08x" % (n, v) for n, v in zip(abcmp.FRM_FIELDS, f[i])))


def main():
    need(sys.argv, 3, "vsig_cmp.py A/vsig_NN.bin B/vsig_NN.bin")
    (fna, a), (fnb, b) = load(req_file(sys.argv[1], 'vsig file')), load(req_file(sys.argv[2], 'vsig file'))
    cols = [(fna.index(f), fnb.index(f), f) for f in abcmp.FIELDS3 if f in fna and f in fnb]   # the fields both formats have, by name
    k = len(cols)
    a = [tuple(r[ja] for ja, _, _ in cols) for r in a]
    b = [tuple(r[jb] for _, jb, _ in cols) for r in b]
    n = min(len(a), len(b))
    print(f"{sys.argv[1]}: {len(a)} vblanks, {sys.argv[2]}: {len(b)} vblanks")
    first = next((i for i in range(n) if a[i] != b[i]), None)
    if first is None:
        print(f"the same for all {n} vblanks")
        frames(sys.argv[1], sys.argv[2])
        return
    print(f"first difference at vblank {first + 1}:")
    for j in range(k):
        f = next((i for i in range(n) if a[i][j] != b[i][j]), None)
        print(f"  {cols[j][2]:>6}: " + (f"first differs at vblank {f + 1}" if f is not None else "the same"))
    for i in range(max(0, first - 2), min(n, first + 4)):
        mark = " " if a[i] == b[i] else "*"
        print(f" {mark} {i + 1:6d}  A " + " ".join(f"{cols[j][2]}={a[i][j]:08x}" for j in range(k)))
        print(f"          B " + " ".join(f"{cols[j][2]}={b[i][j]:08x}" for j in range(k)))
    frames(sys.argv[1], sys.argv[2])


if __name__ == "__main__":
    main()
