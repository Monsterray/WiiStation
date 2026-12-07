"""abcmp_selftest.py [RUN_A RUN_B]

First, cases on made-up one-game runs (tool errors, usage, truncated state lines, light vs gate presets).
Then a self-test of abcmp.py on copies of two real, complete, SAME chain runs (default: the two runs kept in
$GAME_LIBRARY/abtest_fixtures, ref_gate2, gate2g and covref; ABTEST_FIXTURES=<dir> names another place). A SAME must mean "all N chain games finished in both", so cutting games out of BOTH runs
must give INCOMPLETE (exit 3), never SAME. Exit 0 when every case behaves, 1 otherwise.
"""
import os
import re
import shutil
import struct
import subprocess
import sys
sys.stdout.reconfigure(line_buffering=True)   # a log redirected to a file shows the progress (a buffered one looked like a stall)
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import tools  # noqa: E402
FIX = os.environ.get("ABTEST_FIXTURES") or os.path.join(tools.get("GAME_LIBRARY", False) or "", "abtest_fixtures")
A = sys.argv[1] if len(sys.argv) > 2 else os.path.join(FIX, "ref_gate2")
B = sys.argv[2] if len(sys.argv) > 2 else os.path.join(FIX, "gate2g")
COVREF = os.path.join(FIX, "covref")   # the cov run of ref_gate2
REAL_CASES = 20   # the cases that need the two real runs; a run without them reports them as skipped
fails = []
ran = [0]


def copy_run(src, dst):
    os.makedirs(dst)
    for n in os.listdir(src):
        if n in ("perf.log", "chain.txt") or re.fullmatch(r"vsig_\d+\.bin", n):
            shutil.copy(os.path.join(src, n), dst)


def cut_games(run, first):
    """remove games >= first from a run copy (vsig files and state: lines)"""
    for n in os.listdir(run):
        m = re.fullmatch(r"vsig_(\d+)\.bin", n)
        if m and int(m.group(1)) >= first:
            os.remove(os.path.join(run, n))
    p = os.path.join(run, "perf.log")
    keep = [l for l in open(p, errors="replace") if not (l.startswith("state: game=") and int(re.match(r"state: game=(\d+)", l).group(1)) >= first)]
    open(p, "w").writelines(keep)


def abcmp(a, b):
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "abcmp.py"), a, b, "--verdict"], capture_output=True, text=True)
    return r.returncode, r.stdout.strip()


def check(name, got, want_rc, want_text):
    ok = got[0] == want_rc and want_text in got[1]
    ran[0] += 1
    print("%s %-44s rc=%d %s" % ("ok  " if ok else "FAIL", name, got[0], got[1][:110]))
    if not ok:
        fails.append(name)


