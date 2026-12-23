#!/usr/bin/env python3
"""wii_lab.py -- run a chain on the Wii on the bench, unattended, and collect its logs.

    python "$WII_BENCH" add --cwd <repo> \\
        --timeout 2400 -- python scripts/wii_lab.py NAME CHAINFILE
        [--dol debug|release|PATH] [--set K=V,K=V] [--send-isos] [--timeout SECS] [--max-wants N]

A wii-bench queue job only (it refuses to run directly, and refuses the production Wii (.200));
the queue gives it the bench Wii ($WII_BENCH_IP). The queue's --timeout must exceed this
script's (default 1800 s for the chain, plus up to 5 min to collect after a failure).

The Wii must be sitting in the Homebrew Channel. This script:
  1. waits for HBC's wiiload port (TCP 4299) and listens on --port (4300) itself;
  2. sends the DOL with wiiload, with the argument lab=<this PC>:<port>;
  3. WiiStation connects back (src/wii/lab_net.c) and gets the chain as autoboot.txt, the
     input scripts it names, the base settings (as scripts/wsx.sh uses, as lab_settings.ini: the card's own
     settings.ini is never read or written) and, with
     --send-isos, the game folders that are not already on the card (same name and size: a game
     sent once stays, and the next run skips it); stale result files are emptied first;
  4. when the chain is done WiiStation sends perf.log, vramio.log, ptrace.log, atrace.log
     and each game's vram_NN.bin back into .runs/NAME/, and exits to HBC;
  5. prints the chain table and waits until HBC answers again, ready for the next test.

A chain file is the same as for `wsx.sh chain` (scripts/chains/). The games must be on the
Wii's card under sd:/wiistation/isos/ (or sent once with --send-isos: slow over Wi-Fi, about
330 KB/s; a sent game is never taken off, and the next --send-isos finds it there).
A crash returns to HBC after 10 s with no results: the script says so and exits 3.
Windows asks once to let python accept connections on the port.
"""
import os
import pathlib
import re
import shutil
import socket
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chainfile  # noqa: E402
import result_files  # noqa: E402
import tools  # noqa: E402
import ws_paths  # noqa: E402
from wii_targets import (bench_wii, existing_file, hbc, hbc_ready, card_ls, card_ls_sure, local_ip_towards,  # noqa: E402
                        in_hbc, parser, wiiload, LRWII, _same)

REPO = pathlib.Path(__file__).resolve().parents[1]
# --send-isos sends game folders from the library (scripts/profile.sh, GAME_LIBRARY), as the Dolphin
# runs stage them; it used to read the user's own Dolphin folder, which lacks the converted formats
BASE_SETTINGS = "gpuPlugin = 2\nFPS = 1\nPadType1 = 1\nPadAutoAssign = 0\n"
# The result files (scripts/result_files.py): what a run asks for, which the play build writes in debuglogs/
# (PLAY_DEBUG_FILE, use fullmatch) and keeps there across boots (PLAY_KEPT), and the small files worth having
# after a failure
RESULTS = result_files.names("lab")
PLAY_DEBUG_FILE = result_files.PLAY_DEBUG_FILE
PLAY_KEPT = result_files.PLAY_KEPT
DEBUGLOGS = result_files.DEBUGLOGS
AFTER_FAILURE = result_files.names("fail")
AFTER_FAILURE_LIMIT = 4 * 1024 * 1024   # HBC 1.10 sent a 1.5 MB hb.log fine; old HBCs crashed on large gets


def ask_stop(wii, port=4301, timeout=5):
    """The timeout passed: if WiiStation's lab stop listener (src/wii/lab_net.c, TCP 4301) still answers, ask it to
    stop the run, send its results and go back to HBC. True when it said OK. False: nothing listens (an old build, a
    frozen CPU loop, a Wii already in HBC, IOS stuck), and the caller goes on as before."""
    try:
        with socket.create_connection((wii, port), timeout=timeout) as s:
            s.settimeout(timeout)
            s.sendall(b"STOP\n")
            return s.recv(16).startswith(b"OK")
    except OSError:
        return False


