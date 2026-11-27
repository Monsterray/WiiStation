"""srctree.py: the source tree id a gate or cov DOL was built from, and the check that a DOL really is of the revision abcheck is told.

  srctree.py tree  REV|WORKTREE [--repo DIR]   print the tree id of a commit, or of the working tree (uncommitted edits included)
  srctree.py stamp DOL TREEID                  put TREEID at the end of the DOL (a stamp already there is replaced)
  srctree.py read  DOL                         print the stamp of the DOL; exit 1 when it has none
  srctree.py selftest

The tree id is `git write-tree` of the files that can change the DOL: the same tree for a commit and for a checkout of it, whatever
sits in the files cov_gate.affects_dol() says cannot change a build (*.md, Docs/, LICENSE and the like, and a file in a host folder
(scripts/, tests/, tools/, ...) that no Makefile, build script or source of the build names; one that is named stays in the id). An untracked, non-ignored file is in it (the build compiles it). Whoever builds a gate or cov DOL (`wsx.sh build`) stamps it
with the id of the working tree it was built from; `wsx.sh abcheck` refuses PROVEN unless the stamp of each DOL is the id of the
revision (ABC_BASE_REV, ABC_NEW_REV) that DOL stands for. The loaders read a DOL by its header, so bytes after the last section
are ignored; the stamp is "\\nWSTREE1:" + the id + "\\n".
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import cov_gate  # noqa: E402  (HOST_FOLDERS, BUILD_SCRIPTS, NO_EFFECT_FILES: one list of what cannot change a DOL)

MAGIC = b"\nWSTREE1:"
STAMP_RE = re.compile(rb"\nWSTREE1:([0-9a-f]{40}|[0-9a-f]{64})\n\Z")

def excluded(path):
    """True for a path that cannot change the DOL (so a change in it does not change the id): cov_gate.affects_dol() says no, for the
    revision that cov_gate.set_context() names (tree_id sets it). Without a context a host-folder file counts as affecting."""
    return not cov_gate.affects_dol(path)


def git(repo, *args, env=None, data=None):
    r = subprocess.run(["git", "-C", repo] + list(args), capture_output=True, env=env, input=data)
    if r.returncode:
        raise RuntimeError("git %s: %s" % (" ".join(args), r.stderr.decode("utf-8", "replace").strip()))
    return r.stdout


def tree_id(repo, rev):
    """rev: a commit-ish, or WORKTREE for the checkout in repo as it is now"""
    tmpd = tempfile.mkdtemp(prefix="srctree_")
    try:
        env = dict(os.environ, GIT_INDEX_FILE=os.path.join(tmpd, "index"))
        if rev == "WORKTREE":
            real = git(repo, "rev-parse", "--path-format=absolute", "--git-path", "index").decode().strip()
            if os.path.exists(real):
                shutil.copy(real, env["GIT_INDEX_FILE"])
            git(repo, "add", "-A", env=env)
        else:
            git(repo, "read-tree", rev + "^{commit}", env=env)
        names = [p for p in git(repo, "ls-files", "-z", env=env).decode("utf-8", "surrogateescape").split("\0") if p]
        saved = dict(cov_gate.CTX)
        try:
            cov_gate.set_context(repo, rev)
            cov_gate.referenced_many([p for p in names if p.startswith(cov_gate.HOST_FOLDERS)])
            gone = [p for p in names if excluded(p)]
        finally:
            cov_gate.CTX.update(saved)
        if gone:
            git(repo, "update-index", "--force-remove", "-z", "--stdin", env=env, data="\0".join(gone).encode("utf-8", "surrogateescape") + b"\0")
        return git(repo, "write-tree", env=env).decode().strip()
    finally:
        shutil.rmtree(tmpd, ignore_errors=True)


def read_stamp(dol):
    with open(dol, "rb") as f:
        f.seek(0, 2)
        n = f.tell()
        f.seek(max(0, n - 100))
        m = STAMP_RE.search(f.read())
    return m.group(1).decode() if m else None


def put_stamp(dol, tid):
    if not re.fullmatch(r"[0-9a-f]{40}|[0-9a-f]{64}", tid):
        raise ValueError("not a tree id: %r" % tid)
    with open(dol, "rb") as f:
        data = f.read()
    off = max(0, len(data) - 100)
    m = STAMP_RE.search(data[off:])
    if m:
        data = data[:off + m.start()]
    with open(dol, "wb") as f:
        f.write(data + MAGIC + tid.encode() + b"\n")


def selftest():
    fails = []

    def check(name, ok):
        print("%s %s" % ("ok  " if ok else "FAIL", name))
        if not ok:
            fails.append(name)
    d = tempfile.mkdtemp(prefix="srctree_st_")
    try:
        repo = d + "/r"
        os.makedirs(repo + "/Docs")
        os.makedirs(repo + "/scripts")
        os.makedirs(repo + "/tests")
        open(repo + "/a.c", "w").write("int a;\n")
        open(repo + "/Docs/x.md", "w").write("x\n")
        open(repo + "/scripts/h.py", "w").write("h = 1\n")
        open(repo + "/scripts/build.sh", "w").write("b\n")
        open(repo + "/tests/gen.py", "w").write("g = 1\n")
        open(repo + "/Makefile", "w").write("all: a.o\n\tpython tests/gen.py\n")
        for c in (("init", "-q"), ("config", "user.email", "t@t"), ("config", "user.name", "t"), ("config", "core.autocrlf", "false"),
                  ("add", "-A"), ("commit", "-q", "-m", "one")):
            git(repo, *c)
        t0 = tree_id(repo, "HEAD")
        check("WORKTREE of a clean checkout = its commit", tree_id(repo, "WORKTREE") == t0)
        open(repo + "/Docs/x.md", "w").write("y\n")
        open(repo + "/scripts/h.py", "w").write("h = 2\n")
        check("a doc and a host script edit do not change the id", tree_id(repo, "WORKTREE") == t0)
        open(repo + "/tests/gen.py", "w").write("g = 2\n")
        check("a test file the Makefile names changes the id", tree_id(repo, "WORKTREE") != t0)
        git(repo, "checkout", "-q", "--", "tests/gen.py")
        check("... and the commit it is part of has the same id as a clean checkout", tree_id(repo, "WORKTREE") == t0)
        open(repo + "/a.c", "w").write("int a = 1;\n")
        t1 = tree_id(repo, "WORKTREE")
        check("a source edit does", t1 != t0)
        git(repo, "add", "-A")
        git(repo, "commit", "-q", "-m", "two")
        check("uncommitted source = the commit made from it", tree_id(repo, "HEAD") == t1)
        open(repo + "/new.c", "w").write("int n;\n")
        check("an untracked source file changes the id", tree_id(repo, "WORKTREE") != t1)
        os.remove(repo + "/new.c")
        open(repo + "/scripts/build.sh", "w").write("b2\n")
        check("a build script edit changes the id", tree_id(repo, "WORKTREE") != t1)
        git(repo, "checkout", "-q", "--", "scripts/build.sh")
        os.remove(repo + "/a.c")
        check("a deletion changes the id", tree_id(repo, "WORKTREE") != t1)
        git(repo, "checkout", "-q", "--", "a.c")
        dol = d + "/x.dol"
        open(dol, "wb").write(b"DOLDATA" * 20)
        check("an unstamped DOL has no stamp", read_stamp(dol) is None)
        put_stamp(dol, t0)
        check("a stamp reads back", read_stamp(dol) == t0)
        n1 = os.path.getsize(dol)
        put_stamp(dol, t1)
        check("a second stamp replaces the first", read_stamp(dol) == t1 and os.path.getsize(dol) == n1)
        check("the DOL's own bytes are kept", open(dol, "rb").read().startswith(b"DOLDATA" * 20))
        open(dol, "wb").write(b"DOLDATA" * 20 + MAGIC + b"zz" + b"\n")
        check("a damaged stamp reads as none", read_stamp(dol) is None)
    finally:
        shutil.rmtree(d, ignore_errors=True)
    print("srctree selftest: %s" % ("all ok" if not fails else "FAILED: " + ", ".join(fails)))
    return 1 if fails else 0


def main(argv):
    if len(argv) >= 2 and argv[1] == "selftest":
        return selftest()
    repo = os.getcwd()
    if "--repo" in argv:
        i = argv.index("--repo")
        repo = argv[i + 1]
        argv = argv[:i] + argv[i + 2:]
    try:
        if len(argv) == 3 and argv[1] == "tree":
            print(tree_id(repo, argv[2]))
            return 0
        if len(argv) == 4 and argv[1] == "stamp":
            put_stamp(argv[2], argv[3])
            return 0
        if len(argv) == 3 and argv[1] == "read":
            s = read_stamp(argv[2])
            if s:
                print(s)
            return 0 if s else 1
    except (RuntimeError, ValueError, OSError) as e:
        print("srctree: %s" % e, file=sys.stderr)
        return 2
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
