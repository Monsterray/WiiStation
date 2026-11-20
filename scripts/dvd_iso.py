#!/usr/bin/env python3
"""ISO9660 + Joliet image writer with no 2 GiB file limit, and a verifier. Standard library only.

    python scripts/dvd_iso.py build STAGE_DIR OUT.iso --label WS_TEST2_AUDIO [--folder "PSX Games"]
    python scripts/dvd_iso.py verify OUT.iso STAGE_DIR [--folder "PSX Games"]

Why not IMAPI2 (scripts/dvd_image.ps1)? Its ISO9660/Joliet engine refuses a data file over 2 GiB - 1
("Data file is too large"), and disc 2 carries Final Fantasy VIII's 2,213,706,641 byte .pbp, the first file
past a signed 32-bit offset on dvd:. ISO9660's own limit is 4 GiB - 1 per extent. Burn the result with
`dvd_burn.ps1 -Iso OUT.iso`.

STAGE_DIR becomes <folder>/ on the disc. Names: Joliet carries the real ones (UCS-2; a folder name 64
characters at most, a file name up to 127 bytes as UTF-8: what WiiStation's libiso9660 holds, past
Joliet's own 64 as Windows' burner also goes); the ISO9660 tree carries 8-character upper case names with ;1 and ~N for duplicates. The first
0x440 bytes hold a GameCube header (game ID GWSX01, magic C2339F3D at 0x1C) for Dolphin, in ISO9660's
unused system area, exactly as dvd_image.ps1 writes it; a real Wii ignores it.
"""
import argparse
import hashlib
import os
import re
import struct
import sys
import time
from pathlib import Path

SEC = 2048
CAPACITY = 2295104 * SEC          # a single-layer DVD, as dvd_image.ps1


def both32(n):
    return struct.pack("<I", n) + struct.pack(">I", n)


def both16(n):
    return struct.pack("<H", n) + struct.pack(">H", n)


def rec_date(t):
    g = time.gmtime(t)
    return bytes([g.tm_year - 1900, g.tm_mon, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec, 0])


def vol_date(t):
    return time.strftime("%Y%m%d%H%M%S", time.gmtime(t)).encode() + b"00\x00"


class Node:
    def __init__(self, name, path, is_dir, size=0):
        self.name, self.path, self.is_dir, self.size = name, path, is_dir, size
        self.kids = []
        self.parent = None
        self.iso_name = ""
        self.lba = {}        # "iso"/"jol" -> directory extent; "data" -> file extent
        self.dsize = {}


def scan(path, name, parent=None):
    n = Node(name, path, path.is_dir(), 0 if path.is_dir() else path.stat().st_size)
    n.parent = parent
    # WiiStation's libiso9660 (src/wii/fileBrowser/iso9660.c) reads a path table name (folders only) into
    # 128 bytes and keeps a name as UTF-8 in ISO_MAXPATHLEN (128) bytes with its NUL
    if n.is_dir and len(name.encode("utf-16-be")) > 128:
        sys.exit(f"folder name over 64 UCS-2 units (Joliet): {path}")
    if len(name.encode("utf-8")) > 127:
        sys.exit(f"name over 127 bytes as UTF-8 (WiiStation's libiso9660 would cut it): {path}")
    if n.size >= 1 << 32:
        sys.exit(f"file of 4 GiB or more (one ISO9660 extent): {path}")
    if n.is_dir:
        for e in sorted(path.iterdir(), key=lambda p: p.name):
            n.kids.append(scan(e, e.name, n))
    return n


def iso_names(node):
    used = set()
    for k in node.kids:
        stem, ext = os.path.splitext(k.name) if not k.is_dir else (k.name, "")
        stem = re.sub(r"[^A-Z0-9_]", "_", stem.upper()) or "_"
        ext = re.sub(r"[^A-Z0-9_]", "_", ext[1:].upper())[:3]
        base, i = stem[:8], 0
        while True:
            cand = base if k.is_dir else base + "." + ext
            if cand not in used:
                break
            i += 1
            tag = f"~{i}"
            base = stem[:8 - len(tag)] + tag
        used.add(cand)
        k.iso_name = cand + ("" if k.is_dir else ";1")
        if k.is_dir:
            iso_names(k)


