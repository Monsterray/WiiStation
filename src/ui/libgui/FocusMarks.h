/* FocusMarks.h - the pure part of the menu's per-controller input: the player colors and the seat
 * arithmetic the pointers show (each hand in its seat color with its seat number, Cursor::drawCursor;
 * the corner tiles per controller are gone since 2026-12-09), the focus carry and Turn. No libogc in
 * here, so a host test can run it (C and C++). The seat lookup is pad_menu_seat (PlugPAD.c).
 *
 * Player number = the seat's place in seat order 1A,1B,1C,1D,2A,2B,2C,2D, where a port that is
 * not a multitap is one seat: no multitap, port 1 = player 1 and port 2 = player 2; multitap on
 * port 1 and a plain pad on port 2, port 2 = player 5. */

#ifndef FOCUSMARKS_H
#define FOCUSMARKS_H

/* The kinds of controller the menu reads (pad_menu_seat's first argument) */
enum { MARK_GC = 0, MARK_WII = 1, MARK_WUPC = 2, MARK_HID = 3, MARK_DRC = 4 };

/* Players 1..8: blue, red, green, orange-yellow, purple, orange, teal, pink. Seats 1-4 are the Wii
 * Menu's own player colors (cursor.ash: (0,140,255), (255,56,56), (16,189,13), (255,156,0)). dark: the label is
 * dark ink (on the light colors), else white. Index 0 is the gray of a controller with no seat. */
typedef struct { unsigned char r, g, b, dark; } MarkColor;

#define MARK_COLORS 9		/* the gray of no seat and players 1..8 */

static const MarkColor markColors[MARK_COLORS] = {
	{140, 140, 140, 0},
	{  0, 140, 255, 0},
	{255,  56,  56, 0},
	{ 16, 189,  13, 0},
	{255, 156,   0, 1},
	{150,  60, 200, 0},
	{240, 105,  20, 1},
	{  0, 175, 190, 0},
	{235,  80, 150, 0}
};

/* The player number 1..8 of a seat. port 0/1; slot 0..3 (0 for a plain port); tap0: port 1 is a
 * multitap (it takes four places before port 2's first). */
static inline int mark_player(int tap0, int port, int slot)
{
	return (port ? (tap0 ? 4 : 1) : 0) + slot + 1;
}

/* "1", "2", or with a multitap "1A".."2D" */
static inline void mark_label(char out[4], int port, int slot, int tap)
{
	out[0] = (char)('1' + port);
	out[1] = tap ? (char)('A' + slot) : 0;
	out[2] = 0;
}

/* After a page change, which controller's marker stays lit on the new page: the one whose press
 * caused the change (press_src, -1 = none, a change from code), on a page with a focus per
 * controller (not shared) that has a place to put it. -1 = every marker stays hidden until its
 * controller moves. */
static inline int mark_carry_source(int press_src, int new_page_shared, int has_target)
{
	return (press_src >= 0 && !new_page_shared && has_target) ? press_src : -1;
}

/* One frame's Turn (Focus::updateFocus, MENU_PLAN 1.7). key_prev / key_next: a page key pressed this frame on any
 * controller (previous: L of a GameCube, HID, Classic or Wii U Pro pad, the GamePad's ZL, a Wii Remote's -; next: R,
 * ZR, +); row_dir: an explorer row's Left (-1) or Right (+1) (Focus::pressTurn), 0 none. Returns -1 previous, +1 next,
 * 0 neither or both. *by_key: the Turn came from the page keys only. On a list with source tabs (the explorer) the page
 * keys step the lit tab (glue::ListView::turn, issue #17); a row's Left / Right turns its page. */
static inline int mark_turn(int key_prev, int key_next, int row_dir, int *by_key)
{
	const int prev = key_prev || row_dir < 0, next = key_next || row_dir > 0;
	const int dir = prev == next ? 0 : prev ? -1 : 1;
	*by_key = dir != 0 && row_dir == 0;
	return dir;
}

#endif
