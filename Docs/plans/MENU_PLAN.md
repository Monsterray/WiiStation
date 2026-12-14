# WiiStation menu plan: one standard for every screen

## Status (checked 2026-12-08 against develop a9cb598c)

Done 17 / partly 0 / open 0 / dropped 1 (Part 1: the two open points of 1.5b and steps 1-7 of 1.6;
Part 2: migration steps 1-6; Part 3: pieces 1-3), plus Part 3 section 3.4 steps 0-5, all done.

Part 1 was built as Docs/plans/MENU_FORMS_PLAN.md steps 1-12, merged to develop (last merge 1b4b34ca).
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

### 1.1 The screen frame (all screens)

640 x 480, 4 px kept clear at every edge. Every screen has the same three bands:

| Band | y | What is in it |
|---|---|---|
| Header | 16-72 | a **tab strip** (equal widths, centered) or a **title, centered** at x 320 (an optional subtitle under it); nothing else |
| Body | 88-424 | the screen type's content (below) |
| Footer | 432-472 | **no button hints.** At most two tiny lines (13 px, x 24-556) of help for the focused row, only when that row has help |

The **logo box** is 64 x 88 at the bottom right (x 572, y 384; the logo is 61 x 86). The engine owns
it; no row, list or panel may enter it (the host check). On a 6-row page the last row must end before
x 564, so a short row goes last. Main keeps its logo top right.

**Full-screen pages** have no logo and use all of the screen: the achievements book and the ISO
explorer (titles, descriptions and file names can be long). The book is the one page with a hint line
(y 464), because its controls (tabs, players, details) are not obvious.

**Screens that keep today's look** (Monty, 2026-11-04): Main, Current ISO, Players and the Quit question.
They move onto the engine (one adapter, one input step) without changing a pixel.

**Colors** (2026-12-08): every color the menu draws is a name by role in `src/ui/libgui/MenuColors.h`
(the host suite `menu_colors` fails on a `GXColor` literal anywhere else in `src/ui`). Focus is the
button's focus face, not a color: a custom-drawn thing that takes focus is a Button, or uses the named
focus mark (`MC_FOCUS_FRAME`, `MC_ROW_FOCUS`).

### 1.2 One row grid for every form

- **Label edge: x 248 on every form, never moving** (flipping tabs must not shift the labels). Labels
  are right-aligned to it and at most 224 px wide (the host check). Two Settings labels are shortened
  for it: Memcard Save Device -> **Save Memcards To**, Auto Save Memcards -> **Memcard Autosave**.
- **Control column**: x 264 to x 616 (352).
- **Two densities**: **Regular** (button 50 high, pitch 56, 6 rows; the default) and **Compact** (40
  high, pitch 46, 7 rows). **Text rows** for readouts: 28 high, pitch 32, 10 rows. A page with more
  rows becomes two pages or a tab, never a third pitch.
- **Widths come from the text**: the engine measures the text with the menu font and rounds up to a
  step of 8 px. No page types a width. A row that does not fit is a layout error (the host check fails),
  the fix is shorter words, never a tighter padding (Monty, 2026-11-04), not a smaller font and not a Cycle.
- **Sub-page buttons** (Advanced, Achievements, Memory; Configure Input, Configure Buttons) are the
  page's **first row**, centered, with no label: they act like sub-tabs.
- **Corners are square** everywhere.

### 1.3 Row kinds (one look each)

**Touching** means one control: the segments of one choice touch. **Buttons that act alone never
touch** anything (gap 12).

