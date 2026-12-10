#!/usr/bin/env python3
"""Scripted Wii Remote pointers for unattended Dolphin runs (wsx.sh menu --pointer FILE).

A DSU (cemuhook) UDP server with up to 4 pads, one per emulated Wii Remote. Dolphin's DSU
client reads pad N as DSUClient/N/wspointer; the profile maps that pad's right stick to the
remote's IR (pointer) and its face buttons to the remote's buttons. A step file drives it, so
no keyboard, mouse or window focus is ever used.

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
                  the 848 wide screen). Shows the pointer.
  stick=SX,SY     raw IR stick, -1..1 (SX right, SY down): calibration only
  press B [S]     press and let go after S seconds (default 0.15); B is A B 1 2 Minus Plus Home
                  Up Down Left Right, or several joined with '+' (A+B)
  hold B          press and keep held (A+B: both); "release" lets go
  release [B]     let go of B, or of every button
  hide | show     the pointer leaves the screen (IR invalid) / comes back where it was
A remote's pointer is hidden until its first aim= or stick= (so it hovers nothing before that).
Allow 0.1-0.3 s between an aim and a press: the IR is smoothed over a few frames.

Calibration (menu pixels from IR stick values): CAL below, measured with frame dumps
(Docs: .claude/skills/wiistation-diagnostics/references/unattended-run.md, "Wii Remote pointers").
"""
import argparse
import bisect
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

# Calibration: (raw stick, libogc ir.x / ir.y at WPAD_SetVRes 640x480) measured points, piecewise
# linear between them. ir.x is the menu x on a 4:3 screen; 16:9 menus use ir.x*848/640-104
# (CursorManager.cpp pointerX). Filled in from the frame-dump measurement (see the docstring).
CAL_X = [(-1.0, 0.0), (1.0, 640.0)]
CAL_Y = [(-1.0, 0.0), (1.0, 480.0)]


def interp(table, v, inverse=False):
    """Piecewise linear: stick -> ir (or ir -> stick with inverse); the end segments extend."""
    pts = [(b, a) for a, b in table] if inverse else list(table)
    xs = [p[0] for p in pts]
    i = min(max(bisect.bisect_right(xs, v), 1), len(pts) - 1)
    (x0, y0), (x1, y1) = pts[i - 1], pts[i]
    return y0 + (y1 - y0) * (v - x0) / (x1 - x0)


def menu_to_ir(x, y, screenmode=0):
    """Menu pixel -> libogc ir.x/ir.y (vres 640x480). 16:9 menus: x = ir.x*848/640 - 104."""
    return ((x + 104) * 640 / 848 if screenmode else x), y


def ir_to_stick(irx, iry):
    return interp(CAL_X, irx, True), interp(CAL_Y, iry, True)


def menu_to_stick(x, y, screenmode=0):
    return ir_to_stick(*menu_to_ir(x, y, screenmode))


# libogc's IR smoothing (wiiuse/ir.c apply_ir_smoothing): a move of 8 camera units or more leaves
# the pointer exactly 8 units short of the target, along the move; a smaller one creeps in at 1/4
# per report and stops within 2.5 units. 8 camera units are 8*640/560 = 9.14 ir pixels (4:3 IR
# box 560x420 to vres 640x480, both axes). So an aim first goes OVERSHOOT past the target along
# the move (the pointer lands on the target), then settles on the target itself (inside the dead
# zone: it stays). After a hide (8+ reports without IR) the pointer snaps, so no overshoot.
SMOOTH_PX = 8 * 640 / 560
OVERSHOOT = SMOOTH_PX + 0.1
SETTLE_S = 0.1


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
            elif low.startswith(("aim=", "stick=")):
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


def axis(v):
    """-1..1 to a DSU stick byte (128 = centre; Dolphin reads + as (b-128)/127, - as (b-128)/128)."""
    v = max(-1.0, min(1.0, v))
    return max(0, min(255, int(round(128 + v * (127 if v >= 0 else 128)))))