def ident(node, kind):
    return node.name.encode("utf-16-be") if kind == "jol" else node.iso_name.encode("ascii")


def dir_record(extent, size, flags, name, when):
    n = len(name)
    pad = 1 if n % 2 == 0 else 0
    ln = 33 + n + pad
    return (bytes([ln, 0]) + both32(extent) + both32(size) + rec_date(when) + bytes([flags, 0, 0]) +
            both16(1) + bytes([n]) + name + b"\0" * pad)


def dir_size(node, kind):
    """Bytes of a directory's extent: records never straddle a sector."""
    pos = 0
    names = [b"\0", b"\1"] + sorted(ident(k, kind) for k in node.kids)    # dir_bytes' order
    for nm in names:
        ln = 33 + len(nm) + (1 if len(nm) % 2 == 0 else 0)
        if pos % SEC + ln > SEC:
            pos += SEC - pos % SEC
        pos += ln
    return (pos + SEC - 1) // SEC * SEC


def dir_bytes(node, kind, when):
    out = bytearray()

    def put(rec):
        if len(out) % SEC + len(rec) > SEC:
            out.extend(b"\0" * (SEC - len(out) % SEC))
        out.extend(rec)
    parent = node.parent or node
    put(dir_record(node.lba[kind], node.dsize[kind], 2, b"\0", when))
    put(dir_record(parent.lba[kind], parent.dsize[kind], 2, b"\1", when))
    for k in sorted(node.kids, key=lambda k: ident(k, kind)):
        if k.is_dir:
            put(dir_record(k.lba[kind], k.dsize[kind], 2, ident(k, kind), when))
        else:
            put(dir_record(k.lba["data"], k.size, 0, ident(k, kind), when))
    out.extend(b"\0" * (-len(out) % SEC))
    assert len(out) == node.dsize[kind], (node.name, len(out), node.dsize[kind])
    return bytes(out)


def all_dirs(root, kind):
    """Path table order: by level, then by parent's number, then by name."""
    order, level = [root], [root]
    while True:
        nxt = []
        for d in level:
            nxt += sorted((k for k in d.kids if k.is_dir), key=lambda k: ident(k, kind))
        if not nxt:
            return order
        order += nxt
        level = nxt


def path_table(root, kind, big):
    dirs = all_dirs(root, kind)
    num = {id(d): i + 1 for i, d in enumerate(dirs)}
    e = ">" if big else "<"
    out = bytearray()
    for d in dirs:
        nm = b"\0" if d is root else ident(d, kind)
        out += struct.pack("B B", len(nm), 0) + struct.pack(e + "I", d.lba.get(kind, 0)) + \
            struct.pack(e + "H", num[id(d.parent)] if d.parent else 1) + nm + (b"\0" if len(nm) % 2 else b"")
    return bytes(out)


def volume_descriptor(kind, label, root, total, ptsize, pt_l, pt_m, when):
    d = bytearray(SEC)
    d[0] = 1 if kind == "iso" else 2
    d[1:6] = b"CD001"
    d[6] = 1
    if kind == "jol":
        sp = " ".encode("utf-16-be")
        d[88:91] = b"%/E"
        d[8:40] = sp * 16
        d[40:72] = (label.encode("utf-16-be") + sp * 16)[:32]
        for off, n in ((190, 128), (318, 128), (446, 128), (574, 128), (702, 37), (739, 37), (776, 37)):
            d[off:off + n] = (sp * 64)[:n]
    else:
        d[8:40] = b" " * 32
        d[40:72] = label.encode("ascii").ljust(32, b" ")
        for off, n in ((190, 128), (318, 128), (446, 128), (574, 128), (702, 37), (739, 37), (776, 37)):
            d[off:off + n] = b" " * n
    d[80:88] = both32(total)
    d[120:124] = both16(1)
    d[124:128] = both16(1)
    d[128:132] = both16(SEC)
    d[132:140] = both32(ptsize)
    d[140:144] = struct.pack("<I", pt_l)
    d[148:152] = struct.pack(">I", pt_m)
    d[156:190] = dir_record(root.lba[kind], root.dsize[kind], 2, b"\0", when)
    d[813:830] = vol_date(when)          # created
    d[830:847] = vol_date(when)          # modified
    d[847:864] = b"0" * 16 + b"\0"       # never expires
    d[864:881] = vol_date(when)          # effective
    d[881] = 1
    return bytes(d)


