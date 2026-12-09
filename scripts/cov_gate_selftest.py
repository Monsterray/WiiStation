"""cov_gate_selftest.py [COV.json]

Self-test of cov_gate.py on a throw-away git repo holding cdrom.c (the file as it was at the reference's
revision) and some small files of other kinds, against a real reference coverage file (default: the newest
cov_ref_gate2 reference in $GAME_LIBRARY/cov; its "rev" says which cdrom.c to use, its index must
hold the line map). The test copies the reference with its revision pointed at commits of the throw-away repo, so each
case controls what the source binding sees. The lines the cases change are picked from the reference index itself
(a line in the middle of a block that ran, one in a block that never ran, one carried by blocks of which only some ran).
  Which lines count (second audit, finding 1):
  - mid-block line of a block that NEVER ran                     -> NOT EXERCISED, exit 3 (was: EXERCISED)
  - mid-block line of a block that ran (control)                 -> EXERCISED, exit 0
  - a line carried by several blocks, one of them never ran      -> PARTLY, exit 3
  - a code line that carries no instructions                     -> NOT PROVEN, exit 3 (the repro: cdr.FastBackward = 0;)
  - a comment edited, a comment or blank line added              -> nothing to prove, exit 4
  - a comment line turned into code                              -> NOT PROVEN, exit 3
  Files outside the method (finding 3), added files (5), binary files:
  - Makefile, lowercase .s, scripts/build.sh, scripts/tools_env.sh, a header with no code, a binary file -> NOT PROVEN, exit 3
  - docs, scripts/ tooling, tests/ non-source fixtures, tools/    -> ignored, exit 4; next to a ran line (with --new-cov): exit 0
  - a changed tests/t.c or tests/achievement_seed.c (C source anywhere counts, finding C)  -> NOT PROVEN, exit 3
  - host tests (issue #8, section host_tests): tests/menu_engine/run.sh and the tests/ files it names -> "host-side code (host tests",
    no effect on the result; one that DOL code #includes, or under a Makefile wildcard, is judged; a comment mention or another
    Makefile's own tests/ folder does not count
  - a file listed in the reference's build_deps, a header included by uninstrumented deps/ code (note line) -> outside, exit 3
  - WORKTREE with an untracked .c, .s or Makefile                -> NOT PROVEN, exit 3; untracked docs only: exit 4
  Exact binding (fifth audit): a reference measured on any other revision than the one it stands for (BASE for --base-cov, NEW for
  --new-cov) is never judged, exit 5, whatever differs between the revisions (even docs only); --find returns only the store whose
  cov.json revision is exactly the one asked for (exit 1 and the stores listed with reasons otherwise); scripts/wsx.sh and
  scripts/depbundle.sh no longer count as build scripts (exit 4), build.sh/tools_env.sh/fetch_deps.sh/build-ra-https.sh do (exit 3).
  Also: empty diff, bad revision, 20-line function inserted, docs only, reference without revision / unknown revision /
  without a line map, --find, --affecting, --untracked, and the comment scanner.
  The NEW side (third audit, finding A): a ran line is EXERCISED only with --new-cov (a cov build of exactly NEW; the self-test
  makes its index by editing the reference's: extra never-run block on a line, lines shifted, a line dropped):
  - ran line rewritten, --new-cov = reference copy at NEW        -> exit 0 (control); without --new-cov: exit 3 "not measured"
  - --new-cov of another revision, WORKTREE + --new-cov, no line map -> exit 5
  - A1 ran line rewritten into code with a never-run if-block    -> exit 3 without and with --new-cov (PARTLY)
  - A2 call to a never-run function on a rewritten line          -> exit 3 even with a --new-cov where the block did not run
  - A3 a line replaced by a #define (hunt3.py K, K2)             -> exit 3 (no instructions), also without --new-cov
  - an inserted code line: with a --new-cov in which it ran, exit 0; never ran, exit 3; no --new-cov, exit 3
  - B untracked file without a trailing newline is one line      -> exit 3, --untracked/--affecting 10 (as with a newline)
  - D function names come from the source text: cdrom.c 154 -> "?" (file scope), 166 -> dwReset (not cdrWrite1)
  Fifth audit, findings 1-5 (toy repos, every code line one block that ran unless a case says otherwise):
  - a moved comment delimiter (code <-> comment) is judged, both ways, with and without --new-cov; a comment edit, a trailing comment and a
    re-indent are no change (exit 4)
  - a function added (extracted helper) or removed (inlined) is no signature change (exit 0 when its lines ran, 3 when not / not
    measured); a kept function with another parameter type is (3); two functions swapped are not
  - depset.parse puts a deps/ header shared by instrumented and uninstrumented objects in uninst; the gate makes it NOT PROVEN
  - func_ranges: function-pointer returns, operator(), noexcept/__attribute__ after the parameters, "?" for trailing return, macro
    trailer, constructor initializer list, K&R, try; no "?" for initializers, `#if`-duplicated braces and macro calls with braces;
    header change of the unreadable kinds is NOT PROVEN, a body change is proven
  - .gitattributes, .gitmodules and host-folder files named by a build input (incbin, Makefile folder, a C string) are DOL-affecting;
    unreferenced ones, docs, and files named only by host code are ignored; --untracked
Exit 0 when every case behaves, 1 otherwise.
"""
import glob
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
sys.stdout.reconfigure(line_buffering=True)   # a log redirected to a file shows the progress (a buffered one looked like a stall)
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
RUNS = os.environ.get("WSX_RUNS") or os.path.join(ROOT, ".runs")
sys.path.insert(0, HERE)
import cov_report  # noqa: E402
import cov_gate  # noqa: E402
import tools  # noqa: E402
_lib = tools.get("GAME_LIBRARY", False)
COVLIB = os.environ.get("COV_LIB") or (_lib + "/cov" if _lib else "")
BASH = tools.git_bash()


def has_lines(p):
    try:
        return "lines" in json.load(open(cov_report.idx_path(p, json.load(open(p)))))
    except (OSError, ValueError, KeyError):
        return False


def has_repro_lines(p):
    """True when the reference's revision has the cdrom.c lines the A/D repro cases rewrite (403b36c9's source). A new-side store
    that `abcheck ABC_NEW_COV=1` made for a throw-away or edited commit lives in the same folder and is newer, but its cdrom.c
    differs: taking the plain newest made the A/D cases fail with 'repro lines present' (found 2026-11-22 after the live runs)."""
    r = subprocess.run(["git", "-C", ROOT, "show", json.load(open(p))["rev"] + ":cdrom.c"], capture_output=True)
    if r.returncode:
        return False
    t = r.stdout.decode("latin-1").split("\n")
    return len(t) > 165 and t[165].rstrip("\r") == "\tdw.start_vbl = frame_counter;" and t[153].startswith("static struct { u32 windows")


def newest_ref():
    c = glob.glob(os.path.join(COVLIB, "*_ref_gate2_*", "cov.json"))
    c = sorted((p for p in c if json.load(open(p)).get("rev") and has_lines(p)), key=os.path.getmtime, reverse=True)
    return next((p for p in c if has_repro_lines(p)), c[0] if c else None)


COV = sys.argv[1] if len(sys.argv) > 1 else newest_ref()
if not COV or not os.path.exists(COV):
    print("skipped: no coverage file with a revision and a line map (run `wsx.sh covbase`)")
    sys.exit(0)
ref = json.load(open(COV))
REF_IDX = cov_report.idx_path(COV, ref)
fails = []


FAKE = [0]


def git(repo, *a):
    if skipped():   # SELFTEST_ONLY: the toy repos are for the cases that are skipped too (their set-up is most of the 50 minutes)
        FAKE[0] += 1
        return hashlib.sha1(b"%d" % FAKE[0]).hexdigest()   # a distinct dummy revision
    return subprocess.run(["git", "-C", repo] + list(a), capture_output=True, text=True, check=True).stdout.strip()


def mkcov(tmp, name, rev, idx=None, windowed=True):
    """a copy of the reference with its revision set to rev (None: the old format, no revision); windowed=False: made before audit 9"""
    d = {"idx": idx or REF_IDX, "hit": ref["hit"]}
    if windowed:
        d.update(version=3, window="go")
    if rev:
        d.update(version=3 if windowed else 2, rev=rev)
    p = os.path.join(tmp, name)
    json.dump(d, open(p, "w"))
    return p


def mkncov(tmp, name, rev, idx=None, extra_hit=(), deps=None):
    """the NEW-side reference: a cov build of NEW. Default = the reference's coverage and index with the revision set to NEW
    (right when the change moves no line); idx/extra_hit come from mkidx() for a change that adds blocks or moves lines"""
    d = {"idx": idx or REF_IDX, "hit": list(ref["hit"]) + list(extra_hit), "version": 3, "window": "go", "rev": rev}
    if deps is not None:
        d["build_deps"] = deps
    p = os.path.join(tmp, name)
    json.dump(d, open(p, "w"))
    return p


_IDX = {}


def mkidx(tmp, name, add=(), shift=None, drop=()):
    """a variant of the reference index, as a cov build of a changed NEW would have it.
    add:   [(file, line, ran)] one more block on that line (a branch that was added); ran False = the block never ran
    shift: (file, first_line, k) every mapping from first_line on moves down by k (a function was inserted above)
    drop:  [(file, line)] no block carries that line any more (it became a #define, a declaration, ...)
    returns (index path, addresses of the added blocks that ran)"""
    if "j" not in _IDX:
        _IDX["j"] = json.load(open(REF_IDX))
    j = json.loads(json.dumps(_IDX["j"]))
    ran_addrs = []
    if shift:
        f, first, k = shift
        j["lines"][f] = {str(int(ln) + k if int(ln) >= first else int(ln)): b for ln, b in j["lines"][f].items()}
    for f, line in drop:
        j["lines"][f].pop(str(line), None)
    for n, (f, line, ran) in enumerate(add):
        addr = 0x7F000000 + n
        j["sites"].append([addr, f, "selftest_added_block", line])
        j["lines"].setdefault(f, {}).setdefault(str(line), []).append(len(j["sites"]) - 1)
        if ran:
            ran_addrs.append(addr)
    p = os.path.join(tmp, name)
    json.dump(j, open(p, "w"))
    return p, ran_addrs


def gate(repo, base, new, cov, newcov=None):
    if skipped():
        return 0, ""
    cmd = [sys.executable, "-I", os.path.join(HERE, "cov_gate.py"), base, new, "--base-cov", cov, "--repo", repo]
    if newcov:
        cmd += ["--new-cov", newcov]
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.returncode, r.stdout


def cli(repo, *args):
    if skipped():
        return 0, ""
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "cov_gate.py"), *args, "--repo", repo], capture_output=True, text=True)
    return r.returncode, r.stdout


# SELFTEST_ONLY=<name>: run only the cases after a `section(<name>)` call (a mutant run does not need the 50 minutes of the whole file)
ONLY = os.environ.get("SELFTEST_ONLY")
SECTION = [None]


def section(name):
    if ONLY and name is None and SECTION[0] == ONLY:   # the section asked for is done: report and stop (the rest is skipped anyway)
        print("section %s" % ONLY + ("; FAILED: " + ", ".join(fails) if fails else "; all cases behave"))
        sys.exit(1 if fails else 0)
    SECTION[0] = name


def skipped():
    return bool(ONLY) and SECTION[0] != ONLY


def check(name, got, rc, text, notext=None):
    if skipped():
        return
    ok = got[0] == rc and text in got[1] and (notext is None or notext not in got[1])
    print("%s %-70s rc=%d  %s" % ("ok  " if ok else "FAIL", name, got[0], [l for l in got[1].splitlines() if l.startswith("COVERAGE")][:1]))
    if not ok:
        fails.append(name)
        print(got[1])


def check_true(name, ok, detail=""):
    if skipped():
        return
    print("%s %-70s %s" % ("ok  " if ok else "FAIL", name, "" if ok else detail))
    if not ok:
        fails.append(name)


