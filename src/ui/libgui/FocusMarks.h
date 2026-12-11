/* FocusMarks.h - the pure part of the menu's input: the player colors and the seat arithmetic the
 * pointers show (every aimed remote's hand in its seat color with its seat number, Cursor::drawCursor;
 * the corner tiles per controller are gone since 2026-12-09), the one focus (lit when a page opens), Turn, which remote owns the hover, a pointer's presses (B waits for an A+B), the
 * framework drag, one per remote, and the hands it fills, keyed by seat. No libogc in
 * here, so a host test can run it (C and C++). The seat lookup is pad_menu_seat (PlugPAD.c).
 *
 * Player number = the seat's place in seat order: port 1's seats, then port 2's. A plain port is one seat, a multitap
 * four (A..D), a Co-Op port one per player (P1..P8): no multitap, port 1 = player 1 and port 2 = player 2; multitap on
 * port 1 and a plain pad on port 2, port 2 = player 5; three Co-Op players on port 1, port 2 = player 4. */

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

/* The places port 1 takes in seat order, before port 2's first: one for a plain port, four for a multitap (tap), its
 * players for a Co-Op port (coop: coopPlayers, 1..8; 0 when the port is not Co-Op) */
static inline int mark_places(int tap, int coop)
{
	return coop > 0 ? (coop > 8 ? 8 : coop) : tap ? 4 : 1;
}

/* The player number of a seat, 1..16. port 0/1; slot: the multitap slot 0..3, the Co-Op player 0..7, 0 for a plain
 * port; places0: the places port 1 takes (mark_places). Each seat has its own number, so each has its own hand
 * (mark_hand_slot); past 8 (Co-Op on port 1 and more players on port 2) the colors go round (mark_color). */
static inline int mark_player(int places0, int port, int slot)
{
	return (port ? places0 : 0) + slot + 1;
}

/* A player's color, the index in markColors: 0 the gray of no seat, players 9..16 take 1..8's again */
static inline int mark_color(int player)
{
	return player < 1 ? 0 : (player - 1) % 8 + 1;
}

/* "1", "2", or with a multitap "1A".."2D" */
static inline void mark_label(char out[4], int port, int slot, int tap)
{
	out[0] = (char)('1' + port);
	out[1] = tap ? (char)('A' + slot) : 0;
	out[2] = 0;
}

/* The id of a controller with no seat, from its own port (Q22, Monty 2026-12-11): source = Input::SRC_* + channel, so
 * source / 4 is its family (MARK_GC..MARK_DRC) and source & 3 its channel. "GC1".."GC4" a GameCube pad, "W1".."W4" a
 * Wii Remote (with its Nunchuk or Classic), "WU1".."WU4" a Wii U Pro Controller, "U1".."U4" a USB pad, "GP" the Wii U
 * GamePad. It shows in gray (mark_color 0) where a seated controller shows its seat ("1", "1A", "P1"). Every character
 * is in the pointers' seat font (scripts/make_seat_font.py). */
static inline void mark_source_label(char out[4], int source)
{
	static const char *const fam[5] = { "GC", "W", "WU", "U", "GP" };
	const int f = source < 0 ? 0 : source / 4 > 4 ? 4 : source / 4;
	int n = 0;
	for (const char *p = fam[f]; *p; p++)
		out[n++] = *p;
	if (f != MARK_DRC)
		out[n++] = (char)('1' + (source & 3));
	out[n] = 0;
}

/* A Co-Op player's label, "P1".."P8" (player 0..7; the Players board's seat "1 P1" less its port). Its Wii Remote's
 * LEDs show the same number (seats.h seat_led, seat_led_mask: players 1..4 light one LED, 5..8 two or three: P5 = 1+4,
 * P6 = 2+4, P7 = 3+4, P8 = 1+2+3; Q19, Monty 2026-12-10). */
static inline void mark_coop_label(char out[4], int player)
{
	out[0] = 'P';
	out[1] = (char)('1' + (player & 7));
	out[2] = 0;
}

/* The menu has one focus (input rework step 3, 2026-12-09): every controller moves it and presses it, and a pointer
 * over a button moves it there. It is lit as soon as a page opens, and every key press acts: no first press only shows
 * it (Monty, Q7, 2026-12-10: "show it"). With a remote aimed its ring shows only under the pointer or after a key
 * (Focus::showFocus), as before. */

/* After a page change, whether the focus is lit on the new page: the page has a place for it (has_target: a Back's
 * button, else the page's default). A page with none (a readout, the loading bar) gives a key's press to the page. */
