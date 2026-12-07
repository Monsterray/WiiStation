"""disc_serial.py -- a PS1 game's serial on the PC, by the rule the Wii uses (a port, not a second rule).

The Wii has one rule: cd_boot.c (the SYSTEM.CNF boot line -> the boot file's name -> "SCUS94423"), used by the
emulator (the id that keys per-game files, Local/Test achievement sets) and by the explorer's cover lookup through
src/wii/fileBrowser/disc_serial.c (ds_game_serial). This file follows both, line for line, so the art the PC
saves is under the key the Wii looks up:

  1. the disc: the volume's SYSTEM.CNF (cd_boot_parse), read from cue/bin, iso, img/ccd, mdf/mds, toc, m3u (its
     first disc), pbp (the first disc's image), cbn/cbin (CISO), chd (through chdman). A boot file whose name is
     not four letters and five digits (a homebrew EXE) is not a standard serial.
  2. (game_id below is cd_game_id, the one rule) only when the disc gives no standard serial (it cannot be read, or it boots a homebrew file): the serial in
     the file's or its folder's name, if it has one ("Game [SLUS-00892].cue").
  3. otherwise none. PARAM.SFO's DISC_ID of a PBP is used only when the image inside cannot be read at all.

tests/cd_boot_samples.tsv holds the SYSTEM.CNF samples that tests/cd_boot_test.c runs through the C rule and
tests/disc_serial_py_test.py runs through this one.

    python scripts/disc_serial.py FILE...      prints "SERIAL  FILE" (or "-" when none)"""

import pathlib
import re
import struct
import subprocess
import sys
import tempfile
import time
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import tools  # noqa: E402

# disc image formats (cd_formats.c): the extensions this reader opens
FORMATS = ("cue", "chd", "pbp", "iso", "ccd", "mds", "toc", "cbn", "cbin", "img", "bin", "mdf", "m3u")
STRIDES = (2352, 2048, 2448, 2336)          # raw_serial
OFFS = (0, 16, 24, 8)                       # where the 2048 data bytes sit in a frame
ROOT_SECTORS = 4                            # the part of the root directory that is read
# (not found / cannot read) the explorer's three answers, as ds_serial_from_frames: 1, 0, -1
FOUND, NONE, UNREADABLE = 1, 0, -1


# ---- cd_boot.c: SYSTEM.CNF text -> boot file and serial ----

def _is_space(c):
    return c in b" \t\r\n\0"


def _match_ci(s, i, lit):
    """True when the bytes at s[i:] begin with the lower-case literal, in any case."""
    return s[i:i + len(lit)].lower() == lit


def _cdrom_device(s, i):
    """Bytes used by 'cdrom', digits and the colon at s[i:], 0 when it is not a cdrom device."""
    if not _match_ci(s, i, b"cdrom"):
        return 0
    k = 5
    while i + k < len(s) and 48 <= s[i + k] <= 57:
        k += 1
    return k + 1 if i + k < len(s) and s[i + k] == 58 else 0


def _boot_line_value(s):
    """The offset just after the 'cdrom:' of a 'BOOT = cdrom:' line (s is the line), 0 when it is not that line."""
    i, n = 0, len(s)
    while i < n and s[i] in b" \t":
        i += 1
    if not _match_ci(s, i, b"boot"):
        return 0
    i += 4
    while i < n and s[i] in b" \t":
        i += 1
    if i >= n or s[i] != 61:                # '='
        return 0
    i += 1
    while i < n and s[i] in b" \t":
        i += 1
    k = _cdrom_device(s, i)
    return i + k if k else 0


def _find_value(text):
    """Where the boot file's name starts: after the colon of the BOOT line's 'cdrom:', else of any 'cdrom:'."""
    n = len(text)
    line = 0
    while line < n and text[line]:
        end = line
        while end < n and text[end] and text[end] not in b"\r\n":
            end += 1
        v = _boot_line_value(text[line:end])
        if v:
            return line + v
        line = end
        while line < n and text[line] in b"\r\n":
            line += 1
    i = 0
    while i < n and text[i]:
        v = _cdrom_device(text, i)
        if v:
            return i + v
        i += 1
    return -1


