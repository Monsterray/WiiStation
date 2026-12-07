"""Every doc link points at a file that exists (Docs/README.md is the index).

Checks two things over the tracked files:
  1. each relative Markdown link ](path) in a .md file resolves from that file's folder;
  2. each "Docs/<path>.md|.txt|.html" named in a doc, script or source comment exists.
Docs/history/ is exempt from 2: it records files that are gone on purpose.
Run: python3 tests/docs_links_test.py"""
import re
import subprocess
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
LINK = re.compile(r"\]\(([^)\s]+)\)")
# a path may end a sentence ("See Docs/<name>.md."), so a full stop after it is allowed
NAMED = re.compile(r"(?<![\w.-])(Docs/[\w./-]+?\.(?:md|txt|html))(?![\w-])")
TEXT = (".md", ".txt", ".py", ".sh", ".c", ".h", ".cpp", ".inc", ".mk", ".ps1", ".html", ".ini", ".cfg")
# self-tests that write made-up Docs/ files into a scratch repo, and files whose bytes are part of a
# run's identity (scripts/chain_key.py hashes chain files and input scripts) or a test's data: a doc
# move does not rewrite their comments, so their Docs/ paths may name a doc's old place
FIXTURES = re.compile(r"selftest|^scripts/srctree\.py$|^scripts/chains/|^scripts/autoinput/|^tests/fixtures/")


def tracked():
    out = subprocess.run(["git", "ls-files"], cwd=REPO, capture_output=True, text=True, check=True).stdout
    return [f for f in out.splitlines() if not f.startswith("deps/") and f.endswith(TEXT)]


def read(f):
    try:
        return (REPO / f).read_text(encoding="utf-8")
    except (UnicodeDecodeError, FileNotFoundError):
        return ""


class DocsLinks(unittest.TestCase):
    def test_markdown_links_resolve(self):
        bad = []
        for f in tracked():
            if not f.endswith(".md"):
                continue
            for m in LINK.finditer(read(f)):
                tgt = m.group(1).split("#", 1)[0]
                if not tgt or re.match(r"^[a-z]+:", tgt):
                    continue
                p = (REPO / f).parent.joinpath(tgt).resolve()
                if p.is_relative_to(REPO / "deps"):
                    continue  # submodules (deps/hbc-reborn) may not be checked out
                if not p.exists():
                    bad.append(f"{f}: ]({m.group(1)})")
        self.assertEqual(bad, [], "broken Markdown links:\n" + "\n".join(bad))

    def test_named_docs_exist(self):
        bad = []
        for f in tracked():
            if f.startswith("Docs/history/") or FIXTURES.search(f):
                continue
            for m in NAMED.finditer(read(f)):
                if not (REPO / m.group(1)).exists():
                    bad.append(f"{f}: {m.group(1)}")
        self.assertEqual(bad, [], "docs named but missing:\n" + "\n".join(sorted(set(bad))))


if __name__ == "__main__":
    unittest.main()
