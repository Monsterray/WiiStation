"""disc_serial_py_test.py - scripts/disc_serial.py (the PC's port of the Wii's serial rule), on the host.

    python tests/disc_serial_py_test.py      (or through unittest discover: one test, every check passed)

It runs the SYSTEM.CNF samples (tests/cd_boot_samples.tsv) and the name samples (tests/disc_name_samples.tsv)
that the C host tests run through the code the Wii runs, then builds disc images in every layout and format the
reader opens (real deflate for PBP and CISO blocks too, which the C host test cannot do: no zlib there) and
checks the answers the Wii's tests check. Exit status = the number of failed checks."""

import os
import pathlib
import random
import struct
import sys
import tempfile
import zlib

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "scripts"))
import disc_serial as ds  # noqa: E402

checks = failures = 0


def check(ok, what, got=None):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("FAIL: %s (got %r)" % (what, got))


def unescape(s):
    out, i = bytearray(), 0
    while i < len(s):
        if s[i] == "\\" and s[i + 1:i + 2] == "x" and len(s) >= i + 4:        # \xNN, as the C test reads it
            out.append(int(s[i + 2:i + 4], 16))
            i += 4
            continue
        if s[i] == "\\" and i + 1 < len(s):
            i += 1
            out.append({"r": 13, "n": 10, "t": 9, "0": 0}.get(s[i], ord(s[i])))
        else:
            out += s[i].encode("latin-1")
        i += 1
    return bytes(out)


def rows(name):
    for line in (HERE / name).read_text(encoding="latin-1").splitlines():
        if line and not line.startswith("#"):
            yield line.split("\t")


# ---- the shared samples ----

n = 0
for r in rows("cd_boot_samples.tsv"):
    name, text, found = r[0], unescape(r[1]), int(r[2])
    got = ds.boot_parse(text)
    want = (unescape(r[3]).decode("latin-1"), r[4], bool(int(r[5]))) if found else None
    check(got == want, "cnf: " + name, got)
    n += 1
check(n >= 35, "cnf sample rows", n)
n = 0
for r in rows("disc_name_samples.tsv"):
    got = ds.name_serial(r[0])
    check(got == (r[1] if len(r) > 1 and r[1] else None), "name: " + r[0], got)
    n += 1
check(n >= 10, "name sample rows", n)
n = 0
for r in rows("game_id_samples.tsv"):
    name, path, text, src, sid = r[0], unescape(r[1]).decode("latin-1"), unescape(r[2]), r[3], r[4]
    path = None if path == "-" else path
    disc = None if text == b"-" else (None, "SLUS99999", False) if text == b"PSXEXE" else ds.boot_parse(text)
    if disc and disc[0] is not None:
        disc = (disc[0], disc[1], disc[2])
    got = ds.game_id(path, disc)
    check(got == (src, None if sid == "-" else sid), "id: " + name, got)
    n += 1
check(n >= 18, "game id sample rows", n)
for s, std in (("SCUS94423", 1), ("sCUS94183", 1), ("PADTESTEX", 0), ("Homebrew", 0), ("SLUS99999", 1), ("SCUS9442", 0),
               ("SCUS944231", 0), ("", 0), (None, 0)):
    check(ds.serial_is_standard(s) == bool(std), "standard shape " + repr(s))


# the path rules of cue sheets and playlists (tests/disc_path_cases.tsv, also run by the Wii's C test)
def unescape_str(s):
    return unescape(s).decode("latin-1")


counts = {"cuename": 0, "cuepaths": 0, "m3u": 0}
for r in rows("disc_path_cases.tsv"):
    kind = r[0]
    counts[kind] += 1
    if kind == "cuename":
        want_name = None if r[2] == "-" else unescape_str(r[2])
        got = ds._cue_file_name(unescape_str(r[1]))
        check(got == want_name, "cuename: " + r[1], got)
    elif kind == "cuepaths":
        want_c = [] if r[3] == "-" else unescape_str(r[3]).split("|")
        got = ds._cue_paths(unescape_str(r[1]), unescape_str(r[2]))
        check(got == want_c, "cuepaths: " + r[2], got)
    elif kind == "m3u":
        logical, text, want_first = unescape_str(r[1]), unescape(r[2]), unescape_str(r[3])
        dev, _, rest = logical.partition(":")
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            pl = root / rest.lstrip("/")
            pl.parent.mkdir(parents=True, exist_ok=True)
            pl.write_bytes(text)
            got = ds._m3u_first(pl, root)
            if want_first == "-":
                check(got is None, "m3u: " + r[2], got)
            else:
                want_dev, _, want_rest = want_first.partition(":")
                check(got == root / want_rest.lstrip("/"), "m3u: " + r[2], got)
