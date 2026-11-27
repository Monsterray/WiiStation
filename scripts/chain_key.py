"""chain_key.py REPO RUNFILES_DIR CHAINFILE: the 16 hex digits wsx.sh chain_key prints (TEST_METHOD.md, "Quick check vs full proof").

One process instead of a `cat` per input file (about 180 forks, 1 s at full speed and 5-7 s on a throttled PC). The bytes
hashed are exactly those of the older shell function (still in wsx.sh as chain_key_sh, and the self-test compares the two):
  "== chain\n" + the chain file, then for each input file "== <path relative to REPO>\n" + the file's bytes (or "== missing\n").
Input files: scripts/autoinput/<f> for every game line `<vblanks> sd:/wiistation/<f> ...` of the chain (sort -u of the names),
then dolphin_run.sh, profile.sh, runfiles/autoinput_none.txt and every file under RUNFILES_DIR and profiles/template (a missing
folder gives a "<dir>/MISSING" entry), sorted bytewise (LC_ALL=C) and unique.
"""
import hashlib
import os
import re
import sys

LINE = re.compile(rb"^[0-9]+[ \t\n\v\f\r]+sd:/wiistation/([^ \t\n\v\f\r]+).*")


def key(repo, runfiles, chain):
    repo = repo.replace("\\", "/").rstrip("/")
    runfiles = runfiles.replace("\\", "/").rstrip("/")
    with open(chain, "rb") as f:
        cdata = f.read()
    names = set()
    for line in cdata.replace(b"\r", b"").split(b"\n"):
        m = LINE.match(line)
        if m:
            names.add(m.group(1))
    ins = [repo.encode() + b"/scripts/autoinput/" + n for n in sorted(names)]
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