| Kind | Look |
|---|---|
| Toggle | two touching segments, Off \| On |
| Choice | 2-4 touching segments: equal widths (widest text + 32) when they fit, else each its own text + 16 |
| Flags | separate buttons (gap 12), each on or off by itself (Filters: Near, Trap, Deflicker; Enable: Audio, XA, CDDA) |
| Cycle | one 200 px button with arrows at both ends. **Only** for values that are stepped through (Language, Interpolation, Light Gun, Auto Load Slot, Output Resampler) and whose text fits |
| Cycles | two or more small Cycles on one row with a short prefix (Memcard Type 1 / 2) |
| Range | `-`, the value, `+`, apart (`ROW_RANGE`: both buttons the wider text + 32, the value centred in a field as wide as its widest value + 16, gap 12; no page uses it yet) |
| Buttons | actions, gap 12, from the control column (Save Settings: SD, USB, This Game) or centered on x 320 in a row of their own (sub-pages) |
| Toggle + action | a Toggle and an action button after a gap of 12 (Boot Through BIOS + Execute BIOS) |
| Readout | label and value text on text rows, not focusable |
| List | rows 34 high, pitch 34 (the rows touch, 8 of them: STD_LIST_ROWS); a scroll bar; on file lists the **format tag is always rightmost** and the disc count left of it. **Groups**: a group is a folder row, its rows follow it 24 px further right when it is open (`groupRows`); an **option row** sits one level under its entry with its value at the right end |
| Warnings | an amber band under a readout, **only when one is in effect** |

Focus is the salmon fill; the current value is the cyan underline (as today).

**B is Back, from every controller, on every page** (2026-11-19). It does not need a focused button, a
lit focus, or a button on the page: a readout page (Memory, ISO Info, SPU) has none. A key's B goes to the focused
button's Back, else the frame's Back function (`Button::doReturn` for a button with no Back of its own). The focus is
lit as soon as a page opens and every key press acts, B included (Q7, 2026-12-10). A Wii Remote
aimed at the screen sends its own A and B as pointer events, not key events: the Cursor presses them on what that
pointer is over, and its B waits for a possible A+B (section 1.8). Its D-pad works only while it is not aimed (Q9).

**Decided (Monty, 2026-11-20): B on the Players page.** A pad's B on a filled seat empties that seat and stays on the page;
the pointer's B (a Wii Remote aimed at the screen) leaves the page from any card. This is the one place where B is not Back
for a pad: the seat has to be freed some way, and a second press on an empty board leaves.

