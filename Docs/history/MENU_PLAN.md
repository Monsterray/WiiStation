# WiiStation menu plan: one standard for every screen

## Status (checked 2026-12-08 against develop a9cb598c)

Done 17 / partly 0 / open 0 / dropped 1 (Part 1: the two open points of 1.5b and steps 1-7 of 1.6;
Part 2: migration steps 1-6; Part 3: pieces 1-3), plus Part 3 section 3.4 steps 0-5, all done.

Part 1 was built as Docs/history/MENU_FORMS_PLAN.md steps 1-12, merged to develop (last merge 1b4b34ca).
The Range row (`ROW_RANGE`, `rangeStep`) and List groups with option rows (`groupRows`, `ListItem::depth` and
`value`) are in the engine since try/menu-next, with host tests (`tests/menu_engine_test.cpp` testStdRange,
testListGroups). The cheats page (`CheatsFrame.cpp`) uses both. How the menu is built:
Docs/reference/MENU_SYSTEM.md.

- Part 1 step 1 done (try/bios-cpu, 2026-12-07): the menu's CPU per frame and page on the bench Wii, before and
  after the text-width change, is in MENU_FORMS_PLAN.md section 7 (Settings tabs 2.1-3.1% of a frame before,
  1.5-3.0% after; the explorer 6.4-6.7%).
- Part 2 step 4 done (2026-12-07, merged a6de13fb): the cheats list (`CheatsFrame.cpp`, Docs/plans/CHEATS_PLAN.md)
  and the save-state slots as a List (`SaveStatesFrame.cpp`, with `ListItem::pic`).
- Part 3 pieces 1-3 done (try/state-pictures, merged a6de13fb): see Part 3.
- Part 3 section 3.4 done (try/current-iso-design, merged a9cb598c, 2026-12-08): the Current ISO page is design E
  (the picked slot's picture at the right), the Slot view with Delete, the screenshot thumbnail pack, the
  Screenshots grid and the Screenshot view. Menu colors are one palette, `src/ui/libgui/MenuColors.h`.
- Known menu bugs are GitHub issues, not plan items: #17 (explorer Left; fixed on try/explorer-lr-page: Left and
  Right on a list row turn the page, 1.7), #19 (stale menu picture under OpenGX),
  #21 (a stale Save States walk), #23 (grid facts strip blank for one frame), #24 (lower screen 1 px stretch).

Files named without a folder are in `src/ui/menu/` (was `Gamecube/menu/`); `Button`, `IPLFont`,
`CursorManager` and `MessageBox` are in `src/ui/libgui/`; `GamecubeMain.cpp` and `wiiSXconfig.h` are in
`src/wii/`. See Docs/reference/SOURCE_LAYOUT.md.

Open: 0 items

This file holds everything about the menus (merged 2026-11-04):
- **Part 1** (below): the standard every screen follows, what the code does today and the work to get there.
- **Part 2**: the menu framework plan of 2026-10-09 and what got built (steps 1-6, merge 50ee0b0b).
- **Part 3**: save-state slots with pictures (was `SAVE_STATE_THUMBNAILS.md`; built) and the Current ISO
  redesign (3.4, built).

The cheats page is in `Docs/plans/CHEATS_PLAN.md`; it is built on this standard (it needs List groups
and the Range row).

## Part 1. The standard (2026-11-04, for review)

The goal (Monty, 2026-11-04): every screen, menu, page and tab is built one way, looks consistent
and is easy to add. Earlier question (2026-11-01): "How is the menu framework not keeping things
consistent in the settings menus? Why isn't it easy to place names next to buttons?"

The answer is in the code: the engine exists, but each frame passes its own numbers to it. There
are three label alignments, about 20 hand-typed button widths, 6 row pitches and 4 button heights
(numbers in 1.5 below). The 2026-10-11 decision "every page keeps its look" (Part 2) is why: the
port kept each page's old coordinates. This part is the next decision: one look.
**Nothing below is built yet** (true on 2026-11-04; see Status at the top). **The contact sheets show it before any code changes:**
- `.runs/menu_today/today_sheet.png`: every screen as it looks today (Dolphin).
- `.runs/menu_standard/sheet_1..5_*.png`: the standard (mock-ups) beside today, and the layout guides.

Sections 1.1-1.4 (the screen frame, the row grid, the row kinds, the screen types), 1.7 (the Turn keys) and
1.8 (the input model) are the standing rules and moved to
[Docs/reference/MENU_SYSTEM.md](../reference/MENU_SYSTEM.md), numbers kept (2026-12-14).

### 1.5 What the code does today (inventory, 2026-11-04)

*A snapshot of 2026-11-04, before the forms rebuild. The current state, with line counts and where each table lives, is Docs/history/MENU_FORMS_PLAN.md section 6.*

**The engine** (`MenuEngine.h` 441 lines, `MenuEngine.cpp` 1071): `Page { tabs | title, rows,
help, logo, labelCx, labelDy, rowDy, rowY0, overrides, freeButtons, freeTexts, freeLinks, wrap,
columns }` -> `layoutPage()` -> up to 96 controls -> `linkFocus()`, once per page show and
host-testable (`tests/menu_engine_test.cpp`). Row kinds: TOGGLE, CYCLE (one code path,
`MenuEngine.cpp:467-480`), CHOICE, READOUT, BUTTONS, LIST (one per page). `checkLayout()` finds
overlaps, rows in the logo box, text too wide, unreachable controls and bad links. Missing: Range,
engine-owned dialogs, List groups and option rows, an input step (the frames poll the pads), and a
binding from a row to its setting.

**Per frame:**

