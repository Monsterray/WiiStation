#!/usr/bin/env python3
"""loader_fixtures.py [OUTROOT]   write the LF-* game folders that scripts/chains/loader_fixes.txt loads

Default OUTROOT: $GAME_LIBRARY/games/Tests/LoaderFixes (the library's Tests folder; a folder this script
owns, never one that holds anything else). Every game is PadTest (Tests/PadTest/padtest.cue, 660 KB) in a different
dress, so a run is a few seconds. One folder per game: WSX_ISOS="Tests/LoaderFixes/LF-PBP-EMPTY,...". The cases are the
loader-fix list G1-G8 (ROM_TEST_PLAN.md section 7):

  G1  LF-{PBP,CBN,CHD}-{EMPTY,RANDOM,TRUNC}, LF-CHD-PARENT   a file the compressed reader cannot read: refused, said so
  G1b LF-PBP-PSXP (PSXPackager PBP, loads), LF-PBP-PSXP-TRUNC (cut at 80% of its data), LF-CHD-NOTRACKS (a CHD
      with no CD tracks; chdman createraw)
  G2  LF-PBP-MIXEDCASE (PADTEST.Pbp), LF-CHD-UPPER (PADTEST.CHD)   extension case does not matter
  G3  LF-CUE-UPPER        Game.CUE naming padtest.bin: picking the .CUE must read the bin
  G4  LF-CUE-UNQUOTED     FILE pad test.bin BINARY (spaces, no quotes);  LF-CUE-LONGLINE a >255-byte REM line
  G4b LF-CUE-TAB          tab after FILE, tab-indented TRACK/INDEX
  G6  LF-BIN-2G           2,147,846,400-byte track file (2.0 GiB on disk: library, and each run's card image)
  G5  LF-CUE-SUBDIR       FILE "Audio/padtest.bin";  LF-CUE-MULTI data bin + FILE "Audio/track02.bin"
  G8  LF-M3U-LONG         playlist over the old 4 KB limit (comment lines first), 4 discs;  LF-M3U-NINE nine discs

  G9  LF-SERIAL-{CBIN,CBIN-CUEASIS,LIE,M3U}   the .cbin serial cases, from the library's Frogger (USA) [CBN]
      (write_serial_fixtures; scripts/chains/serial_a.txt, serial_b.txt, serial_w_cus.txt)

Needs chdman (CHD) like disc_convert.py. Re-running replaces the LF-* folders it writes.
"""
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile

import disc_convert as dc
import tools

LIB = os.path.join(tools.get("GAME_LIBRARY"), "games")
SRC = os.path.join(LIB, "Tests/PadTest/padtest.cue")
DEFAULT_OUT = os.path.join(LIB, "Tests/LoaderFixes")
PAD_CUE_SD = "sd:/wiistation/isos/Tests/PadTest/padtest.cue"   # the m3u entries: PadTest must be on the card too


def put(root, folder, name, data):
    path = os.path.join(root, folder, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode("ascii"))


PSXPACKAGER = tools.get("PSXPACKAGER", False) or ""   # psxpackager.exe (~/wii-tools.env); the LF-PBP-PSXP* cases need it