static inline int mark_focus_shown(int has_target)
{
	return has_target != 0;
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

/* The lowest channel in a mask of remotes (bit n = channel n), -1 none */
static inline int mark_lowest_chan(unsigned mask)
{
	for (int i = 0; i < 4; i++)
		if (mask & (1u << i))
			return i;
	return -1;
}

/* How far (menu units, on either axis) a pointer goes from where it last moved before it counts as moved again: a
 * remote held still, or resting on a table, shakes a few units */
#define MARK_HOVER_MOVE 10.0f

/* A pointer at (x, y) moved since it last moved at (ax, ay) (its anchor; the caller sets the anchor to (x, y) when it
 * did) */
static inline int mark_pointer_moved(float ax, float ay, float x, float y)
{
	const float dx = x - ax, dy = y - ay;
	return dx > MARK_HOVER_MOVE || dx < -MARK_HOVER_MOVE || dy > MARK_HOVER_MOVE || dy < -MARK_HOVER_MOVE;
}

/* THE hover rule (Q6, not confirmed by the user yet; change it here only): with several remotes aimed, the one that
 * last moved or pressed owns the hover (its pointer moves the one focus and its A / B press what it points at). owner:
 * last frame's (-1 none); aimed, moved, pressed: bit n = remote n this frame (a remote that comes onto the screen has
 * moved). A press beats a move; the owner keeps the hover while it moves or presses too, and while nobody else does.
 * Several others at once: the lowest channel. -1: no remote aimed. */
static inline int mark_hover_owner(int owner, unsigned aimed, unsigned moved, unsigned pressed)
{
	aimed &= 0xfu;
	moved &= aimed;
	pressed &= aimed;
	const int own = owner >= 0 && owner < 4;
	if (pressed)
		return own && (pressed & (1u << owner)) ? owner : mark_lowest_chan(pressed);
	if (moved)
		return own && (moved & (1u << owner)) ? owner : mark_lowest_chan(moved);
	if (own && (aimed & (1u << owner)))
		return owner;
	return mark_lowest_chan(aimed);
}

/* Whether the owner's pointer moves the focus to the button under it (hit: there is one) this frame: when it came
 * onto that button (hit_changed), or moved or pressed (active). A pointer resting on a button does not take the focus
 * back from the D-pad. */
static inline int mark_hover_takes(int hit, int hit_changed, int active)
{
	return hit && (hit_changed || active);
}

/* A pointer's A and B as presses (Input::PTR_A = 1, PTR_B = 2; held includes this frame's down). A and B held together
 * are a drag: an A that goes down while B is held, or on the same frame, is no Select; a B while A is held is no Back.
 * Returns the presses that count (1 A, 2 B; a B press then waits, mark_pointer_wait). */
static inline unsigned mark_pointer_press(unsigned held, unsigned down)
{
	unsigned r = 0;
	if ((down & 1u) && !(held & 2u))
		r |= 1u;
	if ((down & 2u) && !(held & 1u))
		r |= 2u;
	return r;
}

/* A Wii Remote is a pointer while it is aimed at the screen and a key controller while it is not (Q9, Monty 2026-12-10:
 * "the D-pad works when not pointed at the screen"). What it keeps from the keys (Input::srcHeld, Input::fillEvents):
 * aimed, its A and B (its pointer's presses) and its D-pad, with a Nunchuk's stick that counts as it (no focus moves
 * under a pointer, on any page); not aimed, nothing, except its A and B while its B waits off the screen
 * (mark_pointer_wait). Its other keys (the page keys -, +, 1) stay keys. A Classic Controller's keys are its own. */
enum { MARK_STRIP_AB = 1, MARK_STRIP_DPAD = 2 };
static inline unsigned mark_remote_strip(int aimed, int waiting)
{
	return (aimed || waiting ? MARK_STRIP_AB : 0u) | (aimed ? MARK_STRIP_DPAD : 0u);
}

/* Input events (input rework step 4): Input::refreshInput turns each frame's controllers into press and release events
 * that carry the controller and its seat; the focus, the cursor and the pages' input steps read only those. */

/* A controller's keys that went down this frame (its keys now: cur, last frame: prev), less strip (an aimed remote's
 * own A and B: pointer presses, never key presses). For the keys let go, swap cur and prev. *dir: the one D-pad
 * direction among them (mask: its D-pad bits; two at once are none): 0 none, 1 left, 2 right, 3 down, 4 up (as
 * Focus::DIRECTION_*). 0: no event. */
static inline unsigned mark_key_edge(unsigned cur, unsigned prev, unsigned strip, unsigned mask, unsigned left,
				     unsigned right, unsigned down, unsigned up, int *dir)
{
	const unsigned d = cur & ~prev & ~strip, m = d & mask;
	*dir = !m ? 0 : m == left ? 1 : m == right ? 2 : m == down ? 3 : m == up ? 4 : 0;
	return d;
}

/* A pointer's B waits (input rework step 5, every page): B alone is Back, but B is usually the first of an A+B drag's
 * two buttons, and a B that turns into A+B is no Back. So a B that goes down alone waits (*wait = 1) and is the Back
 * press on the frame it is let go with no A between; A joining it ends the wait with no press. The pointer leaving
 * the screen does not end the wait (Monty, Q14, 2026-12-10): a held B is no Back until it is let go, on the screen or
 * off it, and an A that joins it off the screen is still a drag's. A remote that is gone (present 0: no longer
 * connected) drops its wait with no press: it let nothing go. press: mark_pointer_press's presses this frame; held:
 * the remote's A / B now. Returns the presses that count now (1 A, 2 B: the waiting B). */
static inline unsigned mark_pointer_wait(unsigned press, unsigned held, int present, unsigned char *wait)
{
	if (press & 2u) {		/* B went down alone: it waits */
		*wait = 1;
		return press & ~2u;
	}
	if (!*wait)
		return press;
	if (!present || (held & 1u)) {	/* gone, or A joined it (a drag): no Back */
		*wait = 0;
		return press;
	}
	if (!(held & 2u)) {		/* let go, on the screen or off it: the Back */
		*wait = 0;
		return press | 2u;
	}
	return press;
}

/* One frame's pointer events, in channel order: for each aimed remote (bit n of aimed) its A pressed
 * (mark_pointer_press; none when cleared: the first frame after the menu's input was cleared, a page change, so a
 * button held across it is no press on the new page), its B as mark_pointer_wait lets it through (wait[4]: each
 * remote's waiting B, kept by the caller; cleared drops them), and its A / B let go. A remote that is not aimed has an
 * event only when its waiting B runs (let go off the screen: the Back, with that B's release). held, down, up: each
 * remote's A / B (1 A, 2 B); present: the remotes connected (bit n; aimed is a part of it).
 * Every aimed remote's press counts, not only the hover owner's: two remotes pressing on one frame are two presses,
 * each on what its own pointer is over (mark_in_box). Returns how many remotes have one (out[0..n-1]). */
typedef struct { int chan; unsigned press, release; } MarkPtrEvent;
static inline int mark_pointer_events(unsigned present, unsigned aimed, const unsigned char held[4],
				      const unsigned char down[4], const unsigned char up[4], int cleared, unsigned char wait[4],
				      MarkPtrEvent out[4])
{
	int n = 0;
	for (int i = 0; i < 4; i++) {
		const int on = (aimed & (1u << i)) != 0;
		if (cleared)
			wait[i] = 0;
		if (!on && !wait[i])
			continue;
		const unsigned press = mark_pointer_wait(on && !cleared ? mark_pointer_press(held[i], down[i]) : 0, held[i],
							 (present & (1u << i)) != 0, &wait[i]);
		const unsigned release = on ? up[i] & 3u : (press & 2u) ? up[i] & 2u : 0;
		if (!press && !release)
			continue;
		out[n].chan = i;
		out[n].press = press;
		out[n].release = release;
		n++;
	}
	return n;
}

/* The cursor's hit test: (x, y) strictly inside a box (x0, x1, y0, y1) */
static inline int mark_in_box(const float box[4], float x, float y)
{
	return x > box[0] && x < box[1] && y > box[2] && y < box[3];
}

/* A remote's pointer x on the menu. libogc gives 0..640 (WPAD_SetVRes); a 16:9 menu (wide) is 848 units wide from -104,
 * so the same aim lands on the same spot of the picture. The menu's only copy of this conversion (Input::refreshInput). */
static inline float mark_pointer_x(float ir_x, int wide)
{
	return wide ? ir_x * 848 / 640 - 104 : ir_x;
}

/* The framework drag (input rework step 5, Input::stepDrags): one drag per remote, on what its pointer is over when its
 * drag buttons go down together, following that remote until one of them is let go. Two kinds: A+B (a Players Mii;
 * B first is the usual order, mark_pointer_wait) and A alone (the explorer's scroll thumb). The page says which items a
 * combination picks up (Frame::dragAt). */

/* The drag buttons a remote pressed together this frame (held: A / B now, down: went down this frame; 1 A, 2 B): 3 when
 * A and B are both held now and were not both before, 1 when A went down with B not held (A's own press), else 0. */
static inline unsigned mark_drag_buttons(unsigned held, unsigned down)
{
	held &= 3u;
	down &= 3u;
	if (held == 3u && (held & ~down) != 3u)
		return 3u;
	if ((down & 1u) && !(held & 2u))
		return 1u;
	return 0;
}

/* The hands (input rework step 6): the one model of what each hand holds. Two kinds, two writers: a pointer's hand,
 * keyed by seat, which the framework drag (Input::stepDrags) fills for a pointer's A+B or A; and a controller's pick
 * hand, keyed by the controller itself (Q18), which a page fills with what that controller picked with its keys
 * (Input::keyTake / keyDrop, mark_hand_key_take: the Players Miis a pad picks, Q13). The cursor draws each pointer hand
 * from it (the fist: mark_hand_fist) and the pages read it (the Players board draws each carried Mii at its hand and
 * marks every picked one, the explorer's scroll thumb follows its hand). Nobody keeps a copy. A remote with no seat (or
 * a player past 8) has a pointer hand of its own after the eight seats' (mark_hand_slot), so it can carry too. A Wii
 * Remote has both kinds but one hold (Q20, Q30, mark_remote_pick_slot, mark_hold_slot): what its pointer carries with
 * A+B is what its buttons hold, and what its buttons picked its pointer brings along when aimed. */
enum { MARK_HAND_EMPTY = 0, MARK_HAND_MII, MARK_HAND_ITEM };
#define MARK_SEATS 8
#define MARK_KEY_HANDS 17	/* one pick hand per controller the menu reads (Input::NUM_SRC: 4 GameCube pads, 4 Wii
				 * Remotes, 4 Wii U Pros, 4 USB pads, the GamePad) */
