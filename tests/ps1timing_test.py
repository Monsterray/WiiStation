"""scripts/ps1timing.py: the packed form (main.c pack()) reads back to the printed rows, and bad input is refused."""
import base64
import pathlib
import sys
import unittest
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import ps1timing as P  # noqa: E402


def var(v):
    out = b""
    while v > 127:
        out += bytes([v & 127 | 128])
        v >>= 7
    return out + bytes([v])


def codes(rows):
    at = {t[0]: i for i, t in enumerate(P.TESTS)}
    raw = b"".join(b"".join(map(var, (at[k], n, lo, avg - lo, hi - avg))) for k, (n, lo, avg, hi) in rows.items())
    text = base64.b64encode(raw + zlib.crc32(raw).to_bytes(4, "little")).decode()
    parts = [text[i:i + 144] for i in range(0, len(text), 144)]
    return [f"PT1 {i + 1:02}/{len(parts):02} {p}" for i, p in enumerate(parts)]


class Ps1Timing(unittest.TestCase):
    def setUp(self):
        self.rows = P.load(str(ROOT / "tests/ps1timing/ref/duckstation.txt"))

    def test_reference_has_every_row(self):
        self.assertEqual(list(self.rows), [t[0] for t in P.TESTS])

    def test_pages_in_any_order(self):
        self.assertEqual(P.from_text("\n".join(reversed(codes(self.rows)))), self.rows)

    def test_missing_or_mixed_pages(self):
        pages = codes(self.rows)
        with self.assertRaisesRegex(ValueError, "missing"):
            P.from_text("\n".join(pages[1:]))
        other = codes({**self.rows, "ENV_GPU": (1, 5, 5, 5)})
        with self.assertRaisesRegex(ValueError, "checksum"):
            P.from_text("\n".join([other[0]] + pages[1:]))

    def test_marks(self):
        self.assertFalse(P.differs((10, 900, 1000, 1100), (10, 950, 1050, 1090)))
        self.assertTrue(P.differs((10, 900, 1000, 1100), (10, 100, 200, 300)))
        self.assertTrue(P.differs((1, 5, 5, 5), None))


if __name__ == "__main__":
    unittest.main()
