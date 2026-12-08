/**
 * WiiStation - MenuColors.h
 *
 * Every color the menu draws, by role, in one place (the geometry is in MenuLayout.h). A page
 * that needs a color takes it from here; a new role gets a new name here, with where it is
 * used. tests/menu_colors_test.c (host suite menu_colors) fails when a GXColor literal appears
 * anywhere else in src/ui/menu or src/ui/libgui.
 *
 * FOCUS IS NOT A COLOR. A focused button shows its focus face (Button, BUTTON_STANDARD: the
 * focus image, IMAGE_STYLEA_BUTTONFOCUS), so every focused thing on a page looks the same. A
 * custom-drawn thing that takes focus is made a Button (as Current ISO's picture is), or draws
 * one of the named focus marks below (MC_FOCUS_FRAME on the light pages, MC_ROW_FOCUS on the
 * dark strips). Never a color of its own.
 *
 * Merge before you add: when a page needs "a dark text" or "a frame around a picture", use the
 * shared name. Art that only one page draws (the controller pictures, the book's tabs, the
 * Players sockets) is grouped by page at the end.
 *
 * Player colors (the controller markers, players 1..8) are not here: they are markColors in
 * FocusMarks.h, which host tests build without libogc.
 *
 * This program is free software; you can redistribute it and/
 * or modify it under the terms of the GNU General Public Li-
 * cence as published by the Free Software Foundation; either
 * version 2 of the Licence, or any later version.
 *
 * This program is distributed in the hope that it will be use-
 * ful, but WITHOUT ANY WARRANTY; without even the implied war-
 * ranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public Licence for more details.
 *
**/

#ifndef MENUCOLORS_H
#define MENUCOLORS_H

#include <gccore.h>

/* The same color with another alpha (a fade, a picture that comes in) */
static inline GXColor mc_alpha(GXColor c, u8 a) { c.a = a; return c; }

/* ---- Shared ---------------------------------------------------------------------------- */

static constexpr GXColor MC_WHITE       = {255, 255, 255, 255};	/* text and glyphs on the dark buttons and panels; a picture drawn untinted */
static constexpr GXColor MC_BLACK       = {  0,   0,   0, 255};	/* the EFB clear, the fade to black, GX state (fog, the backdrop's TEV constant) */
static constexpr GXColor MC_TRANSPARENT = {  0,   0,   0,   0};	/* Graphics' color before anything sets one */

/* Text on the light background */
static constexpr GXColor MC_TITLE       = { 56,  56,  56, 255};	/* a page title (engine ROLE_TITLE, TextBox's label) */
static constexpr GXColor MC_TEXT        = { 60,  60,  60, 255};	/* dark text: the subtitle, the ISO Info band's lines, the book's and Players' text */
static constexpr GXColor MC_TEXT_STRONG = { 30,  30,  30, 255};	/* the ISO Info band's game name */
static constexpr GXColor MC_TEXT_DIM    = { 90,  90,  90, 255};	/* second-rank text: the book's and Players' notes and counts */
static constexpr GXColor MC_FREE_TEXT   = { 40,  40,  40, 255};	/* a list page's free text (engine ROLE_FREE_TEXT) */
static constexpr GXColor MC_HELP        = { 44,  44,  44, 255};	/* the footer's help lines (render.py HELP_COL) */
static constexpr GXColor MC_WARNING     = {184,  49,  47, 255};	/* a warning line (Players: a seated Mii is gone) */

/* Text and marks on the dark rows and panels (the list rows, the facts strip, the shot panel) */
static constexpr GXColor MC_ROW_TEXT    = {200, 200, 200, 255};	/* a list's row texts, the facts strip's and shot panel's keys, a live scroll thumb */
static constexpr GXColor MC_VALUE       = {245, 245, 245, 255};	/* the facts strip's and shot panel's values; a letter that has games */
static constexpr GXColor MC_ABSENT      = {160, 160, 160, 255};	/* a Recent row whose device is not there */
static constexpr GXColor MC_ABSENT_FOCUS = {235, 210, 210, 255};	/* the same row focused (160 grey did not read on the focus face) */
static constexpr GXColor MC_FOLDER      = {254, 213,  95, 255};	/* a folder row: its label and its icon */
static constexpr GXColor MC_DEAD        = {110, 110, 110, 255};	/* a list's arrow or scroll thumb with nowhere to go */