#define MARK_HAND_KEYS (MARK_SEATS + 4)	/* the first pick hand: controller (source) s picks into MARK_HAND_KEYS + s */
#define MARK_HANDS (MARK_HAND_KEYS + MARK_KEY_HANDS)	/* players 1..8's pointer hands, one per remote with no seat or
							 * a player past 8, then one pick hand per controller */

typedef struct MarkHand {
	unsigned char kind;	/* MARK_HAND_EMPTY, MARK_HAND_MII (a Players Mii), MARK_HAND_ITEM (a scroll thumb, anything else) */
	unsigned char hold;	/* the buttons that keep it (1 A, 2 B): 1 for an item of A alone, 3 for A+B; 0 a key's pick */
	unsigned char fresh;	/* taken this frame: its pointer has not moved it yet */
	signed char chan;	/* the remote whose pointer carries it; -1 a key controller's pick (no pointer, no place) */
	short item;		/* the page's own number for it (Frame::dragAt): a Mii's index, the explorer's thumb */
	short dx, dy;		/* where the pointer took it: the item's origin less the pointer (menu units) */
	float x, y;		/* where that pointer is now (menu coordinates; when it left the screen, where it last was) */
} MarkHand;

/* The hand a remote fills: its seat's (player 1..8), or with no seat (0) or a player past 8 the remote's own */
static inline int mark_hand_slot(int seat, int chan)
{
	return seat >= 1 && seat <= MARK_SEATS ? seat - 1 : MARK_SEATS + (chan & 3);
}

