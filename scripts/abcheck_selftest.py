"""abcheck_selftest.py [COV.json]

End-to-end self-test of `wsx.sh abcheck` with NO Dolphin and no build. It makes a throw-away git repo that holds a copy
of the scripts abcheck uses (and stand-ins for the run drivers and presets that the chain key hashes) and cdrom.c as it was
at a real reference's revision, points WSX_RUNS and COV_LIB at a temp folder, and puts there fake DOL files, finished fake chain
runs (per-vblank record, run settings) and the pointer files, so abcheck reuses them instead of running a chain. The coverage
references are copies of the real one (default: the newest ref_gate2 with a line map in $GAME_LIBRARY/cov) whose revision
points at commits of the throw-away repo, each with the bins/ folder covbase writes (per-vblank record and run settings of its
cov run); the changed lines are picked from its index (a line of a block that ran, a line of a block that never ran).
What the LAST LINE and the exit code must be (the owner's bar: PROVEN only when proven, never anything else with exit 0):
  gate vs gate, SAME, changed line ran, DOL bytes differ, BASE reference exact, ABC_NEW_COV=1 and a NEW store, both pass
    abcmp.py --refcheck against their gate runs                   RESULT: PROVEN                              0
  the same without ABC_NEW_COV (new side not measured)            RESULT: SAME, NOT PROVEN (...)              5
  ABC_NEW_COV=1 or ABC_BASE_COV=1 with WORKTREE, no rev, or no commit  abcheck refuses                       2
  ABC_NEW_COV=1 / ABC_BASE_COV=1, no store, the (faked) cov build fails  NOT PROVEN (... coverage could not be made) 5
    (COV_BUILD_CMD is the test hook; the worktree COV_WT is created and checked out at that revision)
  the changed line never ran in the reference                     NOT PROVEN (... NOT EXERCISED)              5
  BASE moved on from the stored reference by docs only / a plain .c  NOT PROVEN: "no reference for BASE <rev12>", no nearby-revision rule  5
  a reference measured on exactly BASE                            PROVEN                                      0
  a reference (BASE or NEW side) whose per-vblank record, settings.cfg or dolphin-options.txt differs from its gate run, that
    has no bins/, or that records only VSG2 or VSG3                NOT PROVEN, the --refcheck reason named     5
  the picture (VSG5 + frm_NN.bin, the frame sequence): VSG3/VSG4 gate runs, options without XFBToTextureEnable=False, frame hashes
    that never change, a missing frame file, the FPS overlay on (settings.cfg: last FPS line not 0), a drv that never changes
                                                                  NOT PROVEN (picture not in the record,
                                                                  overlay on, driver output not in the record) 5
  a frame sequence or drv difference                              RESULT: DIFFER                              1
  chain key: a change in scripts/runfiles/*, scripts/dolphin_run.sh, scripts/profile.sh or profiles/template/* changes it (a
    missing file too), a change in scripts/wsx.sh does not; audit 5's repro_settings ends NOT PROVEN, PROVEN after remaking
  the HTTPS stack (issue #3, section https) in one DOL only, or in both DOLs but not in the BASE reference
                                                                  NOT PROVEN (the builds differ in the HTTPS stack ...) 5
  light vs light, gate vs light, identical DOL bytes, no revs, usage error, two runs of different chains, a vblank that differs,
    an abcmp tool error: as before (SAME NOT PROVEN 5, INCOMPLETE 3, DIFFER 1, NO COMPARISON 2)
Exit 0 when every case behaves, 1 otherwise (0 and a note when the real reference is missing).
"""
import glob
import hashlib
import json
import os
import re
import shutil
import stat
import struct
import subprocess
import sys
sys.stdout.reconfigure(line_buffering=True)   # a log redirected to a file shows the progress (a buffered one looked like a stall)
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
RUNS0 = os.environ.get("WSX_RUNS") or os.path.join(ROOT, ".runs")
sys.path.insert(0, HERE)
import cov_report  # noqa: E402
import cov_gate  # noqa: E402
import srctree  # noqa: E402
import tools  # noqa: E402

LIB = tools.get("GAME_LIBRARY", False) or ""
COVLIB0 = os.environ.get("COV_LIB") or (LIB + "/cov" if LIB else "")
FIXTURES = os.environ.get("ABTEST_FIXTURES") or (LIB + "/abtest_fixtures" if LIB else "")   # a kept copy of one real reference store (cov/), in case the library is pruned

fails = []
CHAIN = "CHAIN\n100 Core=1\nsd:/wiistation/isos/G\nG.cue\n"
BASH = tools.git_bash()


def fwd(p):
    return p.replace("\\", "/")


def has_lines(p):
    try:
        return "lines" in json.load(open(cov_report.idx_path(p, json.load(open(p)))))
    except (OSError, ValueError, KeyError):
        return False


def is_plain_ref(p):
    """The reference's revision is not a throw-away or edited commit (a new-side store made by `abcheck ABC_NEW_COV=1` lives in
    the same folder and is newer): its cdrom.c still has the stock line 166 `dw.start_vbl = frame_counter;`."""
    r = subprocess.run(["git", "-C", ROOT, "show", json.load(open(p))["rev"] + ":cdrom.c"], capture_output=True)
    t = r.stdout.decode("latin-1").split("\n") if r.returncode == 0 else []
    return len(t) > 165 and t[165].rstrip("\r") == "\tdw.start_vbl = frame_counter;"


def newest_ref():
    c = glob.glob(os.path.join(COVLIB0, "*_ref_gate2_*", "cov.json")) + glob.glob(os.path.join(FIXTURES, "cov", "*_ref_gate2_*", "cov.json"))
    c = sorted((p for p in c if json.load(open(p)).get("rev") and has_lines(p)), key=os.path.getmtime, reverse=True)
    return next((p for p in c if is_plain_ref(p)), c[0] if c else None)


COV = sys.argv[1] if len(sys.argv) > 1 else newest_ref()
if not COV or not os.path.exists(COV) or not BASH:
    print("SKIPPED ENTIRELY, NOT a pass: no coverage file with a revision and a line map, or no bash (run `wsx.sh covbase`, or restore %s/cov)" % FIXTURES)
    sys.exit(0)
ref = json.load(open(COV))
REF_IDX = cov_report.idx_path(COV, ref)


def git(repo, *a):
    return subprocess.run(["git", "-C", repo] + list(a), capture_output=True, text=True, check=True).stdout.strip()


# ABST_ONLY=<name>: run only the cases after a `section(<name>)` call (a mutant of the lock needs the lock cases, not the whole file)
ONLY = os.environ.get("ABST_ONLY")
SECTION = [None]


def section(name):
    if ONLY and name is None and SECTION[0] == ONLY:   # the section asked for is done: report and stop (the rest is skipped anyway)
        print("section %s" % ONLY + ("; FAILED: " + ", ".join(fails) if fails else "; all cases behave"))
        sys.exit(1 if fails else 0)
    SECTION[0] = name


def skipped():
    return bool(ONLY) and SECTION[0] != ONLY


def check_true(name, ok):
    if skipped():
        return
    print("%s %s" % ("ok  " if ok else "FAIL", name))
    if not ok:
        fails.append(name)


def check(name, got, rc, text, anywhere=False):
    if skipped():
        return
    out = got[1].strip().splitlines()
    last = out[-1] if out else ""
    ok = got[0] == rc and text in (got[1] if anywhere else last)
    print("%s %-62s rc=%d %s" % ("ok  " if ok else "FAIL", name, got[0], last[:150]))
    if not ok:
        fails.append(name)
        print("\n".join(out[-12:]))


