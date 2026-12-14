"""abcmp.py RUN_A RUN_B [--json] [--skip-out] [--frames] [--quiet] [--verdict]
abcmp.py --complete RUN       exit 0 when every chain game of RUN has an end state and a full vsig, else 3
abcmp.py --complete --cov RUN the same for a run on a cov build: end state, vblank count (vtl_NN.bin header), the full
                              per-vblank record (VSG5 + frm_NN.bin, the cov preset records them) and a readable cov_NN.bin per game
abcmp.py --ngames RUN   the number of games of the run's chain (wsx.sh abcheck quick wording)
abcmp.py --refcheck REF RUN   does the coverage reference REF (a store's bins/ folder: chain.txt, perf.log state lines, vsig_NN.bin,
                              settings.cfg, dolphin-options.txt, autoinput.txt, frm_NN.bin) stand for the gate run RUN? Prints "ok" (exit 0) or
                              why not (exit 1): same run settings byte for byte, and an equal per-vblank record in every vblank of
                              every game. Wall-clock-dependent host code (frame pacing) is not in the record (Docs/testing/TEST_METHOD_DESIGN.md, "Limits").

--verdict prints one line (SAME / DIFFER first game, vblank and hash / INCOMPLETE) for wsx.sh abcheck.
--preset prints "ok" when every game of both runs has the full per-vblank record (VSG5: ram, cycle, pc, cd, cdn, jitb,
cleans, ramf, vram, spu, out, drv, frm; build preset "gate") AND frm_NN.bin (FRM2: every picture the guest issued) AND the picture and
the driver output are really in it, else why not (a light build records no VRAM/SPU/output hash per vblank; a VSG3/VSG4 record is older
than VSG5: "picture not in the record"; a run whose dolphin-options.txt lacks Graphics.Hacks.XFBToTextureEnable=False, wsx.sh --env
XFB_RAM=1, or whose frame hashes are constant: "picture not in the record"; a constant drv: "driver output not in the record"; a
settings.cfg whose last FPS line is not 0 (wsx.sh --set FPS=0): "overlay on: the picture holds host speed").
SAME on any of them cannot be PROVEN; wsx.sh abcheck needs "ok" for RESULT: PROVEN.

Compares two finished chain runs (.runs/NAME) on everything the guest side decided, and says for
each game where the two first part. Used by `wsx.sh abcheck`. A is the base, B the new build.

Per game it compares:
  state:  the end-of-game fingerprint in perf.log: guest RAM hash, VRAM hash, pc, cycle,
          SPU mixer hash (spu_hash), resampled output hash (out_hash). tb/limit lines are host
          time and are never compared.
  vsig:   vsig_NN.bin per vblank: the FIRST vblank where each part differs, and which part parted
          first. VSG2 files hold ram (every 8th word), cycle, pc, cd, cdn, jitb, cleans; VSG3 files
          (build preset "gate") add ramf (every word), vram, spu, out; VSG4 added xfb, the front XFB sampled
          by VI phase (host timed: never PROVEN); VSG5 has drv (a hash of what the audio driver stored) and
          frm (frames issued so far) instead. VSG6 is VSG2 plus ramw, a hash of every RAM word (src/wii/vsig_hash.h);
          VSG7 (non-gate builds since 2026-12-13) adds vbl, the record's vblank: preset light records every 60th
          vblank only, and then a difference is "between vblank A and B" (same at A, differs at B). Only fields
          both runs have are compared, by name, and only on the vblanks both have.
  frames: frm_NN.bin (FRM2) per game: the sequence of pictures the guest issued (a copy to the XFB, hashed
          once it completed; needs Dolphin's XFB copies in RAM, --env XFB_RAM=1, and --set FPS=0): the count,
          then the first differing frame (game, seq, issue vblank, and which of hash/cfg/kind/vbl).
  fp:     statefp / statecheck lines.
  pngs:   per-frame SHA-1 of the dumped PNGs (--frames, needs frame dumps in both runs).

The games expected are the chain's (chain.txt of each run, which must be the same chain): a game that did
not finish in one of the runs (no state: line, no per-vblank file, or fewer vblanks than the chain asked
for) is INCOMPLETE, also when BOTH runs miss it: a cut-off run is not a difference and not a match, and
SAME means all N chain games finished in both. A run without a readable chain.txt is INCOMPLETE too. Exit codes:
0 identical on every game, 1 a real difference, 2 no comparison (wrong usage, or an unexpected error in this tool: the
text "NO COMPARISON (tool error: ...)" is printed and is never a verdict), 3 incomplete (and no real
difference found in what did finish). A real difference always wins over incomplete.
"""
import hashlib
import json
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chainfile  # noqa: E402

