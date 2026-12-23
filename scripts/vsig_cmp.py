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
the frame counts and the first differing frame. VSG6 is VSG2 plus ramw, a hash of every RAM word
(src/wii/vsig_hash.h), so a change in a word the 8th-word sample skips shows at its vblank too.
VSG7 (non-gate builds) adds vbl, the record's vblank: preset light records every 60th vblank only.
Records are compared on the vblanks both files have, and a difference after a gap is printed as
"between vblank A and B" (the same at A, different at B). The layout is in abcmp.py.
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cliutil import need, req_file  # noqa: E402
import chain_table  # noqa: E402
import abcmp  # noqa: E402   the binary layout (VSG_FORMATS, FRM_FIELDS, load_frm) lives there, in one place


def load(path):
    d = open(path, "rb").read()
    magic, n = struct.unpack(">2I", d[:8])
    if magic not in abcmp.VSG_FORMATS:
        sys.exit(f"{path}: not a VSG1..VSG7 file")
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


def pads(pa, pb):
    """"pads differ: game N" when the game of these two files had other controllers (perf.log beside them)"""
    logs = [chain_table.results_log(os.path.dirname(p) or ".") for p in (pa, pb)]
    n = re.search(r"vsig_(\d+)\.bin$", pb)
    if n and all(map(os.path.isfile, logs)) and int(n.group(1)) in chain_table.pads_differ(*logs):
        print(f"pads differ: game {int(n.group(1))} (a controller came or went in one run: a difference below may be only that)")


def main():
    need(sys.argv, 3, "vsig_cmp.py A/vsig_NN.bin B/vsig_NN.bin")
    (fna, ra), (fnb, rb) = load(req_file(sys.argv[1], 'vsig file')), load(req_file(sys.argv[2], 'vsig file'))
    pads(sys.argv[1], sys.argv[2])
    names = [f for f in abcmp.FIELDS3 if f in fna and f in fnb]   # the fields both formats have, by name (never vbl: the key)
    k = len(names)
    # keyed by vblank: a light build (VSG7) records every 60th only; compare the vblanks both have
    a = {v: tuple(r[fna.index(f)] for f in names) for v, r in zip(abcmp.vsig_vbls(ra, fna), ra)}
    b = {v: tuple(r[fnb.index(f)] for f in names) for v, r in zip(abcmp.vsig_vbls(rb, fnb), rb)}
    common = sorted(set(a) & set(b))
    print(f"{sys.argv[1]}: {len(a)} vblanks, {sys.argv[2]}: {len(b)} vblanks" +
          ("" if len(common) == max(len(a), len(b)) else f", {len(common)} in both (compared)"))
    first = {}
    for j, f in enumerate(names):
        d = next((v for v in common if a[v][j] != b[v][j]), None)
        if d is not None:
            first[f] = d
    if not first:
        print(f"the same for all {len(common)} vblanks" + ("" if len(common) == max(len(a), len(b)) else " both have"))
        frames(sys.argv[1], sys.argv[2])
        return
    e = min(first.values())
    prev = max((v for v in common if v < e), default=0)
    print(f"first difference {abcmp.vblank_text(e, prev)}:")
    for f in names:
        print(f"  {f:>6}: " + (f"first differs {abcmp.vblank_text(first[f], max((v for v in common if v < first[f]), default=0))}"
                                 if f in first else "the same"))
    i = common.index(e)
    for v in common[max(0, i - 2):i + 4]:
        mark = " " if a[v] == b[v] else "*"
        print(f" {mark} {v:6d}  A " + " ".join(f"{names[j]}={a[v][j]:08x}" for j in range(k)))
        print(f"          B " + " ".join(f"{names[j]}={b[v][j]:08x}" for j in range(k)))
    frames(sys.argv[1], sys.argv[2])


if __name__ == "__main__":
    main()
