"""wii_install.py [--dol PATH] [--play-build] [--remove-autoboot] [--dry-run] -- install WiiStation on the dev Wii's SD card.

Run it as a bench-queue job (it talks to HBC on the Wii):

    python "$WII_BENCH" add --cwd <repo> \\
        --name "WiiStation install" -- python scripts/wii_install.py

It stages, in .runs/wii_install/, what a release zip holds (release/sd, the card's tree, with the
DOL; copy_card), and uploads part of it with hbc-reborn's `hbc.py sync` (only new or changed
files go over: size, then CRC-32; nothing on the card is deleted, so the user's settings, saves
and games stay):
  sd:/apps/WiiStation/      boot.dol (build/WiiSXRX_Release.dol), meta.xml, icon.png
                            (meta.xml stamped: version "5.16.0-dev <commit>[+]", date = the DOL's;
                            HBC then shows which build is installed. --production keeps it as is)
  sd:/wiistation/controllers/  the HID controller files (release/sd/wiistation/controllers)
  sd:/wiistation/fonts/        the menu fonts and their licenses, the language fonts unpacked
                               (release/sd/wiistation/fonts, *.zip)
  sd:/wiistation/lang/         the menu languages (release/sd/wiistation/lang/)
  sd:/wiistation/example_settings.ini  every setting, with its default and what it does
  sd:/wiistation/achievements/cacert.pem  the CA bundle Official mode trusts, pinned
                            (scripts/ra_ca_bundle.py: a bundle that is not the pinned one is refused)
--remove-autoboot deletes sd:/wiistation/autoboot.txt, which a lab run (wii_lab.py) left before
2026-10-01 and which makes an HBC start run that chain instead of the menu.
The fonts go last (Chs.dat is 8 MB). The Wii's address is $WII_BENCH_IP (the queue sets it); run
directly it refuses (nothing sent), except --dry-run, which stages and talks to no Wii.

--production installs on Monty's everyday Wii (real data: PRODUCTION_WII in scripts/wii_targets.py),
only when he asks for it, run directly (not through the bench queue): it first checks that HBC is
idle on his TV (no app running), then writes sd:/apps/WiiStation (boot.dol, meta.xml, icon.png)
and nothing else -- not sd:/wiistation, where his settings, saves and cards live; no deletes.

--play-build installs the play build (build/WiiSXRX_play.dol, `wsx.sh build debug play`;
Docs/guide/DEBUG_PLAY.md) as a second HBC app beside the normal one: sd:/apps/WiiStationDebug/ with
the same icon and a meta.xml named "WiiStation (debug)", always version-stamped. The normal app
is not touched. With --production too, that folder is all it writes. The build writes its logs
to sd:/wiistation/debuglogs/ (60 MB at most) and nothing else on the card.
"""
import datetime
import os
import re
import pathlib
import shutil
import subprocess
import sys
import zipfile

REPO = pathlib.Path(__file__).resolve().parents[1]
STAGE = REPO / ".runs" / "wii_install"
sys.path.insert(0, str(REPO / "scripts"))
import ws_paths  # noqa: E402
import wsversion  # noqa: E402


def dev_version(dol):
    """'5.16.0-dev a696e46' (+ when the tree had uncommitted source changes) for the build that
    made dol: the version.h and commit of the checkout the DOL lies in, else this repo's."""
    root = REPO
    try:
        root = pathlib.Path(subprocess.check_output(["git", "-C", str(dol.parent), "rev-parse", "--show-toplevel"],
                                                    text=True, stderr=subprocess.DEVNULL).strip())
    except (subprocess.CalledProcessError, OSError):
        pass
    ver = wsversion.from_header(root)
    git = ["git", "-C", str(root)]
    rev = subprocess.check_output(git + ["rev-parse", "--short", "HEAD"], text=True).strip()
    dirty = subprocess.check_output(git + ["status", "--porcelain", "--untracked-files=no", "--", ".", ":!deps"], text=True).strip()
    return f"{ver}-dev {rev}{'+' if dirty else ''}"


def stamp_meta(meta, dol):
    """The bench Wii's HBC shows which build is installed: version = dev_version, date = the DOL's."""
    s = meta.read_text(encoding="utf-8")
    s = re.sub(r"<version>[^<]*</version>", f"<version>{dev_version(dol)}</version>", s)
    day = datetime.datetime.fromtimestamp(dol.stat().st_mtime).strftime("%Y%m%d%H%M%S")
    s = re.sub(r"<release_date>[^<]*</release_date>", f"<release_date>{day}</release_date>", s)
    meta.write_text(s, encoding="utf-8")
    return s


SD = REPO / "release" / "sd"   # the card as a release ships it (Docs/reference/SOURCE_LAYOUT.md)
# in the repository only: an empty folder's marker, and the CA bundle's pin (scripts/ra_ca_bundle.py)
REPO_ONLY = {".keep", "cacert.pem.source"}