/* The pick hand a controller (source: Input::SRC_* + channel; a pad, a remote pointed away, a Classic on its remote)
 * fills with its keys: its own, whatever its seat (Q18, Monty 2026-12-10: "It should be by controller"). No two
 * controllers share one: two pads with no seat, or two Co-Op remotes on one port, each hold their own pick. -1: no
 * such controller. */
static inline int mark_key_hand_slot(int source)
{
	return source >= 0 && source < MARK_KEY_HANDS ? MARK_HAND_KEYS + source : -1;
}

/* The controller (source) whose pick hand slot is, -1 a pointer hand or none: who holds a picked item (a label can
 * name it: Input::seatOf) */
static inline int mark_key_hand_source(int slot)
{
	return slot >= MARK_HAND_KEYS && slot < MARK_HANDS ? slot - MARK_HAND_KEYS : -1;
}

/* A Wii Remote's pick hand (remote chan 0..3: source MARK_WII * 4 + chan). A remote has one hand (Q20, Monty
 * 2026-12-11): it holds at most one item, picked with its pointer (A+B, the framework drag) or with its keys (pointed
 * away, or its Classic). mark_hand_step and mark_hand_key_take keep that rule on the two places it can sit. */
static inline int mark_remote_pick_slot(int chan)
{
	return mark_key_hand_slot(MARK_WII * 4 + (chan & 3));
}

