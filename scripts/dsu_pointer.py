#!/usr/bin/env python3
"""Scripted Wii Remote pointers for unattended Dolphin runs (wsx.sh menu --pointer FILE).

A DSU (cemuhook) UDP server with up to 4 pads, one per emulated Wii Remote. Dolphin's DSU
client reads pad N as DSUClient/N/wspointer; the profile turns on the remote's IR passthrough
and feeds the two sensor-bar dots from that pad's accelerometer floats (see DOT_SEP), and maps
its face buttons to the remote's buttons. A step file drives it, so no keyboard, mouse or
window focus is ever used.

The method and the wire format come from forward-reborn (tools/wiikit/inputs.py, DSUPad,
script_ini) and hbc-reborn (tools/dsu_pad.py); this copy serves 4 slots and reads steps.
scripts/dsu_pad.py (the GameCube pad of `wsx.sh menu --pad`) is a separate server and works
beside this one (both entries go into Config/DSUClient.ini).

Usage:
  dsu_pointer.py port                         print a free UDP port on 127.0.0.1
  dsu_pointer.py remotes STEPS                print the remotes the step file uses ("1,2")
  dsu_pointer.py profile USERDIR --port P --remotes 1,2
                                              Wii Remotes 1,2 on (Source=1) on pads 0,1 of this
                                              server, the others off; DSUClient.ini gets this
                                              server's entry (kept beside any other entry);
                                              background input on (Dolphin runs minimized)
  dsu_pointer.py serve --port P --steps STEPS [--screenmode N] [--log FILE]
                                              serve; the step clock starts when Dolphin first
                                              asks for pad data; serves until killed
  dsu_pointer.py plan STEPS [--screenmode N]  print what each step sends (no server)

Step file: one step per line, '#' comments. A line is
  TIME [remote=N] ACTION [ACTION ...]
TIME is seconds after Dolphin connects ("12.5"), or "+S" after the previous line's time.
remote= is 1..4 (default 1, and it stays for the following actions of that line).
Actions:
  aim=X,Y         point at menu pixel X,Y (0..640 x 0..480; with ScreenMode 1/2 X runs -104..744,
                  the 848 wide screen): the pointer is hidden for 0.2 s (unless it already is),
                  then appears exactly there (libogc snaps after a gap; see SNAP_HIDE_S).
                  While a button is held it does a move= instead (a drag must not drop the pointer)
  move=X,Y        turn the remote to X,Y without hiding the pointer: libogc's smoothing leaves it
                  up to 9 px short along the move (for drags and hover paths)
  raw=X,Y         the dots' midpoint in camera units, 0..1 (X right, Y down): calibration only
  press B [S]     press and let go after S seconds (default 0.15); B is A B 1 2 Minus Plus Home
                  Up Down Left Right, or several joined with '+' (A+B)
  hold B          press and keep held (A+B: both); "release" lets go
  release [B]     let go of B, or of every button
  hide | show     the pointer leaves the screen (IR invalid) / comes back where it was
A remote's pointer is hidden until its first aim=, move= or raw= (it hovers nothing before).
Give an aim 0.1-0.2 s before a press: the menu reads the remote once per frame.

Calibration: CAL_* below, measured with frame dumps by pointer_calib.py --fit (procedure and
numbers: .claude/skills/wiistation-diagnostics/references/unattended-run.md, "Wii Remote
pointers").
"""
import argparse
import configparser
import socket
import struct
import sys
import threading
import time
import zlib
from pathlib import Path

PAD = "wspointer"
UID = 0x57535054  # 'WSPT'
BUTTONS = {"A": "Cross", "B": "Circle", "1": "Square", "2": "Triangle", "MINUS": "L1", "PLUS": "R1",
           "HOME": "PS", "UP": "PadN", "DOWN": "PadS", "LEFT": "PadW", "RIGHT": "PadE"}