class Remote:
    def __init__(self):
        self.buttons, self.sx, self.sy, self.hidden = set(), 0.0, 0.0, True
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
            b, sx, sy, hidden = set(r.buttons), r.sx, r.sy, r.hidden
        self.counter += 1
        s1 = (0x01 if hidden else 0) | (0x10 if "PadN" in b else 0) | (0x20 if "PadE" in b else 0) | \
             (0x40 if "PadS" in b else 0) | (0x80 if "PadW" in b else 0)
        s2 = (0x04 if "L1" in b else 0) | (0x08 if "R1" in b else 0) | (0x10 if "Triangle" in b else 0) | \
             (0x20 if "Circle" in b else 0) | (0x40 if "Cross" in b else 0) | (0x80 if "Square" in b else 0)
        an = lambda n: 255 if n in b else 0  # noqa: E731
        body = self.port_info(slot)
        body += struct.pack("<BIBBBB", 1, self.counter, s1, s2, 1 if "PS" in b else 0, 0)
        # sticks: left centred; right X = pointer right, right Y byte above 128 = "Right Y+" = IR up
        body += struct.pack("<BBBB", 128, 128, axis(sx), axis(-sy))
        body += bytes([an("PadW"), an("PadS"), an("PadE"), an("PadN"), an("Square"), an("Cross"),
                       an("Circle"), an("Triangle"), an("R1"), an("L1"), 0, 0])
        body += bytes(12)
        body += struct.pack("<Q6f", int(time.time() * 1e6), 0.0, 1.0, 0.0, 0.0, 0.0, 0.0)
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
    if action == "aim":
        tx, ty = menu_to_ir(*args, screenmode)
        note = ""
        snap = r.hidden and time.monotonic() - r.hidden_at > 0.2
        if not snap and r.ir is not None:
            dx, dy = tx - r.ir[0], ty - r.ir[1]
            d = (dx * dx + dy * dy) ** 0.5
            if d > 0.5:
                ox, oy = tx + dx / d * OVERSHOOT, ty + dy / d * OVERSHOOT
                with server.lock:
                    r.sx, r.sy = ir_to_stick(ox, oy)
                    r.hidden = False
                note = f"overshoot ir {ox:.1f},{oy:.1f}, "
                time.sleep(SETTLE_S)
        with server.lock:
            r.sx, r.sy = ir_to_stick(tx, ty)
            r.hidden, r.ir = False, (tx, ty)
        note += f"ir {tx:.1f},{ty:.1f} stick {r.sx:+.3f},{r.sy:+.3f}" + (" (snap)" if snap else "")
        log(f"t={t:7.2f} remote={remote} aim {args[0]:g},{args[1]:g} -> {note}")
        return
    with server.lock:
        if action == "stick":
            r.sx, r.sy = args
            r.hidden = False
            r.ir = (interp(CAL_X, args[0]), interp(CAL_Y, args[1]))
            note = f"-> ir {r.ir[0]:.1f},{r.ir[1]:.1f} (approx.)"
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
        if action == "aim":
            extra = " -> stick %+.3f,%+.3f" % menu_to_stick(*args, a.screenmode)
        print(f"{t:7.2f} remote={remote} {action} {args if args is not None else ''}{extra}")


def remote_ini(slot):
    dev = f"DSUClient/{slot}/{PAD}"
    return (f"Source = 1\nDevice = {dev}\n"
            "Buttons/A = Cross\nButtons/B = Circle\nButtons/1 = Square\nButtons/2 = Triangle\n"
            "Buttons/- = L1\nButtons/+ = R1\nButtons/Home = PS\n"
            "D-Pad/Up = `Pad N`\nD-Pad/Down = `Pad S`\nD-Pad/Left = `Pad W`\nD-Pad/Right = `Pad E`\n"
            "IR/Up = `Right Y+`\nIR/Down = `Right Y-`\nIR/Left = `Right X-`\nIR/Right = `Right X+`\n"
            "IR/Hide = Share\n")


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
