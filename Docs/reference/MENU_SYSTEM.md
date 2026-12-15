# The menu system: how it is built

A one-page guide for someone new to the menu code. The rules every screen follows (bands, grid, row
kinds, Turn, input) are in "The standard" at the end of this page (sections 1.1-1.4, 1.7, 1.8; they were
MENU_PLAN Part 1, now [history/MENU_PLAN.md](../history/MENU_PLAN.md)); the rebuild that put every screen on
them is [MENU_FORMS_PLAN.md](../history/MENU_FORMS_PLAN.md). Folders: [SOURCE_LAYOUT.md](SOURCE_LAYOUT.md).

## The layers

| Layer | Where | What it does |
|---|---|---|
| libgui | `src/ui/libgui/` | GX drawing (`GraphicsGX`), widgets (`Button`, `TextBox`, `Image`, `Frame`), the font (`IPLFont`), input (`InputManager`), focus (`FocusManager`), the pointer (`CursorManager`), `MessageBox`, the frame loop (`Gui`). It includes nothing from `menu/` or `src/features/` |
| The engine | `src/ui/menu/MenuEngine.h/.cpp` | Pure C++, no libogc: a `Page` (tabs or title, rows, free buttons) in, a `Layout` (every control's rectangle, text, focus links) out. It measures text and computes every width; `checkLayout` finds overlaps, text too wide, unreachable controls. Host-tested |
| Glue (forms) | `src/ui/menu/MenuGlue.h`, `MenuPageView.h` | Puts libgui widgets on the engine's rectangles. One view per kind of screen: `PageView` (rows: Settings tabs, Options pages), `ActionMenu` (a column of buttons: Main, Current ISO), `ListView` (a list: the explorer, Account, Cheats), `Editor` (free buttons at the author's rectangles: Configure Input, Configure Buttons, Customize Co-Op), `Board` (a page that paints itself) |
| Pages | `src/ui/menu/*Frame.cpp`, `src/ui/menu/pages/*.h` | One `Frame` per screen. The row tables are plain data in `pages/` (`SettingsPages.h`, `OptionsPages.h`, `ActionPages.h`, `FreePages.h`), so the host test reads the same tables the menu runs. `MenuContext.cpp` makes every frame at start and switches between them |

**Engine forms and hand-painted Boards.** Most screens are forms: the frame builds an `engine::Page`
from its table, the view lays it out once per page show, and libgui draws the buttons. The achievements
book, Players and USB Pad Test are `Board`s: one component whose `paint()` draws everything itself and
whose `onInput()` takes one input step per frame. A Board keeps today's look where a form would not fit
(1.1 below, "screens that keep today's look"), but it gets no layout check and no generated focus.

## One frame

`Gui::draw` (`src/ui/libgui/Gui.cpp`) runs once per menu frame, from `MenuContext::isRunning`:

1. **Input.** `Input::refreshInput` scans every controller family that is due (GameCube pads, Wii
   Remotes, Wii U Pro Controllers, the GamePad, a USB pad) and steps the input script (`menukeys`).
   It is the one place that reads the pads (`Input::srcHeld` / `srcStick`: one mapping per family, the
   stick as a D-pad) and makes this frame's key and pointer events, each with its controller and seat.
   Everything else reads those events and Input's queries. The whole model: 1.8 below.
2. **Pointer, then focus.** `Cursor::updateCursor` runs the hover and each aimed remote's pointer presses;
   `Focus::updateFocus` runs the key events on the one focus (moves and presses, Turn, sort), with
   hold-to-repeat (`ListRepeat.h`). B is Back from every controller. Then the focused frame's `turn`,
   `Input::assignControllers` (the port auto-assignment, every 15 frames), `Input::stepDrags` (the
   framework drag) and every frame's `Frame::input` (a page's own input step).
3. **Draw.** The background, each frame's `drawChildren` (a view's `update()` reads the page keys,
   `glue::readInput` reads only the sort keys, Z/1/ZR/R1; Turn (L/R, tabs or pages) goes through `Focus`, one read a frame in `Gui::draw`, and `Frame::turn`), the logo, focus marks, the
   achievement notice, a MessageBox or loading bar, and the pointers.

Nothing is laid out per frame: a page is laid out when it is shown or its contents change.

## How to add a row

1. The setting: one line in the `OPTIONS` table (`src/wii/GamecubeMain.cpp`). It gives the key, the
   label and the value names, and the settings file reads and writes it from there.
2. The row: one line in the page's table, `pages/SettingsPages.h` (a Settings tab) or `pages/OptionsPages.h`
   (an Options page), with the row kind and the segments bound to the key (`SEG_SET`, `SEG_FLAG`,
   `SEG_CYCLE`, `SEG_ACT`; the header explains each) and its footer help. Pick the kind by 1.3 below: Toggle, Choice,
   Flags, Cycle only for stepped values, Range for a number with `-` and `+`, Buttons, Readout.