check(counts["cuename"] >= 10 and counts["cuepaths"] >= 8 and counts["m3u"] >= 12, "path case rows", counts)


# ---- images ----

def put(b, off, v, fmt="<I"):
    struct.pack_into(fmt, b, off, v)


def make_volume(cnf, count=32):
    sec = [bytearray(2048) for _ in range(count)]
    pvd, d = sec[16], sec[20]
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[156] = 34
    put(pvd, 158, 20)
    put(pvd, 166, 2048)
    r = 0
    for rec_len, nl, name, lba, size in ((34, 1, b"\0", 20, 2048), (34, 1, b"\1", 20, 2048), (40, 7, b"OTHER.X", 25, 10),
                                         (46, 12, b"SYSTEM.CNF;1", 22, len(cnf))):
        d[r] = rec_len
        d[r + 32] = nl
        d[r + 33:r + 33 + nl] = name
        put(d, r + 2, lba)
        put(d, r + 10, size)
        r += rec_len
    sec[22][:len(cnf)] = cnf
    return sec


def frames(sec, stride, off):
    out = bytearray()
    for s in sec:
        fr = bytearray(b"\xaa" * stride)
        if stride in (2352, 2448, 2336):
            fr[:12] = b"\0\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\0"[:12]
        fr[off:off + 2048] = s
        out += fr
    return bytes(out)


def raw_sector(s):
    """one 2352-byte MODE1 sector holding the 2048 data bytes at 16"""
    return bytes(12) + bytes(4) + bytes(s) + bytes(2352 - 16 - 2048)


def ciso(sec, mode, bad_block=None, short_block=None):
    """mode 0: deflated blocks, 1: stored blocks, 2: no last index entry (to the end of the file)"""
    blocks = []
    for s in sec:
        raw = raw_sector(s)
        if mode == 1:
            blocks.append((raw, True))
        else:
            c = zlib.compressobj(9, zlib.DEFLATED, -15)
            blocks.append((c.compress(raw) + c.flush(), False))
    if bad_block is not None:
        blocks[bad_block] = (b"\xff" * 40, False)           # no deflate stream
    if short_block is not None:                             # a valid stream that ends before the block is full
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        blocks[short_block] = (c.compress(raw_sector(sec[short_block])[:300]) + c.flush(), False)
    head = 24 + 4 * (len(sec) + (0 if mode == 2 else 1))
    idx, body, at = [], b"", head
    for data, stored in blocks:
        idx.append(at | (0x80000000 if stored else 0))
        body += data
        at += len(data)
    idx.append(at)
    if mode == 2:
        idx = idx[:-1]
    h = b"CISO" + struct.pack("<IQIBBH", 24, len(sec) * 2352, 2352, 1, 0, 0)
    return h + struct.pack("<%dI" % len(idx), *idx) + body


def pbp(sec, disc_id=None, noimage=False):
    """a PBP with a deflated (or, for incompressible blocks, stored) PSISOIMG00 image and an optional SFO"""
    img = 0x1000
    sfo = b""
    if disc_id:
        sfo = bytearray(0x80)
        sfo[:4] = b"\0PSF"
        put(sfo, 8, 0x30)
        put(sfo, 12, 0x40)
        put(sfo, 16, 1)
        sfo[0x30:0x38] = b"DISC_ID\0"
        sfo[0x40:0x40 + len(disc_id)] = disc_id.encode()
        sfo = bytes(sfo)
    head = bytearray(0x28)
    head[:4] = b"\0PBP"
    put(head, 8, 0x28)
    put(head, 12, 0x28 + len(sfo))
    put(head, 0x24, img)
    out = bytearray(head) + sfo
    out += bytes(img - len(out))
    if noimage:
        return bytes(out)
    nblocks = (len(sec) + 15) // 16
    table, data = bytearray(), bytearray()
    for b in range(nblocks):
        raw = b"".join(raw_sector(s) for s in sec[b * 16:b * 16 + 16])
        raw += bytes(16 * 2352 - len(raw))
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        z = c.compress(raw) + c.flush()
        if len(z) >= len(raw):
            z = raw
        table += struct.pack("<II", len(data), len(z)) + bytes(24)
        data += z
    image = bytearray(b"PSISOIMG00" + bytes(0x4000 - 10)) + table
    image += bytes(0x100000 - len(image)) + data
    return bytes(out) + bytes(image)