/* The controller (source) that holds item of kind in its pick hand, -1 none: every picked item stays marked, whichever
 * controller pressed last (Q18) */
static inline int mark_key_holder(const MarkHand h[MARK_HANDS], int kind, int item)
{
	for (int i = MARK_HAND_KEYS; i < MARK_HANDS; i++)
		if (kind != MARK_HAND_EMPTY && h[i].kind == kind && h[i].item == item)
			return i - MARK_HAND_KEYS;
	return -1;
}

/* Any hand holds item of kind: a pick (any controller's) or a pointer's carry */
static inline int mark_hand_holds(const MarkHand h[MARK_HANDS], int kind, int item)
{
	for (int i = 0; i < MARK_HANDS; i++)
		if (kind != MARK_HAND_EMPTY && h[i].kind == kind && h[i].item == item)
			return 1;
	return 0;
}

/* A Players strip coin is dim when its Mii is seated or picked up (held in any hand, mark_hand_holds): Q28, Monty
 * 2026-12-11, the carried coin alone shows who holds it; bright only when free to pick */
static inline int mark_strip_dim(int seated, int held)
{
	return seated || held;
}

/* The hand that remote chan (0..3) carries in with its pointer, -1 none (a remote fills at most one) */
static inline int mark_hand_of(const MarkHand h[MARK_HANDS], int chan)
{
	for (int i = 0; i < MARK_HANDS; i++)
		if (chan >= 0 && h[i].kind != MARK_HAND_EMPTY && h[i].chan == chan)
			return i;
	return -1;
}

/* The hand a Wii Remote (source MARK_WII * 4 + chan) carries in with its pointer's A+B (hold 3, a pick: a Players
 * Mii), -1 none or not a remote. An item of A alone (the explorer's thumb) is a drag, not a hold. */
static inline int mark_remote_carry_slot(const MarkHand h[MARK_HANDS], int source)
{
	if (source < MARK_WII * 4 || source >= MARK_WII * 4 + 4)
		return -1;
	const int s = mark_hand_of(h, source - MARK_WII * 4);
	return s >= 0 && h[s].hold == 3u ? s : -1;
}

/* The hand that holds what a controller (source) holds, -1 nothing: its pick hand; for a Wii Remote whose pick hand is
 * empty, its pointer's A+B carry. One controller, one hold (Q30, Monty 2026-12-11: "If it is the same controller it
 * should be the same hold"): the Mii a remote's pointer carries is the Mii its buttons (its Classic too) hold, so they
 * can seat it, move it or put it back with the usual key actions. */
static inline int mark_hold_slot(const MarkHand h[MARK_HANDS], int source)
{
	const int slot = mark_key_hand_slot(source);
	if (slot < 0)
		return -1;
	return h[slot].kind != MARK_HAND_EMPTY ? slot : mark_remote_carry_slot(h, source);
}

/* A controller's hold goes (seated or put back): its pick hand empties, and a Wii Remote's pointer carry with it (Q30:
 * the same hold). The carry ends with no drop: the page has put the item where it goes. */
static inline void mark_hand_key_drop(MarkHand h[MARK_HANDS], int source)
{
	const int slot = mark_key_hand_slot(source), carry = mark_remote_carry_slot(h, source);
	if (slot >= 0)
		h[slot].kind = MARK_HAND_EMPTY;
	if (carry >= 0)
		h[carry].kind = MARK_HAND_EMPTY;
}

/* A controller picks item up with its keys (Q13: a Players Mii a pad picks with A; slot: its own pick hand,
 * mark_key_hand_slot, Q18): only into its empty pick hand, and never an item another hand holds (a pointer's or another
 * controller's), so two players never hold one Mii. The hand has no pointer (chan -1, hold 0): the page shows it at the
 * focus. 1 taken, 0 not. Putting it back or seating it empties the hand (Input::keyDrop). A Wii Remote whose pointer
 * carries holds that already (Q30, one hold: its hold is not empty); mark_hand_key_swap puts the carry back first. */