# ---- THE BINARY LAYOUT of the record (the one place to adjust when src/wii/perf_prof.c changes; vsig_cmp.py imports it) ----
# vsig_NN.bin: big-endian u32 magic, u32 n, then n rows of K u32 (one row per emulated vblank), K by magic:
BASE = ["ram", "cycle", "pc", "cd", "cdn", "jitb", "cleans", "ramf", "vram", "spu", "out"]   # VSG1 has the first 3, VSG2 the first 7, VSG3 all 11
VSG_FORMATS = {   # magic -> (name, fields)
    0x56534731: ("VSG1", BASE[:3]), 0x56534732: ("VSG2", BASE[:7]), 0x56534733: ("VSG3", BASE),
    0x56534734: ("VSG4", BASE + ["xfb"]),          # + a hash of the front XFB at the vblank (sampled by VI phase: host timed, never PROVEN)
    0x56534735: ("VSG5", BASE + ["drv", "frm"]),   # + drv: hash of what the audio driver stored; frm: frames issued so far
    0x56534736: ("VSG6", BASE[:7] + ["ramw"]),     # VSG2 + ramw, every RAM word (src/wii/vsig_hash.h; not ramf's FNV)
    # VSG6 + vbl: the record's vblank (1-based). Non-gate builds; preset light takes every 60th vblank only (PERF_PROF_VSIG_EVERY),
    # so two runs are compared on the vblanks both have (vsig_vbls). Every older format has a record per vblank.
    0x56534737: ("VSG7", BASE[:7] + ["ramw", "vbl"]),
}
VSG_CUR = 0x56534735
# frm_NN.bin (FRM2): u32 magic, u32 n (stored), u32 issued (total), then n entries of FRM_FIELDS (u32 each): one per picture the guest issued (a copy to the XFB)
FRM_MAGIC = 0x46524d32
FRM_FIELDS = ["seq", "vbl", "hash", "cfg", "kind"]   # seq: frame number, vbl: emulated vblank it was issued at, hash: the XFB copy,
FRM_TIMEOUT = 0xBAD0F00D   # the hash of a frame whose copy never completed (the C side gave up after 3 s): no picture
FEED_KIND = 3   # kind of a marker record (hash FRM_TIMEOUT) the C side adds when an output driver's ring stayed full for 3 s (perf_feed_stall): not a frame
FRM_KIND = {0: "OpenGX copy", 1: "soft copy", 2: "mode-change black frame", FEED_KIND: "audio feed timeout marker"}   # cfg: hash of the display setup, kind: how it was issued
# a field that the two runs' formats share is compared by name; the order here breaks ties when two fields differ at the same vblank
FIELDS3 = BASE[:1] + ["ramw"] + BASE[1:] + ["xfb", "drv", "frm"]
FULL = len(VSG_FORMATS[VSG_CUR][1])   # the full per-vblank record: VSG5
# which part of the system a field points at
WHAT = {"cd": "CD reads", "cdn": "CD reads", "jitb": "JIT", "cleans": "JIT", "cycle": "timing/cycles",
        "pc": "CPU flow", "ram": "guest RAM", "ramw": "guest RAM", "ramf": "guest RAM", "vram": "GPU/VRAM", "spu": "SPU mixer",
        "out": "audio output", "xfb": "picture on the TV (VI phase)", "drv": "audio driver output",
        "frm": "frames issued", "frames": "picture on the TV (frame sequence)"}
VSG_FIELDS = {len(f): f for _, f in VSG_FORMATS.values()}   # row width -> field names (widths are distinct)
DRV_COL = VSG_FIELDS[FULL].index("drv")
FRM_COL = VSG_FIELDS[FULL].index("frm")
FRM_CAP = 65536   # FRM_MAX in src/wii/perf_prof.c: frames stored per game


