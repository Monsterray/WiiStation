"""release/sd is the card's tree (Docs/reference/SOURCE_LAYOUT.md): every folder WiiStation names under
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
# folders the code builds at run time that the scan may not see (buttonfiles.c's "buttons/games/%s.cfg"
# is seen now, through ws_dev_pathf; kept as a check that does not depend on the scan)
EXTRA = {"buttons/games"}
# files the Wii writes (settings, players, logs, account, autoboot and lab files): never shipped
GENERATED = re.compile(r"^(settings\.ini|players\.ini|recent\.ini|ra_account\.ini|tls_seed\.bin|autoboot\.txt"
                       r"|autoinput(_rec)?\.txt|lab_settings\.ini|test_fault\.txt|.*\.log|.*\.mcd|.*\.cfg)$", re.I)
LITERAL = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
NAME = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
IDENT = re.compile(r"\b[A-Za-z_][A-Za-z0-9_]*\b")
# a one-line #define whose body is string literals and macro names only (WS_ACH_DIR "ra_account.ini")
DEFINE = re.compile(r'^\s*#\s*define\s+([A-Za-z_]\w*)\s+((?:"(?:[^"\\\n]|\\.)*"\s*|[A-Za-z_]\w*\b\s*)+)$')
COMMENT = re.compile(r"/\*.*?\*/|//.*$")
# the one file that names the card's root (Docs/reference/SOURCE_LAYOUT.md); every other path is built from its macros
WS_PATHS_H = REPO / "src" / "wii" / "ws_paths.h"
# ws_path(out, size, dev, <rest>) and ws_dev_pathf(out, size, dev, <format>, ...) put "<dev>:/wiistation/" in
# front of rest
WS_PATH_CALL = re.compile(r"\bws_(?:path|dev_pathf)\s*\([^,;()]+,[^,;]+,[^,;]+,\s*")


def _sources():
    for p in sorted((REPO / "src").rglob("*")):
        if p.suffix in (".c", ".cpp", ".h", ".inc"):
            yield p, p.read_text(encoding="latin-1").splitlines()


def _code_literals(text):
    """(line, value) of every string literal in C source text, comments skipped. Adjacent literals
    (only whitespace or line breaks between them) are one string, as the compiler joins them:
    "sd:/wii" "station/y" is "sd:/wiistation/y", on the line of its first part."""
    out, i, n, line = [], 0, len(text), 1
    while i < n:
        c = text[i]
        if c == "\n":
            line += 1
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            line += text.count("\n", i, j)
            i = j
            continue
        elif text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
            continue
        elif c in "\"'":
            first, value = line, ""
            while True:
                j = i + 1
                while j < n and text[j] != c and text[j] != "\n":
                    j += 2 if text[j] == "\\" else 1
                if c != '"':
                    break
                value += text[i + 1:j]
                k = j + 1
                while k < n and text[k] in " \t\r\n":
                    k += 1
                if j < n and text[j] == '"' and k < n and text[k] == '"':   # the next part of the same string
                    line += text.count("\n", j + 1, k)
                    i = k
                    continue
                break
            if c == '"':
                out.append((first, value))
            i = j + 1
            continue
        i += 1
    return out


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
    inside it resolved (WS_ACH_DIR, WS_DEBUG_DIR: two values, one per #if branch), and every string
    macro of src/wii/ws_paths.h (WS_SUB_LANG "lang": a folder under the root, for ws_path)."""
    bodies, own = {}, set()
    for p, lines in files:
        for line in lines:
            m = DEFINE.match(COMMENT.sub("", line).rstrip())
            if m:
                bodies.setdefault(m.group(1), []).append(m.group(2))
                if p == WS_PATHS_H:
                    own.add(m.group(1))
    macros = {}
    while True:   # macros defined from macros: one level per pass, until nothing changes
        before = dict(macros)
        for name, bs in bodies.items():
            vals = [v for b in bs for v in (_concat(b, macros) or [])]
            if vals and (name in own or all("/wiistation/" in v for v in vals)):
                macros[name] = sorted(set(vals))
        if macros == before:
            return macros


def _expand(line, macros):
    """The line's string literals, with adjacent literals and path macros joined into one string:
    `WS_ACH_DIR "ra_local"` gives "sd:/wiistation/achievements/ra_local"."""
    m = DEFINE.match(COMMENT.sub("", line).rstrip())
    if m:
        line = m.group(2)   # the body only: the macro's own name is not a use of it
    line = WS_PATH_CALL.sub('"/wiistation/" ', line)   # ws_path(out, size, dev, "lang/x"): under the root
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
    or a path macro joined with literals (`WS_ACH_DIR "ra_local"`), and every WS_SUB_* folder of
    src/wii/ws_paths.h (the folders under the root on any device, some only used through a variable).
    Each path part followed by '/' is a folder, and so is a last part that is a plain name (no '.', no '%')."""
    found = {}
    files = list(_sources())
    macros = path_macros(files)
    for p, lines in files:
        for n, line in enumerate(lines, 1):
            if line.lstrip().startswith(("//", "/*", "*")):
                continue
            vals = list(_expand(line, macros))
            m = DEFINE.match(COMMENT.sub("", line).rstrip())
            if p == WS_PATHS_H and m and m.group(1).startswith("WS_SUB_"):
                vals += ["/wiistation/" + v for v in macros[m.group(1)]]
            for v in vals:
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
        self.assertEqual(m.get("WS_ACH_DIR"), ["sd:/wiistation/achievements/"])
        self.assertEqual(m.get("WS_ACH_ACCOUNT_INI"), ["sd:/wiistation/achievements/ra_account.ini"])
        self.assertEqual(m.get("WS_DEBUG_DIR"), ["sd:/wiistation/", "sd:/wiistation/debuglogs/"])
        self.assertEqual(list(_expand('\tmkdir(WS_ACH_DIR "ra_local", 0777);', m)),
                         ["sd:/wiistation/achievements/ra_local"])
        self.assertEqual(list(_expand('\tmkdir(WS_USB_ROOT WS_SUB_PPF, 0777);', m)), ["usb:/wiistation/ppf"])
        self.assertEqual(list(_expand('\tok = ws_path(buf, sizeof(buf), dev, WS_SUB_LANG "/de.lang");', m)),
                         ["/wiistation/lang/de.lang"])

    def test_split_literal_is_one_string(self):
        # the guard below sees a path split into adjacent literals, as the compiler joins them
        self.assertEqual(_code_literals('f("sd:/wii" "station/y");\nx = "a"\n\t"b" /* "c" */ "d";\nc = \'"\'; s = "e";'),
                         [(1, "sd:/wiistation/y"), (2, "ab"), (3, "d"), (4, "e")])

    def test_root_named_only_in_ws_paths_h(self):
        # every card path is built from src/wii/ws_paths.h: a "sd:/wiistation/..." literal anywhere else
        # (comments do not count) is a second place that names the root
        bad = [f"{p.relative_to(REPO).as_posix()}:{n}: \"{lit}\"" for p, lines in _sources() if p != WS_PATHS_H
               for n, lit in _code_literals("\n".join(lines)) if "/wiistation" in lit]
        self.assertEqual(bad, [], "build these paths from the macros in src/wii/ws_paths.h")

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