def _boot_serial(exe):
    """cd_boot.c serial_of: (serial, standard) of the boot file's name (the part after the last backslash)."""
    name = exe[exe.rfind(b"\\") + 1:]
    k = name.find(b";")
    if k >= 0:
        name = name[:k]
    s = bytes(c for c in name if c < 128 and chr(c).isalnum()).upper()[:63]
    standard = len(s) >= 9 and s[:4].isalpha() and s[4:9].isdigit()
    if standard or s:
        return s[:9].decode("ascii"), standard
    return "SLUS99999", False


def boot_parse(text):
    """cd_boot_parse: SYSTEM.CNF bytes -> (boot file, serial, standard) or None when there is no boot file."""
    i = _find_value(text)
    if i < 0:
        return None
    n = len(text)
    while i < n and text[i] in b" \t\\/":
        i += 1
    exe = bytearray()
    while i < n and not _is_space(text[i]) and len(exe) < 255:      # CD_BOOT_EXE_MAX - 1
        exe.append(92 if text[i] == 47 else text[i])
        i += 1
    if not exe:
        return None
    serial, standard = _boot_serial(bytes(exe))
    return bytes(exe).decode("latin-1"), serial, standard


def _boot_standard(text):
    """boot_serial in disc_serial.c: the standard serial of a SYSTEM.CNF, else None (homebrew, odd names)."""
    b = boot_parse(text)
    return b[1] if b and b[2] else None


# ---- disc_serial.c: from the names ----

def _serial_in(s):
    """serial_in: four letters, an optional '-', '_' or ' ', five digits, standing alone; starts with S or P."""
    for p in range(len(s)):
        if (p and s[p - 1].isalnum() and s[p - 1].isascii()) or s[p].upper() not in "SP":
            continue
        if not all(c.isascii() and c.isalpha() for c in s[p:p + 4]) or len(s[p:p + 4]) < 4:
            continue
        q = p + 4
        if q < len(s) and s[q] in "-_ ":
            q += 1
        d = s[q:q + 5]
        if len(d) < 5 or not all(c in "0123456789" for c in d):
            continue
        if q + 5 < len(s) and s[q + 5].isascii() and s[q + 5].isalnum():
            continue
        return s[p:p + 4].upper() + d
    return None


def name_serial(path):
    """ds_name_serial: the serial in the file's name, else in its folder's name."""
    parts = re.split(r"[\\/]", str(path))
    base = parts[-1]
    return _serial_in(base) or (_serial_in(parts[-2]) if len(parts) > 1 and parts[-2] else None)


# ---- disc_serial.c: the volume (ds_serial_from_frames) ----

def serial_from_frames(rd):
    """rd(lba) -> the bytes of one raw sector frame (b'' when it cannot be read).
    -> (FOUND, serial), (NONE, None) for a volume without a standard serial, (UNREADABLE, None)."""
    frame = rd(16)
    if len(frame) < 2048:
        return UNREADABLE, None
    off = next((o for o in OFFS if o + 2048 <= len(frame) and frame[o] == 1 and frame[o + 1:o + 6] == b"CD001"), None)
    if off is None:
        return UNREADABLE, None
    pvd = frame[off:off + 2048]
    root_lba, root_size = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]
    capped = root_size > ROOT_SECTORS * 2048
    root_size = min(root_size, ROOT_SECTORS * 2048)
    sector = 0
    while sector * 2048 < root_size:
        frame = rd(root_lba + sector)
        if len(frame) < off + 2048:
            return UNREADABLE, None
        d, pos = frame[off:off + 2048], 0
        while pos < 2048:
            n = d[pos]
            if n == 0:                      # records do not cross a sector: on to the next one
                break
            # a record that holds a 10-byte name and lies inside the sector, the name inside the record
            if (n >= 33 + 10 and pos + n <= 2048 and d[pos + 32] >= 10 and 33 + d[pos + 32] <= n
                    and d[pos + 33:pos + 43].upper() == b"SYSTEM.CNF"):
                lba, size = struct.unpack_from("<I", d, pos + 2)[0], struct.unpack_from("<I", d, pos + 10)[0]
                frame = rd(lba)
                if len(frame) < off + 2048:
                    return UNREADABLE, None
                s = _boot_standard(frame[off:off + min(size, 2048)])
                return (FOUND, s) if s else (NONE, None)
            pos += n
        sector += 1
    return (UNREADABLE, None) if capped else (NONE, None)


