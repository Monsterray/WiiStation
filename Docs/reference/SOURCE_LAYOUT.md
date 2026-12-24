# Source layout

Since 2026-11-29 (before that, the core was at the repository root and the Wii code in `Gamecube/`).
`git log --follow` and `git blame -C` follow every file across the move: the move commits are pure renames.

## What lives where

| Folder | What | Notes |
|---|---|---|
| `src/core/` | the PS1 emulator core: R3000A, GTE, CD-ROM, MDEC, SIO, BIOS HLE, memory, save states, `cdriso.c`, `ppf.c`, `lightrec.c` | `src/core/ppc/` is the old PowerPC dynarec |
| `src/plugins/dfsound/` | the SPU plugin (mixer, XA, reverb, rate control, output drivers `sdl.c` and `cube.c`) | |
| `src/plugins/gpu/soft/`, `gles/`, `lib/` | the soft GPU (plugins 0 and 1), the OpenGX GPU, gpulib | was `SoftGPU/`, `GlesGpu/`, `gpulib/`; `lib/gx_overlay.c` (raw GX set-up for what is drawn over the picture, and the TV mode) is shared by both plugins, the achievement toast and libgui |
| `src/wii/` | the platform: `GamecubeMain.cpp`, pads (`gc_input/`, `HidController/`), `fileBrowser/`, network, `perf_prof`, `hprof`, crash reports, `plugins.c`, `version.h`, `mem2_manager`, `ra_transport.c`, `biosSelect.cpp` (`GetGameBios`, which BIOS file a game loads with; Docs/history/BIOS_SELECT.md), the Makefiles, `game_load.cpp` (`gameLoad`: `loadISO` and the per-game fixes before a game picked in the explorer runs), `fileBrowser/recent_games.c` (the Recent list: load, record a game, find an entry, its save count) | `plugins.c` stays here: it binds the plugin slots of `GamecubePlugins.h`; `biosSelect.cpp` was in `src/ui/libgui/gui2/` until 2026-12-06; `game_load.cpp` and `recent_games.c` were in `src/ui/menu/FileBrowserFrame.cpp` until 2026-12-06 |
| `src/wii/vm/` | tueidj's MMU layer (2012), cut down to its page table: `lightrec_mmap` maps the PS1 RAM, BIOS and scratchpad at the guest addresses Lightrec uses | was `Gamecube/vm/`; `src/wii/lc.c` explains why the scratchpad cannot go in the locked cache through it |
| `src/ui/` | `menu/` (frames, the menu engine, `pages/*.h`; how they fit: [MENU_SYSTEM.md](MENU_SYSTEM.md)), `libgui/` (GX drawing, fonts, input) and `i18n/` (the translation runtime: `gettext.cpp`, `gettext.h`, and `filelist.h`, the `.lang` files built into the DOL) | `libgui/text_fit.c` (cut, fit, wrap; UTF-8 safe) is shared by both and by the achievement cards; `i18n/` was `libgui/gui2/` until 2026-12-06 (its unused TTF code in `gui2/Bak/` was deleted). **libgui includes nothing from `menu/` or `src/features/`** (2026-12-06): the screen geometry `MenuLayout.h`, the list repeat timing `ListRepeat.h` and the textures `MenuResources.S`/`.h` (background, logo, controller pictures, with their `resources/*.tx`) moved down from `menu/`; the two things the layers above draw in every menu frame (the achievement notice, a Mii head between frames) are hooks in `Gui.h` (`noticeHook`, `betweenFramesHook`) that `MenuContext` sets. Check: `grep -rlE '#include *"[^"]*(menu/\|features/)' src/ui/libgui/` lists nothing |
| `src/features/` | `achievements/`, `players/`, `cover_art/`, `cheats/` (the cheat engine and DuckStation's `.cht` reader, plain C with host tests in `tests/cheats/`; `cheats_wii.c` is the emulator side), `disc/` (disc ids and formats: `cd_boot`, `cd_formats`, `cdimg_util`, `sub_cache`, `database`) | `database.c` came from upstream libpcsxcore; it is keyed by disc id; `cover_art/cover_cache.c` (the explorer's cover of the focused game, kept as a texture) was in `src/ui/menu/FileBrowserFrame.cpp` until 2026-12-06, which keeps only the explorer UI |
| `release/sd/` | the SD card a release ships, exactly as the card holds it | see below |
| `release/README.txt` | the README at the root of the release zip | |
| `deps/`, `scripts/`, `tests/`, `profiles/` | unchanged | |
| `Docs/` | the docs, by kind: `guide/`, `reference/`, `testing/`, `plans/`, `research/`, `history/`, `design/`, `upstream/` | sorted 2026-12-06; [Docs/README.md](../README.md) is the index |
| `host_tests/` | gone: its one test is `tests/clut_key_test.c` since 2026-12-06 | `tests/menu_engine/run.sh` runs it with the other host tests; `tests/run_all.sh` runs every host test |
| `tools/` | PC tools that are not part of the build: `unecm/` (decodes `.ecm` disc images for the test library) and `fix_line_endings.py` (brings a checkout from before `.gitattributes` to LF) | unchanged |
| `keys/` | Wii keys and console data, for local use only: everything in it but `.gitkeep` is ignored | unchanged; never commit what it holds |
| `logo.png` | the project logo; README.md shows the copy in the upstream WiiSXRX_2022 repository (a URL), and no script or build uses this file | unchanged |
| `build/` | build output (ignored) | see below |

