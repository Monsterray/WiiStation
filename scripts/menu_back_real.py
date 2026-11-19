#!/usr/bin/env python3
"""menu_back_real.py -- does B leave every menu page, pressed on a real (emulated) controller?

  menu_back_real.py NAME --dol FILE.dol [--types gc,wm,nunchuk,classic,wmptr] [--modes joined,unjoined]
                    [--pages 10,17,...] [--gap FRAMES] [--secs S]

The presses go through the same path a real controller takes: this script is a DSU (cemuhook) server,
Dolphin reads it as a GameCube pad or an emulated Wii Remote (alone, with a Nunchuk, with a Classic
Controller, with its pointer on), and the app reads it with PAD_ScanPads / WPAD_ScanPads. Nothing is
injected inside the emulator (the older "menubacktest" probe OR-ed B into the menu's own key word, past
the pad driver, and could not reach a Wii Remote at all).

One run per (type, mode). The menu opens each page of a tour (autoinput "menutour", "menutourgap" frames
apart) and this script presses B on the controller under test every 1.5 s:
  unjoined  another controller (the "joiner", a pad of the other family) presses Down just before, so
            the tested controller's own B is its first press on the page: it must run the frame's Back
  joined    the tested controller presses Down first, so its focus is on the page when it presses B
The debug build logs every B a controller delivers ("BD src= shown= shared=") and whether the page
changed ("EF frame= sub= back=1" is a page left by a Back), and each tour page ("TP page="). Per page the FIRST B after the page opened must
leave it; a page with no B at all fails too (the press never arrived). Exit 0 all runs clean, 1 a failure.
Runs go to .runs/mbr_NAME_TYPE_MODE/ (tty.log has the lines).
"""
import argparse
import re
import socket
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
RUNS = REPO / ".runs"
DSU_PORT_CONTROL = 26761
NAME = "wiistation"
BASH = "C:/Program Files/Git/usr/bin/bash.exe"   # Git's: a bare "bash" can be WSL's (see marks.py)
# the DSU pad's buttons (scripts/dsu_pad.py): B is Circle, Down is `Pad S`, the joiner's Down is Square
TESTED_B, TESTED_DOWN, JOINER_DOWN = "B", "DD", "X"
# readout pages first (Memory 10, ISO Info 17, SPU 13, Achievements 14), then forms, tabs, the others
DEFAULT_PAGES = "10,17,13,14,6,7,8,9,11,12,1,2,3,4,5,16,18,66,67"
FLOW_BOOT, FLOW_GAP = 30, 6000   # seconds from the pad connecting to the first press; frames a flow's tour page stays
TYPES = ("gc", "wm", "nunchuk", "classic", "wmptr")


def dsu(device_line, **groups):
    """One ini section body: Device plus the mapped controls."""
    return device_line + "".join(f"{k} = {v}\n" for k, v in groups.items())


