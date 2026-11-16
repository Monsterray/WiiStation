# Disc-change request detector

Status: detector and next-disc lookup done and measured; the on-screen prompt is NOT built (open questions).

## What a game does when it wants another disc (measured on FF9, disc 1 in the drive, save from disc 3)

- Normal play: 17-150 sectors per 60-vblank window, motor on, no polling.
- Request: 3 setloc/ReadN, then CdlStop (motor off, StatP 00), then CdlNop/Getstat once per vblank
  (about 54-60 per window) with no sector read. About every 600 vblanks: a spin-up with
  setloc/readN/readS/seek/pause/stop/GetTN/GetTD and a 2-sector read at LBA < 24 (license/ID check,
  rejected), then Stop again. The game never sends CdlGetID. There is no lid event, so it polls forever.

## Detector (`cdrom.c`, `cdrDiscWatchVblank`, called per vblank from `psxcounters.c`)

- Windows of 60 vblanks count commands by number and sectors read (`dwNote` at the end of `cdrWrite1`,
  `dwSector` after `ReadTrack`): one array increment per command and per sector.
- Armed by a CdlStop; disarmed by a window with more than 2 data sectors (the ID cycle reads exactly 2).
- Fires (`cdrDiscRequested()` true, one log line "disc change requested: ...") after 2 consecutive windows with
  motor off (no ROTATING bit in StatP), at least 40 Nop/GetlocP/GetID polls, 0 sectors, and no
  setloc/read/seek/play. Cleared by a window with more than 2 data sectors. `cdrReset` clears it.
- Log: the `cdwatch:` per-window lines only with the `cdlog` input line; near-miss and max lines
  (`max poll windows`, `near-miss deep windows`, `stats`, `game end`) always, but only when a new maximum is reached.
- Test hook: input line `discswapauto <path>` swaps to that image (loadISOSwap, as `discswap`) the vblank
  after the detector fires (`Gamecube/statetool.cpp`).

## Next-disc lookup (`Gamecube/fileBrowser/next_disc.c`, host test `tests/next_disc_test.c`)

`nd_find(current_path, list_fn, ...)` lists the game folder through a caller-provided function, matches
files by a name key (extension and every `(...)`/`[...]` group dropped, so serials, regions and
"Disc N of M" never matter), and returns the discs ordered by number with the current one marked.
`nd_pick(n)` and `nd_next()` choose. A multi-disc PBP is one file: the lookup returns it alone and the
caller advances `cdrIsoMultidiskSelect` (loadISOSwap does).

## Testing a swap: stage the target disc (2026-11-16)

`discswap` and `discswapauto` open the named image from the card. A run stages only the game its autoboot
file names, so the target must be added with `WSX_ISOS="Folder/Disc 3 name"` (keys: `scripts/profile.sh keys`).
Before this was known, a swap to an image that was not on the card reported "ok": `ISOopen` returned 0 with
no image, every read failed (cdrReadInterrupt ok=0, buf=NULL) and FF9 sat black on LBA 10. `ISOopen` now
prints "CD image not found" and returns -1, so `loadISOSwap` fails and `discswap:` logs FAILED.
With the disc staged the FF9 swap works: `WSX_ISOS=... CARDS=1 scripts/wsx.sh chain NAME scripts/chains/dc_ff9swap.txt --fast --secs 150 --card ...`
reads on from disc 3 (run dc_sw8, stills SLUS01296_*.png show the field after "Change to DISC 3").