# ---- images in a plain file ----

def _raw_reader(f, stride):
    want = min(stride, 2352)

    def rd(lba):
        f.seek(lba * stride)
        return f.read(want)
    return rd


def _raw_serial(f):
    for stride in STRIDES:
        r = serial_from_frames(_raw_reader(f, stride))
        if r[0] != UNREADABLE:
            return r
    return UNREADABLE, None


# ---- PBP ----

def _inflate(blob, size):
    try:
        out = zlib.decompressobj(-15).decompress(blob)
    except zlib.error:
        return None
    return out if len(out) >= size else None


def _pbp_disc_id(f, head):
    """DISC_ID in PARAM.SFO: 'SLUS00506' or 'SCUS-94227' -> 'SLUS00506'."""
    at, icon = struct.unpack_from("<II", head, 8)
    if icon <= at:
        return None
    f.seek(at)
    sfo = f.read(min(icon - at, 1024))
    if len(sfo) < 20 or sfo[:4] != b"\0PSF":
        return None
    keys, data, count = struct.unpack_from("<III", sfo, 8)
    for k in range(count):
        if 20 + 16 * (k + 1) > len(sfo):
            break
        koff = sfo[20 + 16 * k] | sfo[21 + 16 * k] << 8
        doff = struct.unpack_from("<I", sfo, 20 + 16 * k + 12)[0]
        if sfo[keys + koff:keys + koff + 8] == b"DISC_ID\0" and data + doff + 9 <= len(sfo):
            raw = sfo[data + doff:data + doff + 20].split(b"\0")[0]
            v = bytes(c for c in raw if chr(c).isalnum()).upper().decode("ascii", "replace")
            return v[:9] if len(v) >= 9 and v[0].isalpha() and v[4].isdigit() else None
    return None


def _pbp_serial(path):
    with open(path, "rb") as f:
        head = f.read(0x28)
        if len(head) < 0x28 or head[:4] != b"\0PBP":
            return UNREADABLE, None
        img = struct.unpack_from("<I", head, 0x24)[0]

        def image_serial():
            f.seek(img_at[0])
            if f.read(16)[:10] != b"PSISOIMG00":
                return UNREADABLE, None
            cache = {}

            def rd(lba):
                block = lba >> 4
                if block not in cache:
                    f.seek(img_at[0] + 0x4000 + 32 * block)
                    e = f.read(8)
                    cache.clear()
                    cache[block] = None
                    if len(e) == 8:
                        off, size = struct.unpack("<II", e)
                        f.seek(img_at[0] + 0x100000 + off)
                        blob = f.read(size)
                        if size and len(blob) == size and size <= 16 * 2352 + 128:
                            cache[block] = blob if size == 16 * 2352 else _inflate(blob, 16 * 2352)
                if cache[block] is None:
                    return b""
                return cache[block][(lba & 15) * 2352:(lba & 15) * 2352 + 2352]
            return serial_from_frames(rd)

        img_at = [img]
        f.seek(img)
        sig = f.read(16)
        if sig[:10] == b"PSTITLEIMG":      # several discs: the first one's image
            f.seek(img + 0x200)
            tab = f.read(4)
            if len(tab) == 4 and struct.unpack("<I", tab)[0]:
                img_at[0] = img + struct.unpack("<I", tab)[0]
        r = image_serial()
        if r[0] == UNREADABLE:              # the SFO only when the image cannot be read at all
            v = _pbp_disc_id(f, head)
            if v:
                return FOUND, v
        return r