static inline int mark_hand_key_take(MarkHand h[MARK_HANDS], int slot, int kind, int item)
{
	const int src = mark_key_hand_source(slot);
	if (src < 0 || kind == MARK_HAND_EMPTY || h[slot].kind != MARK_HAND_EMPTY)
		return 0;
	if (src >= MARK_WII * 4 && src < MARK_WII * 4 + 4 && mark_hand_of(h, src - MARK_WII * 4) >= 0)
		return 0;
	for (int i = 0; i < MARK_HANDS; i++)
		if (h[i].kind == kind && h[i].item == item)
			return 0;
	MarkHand *m = &h[slot];
	m->kind = (unsigned char)kind;
	m->hold = 0;
	m->fresh = 0;
	m->chan = -1;
	m->item = (short)item;
	m->dx = m->dy = 0;
	m->x = m->y = 0;
	return 1;
}

/* A controller's keys pick item in place of what it holds (a pad's A on a coin; Q13, Q18, Q30): refused, nothing
 * changed, while another controller's hand holds item; else its hold goes back (its pick, a remote's pointer carry:
 * mark_hand_key_drop) and its pick hand takes item (it may be the very item it held). 1 taken, 0 not. */
static inline int mark_hand_key_swap(MarkHand h[MARK_HANDS], int source, int kind, int item)
{
	const int slot = mark_key_hand_slot(source), carry = mark_remote_carry_slot(h, source);
	if (slot < 0 || kind == MARK_HAND_EMPTY)
		return 0;
	for (int i = 0; i < MARK_HANDS; i++)
		if (i != slot && i != carry && h[i].kind == kind && h[i].item == item)
			return 0;
	mark_hand_key_drop(h, source);
	return mark_hand_key_take(h, slot, kind, item);
}

/* The hand remote chan steps this frame (mark_hand_step's slot; Input::stepDrags): the one it carries in, else its
 * seat's (mark_hand_slot). A seat's hand that another remote fills is never this one's (two remotes on one seat: not
 * with the menu's seat numbers, pad_menu_seat, but a remote with its buttons up must never drop another's item): then
 * the remote's own, which only it ever fills. */
static inline int mark_hand_for(const MarkHand h[MARK_HANDS], int seat, int chan)
{
	const int full = mark_hand_of(h, chan);
	if (full >= 0)
		return full;
	const int s = mark_hand_slot(seat, chan);
	return h[s].kind != MARK_HAND_EMPTY ? MARK_SEATS + (chan & 3) : s;
}

/* The hand art's fist (PointerArt pa_pose_for): the hand holds something it took with A+B (a Players Mii). An empty
 * hand, a click, A+B over nothing (unless PointerFist: mark_hand_fist_shown) and an item of A alone (the explorer's
 * thumb) keep the pointing hand. */
static inline int mark_hand_fist(const MarkHand *h)
{
	return h && h->kind != MARK_HAND_EMPTY && h->hold == 3u;
}

/* The fist the cursor draws for a remote (Cursor::drawCursor): mark_hand_fist, and with the PointerFist setting on
 * (fist_empty 1) also an empty hand whose A and B are both held (held: 1 A, 2 B), A+B over nothing. Off (0, the
 * default): only a hand that carries what it took with A+B (Monty, Q12, 2026-12-10: "easy to turn on or off"). */
static inline int mark_hand_fist_shown(const MarkHand *h, unsigned held, int fist_empty)
{
	if (h && h->kind != MARK_HAND_EMPTY)
		return mark_hand_fist(h);
	return fist_empty && (held & 3u) == 3u;
}

/* The seats changed (the auto-assignment can move a remote to another seat): each full hand moves with its remote to
 * that remote's slot now (slot[4]: mark_hand_slot of each remote's seat). A seat is one controller's, so two remotes
 * never share a slot; if a slot is taken all the same, the hand goes to its remote's own slot (no seat). A pick hand
 * (chan -1) is its controller's, not its seat's (Q18): it stays where it is. */
static inline void mark_hands_reseat(MarkHand h[MARK_HANDS], const int slot[4])
{
	MarkHand t[MARK_HANDS];
	for (int i = 0; i < MARK_HANDS; i++) {
		t[i] = h[i];
		if (h[i].chan >= 0)
			t[i].kind = MARK_HAND_EMPTY;
	}
	for (int i = 0; i < MARK_HANDS; i++) {
		if (h[i].kind == MARK_HAND_EMPTY || h[i].chan < 0)
			continue;
		const int ch = h[i].chan & 3;
		int s = slot[ch];
		if (s < 0 || s >= MARK_HANDS || t[s].kind != MARK_HAND_EMPTY)
			s = MARK_SEATS + ch;
		t[s] = h[i];
	}
	for (int i = 0; i < MARK_HANDS; i++)
		h[i] = t[i];
}

