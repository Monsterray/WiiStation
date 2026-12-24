#!/usr/bin/env python3
"""menu_back_real.py -- does B leave every menu page, pressed on a real (emulated) controller?

  menu_back_real.py NAME --dol FILE.dol [--types gc,wm,nunchuk,classic,wmptr] [--modes same,other]
                    [--pages 10,17,...] [--gap FRAMES] [--secs S]
  menu_back_real.py NAME --dol FILE.dol --flows memory,iso,players     the way a person gets there (see FLOWS)
  menu_back_real.py NAME --dol FILE.dol --pb drag_then_tap,leave_while_held,pad_mark     the Players board, remote aimed

The presses go through the same path a real controller takes: this script is a DSU (cemuhook) server,
Dolphin reads it as a GameCube pad or an emulated Wii Remote (alone, with a Nunchuk, with a Classic
Controller, with its pointer on), and the app reads it with PAD_ScanPads / WPAD_ScanPads. Nothing is
injected inside the emulator (the older "menubacktest" probe OR-ed B into the menu's own key word, past
the pad driver, and could not reach a Wii Remote at all).

One run per (type, mode). The menu opens each page of a tour (autoinput "menutour", "menutourgap" frames
apart) and this script presses B on the controller under test every 1.5 s:
  other     another controller (the "mover", a pad of the other family) presses Down just before, so the
            tested controller's B is its first press on the page, on the one shared focus the mover moved
  same      the tested controller presses Down first, then B
(The old names "unjoined" and "joined" still work.) Every controller drives one shared focus, lit on every page as
soon as it opens, and every key press acts (Q7, 2026-12-10; before, the first press since the menu opened only showed it). The debug build logs every B a controller delivers ("BD src= shown= shared=1
ptr=": shown, the focus was lit), every key that moves or presses the focus ("KD src= ..."), whether the page
changed ("EF frame= sub= back=1" is a page left by a Back), and each tour page ("TP page="). Per page the FIRST B
after the page opened must leave it; a page with no B at all fails too (the press never arrived). Exit 0 all runs
clean, 1 a failure.
Runs go to .runs/mbr_NAME_TYPE_MODE/ (tty.log has the lines).

A Nunchuk or Classic Controller is plugged in a few seconds after the remote connects (a held DSU button, "Y", is
Dolphin's Extension expression): an extension that is already attached when the remote first connects is never
handshaken by libogc (WPAD_Probe stays 0 and the remote's buttons arrive as a plain Wii Remote), a hot-plugged one is. The debug build
logs "WX chan= exp=" when libogc's extension changes: 1 Nunchuk, 2 Classic. The pointer types, and a pad flow, keep a remote
connected with its pointer on screen. "other" is not run for them: the pointer takes the focus to the button it
hovers, so the mover's Down would not decide where the focus is. The Wii Remote and Nunchuk types point away from the
screen (Dolphin's IR/Hide held): an aimed remote's D-pad moves no focus (Q9, 2026-12-10), so they test the remote as a
key controller; wmptr tests its pointer.
"""
import argparse
import re
import shutil
import socket
import subprocess
import sys
import time
from collections import namedtuple
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
RUNS = REPO / ".runs"
DSU_PORT_CONTROL = 26761
NAME = "wiistation"
sys.path.insert(0, str(REPO / "scripts"))
import tools  # noqa: E402
BASH = tools.git_bash()   # Git's: a bare "bash" can be WSL's (see marks.py)
# the DSU pad's buttons (scripts/dsu_pad.py): B is Circle, Down is `Pad S`, the mover's Down is Square
TESTED_B, TESTED_DOWN, MOVER_DOWN = "B", "DD", "X"
MODE_ALIASES = {"unjoined": "other", "joined": "same"}   # the names before the one shared focus (step 3 of the input rework)
# readout pages first (Memory 10, ISO Info 17, SPU 13, Achievements 14), then forms, tabs, the others
DEFAULT_PAGES = "10,17,13,14,6,7,8,9,11,12,1,2,3,4,5,16,18,66,67"
FLOW_BOOT, FLOW_GAP = 30, 6000   # seconds from the pad connecting to the first press; frames a flow's tour page stays
TYPES = ("gc", "wm", "nunchuk", "classic", "wmptr")
EXTENSIONS = ("nunchuk", "classic")   # plugged in after the remote connects (see the module doc)
PLUG_AFTER = 10   # seconds from the pad connecting to the plug-in: after libogc has connected to the remote (an extension attached before that is never handshaken), before the menu tour starts