| Frame | Lines | Engine | Type | Notes |
|---|---|---|---|---|
| SettingsFrame | 1823 | via its own adapter | A | 85 buttons made up front (a page shows at most 18); SetRow tables carry typed widths and x0 295/253/252/85/323; ~70 `Func_*` click handlers; tab input polled in `drawChildren` (808-827); button indices are part of the `menuclick` script interface |
| OptionsFrame | 1072 | via a second adapter (`OptRow`) | A, B, F | its own widget pool; readout functions inline |
| MainFrame | 450 | BUTTONS | C | holds `Func_PlayGame` (game start, a nested `Gui::draw` loop, raw pad polling): game logic in a menu file |
| LoadRomFrame | 284 | BUTTONS | C | buttons 340 wide |
| CurrentRomFrame | 434 | BUTTONS, 2 columns by hand | C | x0 100/150, widths 230/220/120, 4 link overrides; a copy of the debug layout log |
| FileBrowserFrame | 878 | LIST | D | Prev/Next at hand positions; ~150 lines of its own pad polling for every pad type (MenuGlue::tabShoulder exists); file loading in the frame |
| ConfigureInputFrame | 718 | free buttons | G | 70 buttons by index, macro grids (`CI_ROW_Y` 20+62r, ...), macro click handlers, a hand link table on top of the engine's |
| ConfigureButtonsFrame | 1177 | free buttons, geometry focus | G | **lays out the page and refits every mapping button again every frame** (`updateFrame` -> `activateSubmenu`; `drawChildren` -> `fitMappingButtons`); picture lines from literal arrays |
| CustomizeCoopFrame | 310 | free buttons, geometry focus | G | the model for geometry focus |
| PlayersFrame | 769 | none | H | own pad polling |
| AchievementsFrame | 965 | none | E | own pad polling |
| UsbPadTestFrame | 632 | none | F | own pad polling |

**Why the pages differ** (the numbers): label centre 160 (engine), 150 (`TAB_LABEL_CX`, Settings),
110 moved left by the widest row (choice rows), or right-aligned (two-column pages). Control x
295, 205, 253, 252, 85, 323, 100, 150, 315 or centered. Widths typed by hand: 55, 70, 75, 90, 95,
100, 105, 110, 117, 125, 130, 135, 140, 152, 160, 165, 170, 171, 220, 235 (Settings), 200 (Main),
340 (Load ROM), 230/220/120 (Current ROM). Gaps 10 (`TAB_GAP`) and 12 (`CHOICE_GAP`), and 15, 20,
30, 38 per row. Pitch 60, 70 (Audio, Saves), 46 (Memory), 54 (GPU), 62 (Configure Input). Heights
56 (engine; `Button.cpp:75,82` forces it), 40 (Configure Buttons), 30 (Co-Op). The same kind of
setting looks different on two pages (a cycle is a 200 px button on Options and a row of typed
buttons on Settings). The logo spot is chosen in two places (`Page.logo` and `MenuContext.cpp`
`LOGO_BOTTOM_FRAMES`).

**Duplication:** two adapters do the same engine-to-widget mapping (Settings, Options), plus about
11 more `xxxButtonOf(control)` / layout functions, one per frame; the debug layout log is copied
twice; pad polling is copied in 6 frames; spare Settings buttons are kept by index (a spare FPS
Limit, 3 audio Yes/No, 5/6/58/64/65/66, Test USB Pad) because `menuclick` names indices.

**Cost (audit 2026-11-04, by code reading; counts not yet measured in Dolphin):**
- `MenuContext.cpp:77-88` makes all 12 frames and their widgets at start. Settings makes 85 buttons and
  its handlers use `FRAME_BUTTONS[i].button` for any i (`setSelected`, 20+ places), so Settings stays
  eager until step 6 (bindings).
- Configure Buttons per frame: `cbRelink()` (`ConfigureButtonsFrame.cpp:473`) runs every frame
  (`updateFrame` -> `activateSubmenu(activePad)`, 658-660) but lays out again only when the inactive
  mask changes. Still every frame: `activateSubmenu` (a `sprintf` of the title, string copies for about
  40 buttons, 28 `isVisible`/`getActive` reads) and `fitMappingButtons` (295, from `drawChildren` 669):
  `fitToLabel()` on 22 mapping buttons, one `IplFont::getStringWidth` each.
- `IPLFont` per string: `getStringWidth` and `drawString` (`IPLFont.cpp:646, 865`) each call
  `charToWideChar(gettext(s))` = a gettext lookup + `new wchar_t[n]` + `mbstowcs` + `delete[]`. A
  centered `Button` label (`Button.cpp` ~385-395) calls both on every draw: 2 heap allocations, 2
  gettext, 2 `mbstowcs` per button per frame. Pixel-neutral fixes: a stack buffer for short strings in
  `getStringWidth`, or a width cache (key: text + scale; cleared on a language change). Not done.
- The debug layout log is copied (`CurrentRomFrame.cpp:166-187`, `OptionsFrame.cpp logLayoutProblems`);
  one `glue::logProblems(who, page, layout)` replaces both (PERF_PROF only).
- Not read: FocusManager, MessageBox internals, TextBox, Frame, the bodies of Players / Achievements /
  USB Pad Test, the menu's MEM1/MEM2 use (`Docs/reference/system/MEMORY_MAP.md`).

**Hazards (audit):**
- ~~`Button` forces height 56 for style A~~ Gone (2026-12-09, try/std-buttons): Style A was removed, and the one
  button style keeps the height it is given.
- Pointer on hidden buttons: no hazard; `CursorManager.cpp:158,163` skips a component that is not
  visible and a button that is not active.
- The focus loop guard exists (`Button.cpp` ~383-420: FOCUS_MAX_SKIP 32, FOCUS_MAX_DEPTH 16).
- Nested draw loops: `MessageBox.cpp:185,214,317`; `MainFrame.cpp:320` (`Func_PlayGame` buttonHeld)
  and 355 (the achievements loading wait).
- Pad polling is copied (lines using `PAD_`/`WPAD_`): FileBrowserFrame 16, PlayersFrame 11,
  AchievementsFrame 8, UsbPadTestFrame 6, MainFrame 4, CustomizeCoop 1. `glue::tabShoulder` is the one
  shared tab/page reader already.
- `menuclick N` indexes `FRAME_BUTTONS`, which pins Settings' eager buttons and its spare ones.
- The logo spot is set in two places: `Page.logo` and `MenuContext.cpp LOGO_BOTTOM_FRAMES`.

### 1.5b Review of the mock-ups (2026-11-04, three rounds)

