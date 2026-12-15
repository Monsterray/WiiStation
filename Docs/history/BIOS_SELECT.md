# BIOS picker -- plan (recorded 2026-12-06)

## Status (checked 2026-12-14 against develop 29b84b9a; finished, moved to history/ 2026-12-14)

Done 4 / partly 0 / open 0 / dropped 0. Step 4 is settled as option C (Monty, Q78, 2026-12-07): no per-game BIOS
row; ISO Info shows the BIOS. Step 5 (files known by content, Q79) and the Force NTSC test (Q80) are done on
develop (committed there directly, 2026-12-07). Known dumps added after: the PSP BIOS (a9bd01a1), the PS2 v5.0 J and E
(238de0e6), the PS3 512 KB BIOS for every region with OpenBIOS as the last choice (2c1b5f4d).

Monty had never heard of this code (2026-12-06). It is not a menu. It is a function that picks the
BIOS file when a game loads. This plan records it so it is not forgotten, and lists what to fix.

## What it does now (since step 5)

`GetGameBios()` in `src/wii/biosSelect.cpp` lists the BIOS folder with `bios_scan()` (`src/wii/bios_id.c`) and picks
with `bios_pick()` (`src/wii/bios_pick.c`); both are plain C, with the host test `tests/bios_pick_test.c` on a fake
BIOS folder. `biosFileInit()` calls it at every game load, after `CheckCdrom()`, so the serial (`CdromId`) and
`Config.PsxType` are the new disc's. `checkBiosExists()` (start-up, and the Select BIOS setting) uses the same scan:
any known dump counts, whatever its name (before, only `SCPH1001.BIN` did).

### Naming and identification rule (Q79: any name works)

The file name does not matter. Every file of exactly 512 KB in the BIOS folder is a candidate, known by its content:

1. **The MD5 of the whole file** against the table in `bios_id.c` (Redump dumps; MD5s from DuckStation's
   `src/core/bios.cpp` and the LiquidSevens BIOS guide): model, version, region and priority. The MD5 code is
   rcheevos' `deps/rcheevos/src/util/md5.c`, already in the build.
2. Else the text **`System ROM Version x.y MM/DD/YY R`** in the file (R: J Japan, A USA, E Europe): a bad or patched
   dump of a known BIOS. ISO Info shows its version and region.
3. Else **unknown**.

Only a known dump (1) is used for a region pick. A file of kind 2 or 3 (patched, a bad or unlisted dump) works only as
its own game's `<game>.bin` (Monty, 2026-12-07: a patched per-game BIOS must never reach other games). A known dump
named `<game>.bin` may serve other games of its region too: it is a real BIOS. Each skipped file gets a log line at
every region pick: `BIOS folder: x.bin not used for a USA disc: v2.2 (USA), not a known dump, only its own game's
BIOS`.

Not used, each named once per scan in the log (`BIOS folder: <file> not used: ...`):

- files bigger than 512 KB: PS2 (4 MB) and the 4 MB PS3 `ps1_rom.bin` images (the 512 KB PS3 one is used, priority 90). The 512 KB PS1 BIOS cut from a PS2
  (v5.0, J and E) is a known dump since 2026-12-09 (priority 80, untested). The emulator maps 512 KB and runs the
  BIOS up to its shell entry (`psxExecuteBios`, `0x80030000`); DuckStation needs a code patch to boot a PS2 image
  that way, and there is none here;
- `.bin`/`.rom` files of another size (text files are skipped without a line).

The PSP's image (`PSXONPSP660.bin`, v4.5, MD5 `c53ca590...`, 512 KB) is used since Q88 (Monty, 2026-12-07): a known
dump of every region (region-free), after each region's own dumps and before another region's (priority 90). It has
no shell and no CD player. **Untested**: no copy was here. As far as the code goes: it is 512 KB, so `psxmem.c` maps
it like any BIOS; `psxExecuteBios` runs it to its first jump into RAM. If that is the usual shell entry
`0x80030000`, the fast boot (`BiosBootBypass`) works as with any BIOS; if not, the log says `non-standard BIOS
detected`, there is no fast boot and the BIOS boots the disc itself (`LoadCdrom` leaves it alone), as PCSX-ReARMed
does with any custom BIOS. Boot Through BIOS with no disc shows nothing (no shell). The log line of a pick ends with
`(untested: the PSP's, no shell)`. Players dump it from their own PSP: https://www.reddit.com/r/PSP/wiki/biosdump/.

The table's priorities (lower first, DuckStation's ranking):

