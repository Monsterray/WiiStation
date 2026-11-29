"""release/sd is the card's tree (Docs/SOURCE_LAYOUT.md): every folder WiiStation names under
sd:/wiistation/ is in release/sd/wiistation, no file the Wii writes is in it, and the repository's
.keep markers never reach a card or a release zip. Run: python3 tests/release_skeleton_test.py"""
import re
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import wii_install  # noqa: E402

SD = REPO / "release" / "sd"
CARD = SD / "wiistation"
# folders only scripted test runs use: never in a release
DEV_ONLY = {"states"}
# folders the code builds from pieces, so no literal names them under /wiistation/ (buttonfiles.c
# "buttons/games/%s.cfg", achievements_official.c mkdir(ACH_ACCOUNT_DIR "boards"))
EXTRA = {"buttons/games", "achievements/boards"}
# files the Wii writes (settings, players, logs, account, autoboot and lab files): never shipped
GENERATED = re.compile(r"^(settings\.ini|players\.ini|recent\.ini|ra_account\.ini|tls_seed\.bin|autoboot\.txt"
                       r"|autoinput(_rec)?\.txt|lab_settings\.ini|test_fault\.txt|.*\.log|.*\.mcd|.*\.cfg)$", re.I)
LITERAL = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
NAME = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


def code_folders():
    """{folder: first source line} for every folder a C/C++ string literal names under /wiistation/:
    each path part followed by '/', and a last part that is a plain name (no '.', no '%')."""
    found = {}
    for p in sorted((REPO / "src").rglob("*")):
        if p.suffix not in (".c", ".cpp", ".h", ".inc"):
            continue
        for n, line in enumerate(p.read_text(encoding="latin-1").splitlines(), 1):
            if line.lstrip().startswith(("//", "/*", "*")):
                continue
            for m in LITERAL.finditer(line):
                v = m.group(1)
                i = v.find("/wiistation/")
                if i < 0:
                    continue
                parts = v[i + len("/wiistation/"):].split("/")
                last = parts.pop()
                if NAME.match(last):
                    parts.append(last)
                for k in range(1, len(parts) + 1):
                    if not all(NAME.match(x) for x in parts[:k]):
                        break
                    found.setdefault("/".join(parts[:k]), f"{p.relative_to(REPO).as_posix()}:{n}")
    return found


class Skeleton(unittest.TestCase):
    def test_code_finds_folders(self):
        # the scan itself works: a few folders it must see
        self.assertTrue({"isos", "saves", "savestates", "achievements/shots", "states"} <= set(code_folders()))

    def test_every_folder_is_in_the_skeleton(self):
        missing = [f"{d} ({where})" for d, where in sorted(code_folders().items())
                   if d not in DEV_ONLY and not (CARD / d).is_dir()]
        missing += [d for d in sorted(EXTRA) if not (CARD / d).is_dir()]
        self.assertEqual(missing, [], "folders WiiStation uses that release/sd/wiistation lacks: add each with a .keep")

    def test_dev_only_folders_stay_out(self):
        self.assertEqual([d for d in sorted(DEV_ONLY) if (CARD / d).exists()], [])

    def test_no_generated_file(self):
        bad = [f.relative_to(SD).as_posix() for f in SD.rglob("*") if f.is_file() and GENERATED.match(f.name)]
        self.assertEqual(bad, [], "files the Wii writes do not belong in release/sd")

    def test_keep_markers_are_not_copied(self):
        keeps = list(SD.rglob(".keep"))
        self.assertTrue(keeps, "release/sd has .keep markers for its empty folders")
        with tempfile.TemporaryDirectory() as t:
            dst = Path(t)
            wii_install.copy_card(dst)
            copied = {f.relative_to(dst).as_posix() for f in dst.rglob("*") if f.is_file()}
            self.assertEqual([c for c in copied if Path(c).name in wii_install.REPO_ONLY], [])
            for k in keeps:   # the folder itself still comes, empty
                self.assertTrue((dst / k.parent.relative_to(SD)).is_dir(), k)
            self.assertTrue((dst / "wiistation/isos/README.txt").is_file())
            self.assertTrue((dst / "wiistation/fonts/Chs.dat").is_file(), "language fonts are unpacked")
            self.assertFalse(any(dst.rglob("*.zip")))


if __name__ == "__main__":
    unittest.main()
