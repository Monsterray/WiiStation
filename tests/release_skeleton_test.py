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
# folders the code builds at run time, so no literal or path macro names them under /wiistation/
# (buttonfiles.c snprintf "buttons/games/%s.cfg", then puts "<dev>:/wiistation/" in front of it)
EXTRA = {"buttons/games"}
# files the Wii writes (settings, players, logs, account, autoboot and lab files): never shipped
GENERATED = re.compile(r"^(settings\.ini|players\.ini|recent\.ini|ra_account\.ini|tls_seed\.bin|autoboot\.txt"
                       r"|autoinput(_rec)?\.txt|lab_settings\.ini|test_fault\.txt|.*\.log|.*\.mcd|.*\.cfg)$", re.I)
LITERAL = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
NAME = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
IDENT = re.compile(r"\b[A-Za-z_][A-Za-z0-9_]*\b")
# a one-line #define whose body is string literals and macro names only (ACH_ACCOUNT_DIR "ra_account.ini")
DEFINE = re.compile(r'^\s*#\s*define\s+([A-Za-z_]\w*)\s+((?:"(?:[^"\\\n]|\\.)*"\s*|[A-Za-z_]\w*\b\s*)+)$')
COMMENT = re.compile(r"/\*.*?\*/|//.*$")


def _sources():
    for p in sorted((REPO / "src").rglob("*")):
        if p.suffix in (".c", ".cpp", ".h", ".inc"):
            yield p, p.read_text(encoding="latin-1").splitlines()


def _concat(text, macros):
    """Every value `text` (literals and macro names) can take, with each macro's values put in."""
    vals = [""]
    for tok in re.findall(r'"(?:[^"\\\n]|\\.)*"|[A-Za-z_]\w*', text):
        if tok.startswith('"'):
            vals = [v + tok[1:-1] for v in vals]
        elif tok in macros:
            vals = [v + w for v in vals for w in macros[tok]]
        else:
            return None
    return vals


def path_macros(files):
    """{macro: [values]} for every #define whose value is a string under /wiistation/, with macros
    inside it resolved (ACH_ACCOUNT_DIR, PERF_DIR: two values, one per #if branch)."""
    bodies = {}
    for _, lines in files:
        for line in lines:
            m = DEFINE.match(COMMENT.sub("", line).rstrip())
            if m:
                bodies.setdefault(m.group(1), []).append(m.group(2))
    macros = {}
    for _ in range(4):   # macros defined from macros: one level per pass
        for name, bs in bodies.items():
            vals = [v for b in bs for v in (_concat(b, macros) or [])]
            if vals and all("/wiistation/" in v for v in vals):
                macros[name] = sorted(set(vals))
    return macros


def _expand(line, macros):
    """The line's string literals, with adjacent literals and path macros joined into one string:
    `ACH_ACCOUNT_DIR "ra_local"` gives "sd:/wiistation/achievements/ra_local"."""
    m = DEFINE.match(COMMENT.sub("", line).rstrip())
    if m:
        line = m.group(2)   # the body only: the macro's own name is not a use of it
    used = sorted({t for t in IDENT.findall(line) if t in macros})
    out = [line]
    for name in used:
        out = [re.sub(rf"\b{name}\b", lambda _: '"' + v + '"', o) for o in out for v in macros[name]]
    for o in out:
        run, end = None, -1
        for lit in LITERAL.finditer(o):
            if run is not None and o[end:lit.start()].strip() == "":
                run += lit.group(1)
            else:
                if run is not None:
                    yield run
                run = lit.group(1)
            end = lit.end()
        if run is not None:
            yield run


def code_folders():
    """{folder: first source line} for every folder a C/C++ string names under /wiistation/: a literal,
    or a path macro joined with literals (`ACH_ACCOUNT_DIR "ra_local"`). Each path part followed by '/'
    is a folder, and so is a last part that is a plain name (no '.', no '%')."""
    found = {}
    files = list(_sources())
    macros = path_macros(files)
    for p, lines in files:
        for n, line in enumerate(lines, 1):
            if line.lstrip().startswith(("//", "/*", "*")):
                continue
            for v in _expand(line, macros):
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
        # the scan itself works: a few folders it must see, literal ones and ones a path macro builds
        self.assertTrue({"isos", "saves", "savestates", "achievements/shots", "states", "achievements/ra_local",
                         "achievements/boards", "achievements/ra"} <= set(code_folders()))

    def test_path_macros_resolve(self):
        files = list(_sources())
        m = path_macros(files)
        self.assertEqual(m.get("ACH_ACCOUNT_DIR"), ["sd:/wiistation/achievements/"])
        self.assertEqual(m.get("ACH_ACCOUNT_WII"), ["sd:/wiistation/achievements/ra_account.ini"])
        self.assertEqual(m.get("PERF_DIR"), ["sd:/wiistation/", "sd:/wiistation/debuglogs/"])
        self.assertEqual(list(_expand('\tmkdir(ACH_ACCOUNT_DIR "ra_local", 0777);', m)),
                         ["sd:/wiistation/achievements/ra_local"])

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