def collect_after_failure(wii, run, wait_s=300):
    """A run that hung or crashed sent no results. Wait for the Wii to come back to HBC (the
    HBC agent's hang watchdog returns it within ~60 s of the last progress), then fetch its
    crash report, the agent's kept log and WiiStation's own small logs from the card, so a
    failed run explains itself without anyone at the Wii. If HBC never answers, the Wii is
    wedged (IOS itself stuck): say so -- only a power cycle helps then."""
    print(f"waiting up to {wait_s} s for the Wii to come back to HBC ...", flush=True)
    if not hbc_ready(wii, wait_s):
        print("the Wii did not come back to HBC: it needs a power cycle (IOS is stuck)")
        return False
    run.mkdir(parents=True, exist_ok=True)
    for cmd in ("crash", "lastlog"):
        r = hbc(wii, cmd, timeout=60)
        (run / f"hbc_{cmd}.txt").write_text(r.text, encoding="utf-8")
        print(f"--- hbc.py {cmd}\n{r.text[-3000:]}")
    sizes = card_ls(wii, "sd:/wiistation") or {}
    dbg = None   # the play build's debuglogs/ (PLAY_DEBUG_FILE), listed only when a file is not at the root
    for name in AFTER_FAILURE:
        where, src = "sd:/wiistation", name
        if not sizes.get(name) and PLAY_DEBUG_FILE.fullmatch(name):
            if dbg is None:
                dbg = card_ls(wii, "sd:/wiistation/debuglogs") or {}
            boots = result_files.dated_logs(dbg, "hb") if name == "hb.log" else []
            if boots:   # this play build's heartbeat: the newest boot's hb_<boot>.log (its last part), saved as hb.log
                src = boots[-1][1][-1]
            if dbg.get(src):
                where = "sd:/wiistation/debuglogs"
                sizes[name] = dbg[src]
        if name not in sizes or sizes[name] > AFTER_FAILURE_LIMIT:
            print(f"not fetched: {name} ({sizes.get(name, 'absent')})")
            continue
        r = hbc(wii, "get", f"{where}/{src}", run / name, timeout=120)
        print(f"fetched {name} ({sizes[name]} bytes)" if r.rc == 0 else f"failed: {name} ({r.text[-200:]})")
    for name in ("hb.log", "dvd.log", "lab.log"):
        f = run / name
        if f.is_file() and f.stat().st_size:
            print(f"--- {name} (end)\n" + "\n".join(f.read_text(errors="replace").splitlines()[-25:]))
    return True


# The card is also the one a player uses (2026-10-09: a run replaced the player's settings.ini
# and left 14 MB of test files; 2026-11-19: a run that never came back to HBC kept the runner's
# settings or lost the player's own). So a run never touches settings.ini, on any Wii: the run's
# settings go in lab_settings.ini, which WiiStation reads instead of settings.ini and the
# games' own files. lab_settings.ini stays on the card afterwards (WiiStation reads it only in a
# lab run, and the next run replaces it, so it cannot touch normal play; the share login in it
# is the one the Wii already holds). Every other file the run sends is new (or a leftover
# scripts/wii_clean.py takes off first), and afterwards only the fixtures and outputs the run
# made are taken off. Games sent with --send-isos are not the run's files: they stay (a copy
# takes minutes), see missing_isos.
PLAY_LOG = f"{DEBUGLOGS}/play.log"   # the play build's perf.log (the Wii sends this boot's play_<boot>.log)
KEPT = "lab_settings.ini"   # the run's settings: replaced by the next run, never taken off
CARD = {}   # the Wii, the card's names before the run, the files the run puts there