def dsu(device_line, **groups):
    """One ini section body: Device plus the mapped controls."""
    return device_line + "".join(f"{k} = {v}\n" for k, v in groups.items())


def controllers(kind):
    """GCPadNew.ini and WiimoteNew.ini text for a tested type: the tested controller maps B and Down,
    the mover (the other family) maps Down only. Controllers not used are off."""
    dev = f"DSUClient/0/{NAME}"
    def pad(n, mapping):
        s = f"[GCPad{n}]\nDevice = {dev}\n" if mapping else f"[GCPad{n}]\nDevice = None/0/Unbound\n"
        return s + "".join(f"{k} = {v}\n" for k, v in mapping.items())
    def wm(n, mapping, source=1, ext=None):
        s = f"[Wiimote{n}]\nSource = {source}\nDevice = {dev if mapping else 'None/0/Unbound'}\n"
        if ext:
            s += f"Extension = Triangle * {ext}\nExtension/Attach MotionPlus = False\n"
        return s + "".join(f"{k} = {v}\n" for k, v in mapping.items())
    if kind == "gc":
        gc = pad(1, {"Buttons/B": "Circle", "Buttons/A": "Cross", "D-Pad/Up": "`Pad N`", "D-Pad/Down": "`Pad S`", "D-Pad/Right": "`Pad E`"})
        # the remote is connected in a pad flow too: its pointer sits on screen (Dolphin reports it at the centre), which is
        # what a pad meets on a shared page (Players) when a Wii Remote is aimed at the screen
        wiimote = wm(1, {"D-Pad/Down": "Square"})
    elif kind == "classic":
        gc = pad(1, {"D-Pad/Down": "Square"})
        wiimote = wm(1, {"Classic/Buttons/B": "Circle", "Classic/Buttons/A": "Cross", "Classic/D-Pad/Up": "`Pad N`", "Classic/D-Pad/Down": "`Pad S`", "Classic/D-Pad/Right": "`Pad E`"}, ext=2)
    else:
        gc = pad(1, {"D-Pad/Down": "Square"})
        m = {"Buttons/B": "Circle", "Buttons/A": "Cross", "D-Pad/Up": "`Pad N`", "D-Pad/Down": "`Pad S`", "D-Pad/Right": "`Pad E`"}
        if kind == "wmptr":   # the pointer on, centered: the remote reports a valid IR position
            m.update({"IR/Up": "`Right Y+`", "IR/Down": "`Right Y-`", "IR/Left": "`Right X-`", "IR/Right": "`Right X+`"})
        else:   # pointed away (IR hidden): its D-pad, A and B are keys (Q9: an aimed remote's D-pad moves nothing)
            m["IR/Hide"] = "1"
        wiimote = wm(1, m, ext=1 if kind == "nunchuk" else None)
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


def play(sock, steps):
    """The steps of a flow or of a PB_SCENARIOS entry: a pause in seconds, or (DSU button, value)."""
    for s in steps:
        if isinstance(s, float):
            time.sleep(s)
        else:
            sock.sendto(f"{s[0]}={s[1]}".encode(), ("127.0.0.1", DSU_PORT_CONTROL))