Checked in Dolphin by `scripts/menu_back_real.py`, through the real input path (a DSU server feeds an emulated GameCube
pad, Wii Remote, Wii Remote with a Nunchuk or a Classic Controller plugged in, or the remote's pointer):
- **Tour**, every page in the list, the first B after a page opens must leave it: GameCube pad `same` and `other`, and
  Wii Remote, Nunchuk, Classic Controller and pointer `same` (before the one shared focus of input rework step 3 these
  were "joined" and "unjoined"; the old names still work). `same`: the tested controller presses Down, then B. `other`:
  another controller presses Down just before, so the B acts on the one shared focus another controller moved; the run
  reports on how many pages that order arrived. A pointer takes the focus to the button it hovers, so `other` is run for
  the pad only.
- **Flows**, the way a person gets there (A presses, then B): Settings > General > Memory, Current ISO > Show ISO Info
  and Main > Players, for all five controllers. The pad Players flow runs with a remote aimed at the screen. Since Q9
  (2026-12-10) the Wii Remote and Nunchuk types point away from the screen (Dolphin's `IR/Hide`), so they are key
  controllers, and the pointer type runs only the flows it presses without its D-pad (ISO Info).
- **The Players board with a remote aimed** (`--pb`): `drag_then_tap` (a drag that ends on a coin, then a tap on Back:
  the drag must not leave the page; Back runs only after the press is released), `leave_while_held` (the pointer leaves
  the button while held: no Back) and `pad_mark` (a pad press shows the shared focus mark beside the pointer's
  highlight; a pointer press clears it) and `shared_pad_focus` (the same on a page that is not the Players board, Configure
  Input: the one shared focus stays shown after a pad press, it does not flash for a frame). One state does both:
  `Focus::padFocusShown()` is set by any key press (`Focus::updateFocus`) and cleared when the pointer takes the focus
  (`Focus::hover`), by a pointer's own press (`Focus::pressOn`) or by a page change. While it is set, `Focus::showFocus`
  keeps the ring shown where the pointer is not, and the Players board draws its own marks from it too.
- **Pointer hands carry the seat number (2026-12-09), no corner seat tiles.** The per-controller seat tiles in the
  screen corners are gone. Each hand carries its seat number on its back instead: Menu's own 1
  and 2 digits when the Wii Menu art is on the card, else the built-in glyphs. The hand art is looked up in this
  order: `sd:/wiimenu/pointer/cursor.ash`, then `sd:/mii/cursor.ash`, then the built-in hands. The fist shows only
  while the hand carries something it took with A+B, a Players Mii (`mark_hand_fist`). A click, A+B over nothing and
  the explorer's scroll thumb (taken with A alone) keep the pointing hand; the `PointerFist` setting (Q12, off by
  default) makes A+B over nothing a fist too.
- Breaking the code made them fail (on the build with the join gate): the Back of a controller that had not joined
  removed, the Classic B removed, and the old early return on a shared
  page (`.runs/mbr_k1_*`, `.runs/mbr_p0_*`); for `--pb`, Back that never waits for the release (`drag_then_tap` and
  `leave_while_held`), a left button not counted (`leave_while_held`) and a pad mark hidden while a pointer is shown
  (`pad_mark`), and for `shared_pad_focus` the old `setPointer` that hid the focus every frame (the focus
  flashed on and off: `FS 0, FS 1, FS 0, ...` in the log).
- A Nunchuk or Classic Controller must be plugged in after the remote connects: Dolphin attaches an extension that is
  already there at the first connection, and libogc then never handshakes it (`WPAD_Probe` stays 0). The test plugs it in
  10 s after the pad connects and the debug build logs `WX chan= exp=` (1 Nunchuk, 2 Classic).
- Last full pass when the join gate was removed (input rework step 3): the tour (19 pages; pad joined and unjoined,
  remote, Nunchuk, Classic and pointer joined: 6 runs, all pages left on the first B), the three flows for all five
  controllers (15 runs) and the three `--pb` scenarios. Most scripted walks in `scripts/autoinput` start with a harmless
  first press (`S`, Start): until Q7 (2026-12-10) a page reached from code (`menupage`, `menuopen`) opened with the focus
  hidden and the first press only showed it. Start moves and presses nothing, so the walks keep it and their timing
  (`state_box` had a Down there and has an `S` now; the disc prompt's script lost its leading Up).
  `menu_b_back` presses B first and `ach_book_back` is a button combination. `menu_quit_keys`
  ends in Quit, which leaves no `tty.log`, so its check is that the run ends by itself after the Quit (about 42 s): in both
  the old and the new build Dolphin then reports `Unknown instruction 00000000` at an address in the heap, after
  libogc's `exit()` has written SYSCONF and closed ES. That is the exit with no loader stub in a Dolphin DOL run; whether
  it is a stale callback in the exit path is open (the app's text ends at 0x80378928, the fault PC is above it).
  `ach_book_reseat` gave the same 6 page changes and 10 presses on the old and the new build.
The focus graph (defaults, links, dead ends, reachability) is checked on the host for every engine page, in
`tests/menu_pages_test.cpp` (`checkFocusGraph`), and for Configure Buttons and Customize Co-Op too: their rectangles
are in `src/ui/menu/pages/FreePages.h`, which the frames and the test both read. Not graph-checked: Configure Input (its
buttons, shown and active states and hand links are set at run time by the frame) and Players (one board component; the
cards, coins, Edit ring and pages are the board's own state machine, covered by the flows and the `--pb` scenarios).
Not checked: real hardware (the Wiis run older builds).

### 1.4 The screen types

| Type | Screens | Body |
|---|---|---|
| A. Form with tabs | Settings (5 tabs), Advanced (CPU, GPU, SPU, CD, Input) | rows on the grid |
| B. Form with a title | Advanced Sound, Advanced Graphics, Memory, Achievements settings | type A with a centered title |
| C. Action menu | Main, Current ISO (today's look kept), Load ROM (replaced by the explorer's tabs) | as today |
| D. ISO explorer (full screen) | Load ISO from every source | source tabs (SD, USB, DVD, Network, Recent); the path and a count; a letter strip to jump; the list (8 rows touching, folders with an icon, ".." up, long names cut with "...", the disc count, the format tag rightmost; Recent shows when it was played); a strip with the focused game's facts (cover, format, size, region, last played, achievements, save states) |
| E. Achievements book (full screen) | In Progress / Locked / Earned (+ Leaderboards when the set has them), the detail page | today's layout, polished: the player line (Mii, game, Player n of m, earned, points, one bar), small tabs, six two-line rows (tile, name, description, points; progress, date or rarity under the points); the detail: tile and the full title across the top, text left, unlock picture 296 x 222 right; a hint line |
| F. Readout | ISO Info, USB Pad Test | text rows, then warnings only when in effect |
| G. Picture editor | Configure Buttons, Configure Input, Customize Co-Op | **the body stays as today**; only Configure Buttons' top two lines change (below) |
| H. Card board | Players | today's look kept |
| I. Dialog | MessageBox questions and notices | today's look kept (the Quit question) |
| J. Toast | unlocks, Save Block notices | the PS1 styles in `Docs/design/PS1_STYLES.md`; not a page |

The Achievements-off page has no title: the message, and one centered button to the settings.

**Settings tabs** (agreed): **Video** (Advanced; Screen Mode 4:3 | 16:9 | Force 16:9, Display Interlaced + 240p, Frame Rate cycle + NTSC (was Force NTSC), Filters Off | Near | Bilinear + Trap, Show FPS; Regular, 6 rows, option B chosen 2026-11-04 on `sheet_6_video_options.png`: Deflicker moves to Advanced Graphics beside Deflicker Level, Frame Skip to Advanced > GPU; no setting removed),
**Input** (the tab keeps the name Input, Monty 2026-11-04; Configure Input + Configure Buttons; PSX Pad Type Digital | Analog | Stick Pad (was Stick D-pad), Rumble, Light Gun, Auto Load Slot, Save
Configs (was Save Button Configs)), **Saves** (memory cards and save states only: Memcard Autosave, Save Memcards To,
Memcard Type, Save States Device), **Audio** (Advanced; Enable, Sync, Interpolation, Sound Driver; Output Stereo | Mono added 2026-12-13 as the
6th row, Regular density's limit),
**System** (was General: Advanced, Achievements, Memory; Select BIOS, Boot Through BIOS + Execute BIOS,
Save / Load Settings, Language).

**Configure Buttons' top** (G2, chosen): line 1, the pad as a Cycle at the left ("Port 1: Wiimote +
Nunchuk"; replaces Next and the title line) and, on a Wiimote only, Light Gun Off | On (replaces
Gun/Mouse). Line 2, the slot as a Cycle (**Default**, Slot 1-4, Game), then **Load** and **Save** apart:
Save on Default overwrites the default config. **Built-in** at the right puts back the shipped mapping
(proposed: once Default can be overwritten, something has to restore it).

### 1.5 What the code does today (inventory, 2026-11-04)

*A snapshot of 2026-11-04, before the forms rebuild. The current state, with line counts and where each table lives, is Docs/plans/MENU_FORMS_PLAN.md section 6.*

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
  USB Pad Test, the menu's MEM1/MEM2 use (`Docs/reference/MEMORY_MAP.md`).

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

*Status: superseded by Docs/plans/MENU_FORMS_PLAN.md section 6.*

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

### 1.7 The Turn keys (Monty, 2026-12-08)

**Turn** is the pair of shoulder keys: L and R on a GameCube pad and the Classic shoulders, - and + on a Wii
Remote (one mapping per controller family, `Input::srcHeld` in `InputManager.cpp`). The code already calls it that (`Frame::turn`,
`TurnFn`). It is a shortcut that keeps interaction fast:

- **Arrows move the focus. Turn changes what the screen shows, without moving the focus.**
- What it steps is the screen's sibling: a Settings tab, an Options or list page, a save slot (Current ISO and the
  Slot view), a screenshot (the Screenshot view, fullscreen too), a page of tiles (the grid). Previous is L / -,
  next is R / +. (The explorer: L / R and - / + step its source tab, Left / Right on a row its page; below.)
- On a screen with nothing to turn it does nothing, never something else.
- One place reads it: `Focus::updateFocus` makes Turn once a frame from the key events' page keys (`mark_turn`),
  and `Gui::draw` calls the focused frame's `turn(dir)`. A page
  never reads the pads for it (reading twice in a frame loses a press); a page that has nothing to turn does not
  override `turn`.
- **The list views' rows (Monty, 2026-12-08, issue #17):** on the explorer-density lists (the explorer, Account,
  Cheats, Save States: `glue::ListView`), Left and Right pressed on a row are Turn too: Left the previous page,
  Right the next, the same as L / R (the sort + Turn rule, focus on the new page's first row). On the first page
  Left does nothing, on the last page Right does nothing (focus stays on its row). One page per press: they do not
  repeat while held (Up and Down still do). Focus never moves sideways off a row: a row has no Left or Right link
  (`linkList`); the "^" and "v" arrows keep their own links and are reached with the pointer. How:
  `ListView::rowNav`, the rows' NavFunc, calls `Focus::pressTurn`, which counts as a Turn press in that frame's
  `turnDir`. The tabs, the arrows and every other page are unchanged. Host tests: `menu_pages_test.cpp` lays out
  the explorer and the Account list (`engine::listViewPage`, first, middle and last page) through every focus check.
- **The explorer's triggers step the source tab (Monty, 2026-12-08, issue #17):** on a list view with source tabs
  (the explorer: SD, USB, DVD, Network, Recent) the shoulder triggers step the lit tab, previous / next, always
  round the ends (as the tab row; the TabWrap setting does not apply), the same as A on that tab; there they no
  longer turn the page. The triggers are every family's Turn keys except a Wii Remote's - and +: GameCube and HID
  L / R, Classic and Wii U Pro L / R, the GamePad's ZL / ZR (`SrcKeys::trig`). A Wii Remote's - / + still turn the
  page, and so do Left / Right on a row. Pages without tabs (Account, Cheats, Save States) keep the triggers as
  Turn. How: Focus keeps the trigger presses apart from the other Turn presses; `Focus::turnByTrigger` is true when
  this frame's Turn came from triggers only, and `ListView::turn` then calls the tab's `TabFn` with
  `engine::tabStep(cur, n, dir, true)`. The cost: on a GameCube pad, a HID pad, a Wii U Pro and the GamePad the
  explorer has no button that turns its page except D-pad Left / Right on a row (and the pointer on the arrows).
- **The Wii Remote's - / + step the source tab too (Monty, 2026-12-09):** "The paging buttons should change the ISO
  source tab at the top instead of page up and page down." On a list view with source tabs every family's Turn keys
  step the tab, a Wii Remote's - / + as well; the page turns with Left / Right on a row and the "^" / "v" arrows (the
  pointer). The trigger split is gone (`SrcKeys::trig` removed): `mark_turn` (FocusMarks.h, host test
  `focus_marks_test.c`) gives the frame's Turn and whether it came from the page keys only, and
  `Focus::turnByPageKey` (was `turnByTrigger`) says so to `ListView::turn`. Pages without tabs are unchanged.

### 1.8 The input model (input rework, try/menu-input, 2026-12-10)

How the menu reads its controllers now. The pure rules are in `src/ui/libgui/FocusMarks.h` (host test
`tests/focus_marks_test.c`); change a rule there, not in a page.

- **One frame, in order** (`Gui::draw`): `Input::refreshInput`, `Cursor::updateCursor` (the hover and the pointer
  presses), `Focus::updateFocus` (the key presses, Turn, sort, the list repeat), the focused frame's `Frame::turn`,
  `Input::assignControllers` (every 15 frames), `Input::stepDrags`, then every frame's `Frame::input`, then the draw.
  A page that reads the pointer or the controllers itself does it in `Frame::input`, never in its draw.
- **Input is the only decoder.** `Input::srcHeld` and `Input::srcStick` map each controller family (GameCube pad,
  Wii Remote with or without Nunchuk or Classic, Wii U Pro, GamePad, USB pad) to one key set (`SrcKeys`: D-pad, A, B,
  the page keys prev / next / sort); the left stick counts as the D-pad. `Input::forEachSource` reads every source
  now. `Input::fillEvents` makes this frame's events: one key event per controller that pressed or let go a key
  (`EV_PRESS` / `EV_RELEASE`; keys `EV_SELECT`, `EV_BACK`, `EV_PREV`, `EV_NEXT`, `EV_SORT`; one D-pad direction,
  `mark_key_edge`), then one pointer event per aimed remote that pressed or let go A or B, with where it points.
  Each event carries its controller (`source`) and its seat. An aimed remote's own A and B are pointer events only.
- **A remote is a pointer while aimed, a key controller while not** (Q9, Monty 2026-12-10: "the D-pad works when not
  pointed at the screen"; `mark_remote_strip`). Aimed at the screen, its D-pad (and a Nunchuk's stick, which counts as
  it) is out of its keys on every page (`Input::srcHeld`): no key event, no list repeat. Pointed away, its D-pad, A and
  B are keys like a pad's (A and B stay the pointer's while its B waits, below). Its page keys (-, +, 1: Turn and
  sort) work either way. A Classic Controller's keys are its own and always keys.
  Nothing else reads a key's edge. The queries: `heldVertical` (the lists' hold-to-repeat), `selectHeld` (A held on
  any controller: a Range row's repeat), `stripStep` (the explorer's letter strip: any right or C stick past its
  family's push, then a repeat), `pointer`, `pointerOwner`. After a page change (`clearInputData`) the keys held
  then are no presses on the new page.
- **One focus** (on every page but Players, below). Every controller moves and presses the same focus. It is lit as soon as a page opens, on the button
  a Back returned it to or the page's default (`mark_focus_shown`; a page with no place for it gives a key's press to
  the page), and every key press acts: no first press only shows it (Q7, Monty 2026-12-10: "show it"). With a remote
  aimed its ring shows only under the pointer or after a key (`Focus::showFocus`). Turn and sort come from the page keys of the key events, once a frame (`mark_turn`, 1.7).
