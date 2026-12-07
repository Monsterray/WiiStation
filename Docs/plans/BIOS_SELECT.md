# BIOS picker -- plan (recorded 2026-12-06)

## Status (checked 2026-12-07 against try/bios-cpu)

Done 3 / partly 0 / open 1 / dropped 0. Step 4 waits for Monty's choice of the options below.

Monty had never heard of this code (2026-12-06). It is not a menu. It is a function that picks the
BIOS file when a game loads. This plan records it so it is not forgotten, and lists what to fix.

## What it does now (since steps 2 and 3)

`GetGameBios()` in `src/wii/biosSelect.cpp` calls `bios_pick()` (`src/wii/bios_pick.c`, plain C, host test
`tests/bios_pick_test.c` on a fake BIOS folder). `biosFileInit()` calls it at every game load, after `CheckCdrom()`,
so the serial (`CdromId`) and `Config.PsxType` are the new disc's. First file that exists wins:

1. The game's own BIOS: the game file's name without its last extension, plus `.bin` (`Crash.chd` -> `Crash.bin`,
   `Game.m3u8` -> `Game.bin`).
2. The disc's region, from the serial prefix (the table of `romInfoRegion`; Korea and Asia count as Japan; the odd
   PAL serials of `CheckPsxType` count as Europe). A serial with no known prefix (homebrew, a PS-X EXE, no disc)
   takes the PAL/NTSC answer: Europe for PAL, else USA. Force NTSC on: a Europe disc is treated as USA (as before).
   - Japan: `SCPH1000.BIN`, `SCPH5500.BIN`
   - USA: `SCPH1001.BIN`, `SCPH5501.BIN`
   - Europe: `SCPH1002.BIN`, `SCPH5502.BIN`
3. The other regions: a Japan disc tries USA then Europe; a USA disc Japan then Europe; a Europe disc USA then
   Japan (the two NTSC regions first for an NTSC disc; USA first for Europe, as the old code fell back to it).
4. None: the region's first file (the one to add), marked missing. The load then fails as it did before
   when the file is not there; HLE mode goes on without it.

`biosFileName` (64 characters now) holds the chosen file in every case, the game's own BIOS too.

Pick table (from the host test; `*` another region's BIOS, `!` missing):

| BIOS folder | Japan disc | USA disc | Europe disc |
|---|---|---|---|
| SCPH1000, SCPH1001, SCPH1002 | SCPH1000 | SCPH1001 | SCPH1002 |
| SCPH5500, SCPH5501, SCPH5502 | SCPH5500 | SCPH5501 | SCPH5502 |
| SCPH1001 only | SCPH1001* | SCPH1001 | SCPH1001* |
| SCPH1000 only | SCPH1000 | SCPH1000* | SCPH1000* |
| SCPH1002 only | SCPH1002* | SCPH1002* | SCPH1002 |
| SCPH1001, SCPH1002 | SCPH1001* | SCPH1001 | SCPH1002 |
| SCPH5500, SCPH1002 | SCPH5500 | SCPH5500* | SCPH1002 |
| (empty) | SCPH1000! | SCPH1001! | SCPH1002! |

The debug log (tty.log) gets one line per load: `BIOS: SCPH1001.BIN (USA) for a Japan disc: no Japan BIOS`,
`BIOS: SCPH1002.BIN missing: no BIOS file for a Europe disc`, `BIOS: Crash.bin, the game's own`, with
` (NTSC forced)` when Force NTSC is on. ISO Info's System row (and the message after a load) says so when the BIOS
setting is a BIOS file and the file is another region's or missing: `NTSC, 60 Hz, SCPH1001 (USA)`,
`PAL, 50 Hz, SCPH1002 missing`; otherwise it is as before (`NTSC, 60 Hz, SCPH1001.BIN`, `..., HLE BIOS`).

### Before steps 2 and 3

The function is `GetGameBios()` in `src/wii/biosSelect.cpp`, from upstream WiiSX.
`src/wii/GamecubeMain.cpp` calls it at every game load. It runs in HLE mode too, because some games
need the real BIOS font library. It looks in the BIOS folder in this order:

1. A per-game BIOS: `<game file name without its last 4 characters>.bin`. For `Crash.chd` this is
   `Crash.bin`.
2. A PAL disc (`Config.PsxType`): `SCPH1002.BIN`, then `SCPH5502.BIN`.
3. Any other disc: `SCPH1001.BIN`, `SCPH5501.BIN`, `SCPH1000.BIN`, then `SCPH5500.BIN`.
4. If it finds none: `SCPH1001.BIN`, even when that file does not exist.

The ISO Info page shows the chosen file (`src/ui/menu/RomInfo.cpp`, from the `biosFileName` global).

## Problems found (all but the last two fixed by steps 2 and 3)

- NTSC-J and NTSC-U are one group. A Japanese disc gets the US BIOS `SCPH1001.BIN` before the
  Japanese `SCPH1000.BIN` or `SCPH5500.BIN`.
- A PAL disc with no PAL BIOS gets `SCPH1001.BIN`, and nothing tells the player.
- With a per-game BIOS, `biosFileName` still says `SCPH1001.BIN`, so ISO Info shows the wrong file.
- The per-game rule cuts exactly 4 characters. A name with a longer extension, such as `.m3u8`,
  gives the wrong BIOS name.
- The `isoFileNameLen` argument is not used (removed).
- Nothing logs the choice (fixed: tty.log), and the menu cannot show it (fixed: ISO Info) or change it (step 4).
- Only six file names are known. Other BIOS dumps (SCPH7001, SCPH101 and the like) work only as a game's own BIOS
  or renamed. Adding names is one line per region in `bios_pick.c`.

## Steps

- Step 1 [done a3212fd4]: move the file to `src/wii/`. This is step 2 of the src/ui cleanup.
- Step 2 [done, try/bios-cpu]: pick the BIOS by disc region (J, U or E) with stated fallbacks, and set
  `biosFileName` for every result. Add a host test that uses a fake BIOS folder.
- Step 3 [done, try/bios-cpu]: write the choice and the reason to the debug log. Show on ISO Info when the BIOS
  is from another region or is missing.
- Step 4 [open, needs Monty's pick]: a BIOS row on the per-game options page, so a game can use a set BIOS without
  renaming files. This needs Monty's design review (the MENU_PLAN rules). Options:
  - **A. A Cycle row on Settings > System, under the BIOS device choice** ("BIOS file": Auto, then each file
    of the six names that is in the BIOS folder, then the game's own file when there is one). Auto is today's
    pick. Saved with Save Settings > This Game like any setting (a `BiosFile=` key in the game's ini), so the
    per-game choice needs no new page. Smallest change; a cycle of up to 8 values.
  - **B. A row on Current ISO** ("BIOS: SCPH1001 (USA)", the System row's text), and A opens a small List
    page of the BIOS folder's files (every `.bin`/`.BIN`, not only the six names), with "Auto" first and the
    region and size beside each. The pick is saved in the game's ini at once. Shows dumps with other names, one
    more page.
  - **C. Read-only now, choose later**: the ISO Info System row as in step 3, plus its footer help naming the
    rule ("Uses <game>.bin, else the disc's region; put SCPH1000/1001/1002 in the BIOS folder"). No new row;
    a player renames files, as today. No menu work; leaves the step open.