tmp = tempfile.TemporaryDirectory()
D = pathlib.Path(tmp.name)


def write(name, data):
    p = D / name
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data) if isinstance(data, bytes) else p.write_text(data)
    return p


def want(path, serial, what):
    state, got = ds.read_serial(path)
    check(got == serial and (state == ds.FOUND) == bool(serial), what, (state, got))


cnf = b"BOOT = cdrom:\\SCUS_942.44;1\r\n"
vol = make_volume(cnf)

# plain images, every layout the Wii tries
for ext in ("bin", "iso", "img", "mdf"):
    for stride, off in ((2048, 0), (2352, 16), (2352, 24), (2336, 8), (2448, 24)):
        p = write("plain/a_%d_%d.%s" % (stride, off, ext), frames(vol, stride, off))
        want(p, "SCUS94244", "%s %d/%d" % (ext, stride, off))
write("sheets/Game.bin", frames(vol, 2352, 24))
want(write("sheets/Game.cue", 'FILE "Game.bin" BINARY\r\n  TRACK 01 MODE2/2352\r\n'), "SCUS94244", "cue")
want(write("sheets/NoQ.cue", "FILE Game.bin BINARY\n"), "SCUS94244", "cue, no quotes")
write("sheets/sub/Deep.bin", frames(vol, 2352, 24))
want(write("sheets/Deep.cue", 'FILE "sub\\Deep.bin" BINARY\n'), "SCUS94244", "cue, folder in the name")
want(write("sheets/Moved.cue", 'FILE "gone/Game.bin" BINARY\n'), "SCUS94244", "cue, the base name beside it")
want(write("sheets/Gone.cue", 'FILE "gone.bin" BINARY\n'), None, "cue, missing data")
write("sheets/G2.img", frames(vol, 2352, 16))
want(write("sheets/G2.ccd", "[CloneCD]\n"), "SCUS94244", "ccd + img")
write("sheets/G3.bin", frames(vol, 2352, 16))
want(write("sheets/G3.ccd", "[CloneCD]\n"), "SCUS94244", "ccd + bin")
write("sheets/G4.mdf", frames(vol, 2352, 24))
want(write("sheets/G4.mds", "MEDIA"), "SCUS94244", "mds + mdf")
write("sheets/G5.bin", frames(vol, 2352, 24))
want(write("sheets/G5.toc", 'CD_ROM_XA\nTRACK MODE2_RAW\nDATAFILE "G5.bin"\n'), "SCUS94244", "toc")
want(write("sheets/list.m3u", "# disc list\nGame.cue\nOther.cue\n"), "SCUS94244", "m3u, first disc")

# PBP: deflated blocks, the SFO only when the image cannot be read
want(write("pbp/a.pbp", pbp(vol)), "SCUS94244", "pbp, deflated blocks")
rnd = random.Random(7)
noisy = [bytearray(s) for s in vol]
for s in noisy[24:]:
    s[:] = bytes(rnd.getrandbits(8) for _ in range(2048))
want(write("pbp/b.pbp", pbp(vol)), "SCUS94244", "pbp, same")
want(write("pbp/noisy.pbp", pbp(noisy)), "SCUS94244", "pbp, a stored block")
home = make_volume(b"BOOT = cdrom:\\PADTEST.EXE;1\r\n")
want(write("pbp/c.pbp", pbp(home, "SLUS00506")), None, "pbp: a readable homebrew image is no serial, not the SFO's")
want(write("pbp/d.pbp", pbp(vol, "SLUS00506")), "SCUS94244", "pbp: the image beats the SFO")
want(write("pbp/e.pbp", pbp(vol, "SLUS-00506", noimage=True)), "SLUS00506", "pbp: SFO when the image cannot be read")
want(write("pbp/f.pbp", pbp(vol, None, noimage=True)), None, "pbp: nothing to read")

# CISO (.cbn and .cbin), real deflate
for mode, what in ((0, "deflated"), (1, "stored"), (2, "no last index entry")):
    for ext in ("cbn", "cbin"):
        want(write("ciso/%d.%s" % (mode, ext), ciso(vol, mode)), "SCUS94244", "%s %s" % (ext, what))
want(write("ciso/bad.cbin", ciso(vol, 0, bad_block=16)), None, "cbin: a block that cannot inflate is unreadable")
want(write("ciso/short.cbin", ciso(vol, 0, short_block=16)), None, "cbin: a deflate block that ends short is unreadable")
want(write("ciso/cut.cbn", b"CISO"), None, "cbn too short")

