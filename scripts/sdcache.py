#!/usr/bin/env python3
"""sdcache.py -- the prebuilt SD card image of a run (scripts/dolphin_run.sh).

Dolphin builds the card image from the SD sync folder at every boot (FAT32 pack of the games, the guest's
input scripts, BIOS, fonts) and unpacks all of it back into the folder when it exits: about 60 s of a run
plus 16 s per GiB of the chain's disc folders. The image a run starts from depends only on what is staged
into the folder, so it is built once per set of inputs, kept read-only in a cache, and each run gets a fresh
copy of it. Nothing is shared between runs but the read-only original.

  sdcache.py used --lib LIB PATH...              names of the save states (lib/states/NAME.*) that the text of the given files
                                                 (a folder: every file in it) mentions as a whole word, one per line
  sdcache.py key  --lib LIB [--extra DIR] --dolphin EXE [--game G]... [--state NAME]... [--file NAME=PATH]... [--cardfiles DIR]
                      16 hex digits naming everything that goes into the image (stdout)
  sdcache.py get  KEY CACHEDIR DEST [--check]    copy the cached image to DEST (exit 1: not cached)
  sdcache.py put  KEY CACHEDIR IMAGE MAXGB       store IMAGE (read-only), evicting the least recently used
  sdcache.py states IMAGE LIBSTATES              copy the save states the guest wrote or changed to the library
  sdcache.py verify IMAGE FOLDER                 every file of FOLDER is in IMAGE with the same bytes, and nothing else
  sdcache.py hash IMAGE                          sha256 of the image with the FAT time stamps and the volume id zeroed
                                                 (two builds of the same folder differ in those bytes only)

Save states: only the ones a run's inputs name go on the card (`used`: a chain line's State=NAME, an input script's `state load
NAME`; a name as a whole word anywhere in the text counts, except as the name of a script, NAME.txt, which is how card_io_hle.txt
differs from the state card_io_hle it writes) or in a `state save` line. The guest rewrites other states
(`_statecheck`, `card_io_hle`) on every run; on the card they would give every run its own key and no run a hit.

Key: files up to 8 MiB by content, larger ones (the disc images) by size and modification time, so a changed
game is a new key. The Dolphin build is part of it (it packs the image). WSX_SD_FULL=1 in dolphin_run.sh
bypasses all of this and uses Dolphin's folder sync as before."""
import hashlib
import json
import os
import shutil
import stat
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sdimage_read as sdr  # noqa: E402

VERSION = "sdcache-v1"
SMALL = 8 << 20


def _walk(root):
    """(relative path, absolute path) of every file under root, sorted; a missing root has none."""
    out = []
    for d, dirs, files in os.walk(root):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(d, f)
            out.append((os.path.relpath(p, root).replace("\\", "/"), p))
    return out


def _file_id(p):
    st = os.stat(p)
    if st.st_size <= SMALL:
        with open(p, "rb") as f:
            return "c:" + hashlib.sha256(f.read()).hexdigest()
    return f"s:{st.st_size}:{st.st_mtime_ns}"


def cmd_key(argv):
    lib = extra = dolphin = cardfiles = None
    games, files, states = [], [], []
    i = 0
    while i < len(argv):
        a, v = argv[i], argv[i + 1] if i + 1 < len(argv) else None
        if a == "--state": states.append(v)
        elif a == "--lib": lib = v
        elif a == "--extra": extra = v
        elif a == "--dolphin": dolphin = v
        elif a == "--game": games.append(v)
        elif a == "--file": files.append(v)
        elif a == "--cardfiles": cardfiles = v
        else: sys.exit(f"key: unknown option {a}")
        i += 2
    if not lib or not dolphin:
        sys.exit("key: --lib and --dolphin are required")
    h = hashlib.sha256()

    def add(*parts):
        h.update(("\x1f".join(str(x) for x in parts) + "\n").encode("utf-8", "surrogateescape"))

    add(VERSION)
    st = os.stat(dolphin)
    add("dolphin", st.st_size, st.st_mtime_ns)
    # the same sources, in the same places, as profile.sh stage_into: sd:/bios, fonts, states, sd:/mii, isos/<game>
    for x in ("bios", "fonts", "mii"):
        d = os.path.join(lib, x)
        add("dir", x, os.path.isdir(d))
        for rel, p in _walk(d):
            add("f", x, rel, _file_id(p))
    # only the save states the run's inputs name (see cmd_used): the others are not on the card, and the states a
    # guest writes during a run (every run rewrites them) must not make each run's key different
    for name in sorted(set(states)):
        for rel, p in _walk(os.path.join(lib, "states")):
            if os.path.splitext(rel)[0] == name:
                add("f", "states", rel, _file_id(p))
    for g in sorted(set(games)):
        src = os.path.join(extra, g) if extra else None
        if not (src and os.path.isdir(src)):
            src = os.path.join(lib, "games", g)
        if not os.path.isdir(src):
            sys.exit(f"key: no game {g!r} in {lib}/games")
        add("game", g)
        for rel, p in _walk(src):
            add("f", g, rel, _file_id(p))
    for nv in files:   # NAME=PATH: a per-run file staged into wiistation/ (autoinput.txt, settings.ini, autoboot.txt)
        name, _, path = nv.partition("=")
        with open(path, "rb") as f:
            add("run", name, hashlib.sha256(f.read()).hexdigest())
    if cardfiles and os.path.isdir(cardfiles):   # the chain's input scripts, copied recursively into wiistation/
        for rel, p in _walk(cardfiles):
            with open(p, "rb") as f:
                add("card", rel, hashlib.sha256(f.read()).hexdigest())
    print(h.hexdigest()[:16])


