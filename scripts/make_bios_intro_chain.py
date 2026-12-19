"""make_bios_intro_chain.py [--source sd|smb|both] [--small] [--vbl N] [--share DIR]: chains that judge the real BIOS's intro.

Every game boots through the real BIOS (BootThruBios=1, BiosDevice=1: the BIOS file on the SD card, picked by the disc's
region) at real-time speed (no FrameRate=3: the speed is the measurement), with no input but the input script
scripts/autoinput/bios_intro.txt (TV pictures at fixed points of the intro). The chains carry `# verdict: bios_intro`:
run_verdict.py runs scripts/bios_intro.py on the run, which times the intro (vblank 1 to the first read of the game's
executable, perf.log "boot:"), and gives per game its slowest second, the audio dry runs inside it and their stall
phase, and its length against a reference run.

    python scripts/make_bios_intro_chain.py --small            bios_intro_sd_small.txt, bios_intro_smb_small.txt
    python scripts/make_bios_intro_chain.py                    bios_intro_sd_N.txt, bios_intro_smb_N.txt (every game)
    python scripts/wii_run.py NAME scripts/chains/bios_intro_sd_small.txt --dol PATH --wii dev --timeout 3600
    python scripts/bios_intro.py .runs/NAME [--ref .runs/REF]

Games: $GAME_LIBRARY/games.tsv rows with status "ok", except the Tests/ fixtures and PS-X EXEs (no BIOS intro). The SD
variant names sd:/wiistation/isos/<key>. The share variant needs the share as this PC sees it (--share DIR, or the
environment variable PSX_SHARE: the folder that holds the share's ROMs/games.tsv, read only): a library game is found
there by its serial or its name (Formats/X: "Testing ROMs/Formats/X"), a disc of a set by "(Disc N)", and the boot file
by listing the folder (the library's format first). Games with no copy on the share are listed and left out.

The emulator reads at most CHAIN_MAX (64, src/wii/GamecubeMain.cpp) entries of a chain, so a long list is split into
parts of 64. GENERATED files: edit this script, not them.
"""
import argparse
import csv
import os
import re
import sys

import tools

HERE = os.path.dirname(os.path.abspath(__file__))
PART = 64  # CHAIN_MAX in src/wii/GamecubeMain.cpp
SMB_ROOT = "smb:/Modding Systems/PSX/ROMs"   # the share's ROMs folder as the Wii's chain names it (smb_bios_a.txt)
INPUT = "sd:/wiistation/bios_intro.txt"      # scripts/autoinput/bios_intro.txt
SETTINGS = "PadAutoAssign=1 ControllerType=1 BiosDevice=1 BootThruBios=1"
# The small set: CUE/BIN, CloneCD, CHD, PBP, multi-track CD audio (Rayman), XA speech (Game of Life), a PAL disc.
SMALL = ["Ape Escape", "Crash Team Racing", "Medievil", "Gex 2 - Enter the Gecko", "Spyro the Dragon 2 - Ripto's Rage",
         "Rayman (USA)", "Formats/Rayman (USA) [CHD]", "Formats/Rayman (USA) [PBP]", "Formats/Frogger (USA) [CHD]",
         "Game of Life, The", "Micro Maniacs (Europe)"]
SHEETS = ["cue", "ccd", "chd", "pbp", "cbn", "iso", "toc", "mds"]


def norm(s):
    s = re.sub(r"\[[^\]]*\]|\((usa|europe|japan|u|e|j)\)", " ", s.lower())
    return re.sub(r"[^a-z0-9]+", "", s.replace("medievil 2", "medievil ii"))


def serial(s):
    m = re.search(r"([A-Z]{4})[-_ ]?(\d{3})\.?(\d{2})", s)
    return f"{m.group(1)}-{m.group(2)}{m.group(3)}" if m else None


def disc_no(key):
    m = re.search(r"Disc\s*(\d+)", key, re.I) or re.search(r"\s(\d)$", key)
    return int(m.group(1)) if m else None


