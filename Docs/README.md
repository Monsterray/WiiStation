# WiiStation docs

Every doc in this folder, by kind. `tests/docs_links_test.py` checks that each link here, and each
`Docs/...` path named anywhere in the repo, exists.

**Where a new doc goes:**
- `guide/`: for players.
- `reference/`: how something works now.
- `testing/`: how to test.
- `plans/`: work not done yet.
- `research/`: evidence and outside sources.
- `history/`: finished plans, audits and briefs.
- `design/`: UI style sheets and mock-ups.
- `upstream/`: files kept as they came from WiiSX and PCSX; add nothing new here.

**Plans:** each one opens with a `## Status` block and tags each item **[done]**, **[partly]**, **[open]** or **[dropped]**, with the commit as evidence. When a plan's last open item closes, it moves to `history/`.

**At the repo root:** [README](../README.md) (the project), [SETUP](../SETUP.md) (the tools on a new PC), [SETTINGS](../SETTINGS.md) (every setting), [CONTRIBUTING](../CONTRIBUTING.md) (rules for changes), [REVIEW](../REVIEW.md) (review findings). `AGENTS.md` (gitignored) holds the agents' rules.

## guide/: for players

| Doc | What it covers |
|---|---|
| [RELEASE_NOTES_6.0.0](guide/RELEASE_NOTES_6.0.0.md) | What is new in 6.0.0, how to install or upgrade, known issues |
| [FOLDERS](guide/FOLDERS.md) | The folders under `sd:/wiistation/`, and the move from `wiisxrx` |
| [GX_QUALITY](guide/GX_QUALITY.md) | Picture options: mipmaps, anisotropy, anti-aliasing, dither |
| [ANALOG_BUTTON](guide/ANALOG_BUTTON.md) | The ANALOG button |
| [CHEATS](guide/CHEATS.md) | Cheat files, the Cheats page, and cheats with Official achievements (`OfficialCheats`) |
| [DEBUG_PLAY](guide/DEBUG_PLAY.md) | The play build: a debug WiiStation to play with |

## reference/: how it works now

| Doc | What it covers |
|---|---|
| [SOURCE_LAYOUT](reference/SOURCE_LAYOUT.md) | Which folder holds what; the one helper for each job |
| [MENU_SYSTEM](reference/MENU_SYSTEM.md) | How the menu is built: the layers, one frame, how to add a row or a page, where input, fonts, textures and translations live; the standard every screen follows (screen frame, row grid, row kinds, screen types, Turn keys, input model) |
| [MENU_WIDGETS](reference/MENU_WIDGETS.md) | Every menu widget (button styles and states, options, rows, lists, tabs, popups, colors, fonts): where it is used, which to pick; the debug-build Playground that shows them |
| [BACKENDS](reference/BACKENDS.md) | Where each CPU, GPU, sound, CD, pad and font backend plugs in |
| [system/](reference/system/README.md) | The run-time system map: index and rules for adding facts |
| [MEMORY_MAP](reference/system/MEMORY_MAP.md) | The Wii's memory and what WiiStation puts where |
| [HEAPS](reference/system/HEAPS.md) | Every allocator, pool and big static array: region, size, who frees it, what happens when full |
| [BUFFERS](reference/system/BUFFERS.md) | Every buffer the CPU shares with the GP, DSP, DMA, IOS or another thread, and its cache operations |
| [THREADS](reference/system/THREADS.md) | Every thread: priority, stack, what it waits on, what it shares |
| [LOCKED_CACHE](reference/LOCKED_CACHE.md) | The locked cache |
| [EFB_SYNC](reference/EFB_SYNC.md) | PlayStation VRAM where the GX renderer drew |
| [STP_BIT15](reference/STP_BIT15.md) | Bit 15 (STP / mask) of pixels that GX draws |
| [DISC_CHANGE](reference/DISC_CHANGE.md) | The disc-change request detector |
| [SOUND_SYSTEM](reference/SOUND_SYSTEM.md) | The SPU and sound output: map, measured facts, where to expand it |
| [ACHIEVEMENTS](reference/ACHIEVEMENTS.md) | Achievements, players and Miis |
| [BUTTON_CONFIGS](reference/BUTTON_CONFIGS.md) | Button mapping files |
| [GAME_HACKS](reference/GAME_HACKS.md) | Every per-game hack and its proper fix |

## testing/: how to test

| Doc | What it covers |
|---|---|
| [TEST_METHOD](testing/TEST_METHOD.md) | Testing a change that should not change behavior (the A/B gate) |
| [TEST_METHOD_DESIGN](testing/TEST_METHOD_DESIGN.md) | Why the A/B gate works as it does |
| [TEST_REGIMEN](testing/TEST_REGIMEN.md) | The three test tiers |
| [CHAINS](testing/CHAINS.md) | The test chain files, sorted by purpose |
| [SAVE_STATES](testing/SAVE_STATES.md) | Save states for testing |
| [BENCH_TESTING](testing/BENCH_TESTING.md) | Testing on the bench Wiis and the queue |
| [CONTROLLER_TESTING](testing/CONTROLLER_TESTING.md) | Testing the controller subsystem |
| [GUN_MOUSE_TESTING](testing/GUN_MOUSE_TESTING.md) | Light guns and the mouse |
| [GAMES_TO_GET](testing/GAMES_TO_GET.md) | Games to obtain for testing the game-specific hacks (5 got / 72 to get) |