def analyze(tty, warm=1):
    """{page: ('ok'|'FAIL', why)} from a tty.log, plus the BD counts (shown0: B on a hidden focus, shown1: on a lit one).
    A B left its page when a page change by a Back ("EF ... back=1") follows it before the next B or tour page (a Back
    over a Mii waits a few frames). Each first B also says who moved the focus on its page before it: "moved by srcN"
    (another controller's key, the shared focus), "own key" (its own), or "no key"."""
    lines = Path(tty).read_text(errors="replace").splitlines() if Path(tty).exists() else []
    pages, cur, stats, last = [], None, {"shown0": 0, "shown1": 0, "bd": 0}, None
    for line in lines:
        m = re.search(r"TP page=(\d+)", line)
        if m:
            cur = {"page": int(m.group(1)), "first": None, "keys": []}
            pages.append(cur)
            last = None
            continue
        m = re.search(r"KD src=(\d+) dir=(\d+)", line)
        if m:
            if cur is not None and cur["first"] is None and m.group(2) != "0":
                cur["keys"].append(int(m.group(1)))
            continue
        m = re.search(r"BD src=(\d+) shown=(\d)", line)
        if m:
            stats["bd"] += 1
            stats["shown" + m.group(2)] += 1
            last = {"src": int(m.group(1)), "shown": int(m.group(2)), "left": False}
            if cur is not None and cur["first"] is None:
                last["by"] = ("own key" if cur["keys"][-1] == last["src"] else "moved by src%d" % cur["keys"][-1]) if cur["keys"] else "no key"
                cur["first"] = last
            continue
        if last is not None and re.search(r"EF frame=\d+ sub=\d+ back=1", line):
            last["left"] = True
    res = []
    for p in pages[warm:]:   # the first pages open while Dolphin is still starting (and an extension still plugs in): presses may not have begun
        f = p["first"]
        if f is None:
            res.append((p["page"], "FAIL", "no B arrived while the page was open"))
            continue
        why = "src%d on a %s focus, %s" % (f["src"], "lit" if f["shown"] else "hidden", f["by"])
        res.append((p["page"], "ok", why) if f["left"] else (p["page"], "FAIL", "first B (%s) did not leave" % why))
    return res, stats


# The real flow, the way a person gets there: the autoinput script opens the parent page only, then the tested controller
# makes its way in (moves, A) and presses B.
# frames: MenuContext.h FrameIndices (1 Main, 3 Current ISO, 4 Settings, 7 Options, 11 Players), subs: OptionsFrame.h (4 Memory, 9 ISO Info)
# keys: from the page's default button, where every controller starts (Q7: the focus is lit when the page opens, and the
# first press moves it). A Classic Controller's remote is aimed, but a pointer that has not moved since the page opened
# takes no focus (hover), so it starts there too. The first KD line ("KD src= dir= sel= shown= on=") must say shown=1.
# pointer: the steps of a wmptr run, whose aimed remote's D-pad moves nothing (Q9): its A is a press on the button under
# the pointer, and the page that opens (EF) says which button that was. None: the flow has no pointer way.
Flow = namedtuple("Flow", "boot script enter parent keys pointer")


def taps(keys, hold=0.12, gap=1.5):
    """The steps (see PB_SCENARIOS) that press and let go each key in turn."""
    return [s for k in keys for s in ((k, 1), hold, (k, 0), gap)]


def tour(page):
    return f"menutourgap {FLOW_GAP}\nmenutour {page}\n"


FLOWS = {
    # Settings > System: the focus starts on the System tab, the last tab on the right: Down keeps the column
    # (rule C, MENU_PLAN 5) and lands on Memory, the right end of the Advanced, Achievements, Memory row.
    "memory": Flow("none", tour(1), (7, 4), 4, ["DD", "A"], None),
    # Main has no tour page: from Load ISO, Down to Current ISO, Settings, Players.
    "players": Flow("none", "\n", (11, 0), 1, ["DD", "DD", "DD", "A"], None),
    # Current ISO opens only with a game loaded (MainFrame.cpp requireLoadedIso): the run boots one, which stops for the
    # menu at vblank 120. ActionPages.h CUR_ACTS: from Restart Game, Down to Swap CD, Load MemCards, Save MemCards, Show
    # ISO Info. The pointer: from where it starts (320, 191) to the middle of Show ISO Info (160, 290), by the stick's
    # 344 and 276 px per unit.
    "iso": Flow("spyro", "menuopen 120 16\n", (7, 9), 3, ["DD", "DD", "DD", "DD", "A"],
                [("CL", 160 / 344), ("CD", 99 / 276), 1.0, *taps(["A"])]),
}
POINTER = ("wmptr", "classic")   # aimed at the screen; wm and nunchuk point away (IR/Hide)