def load_vsig(path):
    if not os.path.exists(path):
        return None
    d = open(path, "rb").read()
    if len(d) < 8:
        return None
    magic, n = struct.unpack(">2I", d[:8])
    if magic not in VSG_FORMATS:
        return None
    k = len(VSG_FORMATS[magic][1])
    n = min(n, (len(d) - 8) // (4 * k))
    return [struct.unpack(f">{k}I", d[8 + 4 * k * i:8 + 4 * k * (i + 1)]) for i in range(n)]


def vsig_vbls(rows, fields=None):
    """the 1-based vblank of each vsig record: the vbl field (VSG7, which may hold only every Nth vblank), else the record's
    position (every older format has one record per vblank). fields: the format's field names (else taken from the row width)."""
    if fields is None:
        fields = VSG_FIELDS.get(len(rows[0]), []) if rows else []
    if "vbl" in fields:
        j = fields.index("vbl")
        return [r[j] for r in rows]
    return list(range(1, len(rows) + 1))


def vsig_step(vbls):
    """vblanks between two records (1 = every vblank; preset light: 60)"""
    return vbls[1] - vbls[0] if len(vbls) > 1 else (vbls[0] if vbls else 1)


def vsig_first(fa, ra, fb, rb, fields):
    """compare two vsig records (field names, rows) on the vblanks both have: (first, prev, common) where first maps each of
    `fields` that differs to the first common vblank where it does, prev is the last common vblank before the earliest of
    those (0 if none: the guests may have parted anywhere after it), common the number of common vblanks"""
    ia = {v: i for i, v in enumerate(vsig_vbls(ra, fa))}
    ib = {v: i for i, v in enumerate(vsig_vbls(rb, fb))}
    common = sorted(set(ia) & set(ib))
    first = {}
    for f in fields:
        ja, jb = fa.index(f), fb.index(f)
        d = next((v for v in common if ra[ia[v]][ja] != rb[ib[v]][jb]), None)
        if d is not None:
            first[f] = d
    prev = 0
    if first:
        e = min(first.values())
        prev = max((v for v in common if v < e), default=0)
    return first, prev, len(common)


def vblank_text(first, prev):
    """"at vblank F" when the record before F was the vblank before it, else "between vblank P and F" (sparse records: the
    guests were the same at P and differ at F)"""
    return "at vblank %d" % first if first - prev <= 1 else "between vblank %d and %d" % (prev, first)


def load_frm(path):
    """frm_NN.bin: the list of frames (tuples in FRM_FIELDS order), or None when missing, too short, not FRM2, or shorter than its
    header says (a truncated file)"""
    if not os.path.exists(path):
        return None
    d = open(path, "rb").read()
    if len(d) < 12:
        return None
    magic, n, _issued = struct.unpack(">3I", d[:12])
    if magic != FRM_MAGIC:
        return None
    k = len(FRM_FIELDS)
    if n > (len(d) - 12) // (4 * k):   # the header counts more frames than the file holds: a cut-off file is no record, never a shorter one
        return None
    return [struct.unpack(f">{k}I", d[12 + 4 * k * i:12 + 4 * k * (i + 1)]) for i in range(n)]


def frm_issued(path):
    """frm_NN.bin header word 3: the presents the guest issued in the game (can exceed the stored count at the C side's cap), None when
    the file is missing, too short or not FRM2"""
    try:
        d = open(path, "rb").read(12)
    except OSError:
        return None
    if len(d) < 12:
        return None
    magic, _n, issued = struct.unpack(">3I", d)
    return issued if magic == FRM_MAGIC else None


def frm_path(run, g):
    return os.path.join(run, "frm_%02d.bin" % g)


def frm_diff(fa, fb):
    """the first difference of two frame sequences: None when equal, else {"seq", "vbl", "parts"}: the frame number and issue vblank
    (A's) and which of vbl/hash/cfg/kind differ, or parts ["count"] when one sequence is a prefix of the other"""
    n = min(len(fa), len(fb))
    for i in range(n):
        if fa[i] != fb[i]:
            parts = [FRM_FIELDS[j] for j in range(1, len(FRM_FIELDS)) if fa[i][j] != fb[i][j]]
            if fa[i][0] != fb[i][0] and not parts:
                parts = ["seq"]
            return {"seq": fa[i][0], "vbl": fa[i][1], "parts": parts or ["seq"]}
    if len(fa) != len(fb):
        e = (fa if len(fa) > n else fb)[n]   # the first frame only one run issued
        return {"seq": e[0], "vbl": e[1], "parts": ["count"]}
    return None


def parse_states(perf):
    """game -> dict of the state: fields (host-time fields dropped)."""
    out = {}
    if not os.path.exists(perf):
        return out
    for line in open(perf, errors="replace"):
        if line.startswith("state: game="):
            m = re.match(r"state: game=(\d+)(?: (.*))?$", line.strip())
            if not m:   # a line cut off inside the game number: it says nothing
                continue
            g = int(m.group(1))
            for kv in (m.group(2) or "").split():
                if "=" in kv:
                    k, v = kv.split("=", 1)
                    if k in ("tb", "limit_drop_tb", "now", "due"):
                        continue
                    out.setdefault(g, {})[k] = v
    return out


def parse_fp(perf):
    out = []
    if not os.path.exists(perf):
        return out
    for line in open(perf, errors="replace"):
        if line.startswith("statefp:") or line.startswith("statecheck:"):
            out.append(line.strip())
    return out


def chain_games(run):
    """vblank limit per game from the run's chain.txt (None when unreadable)."""
    p = os.path.join(run, "chain.txt")
    if not os.path.exists(p):
        return None
    return [g.vblanks for g in chainfile.parse(p)]


def frame_hashes(run):
    d = os.path.join(run, "frames")
    if not os.path.isdir(d):
        return None
    names = sorted(os.listdir(d), key=lambda s: int(re.sub(r"\D", "", s) or 0))
    return [hashlib.sha1(open(os.path.join(d, n), "rb").read()).hexdigest() for n in names if n.endswith(".png")]


def game_names(run):
    """game number -> 'folder/file' from the run's chain.txt."""
    p = os.path.join(run, "chain.txt")
    if not os.path.exists(p):
        return {}
    return {g.n: g.name for g in chainfile.parse(p)}


VSIG_NAME = {len(f): n for n, f in VSG_FORMATS.values()}


def verdict_line(res, run_a):
    """One line: SAME, DIFFER (first game, vblank, part) or INCOMPLETE. Used by `wsx.sh abcheck`."""
    return verdict_core(res, run_a) + format_note(res)


def format_note(res):
    """" [...]" when the two DOLs have different presets (VSG2 vs VSG3 vsig files), else "". Only the fields both have are compared."""
    fm = sorted({r["vsig_formats"] for r in res["games"].values() if r.get("vsig_formats") and r["vsig_formats"][0] != r["vsig_formats"][1]})
    if not fm:
        return ""
    a, b = fm[0]
    return " [the two DOLs record different per-vblank fields (A %s, B %s): only the %d fields both have were compared]" % (
        VSIG_NAME.get(a, a), VSIG_NAME.get(b, b), len(set(VSG_FIELDS[a]) & set(VSG_FIELDS[b]) - {"vbl"}))


XFB_OPT = re.compile(r"^Graphics\.Hacks\.XFBToTextureEnable=(\S*)$")


def xfb_ram_problem(run):
    """None when the run's dolphin-options.txt (one -C or option per line, what dolphin_run.sh passed to Dolphin) shows that Dolphin
    copied the XFB to guest RAM (Graphics.Hacks.XFBToTextureEnable=False, wsx.sh --env XFB_RAM=1; the LAST such option counts), else why
    the run's picture hash is worth nothing: without it the XFB copies stay on the host GPU and the guest hashes a constant."""
    p = os.path.join(run, "dolphin-options.txt")
    if not os.path.exists(p):
        return "%s has no dolphin-options.txt (cannot tell whether Dolphin copied the XFB to RAM)" % run
    last = None
    for line in open(p, errors="replace"):
        m = XFB_OPT.match(line.strip())
        if m:
            last = m.group(1)
    if last is None or last.lower() != "false":
        return "%s ran without XFB copies to RAM (dolphin-options.txt has no Graphics.Hacks.XFBToTextureEnable=False; run the chain with --env XFB_RAM=1)" % run
    return None


FPS_LINE = re.compile(r"^\s*FPS\s*=\s*(\S*)\s*$")


def fps_problem(run):
    """None when the run's settings.cfg (what dolphin_run.sh staged; later lines override earlier ones: wsx.sh writes FPS = 1, then --set
    FPS=0) has FPS = 0 as its LAST FPS line, else why the picture is not reproducible: with the overlay on, the FPS digits hold host speed."""
    p = os.path.join(run, "settings.cfg")
    if not os.path.exists(p):
        return "%s has no settings.cfg (cannot tell whether the FPS overlay was off)" % run
    last = None
    for line in open(p, errors="replace"):
        m = FPS_LINE.match(line)
        if m:
            last = m.group(1)
    if last is None:
        return "%s: settings.cfg has no FPS line (cannot tell whether the FPS overlay was off; run the chain with --set FPS=0)" % run
    if last != "0":
        return "%s ran with FPS = %s (run the chain with --set FPS=0)" % (run, last)
    return None


def preset_problem(res):
    """None when every game of both runs has the full per-vblank record (VSG5 + frm_NN.bin FRM2) and the picture and the driver output are
    really in it, else the reason PROVEN is out of reach. The vram/spu/out fields exist only from VSG3 (preset gate): without them a change
    that only alters VRAM, SPU or the audio output at a vblank can pass as SAME. The picture is the frame sequence (every XFB copy the
    guest issued, hashed after its copy completed, with the display setup): VSG3 has no picture, VSG4 sampled the front XFB by VI phase
    (host timed): neither is PROVEN. It means something only when Dolphin copied the XFB to RAM (dolphin-options.txt, xfb_ram_problem), the FPS
    overlay was off (fps_problem: its digits hold host speed) and the frames change somewhere in the run (a constant hash is a picture
    that never reached the record). drv (what the audio driver stored) must change too, or no driver output was recorded."""
    fm = {r["vsig_formats"] for r in res["games"].values() if r.get("vsig_formats")}
    if fm == {(FULL, FULL)}:
        sides = [(i, s) for i, s in enumerate(("a", "b")) if res.get(s)]
        for i, side in sides:
            why = xfb_ram_problem(res[side])
            if why:
                return "picture not in the record: " + why
        for i, side in sides:
            why = fps_problem(res[side])
            if why:
                return "overlay on: the picture holds host speed (%s)" % why
        for i, side in sides:
            miss = [g for g, r in res["games"].items() if r.get("frm_counts", (None, None))[i] is None]
            if miss:
                return "picture not in the record: no readable frm_NN.bin (FRM2) for game(s) %s of %s" % (",".join(map(str, miss[:8])), res[side])
        for i, side in sides:
            over = [g for g, r in res["games"].items() if r.get("frm_over", (False, False))[i]]
            if over:
                return ("picture not in the record: game(s) %s of %s issued more frames than the frame file holds (cap of %d a game: "
                        "frames past it are dropped); run a shorter chain or raise FRM_MAX" % (",".join(map(str, over[:8])), res[side], FRM_CAP))
        for i, side in sides:
            feed = sum(r.get("feed_timeouts", (0, 0))[i] for r in res["games"].values())
            if feed:   # audit 10: the gate feed waits for the audio consumer; after 3 s it dropped frames, which depends on host speed
                return ("driver output not in the record: %d audio feed timeout(s) in %s (an output ring stayed full for 3 s and the feed dropped "
                        "frames: host speed is in drv)" % (feed, res[side]))
        for i, side in sides:
            bad = sum(r.get("frm_timeouts", (0, 0))[i] for r in res["games"].values())
            if bad:
                return "picture not in the record: %d frame(s) of %s whose XFB copy never completed (hash %08X)" % (bad, res[side], FRM_TIMEOUT)
        for i, side in sides:
            if not any(r.get("frm_distinct", (0, 0))[i] > 1 for r in res["games"].values()):
                return "picture not in the record: the frame hash never changes in any game of %s (the XFB copies in RAM are not the picture)" % res[side]
        for i, side in sides:
            if not any(r.get("drv_distinct", (0, 0))[i] > 1 for r in res["games"].values()):
                return "driver output not in the record: the drv hash never changes in any game of %s (the audio driver stored nothing)" % res[side]
        return None
    mixed = sorted(f for f in fm if f[0] != f[1])
    if mixed:
        return "the two DOLs record different per-vblank fields (A %s, B %s): the fields only one has were not compared; build both with preset gate" % (
            VSIG_NAME.get(mixed[0][0], mixed[0][0]), VSIG_NAME.get(mixed[0][1], mixed[0][1]))
    if fm and all(f[0] == f[1] and f[0] in (11, 12) for f in fm):
        return ("picture not in the record: record older than VSG5 (%s: %s); rebuild both DOLs with preset gate" % (
            VSIG_NAME[min(f[0] for f in fm)], "no picture hash" if min(f[0] for f in fm) == 11 else "the picture was sampled by VI phase, host timed"))
    return "light build: no per-vblank VRAM/SPU/output/picture hashes; build with preset gate"


def verdict_core(res, run_a):
    names = game_names(run_a)
    if res.get("fatal"):
        return res["fatal"]
    if not res["same"]:
        for g, r in res["games"].items():
            first = r.get("vsig_first")
            ff = r.get("frm_first")
            if first or ff:
                # the earliest vblank wins; at the same vblank a per-vblank field before the frame sequence
                cand = [(v, FIELDS3.index(k), k) for k, v in (first or {}).items()]
                if ff:
                    cand.append((ff["vbl"], len(FIELDS3), "frames"))
                f, _, k = min(cand)
                if k == "frames":
                    what = "count (frame %d is the first one only one run issued)" % ff["seq"] if ff["parts"] == ["count"] else "/".join(ff["parts"])
                    return "DIFFER first at game %d (%s) vblank %d: frames: frame %d differs in %s (%s)" % (
                        g, names.get(g, "?"), f, ff["seq"], what, WHAT["frames"])
                return "DIFFER first at game %d (%s) %s: %s hash (%s)" % (
                    g, names.get(g, "?"), vblank_text(f, r.get("vsig_prev_same", f - 1)).replace("at ", "", 1), k, WHAT[k])
            if r["state_diff"]:
                return "DIFFER game %d (%s) end state only (no per-vblank record): %s" % (
                    g, names.get(g, "?"), ",".join(r["state_diff"]))
        return "DIFFER (frames or fp lines)"
    if res["incomplete"]:
        bad = [str(g) for g, r in res["games"].items() if r.get("incomplete") or r.get("vsig") == "missing"]
        return "INCOMPLETE games %s of %d (no difference in what finished)" % (",".join(bad), res["expected"])
    return "SAME %d games" % len(res["games"])


def game_problem(g, st, lim, v, frm=True):
    """why game g (state dict st, vsig v, the chain's vblank limits lim) is not a finished game, or None. frm: the game's frame list
    (load_frm) when its vsig is VSG5, which must come with a frm_NN.bin; True = not asked (older records have none)."""
    if g > len(lim):
        return f"has a game {g} the chain does not have"
    if not st:
        return "has no end state"
    if v is None:
        return "has no per-vblank record"
    vb = vsig_vbls(v)
    last = vb[-1] if vb else 0
    if lim[g - 1] and last < lim[g - 1] - 3 - (vsig_step(vb) - 1):   # a sparse record (light, VSG7) ends up to a step early
        return f"has {last} of {lim[g - 1]} vblanks"
    if frm is None and v and len(v[0]) == FULL:
        return "has no readable frame file (frm_%02d.bin: missing, not FRM2, or shorter than its header says)" % g
    return None


def run_complete(run):
    """--complete RUN: exit 0 only when every game of the run's own chain has an end state and a full per-vblank
    record (wsx.sh abcheck caches a run only then); prints the games that do not."""
    lim = chain_games(run)
    if not lim:
        print("no readable chain.txt in " + run)
        sys.exit(3)
    st = parse_states(os.path.join(run, "perf.log"))
    bad = [g for g in range(1, len(lim) + 1) if game_problem(g, st.get(g, {}), lim, load_vsig(os.path.join(run, f"vsig_{g:02d}.bin")),
                                                          load_frm(frm_path(run, g)))]
    extra = [g for g in st if g > len(lim)]
    if bad or extra:
        print("incomplete: games %s of %d%s" % (",".join(map(str, bad)) or "-", len(lim), (" (stray games %s)" % extra) if extra else ""))
        sys.exit(3)
    print("complete: %d games" % len(lim))
    sys.exit(0)


def vtl_count(path):
    """vblanks the run drove, from the header of vtl_NN.bin (VTL2: magic, shift, count): every build writes it, also a
    cov build (the end state's own vblank count restarts at a save-state load, so it cannot say). None when unreadable."""
    if not os.path.exists(path):
        return None
    d = open(path, "rb").read(12)
    if len(d) < 12 or struct.unpack(">I", d[:4])[0] != 0x56544c32:
        return None
    return struct.unpack(">I", d[8:12])[0]


def cov_complete(run):
    """--complete --cov RUN: a finished game of a cov run is: an end state, a vtl_NN.bin that counts the chain's vblank limit, a
    vsig_NN.bin with the full per-vblank record (VSG5: the cov preset turns it on, the stored reference is only worth something
    when that record can be compared with the gate run's), and a cov_NN.bin with the COV2 magic (windowed) and a set bit."""
    lim = chain_games(run)
    if not lim:
        print("no readable chain.txt in " + run)
        sys.exit(3)
    st = parse_states(os.path.join(run, "perf.log"))
    why = {}
    for g in range(1, len(lim) + 1):
        s = st.get(g, {})
        if not s:
            why[g] = "no end state"
            continue
        vb = vtl_count(os.path.join(run, "vtl_%02d.bin" % g))
        if vb is None:
            why[g] = "no vtl_%02d.bin" % g
        elif lim[g - 1] and vb < lim[g - 1] - 3:
            why[g] = "%d of %d vblanks" % (vb, lim[g - 1])
        elif not any(len(r) == FULL for r in (load_vsig(os.path.join(run, "vsig_%02d.bin" % g)) or [])[:1]):
            why[g] = "no full per-vblank record (vsig_%02d.bin is not VSG5: the cov build must record it)" % g
        elif load_frm(frm_path(run, g)) is None:
            why[g] = "no frame file (frm_%02d.bin, FRM2: the cov build must record it)" % g
        else:
            p = os.path.join(run, "cov_%02d.bin" % g)
            d = open(p, "rb").read() if os.path.exists(p) else b""
            if len(d) < 16 or struct.unpack(">I", d[:4])[0] != 0x434f5632:
                why[g] = "no cov_%02d.bin (COV2, windowed)" % g
            elif not any(d[12:]):
                why[g] = "cov_%02d.bin has no block set" % g
    extra = [g for g in st if g > len(lim)]
    if why or extra:
        print("incomplete: games %s of %d (%s)%s" % (",".join(map(str, why)) or "-", len(lim), "; ".join("%d: %s" % kv for kv in list(why.items())[:6]),
              (" (stray games %s)" % extra) if extra else ""))
        sys.exit(3)
    print("complete: %d games (cov)" % len(lim))
    sys.exit(0)


RUN_INPUTS = ("settings.cfg", "dolphin-options.txt", "autoinput.txt")   # what dolphin_run.sh staged: every setting the run really used


def refcheck(ref, run):
    """--refcheck REF RUN: does the coverage reference REF (a store's bins/ folder: chain.txt, perf.log with the state lines, vsig_NN.bin per
    game, and the run inputs settings.cfg, dolphin-options.txt, autoinput.txt) stand for the gate run RUN? Yes only when the cov run
    used the same settings and inputs as the gate run (byte for byte) AND its per-vblank guest record (VSG4: RAM, cycle, pc, CD, JIT, full
    RAM, VRAM, SPU, output, picture) is equal to the gate run's in every vblank of every chain game, with the picture really in it (XFB copies
    in RAM). Returns None for yes, else the reason."""
    for f in RUN_INPUTS:
        pa, pb = os.path.join(ref, f), os.path.join(run, f)
        if not os.path.exists(pa):
            return "the coverage reference has no record of its run settings (%s missing): remake it with covbase" % f
        if not os.path.exists(pb):
            return "the gate run has no %s: cannot tell whether the coverage run used the same settings" % f
        if open(pa, "rb").read() != open(pb, "rb").read():
            return "coverage run took other run settings than the gate run (%s differs)" % f
    res = compare(ref, run, set())
    if res.get("fatal"):
        return "coverage reference cannot be compared with the gate run: %s" % res["fatal"]
    v = verdict_core(res, ref)
    if not res["same"]:
        return "coverage run took a different guest path than the gate run: %s" % v
    if res["incomplete"]:
        return "the coverage reference has no complete per-vblank guest record: %s" % v
    pp = preset_problem(res)
    if pp and pp.startswith(("picture not in the record", "overlay on", "driver output not in the record")):
        return "the coverage reference and the gate run have no usable picture or driver record: " + pp
    if pp:
        k = sorted({r.get("vsig_fields") for r in res["games"].values() if r.get("vsig_fields")})
        return ("the coverage run records only part of the per-vblank guest record (compared %s fields of %d, the full record is VSG5 and frm files: RAM, cycle, pc, CD, "
                "JIT, full RAM, VRAM, SPU, output, driver output, frames issued, and the frame sequence): %s" % ("/".join(map(str, k)) or "0", FULL, pp))
    return None


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    flags = {a for a in sys.argv[1:] if a.startswith("--")}
    if "--complete" in flags and "--cov" in flags and len(args) == 1:
        cov_complete(args[0])
    if "--complete" in flags and len(args) == 1:
        run_complete(args[0])
    if "--ngames" in flags and len(args) == 1:   # how many games the run's chain has (0: no readable chain.txt); wsx.sh abcheck's quick wording
        print(len(chain_games(args[0]) or []))
        sys.exit(0)
    if "--refcheck" in flags and len(args) == 2:
        why = refcheck(args[0], args[1])
        print("ok" if why is None else why)
        sys.exit(0 if why is None else 1)
    if len(args) != 2:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    a, b = args
    res = compare(a, b, flags)
    finish(res, a, flags, b)


def compare(a, b, flags):
    """the comparison of two finished chain runs (folders): the result dict; res["fatal"] is set when there is nothing to compare"""
    res = {"a": a, "b": b, "games": {}, "same": True, "incomplete": False}
    sa, sb = parse_states(os.path.join(a, "perf.log")), parse_states(os.path.join(b, "perf.log"))
    lim_a, lim_b = chain_games(a), chain_games(b)
    if lim_a is None or lim_b is None or not lim_a:
        # without the chain nobody knows how many games had to finish: never call that a match
        res.update(same=False, incomplete=True, expected=0, fatal="INCOMPLETE: no readable chain.txt in %s (cannot tell how many games the chain has)" % (
            a if lim_a is None else b))
        return res
    if lim_a != lim_b:
        res.update(same=False, incomplete=True, expected=0, fatal="INCOMPLETE: the two runs are not the same chain (%d vs %d games, or other limits)" % (len(lim_a), len(lim_b)))
        return res
    res["expected"] = len(lim_a)
    games = sorted(set(range(1, len(lim_a) + 1)) | set(sa) | set(sb))   # the chain's games, plus any stray extra
    for g in games:
        r = {}
        x, y = sa.get(g, {}), sb.get(g, {})
        va = load_vsig(os.path.join(a, f"vsig_{g:02d}.bin"))
        vb = load_vsig(os.path.join(b, f"vsig_{g:02d}.bin"))
        fra = load_frm(frm_path(a, g))
        frb = load_frm(frm_path(b, g))
        why = []
        for tag, st, lim, v, fr in (("A", x, lim_a, va, fra), ("B", y, lim_b, vb, frb)):
            w = game_problem(g, st, lim, v, fr)
            if w:
                why.append(f"{tag} {w}")
        if why:
            r["incomplete"] = "; ".join(why)
        diff = {k: (x.get(k), y.get(k)) for k in sorted(set(x) | set(y)) if x.get(k) != y.get(k)} if x and y else {}
        if "--skip-out" in flags:
            diff.pop("out_hash", None)
            diff.pop("out_frames", None)
        r["state_diff"] = diff
        if va and vb:
            wa, wb = len(va[0]) if va[0] else 0, len(vb[0]) if vb[0] else 0
            na, nb = VSG_FIELDS.get(wa, []), VSG_FIELDS.get(wb, [])
            cols = [f for f in FIELDS3 if f in na and f in nb]   # the fields both formats have, by name (never vbl: the key)
            # on the vblanks both records have (a light build records every 60th only, VSG7)
            first, prev, ncommon = vsig_first(na, va, nb, vb, [f for f in cols if not ("--skip-out" in flags and f == "out")])
            r["vsig_vblanks"] = (len(va), len(vb))
            r["vsig_common"] = ncommon
            r["vsig_first"] = first
            r["vsig_first_any"] = min(first.values()) if first else None
            r["vsig_prev_same"] = prev
            r["vsig_fields"] = len(cols)
            r["vsig_formats"] = (wa, wb)
            # distinct values per run in this game (a constant one means nothing reached the record): frame hashes, driver output hashes
            r["frm_distinct"] = tuple(len({e[2] for e in fr}) if fr else 0 for fr in (fra, frb))
            r["frm_timeouts"] = tuple(sum(1 for e in fr if e[2] == FRM_TIMEOUT and e[4] != FEED_KIND) if fr else 0 for fr in (fra, frb))
            r["feed_timeouts"] = tuple(sum(1 for e in fr if e[4] == FEED_KIND) if fr else 0 for fr in (fra, frb))
            # frames past the cap of the C side (FRM_MAX = 65536 per game) are not stored, but the vsig `frm` counter keeps counting: a
            # counter larger than the frame list means frames were dropped silently
            # (audit 9: the C side also writes the issued total into the FRM2 header: more issued than stored is over too, whatever vsig says)
            r["frm_issued"] = (frm_issued(frm_path(a, g)), frm_issued(frm_path(b, g)))
            r["frm_over"] = tuple(bool(fr is not None and ((v and len(v[0]) == FULL and max(row[FRM_COL] for row in v) > len(fr))
                                                           or (iss is not None and iss > len(fr))))
                                  for v, fr, iss in ((va, fra, r["frm_issued"][0]), (vb, frb, r["frm_issued"][1])))
            r["drv_distinct"] = tuple(len({row[DRV_COL] for row in v}) if v[0] and len(v[0]) == FULL else 0 for v in (va, vb))
        else:
            r["vsig"] = "missing"
        if fra is not None and frb is not None:
            r["frm_counts"] = (len(fra), len(frb))
            if r.get("incomplete"):   # a cut-off game: compare what both have (a short sequence is no difference, as with vsig)
                m = min(len(fra), len(frb))
                r["frm_first"] = frm_diff(fra[:m], frb[:m])
            else:
                r["frm_first"] = frm_diff(fra, frb)
        else:
            r["frm_counts"] = (None if fra is None else len(fra), None if frb is None else len(frb))
            r["frm_first"] = None
        res["games"][g] = r
        if diff or r.get("vsig_first") or r.get("frm_first"):
            res["same"] = False
        elif r.get("incomplete"):
            res["incomplete"] = True
        elif r.get("vsig") == "missing":
            res["incomplete"] = True
    fa, fb = parse_fp(os.path.join(a, "perf.log")), parse_fp(os.path.join(b, "perf.log"))
    res["fp_same"] = fa == fb
    if fa != fb and not res["incomplete"]:   # with a cut-off run the fp lines differ because lines are missing, which is no difference
        res["same"] = False
    if "--frames" in flags:
        ha, hb = frame_hashes(a), frame_hashes(b)
        if ha is not None and hb is not None:
            n = min(len(ha), len(hb))
            f = next((i for i in range(n) if ha[i] != hb[i]), None)
            res["frames"] = {"a": len(ha), "b": len(hb), "first_diff_index": f}
            if f is not None or len(ha) != len(hb):
                res["same"] = False
    return res


def finish(res, a, flags, b=None):
    if res.get("fatal"):
        print(res["fatal"] if "--json" not in flags else json.dumps(res, indent=1))
        sys.exit(3)
    if "--preset" in flags:
        why = preset_problem(res)
        print("ok" if why is None else why)
        sys.exit(0)
    if "--verdict" in flags:
        print(verdict_line(res, a))
    elif "--json" in flags:
        print(json.dumps(res, indent=1))
    else:
        for g, r in res["games"].items():
            line = f"game {g}: "
            if r.get("incomplete"):
                line += "INCOMPLETE (" + r["incomplete"] + ") "
            if r["state_diff"]:
                line += "STATE DIFFERS " + " ".join(f"{k}:{v[0]}/{v[1]}" for k, v in r["state_diff"].items())
            elif not r.get("incomplete"):
                line += "state same"
            if "vsig_first" in r:
                if r["vsig_first"]:
                    parts = sorted(r["vsig_first"].items(), key=lambda kv: (kv[1], FIELDS3.index(kv[0])))
                    line += f" | first differs {vblank_text(r['vsig_first_any'], r.get('vsig_prev_same', r['vsig_first_any'] - 1))}: " + ", ".join(
                        f"{k}@{v} ({WHAT[k]})" for k, v in parts)
                elif not r.get("incomplete"):
                    line += f" | vsig same ({r.get('vsig_common', r['vsig_vblanks'][0])} vblanks, {r['vsig_fields']} fields)"
            ff = r.get("frm_first")
            if ff:
                line += " | frames differ at frame %d (issued at vblank %d): %s (A %s frames, B %s)" % (
                    ff["seq"], ff["vbl"], "/".join(ff["parts"]), r["frm_counts"][0], r["frm_counts"][1])
            elif r.get("frm_counts") and None not in r["frm_counts"] and not r.get("incomplete"):
                line += " | frames same (%d)" % r["frm_counts"][0]
            if not ("--quiet" in flags and not r["state_diff"] and not r.get("vsig_first") and not ff and not r.get("incomplete")):
                print(line)
        if "frames" in res:
            print("frames:", res["frames"])
        if format_note(res):
            print("note:" + format_note(res))
        if not res["fp_same"]:
            print("fp lines DIFFER")
        if not res["same"]:
            print("DIFFERENT")
        elif res["incomplete"]:
            print("INCOMPLETE (no difference found in what finished; run again with a longer --secs)")
        else:
            print("IDENTICAL")
    sys.exit(1 if not res["same"] else 3 if res["incomplete"] else 0)


if __name__ == "__main__":
    try:
        main()
    except SystemExit:
        raise
    except BaseException as e:   # an unexpected error is never a verdict: exit 2 is "no comparison", not 1 (DIFFER)
        print("NO COMPARISON (tool error: %s: %s)" % (type(e).__name__, str(e).replace("\n", " ")[:200]))
        sys.exit(2)