def build(stage, out, label, folder):
    when = time.time()
    top = scan(stage, folder)
    top.name = folder
    root = Node("", stage, True)
    root.kids = [top]
    top.parent = root
    iso_names(root)
    dirs = {k: all_dirs(root, k) for k in ("iso", "jol")}
    for k in dirs:
        for d in dirs[k]:
            d.dsize[k] = dir_size(d, k)
    # layout: system area, 3 descriptors, 4 path tables, directories, file data
    lba = 16 + 3

    def sectors(n):
        return (n + SEC - 1) // SEC
    # path table size does not depend on lba values
    ptsize = {k: len(path_table(root, k, False)) for k in dirs}
    pt_lba = {}
    for k in ("iso", "jol"):
        pt_lba[k] = (lba, lba + sectors(ptsize[k]))
        lba += 2 * sectors(ptsize[k])
    for k in ("iso", "jol"):
        for d in dirs[k]:
            d.lba[k] = lba
            lba += d.dsize[k] // SEC
    files = []

    def walk(n):
        for k in n.kids:
            if k.is_dir:
                walk(k)
            else:
                files.append(k)
    walk(root)
    for f in files:
        f.lba["data"] = lba
        lba += sectors(f.size)
    total = lba
    if total * SEC > CAPACITY:
        sys.exit(f"{total * SEC:,} bytes do not fit a single-layer DVD ({CAPACITY:,})")
    hdr = bytearray(0x440)
    hdr[0:6] = b"GWSX01"
    hdr[0x1C:0x20] = bytes([0xC2, 0x33, 0x9F, 0x3D])
    hdr[0x20:0x20 + 36] = b"WiiStation DVD test (ISO9660 inside)"
    with open(out, "wb") as o:
        o.write(hdr + b"\0" * (16 * SEC - len(hdr)))
        o.write(volume_descriptor("iso", label, root, total, ptsize["iso"], *pt_lba["iso"], when))
        o.write(volume_descriptor("jol", label, root, total, ptsize["jol"], *pt_lba["jol"], when))
        o.write(b"\xff" + b"CD001\x01" + b"\0" * (SEC - 7))
        for k in ("iso", "jol"):
            for big in (False, True):
                b = path_table(root, k, big)
                o.write(b + b"\0" * (-len(b) % SEC))
        for k in ("iso", "jol"):
            for d in dirs[k]:
                o.write(dir_bytes(d, k, when))
        for f in files:
            assert o.tell() == f.lba["data"] * SEC
            with open(f.path, "rb") as fh:
                while True:
                    buf = fh.read(1 << 22)
                    if not buf:
                        break
                    o.write(buf)
            o.write(b"\0" * (-f.size % SEC))
        assert o.tell() == total * SEC
    print(f"wrote {out}: {total * SEC:,} bytes ({total * SEC / 2**20:.0f} MiB), {len(files)} files, label {label}")


# ---- verifier: reads the finished image with its own small parser -----------------------------------

