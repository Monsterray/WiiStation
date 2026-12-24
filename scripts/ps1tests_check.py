"""ps1tests_check.py [BASE] RUN [--ref DIR] [--test NAME] [--all]

Compares a run's console output (RUN/tty.log, from scripts/chains/ps1tests.txt) with the
console output of the same JaCzekanski ps1-tests program on a real PlayStation
($PS1_TESTS/ref/<dir>_<test>.psx.log; PS1_TESTS names the ps1-tests folder, no default). A line is matched to the real one with the
same label (the line with its numbers taken out), so a value that is off shows as
"PS1 ... / emu ...", and a line the program never printed (it hung or gave up) as missing.
With BASE, both runs are shown against the PS1, line by line, for an A/B of two cores.

Per test: SAME (every line as on the PS1), or the count of lines that differ or are missing.
--all prints the same lines too; --test NAME only the tests with NAME in their name.

The pass rule: WiiStation is known to differ from a PS1 on many lines (Docs/plans/ACCURACY.md), so a change is judged
against the run before it. With BASE, RUN passes when every line that BASE has as on the PS1 is still so; without
BASE, only when every line is as on the PS1. The last line is RESULT and the exit code follows it:
  0 pass   1 a line is worse than in BASE (without BASE: differs from the PS1)   2 usage
  4 not judged: PS1_TESTS is not set, there are no reference logs, or a test has no output in RUN or in BASE
"""
import os
import pathlib, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cliutil import flag  # noqa: E402
import tools  # noqa: E402

PS1_TESTS = tools.get("PS1_TESTS", False) or ""   # the ps1-tests release folder (bin/, ref/); unset skips
REF = pathlib.Path(PS1_TESTS) / "ref"


def clean(line):
    return line.rstrip().removeprefix("% ")


def label(line):
    line = re.sub(r"0x[0-9a-fA-F]+|-?\d+(\.\d+)?|--CRASH--", "#", line)
    return re.sub(r"\s+", " ", line).strip()   # columns pad to the value's width


def refs(d):
    out = {}
    for p in sorted(d.glob("*.psx.log")):
        lines = [clean(l) for l in p.read_text(errors="replace").splitlines()]
        lines = [l for l in lines if l]
        out[p.name.removesuffix(".psx.log")] = lines
    return out


def sections(tty, ref):
    """the tty.log lines from each test's banner (its reference's first line) to the next"""
    lines = [clean(l) for l in tty.read_text(errors="replace").splitlines()]
    starts = sorted((i, name) for name, r in ref.items() for i, l in enumerate(lines) if l == r[0])
    out = {}
    for k, (i, name) in enumerate(starts):
        end = starts[k + 1][0] if k + 1 < len(starts) else len(lines)
        out[name] = [l for l in lines[i:end] if l]
    return out


def by_label(lines):
    d = {}
    for l in lines:
        d.setdefault(label(l), []).append(l)
    return d


def wrong(ref_lines, got):
    """the PS1's lines that this output does not have"""
    have = by_label(got)
    return [l for l in ref_lines if l not in have.get(label(l), [])]


def not_run(why):
    print(f"RESULT: NOT RUN: {why}")
    return 4


def main():
    a = sys.argv[1:]
    ref_dir = pathlib.Path(flag(sys.argv, "--ref", REF))
    only = flag(sys.argv, "--test")
    show_all = "--all" in a
    for x in a:
        if x.startswith("--") and x not in ("--ref", "--test", "--all"):
            print(f"unknown option {x}")
            return 2
    runs = [x for i, x in enumerate(a) if not x.startswith("--") and (i == 0 or a[i - 1] not in ("--ref", "--test"))]
    if len(runs) not in (1, 2):
        print("usage: ps1tests_check.py [BASE] RUN [--ref DIR] [--test NAME] [--all]")
        return 2
    if not PS1_TESTS and "--ref" not in a:
        return not_run("PS1_TESTS is not set (the ps1-tests folder with ref/)")
    ref = refs(ref_dir)   # all of them, also with --test: they cut the console output into tests
    names = [n for n in ref if not only or only in n]
    if not names:
        return not_run(f"{ref_dir} has no *.psx.log" + (f" for {only}" if only else ""))
    secs, missing, worse = [], [], 0
    for r in runs:
        tty = pathlib.Path(r) / "tty.log"
        if not tty.is_file():
            return not_run(f"{r} has no tty.log (not a ps1-tests run, or it did not end)")
        secs.append(sections(tty, ref))
    for name in names:
        rl = ref[name]
        got = [s.get(name) for s in secs]
        heads = []
        for r, g in zip(runs, got):
            if g is None:
                heads.append(f"{pathlib.Path(r).name}: NOT RUN")
                missing.append(f"{name} in {pathlib.Path(r).name}")
                continue
            bad = len(wrong(rl, g))
            heads.append(f"{pathlib.Path(r).name}: " + ("SAME" if not bad else f"{bad}/{len(rl)} lines differ or missing"))
        if None not in got:
            known = wrong(rl, got[0]) if len(got) == 2 else []
            new = [l for l in wrong(rl, got[-1]) if l not in known]
            worse += len(new)
            heads += [f"{len(new)} worse"] if new and len(got) == 2 else []
        print(f"== {name}: " + " | ".join(heads))
        if only is None and all(h.endswith("SAME") or h.endswith("NOT RUN") for h in heads) and not show_all:
            continue
        maps = [by_label(g) if g else {} for g in got]
        seen = {}
        for l in rl:
            k = label(l)
            n = seen.get(k, 0)
            seen[k] = n + 1
            emu = [(m.get(k, [])[n] if n < len(m.get(k, [])) else "(missing)") for m in maps]
            if not show_all and all(e == l for e in emu):
                continue
            print(f"   PS1  {l}")
            for r, e in zip(runs, emu):
                print(f"   {'=' if e == l else '*'} {pathlib.Path(r).name:<9} {e}")
    if worse:
        print(f"RESULT: FAIL: {worse} lines " + ("worse than in the base" if len(runs) == 2 else "differ from the PS1 (no base given)"))
        return 1
    if missing:
        return not_run("no output of " + ", ".join(missing))
    print(f"RESULT: PASS: {len(names)} tests, " + ("no line worse than in the base" if len(runs) == 2 else "every line as on the PS1"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
