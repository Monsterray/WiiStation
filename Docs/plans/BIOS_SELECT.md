# BIOS picker -- plan (recorded 2026-12-06, not started)

## Status (checked 2026-12-06 against develop 4ce29524)

Done 0 / partly 0 / open 4 / dropped 0.

Monty had never heard of this code (2026-12-06). It is not a menu. It is a function that picks the
BIOS file when a game loads. This plan records it so it is not forgotten, and lists what to fix.

## What it does now

The function is `GetGameBios()` in `src/ui/libgui/gui2/biosSelect.cpp`, from upstream WiiSX.
`src/wii/GamecubeMain.cpp` calls it at every game load. It runs in HLE mode too, because some games
need the real BIOS font library. It looks in the BIOS folder in this order:

1. A per-game BIOS: `<game file name without its last 4 characters>.bin`. For `Crash.chd` this is
   `Crash.bin`.
2. A PAL disc (`Config.PsxType`): `SCPH1002.BIN`, then `SCPH5502.BIN`.
3. Any other disc: `SCPH1001.BIN`, `SCPH5501.BIN`, `SCPH1000.BIN`, then `SCPH5500.BIN`.
4. If it finds none: `SCPH1001.BIN`, even when that file does not exist.

The ISO Info page shows the chosen file (`src/ui/menu/RomInfo.cpp`, from the `biosFileName` global).

## Problems found

- NTSC-J and NTSC-U are one group. A Japanese disc gets the US BIOS `SCPH1001.BIN` before the
  Japanese `SCPH1000.BIN` or `SCPH5500.BIN`.
- A PAL disc with no PAL BIOS gets `SCPH1001.BIN`, and nothing tells the player.
- With a per-game BIOS, `biosFileName` still says `SCPH1001.BIN`, so ISO Info shows the wrong file.
- The per-game rule cuts exactly 4 characters. A name with a longer extension, such as `.m3u8`,
  gives the wrong BIOS name.
- Nothing logs the choice, and the menu cannot show or change it.
- The `isoFileNameLen` argument is not used.

## Steps

- Step 1 [open]: move the file to `src/wii/`. This is step 2 of the src/ui cleanup.
- Step 2 [open]: pick the BIOS by disc region (J, U or E) with stated fallbacks, and set
  `biosFileName` for every result. Add a host test that uses a fake BIOS folder.
- Step 3 [open]: write the choice and the reason to the debug log. Show on ISO Info when the BIOS
  is from another region or is missing.
- Step 4 [open]: a BIOS row on the per-game options page, so a game can use a set BIOS without
  renaming files. This needs Monty's design review (the MENU_PLAN rules).