## One place for each job

The tech-debt refactor of 2026-12 put each of these jobs in one place. Use the helper; do not
write another copy.

| Job | Helper | Host test |
|---|---|---|
| A path under `<device>:/wiistation/` | `src/wii/ws_paths.h` (`WS_*` macros, `ws_path`, `ws_pathf`, `ws_dev_pathf`) | `tests/ws_paths_test.c` |
| Read a whole file, write a file safely on FAT (temp file, then rename), make folders | `src/wii/ws_file.h` (`ws_file_read`, `ws_file_write_atomic`, `ws_atomic_open/commit/recover`, `ws_mkdirs`) | `tests/ws_file_test.c` |
| Which pad sits in which PS1 port, and the key map of a controller | `src/wii/gc_input/seats.h`, `controller_map_keys` (`controller.h`); the menu reads every pad family through `menu::Input` (`src/ui/libgui/InputManager.h`), mapped by `menu::Input::srcHeld/srcStick/forEachSource` | `tests/seats_test.c` (`seats_golden.txt`) |
| Read a memory-card file (read, no such file, or unreadable), and write one beside the game: a copy of the card, retries, what failed | `src/core/mcd_writer.h` | `tests/mcd_writer_test.c` |
| Load or save both memory cards, and the message for each result | `mcd_load_all`, `mcd_save_all`, `mcd_message` (`src/wii/fileBrowser/fileBrowser.h`) | `tests/mcd_io_test.c` |
| The file a card slot was loaded from, the only one it is saved to | `LoadMcd`, `SaveMcd`, `SaveMcdByNum`, `McdDevice` (`src/core/sio.h`) | `tests/card_file_test.c` |
| The one memory card of a game's discs: which serial names it, and the old cards joined into it | `src/wii/card_set.h`, `src/core/mcd_join.h` | `tests/disc_serial_test.c`, `tests/card_file_test.c` |
| Configure Buttons rows | the `CB_MAP` table and `cycleMapping` in `src/ui/menu/ConfigureButtonsFrame.cpp` | `scripts/autoinput/cb_combo_walk.txt` (Dolphin walk) |
| Cut, fit or wrap text (UTF-8 safe); bold text | `src/ui/libgui/text_fit.h`; `IplFont_drawStringBold` (`IPLFontC.h`) | `tests/text_fit_test.c` |
| GX set-up for what is drawn over the game picture; the TV mode | `src/plugins/gpu/lib/gx_overlay.h` (`gx_ovl_*`, `gx_tv_mode`) | frame diffs only |
| Read a chain file | `scripts/chainfile.py` (same rules as the C `chainLoad`) | `tests/chainfile_test.py` |
| Find the end of each game in a chain log | `chain_table.END` / `END_PREFIX` in `scripts/chain_table.py` | |
| Which result files a run collects, and in which order | `scripts/result_files.py` | `tests/result_files_test.py` |
| The Wii Makefiles | `src/wii/Makefile_Wii_common.mk`; the debug and release Makefiles only set their options | the DOLs are byte-identical to before |
| Start a thread (priority, stack, which locks it shares) | the rules in [THREADS.md](system/THREADS.md) | perf.log `threads:` line |

## release/sd: the card

`release/sd/` mirrors the card: `apps/WiiStation/` (meta.xml, icon.png; the DOL is added by the
scripts as `boot.dol`) and `wiistation/` with the files a release ships (controllers, fonts, lang,
`example_settings.ini`, `achievements/cacert.pem`, `isos/README.txt`, `bios/README.txt`) and every
folder WiiStation uses, with a `.keep` where it is empty.

