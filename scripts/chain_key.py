"""chain_key.py REPO RUNFILES_DIR CHAINFILE: the 16 hex digits wsx.sh chain_key prints (Docs/testing/TEST_METHOD_DESIGN.md, "Chain key").

One process instead of a `cat` per input file (about 180 forks, 1 s at full speed and 5-7 s on a throttled PC). The bytes
hashed are exactly those of the older shell function (the self-test holds a golden key):
  "== chain\n" + the chain file, then for each input file "== <path relative to REPO>\n" + the file's bytes (or "== missing\n").
Input files: scripts/autoinput/<f> for every game whose input script is sd:/wiistation/<f> (chainfile.py; sort -u of the names),
then dolphin_run.sh, profile.sh, runfiles/autoinput_none.txt and every file under RUNFILES_DIR and profiles/template (a missing
folder gives a "<dir>/MISSING" entry), sorted bytewise (LC_ALL=C) and unique.
"""
import hashlib
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # python -I drops the script's folder from the path
import chainfile  # noqa: E402


def script_names(cdata):
    """The input scripts (bytes, sorted, unique) the chain file's games name under sd:/wiistation/."""
    games = chainfile.read_bytes(cdata, "surrogateescape").games
    return sorted({g.script.encode("utf-8", "surrogateescape") for g in games if g.script})


def key(repo, runfiles, chain):
    repo = repo.replace("\\", "/").rstrip("/")
    runfiles = runfiles.replace("\\", "/").rstrip("/")
    with open(chain, "rb") as f:
        cdata = f.read()
    ins = [repo.encode() + b"/scripts/autoinput/" + n for n in script_names(cdata)]
    fixed = {repo.encode() + b"/scripts/dolphin_run.sh", repo.encode() + b"/scripts/profile.sh", runfiles.encode() + b"/autoinput_none.txt"}
    for d in (runfiles, repo + "/profiles/template"):
        if os.path.isdir(d):
            for root, _dirs, files in os.walk(d):
                for fn in files:
                    fixed.add(os.path.join(root, fn).replace("\\", "/").encode())
        else:
            fixed.add(d.encode() + b"/MISSING")
    ins += sorted(fixed)
    h = hashlib.sha256()
    h.update(b"== chain\n" + cdata)
    pre = repo.encode() + b"/"
    for p in ins:
        rel = p[len(pre):] if p.startswith(pre) else p
        h.update(b"== " + rel + b"\n")
        if os.path.isfile(p.decode()):
            with open(p.decode(), "rb") as f:
                h.update(f.read())
        else:
            h.update(b"== missing\n")
    return h.hexdigest()[:16]


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    print(key(*sys.argv[1:]))
