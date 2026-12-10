/* Host test of the menu's input rules (src/ui/libgui/FocusMarks.h): the player number, label and color
 * of a seat (each pointer's hand), the one focus, Turn, the hover owner, a pointer's presses, and the
 * Players board's drags.   focus_marks_test        exit status = failed checks */
#include "../src/ui/libgui/FocusMarks.h"

#include <stdio.h>
#include <string.h>

static int checks, failed;

#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int label_is(int port, int slot, int tap, const char *want)
{
	char l[4];
	mark_label(l, port, slot, tap);
	return strcmp(l, want) == 0;
}

int main(void)
{
	int p, s;

	/* No multitap: port 1 is player 1, port 2 is player 2; labels "1" and "2" */
	CHECK(mark_player(0, 0, 0) == 1);
	CHECK(mark_player(0, 1, 0) == 2);
	CHECK(label_is(0, 0, 0, "1") && label_is(1, 0, 0, "2"));

	/* A multitap on port 1 only: its slots are players 1..4, the plain port 2 is player 5 */
	for (s = 0; s < 4; s++)
		CHECK(mark_player(1, 0, s) == s + 1);
	CHECK(mark_player(1, 1, 0) == 5);
	CHECK(label_is(0, 0, 1, "1A") && label_is(0, 3, 1, "1D"));
	CHECK(label_is(1, 0, 0, "2"));

	/* A multitap on both: 1A..1D = 1..4, 2A..2D = 5..8 */
	for (s = 0; s < 4; s++)
		CHECK(mark_player(1, 1, s) == 5 + s);
	CHECK(label_is(1, 0, 1, "2A") && label_is(1, 3, 1, "2D"));

	/* A multitap on port 2 only: port 1 is player 1, slots 2A..2D are players 2..5 */
	for (s = 0; s < 4; s++)
		CHECK(mark_player(0, 1, s) == 2 + s);

	/* The colors differ; index 0 (no seat) is the gray */
	CHECK(markColors[0].r == markColors[0].g && markColors[0].g == markColors[0].b);
	CHECK(markColors[1].r == 0 && markColors[1].g == 140 && markColors[1].b == 255);   /* 1 blue */
	CHECK(markColors[2].r == 255 && markColors[2].g == 56 && markColors[2].b == 56);    /* 2 red */
	CHECK(markColors[3].r == 16 && markColors[3].g == 189 && markColors[3].b == 13);    /* 3 green */
	CHECK(markColors[4].r == 255 && markColors[4].g == 156 && markColors[4].b == 0);    /* 4 orange */
	CHECK(markColors[8].r == 235 && markColors[8].g == 80 && markColors[8].b == 150);   /* 8 pink */
	for (p = 1; p < 9; p++)
		for (s = p + 1; s < 9; s++)
			CHECK(memcmp(&markColors[p], &markColors[s], 3) != 0);

	/* A page change (one focus, 2026-12-09): lit on the new page after a press, or when a Back returns it */
	CHECK(mark_focus_shown(1, 0, 1));
	CHECK(mark_focus_shown(0, 1, 1));		/* a Back from code returns it to its button */
	CHECK(!mark_focus_shown(0, 0, 1));		/* the menu just opened, nobody pressed: hidden */
	CHECK(!mark_focus_shown(1, 1, 0));		/* no place to put it */

	/* A key press on the one focus: the first only shows it, B is Back at once, then presses move and press */
	CHECK(mark_key_press(0, 0, 0) == MARK_KEY_NONE && mark_key_press(1, 0, 0) == MARK_KEY_NONE);
	CHECK(mark_key_press(0, 1, 0) == MARK_KEY_SHOW);	/* a direction, A or Start while hidden: shows it only */
	CHECK(mark_key_press(0, 1, 1) == MARK_KEY_BACK);	/* B while hidden: the page's Back */
	CHECK(mark_key_press(1, 1, 0) == MARK_KEY_PRESS);
	CHECK(mark_key_press(1, 1, 1) == MARK_KEY_PRESS);	/* B on a lit button: its own Back */

	/* Turn (2026-12-09): every page key (L / R, ZL / ZR, a Wii Remote's - / +) is a page-key Turn, which steps the
	 * explorer's source tab; an explorer row's Left / Right (pressTurn) is a Turn that turns its page */
	{
		int k = -1;
		CHECK(mark_turn(1, 0, 0, &k) == -1 && k == 1);		/* L, ZL or - : the previous tab */
		CHECK(mark_turn(0, 1, 0, &k) == 1 && k == 1);		/* R, ZR or + : the next tab */
		CHECK(mark_turn(0, 0, -1, &k) == -1 && k == 0);		/* a row's Left: the previous page */
		CHECK(mark_turn(0, 0, 1, &k) == 1 && k == 0);		/* a row's Right: the next page */
		CHECK(mark_turn(1, 1, 0, &k) == 0 && k == 0);		/* previous and next at once: neither */
		CHECK(mark_turn(0, 0, 0, &k) == 0 && k == 0);		/* nothing pressed */
		CHECK(mark_turn(1, 0, 1, &k) == 0 && k == 0);		/* a page key and a row the other way: neither */
		CHECK(mark_turn(0, 1, 1, &k) == 1 && k == 0);		/* the same way from both: the page (not the tab) */
	}

	/* The remote that runs the page: the first one aimed at the screen */
	/* The pointer's x: 4:3 as libogc gives it; 16:9 spans -104..744, the middle stays */
	CHECK(mark_pointer_x(0, 0) == 0 && mark_pointer_x(640, 0) == 640 && mark_pointer_x(123.5f, 0) == 123.5f);
	CHECK(mark_pointer_x(0, 1) == -104 && mark_pointer_x(640, 1) == 744 && mark_pointer_x(320, 1) == 320);
	CHECK(mark_pointer_x(160, 1) == 108);	/* a quarter in: 848 / 4 - 104 */

	CHECK(mark_lowest_chan(0) == -1);
	CHECK(mark_lowest_chan(1) == 0);
	CHECK(mark_lowest_chan(0xf) == 0);
	CHECK(mark_lowest_chan(0xc) == 2);
	CHECK(mark_lowest_chan(0x8) == 3);
	CHECK(mark_lowest_chan(0xf0) == -1);	/* no channel past the fourth */

	/* A pointer moved: more than MARK_HOVER_MOVE from its anchor on either axis; a hand's shake is no move */
	CHECK(!mark_pointer_moved(100, 100, 100, 100));
	CHECK(!mark_pointer_moved(100, 100, 108, 92));
	CHECK(mark_pointer_moved(100, 100, 111, 100) && mark_pointer_moved(100, 100, 100, 89));
	CHECK(mark_pointer_moved(-104, 0, -80, 0));	/* 16:9 x left of 0 */

	/* The hover rule (Q6): the remote that last moved or pressed owns the hover */
	CHECK(mark_hover_owner(-1, 0, 0, 0) == -1);			/* nobody aimed */
	CHECK(mark_hover_owner(2, 0, 0, 0) == -1);			/* the owner left the screen, nobody else aimed */
	CHECK(mark_hover_owner(-1, 0xa, 0, 0) == 1);			/* nobody moved yet: the lowest aimed */
	CHECK(mark_hover_owner(3, 0xa, 0, 0) == 3);			/* everyone still: the owner keeps it */
	CHECK(mark_hover_owner(3, 0xa, 0x2, 0) == 1);			/* remote 2 moves: it takes the hover */
	CHECK(mark_hover_owner(3, 0xa, 0xa, 0) == 3);			/* both move: the owner keeps it */
	CHECK(mark_hover_owner(3, 0xa, 0x8, 0x2) == 1);			/* a press beats a move */
	CHECK(mark_hover_owner(1, 0xa, 0, 0x8) == 3);			/* the other one presses: it takes the hover */
	CHECK(mark_hover_owner(1, 0xa, 0, 0xa) == 1);			/* both press: the owner keeps it */
	CHECK(mark_hover_owner(1, 0x8, 0, 0) == 3);			/* the owner left: the one still aimed */
	CHECK(mark_hover_owner(0, 0x1, 0x2, 0x2) == 0);			/* moves and presses of a remote not aimed count for nothing */
	CHECK(mark_hover_owner(7, 0x4, 0, 0) == 2 && mark_hover_owner(0, 0xf0, 0xf0, 0xf0) == -1);
	for (unsigned a = 0; a < 16; a++)
		for (int o = -1; o < 4; o++) {
			const int w = mark_hover_owner(o, a, a, 0);
			CHECK(a ? (w >= 0 && (a & (1u << w))) : w == -1);	/* always an aimed remote, or none */
		}

	/* The pointer takes the focus when it comes onto a button, or moves or presses on it; resting, it leaves the
	 * D-pad's focus alone */
	CHECK(mark_hover_takes(1, 1, 0) && mark_hover_takes(1, 0, 1));
	CHECK(!mark_hover_takes(1, 0, 0));
	CHECK(!mark_hover_takes(0, 1, 1));

	/* A pointer's A and B: A+B is a drag, so neither counts while the other is held */
	CHECK(mark_pointer_press(1, 1) == 1);		/* A */
	CHECK(mark_pointer_press(2, 2) == 2);		/* B */
	CHECK(mark_pointer_press(3, 1) == 0);		/* A down while B is held: the drag, no Select */
	CHECK(mark_pointer_press(3, 2) == 0);		/* B down while A is held: no Back */
	CHECK(mark_pointer_press(3, 3) == 0);		/* both on one frame */
	CHECK(mark_pointer_press(1, 0) == 0 && mark_pointer_press(3, 0) == 0);	/* held, nothing new */

	/* Input's key events: the keys that went down (mark_key_edge), the one D-pad direction among them. A GameCube pad's
	 * D-pad: left 1, right 2, down 4, up 8 (mask 0xf); A 0x100, B 0x200 */
	{
		int dir = -1;
		CHECK(mark_key_edge(0x100, 0, 0, 0xf, 1, 2, 4, 8, &dir) == 0x100 && dir == 0);	/* A */
		CHECK(mark_key_edge(0x101, 0x100, 0, 0xf, 1, 2, 4, 8, &dir) == 1 && dir == 1);	/* Left while A held */
		CHECK(mark_key_edge(0x8, 0, 0, 0xf, 1, 2, 4, 8, &dir) == 8 && dir == 4);	/* Up */
		CHECK(mark_key_edge(0x5, 0, 0, 0xf, 1, 2, 4, 8, &dir) == 5 && dir == 0);	/* two directions at once: none */
		CHECK(mark_key_edge(0x104, 0x104, 0, 0xf, 1, 2, 4, 8, &dir) == 0 && dir == 0);	/* held, nothing new */
		CHECK(mark_key_edge(0, 0x100, 0, 0xf, 1, 2, 4, 8, &dir) == 0);			/* let go: no press */
		CHECK(mark_key_edge(0x100, 0, 0x100, 0xf, 1, 2, 4, 8, &dir) == 0);		/* an aimed remote's A: the pointer's */
		CHECK(mark_key_edge(0x102, 0, 0x100, 0xf, 1, 2, 4, 8, &dir) == 2 && dir == 2);	/* ...its D-pad still a key */
		CHECK(mark_key_edge(0x101, 0, 0, 0xf, 1, 2, 4, 8, &dir) == 0x101 && dir == 1);	/* held 0x101, now 0, swapped: what was let go */
	}

	/* A pointer's B waits (step 5, every page): Back when let go with no A between; A joining it is a drag, no Back */
	{
		unsigned char w = 0;
		CHECK(mark_pointer_wait(2, 2, 1, &w) == 0 && w == 1);		/* B down alone: no press yet, it waits */
		CHECK(mark_pointer_wait(0, 2, 1, &w) == 0 && w == 1);		/* still held */
		CHECK(mark_pointer_wait(0, 0, 1, &w) == 2 && w == 0);		/* let go: the Back */
		CHECK(mark_pointer_wait(0, 0, 1, &w) == 0);			/* once */
		CHECK(mark_pointer_wait(2, 2, 1, &w) == 0 && w == 1);
		CHECK(mark_pointer_wait(0, 3, 1, &w) == 0 && w == 0);		/* A joins: A+B, a drag, no Back... */
		CHECK(mark_pointer_wait(0, 2, 1, &w) == 0 && mark_pointer_wait(0, 0, 1, &w) == 0);	/* ...not even when let go */
		CHECK(mark_pointer_wait(2, 2, 1, &w) == 0 && mark_pointer_wait(0, 2, 0, &w) == 2 && w == 0);	/* left the screen: the Back */
		CHECK(mark_pointer_wait(1, 1, 1, &w) == 1 && w == 0);		/* A passes straight through */
	}

	/* Input's pointer events: every aimed remote's press, each on its own (the two-press rule), in channel order */
	{
		unsigned char held[4] = { 0, 0, 0, 0 }, down[4] = { 0, 0, 0, 0 }, up[4] = { 0, 0, 0, 0 }, wait[4] = { 0, 0, 0, 0 };
		MarkPtrEvent ev[4];
		CHECK(mark_pointer_events(0xf, held, down, up, 0, wait, ev) == 0);		/* nothing pressed */
		held[0] = down[0] = 1;			/* remote 1: A */
		held[2] = down[2] = 1;			/* remote 3: A on the same frame */
		CHECK(mark_pointer_events(0x5, held, down, up, 0, wait, ev) == 2);
		CHECK(ev[0].chan == 0 && ev[0].press == 1 && ev[1].chan == 2 && ev[1].press == 1);	/* two presses, not only the owner's */
		CHECK(mark_pointer_events(0x1, held, down, up, 0, wait, ev) == 1 && ev[0].chan == 0);	/* remote 3 not aimed: its A is a key */
		CHECK(mark_pointer_events(0x5, held, down, up, 1, wait, ev) == 0);		/* the frame after a page change: no press */
		held[2] = 3;				/* remote 3 holds B as well: A+B, a drag, no Select */
		CHECK(mark_pointer_events(0x5, held, down, up, 0, wait, ev) == 1 && ev[0].chan == 0);
		held[0] = down[0] = 0;
		up[0] = 1;				/* remote 1 lets go of A: a release, even right after a page change */
		CHECK(mark_pointer_events(0x1, held, down, up, 1, wait, ev) == 1 && ev[0].press == 0 && ev[0].release == 1);
		up[0] = 0;
		held[1] = down[1] = 2;			/* remote 2: B, which waits */
		CHECK(mark_pointer_events(0x2, held, down, up, 0, wait, ev) == 0 && wait[1] == 1);
		held[1] = down[1] = 0;
		up[1] = 2;				/* let go with no A: the Back, with its release */
		CHECK(mark_pointer_events(0x2, held, down, up, 0, wait, ev) == 1 && ev[0].chan == 1 && ev[0].press == 2 &&
		      ev[0].release == 2 && wait[1] == 0);
		up[1] = 0;
		held[1] = down[1] = 2;			/* B again, then the remote leaves the screen while B waits */
		CHECK(mark_pointer_events(0x2, held, down, up, 0, wait, ev) == 0);
		down[1] = 0;
		CHECK(mark_pointer_events(0x0, held, down, up, 0, wait, ev) == 1 && ev[0].chan == 1 && ev[0].press == 2);
		CHECK(mark_pointer_events(0x0, held, down, up, 0, wait, ev) == 0);	/* once */
		down[1] = 2;				/* B waits, then a page change drops it */
		CHECK(mark_pointer_events(0x2, held, down, up, 0, wait, ev) == 0 && wait[1] == 1);
		down[1] = 0;
		held[1] = 0;
		up[1] = 2;
		CHECK(mark_pointer_events(0x2, held, down, up, 1, wait, ev) == 1 && ev[0].press == 0 && wait[1] == 0);
		up[1] = 0;

		/* Each press lands on what its own remote points at: remote 1 over the left button, remote 3 over the right */
		const float left[4] = { 100, 200, 100, 140 }, right[4] = { 300, 400, 100, 140 };
		const float x[4] = { 150, 0, 350, 0 }, y[4] = { 120, 0, 120, 0 };
		held[0] = down[0] = 1;
		held[2] = down[2] = 1;
		const int n = mark_pointer_events(0x5, held, down, up, 0, wait, ev);
		CHECK(n == 2);
		for (int k = 0; k < n; k++) {
			const int c = ev[k].chan;
			CHECK(mark_in_box(c == 0 ? left : right, x[c], y[c]));
			CHECK(!mark_in_box(c == 0 ? right : left, x[c], y[c]));
		}
		CHECK(!mark_in_box(left, 100, 120) && !mark_in_box(left, 150, 140));	/* the edges are outside */
	}

	/* The drag buttons pressed together this frame: A+B (3) when the second of them goes down, A alone (1) on its press */
	CHECK(mark_drag_buttons(3, 1) == 3 && mark_drag_buttons(3, 2) == 3 && mark_drag_buttons(3, 3) == 3);
	CHECK(mark_drag_buttons(3, 0) == 0);		/* both held since before: no new drag */
	CHECK(mark_drag_buttons(1, 1) == 1);		/* A's own press: the thumb */
	CHECK(mark_drag_buttons(1, 0) == 0 && mark_drag_buttons(2, 2) == 0 && mark_drag_buttons(0, 0) == 0);

	/* The hands are keyed by seat: player 1..8 fills hand 0..7, a remote with no seat its own after them */
	CHECK(mark_hand_slot(1, 3) == 0 && mark_hand_slot(8, 0) == 7 && mark_hand_slot(5, 2) == 4);
	CHECK(mark_hand_slot(0, 0) == 8 && mark_hand_slot(0, 3) == 11 && mark_hand_slot(9, 1) == 9 && MARK_HANDS == 12);

	/* Two remotes drag at once, through both rules: remote 1 (seat 1) B then A on Mii 5, remote 2 (seat 2) A then B on
	 * Mii 7 */
	{
		MarkHand h[MARK_HANDS], out;
		for (int i = 0; i < MARK_HANDS; i++)
			h[i].kind = MARK_HAND_EMPTY;
		const MarkHand none = { MARK_HAND_EMPTY, 0, 0, 0, 0, 0, 0, 0, 0 };
		const MarkHand mii5 = { MARK_HAND_MII, 3, 0, 0, 5, -30, -30, 100, 200 };
		const MarkHand mii7 = { MARK_HAND_MII, 3, 0, 1, 7, -30, -30, 300, 200 };
		unsigned char w[4] = { 0, 0, 0, 0 };
		CHECK(mark_pointer_wait(mark_pointer_press(2, 2), 2, 1, &w[0]) == 0);		/* r1 B: waits */
		CHECK(mark_hand_step(h, 0, 1, mark_drag_buttons(2, 2) != 0, &none, &out) == MARK_DRAG_NONE);
		CHECK(mark_pointer_press(1, 1) == 1);						/* r2 A: a Select (as before) */
		CHECK(mark_hand_step(h, 1, 1, mark_drag_buttons(1, 1) == 3, &mii7, &out) == MARK_DRAG_NONE);	/* not an A item */
		CHECK(mark_pointer_wait(mark_pointer_press(3, 1), 3, 1, &w[0]) == 0 && w[0] == 0);	/* r1 A joins: no Back */
		CHECK(mark_drag_buttons(3, 1) == 3 && mark_hand_step(h, 0, 1, 1, &mii5, &out) == MARK_DRAG_TAKE);
		CHECK(h[0].kind == MARK_HAND_MII && h[0].item == 5 && h[0].fresh && out.item == 5 && mark_hand_fist(&h[0]));
		CHECK(mark_pointer_press(3, 2) == 0);						/* r2 B with A held: no Back */
		CHECK(mark_drag_buttons(3, 2) == 3 && mark_hand_step(h, 1, 1, 1, &mii7, &out) == MARK_DRAG_TAKE && h[1].item == 7);
		CHECK(mark_hand_of(h, 0) == 0 && mark_hand_of(h, 1) == 1 && mark_hand_of(h, 2) == -1);
		CHECK(mark_hand_step(h, 0, 1, 1, NULL, &out) == MARK_DRAG_NONE && mark_hand_step(h, 1, 1, 1, NULL, &out) == MARK_DRAG_NONE);
		CHECK(mark_hand_step(h, 1, 1, 0, NULL, &out) == MARK_DRAG_DROP && out.item == 7 && out.chan == 1);	/* r2 lets go first */
		CHECK(h[1].kind == MARK_HAND_EMPTY && h[0].item == 5 && !mark_hand_fist(&h[1]));
		CHECK(mark_hand_step(h, 0, 1, 0, NULL, &out) == MARK_DRAG_DROP && out.item == 5 && out.x == 100);
		CHECK(mark_pointer_wait(0, 0, 1, &w[0]) == 0);					/* letting go after a drag: no Back */
	}

	/* The drag step, one per hand, at the same time (A+B held on a Mii; let go drops it) */
	{
		MarkHand h[MARK_HANDS], out;
		for (int i = 0; i < MARK_HANDS; i++)
			h[i].kind = MARK_HAND_EMPTY;
		MarkHand t = { MARK_HAND_MII, 3, 0, 0, 5, 0, 0, 0, 0 };
		CHECK(mark_hand_step(h, 0, 1, 0, &t, &out) == MARK_DRAG_NONE && out.kind == MARK_HAND_EMPTY);	/* A+B not held */
		CHECK(mark_hand_step(h, 0, 1, 1, NULL, &out) == MARK_DRAG_NONE);		/* held over nothing */
		CHECK(mark_hand_step(h, 0, 0, 1, &t, &out) == MARK_DRAG_NONE);			/* not aimed */
		CHECK(mark_hand_step(h, 0, 1, 1, &t, &out) == MARK_DRAG_TAKE && h[0].item == 5);
		t.chan = 1;
		CHECK(mark_hand_step(h, 1, 1, 1, &t, &out) == MARK_DRAG_NONE && h[1].kind == MARK_HAND_EMPTY);	/* player 2 cannot take player 1's Mii */
		t.item = 7;
		CHECK(mark_hand_step(h, 1, 1, 1, &t, &out) == MARK_DRAG_TAKE && h[1].item == 7);	/* ...but its own, at the same time */
		CHECK(mark_hand_step(h, 0, 1, 1, &t, &out) == MARK_DRAG_NONE && h[0].item == 5);	/* still holding: no swap */
		CHECK(mark_hand_step(h, 1, 1, 0, NULL, &out) == MARK_DRAG_DROP && out.item == 7 && h[1].kind == MARK_HAND_EMPTY);
		CHECK(h[0].item == 5);								/* player 1 still holds theirs */
		CHECK(mark_hand_step(h, 0, 0, 1, NULL, &out) == MARK_DRAG_LOST && out.item == 5 && h[0].kind == MARK_HAND_EMPTY);
		t.item = 5;
		t.chan = 2;
		CHECK(mark_hand_step(h, 2, 1, 1, &t, &out) == MARK_DRAG_TAKE && h[2].item == 5);	/* free again: anyone takes it */
		/* an item of another kind with the same number is another thing: the explorer's thumb 5 is no Mii 5 */
		MarkHand thumb = { MARK_HAND_ITEM, 1, 0, 3, 5, 0, -4, 0, 0 };
		CHECK(mark_hand_step(h, 11, 1, 1, &thumb, &out) == MARK_DRAG_TAKE && !mark_hand_fist(&h[11]));	/* A alone: no fist */
		CHECK(mark_hand_step(h, 11, 1, 0, NULL, &out) == MARK_DRAG_DROP && out.dy == -4);
		CHECK(mark_hand_step(h, MARK_HANDS, 1, 1, &t, &out) == MARK_DRAG_NONE && mark_hand_step(h, -1, 1, 1, &t, &out) == MARK_DRAG_NONE);
		CHECK(!mark_hand_fist(NULL));
	}

	/* A remote moved to another seat while it carries (the auto-assignment): the hand goes with it */
	{
		MarkHand h[MARK_HANDS], out;
		for (int i = 0; i < MARK_HANDS; i++)
			h[i].kind = MARK_HAND_EMPTY;
		const MarkHand a = { MARK_HAND_MII, 3, 0, 0, 5, 0, 0, 0, 0 }, b = { MARK_HAND_MII, 3, 0, 1, 7, 0, 0, 0, 0 };
		CHECK(mark_hand_step(h, mark_hand_slot(1, 0), 1, 1, &a, &out) == MARK_DRAG_TAKE);
		CHECK(mark_hand_step(h, mark_hand_slot(0, 1), 1, 1, &b, &out) == MARK_DRAG_TAKE && h[9].item == 7);
		{	/* the two swap: remote 1 has no seat now, remote 2 is player 1 */
			const int slot[4] = { mark_hand_slot(0, 0), mark_hand_slot(1, 1), mark_hand_slot(0, 2), mark_hand_slot(0, 3) };
			mark_hands_reseat(h, slot);
		}
		CHECK(h[8].item == 5 && h[8].chan == 0 && h[0].item == 7 && h[0].chan == 1 && h[9].kind == MARK_HAND_EMPTY);
		CHECK(mark_hand_of(h, 0) == 8 && mark_hand_of(h, 1) == 0);
		{	/* a slot taken all the same (never in practice): the remote's own */
			const int slot[4] = { 0, 0, 10, 11 };
			mark_hands_reseat(h, slot);
		}
		CHECK(mark_hand_of(h, 0) >= 0 && mark_hand_of(h, 1) >= 0 && mark_hand_of(h, 0) != mark_hand_of(h, 1));
		int full = 0;
		for (int i = 0; i < MARK_HANDS; i++)
			full += h[i].kind != MARK_HAND_EMPTY;
		CHECK(full == 2);								/* nothing lost on the way */
	}

	printf("focus_marks: %d checks, %d failed\n", checks, failed);
	return failed > 255 ? 255 : failed;   /* an exit status is taken mod 256: 256 failures would pass */
}
