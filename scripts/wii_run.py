#!/usr/bin/env python3
"""wii_run.py NAME (CHAINFILE | --menu AUTOINPUT) [wii_lab.py options]  -- one hardware run, ending in a verdict.

    python scripts/wii_run.py NAME scripts/chains/foo.txt [--dol debug|release|PATH] [--set K=V,..]
                              [--timeout SECS] [--wii devwii|lrwii] [--send-isos] [--put LOCAL=PATH] [--smb-from F] [--base RUN]
    python scripts/wii_run.py NAME --menu scripts/autoinput/walk.txt     (a menu walk, no game)
    python scripts/wii_run.py NAME --single scripts/autoinput/state_box.txt [--boot AUTOBOOT] [--end-vbl N]
                                                                         (one game, no chain: a menuopen line works)

Start it with the Bash tool's run_in_background and read the end of its output: the last lines are
    VERDICT NAME: OK|RAN|CHECK|NO-RESULTS|DIFFERS|WII-LOST | ...   (scripts/run_verdict.py, also .runs/NAME/verdict.txt)
It queues scripts/wii_lab.py on the bench Wii through the wii-bench queue and lease server (--wii picks the bench Wii: devwii (default, the queue's $WII_BENCH_IP) or lrwii
(address in scripts/wii_targets.py, WiiStation port 4301; both can run at once). The production Wii is never a target), waits for the job quietly (a progress line
every 5 min), finds the run in .runs/NAME, and runs the verdict on it. wii_lab.py itself never touches the
card's settings.ini (the run's settings are lab_settings.ini) and takes off the fixtures and outputs the run made (lab_settings.ini and sent games stay). Nothing to poll.

--menu FILE: the input script of a menu walk (menukeys / menupage / menutour / menuclick lines, see
the wiistation-diagnostics skill). WiiStation ends the run when the script does, writes
menu.log ("menu walk: ok=1 pages=N last_page=X ...") and goes back to HBC. Needs a DOL with that
(2026-11-09 and later). Default --timeout for a menu walk is 600 s.

--single FILE: one game with the input script FILE and no chain (a chain step ends at a `menuopen` line, so a
script that opens the menu in a game cannot be a chain step). --boot is the game's two-line autoboot file (folder,
file; default scripts/runfiles/autoboot_spyro.txt, the one wsx.sh run uses). The run needs an end: a `labend <vblank>`
line in the script, or --end-vbl N, which appends it to a copy (WiiStation stops the game at that vblank, writes perf.log
and goes back to HBC; a menu left open with nothing resuming the game ends after 15 minutes). Default --timeout 600 s.
The verdict reads the script's `#expect` lines against perf.log, as for a Dolphin `wsx.sh run`.

Exit code: 0 OK, 1 CHECK or DIFFERS, 2 NO-RESULTS (hung, crashed, or sent nothing),
           3 the Wii did not come back to HBC (needs a power cycle) or the job never finished.
"""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wii_targets import LRWII, PY, queue  # noqa: E402
from run_verdict import write_verdict  # noqa: E402  (the one writer of VERDICT lines, verdict.txt and verdict.json)

# queue name -> (address for wii_lab.py, or None for the queue default; WiiStation's connect-back port)
# "dev" is the queue's group (devwii + lrwii): the job goes to whichever is free, and wii_lab.py takes the Wii the
# queue gave it ($WII_BENCH_IP) and that Wii's port. Only for runs whose games are on both cards.
WIIS = {"devwii": (None, 4300), "lrwii": (LRWII, 4301), "dev": (None, None)}