def copy_card(dst, sd=SD):
    """Copy the card tree sd (release/sd) to dst as a card holds it: every folder, the empty ones
    too; every file but REPO_ONLY; the language fonts (wiistation/fonts/*.zip) unpacked."""
    for d in sorted(p for p in sd.rglob("*") if p.is_dir()):
        (dst / d.relative_to(sd)).mkdir(parents=True, exist_ok=True)
    for f in sorted(p for p in sd.rglob("*") if p.is_file()):
        rel = f.relative_to(sd)
        if f.name in REPO_ONLY:
            continue
        if rel.parent.as_posix() == "wiistation/fonts" and f.suffix == ".zip":
            zipfile.ZipFile(f).extractall(dst / rel.parent)
            continue
        shutil.copy2(f, dst / rel)


def stage(dol, dev=True, folder="WiiStation", root=STAGE):
    """Lay out the card under root: release/sd (copy_card) and the DOL as apps/<folder>/boot.dol
    (make_release.py zips the same tree); returns the (local, remote) folders wii_install syncs."""
    STAGE = root
    if STAGE.exists():
        shutil.rmtree(STAGE)
    copy_card(STAGE)
    app = STAGE / "apps" / folder
    if folder != "WiiStation":
        (STAGE / "apps" / "WiiStation").rename(app)
    shutil.copy2(dol, app / "boot.dol")
    if folder != "WiiStation":   # the play build: its own name in HBC's list
        meta = app / "meta.xml"
        meta.write_text(meta.read_text(encoding="utf-8").replace(
            "<name>WiiStation</name>", "<name>WiiStation (debug)</name>").replace(
            "<short_description>PSX Emulator for Wii</short_description>",
            "<short_description>Debug build: tests to try inside</short_description>"), encoding="utf-8")
        import wii_asks   # the description: what to try on the Wii (scripts/wii_asks.txt)
        meta.write_text(wii_asks.meta_xml(meta.read_text(encoding="utf-8")), encoding="utf-8")
    if dev:   # the production Wii keeps the release meta.xml
        v = re.search(r"<version>([^<]*)", stamp_meta(app / "meta.xml", dol)).group(1)
        print(f"meta.xml version: {v}", flush=True)
    return [(app, "sd:/apps/" + folder)] + [
        (STAGE / "wiistation" / d, "sd:/wiistation/" + d) for d in ("controllers", "lang", "fonts")]


def skeleton(root=STAGE):
    """The rest of the staged wiistation/ tree, which a card gets only where it is missing
    (--setup-folders): [(folder, [files])], relative to root/wiistation, controllers, fonts and
    lang left out (they are synced), example_settings.ini and the CA bundle too (put on their own)."""
    top = root / "wiistation"
    out = []
    for d in sorted([top] + [p for p in top.rglob("*") if p.is_dir()]):
        rel = d.relative_to(top).as_posix()
        if rel.split("/")[0] in ("controllers", "fonts", "lang"):
            continue
        files = sorted(f.name for f in d.iterdir() if f.is_file()
                       and f.name not in ("example_settings.ini", "cacert.pem"))
        out.append(("" if rel == "." else rel, files))
    return out