- **Pointers.** With several remotes aimed, the remote that last moved or pressed owns the hover (`mark_hover_owner`;
  a press beats a move; ties go to the lowest channel; open question Q6). Its pointer moves the focus to the button
  under it only when it comes onto that button, moves or presses (`mark_hover_takes`): a pointer at rest does not take
  the focus back from the D-pad. Every aimed remote presses its own target: `Cursor::updateCursor` runs each pointer
  event on what that remote's pointer is over, so two remotes on one frame are two presses.
- **B is Back on its press** (Monty 2026-12-11: "Make the B back activate on press not release"), for every
  controller on every page: a pad's or a remote's key B, and an aimed remote's pointer B. One exception: **a pointer's B
  over something A+B picks up waits**, because there it is often the first button of an A+B drag. `Input::fillEvents`
  asks the focused frame, as the drag would (`Frame::dragAt` with A+B at the pointer; nothing is taken), only on the
  frame a B goes down alone; today that is a Players Mii (a strip coin or a seated Mii on a card). There the B waits,
  and is Back on the frame it is let go with no A between, on the screen or off it. The pointer leaving the screen does
  not end the wait (Q14, Monty 2026-12-10): an A that joins it there is still a drag's, and the remote's A and B stay
  the pointer's, not keys, while it waits. If A joins it, it is a drag and no Back (`mark_pointer_wait`); a page change
  or a remote that disconnects drops the wait with no Back. Anywhere else the B is Back at once, so an A that joins it
  later picks nothing up (the page has usually changed). An A that goes down while B is held is no Select
  (`mark_pointer_press`).