# ---- CBN / CBIN (CISO) ----

def _ciso_serial(path):
    with open(path, "rb") as f:
        h = f.read(24)
        if len(h) < 24 or h[:4] != b"CISO":
            return UNREADABLE, None
        head = struct.unpack_from("<I", h, 4)[0] or 24
        total = struct.unpack_from("<Q", h, 8)[0]
        bsize = struct.unpack_from("<I", h, 16)[0]
        align = h[21]
        if not bsize or bsize % 2352 or bsize > 16 * 2352 or align >= 16:
            return UNREADABLE, None
        blocks = total // bsize
        f.seek(0, 2)
        flen = f.tell()
        cache = {}

        def rd(lba):
            at = lba * 2352
            block = at // bsize
            if block not in cache:
                cache.clear()
                cache[block] = None
                if block < blocks:
                    f.seek(head + 4 * block)
                    e = f.read(8)
                    if len(e) >= 4:
                        a = struct.unpack_from("<I", e, 0)[0]
                        start = (a & 0x7FFFFFFF) << align
                        end = (struct.unpack_from("<I", e, 4)[0] & 0x7FFFFFFF) << align if len(e) == 8 else flen
                        size = end - start
                        if 0 < size <= 16 * 2352 + 128:
                            f.seek(start)
                            blob = f.read(size)
                            if len(blob) == size:
                                if a & 0x80000000:
                                    cache[block] = blob if size == bsize else None
                                else:
                                    cache[block] = _inflate(blob, bsize)
            if cache[block] is None:
                return b""
            return cache[block][at % bsize:at % bsize + 2352]
        return serial_from_frames(rd)


# ---- CHD (through chdman) ----