| Priority | Dumps |
|---|---|
| 5 | v3.0: SCPH-5500 (J), SCPH-5501 (U), SCPH-5502 (E); v2.2 SCPH-5000 (J) |
| 10 | the others: SCPH-3000, 3500, 7000, 100, 1000R (J); SCPH-1001 v2.0-2.2, 7000W, 7001, 101 (U); SCPH-1002 v2.0-2.2, 7002 (E) |
| 20 | SCPH-102 v4.4, v4.5 (E): extra region checks |
| 30 | DTL-H1100 v2.2 (development BIOS) |
| 50 | SCPH-1000 v1.0 (J): known bugs |
| 80 | PS2 v5.0 (J), PS2 SCPH-30003 v5.0 (E): the 512 KB PS1 BIOS of a PS2, untested (MD5s from the RetroBIOS pack) |
| 90 | PS3 v5.0 (512 KB `ps1_rom.bin`, Q114 2026-12-09) and PSP v4.5 (`PSXONPSP660.bin`): every region, untested; the PS3's first (newer) |
| 95 | OpenBIOS (pcsx-redux's free BIOS, any build: "OpenBIOS" at 0x78, as DuckStation detects it; Q115 2026-12-09): only when no dump of any region is there, untested |

Equal priority: the newer version, then the file name.

The cache: reading 512 KB per file from SD at every load is slow, so `bios/bios_ids.cache` keeps one line per file
(name, size, time, MD5, version text). Only a file that is new or whose size or time changed is read; the cache is
written again (`ws_file_write_atomic`) only when something changed. tty.log says `BIOS folder: N BIOS files, M read
and hashed` when it read any.

### The pick

First match wins:

1. The game's own BIOS: the game file's name without its last extension, plus `.bin` (`Crash.chd` -> `Crash.bin`,
   `Game.m3u8` -> `Game.bin`). Any 512 KB file, known dump or not. It is identified too (ISO Info shows its version
   when it is known).
2. The disc's region, from the serial prefix (the table of `romInfoRegion`; Korea and Asia count as Japan; the odd
   PAL serials of `CheckPsxType` count as Europe). A serial with no known prefix (homebrew, a PS-X EXE, no disc)
   takes the PAL/NTSC answer: Europe for PAL, else USA. Force NTSC on: a Europe disc is treated as USA (kept after the Q80 test below).
   The best known dump of that region by the priority table.
3. The other regions: a Japan disc tries USA then Europe; a USA disc Japan then Europe; a Europe disc USA then
   Japan (the two NTSC regions first for an NTSC disc).
4. None: the region's classic name (`SCPH1000/1001/1002.BIN`), marked missing. The load then fails as it did before
   when the file is not there; HLE mode goes on without it.

`biosFileName` (64 characters) holds the chosen file in every case, the game's own BIOS too.

