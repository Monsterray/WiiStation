"""ps1tests_gpu_check.py [BASE] RUN [--png DIR] [--detail] -- PASS/FAIL per ps1-tests GPU test and renderer.

RUN is a chain run of scripts/chains/ps1tests_gpu.txt (or any chain of ps1t_* GPU tests).
Each chained game is matched to its real-PS1 result in $PS1_TESTS/bin/gpu/<test>/ (PS1_TESTS: the ps1-tests folder, no default):
  psx.log  console text: every line must be in the game's part of RUN/tty.log (matched in
           order: the k-th "gpu/<test>" banner is the k-th chain entry of that test).
           bandwidth prints timings: a line passes when its hblank count is within 10%.
  vram.png VRAM at the end: RUN/vram_NN.bin (the chain's end-of-game dump) must have the same
           15-bit colour in every pixel (bit 15 is not in the picture); BOX limits a test whose
           picture holds VRAM the test never drew. Use ChainDump=1 on the chain lines.
A column is one renderer and setting set (the chain line's set=, e.g. gpuPlugin=0,GpuSoftMode=0).
--png DIR writes DIR/<test>_<column>.png with differing pixels in magenta; --detail prints
the failing lines and the bounding box of differing pixels.

The pass rule: only the soft plugins in Accurate pass the picture tests, the faster renderers are known to fail most of
them (Docs/plans/ACCURACY.md, GPU). With BASE, an earlier run of the same chain, RUN passes when no test has more wrong
lines or pixels than in BASE; without BASE, only when every test passes. The last line is RESULT and the exit code
follows it:
  0 pass   1 a test is worse than in BASE (without BASE: fails)   2 usage
  4 not judged: PS1_TESTS is not set, the chain did not end, or a test has no log, no VRAM dump, no real-PS1 result or
    no entry in BASE
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from chain_table import END  # noqa: E402
from cliutil import parse_opts  # noqa: E402
import tools  # noqa: E402

PS1_TESTS = tools.get("PS1_TESTS", False) or ""
REF = os.path.join(PS1_TESTS, "bin", "gpu")
# Where a reference picture holds pixels the test never draws (VRAM the real console had
# before the test ran), only the test's own area is compared: (x0, y0, x1, y1), end excluded.
BOX = {"transparency": (0, 0, 320, 240)}
# Pixels whose colour the test leaves undefined: gpu/lines sets RGB2 twice and never RGB3 of
# its LINE_G4 polylines, so the last segment (the diagonal back to the start, (x, y) to
# (x + 32, y + 32)) fades to whatever was on the PS1's stack. (x, y, length) per diagonal.
DIAG = {"lines": [(150, 140, 33), (210, 140, 33)]}
W, H = 1024, 512


def text_lines(path):
    """the lines of a log; none when there is no such file"""
    if not os.path.isfile(path):
        return []
    with open(path, errors="replace") as f:
        return f.readlines()


def entries(run):
    """([(number, settings, test)] of the games that ended, how many the chain has); ([], 0) with no log"""
    out, total = [], 0
    path = os.path.join(run, "perf.log")
    for line in text_lines(path):
        m = END.match(line.rstrip("\r\n"))
        if m:
            out.append((int(m["n"]), m["set"] or "-", m["rom"].removesuffix(".exe")))
            total = int(m["total"])
    return out, total


def tty_sections(run, tests):
    """{test: [lines of the 1st run, of the 2nd, ...]} cut at each "gpu/<test>" banner"""
    p = os.path.join(run, "tty.log")
    lines = [l.rstrip() for l in text_lines(p)]
    secs, cur = {}, None
    for l in lines:
        m = re.fullmatch(r"gpu/(\S+)", l.strip())
        if m and m.group(1) in tests:
            cur = []
            secs.setdefault(m.group(1), []).append(cur)
        elif cur is not None and l.strip():
            cur.append(l.strip())
    return secs


def check_log(test, got):
    """(the table's text, wrong lines or None when there is nothing to judge, the lines for --detail)"""
    want = [l.strip() for l in text_lines(os.path.join(REF, test, "psx.log"))]
    want = [l for l in want if l and not l.startswith("gpu/")]
    if got is None:
        return "NO LOG", None, []
    bad = []
    if test == "bandwidth":
        hb = {}
        for l in got:
            m = re.match(r"(.*?)\s+dT:.*hblanks:\s*(\d+)", l)
            if m:
                hb[m.group(1).strip()] = int(m.group(2))
        for l in want:
            m = re.match(r"(.*?)\s+dT:.*hblanks:\s*(\d+)", l)
            if not m:
                continue
            k, ref = m.group(1).strip(), int(m.group(2))
            g = hb.get(k)
            if g is None or abs(g - ref) > ref // 10:
                bad.append(f"{k}: PS1 {ref} hblanks, emu {g}")
    else:
        for l in want:
            if l.rstrip(".") not in [g.rstrip(".") for g in got]:
                bad.append(f"PS1: {l}")
    return ("PASS" if not bad else f"FAIL {len(bad)}/{len(want)}"), len(bad), bad


def check_vram(test, path, png):
    """as check_log, in pixels"""
    x0, y0, x1, y1 = BOX.get(test, (0, 0, W, H))
    skip = {(dx + i, dy + i) for dx, dy, n in DIAG.get(test, []) for i in range(n)}
    if not os.path.isfile(path) or os.path.getsize(path) < W * H * 2:
        return "NO VRAM", None, []
    from PIL import Image
    with open(path, "rb") as f:
        px = struct.unpack(f"<{W * H}H", f.read(W * H * 2))
    with Image.open(os.path.join(REF, test, "vram.png")) as im:
        ref = im.convert("RGB").load()
    bad, box = 0, [W, H, -1, -1]
    out = Image.new("RGB", (W, H)) if png else None
    op = out.load() if png else None
    for y in range(H):
        for x in range(W):
            p = px[y * W + x]
            g = ((p & 31) << 3, ((p >> 5) & 31) << 3, ((p >> 10) & 31) << 3)
            r = ref[x, y]
            diff = g != (r[0] & 0xF8, r[1] & 0xF8, r[2] & 0xF8) and x0 <= x < x1 and y0 <= y < y1 and (x, y) not in skip
            if diff:
                bad += 1
                box = [min(box[0], x), min(box[1], y), max(box[2], x), max(box[3], y)]
            if png:
                op[x, y] = (255, 0, 255) if diff else g
    if png:
        out.save(png)
    return ("PASS" if not bad else f"FAIL {bad}px"), bad, ([f"box {box[0]},{box[1]}-{box[2]},{box[3]}"] if bad else [])


def judge(run, ents, png=None):
    """{(test, column): what check_log or check_vram says} for each chained game"""
    secs = tty_sections(run, {t for _, _, t in ents})
    seen, out = {}, {}
    for i, sets, test in ents:
        k = seen.get(test, 0)
        seen[test] = k + 1
        col = ",".join(k for k in sets.split(",") if not k.startswith("ChainDump=")) or "-"
        if os.path.isfile(os.path.join(REF, test, "psx.log")):
            lines = secs.get(test, [])
            out[test, col] = check_log(test, lines[k] if k < len(lines) else None)
        elif os.path.isfile(os.path.join(REF, test, "vram.png")):
            out[test, col] = check_vram(test, os.path.join(run, f"vram_{i:02d}.bin"),
                                        png and os.path.join(png, f"{test}_{col.replace(',', '_').replace('=', '')}.png"))
        else:
            out[test, col] = "NO REF", None, []
    return out


def not_run(why):
    print(f"RESULT: NOT RUN: {why}")
    return 4


def main():
    pos, opts = parse_opts(sys.argv, valued=("--png",), bools=("--detail", "-h", "--help"))
    if len(pos) not in (1, 2) or "-h" in opts or "--help" in opts:
        print(__doc__.strip())
        return 2
    if not PS1_TESTS:
        return not_run("PS1_TESTS is not set (the ps1-tests folder with bin/gpu)")
    png = opts.get("--png")
    if png:
        os.makedirs(png, exist_ok=True)
    judged, gaps = [], []
    for run in pos:   # the run under test is the last one
        ents, total = entries(run)
        if not ents:
            return not_run(f"{run}: no '=== chain N/M end' line in perf.log")
        if len(ents) < total:
            gaps.append(f"{run}: only {len(ents)} of the chain's {total} games ended")
        judged.append(judge(run, ents, png if run is pos[-1] else None))
    got, base = judged[-1], judged[0] if len(pos) == 2 else None
    cols = list(dict.fromkeys(c for _, c in got))
    rows, details, worse = {}, [], []
    for (test, col), (res, bad, why) in got.items():
        rows.setdefault(test, {})[col] = res
        details += [f"  {test} [{col}] {w}" for w in why]
        ref_res, ref_bad = base.get((test, col), ("no entry", None, []))[:2] if base else ("PASS", 0)
        if bad is None or ref_bad is None:
            gaps.append(f"{test} [{col}]: " + (res if bad is None else f"base {ref_res}"))
        elif bad > ref_bad:
            worse.append(f"{test} [{col}]: {res}" + (f", base {ref_res}" if base else ""))
    tw = max(len(t) for t in rows) + 2
    cw = [max(len(c), 12) + 2 for c in cols]
    print("test".ljust(tw) + "".join(c.ljust(w) for c, w in zip(cols, cw)))
    for t in rows:
        print(t.ljust(tw) + "".join(rows[t].get(c, "-").ljust(w) for c, w in zip(cols, cw)))
    passed = {c: sum(1 for t in rows if rows[t].get(c) == "PASS") for c in cols}
    print("passed".ljust(tw) + "".join(f"{passed[c]}/{sum(1 for t in rows if c in rows[t])}".ljust(w) for c, w in zip(cols, cw)))
    if opts.get("--detail") and details:
        print("\n".join(details))
    for line in worse + gaps:
        print("  " + line)
    if worse:
        print(f"RESULT: FAIL: {len(worse)} of {len(got)} " + ("worse than in the base" if base else "fail (no base given)"))
        return 1
    if gaps:
        return not_run(f"{len(gaps)} gaps, listed above")
    print(f"RESULT: PASS: {len(got)} " + ("no worse than in the base" if base else "as on the PS1"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
