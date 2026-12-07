"""quick_pick.py BINS_DIR IDX.json CHAIN COST_SOURCE [--n 10] [--budget S|--budget-pct P] [--overhead S] [--exclude a,b] [--skip 6,18]
                [--min-sub PCT] [--min-subs a,b,...] [--out quick_gate.txt]

Chooses the quick chain (Docs/testing/TEST_METHOD_DESIGN.md, "Quick mode"): N games of the full chain that cover the most guest code per
second of a gate run, with a floor of coverage in every subsystem.
  BINS_DIR       the bins/ folder of a windowed coverage store of the full chain (cov_NN.bin: the blocks game NN ran inside go())
  IDX.json       the store's index (idx.json: every instrumented block with its file and function)
  CHAIN          the full chain file (scripts/chains/ref_gate2.txt): game NN = the NNth entry
  COST_SOURCE    what a game costs, in seconds:
                   a COST FILE (a text file: one line per game, `NN SECONDS`, `#` lines ignored; HOST seconds of the game in a gate run,
                   scripts/chains/ref_gate2.hosttime.txt), or
                   a perf.log of a gate run: the emulated wall time of the game (chain_table) plus --overhead seconds. The emulated time
                   is NOT the host time (a game of tight JIT loops, test-all, runs far faster than the Wii; an OpenGX game runs at about
                   1x), so a pick costed by it misses its time target: use a cost file.
  --overhead S   added to every game's cost (default 4 with a perf.log, 0 with a cost file: a host-time cost holds the switch already)
Counts only blocks outside --exclude (subsystem names of cov_report.SUBSYSTEMS; default vendor,ppc-old-dynarec: third-party code and
the old recompiler, which is linked and never run).
  --min-sub PCT  every subsystem of --min-subs must keep at least PCT percent of the blocks the FULL chain runs in it (default 0 = no
                 floor; the pick is then the most blocks per second, and it drops the whole of a subsystem that only one slow game runs)
  --min-subs     the subsystems the floor holds for (default: the ones a PlayStation program exercises: gte, gpu-opengx, gpu-soft, spu,
                 mdec, cdrom, cd-readers, cpu-core, pads-sio, memcard-state, disc-load)
  --iso-s-per-gb S  host seconds a game folder costs per GiB, once per folder (default 0 = not counted). A run copies every folder of
                 its chain into the SD image and syncs it back at the end, so a chain with big discs is slow before and after its
                 games: measured 2026-11-23 about 16 s per GiB (a Spyro-only chain 13 s/GiB, the 10-game quick chain 16, the full chain 20)
  --lib DIR      where the folders are (default $GAME_LIBRARY/games; GAME_LIBRARY from ~/wii-tools.env, scripts/tools.py)
  --budget S / --budget-pct P   the most seconds the pick may cost (P = percent of the whole chain's cost: games + folders)
Search: greedy by new blocks per second, then moves (add, drop, swap) while (shortfall of the floors, blocks) improves and the budget
holds. Prints each pick with its gain and cost, the share of the full chain's blocks and, per subsystem, the share the pick keeps.
--out writes the quick chain file: the picked entries in their chain order (a game's own entry, so its settings and input are the
same as in the full chain), a `#quick` header line (abcheck labels such a chain as quick, whatever its name) and the numbers behind
the pick as comments.
"""
import os
import random
import sys
import textwrap

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import chain_table  # noqa: E402
import cov_pick  # noqa: E402
import cov_report  # noqa: E402
import tools  # noqa: E402

DEFAULT_MIN_SUBS = "gte,gpu-opengx,gpu-soft,spu,mdec,cdrom,cd-readers,cpu-core,pads-sio,memcard-state,disc-load"


def gate_walls(perf_log):
    """{game number: emulated wall seconds of the gate run}"""
    out = {}
    for n, _rom, vbl, blk in chain_table.games(perf_log):
        r = chain_table.row(blk, vbl)
        if r:
            out[n] = r["wall_s"]
    return out


def read_costs(path):
    """({game number: seconds}, True) from a cost file (`NN SECONDS` per line); ({}, False) for any other file (a perf.log)"""
    out = {}
    with open(path, "r", errors="replace") as f:
        for line in f:
            w = line.split()
            if len(w) >= 2 and w[0].isdigit():
                try:
                    out[int(w[0])] = float(w[1])
                except ValueError:
                    pass
    return out, bool(out)


