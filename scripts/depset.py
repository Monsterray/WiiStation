"""depset.py -- the build's real dependency set, for cov_gate.py ("what can change the DOL?").

  depset.py parse BUNDLE OUT.json     turn the .d bundle that scripts/depbundle.sh wrote into the dependency lists
  depset.py static REPO REV           repo files (outside deps/) that uninstrumented code under deps/ includes by a relative path

The devkitPro build writes a .d file (gcc -MMD) next to every object. scripts/depbundle.sh concatenates them after a build
(`#ROOT <build root>`, then `#D <path of the .d file>` and its text per file). parse() resolves every entry to a repo-relative
path and keeps these lists (all repo-relative, "/" separators):
  all      every file any object of the build depends on (sources, headers, #included .c files), inside the repo
  tu       the translation units themselves (the first prerequisite of every .d)
  inc_src  .c/.cpp/.S files that are listed but are not a unit's own source: a source #included by another one
           (src/wii/ra_transport.c includes ../tests/achievement_seed.c when the HTTPS stack is built)
  uninst   repo files that objects WITHOUT coverage instrumentation (Lightrec, libchdr, the HBC agent, ...; everything except
           build/*/ and OpenGX's obj_prof) depend on: a change there can alter code the coverage index does not see, so
           cov_gate.py makes it NOT PROVEN. Outside deps/ every such file; under deps/ only those that an instrumented object
           includes as well (deps/lightrec/lightrec.h): the rest of deps/ is uninstrumented code's own source, which has no
           coverage lines and is NOT PROVEN by the line rule
A .d entry that is not absolute is resolved against the directory make ran in (the .d's folder minus the target's folder, as
in deps/lightrec/obj/WithLog/x.d -> deps/lightrec). build_ogc3/ is the build's copy of deps/ and of every repo header
(Makefile ogc3_deps): build_ogc3/deps/X maps to deps/X and build_ogc3/Y to Y.
"""
import json
import os
import posixpath
import re
import subprocess
import sys

SRC_TU = (".c", ".cpp", ".cc", ".cxx", ".s", ".S")
# build/ is the object folder since the 2026-11-29 layout move; Gamecube/build_ is a bundle of an older revision
INSTR_DIRS = ("build/", "Gamecube/build_", "build_ogc3/deps/opengx/obj_prof")
# the plain OpenGX (obj/) is built too, but only the release DOL links it; the debug/gate/cov DOLs link obj_prof
UNLINKED = ("build_ogc3/deps/opengx/obj/", "deps/opengx/obj/")


def to_repo(rel):
    """a path relative to the build root -> the repo path it was copied from"""
    if rel.startswith("build_ogc3/deps/"):
        return rel[len("build_ogc3/"):]
    if rel.startswith("build_ogc3/"):
        return rel[len("build_ogc3/"):]
    return rel


def parse(bundle):
    root, cur, texts = None, None, {}
    for line in open(bundle, errors="replace"):
        line = line.rstrip("\n")
        if line.startswith("#ROOT "):
            root = line[6:].strip().replace("\\", "/").rstrip("/")
        elif line.startswith("#D "):
            cur = line[3:].strip().replace("\\", "/")
            texts[cur] = []
        elif cur is not None:
            texts[cur].append(line)
    if not root:
        raise SystemExit("%s: no #ROOT line" % bundle)
    allf, tu, inc_src, uninst, inst_deps, undeps = set(), set(), set(), set(), set(), set()
    for dfile, lines in texts.items():
        toks = " ".join(l.rstrip("\\") for l in lines).replace("\\", "/").split()
        if not toks:
            continue
        # first token: "target.o:" (or "target.o:" fused with the first prerequisite); the rest: prerequisites
        first = toks[0]
        target = first.rstrip(":")
        deps = toks[1:]
        if dfile.startswith(UNLINKED):
            continue
        ddir = posixpath.dirname(dfile)
        tdir = posixpath.dirname(target)
        cwd = ddir[:-len(tdir)].rstrip("/") if tdir and ddir.endswith(tdir) else ddir
        instr = dfile.startswith(INSTR_DIRS)
        first_dep = True
        for t in deps:
            if t.endswith(":"):   # a phony header target
                t = t[:-1]
            if t.startswith(root + "/"):
                rel = t[len(root) + 1:]
            elif re.match(r"^([A-Za-z]:)?/", t):
                continue   # a toolchain or system path
            else:
                rel = posixpath.normpath(posixpath.join(cwd, t))
            if rel.startswith("../"):
                continue
            repo = to_repo(rel)
            allf.add(repo)
            if first_dep:
                tu.add(repo)
                first_dep = False
            elif repo.endswith(SRC_TU):
                inc_src.add(repo)
            if instr:
                inst_deps.add(repo)
            elif repo.startswith("deps/"):
                undeps.add(repo)
            else:
                uninst.add(repo)
    # a file under deps/ is the uninstrumented code's own source, unless an instrumented object includes it too (deps/lightrec/lightrec.h,
    # deps/lightrec/tlsf/tlsf.h): a change there also changes code the coverage index does not see (fifth audit, finding 3)
    uninst |= undeps & inst_deps
    return {"all": sorted(allf), "tu": sorted(tu), "inc_src": sorted(inc_src), "uninst": sorted(uninst),
            "objects": len(texts), "root": root}


def static(repo, rev):
    """Repo files outside deps/ that code under deps/ (other than OpenGX, which the cov build instruments) includes by a path
    that climbs out of its own folder. Catches the dependencies that write no .d (libsmb2, libchdr, hbc_agent ...)."""
    out = set()
    args = ["git", "-C", repo, "grep", "-I", "-n", "-E", r'^\s*#\s*include\s*"(\.\./)+[^"]+"']
    if rev and rev != "WORKTREE":
        args.append(rev)
    args += ["--", "deps", ":!deps/opengx", ":!deps/rcheevos", ":!deps/stb", ":!deps/mii"]
    r = subprocess.run(args, capture_output=True, text=True, errors="replace")
    for line in r.stdout.splitlines():
        if rev and rev != "WORKTREE" and line.startswith(rev + ":"):
            line = line[len(rev) + 1:]
        m = re.match(r'^(.*?):\d+:\s*#\s*include\s*"([^"]+)"', line)
        if not m:
            continue
        p = posixpath.normpath(posixpath.join(posixpath.dirname(m.group(1)), m.group(2)))
        if not p.startswith("../") and not p.startswith("deps/"):
            out.add(p)
    return out


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == "parse":
        d = parse(a[1])
        json.dump(d, open(a[2], "w"), separators=(",", ":"))
        print("depset: %d objects, %d files, %d units, %d included sources, %d uninstrumented-code includes -> %s"
              % (d["objects"], len(d["all"]), len(d["tu"]), len(d["inc_src"]), len(d["uninst"]), a[2]))
    elif len(a) == 3 and a[0] == "static":
        print("\n".join(sorted(static(a[1], a[2]))))
    else:
        sys.exit(__doc__)