# The IR camera: Dolphin's IR passthrough (WiimoteEmu.cpp, GetPassthroughCameraPoints) puts the
# camera's dots exactly where its inputs say (x*1023, y*767, rounded; size*15, 0 = no dot) and
# keeps the remote level, so the pointer is a straight line of the dots' midpoint. The inputs
# are this pad's accelerometer floats (Dolphin clamps every input at >= 0, so the pad's sticks,
# -1..1, cannot carry them): dot 1 x = "Accel Right" (-x_g*9.80665), dot 2 x = "Accel Forward"
# (z_g*9.80665), both y = "Accel Down" (y_g*9.80665), both sizes = R2 (0 hides the pointer).
# RAW = (X, Y) is the dots' midpoint in camera units 0..1; the dots stand DOT_SEP apart.
DOT_SEP = 0.15
G = 9.80665
DOT_SIZE = 128            # R2 byte: 128/255*15 = size 8

# Calibration: libogc's ir.x/ir.y (WPAD_SetVRes 640x480) = A + B * raw, measured from frame dumps
# (pointer_calib.py --fit). ir.x is the menu x on a 4:3 menu; 16:9 menus (ScreenMode 1, 2) draw
# it at ir.x*848/640 - 104 (CursorManager.cpp pointerX).
CAL_AX, CAL_BX = 902.43, -1166.67     # measured 2026-12-09 (9 points, residuals <= 0.4 px)
CAL_AY, CAL_BY = -323.73, 874.44     # (model from libogc ir.c: 904 - 1169.1*X, -324.6 + 876.6*Y)


def raw_to_ir(x, y):
    return CAL_AX + CAL_BX * x, CAL_AY + CAL_BY * y


def ir_to_raw(irx, iry):
    return (irx - CAL_AX) / CAL_BX, (iry - CAL_AY) / CAL_BY


def menu_to_ir(x, y, screenmode=0):
    """Menu pixel -> libogc ir.x/ir.y (vres 640x480)."""
    return ((x + 104) * 640 / 848 if screenmode else x), y


def menu_to_raw(x, y, screenmode=0):
    return ir_to_raw(*menu_to_ir(x, y, screenmode))


# libogc's IR smoothing (wiiuse/ir.c apply_ir_smoothing) leaves a pointer that moved up to 8
# camera units (8*640/560 = 9.1 ir pixels) short of where the remote points, along the move.
# After 8 or more reports without IR (a hide) it snaps to the point exactly. So aim= hides the
# pointer for SNAP_HIDE_S, then shows it on the target; move= turns the remote without a hide
# (for a drag, and it is what aim= does while a button is held).
SNAP_HIDE_S = 0.2


# ---- step file ---------------------------------------------------------------------------------

def parse_buttons(word, where):
    names = [w.strip().upper() for w in word.split("+")]
    for n in names:
        if n not in BUTTONS:
            sys.exit(f"{where}: unknown button {n!r} (A B 1 2 Minus Plus Home Up Down Left Right)")
    return [BUTTONS[n] for n in names]