tmp = fwd(tempfile.mkdtemp(prefix="abcheck_selftest_"))
try:
    r = subprocess.run(["git", "-C", ROOT, "show", ref["rev"] + ":cdrom.c"], capture_output=True)
    if r.returncode:
        print("SKIPPED ENTIRELY, NOT a pass: the reference's revision %s is not in %s" % (ref["rev"][:12], ROOT))
        sys.exit(0)
    src_bytes = r.stdout
    text_lines = [l.decode("latin-1") for l in src_bytes.split(b"\n")]
    idxj = json.load(open(REF_IDX))
    hit = set(ref["hit"])
    by_line, funcs = cov_gate.build_tables(REF_IDX)
    site_line = {a: ln for a, f, fn, ln in idxj["sites"] if f == "cdrom.c"}

    src_ranges = cov_gate.func_ranges(src_bytes.decode("latin-1"))

    def pick(pred):
        for (f, ln), addrs in sorted(by_line.items()):   # never a function-signature line: those are NOT PROVEN by their own rule
            if (f == "cdrom.c" and pred(ln, addrs) and not text_lines[ln - 1].rstrip().endswith("\\") and text_lines[ln - 1].strip()
                    and not cov_gate.in_signature(src_ranges, ln)):
                return ln
    mid = lambda ln, addrs: all(site_line.get(a) != ln for a in addrs)
    ran_line = pick(lambda ln, ad: len(ad) == 1 and ad[0] in hit and mid(ln, ad))
    dead_line = pick(lambda ln, ad: len(ad) == 1 and ad[0] not in hit and mid(ln, ad))
    assert ran_line and dead_line, (ran_line, dead_line)
    print("lines: ran %d, never run %d" % (ran_line, dead_line))

    def touched(line):
        l = list(text_lines)
        l[line - 1] = ";" + l[line - 1]   # a change of the line's code (a trailing space is no change for cov_gate: comment-stripped, normalized hunks)
        return "\n".join(l).encode("latin-1")

    # ---- the throw-away repo: the scripts abcheck uses, stand-ins for the run drivers and presets (their CONTENT is irrelevant, only
    # that chain_key hashes them), a chain, cdrom.c
    repo = tmp + "/repo"
    os.makedirs(repo + "/scripts/chains")
    os.makedirs(repo + "/scripts/runfiles")
    os.makedirs(repo + "/profiles/template/Config")
    os.makedirs(repo + "/Docs")
    for f in ("wsx.sh", "tools_env.sh", "chain_key.py", "chainfile.py", "srctree.py", "abcmp.py", "cov_gate.py", "cov_report.py", "tools.py", "depset.py", "depbundle.sh"):
        shutil.copy(os.path.join(HERE, f), repo + "/scripts/" + f)
    shutil.copy(os.path.join(HERE, "runfiles", "autoinput_none.txt"), repo + "/scripts/runfiles/")
    open(repo + "/scripts/runfiles/settingsRX2022.cfg", "w", newline="\n").write("VideoPlugin = OpenGX\n")
    # stand-in run driver: does nothing, unless STANDIN_SRC names a finished run: then it logs "NAME start|end TIME" to STANDIN_LOG, waits
    # STANDIN_SLEEP seconds and copies that run's record into the run folder (not for a run whose name holds STANDIN_SKIP: that one stays empty)
    open(repo + "/scripts/dolphin_run.sh", "w", newline="\n").write(
        '#!/bin/bash\n# stand-in\n[ -n "${STANDIN_SRC:-}" ] || exit 0\nd="$1"; n=$(basename "$d")\necho "$n start $(date +%s.%N)" >> "$STANDIN_LOG"\n'
        'sleep "${STANDIN_SLEEP:-0}"\ncase "$n" in *"${STANDIN_SKIP:-@@}"*) ;; *) cp "$STANDIN_SRC"/vsig_01.bin "$STANDIN_SRC"/frm_01.bin "$STANDIN_SRC"/perf.log '
        '"$STANDIN_SRC"/dolphin-options.txt "$d/" ;; esac\necho "$n end $(date +%s.%N)" >> "$STANDIN_LOG"\n')
    open(repo + "/scripts/profile.sh", "w", newline="\n").write("#!/bin/bash\nexit 1\n")   # dolphin-busy: no run going
    open(repo + "/profiles/template/Config/GCPadNew.ini", "w", newline="\n").write("[GCPad1]\nDevice = x\n")
    open(repo + "/scripts/chains/t1.txt", "w", newline="\n").write(CHAIN)
    open(repo + "/cdrom.c", "wb").write(src_bytes)
    open(repo + "/Docs/a.md", "w").write("a\n")
    git(repo, "init", "-q")
    git(repo, "config", "user.email", "t@t"); git(repo, "config", "user.name", "t"); git(repo, "config", "core.autocrlf", "false")
    git(repo, "add", "-A"); git(repo, "commit", "-q", "-m", "base")
    base = git(repo, "rev-parse", "HEAD")

    def commit(files, msg, parent=None):
        git(repo, "checkout", "-q", "-f", parent or base)
        for p, c in files.items():
            open(repo + "/" + p, "wb").write(c)
        git(repo, "add", "-A"); git(repo, "commit", "-q", "-m", msg)
        return git(repo, "rev-parse", "HEAD")
    ran = commit({"cdrom.c": touched(ran_line)}, "ran line")
    ran2 = commit({"cdrom.c": touched(ran_line).replace(b"\n", b" \n", 1)}, "ran line, other edit")   # no new-side store for this one
    dead = commit({"cdrom.c": touched(dead_line)}, "dead line")
    docs = commit({"Docs/a.md": b"b\n"}, "docs only")
    ran_docs = commit({"cdrom.c": touched(ran_line)}, "ran line on the docs-only commit", parent=docs)
    # a BASE that moved on from `base` (where the only reference was measured) by docs and a host script only, or by a plain .c
    basedocs = commit({"Docs/a.md": b"c\n", "scripts/host_only.py": b"x = 1\n"}, "base moved: docs and a host script")
    ran_d = commit({"cdrom.c": touched(ran_line)}, "ran line on the moved base", parent=basedocs)
    baseplain = commit({"other.c": b"int other = 1;\n"}, "base moved: a plain .c")
    ran_c = commit({"cdrom.c": touched(ran_line)}, "ran line on the plain-moved base", parent=baseplain)
    pairs = {}

    def pair(tag):
        """(BASE, NEW) of its own: BASE is a docs-only child of `base` (same code), NEW changes the ran line on top of it"""
        b = commit({"Docs/%s.md" % tag: b"x\n"}, "base for " + tag)
        pairs[tag] = (b, commit({"cdrom.c": touched(ran_line)}, "ran line on " + tag, parent=b))
        git(repo, "checkout", "-q", "-f", base)   # HEAD is `base` again: a cov reference of another revision is made in a worktree
        return pairs[tag]
    git(repo, "checkout", "-q", "-f", base)

    env0 = dict(os.environ, WSX_RUNS=tmp + "/runs", COV_LIB=tmp + "/cov", WSX_NO_LLM="1")
    env0["WSX_NO_WT_SCOPE"] = "1"   # a new-cov worktree must not register itself in the user's Claude config
    for k in ("ABC_BASE_REV", "ABC_NEW_REV", "ABC_RERUN_BASE", "ABC_SECS", "ABC_NEW_COV", "ABC_BASE_COV", "COV_BUILD_CMD", "COV_WT", "COVBASE_REDO", "ABC_PARALLEL", "STANDIN_SRC", "STANDIN_LOG", "STANDIN_SKIP"):
        env0.pop(k, None)

    def wsx(*a, env=None):
        # one stream, in the order a terminal shows it: the RESULT line must be the very last line
        r = subprocess.run([BASH, repo + "/scripts/wsx.sh", *a], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env or env0,
                           stdin=subprocess.DEVNULL)
        return r.returncode, r.stdout
    rc, out = wsx("abckey", "t1.txt")
    cbk = out.strip().splitlines()[-1]
    assert cbk.startswith("t1_"), out

    # ---- what one finished fake chain run holds: everything abcmp.py --refcheck reads
    XFBL = "-C\nGraphics.Hacks.XFBToTextureEnable=False\n"   # what --env XFB_RAM=1 makes dolphin_run.sh pass: the picture is in guest RAM
    # settings.cfg: FPS=0 last, as wsx.sh --set FPS=0 writes it after its own FPS = 1
    SETTINGS, OPTS, INP = "gpuPlugin=2\nFPS=1\nPadType1=1\nFPS=0\n", "-C Dolphin.Core.CPUCore=1\n" + XFBL, "# idle\n"
    OPTS_OTHER = "-C Dolphin.Core.CPUCore=0\n" + XFBL

    def write_run(d, chain=CHAIN, fields=13, n=100, mut=None, settings=SETTINGS, opts=OPTS, inp=INP, inputs=True, fmut=None, frm=True, frm_cut=None, issued=None):
        os.makedirs(d, exist_ok=True)
        open(d + "/chain.txt", "w", newline="\n").write(chain)
        open(d + "/perf.log", "w").write("state: game=1 ram=1 vram=2 spu_hash=3 out_hash=4 pc=5 cycle=6\n")
        rows = [[i] * fields for i in range(n)]
        if fields == 13:
            for r in rows:
                r[12] = min(r[12], 19)   # frm: presents issued so far; never above the 20 frames of frm_01.bin (abcmp refuses frames dropped past the cap)
        if mut:
            mut(rows)
        magic = {7: 0x56534732, 11: 0x56534733, 12: 0x56534734, 13: 0x56534735}[fields]
        open(d + "/vsig_01.bin", "wb").write(struct.pack(">2I", magic, n) + b"".join(struct.pack(">%dI" % fields, *r) for r in rows))
        if fields == 13 and frm:   # frm_01.bin (FRM2): seq, vbl, hash, cfg, kind per frame
            fr = [[i, 5 * i + 1, 0x1000 + i, 0xC0FF, 0] for i in range(20)]
            if fmut:
                fmut(fr)
            body = b"".join(struct.pack(">5I", *f) for f in fr)
            if frm_cut is not None:   # a cut-off file: the header still says len(fr) frames
                body = body[:20 * frm_cut]
            open(d + "/frm_01.bin", "wb").write(struct.pack(">3I", 0x46524d32, len(fr), len(fr) if issued is None else issued) + body)
        if inputs:
            open(d + "/settings.cfg", "w", newline="\n").write(settings)
            open(d + "/dolphin-options.txt", "w", newline="\n").write(opts)
            open(d + "/autoinput.txt", "w", newline="\n").write(inp)

    def store(rev, key=None, bins=True, **kw):
        """a coverage store measured on rev: a copy of the real reference's coverage with its revision set to rev, and (bins=True) the
        bins/ folder covbase writes: the per-vblank record and run settings of the cov run. kw changes how that cov run differs from a
        standard gate run (mut=..., settings=..., fields=...)."""
        d = "%s/cov/%s_cw_%s" % (tmp, rev[:12], key or cbk)
        os.makedirs(d, exist_ok=True)
        json.dump({"idx": REF_IDX, "hit": ref["hit"], "version": 3, "window": "go", "rev": rev}, open(d + "/cov.json", "w"))
        if bins:
            write_run(d + "/bins", **kw)
        return d
    store(base)    # the BASE-side reference of the default cases: measured on exactly `base`, same guest path and settings as the gate runs
    for r_ in (ran, dead, basedocs, ran_d, ran_c):
        store(r_)  # NEW-side references (and basedocs: a BASE-side one)

    def mkrun(runs, dol, key=None, **kw):
        """a finished fake chain run of the one-game chain for this DOL content, and the pointer abcheck reuses"""
        sha = hashlib.sha256(dol).hexdigest()[:16]
        name = "abc_%s_%s" % (sha, key or cbk)
        write_run("%s/%s" % (runs, name), **kw)
        os.makedirs(runs + "/abcache", exist_ok=True)
        open("%s/abcache/%s_%s.run" % (runs, sha, key or cbk), "w").write(name + "\n")

    counter = [0]
    trees = {}

    def stamped(dol, rev):
        """the DOL as `wsx.sh build debug gate` leaves it: the id of the source tree of rev at its end (rev None/False: no stamp)"""
        if not rev:
            return dol
        if rev not in trees:
            try:
                trees[rev] = srctree.tree_id(repo, rev)
            except RuntimeError:   # a revision that is no commit (the refused-revision cases)
                return dol
        return dol + srctree.MAGIC + trees[rev].encode() + b"\n"

    def case(name, want_rc, want_text, bdol=b"fake dol A", ndol=b"fake dol B", brun=None, nrun=None, brev=base, nrev=ran, chain="t1.txt", args=None,
             anywhere=False, env_extra=None, key=None, quick=False, bstamp=None, nstamp=None):
        """brun/nrun: kwargs of write_run (None: a gate-preset run); the two DOLs are files in a fresh runs folder; quick: `abcheck --quick`
        (chain None: the default chain); bstamp/nstamp: the revision whose tree is stamped into that DOL (None: the one it is given as,
        False: no stamp: an old DOL); returns (exit code, output)"""
        if skipped():
            return None
        counter[0] += 1
        runs = "%s/runs%d" % (tmp, counter[0])
        os.makedirs(runs + "/dols")
        env = dict(env0, WSX_RUNS=runs, **(env_extra or {}))
        if brev:
            env["ABC_BASE_REV"] = brev
        if nrev:
            env["ABC_NEW_REV"] = nrev
        bdol = stamped(bdol, brev if bstamp is None else bstamp)
        ndol = stamped(ndol, nrev if nstamp is None else nstamp)
        mkrun(runs, bdol, key=key, **(brun or {}))
        if ndol != bdol:
            mkrun(runs, ndol, key=key, **(nrun or {}))
        open(runs + "/dols/base.dol", "wb").write(bdol)
        open(runs + "/dols/new.dol", "wb").write(ndol)
        a = args if args is not None else ["abcheck"] + (["--quick"] if quick else []) + [runs + "/dols/base.dol", runs + "/dols/new.dol"] + ([chain] if chain else [])
        got = wsx(*a, env=env)
        check(name, got, want_rc, want_text, anywhere)
        return got

    # ---- the cases
    NC = {"ABC_NEW_COV": "1"}
    case("gate vs gate, changed line ran, DOL bytes differ, both references exact and checked: PROVEN", 0, "RESULT: PROVEN", env_extra=NC)
    case("  ... the same WITHOUT ABC_NEW_COV: the new side is not measured", 5, "RESULT: SAME, NOT PROVEN (")
    case("  ... and the output says why", 5, "not measured", anywhere=True)
    case("ABC_NEW_COV=1 with WORKTREE is refused", 2, "needs ABC_NEW_REV to be a commit", nrev="WORKTREE", env_extra=NC)
    case("ABC_NEW_COV=1 without ABC_NEW_REV is refused", 2, "needs ABC_NEW_REV to be a commit", nrev=None, env_extra=NC)
    case("gate vs gate, changed line NEVER ran in the reference", 5, "RESULT: SAME, NOT PROVEN (", nrev=dead, env_extra=NC)
    case("  ... the output names the unexercised function and line", 5, "NOT EXERCISED cdrom.c", nrev=dead, anywhere=True, env_extra=NC)
    case("  ... and the line number", 5, "lines never run (or only partly): %d" % dead_line, nrev=dead, anywhere=True, env_extra=NC)
    # no new-side store for ran2: abcheck makes one in a worktree of its own; the build is faked to fail (no toolchain, no Dolphin here)
    covnew = tmp + "/covnew"
    case("new-side store missing, its cov build fails: NOT PROVEN, says so", 5, "new-side coverage could not be made", nrev=ran2,
         env_extra=dict(NC, COV_BUILD_CMD="false", COV_WT=covnew))
    check_true("  ... a worktree for NEW was made, checked out at NEW", os.path.exists(covnew + "/.git") and git(covnew, "rev-parse", "HEAD") == ran2)
    case("  ... a build that leaves no DOL/ELF fails the same way", 5, "the cov build left no DOL/ELF", nrev=ran2,
         env_extra=dict(NC, COV_BUILD_CMD="true", COV_WT=covnew), anywhere=True)
    # ---- one maker at a time: the lock $COV_LIB/.making holds the maker's Windows PID
    section("lock")
    if not skipped():   # issue #25: the set-up below writes the lock folder; with ABST_ONLY=<another section> skip it whole
        lock = tmp + "/cov/.making"
        graves = lambda: glob.glob(lock + ".dead.*")
        temps = lambda: glob.glob(lock + ".new.*")
        LK = dict(NC, COV_BUILD_CMD="true", COV_WT=covnew)
        os.makedirs(lock, exist_ok=True)
        with open(lock + "/pid", "w") as f:
            f.write(str(os.getpid()))   # this process: alive
        case("another maker holds the lock (live PID): refused, NOT PROVEN, says so", 5, "another one is being made", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="true", COV_WT=covnew), anywhere=True)
        check_true("  ... the lock of the live maker is left alone", open(lock + "/pid").read() == str(os.getpid()))
        check_true("  ... and no folder of an unfinished lock (.making.new.*) is left behind by the refusal", not temps())
        # audit 12, finding 2: a lock with no PID in it can no longer exist (it is built whole and renamed into place), so the one that does is a
        # leftover (the older method's maker killed between its mkdir and the PID write, or a person's mkdir): taken over, not refused for ever
        os.remove(lock + "/pid")
        open(lock + "/stray", "w").write("x")   # not empty: an EMPTY folder is replaced by the rename itself (the next case)
        case("a lock with no PID in it (a leftover: no maker can be in the middle of making one): taken over, not refused for ever", 5,
             "taking over the lock of PID none", nrev=ran2, env_extra=LK, anywhere=True)
        check_true("  ... the build ran and the lock is released", not os.path.exists(lock))
        check_true("  ... the leftover is in a grave (.making.dead.none.<mtime of the folder>)", len(graves()) == 1 and glob.glob(lock + ".dead.none.*") == graves())
        for g in graves():
            shutil.rmtree(g)
        os.makedirs(lock)               # the same, an EMPTY folder: the rename of the new lock onto it simply succeeds
        case("an empty .making (the older method killed right after mkdir): the next maker takes it and builds", 5, "the cov build left no DOL/ELF", nrev=ran2,
             env_extra=LK, anywhere=True)
        check_true("  ... and the lock is released", not os.path.exists(lock))
        os.makedirs(lock, exist_ok=True)
        with open(lock + "/pid", "w") as f:
            f.write("4194300")          # no such process
        case("a lock left by a maker that is gone: taken over, the build runs (and fails here as faked)", 5, "taking over the lock of PID 4194300", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="true", COV_WT=covnew), anywhere=True)
        check_true("  ... and the lock is released after the maker returns", not os.path.exists(lock))
        check_true("  ... the dead lock is in exactly one grave (.making.dead.<PID>.<mtime>), no takeover folder or copy of the old methods exists, no unfinished lock is left",
                   len(graves()) == 1 and not glob.glob(lock + ".takeover*") and not glob.glob(lock + ".stale.*") and not temps())
        for g in graves():
            shutil.rmtree(g)
        # audit 10, finding 2: nothing a killed maker leaves behind may block the next maker for ever
        os.makedirs(lock + ".takeover")         # what the version before left behind when a taker was killed inside it
        os.makedirs(lock, exist_ok=True)
        with open(lock + "/pid", "w") as f:
            f.write("4194300")
        case("a leftover .making.takeover folder (a killed taker of the older method) does not block a takeover", 5, "taking over the lock of PID 4194300", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="true", COV_WT=covnew), anywhere=True)
        check_true("  ... the build ran and the lock is released", not os.path.exists(lock))
        shutil.rmtree(lock + ".takeover")
        for g in graves():
            shutil.rmtree(g)
        os.makedirs(lock + ".dead.4194300.1")   # a grave of a taker killed after the rename, before it made its lock: the lock itself is free
        case("a grave and no lock (the taker was killed between the rename and the new lock): the next maker takes the lock and builds", 5, "the cov build left no DOL/ELF", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="true", COV_WT=covnew), anywhere=True)
        check_true("  ... and the lock is released", not os.path.exists(lock))
        os.makedirs(lock)                       # the same PID died holding another lock later (PIDs are reused): the old grave has another mtime
        with open(lock + "/pid", "w") as f:
            f.write("4194300")
        case("an old grave of the same PID but another lock instance does not block taking over this one", 5, "taking over the lock of PID 4194300", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="true", COV_WT=covnew), anywhere=True)
        check_true("  ... the build ran and the lock is released", not os.path.exists(lock))
        for g in graves():
            shutil.rmtree(g)
        os.makedirs(lock)                       # a maker that already took over THIS dead lock (its grave exists): we refuse, the lock stays
        with open(lock + "/pid", "w") as f:
            f.write("4194300")
        grave = "%s.dead.4194300.%d" % (lock, int(os.stat(lock + "/pid").st_mtime))
        os.makedirs(grave)                      # a real grave holds the moved lock, so it is not empty (a rename onto an EMPTY folder would succeed)
        with open(grave + "/pid", "w") as f:
            f.write("4194300")
        case("the grave of this very dead lock exists (another maker took it over just now): refused, the lock is left alone", 5, "just now", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="true", COV_WT=covnew), anywhere=True)
        check_true("  ... the lock folder and its PID file are untouched", open(lock + "/pid").read() == "4194300")
        shutil.rmtree(lock)
        for g in graves():
            shutil.rmtree(g)
        os.makedirs(lock, exist_ok=True)
        with open(lock + "/pid", "w") as f:
            f.write("4194300x")         # not a PID at all: no maker writes one, so it is no live maker's lock
        case("a lock whose PID file is garbage: taken over like one with no PID (the grave name has no garbage in it)", 5, "taking over the lock of PID none", nrev=ran2,
             env_extra=LK, anywhere=True)
        check_true("  ... the build ran, the lock is released, the garbage is in one grave", not os.path.exists(lock) and len(graves()) == 1)
        for g in graves():
            shutil.rmtree(g)
        # audit 12, finding 2: the unfinished locks (`.making.new.<PID>`) of makers that were killed block nobody and are pruned
        me = os.getpid()
        os.makedirs(lock + ".new.4194300")      # a maker killed after writing its PID into its own folder, before the rename
        with open(lock + ".new.4194300/pid", "w") as f:
            f.write("4194300")
        os.makedirs(lock + ".new.%d" % me)      # the folder of a live maker (this process): not touched
        with open(lock + ".new.%d/pid" % me, "w") as f:
            f.write(str(me))
        case("unfinished locks of dead makers do not block: the next maker builds", 5, "the cov build left no DOL/ELF", nrev=ran2, env_extra=LK, anywhere=True)
        check_true("  ... the folder of the dead PID is pruned, the live maker's is left alone, the lock is released",
                   [os.path.basename(t) for t in temps()] == [".making.new.%d" % me] and not os.path.exists(lock))
        old = os.stat(lock + ".new.%d" % me).st_mtime - 2 * 86400
        os.utime(lock + ".new.%d" % me, (old, old))
        case("  ... one more than a day old goes too, whatever its PID says (a reused PID)", 5, "the cov build left no DOL/ELF", nrev=ran2, env_extra=LK, anywhere=True)
        check_true("  ... pruned", not temps())
        # the lock a build runs under always has its PID (it is built whole): read from inside the build
        case("the lock a running build holds has its PID in it from the first moment (the build reads it)", 5, "the cov build left no DOL/ELF", nrev=ran2,
             env_extra=dict(NC, COV_WT=covnew, COV_BUILD_CMD='cat "$COV_LIB/.making/pid" > "$COV_LIB/seen_pid"; true'), anywhere=True)
        check_true("  ... a number, written before the build started, and the lock is released afterwards",
                   open(tmp + "/cov/seen_pid").read().strip().isdigit() and not os.path.exists(lock))

        # ---- audit 11, finding 1 and 3: a dead lock more than a day old (mv keeps its mtime), the race of two makers on it, the put-back
        def aged_dead_lock():
            os.makedirs(lock, exist_ok=True)
            with open(lock + "/pid", "w") as f:
                f.write("4194300")
            old = os.stat(lock + "/pid").st_mtime - 2 * 86400
            os.utime(lock + "/pid", (old, old))
            os.utime(lock, (old, old))
            return "%s.dead.4194300.%d" % (lock, int(old))
        aged_dead_lock()
        case("a dead lock more than a day old is taken over", 5, "taking over the lock of PID 4194300", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="true", COV_WT=covnew), anywhere=True)
        check_true("  ... its grave is NOT pruned by the maker that made it (it protects the maker's lock from a slow second maker)", len(graves()) == 1)
        for g in graves():
            shutil.rmtree(g)
        # the second maker: it read the same dead lock, was slow, and now runs its move (the build command runs while the first holds the lock)
        grave = aged_dead_lock()
        case("two makers on an aged dead lock: the slow one's move onto the same grave name is refused (the first one's lock is not moved)", 5,
             "the cov build left no DOL/ELF", nrev=ran2, anywhere=True,
             env_extra=dict(NC, GRAVE=grave, COV_WT=covnew,
                            COV_BUILD_CMD='if mv -T "$COV_LIB/.making" "$GRAVE" 2>/dev/null; then touch "$COV_LIB/b_moved"; fi'))
        check_true("  ... and the lock was not moved (the slow maker's mv found the grave)", not os.path.exists(tmp + "/cov/b_moved"))
        for g in graves():
            shutil.rmtree(g)
        # the put-back: the lock is replaced by a live maker's between reading the PID and the move (a `tasklist` stand-in does it, exactly there)
        shim = tmp + "/shim"
        os.makedirs(shim)
        with open(shim + "/tasklist", "w", newline="\n") as f:
            f.write('#!/bin/bash\nif [ "$*" = "//FO CSV //NH //FI PID eq 4194300" ]; then\n'
                    '  rm -rf "$SHIM_LOCK"; mkdir "$SHIM_LOCK"; echo "$SHIM_LIVE" > "$SHIM_LOCK/pid"; exit 0\nfi\n'
                    'exec "$(cygpath -u "$SYSTEMROOT")/System32/tasklist.exe" "$@"\n')
        aged_dead_lock()
        case("the lock was replaced by a live maker's while we looked: put back, refused, the live maker's lock is intact", 5, "was taken by another maker just now", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="true", COV_WT=covnew, SHIM_LOCK=lock, SHIM_LIVE=str(os.getpid()),
                            PATH=fwd(shim) + os.pathsep + env0.get("PATH", "")), anywhere=True)
        check_true("  ... the live maker's lock (its PID file) is back where it was, in no grave",
                   os.path.isfile(lock + "/pid") and open(lock + "/pid").read().strip() == str(os.getpid()) and not graves())
        shutil.rmtree(lock)
        shutil.rmtree(shim)

        # ---- audit 6, finding 3: the lock is taken BEFORE the worktree is checked out; a tree that changes during the build writes no store
        subprocess.run(["git", "-C", covnew, "checkout", "-q", "--detach", ran2], check=True)
        os.makedirs(lock, exist_ok=True)
        with open(lock + "/pid", "w") as f:
            f.write(str(os.getpid()))   # a live maker is building in covnew (at ran2)
        case("refused maker (live lock) for another NEW revision: NOT PROVEN", 5, "another one is being made", nrev=ran_docs,
             env_extra=dict(NC, COV_BUILD_CMD="true", COV_WT=covnew), anywhere=True)
        check_true("  ... and the worktree under the running build was NOT switched (HEAD still ran2)", git(covnew, "rev-parse", "HEAD") == ran2)
        shutil.rmtree(lock)
        ran2_store = "%s/cov/%s_cw_%s" % (tmp, ran2[:12], cbk)
        case("a build that commits in its tree: no reference written, says so", 5, "changed during the build", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="git -c user.email=t@t -c user.name=t commit -q --allow-empty -m during", COV_WT=covnew), anywhere=True)
        check_true("  ... no store was written", not os.path.exists(ran2_store))
        check_true("  ... and the lock is released", not os.path.exists(lock))
        case("a build that edits a tracked file: no reference written, says so", 5, "changed during the build", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="echo '// edit' >> cdrom.c", COV_WT=covnew), anywhere=True)
        check_true("  ... no store was written", not os.path.exists(ran2_store))
        subprocess.run(["git", "-C", covnew, "checkout", "-q", "--", "."], check=True)
        case("a build that leaves an untracked source file: no reference written", 5, "changed during the build", nrev=ran2,
             env_extra=dict(NC, COV_BUILD_CMD="echo 'int x;' > stray_selftest.c", COV_WT=covnew), anywhere=True)
        check_true("  ... no store was written", not os.path.exists(ran2_store))
        if os.path.exists(covnew + "/stray_selftest.c"):
            os.remove(covnew + "/stray_selftest.c")
        # audit 6, finding 4: two makers that start together on one lock: exactly one builds
        def start(tag):
            counter[0] += 1
            runs = "%s/runs%d" % (tmp, counter[0])
            os.makedirs(runs + "/dols")
            for dol, nm in ((b"fake dol A", "base"), (b"fake dol B", "new")):
                mkrun(runs, dol)
                open("%s/dols/%s.dol" % (runs, nm), "wb").write(dol)
            env = dict(env0, WSX_RUNS=runs, ABC_BASE_REV=base, ABC_NEW_REV=ran2, ABC_NEW_COV="1", COV_WT=covnew,
                       COV_BUILD_CMD="sleep 8; true")
            return subprocess.Popen([BASH, repo + "/scripts/wsx.sh", "abcheck", runs + "/dols/base.dol", runs + "/dols/new.dol", "t1.txt"],
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env, stdin=subprocess.DEVNULL)
        os.makedirs(lock, exist_ok=True)
        with open(lock + "/pid", "w") as f:
            f.write("4194300")          # a dead maker's lock, seen by both makers
        pa, pb = start("a"), start("b")
        oa, ob = pa.communicate()[0], pb.communicate()[0]
        built = sum("the cov build left no DOL/ELF" in o for o in (oa, ob))
        refused = sum(("another one is being made" in o or "just now" in o) for o in (oa, ob))
        check_true("two makers on one stale lock: exactly one builds, the other is refused (built %d, refused %d)" % (built, refused), built == 1 and refused == 1)
        if not (built == 1 and refused == 1):
            print(oa[-600:] + "\n----\n" + ob[-600:])
        check_true("  ... the lock is released at the end, the dead lock is in exactly one grave (one winner), no takeover folder or copy of the old methods exists",
                   not os.path.exists(lock) and len(graves()) == 1 and not glob.glob(lock + ".takeover*") and not glob.glob(lock + ".stale.*"))
    section(None)

    # ---- exact binding: which reference abcheck uses. Stores: base (BASE-side), basedocs, and the NEW ones; none for baseplain
    case("BASE moved on by docs only, the reference is on its parent: NOT PROVEN (no nearby-revision rule)", 5,
         "RESULT: SAME, NOT PROVEN (coverage not judged: no reference for BASE %s" % docs[:12], brev=docs, nrev=ran_docs, env_extra=NC)
    case("  ... the output says: not judged, no reference for BASE <rev12>, run covbase at BASE (or ABC_BASE_COV=1)", 5,
         "COVERAGE: not judged: no reference for BASE %s; run `wsx.sh covbase` at BASE (or ABC_BASE_COV=1)" % docs[:12], brev=docs,
         nrev=ran_docs, anywhere=True, env_extra=NC)
    case("  ... and lists the store it skipped, with the revision it was measured on", 5, "measured on %s, not on %s" % (base[:12], docs[:12]), brev=docs,
         nrev=ran_docs, anywhere=True, env_extra=NC)
    case("BASE moved on by a plain .c, no store for it: NOT PROVEN", 5, "RESULT: SAME, NOT PROVEN (coverage not judged: no reference for BASE %s" % baseplain[:12],
         brev=baseplain, nrev=ran_c, env_extra=NC)
    case("a reference measured on exactly BASE (basedocs): PROVEN", 0, "RESULT: PROVEN", brev=basedocs, nrev=ran_d, env_extra=NC)
    case("  ... and the gate prints which reference it used", 0, "base reference used: ", brev=basedocs, nrev=ran_d, anywhere=True, env_extra=NC)

    # ---- the measured guest path: the BASE and NEW references must pass abcmp.py --refcheck against the gate run they stand for
    b1, n1 = pair("vsig")
    store(b1, mut=lambda rows: rows[7].__setitem__(8, 5)); store(n1)   # field 8 = vram differs in vblank 7
    case("BASE reference whose per-vblank record differs from the gate run's: NOT PROVEN", 5,
         "the BASE coverage reference does not stand for the BASE gate run: coverage run took a different guest path than the gate run", brev=b1, nrev=n1, env_extra=NC)
    b2, n2 = pair("settings")
    store(b2, settings="gpuPlugin=1\n"); store(n2)
    case("BASE reference measured under other settings.cfg: NOT PROVEN", 5, "coverage run took other run settings than the gate run (settings.cfg differs)", brev=b2, nrev=n2, env_extra=NC)
    b2b, n2b = pair("options")
    store(b2b, opts=OPTS_OTHER); store(n2b)
    case("BASE reference measured under other dolphin-options.txt: NOT PROVEN", 5, "(dolphin-options.txt differs)", brev=b2b, nrev=n2b, env_extra=NC)
    b3, n3 = pair("nobins")
    store(b3, bins=False); store(n3)
    case("BASE reference from before bins/ (no record of its run): NOT PROVEN", 5, "has no record of its run settings", brev=b3, nrev=n3, env_extra=NC)
    b4, n4 = pair("vsg2")
    store(b4, fields=7); store(n4)
    case("BASE reference that records only VSG2: NOT PROVEN", 5, "the BASE coverage reference does not stand for the BASE gate run", brev=b4, nrev=n4, env_extra=NC)
    # the picture (VSG5 frame sequence): a gate run or a reference without it is not proof
    b4b, n4b = pair("vsg3")
    store(b4b, fields=11); store(n4b)
    case("BASE reference that records only VSG3 (no picture hash): NOT PROVEN", 5, "the BASE coverage reference does not stand for the BASE gate run", brev=b4b, nrev=n4b, env_extra=NC)
    case("VSG3-only gate runs on both DOLs: NOT PROVEN, picture not in the record", 5, "picture not in the record",
         brun={"fields": 11}, nrun={"fields": 11}, env_extra=NC)
    case("VSG3-only BASE gate run, VSG5 NEW: NOT PROVEN", 5, "NOT PROVEN", brun={"fields": 11}, env_extra=NC)
    case("VSG4 gate runs on both DOLs (picture sampled by VI phase): NOT PROVEN, record older than VSG5", 5, "record older than VSG5",
         brun={"fields": 12}, nrun={"fields": 12}, env_extra=NC, anywhere=True)
    b4c, n4c = pair("vsg4")
    store(b4c, fields=12); store(n4c)
    case("BASE reference that records only VSG4: NOT PROVEN", 5, "the BASE coverage reference does not stand for the BASE gate run", brev=b4c, nrev=n4c, env_extra=NC)
    b4d, n4d = pair("nofrm")
    store(b4d, frm=False); store(n4d)
    case("BASE reference without its frame file: NOT PROVEN", 5, "the BASE coverage reference does not stand for the BASE gate run", brev=b4d, nrev=n4d, env_extra=NC)
    b4e, n4e = pair("frmdiff")
    store(b4e, fmut=lambda fr: fr[5].__setitem__(2, 1)); store(n4e)
    case("BASE reference whose frame sequence differs from the gate run's: NOT PROVEN, names the frame", 5, "frames: frame 5 differs in hash", brev=b4e, nrev=n4e,
         env_extra=NC, anywhere=True)
    case("a frame sequence that differs between BASE and NEW (hash of frame 5): DIFFER", 1, "RESULT: DIFFER", nrun={"fmut": lambda fr: fr[5].__setitem__(2, 1)}, env_extra=NC)
    case("  ... names the frames", 1, "frames: frame 5 differs in hash", nrun={"fmut": lambda fr: fr[5].__setitem__(2, 1)}, env_extra=NC, anywhere=True)
    case("a frame count that differs between BASE and NEW: DIFFER", 1, "RESULT: DIFFER", nrun={"fmut": lambda fr: fr.pop()}, env_extra=NC)
    case("a drv that differs between BASE and NEW (vblank 6): DIFFER", 1, "RESULT: DIFFER", nrun={"mut": lambda rows: rows[5].__setitem__(11, 99)}, env_extra=NC)
    case("  ... names drv", 1, "drv hash (audio driver output)", nrun={"mut": lambda rows: rows[5].__setitem__(11, 99)}, env_extra=NC, anywhere=True)
    case("a gate run without its frame file (NEW): INCOMPLETE", 3, "RESULT: INCOMPLETE", nrun={"frm": False}, env_extra=NC)
    case("constant frame hashes on both DOLs: NOT PROVEN, picture not in the record", 5, "the frame hash never changes",
         brun={"fmut": lambda fr: [f.__setitem__(2, 7) for f in fr]}, nrun={"fmut": lambda fr: [f.__setitem__(2, 7) for f in fr]}, env_extra=NC, anywhere=True)
    case("the FPS overlay on in both gate runs (FPS = 1 last): NOT PROVEN, overlay on", 5, "overlay on: the picture holds host speed",
         brun={"settings": "gpuPlugin=2\nFPS=0\nFPS=1\n"}, nrun={"settings": "gpuPlugin=2\nFPS=0\nFPS=1\n"}, env_extra=NC, anywhere=True)
    case("  ... FPS = 1 in NEW only (the run inputs differ too): NOT PROVEN", 5, "NOT PROVEN", nrun={"settings": "gpuPlugin=2\nFPS=1\n"}, env_extra=NC)
    case("a gate run whose options lack XFBToTextureEnable=False: NOT PROVEN, picture not in the record", 5, "picture not in the record",
         brun={"opts": "-C Dolphin.Core.CPUCore=1\n"}, nrun={"opts": "-C Dolphin.Core.CPUCore=1\n"}, env_extra=NC)
    case("  ... the reason names XFB_RAM", 5, "--env XFB_RAM=1", brun={"opts": "-C Dolphin.Core.CPUCore=1\n"},
         nrun={"opts": "-C Dolphin.Core.CPUCore=1\n"}, anywhere=True, env_extra=NC)
    case("a gate run whose drv hash never changes: NOT PROVEN, driver output not in the record", 5, "driver output not in the record",
         brun={"mut": lambda rows: [r.__setitem__(11, 7) for r in rows]}, nrun={"mut": lambda rows: [r.__setitem__(11, 7) for r in rows]},
         env_extra=NC, anywhere=True)
    case("frames dropped past the cap (vsig frm counter above the frame file) on both DOLs: NOT PROVEN", 5, "issued more frames than the frame file holds",
         brun={"mut": lambda rows: rows[-1].__setitem__(12, 25)}, nrun={"mut": lambda rows: rows[-1].__setitem__(12, 25)}, env_extra=NC, anywhere=True)
    case("  ... a frame file shorter than its header says (NEW): INCOMPLETE", 3, "RESULT: INCOMPLETE", nrun={"frm_cut": 10}, env_extra=NC)
    case("frame file header (FRM2) says more presents issued than stored, vsig counter within the file (audit 9): NOT PROVEN", 5, "issued more frames than the frame file holds",
         brun={"issued": 27}, nrun={"issued": 27}, env_extra=NC, anywhere=True)
    case("  ... issued equal to stored (control): PROVEN", 0, "RESULT: PROVEN", brun={"issued": 20}, nrun={"issued": 20}, env_extra=NC)
    b5, n5 = pair("newvsig")
    store(b5); store(n5, mut=lambda rows: rows[3].__setitem__(9, 5))   # field 9 = spu differs in vblank 3
    case("NEW reference whose per-vblank record differs from the NEW gate run's: NOT PROVEN", 5,
         "the NEW coverage reference does not stand for the NEW gate run: coverage run took a different guest path", brev=b5, nrev=n5, env_extra=NC)
    b6, n6 = pair("newsettings")
    store(b6); store(n6, settings="gpuPlugin=1\n")
    case("NEW reference measured under other settings.cfg: NOT PROVEN", 5, "the NEW coverage reference does not stand for the NEW gate run: coverage run took other run settings", brev=b6, nrev=n6, env_extra=NC)
    case("gate runs that differ from each other by settings.cfg (NEW run) with the same references: NOT PROVEN", 5, "(settings.cfg differs)",
         nrun={"settings": "gpuPlugin=3\n"}, env_extra=NC)
    # audit 6, finding 5a: each gate run matches its OWN reference, but the two gate runs took different inputs (a cached BASE run from
    # an older wsx.sh, other settings): the references alone cannot see it
    b8, n8 = pair("cross")
    store(b8); store(n8, settings="gpuPlugin=3\n")
    case("BASE and NEW gate runs took different settings.cfg, each equal to its own reference: NOT PROVEN", 5,
         "BASE and NEW gate runs took different run inputs (settings.cfg differs)", brev=b8, nrev=n8, nrun={"settings": "gpuPlugin=3\n"}, env_extra=NC)
    b9, n9 = pair("crossopt")
    store(b9); store(n9, opts=OPTS_OTHER)
    case("  ... the same for dolphin-options.txt", 5, "(dolphin-options.txt differs)", brev=b9, nrev=n9, nrun={"opts": OPTS_OTHER}, env_extra=NC)
    b10, n10 = pair("crossinp")
    store(b10); store(n10, inp="# busy\n")
    case("  ... and for autoinput.txt", 5, "(autoinput.txt differs)", brev=b10, nrev=n10, nrun={"inp": "# busy\n"}, env_extra=NC)
    b11, n11 = pair("crossok")
    store(b11, settings="gpuPlugin=3\nFPS=0\n"); store(n11, settings="gpuPlugin=3\nFPS=0\n")
    case("  ... control: both gate runs and both references on the other settings: PROVEN", 0, "RESULT: PROVEN", brev=b11, nrev=n11,
         brun={"settings": "gpuPlugin=3\nFPS=0\n"}, nrun={"settings": "gpuPlugin=3\nFPS=0\n"}, env_extra=NC)
    case("  ... a gate run without its run inputs: NOT PROVEN, says it cannot compare", 5, "run inputs cannot be compared",
         nrun={"inputs": False}, env_extra=NC, anywhere=True)
    # audit 6, finding 5b: the revisions are resolved once, at the start, to shas (a branch or HEAD can move during a long run)
    git(repo, "branch", "-f", "abnew_selftest", ran)
    case("ABC_NEW_REV given as a branch name: resolved to its sha, and every step gets the sha", 0, "RESULT: PROVEN", nrev="abnew_selftest", env_extra=NC)
    case("  ... --find names the sha, not the branch", 0, "measured on exactly %s" % base[:12], nrev="abnew_selftest", env_extra=NC, anywhere=True)
    case("ABC_BASE_REV given as HEAD (the repo is at base): resolved too", 0, "RESULT: PROVEN", brev="HEAD", env_extra=NC)
    case("ABC_NEW_REV that is no commit (no COV flag): refused before any run", 2, "is not a commit", nrev="nosuchrev_selftest")

    # ---- ABC_BASE_COV: make the BASE reference on demand, in a worktree at BASE, with the same maker as ABC_NEW_COV
    BC = {"ABC_BASE_COV": "1"}
    b7, n7 = pair("basecov")   # no store for b7; n7 has one
    store(n7)
    covbase_wt = tmp + "/covbase_wt"
    case("ABC_BASE_COV=1, no BASE reference, its cov build fails: NOT PROVEN, says so", 5, "base-side coverage could not be made", brev=b7, nrev=n7,
         env_extra=dict(NC, **BC, COV_BUILD_CMD="false", COV_WT=covbase_wt))
    check_true("  ... a worktree for BASE was made, checked out at BASE", os.path.exists(covbase_wt + "/.git") and git(covbase_wt, "rev-parse", "HEAD") == b7)
    case("  ... a build that leaves no DOL/ELF fails the same way", 5, "the cov build left no DOL/ELF", brev=b7, nrev=n7,
         env_extra=dict(NC, **BC, COV_BUILD_CMD="true", COV_WT=covbase_wt), anywhere=True)
    case("  ... without ABC_BASE_COV the same case says: run covbase at BASE (or ABC_BASE_COV=1)", 5, "no reference for BASE %s" % b7[:12], brev=b7, nrev=n7, env_extra=NC)
    case("ABC_BASE_COV=1 with a reference already at BASE: reused, nothing built, PROVEN", 0, "RESULT: PROVEN", env_extra=dict(NC, **BC, COV_BUILD_CMD="false"))
    case("ABC_BASE_COV=1 with WORKTREE is refused", 2, "needs ABC_BASE_REV to be a commit", brev="WORKTREE", env_extra=BC)
    case("ABC_BASE_COV=1 without ABC_BASE_REV is refused", 2, "needs ABC_BASE_REV to be a commit", brev=None, env_extra=BC)
    case("ABC_BASE_COV=1 with a revision that is no commit is refused", 2, "is not a commit", brev="nosuchrev", env_extra=BC)
    case("ABC_BASE_COV=1 on a DIFFER run builds nothing (RESULT: DIFFER)", 1, "RESULT: DIFFER", brev=b7, nrev=n7, nrun={"mut": lambda rows: rows[5].__setitem__(8, 99)},
         env_extra=dict(NC, **BC, COV_BUILD_CMD="false", COV_WT=tmp + "/covbase_wt2"))
    check_true("  ... no worktree was made for it", not os.path.exists(tmp + "/covbase_wt2/.git"))
    # audit 9: an old store (before the coverage window) at the same revision is neither used nor edited; a new <rev12>_cw_<key> is made
    b8, n8 = pair("oldwin")
    store(n8)
    od = "%s/cov/%s_%s" % (tmp, b8[:12], cbk)
    os.makedirs(od, exist_ok=True)
    json.dump({"idx": REF_IDX, "hit": ref["hit"], "version": 2, "rev": b8}, open(od + "/cov.json", "w"))
    old_bytes = open(od + "/cov.json", "rb").read()
    case("an unwindowed store at BASE is not used: ABC_BASE_COV=1 tries to make a new one (its faked build fails)", 5, "base-side coverage could not be made", brev=b8, nrev=n8,
         env_extra=dict(NC, **BC, COV_BUILD_CMD="false", COV_WT=tmp + "/covbase_wt3"))
    check_true("  ... the old store is untouched", open(od + "/cov.json", "rb").read() == old_bytes)
    case("  ... without ABC_BASE_COV the old store is no reference: NOT PROVEN, no reference for BASE", 5, "no reference for BASE %s" % b8[:12], brev=b8, nrev=n8, env_extra=NC)

    # ---- the chain key: everything a chain run takes from the repo is in it, wsx.sh is not (the settings it writes are measured instead)
    def key_now():
        return wsx("abckey", "t1.txt")[1].strip().splitlines()[-1]

    def keyed(name, path, new, expect_change):
        fp = repo + "/" + path
        old = open(fp, "rb").read() if os.path.exists(fp) else None
        k0 = key_now()
        os.makedirs(os.path.dirname(fp), exist_ok=True)
        if new is None:
            os.remove(fp)
        else:
            open(fp, "wb").write(new)
        k1 = key_now()
        if old is None:
            os.remove(fp)
        else:
            open(fp, "wb").write(old)
        check_true("chain key: %s -> key %s" % (name, "changes" if expect_change else "stays"), (k0 != k1) == expect_change and key_now() == k0)
    check_true("chain key: stable without a change", key_now() == cbk)
    keyed("a change in scripts/runfiles/settingsRX2022.cfg", "scripts/runfiles/settingsRX2022.cfg", b"VideoPlugin = Soft\n", True)
    keyed("a change in scripts/runfiles/autoinput_none.txt", "scripts/runfiles/autoinput_none.txt", b"# other\n", True)
    keyed("a NEW file in scripts/runfiles/", "scripts/runfiles/autoboot_x.txt", b"x\n", True)
    keyed("a change in scripts/dolphin_run.sh", "scripts/dolphin_run.sh", b"#!/bin/bash\n# other\n", True)
    keyed("a change in scripts/profile.sh", "scripts/profile.sh", b"#!/bin/bash\nexit 1 # other\n", True)
    keyed("a change in profiles/template/Config/GCPadNew.ini", "profiles/template/Config/GCPadNew.ini", b"[GCPad1]\nDevice = y\n", True)
    keyed("a NEW file in profiles/template/", "profiles/template/Config/Extra.ini", b"[x]\n", True)
    keyed("a change in an input script the chain does not name", "scripts/autoinput/G", b"x\n", False)   # t1.txt names no sd:/wiistation/<f> input
    keyed("a change in scripts/wsx.sh", "scripts/wsx.sh", open(repo + "/scripts/wsx.sh", "rb").read() + b"\n# a comment\n", False)
    keyed("scripts/dolphin_run.sh missing (a marker is hashed, never skipped)", "scripts/dolphin_run.sh", None, True)
    keyed("scripts/profile.sh missing", "scripts/profile.sh", None, True)
    # audit 5's repro (repro_settings.py): the emulator default settings change between the reference and BASE. The key changes, so the
    # reference measured under the old settings (store at the old key) is not found: NOT PROVEN, never "every changed line ran".
    sfp = repo + "/scripts/runfiles/settingsRX2022.cfg"
    old_cfg = open(sfp, "rb").read()
    open(sfp, "wb").write(b"VideoPlugin = Soft\n")
    k2 = key_now()
    check_true("repro_settings: the key of the chain differs under the new default settings", k2 != cbk and k2.startswith("t1_"))
    case("repro_settings: references of the old key are not used under the new settings: NOT PROVEN", 5,
         "RESULT: SAME, NOT PROVEN (coverage not judged: no reference for BASE %s" % base[:12], key=k2, env_extra=NC)
    store(base, key=k2); store(ran, key=k2)   # the references remade under the new key (covbase at BASE, ABC_NEW_COV)
    case("  ... once the references are remade under the new key: PROVEN", 0, "RESULT: PROVEN", key=k2, env_extra=NC)
    open(sfp, "wb").write(old_cfg)
    check_true("  ... the key is back after restoring the file", key_now() == cbk)

    case("light vs light, SAME", 5, "RESULT: SAME, NOT PROVEN (light build: no per-vblank VRAM/SPU/output/picture hashes", brun={"fields": 7}, nrun={"fields": 7})
    case("gate vs light, SAME", 5, "record different per-vblank fields", nrun={"fields": 7})
    # ---- the source stamp (audit 13, F1): a DOL is PROVEN only when the tree stamped into it is the tree of its ABC_*_REV
    case("stale NEW DOL (identical bytes to BASE, revs differ in code): NOT PROVEN", 5, "NEW DOL was built from source tree", ndol=b"fake dol A", nstamp=base)
    case("revs differ in docs only, identical DOL bytes: no stamp complaint (the tree ignores docs)", 5, "RESULT: SAME, NOT PROVEN (", ndol=b"fake dol A", nrev=docs)
    g = case("stale NEW DOL with DIFFERENT bytes (built before the change, no ABC_NEW_COV): NOT PROVEN, never PROVEN", 5, "NEW DOL was built from source tree", nstamp=base)
    no_proven_ = g is not None and not re.search(r"(?<!NOT )PROVEN", g[1])
    check_true("  ... no line reads PROVEN", no_proven_ or skipped())
    case("stale NEW DOL with different bytes, ABC_NEW_COV=1 with a good NEW store: still NOT PROVEN", 5, "NEW DOL was built from source tree", nstamp=base, env_extra=NC)
    case("stale BASE DOL (stamped with another tree): NOT PROVEN", 5, "BASE DOL was built from source tree", bstamp=ran, env_extra=NC)
    case("NEW DOL without a stamp (built before stamps): NOT PROVEN, says how to rebuild", 5, "NEW DOL has no source stamp", nstamp=False, env_extra=NC)
    case("BASE DOL without a stamp: NOT PROVEN", 5, "BASE DOL has no source stamp", bstamp=False, env_extra=NC)
    case("NEW DOL stamped with a docs-only sibling's tree (same source): matches, PROVEN", 0, "RESULT: PROVEN", nstamp=ran_docs, env_extra=NC)
    g = case("a stamped revision that is a WORKTREE edit is its working tree", 5, "RESULT: SAME, NOT PROVEN (", brev="WORKTREE", bstamp="WORKTREE")
    check_true("  ... and no stamp complaint", g is None or "source stamp" not in g[1] and "built from source tree" not in g[1])
    # ---- the HTTPS stack (issue #3): ignored by git, so not in the stamp; read from the DOLs (srctree.py https) and the references
    section("https")
    TLS = srctree.HTTPS_MARKER
    HW = "the builds differ in the HTTPS stack"
    case("HTTPS stack in the NEW DOL only: NOT PROVEN, named", 5, "RESULT: SAME, NOT PROVEN (" + HW, ndol=b"fake dol B" + TLS, env_extra=NC)
    case("  ... and said before the runs", 5, "abcheck: note: " + HW, ndol=b"fake dol B" + TLS, env_extra=NC, anywhere=True)
    case("HTTPS stack in both DOLs (references without a record of it): PROVEN", 0, "RESULT: PROVEN", bdol=b"fake dol A" + TLS, ndol=b"fake dol B" + TLS, env_extra=NC)
    case("quick, HTTPS stack in the BASE DOL only: NOT PROVEN, exit 5", 5, "RESULT: SAME, NOT PROVEN (quick, 1 games; " + HW, quick=True, bdol=b"fake dol A" + TLS)
    if not skipped():
        bcov = "%s/cov/%s_cw_%s/cov.json" % (tmp, base[:12], cbk)
        bj = json.load(open(bcov))
        json.dump(dict(bj, build_config={"preset": "cov", "ra_https": "0"}), open(bcov, "w"))
        try:
            case("HTTPS stack in both DOLs, the BASE reference built without it: NOT PROVEN", 5, "BASE cov reference without",
                 bdol=b"fake dol A" + TLS, ndol=b"fake dol B" + TLS, env_extra=NC)
        finally:
            json.dump(bj, open(bcov, "w"))
    section(None)
    case("no revs given (coverage not judged)", 5, "coverage not judged: ABC_BASE_REV and ABC_NEW_REV are not set", brev=None, nrev=None)
    case("a vblank differs (gate)", 1, "RESULT: DIFFER", nrun={"mut": lambda rows: rows[5].__setitem__(8, 99)})   # field 8 = vram
    case("two runs of different chains", 3, "RESULT: INCOMPLETE", nrun={"chain": CHAIN.replace("100 Core=1", "90 Core=1"), "n": 95})
    # ---- quick mode (Docs/testing/TEST_METHOD.md): never a bare PROVEN, never exit 0; DIFFER is real; gate reasons stay NOT PROVEN
    def no_proven(name, got):
        """no line of the output reads PROVEN unless it is the words NOT PROVEN"""
        if got is not None:
            check_true("  ... " + name + ": no line reads PROVEN", not re.search(r"(?<!NOT )PROVEN", got[1]))
    QN = " (quick, 1 games)"
    g = case("quick (--quick), gate runs SAME, coverage not judged: SAME (quick), not a proof, exit 6", 6, "RESULT: SAME" + QN + " - not a proof", quick=True)
    no_proven("quick SAME", g)
    case("  ... the output says the coverage was not judged", 6, "COVERAGE: not judged (quick mode: gate runs only", quick=True, anywhere=True)
    case("  ... and points at the full proof", 6, "the full proof is `wsx.sh abcheck BASE_DOL NEW_DOL`", quick=True, anywhere=True)
    g = case("quick with ABC_NEW_COV=1 and exact references: the same words (coverage is never judged in quick mode), exit 6", 6,
             "RESULT: SAME" + QN + " - not a proof", quick=True, env_extra=NC)
    no_proven("quick with the coverage flags", g)
    case("  ... and no reference is made or looked up for it", 6, "COVERAGE: not judged (quick mode", quick=True, nrev=ran2, env_extra=dict(NC, COV_BUILD_CMD="false", COV_WT=tmp + "/covnewq"), anywhere=True)
    check_true("  ... no work tree was made for NEW", not os.path.exists(tmp + "/covnewq") or skipped())
    g = case("quick, a drv difference: DIFFER (quick, ...; a real difference), exit 1", 1, "RESULT: DIFFER (quick, 1 games; a real difference)", quick=True,
             nrun={"mut": lambda rows: rows[5].__setitem__(11, 99)}, env_extra=NC)
    no_proven("quick DIFFER", g)
    g = case("quick, a frame-sequence difference: DIFFER, exit 1", 1, "RESULT: DIFFER (quick, 1 games; a real difference)", quick=True,
             nrun={"fmut": lambda fr: fr[5].__setitem__(2, 1)})
    no_proven("quick frame DIFFER", g)
    g = case("quick, a run without its frame file: INCOMPLETE (quick, ...), exit 3", 3, "RESULT: INCOMPLETE" + QN, quick=True, nrun={"frm": False})
    no_proven("quick INCOMPLETE", g)
    g = case("quick, light vs light: SAME, NOT PROVEN (quick, ...; light build ...), exit 5", 5, "RESULT: SAME, NOT PROVEN (quick, 1 games; light build", quick=True,
             brun={"fields": 7}, nrun={"fields": 7})
    no_proven("quick light", g)
    case("quick, gate vs light: SAME, NOT PROVEN, exit 5", 5, "RESULT: SAME, NOT PROVEN (quick, 1 games; ", quick=True, nrun={"fields": 7})
    case("quick, a stale NEW DOL (built from BASE's source): NOT PROVEN, exit 5", 5, "RESULT: SAME, NOT PROVEN (quick, 1 games; NEW DOL was built from source tree",
         quick=True, ndol=b"fake dol A", nstamp=base, env_extra=NC)
    case("quick without a chain: the default is quick_gate.txt (not in the throw-away repo: refused)", 2, "no such chain file: quick_gate.txt", quick=True, chain=None)
    # a chain file with a `#quick` line is quick whatever the flag says: running it by name never gives PROVEN
    open(repo + "/scripts/chains/tq.txt", "w", newline="\n").write("CHAIN\n#quick\n" + CHAIN[len("CHAIN\n"):])
    open(repo + "/scripts/chains/tf.txt", "w", newline="\n").write("CHAIN\n# no marker\n" + CHAIN[len("CHAIN\n"):])
    kq = wsx("abckey", "tq.txt")[1].strip().splitlines()[-1]
    kf = wsx("abckey", "tf.txt")[1].strip().splitlines()[-1]
    check_true("the #quick marker is in the chain key (a marked and an unmarked copy never share a cache or a store)", kq.startswith("tq_") and kf.startswith("tf_") and kq.split("_")[1] != kf.split("_")[1])
    store(base, key=kq); store(ran, key=kq); store(base, key=kf); store(ran, key=kf)
    g = case("a chain with a #quick line, no flag, no references: SAME (quick), not a proof, exit 6", 6, "RESULT: SAME" + QN + " - not a proof", chain="tq.txt", key=kq)
    no_proven("#quick marker", g)
    g = case("  ... with ABC_NEW_COV=1 and exact references: the same words, exit 6, never PROVEN", 6,
             "RESULT: SAME" + QN + " - not a proof", chain="tq.txt", key=kq, env_extra=NC)
    no_proven("#quick marker with references", g)
    case("the same games without the marker are an ordinary chain: PROVEN (the marker is the contract; a copy without it is another chain)", 0, "RESULT: PROVEN",
         chain="tf.txt", key=kf, env_extra=NC)
    check_true("scripts/chains/quick_gate.txt carries the #quick marker, ref_gate2.txt does not",
               any(l.strip() == "#quick" for l in open(os.path.join(HERE, "chains", "quick_gate.txt"), errors="replace")) and
               not any(l.strip() == "#quick" for l in open(os.path.join(HERE, "chains", "ref_gate2.txt"), errors="replace")))
    # chain_key.py against a golden key: a synthetic repo of fixed files (the key is 16 hex digits over the chain and its inputs, relative paths only);
    # 247310767ded7489 is what the regex chain_key.py (2026-11-27, itself checked against the shell function it replaced) printed for the
    # same files; the chain is whole games now, since chainfile.py reads it as WiiStation does (an input script named only by a game's line)
    gk = tmp + "/gk"
    for p_, c_ in (("scripts/dolphin_run.sh", "#!/bin/bash\n# gk\n"), ("scripts/profile.sh", "exit 1\n"), ("scripts/runfiles/autoinput_none.txt", "# idle\n"),
                   ("scripts/runfiles/settings.cfg", "a=1\n"), ("profiles/template/Config/pad.ini", "[x]\n"), ("scripts/autoinput/in1.txt", "10 A\n"),
                   ("scripts/chains/g.txt", "CHAIN\n100 sd:/wiistation/in1.txt x=1\nsd:/wiistation/isos/G\nG.cue\n50 sd:/wiistation/isos/G\nsd:/wiistation/isos/G\nG.cue\n")):
        os.makedirs(os.path.dirname(gk + "/" + p_), exist_ok=True)
        open(gk + "/" + p_, "w", newline="\n").write(c_)
    check_true("chain key: chain_key.py on a synthetic repo = the golden key", skipped() or
               subprocess.run([sys.executable, "-I", HERE + "/chain_key.py", gk, gk + "/scripts/runfiles", gk + "/scripts/chains/g.txt"], capture_output=True, text=True).stdout.strip() == "247310767ded7489")
    case("usage error (one DOL)", 2, "abcheck [--quick] BASE_DOL NEW_DOL", args=["abcheck", tmp + "/nonexistent.dol"])
    # ---- ABC_PARALLEL (BASE and NEW chain runs at the same time): the stand-in run driver logs when each run starts and ends
    section("parallel")
    tpl = tmp + "/standin_tpl"
    if not skipped():
        write_run(tpl)

    def par_case(name, par, want_rc, want_text, starts, overlap=None, skip=False, cached_base=False, same_dol=False, anywhere=False):
        """quick abcheck of two never-run DOLs (the stand-in driver makes both runs, 3 s each); starts: how many runs the driver was asked for;
        overlap: True when the two runs' times overlap (parallel), False when one ended before the other began (serial), None: not checked"""
        if skipped():
            return
        counter[0] += 1
        runs = "%s/runs%d" % (tmp, counter[0])
        os.makedirs(runs + "/dols")
        log = runs + "/standin.log"
        bd, nd = stamped(b"fake dol A", base), stamped(b"fake dol A" if same_dol else b"fake dol B", base if same_dol else ran)
        env = dict(env0, WSX_RUNS=runs, ABC_BASE_REV=base, ABC_NEW_REV=ran, STANDIN_SRC=tpl, STANDIN_LOG=log, STANDIN_SLEEP="3", ABC_PARALLEL=par)
        if skip:
            env["STANDIN_SKIP"] = hashlib.sha256(nd).hexdigest()[:16]
        if cached_base:
            mkrun(runs, bd)
        open(runs + "/dols/base.dol", "wb").write(bd)
        open(runs + "/dols/new.dol", "wb").write(nd)
        got = wsx("abcheck", "--quick", runs + "/dols/base.dol", runs + "/dols/new.dol", "t1.txt", env=env)
        check(name, got, want_rc, want_text, anywhere)
        t = {}
        for ln in (open(log).read().split("\n") if os.path.exists(log) else []):
            f = ln.split()
            if len(f) == 3:
                t[(f[0], f[1])] = float(f[2])
        names = {k[0] for k in t}
        check_true("  ... the driver made %d run(s)" % starts, len(names) == starts)
        if overlap is not None and len(names) == 2:
            a, b = sorted(names, key=lambda n: t[(n, "start")])
            ov = t[(b, "start")] < t[(a, "end")] if (a, "end") in t else False
            check_true("  ... the two runs %s" % ("overlap in time" if overlap else "run one after the other"), ov == overlap)
    PQ = "RESULT: SAME (quick, 1 games) - not a proof"
    par_case("ABC_PARALLEL=1: both runs made at once, SAME (quick), exit 6", "1", 6, PQ, 2, overlap=True)
    par_case("  ... the output names both runs", "1", 6, "new run  abc_", 2, overlap=True, anywhere=True)
    par_case("ABC_PARALLEL=0: one after the other, the same verdict", "0", 6, PQ, 2, overlap=False)
    par_case("ABC_PARALLEL=1, the NEW run leaves no record: INCOMPLETE (quick), exit 3", "1", 3, "RESULT: INCOMPLETE (quick, 1 games)", 2, skip=True)
    # the cached BASE is a hand-made run whose settings.cfg is not what wsx.sh writes: the input check says so (a cached run is not rerun)
    par_case("ABC_PARALLEL=1, BASE cached: only NEW is run", "1", 5, "took different run inputs (settings.cfg differs)", 1, cached_base=True)
    par_case("ABC_PARALLEL=1, identical DOL bytes: one run", "1", 5, "RESULT: SAME, NOT PROVEN (quick, 1 games; NEW DOL was built from source tree", 1, same_dol=True)
    # an abcmp tool error: the copy of abcmp.py in the throw-away repo raises when it compares (--complete still works)
    p = repo + "/scripts/abcmp.py"
    s = open(p).read()
    mark = '    res = {"a": a, "b": b, "games": {}, "same": True, "incomplete": False}\n'
    assert mark in s
    open(p, "w", newline="\n").write(s.replace(mark, '    raise RuntimeError("selftest boom")\n' + mark))
    case("abcmp tool error", 2, "RESULT: NO COMPARISON (tool error: RuntimeError: selftest boom)")
    open(p, "w", newline="\n").write(s)
finally:
    def _writable(f, path, _):   # git's object files are read-only: on Windows rmtree cannot delete them
        os.chmod(path, stat.S_IWRITE)
        f(path)
    shutil.rmtree(tmp, **({"onexc": _writable} if sys.version_info >= (3, 12) else {"onerror": _writable}))
print("FAILED: " + ", ".join(fails) if fails else "all cases behave")
sys.exit(1 if fails else 0)
