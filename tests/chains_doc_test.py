"""Host test: Docs/testing/CHAINS.md sorts every file of scripts/chains, and its numbers are right.
python tests/chains_doc_test.py

- every file in scripts/chains has exactly one table row (`name`, the file name without .txt), and every row names a file;
- the intro's file count and each section heading's "(N)" are the number of rows;
- a row's Games column is the number of games chainfile.py reads from the file ("-" for a file that is no chain).
A new chain goes into the table of the section that fits; Docs/testing/CHAINS.md says which."""
import pathlib
import re
import sys
import unittest

REPO = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import chainfile  # noqa: E402

DOC = REPO / "Docs" / "testing" / "CHAINS.md"
CHAINS = REPO / "scripts" / "chains"
_ROW = re.compile(r"^\| `([^`]+)` \| (\d+|-) \|")


def key(path):
    return path.name[:-4] if path.suffix == ".txt" else path.name


def doc_rows():
    """[(section heading, chain key, Games column)] in file order."""
    out, section = [], None
    for line in DOC.read_text(encoding="utf-8").splitlines():
        if line.startswith("## "):
            section = line
        m = _ROW.match(line)
        if m:
            out.append((section, m.group(1), m.group(2)))
    return out


class ChainsDoc(unittest.TestCase):
    def test_every_file_has_one_row(self):
        files = sorted(key(p) for p in CHAINS.iterdir() if p.is_file())
        rows = [k for _, k, _ in doc_rows()]
        self.assertEqual([k for k in rows if rows.count(k) > 1], [], "a chain has two rows")
        self.assertEqual(sorted(set(files) - set(rows)), [], "scripts/chains files with no row in Docs/testing/CHAINS.md")
        self.assertEqual(sorted(set(rows) - set(files)), [], "rows of Docs/testing/CHAINS.md with no file")

    def test_counts(self):
        text = DOC.read_text(encoding="utf-8")
        files = sum(1 for p in CHAINS.iterdir() if p.is_file())
        m = re.search(r"sorts the (\d+) files", text)
        self.assertIsNotNone(m, "the intro no longer says 'sorts the N files'")
        self.assertEqual(int(m.group(1)), files, "the intro's file count")
        per = {}
        for section, _, _ in doc_rows():
            per[section] = per.get(section, 0) + 1
        for section, n in per.items():
            h = re.search(r"\((\d+)\)$", section)
            if h:
                self.assertEqual(int(h.group(1)), n, section)

    def test_game_counts(self):
        bad = []
        for _, k, games in doc_rows():
            path = CHAINS / (k if k.endswith(".py") else k + ".txt")
            if games != "-" and path.is_file() and len(chainfile.parse(str(path))) != int(games):
                bad.append(f"{k}: doc {games}, file {len(chainfile.parse(str(path)))}")
        self.assertEqual(bad, [])

    def test_records_carry_the_marker(self):
        # Q6 (2026-12-12): the chains under "Investigation records" and the files with a `#record` line are one set
        records = {k for section, k, games in doc_rows() if section.startswith("## Investigation records") and games != "-"}
        marked = {key(p) for p in CHAINS.iterdir() if p.suffix == ".txt" and any(
            ln.strip() == "#record" for ln in p.read_text(encoding="utf-8", errors="replace").splitlines())}
        self.assertEqual(sorted(records - marked), [], "records in Docs/testing/CHAINS.md with no #record line")
        self.assertEqual(sorted(marked - records), [], "#record chains not under Investigation records")
        self.assertIn("lc34", marked)


if __name__ == "__main__":
    unittest.main()