3. Check it on the host: `sh tests/menu_engine/run.sh` (`tests/menu_pages_test.cpp` lays out every
   page and checks its focus graph; a row that does not fit fails, and the fix is shorter words).
4. Look at it: `bash scripts/wsx.sh menu NAME --dol build/WiiSXRX_debug.dol --page N`, or walk all
   pages with `scripts/menu_pages_walk.sh`.

## How to add a page

1. A `Frame` subclass in `src/ui/menu/` (copy the nearest one of the same kind: `OptionsFrame` for
   rows, `AccountFrame` for a list, `CustomizeCoopFrame` for free buttons).
2. Its table in `pages/` when it has rows, so `tests/menu_pages_test.cpp` can check it.
3. Register it in `MenuContext` (`MenuContext.h` `FRAME_*`, made in the `MenuContext` constructor) and
   open it from a button with `pMenuContext->setActiveFrame(...)`. Give it a `menupage <n>` number in
   `MenuContext.cpp` so scripts and `wsx.sh menu --page` can open it.
4. A walk script in `scripts/autoinput/` that presses every control, and a before/after frame diff.

New row kinds go into the engine (`RowKind`, `layoutStandard`, `controlBound`, `rowValid`) with a host
test in `tests/menu_engine_test.cpp`; the Range row and List groups (`groupRows`) are the latest examples.
The Cheats page (`CheatsFrame.cpp`) is the model of a page made of these pieces only: a `ListView` over
`groupRows`, the facts strip under it (`engine::factsLayout` and `factsWrap` for the numbers and a long text,
`glue::factsPanel` and `factsText` to draw; the explorer uses the same two; a frame that fills only the first
column asks `factsLayout(b, 1)` and its values run the strip's width), the game's name as the title with the disc
ID under it (`Page::subtitle`), and a `PageView` with a Range row,
whose "-" and "+" repeat while A is held (`PageView::heldMs`, `engine::rangeStep(row, dir, heldMs)` steps faster
on a long hold). A script holds A with lower-case `a` in `menukeys`.
The save-state slots (`SaveStatesFrame.cpp`) add pictures: a `ListView` whose rows have a picture box
(`ListItem::pic`, `setPicture`), the facts strip in one column, and a filled slot opened big (`StateSlotFrame`):
a `PageView` with no title ("Slot N" heads the facts in the panel) and Buttons rows Load + Save and Delete at `Page::rowY0`, over a panel laid out by
`engine::shotLayout` and `shotLines` (the picture at 2.5x, the facts as "Key: value" lines) and drawn with
`glue::shotPanel` and `shotText`.
The screenshot grid (`FRAME_SHOTGRID`) and the Screenshot view (`FRAME_SHOTVIEW`) are in `ShotGridFrame.cpp`: the grid is a
4 x 3 page of picture tiles (the first is Take Screenshot), opened by Current ISO's Screenshots; A on a tile opens the view
(the picture, Delete, the facts strip).

## Where things live

| What | Where |
|---|---|
| Pad input, scripted presses | `src/ui/libgui/InputManager.cpp` (the key mapping per controller family: `Input::srcHeld`, `srcStick`; the events); the pure rules in `FocusMarks.h` |
| Screen geometry (bands, grid, densities, list rows) | `src/ui/libgui/MenuLayout.h` (`STD_*`) |
| Fonts | `src/ui/libgui/IPLFont.cpp`; the font files on the card, `release/sd/wiistation/fonts/*.dat` (made with `scripts/genfont.py`; the `MenuFont` setting picks one) |
| Textures (background, logo, buttons, controller pictures) | `src/ui/libgui/MenuResources.S` / `.h`, from `src/ui/libgui/resources/*.tx` |
| Translations | the runtime `src/ui/i18n/gettext.cpp`; the texts `release/sd/wiistation/lang/*.lang` (built in through `i18n/filelist.h`). Every label goes through `gettext`, so a new label needs no code to be translated, only a line in each `.lang` |
| Settings and their values | `OPTIONS` in `src/wii/GamecubeMain.cpp`; the values in `src/wii/wiiSXconfig.h` |
| Host tests | `tests/menu_engine/run.sh` (`menu_engine_test.cpp`, `menu_pages_test.cpp`); `tests/run_all.sh` runs all |
| Dolphin checks | `wsx.sh menu`, `scripts/menu_pages_walk.sh`, `scripts/autoinput/*_walk.txt`, `wsx.sh frames` |

## The standard (sections 1.1-1.4, 1.7, 1.8)

Decided 2026-11-04 (Monty), built as MENU_FORMS_PLAN steps 1-12; Turn 2026-12-08; input model 2026-12-10.
Section numbers are the old MENU_PLAN ones, which code comments cite (`MENU_SYSTEM 1.3`).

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