**Monty's rules**, in 1.1-1.4 above. Round 2: no button hints; square corners; arrows only for values
that are cycled; centered button rows; most-changed settings first; Main, Current ISO, Players and the
Quit question unchanged; centered titles; ISO Info warnings only when in effect. Round 3: the label edge
never moves; Save Configs stays in Input (Saves is memory cards and save states only);
buttons that act alone never touch; sub-page buttons on top; the book keeps today's layout, polished,
full screen with a hint line; the explorer takes every idea and the whole screen; the format tag
rightmost with the disc count left of it; G2 with Save/Load and saving over the default config; the tab
order and the System name are good; the tiny help line stays.

**Sheets** (`.runs/menu_standard/`, `render.py` holds every number; `sheet_N_*.png`): 1. Settings beside
today. 2. Achievements (today's book captured in Dolphin with the `ach_book` fixture; ISO Info with
Spyro). 3. The explorer and ISO Info. 4. Configure Buttons' top. 5. Layout guides: the frame, every row
kind, guides over a form with tabs, the System tab, a form with a title, the explorer, the book and a
readout.

**ISO Info facts** the code knows but does not show (RomInfo.cpp builds today's rows): the image format,
the PBP disc count, the BIOS file, the memory card mode, the This Game settings file, achievement points.

**Explorer: needs code**: SD/USB list sizes are 0 today (`fileBrowser-libfat.c:396`); there is no
recent list, last-played record or cover picture; the region comes from the name or the serial.

**Open:** the two shortened Saves labels **[done 81f95300]** (`src/wii/GamecubeMain.cpp:366,368`); the
Built-in button on Configure Buttons **[done d862cc26]**.

### 1.6 The work, in steps that each ship

*Status: superseded by Docs/history/MENU_FORMS_PLAN.md section 6.*

1. **[done: the audit is in MENU_FORMS_PLAN.md sections 1-3, 81f95300; the menu's CPU per frame on the bench Wii in its section 7, try/bios-cpu]**
   **Audit** what the inventory did not read (libgui Button, CursorManager, FocusManager,
   IPLFont, MessageBox, TextBox, Frame; MenuContext; Players, Achievements, USB Pad Test; the host
   test's coverage; the menu's memory). Measure the menu's per-frame CPU on a Wii.
2. **[done 81f95300 (PageView, ListView), ce2b0c34 (ActionMenu), cd025e19 (Editor), 1810f603 (Board)]**
   **One adapter.** The engine creates and maps its own widgets (a pool per page, made when the
   page is shown); every frame drops its `xxxButtonOf` and layout functions.
3. **[done: the Range row, List groups and option rows in try/menu-next; the bands, grid and densities came in 81f95300
   (`src/ui/libgui/MenuLayout.h:89-105`, `MenuEngine.h:255-259`) and the settings pages moved onto them in 9af6c3a1; engine-owned dialogs not built by answer 49 of MENU_FORMS_PLAN.md (4f094d8a)]**
   **The standard in the engine**: `MenuLayout.h` holds the bands, the grid and the two densities;
   the engine measures text and computes every width; frames pass no coordinates. `Button` takes
   any height. The Range row. List groups and option rows. Engine-owned dialogs (type I) replace
   the nested MessageBox loop.
4. **[done 81f95300, 387274ed, 1810f603]** (`glue::readInput`; only `src/ui/menu/MenuGlue.h` reads the pads)
   **One input step** in the engine (pads, tabs, pages, pointer, with the visibility rules); the
   frames' own pad polling goes.
5. **[done 5dc6908e + 9af6c3a1 (A, B), ce2b0c34 (C), 387274ed (D), 7e7f5250 (E), 37d9b857 + 1810f603 (F),
   cd025e19 + d862cc26 (G), 1810f603 (H)]**
   **Port by type**, each screen before/after on the contact sheet (`wsx.sh menu`): A and B
   (Settings, Options), C, D, E (Achievements), F, G (picture editors; fix the per-frame layout
   first), H (Players).
6. **[done 5dc6908e]** **Bindings**: a row names its setting; label, choices, help and when it applies come from the
   settings table (Part 2, step 6 started this). `menuclick` moves from button indices to setting
   names, so the spare buttons can go.
7. **[dropped: the menu's widgets take about 32 KB, far under the bar (MENU_FORMS_PLAN.md step 12b, 26845a92)]**
   **Lazy frames**: a frame is built when first opened, not at start, if the audit shows the memory
   is worth it.

Rules for the work: the release build must cost no more than today on the Wii (layout once per
page show; drawing stays the GX path); translations keep working (`release/sd/wiistation/lang/*.lang` keys); every
screen is screenshotted before and after; nothing is removed before its replacement works on a Wii.

## Part 2. The framework plan as built (2026-10-09 .. 2026-11-03)

**Status (2026-11-03): steps 1 to 6 are built and merged** (`try/menu-framework`, merge
50ee0b0b, 2026-10-12); the line below is the 2026-10-09 text. Evidence: step 1 `MenuEngine` core and
OptionsFrame (b7bb07fe, dba48334); step 2 Settings tabs General, Video, Input, Audio, Saves and
focus links from the engine only (1f6a32cf, e47cf234, 779d5d6c, dbb34150, cc8b23d3, af511141);
hidden and inactive buttons never targets (8aa879ee); step 3 Main, Load ROM, Current ROM
(8288766d, eb764785, f1f31cd2); step 4 List rows and the file browser (ce8218c7); step 5 Customize
Co-Op, Configure Input, Configure Buttons (231bdde2, aa506cb4, 3a1d5dde); step 6 one settings
table for label, choices and help (a39ed8f7, 9c15c81a, 2598141d). Later additions: optional edge
wrap (46e0fde6, b23d8601), two-column pages (11a1a2a2), a compact four-column layout (4b218204,
268bfb66). `scripts/menu_text_width.py` is gone (deleted in e5d23666; the host layout check replaced it). Not done or unverified:
the Range row (not in `MenuEngine.h`), modal dialogs owned by the engine (no sign of it), save-state
slots as a List (unverified), the Cheats page (nothing built, see CHEATS_PLAN.md).
`PlayersFrame` and `AchievementsFrame` do not use `MenuEngine` (grep of `src/ui/menu`).

The original text follows. The goal (Monty, 2026-10-09): one robust way to build every menu --
tabs, columns, rows, rows that are only buttons, a safe place for the spinning logo, D-pad
traversal that always works, on/off buttons, cycle buttons, and one-of-several choice buttons --
instead of hand-placed coordinate tables.

### Where we are

Nine frames in `src/ui/menu` (Main, LoadRom, FileBrowser, CurrentRom, Settings, Options,
ConfigureInput, ConfigureButtons, CustomizeCoOp), built three different ways:

| Frame | Layout | Focus (D-pad) | Size |
|---|---|---|---|
| SettingsFrame | 80 buttons, 30 labels, 99 strings in static tables, each with x/y/w/h and Up/Down/Left/Right **indices** | hand-typed indices, re-patched per tab in `activateSubmenu` | 2055 lines |
| OptionsFrame | **table-driven** rows (`OptRow`/`OptPage`), positions computed | computed from the rows | 934 |
| ConfigureInput / ConfigureButtons / CoOp | macro grids and loops | 32+ explicit `setNextFocus` calls | 765 / 991 / 215 |
| Main, LoadRom, CurrentRom, FileBrowser | hand-placed lists | hand-linked | 250-860 |

What hurts today (from the inventory):
- **Index coupling.** A Settings button, its label and its string are found by number. Buttons
  can never be deleted (15 are hidden-but-kept because other buttons' focus links name them), and
  `scripts/menu_text_width.py` (deleted in e5d23666) keeps a *second* hand-typed copy of the Settings layout.
- **Five copies** of the tab-row focus loop, one per tab; two row pitches (60 and 70) on one screen.
- **A new setting touches 6-8 files**: `wiiSXconfig.h`, the settings table in `GamecubeMain.cpp`,
  `example_settings.ini`, `SETTINGS.md`, the menu tables, the help text, `release/sd/wiistation/lang/*.lang`.
- **Hazards**: focus follows links through inactive buttons with no visibility check or cycle
  guard (`Button.cpp:383-420`); the pointer can click hidden-but-active buttons (`CursorManager`
  checks no visibility); `Button` silently forces height 56; Settings polls tab-switch input
  inside its *draw* function.
- **Limits**: `OptionsFrame` pages hold 6 rows, radio rows 3 choices, 8 help lines; click
  handlers are macro-expanded per row.

### The design

### 1. One description per screen
A screen is data: `Screen { title or tabs[], pages[] }`, `Page { rows[], help[], logo }`,
`Row { kind, label, binding, ... }`. A frame class only declares its screen; one engine lays it
out, links focus, draws the selection state and handles input. OptionsFrame is already 80% of
this and becomes the engine's first user.

### 2. Row kinds (the user's list, plus what the existing screens need)
| Kind | Looks like | Used for |
|---|---|---|
| **Toggle** | one button reading On / Off | Show FPS, Reverb |
| **Choice** | 2-4 buttons, exactly one lit (auto-width; more choices than fit become a Cycle) | CPU core, BIOS device, Frame Rate |
| **Cycle** | one button that steps through values | CPU Speed, CD buffer |
| **Range** | value with - / + (left/right) | cheat option ranges, volume-like values |
| **Buttons** | a row of plain action buttons, no label | Advanced / Memory, Load / Save State, Save Settings |
| **Readout** | label and text, not focusable | SPU plugin, memory use |
| **List** | a scrolling list of items, each a row (toggle or action), with page up/down | cheats, files, save states |
| **Help** | the two-column term/text block under the rows | every page |

### 3. One grid, in `MenuLayout.h`
Every screen uses the same measures (all already the Settings tabs' de-facto values): tab row
y 20 (positions 25/155/275/395/515), first row y 100, pitch 60, button height 56, label column
centered at 150-160, controls from x 295, a 10 px gap. **Columns**: a page may split into two
control columns (CurrentRom's two button columns) or a full-width row (radio rows with long
names start further left, as now). The right edge of every row comes from `MENU_ROW_RIGHT(y)`,
so nothing can enter the logo's box.

### 4. The logo as part of the layout
Each screen declares where the logo sits (top-right on Main, bottom-right on pages, hidden on
the controller screens). The engine reserves that box, so rows and help text are kept clear of
it at layout time. Today this is a hand-kept list in `MenuContext.cpp` plus a check after the fact.

### 5. Focus generated from the grid
Decided by Monty on 2026-12-07, after trying five rules on all 20 real pages in the interactive
focus-rules page (A today, B keep the column, C remembered column, D nearest in that direction, E mixed):

- **Pages made of rows (FOCUS_ROWS: every Options and Settings page, Main, Current ISO): rule C, the
  remembered column**, like a TV remote. Up/Down go to the next row and land on the button that lies most
  under (over) the one you left, else the nearest sideways; the x you started from is remembered across
  short rows, so Down, Down, Up, Up returns to where you began. Left/Right walk along the row and wrap and
  set a new column. The tab row is the top of the loop: Up from the first row and Down from the last go
  to the lit tab, and from a tab Down/Up land on the button under it. Current ISO has no hand links for
  Up/Down (the staggered Slot button uses the rule); only Save State's Left/Right go to Slot.
- **Free-layout pages (FOCUS_GEOMETRY: Configure Buttons, Co-Op): rule D**, the nearest button in the
  direction (the gap between the boxes plus twice the sideways offset of the centres), which may leave
  the line.
- Lists (the explorer, the Players board and the Achievements book) keep their own rules. The explorer-density
  lists: Up and Down move along the rows, Left and Right on a row turn the page (1.7, issue #17).

How it works: `linkFocus` makes the static links (the "most under" button; `pickColumn`). The memory is
`engine::columnStep`, called by the buttons as they are pressed (`menu::glue::columnNav`, a NavFunc that
sets the next-focus link just before libgui follows it). It drops the memory when focus arrived by a click
or tab press. The host tests (`tests/menu_pages_test.cpp`) check the static links with `checkFocusSense`
(strict by default) and the memory with a Down, Down, Up, Up walk on the System page.

Hidden and inactive controls are never focus targets; every link is computed when a page is shown, so a
hidden button can never break another's links. The pointer uses the same visibility. Tab switching
(L/R, +/-, Classic shoulders) moves from Settings' draw code into the engine's input step.

### 6. Settings bound once
Each control binds to the setting it shows, via the existing settings table in
`GamecubeMain.cpp`, extended with the label, choice names, help text, section and *when it applies*
(at once / when the game resumes / at the next load / restarts the game). From that one table:
the menu row, the settings-file key, `example_settings.ini` and the `SETTINGS.md` row -- either
generated, or checked by a script (`settings_check.py` already checks two of them). A new
setting then means: one table entry, one row in a page, its effect in the emulator.

### 7. Checking layouts without a Wii
The engine's layout code is plain C++ with no GX calls, so a host build (`clang`) can lay out
every screen and report overlaps, text past its button, anything in the logo box, unreachable
controls and focus dead ends -- replacing the hand-kept `TAB_ROWS` copy in
`menu_text_width.py` (deleted in e5d23666). Dolphin screenshots via `menupage N` (`Docs`: SETTINGS.md) stay the
visual check for each converted screen.

### Migration, in steps that each ship
1. **[done b7bb07fe, dba48334; the Range row in try/menu-next]** **Engine + OptionsFrame** (Advanced tabs, Advanced Sound/Graphics, Memory): add Toggle,
   Buttons, Range, List and columns; generated focus with the guards; the host layout check.
   Behaviour and pictures unchanged except where the old layout was wrong.
2. **[done 1f6a32cf..af511141; `TAB_ROWS` checker deleted in e5d23666]** **Settings, one tab at a time** (General, Video, Input, Audio, Saves) onto the engine; each
   tab's screenshot compared before/after; the index tables shrink tab by tab and are deleted at
   the end, with `TAB_ROWS` in the checker.
3. **[done 8288766d, eb764785, f1f31cd2]** **Button-row screens**: Main, LoadRom, CurrentRom (two columns).
4. **[partly: Cheats (nothing built) and save-state slots (still a Cycle button) are not Lists; FileBrowser in ce8218c7]**
   **Lists**: Cheats (new), FileBrowser, save-state slots.
5. **[done 231bdde2, aa506cb4, 3a1d5dde]** **Grids**: ConfigureInput, ConfigureButtons, Customize Co-Op (the most bespoke; last).
6. **[done a39ed8f7, 9c15c81a, 2598141d]** **One settings table** feeding menu rows, the file and the docs.

Each step is a version with its own changelog line; nothing is removed before its replacement has
been screenshotted in Dolphin and used on the bench Wii.

### Learned since the first draft (2026-10-10)
- **Focus from geometry works.** Customize Co-Op now links every button to the nearest one in each
  direction (centre distance along the direction + 2x the sideways offset; since 2026-12-07 the gap
  between the boxes instead of the centre distance, so a wide button right beside another wins). It reached all 24
  buttons with no hand-typed links; the engine's generated focus (section 5) uses the same rule
  for grids and free layouts, and row/column order for rows.
- **Menus can be driven by script.** `menukeys <frame> <keys>` in an input script presses the GC pad
  in any menu, dialogs included (Dolphin and the bench Wii); `menupage N` opens a page. Every
  converted screen gets a script that walks all its controls, and its frames are compared before
  and after (`sheet.py`).
- **Dialogs are part of the engine.** MessageBox runs its own draw loop inside a click handler
  (nested `Gui::draw`); the engine should own modal dialogs as a page state instead.
- **The cheats page needs List, groups and Range first** (Docs/plans/CHEATS_PLAN.md): up to 5,405
  entries in one game, grouped by `\`, with option rows under a cheat.

### Proposed order (answers question 1 below, if agreed)
1. Engine on OptionsFrame (rows, Toggle, Choice, Cycle, Readout, Buttons, Help, generated focus,
   tabs, logo box, host layout check).
2. **List + Range** rows and modal dialogs -> the Cheats page lands here.
3. Settings tabs one by one; 4. Main/LoadRom/CurrentRom; 5. FileBrowser and save-state slots as
   Lists; 6. Configure Input/Buttons/Co-Op grids; 7. one settings table.

### Decided (Monty, 2026-10-11)
- Order of the projects: libogc3/devkitPro update first (Docs/history/LIBOGC3_PLAN.md), then this framework,
  all steps to the end, then cheats.
- Translations stay: English by default, a language only where contributors provide it
  (`release/sd/wiistation/lang/*.lang`); new labels get keys so they can be translated.
- Every page keeps its look: the framework straightens the code, not the layout. Rearranging comes
  after, as its own decision.
- Performance: the engine lays out and links focus when a page is shown, not per frame; drawing
  stays the existing GX path. Anything that would cost a measurable amount of MEM1/CPU is put to
  Monty before it is built.

### Questions for Monty
1. Is the order right? (Cheats need the List row early -- step 4 could move before step 2.)
2. Translations: `release/sd/wiistation/lang/*.lang` has no entries for newer labels (Advanced, Memory, ...). Keep the
   gettext files and add entries, or drop translations for new rows?
3. Should two-column pages (e.g. CurrentRom) keep their look, or move to one column of Buttons rows?
4. Any screen you want redesigned rather than ported as-is?

## Part 3. Save-state slots with pictures (was SAVE_STATE_THUMBNAILS.md)

**Status (2026-12-08): built** (try/state-pictures, merged a6de13fb). `GPU__getScreenPic` (`src/wii/plugins.c`)
gives the 128 x 96 picture from `screenshot_thumb`; `SaveState` writes it at offset 33 (`statePicWrite`,
`src/core/misc.c`); the menu draws it through `StatePic` (Save States list, Current ISO, Slot view). Saves made
from the menu under OpenGX use the last EFB snapshot (`efb_before_stop`); a game that has made none yet shows
stale VRAM (issue #19). The text below is the plan as written on 2026-11-03.

The slot picker on the Current ROM screen says "Slot 3" and, since the last round, "Slot 3*"
when that slot holds something. It cannot say *what* it holds. Ten slots per game and no way
to tell them apart is the complaint this would fix.

The file format already has room. Every state file reserves 36,864 bytes right after the
header for a 128×96 RGB picture, and `LoadState` seeks over it. Today those bytes are zeros.
So nothing about the format has to change — this is purely about filling them in and drawing
them.

### Why it isn't a small job

The obvious call, `gpuPtr->getScreenPic(pMem)`, is commented out in `SaveState`. It has been
commented out for a long time, and it would not compile if you uncommented it: `gpu_t` in
`gpu.h` has no `getScreenPic` member. The only implementations anywhere in the tree are
`GPU__getScreenPic` in `plugins.c`, which returns −1. (The unbuilt PeopsSoftGPU, deleted
2026-11-29, had a `GPUgetScreenPic` whose whole body was `// Unsupported`.)

There is also no single place to read the picture from. Each of the three renderers keeps its
own copy of the display geometry — `PSXDisplay` is defined in `src/plugins/gpu/soft/gpulib_if.c`, and
GlesGpu has its own. Without that struct you do not know where
in the 1 MB of emulated VRAM the visible picture starts, or how big it is.

### The three pieces

**1. A way to ask the renderer for the picture.** **[done a6de13fb]**

Add to `gpu_t` in `gpu.h`:

    void (*getScreenPic)(unsigned char *rgb);   /* 128 x 96, 3 bytes per pixel */

Implement it in all three renderers. The body is the same shape each time: take
`PSXDisplay.DisplayPosition` and `PSXDisplay.DisplayMode`, walk that rectangle of
`psxVuw` (the emulated VRAM, 16-bit BGR555), box-average down to 128×96, write RGB.
Roughly 40 lines per renderer, and the only thing that differs is which `PSXDisplay` it
reads.

**Check this first**: under OpenGX the drawing goes through the Wii's GX hardware, and the
emulated VRAM is only brought up to date when something reads it back. If the VRAM is stale
at save time, the thumbnail will be a frame or two old, or blank. Write the capture, save a
state in a game, pull the 36,864 bytes out of the file with a script, and look at them as a
PNG on the PC. If it is blank under OpenGX and right under the software renderers, that is
the answer, and the fix is to force a readback before capturing.

**2. Call it.** **[done a6de13fb]** In `SaveState` (`src/core/misc.c`), where the zero buffer is written, call
`gpuPtr->getScreenPic()` into a 36,864-byte buffer and write that instead. A renderer that
has nothing to give leaves it zeroed, which is what the file holds today, so nothing breaks.

**3. Draw it.** **[done a6de13fb]** This is the fiddly part, because GX does not take a flat RGB buffer.

- Read the 36,864 bytes from the state file. They start at offset 33: 32 bytes of header,
  then one byte of `Config.HLE`. `StateExists` in `misc.c` already opens a slot's file and
  reads the header; extend it, or add a sibling next to it.
- Convert 128×96 RGB888 to RGB5A3 in GX's 4×4 tile order. There is already an example of
  this in the tree — `glTexSubImage2D` in `deps/opengx/gc_gl.c` does the same tiling for
  the game's textures.
- Hand the result to `menu::Image` (`src/ui/libgui/Image.h`), which wraps a `GXTexObj`,
  and draw it with `Graphics::drawImage` from `CurrentRomFrame::drawChildren`.

The Current ROM screen has room at roughly x 520–650, y 240–340, to the right of the Load
State and Save State buttons. the host tests (`sh tests/menu_engine/run.sh`) tell you if that runs into
the spinning logo.

### Cost and order

Piece 1 is the risky one and the cheapest to test on its own, so do it first and prove the
picture is real before writing any menu code. Pieces 2 and 3 are straightforward after that.
Call it a day's work if the OpenGX readback behaves, two if it does not.

### Worth knowing

- `menu::Image` has to keep the converted buffer alive for as long as the texture is used,
  and it must be 32-byte aligned and flushed from the CPU cache before GX reads it.
- Only one thumbnail needs to exist at a time — the one for the selected slot. Rebuild it
  when the slot changes, the same way the `Slot 3*` marker is rebuilt now.
- A state written by an older build has zeros there. Drawing a black rectangle is fine;
  do not treat it as an error.

### 3.4 The Current ISO page with pictures (design E, picked by Monty 2026-12-07; answers Q94-Q101 2026-12-08)

Monty looked at five mock-ups at 640 x 480 and picked **E**: the game buttons in one column on the left, a big
picture of the picked slot on the right. The mock-up (a private page; the focus rules run in it) is
https://claude.ai/artifact/LKvVmrsSfY6tDyRPCueUAu. Build on `try/state-pictures` (the Save States list,
`ListItem::pic`, the 128 x 96 picture) and `try/cheats` (the Cheats button): merge those two first.

His rules: the picture is clickable and opens the **Slot view** (where a state is deleted); **All Slots** opens the
state list; screenshots are a **tile grid** (people want the image, not the name), a **Screenshot view** with the
details in the facts strip, and fullscreen; B leaves from every controller. Delete asks first. Everything is built
from what the framework has; where it has nothing, one small shared piece is added, not a special case in a page.

**The pages.**

1. *Current ISO.* Still an action menu (`ActionMenu`), geometry focus (Monty's "D on free layouts"), logo at the
   bottom right. Row pitch `ROW_DY` 60, `rowY0` 24, left column x 24, w 272:

   | Row (y) | Left | Right |
   |---|---|---|
   | 0 (24) | Restart Game | the picture, a button 272 x 212 at x 326 (gap 30) |
   | 1-3 (84-204) | Swap CD, Load MemCards, Save MemCards | (the picture's box) |
   | 4 (264) | Show ISO Info | Load State w 148, Save State w 148 (from x 308, gap 12) |
   | 5 (324) | Achievements | All Slots w 148, Screenshots w 148 |
   | 6 (384) | Cheats | |

   12 buttons: `ACTION_MAX` is 12, `MAX_SLOTS` 4, `MAX_ROWS` 9, so no engine limit moves. Nothing is below y 440
   and the logo corner (x 542+, y 392+) is clear. The slot's 128 x 96 picture is drawn at 2x (256 x 192) inset 8 px
   inside the picture button: the button's face, focused or not, is its frame, so the picture shows focus as every
   other button does. A caption under it, `< Slot 3 .
   today 14:44 >` or `< Slot 4 . Empty >`, is a TextBox the frame refreshes where it refreshes the slot label
   today. An empty slot draws a plain dark box. A on the picture opens the Slot view; Left and Right on it, and
   Turn anywhere on the page, step the slot (wrap 9 to 0).
2. *Save States list* (exists on `try/state-pictures`). All Slots opens it; A on a slot opens the Slot view; B
   returns to Current ISO.
3. *Slot view.* A standard page copied from ISO Info's disc band (`OptionsFrame.cpp`, `STD_DISC_*`): title
   "Slot 3", the picture 256 x 192 at the left, the game name and two lines at the right, then rows Load State,
   Save State here and Delete (an empty slot shows only Save State). Delete asks with `MessageBox::askMessage`
   and calls a new `StateDelete(slot)` (`misc.c`, next to `StateExists`). Turn steps the slot. B returns to where
   it came from.
   *As built (step 2):* the Q82 view kept (`engine::shotLayout`: the facts left, the picture 320 x 240 right). No
   page title (Monty, 2026-12-08): "Slot 3" heads the facts in the panel, so the panel starts at y 24; under it two
   Buttons rows: Load and Save on one row, Delete below. The buttons are "Load", "Save" and "Delete". No Back button: pages have none, B leaves. An empty slot, and A on an empty slot's picture in Current
   ISO, shows Save only. Delete asks "Delete the state in slot 3?", then the view shows the slot empty
   (focus on Save). Load and Save go back where the view came from, as before; to
   Current ISO with focus on the picture (it used to land on Restart Game).
   Turn keeps the focused action when the new slot's form has it; from Current ISO it picks the slot too.
4. *Screenshots grid.* A new frame on `Editor` (free buttons at the author's rectangles, the geometry rule). Tiles
   are real size, 128 x 96, 4 across by 3 down (12 a page); tile 0 is "Take Screenshot" (`Func_Screenshot`, then
   the grid refreshes), the rest are the files newest first. A `NavFunc` on the first and last tile row scrolls a
   row (the explorer's precedent); Turn moves a page of 12. The facts strip shows the focused tile's details.
   Thumbnails come from the game's thumbnail pack: `screenshot_save` also writes the 128 x 96 picture it already
   box-averages (`screenshot_thumb`) into it, and a screenshot without one gets it the first time it is shown (one
   PNG decode, once). The list of tiles is `screenshot_list` (the pack's index, no folder listing), a page of 12 is
   one `shotPicLoadPage`. The tile texture is the same code as the state picture (below).
5. *Screenshot view.* A new frame: no title, the picture 4:3 as large as the bands allow (about 520 x 390, y 14 to
   404), the details in the facts strip (`factsLayout`: file name, date, size, the game). The PNG is decoded once
   (`cover_art_load`) to one MEM2 texture that serves both sizes. The picture is one `Editor` button: A makes it
   **fullscreen** (640 x 480, nothing else drawn). Fullscreen is left by **B only** (A stays free for other
   uses); B from the view returns to the grid. Turn steps to the previous and next image in both modes. A
   **Delete** button (same confirm as a state) sits beside the picture's bottom edge.

**The shared pieces** (added once, not per page):
- *Turn* (1.7): one read of the keys per frame in `Gui::draw`, dispatched to the active frame's `turn(dir)`.
  Today each view reads the keys itself (`readInput` in `ListView::update`, `MenuPageView.cpp:507`, the Players
  and Achievements boards, `tabShoulder`), and reading twice in one frame loses a press. Step 0 moves those to
  `Frame::turn` first, with no look change.
- *`StatePic`* (`StatePic.cpp/.h`): load a slot's picture to a texture and free it, moved out of
  `SaveStatesFrame.cpp` (`picToTex`, `slotReadPicture`). The list, Current ISO, the Slot view and the grid tiles
  all call it.
- *`ActionDef::step`*, a height on an action button and a `focus` field on the page definition: about 25 lines
  in `MenuEngine` / `MenuGlue` (a `NavFunc` for Left and Right on one button), usable by any page.

**Build, each step ships on its own** (host tests `sh tests/menu_engine/run.sh`; a Dolphin walk and frame PNGs
to Monty after each step):
0. Turn into `Frame::turn` (no look change; Settings, Options, explorer, boards keep working).
1. The Current ISO table, the shared pieces, the picture, the caption; Turn flips slots. Host test:
   `checkLayout` plus one line that no other button enters the picture rectangle.
2. The Slot view and `StateDelete`. *Done 2026-12-08 (`try/current-iso-design`).*
3. Thumbnails in `screenshot_save`. *Done 2026-12-08 (`try/current-iso-design`).* First a sidecar per screenshot
   (`<name>.thumb`, e03e420a); then, because each open in a folder of 421 PNGs costs 16-25 ms on the Wii, **one pack
   per game**: `screenshots/thumbs/<CdromId>.pak` (`src/wii/shot_pack.h`). An 8 KB header (magic, version, count, the
   next screenshot number, record slots, an FNV check) lists up to 1,022 screenshot numbers, each with its record
   slot and the record's FNV sum; then fixed 36,864 B records (the state picture's 128 x 96 RGB, 72 sectors each).
   A missing or damaged pack is made again from one listing of the folder (no stat); a file cut short keeps its
   whole records; a record whose sum is wrong is made again from its PNG; a deleted screenshot's slot is reused
   (`screenshot_thumb_forget`, for step 5). `screenshot_list` gives the numbers newest first (`rescan` lists the
   folder again for PNGs copied by hand), `shotPicLoadPage` (StatePic) loads a page in one open with one read per
   run of consecutive records, `shotPicLoad` one tile. The next number comes from the pack and the PNG is made with
   `O_EXCL`, so a save opens no other screenshot (issue #22). Host test `tests/shot_pack_test.c`; Dolphin: the 14
   records of a run (12 made from PNGs, 2 from VRAM) equal the PNGs' box averages byte for byte
   (`scripts/shot_pack_check.py`).
   Bench Wii, the same 12 Spyro screenshots (`shotbench <vblank> fresh`, `scripts/autoinput/shotbench_card.txt`):

   | A page of 12 | PNGs | Sidecars | Pack |
   |---|---|---|---|
   | first time (thumbnails made) | 676 ms | 1,422 ms | 947 ms, plus 138 ms to make the pack from the folder |
   | after | 676 ms | 298 ms | **72 ms** (one tile alone: 27-31 ms) |

   A new screenshot (the 25th to 27th of the game) saves in 156-169 ms, flat; the old number search took 160 ms for
   the 13th and 356 ms for the 24th. Listing the folder again (`rescan`): 40 ms for 421 PNGs (no stat; with a
   stat per file 1.3 s).
4. The grid. *Done 2026-12-08 (`try/current-iso-design`).* `ShotGridFrame.cpp` (`FRAME_SHOTGRID`), opened by
   Current ISO's Screenshots (`Func_ScreenshotGrid`; the old `Func_Screenshot` message is gone). No title, no logo,
   one focus for all pads. Twelve `Editor` free buttons, plain standard style, 140 x 112 at x 25 + 150 k, y 36 + 120 r
   (x 25..615, y 36..388); the 128 x 96 picture is drawn inset 6 px, so the face is its frame. "page P of N" (12 px,
   right edge 616, top 392) over the facts strip (`factsLayout`, two columns): Taken and Game, File and Size (one
   stat when the focus comes to a tile), the tile's picture in the cover's place; Take Screenshot shows the game and
   the count. The items are one list (0 = Take Screenshot, then `screenshot_list` newest first, no rescan); the
   window starts on a row. Turn moves 12 and stops at the first and last window (the last is the one whose last row
   holds the last item); Down on the last row and Up on the first scroll a row (a `NavFunc`, as the explorer's); a
   focus on a tile left empty goes to the last tile (`setReturnFocus` + `clearPrimaryFocus`: the engine puts it there
   on the next frame, so the facts strip is blank for that one frame). "page P" is the page of the window's last
   tile, so the last window is page N (with 22 items the row-scrolled windows from items 4 and 8 also read "page 2
   of 2"). Textures: one `shotPicLoadPage` per window change; a row scroll keeps 8 tiles and reads 4; all
   freed on hide and on B. Take Screenshot calls `screenshot_save`, lists again and shows page 1 with the new one
   first (a message only on failure). A on a screenshot does nothing until step 5. Rectangles and the paging math are
   in `pages/FreePages.h` (`shotGrid*`), checked by `tests/menu_pages_test.cpp` (tiles in the strip's width, no
   overlap, page line clear of the strip, the focus graph for 1..12 tiles, Turn / row scroll / page numbers for 1..100
   items). Dolphin walk `tests/state_pictures/spyro_shot_grid.txt` (run `shotgrid_s4c`, 4 pads, 21 screenshots
   saved): page 1 of 2, the facts follow the focus, Take Screenshot puts the new one first (count 20 to 21), Turn
   to page 2 (10 tiles) and a second Turn stays, tile 11 to page 2 moves the focus to tile 9, the row scroll down
   (windows 4, 8, 12, then nothing) and back up, B to Current ISO on Screenshots, the grid again on page 1.
5. The Screenshot view and fullscreen. *Done 2026-12-08 (`try/current-iso-design`).* `ShotViewFrame`
   (`FRAME_SHOTVIEW`, in `ShotGridFrame.cpp`: it shares the grid's list and facts), A on a screenshot's tile. No
   title, no logo, one focus. Two `Editor` buttons: the picture (plain, 468 x 358 at x 24, y 27; the picture 456 x
   342 inset 6 on all four sides of the face) and Delete (112 x 50 at x 504, y 335: its bottom level with the
   picture button's, 12 px right of it). Delete at the standard width (its text + 32) beside the picture inside the
   strip's width leaves 456 x 342, not the 520 x 390 first guessed; the picture button is 27 px from the top and
   from the strip. The facts strip as the grid's (Taken, Game, File, Size; title "Screenshot N"), no picture in
   the cover's place. The PNG is decoded once (`cover_art_load_buf`) to one 512 x 384 RGB5A3 texture (393,216 B
   MEM2) drawn at 456 x 342 and at 640 x 480; freed on a Turn, a Delete and on hide. A on the picture: fullscreen
   (black under it for 16:9, nothing else drawn; Delete is hidden there, so A and the arrows do nothing); B leaves
   fullscreen, then the view. Turn steps newer / older and wraps, in both modes. Delete asks "Delete screenshot
   N?" (`askMessage`, Cancel the default), removes the PNG, `screenshot_thumb_forget`, lists again and shows the
   one that took its place (the next older; the previous when it was the last; the grid on Take Screenshot when
   none is left); focus stays on Delete. B to the grid (`SUBMENU_BACK`): the list read again, the window kept when
   it still shows the screenshot (`shotGridTopFor`), focus on its tile. Host checks in `tests/menu_pages_test.cpp`
   (4:3, equal gaps, Delete beside the bottom edge and wide enough, clear of the strip, the focus graph with and
   without Delete, `shotGridTopFor` for 1..60 items). Dolphin walk `tests/state_pictures/spyro_shot_view.txt` (run
   `shotview5`, 3 pads, 20 screenshots): the view on 20, Turn to 19 and back, fullscreen on 20 and Turn to 19 there,
   B to the view on 19, Delete: Cancel keeps it, OK removes `SCUS94228_19.png` (19 PNGs left) and shows 18, B to the
   grid with the focus on 18's tile (tile 2).

**Cost.** One MEM2 texture per picture shown (24,576 B for a 128 x 96; a screenshot in the view uses one 512 x 384 RGB5A3 texture, 393,216 B,
one at a time); the grid holds up to 12 small ones.

**Skipped on purpose:** a focusable caption, a Slot view without Delete, tile sizes other than 128 x 96 (a tile
is made bigger by opening it), screenshots decoded per tile.