## plans/: work not done yet (status checked 2026-12-14)

| Doc | Done / partly / open / dropped | What is left, in short |
|---|---|---|
| [PERFORMANCE_PLAN](plans/PERFORMANCE_PLAN.md) | 29 / 6 / 5 / 10 | GTE fast paths, GpuTiming Accurate as default, the G2 split, the MediEvil bench run, section 5 cleanups, recordings for 4 games (locked-cache items dropped 2026-12-13) |
| [ACCURACY](plans/ACCURACY.md) | 0 / 2 / 6 / 0 | The Fast / Accurate setting and the CPU, timer, register and exception items |
| [CHEATS_PLAN](plans/CHEATS_PLAN.md) | 3 / 0 / 1 / 0 | Step 4: patches and overrides, the PCSX and libretro formats, the phase-2 ops |
| [TOOLS_PLAN](plans/TOOLS_PLAN.md) | 7 / 1 / 1 / 0 | A Windows Sandbox run; the bench kit still uses `wii_paths.py` |
| [WARNINGS](plans/WARNINGS.md) | 6 / 1 / 7 / 0 | Group C, the six Group D sweeps, dropping `-fpermissive` (447 warnings left) |
| [PARKED_BUGS](plans/PARKED_BUGS.md) | 5 fixed / 7 open | Multitap light gun, Tiger Temple rain, SMB audio gaps on the LRWii, CD audio 24 ms late, and others |
| [GC_PORT](plans/GC_PORT.md) | 0 / 1 / 8 / 0 | A GameCube build: makefile and memory layer, Wii-only code to cut, a 24 MB budget, GC defaults, how to test it (Dolphin GC mode, a GC-like Wii build, MIOS) |

## research/: evidence and outside sources

| Doc | What it covers |
|---|---|
| [ACHIEVEMENTS_NOTES](research/ACHIEVEMENTS_NOTES.md) | Achievements evidence, and its open work (3 / 4 / 2 / 0, 1 unverified) |
| [ACHIEVEMENTS_RESEARCH](research/ACHIEVEMENTS_RESEARCH.md) | Outside sources and pinned versions for achievements |
| [RETROACHIEVEMENTS_SETUP](research/RETROACHIEVEMENTS_SETUP.md) | Casual now, Hardcore later |
| [SPYRO2_SPEED](research/SPYRO2_SPEED.md) | Spyro 2 on the Wii: speed, late pictures, what is worth improving (2026-12-22) |
| [HARDWARE_RESEARCH](research/HARDWARE_RESEARCH.md) | What WiiXplorer NG's hardware research means for WiiStation |

## history/: finished plans, audits and briefs

| Doc | What it was |
|---|---|
| [LIBOGC3_PLAN](history/LIBOGC3_PLAN.md) | The move to libogc 3 (done; the default since 5.13.0) |
| [MENU_PLAN](history/MENU_PLAN.md) | The menu standard's review, the framework plan and the save-state pictures / Current ISO redesign (all built; the standing rules moved to reference/MENU_SYSTEM.md) |
| [MENU_FORMS_PLAN](history/MENU_FORMS_PLAN.md) | Every menu page from six general forms (all 13 items done; the last, Play Game's run in PlayGame.cpp, 2026-12-14) |
| [BIOS_SELECT](history/BIOS_SELECT.md) | The BIOS picker: region choice, files known by content, ISO Info shows the BIOS (done 2026-12-07) |
| [SETTINGS_AUDIT](history/SETTINGS_AUDIT.md) | The settings audit of 2026-10-18 |
| [GPU_REVIEW_BRIEF](history/GPU_REVIEW_BRIEF.md) | The GPU review brief of 2026-09-27 |
| [TEST_METHOD_HISTORY](history/TEST_METHOD_HISTORY.md) | How the A/B test method came to be |

## design/ and upstream/

- [design/PS1_STYLES](design/PS1_STYLES.md) and [ps1_toast_styles.html](design/ps1_toast_styles.html): the PS1 UI styles the menu reuses.
- `upstream/`: files from WiiSX and PCSX, kept as they came: `ChangeLog.txt`, `Readme.txt`, `Sources.txt`, `ToDo.txt`, `Translating.txt`, `CodingStyle.txt`, a Chinese build's changelog, and `License.txt`. That last one is GPLv2, the license of the upstream code; the repo's own `LICENSE` is GPLv3.