def _chd_serial(path):
    chdman = tools.get("CHDMAN", required=False)
    if not chdman:
        return UNREADABLE, None
    # chdman extractcd has no sector range and writes the .bin front to back in chunks, with no preallocation,
    # and SYSTEM.CNF sits in the first sectors: read the growing .bin and stop chdman as soon as the volume
    # answers (a sector past the written end reads as short, which is "unreadable, wait for more"), instead of
    # unpacking the whole disc (2026-11-22: 150 MB CHD, ~11 s -> ~3 s).
    with tempfile.TemporaryDirectory() as tmp:
        cue, bin_ = pathlib.Path(tmp) / "d.cue", pathlib.Path(tmp) / "d.bin"
        proc = subprocess.Popen([chdman, "extractcd", "-i", str(path), "-o", str(cue), "-ob", str(bin_)],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            seen = -1
            while True:
                done = proc.poll() is not None
                size = bin_.stat().st_size if bin_.exists() else 0
                if size != seen or done:
                    seen = size
                    if size:
                        try:
                            with open(bin_, "rb") as f:
                                r = _raw_serial(f)
                        except OSError:
                            r = (UNREADABLE, None)
                        if r[0] != UNREADABLE:
                            return r
                if done:
                    return (UNREADABLE, None)
                time.sleep(0.05)
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.wait()


# ---- by the file's extension (open_serial) ----

def _exists_ci(p):
    """The file at p, also when only the case of its name differs (the Wii's FAT is case-blind)."""
    if p.is_file():
        return p
    try:
        for q in p.parent.iterdir():
            if q.name.lower() == p.name.lower() and q.is_file():
                return q
    except OSError:
        pass
    return None


def _text(raw):
    """Bytes of a sheet or playlist -> str, whatever PYTHONUTF8 or the locale say: UTF-8, else one byte per
    character (the Wii reads bytes)."""
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        return raw.decode("latin-1")


_SP = " \t\r\n"                                         # cdimg_util.c isSpace
_FILE_TYPES = ("BINARY", "MOTOROLA", "AIFF", "WAVE", "MP3")
CUE_LINE = 1024                                         # CD_CUE_LINE: a longer line is cut (cd_fgets_line)


def _cue_lines(raw):
    """cd_fgets_line over the whole file: each line with its "\\n", at most CUE_LINE - 1 bytes of it."""
    parts = raw.split(b"\n")
    for i, p in enumerate(parts):
        line = p + b"\n" if i < len(parts) - 1 else p
        if line:
            yield _text(line[:CUE_LINE - 1])


def _cue_file_name(line):
    """cd_cue_file_name: the name on a FILE line (quoted or not, spaces allowed when unquoted), or None."""
    p = len(line) - len(line.lstrip(_SP))
    if line[p:p + 4].lower() != "file" or line[p + 4:p + 5] not in tuple(_SP):
        return None
    p += 4
    while p < len(line) and line[p] in _SP:
        p += 1
    if line[p:p + 1] == '"':
        p += 1
        end = line.find('"', p)
        end = len(line) if end < 0 else end
    else:
        end = len(line)
        while end > p and line[end - 1] in _SP:
            end -= 1
        w = end
        while w > p and line[w - 1] not in _SP:
            w -= 1
        if w > p and line[w:end].upper() in _FILE_TYPES:        # the file type is the last word, after a name
            end = w
            while end > p and line[end - 1] in _SP:
                end -= 1
    name = line[p:end]
    return name if 0 < len(name) < CUE_LINE else None


def _cue_paths(cue, name):
    """cd_cue_paths: where the loader looks for a cue's track file. The name beside the cue as written (slashes made
    forward ones, a leading "./" dropped), then, when the name carries a folder or a drive or starts with a slash
    ("<drive>:\\Rips\\a.bin", "/games/a.bin": where the dumper's PC kept it), its base name beside the cue; an absolute
    name has no other candidate."""
    cue = str(cue)
    folder = cue[:max(cue.rfind("/"), cue.rfind("\\")) + 1]
    rel = name.replace("\\", "/")
    if len(rel) >= 1024:
        return []
    while rel.startswith("./"):
        rel = rel[2:]
    absolute = rel.startswith("/") or ":" in rel
    base = rel[rel.rfind("/") + 1:]
    if not base:
        return []
    out = []
    if not absolute:
        out.append(folder + rel)
    if absolute or "/" in rel:
        out.append(folder + base)
    return out


def _cue_file(path):
    """cue_file in disc_serial.c: the track file of the cue's first FILE line, the candidate that exists, else the
    first. None when the cue names none."""
    cands = []
    for line in _cue_lines(path.read_bytes()):
        kw = ""
        for ch in line.lstrip(_SP):                     # cd_cue_keyword: the first word, under 16 bytes
            if ch in _SP:
                break
            kw += ch
        if kw and len(kw) < 16 and kw.lower() == "file":
            name = _cue_file_name(line)
            cands = _cue_paths(path, name) if name else []
            break
    if not cands:
        return None
    found = [_exists_ci(pathlib.Path(c)) for c in cands]
    return next((f for f in found if f), pathlib.Path(cands[0]))


def _m3u_first(path, root):
    """The first disc of a playlist, by m3u.c (m3u_parse, joinPath): a UTF-8 byte order mark, CR, LF or CRLF line
    ends and nothing else ends a line, spaces and tabs around an entry are cut, '#' lines and blank lines skipped,
    the text ends at a NUL. An entry with a device ("sd:/games/a.cue", "usb:/a.cue") or starting with a slash
    ("/games/a.cue": the playlist's own device) names a path from the root of the card: root, the folder of the
    card being scanned. Any other entry is relative to the playlist ("a.cue", "./a.cue", "sub\\a.cue"). None for
    no entry or another device (dvd:, smb:)."""
    raw = path.read_bytes().split(b"\0")[0]
    if raw.startswith(b"\xef\xbb\xbf"):
        raw = raw[3:]
    for ln in re.split(rb"[\r\n]+", raw):
        line = _text(ln.strip(b" \t"))
        if not line or line.startswith("#"):
            continue
        colon = line.find(":")
        slash = min((i for i in (line.find("/"), line.find("\\")) if i >= 0), default=len(line))
        if 0 <= colon < slash:
            if line[:colon].lower() not in ("sd", "usb"):
                return None
            line, anchored = line[colon + 1:], True
        else:
            anchored = line[0] in "/\\"
        line = line.replace("\\", "/")
        if anchored:
            base = pathlib.Path(root) if root is not None else pathlib.Path(path.anchor or ".")
            return base / line.lstrip("/")
        while line.startswith("./"):
            line = line[2:]
        return path.parent / line
    return None


def _toc_file(path):
    m = re.search(r'^\s*(?:DATAFILE|FILE)[ \t]+"([^"]*)"', _text(path.read_bytes()[:2048]), re.I | re.M)
    if not m:
        return None
    n = m.group(1)
    return pathlib.Path(n) if (":" in n or n[:1] in "/\\") else path.parent / n


def _sheet_data(path, exts):
    for e in exts:
        for cand in (path.with_suffix(e), path.with_suffix(e.upper())):
            q = _exists_ci(cand)
            if q:
                return q
    return None


def _open(path, depth, root=None):
    ext = path.suffix.lower().lstrip(".")
    if ext == "pbp":
        return _pbp_serial(path)
    if ext in ("cbn", "cbin"):
        return _ciso_serial(path)
    if ext == "chd":
        return _chd_serial(path)
    if ext == "m3u":
        first = _m3u_first(path, root)
        if depth or first is None:
            return UNREADABLE, None
        return _open(first, 1, root)
    if ext in ("cue", "toc"):
        data = _cue_file(path) if ext == "cue" else _toc_file(path)
        if data is None or depth > 1:
            return UNREADABLE, None
        return _open(data, depth + 1, root)
    if ext == "ccd":
        data = _sheet_data(path, (".img", ".bin"))
    elif ext == "mds":
        data = _sheet_data(path, (".mdf",))
    elif ext in ("bin", "iso", "img", "mdf"):
        data = path
    else:
        data = None
    if data is None or not data.is_file():
        return UNREADABLE, None
    with open(data, "rb") as f:
        return _raw_serial(f)


def read_serial(path, root=None):
    """-> (FOUND, serial), (NONE, None) a readable disc without a standard serial, (UNREADABLE, None).
    root: the folder that is the root of the card the games sit on, for a playlist entry written from the card's
    root ("sd:/games/a.cue", "/games/a.cue"); default: the playlist's own drive."""
    try:
        return _open(pathlib.Path(path), 0, root)
    except (OSError, struct.error, ValueError, IndexError):
        return UNREADABLE, None


def serial_is_standard(s):
    """cd_serial_is_standard: four letters and five digits (case free)."""
    return bool(s) and len(s) == 9 and s[:4].isascii() and s[:4].isalpha() and s[4:].isascii() and s[4:].isdigit()


def game_id(path, disc):
    """cd_game_id (cd_boot.c), the one rule for a game's id: -> (source, id).
    disc is boot_parse's answer for the disc's SYSTEM.CNF (None when the disc cannot be read). The disc's standard
    serial first ("DISC"), else the serial in the picked file's name ("NAME"), else the disc's homebrew id
    ("HOMEBREW": the emulator's PADTESTEX; nothing on the PC keys by it), else ("NONE", None)."""
    if disc and disc[2] and disc[1]:
        return "DISC", disc[1]
    named = name_serial(path) if path else None
    if named:
        return "NAME", named
    if disc and disc[1]:
        return "HOMEBREW", disc[1]
    return "NONE", None


def serial_of(path, root=None):
    """ds_game_serial without the Recent list: the disc's standard serial; else the name's; else None. The PC has no
    use for the homebrew id (it is no cover key): a disc that gives none reads as 'no standard serial'."""
    state, serial = read_serial(path, root)
    src, sid = game_id(path, (None, serial, True) if state == FOUND else None)
    return sid if src in ("DISC", "NAME") else None


if __name__ == "__main__":
    for a in sys.argv[1:]:
        print(serial_of(a) or "-", a)
