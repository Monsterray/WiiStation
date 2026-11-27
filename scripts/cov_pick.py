"""cov_pick.py RUNS CHAINS [--must N,N,...] [--min-gain B] [--out GATE.txt] [--only SUBSYSTEMS]

Chooses the reference set from coverage-probe runs: greedy set cover over basic blocks, cost = the game's
vblanks. RUNS is one folder with cov_NN.bin files, or several joined with commas (one per probe part); CHAINS
is the matching chain file(s) in the same order. Game numbers run on across the parts (part 2 starts after the
last game of part 1). Always takes the --must games first (e.g. the proven ref_gate lines), then the game with
the most NEW blocks per vblank until no game adds --min-gain blocks (default 20). Prints each pick with its gain,
the running total per subsystem at the end, and writes the chain file when --out is given.

How to get the inputs (the probe chain is generated, not kept in the repo):
  1. python scripts/make_cov_probe.py scripts/chains/cov_probe.txt   writes cov_probe1.txt ... (30 games each)
  2. for each part: bash scripts/wsx.sh covbase scripts/chains/cov_probeN.txt   (cov build + chain run, minutes;
     keeps the store C:/wiistation-lib/cov/<rev12>_cw_cov_probeN_<key>/ with bins/ and idx.json)
  3. python scripts/cov_pick.py STORE1/bins,STORE2/bins,... scripts/chains/cov_probe1.txt,... --must ... --out NEW.txt
     (a store's idx.json is found next to its bins/; pass --idx FILE to name another)

--only a,b  count only those subsystems (cov_report.SUBSYSTEMS names) when judging gain
--idx FILE  the idx.json of the cov build (default: ../idx.json of the first RUN)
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
    runs, chains = a[0].split(","), a[1].split(",")
    chain = chains[0]
    if len(runs) != len(chains):
        sys.exit("cov_pick: %d runs but %d chains" % (len(runs), len(chains)))
    opt = {"--must": "", "--min-gain": "20", "--out": None, "--only": "", "--overhead": "300", "--idx": None}
    for k in range(2, len(a), 2):
        opt[a[k]] = a[k + 1]
    idx = opt["--idx"] or os.path.join(os.path.dirname(os.path.abspath(runs[0])), "idx.json")
    sites = cov_report.table(idx)
    only = set(x for x in opt["--only"].split(",") if x)
    count = {s[0] for s in sites if not only or cov_report.subsystem(s[1], s[2]) in only}
    ents, games, cov = [], [], {}
    for run, ch in zip(runs, chains):
        off, part = len(ents), chain_entries(ch)
        ents += part
        for g in cov_report.run_games(run):
            games.append(off + g)
            cov[off + g] = cov_report.covered_set(run, g) & count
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
            f.write("CHAIN\n# reference set chosen by scripts/cov_pick.py from %s (block coverage, Docs/TEST_METHOD_DESIGN.md)\n" % ",".join(os.path.basename(c) for c in chains))
            for g, _ in picked:
                e = ents[g - 1]
                for p in e[0]:
                    f.write(p + "\n")
                f.write("\n".join(e[1:]) + "\n")
        print("wrote", opt["--out"])


if __name__ == "__main__":
    main()