def cmd_used(argv):
    import re
    if len(argv) < 2 or argv[0] != "--lib":
        sys.exit("used --lib LIB PATH...")
    lib, paths = argv[1], argv[2:]
    text = ""
    for p in paths:
        for q in ([p] if os.path.isfile(p) else [x for _, x in _walk(p)]):
            with open(q, "rb") as f:
                # `state save NAME <vblank>` writes a state, it does not read one
                text += "\n".join(ln for ln in f.read().decode("utf-8", "replace").splitlines()
                                  if not re.match(r"\s*state\s+save\s", ln)) + "\n"
    names = {os.path.splitext(rel)[0] for rel, _ in _walk(os.path.join(lib, "states"))}
    for n in sorted(names):
        if re.search(r"(?<![A-Za-z0-9_])" + re.escape(n) + r"(?![A-Za-z0-9_]|\.txt)", text):
            print(n)


def _paths(key, cache):
    return os.path.join(cache, key + ".raw"), os.path.join(cache, key + ".json")


def _sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(8 << 20)
            if not b:
                return h.hexdigest()
            h.update(b)


def _rm(p):
    try:
        os.chmod(p, stat.S_IWRITE)
        os.remove(p)
        return True
    except OSError:
        return False


def cmd_get(argv):
    key, cache, dest = argv[0], argv[1], argv[2]
    raw, meta = _paths(key, cache)
    if not os.path.isfile(raw) or not os.path.isfile(meta):
        sys.exit(1)
    info = json.load(open(meta))
    if os.path.getsize(raw) != info["size"]:
        print(f"sdcache: {raw} has {os.path.getsize(raw)} bytes, expected {info['size']}; not used", file=sys.stderr)
        sys.exit(1)
    shutil.copyfile(raw, dest)
    os.chmod(dest, stat.S_IWRITE | stat.S_IREAD)
    if "--check" in argv and _sha(dest) != info["sha256"]:
        print("sdcache: the copy does not match the stored hash", file=sys.stderr)
        os.remove(dest)
        sys.exit(1)
    try:
        os.utime(raw)   # used now: the last to be evicted
        os.utime(meta)
    except OSError:
        pass


def cmd_put(argv):
    key, cache, image, maxgb = argv[0], argv[1], argv[2], float(argv[3])
    os.makedirs(cache, exist_ok=True)
    size = os.path.getsize(image)
    if size > maxgb * 2**30:
        print(f"sdcache: image of {size / 2**30:.1f} GiB is over the {maxgb:g} GiB cache limit; not cached")
        sys.exit(3)
    raw, meta = _paths(key, cache)
    if os.path.isfile(raw) and os.path.isfile(meta):
        return   # another run stored it first
    # room: evict the least recently used images (each has a .json beside it)
    have = sorted((os.path.getmtime(p), p) for p in (os.path.join(cache, n) for n in os.listdir(cache)) if p.endswith(".raw"))
    total = sum(os.path.getsize(p) for _, p in have)
    for _, p in have:
        if total + size <= maxgb * 2**30:
            break
        n = os.path.getsize(p)
        if _rm(p):   # an image another run has open cannot be removed: it still counts
            total -= n
            _rm(p[:-4] + ".json")
            print(f"sdcache: evicted {os.path.basename(p)}")
    if total + size > maxgb * 2**30:
        print(f"sdcache: no room for {size / 2**30:.1f} GiB under the {maxgb:g} GiB limit (images in use); not cached")
        sys.exit(3)
    tmp = raw + f".tmp{os.getpid()}"
    shutil.copyfile(image, tmp)
    sha = _sha(tmp)
    mtmp = meta + f".tmp{os.getpid()}"   # a name of its own: two runs may store the same key at once
    with open(mtmp, "w") as mf:
        json.dump({"size": size, "sha256": sha, "key": key, "version": VERSION}, mf)
    os.replace(mtmp, meta)
    os.chmod(tmp, stat.S_IREAD)
    try:
        os.replace(tmp, raw)
    except OSError:   # another run replaced it first and has it open
        _rm(tmp)
    print(f"sdcache: stored {key} ({size / 2**20:.0f} MiB)")


