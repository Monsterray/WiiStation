#!/usr/bin/env python3
"""wsversion.py -- WiiStation's version (Major.Minor.Patch), read the same way by every script.

The one source is src/wii/version.h (`#define WIISTATION_VERSION "6.0.0"`; scripts/build.sh checks meta.xml
against it). A built DOL carries it in the credits line "WiiStation 6.0.0" (GameCube: "CubeStation 6.0.0"),
src/ui/menu/MainFrame.cpp. A bare "\\0X.Y.Z\\0" search is wrong: a DOL also holds the HBC agent's and the
libraries' versions (1.12.6, 1.6.55, ...).

    python scripts/wsversion.py [DOL]     prints version.h's version, or the DOL's
Standard library only.
"""
import pathlib
import re
import sys

REPO = pathlib.Path(__file__).resolve().parents[1]
HEADER = "src/wii/version.h"
OLD_HEADER = "Gamecube/version.h"   # before the 2026-11-29 layout move
_H = re.compile(r'^#define\s+WIISTATION_VERSION\s+"([^"]+)"', re.M)
_DOL = re.compile(rb"(?:Wii|Cube)Station (\d+\.\d+\.\d+)")


def parse_header(text):
    """The version in the text of a version.h (also `git show REV:src/wii/version.h`), or None."""
    m = _H.search(text or "")
    return m.group(1) if m else None


def from_header(root=REPO):
    """version.h's version in the checkout at root. ValueError when the file has none."""
    path = pathlib.Path(root) / HEADER
    if not path.is_file() and (pathlib.Path(root) / OLD_HEADER).is_file():
        path = pathlib.Path(root) / OLD_HEADER
    v = parse_header(path.read_text(encoding="utf-8", errors="replace"))
    if not v:
        raise ValueError(f"{path}: no WIISTATION_VERSION line")
    return v


def from_dol(dol):
    """The version a DOL (a path or its bytes) was built with, or None (a DOL from before 2026-10-01 has none)."""
    data = dol if isinstance(dol, (bytes, bytearray)) else pathlib.Path(dol).read_bytes()
    m = _DOL.search(data)
    return m.group(1).decode() if m else None


def minor(v):
    """'6.0' for '6.0.0'."""
    return ".".join(v.split(".")[:2])


if __name__ == "__main__":
    print((from_dol(sys.argv[1]) if len(sys.argv) > 1 else from_header()) or "no version")