/* Panels, rows, frames */
static constexpr GXColor MC_PANEL       = { 45,  45,  45, 168};	/* the facts strip and the shot panel */
static constexpr GXColor MC_PANEL_EDGE  = {255, 255, 255,  40};	/* the light top line of a panel or a letter cell; a list's scroll track */
static constexpr GXColor MC_ROW         = { 58,  58,  62, 255};	/* a cell of the explorer's letter strip */
static constexpr GXColor MC_ROW_EMPTY   = {140, 140, 140, 255};	/* a letter strip letter with no games */
static constexpr GXColor MC_FRAME_EDGE  = {120, 120, 120, 255};	/* the frame of a picture: the cover, a save-state picture, an achievement badge */
static constexpr GXColor MC_EMPTY_BOX   = { 24,  24,  24, 255};	/* a picture slot with no picture (save states) */
static constexpr GXColor MC_HINT_BAR    = { 52,  52,  52, 255};	/* the band of a page's hint line (hintLine: the book) */

/* Focus marks for custom-drawn things (see the top: a Button is better) */
static constexpr GXColor MC_FOCUS_FRAME = {184,  49,  47, 255};	/* the frame around a focused item on a light page: a book entry, a Players card, field, coin, Edit */
static constexpr GXColor MC_ROW_FOCUS   = { 92,  92, 100, 255};	/* the focused cell of the letter strip */
static constexpr GXColor MC_ROW_FOCUS_LINE = { 61, 181, 204, 255};	/* the line under the focused letter */

/* Message box and loading bar */
static constexpr GXColor MC_BOX         = {100, 100, 100, 210};	/* the box of a message and of the loading bar */
static constexpr GXColor MC_BOX_TRACK   = {  0,   0,   0, 210};	/* the loading bar's empty track */
static constexpr GXColor MC_BOX_BAR     = {104, 125, 205, 210};	/* the loading bar's fill */
static constexpr GXColor MC_NOTE_WARNING = {255, 210, 110, 255};	/* a message's note that starts "Warning" */
static constexpr GXColor MC_NOTE        = {170, 230, 170, 255};	/* a message's other notes */

/* Button looks (focus, inactive, active, selected, label: Button::setButtonColors) */
static constexpr GXColor MC_BTN_FOCUS_TINT = {255, 100, 100, 255};	/* BUTTON_DEFAULT's focus tint (the old style; Co-Op's buttons) */
static constexpr GXColor MC_BTN_INACTIVE = {255, 255, 255,  70};	/* BUTTON_DEFAULT, inactive */
static constexpr GXColor MC_BTN_ACTIVE  = {255, 255, 255, 130};	/* BUTTON_DEFAULT, active */
static constexpr GXColor MC_BTN_INACTIVE_FACE = {200, 200, 200, 255};	/* the styled buttons, inactive (Button, Disc Change) */
static constexpr GXColor MC_BTN_FADED   = {255, 255, 255,  90};	/* Disc Change: the disc in the drive, a label not a choice */
static constexpr GXColor MC_BTN_ARROW   = {225, 225, 225, 255};	/* the cycle arrows of an active value button */

/* Others in libgui */
static constexpr GXColor MC_MARK_INK    = { 20,  20,  20, 255};	/* a controller marker tile's edge, and its label on the light player colors */
static constexpr GXColor MC_TOUR_TEXT   = {255, 255, 120, 255};	/* the filter tour's line (GraphicsGX) */
static constexpr GXColor MC_STATUS_BOX  = { 87,  90, 100, 128};	/* the input status bar's box */
static constexpr GXColor MC_STATUS_OFF  = {192, 192, 192, 192};	/* the input status bar, a port with nothing in it */