class Share:
    def __init__(self, root):
        self.root = root
        tsv = os.path.join(root, "games.tsv")
        self.rows = list(csv.DictReader(open(tsv, encoding="utf-8"), delimiter="\t"))

    def folder(self, r):
        """the share folder (relative to ROMs) of library row r, or None"""
        key = r["key"]
        if key.startswith("Formats/"):
            f = "Testing ROMs/" + key
            return f if os.path.isdir(os.path.join(self.root, f)) else None
        ser = serial(r["boot"]) or serial(key)
        top = None
        for s in self.rows:
            if ser and ser in s["serials"].split(","):
                top = s["folder"]
                break
        if top is None:
            name = norm(key.split("/")[0])
            top = next((s["folder"] for s in self.rows if norm(s["folder"]) == name), None)
        if top is None:
            return None
        if int(self.rows[[s["folder"] for s in self.rows].index(top)]["discs"] or 1) > 1:
            n = disc_no(key)
            sub = [d for d in os.listdir(os.path.join(self.root, top)) if n and f"(Disc {n})" in d]
            return f"{top}/{sub[0]}" if len(sub) == 1 else None
        return top

    def boot(self, folder, fmt):
        files = os.listdir(os.path.join(self.root, folder))
        for ext in [fmt] + [e for e in SHEETS if e != fmt]:
            hits = sorted(f for f in files if f.lower().endswith("." + ext))
            if hits:
                return hits[0]
        return None


def entries(rows, source, share, vbl):
    out, skipped = [], []
    for r in rows:
        if source == "sd":
            folder, boot = f"sd:/wiistation/isos/{r['key']}", r["boot"]
        else:
            f = share.folder(r)
            b = f and share.boot(f, r["format"])
            if not b:
                skipped.append(r["key"])
                continue
            folder, boot = f"{SMB_ROOT}/{f}", b
        if max(len(folder), len(boot)) > 254:
            sys.exit(f"{r['key']}: a chain line over 254 characters")
        out.append([f"{vbl} {INPUT} {SETTINGS}", folder, boot])
    return out, skipped


def write(name, part_entries, head):
    out = ["CHAIN"] + [f"# {h}" for h in head] + ["# verdict: bios_intro"]
    for e in part_entries:
        out += e
    path = os.path.join(HERE, "chains", name)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out) + "\n")
    print(f"{path}: {len(part_entries)} games")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--source", choices=["sd", "smb", "both"], default="both")
    ap.add_argument("--small", action="store_true", help="the small mixed-format set (bios_intro_<source>_small.txt)")
    ap.add_argument("--vbl", type=int, default=1500, help="vblanks a game (default 1500: the intro and about 15 s of the game)")
    ap.add_argument("--share", default=os.environ.get("PSX_SHARE"), help="the share's ROMs folder as this PC sees it")
    a = ap.parse_args()
    tsv = os.path.join(tools.get("GAME_LIBRARY"), "games.tsv")
    rows = [r for r in csv.DictReader(open(tsv, encoding="utf-8"), delimiter="\t")
            if r["status"] == "ok" and not r["key"].startswith("Tests/") and r["format"] != "exe"]
    if a.small:
        by = {r["key"]: r for r in rows}
        missing = [k for k in SMALL if k not in by]
        if missing:
            sys.exit(f"not in games.tsv (status ok): {missing}")
        rows = [by[k] for k in SMALL]
    else:
        rows.sort(key=lambda r: r["key"].lower())
    sources = ["sd", "smb"] if a.source == "both" else [a.source]
    if "smb" in sources and not (a.share and os.path.isfile(os.path.join(a.share, "games.tsv"))):
        sys.exit("--source smb: give --share DIR (or PSX_SHARE), the folder with the share's ROMs/games.tsv")
    share = Share(a.share) if "smb" in sources else None
    for src in sources:
        es, skipped = entries(rows, src, share, a.vbl)
        where = "the SD card" if src == "sd" else "the SMB share"
        what = (f"{a.vbl} vblanks each, real time, no input but {INPUT}: the real BIOS's intro from {where}, judged by "
                "scripts/bios_intro.py. GENERATED by scripts/make_bios_intro_chain.py")
        if skipped:
            print(f"{src}: no copy on the share, left out: {', '.join(skipped)}")
        if a.small:
            write(f"bios_intro_{src}_small.txt", es, [f"the small set ({len(es)} games, mixed formats): {what}"])
            continue
        for old in os.listdir(os.path.join(HERE, "chains")):
            if re.fullmatch(rf"bios_intro_{src}_\d+\.txt", old):
                os.remove(os.path.join(HERE, "chains", old))
        parts = [es[i:i + PART] for i in range(0, len(es), PART)]
        for n, p in enumerate(parts, 1):
            write(f"bios_intro_{src}_{n}.txt", p,
                  [f"part {n} of {len(parts)}: entries {(n - 1) * PART + 1}-{(n - 1) * PART + len(p)} of {len(es)}, {what}"])


if __name__ == "__main__":
    main()
