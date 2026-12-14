"""Host test of the per-vblank signature files (src/wii/perf_prof.c vsig_NN.bin) and their RAM hashes:
python -m unittest tests/vsig_format_test.py

- The hash definitions in src/wii/vsig_hash.h, computed here in Python from the text alone, give the known answers
  tests/vsig_hash_test.c pins for the C code (ram, ramw, ramf over the RAM pattern word k = k * 2654435761).
- The readers (abcmp.load_vsig, vsig_cmp.py, smb_check.load_vsig) read VSG2, VSG5 and VSG6 files; a VSG6 file
  compared with a VSG2 one is compared on the 7 fields both have; a difference in ramw alone is found at its vblank.
"""
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest

REPO = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import abcmp  # noqa: E402
import smb_check  # noqa: E402

M = 0xFFFFFFFF
# tests/vsig_hash_test.c "known:" line
KNOWN = {"ram": 0x1D249DC5, "ramw": 0x2F7839E3, "ramf": 0xFA249DC5}


def vsig_hashes(words):
    """ram, ramw, ramf of a list of u32 (len a multiple of 8), per src/wii/vsig_hash.h"""
    basis, prime, K, rot = 2166136261, 16777619, 0x6A09, 13
    ram = ramf = basis
    lanes = [(0x9E3779B9 + i) & M for i in range(4)]
    for k in range(0, len(words), 8):
        ram = ((ram ^ words[k]) * prime) & M
        for j in range(4):
            h = (((lanes[j] ^ words[k + 2 * j]) * K) + words[k + 2 * j + 1]) & M
            lanes[j] = ((h << rot) | (h >> (32 - rot))) & M
    for w in words:
        ramf = ((ramf ^ w) * prime) & M
    h = basis
    for x in lanes:
        h = ((h ^ x) * prime) & M
    h ^= h >> 16
    h = (h * 0x85EBCA6B) & M
    h ^= h >> 13
    h = (h * 0xC2B2AE35) & M
    h ^= h >> 16
    return ram, h, ramf


def write_vsig(path, magic, rows):
    with open(path, "wb") as f:
        f.write(struct.pack(">2I", magic, len(rows)))
        for r in rows:
            f.write(struct.pack(">%dI" % len(r), *r))


class Hash(unittest.TestCase):
    def test_known_answers(self):
        words = [(k * 2654435761) & M for k in range(0x200000 // 4)]
        ram, ramw, ramf = vsig_hashes(words)
        self.assertEqual((ram, ramw, ramf), (KNOWN["ram"], KNOWN["ramw"], KNOWN["ramf"]),
                         "src/wii/vsig_hash.c and its definition in vsig_hash.h part")


class Formats(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.d = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def rows(self, width, n=10):
        return [tuple((v * 1000 + j) & M for j in range(width)) for v in range(n)]

    def test_vsg6_layout(self):
        name, fields = abcmp.VSG_FORMATS[0x56534736]
        self.assertEqual(name, "VSG6")
        self.assertEqual(fields, ["ram", "cycle", "pc", "cd", "cdn", "jitb", "cleans", "ramw"])
        self.assertEqual(len({len(f) for _, f in abcmp.VSG_FORMATS.values()}), len(abcmp.VSG_FORMATS),
                         "row widths must stay distinct (VSG_FIELDS maps width -> fields)")
        self.assertEqual(abcmp.WHAT["ramw"], "guest RAM")
        self.assertIn("ramw", abcmp.FIELDS3)

    def test_readers(self):
        for magic, width in ((0x56534732, 7), (0x56534735, 13), (0x56534736, 8)):
            p = os.path.join(self.d, "vsig_%x.bin" % magic)
            rows = self.rows(width)
            write_vsig(p, magic, rows)
            self.assertEqual(abcmp.load_vsig(p), rows)
            fields, got = smb_check.load_vsig(p)
            self.assertEqual((fields, got), (abcmp.VSG_FORMATS[magic][1], rows))

    def cmp(self, a, b):
        r = subprocess.run([sys.executable, str(REPO / "scripts" / "vsig_cmp.py"), a, b], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout

    def test_ramw_difference_found(self):
        a, b = os.path.join(self.d, "a", "vsig_01.bin"), os.path.join(self.d, "b", "vsig_01.bin")
        os.makedirs(os.path.dirname(a))
        os.makedirs(os.path.dirname(b))
        rows = self.rows(8)
        write_vsig(a, 0x56534736, rows)
        rows_b = [r if i != 5 else r[:7] + (r[7] ^ 1,) for i, r in enumerate(rows)]
        write_vsig(b, 0x56534736, rows_b)
        out = self.cmp(a, b)
        self.assertIn("first difference at vblank 6", out)
        self.assertIn("ramw: first differs at vblank 6", out)
        self.assertIn("ram: the same", out)

    def test_vsg2_against_vsg6(self):
        a, b = os.path.join(self.d, "a", "vsig_01.bin"), os.path.join(self.d, "b", "vsig_01.bin")
        os.makedirs(os.path.dirname(a))
        os.makedirs(os.path.dirname(b))
        rows = self.rows(8)
        write_vsig(a, 0x56534732, [r[:7] for r in rows])
        write_vsig(b, 0x56534736, rows)
        out = self.cmp(a, b)
        self.assertIn("the same for all 10 vblanks", out)
        rows[3] = (rows[3][0] ^ 1,) + rows[3][1:]   # ram, which both have
        write_vsig(b, 0x56534736, rows)
        out = self.cmp(a, b)
        self.assertIn("ram: first differs at vblank 4", out)
        self.assertNotIn("ramw", out)


if __name__ == "__main__":
    unittest.main()