/* ---- Art, by page ---------------------------------------------------------------------- */

/* Main: the badge on Players while a controller has no seat */
static constexpr GXColor MC_MAIN_BADGE_RING = {120,  78,   0, 255};
static constexpr GXColor MC_MAIN_BADGE  = {255, 176,  32, 255};

/* Co-Op: a button the player's controller does not have (grey, still pressable) */
static constexpr GXColor MC_COOP_UNLIT  = { 90,  90,  90, 255};	/* its inactive and active face; also the lit ones' inactive face */
static constexpr GXColor MC_COOP_UNLIT_LABEL = {120, 120, 120, 255};	/* its label */

/* Configure Buttons: the controller pictures */
static constexpr GXColor MC_PAD_BLUE    = {  1,  29, 169, 255};
static constexpr GXColor MC_PAD_RED     = {254,  32,  21, 255};
static constexpr GXColor MC_PAD_GREEN   = {  8, 147,  48, 255};
static constexpr GXColor MC_PAD_YELLOW  = {255, 192,   1, 255};
static constexpr GXColor MC_PAD_LINES   = {150, 150, 255, 255};
static constexpr GXColor MC_PAD_GREY    = { 80,  80,  80, 255};	/* the lines of the analog sensitivity box */

/* USB pad test */
static constexpr GXColor MC_PADTEST_LIT = {255, 200,   0, 255};	/* a pressed button */
static constexpr GXColor MC_PADTEST_OFF = {160, 160, 160, 255};

/* The achievements book (its tabs are a bluish grey set) */
static constexpr GXColor MC_BOOK_GREEN  = { 44, 120,  58, 255};	/* the header's progress bar, "earned by" */
static constexpr GXColor MC_BOOK_BLUE   = { 60, 110, 190, 255};	/* an achievement's progress bar */
static constexpr GXColor MC_BOOK_PAGE   = {238, 238, 238, 255};	/* the page under the tabs */
static constexpr GXColor MC_BOOK_TAB_BLUE  = { 62, 112, 196, 255};	/* the color edge of the In progress tab */
static constexpr GXColor MC_BOOK_TAB_GREY  = {120, 120, 128, 255};	/* the color edge of Locked and Leaderboards */
static constexpr GXColor MC_BOOK_TAB_GREEN = { 74, 150,  86, 255};	/* the color edge of Earned */
static constexpr GXColor MC_BOOK_TAB_EDGE  = {150, 150, 156, 255};	/* the chosen tab's outline */
static constexpr GXColor MC_BOOK_TAB_EDGE_OFF = {172, 172, 178, 255};	/* the other tabs' outline */
static constexpr GXColor MC_BOOK_TAB_OFF   = {206, 206, 210, 255};	/* the other tabs' face */
static constexpr GXColor MC_BOOK_TAB_LINE  = {188, 188, 192, 255};	/* the line where another tab meets the page */
static constexpr GXColor MC_BOOK_TAB_LABEL = { 45,  45,  50, 255};	/* the chosen tab's label */
static constexpr GXColor MC_BOOK_TAB_LABEL_OFF = { 95,  95, 100, 255};	/* the other tabs' labels */
static constexpr GXColor MC_BOOK_ROW    = {222, 222, 222, 255};	/* an entry not earned */
static constexpr GXColor MC_BOOK_ROW_EARNED = {208, 226, 208, 255};	/* an entry earned */
static constexpr GXColor MC_BOOK_ROW_MINE = {196, 214, 240, 255};	/* a seated player's leaderboard row */
static constexpr GXColor MC_BOOK_BADGE_LOCKED = {150, 150, 150, 255};	/* the tint of a badge not earned */
static constexpr GXColor MC_BOOK_BADGE_NONE = {140, 140, 140, 255};	/* no badge picture, not earned */
static constexpr GXColor MC_BOOK_BADGE_NONE_EARNED = { 92, 112, 150, 255};	/* no badge picture, earned */
static constexpr GXColor MC_BOOK_BAR_EDGE = {150, 150, 150, 255};	/* a progress bar's edge */
static constexpr GXColor MC_BOOK_BAR_TRACK = {206, 206, 206, 255};	/* a progress bar's empty part */
static constexpr GXColor MC_BOOK_AVATAR_BOX = {196, 196, 196, 255};	/* behind the player's coin in the header */
static constexpr GXColor MC_BOOK_SCROLL_TRACK = {196, 196, 196, 255};
static constexpr GXColor MC_BOOK_SCROLL_THUMB = {110, 110, 110, 255};
static constexpr GXColor MC_BOOK_META   = {150, 100,  20, 255};	/* the detail's facts line (points, type, Unofficial) */
static constexpr GXColor MC_BOOK_SHOT_EDGE = { 30,  30,  30, 255};	/* the frame of the detail's picture */
static constexpr GXColor MC_BOOK_SHOT_EMPTY = {215, 215, 215, 255};	/* the detail's picture before it is taken */