def controllers(kind):
    """GCPadNew.ini and WiimoteNew.ini text for a tested type: the tested controller maps B and Down,
    the joiner (the other family) maps Down only. Controllers not used are off."""
    dev = f"DSUClient/0/{NAME}"
    def pad(n, mapping):
        s = f"[GCPad{n}]\nDevice = {dev}\n" if mapping else f"[GCPad{n}]\nDevice = None/0/Unbound\n"
        return s + "".join(f"{k} = {v}\n" for k, v in mapping.items())
    def wm(n, mapping, source=1, ext=None):
        s = f"[Wiimote{n}]\nSource = {source}\nDevice = {dev if mapping else 'None/0/Unbound'}\n"
        if ext:
            s += f"Extension = {ext}\n"
        return s + "".join(f"{k} = {v}\n" for k, v in mapping.items())
    if kind == "gc":
        gc = pad(1, {"Buttons/B": "Circle", "Buttons/A": "Cross", "D-Pad/Down": "`Pad S`", "D-Pad/Right": "`Pad E`"})
        wiimote = wm(1, {"D-Pad/Down": "Square"})
    elif kind == "classic":
        gc = pad(1, {"D-Pad/Down": "Square"})
        wiimote = wm(1, {"Classic/Buttons/B": "Circle", "Classic/Buttons/A": "Cross", "Classic/D-Pad/Down": "`Pad S`", "Classic/D-Pad/Right": "`Pad E`"}, ext="Classic")
    else:
        gc = pad(1, {"D-Pad/Down": "Square"})
        m = {"Buttons/B": "Circle", "Buttons/A": "Cross", "D-Pad/Down": "`Pad S`", "D-Pad/Right": "`Pad E`"}
        if kind == "wmptr":   # the pointer on, centered: the remote reports a valid IR position
            m.update({"IR/Up": "`Right Y+`", "IR/Down": "`Right Y-`", "IR/Left": "`Right X-`", "IR/Right": "`Right X+`"})
        wiimote = wm(1, m, ext="Nunchuk" if kind == "nunchuk" else None)
    for n in (2, 3, 4):
        gc += pad(n, {})
        wiimote += wm(n, {}, source=0)
    return gc, wiimote


def sh(*args, **kw):
    args = [a.as_posix() if isinstance(a, Path) else str(a) for a in args]
    return subprocess.run([BASH, *args], capture_output=True, text=True, errors="replace", **kw)


def press(sock, name, hold):
    sock.sendto(f"{name}=1".encode(), ("127.0.0.1", DSU_PORT_CONTROL))
    time.sleep(hold)
    sock.sendto(f"{name}=0".encode(), ("127.0.0.1", DSU_PORT_CONTROL))


def analyze(tty):
    """{page: ('ok'|'FAIL', why)} from a tty.log, plus the BD shown/shared counts. A B left its page when a page
    change by a Back ("EF ... back=1") follows it before the next B or tour page (a Back over a Mii waits a few frames)."""
    lines = Path(tty).read_text(errors="replace").splitlines() if Path(tty).exists() else []
    pages, cur, stats, last = [], None, {"shown0": 0, "shown1": 0, "shared": 0, "bd": 0}, None
    for line in lines:
        m = re.search(r"TP page=(\d+)", line)
        if m:
            cur = {"page": int(m.group(1)), "first": None}
            pages.append(cur)
            last = None
            continue
        m = re.search(r"BD src=(\d+) shown=(\d) shared=(\d)", line)
        if m:
            stats["bd"] += 1
            stats["shown" + m.group(2)] += 1
            stats["shared"] += int(m.group(3))
            last = {"src": int(m.group(1)), "shown": int(m.group(2)), "shared": int(m.group(3)), "left": False}
            if cur is not None and cur["first"] is None:
                cur["first"] = last
            continue
        if last is not None and re.search(r"EF frame=\d+ sub=\d+ back=1", line):
            last["left"] = True
    res = []
    for p in pages[1:]:   # the first page opens while Dolphin is still starting: presses may not have begun
        f = p["first"]
        if f is None:
            res.append((p["page"], "FAIL", "no B arrived while the page was open"))
        elif f["left"]:
            res.append((p["page"], "ok", "src%d %s %s" % (f["src"], "joined" if f["shown"] else "unjoined", "shared" if f["shared"] else "own focus")))
        else:
            res.append((p["page"], "FAIL", "first B (src%d %s %s) did not leave" % (f["src"], "joined" if f["shown"] else "unjoined", "shared" if f["shared"] else "own focus")))
    return res, stats