def synthetic():
    """cases on made-up one-game runs (no real run needed): tool errors, usage, truncated lines, light vs gate builds, the frame sequence"""
    t = tempfile.mkdtemp(prefix="abcmp_syn_")
    good = "state: game=1 ram=1 vram=2 spu_hash=3 out_hash=4 pc=5 cycle=6\n"

    OPTS_OK = "-C\nGraphics.Hacks.EFBToTextureEnable=False\n-C\nGraphics.Hacks.XFBToTextureEnable=False\n"   # what XFB_RAM=1 adds
    OPT = "-C\nGraphics.Hacks.XFBToTextureEnable=%s\n"
    CFG_OK = "gpuPlugin = 2\nFPS = 1\nPadType1 = 1\nFPS = 0\n"   # what wsx.sh writes with --set FPS=0: the LAST FPS line counts
    MAGIC = {3: 0x56534731, 7: 0x56534732, 11: 0x56534733, 12: 0x56534734, 13: 0x56534735}
    FRAMES = [[i, 5 * i + 1, 0x1000 + i, 0xC0FF, 0] for i in range(20)]   # seq, vbl, hash, cfg, kind

    def mk(name, perf, fields=13, n=100, mut=None, opts=OPTS_OK, cfg=CFG_OK, fmut=None, frm=True, frm_magic=0x46524d32, frm_keep=None, frm_hdr=None, frm_issued=None):
        """a one-game run: record format by field count (3 VSG1, 7 VSG2, 11 VSG3, 12 VSG4, 13 VSG5; VSG5 gets frm_01.bin unless frm=False),
        dolphin-options.txt = opts (None: no file), settings.cfg = cfg (None: no file), fmut edits the frame list"""
        d = os.path.join(t, name)
        os.makedirs(d)
        open(os.path.join(d, "chain.txt"), "w").write("CHAIN\n100 sd:/wiistation/x.txt\nsd:/wiistation/isos/G\nG.cue\n")
        open(os.path.join(d, "perf.log"), "w").write(perf)
        if opts is not None:
            open(os.path.join(d, "dolphin-options.txt"), "w").write(opts)
        if cfg is not None:
            open(os.path.join(d, "settings.cfg"), "w").write(cfg)
        rows = [[i] * fields for i in range(n)]
        if fields == 13:
            for r in rows:
                r[12] = min(r[12], len(FRAMES) - 1)   # frm: presents issued so far; never more than the frame file holds (control for the cap check)
        if mut:
            mut(rows)
        open(os.path.join(d, "vsig_01.bin"), "wb").write(struct.pack(">2I", MAGIC[fields], n) + b"".join(struct.pack(">%dI" % fields, *r) for r in rows))
        if fields == 13 and frm:
            fr = [list(f) for f in FRAMES]
            if fmut:
                fmut(fr)
            body = b"".join(struct.pack(">5I", *f) for f in fr)
            if frm_keep is not None:   # a cut-off file: only frm_keep records follow the header (which still says len(fr), or frm_hdr)
                body = body[:20 * frm_keep]
            open(os.path.join(d, "frm_01.bin"), "wb").write(struct.pack(">3I", frm_magic, len(fr) if frm_hdr is None else frm_hdr, len(fr) if frm_issued is None else frm_issued) + body)
        return d

    def tool(*a):
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "abcmp.py"), *a], capture_output=True, text=True)
        out = (r.stdout + r.stderr).strip().splitlines()
        return r.returncode, out[-1] if out else ""

    def vram_diff(rows):
        rows[5][8] ^= 1     # field 8 = vram, at vblank 6

    def drv_diff(rows):
        rows[5][11] ^= 1    # field 11 = drv (driver output), at vblank 6

    def drv_const(rows):
        for r in rows:      # the driver stored nothing (or the hash is not wired): a constant
            r[11] = 0x77

    def xfb_diff(rows):
        rows[5][11] ^= 1    # VSG4: field 11 = xfb (the picture sampled by VI phase), at vblank 6

    def f_hash(fr): fr[5][2] ^= 1     # frame 5 (issued at vblank 26)
    def f_cfg(fr): fr[5][3] ^= 1
    def f_kind(fr): fr[5][4] = 2
    def f_vbl(fr): fr[5][1] += 1
    def f_drop(fr): del fr[19]
    def f_early(fr): fr[0][2] ^= 1    # frame 0, issued at vblank 1
    def f_const(fr):
        for f in fr:
            f[2] = 0x1234
    def f_timeout(fr): fr[7][2] = 0xBAD0F00D
    try:
        a = mk("a", good)
        b = mk("b", good + "state: game=1\n")
        check("syn: truncated state line in B", tool(a, b, "--verdict"), 0, "SAME 1 games")
        b = mk("b2", good + "state: game=")
        check("syn: state line cut inside the number", tool(a, b, "--verdict"), 0, "SAME 1 games")
        g1, g2 = mk("g1", good), mk("g2", good)
        check("syn: gate vs gate, --preset", tool(g1, g2, "--preset"), 0, "ok")
        l1, l2 = mk("l1", good, 7), mk("l2", good, 7)
        check("syn: light vs light, verdict", tool(l1, l2, "--verdict"), 0, "SAME 1 games")
        check("syn: light vs light, --preset is not ok", tool(l1, l2, "--preset"), 0, "light build: no per-vblank VRAM/SPU/output/picture hashes")
        check("syn: gate vs light, --preset is not ok", tool(g1, l1, "--preset"), 0, "record different per-vblank fields (A VSG5, B VSG2)")
        check("syn: gate vs light, verdict names the note", tool(g1, l1, "--verdict"), 0, "only the 7 fields both have were compared")
        v = mk("v", good, mut=vram_diff)
        check("syn: vram-only difference in gate builds", tool(g1, v, "--verdict"), 1, "vblank 6: vram hash")
        # the driver output (VSG5 drv field): a change that only alters what the audio driver stored
        d = mk("d", good, mut=drv_diff)
        check("syn drv: drv-only difference is a DIFFER", tool(g1, d, "--verdict"), 1, "vblank 6: drv hash (audio driver output)")
        check("syn drv: ... invisible when the record has no drv (VSG3 both: control)", tool(mk("d3a", good, 11), mk("d3b", good, 11), "--verdict"), 0, "SAME 1 games")
        check("syn drv: out before drv at the same vblank", tool(g1, mk("dr", good, mut=lambda rows: (drv_diff(rows), rows[5].__setitem__(10, 99))), "--verdict"), 1, "vblank 6: out hash")
        check("syn drv: a constant drv in every game (nothing recorded): not ok", tool(g1, mk("dc", good, mut=drv_const), "--preset"), 0, "driver output not in the record: the drv hash never changes in any game of")
        check("syn drv: ... constant on both sides", tool(mk("dc1", good, mut=drv_const), mk("dc2", good, mut=drv_const), "--preset"), 0, "driver output not in the record")
        # the frame sequence (frm_NN.bin, FRM2): the picture the guest issued, frame by frame
        for nm, fm, part in (("hash", f_hash, "hash"), ("cfg", f_cfg, "cfg"), ("kind", f_kind, "kind"), ("vbl", f_vbl, "vbl")):
            check("syn frames: a %s difference at frame 5 is a DIFFER" % nm, tool(g1, mk("f_" + nm, good, fmut=fm), "--verdict"), 1,
                  "game 1 (G/G.cue) vblank 26: frames: frame 5 differs in " + part + " (picture on the TV (frame sequence))")
        check("syn frames: one frame fewer in B (count)", tool(g1, mk("f_cnt", good, fmut=f_drop), "--verdict"), 1, "frames: frame 19 differs in count (frame 19 is the first one only one run issued)")
        check("syn frames: one frame fewer in A (count)", tool(mk("f_cnt2", good, fmut=f_drop), g1, "--verdict"), 1, "differs in count")
        check("syn frames: an earlier per-vblank difference (vram at 6) beats a frame at vblank 26", tool(g1, mk("f_e", good, mut=vram_diff, fmut=f_hash), "--verdict"), 1, "vblank 6: vram hash")
        check("syn frames: an earlier frame (vblank 1) beats a vram difference at vblank 6", tool(g1, mk("f_e2", good, mut=vram_diff, fmut=f_early), "--verdict"), 1, "vblank 1: frames: frame 0 differs in hash")
        check("syn frames: same vblank: the per-vblank field first", tool(g1, mk("f_e3", good, mut=lambda r: r[25].__setitem__(8, 5), fmut=f_hash), "--verdict"), 1, "vblank 26: vram hash")
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "abcmp.py"), g1, mk("f_t2", good, fmut=f_hash)], capture_output=True, text=True)
        check("  ... plain output: frames differ at frame 5 (issued at vblank 26): hash", (r.returncode, r.stdout), 1, "frames differ at frame 5 (issued at vblank 26): hash (A 20 frames, B 20)")
        check("syn frames: equal sequences are the same (control)", tool(g1, g2, "--verdict"), 0, "SAME 1 games")
        check("syn frames: a missing frm_01.bin in B is INCOMPLETE", tool(g1, mk("f_m", good, frm=False), "--verdict"), 3, "INCOMPLETE games 1")
        check("syn frames: ... in A too", tool(mk("f_m2", good, frm=False), g1, "--verdict"), 3, "INCOMPLETE games 1")
        check("syn frames: a frm file with the wrong magic (old FRM1) is missing", tool(g1, mk("f_w", good, frm_magic=0x46524d31), "--verdict"), 3, "INCOMPLETE games 1")
        check("syn frames: missing frm_01.bin: --preset says so", tool(g1, mk("f_m3", good, frm=False), "--preset"), 0, "no readable frm_NN.bin (FRM2) for game(s) 1")
        # audit 8, R2: frames past the C side's cap (65,536 a game) were dropped silently; a cut-off file must not read as a shorter record
        def over(rows): rows[-1][12] = len(FRAMES) + 5      # the vsig counter says 25 presents, the file holds 20
        def at_cap(rows): rows[-1][12] = len(FRAMES)        # 20 of 20: nothing dropped (control)
        check("syn cap: vsig frm counter above the frame count (frames dropped): --preset refuses", tool(g1, mk("cap1", good, mut=over), "--preset"), 0, "issued more frames than the frame file holds")
        check("syn cap: ... in A too", tool(mk("cap2", good, mut=over), g1, "--preset"), 0, "issued more frames than the frame file holds")
        # audit 9: the FRM2 header holds the issued total: more issued than stored is caught even when the vsig counter does not show it
        check("syn cap: header issued above the stored count, vsig counter within it: --preset refuses", tool(g1, mk("cap4", good, frm_issued=len(FRAMES) + 7), "--preset"), 0, "issued more frames than the frame file holds")
        check("syn cap: ... in A too", tool(mk("cap5", good, frm_issued=len(FRAMES) + 7), g1, "--preset"), 0, "issued more frames than the frame file holds")
        check("syn cap: header issued equal to stored: ok (control)", tool(g1, mk("cap6", good, frm_issued=len(FRAMES)), "--preset"), 0, "ok")
        check("syn cap: counter equal to the frame count: ok (control)", tool(g1, mk("cap3", good, mut=at_cap), "--preset"), 0, "ok")
        check("syn cut: frm header says 20, file holds 10: no frame file (INCOMPLETE)", tool(g1, mk("cut1", good, frm_keep=10), "--verdict"), 3, "INCOMPLETE games 1")
        check("syn cut: ... in A too", tool(mk("cut2", good, frm_keep=10), g1, "--verdict"), 3, "INCOMPLETE games 1")
        check("syn cut: ... --preset says unreadable", tool(g1, mk("cut3", good, frm_keep=10), "--preset"), 0, "no readable frm_NN.bin (FRM2) for game(s) 1")
        check("syn cut: header larger than the file by one record", tool(g1, mk("cut4", good, frm_hdr=21), "--verdict"), 3, "INCOMPLETE games 1")
        check("syn cut: header smaller than the file (extra bytes): the header rules, as before (control: compares equal)", tool(g1, mk("cut5", good), "--verdict"), 0, "SAME 1 games")
        check("syn frames: constant frame hash in every game: picture not in the record", tool(g1, mk("f_c", good, fmut=f_const), "--preset"), 0, "the frame hash never changes in any game of")
        check("syn frames: ... on both sides", tool(mk("f_c1", good, fmut=f_const), mk("f_c2", good, fmut=f_const), "--preset"), 0, "picture not in the record: the frame hash never changes")
        check("syn frames: a frame whose copy never completed (hash BAD0F00D)", tool(g1, mk("f_to", good, fmut=f_timeout), "--preset"), 0, "1 frame(s) of")
        check("syn frames: ... never completed (names it)", tool(mk("f_to2", good, fmut=f_timeout), g1, "--preset"), 0, "whose XFB copy never completed (hash BAD0F00D)")
        # audit 10: a feed timeout marker (kind 3, hash BAD0F00D): the output ring stayed full for 3 s and the gate feed dropped frames
        def f_feed(fr): fr[7][2], fr[7][4] = 0xBAD0F00D, 3
        check("syn feed timeout: a marker record in B: --preset refuses", tool(g1, mk("ft1", good, fmut=f_feed), "--preset"), 0, "driver output not in the record: 1 audio feed timeout(s) in")
        check("syn feed timeout: ... in A", tool(mk("ft2", good, fmut=f_feed), g1, "--preset"), 0, "1 audio feed timeout(s) in")
        check("syn feed timeout: ... on both sides (equal records)", tool(mk("ft3", good, fmut=f_feed), mk("ft4", good, fmut=f_feed), "--preset"), 0, "audio feed timeout(s)")
        check("syn feed timeout: the marker is not counted as a frame whose copy never completed", tool(g1, mk("ft5", good, fmut=f_feed), "--preset"), 0, "driver output not in the record")
        check("syn feed timeout: a marker in B is also a DIFFER against a run without it", tool(g1, mk("ft6", good, fmut=f_feed), "--verdict"), 1, "frames: frame 7 differs in hash")
        check("syn feed timeout: any kind 3 record is a marker, whatever its hash", tool(g1, mk("ft7", good, fmut=lambda fr: fr[7].__setitem__(4, 3)), "--preset"), 0, "driver output not in the record: 1 audio feed timeout(s) in")
        # VSG3/VSG4 records: the picture is not in them (VSG4 sampled the front XFB by VI phase)
        x = mk("x4", good, 12, mut=xfb_diff)
        check("syn VSG4: an xfb difference is still a DIFFER", tool(mk("x4a", good, 12), x, "--verdict"), 1, "vblank 6: xfb hash (picture on the TV (VI phase))")
        check("syn VSG4: both VSG4, --preset: record older than VSG5", tool(mk("x4b", good, 12), mk("x4c", good, 12), "--preset"), 0, "picture not in the record: record older than VSG5 (VSG4")
        check("syn VSG4: VSG3 both is not ok", tool(mk("p3c", good, 11), mk("p3d", good, 11), "--preset"), 0, "picture not in the record: record older than VSG5 (VSG3: no picture hash")
        check("syn VSG4: VSG4 vs VSG5 is not ok (mixed)", tool(mk("x4d", good, 12), g1, "--preset"), 0, "record different per-vblank fields (A VSG4, B VSG5)")
        check("syn VSG4: VSG5 vs VSG4 is not ok (mixed)", tool(g1, mk("x4e", good, 12), "--preset"), 0, "record different per-vblank fields (A VSG5, B VSG4)")
        check("syn VSG4: VSG4 vs VSG5 compares the 11 fields both have (same)", tool(mk("x4f", good, 12), g1, "--verdict"), 0, "only the 11 fields both have were compared")
        check("syn VSG4: ... and a vram difference still shows", tool(mk("x4g", good, 12), v, "--verdict"), 1, "vblank 6: vram hash")
        check("syn VSG3 on one side is not ok", tool(g1, mk("p3e", good, 11), "--preset"), 0, "record different per-vblank fields (A VSG5, B VSG3)")
        check("syn VSG3 on the other side is not ok", tool(mk("p3f", good, 11), g1, "--preset"), 0, "record different per-vblank fields (A VSG3, B VSG5)")
        check("syn picture: a VSG3 both: the same difference is invisible (control)", tool(mk("p3a", good, 11), mk("p3b", good, 11), "--verdict"), 0, "SAME 1 games")
        # --preset: PROVEN needs the frame sequence in both runs AND the run's Dolphin copying the XFB to RAM
        check("syn picture: VSG5 both, XFB copies in RAM, FPS 0: ok (control)", tool(g1, g2, "--preset"), 0, "ok")
        no_xfb = mk("nx", good, opts="-C\nGraphics.Hacks.EFBToTextureEnable=False\n")
        check("syn picture: no XFB option in B", tool(g1, no_xfb, "--preset"), 0, "picture not in the record: ")
        check("  ... names the run and the fix", tool(g1, no_xfb, "--preset"), 0, "ran without XFB copies to RAM")
        check("  ... and in A", tool(no_xfb, g1, "--preset"), 0, "picture not in the record: ")
        check("syn picture: XFBToTextureEnable=True in B", tool(g1, mk("xt", good, opts=OPT % "True"), "--preset"), 0, "ran without XFB copies to RAM")
        check("syn picture: no dolphin-options.txt in B", tool(g1, mk("xn", good, opts=None), "--preset"), 0, "has no dolphin-options.txt")
        check("syn picture: the last XFB option counts (False, then True)", tool(g1, mk("xl1", good, opts=OPT % "False" + OPT % "True"), "--preset"), 0, "ran without XFB copies to RAM")
        check("syn picture: the last XFB option counts (True, then False: ok)", tool(g1, mk("xl2", good, opts=OPT % "True" + OPT % "False"), "--preset"), 0, "ok")
        check("syn picture: an option that only looks like it (XFBToTextureEnable2)", tool(g1, mk("xl3", good, opts="-C\nGraphics.Hacks.XFBToTextureEnable2=False\n"), "--preset"), 0, "ran without XFB copies to RAM")
        # the FPS overlay: its digits hold host speed, so the run must have FPS = 0 as the effective (last) line of settings.cfg
        OV = "overlay on: the picture holds host speed"
        check("syn FPS: FPS = 1 only in B", tool(g1, mk("fp1", good, cfg="gpuPlugin = 2\nFPS = 1\n"), "--preset"), 0, OV)
        check("syn FPS: ... names the run and the fix", tool(g1, mk("fp1b", good, cfg="FPS = 1\n"), "--preset"), 0, "ran with FPS = 1 (run the chain with --set FPS=0)")
        check("syn FPS: FPS = 1 only in A", tool(mk("fp2", good, cfg="FPS = 1\n"), g1, "--preset"), 0, OV)
        check("syn FPS: last wins (0 then 1): overlay on", tool(g1, mk("fp3", good, cfg="FPS = 0\nFPS = 1\n"), "--preset"), 0, OV)
        check("syn FPS: last wins (1 then 0): ok (control)", tool(g1, mk("fp4", good, cfg="FPS = 1\nFPS = 0\n"), "--preset"), 0, "ok")
        check("syn FPS: FPS=0 without spaces: ok (control)", tool(g1, mk("fp5", good, cfg="FPS=0\n"), "--preset"), 0, "ok")
        check("syn FPS: FPS = 2 is on", tool(g1, mk("fp6", good, cfg="FPS = 0\nFPS = 2\n"), "--preset"), 0, OV)
        check("syn FPS: no FPS line at all cannot be told", tool(g1, mk("fp7", good, cfg="gpuPlugin = 2\n"), "--preset"), 0, "settings.cfg has no FPS line")
        check("syn FPS: no settings.cfg cannot be told", tool(g1, mk("fp8", good, cfg=None), "--preset"), 0, "has no settings.cfg (cannot tell whether the FPS overlay was off)")
        check("syn FPS: a line that only looks like it (XFPS = 1) is no FPS line (0 stays last)", tool(g1, mk("fp9", good, cfg="FPS = 0\nXFPS = 1\n"), "--preset"), 0, "ok")
        lv = mk("lv", good, 7)
        check("syn: the same vram difference is invisible in light (SAME)", tool(l1, lv, "--verdict"), 0, "SAME 1 games")
        check("syn: usage error (one run)", tool(a), 2, "")
        check("syn: usage error (no args)", tool(), 2, "")
        bad = mk("bad", good)
        os.remove(os.path.join(bad, "perf.log"))
        os.makedirs(os.path.join(bad, "perf.log"))     # a directory where the file should be: open() raises
        check("syn: tool exception is NO COMPARISON, exit 2", tool(a, bad, "--verdict"), 2, "NO COMPARISON (tool error")
        check("syn: tool exception, --preset too", tool(a, bad, "--preset"), 2, "NO COMPARISON (tool error")
        # --complete: a VSG5 game needs its frm file
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "abcmp.py"), "--complete", g1], capture_output=True, text=True)
        check("syn --complete: VSG5 with frm_01.bin", (r.returncode, r.stdout.strip()), 0, "complete: 1 games")
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "abcmp.py"), "--complete", mk("c_m", good, frm=False)], capture_output=True, text=True)
        check("syn --complete: VSG5 without frm_01.bin", (r.returncode, r.stdout.strip()), 3, "incomplete: games 1 of 1")
        # --refcheck (audit 5): does a stored coverage reference stand for a gate run? settings byte-equal AND the per-vblank record equal
        def inputs(d, cfg="SoundRateControl = 0\nFPS = 0\n", opts=OPTS_OK):
            for n, c in (("settings.cfg", cfg), ("dolphin-options.txt", opts), ("autoinput.txt", "idle\n")):
                open(os.path.join(d, n), "w").write(c)
            return d
        gate_run = inputs(mk("rc_gate", good))
        ok_ref = inputs(mk("rc_ref", good))
        check("syn refcheck: same settings, same record: ok", tool("--refcheck", ok_ref, gate_run), 0, "ok")
        check("syn refcheck: a vram hash differs at vblank 6", tool("--refcheck", inputs(mk("rc_v", good, mut=vram_diff)), gate_run), 1, "different guest path than the gate run")
        check("  ... and names the first vblank and the part", tool("--refcheck", inputs(mk("rc_v2", good, mut=vram_diff)), gate_run), 1, "vblank 6: vram hash")
        check("syn refcheck: other run settings, same record", tool("--refcheck", inputs(mk("rc_s", good), cfg="SoundRateControl = 1\nFPS = 0\n"), gate_run), 1, "other run settings than the gate run (settings.cfg differs)")
        no_in = mk("rc_n", good, cfg=None)
        check("syn refcheck: the reference has no settings record (old store)", tool("--refcheck", no_in, gate_run), 1, "no record of its run settings")
        check("syn refcheck: the gate run has no settings record", tool("--refcheck", ok_ref, mk("rc_g2", good, cfg=None)), 1, "the gate run has no settings.cfg")
        check("syn refcheck: only a VSG2 record (7 of 13 fields)", tool("--refcheck", inputs(mk("rc_7", good, 7)), gate_run), 1, "records only part of the per-vblank guest record")
        # the picture: a reference stands for a gate run only with the frame sequence in both, Dolphin's XFB copies in RAM and the overlay off
        check("syn refcheck: a VSG3 reference (no picture field) is refused", tool("--refcheck", inputs(mk("rc_11", good, 11)), gate_run), 1, "records only part of the per-vblank guest record")
        check("syn refcheck: a VSG3 gate run is refused too", tool("--refcheck", ok_ref, inputs(mk("rc_g11", good, 11))), 1, "records only part of the per-vblank guest record")
        check("syn refcheck: a VSG4 reference is refused (VI-phase picture)", tool("--refcheck", inputs(mk("rc_12", good, 12)), gate_run), 1, "records only part of the per-vblank guest record")
        no_x = "-C\nGraphics.Hacks.EFBToTextureEnable=False\n"
        check("syn refcheck: both without XFB copies to RAM (settings equal): no picture", tool("--refcheck", inputs(mk("rc_nx", good), opts=no_x), inputs(mk("rc_nxg", good), opts=no_x)), 1, "no usable picture or driver record: picture not in the record")
        check("syn refcheck: the reference without XFB copies, gate run with: the options differ", tool("--refcheck", inputs(mk("rc_nx2", good), opts=no_x), gate_run), 1, "(dolphin-options.txt differs)")
        check("syn refcheck: both with the overlay on (settings equal): overlay on", tool("--refcheck", inputs(mk("rc_fp1", good), cfg="FPS = 1\n"), inputs(mk("rc_fp2", good), cfg="FPS = 1\n")), 1, "no usable picture or driver record: overlay on: the picture holds host speed")
        check("syn refcheck: the overlay on in the reference only: the settings differ", tool("--refcheck", inputs(mk("rc_fp3", good), cfg="FPS = 1\n"), gate_run), 1, "(settings.cfg differs)")
        check("syn refcheck: a constant frame hash in both", tool("--refcheck", inputs(mk("rc_c1", good, fmut=f_const)), inputs(mk("rc_c2", good, fmut=f_const))), 1, "the frame hash never changes")
        check("syn refcheck: a constant drv in both", tool("--refcheck", inputs(mk("rc_d1", good, mut=drv_const)), inputs(mk("rc_d2", good, mut=drv_const))), 1, "driver output not in the record")
        check("syn refcheck: only the drv hash differs", tool("--refcheck", inputs(mk("rc_dd", good, mut=drv_diff)), gate_run), 1, "vblank 6: drv hash")
        check("syn refcheck: only one frame differs (hash)", tool("--refcheck", inputs(mk("rc_fd", good, fmut=f_hash)), gate_run), 1, "frames: frame 5 differs in hash")
        check("syn refcheck: one frame fewer in the reference (count)", tool("--refcheck", inputs(mk("rc_fc", good, fmut=f_drop)), gate_run), 1, "differs in count")
        check("syn refcheck: the reference has no frame file", tool("--refcheck", inputs(mk("rc_fm", good, frm=False)), gate_run), 1, "no complete per-vblank guest record")
        check("syn refcheck: frames dropped past the cap in both (audit 8)", tool("--refcheck", inputs(mk("rc_cap1", good, mut=over)), inputs(mk("rc_cap2", good, mut=over))), 1, "issued more frames than the frame file holds")
        check("syn refcheck: the counter equals the frame count: ok (control)", tool("--refcheck", inputs(mk("rc_cap3", good, mut=at_cap)), inputs(mk("rc_cap4", good, mut=at_cap))), 0, "ok")
        check("syn refcheck: a cut-off frame file in the reference", tool("--refcheck", inputs(mk("rc_cut", good, frm_keep=10)), gate_run), 1, "no complete per-vblank guest record")
        nov = inputs(mk("rc_nv", good))
        os.remove(os.path.join(nov, "vsig_01.bin"))
        check("syn refcheck: no vsig file at all", tool("--refcheck", nov, gate_run), 1, "no complete per-vblank guest record")
        short = inputs(mk("rc_sh", good, n=60))
        check("syn refcheck: a record cut short (60 of 100 vblanks)", tool("--refcheck", short, gate_run), 1, "no complete per-vblank guest record")
        check("syn refcheck: the cov-side pc differs at vblank 1", tool("--refcheck", inputs(mk("rc_pc", good, mut=lambda rows: rows[0].__setitem__(2, 77))), gate_run), 1, "vblank 1: pc hash")
        badref = inputs(mk("rc_bad", good))
        os.remove(os.path.join(badref, "perf.log"))
        os.makedirs(os.path.join(badref, "perf.log"))
        check("syn refcheck: tool exception", tool("--refcheck", badref, gate_run), 2, "NO COMPARISON (tool error")
    finally:
        shutil.rmtree(t, ignore_errors=True)


