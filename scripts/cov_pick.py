"""cov_pick.py IDX.json RUN CHAIN [--must N,N,...] [--min-gain B] [--out GATE.txt] [--only SUBSYSTEMS]

Chooses the reference set from a coverage-probe run (scripts/chains/cov_probe.txt run on a PROBES=cov
build): greedy set cover over basic blocks, cost = the game's vblanks. Always takes the --must games
first (e.g. the proven ref_gate lines), then the game with the most NEW blocks per vblank until no
game adds --min-gain blocks (default 20). Prints each pick with its gain, the running total per
subsystem at the end, and writes the chain file when --out is given.

--only a,b  count only those subsystems (cov_report.SUBSYSTEMS names) when judging gain
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import cov_report  # noqa: E402


def chain_entries(chain):
    lines = [l.rstrip("\r\n") for l in open(chain, errors="replace") if l.strip()]
    out, pend = [], []
    body = [l for l in lines if not l.startswith("#") or l.startswith("#expect")]
    if body and body[0].strip() == "CHAIN":
        body = body[1:]
    i = 0
    while i + 2 < len(body) + 0:
        pend = []
        while body[i].startswith("#expect"):
            pend.append(body[i]); i += 1
        out.append((pend, body[i], body[i + 1], body[i + 2]))
        i += 3
    return out


def main():
    a = sys.argv[1:]
    if len(a) < 3:
        sys.exit(__doc__)
    idx, run, chain = a[0], a[1], a[2]
    opt = {"--must": "", "--min-gain": "20", "--out": None, "--only": "", "--overhead": "300"}
    for k in range(3, len(a), 2):
        opt[a[k]] = a[k + 1]
    sites = cov_report.table(idx)
    only = set(x for x in opt["--only"].split(",") if x)
    count = {s[0] for s in sites if not only or cov_report.subsystem(s[1], s[2]) in only}
    ents = chain_entries(chain)
    games = cov_report.run_games(run)
    cov = {g: cov_report.covered_set(run, g) & count for g in games}
    # cost: the game's vblanks plus a per-game start/stop overhead (about 5 s of host time, 300 vblanks)
    over = int(opt["--overhead"])
    cost = {g: over + (int(re.match(r"\d+", ents[g - 1][1]).group(0)) if g - 1 < len(ents) else 600) for g in games}
    picked, have = [], set()
    for g in [int(x) for x in opt["--must"].split(",") if x]:
        if g in cov:
            picked.append((g, len(cov[g] - have))); have |= cov[g]
    left = set(games) - {p[0] for p in picked}
    while left:
        best = max(left, key=lambda g: len(cov[g] - have) / cost[g])
        gain = len(cov[best] - have)
        if gain < int(opt["--min-gain"]):
            break
        picked.append((best, gain)); have |= cov[best]; left.discard(best)
    tot = sum(cost[g] for g, _ in picked)
    for g, gain in picked:
        e = ents[g - 1]
        print("game %2d  +%5d blocks  %5d vbl  %s | %s" % (g, gain, cost[g], e[3], e[1].split(None, 1)[-1][:50]))
    print("picked %d of %d games, %d vblanks incl. overhead (%.0f s guest at 60/s), %d of %d blocks" % (len(picked), len(games), tot, tot / 60.0, len(have), len(count)))
    never = [g for g in left]
    if never:
        print("not picked (nothing new): " + ", ".join(str(g) for g in sorted(never)))
    cov_report.summarize(sites, {x: 1 for x in have}, "PICKED")
    if opt["--out"]:
        with open(opt["--out"], "w", newline="\n") as f:
            f.write("CHAIN\n# reference set chosen by scripts/cov_pick.py from %s (block coverage, TEST_METHOD.md)\n" % os.path.basename(chain))
            for g, _ in picked:
                e = ents[g - 1]
                for p in e[0]:
                    f.write(p + "\n")
                f.write("\n".join(e[1:]) + "\n")
        print("wrote", opt["--out"])


if __name__ == "__main__":
    main()