def flow_steps(kind, flow):
    """The steps that take a controller type into the flow's page, or None when it has no way there."""
    return FLOWS[flow].pointer if kind == "wmptr" else taps(FLOWS[flow].keys)


def analyze_flow(tty, kind, flow):
    """(ok, why): the first key found the focus lit (a pointer has no key), the presses entered the page, and the FIRST B
    after that left it for its parent."""
    enter, parent = FLOWS[flow].enter, FLOWS[flow].parent
    lines = Path(tty).read_text(errors="replace").splitlines() if Path(tty).exists() else []
    entered, seen, after_b, first_kd = False, [], None, None
    for l in lines:
        m = re.search(r"EF frame=(\d+) sub=(\d+) back=(\d)", l)
        if m:
            e = tuple(map(int, m.groups()))
            seen.append(e)
            entered = entered or (e[:2] == enter and not e[2])
            if after_b is not None:
                after_b.append(e)
            continue
        m = re.search(r'KD src=\d+ dir=\d+ sel=\d+ shown=(\d) on="([^"]*)"', l)
        if m and first_kd is None:
            first_kd = (int(m.group(1)), m.group(2))
        elif entered and "BD src=" in l:
            if after_b is not None:
                break   # the second B: only the first counts
            after_b = []
    if kind != "wmptr" and (first_kd is None or not first_kd[0]):
        return False, "the first key found no lit focus (shown, button: %s)" % (first_kd,)
    if not entered:
        return False, "the presses never entered the page (page changes: %s)" % seen
    if after_b is None:
        return False, "the page was entered but no B arrived"
    if not any(f == parent and b for f, _, b in after_b):
        return False, "entered by A, the first B did not leave it for its parent (page changes: %s)" % seen
    return True, "entered by A, the first B left it for its parent"


# The Players board (PlayersFrame.cpp) with a remote aimed at the screen. The debug build logs "PD drag" (a framework
# drag began, InputManager.cpp), "PB why=pressed|released|offscreen" (a pointer B ran: on its press, or a waiting B let
# go on / off the screen), "PM mark=" (whose focus mark the board draws: 0 the pointer's only, 1 the pad's too) and every
# page change.
#  - A pointer B is Back on its press (Monty 2026-12-11), except over something A+B picks up (a Mii coin here,
#    Frame::dragAt): there it waits for the A of a drag (mark_pointer_wait); let go with no A it is a Back. The pointer
#    leaving the screen does not end the wait (Q14, 2026-12-10): B let go off the screen is the Back, an A that joins it
#    off the screen is a drag's (no Back). Driven on the wmptr remote, whose pointer starts at x 320, y 191.
#  - A pad's press, with the remote aimed, draws the pad's focus mark as well (gc kind: a pad plus a remote that points).
# scenario: (kind, steps, the events the page must log in order: only the kinds named here are compared). A step is a pause in
# seconds or (DSU button, value): 1|0, or a stick's deflection 0..1.
PLAYERS_FRAME, CONFIGURE_INPUT_FRAME = 11, 5   # MenuContext.h FrameIndices
PB_X, PB_Y = 0.78, 0.42   # stick deflections (left, down) that put the pointer over the first Mii coin (344 and 276 px per unit)
PB_SCENARIOS = {
    # B and A held together are a drag: no Back. B tapped afterwards over the same spot is a Back.
    "drag_then_tap": ("wmptr", [("CL", PB_X), ("CD", PB_Y), 1.0, ("B", 1), 0.3, ("A", 1), 0.6, ("A", 0), ("B", 0), 2.0, ("B", 1), 0.15, ("B", 0), 2.0, ("CL", 0), ("CD", 0)],
                      ["PD", "PB released", "LEFT"]),
    # B held, the pointer moves off the screen (full left) and back: still no Back; then off again and B let go there:
    # the Back (Q14: leaving the screen is no let-go; letting go off the screen is).
    "leave_while_held": ("wmptr", [("CL", PB_X), ("CD", PB_Y), 1.0, ("B", 1), 0.3, ("CL", 1), 1.5, ("CL", PB_X), 1.5,
                                   ("CL", 1), 1.0, ("B", 0), 2.0, ("CL", 0), ("CD", 0)],
                         ["PB offscreen", "LEFT"]),
    # B held, the pointer leaves the screen, A joins it there (a drag's A+B), both let go off the screen, back on: no Back
    "join_while_off": ("wmptr", [("CL", PB_X), ("CD", PB_Y), 1.0, ("B", 1), 0.3, ("CL", 1), 1.0, ("A", 1), 0.5, ("A", 0),
                                 ("B", 0), 1.0, ("CL", PB_X), 2.0, ("CL", 0), ("CD", 0)],
                       []),
    # B held over no Mii (the pointer where it starts): the Back on the press ("PB pressed"), not when let go
    "press_on_nothing": ("wmptr", [1.0, ("B", 1), 1.5, ("B", 0), 2.0],
                         ["PB pressed", "LEFT"]),
    # a pad's Down while the remote is aimed: the pad's mark appears (a Dolphin screenshot of it goes to the run folder)
    "pad_mark": ("gc", [1.0, ("DD", 1), 0.15, ("DD", 0), 1.0, ("TOUCH", 1), 0.3, ("TOUCH", 0), 1.0],
                 ["PM 0", "PM 1"]),
    # the same on a page with one shared focus that is not the Players board (Configure Input, page 20): the pad's focus stays shown
    "shared_pad_focus": ("gc", [1.0, ("DD", 1), 0.15, ("DD", 0), 1.0, ("DD", 1), 0.15, ("DD", 0), 1.0],
                         ["FS 0", "FS 1"], 20, CONFIGURE_INPUT_FRAME),
}