def parse(path):
    """[(time, remote, action, args)] in file order."""
    steps, t_prev = [], 0.0
    for no, raw in enumerate(Path(path).read_text().splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        where = f"{path}:{no}"
        words = line.split()
        tw = words.pop(0)
        try:
            t = t_prev + float(tw[1:]) if tw.startswith("+") else float(tw)
        except ValueError:
            sys.exit(f"{where}: a line starts with a time (seconds, or +S), not {tw!r}")
        t_prev, remote = t, 1
        if not words:
            sys.exit(f"{where}: no action")
        while words:
            w = words.pop(0)
            low = w.lower()
            if low.startswith("remote="):
                remote = int(w[7:])
                if not 1 <= remote <= 4:
                    sys.exit(f"{where}: remote is 1..4")
            elif low.startswith(("aim=", "move=", "raw=")):
                key, _, val = w.partition("=")
                try:
                    a, b = (float(v) for v in val.split(","))
                except ValueError:
                    sys.exit(f"{where}: {key}=X,Y")
                steps.append((t, remote, key.lower(), (a, b)))
            elif low in ("press", "hold"):
                if not words:
                    sys.exit(f"{where}: {low} needs a button")
                btn = parse_buttons(words.pop(0), where)
                hold = 0.15
                if low == "press" and words and words[0].replace(".", "", 1).isdigit():
                    hold = float(words.pop(0))
                steps.append((t, remote, low, (btn, hold)))
            elif low == "release":
                btn = parse_buttons(words.pop(0), where) if words and words[0].upper().split("+")[0] in BUTTONS else None
                steps.append((t, remote, "release", btn))
            elif low in ("hide", "show"):
                steps.append((t, remote, low, None))
            else:
                sys.exit(f"{where}: unknown action {w!r}")
    return steps


# ---- the server --------------------------------------------------------------------------------

def message(mtype, body):
    raw = struct.pack("<4sHHII", b"DSUS", 1001, 4 + len(body), 0, UID) + struct.pack("<I", mtype) + body
    return raw[:8] + struct.pack("<I", zlib.crc32(raw) & 0xFFFFFFFF) + raw[12:]


class Remote:
    def __init__(self):
        self.buttons, self.raw, self.hidden = set(), (0.5, 0.5), True
        self.ir = None             # where the pointer is (ir pixels), None while hidden
        self.hidden_at = time.monotonic()


class Server:
    def __init__(self, port, log):
        self.remotes = [Remote() for _ in range(4)]
        self.lock, self.done, self.log = threading.Lock(), threading.Event(), log
        self.clients = {}          # addr -> (slots, last request time)
        self.first = threading.Event()
        self.counter = 0
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", port))
        if hasattr(socket, "SIO_UDP_CONNRESET"):     # Windows: no ICMP "port unreachable" errors
            self.sock.ioctl(socket.SIO_UDP_CONNRESET, False)
        self.sock.settimeout(0.004)
        self.thread = threading.Thread(target=self._serve, daemon=True)
        self.thread.start()

    def port_info(self, slot):
        return struct.pack("<BBBB6sB", slot, 2, 2, 2, bytes([0, 0, 0, 0, 0, 1 + slot]), 5)

    def pad_data(self, slot):
        with self.lock:
            r = self.remotes[slot]
            b, (rx, ry), hidden = set(r.buttons), r.raw, r.hidden
        self.counter += 1
        s1 = (0x10 if "PadN" in b else 0) | (0x20 if "PadE" in b else 0) | \
             (0x40 if "PadS" in b else 0) | (0x80 if "PadW" in b else 0)
        s2 = (0x04 if "L1" in b else 0) | (0x08 if "R1" in b else 0) | (0x10 if "Triangle" in b else 0) | \
             (0x20 if "Circle" in b else 0) | (0x40 if "Cross" in b else 0) | (0x80 if "Square" in b else 0)
        an = lambda n: 255 if n in b else 0  # noqa: E731
        body = self.port_info(slot)
        body += struct.pack("<BIBBBB", 1, self.counter, s1, s2, 1 if "PS" in b else 0, 0)
        body += struct.pack("<BBBB", 128, 128, 128, 128)       # sticks centred
        body += bytes([an("PadW"), an("PadS"), an("PadE"), an("PadN"), an("Square"), an("Cross"),
                       an("Circle"), an("Triangle"), an("R1"), an("L1"), 0 if hidden else DOT_SIZE, 0])
        body += bytes(12)
        # the IR dots (see DOT_SEP): Accel Right = -x_g*G, Accel Forward = z_g*G, Accel Down = y_g*G
        body += struct.pack("<Q6f", int(time.time() * 1e6), -(rx - DOT_SEP / 2) / G, ry / G,
                            (rx + DOT_SEP / 2) / G, 0.0, 0.0, 0.0)
        return message(0x100002, body)

    def _serve(self):
        next_send = 0.0
        while not self.done.is_set():
            try:
                data, addr = self.sock.recvfrom(1024)
                if len(data) >= 20 and data[:4] == b"DSUC":
                    mtype = struct.unpack_from("<I", data, 16)[0]
                    if mtype == 0x100000:
                        self.sock.sendto(message(0x100000, struct.pack("<HH", 1001, 0)), addr)
                    elif mtype == 0x100001:
                        n = struct.unpack_from("<I", data, 20)[0]
                        for slot in data[24:24 + min(n, 4)]:
                            if slot < 4:
                                self.sock.sendto(message(0x100001, self.port_info(slot) + b"\x00"), addr)
                    elif mtype == 0x100002 and len(data) >= 22:
                        flags, slot = data[20], data[21]
                        slots = (slot,) if flags & 1 and slot < 4 else (0, 1, 2, 3)
                        with self.lock:
                            new = addr not in self.clients
                            self.clients[addr] = (slots, time.monotonic())
                        if new:
                            self.log(f"client {addr[1]} reads pad {','.join(map(str, slots))}")
                        self.first.set()
            except (socket.timeout, BlockingIOError, ConnectionResetError):
                pass
            except OSError:
                if self.done.is_set():
                    return
            now = time.monotonic()
            if now >= next_send:
                next_send = now + 0.008
                with self.lock:
                    live = [(a, s) for a, (s, t) in self.clients.items() if now - t < 5]
                for a, slots in live:
                    for slot in slots:
                        try:
                            self.sock.sendto(self.pad_data(slot), a)
                        except OSError:
                            pass

    def close(self):
        self.done.set()
        self.thread.join(1)
        self.sock.close()


def apply(server, step, screenmode, log):
    t, remote, action, args = step
    r = server.remotes[remote - 1]
    if action in ("aim", "move"):
        tx, ty = menu_to_ir(*args, screenmode)
        raw = ir_to_raw(tx, ty)
        how = action
        if action == "aim" and r.buttons:
            how = "move (a button is held: no hide)"
        elif action == "aim" and not (r.hidden and time.monotonic() - r.hidden_at >= SNAP_HIDE_S):
            with server.lock:
                if not r.hidden:
                    r.hidden, r.hidden_at = True, time.monotonic()
            time.sleep(max(0.0, SNAP_HIDE_S - (time.monotonic() - r.hidden_at)))
        with server.lock:
            r.raw = raw
            r.hidden, r.ir = False, (tx, ty)
        log(f"t={t:7.2f} remote={remote} {how} {args[0]:g},{args[1]:g} -> ir {tx:.1f},{ty:.1f} raw {raw[0]:.4f},{raw[1]:.4f}")
        return
    with server.lock:
        if action == "raw":
            r.raw = args
            r.hidden = False
            r.ir = raw_to_ir(*args)
            note = f"-> ir {r.ir[0]:.1f},{r.ir[1]:.1f}"
        elif action in ("press", "hold"):
            r.buttons.update(args[0])
            note = ""
        elif action == "release":
            if args:
                r.buttons.difference_update(args)
            else:
                r.buttons.clear()
            note = ""
        else:
            if action == "hide" and not r.hidden:
                r.hidden_at = time.monotonic()
            r.hidden = action == "hide"
            note = ""
    log(f"t={t:7.2f} remote={remote} {action} {args if args is not None else ''} {note}".rstrip())
    if action == "press":
        time.sleep(args[1])
        with server.lock:
            r.buttons.difference_update(args[0])


def cmd_serve(a):
    steps = parse(a.steps)
    out = open(a.log, "a", buffering=1) if a.log else sys.stdout
    start = time.monotonic()

    def log(msg):
        out.write(f"{time.monotonic() - start:8.2f} {msg}\n")

    server = Server(a.port, log)
    log(f"DSU pointer pad '{PAD}' on 127.0.0.1:{a.port}, {len(steps)} steps, screenmode {a.screenmode}")
    if not server.first.wait(a.connect_timeout):
        log(f"no DSU client within {a.connect_timeout} s: Dolphin never asked for pad data")
        server.close()
        return 1
    t0 = time.monotonic()
    log(f"Dolphin connected: step clock starts (epoch {time.time():.3f})")
    for step in steps:
        delay = t0 + step[0] - time.monotonic()
        if delay > 0:
            time.sleep(delay)
        apply(server, step, a.screenmode, log)
    log("last step done; serving until killed" if a.linger < 0 else f"last step done; serving {a.linger} s more")
    try:
        server.done.wait(None if a.linger < 0 else a.linger)
    except KeyboardInterrupt:
        pass
    server.close()
    return 0


def cmd_port(a):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))
    print(s.getsockname()[1])
    s.close()