/* One remote's drag, one frame, on the hands. slot: the hand it fills (mark_hand_of while it carries, else
 * mark_hand_slot); aimed: its pointer is on screen; ab: carrying, the hand's hold buttons are all still held; not
 * carrying, its drag buttons went down together this frame (mark_drag_buttons); take: what its pointer picks up with
 * them (Frame::dragAt, with chan, hold and the pointer set by the caller; kind MARK_HAND_EMPTY or NULL: nothing). An
 * item in another hand cannot be taken, so two players never hold one Mii. *out: the hand taken, dropped or lost (kind
 * MARK_HAND_EMPTY on MARK_DRAG_NONE). Returns MARK_DRAG_NONE, MARK_DRAG_TAKE (picked up; fresh), MARK_DRAG_DROP (let
 * go: the caller puts it where the pointer is), MARK_DRAG_LOST (the pointer left the screen: the item goes back) or
 * MARK_DRAG_KEPT (the pointer left the screen carrying with A+B: the remote's buttons keep it, Q30, in its pick hand).
 * One hand per remote (Q20): what the remote (take->chan) picked with its keys goes back when its pointer takes
 * something, as a key pick puts back the one it held; the item it picked can be taken so (its own pick never stops it).
 * A+B over nothing keeps the pick. */
enum { MARK_DRAG_NONE = 0, MARK_DRAG_TAKE, MARK_DRAG_DROP, MARK_DRAG_LOST, MARK_DRAG_KEPT };
static inline int mark_hand_step(MarkHand h[MARK_HANDS], int slot, int aimed, int ab, const MarkHand *take, MarkHand *out)
{
	out->kind = MARK_HAND_EMPTY;
	if (slot < 0 || slot >= MARK_HANDS)
		return MARK_DRAG_NONE;
	MarkHand *m = &h[slot];
	if (m->kind != MARK_HAND_EMPTY && (!aimed || !ab)) {
		*out = *m;
		m->kind = MARK_HAND_EMPTY;
		const int pick = out->chan >= 0 ? mark_remote_pick_slot(out->chan) : -1;
		if (!aimed && out->hold == 3u && pick >= 0 && h[pick].kind == MARK_HAND_EMPTY) {
			/* one hold (Q30): the pointer is gone, the buttons still hold it, as a key pick */
			h[pick] = *out;
			h[pick].hold = 0;
			h[pick].fresh = 0;
			h[pick].chan = -1;
			h[pick].dx = h[pick].dy = 0;
			return MARK_DRAG_KEPT;
		}
		return aimed ? MARK_DRAG_DROP : MARK_DRAG_LOST;
	}
	if (m->kind != MARK_HAND_EMPTY || !aimed || !ab || !take || take->kind == MARK_HAND_EMPTY)
		return MARK_DRAG_NONE;
	const int pick = take->chan >= 0 ? mark_remote_pick_slot(take->chan) : -1;
	for (int i = 0; i < MARK_HANDS; i++)
		if (i != slot && i != pick && h[i].kind == take->kind && h[i].item == take->item)
			return MARK_DRAG_NONE;
	if (pick >= 0)
		h[pick].kind = MARK_HAND_EMPTY;
	*m = *take;
	m->fresh = 1;
	*out = *m;
	return MARK_DRAG_TAKE;
}

/* ---- The Players page: a mark per controller (C4b, Monty 2026-12-10) ----
 * On the Players board each controller has a place of its own (a Mii coin, a seat card, the Edit slot) and shows its
 * mark there: an arc of the item's edge in its seat color (mark_color) with its label on a chip on the arc ("1", "1A",
 * "P1"; with no seat gray and its own id, "GC3", "W2": Input::seatOf, mark_source_label). The Mii a controller holds in
 * its pick hand (mark_key_holder) is drawn carried at the controller's mark, beside the item it is on, so everyone sees
 * whose grasp it is in (MarkDraw.cpp, MarkTag::carry); an aimed remote on nothing draws it at its pointer hand (Q29),
 * and a pointer's A+B carry hangs on its hand. A Mii in any hand is dim in the strip, with no mark of its holder (Q28,
 * Monty 2026-12-11: the carried coin alone shows who holds it). No LED dots on screen. The page opens with no mark; a controller's comes with its first act (a key press, or an aimed remote's
 * pointer on an item). The marks take the place of the one focus on that page only; every other page keeps the one
 * shared focus. MarkDraw.cpp draws them (drawMarksRound, drawMarksBox). */
#define MARK_SOURCES MARK_KEY_HANDS	/* the controllers (Input::SRC_* + channel), as the pick hands */

/* Who acted since the page opened, in order: order[s] is 0 for a controller that has not, else its place (1 the first).
 * The arcs on one item go round in that order. */
