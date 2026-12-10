# Disc-change request detector

Status: detector, next-disc lookup, the on-screen prompt and `.m3u` playlists are done (see "The prompt" and
"Playlists").

## What a game does when it wants another disc (measured on FF9, disc 1 in the drive, save from disc 3)

- Normal play: 17-150 sectors per 60-vblank window, motor on, no polling.
- Request: 3 setloc/ReadN, then CdlStop (motor off, StatP 00), then CdlNop/Getstat once per vblank
  (about 54-60 per window) with no sector read. About every 600 vblanks: a spin-up with
  setloc/readN/readS/seek/pause/stop/GetTN/GetTD and a 2-sector read at LBA < 24 (license/ID check,
  rejected), then Stop again. The game never sends CdlGetID. There is no lid event, so it polls forever.

## Detector (`cdrom.c`, `cdrDiscWatchVblank`, called per vblank from `psxcounters.c`)

- Windows of `DW_WINDOW_VBL` (60) vblanks count commands by number and sectors read (`dwNote` at the end of
  `cdrWrite1`, `dw.sectors++` in `cdrReadInterrupt`): one array increment per command and per sector, one
  compare per vblank.
- Armed by a CdlStop; disarmed by a window with more than `DW_ID_SECTORS` (2) data sectors (the ID cycle reads exactly 2).
- Fires after `DW_FIRE_WINDOWS` (2) consecutive windows with motor off (no ROTATING bit in StatP), at least
  `DW_MIN_POLLS` (40) Nop/GetlocP/GetID polls, 0 sectors, and no setloc/read/seek/play. It sets
  `cdrDiscRequested()`, logs "disc change requested: ..." and calls `cdrDiscChangeRequested()` (the front end:
  src/wii/). A window with more than 2 data sectors ends the request. `cdrReset` and a state load clear the watch;
  `cdrDiscRequestDone()` (answered) quiets it until the game stops the motor again.
- Cannot fire in play, loading, FMV (sectors every window), CD audio (motor rotating) or a paused game (no vblanks).
  Known possible false positive: a game that stops the motor and then polls the drive every vblank for 2 s on an
  ordinary screen (a lid-check loop). The default prompt mode asks, so it costs one keypress.
- Log: the `cdwatch:` per-window line only with the `cdlog` input line.
- Test hook: input line `discswapauto <path>` swaps to that image (loadISOSwap, as `discswap`) the vblank
  after the watch fires (`src/wii/statetool.cpp`, `cdrDiscChangeRequested`).
- `loadISOSwap` keeps the old image and puts it back when the new one does not open.

## Next-disc lookup (`src/wii/fileBrowser/next_disc.c`, host test `tests/next_disc_test.c`)

`nd_find(current_path, list_fn, ...)` lists the game folder through a caller-provided function, matches
files by a name key (extension and every `(...)`/`[...]` group dropped, so serials, regions and
"Disc N of M" never matter), and returns the discs ordered by number with the current one marked.
The lister is a visitor (`nd_list_fn` calls a callback per entry), so a folder of any size is read whole. It lists the game's folder only when that folder's own name starts with the game key, and never the card root. A multi-disc PBP is one file: the lookup returns it alone and the
caller advances `cdrIsoMultidiskSelect` (loadISOSwap does).

## Testing a swap: stage the target disc (2026-11-16)

`discswap` and `discswapauto` open the named image from the card. A run stages only the game its autoboot
file names, so the target must be added with `WSX_ISOS="Folder/Disc 3 name"` (keys: `scripts/profile.sh keys`).
Before this was known, a swap to an image that was not on the card reported "ok": `ISOopen` returned 0 with
no image, every read failed (cdrReadInterrupt ok=0, buf=NULL) and FF9 sat black on LBA 10. `ISOopen` now
prints "CD image not found" and returns -1, so `loadISOSwap` fails and `discswap:` logs FAILED.
With the disc staged the FF9 swap works: `WSX_ISOS=... CARDS=1 scripts/wsx.sh chain NAME scripts/chains/dc_ff9swap.txt --fast --secs 150 --card ...`
reads on from disc 3 (run dc_sw8, stills SLUS01296_*.png show the field after "Change to DISC 3").

## The prompt (2026-11-16)