def cmd_remotes(a):
    print(",".join(str(r) for r in sorted({s[1] for s in parse(a.steps)})))


def cmd_plan(a):
    for t, remote, action, args in parse(a.steps):
        extra = ""
        if action in ("aim", "move"):
            extra = " -> raw %.4f,%.4f" % menu_to_raw(*args, a.screenmode)
        elif action == "raw":
            extra = " -> ir %.1f,%.1f" % raw_to_ir(*args)
        print(f"{t:7.2f} remote={remote} {action} {args if args is not None else ''}{extra}")


def remote_ini(slot):
    dev = f"DSUClient/{slot}/{PAD}"
    return (f"Source = 1\nDevice = {dev}\n"
            "Buttons/A = Cross\nButtons/B = Circle\nButtons/1 = Square\nButtons/2 = Triangle\n"
            "Buttons/- = L1\nButtons/+ = R1\nButtons/Home = PS\n"
            "D-Pad/Up = `Pad N`\nD-Pad/Down = `Pad S`\nD-Pad/Left = `Pad W`\nD-Pad/Right = `Pad E`\n"
            "IRPassthrough/Enabled = True\n"
            "IRPassthrough/Object 1 X = `Accel Right`\nIRPassthrough/Object 1 Y = `Accel Down`\n"
            "IRPassthrough/Object 1 Size = R2\n"
            "IRPassthrough/Object 2 X = `Accel Forward`\nIRPassthrough/Object 2 Y = `Accel Down`\n"
            "IRPassthrough/Object 2 Size = R2\n")


