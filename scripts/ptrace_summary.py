#!/usr/bin/env python3
"""ptrace_summary.py PTRACE.LOG [--big AREA] [--show N]
Compact per-frame summary of a primitive-trace episode written by the debug
build (sd:/wiistation/ptrace.log). For every present in the episode: entry
count, semi-transparent count, the first command bytes in order, every
primitive larger than --big (default 20000 PSX pixels^2) with its position
in the frame, and the first --show semi-transparent primitives.
Legend: cmd 02 fill, E3/E4 draw area, E5 draw offset, F5 display address,
F6/F7 display range, F8 display mode; flags S semi-transparent, T textured,
Q quad, G gouraud. EA/EB a screen re-upload from PSX VRAM (asked for /
reached the EFB) and EC a present: the two ways already-drawn EFB content
goes away again. CA is a fill's verdict (flags: bit 0 = the next frame's clear,
bits 1-2 = reach of the buffer the EFB draws: 0 misses, 1 part, 2 covers; col =
display y | drawn buffer y << 12)."""
import os
import sys, re

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cliutil import need, parse_opts, req_file, req_int  # noqa: E402

MAPPING = {"S": "previous", "T": "unknown", "-": "current"}
CAPTURE = {3: "captured-back-buffer", 2: "captured-pending", 1: "captured-live", 4: "queued", 5: "queued",
           0: "none", -1: "readback-off", -2: "efb-not-capturable", -3: "not-dirty", -4: "capture-rejected",
           -5: "previous:no-capture", -6: "unknown-mapping", -7: "pending-rejected", -8: "no-source"}
GATE = ["pendingPresented", "contaminated", "mixed", "untracked", "prevSnap", "liveSnap",
        "mapValid", "contentValid", "contentDirty", "asyncInFlight"]
READ_RX = re.compile(r"pt: \+(\d+) cmd=c([123]) (\S)(\S)\S\S abr=(\d+) col=([0-9a-f]{6}) "
                     r"\((-?\d+),(-?\d+)\)-\((-?\d+),(-?\d+)\)")

def decode_reads(lines):
    """One line per GP0 C0 read: pairs the C1 (outcome), C2 (state bits, tile counts) and
    C3 (post-merge hash / non-black words) entries written by the debug build's read path."""
    out, cur = [], None
    for l in lines:
        m = READ_RX.match(l)
        if not m:
            continue
        fr, kind, f0, f1, abr, col, x0, y0, x1, y1 = m.groups()
        if kind == "1":
            mapping = "previous" if f0 == "S" else ("unknown" if f1 == "T" else "current")
            cap = int(abr) - 8
            cur = [f"+{fr} ({x0},{y0})-({x1},{y1}) | {mapping} {CAPTURE.get(cap, cap)} merged={int(col, 16)}"]
            out.append(cur)
        elif kind == "2" and cur is not None:
            bits = int(col, 16)
            cur.append("| " + ",".join(n for i, n in enumerate(GATE) if bits & (1 << i)) +
                       f" map={x0}/prev={y0} prevTiles={x1} liveTiles={y1}")
        elif kind == "3" and cur is not None:
            cur.append(f"| hash={col} nonblack={x1} of {y1}")
    return [" ".join(r) for r in out]

def main():
    need(sys.argv, 2, "ptrace_summary.py PTRACELog [--big N] [--show N]")
    args, opts = parse_opts(sys.argv, valued=('--big', '--show'))
    if len(args) != 1:
        sys.exit("need exactly one ptrace.log")
    path = req_file(args[0], 'ptrace.log')
    big = req_int(opts.get('--big', 20000), '--big')
    show = req_int(opts.get('--show', 12), '--show')
    lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    hdr = [l for l in lines if l.startswith("ptrace:")]
    print(hdr[-1][:160] if hdr else "no ptrace header")
    frames = {}
    for l in lines:
        m = re.match(r"pt: \+(\d+) cmd=([0-9a-f]{2}) (\S{4}) abr=(\d) col=([0-9a-f]{6}) \((-?\d+),(-?\d+)\)-\((-?\d+),(-?\d+)\)", l)
        if m: frames.setdefault(int(m.group(1)), []).append(m.groups())
    reads = decode_reads(lines)
    if reads:
        print("\nVRAM->CPU reads (debug readback probes): rect | mapping capture merged | state bits | psxVuw after merge")
        for r in reads:
            print("  " + r)
    for fr in sorted(frames):
        ps = frames[fr]
        semi = [(i, p) for i, p in enumerate(ps) if p[2][0] == "S"]
        bigs = [(i, p) for i, p in enumerate(ps) if (int(p[7]) - int(p[5])) * (int(p[8]) - int(p[6])) > big]
        ctl = [(i, p) for i, p in enumerate(ps)
               if p[1] in ("02", "e3", "e4", "e5", "f5", "f6", "f7", "f8", "ea", "eb", "ec")]
        print(f"\nframe +{fr}: {len(ps)} entries, {len(semi)} semi, first cmds: {' '.join(p[1] for p in ps[:8])}")
        for i, p in ctl:
            if p[1] in ("ea", "eb"):
                what = "asked for" if p[1] == "ea" else "REACHED THE EFB"
                src = "previous" if p[2][0] == "S" else "current"
                rgb = " rgb24" if p[2][1] == "T" else ""
                print(f"  [{i:4d}] re-upload from PSX VRAM {what}:"
                      f" ({p[5]},{p[6]})-({p[7]},{p[8]}) {src}-buffer{rgb}"
                      f" map={int(p[4], 16)}")
            elif p[1] == "ec":
                f = p[2]
                st = [n for n, c in zip(("clear", "submitted", "uploadedScreen", "needFlip"),
                                        f) if c != "-"]
                print(f"  [{i:4d}] PRESENT {' '.join(st) or '(kept the EFB)'}"
                      f" drawn={p[3]} vblank={int(p[4], 16)}"
                      f" display ({p[5]},{p[6]}) -> ({p[7]},{p[8]})")
            else:
                print(f"  [{i:4d}] ctl cmd={p[1]} col={p[4]} ({p[5]},{p[6]})-({p[7]},{p[8]})")
        for i, p in bigs: print(f"  [{i:4d}] BIG cmd={p[1]} {p[2]} abr={p[3]} col={p[4]} ({p[5]},{p[6]})-({p[7]},{p[8]})")
        for i, p in semi[:show]: print(f"  [{i:4d}] S   cmd={p[1]} {p[2]} abr={p[3]} col={p[4]} ({p[5]},{p[6]})-({p[7]},{p[8]})")
        if len(semi) > show: print(f"  ... {len(semi) - show} more semi-transparent")

if __name__ == "__main__":
    main()