- **The framework drag, one per remote** (`Input::stepDrags`, on the focused frame). When a remote's A and B go down
  together, or its A alone (`mark_drag_buttons`), the frame says what its pointer picks up there (`Frame::dragAt`).
  The item follows that remote until one of those buttons is let go (`Frame::dragEnd` at the pointer), or goes back
  when the remote leaves the screen or the page changes (`Frame::dragEnd` with lost; an A+B carry too, Q32, Monty
  2026-12-11: "leaving the screen should drop the mii too"). Two remotes can drag at once,
  never the same item. Users: the Players Miis (A+B) and the explorer's scroll thumb (A alone).
- **Hands: pointer hands per seat, pick hands per controller** (`MarkHand`, `Input::hand` / `Input::handOf` /
  `Input::keyHand`). A pointer's hand is keyed by seat (`mark_hand_slot`: players 1..8 are hands 0..7; a remote with
  no seat, or a player past 8, has its own hand after them); `stepDrags` is its only writer. `mark_hand_for` picks the
  hand a remote steps: the one it carries in, else its seat's, else its own when another remote fills that seat's
  hand. After them each controller has a pick hand of its own (Q18, Monty 2026-12-10: "It should be by controller I'm
  thinking"; `mark_key_hand_slot`: one per source, `Input::SRC_*` + channel, 17 in all), which a page fills with what
  that controller picked with its keys (`Input::keyTake` / `keyDrop`, `mark_hand_key_take`; Q13 below). Every GameCube
  pad, Wii Remote (with its Classic), Wii U Pro, USB pad and the GamePad has its own, seated or not, so two Co-Op
  remotes on one port or two pads with no seat never share one. The cursor and the pages read the hands, and nobody
  keeps a copy. When the auto-assignment moves a remote to another seat, its full pointer hand moves with it
  (`mark_hands_reseat`); a pick hand stays with its controller. The hand shows the fist only while it carries something taken with A+B (`mark_hand_fist`);
  with `PointerFist` = 1 (System > Advanced > Input, "A+B Fist"; Q12, off by default) also while A and B are held over
  nothing (`mark_hand_fist_shown`). A Wii Remote has both kinds but holds one item in all (Q20, Monty 2026-12-11: "one
  hand per Wii Remote"; `mark_remote_pick_slot`): its pointer's A+B take puts back what it picked with its keys (as a
  key pick puts back the one it held; A+B over nothing keeps the pick, and it may take the very Mii it picked).
  Its pointer and its buttons share that one hold (Q30, Monty 2026-12-11: "If it is the same controller it should be
  the same hold"; `mark_hold_slot`, `Input::holdOf`). The Mii its pointer carries with A+B is the Mii its buttons hold
  (its Classic's too): they seat it, move it or put it back with the usual key actions (`Input::keyDrop` /
  `mark_hand_key_drop` end the carry with no drop; a pick of another coin, `Input::keySwap` / `mark_hand_key_swap`,
  puts the carry back first). A carry whose pointer leaves the screen goes back (Q32); a pick of its
  buttons stays. The Mii its buttons picked its pointer brings along when
  aimed: drawn at the remote's mark on the item it points at, or at its hand on nothing (Q29), and its pointer's A on a
  seat card seats it, A on Edit opens its settings, B puts it back. An A-alone drag (the explorer's thumb) is no hold.
  No other controller can take a held Mii, whichever way it is held (Q13).
- **Seats, numbers and labels** (`pad_menu_seat`, `PlugPAD.c`). A seat's player number is its place in seat order:
  port 1's seats, then port 2's (`mark_places`, `mark_player`). A plain port is one seat ("1", "2"), a multitap four
  ("1A".."2D"), a Co-Op port one per player ("P1".."P8", `mark_coop_label`). So with three Co-Op players on port 1,
  port 2 is player 4. Each seat has its own number, color (`mark_color`; players 9..16 reuse 1..8's) and pointer
  hand, so two controllers never share a pointer hand. A controller with no seat is gray with its own id from its port
  (Q22, Monty 2026-12-11; `mark_source_label`, through `Input::seatOf`): "GC1".."GC4" a GameCube pad, "W1".."W4" a Wii
  Remote, "WU1".."WU4" a Wii U Pro, "U1".."U4" a USB pad, "GP" the GamePad, on its pointer hand and its Players mark
  alike (the seat font has G, W and U since then).
- **The Players picker** (Q13, Monty 2026-12-10: "tie it to the picker and make pointers only be able to use A+B so it's
  less confusing"). A Mii a pad picks with A goes into that pad's own pick hand (Q18: `mark_key_hand_slot`, one per
  controller; chan -1, no pointer), not a board state of its own: only that controller seats it (A on a card) or puts
  it back (B), and a Mii in any hand cannot be picked or dragged by another. Each controller holds one pick, all at
  once. A pointer picks and carries only with A+B (the framework drag); its A alone presses the Official button and
  opens a Co-Op card, and a drop on a Co-Op card opens it with the Mii back on the strip; with a Mii its buttons
  picked (Q30), its A seats that Mii on a card. What the board draws for the picks: a Mii in any hand (a pick or a
  pointer's carry) is dim in the strip, as a seated one, with no mark of its holder: the carried coin alone shows who
  holds it (Q28, Monty 2026-12-11; `mark_strip_dim`, `mark_hand_holds` / `Input::holds`), and a held Mii
  previews at 140 of 255 in the well of the card its holder is on (or the Edit slot; two holders there: the last to
  act). A page change empties the pick hands; the first remote aimed after a change drops only the pointers' drags.
- **The Players page: a mark per controller** (C4b, Monty 2026-12-10; mock-up `.runs/mockups/q18_crowd/c4b_all_ids.png`).
  On this page only, each controller has its own place (a Mii coin, a seat card or the Edit slot; `PlayersBoard::Spot`,
  one per `Input::SRC_*` + channel) and its own mark there instead of the one focus ring: an arc of the item's edge in
  its seat color, edged in ink, with its label on a chip on the arc ("1", "2", "1A".."2D", "P1".."P8"; a controller
  with no seat gray with its own id, "GC3", "W2"; `MarkDraw.cpp` `drawMarksRound` / `drawMarksBox`, `markTag`). Round a
  coin the color band is 4 units wide, as a card's frame (r+3..r+7 over ink r+2..r+8; Q26 made it thinner from
  r+3..r+8.5). No LED dots on screen. Several
  controllers on one item split its edge, one arc each in the order they first acted (`mark_crowd`, `MarkActed`), 14
  degrees apart: one arc is the whole ring with its chip on top; two split on the diagonal (chips top right, bottom
  left); three or more start at the top, so four chips sit on the four diagonals (`mark_arc`; a card's frame splits the
  same way, `mark_edge_point` puts its corners on the diagonals). The Mii a controller picked is drawn carried at the
  controller's mark (Monty 2026-12-11: so people see a Mii is in their grasp; its strip coin is dim with no mark, Q28):
  a 34-unit coin ringed in its color beside the item the mark is on, a little over its edge so the item
  stays in sight (alone at the bottom right, with others by its own arc's chip, `mark_carry_deg`; mirrored at the
  screen's right edge), moving with the mark and gone when it is seated or put back (`MarkTag::carry`, drawn by the
  shared mark drawing; the page gives only how to draw a coin). An aimed remote on nothing has no mark: its pick is
  drawn at its pointer hand instead, up left of the tip and touching it, clear of the hand art (Q29, Monty 2026-12-11;
  `drawMarkCarryAtHand`). A pointer's A+B carry hangs on its hand as before (60 units). The page opens with no mark (an exception to Q7 here); a controller's mark appears with its
  first act: its first key press only puts the mark on its start place, a seated controller's own seat card (Q23, Monty
  2026-12-11; a Co-Op player's on its port's card while the ports show) or else the first coin, a B is Back all the same
  (`mark_first_press_acts`), and later presses move it and act there. An aimed remote's place is what its pointer is
  on, and its mark shows there (on nothing: none, its hand shows it). The name and hint lines follow the controller
  that acted last. Turn turns the coins' page for everyone; each controller keeps its place in the page. A Mii's
  settings page (Edit) keeps the one red focus.
- **Wii Remote LEDs** (Q19 a, Monty 2026-12-10). In a game a remote lights the player it plays (`seats.h` `seat_led`,
  0..7, and `seat_led_mask`): players 1..4 one LED, P5 = LEDs 1+4, P6 = 2+4, P7 = 3+4, P8 = 1+2+3 (Co-Op players 5..8
  lit 1..4 again before). A multitap slot lights its one LED, A..D = 1..4. In the menu a remote shows its own channel.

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
