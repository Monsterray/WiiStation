# The menu system: how it is built

A one-page guide for someone new to the menu code. The rules every screen follows (bands, grid, row
kinds, focus) are in [MENU_PLAN.md](../plans/MENU_PLAN.md) Part 1; the rebuild that put every screen on
them is [MENU_FORMS_PLAN.md](../plans/MENU_FORMS_PLAN.md). Folders: [SOURCE_LAYOUT.md](SOURCE_LAYOUT.md).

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
(MENU_PLAN 1.1, "screens that keep today's look"), but it gets no layout check and no generated focus.

## One frame

`Gui::draw` (`src/ui/libgui/Gui.cpp`) runs once per menu frame, from `MenuContext::isRunning`:

1. **Input.** `Input::refreshInput` scans every controller family that is due (GameCube pads, Wii
   Remotes, Wii U Pro Controllers, the GamePad, a USB pad) and steps the input script (`menukeys`).
   It is the one place that reads the pads (`Input::srcHeld` / `srcStick`: one mapping per family, the
   stick as a D-pad) and makes this frame's key and pointer events, each with its controller and seat.
   Everything else reads those events and Input's queries. The whole model: MENU_PLAN 1.8.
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
   `SEG_CYCLE`, `SEG_ACT`; the header explains each) and its footer help. Pick the kind by MENU_PLAN 1.3: Toggle, Choice,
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