# the decision: the disc wins, the name only when the disc gives no standard serial
p = write("lying/Crash Bandicoot 3 [SLUS-94244].bin", frames(vol, 2352, 24))
check(ds.serial_of(p) == "SCUS94244", "the disc beats a lying name", ds.serial_of(p))
p = write("lying/Crash Bandicoot 3 [SLUS-94244].cbin", ciso(vol, 0))
check(ds.serial_of(p) == "SCUS94244", "cbin: the disc beats a lying name", ds.serial_of(p))
hb = frames(home, 2048, 0)
p = write("lying/Homebrew [SLUS-00892].bin", hb)
check(ds.serial_of(p) == "SLUS00892", "homebrew disc: the name's serial", ds.serial_of(p))
p = write("lying/Homebrew plain.bin", hb)
check(ds.serial_of(p) is None, "homebrew without a serial in its name has none", ds.serial_of(p))
p = write("lying/Gone [SLUS-00892].cue", 'FILE "gone.bin" BINARY\n')
check(ds.serial_of(p) == "SLUS00892", "unreadable disc: the name is used", ds.serial_of(p))
p = write("lying/Gone too.cue", 'FILE "gone.bin" BINARY\n')
check(ds.serial_of(p) is None, "unreadable disc, no name serial", ds.serial_of(p))
p = write("lying/Odd [SLUS-00892].xyz", "x")
check(ds.serial_of(p) == "SLUS00892", "a format not read here: the name", ds.serial_of(p))
p = write("Frogger [SLUS-00506]/disc.cue", 'FILE "disc.bin" BINARY\n')
check(ds.serial_of(p) == "SLUS00506", "the folder's name", ds.serial_of(p))

# a boot file in a folder and in lower case (PaRappa), through a real volume
pa = make_volume(b"BOOT = cdrom:\\scus_941.83;1\r\n")
check(ds.read_serial(write("pa.iso", frames(pa, 2048, 0))) == (ds.FOUND, "SCUS94183"), "lower case boot file")
pa = make_volume(b"BOOT = cdrom:\\EXE\\SLES_001.23;1\r\n")
check(ds.read_serial(write("pb.iso", frames(pa, 2048, 0))) == (ds.FOUND, "SLES00123"), "boot file in a folder")


# ---- hostile directories (the same cases as tests/disc_serial_test.c) ----

def mem(sec):
    return lambda lba: bytes(sec[lba]) if lba < len(sec) else b""


def fill_dir(d, frm, to):
    while frm < to:
        k = min(to - frm, 31)
        d[frm:frm + k] = bytes(k)
        d[frm] = k
        frm += k


v = make_volume(cnf)
v[20][34 + 34 + 40] = 40
check(ds.serial_from_frames(mem(v))[0] == ds.NONE, "hostile record: a name longer than its record")
v = make_volume(cnf)
fill_dir(v[20], 0, 2015)
v[20][2015] = 33
v[20][2015 + 32] = 10
check(ds.serial_from_frames(mem(v))[0] == ds.NONE, "hostile record: a name at the sector's end")
v = make_volume(cnf)
fill_dir(v[20], 0, 2000)
v[20][2000] = 200
v[20][2000 + 32] = 12
v[20][2000 + 33:2000 + 45] = b"SYSTEM.CNF;1"
put(v[20], 2000 + 2, 22)
put(v[20], 2000 + 10, 30)
check(ds.serial_from_frames(mem(v))[0] == ds.NONE, "hostile record: a record longer than the sector")
v = make_volume(cnf, 40)
put(v[16], 158, 30)
put(v[16], 166, 5 * 2048)
v[34][:] = v[20]
for s in range(30, 34):
    fill_dir(v[s], 0, 2048)
check(ds.serial_from_frames(mem(v))[0] == ds.UNREADABLE, "root directory longer than the part read: unreadable")
put(v[16], 166, 4 * 2048)
check(ds.serial_from_frames(mem(v))[0] == ds.NONE, "root of exactly the part read, no SYSTEM.CNF")