FS_START = "FS at the first key"


def analyze_pb(tty, scenario):
    """(ok, why): after the scenario's tour page opened, the events of the scenario's kinds happen in its order and no others.
    An FS line is logged only when the focus changes, so the page can open with none, or settle after it opened: the state
    the first key finds (FS_START) is the first FS event, wherever its line is, and each change after it is one more."""
    want = PB_SCENARIOS[scenario][2]
    frame = PB_SCENARIOS[scenario][4] if len(PB_SCENARIOS[scenario]) > 4 else PLAYERS_FRAME
    kinds = {w.split()[0] for w in want} | {"LEFT", "PB"}   # a pointer Back nobody expected is always a failure
    lines = Path(tty).read_text(errors="replace").splitlines() if Path(tty).exists() else []
    got, seen_tp, fs_start = [], False, None
    for l in lines:
        if (m := re.search(r"FS shown=([01])", l)) and FS_START not in got:
            fs_start = "FS " + m.group(1)   # also before the page opened: it is the state the page opens with
            continue
        if "TP page=" in l:
            seen_tp = True
        elif not seen_tp:
            continue
        elif "KD src=" in l:
            if FS_START not in got:
                got.append(FS_START)
        elif "PD drag" in l:
            got.append("PD")
        elif (m := re.search(r"PB why=(\w+)", l)):
            got.append("PB " + m.group(1))
        elif (m := re.search(r"PM mark=([01])", l)):   # 2, no remote aimed, is the page still starting up
            got.append("PM " + m.group(1))
        elif (m := re.search(r"FS shown=([01])", l)):
            got.append("FS " + m.group(1))
        elif (m := re.search(r"EF frame=(\d+)", l)) and int(m.group(1)) != frame:
            got.append("LEFT")
    got = [fs_start or "FS none" if g == FS_START else g for g in got]
    got = [g for g in got if g.split()[0] in kinds]
    if got != want:
        return False, "events %s, expected %s" % (got, want)
    return True, "events %s" % got


def run_pb(a, scenario):
    kind, steps = PB_SCENARIOS[scenario][:2]
    page = PB_SCENARIOS[scenario][3] if len(PB_SCENARIOS[scenario]) > 3 else 18

    run = f"mbr_{a.name}_{kind}_pb_{scenario}"
    ok, why = run_one(a, kind, "flow", run=run, script=tour(page), steps=steps, check=lambda out: analyze_pb(out / "tty.log", scenario))
    print(f"== {kind} {scenario}: {'ok' if ok else 'FAIL'}: {why} -> {RUNS / run}")
    return ok


