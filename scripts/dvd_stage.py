#!/usr/bin/env python3
"""Stages the folder trees of WiiStation's second and third test DVDs (chains: scripts/make_dvd_chains.py).

    python scripts/dvd_stage.py 2|3 [STAGE_DIR]   # default $GAME_LIBRARY/work/dvd{2,3}_stage

Library files ($GAME_LIBRARY/games, ~/wii-tools.env) are hard linked (same drive, no copy); the odd-name
PadTest copies and the .m3u are written. Then build and verify the image (scripts/dvd_iso.py), or burn the
tree with IMAPI (no file over 2 GiB):

    python scripts/dvd_iso.py build $GAME_LIBRARY/work/dvd2_stage $GAME_LIBRARY/work/dvd2/dvd2.iso --label WS_TEST2_AUDIO
    python scripts/dvd_iso.py verify $GAME_LIBRARY/work/dvd2/dvd2.iso $GAME_LIBRARY/work/dvd2_stage
    powershell -File scripts/dvd_burn.ps1 -Iso $GAME_LIBRARY/work/dvd2/dvd2.iso -DryRun

The SD reference chains (sd2_all, sd3_all) need the same tree in the card's wiistation/isos/: the Odd Names
folders and FF9's .m3u exist only in the stage, so card_sync.py does not copy them and library_check.py lists
them as not in the library.

Disc 2 WS_TEST2_AUDIO: CD audio from DVD (raw multi-file, CHD), a PBP with audio tracks, a real 4-disc PBP
over 2 GiB, XA at 2x, the fix games South Park and Spongebob, long and odd names.
Disc 3 WS_TEST3_MULTI: Final Fantasy IX as four raw discs named by an .m3u (the real disc-change case),
and the two big fix games Micro Machines V3 and Toy Story 2.
Left out for room: Spyro 2 [TOCRW] (562 MiB; disc 1 already has a TOC and a CCD with .sub).
"""
import os
import shutil
import sys
from pathlib import Path

import tools

# disc -> list of (folder on the disc under PSX Games, library folder)
LINKS = {
    2: [
        ("Rayman (USA)", "Rayman (USA)"),
        ("Game of Life, The", "Game of Life, The"),
        ("South Park - Chefs Luv Shack", "South Park - Chefs Luv Shack"),
        ("Spongebob Squarepants - Supersponge", "Spongebob Squarepants - Supersponge"),
        ("Formats/Rayman (USA) [CHDMAX32]", "Formats/Rayman (USA) [CHDMAX32]"),
        ("Formats/Medievil [PBP]", "Formats/Medievil [PBP]"),
        ("Formats/Final Fantasy VIII [PBP]", "Formats/Final Fantasy VIII [PBP]"),
    ],
    3: [
        ("Final Fantasy IX", "Final Fantasy IX"),            # the strategy guide .pdf is skipped
        ("Micro Machines V3 (USA)", "Micro Machines V3 (USA)"),
        ("Disney's Toy Story 2 - Buzz Lightyear to the Rescue", "Disney's Toy Story 2 - Buzz Lightyear to the Rescue"),
    ],
}
# A PadTest copy: (folder under Odd Names, file stem). Joliet allows 64 characters per name.
ODD = [
    ("Sixty Four Characters Long Folder Name For The Joliet Limit 012",
     "Sixty Four Characters Long Game File Name For Joliet Limit 0123"[:60]),
    ("Pok\u00e9mon & Co's Ze\u00e9_\u00dcn\u00ef, (En,Fr,De) [Rev 1] #1!",
     "Ze\u00e9_\u00dcn\u00ef, (En,Fr) [v1.1] #1! 'quote'"),
    ("Deep/Deep Folder Number One Of Five Levels/Deep Folder Number Two Of Five Levels/"
     "Deep Folder Number Three Of Five/Deep Folder Number Four", "padtest deep"),
]
FF9 = "Final Fantasy IX [U] [Disc {n}] [SLUS-0{id}]"
FF9_IDS = {1: 1251, 2: 1295, 3: 1296, 4: 1297}


def link_tree(src, dst):
    dst.mkdir(parents=True)
    for e in src.iterdir():
        if e.suffix.lower() == ".pdf":
            continue
        if e.is_dir():
            link_tree(e, dst / e.name)
        else:
            os.link(e, dst / e.name)


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ("2", "3"):
        sys.exit(__doc__)
    disc = int(sys.argv[1])
    LIB = Path(tools.get("GAME_LIBRARY")) / "games"
    stage = Path(sys.argv[2]) if len(sys.argv) > 2 else LIB.parent / "work" / f"dvd{disc}_stage"
    if stage.exists():
        if not stage.name.endswith("_stage"):    # it is deleted first: never a folder that is not a stage
            sys.exit(f"{stage} exists and its name does not end in _stage: not deleting it")
        shutil.rmtree(stage)
    for on_disc, lib in LINKS[disc]:
        link_tree(LIB / lib, stage / on_disc)
    if disc == 2:
        pad = LIB / "Tests/PadTest"
        for folder, stem in ODD:
            assert all(len(p) <= 64 for p in folder.split("/")) and len(stem) + 4 <= 64, folder
            dst = stage / "Odd Names" / folder
            dst.mkdir(parents=True)
            os.link(pad / "padtest.bin", dst / f"{stem}.bin")
            (dst / f"{stem}.cue").write_text((pad / "padtest.cue").read_text().replace("padtest.bin", f"{stem}.bin"),
                                             encoding="utf-8", newline="\n")
    else:
        names = [FF9.format(n=n, id=i) for n, i in FF9_IDS.items()]
        for n in names:
            assert (stage / "Final Fantasy IX" / n / f"{n}.cue").exists(), n
        # one slash form and one backslash form, as DISC_CHANGE.md says both are read
        lines = [f"{n}/{n}.cue" for n in names[:2]] + [f"{n}\\{n}.cue" for n in names[2:]]
        (stage / "Final Fantasy IX" / "Final Fantasy IX.m3u").write_text("\n".join(lines) + "\n", newline="\n")
    files = [p for p in stage.rglob("*") if p.is_file()]
    print(f"{stage}: {len(files)} files, {sum(p.stat().st_size for p in files):,} bytes, "
          f"longest relative path {max(len(str(p.relative_to(stage))) for p in files)}")


if __name__ == "__main__":
    main()
