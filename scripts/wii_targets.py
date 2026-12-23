"""wii_targets.py -- the two Wiis this project talks to, and the guard for the one with real data.

  BENCH_WII       192.168.8.213  the dev/test Wii. Shared by every project through the
                                 wii-bench queue + lease ($WII_BENCH, see tools.py);
                                 unattended runs, logs and cleanups happen here.
  PRODUCTION_WII  192.168.8.200  Monty's everyday Wii, with REAL DATA on it: his saves, memory
                                 cards, settings and other apps. Treat it with care:
                                   - read-only by default: hbc.py status / ls / get (small) /
                                     screen are fine;
                                   - before anything that changes what runs (wiiload, exit, key)
                                     read status and take a screen: if an app other than HBC is
                                     running, he is using it -- stop and ask;
                                   - never an unattended run, a chain, a cleanup or a delete there,
                                     never a write to sd:/wiistation (settings, saves, cards);
                                   - an install (only on request) writes sd:/apps/WiiStation and
                                     nothing else: wii_install.py --production.
                                 Wii64 learned this the hard way (2026-10-09): a test loop's
                                 `exit` closed his game and the next upload replaced it.
Every script here that takes a Wii's address calls refuse_production() or, for the one allowed
production action, production_ready().

It is also the shared library of the bench-Wii scripts (wii_lab, wii_install, wii_clean,
wii_crash_job, wii_quit_test, wii_getfiles, wii_check, wii_probe/probe, bench_*):
  bench_wii(what)      the Wii's address inside a wii-bench queue job; refuses to run outside one
  queue_cmd(args)      the command line that queues a script (for --help and error messages)
  parser(doc)          an ArgumentParser whose --help is the script's docstring
  existing_file        argparse type: a path that must exist
  hbc(wii, *args)      one hbc.py call with a timeout; never hangs the queue lease
  hbc_ready(wii, s)    HBC's own menu answers on TCP 4299 (a probe HBC rejects at once)
  in_hbc(wii)          HBC itself answers (not an app's agent)
  card_ls(wii, dir)    {name: size} of the files in a card folder
  wiiload(wii, dol, args), local_ip_towards(wii)
A script that talks to the bench Wii is a queue job: run it with queue_cmd()'s line, never
directly (another workstation may hold the Wii, and only the queue knows).
"""
import argparse
import json
import os
import pathlib
import socket
import struct
import subprocess
import sys
import time
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import tools  # noqa: E402  (tool locations: ~/wii-tools.env; no workstation paths in this project)

BENCH_WII = "192.168.8.213"
PRODUCTION_WII = "192.168.8.200"
LRWII = "192.168.8.243"      # the second bench Wii (queue name lrwii); a full dev Wii since 2026-11-21
# More protected Wiis can be added on a workstation ($WII_PROTECTED, comma-separated; the project's
# .dev/wiis.json; the workstation's wii-bench list, wiis.json beside $WII_BENCH's wiibench.py, the
# wii-bench kit convention: {"protected": [...]}); never removed: a missing or empty config must not
# leave the production Wiis unguarded.
def _extra_protected(repo):
    files = [repo / ".dev" / "wiis.json"]
    bench = tools.get("WII_BENCH", required=False)
    if bench:
        files.append(pathlib.Path(bench).parent / "wiis.json")
    found = [p.strip() for p in os.environ.get("WII_PROTECTED", "").split(",") if p.strip()]
    for f in files:
        try:
            found += json.loads(f.read_text()).get("protected", [])
        except (OSError, ValueError, AttributeError):
            pass
    return tuple(found)


PROTECTED_WIIS = (PRODUCTION_WII,) + _extra_protected(pathlib.Path(__file__).resolve().parents[1])
PY = pathlib.Path(sys.executable).as_posix()   # the queue's shell has no python of its own: always the full path


def hbc_tool():
    """hbc-reborn's hbc.py: the deps/hbc-reborn submodule."""
    p = pathlib.Path(__file__).resolve().parents[1] / "deps" / "hbc-reborn" / "tools" / "hbc.py"
    if not p.is_file():
        sys.exit(f"{p} is missing: run git submodule update --init deps/hbc-reborn")
    return p.as_posix()


def queue():
    """The bench queue's wiibench.py ($WII_BENCH, see tools.py)."""
    return pathlib.Path(tools.get("WII_BENCH")).as_posix()


REPO = pathlib.Path(__file__).resolve().parents[1]


def _canon(ip):
    """Normalize a Wii address for comparison: exact-string matching is bypassed by
    a scheme, port, trailing dot or case (http://192.168.8.200:4299). Hostnames are
    deliberately NOT resolved here -- a safety gate must stay fast and infallible."""
    s = (ip or "").strip().lower()
    for scheme in ("http://", "https://"):
        if s.startswith(scheme):
            s = s[len(scheme):]
    if s.startswith("::ffff:"):          # an IPv4-mapped IPv6 form
        s = s[len("::ffff:"):]
    s = s.split("@")[-1]                 # user@host
    return s.split("/")[0].split(":")[0].rstrip(".")