Pick table (from the host test, the classic names holding the dumps they are named after, `SCPH1001.BIN` = v2.2;
`*` another region's BIOS, `!` missing):

| BIOS folder | Japan disc | USA disc | Europe disc |
|---|---|---|---|
| SCPH1000, SCPH1001, SCPH1002 | SCPH1000 | SCPH1001 | SCPH1002 |
| SCPH5500, SCPH5501, SCPH5502 | SCPH5500 | SCPH5501 | SCPH5502 |
| SCPH1000, SCPH5500 | SCPH5500 | SCPH5500* | SCPH5500* |
| SCPH1001 only | SCPH1001* | SCPH1001 | SCPH1001* |
| SCPH1000 only | SCPH1000 | SCPH1000* | SCPH1000* |
| SCPH1002 only | SCPH1002* | SCPH1002* | SCPH1002 |
| SCPH1001, SCPH1002 | SCPH1001* | SCPH1001 | SCPH1002 |
| SCPH5500, SCPH1002 | SCPH5500 | SCPH5500* | SCPH1002 |
| (empty) | SCPH1000! | SCPH1001! | SCPH1002! |

The debug log (tty.log) gets one line per load: `BIOS: SCPH5501.BIN, SCPH-5501 v3.0 (USA), for a USA disc`,
`BIOS: SCPH1001.BIN, SCPH-1001 v2.2 (USA), for a Japan disc: no Japan BIOS`, `BIOS: Crash.bin, the game's own,
SCPH-1001 v2.2 (USA)`, `BIOS: SCPH1002.BIN missing: no BIOS file for a Europe disc`, with ` (NTSC forced)` when
Force NTSC is on. ISO Info's System row names the dump when a BIOS file is used, without the Hz (the row is too
narrow for both): `NTSC, SCPH-5501 v3.0 (USA)`, `PAL, BIOS v4.1 (Europe)` (a game's own dump known only by its
text), `NTSC, Crash.bin` (a game's own file that is not known), `PAL, no BIOS file`, `PAL as NTSC, SCPH-1001 v2.2
(USA)` (Force NTSC on a PAL disc). HLE as before: `NTSC, 60 Hz, HLE BIOS`.

The workstation's lab BIOS folder (`$GAME_LIBRARY/bios`) holds two files: `SCPH1001.BIN` is SCPH-1001 v2.2 (USA)
(MD5 924e392e..., libretro's name for it) and `SCPH9002(7502).BIN` is SCPH-7002 v4.1 (Europe) (b9d9a028...). Before
step 5 the second one was never used (its name was not one of the six), so every PAL disc in a lab run got the USA
v2.2 BIOS; now a PAL disc gets the Europe v4.1 one.

## Q80: Force NTSC with a PAL disc, USA BIOS or PAL BIOS

Monty's question (Q80): with Force NTSC on, does a PAL game run normally on the USA BIOS, or better on the PAL one?
Tested 2026-12-07 in Dolphin (run `q80`, debug build of 95954d82, real time, `BiosDevice=1`, fast boot): three PAL
discs that are not in the game library (CHDs from Monty's Downloads folder, staged with `WSX_EXTRA_ISOS`), each 3600
vblanks in one chain with a scripted input (Start on the title, then Cross every 100 vblanks). The PAL BIOS under
Force NTSC came from a copy of the game named `<game>.bin` (the game's own BIOS rule). Every row finished its 3600
vblanks (no hang); "sound" = the output dump had sound in the seconds counted.

| Game (serial) | Force NTSC off: PAL v4.1 (SCPH-7002), the auto pick | Force NTSC on: USA v2.2 (SCPH-1001), the auto pick | Force NTSC on: PAL v4.1 (SCPH-7002) |
|---|---|---|---|
| Bishi Bashi Special (SLES-02537) | in play (a mini game), 50 VPS, load 34.1%, sound 36/62 s | in play (bowling), 60 VPS, load 37.2%, sound 29/62 s | in play (bowling, the same screen), 60 VPS, load 37.2%, sound 30/62 s |
| Micro Maniacs (SLES-01921) | character select, 50 VPS, load 71.0%, sound 51/73 s | character select, 60 VPS, load 68.6%, sound 42/63 s | character select, 60 VPS, load 68.7%, sound 41/62 s |
| WipEout 3 Special Edition (SCES-02845) | in a race, 50 VPS, load 48.0%, sound 41/74 s | in a race, 60 VPS, load 49.2%, sound 30/62 s | in a race, 60 VPS, load 49.2%, sound 31/62 s |

Result: with Force NTSC on, the USA and the PAL BIOS are equal in all three games: both boot to play, run at full
speed (60 VPS, the same load to 0.1%), have sound and do not hang. The emulator skips the BIOS shell (fast boot), and
both BIOSes report the same kernel (`19951204, 'CEX-3000/1001/1002 by K.S.'`, region `A` or `E`), so little else was
expected. **The default stays as it was: Force NTSC on gives a PAL disc the USA BIOS** (`GetGameBios` treats the disc as a USA
one: USA, then Japan, then Europe). Limits: Dolphin, not a Wii (speeds are Dolphin's, with other Dolphins running on the PC);
one minute per game; boot through the BIOS shell (`BootThruBios=1`) was not tested.

### Q89: the same test on the real Wii (bench Wii, 2026-12-07)

Same three discs (CHDs sent to the bench Wii's card, `sd:/wiistation/isos/`), the same input script (`q80_in.txt`), 3600
vblanks each, `BiosDevice=1` (the real BIOS runs; without it the Wii runs the HLE BIOS, see below). Debug build of a8a2c4f7. Runs
`q89b` (Force NTSC off, and on with the auto pick = USA BIOS; one chain, 6 games) and `q89c` (Force NTSC on, the PAL BIOS as a
per-game `<game>.bin` in `sd:/wiistation/bios/`, put by the run and taken off again). The BIOS of each row is in tty.log
("BIOS: ..."). VPS = 3600 / wall seconds. Sound: a Wii run has no audio capture; "SPU ran" = the SPU produced output
(`spu=`/`out=` counters in perf.log, the same in all rows), nobody listened. Both verdicts OK, no hang.

| Game (serial) | Force NTSC off: PAL v4.1 (SCPH-7002), auto pick | Force NTSC on: USA v2.2 (SCPH-1001), auto pick | Force NTSC on: PAL v4.1 (SCPH-7002), `<game>.bin` |
|---|---|---|---|
| Bishi Bashi Special (SLES-02537) | in play (bowling, "Game Over" intro), 49.9 VPS, load 43.3%, SPU ran | in play (bowling), 59.9 VPS, load 49.1%, SPU ran | in play (bowling, the same screen), 59.8 VPS, load 49.3%, SPU ran |
| Micro Maniacs (SLES-01921) | character select, 49.8 VPS, load 69.9%, SPU ran | character select, 59.6 VPS, load 72.8%, SPU ran | character select, 59.7 VPS, load 73.0%, SPU ran |
| WipEout 3 Special Edition (SCES-02845) | in a race, 49.7 VPS, load 53.7%, SPU ran | in a race, 59.5 VPS, load 57.8%, SPU ran | in a race, 59.5 VPS, load 57.8%, SPU ran |

Runs: `.runs/q89b` (devwii job 20261207-170848-d7a584) and `.runs/q89c` (job 20261207-171803-1163fe) in the try/bios-id worktree.
Result: as in Dolphin, with Force NTSC on the USA and the PAL BIOS are equal on the Wii. Same VPS and load to 0.3 points, same
kernel string (region `A` or `E` only), every row in play or at a menu. For Bishi Bashi and WipEout 3 the end-of-run VRAM and SPU
hashes are identical between the two BIOSes (the same frame); the Micro Maniacs select screen is animated and shuffles, so its
hashes differ. **The US BIOS default holds on the hardware.** Limits: one minute per game, one run per cell, sound not heard,
boot through the BIOS shell not tested.

Odd: the first try (`q89a`, no `BiosDevice=1`, the HLE BIOS) stopped in Micro Maniacs, Force NTSC off, 19 s into the game:
"assertion failed: psxbios.c:349: !(addr & 0x5f800000)" (debug build, crash report of the bench Wii, back to HBC by itself).
The same game ran fine with the real BIOS in q89b. That is the HLE BIOS and not the BIOS pick; Bishi Bashi in that run was
0.83x (Force NTSC off) and 1.00x (on), as above. Not filed as an issue (not part of this change).

## Before steps 2 and 3

The function is `GetGameBios()` in `src/wii/biosSelect.cpp`, from upstream WiiSX.
`src/wii/GamecubeMain.cpp` calls it at every game load. It runs in HLE mode too, because some games
need the real BIOS font library. It looks in the BIOS folder in this order:

1. A per-game BIOS: `<game file name without its last 4 characters>.bin`. For `Crash.chd` this is
   `Crash.bin`.
2. A PAL disc (`Config.PsxType`): `SCPH1002.BIN`, then `SCPH5502.BIN`.
3. Any other disc: `SCPH1001.BIN`, `SCPH5501.BIN`, `SCPH1000.BIN`, then `SCPH5500.BIN`.
4. If it finds none: `SCPH1001.BIN`, even when that file does not exist.

The ISO Info page shows the chosen file (`src/ui/menu/RomInfo.cpp`, from the `biosFileName` global).

## Problems found (all fixed by steps 2, 3 and 5)

- NTSC-J and NTSC-U are one group. A Japanese disc gets the US BIOS `SCPH1001.BIN` before the
  Japanese `SCPH1000.BIN` or `SCPH5500.BIN`.
- A PAL disc with no PAL BIOS gets `SCPH1001.BIN`, and nothing tells the player.
- With a per-game BIOS, `biosFileName` still says `SCPH1001.BIN`, so ISO Info shows the wrong file.
- The per-game rule cuts exactly 4 characters. A name with a longer extension, such as `.m3u8`,
  gives the wrong BIOS name.
- The `isoFileNameLen` argument is not used (removed).
- Nothing logs the choice (fixed: tty.log), and the menu cannot show it (fixed: ISO Info).
- Only six file names are known. Other BIOS dumps (SCPH7001, SCPH101 and the like) work only as a game's own BIOS
  or renamed (fixed by step 5: any name, known by content). The start-up check wanted `SCPH1001.BIN` itself, so a
  folder without that name fell back to HLE (fixed: any usable file).

## Steps

- Step 1 [done a3212fd4]: move the file to `src/wii/`. This is step 2 of the src/ui cleanup.
- Step 2 [done 7b4f6429]: pick the BIOS by disc region (J, U or E) with stated fallbacks, and set
  `biosFileName` for every result. Add a host test that uses a fake BIOS folder.
- Step 3 [done 7b4f6429]: write the choice and the reason to the debug log. Show on ISO Info when the BIOS
  is from another region or is missing (since step 5: always the dump's name and version).
- Step 4 [settled: option C, Q78 2026-12-07]: no BIOS row on a per-game page. ISO Info's System row shows the BIOS
  that the game uses; a player who wants another one for one game names a file `<game>.bin`. The options that were
  offered:
  - A. A Cycle row on Settings > System ("BIOS file": Auto, then each file), saved per game. Not chosen.
  - B. A row on Current ISO opening a List page of the BIOS folder's files. Not chosen.
  - **C. Read-only**: the ISO Info System row and the naming rule. Chosen.
- Step 5 [done, try/bios-id]: know each BIOS file by its content whatever its name (Q79), the priority table, the
  cache, the PS2/PS3/PSP rule, and the Force NTSC test (Q80).