typedef struct { unsigned char order[MARK_SOURCES]; unsigned char next; } MarkActed;

static inline void mark_acted_reset(MarkActed *a)
{
	for (int i = 0; i < MARK_SOURCES; i++)
		a->order[i] = 0;
	a->next = 0;
}

/* Controller source acts: its first act gives it the next place. 1 its first act (its mark appears), 0 a later one, -1
 * no such controller. */
static inline int mark_act(MarkActed *a, int source)
{
	if (source < 0 || source >= MARK_SOURCES)
		return -1;
	if (a->order[source])
		return 0;
	if (a->next < 255)
		a->next++;
	a->order[source] = a->next;
	return 1;
}

/* A controller's first key press on the Players page: it has no mark yet to move or to press with, so the press only
 * puts its mark on its start place (a seated controller's own seat card, Q23, Monty 2026-12-11; with no seat, or its
 * seat's card not shown, the first coin); a B is Back all the same. Later presses act (as everywhere, Q7). 1: the press
 * acts. */
static inline int mark_first_press_acts(int first, int back)
{
	return first <= 0 || back;
}

/* The controllers marked on one item, in the order they acted. on: bit s set for controller s on the item or holding it
 * (one mark each, whichever); only those that acted count. out: the controllers; returns how many. */
static inline int mark_crowd(const MarkActed *a, unsigned on, int out[MARK_SOURCES])
{
	int n = 0;
	for (int s = 0; s < MARK_SOURCES; s++)
		if ((on & (1u << s)) && a->order[s]) {
			int k = n++;
			while (k > 0 && a->order[out[k - 1]] > a->order[s]) {
				out[k] = out[k - 1];
				k--;
			}
			out[k] = s;
		}
	return n;
}

/* Arc i of n round one item, in degrees (0 right, 90 down: the screen's y). One arc is the whole edge with its chip on
 * top; two split on the diagonal, their chips top right and bottom left; three or more start at the top, so with four
 * every chip sits on a diagonal. MARK_ARC_GAP degrees between two arcs. *mid: where its chip sits. */
#define MARK_ARC_GAP 14.0f
static inline void mark_arc(int n, int i, float *a0, float *a1, float *mid)
{
	if (n <= 1) {
		*a0 = -90.0f;
		*a1 = 270.0f;
		*mid = -90.0f;
		return;
	}
	const float span = 360.0f / (float)n, start = n == 2 ? -135.0f : -90.0f;
	*a0 = start + (float)i * span + MARK_ARC_GAP / 2;
	*a1 = start + (float)(i + 1) * span - MARK_ARC_GAP / 2;
	*mid = start + ((float)i + 0.5f) * span;
}

/* Where the item a controller's pick hand holds is drawn carried at its mark (MarkDraw.cpp, MarkTag::carry), in
 * mark_arc's degrees: alone on the item, at its bottom right (45; its chip is on top); with others, at its own arc's
 * middle, beyond its chip, so each carried coin sits by its own arc. An item at the screen's right edge (the Edit
 * slot) takes the point mirrored left to right, 180 - deg. */
static inline float mark_carry_deg(int n, int i)
{
	float a0, a1, mid;
	if (n <= 1)
		return 45.0f;
	mark_arc(n, i, &a0, &a1, &mid);
	return mid;
}

/* The point at angle deg (mark_arc's) on the edge of a box (x, y, w, h), measured so its corners sit on the diagonals
 * (-45 top right, 45 bottom right, 135 bottom left, 225 top left) whatever its shape and each side runs evenly between
 * its corners: a seat card's frame splits as a coin's ring does, and four chips sit on its corners. *side: 0 right, 1
 * bottom, 2 left, 3 top (a point on a corner is on the side that starts there). */
static inline void mark_edge_point(float x, float y, float w, float h, float deg, float *px, float *py, int *side)
{
	float a = deg;
	while (a < -45.0f)
		a += 360.0f;
	while (a >= 315.0f)
		a -= 360.0f;
	const int s = a < 45.0f ? 0 : a < 135.0f ? 1 : a < 225.0f ? 2 : 3;
	const float t = (a - (-45.0f + 90.0f * (float)s)) / 90.0f;
	if (s == 0) { *px = x + w; *py = y + t * h; }
	else if (s == 1) { *px = x + w - t * w; *py = y + h; }
	else if (s == 2) { *px = x; *py = y + h - t * h; }
	else { *px = x + t * w; *py = y; }
	if (side)
		*side = s;
}

#endif