def protect_card(wii, names):
    sizes = card_ls_sure(wii, "sd:/wiistation")
    if sizes is None:
        sys.exit("hbc.py ls sd:/wiistation failed: cannot tell what is the player's; not starting")
    folders = {}   # a nested put is checked in its own folder, not by its top-level name
    there = []
    for n in (n for n in names if n != KEPT):   # the last run's is replaced
        parent, _, base = n.rpartition("/")
        if parent not in folders:
            folders[parent] = sizes if not parent else (card_ls(wii, f"sd:/wiistation/{parent}") or {})   # a missing folder holds nothing
        if base in folders[parent]:
            there.append(n)
    there.sort()
    if there:
        sys.exit(f"these are already on the card and a run replaces nothing: {', '.join(there)} "
                 "(a run that did not finish? look before taking them off by hand)")
    if DEBUGLOGS not in folders:   # the play build's folder: finish_card takes off what the run made there too
        folders[DEBUGLOGS] = card_ls(wii, f"sd:/wiistation/{DEBUGLOGS}") or {}
    CARD.update(wii=wii, before=set(sizes) | {f"{DEBUGLOGS}/{n}" for n in folders[DEBUGLOGS]},
                ours=set(names) - {KEPT})


def missing_isos(wii, isos):
    """The (card path, local file) of isos that the card does not hold yet: a file with the same
    name and size is already there, from an earlier run, and is not sent again."""
    folders, out = {}, []
    for path, local in isos:
        folder, _, name = path.rpartition("/")
        if folder not in folders:
            folders[folder] = card_ls(wii, f"sd:/wiistation/{folder}") or {}
        if folders[folder].get(name) == local.stat().st_size:
            print(f"  on the card already: {path}")
        else:
            out.append((path, local))
    return out


def finish_card():
    """After any run: the fixtures and outputs the run made come off the card; nothing else is touched."""
    if not CARD:
        return
    import wii_clean
    wii = CARD["wii"]
    if not hbc_ready(wii, 120):
        # The names go in a pending record that the next job on this Wii, or scripts/wii_clean.py,
        # takes off first: the run's fixtures, and the logs WiiStation makes itself (lab.log,
        # quit.log ...) that were not on the card before and are not the player's.
        left = {n for n in wii_clean.LOGS if n not in CARD["before"]}
        if any(n.startswith(DEBUGLOGS + "/") for n in CARD["ours"]):   # a play build writes them in debuglogs/
            left |= {f"{DEBUGLOGS}/{n}" for n in wii_clean.LOGS
                     if n not in wii_clean.PLAY_KEEP and f"{DEBUGLOGS}/{n}" not in CARD["before"]}
        left = sorted(CARD["ours"] | left)
        wii_clean.record_pending(wii, left)
        print(f"WARNING: the Wii is not in HBC: {len(left)} run files are still on the card of {wii}. They are "
              f"recorded in {wii_clean.PENDING}; the next wii_lab.py or wii_clean.py job on this Wii "
              "removes them, or run wii_clean.py through the queue once it is back in HBC")
        return
    after = card_ls(wii, "sd:/wiistation") or {}
    new = set(after) - CARD["before"]
    gone = sorted(n for n in new if n in CARD["ours"] or n in wii_clean.doomed({n: after[n]}))
    nested = sorted(n for n in CARD["ours"] if "/" in n)   # not in the top-level listing
    # the play build's debuglogs/: the run files it made there that the run did not ask for (crumb.log ...); what
    # the play build keeps there (play_<boot>.log, hb_<boot>.log, an older build's play.log and hb.log, dvd.log,
    # vtl_<session>.bin) stays
    dbg = card_ls(wii, f"sd:/wiistation/{DEBUGLOGS}") or {}
    new_dbg = {f"{DEBUGLOGS}/{n}" for n in dbg} - CARD["before"] - CARD["ours"]
    gone_dbg = sorted(set(f"{DEBUGLOGS}/{n}" for n in wii_clean.doomed_debuglogs(dbg)) & new_dbg)
    new |= new_dbg
    gone += gone_dbg
    failed = wii_clean.remove_paths(wii, gone + nested)
    left = sorted(new - set(gone))
    print(f"took off the run's {len(gone) + len(nested)} files" +
          (f"; new and left alone: {', '.join(left)}" if left else ""))
    if failed:
        wii_clean.record_pending(wii, failed)
        print(f"WARNING: could not delete {', '.join(failed)} on {wii}; recorded for the next job")


def recv_line(c):
    b = bytearray()
    while True:
        ch = c.recv(1)
        if not ch:
            raise ConnectionError("closed")
        if ch == b"\n":
            return b.decode("utf-8", "replace").rstrip("\r")
        b += ch