synthetic()
if not (os.path.isdir(A) and os.path.isdir(B) and os.path.isdir(COVREF)):
    print("SKIPPED the real-run cases: no runs", A, B, COVREF)
    print("FAILED: " + ", ".join(fails) if fails else "all cases behave, %d SKIPPED (the real runs are missing: NOT a full pass)" % REAL_CASES)
    sys.exit(1 if fails else 0)
ran0 = ran[0]
tmp = tempfile.mkdtemp(prefix="abcmp_selftest_")
try:
    def fresh(tag):
        a, b = os.path.join(tmp, tag + "_a"), os.path.join(tmp, tag + "_b")
        copy_run(A, a); copy_run(B, b)
        return a, b

    a, b = fresh("full")
    check("both complete", abcmp(a, b), 0, "SAME 30 games")
    a, b = fresh("cutboth")
    cut_games(a, 15); cut_games(b, 15)
    check("games 15-30 missing in BOTH", abcmp(a, b), 3, "INCOMPLETE games 15,16")
    a, b = fresh("cutone")
    cut_games(b, 15)
    check("games 15-30 missing in one", abcmp(a, b), 3, "INCOMPLETE")
    a, b = fresh("novsig")   # states there, per-vblank files gone from both
    for r in (a, b):
        for n in os.listdir(r):
            if n.startswith("vsig_") and int(n[5:7]) >= 15:
                os.remove(os.path.join(r, n))
    check("vsig of games 15-30 missing in BOTH", abcmp(a, b), 3, "INCOMPLETE")
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "abcmp.py"), "--complete", a], capture_output=True, text=True)
    check("--complete on a run cut at game 15", (r.returncode, r.stdout.strip()), 3, "incomplete: games 15,16")
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "abcmp.py"), "--complete", os.path.join(tmp, "full_a")], capture_output=True, text=True)
    check("--complete on a whole run", (r.returncode, r.stdout.strip()), 0, "complete: 30 games")
    a, b = fresh("nochain")
    os.remove(os.path.join(a, "chain.txt")); os.remove(os.path.join(b, "chain.txt"))
    check("no chain.txt in either", abcmp(a, b), 3, "no readable chain.txt")
    a, b = fresh("short")   # a vsig cut in half (run stopped inside a game)
    for r in (a, b):
        p = os.path.join(r, "vsig_20.bin")
        d = open(p, "rb").read()
        open(p, "wb").write(d[:8 + (len(d) - 8) // 2 // 44 * 44])
    check("game 20 stopped half way in both", abcmp(a, b), 3, "INCOMPLETE games 20")
    a, b = fresh("diff")   # a real difference still wins over a cut-off
    cut_games(a, 25); cut_games(b, 25)
    p = os.path.join(b, "vsig_03.bin")
    d = bytearray(open(p, "rb").read()); d[8 + 44 * 5 + 6] ^= 1; open(p, "wb").write(d)   # a byte of record 5, field 'cycle'
    check("a real difference beats incomplete", abcmp(a, b), 1, "DIFFER")
    # --complete --cov: a cov build writes no vsig; a finished game has an end state, a vtl_NN.bin that counts the
    # vblanks and a cov_NN.bin. Uses the real covref run (the cov run of ref_gate2).
    cr = COVREF
    if os.path.isdir(cr):
        def covcopy(tag):
            d = os.path.join(tmp, tag)
            os.makedirs(d)
            for n in os.listdir(cr):
                if n in ("perf.log", "chain.txt") or re.fullmatch(r"(cov|vtl)_\d+\.bin", n):
                    shutil.copy(os.path.join(cr, n), d)
                    if n.startswith("cov_"):   # the real run is COV1 (before the window): the copy gets the COV2 magic
                        q = os.path.join(d, n); b = open(q, "rb").read(); open(q, "wb").write(struct.pack(">I", 0x434f5632) + b[4:])
            for n in sorted(os.listdir(d)):   # an older cov run has no per-vblank record (the cov preset records VSG5 and frm files now): make one up per game
                m = re.fullmatch(r"vtl_(\d+)\.bin", n)
                if m:
                    cnt = int.from_bytes(open(os.path.join(d, n), "rb").read(12)[8:12], "big")
                    open(os.path.join(d, "vsig_%s.bin" % m.group(1)), "wb").write(
                        struct.pack(">2I", 0x56534735, cnt) + b"".join(struct.pack(">13I", *([i] * 13)) for i in range(cnt)))
                    open(os.path.join(d, "frm_%s.bin" % m.group(1)), "wb").write(
                        struct.pack(">3I", 0x46524d32, 2, 2) + b"".join(struct.pack(">5I", i, i + 1, 0x10 + i, 7, 0) for i in range(2)))
            return d

        def covcomplete(d):
            r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "abcmp.py"), "--complete", "--cov", d], capture_output=True, text=True)
            return r.returncode, r.stdout.strip()
        d = covcopy("cov_full")
        check("--complete --cov on a whole cov run", covcomplete(d), 0, "complete: 30 games (cov)")
        d = covcopy("cov_v1"); p = os.path.join(d, "cov_05.bin"); q = open(p, "rb").read()
        open(p, "wb").write(struct.pack(">I", 0x434f5631) + q[4:])   # an unwindowed COV1 file
        check("--cov: a COV1 (unwindowed) file does not count", covcomplete(d), 3, "5: no cov_05.bin (COV2, windowed)")
        d = covcopy("cov_nobin"); os.remove(os.path.join(d, "cov_07.bin"))
        check("--cov: a game without cov_NN.bin", covcomplete(d), 3, "incomplete: games 7 of 30")
        d = covcopy("cov_short"); p = os.path.join(d, "vtl_06.bin"); q = open(p, "rb").read()
        open(p, "wb").write(q[:8] + (1000).to_bytes(4, "big") + q[12:])   # game 6 (3000 vblanks) stopped at 1000
        check("--cov: a game cut short (vtl count)", covcomplete(d), 3, "6: 1000 of 3000 vblanks")
        d = covcopy("cov_empty"); p = os.path.join(d, "cov_09.bin"); q = open(p, "rb").read()
        open(p, "wb").write(q[:12] + bytes(1024))
        check("--cov: a game whose bitmap is empty", covcomplete(d), 3, "9: cov_09.bin has no block set")
        d = covcopy("cov_nostate"); cut_games(d, 30)
        check("--cov: no end state for the last game", covcomplete(d), 3, "30: no end state")
        d = covcopy("cov_novsig"); os.remove(os.path.join(d, "vsig_04.bin"))
        check("--cov: a game without the per-vblank record", covcomplete(d), 3, "4: no full per-vblank record")
        d = covcopy("cov_nofrm"); os.remove(os.path.join(d, "frm_08.bin"))
        check("--cov: a game without its frame file (frm_NN.bin)", covcomplete(d), 3, "8: no frame file (frm_08.bin")
        d = covcopy("cov_vsg4")   # a VSG4 file (12 fields, the picture sampled by VI phase): older than the cov preset
        p = os.path.join(d, "vsig_05.bin"); n = int.from_bytes(open(p, "rb").read(8)[4:8], "big")
        open(p, "wb").write(struct.pack(">2I", 0x56534734, n) + b"".join(struct.pack(">12I", *([i] * 12)) for i in range(n)))
        check("--cov: a VSG4 record is not the full record", covcomplete(d), 3, "5: no full per-vblank record")
        d = covcopy("cov_vsg2")   # a VSG2 file (7 fields): the old cov preset recorded none, a half-on one only these
        p = os.path.join(d, "vsig_05.bin"); n = int.from_bytes(open(p, "rb").read(8)[4:8], "big")
        open(p, "wb").write(struct.pack(">2I", 0x56534732, n) + b"".join(struct.pack(">7I", *([i] * 7)) for i in range(n)))
        check("--cov: a VSG2 record is not the full record", covcomplete(d), 3, "5: no full per-vblank record")
        d = covcopy("cov_vsg3")   # a VSG3 file (11 fields, no picture): the cov preset before the picture hash
        p = os.path.join(d, "vsig_05.bin"); n = int.from_bytes(open(p, "rb").read(8)[4:8], "big")
        open(p, "wb").write(struct.pack(">2I", 0x56534733, n) + b"".join(struct.pack(">11I", *([i] * 11)) for i in range(n)))
        check("--cov: a VSG3 record (no picture) is not the full record", covcomplete(d), 3, "5: no full per-vblank record")
finally:
    shutil.rmtree(tmp, ignore_errors=True)
if ran[0] - ran0 != REAL_CASES:
    fails.append("REAL_CASES is %d but %d real-run cases ran (update the constant)" % (REAL_CASES, ran[0] - ran0))
print("FAILED: " + ", ".join(fails) if fails else "all cases behave, 0 skipped")
sys.exit(1 if fails else 0)
