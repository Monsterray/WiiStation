"""quick_hosttime.py: host seconds per game of a chain run (the cost a quick pick must use; the emulated time of a game is not it).

  quick_hosttime.py poll PROFILE_DIR OUT [SECS]
      Poll the audio dump of a running chain (AUDIO_DUMP=1: PROFILE_DIR/Dump/Audio/*dtkdump.wav grows with EMULATED time, 192000 bytes
      per emulated second) twice a second: one line `host_epoch_seconds bytes` per poll into OUT. Start it right after
      `wsx.sh chain NAME CHAIN --dol DOL --fast --env AUDIO_DUMP=1`; PROFILE_DIR is <worktree>/.profiles/run-NAME_*.
      Nothing else of a run is visible from the host while it runs: the SD image is locked, perf.log and tty.log are written to it,
      Dolphin's own log has no per-game line, and the window title is fixed.
  quick_hosttime.py table POLLFILE RUN_DIR [--out ref_gate2.hosttime.txt]
      RUN_DIR is the collected run (perf.log with `=== chain N/M end ... at=` lines and the wav files). Game N ends at the emulated
      time `at=` of its line (the Wii clock, whole seconds, counted from the audio dump's start: the dump file name holds it); the
      poll file gives the host time at which the dump held that many emulated seconds. Game N costs the host time from the end of
      game N-1 (game 1: from the first sample) to its own end, so the switch into a game is part of it. Prints the table and,
      with --out, writes the cost file `NN SECONDS` that quick_pick.py reads. The boundaries are good to about a second (the
      Wii clock has whole seconds): a game of a few seconds is +-20%, the sum is exact.
"""
import glob
import os
import re
import sys
import time
from datetime import datetime

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from chain_table import END  # noqa: E402

RATE = 192000.0   # bytes per emulated second of the dtk dump (48 kHz, 16 bit, stereo)


def poll(prof, out, secs):
    t0 = time.time()
    with open(out, "w", buffering=1) as f:
        while time.time() - t0 < secs:
            for p in glob.glob(os.path.join(prof, "Dump", "Audio", "*dtkdump.wav")):
                try:
                    f.write("%.3f %d\n" % (time.time(), os.stat(p).st_size))
                except OSError:
                    pass
            time.sleep(0.5)


def table(pollf, run, outf):
    pts = []
    for line in open(pollf):
        w = line.split()
        if len(w) == 2:
            pts.append((float(w[0]), int(w[1])))
    pts.sort()
    env = []   # monotone envelope: the most bytes seen so far
    for t, b in pts:
        if not env or b > env[-1][1]:
            env.append((t, b))
    wav = (glob.glob(os.path.join(run, "*dtkdump.wav")) or glob.glob(os.path.join(run, "*dspdump1.wav")))[0]
    m = re.search(r"(\d{4}-\d\d-\d\d)_(\d\d)-(\d\d)-(\d\d)", os.path.basename(wav))
    base = datetime.strptime("%s %s:%s:%s" % m.groups(), "%Y-%m-%d %H:%M:%S")
    ends = []
    for line in open(os.path.join(run, "perf.log"), errors="replace"):
        g = END.match(line.rstrip("\r\n"))
        if g and g["at"]:   # a game's end time is its at= (older builds lack it: no row)
            at = datetime.strptime(g["at"], "%Y-%m-%dT%H:%M:%S")
            ends.append((int(g["n"]), int(g["vblanks"]), (at - base).total_seconds(), g["rom"]))

    def host_at(bytes_):   # host epoch at which the dump held `bytes_` bytes (linear between polls)
        for (t1, b1), (t2, b2) in zip(env, env[1:]):
            if b1 <= bytes_ <= b2:
                return t1 + (t2 - t1) * (bytes_ - b1) / max(1, b2 - b1)
        return env[-1][0] if bytes_ > env[-1][1] else env[0][0]

    rows, prev_h, prev_e = [], env[0][0], 0.0
    for n, vbl, emu_end, rom in ends:
        h = host_at(emu_end * RATE)
        rows.append((n, vbl, emu_end - prev_e, h - prev_h, rom))
        prev_h, prev_e = h, emu_end
    tot_h = sum(r[3] for r in rows)
    tot_e = sum(r[2] for r in rows)
    print("%3s %6s %9s %8s %6s  %s" % ("N", "vbl", "emu s", "host s", "emu/h", "rom"))
    for n, vbl, e, h, rom in rows:
        print("%3d %6d %9.1f %8.1f %6.2f  %s" % (n, vbl, e, h, e / h if h > 0 else 0, rom))
    print("sum %6s %9.1f %8.1f %6.2f   (dump ran %.1f s of host time, %.1f s of emulated time)" % ("", tot_e, tot_h, tot_e / tot_h, env[-1][0] - env[0][0], env[-1][1] / RATE))
    if outf:
        with open(outf, "w", newline="\n") as f:
            f.write("# host seconds per game of a gate run (scripts/quick_hosttime.py table; AUDIO_DUMP=1 run %s)\n" % os.path.basename(run.rstrip("/\\")))
            f.write("# N  host seconds   (emulated seconds, rom)\n")
            for n, vbl, e, h, rom in rows:
                f.write("%d %.1f   # %.1f emu s, %s\n" % (n, max(h, 0.0), e, rom))
        print("wrote", outf)


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) >= 3 and a[0] == "poll":
        poll(a[1], a[2], float(a[3]) if len(a) > 3 else 1800)
    elif len(a) >= 3 and a[0] == "table":
        table(a[1], a[2], a[a.index("--out") + 1] if "--out" in a else "")
    else:
        sys.exit(__doc__)