def main():
    sys.path.insert(0, str(REPO / "scripts"))
    from wii_targets import (LRWII, PRODUCTION_WII, bench_wii, card_ls, existing_file, hbc, hbc_tool, parser,
                             production_ready)
    ap = parser(__doc__)   # unknown or abbreviated flags are errors: "--dry-ru" must not install
    ap.add_argument("--dol", type=existing_file, default=None,
                    help="the DOL to install (default the release build; with --play-build WiiSXRX_play.dol)")
    ap.add_argument("--play-build", action="store_true",
                    help="the play build as its own HBC app, sd:/apps/WiiStationDebug (Docs/guide/DEBUG_PLAY.md)")
    ap.add_argument("--remove-autoboot", action="store_true", help="delete sd:/wiistation/autoboot.txt (bench only)")
    ap.add_argument("--dry-run", action="store_true", help="stage and list; talk to no Wii")
    ap.add_argument("--production", action="store_true",
                    help="Monty's Wii (PRODUCTION_WII): only when he asks; run directly, not queued")
    ap.add_argument("--lrwii", action="store_true",
                    help="the second bench Wii (LRWII in wii_targets.py): a normal queued install, "
                         "queue it with --wii lrwii")
    ap.add_argument("--setup-folders", action="store_true",
                    help="with --production, on request: also WiiStation's shipped folders "
                         "(controllers, fonts, lang, example_settings.ini), and the rest of release/sd/wiistation "
                         "(isos/, bios/, saves/, ...) where a folder or file is missing; "
                         "never settings.ini, saves or cards, never a delete")
    o = ap.parse_args()
    if o.production and o.lrwii:
        ap.error("--production and --lrwii: one Wii at a time")
    if o.setup_folders and not o.production:
        ap.error("--setup-folders is for --production (the bench install always syncs them)")
    prod_wii = PRODUCTION_WII if o.production else None
    dol = o.dol or ws_paths.dol("play" if o.play_build else "release")
    if not dol.is_file():
        sys.exit(f"{dol}: no such file (scripts/wsx.sh build {'debug play' if o.play_build else 'release'})")
    if prod_wii and os.environ.get("WII_BENCH_JOB_START"):
        sys.exit("--production is run directly, never as a bench queue job")
    folder = "WiiStationDebug" if o.play_build else "WiiStation"
    trees = stage(dol, dev=o.play_build or not prod_wii, folder=folder)
    if prod_wii:
        wii = prod_wii
        if o.remove_autoboot:
            sys.exit("--remove-autoboot is not allowed on the production Wii")
        production_ready(wii)
        if not o.setup_folders:
            trees = trees[:1]   # sd:/apps/WiiStation (or WiiStationDebug) only
        print(f"PRODUCTION Wii {wii}: HBC is idle; installing the app folder"
              f"{' and WiiStation\'s shipped folders' if o.setup_folders else ' only'}", flush=True)
    elif o.dry_run:
        wii = None   # stage and list only: no Wii is contacted
    else:
        wii = bench_wii("wii_install.py", LRWII if o.lrwii else None)
    # Every Wii round trip gets a timeout: without one a wedged agent hangs the queue
    # lease forever (seen 2026-10-10: bare sync attempt against a busy Wii).
    def hbc_run(*args, timeout):
        # A wedged agent must fail the job with a readable line, never hang the lease
        # and never a bare traceback.
        try:
            return subprocess.run([sys.executable, hbc_tool(), "--wii", wii, *args], timeout=timeout)
        except subprocess.TimeoutExpired:
            # a timed-out sync may have left some files on the card: rerunning the install
            # finishes it, since it compares size and CRC-32 and sends only what is missing
            what = ("the sync may be partial: rerun the install to repair it "
                    "(size and CRC-32 compare; only what is missing or changed is sent)"
                    if args[0] == "sync" else "nothing after this point ran")
            sys.exit(f"hbc.py {' '.join(args[:2])} timed out after {timeout} s: "
                     f"Wii or agent wedged, aborting ({what})")
    if o.remove_autoboot and not o.dry_run:
        hbc_run("rm", "sd:/wiistation/autoboot.txt", timeout=120)
    for local, remote in trees:
        n = sum(f.stat().st_size for f in local.rglob("*") if f.is_file())
        print(f"{local.relative_to(STAGE)} -> {remote} ({n} bytes staged)", flush=True)
        if o.dry_run:
            continue
        r = hbc_run("sync", str(local), remote, timeout=900)
        if r.returncode:
            sys.exit(f"sync of {remote} failed (exit {r.returncode})")
    example = REPO / "release/sd/wiistation/example_settings.ini"   # beside settings.ini; WiiStation does not read it
    shipped = not prod_wii or o.setup_folders
    if shipped:
        print(f"{example.name} -> sd:/wiistation/{example.name}", flush=True)
    if not o.dry_run and shipped:
        r = hbc_run("put", str(example), "sd:/wiistation/" + example.name, timeout=300)
        if r.returncode:
            sys.exit(f"upload of {example.name} failed (exit {r.returncode})")
    if shipped:   # the CA bundle, only the pinned one; the folder's secrets are never touched
        from ra_ca_bundle import BUNDLE, verify_pin
        print(f"{BUNDLE.name} -> sd:/wiistation/achievements/{BUNDLE.name} ({verify_pin()})", flush=True)
        if not o.dry_run:
            r = hbc_run("put", str(BUNDLE), "sd:/wiistation/achievements/" + BUNDLE.name, timeout=300)
            if r.returncode:
                sys.exit(f"upload of {BUNDLE.name} failed (exit {r.returncode})")
    if prod_wii and o.setup_folders:
        # the rest of release/sd/wiistation (isos/ and bios/ with their README.txt, saves/,
        # savestates/, ...): a folder is made only when missing, a file put only when missing;
        # nothing that is there is read, replaced or listed beyond its name
        for rel, files in skeleton(STAGE):
            remote = "sd:/wiistation" + (f"/{rel}" if rel else "")
            have = None if o.dry_run else card_ls(wii, remote)
            if have is None and not o.dry_run:
                r = hbc(wii, "mkdir", remote, timeout=120)
                print(f"{remote}/ made ({'ok' if r.rc == 0 else 'failed: ' + r.text[-100:]})", flush=True)
                if r.rc:   # the listing failed and so did mkdir: what the folder holds is unknown, put nothing
                    continue
                have = {}
            for f in files:
                if o.dry_run:
                    print(f"{rel}/{f} -> {remote}/{f} (if missing)", flush=True)
                elif f in have:
                    print(f"{remote}/{f} is there", flush=True)
                else:
                    r = hbc(wii, "put", STAGE / "wiistation" / rel / f, f"{remote}/{f}", timeout=120)
                    print(f"{remote}/{f} put ({'ok' if r.rc == 0 else 'failed: ' + r.text[-100:]})", flush=True)
    verb = "would install (dry-run: nothing was written)" if o.dry_run else "installed"
    print(f"{verb} {dol.name} ({dol.stat().st_size} bytes) as sd:/apps/{folder}/boot.dol")


if __name__ == "__main__":
    main()
