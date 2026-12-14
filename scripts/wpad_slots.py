"""Read libogc 3.1's six Wii Remote slots (wiiuse's wiimote_t) out of a running Dolphin, over its GDB stub.

    python scripts/wpad_slots.py PORT --elf build/WiiSXRX_debug.elf [--after 45] [--out FILE]

Start it first, then the run with the stub on, on the same free port (a port in a Windows excluded
range, `netsh interface ipv4 show excludedportrange protocol=tcp`, fails to bind and Dolphin then waits
at boot for ever with no frame and no error):

    port=$(python -c "import socket; s=socket.socket(); s.bind(('127.0.0.1',0)); print(s.getsockname()[1])")
    python scripts/wpad_slots.py $port --elf X.elf --out .runs/NAME_slots.txt &
    DOLPHIN_ARGS="-C Dolphin.General.GDBPort=$port" bash scripts/wsx.sh menu NAME --dol X.dol \
        --pointer scripts/pointer/four_remotes.txt --secs 60

With the stub on, Dolphin waits at boot until this attaches; it lets the DOL run, stops it once after
--after seconds, prints one line per slot and lets it run on. Per slot: the queue head (cmdq.first 0 =
no command queue: issue #40), the state (connected 0x10, handshake done 0x08) and the LED byte
(0x10 = LED 1 ... 0x80 = LED 4). struct wiimote_t offsets are libogc 3.1's on devkitPPC r50
(unid 0, cmdq 4, state 48, leds 52, btns 412); re-check them (offsetof) on another libogc.
The ELF gives the address of libwiiuse's static `__wm` (powerpc-eabi-nm from PATH or DEVKITPPC).
"""
import argparse
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import time

SLOTS = 6   # WPAD_MAX_DEVICES in libogc 3.1


class GDB:
    """Just enough of the GDB remote protocol for Dolphin's stub (as hbc-reborn's tests/dolphin use)."""

    def __init__(self, port, seconds):
        deadline = time.monotonic() + seconds
        while True:
            try:
                self.s = socket.create_connection(("127.0.0.1", port), 2)
                break
            except OSError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.5)
        self.s.settimeout(30)
        self.buf = b""

    def _packet(self):
        while True:
            m = re.search(rb"\$([^#]*)#[0-9a-fA-F]{2}", self.buf)
            if m:
                self.buf = self.buf[m.end():]
                self.s.sendall(b"+")
                return m[1].decode()
            chunk = self.s.recv(4096)
            if not chunk:
                raise OSError("GDB stub closed the connection")
            self.buf += chunk

    def send(self, data, reply=True):
        body = data.encode()
        self.s.sendall(b"$%s#%02x" % (body, sum(body) & 0xff))
        return self._packet() if reply else None

    def interrupt(self):
        self.s.sendall(b"\x03")
        self._packet()
        self.s.settimeout(1)   # Dolphin follows the stop reply with an empty packet: drop it
        try:
            while True:
                self._packet()
        except socket.timeout:
            pass
        self.s.settimeout(30)

    def read(self, addr, size):
        reply = self.send(f"m{addr:x},{size:x}")
        if len(reply) != size * 2:
            raise OSError(f"GDB stub read {addr:08x}: {reply!r}")
        return bytes.fromhex(reply)


def native(path):   # an MSYS path (drive letter as its first folder) for a Windows Python
    m = re.match(r"^/([a-zA-Z])/(.*)", path)
    return f"{m[1]}:/{m[2]}" if m and os.name == "nt" else path


def wm_address(elf):
    found = [shutil.which("powerpc-eabi-nm")]
    if os.environ.get("DEVKITPPC"):
        found.append(os.path.join(native(os.environ["DEVKITPPC"]), "bin", "powerpc-eabi-nm"))
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import tools   # scripts/tools.py: DEVKITPRO from ~/wii-tools.env, a stale /opt/devkitpro ignored
    dkp = tools.get("DEVKITPRO", required=False)
    if dkp:
        found.append(os.path.join(native(dkp), "devkitPPC", "bin", "powerpc-eabi-nm"))
    nm = next((n for n in found if n and (os.path.isfile(n) or os.path.isfile(n + ".exe"))), None)
    if not nm:
        sys.exit("no powerpc-eabi-nm on PATH or under DEVKITPPC/DEVKITPRO: give the address with --wm")
    for line in subprocess.run([nm, elf], capture_output=True, text=True, check=True).stdout.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == "__wm":
            return int(parts[0], 16)
    sys.exit(f"{elf}: no __wm symbol (not a libogc 3.1 wiiuse build?)")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("port", type=int)
    ap.add_argument("--elf", help="the ELF of the DOL that runs (for __wm)")
    ap.add_argument("--wm", help="address of __wm in hex, instead of --elf")
    ap.add_argument("--after", type=float, default=45, help="seconds after attaching (default 45)")
    ap.add_argument("--out", help="also write the lines here")
    a = ap.parse_args()
    wm_at = int(a.wm, 16) if a.wm else wm_address(a.elf) if a.elf else ap.error("give --elf or --wm")

    gdb = GDB(a.port, seconds=180)
    t0 = time.monotonic()
    gdb.send("?")
    gdb.send("c", reply=False)
    time.sleep(a.after)
    gdb.interrupt()
    table = struct.unpack(">I", gdb.read(wm_at, 4))[0]
    lines = [f"wpad_slots: read {time.monotonic() - t0:.1f} s after attaching; __wm {wm_at:08x} -> {table:08x}"]
    for i in range(SLOTS):
        p = struct.unpack(">I", gdb.read(table + 4 * i, 4))[0]
        raw = gdb.read(p, 60)
        unid, first = struct.unpack(">iI", raw[0:8])
        state = struct.unpack(">I", raw[48:52])[0]
        leds = raw[52]
        btns = struct.unpack(">H", gdb.read(p + 412, 2))[0]
        lines.append(f"slot {i}: unid {unid} cmdq.first {first:08x}{' (NO QUEUE)' if not first else ' (MEM2)' if first >> 28 == 9 else ''} "
                     f"state {state:06x} connected {int(bool(state & 0x10))} handshake {int(bool(state & 0x08))} "
                     f"leds {leds:02x} btns {btns:04x}")
    gdb.send("c", reply=False)
    print("\n".join(lines))
    if a.out:
        with open(a.out, "w") as f:
            f.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    main()