def _image_files(f, g, first, prefix=""):
    """(path, size, first cluster) of every file under a directory of the image."""
    for short, long, attr, fc, size in sdr.entries(sdr.read_chain(f, g, first)):
        name = long or short
        if not name or short in (".", ".."):
            continue
        if attr & 0x10:
            yield from _image_files(f, g, fc, prefix + name + "/")
        elif not attr & 0x08:
            yield prefix + name, size, fc


def _read_file(f, g, fc, size):
    h = hashlib.sha256()
    n = 0
    for c in sdr.chain(f, g, fc):
        f.seek(g["data"] + (c - 2) * g["cl"])
        b = f.read(min(g["cl"], size - n))
        h.update(b)
        n += len(b)
        if n >= size:
            break
    return h.hexdigest()


def cmd_verify(argv):
    image, folder = argv[0], argv[1]
    want = {rel: (os.path.getsize(p), _sha(p)) for rel, p in _walk(folder)}
    got = {}
    with open(image, "rb") as f:
        g = sdr.read_bpb(f)
        for path, size, fc in _image_files(f, g, g["root"]):
            got[path] = (size, _read_file(f, g, fc, size))
    low = {k.lower(): v for k, v in got.items()}
    bad = [k for k, v in want.items() if low.get(k.lower()) != v]
    extra = [k for k in got if k.lower() not in {w.lower() for w in want}]
    print(f"verify: {len(want)} files in the folder, {len(got)} in the image, {len(bad)} differ or are missing, {len(extra)} extra")
    for k in bad[:10]:
        print("  differs:", k)
    for k in extra[:10]:
        print("  extra in the image:", k)
    sys.exit(1 if bad or extra else 0)


def _mask_ranges(f, g):
    """Byte ranges of the image that hold FAT time stamps (directory entries) and the volume id."""
    r = [(0x43, 0x47)]   # BPB_VolID of the FAT32 boot sector (mkfs: from the clock)
    bs = 6 * g["bps"] + 0x43   # its backup copy
    r.append((bs, bs + 4))

    def walk(first):
        for c in sdr.chain(f, g, first):
            base = g["data"] + (c - 2) * g["cl"]
            f.seek(base)
            raw = f.read(g["cl"])
            subs = []
            for i in range(0, len(raw), 32):
                e = raw[i:i + 32]
                if e[0] == 0:
                    break
                if e[0] == 0xE5 or e[11] == 0x0F or e[11] & 0x08:
                    continue
                r.append((base + i + 13, base + i + 18))   # creation tenths, time, date
                r.append((base + i + 18, base + i + 20))   # access date
                r.append((base + i + 22, base + i + 26))   # write time, date
                if e[11] & 0x10 and e[0] != 0x2E:   # a subdirectory, not "." or ".."
                    subs.append((struct.unpack_from("<H", e, 20)[0] << 16) | struct.unpack_from("<H", e, 26)[0])
            for s in subs:
                walk(s)

    walk(g["root"])
    return sorted(r)


def cmd_hash(argv):
    with open(argv[0], "rb") as f:
        g = sdr.read_bpb(f)
        ranges = _mask_ranges(f, g)
        f.seek(0, 2)
        total = f.tell()
        h = hashlib.sha256()
        pos = 0
        for a, b in ranges + [(total, total)]:
            while pos < a:
                f.seek(pos)
                n = min(a - pos, 16 << 20)
                h.update(f.read(n))
                pos += n
            h.update(b"\0" * (b - a))
            pos = max(pos, b)
    print(h.hexdigest())


def cmd_states(argv):
    image, dest = argv[0], argv[1]
    n = 0
    with open(image, "rb") as f:
        g = sdr.read_bpb(f)
        cur = g["root"]
        for part in ("wiistation", "states"):
            hit = None
            for short, long, attr, fc, size in sdr.entries(sdr.read_chain(f, g, cur)):
                if part in (short.lower(), long.lower()) and attr & 0x10:
                    hit = fc
            if hit is None:
                return
            cur = hit
        for path, size, fc in _image_files(f, g, cur):
            if path == path.upper():   # an 8.3 name (ape4200.st) has no long name, and FAT stores it as APE4200.ST;
                path = path.lower()    # profile.sh looks for the state's name as the chain writes it
            out = os.path.join(dest, *path.split("/"))
            data = sdr.read_chain(f, g, fc, size)
            if os.path.isfile(out) and open(out, "rb").read() == data:
                continue
            os.makedirs(os.path.dirname(out), exist_ok=True)
            open(out, "wb").write(data)
            n += 1
    print(f"states: {n} new or changed")


def main():
    cmds = {"used": cmd_used, "key": cmd_key, "get": cmd_get, "put": cmd_put, "verify": cmd_verify, "hash": cmd_hash, "states": cmd_states}
    if len(sys.argv) < 2 or sys.argv[1] not in cmds:
        sys.exit(__doc__)
    cmds[sys.argv[1]](sys.argv[2:])


if __name__ == "__main__":
    main()
