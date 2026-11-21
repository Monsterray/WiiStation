#!/usr/bin/env python3
"""loader_fixtures.py [OUTROOT]   write the LF-* game folders that scripts/chains/loader_fixes.txt loads

Default OUTROOT: C:/wiistation-lib/games/Tests/LoaderFixes (the library's Tests folder; a folder this script
owns, never one that holds anything else). Every game is PadTest (Tests/PadTest/padtest.cue, 660 KB) in a different
dress, so a run is a few seconds. One folder per game: WSX_ISOS="Tests/LoaderFixes/LF-PBP-EMPTY,...". The cases are the
loader-fix list G1-G8 (ROM_TEST_PLAN.md section 7):

  G1  LF-{PBP,CBN,CHD}-{EMPTY,RANDOM,TRUNC}, LF-CHD-PARENT   a file the compressed reader cannot read: refused, said so
  G2  LF-PBP-MIXEDCASE (PADTEST.Pbp), LF-CHD-UPPER (PADTEST.CHD)   extension case does not matter
  G3  LF-CUE-UPPER        Game.CUE naming padtest.bin: picking the .CUE must read the bin
  G4  LF-CUE-UNQUOTED     FILE pad test.bin BINARY (spaces, no quotes);  LF-CUE-LONGLINE a >255-byte REM line
  G5  LF-CUE-SUBDIR       FILE "Audio/padtest.bin";  LF-CUE-MULTI data bin + FILE "Audio/track02.bin"
  G8  LF-M3U-LONG         playlist over the old 4 KB limit (comment lines first), 4 discs;  LF-M3U-NINE nine discs

Needs chdman (CHD) like disc_convert.py. Re-running replaces the LF-* folders it writes.
"""
import os
import random
import shutil
import struct
import sys
import tempfile

import disc_convert as dc

SRC = "C:/wiistation-lib/games/Tests/PadTest/padtest.cue"
DEFAULT_OUT = "C:/wiistation-lib/games/Tests/LoaderFixes"
PAD_CUE_SD = "sd:/wiistation/isos/Tests/PadTest/padtest.cue"   # the m3u entries: PadTest must be on the card too


def put(root, folder, name, data):
    path = os.path.join(root, folder, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode("ascii"))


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

    # G8: playlists. 4 KB of comments, then the discs the old reader never reached.
    put(out, "LF-M3U-LONG", "Game.m3u",
        "#EXTM3U\n" + "".join("# padding line %03d %s\n" % (i, "-" * 40) for i in range(120)) + (PAD_CUE_SD + "\n") * 4)
    put(out, "LF-M3U-NINE", "Game.m3u", "#EXTM3U\n" + (PAD_CUE_SD + "\n") * 9)
    shutil.rmtree(tmp, ignore_errors=True)
    print("wrote", out)


if __name__ == "__main__":
    main()
