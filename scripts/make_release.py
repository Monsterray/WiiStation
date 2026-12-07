"""make_release.py [--allow-dirty] [--dol PATH] -- build WiiStation-<version>.zip, what a player
unzips onto the SD card root:

  apps/WiiStation/   boot.dol (build/WiiSXRX_Release.dol), meta.xml, icon.png
  wiistation/        release/sd/wiistation as it is: controllers/, fonts/ (the language fonts
                     unpacked), lang/, example_settings.ini, achievements/cacert.pem, isos/ and
                     bios/ with a README.txt, and every other folder WiiStation uses, empty
  README.txt         release/README.txt

release/sd is the card's tree (Docs/reference/SOURCE_LAYOUT.md): no generated file is in it, and its
.keep markers and the CA bundle's pin file stay out of the zip (wii_install.REPO_ONLY). Empty
folders are directory entries. No games, BIOS, saves, covers or settings go in. The staging is
wii_install.py's (same code), so the zip and a dev install hold the same files.
Output: .runs/release/WiiStation-<version>.zip (--out: another folder).

Refuses a DOL without the real HTTPS transport (marker string), a DOL older than the newest commit, a DOL that does not carry the version in
src/wii/version.h, and a dirty tracked tree (--allow-dirty: for review before the commit).
Prints the zip's file list and its sha256.
"""
import argparse
import hashlib
import pathlib
import subprocess
import sys
import time
import zipfile

REPO = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import wii_install  # noqa: E402
import ws_paths  # noqa: E402
import wsversion  # noqa: E402

def git(*a):
    return subprocess.check_output(["git", "-C", str(REPO), *a], text=True).strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dol", type=pathlib.Path, default=ws_paths.dol("release"))
    ap.add_argument("--allow-dirty", action="store_true", help="package although tracked files have changes")
    ap.add_argument("--out", type=pathlib.Path, default=REPO / ".runs" / "release", help="the output folder")
    o = ap.parse_args()
    ver = wsversion.from_header(REPO)
    if not o.dol.is_file():
        sys.exit(f"{o.dol}: no such file (bash scripts/wsx.sh build release)")
    if o.dol.read_bytes().find(ver.encode()) < 0:
        sys.exit(f"{o.dol.name} does not contain the version {ver}: rebuild it")
    if o.dol.read_bytes().find(b"WS-RA-TRANSPORT:curl+mbedtls") < 0:
        sys.exit(f"{o.dol.name} has the stub achievement transport (no HTTPS): Official mode cannot work.\n"
                 "Run scripts/build-ra-https.sh, then rebuild (SETUP.md, 'Official mode HTTPS stack').")
    if o.dol.read_bytes().find(b"test_fault.txt") >= 0:   # src/features/achievements/ra_fault.c: a fake RetroAchievements server, test builds only
        sys.exit(f"{o.dol.name} contains the achievement test server (PERF_PROF): build it with scripts/wsx.sh build release.")
    newest = int(git("log", "-1", "--format=%ct"))
    if o.dol.stat().st_mtime < newest:
        sys.exit(f"{o.dol.name} is older than the newest commit: rebuild it")
    dirty = git("status", "--porcelain", "--untracked-files=no", "--", ".", ":!deps")
    if dirty and not o.allow_dirty:
        sys.exit("tracked files have changes (commit them, or --allow-dirty):\n" + dirty)
    from ra_ca_bundle import verify_pin
    verify_pin()   # the shipped CA bundle is the pinned one
    out = o.out
    root = out / "stage"
    wii_install.stage(o.dol, dev=False, root=root)   # release meta.xml, not the dev stamp
    (root / "README.txt").write_bytes((REPO / "release/README.txt").read_bytes())
    zpath = out / f"WiiStation-{ver}.zip"
    zpath.unlink(missing_ok=True)
    stamp = time.localtime(newest)[:6]   # the newest commit's time, so the same tree gives the same zip
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for f in sorted(root.rglob("*")):
            if f.is_dir():
                if any(f.iterdir()):
                    continue   # a folder with something in it comes with its files
                zi = zipfile.ZipInfo(f.relative_to(root).as_posix() + "/", stamp)
                zi.external_attr = (0o40755 << 16) | 0x10   # a directory, for unzip and for Windows
                z.writestr(zi, b"")
                continue
            zi = zipfile.ZipInfo(f.relative_to(root).as_posix(), stamp)
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = 0o644 << 16
            z.writestr(zi, f.read_bytes())
    with zipfile.ZipFile(zpath) as z:
        for i in z.infolist():
            print(f"{i.file_size:>10}  {i.filename}")
    print(f"{zpath}  ({zpath.stat().st_size} bytes)")
    print(f"sha256 {hashlib.sha256(zpath.read_bytes()).hexdigest()}")
    if dirty:
        print("WARNING: built from a tree with uncommitted changes (--allow-dirty)")


if __name__ == "__main__":
    main()