REPO = pathlib.Path(__file__).resolve().parents[1]
LOST = ("did not come back", "needs a power cycle", "is not in HBC", "not back after the job")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("name")
    ap.add_argument("chain", nargs="?", help="a chain file (scripts/chains/*.txt)")
    ap.add_argument("--menu", metavar="AUTOINPUT", help="a menu walk: this input script, no game")
    ap.add_argument("--single", metavar="AUTOINPUT", help="one game, no chain: this input script (needs labend)")
    ap.add_argument("--boot", default="scripts/runfiles/autoboot_spyro.txt", help="--single: the game's autoboot file")
    ap.add_argument("--end-vbl", type=int, help="--single: end the run at this vblank (appends a labend line to a copy)")
    # wii_lab.py's options that take a value are named here: an unknown option's value would be read as the chain file
    for opt in ("--dol", "--set", "--smb-from", "--timeout", "--max-wants"):
        ap.add_argument(opt, dest=opt[2:].replace("-", "_"))
    ap.add_argument("--put", action="append", default=[])
    ap.add_argument("--wii", choices=sorted(WIIS), default="devwii",
                    help="the bench Wii (default devwii); dev = whichever of devwii and lrwii is free")
    ap.add_argument("--base", help="an earlier run to compare with (run_verdict.py --base)")
    ap.add_argument("--queue-wait", type=int, default=3600,
                    help="seconds to wait for the job to START (other jobs may hold the Wii); then it is cancelled")
    a, rest = ap.parse_known_args()
    if bool(a.chain) + bool(a.menu) + bool(a.single) != 1:
        ap.error("give a chain file, or --menu AUTOINPUT, or --single AUTOINPUT")
    if "--port" in rest:
        ap.error("no --port: --wii picks the Wii and its port")
    timeout = int(a.timeout or (600 if a.menu or a.single else 1800))
    run = REPO / ".runs" / a.name
    run.mkdir(parents=True, exist_ok=True)
    for f in ("verdict.json", "verdict.txt", "menu.log"):   # nothing of an earlier try under this name
        (run / f).unlink(missing_ok=True)
    cmd = [PY, "scripts/wii_lab.py", a.name]
    if a.menu:
        chain = run / "chain_in.txt"
        chain.write_text("CHAIN\n", newline="\n")   # no games: the menu, and the script walks it
        cmd += [chain.as_posix(), "--autoinput", pathlib.Path(a.menu).resolve().as_posix()]
    elif a.single:
        text = pathlib.Path(a.single).read_text(encoding="utf-8", errors="replace")
        if a.end_vbl:
            text = text.rstrip("\n") + f"\nlabend {a.end_vbl}\n"
        ai = run / "autoinput_in.txt"
        ai.write_text(text, newline="\n")
        cmd += [pathlib.Path(a.boot).resolve().as_posix(), "--autoinput", ai.as_posix()]
    else:
        cmd += [pathlib.Path(a.chain).resolve().as_posix()]
    for opt in ("--dol", "--set", "--smb-from", "--max-wants"):
        if getattr(a, opt[2:].replace("-", "_")):
            cmd += [opt, getattr(a, opt[2:].replace("-", "_"))]
    for spec in a.put:
        cmd += ["--put", spec]
    ip, port = WIIS[a.wii]
    if ip:
        cmd += ["--wii", ip, "--port", str(port)]
    cmd += rest + ["--timeout", str(timeout)]

    q = [PY, queue()]
    p = subprocess.run(q + ["add", "--wii", a.wii, "--cwd", str(REPO), "--name", f"wii_run {a.name}",
                            "--timeout", str(timeout + 900), "--"] + cmd, capture_output=True, text=True)
    if p.returncode:
        print(p.stdout + p.stderr)
        return write_verdict(str(run), "NO-RESULTS", "the job was not queued")
    job = p.stdout.split()[0]
    print(f"queued job {job}; waiting (the queue's turn, then up to {timeout} s of run)", flush=True)

    # The queue's own `wait` blocks until the job is done. Its once-a-minute progress goes to stderr:
    # dropped here, one line per 5 minutes is ours. A job that never starts is cancelled.
    t0 = time.monotonic()
    w = subprocess.Popen(q + ["wait", job, "--tail", "30"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
                         errors="replace")
    limit, told, started = a.queue_wait + timeout + 900 + 300, t0, False
    rc = None
    while rc is None:
        try:
            out, _ = w.communicate(timeout=20)
            rc = w.returncode
        except subprocess.TimeoutExpired:
            now = time.monotonic()
            if now - told >= 300:
                print(f"  ... {int((now - t0) / 60)} min", flush=True)
                told = now
            if now - t0 > limit:
                w.kill()
                subprocess.run(q + ["cancel", job], capture_output=True)
                print(f"the job did not finish in {limit} s (cancelled if it had not started)")
                return write_verdict(str(run), "WII-LOST",
                                     f"queue job {job} unfinished: `wiibench.py status`, no force restart")
    print(out.rstrip(), flush=True)

    lost = any(s in out for s in LOST)
    d = str(run)
    if a.chain:
        shutil.copyfile(a.chain, run / "chain.txt")   # run_verdict.py reads its `#expect` lines
    elif a.single:
        shutil.copyfile(run / "autoinput_in.txt", run / "autoinput.txt")   # ... and a single run's, against perf.log
    else:
        shutil.copyfile(a.menu, run / "autoinput.txt")   # ... and a menu walk's, against menu.log
    # the job exit is the run's raw result; the verdict reads what came back. A lost Wii: --no-write, so the only
    # verdict.json is the WII-LOST one (a `wsx.sh wait` must never see run_verdict's status first)
    v = subprocess.run([sys.executable, str(REPO / "scripts/run_verdict.py"), d] + (["--base", a.base] if a.base else [])
                       + (["--no-write"] if lost else []), capture_output=lost, text=True, errors="replace")
    if lost:   # one verdict: WII-LOST, with what came back under it (verdict.txt/json say the same)
        lines = (v.stdout or "").splitlines()
        i = next((k for k, ln in enumerate(lines) if ln.startswith("VERDICT ")), None)
        if i is None:
            body = [f"  results: run_verdict.py exit {v.returncode}"] + ["  " + ln for ln in (v.stderr or "").splitlines()[-3:]]
        else:
            body = ["  results: " + lines[i].split(": ", 1)[-1]] + lines[i + 1:]
        return write_verdict(d, "WII-LOST",
                             f"the Wii did not come back to HBC (job {job}; needs a power cycle, not a forced one)", body)
    return v.returncode


if __name__ == "__main__":
    sys.exit(main())