def _same(a, b):
    """One Wii in two spellings (wii-homebrew-kit)."""
    a, b = _canon(a), _canon(b)
    if a == b:
        return True
    try:
        nb = socket.inet_aton(b)
    except OSError:
        return False
    if a.isdigit():                      # one decimal number: 3232236744
        return int(a) == int.from_bytes(nb, "big")
    try:                                 # other numeric forms: 0xC0A808C8, 192.168.2248
        return socket.inet_aton(a) == nb
    except OSError:
        return False


def is_production(ip, protected=None):
    """A protected Wii (PROTECTED_WIIS: the everyday one, plus any a workstation config adds)."""
    return any(_same(ip, p) for p in (PROTECTED_WIIS if protected is None else protected))


def refuse_production(ip, what):
    """Stop a test tool aimed at the production Wii."""
    if is_production(ip):
        sys.exit(f"{what}: refused -- {ip} is a PRODUCTION Wii (real saves and data, in "
                 f"daily use: {PRODUCTION_WII}). Test tools run on the bench Wiis ({BENCH_WII}, {LRWII}) through the queue. "
                 "See scripts/wii_targets.py.")


def production_ready(ip):
    """For the one allowed write (an install on request): HBC must be idle on the TV -- no app
    running, so nothing of his is closed or replaced. Saves a TV screenshot as a record and
    prints its path. Returns True, or exits saying why not."""
    try:
        r = subprocess.run([sys.executable, hbc_tool(), "--wii", ip, "status", "--json"],
                           capture_output=True, text=True, timeout=30)
    except subprocess.TimeoutExpired:
        sys.exit(f"production Wii {ip}: status timed out; not touching it")
    try:
        st = json.loads(r.stdout)
    except ValueError:
        sys.exit(f"production Wii {ip}: no status ({(r.stdout + r.stderr).strip()[:200]}); not touching it")
    if st.get("agent") or st.get("app"):
        sys.exit(f"production Wii {ip}: an app is running ({st.get('app') or 'agent app'}) -- "
                 "Monty may be playing; ask him first")
    shot = (REPO / ".runs" / "prod_last_screen.png").as_posix()
    s = subprocess.run([sys.executable, hbc_tool(), "--wii", ip, "screen", shot],
                       capture_output=True, text=True, timeout=60)
    if s.returncode:
        sys.exit(f"production Wii {ip}: could not take TV screen; not touching it")
    print(f"production Wii {ip}: HBC idle by status; screen saved to {shot}")
    return True


# ---- bench-Wii queue jobs -----------------------------------------------------------------

def queue_cmd(args, timeout=None):
    """The line that queues `scripts/...` ARGS as a bench job (args: 'wii_clean.py --dry-run')."""
    t = f" --timeout {timeout}" if timeout else ""
    return f"{PY} {queue()} add --cwd {REPO.as_posix()}{t} -- {PY} scripts/{args}"


def bench_wii(what, ip=None):
    """The bench Wii's address for a job the wii-bench queue started ($WII_BENCH_IP; an explicit
    ip only for a second bench Wii). Outside a queue job it exits without touching any Wii: the
    queue is what keeps two workstations, or two agents, off the Wii at the same time.
    A PC with no queue (no WII_BENCH: SETUP.md level 3) runs straight on its own Wii, $WII_IP;
    a protected Wii is refused there too."""
    if not os.environ.get("WII_BENCH_JOB_START"):
        if not tools.get("WII_BENCH", required=False):
            ip = ip or tools.get("WII_IP")
            refuse_production(ip, what)
            return ip
        sys.exit(f"{what}: run it as a wii-bench queue job, not directly (nothing was sent):\n"
                 f"  {queue_cmd(what + ' ...')}\n"
                 f"then: {PY} {queue()} wait ID")
    ip = ip or os.environ.get("WII_BENCH_IP") or BENCH_WII
    refuse_production(ip, what)
    return ip


def parser(doc):
    """ArgumentParser whose --help prints the script's docstring as written. No abbreviated
    flags: a typo must be an error, never a different option (a --dry-ruun once deleted)."""
    return argparse.ArgumentParser(description=doc, allow_abbrev=False,
                                   formatter_class=argparse.RawDescriptionHelpFormatter)


def existing_file(s):
    """argparse type: a file that exists, as a Path (a clean usage error otherwise)."""
    p = pathlib.Path(s)
    if not p.is_file():
        raise argparse.ArgumentTypeError(f"{s}: no such file")
    return p


class Result:
    """What hbc() returns: rc (124 after a timeout), out (stdout), text (stdout + stderr)."""
    def __init__(self, rc, out, err=""):
        self.rc, self.out, self.text = rc, out, (out + err).strip()