def run(cmd):
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def make_psxpackager_pbp(tmp):
    """padtest as a PBP written by PSXPackager (level 9), or None when the tool is not there."""
    if not os.path.exists(PSXPACKAGER):
        return None
    d = os.path.join(tmp, "psxp")
    os.makedirs(d, exist_ok=True)
    env = dict(os.environ, DOTNET_ROLL_FORWARD="Major")   # the local build targets net6, the PC has 8 and 9
    subprocess.run([PSXPACKAGER, "-i", os.path.abspath(SRC), "-o", d, "-l", "9", "-x"], check=True, env=env,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return open(os.path.join(d, "padtest.pbp"), "rb").read()


def pbp_layout(pbp):
    """(start of the compressed data, end of it) of a single-disc PBP: the block index (32-byte entries from
    psar+0x4000, 0xFC000 bytes) ends at its first entry without a size; the data ends where the last block with a
    size ends. PSXPackager's terminating entry has offset 0 as well, so the end is NOT 'that entry's offset+size'."""
    psar = struct.unpack("<I", pbp[36:40])[0]
    assert pbp[psar:psar + 8] == b"PSISOIMG", "not a single-disc PBP"
    base = psar + 0x100000
    end = base
    for i in range((0x100000 - 0x4000) // 32):
        off, size = struct.unpack("<II", pbp[psar + 0x4000 + 32 * i:psar + 0x4000 + 32 * i + 8])
        if size == 0:
            break
        end = base + off + size
    return base, end


SS = 2352
BIN2G_LBA = 913200   # sectors in the file: sector 913,077 is the first at a byte offset past 2^31


def write_bin_2g(folder, padbin):
    """LF-BIN-2G/padtest2g.bin: PadTest followed by zero sectors up to 913,200 sectors = 2,147,846,400 bytes
    (362,752 bytes past 2 GiB; the library copy is that big, and so is the card image of a run that names it; the
    script rewrites it on every run, about 10 s). Reproducible: PadTest's own bytes, then zeros.
    What this proves, and what it cannot: the game opens and runs from a track file past 2 GiB (size, TOC and
    the open path on the Wii's FAT stack). A READ past 2 GiB cannot be forced: the CD controller addresses a
    sector by BCD minutes (at most 99:59:74 = sector 449,849, byte 1.06 GB), so no game, BIOS or loader can ask
    for sector 913,077 and up. The offset arithmetic itself is tested on the host (tests/cdimg_util_test.c)."""
    n = len(padbin) // SS
    os.makedirs(folder, exist_ok=True)
    zero = bytes(SS * 4096)
    with open(os.path.join(folder, "padtest2g.bin"), "wb") as f:
        f.write(padbin)
        gap = (BIN2G_LBA - n) * SS
        while gap > 0:
            f.write(zero[:min(gap, len(zero))])
            gap -= len(zero)
    with open(os.path.join(folder, "padtest2g.cue"), "w") as f:
        f.write('FILE "padtest2g.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')


FROGGER_CBN = os.path.join(LIB, "Formats/Frogger (USA) [CBN]")   # the library's compressed Frogger (170 MB)


FROGGER_PBP = os.path.join(LIB, "Formats/Frogger (USA) [PBP]")


def link_or_copy(src, dst):
    """A hard link when the volume allows (the three .cbin folders share one 170 MB file), else a copy."""
    if os.path.exists(dst):
        os.remove(dst)
    try:
        os.link(src, dst)
    except OSError:
        shutil.copyfile(src, dst)


def write_serial_fixtures(out):
    """G9: the serial-id cases of the .cbin / .cbn reader, built from the library's Frogger (USA) [CBN] (a real
    CISO, SLUS00506), so every id and every message is reproducible from the library:
      LF-SERIAL-CBIN          Frogger (USA).cbin + a .cue naming it: boots, cdrom id SLUS00506, set SLUS00506
      LF-SERIAL-CBIN-CUEASIS  the same .cbin with the .cue as the .cbn has it (FILE names the .cbn, which is not
                              there): refused with "Missing track file: Frogger (USA).cbn" (decided: a .cue that
                              names a missing file is an error, not a guess)
      LF-SERIAL-LIE           "Frogger [SLUS-94244].cbin": the name says SLUS-94244, the disc says SLUS00506; the
                              disc wins
      LF-SERIAL-M3U           Frogger (USA).m3u naming the library's Frogger (USA) [PBP] file (copied beside it)
    Skipped with a message when the library copy is absent."""
    src = os.path.join(FROGGER_CBN, "Frogger (USA).cbn")
    cue = os.path.join(FROGGER_CBN, "Frogger (USA).cue")
    if not (os.path.isfile(src) and os.path.isfile(cue)):
        print("%s not found: LF-SERIAL-* not written" % FROGGER_CBN)
        return
    sheet = open(cue, "r").read()
    assert 'FILE "Frogger (USA).cbn"' in sheet
    for folder, name, text in (
            ("LF-SERIAL-CBIN", "Frogger (USA)", sheet.replace("Frogger (USA).cbn", "Frogger (USA).cbin")),
            ("LF-SERIAL-CBIN-CUEASIS", "Frogger (USA)", sheet),
            ("LF-SERIAL-LIE", "Frogger [SLUS-94244]", sheet.replace("Frogger (USA).cbn", "Frogger [SLUS-94244].cbin"))):
        put(out, folder, name + ".cue", text)
        link_or_copy(src, os.path.join(out, folder, name + ".cbin"))
    # LF-SERIAL-M3U: a playlist whose first (only) disc is the library's Frogger PBP: the id comes from that disc
    pbp = os.path.join(FROGGER_PBP, "Frogger (USA).pbp")
    if os.path.isfile(pbp):
        put(out, "LF-SERIAL-M3U", "Frogger (USA).m3u", "Frogger (USA).pbp\n")
        link_or_copy(pbp, os.path.join(out, "LF-SERIAL-M3U", "Frogger (USA).pbp"))
    else:
        print("%s not found: LF-SERIAL-M3U not written" % FROGGER_PBP)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_OUT
    for f in os.listdir(out) if os.path.isdir(out) else []:
        if f.startswith("LF-"):
            shutil.rmtree(os.path.join(out, f))
    os.makedirs(out, exist_ok=True)
    D = dc.Disc(SRC)
    binp = os.path.join(os.path.dirname(SRC), "padtest.bin")
    padbin = open(binp, "rb").read()
    tmp = tempfile.mkdtemp()
    good = {}
    for fmt, writer in (("pbp", dc.write_pbp), ("cbn", dc.write_cbn)):
        writer(D, tmp + "/")
        good[fmt] = open("%s/%s.%s" % (tmp, D.name, fmt), "rb").read()
    dc.write_chd(D, tmp + "/", os.path.abspath(SRC))
    good["chd"] = open("%s/%s.chd" % (tmp, D.name), "rb").read()
    cbn_cue = open("%s/%s.cue" % (tmp, D.name), "r").read()   # names padtest.cbn
    rnd = random.Random(1120)
    noise = bytes(rnd.getrandbits(8) for _ in range(20000))

    # G1: the same name, a file that cannot be read
    for fmt in ("pbp", "cbn", "chd"):
        U = fmt.upper()
        for kind, data in (("EMPTY", b""), ("RANDOM", noise), ("TRUNC", good[fmt][:len(good[fmt]) // 2])):
            folder = "LF-%s-%s" % (U, kind)
            put(out, folder, "game." + fmt, data)
            if fmt == "cbn":
                put(out, folder, "game.cue", cbn_cue.replace("padtest.cbn", "game.cbn"))
    # a CHD that names a parent (v5 header: parent SHA-1 at offset 104)
    h = bytearray(good["chd"])
    assert h[:8] == b"MComprHD" and struct.unpack(">I", h[12:16])[0] == 5, "not a v5 CHD"
    h[104:124] = bytes(range(1, 21))
    put(out, "LF-CHD-PARENT", "game.chd", bytes(h))

    # G1b: a PBP from PSXPackager (the tool people use): its block index ends with an all-zero entry (offset 0,
    # size 0), so the end of the data is the last block with a size, not that entry. LF-PBP-PSXP must load;
    # LF-PBP-PSXP-TRUNC is the same file cut at 80% of its data (after the index) and must be refused.
    psxp = make_psxpackager_pbp(tmp)
    if psxp:
        put(out, "LF-PBP-PSXP", "game.pbp", psxp)
        data_start, data_end = pbp_layout(psxp)
        assert len(psxp) >= data_end
        cut = data_start + (data_end - data_start) * 8 // 10
        assert data_start < cut < data_end
        put(out, "LF-PBP-PSXP-TRUNC", "game.pbp", psxp[:cut])
    else:
        print("psxpackager not found (PSXPACKAGER, python scripts/tools.py setup; now %r): LF-PBP-PSXP* not written" % PSXPACKAGER)
    # a CHD that is valid but holds no CD tracks (chdman createraw: no CHT2 metadata)
    raw = os.path.join(tmp, "raw.chd")
    run([dc.CHDMAN, "createraw", "-i", binp, "-o", raw, "-hs", "4096", "-us", "16", "-f"])
    put(out, "LF-CHD-NOTRACKS", "game.chd", open(raw, "rb").read())

    # G2: extension case
    put(out, "LF-PBP-MIXEDCASE", "PADTEST.Pbp", good["pbp"])
    put(out, "LF-CHD-UPPER", "PADTEST.CHD", good["chd"])

    # G3-G5: cue sheets
    track = '  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n'
    put(out, "LF-CUE-UPPER", "Game.CUE", 'FILE "other name.bin" BINARY\n' + track)
    put(out, "LF-CUE-UPPER", "other name.bin", padbin)
    put(out, "LF-CUE-UNQUOTED", "Game.cue", "FILE pad test.bin BINARY\n" + track)
    put(out, "LF-CUE-UNQUOTED", "pad test.bin", padbin)
    # the first 255 bytes are a REM; the rest of the line reads, split there, as a TRACK line
    rem = ("REM " + "x" * 300)[:255] + "TRACK 02 AUDIO\n"
    put(out, "LF-CUE-LONGLINE", "Game.cue", rem + 'FILE "padtest.bin" BINARY\n' + track)
    put(out, "LF-CUE-LONGLINE", "padtest.bin", padbin)
    put(out, "LF-CUE-SUBDIR", "Game.cue", 'FILE "Audio/padtest.bin" BINARY\n' + track)
    put(out, "LF-CUE-SUBDIR", "Audio/padtest.bin", padbin)
    # two files: the data track, and an audio track (2 s of silence) in a subfolder
    put(out, "LF-CUE-MULTI", "Game.cue",
        'FILE "padtest.bin" BINARY\n' + track +
        'FILE "Audio/track02.bin" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n')
    put(out, "LF-CUE-MULTI", "padtest.bin", padbin)
    put(out, "LF-CUE-MULTI", "Audio/track02.bin", bytes(2352 * 150))

    # G4b: tabs (a tab after FILE, tab-indented TRACK and INDEX lines)
    put(out, "LF-CUE-TAB", "Game.cue", 'FILE\t"padtest.bin"\tBINARY\n\tTRACK 01 MODE2/2352\n\t\tINDEX 01 00:00:00\n')
    put(out, "LF-CUE-TAB", "padtest.bin", padbin)

    # G6: a raw image just over 2 GiB whose boot file lies past the 2 GiB mark
    write_bin_2g(os.path.join(out, "LF-BIN-2G"), padbin)

    # G8: playlists. 4 KB of comments, then the discs the old reader never reached.
    put(out, "LF-M3U-LONG", "Game.m3u",
        "#EXTM3U\n" + "".join("# padding line %03d %s\n" % (i, "-" * 40) for i in range(120)) + (PAD_CUE_SD + "\n") * 4)
    put(out, "LF-M3U-NINE", "Game.m3u", "#EXTM3U\n" + (PAD_CUE_SD + "\n") * 9)
    shutil.rmtree(tmp, ignore_errors=True)

    # G9: the disc's serial, not the file name (scripts/chains/serial_a.txt, serial_b.txt, serial_w_cus.txt)
    write_serial_fixtures(out)
    # LF-SERIAL-HOMEBREW: the PadTest disc (boot file PADTEST.EXE, no standard serial) under a name that carries a
    # serial: the id is SLUS00892 on both sides (cd_game_id: disc serial > name serial > homebrew id)
    put(out, "LF-SERIAL-HOMEBREW", "Pad [SLUS-00892].cue", 'FILE "Pad [SLUS-00892].bin" BINARY\n' + track)
    put(out, "LF-SERIAL-HOMEBREW", "Pad [SLUS-00892].bin", padbin)
    print("wrote", out)


if __name__ == "__main__":
    main()