def parse_dir(f, lba, size, kind):
    f.seek(lba * SEC)
    data = f.read(size)
    pos, out = 0, []
    while pos < size:
        ln = data[pos]
        if ln == 0:
            pos = (pos // SEC + 1) * SEC
            continue
        r = data[pos:pos + ln]
        ext, sz = struct.unpack("<I", r[2:6])[0], struct.unpack("<I", r[10:14])[0]
        nm = r[33:33 + r[32]]
        if nm not in (b"\0", b"\1"):
            nm = nm.decode("utf-16-be") if kind == "jol" else nm.decode("ascii")
            out.append((nm, ext, sz, bool(r[25] & 2)))
        pos += ln
    return out


def tree_files(f, lba, size, kind):
    """Every file of a tree as a sorted list of (extent, size): both trees must agree."""
    out = []
    for _nm, ext, sz, isd in parse_dir(f, lba, size, kind):
        out += tree_files(f, ext, sz, kind) if isd else [(ext, sz)]
    return sorted(out)


def sha(f, lba, size):
    h = hashlib.sha256()
    f.seek(lba * SEC)
    left = size
    while left:
        b = f.read(min(left, 1 << 22))
        h.update(b)
        left -= len(b)
    return h.hexdigest()


def sha_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as fh:
        while True:
            b = fh.read(1 << 22)
            if not b:
                return h.hexdigest()
            h.update(b)


def verify(img, stage, folder):
    bad = checked = 0
    with open(img, "rb") as f:
        for kind, vd in (("iso", 16), ("jol", 17)):
            f.seek(vd * SEC)
            d = f.read(SEC)
            assert d[1:6] == b"CD001", f"no {kind} descriptor"
            label = d[40:72].decode("utf-16-be" if kind == "jol" else "ascii").strip()
            rlba, rsize = struct.unpack("<I", d[158:162])[0], struct.unpack("<I", d[166:170])[0]
            print(f"{kind}: label {label!r}")
            if kind == "iso":
                iso_files = tree_files(f, rlba, rsize, "iso")
                continue
            # Joliet tree: real names, compare every file with the stage by size and sha256
            def walk(lba, size, src, rel):
                nonlocal bad, checked
                ents = {nm: (ext, sz, isd) for nm, ext, sz, isd in parse_dir(f, lba, size, "jol")}
                names = {p.name: p for p in src.iterdir()}
                if set(ents) != set(names):
                    print(f"BAD names in {rel}: only on disc {set(ents) - set(names)}, only in stage {set(names) - set(ents)}")
                    bad += 1
                for nm, p in names.items():
                    if nm not in ents:
                        continue
                    ext, sz, isd = ents[nm]
                    if p.is_dir():
                        walk(ext, sz, p, rel + nm + "/")
                    else:
                        checked += 1
                        ok = sz == p.stat().st_size and sha(f, ext, sz) == sha_file(p)
                        print(("ok  " if ok else "BAD ") + f"{sz:>14,} {rel}{nm}")
                        bad += not ok
            if tree_files(f, rlba, rsize, "jol") != iso_files:
                print("BAD: the ISO9660 tree and the Joliet tree hold different files")
                bad += 1
            rlist = parse_dir(f, rlba, rsize, "jol")
            assert [e[0] for e in rlist] == [folder], rlist
            walk(rlist[0][1], rlist[0][2], stage, folder + "/")
    print(f"verified {checked} files, {bad} bad")
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build")
    b.add_argument("stage", type=Path)
    b.add_argument("out", type=Path)
    b.add_argument("--label", required=True, help="Joliet allows 16 characters")
    b.add_argument("--folder", default="PSX Games")
    v = sub.add_parser("verify")
    v.add_argument("image", type=Path)
    v.add_argument("stage", type=Path)
    v.add_argument("--folder", default="PSX Games")
    a = ap.parse_args()
    if a.cmd == "build":
        if len(a.label) > 16 or not re.fullmatch(r"[A-Z0-9_]+", a.label):
            sys.exit("label: upper case letters, digits and _, at most 16 characters (Joliet)")
        build(a.stage, a.out, a.label, a.folder)
    else:
        sys.exit(1 if verify(a.image, a.stage, a.folder) else 0)


if __name__ == "__main__":
    main()