# The real flow, the way a person gets there: a tour opens the parent page only, then the tested controller
# presses its way in (moves, A) and presses B. (tour page, presses, the page entered: frame sub, the frame B must return to)
# The keys start from the page's default button. A GameCube pad has to join first (its first press only shows its focus),
# a Wii Remote is already shown by its pointer (Focus::pointAt), so only a pad's flow starts with a join press (run_flow).
# frames: MenuContext.h FrameIndices (3 Current ISO, 4 Settings, 7 Options), subs: OptionsFrame.h (4 Memory, 9 ISO Info)
FLOWS = {
    "memory": (1, ["DD", "DR", "DR", "A"], (7, 4), 4),   # Settings > General (the System tab has focus): Down to Advanced, Achievements, Memory
    "players": (None, ["DD", "DD", "DD", "A"], (11, 0), 1),   # Main (no tour): from Load ISO: Current ISO, Settings, Players
    "iso": (16, ["DD", "DD", "A"], (7, 9), 3),       # Current ISO: from Restart Game: Load MemCards, Show ISO Info
}


def analyze_flow(tty, flow):
    """(ok, why): the presses entered the page, and the FIRST B after that left it for its parent."""
    _, _, enter, parent = FLOWS[flow]
    lines = Path(tty).read_text(errors="replace").splitlines() if Path(tty).exists() else []
    entered, seen, after_b = False, [], None
    for l in lines:
        m = re.search(r"EF frame=(\d+) sub=(\d+) back=(\d)", l)
        if m:
            e = tuple(map(int, m.groups()))
            seen.append(e)
            entered = entered or (e[:2] == enter and not e[2])
            if after_b is not None:
                after_b.append(e)
        elif entered and "BD src=" in l:
            if after_b is not None:
                break   # the second B: only the first counts
            after_b = []
    if not entered:
        return False, "the presses never entered the page (page changes: %s)" % seen
    if after_b is None:
        return False, "the page was entered but no B arrived"
    if not any(f == parent and b for f, _, b in after_b):
        return False, "entered by A, the first B did not leave it for its parent (page changes: %s)" % seen
    return True, "entered by A, the first B left it for its parent"


def run_flow(a, kind, flow):
    page, keys, _, _ = FLOWS[flow]
    if kind == "gc":
        keys = ["DD"] + keys   # the join press (it only shows the focus), then the flow
    run = f"mbr_{a.name}_{kind}_flow_{flow}"
    ok, why = run_one(a, kind, "flow", run=run, tour=page, flow=flow, keys=keys)
    print(f"== {kind} flow {flow}: {'ok' if ok else 'FAIL'}: {why} -> {RUNS / run}")
    return ok