`cdrDiscChangeRequested` (`src/wii/disc_change.cpp`) stops the emulation; `Func_PlayGame` (`menu/MainFrame.cpp`) sees
`discChange_pending()` and runs `DiscChangeFrame` (`menu/DiscChangeFrame.cpp`): the game's discs (`discChange_list`),
the next one preselected and lit, a status line, and Keep. A swaps to the lit disc, Left/Right move, B keeps. A
swap that does not open leaves the old disc in the drive and shows "Disc N did not open".
Setting `DiscChange` (System, Advanced, CD tab): 0 Ask (waits), 1 Auto (10 s countdown on real time, then swaps to the next disc).
In Auto, B keeps the disc, as in Ask. Auto's risk: it asks nothing, so a false detection swaps the game's disc after
10 s (see "Detector"): use Ask for a game that trips it.
A chain step is timed in vblanks, which stand still while the prompt waits, so each chain step has a wall-clock deadline
(`chainDeadline` in `GamecubeMain.cpp`: its vblanks / 59.94 x 3 + 60 s). The prompt page stops waiting when it passes,
`answerDiscRequest` logs `discprompt: chain step deadline passed: the step ends` and the step ends as if the game had
ended, with no second visit. A prompt nobody answers (no keys) therefore ends its step by the deadline, not by a hidden
"keep" that left the game and entered it again. Shutdown leaves the prompt the same way, unanswered.
perf.log (chains only) gets `discprompt:` lines (swap ok/FAILED, kept) and, at each game's end, `discwatch: windows=N armed=N
requests=N` (the detector's windows, the windows it found armed, the requests it raised): a game that must not ask is
checked by `requests=0` with `windows` above 0, so a detector that never looked cannot pass.
Test hook: the chain line key `DiscPrompt=<keys>` (U D L R A B; `.` is a pause of 12 frames: `R.A`) is pressed 20 menu frames
after each prompt opens in that step. The prompt opens with the one focus hidden (the menu opened anew when the game
stopped), and a first press only shows it on the lit disc (B is Back at once; `mark_key_press`). So the prompt first
presses one Up that moves nothing: the keys mean what they say (`R.A` is Right, then A).
Found on a Wii 2026-11-20: without that press `R.A` swapped to the lit disc 2 instead of 3.
Chains (stage discs 2-4 with `WSX_ISOS=...`, the save `--card .runs/ff9card/saves` = ff9_all.mcd as saves/chain/SLUS01251.mcd):
`dc_ff9prompt` (five steps: the first plays to vblank 2900 and saves the state `ff9ask` at 2800, before the game asks; the others load it and run 500 vblanks, `DiscPrompt=R.A` disc 3, `B` keeps, `DiscChange=1` disc 2, and no keys: the deadline). Their input, `dc_ff9after.txt`, presses nothing while the game waits (2900-3300): a press ends a waiting window and the game moves on before the request,
Each chain file says what it expects: `#expect REGEX` lines above a step (Docs/testing/CHAINS.md) that the verdict checks.
`d_type` comes from the devoptab's `st_mode`
(libfat, SMB, iso9660 all fill it), and `discChange_swap` refuses a path longer than a fileBrowser name.

## Playlists (`.m3u`; `src/wii/fileBrowser/m3u.c`, host test `tests/m3u_test.c`)

The file browser lists `.m3u` files on SD, USB, SMB and DVD (one filter, `discExts[]` in `fileBrowser-libfat.c`).
One pure-C parser, `m3u_parse`, serves the browser's disc count, the loader and the prompt. It takes a UTF-8 BOM,
CRLF/CR/LF, `#` lines (`#EXTM3U`, `#EXTINF`), blank lines, spaces around a line, no final line end and either
slash. A path with a device (`sd:/...`) or a leading slash (the playlist's own device) is absolute; any other
is relative to the playlist's folder (`./x`, `sub/x` and `../x` work). The loader reads the first 64 KiB of the file
(`M3U_READ`) and loses nothing silently: a playlist over 64 KiB ("Playlist over 64 KiB"), with more than 8 discs
("9 discs listed, 8 at most") or with an entry whose path is over 383 bytes ("Disc N: path over 383 bytes") is
refused with that message and the running game is untouched. The browser's serial reader (`disc_serial.c`) reads
the same way, through `m3u_load` and the cue helpers of `cdimg_util.c`. The chain `loader_fixes`
(`scripts/chains/loader_fixes.txt`, fixtures from `scripts/loader_fixtures.py`, debug build) runs a long and a 9-disc
playlist next to the image-loader cases.

`loadISO` calls `discChange_openPlaylist` before it closes the running game. The first entry becomes the disc
that boots; the other entries are kept for `discChange_list`, which uses them (in the playlist's order, labelled
Disc 1..N) while the disc in the drive is one of them, and falls back to the folder lookup otherwise. A playlist
that does not open, is empty, or whose first disc is missing is refused with a message box ("Cannot open
Disc 1", the playlist's name under it) and the running game is untouched. A missing later disc shows
"Cannot open Disc N" in the prompt; the old disc stays in the drive. The Recent list keeps the `.m3u` path.
The shares mount in a network thread a few seconds after start-up, so a game or playlist on `smb:` (also a Recent entry or an
autoboot) waits for it in one place, `fileBrowser_waitForShare` (`fileBrowser-SMB.c`), which `loadISO`, the autoboot and
the script page 71 call; it returns at once for any other path. While it waits the loading box shows "Waiting for the
network share (B cancels)", drawn through the menu's own frame (the hang watchdog is fed by it) and read through the
menu's own input; B returns `SMB_CANCELLED` and says nothing. At 30 s it gives up: the explorer's own error message says why
("SMB is not configured", "Still connecting to the network", "Cannot connect to the share" with the SMB error under it).
Only the playlist and its first disc are waited for: a playlist's discs sit on one share. A disc listed twice in a playlist is found at its
first entry.
Tests: `scripts/chains/dc_ff9m3u.txt` and, on a Wii, `dc_hw_m3u.txt` (a playlist mixing a full path, `..\` with backslashes, a leading slash and
`../`; `scripts/m3u_fixture.sh` writes the fixture, `.runs/m3u_fixture`, passed as `WSX_EXTRA_ISOS`; it holds `FF9M3U` and the 8-disc `FF9M3U8`,
and both go in `WSX_ISOS` with disc 1 to 4 of FF9).

Timeline on a Wii (2026-11-20, hwB_dc2diag*_dev): FF9 asks for Disc 3 at vbl 3000-3040 from an SD cue game in any chain position (SD after SD, after the
share: identical `cdwatch:` sectors per window, step for step), but at 3330-3390 from the share or from a playlist that points at it, even as the first
step. Not carried state: the share's sector fetch (`cdrNetDefer`, `cddefer:` in perf.log: 70-116 reads put off, about 3-4 s of guest time) holds the emulated
drive back when the network is slower than a 2x drive. So chains that need the ask point on a share or playlist game use a later state point (3150), and
`scripts/chains/cd_rate.txt` (one SD game four times, with `cdlog`) must show the same sectors in every step.