def run_flow(a, kind, flow):
    # the B under test, then two more in case a slow frame ate it (the first must do it)
    steps = flow_steps(kind, flow) + taps([TESTED_B] * 3, 0.15, 2.5)
    run = f"mbr_{a.name}_{kind}_flow_{flow}"
    ok, why = run_one(a, kind, "flow", run=run, boot=FLOWS[flow].boot, script=FLOWS[flow].script, steps=steps,
                      check=lambda out: analyze_flow(out / "tty.log", kind, flow))
    print(f"== {kind} flow {flow}: {'ok' if ok else 'FAIL'}: {why} -> {RUNS / run}")
    return ok


def run_one(a, kind, mode, run=None, boot="none", script=None, steps=None, check=None):
    """One Dolphin run. steps (with the autoinput script that opens their page, and check to judge the run) are played once;
    without them, the tour: a press of every type and mode on each page."""
    run = run or f"mbr_{a.name}_{kind}_{mode}"
    prof = f"mbr_{a.name}"
    out = RUNS / run
    out.mkdir(parents=True, exist_ok=True)
    for f in ("verdict.json", "verdict.txt"):
        (out / f).unlink(missing_ok=True)
    inp = out / "input.txt"
    warm = 3 if kind in EXTENSIONS else 1   # tour pages that only warm up: not judged (an extension takes about 5 s to plug in)
    if steps:
        inp.write_text(script)
    else:
        inp.write_text(f"menutourgap {a.gap}\nmenutour {' '.join(['6', '7', '8'][:warm])} {' '.join(a.pages.split(','))}\n")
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
    # the server's and the driver's logs are .txt: wsx.sh run deletes the run folder's *.log as it starts (2026-12-11)
    server = subprocess.Popen([sys.executable, "-u", REPO / "scripts/dsu_pad.py", "serve"], stdout=open(out / "dsu.txt", "w"), stderr=subprocess.STDOUT)
    # Dolphin's WIIMOTE log says "Switching to Extension N" when the emulated remote attaches its extension
    py_dir = Path(sys.executable).parent   # this Python first on wsx.sh's PATH, as an MSYS path (wsx.sh's collect steps need one)
    py_msys = "/" + py_dir.drive[0].lower() + py_dir.as_posix()[2:] if py_dir.drive else py_dir.as_posix()
    env = dict(__import__("os").environ, WSX_PROFILE=prof, PATH=py_msys + ":" + __import__("os").environ["PATH"],
               DOLPHIN_ARGS=__import__("os").environ.get("MBR_DARGS", "-C Logger.Logs.WIIMOTE=True"))
    cmd = [BASH, (REPO / "scripts/wsx.sh").as_posix(), "run", run, "--realtime", "--dol", Path(a.dol).resolve().as_posix(),
           "--autoboot", boot, "--input", inp.as_posix(), "--secs", str(a.secs), "--nodump", "--env", "FRAMES_DUMP=False", "--set", "PadAutoAssign=1"]
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    t0 = time.time()
    log = open(out / "driver.txt", "w")
    proc = subprocess.Popen(cmd, cwd=REPO, env=env, stdout=log, stderr=subprocess.STDOUT)
    try:
        time.sleep(a.start)   # Dolphin and the menu come up; presses before that go nowhere
        # tty.log exists only after the run (the app writes it on exit), so there is no live "the page is up" signal:
        # wait for Dolphin to start polling the pad (the DSU client connects), plug the extension in, and a flow waits
        # FLOW_BOOT s from the connection for the menu and the tour page. The tour stays FLOW_GAP frames, longer than the
        # presses take, and a game that stopped for the menu (the iso flow) stays; a flow that missed its page fails in analyze_flow ("never entered"), it cannot pass by luck.
        if steps or kind in EXTENSIONS:
            while proc.poll() is None and "asks 0x100002" not in (out / "dsu.txt").read_text(errors="replace"):
                time.sleep(0.5)
        if kind in EXTENSIONS:
            time.sleep(PLUG_AFTER)
            sock.sendto(b"Y=1", ("127.0.0.1", DSU_PORT_CONTROL))   # plug the extension in (held); libogc handshakes it
            time.sleep(5)
        if steps:
            time.sleep(FLOW_BOOT - (PLUG_AFTER + 5 if kind in EXTENSIONS else 0))
            play(sock, steps)
        while not steps and proc.poll() is None:
            press(sock, MOVER_DOWN if mode == "other" else TESTED_DOWN, 0.12)
            time.sleep(0.4)
            press(sock, TESTED_B, 0.15)
            time.sleep(0.9)
    finally:
        proc.wait()
        server.terminate()
        shots = profdir / "ScreenShots"
        if shots.is_dir():   # a SHOT press in a scenario (the pad's mark): keep the pictures with the run
            shutil.copytree(shots, out / "shots", dirs_exist_ok=True)
        sh(REPO / "scripts/profile.sh", "rm", prof)
    if check:
        return check(out)
    res, stats = analyze(out / "tty.log", warm)
    bad = [r for r in res if r[1] != "ok"]
    # "other" proves the shared focus only on pages where the mover's key came before the first B: a run with none
    # exercised nothing (the B and the mover's Down did not arrive in that order on any page)
    n_moved = sum("moved by" in why for _, st, why in res if st == "ok")
    if mode == "other" and res and not n_moved:
        bad.append(("-", "FAIL", "no page had another controller's key before the first B"))
    print(f"   {n_moved} of {len(res)} pages: the first B came after another controller moved the focus")
    print(f"== {kind} {mode}: {len(res) - len(bad)}/{len(res)} pages left on the first B "
          f"({stats['bd']} B delivered: {stats['shown0']} on a hidden focus, {stats['shown1']} on a lit one; {time.time() - t0:.0f} s) -> {out}")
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
    ap.add_argument("--flows", default="", help="memory,iso,players: reach the page by a controller's own presses (see FLOWS), then B; replaces the tour")
    ap.add_argument("--pb", default="", help="the Players board with a remote aimed (%s), replaces the other runs" % ",".join(PB_SCENARIOS))
    ap.add_argument("--modes", default="other,same")
    ap.add_argument("--pages", default=DEFAULT_PAGES)
    ap.add_argument("--gap", type=int, default=180, help="menu frames each tour page stays")
    ap.add_argument("--secs", type=int, default=0, help="wall limit per run (default: from the pages)")
    ap.add_argument("--start", type=float, default=0.0, help="wall seconds before the first press")
    a = ap.parse_args()
    if not a.secs and (a.flows or a.pb):
        a.secs = 150
    if a.pb:
        ok = all([run_pb(a, s) for s in a.pb.split(",")])
        print("RESULT:", "the Players board behaves" if ok else "FAIL")
        return 0 if ok else 1
    if not a.secs:
        a.secs = 60 + a.gap * (a.pages.count(",") + 4) // 60 + 30
    ok, ran = True, 0
    for kind in a.types.split(","):
        if kind not in TYPES:
            sys.exit(f"unknown type {kind}; one of {', '.join(TYPES)}")
        for flow in filter(None, a.flows.split(",")):
            if flow_steps(kind, flow) is None:
                print(f"== {kind} flow {flow}: not run, an aimed remote's D-pad moves nothing (Q9) and the flow has no pointer steps")
                continue
            ok &= run_flow(a, kind, flow)
            ran += 1
        for mode in ([] if a.flows else a.modes.split(",")):
            mode = MODE_ALIASES.get(mode, mode)
            if mode not in ("same", "other"):
                sys.exit(f"unknown mode {mode}; same or other")
            if mode == "other" and kind in POINTER:
                print(f"== {kind} other: not run, the pointer takes the focus to the button it hovers")
                continue
            ok &= run_one(a, kind, mode)
            ran += 1
    if not ran:
        print("RESULT: FAIL: none of the runs asked for exists")
        return 1
    print("RESULT:", "every page left on the first B" if ok else "FAIL: a page kept the first B")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