def main():
    a = sys.argv[1:]
    if len(a) < 4:
        sys.exit(__doc__)
    bins, idx, chain, src = a[:4]
    opt = {"--n": "10", "--budget": "", "--budget-pct": "", "--overhead": "", "--exclude": "vendor,ppc-old-dynarec", "--skip": "",
           "--out": "", "--min-sub": "0", "--min-subs": DEFAULT_MIN_SUBS, "--iso-s-per-gb": "0",
           "--lib": ""}
    for k in range(4, len(a), 2):
        if a[k] not in opt or k + 1 >= len(a):
            sys.exit("quick_pick: bad option %s\n%s" % (a[k], __doc__))
        opt[a[k]] = a[k + 1]
    n_pick = int(opt["--n"])
    excl = {x for x in opt["--exclude"].split(",") if x}
    sites = cov_report.table(idx)
    sub_of = {s[0]: cov_report.subsystem(s[1], s[2]) for s in sites}
    count = {x for x, sname in sub_of.items() if sname not in excl}
    ents = cov_pick.chain_entries(chain)
    skip = {int(x) for x in opt["--skip"].split(",") if x}
    games = cov_report.run_games(bins)
    pool = [g for g in games if g not in skip]
    cov = {g: cov_report.covered_set(bins, g) & count for g in games}
    costs, hostcost = read_costs(src)
    if hostcost:
        over = float(opt["--overhead"] or 0)
        miss = [g for g in games if g not in costs]
        if miss:
            sys.exit("quick_pick: the cost file has no line for game(s) %s" % ", ".join(map(str, miss)))
        cost = {g: costs[g] + over for g in games}
        what = "host seconds"
    else:
        over = float(opt["--overhead"] or 4)
        wall = gate_walls(src)
        cost = {g: wall.get(g, 0.0) + over for g in games}
        what = "emulated seconds"
    # a game's folder is copied into the run's SD image and synced back at the end: that costs host time by the size, once per folder
    folder = {g: ents[g - 1][2].replace("sd:/wiistation/isos/", "") for g in games}
    iso_cost = {f: 0.0 for f in folder.values()}
    gbs = float(opt["--iso-s-per-gb"])
    if gbs > 0:
        opt["--lib"] = opt["--lib"] or os.path.join(tools.get("GAME_LIBRARY"), "games")
        for f in iso_cost:
            nbytes = 0
            for r, _d, fs in os.walk(os.path.join(opt["--lib"], f)):
                nbytes += sum(os.path.getsize(os.path.join(r, x)) for x in fs)
            iso_cost[f] = gbs * nbytes / 2.0 ** 30
    full = set().union(*cov.values())
    allc = sum(cost.values()) + sum(iso_cost.values())
    budget = float(opt["--budget"]) if opt["--budget"] else (allc * float(opt["--budget-pct"]) / 100.0 if opt["--budget-pct"] else None)
    # per-subsystem floors, over the blocks the full chain runs in the subsystem
    sub_full = {}
    for b in full:
        sub_full.setdefault(sub_of[b], set()).add(b)
    floor_pct = float(opt["--min-sub"])
    floors = {}
    if floor_pct > 0:
        for sname in [x for x in opt["--min-subs"].split(",") if x]:
            if sname in sub_full:
                floors[sname] = floor_pct / 100.0 * len(sub_full[sname])

    # the search works on bit masks: bit i = the i-th counted block
    bit = {b: i for i, b in enumerate(sorted(count))}
    mask = {g: sum(1 << bit[b] for b in cov[g]) for g in games}
    submask = {n: sum(1 << bit[b] for b in sub_full[n]) for n in floors}

    def shortfall(have):
        return sum(max(0.0, need - (have & submask[n]).bit_count()) / need for n, need in floors.items())

    def mask_of(sel):
        m = 0
        for g in sel:
            m |= mask[g]
        return m

    def union(sel):
        return set().union(*(cov[g] for g in sel)) if sel else set()

    def score(sel):
        have = mask_of(sel)
        return (-round(shortfall(have), 9), have.bit_count())

    def cost_of(sel):
        return sum(cost[g] for g in sel) + sum(iso_cost[f] for f in {folder[g] for g in sel})

    def fits(sel):
        return budget is None or cost_of(sel) <= budget

    def climb(sel):
        """moves while (shortfall, blocks) improves: add, drop, swap"""
        while True:
            moves = []
            if len(sel) < n_pick:
                moves += [sel + [g] for g in pool if g not in sel]
            moves += [[x for x in sel if x != o] for o in sel]
            moves += [[x for x in sel if x != o] + [g] for o in sel for g in pool if g not in sel]
            best_t, best_s = None, score(sel)
            for t in moves:
                if t and fits(t):
                    s = score(t)
                    if s > best_s:
                        best_t, best_s = t, s
            if best_t is None:
                return sel
            sel = best_t

    # start 1: greedy by new blocks per second (while a floor is short, the shortfall a game removes counts first); then 60 random
    # starts (seeded, so a pick is repeatable); the best end point by (shortfall, blocks) wins
    sel, have = [], 0
    while len(sel) < n_pick:
        left = [g for g in pool if g not in sel and fits(sel + [g])]
        if not left:
            break
        sf = shortfall(have)
        used = {folder[x] for x in sel}

        def mcost(g):   # what adding game g costs: its own time, and its folder when no pick has it yet
            return max(cost[g] + (0 if folder[g] in used else iso_cost[folder[g]]), 1e-6)
        if sf > 0:
            best = max(left, key=lambda g: ((sf - shortfall(have | mask[g])) * 1000 + (mask[g] & ~have).bit_count()) / mcost(g))
        else:
            best = max(left, key=lambda g: (mask[g] & ~have).bit_count() / mcost(g))
        if not mask[best] & ~have:
            break
        sel.append(best)
        have |= mask[best]
    sel = climb(sel)
    rnd = random.Random(1)
    for _ in range(60):
        t = []
        for g in rnd.sample(pool, len(pool)):
            if len(t) < n_pick and fits(t + [g]):
                t.append(g)
        t = climb(t)
        if score(t) > score(sel) or (score(t) == score(sel) and cost_of(t) < cost_of(sel)):
            sel = t
    sel.sort()
    got = union(sel)
    print("quick pick: %d of %d games, %d of %d counted blocks (%.1f%%), cost %.0f s of %.0f s (%.1f%%, %s)" % (
        len(sel), len(games), len(got), len(full), 100.0 * len(got) / len(full), cost_of(sel), allc, 100.0 * cost_of(sel) / allc, what))
    seen = set()
    for g in sel:
        e = ents[g - 1]
        new = len(cov[g] - seen)
        seen |= cov[g]
        print("game %2d: %5d blocks (%5d not in the games before it), %6.1f s  %s | %s" % (g, len(cov[g]), new, cost[g], e[3], e[1].split(None, 1)[-1][:50]))
    print("the full chain's games left out: " + ", ".join("%d (%d blocks, %.0f s)" % (g, len(cov[g]), cost[g]) for g in games if g not in sel))
    print("per subsystem (blocks the full chain runs in it / kept by the pick):")
    persub = []
    for sname in sorted(sub_full, key=lambda x: -len(sub_full[x])):
        k = len(sub_full[sname] & got)
        persub.append((sname, len(sub_full[sname]), k))
        print("  %-16s %6d %6d  %5.1f%%%s" % (sname, len(sub_full[sname]), k, 100.0 * k / len(sub_full[sname]),
              "   (floor %.0f%%: %s)" % (floor_pct, "ok" if k >= floors[sname] - 1e-9 else "MISSED") if sname in floors else ""))
    missed = [p[0] for p in persub if p[0] in floors and p[2] < floors[p[0]] - 1e-9]
    if missed:
        print("NOTE: the floor of %.0f%% is not reachable within the budget for: %s" % (floor_pct, ", ".join(missed)))
    if opt["--out"]:
        with open(opt["--out"], "w", newline="\n") as f:
            f.write("CHAIN\n#quick\n")
            f.write("# quick chain: %d games of %s chosen by scripts/quick_pick.py; it holds %d of the %d blocks the full chain runs in the go() window\n" % (len(sel), os.path.basename(chain), len(got), len(full)))
            f.write("# (%.1f%%; vendor and the old recompiler not counted) at %.0f s of the full chain's %.0f s of %s (%.1f%%; games%s).\n" % (100.0 * len(got) / len(full), cost_of(sel), allc, what, 100.0 * cost_of(sel) / allc, " plus %.0f s per GiB of disc folders" % gbs if gbs > 0 else ""))
            txt = "Per subsystem, blocks kept of the full chain's%s: " % (" (floor %.0f%%)" % floor_pct if floors else "") + \
                "; ".join("%s %d/%d (%.0f%%)" % (n, k, t, 100.0 * k / t) for n, t, k in persub)
            f.write("\n".join(textwrap.wrap(txt, 130, initial_indent="# ", subsequent_indent="#   ")) + "\n")   # a chain line is read into 256 bytes
            f.write("# Games (number in %s): %s\n" % (os.path.basename(chain), ", ".join(str(g) for g in sel)))
            f.write("# An abcheck of this chain answers `SAME (quick, N games) - not a proof` at best; the full proof is ref_gate2.txt.\n")
            for g in sel:
                e = ents[g - 1]
                for p in e[0]:
                    f.write(p + "\n")
                f.write("\n".join(e[1:]) + "\n")
        print("wrote", opt["--out"])


if __name__ == "__main__":
    main()
