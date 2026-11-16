"""smb_setup.py --from SETTINGS.INI --production [--dry-run] -- put the network share's settings on a Wii.

Copies the share lines (smbipaddr, smbsharename, smbusername, smbpassword, RomDirSMB) of a
settings.ini on this PC into the Wii's sd:/wiistation/settings.ini. Every other line of the Wii's
file stays as it is. No value is ever printed (the password is one of them): only key names.

  1. HBC must be idle on the TV (checked first, with a screenshot).
  2. The Wii's settings.ini is fetched and kept on the card as settings.ini.bak-<date time>.
  3. Each share key is replaced where it is, or added under [Network] (made at the end if missing).
  4. The new file is sent and read back; the copies on the PC are overwritten and deleted.

  python -I scripts/smb_setup.py --production \\
      --from "C:/tools/Dolphin-x64/User/Load/WiiSDSync/wiistation/settings.ini"

Only on Monty's request. --production is the everyday Wii (PRODUCTION_WII in wii_targets.py),
--lrwii the living-room Wii. --dry-run fetches and merges but sends nothing.
To undo: rename the .bak file back to settings.ini on the card.
"""
import os
import pathlib
import re
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wii_targets import LRWII, PRODUCTION_WII, existing_file, hbc, parser, production_ready  # noqa: E402

CARD = "sd:/wiistation/settings.ini"
KEYS = ("smbipaddr", "smbsharename", "smbusername", "smbpassword", "RomDirSMB")
LINE = re.compile(rb"^[ \t]*(" + b"|".join(k.encode() for k in KEYS) + rb")[ \t]*=")


def share_lines(data):
    """{key: line} of the share keys in a settings file (the last one wins, as in the reader)."""
    out = {}
    for line in data.splitlines():
        m = LINE.match(line)
        if m:
            out[m.group(1)] = line.strip()
    return out


def merge(target, src):
    """target with each key of src replaced in place or added under [Network]."""
    nl = b"\r\n" if b"\r\n" in target else b"\n"
    lines = target.splitlines()
    done = set()
    for i, line in enumerate(lines):
        m = LINE.match(line)
        if m and m.group(1) in src:
            lines[i] = src[m.group(1)]
            done.add(m.group(1))
    missing = [src[k] for k in src if k not in done]
    if missing:
        at = next((i for i, l in enumerate(lines) if l.strip().lower() == b"[network]"), None)
        if at is None:
            lines += [b"", b"[Network]"] + missing
        else:
            lines[at + 1:at + 1] = missing
    return nl.join(lines) + nl, sorted(k.decode() for k in done), sorted(k.decode() for k in src if k not in done)


def wipe(p):
    if p.exists():
        p.write_bytes(bytes(p.stat().st_size))
        p.unlink()


def main():
    ap = parser(__doc__)
    ap.add_argument("--from", dest="src", type=existing_file, required=True, help="a settings.ini with the share lines")
    ap.add_argument("--production", action="store_true")
    ap.add_argument("--lrwii", action="store_true")
    ap.add_argument("--dry-run", action="store_true")
    o = ap.parse_args()
    if o.production == o.lrwii:
        ap.error("one of --production or --lrwii")
    if os.environ.get("WII_BENCH_JOB_START"):
        sys.exit("run directly, never as a bench queue job")
    src = share_lines(o.src.read_bytes())
    if not {b"smbipaddr", b"smbsharename"} <= set(src):
        sys.exit(f"{o.src}: no smbipaddr / smbsharename lines; nothing to send")
    wii = PRODUCTION_WII if o.production else LRWII
    production_ready(wii)

    with tempfile.TemporaryDirectory() as d:
        old, new, back = (pathlib.Path(d) / n for n in ("old.ini", "new.ini", "back.ini"))
        try:
            r = hbc(wii, "get", CARD, old, timeout=60)
            if r.rc or not old.is_file() or not old.stat().st_size:
                sys.exit(f"could not fetch {CARD} (exit {r.rc}); nothing changed")
            data, replaced, added = merge(old.read_bytes(), src)
            print(f"keys replaced: {', '.join(replaced) or 'none'}; added: {', '.join(added) or 'none'}")
            if o.dry_run:
                print("dry run: nothing sent")
                return
            bak = f"{CARD}.bak-{time.strftime('%Y%m%d-%H%M%S')}"
            if hbc(wii, "put", old, bak, timeout=60).rc:
                sys.exit("could not write the backup; nothing changed")
            print(f"backup: {bak}")
            new.write_bytes(data)
            if hbc(wii, "put", new, CARD, timeout=60).rc:
                sys.exit(f"sending failed; the Wii's file may be partial: restore it from {bak}")
            if hbc(wii, "get", CARD, back, timeout=60).rc or back.read_bytes() != data:
                sys.exit(f"read-back differs: restore {CARD} from {bak}")
            print(f"{CARD}: share settings sent and read back")
        finally:
            for p in (old, new, back):
                wipe(p)


if __name__ == "__main__":
    main()