# ---- the loader's path handling, end to end (cdimg_util.c cd_cue_paths, m3u.c; the shared rows are above) ----
pv = frames(vol, 2048, 0)
write("card/games/Disc.bin", pv)
write("card/games/Disc.cue", 'FILE "Disc.bin" BINARY\r\n')
write("card/isos/Abs.bin", pv)
want(write("card/isos/Abs.cue", 'FILE "C:\\Rips\\Old PC\\Abs.bin" BINARY\r\n'), "SCUS94244", "cue: an absolute FILE path uses the base name beside the cue")
want(write("card/isos/Abs2.cue", 'FILE "/mnt/rips/Abs.bin" BINARY\r\n'), "SCUS94244", "cue: a slash path uses the base name beside the cue")
want(write("card/isos/Gone.cue", 'FILE "C:\\Rips\\Nothing.bin" BINARY\r\n'), None, "cue: an absolute path with no file beside the cue")
write("card/isos/My Game 1.bin", pv)
want(write("card/isos/Spaces.cue", "FILE My Game 1.bin BINARY\r\n  TRACK 01 MODE1/2048\r\n"), "SCUS94244", "cue: an unquoted FILE name with spaces")
want(write("card/isos/Upper.cue", "file My Game 1.bin binary\r\n"), "SCUS94244", "cue: file and binary in lower case")
write("card/isos/Pok\u00e9mon.bin", pv)
want(write("card/isos/Poke.cue", 'FILE "Pok\u00e9mon.bin" BINARY\r\n'.encode("utf-8")), "SCUS94244", "cue: a UTF-8 name, whatever PYTHONUTF8 says")
want(write("card/isos/Plain.m3u", b"\xef\xbb\xbfAbs.cue\r\nAbs2.cue\r\n"), "SCUS94244", "m3u: UTF-8 byte order mark, CRLF")
want(write("card/isos/Cr.m3u", b"#EXTM3U\r  Abs.cue \tAbs2.cue"), None, "m3u: CR ends a line, spaces and tabs inside one are part of the name")
want(write("card/isos/Cr2.m3u", b"#EXTM3U\r  Abs.cue \t\rAbs2.cue"), "SCUS94244", "m3u: CR line ends, spaces and tabs around the entry")
for entry in ("sd:/games/Disc.cue", "usb:/games/Disc.cue", "/games/Disc.cue", "\\games\\Disc.cue"):
    pl = write("card/isos/Dev.m3u", ("\ufeff#EXTM3U\r\n" + entry + "\r\n").encode("utf-8"))
    state, got = ds.read_serial(pl, D / "card")
    check(got == "SCUS94244", "m3u: an entry from the card's root: " + entry, (state, got))
state, got = ds.read_serial(write("card/isos/Dvd.m3u", "dvd:/games/Disc.cue\n"), D / "card")
check(state == ds.UNREADABLE, "m3u: another device is not on the card", (state, got))
state, got = ds.read_serial(write("card/isos/Nul.m3u", b"\0Abs.cue\n"), D / "card")
check(state == ds.UNREADABLE, "m3u: the text ends at a NUL", (state, got))
check(ds.serial_of(D / "card/isos/Dev.m3u") is None, "m3u: an entry from the root without a root is the drive's, not found")
check(ds.serial_of(write("card/isos/Dev SLUS-00892.m3u", "sd:/games/Disc.cue\n"), D / "card") == "SCUS94244",
      "serial_of passes the card root")

# ---- the format lists are the table's (cd_formats.c): no list of its own that could drift ----
import re  # noqa: E402
ROOT = pathlib.Path(__file__).resolve().parent.parent
table = re.findall(r'\{\s*"([a-z0-9]+)",\s*"[A-Za-z0-9]+",\s*CDF_([A-Z_]+)', (ROOT / "src/features/disc/cd_formats.c").read_text(encoding="utf-8"))
readable = {e for e, role in table if role not in ("UNSUPPORTED", "EXE")}   # a disc this reader opens
check(len(table) == 21 and readable, "cd_formats.c rows parsed", len(table))
check(set(ds.FORMATS) == readable, "disc_serial.py FORMATS = the table's readable formats", sorted(set(ds.FORMATS) ^ readable))
c_src = (ROOT / "src/wii/fileBrowser/disc_serial.c").read_text(encoding="utf-8")
body = c_src[c_src.index("static int open_serial("):c_src.index("int ds_read_serial(")]
c_read = set(re.findall(r'strcasecmp\(e, "([a-z0-9]+)"\)', body))
check(c_read == readable, "disc_serial.c open_serial reads the table's readable formats", sorted(c_read ^ readable))

tmp.cleanup()
if __name__ == "__main__":
    print("disc_serial_py: %d checks, %d failed" % (checks, failures))
    sys.exit(1 if failures else 0)

import unittest  # noqa: E402


class DiscSerialPy(unittest.TestCase):
    """unittest discover imports this file: the checks above ran on import (each failure printed a FAIL line)."""

    def test_every_check_passed(self):
        self.assertGreaterEqual(checks, 200, "fewer checks ran than the file has")
        self.assertEqual(failures, 0, "%d of %d checks failed (FAIL lines above)" % (failures, checks))