/* Players */
static constexpr GXColor MC_PLAYERS_GOLD = {255, 210,  58, 255};	/* Official on; a socket's pins in use */
static constexpr GXColor MC_PLAYERS_PALE = {236, 236, 236, 255};	/* hints on the dark bottom of the page */
static constexpr GXColor MC_PLAYERS_INITIAL = { 51,  51,  51, 255};	/* a Mii's initial on the light favorite colors */
static constexpr GXColor MC_PLAYERS_BAND = {180, 180, 180, 255};	/* the band behind a Mii */
static constexpr GXColor MC_PLAYERS_BAND_TOP = {207, 207, 207, 255};
static constexpr GXColor MC_PLAYERS_BAND_BOTTOM = {154, 154, 154, 255};
static constexpr GXColor MC_PLAYERS_WELL_SHADOW = {196, 196, 196, 255};	/* a coin's well: the light lip below it */
static constexpr GXColor MC_PLAYERS_WELL_RIM = {118, 118, 118, 255};
static constexpr GXColor MC_PLAYERS_WELL = {146, 146, 146, 255};
static constexpr GXColor MC_PLAYERS_SOCKET_RIM = {143, 143, 143, 255};	/* a PS1 controller socket */
static constexpr GXColor MC_PLAYERS_SOCKET_HOLE = { 38,  38,  38, 255};
static constexpr GXColor MC_PLAYERS_SOCKET_WALL = {163, 163, 163, 255};
static constexpr GXColor MC_PLAYERS_SOCKET_PIN = { 74,  74,  74, 255};	/* a pin not in use */
static constexpr GXColor MC_PLAYERS_BOX_EDGE = {146, 146, 146, 255};	/* the edge of a card and of the account field */
static constexpr GXColor MC_PLAYERS_CARD = {158, 158, 158, 255};	/* a card with no controller */
static constexpr GXColor MC_PLAYERS_CARD_PAD = {169, 169, 169, 255};	/* a card with its controller in */
static constexpr GXColor MC_PLAYERS_FIELD = {200, 200, 200, 255};	/* the account field */
static constexpr GXColor MC_PLAYERS_GROUP_BTN = { 90,  90,  90, 255};	/* a Co-Op card's "..." button */
static constexpr GXColor MC_PLAYERS_OFFICIAL_EDGE = { 96,  96,  96, 255};	/* the Official button */
static constexpr GXColor MC_PLAYERS_OFFICIAL = {120, 120, 120, 255};
static constexpr GXColor MC_PLAYERS_OFFICIAL_TEXT = {214, 214, 214, 255};
static constexpr GXColor MC_PLAYERS_OFFICIAL_EDGE_OFF = {150, 150, 150, 255};	/* the Official button, disabled */
static constexpr GXColor MC_PLAYERS_OFFICIAL_OFF = {172, 172, 172, 255};
static constexpr GXColor MC_PLAYERS_OFFICIAL_TEXT_OFF = {146, 146, 146, 255};

#endif