tmp = tempfile.mkdtemp(prefix="cov_gate_selftest_")
try:
    # cdrom.c as it was when the reference was measured (line numbers must match its index)
    r = subprocess.run(["git", "-C", ROOT, "show", ref["rev"] + ":cdrom.c"], capture_output=True)
    if r.returncode:
        print("skipped: the reference's revision %s is not in %s" % (ref["rev"][:12], ROOT))
        sys.exit(0)
    src_bytes = r.stdout
    src = src_bytes.split(b"\n")
    text_lines = [l.decode("latin-1") for l in src]

    # ---- lines picked from the index
    idxj = json.load(open(REF_IDX))
    hit = set(ref["hit"])
    by_line, funcs = cov_gate.build_tables(REF_IDX)
    site_line = {a: ln for a, f, fn, ln in idxj["sites"] if f == "cdrom.c"}
    codeset = cov_gate.code_lines(src_bytes.decode("latin-1"))

    src_ranges = cov_gate.func_ranges(src_bytes.decode("latin-1"))

    def pick(pred):
        # never a function-signature line (header to opening brace): those are NOT PROVEN by their own rule (fourth audit)
        for (f, ln), addrs in sorted(by_line.items()):
            if (f == "cdrom.c" and pred(ln, addrs) and not text_lines[ln - 1].rstrip().endswith("\\") and text_lines[ln - 1].strip()
                    and not cov_gate.in_signature(src_ranges, ln)):
                return ln
        return None
    mid = lambda ln, addrs: all(site_line.get(a) != ln for a in addrs)   # no carrying block has its site on this line
    ran_line = pick(lambda ln, ad: len(ad) == 1 and ad[0] in hit and mid(ln, ad))
    dead_line = pick(lambda ln, ad: len(ad) == 1 and ad[0] not in hit and mid(ln, ad))
    part_line = pick(lambda ln, ad: any(a in hit for a in ad) and any(a not in hit for a in ad))
    nocode_line = next((ln for ln in sorted(codeset) if ("cdrom.c", ln) not in by_line and text_lines[ln - 1].strip() not in ("{", "}")
                        and not text_lines[ln - 1].rstrip().endswith("\\") and not text_lines[ln - 1].lstrip().startswith("#")), None)
    comment_line = next((i + 1 for i, l in enumerate(text_lines) if l.strip().startswith("//") and not l.rstrip().endswith("\\")), None)
    assert None not in (ran_line, dead_line, part_line, nocode_line, comment_line), (ran_line, dead_line, part_line, nocode_line, comment_line)
    print("lines: ran %d, never run %d, partly run %d, no instructions %d, comment %d" % (ran_line, dead_line, part_line, nocode_line, comment_line))

    def edit(text, changes):
        """text (bytes) with each line in changes {line: fn(str)->str} rewritten"""
        l = text.decode("latin-1").split("\n")
        for ln, fn in changes.items():
            l[ln - 1] = fn(l[ln - 1])
        return "\n".join(l).encode("latin-1")
    touch = lambda s: ";" + s   # a change of the line's code (a trailing space is no change: the hunks come from the comment-stripped, white-space-normalized texts)

    # ---- the throw-away repo: r0 = reference source + one file of every kind the gate must classify
    repo = os.path.join(tmp, "repo")
    os.makedirs(repo)
    git(repo, "init", "-q")
    git(repo, "config", "user.email", "t@t"); git(repo, "config", "user.name", "t"); git(repo, "config", "core.autocrlf", "false")
    files0 = {"cdrom.c": src_bytes, "other.c": b"int other;\n", "Makefile": b"CFLAGS=-O2\n", "asm.s": b"\tblr\n", "hdr.h": b"#define X 1\n",
              "data.dat": b"\0\1\2\3\4", "Docs/a.md": b"a\n", "scripts/tool.py": b"x = 1\n", "scripts/build.sh": b"echo 1\n",
              "scripts/wsx.sh": b"echo 1\n", "scripts/depbundle.sh": b"echo 1\n", "scripts/tools_env.sh": b"echo 1\n",
              "scripts/fetch_deps.sh": b"echo 1\n", "scripts/build-ra-https.sh": b"echo 1\n", "tests/t.c": b"int t;\n", "release/sd/wiistation/meta.xml": b"<v>1</v>\n",
              "tests/fixture.txt": b"expected 1\n", "tests/seed.c": b"int seed;\n", "tools/gen.txt": b"g 1\n",
              "uh.h": b"/* uh */\nint uh_k;\n", "plain.h": b"/* plain */\nint plain_k;\n", "deps/foo/x.c": b'#include "../../uh.h"\nint foo;\n'}
    sr = subprocess.run(["git", "-C", ROOT, "show", ref["rev"] + ":tests/achievement_seed.c"], capture_output=True)
    if sr.returncode == 0:   # the file the HTTPS build compiles into src/wii/ra_transport.c
        files0["tests/achievement_seed.c"] = sr.stdout

    def put(files):
        for p, c in files.items():
            fp = os.path.join(repo, p)
            if c is None:
                os.remove(fp)
                continue
            os.makedirs(os.path.dirname(fp), exist_ok=True)
            open(fp, "wb").write(c)

    def commit_on(parent, files, msg):
        git(repo, "checkout", "-q", "-f", parent)
        put(files)
        git(repo, "add", "-A"); git(repo, "commit", "-q", "-m", msg)
        return git(repo, "rev-parse", "HEAD")

    def reset(rev):
        git(repo, "checkout", "-q", "-f", rev); git(repo, "clean", "-fdq")

    put(files0)
    git(repo, "add", "-A"); git(repo, "commit", "-q", "-m", "r0"); r0 = git(repo, "rev-parse", "HEAD")
    base = commit_on(r0, {"Docs/base.md": b"base\n"}, "docs only")   # differs from r0 in a file that cannot change the DOL (fourth audit)
    c_base = mkcov(tmp, "cov_base.json", base)

    # ---- basics
    check("empty diff", gate(repo, base, base, c_base), 4, "no code changes between the revs given")
    check("bad revision", gate(repo, "nonexistent", base, c_base), 4, "failed")
    start = next(i for i, l in enumerate(src) if l.startswith(b"static void setIrq("))
    end = next(i for i in range(start, len(src)) if src[i].startswith(b"}"))
    fn = [b"static int selftest_added(int x)", b"{"] + [b"\tx += %d;" % i for i in range(17)] + [b"\treturn x;", b"}"]
    ins = commit_on(base, {"cdrom.c": b"\n".join(src[:end + 1] + fn[:20] + src[end + 1:])}, "insert")
    got = gate(repo, base, ins, c_base)
    check("20-line function inserted after setIrq", got, 3, "NOT PROVEN")
    check_true("inserted function never judged EXERCISED", "EXERCISED" not in got[1].replace("NOT EXERCISED", ""))

    # ---- finding 1: which blocks carry the changed line
    ran = commit_on(base, {"cdrom.c": edit(src_bytes, {ran_line: touch})}, "ran line")
    dead = commit_on(base, {"cdrom.c": edit(src_bytes, {dead_line: touch})}, "dead line")
    part = commit_on(base, {"cdrom.c": edit(src_bytes, {part_line: touch})}, "partly run line")
    nocode = commit_on(base, {"cdrom.c": edit(src_bytes, {nocode_line: touch})}, "no-instruction line")
    nc = lambda rev, name="ncov.json": mkncov(tmp, name, rev)   # NEW-side reference = the reference's coverage, revision NEW (no line moved)
    check("mid-block line, block that ran (control, with --new-cov)", gate(repo, base, ran, c_base, nc(ran)), 0, "every changed line with code ran")
    got = gate(repo, base, ran, c_base)
    check("  ... the same without --new-cov: new side not measured", got, 3, "not measured", "every changed line with code ran")
    check_true("  ... and the line is named", "new-side lines not measured: %d" % ran_line in got[1])
    got = gate(repo, base, dead, c_base)
    check("mid-block line, block that NEVER ran", got, 3, "NOT EXERCISED", "every changed line with code ran")
    check_true("  ... and the line is named", " %d" % dead_line in got[1].split("lines never run")[-1])
    check("line carried by blocks of which one never ran", gate(repo, base, part, c_base), 3, "PARTLY")
    check("code line that carries no instructions", gate(repo, base, nocode, c_base), 3, "lines with no instructions")
    # the auditor's repro, when the reference's cdrom.c has it (403b36c9: the CdlForward block, its site at 1167 never ran)
    fb = next((i + 1 for i, l in enumerate(text_lines) if l.strip() == "cdr.FastBackward = 0;"), None)
    if fb:
        fbc = commit_on(base, {"cdrom.c": edit(src_bytes, {fb: lambda s: s.replace("= 0;", "= 1;")})}, "FastBackward")
        got = gate(repo, base, fbc, c_base)
        check("repro: cdr.FastBackward = 0 -> 1 in the CdlForward block", got, 3, "NOT PROVEN", "every changed line with code ran")
    # comment lines: nothing to prove; a comment turned into code is added code
    cm = commit_on(base, {"cdrom.c": edit(src_bytes, {comment_line: lambda s: s + " more words"})}, "comment edited")
    check("comment line edited", gate(repo, base, cm, c_base), 4, "no measurable code change")
    ins_c = src[:ran_line] + [b"\t// a new comment", b""] + src[ran_line:]
    cm2 = commit_on(base, {"cdrom.c": b"\n".join(ins_c)}, "comment and blank line added")
    check("comment and blank line added", gate(repo, base, cm2, c_base), 4, "no measurable code change")
    ins_k = src[:ran_line] + [b"\tint selftest_new_code = 1;"] + src[ran_line:]
    cm3 = commit_on(base, {"cdrom.c": b"\n".join(ins_k)}, "code line added")
    check("code line added", gate(repo, base, cm3, c_base), 3, "NOT PROVEN")
    unc = commit_on(base, {"cdrom.c": edit(src_bytes, {comment_line: lambda s: s.replace("//", "", 1)})}, "comment turned into code")
    check("comment line turned into code", gate(repo, base, unc, c_base), 3, "NOT PROVEN")

    # ---- finding 3: files outside the method
    def cdrom_plus(extra):
        d = {"cdrom.c": edit(src_bytes, {ran_line: touch})}
        d.update(extra)
        return commit_on(base, d, "plus")
    check("Makefile alone", gate(repo, base, commit_on(base, {"Makefile": b"CFLAGS=-O3\n"}, "mk"), c_base), 3, "OUTSIDE the method", "nothing proven")
    check("ran line + Makefile", gate(repo, base, cdrom_plus({"Makefile": b"CFLAGS=-O3\n"}), c_base), 3, "OUTSIDE the method")
    check("lowercase .s file", gate(repo, base, commit_on(base, {"asm.s": b"\tnop\n"}, "asm"), c_base), 3, "NOT PROVEN")
    check("header with no code (#define)", gate(repo, base, commit_on(base, {"hdr.h": b"#define X 2\n"}, "hdr"), c_base), 3, "lines with no instructions")
    check("binary data file", gate(repo, base, commit_on(base, {"data.dat": b"\0\1\2\3\5"}, "bin"), c_base), 3, "data.dat")
    check("scripts/build.sh (the build runs it)", gate(repo, base, commit_on(base, {"scripts/build.sh": b"echo 2\n"}, "b"), c_base), 3, "build.sh")
    check("docs only", gate(repo, base, commit_on(base, {"Docs/a.md": b"b\n"}, "doc"), c_base), 4, "nothing proven")
    check("scripts/ tooling only (not used by the build)", gate(repo, base, commit_on(base, {"scripts/tool.py": b"x = 2\n"}, "t"), c_base), 4, "nothing proven")
    check("tests/ non-source fixture and release packaging only", gate(repo, base, commit_on(base, {"tests/fixture.txt": b"expected 2\n", "release/sd/wiistation/meta.xml": b"<v>2</v>\n",
                                                                                                  "tools/gen.txt": b"g 2\n"}, "tr"), c_base), 4, "nothing proven")
    got = gate(repo, base, commit_on(base, {"tests/t.c": b"int t = 1;\n"}, "tc"), c_base)   # finding C: C source anywhere can reach the DOL
    check("a changed tests/t.c is a source change: NOT PROVEN (finding C)", got, 3, "tests/t.c", "nothing proven")
    ran_dt = cdrom_plus({"Docs/a.md": b"b\n", "scripts/tool.py": b"x = 2\n"})
    check("ran line + docs + tooling (ignored files do not block; --new-cov)", gate(repo, base, ran_dt, c_base, nc(ran_dt)), 0, "every changed line with code ran")

    # ---- finding 5: the uncommitted tree, untracked files are added files
    reset(base)
    put({"cdrom.c": edit(src_bytes, {ran_line: touch})})
    got = gate(repo, base, "WORKTREE", c_base)
    check("WORKTREE: tracked edit of a ran line: new side cannot be measured", got, 3, "not measured", "every changed line with code ran")
    check("WORKTREE + --new-cov is refused (it needs a commit)", gate(repo, base, "WORKTREE", c_base, nc(ran)), 5, "uncommitted worktree")
    put({"newfile.c": b"int f(void){return 1;}\n"})
    check("WORKTREE + untracked new .c", gate(repo, base, "WORKTREE", c_base), 3, "newfile.c")
    check("--affecting sees the untracked .c", cli(repo, "--affecting", base, "WORKTREE"), 10, "newfile.c")
    check("--untracked sees it", cli(repo, "--untracked"), 10, "newfile.c")
    reset(base)
    put({"cdrom.c": edit(src_bytes, {ran_line: touch}), "Makefile_extra": b"x\n"})
    check("WORKTREE + untracked Makefile_extra", gate(repo, base, "WORKTREE", c_base), 3, "Makefile_extra")
    reset(base)
    put({"cdrom.c": edit(src_bytes, {ran_line: touch}), "extra.s": b"\tblr\n"})
    check("WORKTREE + untracked .s", gate(repo, base, "WORKTREE", c_base), 3, "extra.s")
    reset(base)
    put({"cdrom.c": edit(src_bytes, {ran_line: touch}), "Docs/note.md": b"x\n"})
    check("WORKTREE + untracked docs (ignored)", gate(repo, base, "WORKTREE", c_base), 3, "ignored (cannot change the DOL): 1 file(s): Docs/note.md")
    check("--untracked ignores docs", cli(repo, "--untracked"), 0, "")
    reset(base)

    # ---- the helper behind abcheck's "NEW was not rebuilt" check
    check("--affecting: same revs", cli(repo, "--affecting", base, base), 0, "")
    check("--affecting: a code change", cli(repo, "--affecting", base, ran), 10, "cdrom.c")
    check("--affecting: docs only", cli(repo, "--affecting", base, commit_on(base, {"Docs/a.md": b"c\n"}, "d2")), 0, "")

    # ---- exact binding (fifth audit): the reference must be a cov build of exactly the revision it stands for
    EXACT = "a reference must be measured on exactly the revision it stands for"
    c_r0 = mkcov(tmp, "cov_r0.json", r0)
    got = gate(repo, base, ins, c_r0)
    check("reference on r0, BASE is its docs-only child: NOT judged (no nearby-revision rule)", got, 5, "COVERAGE: not judged", "every changed line")
    check_true("  ... the message names both revisions and says to run covbase", EXACT in got[1] and r0[:12] in got[1] and base[:12] in got[1] and "run `wsx.sh covbase` at BASE" in got[1], got[1][:300])
    # develop moves on: cdrom.c changes in place (line 1 gets a trailing space: no line moves), then a change on top
    mv = commit_on(base, {"cdrom.c": edit(src_bytes, {1: touch})}, "develop moves")
    mv2 = commit_on(mv, {"cdrom.c": edit(src_bytes, {1: touch, ran_line: touch})}, "next change")
    check("reference on r0, base later, cdrom.c changed between: not judged", gate(repo, mv, mv2, c_r0), 5, "COVERAGE: not judged")
    got = gate(repo, mv, mv2, mkcov(tmp, "cov_mv.json", mv), nc(mv2))
    check("reference on exactly the base revision: judged", got, 0, "reference measured on the BASE revision")
    check_true("  ... and the output says which reference was used", "base reference used: " in got[1] and "cov_mv.json" in got[1])
    check("  ... without --new-cov the new side is not measured, exit 3", gate(repo, mv, mv2, mkcov(tmp, "cov_mv.json", mv)), 3, "not measured")
    for nm, files in (("a header", {"hdr.h": b"#define X 3\n"}), ("the Makefile", {"Makefile": b"CFLAGS=-O1\n"}), ("a plain .c", {"other.c": b"int other = 2;\n"}),
                      ("docs and a host script only", {"Docs/a.md": b"d\n", "scripts/tool.py": b"x = 3\n"})):
        m1 = commit_on(base, files, "moves: " + nm)
        m2 = commit_on(m1, {"cdrom.c": edit(src_bytes, {ran_line: touch})}, "change on top")
        check("reference on r0, %s changed between: not judged, whatever the file" % nm, gate(repo, m1, m2, c_r0, nc(m2)), 5, EXACT, "every changed line")
    check("the base reference is a cov build of NEW instead: not judged", gate(repo, base, ran, mkcov(tmp, "cov_asnew.json", ran), nc(ran)), 5, EXACT)
    check("reference without a revision: refused", gate(repo, base, ran, mkcov(tmp, "cov_old.json", None)), 5, "records no git revision")
    check("reference without the coverage window (version 2): refused", gate(repo, base, ran, mkcov(tmp, "cov_nowin.json", base, windowed=False)), 5, "not windowed")
    check("reference with the coverage window: accepted", gate(repo, base, ran, mkcov(tmp, "cov_win.json", base), nc(ran)), 0, "every changed line with code ran", "not windowed")
    check("reference revision not in the repository: refused",gate(repo, base, ran, mkcov(tmp, "cov_unk.json", "1" * 40)), 5, "not in this repository")
    j = json.load(open(REF_IDX))
    j.pop("lines")
    old_idx = os.path.join(tmp, "idx_no_lines.json")
    json.dump(j, open(old_idx, "w"))
    check("index without a line map: refused", gate(repo, base, ran, mkcov(tmp, "cov_nolines.json", base, idx=old_idx)), 5, "no line map")
    # the build scripts: only what changes the DOL bytes counts (build.sh and the scripts it sources and runs); wsx.sh and depbundle.sh do not
    for nm, p in (("tools_env.sh", "scripts/tools_env.sh"), ("fetch_deps.sh", "scripts/fetch_deps.sh"), ("build-ra-https.sh", "scripts/build-ra-https.sh")):
        check("scripts/%s (build.sh uses it): NOT PROVEN" % nm, gate(repo, base, commit_on(base, {p: b"echo 2\n"}, nm), c_base), 3, nm)
    for nm, p in (("wsx.sh", "scripts/wsx.sh"), ("depbundle.sh", "scripts/depbundle.sh")):
        check("scripts/%s no longer counts (wsx.sh only forwards LIBOGC/PROBES, depbundle.sh lists deps; --refcheck measures the run)" % nm,
              gate(repo, base, commit_on(base, {p: b"echo 2\n"}, nm), c_base), 4, "nothing proven")

    # ---- third audit: the NEW side (finding A). --new-cov is a cov build of exactly NEW
    check("--new-cov measured on another revision: refused", gate(repo, base, ran, c_base, nc(base)), 5, "NEW is %s" % ran[:12])
    check("--new-cov without a line map: refused", gate(repo, base, ran, c_base, mkncov(tmp, "ncov_nolines.json", ran, idx=old_idx)), 5, "no line map")

    def sub_(old, new):
        assert src_bytes.count(old) >= 1, old
        return src_bytes.replace(old, new, 1)
    L166 = b"\tdw.start_vbl = frame_counter;\n}"
    if L166 in src_bytes and text_lines[165] == "\tdw.start_vbl = frame_counter;":   # the auditor's repros (403b36c9's cdrom.c)
        # A1: a ran line rewritten into new code with an if-block that never runs; the line count does not change
        a1 = commit_on(base, {"cdrom.c": sub_(L166, b"\tdw.start_vbl = frame_counter; if (frame_counter == 0xdeadbeefu) { dw.armed = 7; dw.requested = 1; }\n}")}, "A1")
        got = gate(repo, base, a1, c_base)
        check("A1: ran line rewritten into code with an if-block, no --new-cov", got, 3, "not measured", "every changed line with code ran")
        p1, h1 = mkidx(tmp, "idx_a1.json", add=[("cdrom.c", 166, False)])
        got = gate(repo, base, a1, c_base, mkncov(tmp, "ncov_a1.json", a1, idx=p1, extra_hit=h1))
        check("A1: judged by --new-cov with the never-run block on the line", got, 3, "[new] PARTLY", "every changed line with code ran")
        check_true("  ... and the never-run block is named (line, blocks that ran, site address)",
                   re.search(r"\[blocks: 166: \d+ of \d+ blocks ran, never ran: 0x[0-9a-f]{8}", got[1]) is not None)
        # A2: two ran lines replaced by two, the second calls a function the chain never runs
        a2 = commit_on(base, {"cdrom.c": sub_(b"\tmemset(&dw, 0, sizeof dw);\n\tdw.start_vbl = frame_counter;\n",
                                              b"\tmemset(&dw, 0, sizeof dw); dw.start_vbl = frame_counter;\n\tif (frame_counter == 0xdeadbeefu) cdrLidSeekInterrupt();\n")}, "A2")
        check("A2: 2-for-2 rewrite with a call to a never-run function, no --new-cov", gate(repo, base, a2, c_base), 3, "not measured")
        p2, h2 = mkidx(tmp, "idx_a2.json", add=[("cdrom.c", 166, False)])   # the call's block (and its line) never ran
        check("A2: ... even with a --new-cov where that line's block did not run", gate(repo, base, a2, c_base, mkncov(tmp, "ncov_a2.json", a2, idx=p2, extra_hit=h2)),
              3, "[new] ", "every changed line with code ran")
        # A3: lines replaced by a #define that changes later code; it carries no instructions (hunt3.py K, K2)
        a3 = commit_on(base, {"cdrom.c": sub_(b"\t*windows = dwStats.windows;\n\t*armed = dwStats.armed;\n\t*requests = dwStats.requests;\n",
                                              b"\t*windows = dwStats.windows; *armed = dwStats.armed;\n\t*requests = dwStats.requests;\n#define DRIVESTATE_LID_OPEN DRIVESTATE_RESCAN_CD\n")}, "A3")
        check("A3: 3-for-3 rewrite, the new third line is a #define, no --new-cov", gate(repo, base, a3, c_base), 3, "not measured")
        rq = next(i + 1 for i, l in enumerate(text_lines) if l == "\t*requests = dwStats.requests;")   # a3: this line becomes the #define
        pa3, _ = mkidx(tmp, "idx_a3.json", drop=[("cdrom.c", rq)])
        check("A3: ... judged by --new-cov: the #define carries no instructions", gate(repo, base, a3, c_base, mkncov(tmp, "ncov_a3.json", a3, idx=pa3)),
              3, "lines with no instructions")
        a3b = commit_on(base, {"cdrom.c": sub_(b"\t*requests = dwStats.requests;\n}", b"\t*requests = dwStats.requests; }\n#define DRIVESTATE_LID_OPEN DRIVESTATE_RESCAN_CD")}, "A3b")
        pa3b, _ = mkidx(tmp, "idx_a3b.json", drop=[("cdrom.c", rq + 1)])   # a3b: the line of the old closing brace becomes the #define
        check("A3: 2-for-2 rewrite whose second line is a #define, with --new-cov", gate(repo, base, a3b, c_base, mkncov(tmp, "ncov_a3b.json", a3b, idx=pa3b)),
              3, "lines with no instructions")
        # an insertion moves the lines below it: the new side must come from an index of NEW (lines shifted, the new line ran)
        ins1 = commit_on(base, {"cdrom.c": b"\n".join(src[:ran_line - 1] + [b"\tint selftest_new_code = 1;"] + src[ran_line - 1:])}, "ins1")
        ps, hs = mkidx(tmp, "idx_shift.json", add=[("cdrom.c", ran_line, True)], shift=("cdrom.c", ran_line, 1))
        check("insertion of a code line that ran in a NEW cov build (control)", gate(repo, base, ins1, c_base, mkncov(tmp, "ncov_ins.json", ins1, idx=ps, extra_hit=hs)),
              0, "every changed line with code ran")
        pd, hd = mkidx(tmp, "idx_shift_dead.json", add=[("cdrom.c", ran_line, False)], shift=("cdrom.c", ran_line, 1))
        check("insertion of a code line that never ran in a NEW cov build", gate(repo, base, ins1, c_base, mkncov(tmp, "ncov_insd.json", ins1, idx=pd, extra_hit=hd)),
              3, "NOT EXERCISED")
        check("insertion of a code line, no --new-cov", gate(repo, base, ins1, c_base), 3, "not measured")
    else:
        check_true("A1-A3 repro lines present in this reference's cdrom.c", False, "the reference is not 403b36c9's source: run the self-test against it")

    # D: function names come from the source text of each side (the index ranges named cdrom.c 154 and 166 cdrWrite1)
    if text_lines[153].startswith("static struct { u32 windows") and text_lines[165] == "\tdw.start_vbl = frame_counter;":
        d154 = commit_on(base, {"cdrom.c": edit(src_bytes, {154: touch})}, "D154")
        got = gate(repo, base, d154, c_base, nc(d154))
        check("D: line 154 is a file-scope declaration: no function name", got, 3, "cdrom.c  ?  ", "cdrWrite1")
        d166 = commit_on(base, {"cdrom.c": edit(src_bytes, {166: touch})}, "D166")
        got = gate(repo, base, d166, c_base, nc(d166))
        # dwReset runs at reset, before the audit-9 coverage window opens: in a windowed reference its line 166 is carried by two
        # blocks of which one never ran inside the window (PARTLY, exit 3); in an unwindowed one it ran (exit 0). Either way the
        # function name is the point of this case.
        check("D: line 166 is in dwReset", got, 3 if ref.get("window") else 0, "cdrom.c  dwReset", "cdrWrite1")
        rngs = cov_gate.func_ranges(src_bytes.decode("latin-1"))
        check_true("D: func_name(166) = dwReset, func_name(154) = ?", cov_gate.func_name(rngs, 166) == "dwReset" and cov_gate.func_name(rngs, 154) == "?")
    else:
        check_true("D repro lines present in this reference's cdrom.c", False, "the reference is not 403b36c9's source")

    # B: an untracked file whose last line has no newline is still a line (the repro counted it as 0 lines)
    for nm, body, want in (("no trailing newline", b"void boom(void) { *(volatile int *)0 = 1; }", "not measured: 1"),
                           ("trailing newline (control)", b"void boom(void) { *(volatile int *)0 = 1; }\n", "not measured: 1")):
        reset(base)
        put({"cdrom.c": edit(src_bytes, {ran_line: touch}), "extra.c": body})
        check("B: untracked extra.c, %s" % nm, gate(repo, base, "WORKTREE", c_base), 3, want)
        check("B: --untracked sees it (%s)" % nm, cli(repo, "--untracked"), 10, "extra.c")
        check("B: --affecting sees it (%s)" % nm, cli(repo, "--affecting", base, "WORKTREE"), 10, "extra.c")
    reset(base)

    # C: what can change the DOL comes from the build's dependency set and from "any source anywhere"
    if "tests/achievement_seed.c" in files0:
        seed = files0["tests/achievement_seed.c"]
        sd = commit_on(base, {"tests/achievement_seed.c": seed + b"int seed_k;\n"}, "C-seed")
        check("C: a changed tests/achievement_seed.c (compiled into ra_transport.c with RA_HTTPS): NOT PROVEN", gate(repo, base, sd, c_base), 3, "achievement_seed.c")
        sd2 = commit_on(base, {"cdrom.c": edit(src_bytes, {ran_line: touch}), "tests/achievement_seed.c": seed + b"int seed_k;\n"}, "C-seed+ran")
        check("C: ran line + a changed tests/achievement_seed.c, with --new-cov: NOT PROVEN", gate(repo, base, sd2, c_base, nc(sd2)), 3, "achievement_seed.c", "every changed line with code ran")
    dep = {"all": ["tools/gen.txt", "cdrom.c"], "tu": ["cdrom.c"], "inc_src": [], "uninst": []}
    dg = commit_on(base, {"tools/gen.txt": b"g 9\n"}, "gen")
    check("C: tools/gen.txt without build_deps is ignored", gate(repo, base, dg, c_base), 4, "nothing proven")
    c_dep = mkcov(tmp, "cov_dep.json", base)
    cj = json.load(open(c_dep)); cj["build_deps"] = dep; json.dump(cj, open(c_dep, "w"))
    check("C: the same file listed in the reference's build_deps is outside the method", gate(repo, base, dg, c_dep), 3, "OUTSIDE the method", "ignored")
    # uninstrumented dependency: deps/foo/x.c (no coverage instrumentation) includes ../../uh.h; plain.h is a control
    check("uninstrumented code includes uh.h: a comment-only change is OUTSIDE (note line)",
          gate(repo, base, commit_on(base, {"uh.h": b"/* uh 2 */\nint uh_k;\n"}, "uh"), c_base), 3, "included by code without coverage instrumentation: uh.h")
    check("a header nothing uninstrumented includes: comment-only change, nothing to prove",
          gate(repo, base, commit_on(base, {"plain.h": b"/* plain 2 */\nint plain_k;\n"}, "pl"), c_base), 4, "no measurable code change")

    # ---- --find (fifth audit): exactly one kind of store, the one measured on exactly REV; no ranking, no nearest ancestor
    GATEPY = os.path.join(HERE, "cov_gate.py")

    def find(repo_, key, base_, d):
        r = subprocess.run([sys.executable, "-I", GATEPY, "--find", key, base_, "--repo", repo_, d], capture_output=True, text=True)
        return r.returncode, r.stdout.strip().replace("\\", "/"), r.stderr.replace("\\", "/")

    def stores(name, spec):
        """spec: [(folder, rev or None, mtime)] -> a fresh store folder with one cov.json per entry"""
        d = os.path.join(tmp, name)
        shutil.rmtree(d, ignore_errors=True)
        for sub, rev, mt in spec:
            os.makedirs(os.path.join(d, sub))
            shutil.copyfile(mkcov(tmp, "t.json", rev), os.path.join(d, sub, "cov.json"))
            os.utime(os.path.join(d, sub, "cov.json"), (mt, mt))
        return d

    a1 = commit_on(base, {"Docs/c1.md": b"1\n"}, "a1")
    a2 = commit_on(a1, {"Docs/c2.md": b"2\n"}, "a2")
    tipb = commit_on(a2, {"scripts/tool.py": b"x = 4\n"}, "tip: docs and a host script only")
    junk = [("ran_k", ran, 9000), ("unk_k", "1" * 40, 9100), ("norev_k", None, 9200)]   # another revision, unresolvable, no revision; all newest
    d = stores("find1", [("a1_k", a1, 5000), ("tip_k", tipb, 100), ("a2_k", a2, 8000)] + junk)
    rc, out, err = find(repo, "k", tipb, d)
    check_true("--find: the store measured on exactly BASE wins, an ancestor (docs only), a newer ancestor and newer junk do not", rc == 0 and out.endswith("tip_k/cov.json"), "%s %s" % (rc, out[-30:]))
    check_true("  ... and says which reference it used", "measured on exactly %s" % tipb[:12] in err, err.strip()[:200])
    d = stores("find2", [("a1_k", a1, 5000), ("a2_k", a2, 8000)] + junk)
    rc, out, err = find(repo, "k", tipb, d)
    check_true("--find: only ancestors that differ in docs, and junk: NOTHING found (exit 1)", rc == 1 and out == "", "rc %d out %r" % (rc, out))
    check_true("  ... says 'no reference for key', names the rev and lists every store with its reason (other revision, unresolvable, no revision)",
               "no reference for key k at rev %s" % tipb[:12] in err and "measured on %s, not on %s" % (a1[:12], tipb[:12]) in err
               and "does not resolve" in err and "records no git revision" in err, err.strip()[:400].replace("\n", " | "))
    d = stores("find3", [("zzzzzzzzzzzz_k", base, 100), ("aaaaaaaaaaaa_k", ran, 9000)])   # the folder name says nothing: cov.json's rev decides
    rc, out, err = find(repo, "k", base, d)
    check_true("--find: the folder name is not the binding, the revision inside cov.json is", rc == 0 and out.endswith("zzzzzzzzzzzz_k/cov.json"), out[-30:])
    d = stores("find4", [("p1_k", base, 100), ("p2_k", base, 200)])
    check_true("--find: two stores of the same revision and key: the newer file", find(repo, "k", base, d)[1].endswith("p2_k/cov.json"))
    d = stores("find5", [("p1_other", base, 100)])
    check_true("--find: another chain key: nothing found", find(repo, "k", base, d)[0] == 1)
    check_true("--find: BASE that does not resolve: nothing found", find(repo, "k", "nonexistent", stores("find6", [("p1_k", base, 100)]))[0] == 1)
    # audit 9: a store made before the coverage window (no version 3 / window "go") is passed over, never edited; a windowed one at the
    # same revision is found (the wsx.sh store folder is <rev12>_cw_<key>, so a new store is made next to the old one)
    d = stores("find7", [("old_k", base, 9000)])
    shutil.copyfile(mkcov(tmp, "t_old.json", base, windowed=False), os.path.join(d, "old_k", "cov.json"))
    os.utime(os.path.join(d, "old_k", "cov.json"), (9000, 9000))
    rc, out, err = find(repo, "k", base, d)
    check_true("--find: an unwindowed store of exactly BASE is skipped (exit 1) with its reason", rc == 1 and out == "" and "not windowed" in err, "rc %d %s" % (rc, err.strip()[:200]))
    os.makedirs(os.path.join(d, "bbbbbbbbbbbb_cw_k"))
    shutil.copyfile(mkcov(tmp, "t_new.json", base), os.path.join(d, "bbbbbbbbbbbb_cw_k", "cov.json"))
    rc, out, err = find(repo, "k", base, d)
    check_true("--find: a windowed store of the same revision is found next to the old one (the old one is newer, still not used)", rc == 0 and out.endswith("bbbbbbbbbbbb_cw_k/cov.json"), "%s %s" % (rc, out[-40:]))

    # the auditor's repros as tiny repos (an index with two blocks): never exit 0
    def toy(tag):
        r = os.path.join(tmp, tag)
        os.makedirs(r)
        git(r, "init", "-q"); git(r, "config", "user.email", "t@t"); git(r, "config", "user.name", "t"); git(r, "config", "core.autocrlf", "false")
        return r

    def tcommit(r, files, msg, parent=None):
        if parent:
            git(r, "checkout", "-q", "-f", parent)
        for p, c in files.items():
            os.makedirs(os.path.dirname(os.path.join(r, p)) or r, exist_ok=True)
            open(os.path.join(r, p), "w", newline="\n").write(c)
        git(r, "add", "-A"); git(r, "commit", "-q", "-m", msg)
        return git(r, "rev-parse", "HEAD")

    def tstore(root, rev, key, idx, hit, mt=None):
        d_ = os.path.join(root, rev[:12] + "_" + key)
        os.makedirs(d_)
        json.dump(idx, open(os.path.join(d_, "idx.json"), "w"))
        json.dump({"version": 3, "window": "go", "rev": rev, "idx": "idx.json", "hit": hit}, open(os.path.join(d_, "cov.json"), "w"))
        if mt:
            os.utime(os.path.join(d_, "cov.json"), (mt, mt))
        return os.path.join(d_, "cov.json")

    BF = "void b_func(int *p)\n{\n\tp[0] = 1;\n\tp[1] = 2;\n\tp[2] = 3;\n}\n"
    AF = "void b_func(int *p);\nvoid a(int *p)\n{\n\t%s;\n}\n"
    tidx = {"sites": [[0x100, "b.c", "b_func", 3], [0x200, "a.c", "a", 4]], "lines": {"b.c": {"3": [0], "4": [0], "5": [0]}, "a.c": {"4": [1]}}}
    # repro_find: a newer NEW-side store of an off-branch commit (b_func ran there) must not become the BASE reference
    rp = toy("repro_find")
    t0 = tcommit(rp, {"a.c": AF % "p[9] = 0", "b.c": BF, "c.c": "int c = 1;\n"}, "r0")
    tn1 = tcommit(rp, {"a.c": AF % "b_func(p)"}, "throw-away: a() calls b_func", parent=t0)
    tbase = tcommit(rp, {"c.c": "int c = 2;\n"}, "base: unrelated TU change", parent=t0)
    tnew = tcommit(rp, {"b.c": BF.replace("\tp[1] = 2;\n", "")}, "new: delete a line of b_func", parent=tbase)
    root = os.path.join(tmp, "repro_find_store")
    s_r0 = tstore(root, t0, "k", tidx, [0x200], 1000)
    s_n1 = tstore(root, tn1, "k", tidx, [0x200, 0x100], 2000)
    rc, out, err = find(rp, "k", tbase, root)
    check_true("repro_find (audit 4): no store was measured on BASE (r0 and the throw-away are other revisions): nothing found", rc == 1 and out == "", err.strip()[:200])
    check("repro_find: the gate with the r0 store is not judged, never exit 0", gate(rp, tbase, tnew, s_r0), 5, "exactly the revision it stands for")
    check("repro_find: the gate with the newer throw-away store is not judged either", gate(rp, tbase, tnew, s_n1), 5, "exactly the revision it stands for")
    # repro_ancestor: BASE drops the call to b_func (a plain .c change), the reference still ran it
    ra = toy("repro_ancestor")
    q0 = tcommit(ra, {"a.c": AF % "b_func(p)", "b.c": BF}, "r0: a calls b_func")
    qbase = tcommit(ra, {"a.c": AF % "p[9] = 0"}, "base: a no longer calls b_func")
    qnew = tcommit(ra, {"b.c": BF.replace("\tp[1] = 2;\n", "")}, "new: delete a line of never-run b_func")
    qs = tstore(os.path.join(tmp, "repro_ancestor_store"), q0, "k", tidx, [0x100, 0x200])
    check("repro_ancestor (audit 4): reference on an ancestor where b_func ran, a plain .c changed since: not judged", gate(ra, qbase, qnew, qs), 5, "exactly the revision it stands for", "every changed line")
    qsb = tstore(os.path.join(tmp, "repro_ancestor_store_b"), qbase, "k", tidx, [0x200])   # measured on BASE: b_func never ran there
    check("repro_ancestor: the reference measured on BASE judges it (b_func never ran: not exercised)", gate(ra, qbase, qnew, qsb), 3, "NOT EXERCISED")

    # ---- fourth audit, finding 3: a changed line in a function SIGNATURE (header to the opening brace) is NOT PROVEN
    F0 = ("static int\nhelper(int a,\n       int b)\n{\n\tint r = a + b;\n\treturn r;\n}\n\nint caller(void)\n{\n\treturn helper(1, 2);\n}\n\n"
          "static void one(void) { helper(0, 0); }\n// trailing comment\n")
    G0 = "__attribute__((noinline))\nint g(int x)\n{\n\treturn x;\n}\n"
    C0 = "static int\nhelper(int a,\n       /* the second */\n       int b)\n{\n\treturn a + b;\n}\n"
    rngs = {(n, lo, hi, br) for n, lo, hi, br in cov_gate.func_ranges(F0)}
    check_true("func_ranges: header from the return type line to the brace, one-liner, body", rngs == {("helper", 1, 7, 4), ("caller", 9, 12, 10), ("one", 14, 14, 14)}, str(sorted(rngs)))
    check_true("in_signature: lines 1-4 yes, 5-6 no, 9-10 yes, 11 no, 14 yes", [ln for ln in range(1, 16) if cov_gate.in_signature(cov_gate.func_ranges(F0), ln)] == [1, 2, 3, 4, 9, 10, 14])
    sg = toy("sig")
    sbase = tcommit(sg, {"f.c": F0, "g.c": G0, "c.c": C0}, "sig base")

    def sig_idx(texts, dead=None):
        """every code line carries one block, every block ran: the best case for a changed line. dead: {path: [lines]} whose block never ran"""
        sites, lines, hit = [], {}, []
        for p, t in texts.items():
            for ln in sorted(cov_gate.code_lines(t)):
                sites.append([0x1000 + 4 * len(sites), p, "x", ln])
                lines.setdefault(p, {})[str(ln)] = [len(sites) - 1]
                if ln not in (dead or {}).get(p, ()):
                    hit.append(sites[-1][0])
        return {"sites": sites, "lines": lines}, hit

    sig_n = [0]

    def sig_case(name, change, rc, text, notext=None, newcov=True):
        files = {"f.c": F0, "g.c": G0, "c.c": C0}
        files.update(change)
        rev = tcommit(sg, change, name, parent=sbase)
        i0, h0 = sig_idx({"f.c": F0, "g.c": G0, "c.c": C0})
        i1, h1 = sig_idx(files)
        sig_n[0] += 1
        root_ = os.path.join(tmp, "sigstore_%d" % sig_n[0])
        shutil.rmtree(root_, ignore_errors=True)
        b = tstore(root_, sbase, "k", i0, h0)
        n = tstore(root_, rev, "k", i1, h1) if newcov else None
        got = gate(sg, sbase, rev, b, n)
        check(name, got, rc, text, notext)
        return got
    sig_case("sig control: a body line of a ran function (new side measured)", {"f.c": F0.replace("a + b;", "b + a;")}, 0, "every changed line with code ran")
    got = sig_case("sig: a parameter type on the name line", {"f.c": F0.replace("helper(int a,", "helper(long a,")}, 3, "signature change affects callers", "every changed line")
    check_true("  ... naming line 2", "function signature (signature change affects callers): 2" in got[1])
    sig_case("sig: the second parameter line", {"f.c": F0.replace("int b)", "int b, int c)")}, 3, "signature change affects callers")
    sig_case("sig: the return type on its own line (static dropped)", {"f.c": F0.replace("static int\n", "int\n")}, 3, "signature change affects callers")
    sig_case("sig: the return type on its own line, no --new-cov", {"f.c": F0.replace("static int\n", "long\n")}, 3, "signature change affects callers", newcov=False)
    sig_case("sig: an attribute line above the name", {"g.c": G0.replace("noinline", "always_inline")}, 3, "signature change affects callers")
    sig_case("sig: a one-line function (header and body share the line): conservative", {"f.c": F0.replace("helper(0, 0)", "helper(1, 1)")}, 3, "signature change affects callers")
    sig_case("sig: the caller's body is not a signature (control)", {"f.c": F0.replace("helper(1, 2)", "helper(2, 1)")}, 0, "every changed line with code ran")
    sig_case("sig: only a comment line inside a signature changed: nothing to prove", {"c.c": C0.replace("the second", "the 2nd")}, 4, "no measurable code change")
    sig_case("sig: a comment edited after the signature", {"f.c": F0.replace("trailing comment", "tail")}, 4, "no measurable code change")

    # ---- fourth audit, finding 4: depbundle.sh drops a whole .d line for a toolchain path, losing repo files on the same line
    if BASH:
        dtmp = os.path.join(tmp, "depb")
        os.makedirs(dtmp)
        brt = os.path.join(dtmp, "build").replace("\\", "/")
        dtext = ("obj/a.o: src/a.c C:/devkitPro/libogc/include/ogc/gx.h deps/opengx/utils.h \\\n"
                 " C:/devkitPro/devkitPPC/powerpc-eabi/include/stdio.h src/b.h /opt/devkitpro/x.h \\\n"
                 " src/c.h\n\nsrc/b.h:\n\nC:/devkitPro/libogc/include/ogc/gx.h:\n")
        bundle = os.path.join(dtmp, "bundle.txt").replace("\\", "/")
        dbs = os.path.join(HERE, "depbundle.sh").replace("\\", "/")
        os.makedirs(os.path.join(brt, "obj"))
        open(os.path.join(brt, "obj", "a.d"), "w", newline="\n").write(dtext)
        r = subprocess.run([BASH, dbs, brt, bundle], capture_output=True, text=True)
        mirror = None
        if r.returncode and "no build root " in r.stderr:   # a path with a space builds in a /tmp mirror (build.sh): make that one
            root_sh = r.stderr.split("no build root ", 1)[1].split()[0]
            mk = subprocess.run([BASH, "-c", 'mkdir -p "%s/obj" && cygpath -w "%s"' % (root_sh, root_sh)], capture_output=True, text=True)
            mirror = mk.stdout.strip()
            open(os.path.join(mirror, "obj", "a.d"), "w", newline="\n").write(dtext)
            r = subprocess.run([BASH, dbs, brt, bundle], capture_output=True, text=True)
        try:
            check_true("depbundle.sh runs on a fake build root", r.returncode == 0, (r.stdout + r.stderr).strip()[:200])
        finally:
            if mirror:
                shutil.rmtree(mirror, ignore_errors=True)
        brt = (r.stdout.split(" from ")[-1].strip() if r.returncode == 0 else brt)   # the root the bundle names in its #ROOT line
        btxt = open(bundle).read() if r.returncode == 0 else ""
        check_true("depbundle keeps a line that holds a toolchain path next to repo files (deps/opengx/utils.h, src/b.h)",
                   "deps/opengx/utils.h" in btxt and "src/b.h" in btxt and "src/c.h" in btxt, btxt[-300:])
        check_true("depbundle still drops the whole phony lines", "src/b.h:" not in btxt and "gx.h:" not in btxt)
        outj = os.path.join(dtmp, "deps.json")
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "depset.py"), "parse", bundle, outj], capture_output=True, text=True)
        allf = set(json.load(open(outj))["all"]) if r.returncode == 0 else set()
        check_true("depset.parse of that bundle: every repo file, no toolchain path", {"src/a.c", "deps/opengx/utils.h", "src/b.h", "src/c.h"} <= allf
                   and not any("devkitPro" in f or f.startswith("/opt") for f in allf), str(sorted(allf)))
        # the unfiltered parse (the .d text as gcc wrote it) gives the same set
        raw = os.path.join(dtmp, "raw.txt")
        open(raw, "w").write("#ROOT %s\n#D obj/a.d\n%s" % (brt, dtext))
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "depset.py"), "parse", raw, os.path.join(dtmp, "raw.json")], capture_output=True, text=True)
        check_true("the bundle's dependency set equals an unfiltered parse of the same .d text",
                   r.returncode == 0 and set(json.load(open(os.path.join(dtmp, "raw.json")))["all"]) == allf)
    else:
        check_true("depbundle test needs bash", False, "no Git bash found")

    # ---- fifth audit, findings 1-5: the comment-stripped diff, functions added or removed, shared deps headers, the scanner, host-only files
    tc_n = [0]

    def tcase(name, old, new, rc, text, notext=None, newcov=True, dead_old=None, dead_new=None, new_idx=None, deps=None):
        """A fresh toy repo: BASE holds the files `old`, NEW the same plus the files `new` (path -> text). Every code line of every
        .c/.cpp/.h file carries one block that ran, except the lines in dead_old / dead_new ({path: [lines]}: their block never ran);
        new_idx = (index, hit) replaces the new side's. deps: the build_deps of both references. Returns (repo, BASE, NEW, result)."""
        if skipped():
            return None
        tc_n[0] += 1
        r = toy("tc%d" % tc_n[0])
        b_rev = tcommit(r, old, "base")
        n_rev = tcommit(r, new, "new")
        allnew = dict(old)
        allnew.update(new)
        src_ = lambda fs: {p: t for p, t in fs.items() if p.endswith((".c", ".cpp", ".h"))}
        root_ = os.path.join(tmp, "tcstore_%d" % tc_n[0])
        i0, h0 = sig_idx(src_(old), dead_old)
        b = tstore(root_, b_rev, "k", i0, h0)
        n = None
        if newcov:
            i1, h1 = new_idx or sig_idx(src_(allnew), dead_new)
            n = tstore(root_, n_rev, "k", i1, h1)
        if deps:
            for p in (b, n):
                if p:
                    j = json.load(open(p))
                    j["build_deps"] = deps
                    json.dump(j, open(p, "w"))
        got = gate(r, b_rev, n_rev, b, n)
        check(name, got, rc, text, notext)
        return r, b_rev, n_rev, got

    # finding 1: a moved comment delimiter turns unchanged lines into code (or code into comment); a comment edit is no change
    CM0 = "int g, h;\nvoid f(int rare)\n{\n\tg = 1;\n\th = 0;\n\t/* disabled:\n\tif (rare) g = 99;\n\t*/\n}\n"
    CM1 = "int g, h;\nvoid f(int rare)\n{\n\tg = 1;\n\t// disabled:\n\tif (rare) g = 99;\n\n}\n"
    tcase("comment repro A (audit 5): a line uncommented, no --new-cov", {"foo.c": CM0}, {"foo.c": CM1}, 3, "not measured", newcov=False)
    cm_idx = ({"sites": [[0x100, "foo.c", "f", 4], [0x200, "foo.c", "f", 6]], "lines": {"foo.c": {"2": [0], "4": [0], "6": [0, 1], "8": [0]}}}, [0x100])
    tcase("comment repro B: the uncommented line is carried by a block that never ran", {"foo.c": CM0}, {"foo.c": CM1}, 3, "PARTLY", new_idx=cm_idx)
    CM2 = "int g, h;\nvoid f(int rare)\n{\n\tg = 1;\n\t/* disabled:\n\tif (rare) g = 99;\n\t*/\n}\n"   # CM1 with line 6 commented out
    tcase("comment reverse: code turned into comment, the old line ran (a deletion)", {"foo.c": CM1}, {"foo.c": CM2}, 0, "every changed line with code ran")
    tcase("comment reverse: the old line never ran", {"foo.c": CM1}, {"foo.c": CM2}, 3, "NOT EXERCISED", dead_old={"foo.c": [6]})
    tcase("comment control: the text of a comment edited", {"foo.c": CM1}, {"foo.c": CM1.replace("// disabled:", "// off:")}, 4, "no measurable code change")
    tcase("comment control: a trailing comment appended to a code line", {"foo.c": CM1}, {"foo.c": CM1.replace("g = 1;", "g = 1; /* one */")}, 4, "no measurable code change")
    tcase("comment control: a line re-indented", {"foo.c": CM1}, {"foo.c": CM1.replace("\tg = 1;", "        g = 1;")}, 4, "no measurable code change")

    # finding 3: a function added or removed is no signature change; a kept function with a changed header is
    NF0 = "int g;\nvoid f(void)\n{\n\tg = 1;\n}\n"
    NF1 = "int g;\nstatic void h(void)\n{\n\tg = 1;\n}\nvoid f(void)\n{\n\th();\n}\n"   # f's body extracted into h
    tcase("newfunc repro (audit 5): an extracted helper, every line ran on the new side", {"foo.c": NF0}, {"foo.c": NF1}, 0, "every changed line with code ran")
    tcase("newfunc: the same without --new-cov", {"foo.c": NF0}, {"foo.c": NF1}, 3, "not measured", newcov=False)
    tcase("newfunc: the helper's lines never ran", {"foo.c": NF0}, {"foo.c": NF1}, 3, "NOT EXERCISED", dead_new={"foo.c": [2, 3, 4, 5]})
    PT0 = "int g;\nvoid f(int a)\n{\n\tg = a;\n}\n"
    PT1 = "int g;\nstatic void h(int a)\n{\n\tg = a;\n}\nvoid f(long a)\n{\n\th(a);\n}\n"
    tcase("newfunc: the kept function's parameter type changed next to a helper", {"foo.c": PT0}, {"foo.c": PT1}, 3, "signature change affects callers")
    IN0 = NF1
    tcase("removed function (inlined), every line ran", {"foo.c": IN0}, {"foo.c": NF0}, 0, "every changed line with code ran")
    tcase("removed function: its lines never ran", {"foo.c": IN0}, {"foo.c": NF0}, 3, "NOT EXERCISED", dead_old={"foo.c": [2, 3, 4, 5]})
    SW0 = "int g;\nvoid a(void)\n{\n\tg = 1;\n}\nvoid b(void)\n{\n\tg = 2;\n}\n"
    SW1 = "int g;\nvoid b(void)\n{\n\tg = 2;\n}\nvoid a(void)\n{\n\tg = 1;\n}\n"
    tcase("two functions swapped (headers equal): no signature change", {"foo.c": SW0}, {"foo.c": SW1}, 0, "every changed line with code ran", "signature change affects callers")

    # finding 2: a deps/ header that instrumented and uninstrumented objects both include
    dsh = os.path.join(tmp, "shared_bundle.txt")
    open(dsh, "w", newline="\n").write("#ROOT C:/b\n#D build/debug/a.d\nGamecube/build_debug/a.o: C:/b/Gamecube/a.c C:/b/deps/lightrec/lightrec.h\n"
                                       "#D deps/lightrec/obj/l.d\ndeps/lightrec/obj/l.o: C:/b/deps/lightrec/l.c C:/b/deps/lightrec/lightrec.h\n")
    dp = cov_gate.depset.parse(dsh)
    check_true("depset.parse: a deps/ header shared by instrumented and uninstrumented objects is in uninst, the rest of deps/ is not",
               dp["uninst"] == ["deps/lightrec/lightrec.h"] and "deps/lightrec/l.c" in dp["all"], str(dp["uninst"]))
    LH0 = {"deps/lightrec/lightrec.h": "int lr_x;\n", "a.c": "int a;\n"}
    tcase("shared header control: no build_deps entry, the changed line ran", LH0, {"deps/lightrec/lightrec.h": "int lr_y;\n"}, 0, "every changed line with code ran")
    tcase("shared header with a build_deps uninst entry: NOT PROVEN", LH0, {"deps/lightrec/lightrec.h": "int lr_y;\n"}, 3,
          "included by code without coverage instrumentation: deps/lightrec/lightrec.h",
          deps={"all": ["deps/lightrec/lightrec.h"], "uninst": ["deps/lightrec/lightrec.h"]})

    # sixth audit, finding 2: host-side code (HOST_SIDE): never PROVEN by coverage, however the reference ran it
    HS = "host-side code: the record cannot see its effect"
    H0 = "int g;\nvoid f(void)\n{\n\tg = 1;\n\tg = 2;\n}\n"
    H1 = H0.replace("g = 2;", "g = 3;")
    tcase("host-side control: the same change in an ordinary file, every line ran: PROVEN", {"foo.c": H0}, {"foo.c": H1}, 0, "every changed line with code ran", HS)
    tcase("host-side (audit 6): a ran line changed in framecap_wait.c (host clock): NOT PROVEN", {"src/wii/framecap_wait.c": H0}, {"src/wii/framecap_wait.c": H1}, 3, HS)
    tcase("  ... without --new-cov too", {"src/wii/framecap_wait.c": H0}, {"src/wii/framecap_wait.c": H1}, 3, HS, newcov=False)
    tcase("  ... a line only deleted (old side)", {"src/wii/hb_probe.c": H0}, {"src/wii/hb_probe.c": H0.replace("\tg = 2;\n", "")}, 3, HS)
    tcase("  ... a line only added (new side)", {"src/wii/perf_prof.c": H1.replace("\tg = 3;\n", "")}, {"src/wii/perf_prof.c": H1}, 3, HS)
    tcase("  ... a file in a host folder (deps/hbc_agent/)", {"deps/hbc_agent/sdk/a.c": H0}, {"deps/hbc_agent/sdk/a.c": H1}, 3, HS)
    tcase("  ... a comment-only edit of a host-side file is still no change", {"src/wii/framecap_wait.c": H0}, {"src/wii/framecap_wait.c": H0.replace("g = 1;", "g = 1; /* x */")}, 4, "no measurable code change")
    HF0 = "int g;\nvoid other(void)\n{\n\tg = 1;\n\tg = 2;\n}\nvoid cdrNetDefer(void)\n{\n\tg = 4;\n\tg = 5;\n}\n"
    tcase("host-side function: a change in cdrNetDefer of cdrom.c: NOT PROVEN", {"src/core/cdrom.c": HF0}, {"src/core/cdrom.c": HF0.replace("g = 5;", "g = 6;")}, 3, HS)
    tcase("  ... control: the same change in another function of cdrom.c: PROVEN", {"src/core/cdrom.c": HF0}, {"src/core/cdrom.c": HF0.replace("g = 2;", "g = 3;")}, 0, "every changed line with code ran", HS)
    tcase("  ... the same function name in another file is no member", {"other.c": HF0}, {"other.c": HF0.replace("g = 5;", "g = 6;")}, 0, "every changed line with code ran", HS)
    tcase("  ... both functions changed: the host one is reported", {"src/core/cdrom.c": HF0}, {"src/core/cdrom.c": HF0.replace("g = 5;", "g = 6;").replace("g = 2;", "g = 3;")}, 3, HS)
    # the list stays true to the tree: every member exists, every named function exists in its file
    hs_bad = []
    for p, fns in cov_gate.HOST_SIDE.items():
        fp = os.path.join(ROOT, p)
        if p.endswith("/"):
            if not os.path.isdir(fp):
                hs_bad.append(p)
        elif not os.path.isfile(fp):
            hs_bad.append(p)
        elif fns:
            have = {r[0] for r in cov_gate.func_ranges(open(fp, encoding="latin-1").read())}
            hs_bad += ["%s:%s" % (p, f) for f in fns if f not in have]
    check_true("HOST_SIDE: every listed file, folder and function exists in this tree (update the list when one is renamed)", not hs_bad, str(hs_bad))

    # VSG5 audit: code that runs AFTER the record (AFTER_RECORD): the picture/audio were recorded before it, so an identical A/B says nothing
    AR = "runs after the record"
    tcase("after-record control: an ordinary file, every line ran: PROVEN", {"foo.c": H0}, {"foo.c": H1}, 0, "every changed line with code ran", AR)
    tcase("after-record: a ran line changed in vi_encoder.c (whole file: I2C writes): NOT PROVEN", {"src/wii/vi_encoder.c": H0}, {"src/wii/vi_encoder.c": H1}, 3, AR)
    tcase("  ... without --new-cov too", {"src/wii/vi_encoder.c": H0}, {"src/wii/vi_encoder.c": H1}, 3, AR, newcov=False)
    tcase("  ... a line only deleted (old side)", {"src/wii/vi_encoder.c": H0}, {"src/wii/vi_encoder.c": H0.replace("\tg = 2;\n", "")}, 3, AR)
    tcase("  ... a line only added (new side)", {"src/wii/vi_encoder.c": H1.replace("\tg = 3;\n", "")}, {"src/wii/vi_encoder.c": H1}, 3, AR)
    tcase("  ... a comment-only edit is still no change", {"src/wii/vi_encoder.c": H0}, {"src/wii/vi_encoder.c": H0.replace("g = 1;", "g = 1; /* x */")}, 4, "no measurable code change")
    tcase("after-record: a file in the menu folder (src/ui/menu/)", {"src/ui/menu/MainFrame.cpp": H0}, {"src/ui/menu/MainFrame.cpp": H1}, 3, AR)
    tcase("after-record: libgui/Gui.cpp (the menu's frame loop and fade)", {"src/ui/libgui/Gui.cpp": H0}, {"src/ui/libgui/Gui.cpp": H1}, 3, AR)
    AF0 = "int g;\nvoid other(void)\n{\n\tg = 1;\n\tg = 2;\n}\nvoid FUNC(void)\n{\n\tg = 4;\n\tg = 5;\n}\n"
    for path, fn in (("src/plugins/gpu/soft/drawGX.c", "gc_vout_vsync"), ("src/plugins/gpu/soft/drawGX.c", "gx_vout_mode_changed"), ("src/plugins/gpu/soft/drawGX.c", "gc_vout_disabled"),
                     ("src/plugins/gpu/soft/drawGX.c", "gx_vout_wait_idle"), ("src/plugins/gpu/soft/drawGX.c", "gx_vout_busy"), ("src/plugins/dfsound/sdl.c", "SOUND_FillAudio"),
                     ("src/plugins/dfsound/cube.c", "cube_callback"), ("src/ui/libgui/GraphicsGX.cpp", "swapBuffers"),
                     # audit 8, B1: output setup that runs in every chain
                     ("src/plugins/gpu/soft/drawGX.c", "gc_vout_open"), ("src/plugins/gpu/soft/drawGX.c", "gx_vout_open"),
                     # audit 9: the copy-done IRQ rotation runs in gate builds but is not in the record
                     ("src/plugins/gpu/soft/drawGX.c", "gc_vout_copydone"), ("src/plugins/gpu/soft/drawGX.c", "gx_vout_copydone"),
                     ("src/ui/libgui/GraphicsGX.cpp", "switchToTVMode"),
                     ("src/plugins/dfsound/sdl.c", "sdl_init"), ("src/plugins/dfsound/sdl.c", "sdl_finish"), ("src/plugins/dfsound/sdl.c", "InitSDL"), ("src/plugins/dfsound/sdl.c", "DestroySDL"),
                     ("src/plugins/dfsound/cube.c", "cube_init"), ("src/plugins/dfsound/cube.c", "cube_finish"), ("src/plugins/dfsound/cube.c", "pauseAudio"), ("src/plugins/dfsound/cube.c", "resumeAudio")):
        t0 = AF0.replace("FUNC", fn)
        tcase("after-record function: %s in %s: NOT PROVEN" % (fn, path), {path: t0}, {path: t0.replace("g = 5;", "g = 6;")}, 3, AR)
    tcase("  ... control: another function of the same file: PROVEN", {"src/plugins/gpu/soft/drawGX.c": AF0.replace("FUNC", "gc_vout_vsync")},
          {"src/plugins/gpu/soft/drawGX.c": AF0.replace("FUNC", "gc_vout_vsync").replace("g = 2;", "g = 3;")}, 0, "every changed line with code ran", AR)
    tcase("  ... the same function name in another file is no member", {"other.c": AF0.replace("FUNC", "gc_vout_vsync")},
          {"other.c": AF0.replace("FUNC", "gc_vout_vsync").replace("g = 5;", "g = 6;")}, 0, "every changed line with code ran", AR)
    tcase("  ... a host-side function of the same file keeps its own reason (drawGX.c timeGetTime)", {"src/plugins/gpu/soft/drawGX.c": AF0.replace("FUNC", "timeGetTime")},
          {"src/plugins/gpu/soft/drawGX.c": AF0.replace("FUNC", "timeGetTime").replace("g = 5;", "g = 6;")}, 3, HS)
    CT = "namespace menu {\nGraphics::Graphics(int r)\n\t: a(r)\n{\n\tg = 4;\n\tg = 5;\n}\n}\n"   # menu::Graphics::Graphics: func_ranges calls it "?"
    tcase("after-record (audit 8, B1): the body of menu::Graphics::Graphics (VIDEO_Configure): NOT PROVEN", {"src/ui/libgui/GraphicsGX.cpp": CT},
          {"src/ui/libgui/GraphicsGX.cpp": CT.replace("g = 5;", "g = 6;")}, 3, AR)
    # audit 8, B2: code that depends on a present in flight (gate builds present synchronously)
    PF0 = "int g;\nvoid f(void)\n{\n\tg = 1;\n\tg = 2;\n}\n"
    PFS = "depends on a present in flight"
    tcase("in-flight control: an ordinary change, every line ran: PROVEN", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "g = 3;")}, 0, "every changed line with code ran", PFS)
    for sym in ("gx_vout_busy", "gx_vout_wait_idle", "presentSubmitted", "gx_present_inflight", "gc_present_pending", "new_frame", "needFlipEGL",
                "lastPresentVbl", "pres_skipped"):
        tcase("in-flight symbol %s on a changed line (new side): NOT PROVEN" % sym, {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "g = %s;" % sym)}, 3, PFS)
    tcase("  ... a line that only mentions it is deleted (old side)", {"foo.c": PF0.replace("g = 2;", "if (presentSubmitted) g = 2;")}, {"foo.c": PF0}, 3, PFS)
    tcase("  ... without --new-cov too", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "g = !gx_vout_busy();")}, 3, PFS, newcov=False)
    tcase("  ... in a condition, as gpuPlugin.c:3196 has it", {"foo.c": PF0.replace("g = 2;", "if (g && g) g = 2;")}, {"foo.c": PF0.replace("g = 2;", "if (presentSubmitted && g) g = 2;")}, 3, PFS)
    tcase("  ... only in a comment: no change at all", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "g = 2; /* presentSubmitted */")}, 4, "no measurable code change")
    tcase("  ... a longer name that contains it is no member (control)", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "g = my_new_frame_x;")}, 0, "every changed line with code ran", PFS)
    # audit 9: the rule is per function. A changed line of a function whose body (either side) mentions the names is NOT PROVEN, whatever the line says
    PFM = PF0.replace("g = 1;", "g = presentSubmitted;")
    tcase("  ... an unrelated changed line in a function that mentions it (audit 9): NOT PROVEN", {"foo.c": PFM}, {"foo.c": PFM.replace("g = 2;", "g = 3;")}, 3, PFS)
    tcase("  ... the same, without --new-cov", {"foo.c": PFM}, {"foo.c": PFM.replace("g = 2;", "g = 3;")}, 3, PFS, newcov=False)
    tcase("  ... the mention only on the OLD side (new side has none): NOT PROVEN", {"foo.c": PFM}, {"foo.c": PF0.replace("g = 2;", "g = 3;")}, 3, PFS)
    tcase("  ... the mention only on the NEW side (old side has none): NOT PROVEN", {"foo.c": PF0}, {"foo.c": PFM.replace("g = 2;", "g = 3;")}, 3, PFS)
    PFT = PFM + "void h(void)\n{\n\tg = 7;\n\tg = 8;\n}\n"
    tcase("  ... control: another function of the same file that does not mention it: PROVEN", {"foo.c": PFT}, {"foo.c": PFT.replace("g = 8;", "g = 9;")}, 0,
          "every changed line with code ran", PFS)
    tcase("  ... control: a function with no such names, nothing changed near them: PROVEN", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "g = 3;")}, 0,
          "every changed line with code ran", PFS)
    PFR = PF0.replace("g = 1;", "int r =\n\t\tgx_vout_render(1);")   # the call is split from its assignment: the value is used
    tcase("  ... split assignment: `int r =` / `gx_vout_render(x);`, the call line changed: NOT PROVEN", {"foo.c": PFR}, {"foo.c": PFR.replace("render(1)", "render(2)")}, 3, PFS)
    tcase("  ... split assignment, an unrelated line of that function changed: NOT PROVEN", {"foo.c": PFR}, {"foo.c": PFR.replace("g = 2;", "g = 3;")}, 3, PFS)
    tcase("  ... after `return` / a condition split from the call: NOT PROVEN", {"foo.c": PF0.replace("g = 1;", "if (g &&\n\t\t\tgx_vout_render(1)) g = 1;")},
          {"foo.c": PF0.replace("g = 1;", "if (g &&\n\t\t\tgx_vout_render(1)) g = 1;").replace("g = 2;", "g = 3;")}, 3, PFS)
    tcase("  ... a bare call after another statement (value dropped) in a function: PROVEN (control)", {"foo.c": PF0.replace("g = 1;", "g = 1;\n\t\tgx_vout_render(1);")},
          {"foo.c": PF0.replace("g = 1;", "g = 1;\n\t\tgx_vout_render(1);").replace("g = 2;", "g = 3;")}, 0, "every changed line with code ran", PFS)
    for what, line in (("assigns the return value", "g = gx_vout_render(1);"), ("returns it", "return gx_vout_render(1);"),
                       ("tests it", "if (gx_vout_render(1)) g = 2;"), ("tests it through a macro name (gx_vout_render_t)", "g = gx_vout_render_t(1);")):
        tcase("gx_vout_render %s: NOT PROVEN" % what, {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", line)}, 3, PFS)
    tcase("  ... a bare call that drops the value: PROVEN (control)", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "gx_vout_render(1);")}, 0, "every changed line with code ran", PFS)
    tcase("  ... a bare call in braces: PROVEN (control)", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "{ gx_vout_render(1); }")}, 0, "every changed line with code ran", PFS)
    ar_bad = []
    for p, fns in cov_gate.AFTER_RECORD.items():
        fp = os.path.join(ROOT, p)
        if p.endswith("/"):
            if not os.path.isdir(fp):
                ar_bad.append(p)
        elif not os.path.isfile(fp):
            ar_bad.append(p)
        elif fns:
            have = {r[0] for r in cov_gate.func_ranges(open(fp, encoding="latin-1").read())}
            ar_bad += ["%s:%s" % (p, f) for f in fns if f not in have]
    check_true("AFTER_RECORD: every listed file, folder and function exists in this tree (update the list when one is renamed)", not ar_bad, str(ar_bad))
    check_true("AFTER_RECORD: no member is also a whole-file HOST_SIDE one (it would never be reported)", not [p for p, f in cov_gate.AFTER_RECORD.items() if f is None and cov_gate.HOST_SIDE.get(p, 0) is None])

    # audit 10: code that gate builds bypass (BYPASSED, BYPASS_RE): the feed is lossless and the rate control pinned, so what a full ring or the queue depth does is not in the record
    BP = "bypassed in gate builds: the feed is lossless and the ratio pinned"
    BP0 = "int g;\nvoid other(void)\n{\n\tg = 1;\n\tg = 2;\n}\nvoid FUNC(void)\n{\n\tg = 4;\n\tg = 5;\n}\n"
    tcase("bypass control: an ordinary file, every line ran: PROVEN", {"foo.c": H0}, {"foo.c": H1}, 0, "every changed line with code ran", BP)
    tcase("bypass: a ran line changed in ratectl.c (whole file: pinned in gate builds): NOT PROVEN", {"src/plugins/dfsound/ratectl.c": H0}, {"src/plugins/dfsound/ratectl.c": H1}, 3, BP)
    tcase("  ... without --new-cov too", {"src/plugins/dfsound/ratectl.c": H0}, {"src/plugins/dfsound/ratectl.c": H1}, 3, BP, newcov=False)
    tcase("  ... a line only deleted (old side)", {"src/plugins/dfsound/ratectl.c": H0}, {"src/plugins/dfsound/ratectl.c": H0.replace("\tg = 2;\n", "")}, 3, BP)
    tcase("  ... a line only added (new side)", {"src/plugins/dfsound/ratectl.c": H1.replace("\tg = 3;\n", "")}, {"src/plugins/dfsound/ratectl.c": H1}, 3, BP)
    for path, fn in (("src/plugins/dfsound/sdl.c", "sdl_busy"), ("src/plugins/dfsound/cube.c", "cube_busy")):
        t0 = BP0.replace("FUNC", fn)
        tcase("bypass function: %s in %s: NOT PROVEN" % (fn, path), {path: t0}, {path: t0.replace("g = 5;", "g = 6;")}, 3, BP)
        tcase("  ... control: another function of %s: PROVEN" % path, {path: t0}, {path: t0.replace("g = 2;", "g = 3;")}, 0, "every changed line with code ran", BP)
    tcase("  ... the same function name in another file is no member", {"other.c": BP0.replace("FUNC", "sdl_busy")},
          {"other.c": BP0.replace("FUNC", "sdl_busy").replace("g = 5;", "g = 6;")}, 0, "every changed line with code ran", BP)
    for sym in ("g = out_drop;", "perf_drop_note();", "if (perf_feed_stall(&g)) g = 2;", "if (g == iReadPos) g = 2;", "g = cube_queued();", "g = CUBE_BUFFERS;",
                "g = ratectl_update(&g, 1, 2);", "g = tempo_pull;", "g = ppm * 2;", "resample_set_ppm(g);", "g = voice_rate;", "AESND_SetVoiceFrequency(g, 2);", "g = spu_pulls;", "g = out_current->busy();", "g = out_current->busy ();"):
        tcase("bypass line `%s` on a changed line: NOT PROVEN" % sym, {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", sym)}, 3, BP)
    tcase("  ... a line that only mentions it is deleted (old side)", {"foo.c": PF0.replace("g = 2;", "if (g == iReadPos) g = 2;")}, {"foo.c": PF0}, 3, BP)
    tcase("  ... without --new-cov too", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "g = cube_queued();")}, 3, BP, newcov=False)
    tcase("  ... only in a comment: no change at all", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "g = 2; /* iReadPos */")}, 4, "no measurable code change")
    tcase("  ... a longer name that contains it is no member (control)", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "g = my_iReadPos_x;")}, 0, "every changed line with code ran", BP)
    tcase("  ... `busy` as a plain name is no member (gx_vout_busy has its own rule; this is a control)", {"foo.c": PF0}, {"foo.c": PF0.replace("g = 2;", "g = busy;")}, 0, "every changed line with code ran", BP)
    # the rule is per LINE: the store and its hash in sdl_feed ARE in the record, so a changed line next to the ring-full test stays provable
    SF0 = "int g;\nvoid sdl_feed(void)\n{\n\tg = 1;\n\tif (g == iReadPos) g = 4;\n\tg = 2;\n}\n"
    tcase("bypass is per line: a recorded line of sdl_feed changed, the ring-full test untouched: PROVEN", {"src/plugins/dfsound/sdl.c": SF0},
          {"src/plugins/dfsound/sdl.c": SF0.replace("g = 2;", "g = 3;")}, 0, "every changed line with code ran", BP)
    tcase("  ... the ring-full test itself changed: NOT PROVEN", {"src/plugins/dfsound/sdl.c": SF0}, {"src/plugins/dfsound/sdl.c": SF0.replace("g == iReadPos", "g != iReadPos")}, 3, BP)
    # the ppm lines of cube_feed (the rate path: audit 10's own audit): per line, the recorded store next to them stays provable
    CF0 = "int g;\nvoid cube_feed(void)\n{\n\tg = 1;\n\tg = 2;\n\tg = 4;\n}\n"
    tcase("bypass is per line: a ppm line of cube_feed changed (the rate nudge): NOT PROVEN", {"src/plugins/dfsound/cube.c": CF0}, {"src/plugins/dfsound/cube.c": CF0.replace("g = 4;", "g = ppm * 2;")}, 3, BP)
    tcase("  ... the hz line of cube_feed (voice frequency from ppm)", {"src/plugins/dfsound/cube.c": CF0}, {"src/plugins/dfsound/cube.c": CF0.replace("g = 4;", "g = (1000000 + ppm) / 1000000;")}, 3, BP)
    tcase("  ... the recorded store next to it changed: PROVEN", {"src/plugins/dfsound/cube.c": CF0}, {"src/plugins/dfsound/cube.c": CF0.replace("g = 2;", "g = 3;")}, 0, "every changed line with code ran", BP)
    # issue #8: host tests (tests/menu_engine/run.sh and the tests/ files it names) are host-side code, out of the judgment
    section("host_tests")
    RUNNER = ('here=$(cd "$(dirname "$0")" && pwd)\nroot=$(cd "$here/../.." && pwd)\n'
              'cc -o "$d/x" "$root/tests/x_test.c" && "$d/x" "$root/tests/x_golden.txt"\n')
    HT = {"tests/menu_engine/run.sh": RUNNER, "tests/x_test.c": "int main(void)\n{\n\treturn 0;\n}\n", "tests/x_golden.txt": "1 2 3\n"}
    HF0 = "int g;\nvoid f(void)\n{\n\tg = 1;\n}\n"
    HF1 = HF0.replace("g = 1;", "g = 2;")
    HL = "host-side code (host tests"
    hostline = lambda t: next((l for l in t[3][1].splitlines() if l.startswith(HL)), "") if t else ""
    t = tcase("issue #8: ran line + a host test, its golden file and run.sh: PROVEN", {"foo.c": HF0}, dict(HT, **{"foo.c": HF1}), 0, HL, "OUTSIDE")
    check_true("  ... and all three are listed as host tests", "3 file(s): tests/menu_engine/run.sh, tests/x_golden.txt, tests/x_test.c" in hostline(t), hostline(t))
    tcase("issue #8: host tests alone: nothing to judge", {"foo.c": HF0}, HT, 4, HL, "NOT PROVEN")
    t = tcase("issue #8: a host test that DOL code #includes is judged (its lines ran here)", {"foo.c": HF0},
              dict(HT, **{"foo.c": '#include "tests/x_test.c"\n' + HF1}), 0, "EXERCISED     tests/x_test.c", "OUTSIDE")
    check_true("  ... and it is not listed as a host test (its golden file is)", "x_test.c" not in hostline(t) and "x_golden.txt" in hostline(t), hostline(t))
    CMT = "/* tests/x_test.c checks this */\n"
    t = tcase("issue #8: a host test named only in a comment of DOL code stays one", {"foo.c": CMT + HF0}, dict(HT, **{"foo.c": CMT + HF1}), 0, HL, "OUTSIDE")
    check_true("  ... and it is listed", "x_test.c" in hostline(t), hostline(t))
    t = tcase("issue #8: a Makefile wildcard over tests/ keeps every tests/ file in the judgment", {"foo.c": HF0, "Makefile": "SRC += $(wildcard tests/*.c)\n"},
              dict(HT, **{"foo.c": HF1}), 3, "OUTSIDE the method")
    check_true("  ... and none is listed as a host test", not hostline(t), hostline(t))
    tcase("issue #8: deps/z/Makefile's `-C tests/regression` is its own tests/ folder: host tests stay out",
          {"foo.c": HF0, "deps/z/Makefile": "check:\n\t$(MAKE) -C tests/regression test\n"}, dict(HT, **{"foo.c": HF1}), 0, HL, "OUTSIDE")
    tcase("issue #8: a tests/ file the runner does not name is judged as before", {"foo.c": HF0}, {"foo.c": HF1, "tests/y.c": "int y;\n"}, 0, "tests/y.c", HL)
    section(None)
    section("a12resample")
    # audit 12: ALL of src/plugins/dfsound/resample.c is bypassed (audits 10, 11 and 12 each found another line that consumes the pinned ratio: the ppm math, `step`/`st`, the
    # output bound `n < max_out`, the chunk size). A gate build runs the resampler at the nominal ratio only; its real check is tests/resample_test.c.
    RS0 = ("static unsigned int phase, step;\nint run(int in_frames, unsigned int st, int max_out)\n{\n\tint n = 0;\n\tphase += st;\n\twhile (n < max_out)\n\t\tn++;\n"
           "\treturn n;\n}\nvoid feed(void)\n{\n\tunsigned int st;\n\tint chunk = 512;\n\tst = step;\n\trun(chunk, st, 576);\n}\n"
           "void resample_set_ppm(int ppm)\n{\n\tstep = 1000000 + ppm;\n}\n")
    RP = "src/plugins/dfsound/resample.c"
    RN = "tests/resample_test.c"
    BPR = BP + " (rate-dependent code: an identical A/B cannot prove it, its check is " + RN + "; "   # the reason with the note, in the report line
    for what, a_, b_ in (("`phase += st` -> `phase += SINC` (rate control gone in release, the gate record the same)", "phase += st;", "phase += SINC;"),
                         ("the output bound `n < max_out` -> `n < 560` (audit 12)", "n < max_out", "n < 560"),
                         ("the chunk size hard-coded to 527 (audit 12)", "chunk = 512;", "chunk = 527;"),
                         ("`st = step;` -> `st = SINC;`", "st = step;", "st = SINC;"),
                         ("the call that passes st on", "run(chunk, st, 576);", "run(chunk, SINC, 576);"),
                         ("the ppm math of resample_set_ppm (audit 10's probe)", "1000000 + ppm", "1000000 + 2 * ppm"),
                         ("a refactor that touches no rate name (`n++` -> `n += 1`)", "n++;", "n += 1;"),
                         ("a line of a function that has no rate name at all (`return n;` -> `return n + 0;`)", "return n;", "return n + 0;")):
        tcase("bypass whole file: resample.c, %s: NOT PROVEN, the real check is named" % what, {RP: RS0}, {RP: RS0.replace(a_, b_)}, 3, BPR)
    tcase("  ... a line deleted (old side)", {RP: RS0}, {RP: RS0.replace("\tphase += st;\n", "")}, 3, BPR)
    tcase("  ... a line added (new side)", {RP: RS0.replace("\tphase += st;\n", "")}, {RP: RS0}, 3, BPR)
    tcase("  ... without --new-cov too", {RP: RS0}, {RP: RS0.replace("n < max_out", "n < 560")}, 3, BPR, newcov=False)
    tcase("  ... control: a line in another dfsound file stays PROVEN when it ran", {"src/plugins/dfsound/spu_x.c": RS0}, {"src/plugins/dfsound/spu_x.c": RS0.replace("n++;", "n += 1;")}, 0, "every changed line with code ran", BP)
    tcase("  ... control: the same lines in a file of another folder are no member", {"foo/resample.c": RS0}, {"foo/resample.c": RS0.replace("n < max_out", "n < 560")}, 0, "every changed line with code ran", BP)
    rs_src = open(os.path.join(ROOT, RP), encoding="latin-1").read()
    check_true("BYPASSED: src/plugins/dfsound/resample.c is listed as a whole file, with a note that names its real check",
               cov_gate.BYPASSED.get(RP, 0) is None and RN in cov_gate.BYPASS_NOTE.get(RP, ""))
    check_true("BYPASS_NOTE: the real check exists and includes resample.c (and the mutants run.sh feeds it are still in the file)",
               os.path.isfile(os.path.join(ROOT, RN)) and "RESAMPLE_SRC" in open(os.path.join(ROOT, RN), encoding="latin-1").read()
               and all(x in rs_src for x in ("n < max_out", "int chunk = frames > CHUNK_IN ? CHUNK_IN : frames;", "phase += st;", "st = step;")))
    section(None)
    br_bad = []
    for p, fns in cov_gate.BYPASSED.items():
        fp = os.path.join(ROOT, p)
        if not os.path.isfile(fp):
            br_bad.append(p)
        elif fns:
            have = {r[0] for r in cov_gate.func_ranges(open(fp, encoding="latin-1").read())}
            br_bad += ["%s:%s" % (p, f) for f in fns if f not in have]
    check_true("BYPASSED: every listed file and function exists in this tree (update the list when one is renamed)", not br_bad, str(br_bad))
    srcs = "".join(open(os.path.join(ROOT, p), encoding="latin-1").read() for p in ("src/plugins/dfsound/sdl.c", "src/plugins/dfsound/cube.c", "src/plugins/dfsound/dfspu.c", "src/plugins/dfsound/ratectl.c", "src/plugins/dfsound/resample.c", "src/wii/perf_prof.h"))
    names = [n for n in re.findall(r"[A-Za-z_]\w*", cov_gate.BYPASS_RE.pattern.replace("->busy", "").replace("\\b", "")) if n not in ("s", "tempo_pull")]   # tempo_pull: only in bases from ed5a9831 to 711588dc
    check_true("BYPASS_RE: every name it lists appears in the audio sources (update it when one is renamed)", all(n in srcs for n in names), str([n for n in names if n not in srcs]))
    check_true("BYPASS_RE: the `->busy(` form is used by DF_SPUasync", "out_current->busy()" in srcs)
    rd = lambda p: open(os.path.join(ROOT, p)).read()
    AESND_PAT = r"\bAESND_SetVoiceFrequency\b(?!\s*\(\s*\w+\s*,\s*voice_rate\s*\))"   # any use but the init call `(voice, voice_rate)`

    section("a12wiring")
    # audit 11, hardened by audit 12: EVERY mention of a rate-path name is inside the first branch of an `#if !PERF_PROF_GATE` (no #else/#elif of that #if before it)
    def gate_sites(text, call):
        """[(line, guarded)] for each logical line of code (comments removed, a backslash continuation joined) that matches the regex `call`, or
        names a macro that stands for it (`#define ALIAS ... call`, followed to a fixed point); guarded: inside the first branch of an
        `#if !PERF_PROF_GATE` (alone on its line: `|| X` would not make it a guard), however deep other #if's nest inside it.
        `call` is a TOKEN pattern (`\\bname\\b`), not `name(`: a call with a space (`name (x)`), split over two lines (`name` and `(x)`), and a
        mention that is no call (`p = name;`, a pointer taken) are all sites. What it cannot see: a pointer or macro that is copied inside the guard
        and used outside (`f = name;` inside, `f(x)` outside), a name built by token pasting, a call through a wrapper function defined elsewhere:
        the BYPASS_RE backstop of cov_gate.py covers the lines changed (a changed line that names the function), not the wiring."""
        raw = cov_gate.code_view(text)
        lines, k = [], 0
        while k < len(raw):
            ln, t = k + 1, raw[k]
            while t.rstrip().endswith("\\") and k + 1 < len(raw):
                k += 1
                t = t.rstrip()[:-1] + " " + raw[k]
            lines.append((ln, t.strip()))
            k += 1
        pats = [call]
        grew = True
        while grew:
            grew = False
            for _, t in lines:
                d = re.match(r"#\s*define\s+(\w+)(?:\([^)]*\))?\s+(.*)$", t)
                if d and any(re.search(q, d.group(2)) for q in pats) and r"\b%s\b" % d.group(1) not in pats:
                    pats.append(r"\b%s\b" % d.group(1))
                    grew = True
        pat = "|".join("(?:%s)" % q for q in pats)
        stack, res = [], []    # one [is_guard, still in its first branch] per open #if
        for ln, t in lines:
            d = re.match(r"#\s*(\w+)", t)
            if d:
                kw = d.group(1)
                if kw in ("if", "ifdef", "ifndef"):
                    stack.append([bool(re.match(r"#\s*if\s+!\s*PERF_PROF_GATE$", t)), True])
                elif kw in ("else", "elif") and stack:
                    stack[-1][1] = False
                elif kw == "endif" and stack:
                    stack.pop()
                continue
            if re.search(pat, t):
                res.append((ln, any(g and first for g, first in stack)))
        return res
    VS = lambda body: "void f(void)\n{\n" + body + "}\n"
    C = "\tcall(1);\n"
    CP = r"\bcall\b"
    check_true("wiring check, control: a call in the first branch of `#if !PERF_PROF_GATE`", gate_sites(VS("#if !PERF_PROF_GATE\n" + C + "#endif\n"), CP) == [(4, True)])
    check_true("  ... with other #if's nested inside it", gate_sites(VS("#if !PERF_PROF_GATE\n#if X\n#else\n" + C + "#endif\n#endif\n"), CP) == [(6, True)])
    GD = lambda body: "#if !PERF_PROF_GATE\n" + body + "#endif\n"
    for what, body in (("no guard at all", C),
                       ("after the #else of the guard (the gate-build path)", "#if !PERF_PROF_GATE\n#else\n" + C + "#endif\n"),
                       ("after an #elif of the guard", "#if !PERF_PROF_GATE\n#elif X\n" + C + "#endif\n"),
                       ("after the #endif of the guard", "#if !PERF_PROF_GATE\n#endif\n" + C),
                       ("in the wrong branch (#if PERF_PROF_GATE)", "#if PERF_PROF_GATE\n" + C + "#endif\n"),
                       ("`#if !PERF_PROF_GATE || X` is no guard", "#if !PERF_PROF_GATE || X\n" + C + "#endif\n"),
                       ("a second call outside, the first one guarded", "#if !PERF_PROF_GATE\n" + C + "#endif\n" + C),
                       # audit 12, finding 4: the ways the old `call\(` regex was fooled
                       ("a space before the parenthesis, `call (2)`, unguarded", GD(C) + "\tcall (2);\n"),
                       ("a call split over two lines, `call` / `(2)`, unguarded", GD(C) + "\tcall\n\t\t(2);\n"),
                       ("a tab and a split, unguarded", GD(C) + "\tcall\t\n\t(2);\n"),
                       ("a pointer taken, `p = call;`, unguarded", GD(C) + "\tp = call;\n"),
                       ("a macro alias, `#define A call`, used outside", "#define A call\n" + GD(C) + "\tA(2);\n"),
                       ("an alias of an alias, used outside", "#define A call\n#define B A\n" + GD(C) + "\tB(2);\n"),
                       ("an alias with parameters, `#define A(x) call(x)`, used outside", "#define A(x) call(x)\n" + GD(C) + "\tA(2);\n"),
                       ("an alias on a continued #define line, used outside", "#define A \\\n\tcall\n" + GD(C) + "\tA(2);\n")):
        got = gate_sites(VS(body), CP)
        check_true("wiring check: a call with %s is reported unguarded" % what, got and not all(g for _, g in got), str(got))
    check_true("  ... a call named only in a comment is no site", gate_sites(VS("\t/* call(1) */\n"), CP) == [])
    check_true("  ... controls: all of those inside the guard are guarded (spaces, a split, a pointer, an alias used inside)",
               all(g for _, g in gate_sites(VS("#define A call\n" + GD("\tcall (2);\n\tcall\n\t(3);\n\tp = call;\n\tA(4);\n")), CP)) and
               len(gate_sites(VS("#define A call\n" + GD("\tcall (2);\n\tcall\n\t(3);\n\tp = call;\n\tA(4);\n")), CP)) == 4)
    check_true("  ... the voice-frequency pattern: `(voice, hz)` is a site even split or spaced, the init call `(voice, voice_rate)` is not",
               [bool(re.search(AESND_PAT, t)) for t in ("AESND_SetVoiceFrequency(voice, hz);", "AESND_SetVoiceFrequency (v, hz);", "AESND_SetVoiceFrequency", "AESND_SetVoiceFrequency(voice, voice_rate);",
                                                       "AESND_SetVoiceFrequency( v , voice_rate );")] == [True, True, True, False, False])
    wiring = {}
    for f, call in (("src/plugins/dfsound/sdl.c", r"\bratectl_update\b"), ("src/plugins/dfsound/sdl.c", r"\bresample_set_ppm\b"),
                    ("src/plugins/dfsound/cube.c", r"\bratectl_update\b"), ("src/plugins/dfsound/cube.c", r"\bresample_set_ppm\b"), ("src/plugins/dfsound/cube.c", AESND_PAT),
                    ("src/plugins/dfsound/dfspu.c", r"\biTempo\b"), ("src/plugins/dfsound/ratectl.c", r"\bratectl_update\b")):
        wiring[(f, call)] = gate_sites(rd(f), call)
    bad_sites = {"%s %s" % k: [ln for ln, g in v if not g] for k, v in wiring.items() if not v or not all(g for _, g in v)}
    check_true("gate builds: every mention of the rate path (ratectl_update, resample_set_ppm, the voice-frequency write, the SoundTempo pull-back) is in the first branch of #if !PERF_PROF_GATE, no #else path to it, and each is found",
               not bad_sites, str(bad_sites))
    section(None)
    check_true("gate builds: the driver feeds wait for the consumer (perf_feed_stall) and the pull-back is gone",
               "perf_feed_stall(&stall_t0)" in rd("src/plugins/dfsound/sdl.c") and "perf_feed_stall(&stall_t0)" in rd("src/plugins/dfsound/cube.c") and "tempo_pull" not in rd("src/plugins/dfsound/dfspu.c"))

    # finding 4: the scanner reads these definitions (and says "?" for the ones it cannot read)
    fr = lambda t: [r[0] for r in cov_gate.func_ranges(t)]
    B = "\n{\n\treturn 0;\n}\n"
    check_true("func_ranges: a function that returns a function pointer is found by its name (src/plugins/gpu/soft/acc.c)", fr("void (**acc_prim_table(void))(unsigned char *)" + B) == ["acc_prim_table"])
    check_true("func_ranges: operator()", fr("bool Foo::operator()(int a) const" + B) == ["operator()"])
    check_true("func_ranges: operator==", fr("bool operator==(const Foo &a, const Foo &b)" + B) == ["operator=="])
    check_true("func_ranges: noexcept(true) after the parameters", fr("int f(int a) noexcept(true)" + B) == ["f"])
    check_true("func_ranges: __attribute__ after the parameters", fr("int f(int a) __attribute__((noinline))" + B) == ["f"])
    for what, t in (("a trailing return type", "auto f(int a) -> int" + B), ("a macro after the parameters", "int f(int a) NOINLINE_ATTR" + B),
                    ("a constructor's initializer list", "Foo::Foo(int a)\n\t: m_a(a),\n\t  m_b(0)" + B),
                    ("K&R parameter declarations", "int f(a, b)\nint a;\nchar b;" + B), ("a try block", "int f(int a) try" + B + "catch (...) { return 1; }\n")):
        check_true("func_ranges: %s -> \"?\" (unreadable header)" % what, fr(t) and set(fr(t)) == {"?"}, str(cov_gate.func_ranges(t)))
    # scanner noise (the false "?" ranges of the repo): braces that open no function
    check_true("func_ranges noise: `#if` duplicated initializers, `{` after `};` (src/wii/PlugPAD.c)",
               fr("static int *tab[] =\n#if A\n{ &a, &b,\n };\n#else\n{ &a,\n };\n#endif\nint f(void)" + B) == ["f"])
    check_true("func_ranges noise: a nested initializer after calls (gc_input/controller-*.c)",
               fr("struct T t = {\n\t0,\n\tsizeof(a)/sizeof(a[0]),\n\ta,\n\t{ .x = &b[1] },\n};\nint f(void)" + B) == ["f"])
    check_true("func_ranges noise: a mode table with `(A - 640) / 2` (gxaa.c, GraphicsGX.cpp)",
               fr("static M mode = {\n\tV, 640, (A - 640) / 2,\n\t{ {6,6},{6,6} },\n\t{ 0, 0 }\n};\n") == [])
    check_true("func_ranges noise: a macro call with braces in its arguments (disr3000a.c)",
               fr('MakeDisF(disA,\tdName("A"); dOffset();)\nMakeDisF(disB,\tif (code) { dName("B"); } else { dName("N"); })\nint f(void)' + B) == ["f"])
    check_true("func_ranges: a header split by `#if` inside the parameter list is still read",
               fr("#if A\nvoid g(int a,\n#else\nvoid g(long a,\n#endif\n int b)" + B + "int f(void)" + B) == ["g", "f"])
    check_true("func_ranges: genuine constructor initializer lists stay \"?\"", fr("Foo::Foo()\n\t: a(0),\n\t  b(1)\n{\n}\nint f(void)" + B) == ["?", "f"])
    hk = {"fnptr": ("int g;\nvoid (**acc_tab(%s k))(unsigned char *)\n{\n\tg = %d;\n}\n", ("int", "long"), 1, 2, "c"),
          "trailing return": ("int g;\nauto f(%s a) -> int\n{\n\tg = %d;\n}\n", ("int", "long"), 1, 2, "cpp"),
          "macro trailer": ("int g;\nint f(%s a) NOINLINE_ATTR\n{\n\tg = %d;\n}\n", ("int", "long"), 1, 2, "c"),
          "K&R": ("int g;\nint f(a)\n%s a;\n{\n\tg = %d;\n}\n", ("int", "long"), 1, 2, "c"),
          "constructor initializer list": ("int g;\nFoo::Foo(int a)\n\t: m_a(%s)\n{\n\tg = %d;\n}\n", ("1", "2"), 1, 2, "cpp")}
    for kind, (tpl, (h0, h1), b0, b1, ext) in hk.items():
        fn_ = "foo." + ext
        tcase("header of a %s definition changed: NOT PROVEN" % kind, {fn_: tpl % (h0, b0)}, {fn_: tpl % (h1, b0)}, 3, "signature change affects callers")
        tcase("body of a %s definition changed: every line ran, proven" % kind, {fn_: tpl % (h0, b0)}, {fn_: tpl % (h0, b1)}, 0, "every changed line with code ran")

    # finding 5: what can change the DOL outside C/C++ sources (.gitattributes, .gitmodules, referenced files of the host folders)
    tcase(".gitattributes changed: DOL-affecting", {"a.c": "int a;\n", ".gitattributes": "* text=auto\n"}, {".gitattributes": "* text eol=lf\n"}, 3, "OUTSIDE the method")
    tcase(".gitmodules changed: DOL-affecting", {"a.c": "int a;\n", ".gitmodules": "[submodule \"x\"]\n"}, {".gitmodules": "[submodule \"y\"]\n"}, 3, "OUTSIDE the method")
    INC = {"asm.s": "\t.text\n\t.incbin \"../tests/blob.bin\"\n", "tests/blob.bin": "1\n", "tests/other.bin": "1\n"}
    tcase("tests/blob.bin named by an .incbin in asm.s: DOL-affecting", INC, {"tests/blob.bin": "2\n"}, 3, "tests/blob.bin")
    tcase("tests/other.bin that nothing names: ignored", INC, {"tests/other.bin": "2\n"}, 4, "ignored (cannot change the DOL)")
    tcase("tests/data/x.bin under a Makefile line `DATA := ../tests/data`: DOL-affecting", {"Makefile": "DATA := ../tests/data\n", "tests/data/x.bin": "1\n"},
          {"tests/data/x.bin": "2\n"}, 3, "tests/data/x.bin")
    FX = {"tests/fixture.txt": "1\n"}
    tcase("a fixture whose folder is named only in a Makefile comment: ignored", dict(FX, Makefile="# the fixtures live in tests/\n"), {"tests/fixture.txt": "2\n"}, 4, "ignored (cannot change the DOL)")
    tcase("a fixture whose NAME is in a Makefile comment: DOL-affecting (a false mention only makes it count)", dict(FX, Makefile="# uses fixture.txt\n"), {"tests/fixture.txt": "2\n"}, 3, "tests/fixture.txt")
    tcase("a fixture named only by a tests/ source: ignored", {"tests/t_main.c": "const char *f = \"fix.txt\";\n", "tests/fix.txt": "1\n"}, {"tests/fix.txt": "2\n"}, 4, "ignored (cannot change the DOL)")
    HP = {"Makefile": "all:\n\tpython scripts/helper.py\n", "scripts/helper.py": "x = 1\n", "host_tests/other.py": "x = 1\n"}
    tcase("scripts/helper.py named in a Makefile line: DOL-affecting", HP, {"scripts/helper.py": "x = 2\n"}, 3, "scripts/helper.py")
    tcase("a script in a host folder that no build input names: ignored", HP, {"host_tests/other.py": "x = 2\n"}, 4, "ignored (cannot change the DOL)")
    tcase("a script beside the named one (the Makefile line names scripts/): DOL-affecting", dict(HP, **{"scripts/sibling.py": "x = 1\n"}), {"scripts/sibling.py": "x = 2\n"}, 3, "scripts/sibling.py")
    tcase("tools/table.dat named in a .c string: DOL-affecting", {"src.c": "const char *t = \"table.dat\";\n", "tools/table.dat": "1\n"}, {"tools/table.dat": "2\n"}, 3, "tools/table.dat")
    tcase("README.md and Docs/x.md are ignored even when a Makefile names them", {"Makefile": "# see README.md and Docs/x.md\n", "README.md": "1\n", "Docs/x.md": "1\n"},
          {"README.md": "2\n", "Docs/x.md": "2\n"}, 4, "ignored (cannot change the DOL)")
    ut = toy("untracked_host")
    tcommit(ut, {"Makefile": "all:\n", "asm.s": "\t.incbin \"../tests/ref.bin\"\n"}, "base")
    for p, c in (("tests/ref.bin", "1\n"), ("tests/unref.txt", "1\n")):
        os.makedirs(os.path.join(ut, "tests"), exist_ok=True)
        open(os.path.join(ut, p), "w", newline="\n").write(c)
    rc, out = cli(ut, "--untracked")
    check_true("--untracked: a referenced tests/ file counts (10), the unreferenced one does not", rc == 10 and "tests/ref.bin" in out and "unref" not in out, "%d %s" % (rc, out))
    os.remove(os.path.join(ut, "tests/ref.bin"))
    rc, out = cli(ut, "--untracked")
    check_true("--untracked: only an unreferenced tests/ file: 0", rc == 0, "%d %s" % (rc, out))

    # ---- the comment scanner (which lines hold code)
    cl = cov_gate.code_lines("""// c1
/* c2
   still c2 */
int a; /* tail */
/* head */ int b;
#define M 1
char *s = "// not a comment /* nor this";
char c = '"'; // quote in a char
  \t
int d; // last
x = 1; \\
   // still code? (a continuation joins lines, the second line is a comment)
""")
    check_true("code_lines: comments and blanks are not code, code with comments is", cl == {4, 5, 6, 7, 8, 10, 11}, str(sorted(cl)))
finally:
    shutil.rmtree(tmp, ignore_errors=True)
print("FAILED: " + ", ".join(fails) if fails else "all cases behave")
sys.exit(1 if fails else 0)
