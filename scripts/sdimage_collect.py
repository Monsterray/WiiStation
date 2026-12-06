#!/usr/bin/env python3
"""sdimage_collect.py IMAGE OUTDIR

Everything dolphin_run.sh collects from a run's SD card image, in ONE process: the image is opened once and
wiistation/ is listed once, where the old collect step started a Python process per file (about 70 of them for a
nine-game chain, 7 to 24 s). Same files, same names, same rules as that step:
  single files   perf.log ptrace.log players.ini vramio.log usbpad.log padtrace.csv tty.log atrace.log xfb.bin
                 pcring.log vram.bin
  folders        achievements/shots -> shots/, screenshots -> screenshots/  (flattened as <subdir>_<name>)
  numbered       vtl_NN vsig_NN frm_NN aq_NN vram_NN (NN = 01..64), cov_NN (three missing in a row end it), xfb_NN
                 (01..99), hprof_NN (01..16); each series ends at its first missing number, like the shell loops
  each file is read from wiistation/, or from wiistation/debuglogs/ when it is not there (the play build's
  debug files)
Prints one line per thing it wrote (its path relative to OUTDIR), and nothing else: dolphin_run.sh reads that list.
A file the guest did not write is simply not in the list. A chain's files that Python cannot read (a damaged chain)
end the series, never the run."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sdimage_read as sdr  # noqa: E402

SINGLE = ["perf.log", "ptrace.log", "players.ini", "vramio.log", "usbpad.log", "padtrace.csv", "tty.log",
          "atrace.log", "xfb.bin", "pcring.log", "vram.bin"]
SERIES = [("vtl", 64, 1), ("vsig", 64, 1), ("frm", 64, 1), ("cov", 64, 3), ("aq", 64, 1), ("xfb", 99, 1),
          ("hprof", 16, 1), ("vram", 64, 1)]


def main():
    if len(sys.argv) < 3:
        sys.exit("usage: sdimage_collect.py IMAGE OUTDIR")
    img, out = sys.argv[1], sys.argv[2]
    got = []
    with open(img, "rb") as f:
        g = sdr.read_bpb(f)

        def listing(first):
            d = {}
            for short, long, attr, fc, size in sdr.entries(sdr.read_chain(f, g, first)):
                for n in {short.lower(), long.lower()} - {""}:
                    d[n] = (attr, fc, size)
            return d

        top = listing(g["root"]).get("wiistation")
        if top is None or not top[0] & 0x10:
            return
        ws = listing(top[1])
        # the play build (PERF_PLAY) writes perf_prof's files in debuglogs/ (WS_DEBUG_DIR, src/wii/ws_paths.h):
        # a file not at the root is looked for there, under the same name
        dl = ws.get("debuglogs")
        dbg = listing(dl[1]) if dl is not None and dl[0] & 0x10 else {}

        def file_(name, dest=None):
            e = ws.get(name.lower())
            if e is None or e[0] & 0x10:
                e = dbg.get(name.lower())
            if e is None or e[0] & 0x10:
                return False
            attr, first, size = e
            data = sdr.read_chain(f, g, first)[:size]
            with open(os.path.join(out, dest or name), "wb") as o:
                o.write(data)
            got.append(dest or name)
            return True

        def tree(path, dest):
            d, e = ws, None
            for p in path.split("/"):
                e = d.get(p.lower())
                if e is None or not e[0] & 0x10:
                    return False
                d = listing(e[1])
            sdr.extract_tree(f, g, e[1], "", os.path.join(out, dest))
            got.append(dest)
            return True

        os.makedirs(out, exist_ok=True)
        for name in SINGLE:
            file_(name)
        # the nested folders: wiistation/achievements/shots (the unlock pictures), wiistation/screenshots
        sys.stderr = open(os.devnull, "w")   # extract_tree reports each file on stderr
        try:
            tree("achievements/shots", "shots")
            tree("screenshots", "screenshots")
        finally:
            sys.stderr = sys.__stderr__
        for prefix, top, tolerate in SERIES:
            miss = 0
            for i in range(1, top + 1):
                name = f"{prefix}_{i:02d}.bin"
                if file_(name):
                    miss = 0
                else:
                    miss += 1
                    if miss >= tolerate:
                        break
    for g_ in got:
        print(g_)


if __name__ == "__main__":
    main()