def cmd_profile(a):
    config = Path(a.userdir) / "Config"
    config.mkdir(parents=True, exist_ok=True)
    used = {int(r) for r in a.remotes.split(",") if r}
    text = "".join(f"[Wiimote{i}]\n" + (remote_ini(i - 1) if i in used else "Source = 0\nDevice = None/0/Unbound\n")
                   for i in range(1, 5)) + "[BalanceBoard]\nSource = 0\n"
    (config / "WiimoteNew.ini").write_text(text)
    entry = f"{PAD}:127.0.0.1:{a.port};"
    dsu = configparser.ConfigParser(interpolation=None, strict=False)
    dsu.optionxform = str
    dsu.read(config / "DSUClient.ini")
    if not dsu.has_section("Server"):
        dsu.add_section("Server")
    old = [e for e in dsu["Server"].get("Entries", "").split(";") if e and not e.startswith(PAD + ":")]
    dsu["Server"]["Enabled"] = "True"
    dsu["Server"]["Entries"] = "".join(e + ";" for e in old) + entry
    with open(config / "DSUClient.ini", "w") as f:
        dsu.write(f)
    ini = configparser.ConfigParser(interpolation=None, strict=False)
    ini.optionxform = str
    ini.read(config / "Dolphin.ini")
    if not ini.has_section("Input"):
        ini.add_section("Input")
    ini["Input"]["BackgroundInput"] = "True"
    with open(config / "Dolphin.ini", "w") as f:
        ini.write(f)
    print(f"{config}: Wii Remote(s) {sorted(used)} on DSU pad '{PAD}' port {a.port}, background input on")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("port").set_defaults(run=cmd_port)
    p = sub.add_parser("remotes")
    p.add_argument("steps")
    p.set_defaults(run=cmd_remotes)
    p = sub.add_parser("plan")
    p.add_argument("steps")
    p.add_argument("--screenmode", type=int, default=0)
    p.set_defaults(run=cmd_plan)
    p = sub.add_parser("profile")
    p.add_argument("userdir")
    p.add_argument("--port", type=int, required=True)
    p.add_argument("--remotes", default="1")
    p.set_defaults(run=cmd_profile)
    p = sub.add_parser("serve")
    p.add_argument("--port", type=int, required=True)
    p.add_argument("--steps", required=True)
    p.add_argument("--screenmode", type=int, default=0, help="the run's ScreenMode (1 and 2: 16:9 menu)")
    p.add_argument("--log")
    p.add_argument("--connect-timeout", type=float, default=120)
    p.add_argument("--linger", type=float, default=-1, help="serve S seconds after the last step (default: until killed)")
    p.set_defaults(run=cmd_serve)
    a = ap.parse_args()
    sys.exit(a.run(a) or 0)


if __name__ == "__main__":
    main()