def hbc(wii, *args, timeout=120, show=False, env=None):
    """One hbc.py call. A wedged Wii or agent costs at most `timeout` seconds and comes back as
    rc 124, never a hang of the queue lease nor a traceback. show=True prints a one-line record."""
    try:
        r = subprocess.run([sys.executable, hbc_tool(), "--wii", wii, *map(str, args)],
                           capture_output=True, text=True, errors="replace",
                           timeout=timeout, env=env)
        res = Result(r.returncode, r.stdout, r.stderr)
    except subprocess.TimeoutExpired:
        res = Result(124, "", f"timed out after {timeout} s")
    if show:
        print(f"$ hbc.py {' '.join(map(str, args))} -> {res.rc}: {res.text[-300:]}", flush=True)
    return res


def hbc_ready(wii, secs):
    """True once TCP 4299 accepts a connection (HBC's menu, or an app's agent). The probe sends a
    header HBC rejects at once: a bare connect and close holds HBC's loader for 10 s, and with a
    backlog of 3, repeated probes made it stop answering (see wiibench.py hbc_idle)."""
    end = time.monotonic() + secs
    while time.monotonic() < end:
        try:
            with socket.create_connection((wii, 4299), timeout=2) as s:
                s.sendall(b"PING" + bytes(12))
            return True
        except OSError:
            time.sleep(1)
    return False


def in_hbc(wii):
    """HBC itself answers: its version does not end in ' agent' (an app's agent does)."""
    r = hbc(wii, "version", timeout=20)
    return r.rc == 0 and not r.out.strip().endswith("agent")


def wait_in_hbc(wii, secs):
    end = time.monotonic() + secs
    while time.monotonic() < end:
        if in_hbc(wii):
            return True
        time.sleep(5)
    return False


def card_ls(wii, folder, timeout=60):
    """{name: size} of the files in a card folder; None when ls fails (the folder is missing).
    --json, never the text: HBC 1.10.6 put the file time before the name ("f SIZE DATE TIME NAME"),
    and a text parser then read "2026-09-28 00:12 settings.ini" as the name."""
    return _ls(wii, folder, timeout)[0]


def _ls(wii, folder, timeout=60):
    """(card_ls's answer, why it is None)"""
    r = hbc(wii, "ls", "--json", folder, timeout=timeout)
    if r.rc:
        return None, r.text.strip()
    try:
        return {e["name"]: e["size"] for e in json.loads(r.out) if e["type"] == "f"}, ""
    except (ValueError, KeyError, TypeError) as e:
        return None, f"not a listing: {e!r}"


def card_ls_sure(wii, folder, tries=3, pause=3):
    """card_ls for a listing a job cannot go on without. HBC now and then resets a connection (WinError 10054), also
    between two calls that work (issue #71: a job's third listing failed after two good ones), so a failed try is
    printed with its reason and made again once HBC answers. A missing folder is an answer: no second try."""
    for i in range(1, tries + 1):
        files, why = _ls(wii, folder)
        if files is not None or "ENOENT" in why:
            return files
        print(f"hbc.py ls {folder}: try {i} of {tries} failed: {why}", flush=True)
        if i < tries:
            time.sleep(pause)
            wait_in_hbc(wii, 20)
    return None


def wiiload(wii, dol, args):
    """The wiiload protocol, version 0.5: HAXX, version, args length, compressed and
    uncompressed sizes (big-endian), the zlib data, then the NUL-separated arguments."""
    data = pathlib.Path(dol).read_bytes()
    z = zlib.compress(data, 6)
    argb = b"".join(a.encode() + b"\0" for a in [pathlib.Path(dol).name] + list(args)) + b"\0"
    for attempt in range(6):          # HBC takes one connection at a time: a probe or
        try:                          # another sender can hold it for a moment
            with socket.create_connection((wii, 4299), timeout=10) as s:
                s.sendall(b"HAXX" + bytes([0, 5]) + struct.pack(">HII", len(argb), len(z), len(data)))
                s.sendall(z)
                s.sendall(argb)
            return
        except OSError as e:
            print(f"  wiiload attempt {attempt + 1}: {e}")
            time.sleep(5)
    sys.exit("HBC did not take the DOL")


def local_ip_towards(wii):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as u:
        u.connect((wii, 4299))
        return u.getsockname()[0]


if __name__ == "__main__":   # self-check: python scripts/wii_targets.py (touches no Wii)
    for ip in ("192.168.8.200", "http://192.168.8.200:4299", "3232237768", "0xC0A808C8", "192.168.8.200.",
               "user@192.168.8.200", "::ffff:192.168.8.200", "HTTP://192.168.8.200/"):
        assert is_production(ip), ip
    assert not is_production(LRWII)
    assert not is_production("not-an-address")
    assert not is_production(BENCH_WII)
    os.environ.pop("WII_BENCH_JOB_START", None)
    try:
        bench_wii("self-check")
        raise AssertionError("bench_wii ran outside a queue job")
    except SystemExit as e:
        assert "queue job" in str(e.code)
    os.environ["WII_BENCH_JOB_START"] = "1"
    try:
        bench_wii("self-check", PRODUCTION_WII)
        raise AssertionError("bench_wii took the production Wii")
    except SystemExit as e:
        assert "PRODUCTION" in str(e.code)
    assert bench_wii("self-check") == os.environ.get("WII_BENCH_IP", BENCH_WII)
    print("wii_targets self-check ok")