- Nothing the Wii generates goes in: `settings.ini`, `players.ini`, `recent.ini`, logs,
  `ra_account.ini`, `tls_seed.bin`, `autoboot.txt`, `autoinput.txt`, `lab_settings.ini`.
- `scripts/make_release.py` and `scripts/wii_install.py` copy the tree with
  `wii_install.copy_card`: `.keep` and `cacert.pem.source` (the CA bundle's pin,
  `scripts/ra_ca_bundle.py`) stay out, the language fonts (`fonts/*.zip`) are unpacked, empty
  folders stay (as directory entries in the zip). `wii_install.py --production --setup-folders`
  does two things, as it did before the move:
  - every time, it refreshes the shipped files: `controllers/`, `fonts/` and `lang/` are synced
    (a file that is missing or differs in size or CRC-32 is sent, and replaces the card's copy),
    and `example_settings.ini` and `achievements/cacert.pem` are put again;
  - for the rest of the tree (`isos/`, `bios/`, `saves/`, ...) it makes a folder or puts a file
    only where it is missing, and never replaces one that is there.

  It never deletes, and never writes `settings.ini`, saves or cards.
- Every path under `<device>:/wiistation/` is built from `src/wii/ws_paths.h`: the root (`WS_ROOT`,
  `WS_USB_ROOT`), the folders (`WS_ACH_DIR`, `WS_SUB_SETTINGS`, ...), the debug folder (`WS_DEBUG_DIR`:
  `debuglogs/` in the play build, the root in every other), and `ws_path()` / `ws_dev_pathf()` /
  `ws_pathf()` for a path made at run time, which fail rather than cut a path short.
  `tests/release_skeleton_test.py` fails on a `"/wiistation"` literal in any other source file.
- A new folder under `sd:/wiistation/` goes in with a `.keep`: `tests/release_skeleton_test.py`
  fails when the sources name a folder the tree lacks (a path macro joined with a literal, as in
  `WS_ACH_DIR "ra_local"`, a `ws_path()` call, or a `WS_SUB_*` folder of `ws_paths.h`), when a
  generated file is in it, or when a `.keep` would be copied. Every build runs it with the host
  tests (`tests/menu_engine/run.sh`).
- `savestates/` is the player's save states (the menu's slots, `src/core/misc.c`). `states/` is for
  scripted test runs only (`src/wii/statetool.cpp`, Docs/testing/SAVE_STATES.md): it is not in the tree.
- The fonts are flat on the card, so they are flat here: `fonts/menu/*.dat` is now `fonts/*.dat`.
  `fonts/En.dat` and every `lang/*.lang` are also built into the DOL.

## build/ and ws_paths

`src/wii/Makefile_Wii` (and `_Release`; both are a few variables over the shared
`Makefile_Wii_common.mk`) writes the objects to `build/debug`, `build/release` or
`build/play` and the DOLs and ELFs to `build/` (`WiiSXRX_debug.dol`, `WiiSXRX_Release.dol`,
`WiiSXRX_play.dol`). Scripts never name these paths: they ask `scripts/ws_paths.py`
(`ws_paths.dol("release")`) or `scripts/ws_paths.sh` (`ws_out "$REPO" debug dol`). Both answer
`Gamecube/` for a checkout from before the move, so an A/B against an old revision still works;
`depset.py`, `benchdb.py` and `wsversion.py` keep the same fallback.

## Decisions kept as they were

- `src/wii/Makefile_GC` was moved, not fixed: it was unbuildable before the move (it names
  `cdrmooby28/`, `franspu/` and `PeopsSoftGPU`).
- `src/wii/utils/` (mload, usb2storage) is not compiled: it is not in `SOURCES`.
- `BUNDLED_ROOT` in `Makefile_Wii_common.mk` is a latent bug left as it is: fixing it adds the libraries
  to `$^` and changes the link order.
- `src/core/*.cpp` names in the DuckStation notes in Docs/ are DuckStation's files, not ours.
- The link order changed with the move (the object list follows `SOURCES`, which now has one
  folder per area). With LTO the order decides how functions are split into partitions, so the
  DOL is not the one built before the move, though the objects are the same: linked in the old
  order, the new release objects gave the old release DOL except one `__TIME__` string, and the
  debug objects gave every function of the old debug ELF, same size and same instructions once
  the data moved by the longer `__FILE__` string of `cdriso.c` is allowed for (2026-11-29).
