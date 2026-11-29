"""ws_paths.py -- where a build puts its output, for the Python scripts (scripts/ws_paths.sh is the
same for the shell ones; src/wii/Makefile_Wii writes there).

    BUILD_REL            "build": the output folder, relative to a checkout's root
    dol(kind, root)      the DOL of kind "debug", "release" or "play" in the checkout root
    elf(kind, root)      its ELF
    obj_dir(kind, root)  its object folder (build/debug, ...)

A checkout from before the 2026-11-29 layout move (Gamecube/Makefile_Wii, no src/) has them in
Gamecube/ (WiiSXRX_*.dol, build_*/): an A/B of an old revision needs that, so the functions
answer for either layout.
"""
import pathlib

REPO = pathlib.Path(__file__).resolve().parents[1]
BUILD_REL = "build"


def _name(kind):
    return "WiiSXRX_Release" if kind == "release" else f"WiiSXRX_{kind}"


def legacy_tree(root=REPO):
    root = pathlib.Path(root)
    return not (root / "src/wii/Makefile_Wii").is_file() and (root / "Gamecube/Makefile_Wii").is_file()


def build_dir(root=REPO):
    root = pathlib.Path(root)
    return root / "Gamecube" if legacy_tree(root) else root / BUILD_REL


def dol(kind="debug", root=REPO):
    return build_dir(root) / f"{_name(kind)}.dol"


def elf(kind="debug", root=REPO):
    return build_dir(root) / f"{_name(kind)}.elf"


def obj_dir(kind="debug", root=REPO):
    root = pathlib.Path(root)
    return root / "Gamecube" / f"build_{kind}" if legacy_tree(root) else root / BUILD_REL / kind


if __name__ == "__main__":
    import sys
    kind = sys.argv[1] if len(sys.argv) > 1 else "debug"
    print(dol(kind).as_posix())
