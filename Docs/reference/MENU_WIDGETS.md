# Menu widgets: what there is, where it is used, which to pick

A catalog of the menu's widgets. How the menu is built (layers, frames, adding a row or a page) is in
[MENU_SYSTEM.md](MENU_SYSTEM.md). The design rules (bands, grid, densities, focus) are in
[MENU_PLAN.md](../plans/MENU_PLAN.md) Part 1. This page says what each widget is for, where it is used
today, when to use it, and which Playground page shows it.

## The Playground

The Playground is a debug-only page that shows every widget in every state, so a change to the
framework can be checked in one place.

- **Open it:** Settings > Advanced > Input > Playground > Open. Only debug builds (`PERF_PROF`) have the
  row; the release DOL has no Playground code.
- **Unattended:** `menupage 80` opens the index, `menupage 81` to `88` open its sub-pages (list below).
- **Keys:** A on an index button opens that sub-page. L / R step through sub-pages 81-88 (on the list
  page they turn the list's page). B goes back to the index, and from the index back to Advanced > Input.
- **The walk:** `scripts/autoinput/playground_walk.txt` visits every sub-page, then opens each popup:

      KEEP_FRAMES=1 bash scripts/wsx.sh menu pg_walk --dol build/WiiSXRX_debug.dol \
          --input scripts/autoinput/playground_walk.txt --secs 40

- **One page:** `bash scripts/wsx.sh menu NAME --dol build/WiiSXRX_debug.dol --page 81`
  (add `--set ScreenMode=2` for 16:9).
- **Code:** `src/ui/menu/PlaygroundFrame.cpp` (the frames), `src/ui/menu/pages/PlaygroundPages.h`
  (the tables, which the host test `tests/menu_pages_test.cpp` also lays out and checks).

| menupage | Sub-page | View | What it shows |
|---|---|---|---|
| 80 | Playground | PageView | The index: one button per sub-page |
| 81 | Button Styles | Editor | Each button style in each state |
| 82 | Button Options | Editor | Fit width, maximum width, label modes, heights, a picture button, custom colors |
| 83 | Rows: Regular | PageView | Toggle, Choice, Flags, Cycle, Range and Buttons rows |
| 84 | Rows: Compact | PageView | Small cycles, a choice with an action, inactive buttons, sub-page buttons, a readout |
| 85 | Lists and Tabs | ListView | Source tabs, list rows of each kind, page arrows, three pages |
| 86 | Popups | PageView | Buttons that open the message box, a question, Game Loaded, a fading note, a notice card, the loading bar |
| 87 | Colors | Board | The shared colors of `MenuColors.h`, with their values |
| 88 | Fonts | Board | The text sizes of the standard |

Each view kind is a frame of its own (four `PlaygroundFrame`s), because a `ListView` cannot be hidden.

## Button styles

`menu::Button` (`src/ui/libgui/Button.h`) has four styles. Playground: **Button Styles** (81).

| Style | Purpose | Where it is used | Use it for |
|---|---|---|---|
| `BUTTON_DEFAULT` (`BTN_DEFAULT`) | The old light button: a white face, a red tint when focused | No page. Only `MessageBox`'s unused `buttonImage` | Nothing new. See "Inconsistencies" |
| `BUTTON_STYLEA_NORMAL` (`BTN_A_NRM`) | The dark button with no lit look. Always 56 px high | Message box buttons; `ActionMenu` columns (Main, Current ISO); ListView page arrows; Configure Buttons mappings; Configure Input port and slot | Older free layouts only. New pages use `STANDARD` |
| `BUTTON_STYLEA_SELECT` (`BTN_A_SEL`) | The same art with a lit look (a blue line under the label). Always 56 px high | ListView source tabs (the explorer); Customize Co-Op; Configure Input's mode | Older free layouts only |
| `BUTTON_STANDARD` (`BTN_STD`) | The menu standard (MENU_PLAN 1.2): style A art at any height | PageView rows and tabs (Settings, Options pages); ListView rows (explorer, Account, Cheats); the Current ISO picture; the shot grid; Configure Buttons' cycles | Every new button |

`STANDARD` has two looks besides its default (selectable) one:

| Look | Set with | Purpose | Where it is used |
|---|---|---|---|
| STANDARD plain | `setPlain(true)` | The normal-button art: an action or a cycle, never lit | PageView action buttons (Buttons rows); Configure Buttons' plain buttons |
| STANDARD arrows | `setArrows(true)` | An arrow at each end: a cycle that steps through its values | PageView Cycle rows (the engine sizes the button so the label clears the arrows) |

### States

| State | How it is set | What it looks like |
|---|---|---|
| Normal | (default) | The face |
| Focused | the focus (`FocusManager`) | The focus face (reddish on the dark styles, red tint on DEFAULT) |
| Lit | `setSelected(true)` | A blue line under the label. `STYLEA_NORMAL` and STANDARD plain ignore it |
| Lit + Focused | both | The focus face with the line |
| Inactive | `setActive(false)` | A gray tint and a gray label; it never takes focus (`canTakeFocus` = visible and active) |

There is no pressed state: a press runs the click function, and the button looks the same.

## Button options

Playground: **Button Options** (82).

| Option | Set with | Purpose | Where it is used |
|---|---|---|---|
| Fit width | `setAutoSize(BTN_FIT_WIDTH)` | The width comes from the label plus the padding | Configure Input; Configure Buttons |
| Maximum width | `setMaxWidth(w)` with fit width | A label too wide for `w` is drawn smaller | Configure Buttons' mappings |
| Fixed width | a width, `LABEL_CENTER` | A label too wide for the button is drawn smaller | Every engine button (the engine computes the width) |
| `LABEL_LEFT` | `setLabelMode` | The label starts at the left edge (after `setLabelScissor`) | No page today |
| `LABEL_SCROLL` | `setLabelMode` | A long label moves all the time | No page today |
| `LABEL_SCROLLONFOCUS` | `setLabelMode` | A long label moves while the button has focus | ListView rows (the explorer's long names) |
| Heights | the height | Regular rows 50, Compact rows 40, list rows 34 (`MenuLayout.h`). The label keeps its size: nothing smaller than 34 | PageView rows, ListView rows |
| Picture button | `STD_PIC_BTN_W/H`, the frame paints the picture | A button that frames a picture | Current ISO; the save-state shot grid |
| Custom colors | `setButtonColors(colors[5])` | Its own focus, inactive, active, selected and label colors | Customize Co-Op (a controller's unlit button); Disc Change (the disc in the drive) |

Use fit width only on free layouts. On a PageView or a ListView, the engine computes every width.

## Rows

A PageView row is a label at `STD_LABEL_EDGE` and controls in the control column (`MenuEngine.h`,
`RowKind`). Two densities: Regular (50 px buttons, 6 rows) and Compact (40 px, 7 rows). Playground:
**Rows: Regular** (83) and **Rows: Compact** (84).

| Row kind | Purpose | Where it is used | Use it for |
|---|---|---|---|
| Toggle (`ROW_TOGGLE`) | Its two names as touching segments, the current one lit; a press flips it. It looks like a two-value Choice | No shipped page today (the Playground only) | An on/off setting |
| Choice (`ROW_CHOICE`) | Every value at once, the current one lit | Settings tabs; Options pages (radio rows) | 2 to 4 values that each fit |
| Flags (`ROW_BUTTONS`, toggle marks) | Separate buttons, each lit when on | Settings rows whose buttons are each their own setting | Settings that are on or off on their own |
| Cycle (`ROW_CYCLE`) | One button with arrows; steps and wraps | Settings tabs and Options pages (`SEG_CYCLE*`) | More values than a Choice holds |
| Range (`ROW_RANGE`) | `-` and `+` around a number, no wrap | Current ISO > Cheats, a range cheat's Value page | A number with many values |
| Buttons (`ROW_BUTTONS`) | Actions, never lit | Save Settings; Main and Current ISO (`ActionMenu`) | Things to do |
| Small cycles (`prefix`) | Two short cycles with a text in front of each | Memory: Memcard Type 1 and 2 | Two short settings of one kind on one row |
| Choice + action (`plain`) | A choice with an action at its end | Boot Through BIOS + Execute BIOS | A setting and the action that uses it |
| Inactive slot (`inactive` bits) | A button that is drawn but never focused | Save Settings > This Game with no game | A choice that is not possible now |
| Sub-page buttons (no label) | Buttons that open other pages | Settings: Advanced, Achievements, Memory | Links to sub-pages |
| Segment actions (flat marks) | Touching buttons that are actions | Save Configs (SD, USB) | Short actions of one kind |
| Readout (`ROW_READOUT`) | A text the page writes | Settings and Options rows with an `info` function (`SettingsPages.h`) | A value that the user cannot change |

The footer shows at most two lines of help for the focused row.

## Lists, page arrows and tabs

Playground: **Lists and Tabs** (85).

| Widget | Purpose | Where it is used |
|---|---|---|
| ListView (`glue::ListView`, `MenuGlue.h`) | A list of 34 px rows that touch, eight to a page | Load from SD / USB / SMB (the explorer); Account; Cheats |
| List row kinds (`engine::ListItem`) | A folder (yellow, with an icon), `..`, a dimmed row, a tag (`CHD`), a note (`4 discs`), a depth (a group and its entries), a value, a picture | The explorer (folders, tags, notes, dimmed Recent rows); Cheats (groups, values); save-state slots (pictures) |
| Page arrows | `STYLEA_NORMAL` arrow buttons at each end of the scroll column | Every ListView with more than one page |
| ListView tabs | Source tabs, `STYLEA_SELECT`, the current one lit | The explorer (SD, USB, DVD, Network, Recent) |
| PageView tabs | Tabs of a PageView, `STANDARD` | The Settings tabs |

Use a ListView for anything that can be longer than a page. Use a PageView for settings.

## Popups

Playground: **Popups** (86). Each button opens one popup; the last row shows the last answer.

| Popup | Call | Purpose | Where it is used |
|---|---|---|---|
| Message box | `MessageBox::setMessage(text)` | A box with OK; at most 12 lines | Errors and results everywhere |
| Question | `MessageBox::askMessage(text)` | OK and Cancel (Cancel has the focus first); true for OK | Main > Quit; deleting a save state (save-state slots, shot grid); Current ISO |
| Game Loaded | `MessageBox::setGameLoaded(text, pic)` | The box after a game loads | The explorer (`FileBrowserFrame.cpp`) |
| Fading note | `MessageBox::fadeMessage(text)` | A message with no button that fades by itself | Main ("Loading achievements..."); Configure Buttons (saved) |
| Notice card | `ach_toast_menu_note(title, desc)` | The black card over the page | Achievement notes in the menu |
| Loading bar | `LoadingBar::open`, `showBar(fraction, text)`, `close` | A bar that fills; B stops it | Cheats ("Reading the cheats"); SMB loading (`fileBrowser-SMB.c`); `misc.c` |

The in-game toasts (Save Block, Disc Read, Broadcast) are not menu widgets, so the Playground cannot show them.

## Colors

All menu colors are named in `src/ui/libgui/MenuColors.h`. A `GXColor` literal anywhere in `src/ui`
fails the host test `menu_colors`. Playground: **Colors** (87) shows the shared roles (text, rows,
panels, focus, boxes, the button tints) with their values, over white so that a see-through color shows.
Add a color to `MenuColors.h` with a comment that says where it is used, then use its `MC_` name.

## Fonts

There is one font (`IplFont`, 24 px glyphs). A size is a scale: px / 24. Playground: **Fonts** (88).

| Size | Name | Used for |
|---|---|---|
| 24 px | scale 1.0 | Titles, button labels |
| 32 px | scale 1.35 | The Game Loaded title |
| 20 px | `STD_SHOT_TITLE_PX` | The save-state panel's heading |
| 19 px | scale 0.8 | The Game Loaded rows |
| 16 px | `STD_SUBTITLE_PX` | The line under a title (ISO Info) |
| 14 px | `STD_FACTS_TITLE_PX`, `STD_SHOT_PX` | The facts strip's title, the save-state panel's facts |
| 14 px bold | `glue::textBold` | Emphasis on a Board |
| 13 px | `STD_HELP_PX`, `STD_LIST_PX_TAG` | The footer's help; a list row's tag and note |
| 12 px | `STD_FACTS_PX` | The facts strip's keys and values |

## Inconsistencies found

The Playground made these visible. None is fixed yet.

1. **`BUTTON_DEFAULT` is unused.** No page uses it. Only `MessageBox`'s unused `buttonImage` names it.
   Co-Op takes its look with `setButtonColors` on a `STYLEA_SELECT` button. Its Normal look (a white
   label on a light face) does not read on the light backdrop. A candidate to remove.
2. **Style A and STANDARD are the same art.** They differ only in height (style A forces 56 px) and in
   `setStyle`'s quirks. `STYLEA_NORMAL` is STANDARD plain at 56 px; `STYLEA_SELECT` is STANDARD at 56 px.
3. **Two kinds of tabs.** ListView tabs are `STYLEA_SELECT` (56 px); PageView tabs are `STANDARD`
   (`STD_TAB_H`, 52 px).
4. **Message box buttons are placed by hand.** `MessageBox` positions its own `STYLEA_NORMAL` buttons and
   keeps its own focus table, outside the engine.
5. **No pressed state.** A button looks the same while A is held.
6. **Cycle arrows take no room.** `setArrows` draws the arrows over the label's ends; only the engine's
   width keeps them apart.
7. **`LABEL_LEFT` and `LABEL_SCROLL` are unused.** Only `LABEL_SCROLLONFOCUS` (list rows) and
   `LABEL_CENTER` are used.
8. **`ROW_TOGGLE`'s comment is stale.** `MenuEngine.h` says "one button reading names[value]"; the
   standard layout (`MenuEngine.cpp`, "Toggle = its names as segments") draws two segments.
9. **The loading bar moves the focus.** After `LoadingBar::close`, the page's focus is back on its
   first button (the walk shows it). After a message box, the focus stays on the button that opened it.