def run_one(a, kind, mode, run=None, tour=None, flow=None, keys=()):
    run = run or f"mbr_{a.name}_{kind}_{mode}"
    prof = f"mbr_{a.name}"
    out = RUNS / run
    out.mkdir(parents=True, exist_ok=True)
    for f in ("verdict.json", "verdict.txt"):
        (out / f).unlink(missing_ok=True)
    inp = out / "input.txt"
    if flow:
        inp.write_text(f"menutourgap {FLOW_GAP}\nmenutour {tour}\n" if tour else "\n")
    else:
        inp.write_text(f"menutourgap {a.gap}\nmenutour 6 {' '.join(a.pages.split(','))}\n")
    sh(REPO / "scripts/profile.sh", "rm", prof)
    r = sh(REPO / "scripts/profile.sh", "new", prof)
    if r.returncode:
        sys.exit("profile.sh new failed: " + r.stdout + r.stderr)
    profdir = REPO / ".profiles" / prof
    cfg = profdir / "Config"
    # the DSU server, the client entry, background input (no window focus needed)
    subprocess.run([sys.executable, REPO / "scripts/dsu_pad.py", "profile", profdir], check=True, capture_output=True)
    gc, wiimote = controllers(kind)
    (cfg / "GCPadNew.ini").write_text(gc)
    (cfg / "WiimoteNew.ini").write_text(wiimote)
    server = subprocess.Popen([sys.executable, "-u", REPO / "scripts/dsu_pad.py", "serve"], stdout=open(out / "dsu.log", "w"), stderr=subprocess.STDOUT)
    env = dict(__import__("os").environ, WSX_PROFILE=prof, PATH="/c/Python312:" + __import__("os").environ["PATH"])
    cmd = [BASH, (REPO / "scripts/wsx.sh").as_posix(), "run", run, "--realtime", "--dol", Path(a.dol).resolve().as_posix(),
           "--autoboot", "none", "--input", inp.as_posix(), "--secs", str(a.secs), "--nodump", "--env", "FRAMES_DUMP=False", "--set", "PadAutoAssign=1"]
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    t0 = time.time()
    log = open(out / "driver.log", "w")
    proc = subprocess.Popen(cmd, cwd=REPO, env=env, stdout=log, stderr=subprocess.STDOUT)
    try:
        time.sleep(a.start)   # Dolphin and the menu come up; presses before that go nowhere
        if flow:
            # tty.log exists only after the run (the app writes it on exit), so there is no live "the page is up" signal:
            # wait for Dolphin to start polling the pad (the DSU client connects), then FLOW_BOOT s for the menu and the
            # tour page. The tour stays FLOW_GAP frames, longer than the presses take; a flow that missed its page fails
            # in analyze_flow ("never entered"), it cannot pass by luck.
            while proc.poll() is None and "asks 0x100002" not in (out / "dsu.log").read_text(errors="replace"):
                time.sleep(0.5)
            time.sleep(FLOW_BOOT)
            for k in keys:
                press(sock, k, 0.12)
                time.sleep(1.5)
            for _ in range(3):   # the B under test, then two more in case a slow frame ate it (the first must do it)
                press(sock, TESTED_B, 0.15)
                time.sleep(2.5)
        while not flow and proc.poll() is None:
            press(sock, JOINER_DOWN if mode == "unjoined" else TESTED_DOWN, 0.12)
            time.sleep(0.4)
            press(sock, TESTED_B, 0.15)
            time.sleep(0.9)
    finally:
        proc.wait()
        server.terminate()
        sh(REPO / "scripts/profile.sh", "rm", prof)
    if flow:
        return analyze_flow(out / "tty.log", flow)
    res, stats = analyze(out / "tty.log")
    bad = [r for r in res if r[1] != "ok"]
    print(f"== {kind} {mode}: {len(res) - len(bad)}/{len(res)} pages left on the first B "
          f"({stats['bd']} B delivered: {stats['shown0']} unjoined, {stats['shown1']} joined; {time.time() - t0:.0f} s) -> {out}")
    if not res:
        print("   no tour page in tty.log: the run never reached the menu")
        bad = [("-", "FAIL", "no tour")]
    for p, s, why in res:
        print(f"   page {p:>3} {s:4} {why}")
    return not bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("name")
    ap.add_argument("--dol", required=True)
    ap.add_argument("--types", default=",".join(TYPES))
    ap.add_argument("--flows", default="", help="memory,iso,players: reach the page by A presses (see FLOWS), then B; replaces the tour")
    ap.add_argument("--modes", default="unjoined,joined")
    ap.add_argument("--pages", default=DEFAULT_PAGES)
    ap.add_argument("--gap", type=int, default=180, help="menu frames each tour page stays")
    ap.add_argument("--secs", type=int, default=0, help="wall limit per run (default: from the pages)")
    ap.add_argument("--start", type=float, default=0.0, help="wall seconds before the first press")
    a = ap.parse_args()
    if not a.secs and a.flows:
        a.secs = 150
    if not a.secs:
        a.secs = 60 + a.gap * (a.pages.count(",") + 2) // 60 + 30
    ok = True
    for kind in a.types.split(","):
        if kind not in TYPES:
            sys.exit(f"unknown type {kind}; one of {', '.join(TYPES)}")
        for flow in filter(None, a.flows.split(",")):
            ok &= run_flow(a, kind, flow)
        for mode in ([] if a.flows else a.modes.split(",")):
            ok &= run_one(a, kind, mode)
    print("RESULT:", "every page left on the first B" if ok else "FAIL: a page kept the first B")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