def recv_exact(c, n, out):
    while n > 0:
        d = c.recv(min(n, 65536))
        if not d:
            raise ConnectionError("closed mid-file")
        out.write(d)
        n -= len(d)


def chain_files(chain):
    """(input scripts, game folders, number of games) named by a chain file (or a single game's autoboot)."""
    games = chainfile.parse(chain)
    scripts = sorted({g.script for g in games if g.script})
    return scripts, [g.iso for g in games if g.iso], len(games)


def chain_header(chain):
    """The chain file's first line as WiiStation's autoboot parser reads it (chainfile.py: the very first
    line, CR/LF cut, no other trimming; CHAIN in any case; the file goes to the Wii unchanged). Without
    CHAIN there the first comment line becomes the content it fails on, and the menu pops a blocking "OK"
    message box whose text is that line (measured 2026-10-17: a queue job hung 17 minutes on it and a
    person had to press OK on the TV)."""
    return chainfile.read(chain).header


def main():
    ap = parser(__doc__)
    ap.add_argument("name", help="the run's folder: .runs/NAME")
    ap.add_argument("chain", type=existing_file, help="a chain file (scripts/chains/*.txt)")
    ap.add_argument("--wii", help="another bench Wii than the queue's $WII_BENCH_IP")
    ap.add_argument("--port", type=int, default=None,
                    help="the port WiiStation connects back to (default 4300, the LRWii 4301: both can run at once; the firewall allows 4300-4315)")
    ap.add_argument("--dol", default="debug", help="debug, release or a DOL's path (default debug)")
    ap.add_argument("--set", default="", help="extra settings, K=V,K=V")
    ap.add_argument("--smb-from", type=existing_file, default=None,
                    help="a settings.ini with the SMB share login: its smb* and RomDir* lines go to the "
                         "Wii's settings, unread and unprinted (not into run.info). "
                         "Without it a run on any Wii uses the share its own settings.ini holds, which a run never changes (the usual case)")
    ap.add_argument("--autoinput", type=existing_file, default=None,
                    help="the run's autoinput.txt (a menu walk: menukeys/menupage/menutour lines; with a chain of no games "
                         "WiiStation ends the run when the script does, writes menu.log and goes back to HBC)")
    ap.add_argument("--send-isos", action="store_true", help="send the chain's game folders from the library")
    ap.add_argument("--put", action="append", default=[], metavar="LOCAL=PATH",
                    help="a small file (under 1 MB) for sd:/wiistation/PATH, e.g. a fixture achievement set; repeatable")
    ap.add_argument("--timeout", type=int, default=1800, help="seconds for the whole chain")
    ap.add_argument("--max-wants", type=int, default=0, metavar="N",
                    help="ask for at most N result files (64 for builds before e6723dd3, 2026-10-13: "
                         "their 65th WANT ended the exchange and the run never started)")
    a = ap.parse_args()
    dol = {"debug": ws_paths.dol("debug"),
           "release": ws_paths.dol("release")}.get(a.dol, pathlib.Path(a.dol))
    if not dol.is_file():
        ap.error(f"--dol {a.dol}: no such file ({dol})")
    head = chain_header(a.chain)
    # A single run: autoboot.txt is a game's two lines (folder, file) and not a chain; the autoinput script says
    # where it ends ("labend <vblank>", WiiStation's lab_game_exit). scripts/wii_run.py --single.
    single = bool(re.match(r"(sd|usb|smb|dvd):/", head))
    if single and not a.autoinput:
        sys.exit(f"{a.chain} is a single game's autoboot: give --autoinput with a 'labend <vblank>' line, "
                 "or nothing ends the run")
    if single and not re.search(r"(?m)^labend\s+\d+", a.autoinput.read_text(errors="replace")):
        sys.exit(f"{a.autoinput}: a single run needs a 'labend <vblank>' line, or nothing ends it")
    if head.upper() != "CHAIN" and not single:
        sys.exit(f"{a.chain}: the first line is {head[:40]!r}, not CHAIN -- "
                 "WiiStation would sit on a blocking message box instead of booting the chain")
    a.wii = bench_wii("wii_lab.py", a.wii)   # a bench Wii (devwii or the LRWii); the production Wii is refused
    if a.port is None:
        a.port = 4301 if _same(a.wii, LRWII) else 4300   # a separate port per Wii: both can run at once
    play = b"debuglogs/xfb_%02d.bin" in dol.read_bytes()   # a play build (PLAY_DEBUG_FILE)
    if b"lab_settings.ini" not in dol.read_bytes():   # on every Wii: an older DOL would read the card's settings.ini
        sys.exit(f"{dol.name} is older than lab_settings.ini (2026-11-02): it would read the card's settings.ini")

    global RUN_DIR
    run = REPO / ".runs" / a.name
    RUN_DIR = run
    run.mkdir(parents=True, exist_ok=True)
    shutil.copy(dol, run / "boot.dol")          # a rebuild meanwhile cannot change what boots
    shutil.copy(a.chain, run / ("autoboot.txt" if single else "chain.txt"))   # run_verdict.py reads chain.txt as a chain

    scripts, folders, games = chain_files(a.chain)
    if games == 0:
        RUN_DIR = None   # a menu walk has no perf block to triage
    settings = BASE_SETTINGS + "".join(
        f"{k.strip()} = {v.strip()}\n" for k, v in (kv.split("=", 1) for kv in a.set.split(",") if "=" in kv))
    # the share login: only into what the Wii gets, never into `settings` (run.info prints it); on the
    # card it goes in lab_settings.ini, which stays
    share = ""
    if a.smb_from:
        share = "".join(l if l.endswith("\n") else l + "\n"
                        for l in a.smb_from.read_text(encoding="utf-8").splitlines(True)
                        if re.match(r"\s*(smb[A-Za-z]+|RomDir[A-Za-z]+)\s*=", l))
    puts = [("autoboot.txt", a.chain.read_bytes()),
            ("lab_settings.ini", (settings + share).encode()),
            ("autoinput.txt", a.autoinput.read_bytes() if a.autoinput else b"")]
    for f in scripts:
        p = REPO / "scripts/autoinput" / f
        if not p.is_file():
            sys.exit(f"chain names sd:/wiistation/{f}: no scripts/autoinput/{f}")
        puts.append((f, p.read_bytes()))
    wants = RESULTS + [f"vram_{i:02d}.bin" for i in range(1, games + 1)] \
        + [f"vtl_{i:02d}.bin" for i in range(1, games + 1)]   # per-vblank timelines (scripts/vtl_view.py)
    wants += [f"vsig_{i:02d}.bin" for i in range(1, games + 1)]   # per-vblank guest signatures (scripts/vsig_cmp.py)
    wants += [f"cds_{i:02d}.bin" for i in range(1, games + 1)]   # every CD sector each game got (scripts/cds_cmp.py)
    wants += [f"hprof_{i:02d}.bin" for i in range(1, games + 1)]   # PROBES=hprof (scripts/hprof_view.py); empty otherwise
    # "xfb <vblank>" TV pictures, numbered across the chain (scripts/xfb2png.py); empty otherwise
    lines = lambda word: max([sum(l.startswith(word + " ") for l in p.read_text(errors="replace").splitlines())
                              for p in [REPO / "scripts/autoinput" / f for f in scripts] + ([a.autoinput] if a.autoinput else [])] or [0])
    wants += [f"xfb_{i:02d}.bin" for i in range(1, min(99, max(32, games * lines("xfb"))) + 1)]
    # "dump <vblank>" lines: each game's VRAM and TV picture (perf_prof.c perf_dump_tag: _gNN, and _dNN from the second line)
    for g in range(1, games + 1):
        for k in range(1, lines("dump") + 1):
            tag = f"_g{g:02d}" + (f"_d{k:02d}" if k > 1 else "")
            wants += [f"vram{tag}.bin", f"xfb{tag}.bin"]
    if play:   # each comes back under its own name, as from the root (debuglogs/hb.log: the Wii sends this boot's
               # hb_<boot>.log, src/wii/play_log.c play_lab_file)
        wants = [f"debuglogs/{w}" if PLAY_DEBUG_FILE.fullmatch(w) else w for w in ["play.log"] + wants]
    for spec in a.put:   # --put: fixture files (an achievement set the chain's settings name)
        local, _, path = spec.partition("=")
        if not path or ".." in path.split("/") or path.startswith("/") or ":" in path:
            sys.exit(f"--put {spec}: give LOCAL=PATH, PATH under sd:/wiistation/ (no .., no device)")
        lp = pathlib.Path(local)
        if not lp.is_file() or lp.stat().st_size > (1 << 20):
            sys.exit(f"--put {spec}: {local} is not a file under 1 MB")
        puts.append((path, lp.read_bytes()))
    puts += [(w, b"") for w in wants if w != "lab.log" and w not in PLAY_KEPT]   # no stale result from an earlier run (lab.log: WiiStation restarts it, and is writing it now)
    isos = []
    if a.send_isos:
        for d in folders:
            for p in sorted((pathlib.Path(tools.get("GAME_LIBRARY")) / "games" / d).glob("*")):
                isos.append((f"isos/{d}/{p.name}", p))

    if not hbc_ready(a.wii, 60):
        sys.exit(f"no Homebrew Channel at {a.wii}:4299 (is the Wii on, in HBC, on the network?)")
    import wii_clean
    wii_clean.process_pending(a.wii)   # an earlier run's leftovers first: protect_card refuses a card that has them
    wii_clean.clean(a.wii)   # any other earlier run's files, on either bench Wii
    protect_card(a.wii, [p for p, _ in puts])
    isos = missing_isos(a.wii, isos)
    host = local_ip_towards(a.wii)
    srv = socket.create_server(("0.0.0.0", a.port))
    srv.settimeout(120)
    print(f"sending {dol.name} ({dol.stat().st_size} bytes) to {a.wii}, lab={host}:{a.port}")
    wiiload(a.wii, run / "boot.dol", [f"lab={host}:{a.port}"])

    try:
        c, _ = srv.accept()
    except socket.timeout:
        back = hbc_ready(a.wii, 30)
        sys.exit("the DOL never connected back; " + (
            "the Wii is back in HBC, so WiiStation started and gave up: its steps are in sd:/wiistation/lab.log"
            if back else "the Wii is not in HBC: it did not start, or it hangs"))
    with c:
        c.settimeout(60)
        hello = recv_line(c)
        for path, data in puts:
            c.sendall(f"PUT {len(data)} {path}\n".encode() + data)
        for path, p in isos:
            print(f"  sending {path} ({p.stat().st_size >> 20} MB)")
            c.sendall(f"PUT {p.stat().st_size} {path}\n".encode())
            with open(p, "rb") as f, c.makefile("wb") as w:
                shutil.copyfileobj(f, w, 1 << 16)
        for w in wants[:a.max_wants] if a.max_wants else wants:   # RESULTS (perf.log first) come first
            c.sendall(f"WANT {w}\n".encode())
        c.sendall(b"GO\n")
        reply = recv_line(c)
        if reply != "OK":   # WiiStation could not write a file (sd:/wiistation/lab.log says which)
            sys.exit(f"{hello}: the Wii answered {reply!r} to the files; it goes back to HBC in 5 s")
        print(f"{hello}: {len(puts)} files staged, {games} games; running (up to {a.timeout} s)")

    t0 = time.monotonic()
    started = time.strftime("%Y-%m-%d %H:%M:%S")
    # Wait for the results, but not for nothing: a build that leaves for HBC without sending
    # them (it crashed back, or an old build's lab mode) used to hold the Wii for the whole
    # timeout. Every 30 s, HBC itself answering (not the app's agent) ends the wait.
    srv.settimeout(30)
    stop_at = None   # when STOP was sent: the results get STOP_GRACE s to arrive
    STOP_GRACE = 150
    while True:
        try:
            c, _ = srv.accept()
            break
        except socket.timeout:
            waited = time.monotonic() - t0
            if stop_at is None and waited >= a.timeout and ask_stop(a.wii):
                stop_at = waited
                print(f"no results after {a.timeout} s, but WiiStation still answered: asked it to stop and send its logs", flush=True)
                continue
            if stop_at is not None and waited < stop_at + STOP_GRACE:
                continue
            if waited >= a.timeout:
                print(f"no results after {a.timeout} s: the chain hung or crashed"
                      + (" (WiiStation was asked to stop and did not send them)" if stop_at is not None else ""), flush=True)
                collect_after_failure(a.wii, run)
                sys.exit(2)
            if waited >= 60 and in_hbc(a.wii):
                print(f"the Wii is back in HBC after {int(waited)} s without sending results", flush=True)
                collect_after_failure(a.wii, run)
                sys.exit(2)
    got, incomplete = [], ""
    with c:
        c.settimeout(120)
        if recv_line(c) != "RESULTS":
            sys.exit("unexpected reply")
        try:
            while True:
                l = recv_line(c)
                if l == "END":
                    break
                _, n, path = l.split(" ", 2)
                dest = run / pathlib.Path(path).name
                if path == PLAY_LOG:   # where chain_table.results_log looks for a play build's results
                    dest = run / PLAY_LOG
                    shutil.rmtree(dest.parent, ignore_errors=True)   # an earlier run's under this name
                    dest.parent.mkdir()
                with open(dest, "wb") as f:
                    recv_exact(c, int(n), f)
                if int(n) == 0 and pathlib.Path(path).name.startswith(("hprof_", "xfb_")):   # not an hprof build / no picture that far
                    (run / pathlib.Path(path).name).unlink()
                    continue
                got.append(path)
        except (socket.timeout, ConnectionError) as e:
            # The Wii stopped sending (it hung or crashed in lab_report): keep what came.
            incomplete = f"incomplete: {type(e).__name__} after {len(got)} files\n"
            print(f"results {incomplete.strip()}")
    srv.close()
    (run / "run.info").write_text(
        f"dol={a.dol} ({dol.name}) wii={a.wii} chain={a.chain} secs={int(time.monotonic() - t0)}\n"
        f"started={started} ended={time.strftime('%Y-%m-%d %H:%M:%S')} (PC clock)\n"
        f"settings: {settings.strip().replace(chr(10), ' ')}\nplatform: hardware\n{incomplete}")
    print(f"results: {', '.join(got)} -> {run}")
    if incomplete:
        sys.exit(1)
    menulog = run / "menu.log"
    if games == 0:   # a menu walk: WiiStation's own report is the result
        print(menulog.read_text(errors="replace").strip() if menulog.is_file() else "no menu.log came back")
        if not menulog.is_file() or " ok=1 " not in menulog.read_text(errors="replace") + " ":
            hbc_ready(a.wii, 90)
            sys.exit(2)
    else:
        if not single:   # its perf.log has no chain sections to tabulate
            subprocess.run([sys.executable, str(REPO / "scripts/chain_table.py"), str(run)])
    subprocess.run([sys.executable, str(REPO / "scripts/benchdb.py"), "ingest", str(run)],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)   # bench.sqlite in the baselines store (WS_BASELINES)
    print("HBC ready for the next test" if hbc_ready(a.wii, 90) else "HBC did not come back within 90 s")


RUN_DIR = None   # set by main(): the run's directory, for the automatic triage


def auto_triage(run, rc):
    """The automatic triage of a run that looks wrong (scripts/run_triage.py --auto). Never changes
    the exit code; skipped by WSX_NO_LLM=1, and by wii_crash_job.py, which triages after the crash."""
    if os.environ.get("WSX_NO_LLM") or os.environ.get("WSX_TRIAGE_DEFER") or run is None:
        return
    try:
        subprocess.run([sys.executable, str(REPO / "scripts/run_triage.py"), "--auto", str(run),
                        "--rc", str(rc)], timeout=150)
    except Exception as e:
        print(f"triage unavailable ({e})", flush=True)


if __name__ == "__main__":
    code = 1
    try:
        main()
        code = 0
    except SystemExit as e:
        if e.code is None:
            code = 0
        elif isinstance(e.code, int):
            code = e.code
        else:
            print(e.code, file=sys.stderr)   # sys.exit("message"): what Python does with a message
            code = 1
    finally:
        finish_card()
        auto_triage(RUN_DIR, code)
    sys.exit(code)
