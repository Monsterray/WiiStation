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

/* One remote's frame of Input::stepDrags: its hand (mark_hand_for), and what it picks up when its drag buttons go down
 * together (pick: what is under its pointer, NULL nothing) */
static int drag_frame(MarkHand h[MARK_HANDS], int chan, int seat, int aimed, unsigned held, unsigned down,
		      const MarkHand *pick, MarkHand *out)
{
	const int full = mark_hand_of(h, chan), slot = mark_hand_for(h, seat, chan);
	MarkHand take;
	memset(&take, 0, sizeof take);
	int ab;
	if (full >= 0)
		ab = (held & h[full].hold) == h[full].hold;
	else {
		const unsigned b = aimed ? mark_drag_buttons(held, down) : 0;
		ab = b != 0;
		if (b && pick) {
			take = *pick;
			take.chan = (signed char)chan;
			take.hold = (unsigned char)b;
		}
	}
	return mark_hand_step(h, slot, aimed, ab, &take, out);
}

static void hands_empty(MarkHand h[MARK_HANDS])
{
	memset(h, 0, sizeof(MarkHand) * MARK_HANDS);
}

int main(void)
{
	int p, s;

	/* The places port 1 takes: a plain port 1, a multitap 4, a Co-Op port its players (1..8) */
	CHECK(mark_places(0, 0) == 1 && mark_places(1, 0) == 4);
	CHECK(mark_places(0, 3) == 3 && mark_places(0, 8) == 8 && mark_places(0, 9) == 8 && mark_places(1, 2) == 2);

	/* No multitap: port 1 is player 1, port 2 is player 2; labels "1" and "2" */
	CHECK(mark_player(mark_places(0, 0), 0, 0) == 1);
	CHECK(mark_player(mark_places(0, 0), 1, 0) == 2);
	CHECK(label_is(0, 0, 0, "1") && label_is(1, 0, 0, "2"));

	/* A multitap on port 1 only: its slots are players 1..4, the plain port 2 is player 5 */
	for (s = 0; s < 4; s++)
		CHECK(mark_player(mark_places(1, 0), 0, s) == s + 1);
	CHECK(mark_player(mark_places(1, 0), 1, 0) == 5);
	CHECK(label_is(0, 0, 1, "1A") && label_is(0, 3, 1, "1D"));
	CHECK(label_is(1, 0, 0, "2"));

	/* A multitap on both: 1A..1D = 1..4, 2A..2D = 5..8 */
	for (s = 0; s < 4; s++)
		CHECK(mark_player(mark_places(1, 0), 1, s) == 5 + s);
	CHECK(label_is(1, 0, 1, "2A") && label_is(1, 3, 1, "2D"));

	/* A multitap on port 2 only: port 1 is player 1, slots 2A..2D are players 2..5 */
	for (s = 0; s < 4; s++)
		CHECK(mark_player(mark_places(0, 0), 1, s) == 2 + s);

	/* Co-Op on port 1 with three players: P1..P3 are players 1..3 (each its own number, label and color), a plain
	 * port 2 is player 4. Co-Op on port 2 after a plain port 1: its players are 2.. */
	{
		char l[4];
		for (s = 0; s < 3; s++) {
			CHECK(mark_player(mark_places(0, 3), 0, s) == s + 1);
			mark_coop_label(l, s);
			CHECK(l[0] == 'P' && l[1] == '1' + s && !l[2]);
		}
		CHECK(mark_player(mark_places(0, 3), 1, 0) == 4);
		CHECK(mark_player(mark_places(0, 0), 1, 0) == 2 && mark_player(mark_places(0, 0), 1, 7) == 9);
		mark_coop_label(l, 7);
		CHECK(!strcmp(l, "P8"));
		/* Co-Op on both, eight each: players 1..16, colors round after 8 */
		CHECK(mark_player(mark_places(0, 8), 1, 7) == 16);
		CHECK(mark_color(0) == 0 && mark_color(1) == 1 && mark_color(8) == 8 && mark_color(9) == 1 && mark_color(16) == 8);
		CHECK(mark_color(mark_player(mark_places(0, 3), 0, 0)) != mark_color(mark_player(mark_places(0, 3), 0, 1)));
	}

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

	/* A page change (Q7, 2026-12-10): the focus is lit as soon as the page opens, whoever pressed; only a page with no
	 * place for it has none */
	CHECK(mark_focus_shown(1));
	CHECK(!mark_focus_shown(0));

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
		CHECK(mark_key_edge(0x102, 0, 0x100, 0xf, 1, 2, 4, 8, &dir) == 2 && dir == 2);	/* a strip of A only: the D-pad a key */
		CHECK(mark_key_edge(0x101, 0, 0, 0xf, 1, 2, 4, 8, &dir) == 0x101 && dir == 1);	/* held 0x101, now 0, swapped: what was let go */
	}

	/* A Wii Remote is a pointer while aimed, a key controller while not (Q9): aimed, its A, B and D-pad are not keys */
	CHECK(mark_remote_strip(1, 0) == (MARK_STRIP_AB | MARK_STRIP_DPAD));
	CHECK(mark_remote_strip(1, 1) == (MARK_STRIP_AB | MARK_STRIP_DPAD));
	CHECK(mark_remote_strip(0, 0) == 0);			/* not aimed: every key a key, the D-pad moves the focus */
	CHECK(mark_remote_strip(0, 1) == MARK_STRIP_AB);	/* its B waits off the screen: A and B the pointer's, the D-pad a key */

	/* A pointer's B is Back on its press (Monty 2026-12-11), where A+B would pick nothing up (takes 0) */
	{
		unsigned char w = 0;
		CHECK(mark_pointer_wait(2, 2, 1, 0, &w) == 2 && w == 0);		/* B down alone: the Back now, no wait */
		CHECK(mark_pointer_wait(0, 2, 1, 0, &w) == 0 && w == 0);		/* still held: nothing more */
		CHECK(mark_pointer_wait(0, 3, 1, 0, &w) == 0 && w == 0);		/* A joins after: no second press */
		CHECK(mark_pointer_wait(0, 0, 1, 0, &w) == 0 && w == 0);		/* let go: no second Back */
		CHECK(mark_pointer_wait(3, 3, 1, 0, &w) == 3 && w == 0);		/* A and B on one frame: as mark_pointer_press gave them */
		CHECK(mark_pointer_wait(1, 1, 1, 0, &w) == 1 && w == 0);		/* A passes straight through */
	}

	/* Over something A+B picks up (takes 1, a Players Mii) the B waits: Back when let go with no A between; A joining it
	 * is a drag, no Back */
	{
		unsigned char w = 0;
		CHECK(mark_pointer_wait(2, 2, 1, 1, &w) == 0 && w == 1);		/* B down alone: no press yet, it waits */
		CHECK(mark_pointer_wait(0, 2, 1, 1, &w) == 0 && w == 1);		/* still held */
		CHECK(mark_pointer_wait(0, 0, 1, 1, &w) == 2 && w == 0);		/* let go: the Back */
		CHECK(mark_pointer_wait(0, 0, 1, 1, &w) == 0);			/* once */
		CHECK(mark_pointer_wait(2, 2, 1, 1, &w) == 0 && w == 1);
		CHECK(mark_pointer_wait(0, 3, 1, 1, &w) == 0 && w == 0);		/* A joins: A+B, a drag, no Back... */
		CHECK(mark_pointer_wait(0, 2, 1, 1, &w) == 0 && mark_pointer_wait(0, 0, 1, 1, &w) == 0);	/* ...not even when let go */
		CHECK(mark_pointer_wait(1, 1, 1, 1, &w) == 1 && w == 0);		/* A passes straight through */
		/* Q14: the pointer leaving the screen (no IR) is no let-go; held: the remote's buttons, aimed or not */
		CHECK(mark_pointer_wait(2, 2, 1, 1, &w) == 0 && w == 1);		/* B down alone on the screen: waits */
		CHECK(mark_pointer_wait(0, 2, 1, 1, &w) == 0 && w == 1);		/* the IR drops mid-hold: still waiting... */
		CHECK(mark_pointer_wait(0, 2, 1, 1, &w) == 0 && w == 1);
		CHECK(mark_pointer_wait(0, 3, 1, 1, &w) == 0 && w == 0);		/* ...A joins off the screen: a drag, no Back */
		CHECK(mark_pointer_wait(0, 2, 1, 1, &w) == 0 && mark_pointer_wait(0, 0, 1, 1, &w) == 0);	/* nor when let go */
		CHECK(mark_pointer_wait(2, 2, 1, 1, &w) == 0 && w == 1);		/* B again; the IR drops... */
		CHECK(mark_pointer_wait(0, 2, 1, 1, &w) == 0 && w == 1);
		CHECK(mark_pointer_wait(0, 0, 1, 1, &w) == 2 && w == 0);		/* ...B let go off the screen: one Back */
		CHECK(mark_pointer_wait(0, 0, 1, 1, &w) == 0);			/* once */
		CHECK(mark_pointer_wait(2, 2, 1, 1, &w) == 0 && mark_pointer_wait(0, 0, 0, 1, &w) == 0 && w == 0);	/* the remote is gone: no Back */
	}

	/* Input's pointer events: every aimed remote's press, each on its own (the two-press rule), in channel order */
	{
		unsigned char held[4] = { 0, 0, 0, 0 }, down[4] = { 0, 0, 0, 0 }, up[4] = { 0, 0, 0, 0 }, wait[4] = { 0, 0, 0, 0 };
		MarkPtrEvent ev[4];
		CHECK(mark_pointer_events(0xf, 0xf, 0xf, held, down, up, 0, wait, ev) == 0);		/* nothing pressed */
		held[0] = down[0] = 1;			/* remote 1: A */
		held[2] = down[2] = 1;			/* remote 3: A on the same frame */
		CHECK(mark_pointer_events(0xf, 0x5, 0xf, held, down, up, 0, wait, ev) == 2);
		CHECK(ev[0].chan == 0 && ev[0].press == 1 && ev[1].chan == 2 && ev[1].press == 1);	/* two presses, not only the owner's */
		CHECK(mark_pointer_events(0xf, 0x1, 0xf, held, down, up, 0, wait, ev) == 1 && ev[0].chan == 0);	/* remote 3 not aimed: its A is a key */
		CHECK(mark_pointer_events(0xf, 0x5, 0xf, held, down, up, 1, wait, ev) == 0);		/* the frame after a page change: no press */
		held[2] = 3;				/* remote 3 holds B as well: A+B, a drag, no Select */
		CHECK(mark_pointer_events(0xf, 0x5, 0xf, held, down, up, 0, wait, ev) == 1 && ev[0].chan == 0);
		held[0] = down[0] = 0;
		up[0] = 1;				/* remote 1 lets go of A: a release, even right after a page change */
		CHECK(mark_pointer_events(0xf, 0x1, 0xf, held, down, up, 1, wait, ev) == 1 && ev[0].press == 0 && ev[0].release == 1);
		up[0] = 0;
		held[1] = down[1] = 2;			/* remote 2: B, which waits */
		CHECK(mark_pointer_events(0xf, 0x2, 0xf, held, down, up, 0, wait, ev) == 0 && wait[1] == 1);
		held[1] = down[1] = 0;
		up[1] = 2;				/* let go with no A: the Back, with its release */
		CHECK(mark_pointer_events(0xf, 0x2, 0xf, held, down, up, 0, wait, ev) == 1 && ev[0].chan == 1 && ev[0].press == 2 &&
		      ev[0].release == 2 && wait[1] == 0);
		up[1] = 0;
		held[1] = down[1] = 2;			/* B again, then the remote leaves the screen while B waits (Q14) */
		CHECK(mark_pointer_events(0xf, 0x2, 0xf, held, down, up, 0, wait, ev) == 0);
		down[1] = 0;
		CHECK(mark_pointer_events(0xf, 0x0, 0xf, held, down, up, 0, wait, ev) == 0 && wait[1] == 1);	/* off the screen: no Back */
		CHECK(mark_pointer_events(0xf, 0x2, 0xf, held, down, up, 0, wait, ev) == 0 && wait[1] == 1);	/* back on, still held */
		CHECK(mark_pointer_events(0xf, 0x0, 0xf, held, down, up, 0, wait, ev) == 0 && wait[1] == 1);	/* off again */
		held[1] = 0;
		up[1] = 2;				/* let go off the screen: the Back, with its release */
		CHECK(mark_pointer_events(0xf, 0x0, 0xf, held, down, up, 0, wait, ev) == 1 && ev[0].chan == 1 && ev[0].press == 2 &&
		      ev[0].release == 2 && wait[1] == 0);
		up[1] = 0;
		CHECK(mark_pointer_events(0xf, 0x0, 0xf, held, down, up, 0, wait, ev) == 0);	/* once */
		held[1] = down[1] = 2;			/* B, off the screen, then A joins there: no Back at any point */
		CHECK(mark_pointer_events(0xf, 0x2, 0xf, held, down, up, 0, wait, ev) == 0);
		down[1] = 0;
		CHECK(mark_pointer_events(0xf, 0x0, 0xf, held, down, up, 0, wait, ev) == 0 && wait[1] == 1);
		held[1] = 3;
		down[1] = 1;
		CHECK(mark_pointer_events(0xf, 0x0, 0xf, held, down, up, 0, wait, ev) == 0 && wait[1] == 0);
		held[1] = down[1] = 0;
		up[1] = 3;
		CHECK(mark_pointer_events(0xf, 0x0, 0xf, held, down, up, 0, wait, ev) == 0);	/* let go off the screen: nothing */
		up[1] = 0;
		held[1] = down[1] = 2;			/* B waits, then the remote disconnects (held 0, not present): no Back */
		CHECK(mark_pointer_events(0xf, 0x2, 0xf, held, down, up, 0, wait, ev) == 0 && wait[1] == 1);
		held[1] = down[1] = 0;
		CHECK(mark_pointer_events(0xd, 0x0, 0xf, held, down, up, 0, wait, ev) == 0 && wait[1] == 0);
		held[1] = down[1] = 2;			/* B waits, then a page change drops it */
		CHECK(mark_pointer_events(0xf, 0x2, 0xf, held, down, up, 0, wait, ev) == 0 && wait[1] == 1);
		down[1] = 0;
		held[1] = 0;
		up[1] = 2;
		CHECK(mark_pointer_events(0xf, 0x2, 0xf, held, down, up, 1, wait, ev) == 1 && ev[0].press == 0 && wait[1] == 0);
		up[1] = 0;
		/* The same B where A+B takes nothing (takes without remote 2): the Back on the press, its release apart */
		held[1] = down[1] = 2;
		CHECK(mark_pointer_events(0xf, 0x2, 0xd, held, down, up, 0, wait, ev) == 1 && ev[0].chan == 1 && ev[0].press == 2 &&
		      ev[0].release == 0 && wait[1] == 0);
		down[1] = 0;
		CHECK(mark_pointer_events(0xf, 0x2, 0xd, held, down, up, 0, wait, ev) == 0);	/* held: nothing */
		held[1] = 0;
		up[1] = 2;
		CHECK(mark_pointer_events(0xf, 0x2, 0xd, held, down, up, 0, wait, ev) == 1 && ev[0].press == 0 && ev[0].release == 2);
		up[1] = 0;
		/* Two remotes press B on one frame, remote 1 over a Mii (waits), remote 2 over nothing (Back now) */
		held[0] = down[0] = 2;
		held[1] = down[1] = 2;
		CHECK(mark_pointer_events(0xf, 0x3, 0x1, held, down, up, 0, wait, ev) == 1 && ev[0].chan == 1 && ev[0].press == 2 &&
		      wait[0] == 1 && wait[1] == 0);
		held[0] = down[0] = held[1] = down[1] = 0;
		up[0] = up[1] = 2;
		CHECK(mark_pointer_events(0xf, 0x3, 0x1, held, down, up, 0, wait, ev) == 2 && ev[0].chan == 0 && ev[0].press == 2 &&
		      ev[1].chan == 1 && ev[1].press == 0 && ev[1].release == 2 && wait[0] == 0);	/* remote 1's waiting B let go */
		up[0] = up[1] = 0;

		/* Each press lands on what its own remote points at: remote 1 over the left button, remote 3 over the right */
		const float left[4] = { 100, 200, 100, 140 }, right[4] = { 300, 400, 100, 140 };
		const float x[4] = { 150, 0, 350, 0 }, y[4] = { 120, 0, 120, 0 };
		held[0] = down[0] = 1;
		held[2] = down[2] = 1;
		const int n = mark_pointer_events(0xf, 0x5, 0xf, held, down, up, 0, wait, ev);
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
	CHECK(mark_hand_slot(0, 0) == 8 && mark_hand_slot(0, 3) == 11 && mark_hand_slot(9, 1) == 9);
	/* Then one pick hand per controller (Q18: by controller, not by seat): source s (Input::SRC_* + channel) picks into
	 * MARK_HAND_KEYS + s, whatever its seat; no two controllers share one, none is a pointer's */
	CHECK(MARK_HAND_KEYS == 12 && MARK_KEY_HANDS == 17 && MARK_HANDS == 29);
	CHECK(mark_key_hand_slot(0) == 12 && mark_key_hand_slot(4) == 16 && mark_key_hand_slot(16) == 28);
	CHECK(mark_key_hand_slot(-1) == -1 && mark_key_hand_slot(MARK_KEY_HANDS) == -1);
	for (int s = 0; s < MARK_KEY_HANDS; s++) {
		const int k = mark_key_hand_slot(s);
		CHECK(k >= MARK_HAND_KEYS && k < MARK_HANDS && mark_key_hand_source(k) == s);
		for (int t = 0; t < s; t++)
			CHECK(mark_key_hand_slot(t) != k);
	}
	for (int i = 0; i < MARK_HAND_KEYS; i++)
		CHECK(mark_key_hand_source(i) == -1);					/* the pointer hands */
	CHECK(mark_key_hand_source(-1) == -1 && mark_key_hand_source(MARK_HANDS) == -1);

	/* Each controller picks a Mii into its own hand (Q13, Q18): GameCube pads 1 and 2 (sources 0, 1), seated or not, and
	 * two Co-Op remotes on one port (sources 4, 5) each hold one at once. One Mii per hand, never one another hand
	 * holds; a pointer cannot take a pick, and a remote's pointer carries in its seat's hand meanwhile; the picks stay
	 * with their controllers when the seats change */
	{
		enum { PAD1 = 0, PAD2 = 1, PAD3 = 2, WII1 = 4, WII2 = 5 };
		const int p1 = mark_key_hand_slot(PAD1), p2 = mark_key_hand_slot(PAD2), p3 = mark_key_hand_slot(PAD3);
		const int w1 = mark_key_hand_slot(WII1), w2 = mark_key_hand_slot(WII2);
		MarkHand h[MARK_HANDS], out;
		memset(h, 0, sizeof h);
		CHECK(mark_hand_key_take(h, p1, MARK_HAND_MII, 5) == 1);
		CHECK(h[p1].kind == MARK_HAND_MII && h[p1].item == 5 && h[p1].chan == -1 && h[p1].hold == 0 && !mark_hand_fist(&h[p1]));
		CHECK(mark_hand_key_take(h, p1, MARK_HAND_MII, 6) == 0 && h[p1].item == 5);	/* its hand is full */
		CHECK(mark_hand_key_take(h, p2, MARK_HAND_MII, 5) == 0 && h[p2].kind == MARK_HAND_EMPTY);	/* pad 1 holds it */
		CHECK(mark_hand_key_take(h, p2, MARK_HAND_MII, 6) == 1);			/* pad 2's own pick, at the same time */
		CHECK(mark_hand_key_take(h, w1, MARK_HAND_MII, 8) == 1 && mark_hand_key_take(h, w2, MARK_HAND_MII, 9) == 1);
		CHECK(mark_hand_key_take(h, w2, MARK_HAND_MII, 6) == 0 && h[w2].item == 9);	/* full, and pad 2 holds 6 */
		/* every pick is marked, whichever controller pressed last: the holder of each */
		CHECK(mark_key_holder(h, MARK_HAND_MII, 5) == PAD1 && mark_key_holder(h, MARK_HAND_MII, 6) == PAD2);
		CHECK(mark_key_holder(h, MARK_HAND_MII, 8) == WII1 && mark_key_holder(h, MARK_HAND_MII, 9) == WII2);
		CHECK(mark_key_holder(h, MARK_HAND_MII, 7) == -1 && mark_key_holder(h, MARK_HAND_ITEM, 5) == -1);
		CHECK(mark_key_holder(h, MARK_HAND_EMPTY, 0) == -1);
		/* not a pick hand, not a hand, nothing to take */
		CHECK(mark_hand_key_take(h, 0, MARK_HAND_MII, 7) == 0 && mark_hand_key_take(h, MARK_HAND_KEYS - 1, MARK_HAND_MII, 7) == 0);
		CHECK(mark_hand_key_take(h, MARK_HANDS, MARK_HAND_MII, 7) == 0 && mark_hand_key_take(h, -1, MARK_HAND_MII, 7) == 0);
		CHECK(mark_hand_key_take(h, p3, MARK_HAND_EMPTY, 7) == 0 && h[p3].kind == MARK_HAND_EMPTY);
		CHECK(mark_hand_of(h, -1) == -1 && mark_hand_of(h, 0) == -1);		/* no remote carries a pick */
		const MarkHand mii5 = { MARK_HAND_MII, 3, 0, 0, 5, -30, -30, 100, 200 };
		const MarkHand mii7 = { MARK_HAND_MII, 3, 0, 0, 7, -30, -30, 100, 200 };
		CHECK(drag_frame(h, 1, 2, 1, 3, 3, &mii5, &out) == MARK_DRAG_NONE);		/* player 2's pointer: pad 1's Mii */
		CHECK(mark_hand_for(h, 1, 0) == 0);						/* player 1's remote: its seat's hand */
		CHECK(drag_frame(h, 0, 1, 1, 3, 3, &mii7, &out) == MARK_DRAG_TAKE && mark_hand_of(h, 0) == 0);
		CHECK(h[w1].kind == MARK_HAND_EMPTY);						/* Q20: remote 1's pick (8) went back */
		CHECK(mark_key_holder(h, MARK_HAND_MII, 7) == -1);				/* a pointer's carry is no pick */
		CHECK(mark_hand_key_take(h, p3, MARK_HAND_MII, 7) == 0);			/* nor can a pad take it */
		CHECK(drag_frame(h, 0, 1, 1, 0, 0, NULL, &out) == MARK_DRAG_DROP && out.item == 7 && h[w1].kind == MARK_HAND_EMPTY);
		CHECK(mark_hand_key_take(h, w1, MARK_HAND_MII, 8) == 1);			/* picked again with its keys */
		CHECK(drag_frame(h, 0, 1, 0, 0, 0, NULL, &out) == MARK_DRAG_NONE && h[w1].item == 8);	/* pointed away: kept */
		CHECK(drag_frame(h, 2, 3, 1, 3, 3, &mii7, &out) == MARK_DRAG_TAKE && mark_hand_of(h, 2) == 2);
		{	/* the remote of player 3 becomes player 1: the picks stay with their controllers, the carry moves */
			const int slot[4] = { mark_hand_slot(0, 0), mark_hand_slot(0, 1), mark_hand_slot(1, 2), mark_hand_slot(0, 3) };
			mark_hands_reseat(h, slot);
		}
		CHECK(mark_hand_of(h, 2) == 0 && h[2].kind == MARK_HAND_EMPTY && h[0].item == 7);
		CHECK(h[p1].item == 5 && h[p2].item == 6 && h[w1].item == 8 && h[w2].item == 9 && h[p1].chan == -1);
		h[p1].kind = MARK_HAND_EMPTY;						/* seated or put back (Input::keyDrop) */
		CHECK(mark_key_holder(h, MARK_HAND_MII, 5) == -1);
		CHECK(mark_hand_key_take(h, p3, MARK_HAND_MII, 5) == 1 && mark_key_holder(h, MARK_HAND_MII, 5) == PAD3);	/* free again */
	}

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
		CHECK(mark_pointer_wait(mark_pointer_press(2, 2), 2, 1, 1, &w[0]) == 0);		/* r1 B: waits */
		CHECK(mark_hand_step(h, 0, 1, mark_drag_buttons(2, 2) != 0, &none, &out) == MARK_DRAG_NONE);
		CHECK(mark_pointer_press(1, 1) == 1);						/* r2 A: a Select (as before) */
		CHECK(mark_hand_step(h, 1, 1, mark_drag_buttons(1, 1) == 3, &mii7, &out) == MARK_DRAG_NONE);	/* not an A item */
		CHECK(mark_pointer_wait(mark_pointer_press(3, 1), 3, 1, 1, &w[0]) == 0 && w[0] == 0);	/* r1 A joins: no Back */
		CHECK(mark_drag_buttons(3, 1) == 3 && mark_hand_step(h, 0, 1, 1, &mii5, &out) == MARK_DRAG_TAKE);
		CHECK(h[0].kind == MARK_HAND_MII && h[0].item == 5 && h[0].fresh && out.item == 5 && mark_hand_fist(&h[0]));
		CHECK(mark_pointer_press(3, 2) == 0);						/* r2 B with A held: no Back */
		CHECK(mark_drag_buttons(3, 2) == 3 && mark_hand_step(h, 1, 1, 1, &mii7, &out) == MARK_DRAG_TAKE && h[1].item == 7);
		CHECK(mark_hand_of(h, 0) == 0 && mark_hand_of(h, 1) == 1 && mark_hand_of(h, 2) == -1);
		CHECK(mark_hand_step(h, 0, 1, 1, NULL, &out) == MARK_DRAG_NONE && mark_hand_step(h, 1, 1, 1, NULL, &out) == MARK_DRAG_NONE);
		CHECK(mark_hand_step(h, 1, 1, 0, NULL, &out) == MARK_DRAG_DROP && out.item == 7 && out.chan == 1);	/* r2 lets go first */
		CHECK(h[1].kind == MARK_HAND_EMPTY && h[0].item == 5 && !mark_hand_fist(&h[1]));
		CHECK(mark_hand_step(h, 0, 1, 0, NULL, &out) == MARK_DRAG_DROP && out.item == 5 && out.x == 100);
		CHECK(mark_pointer_wait(0, 0, 1, 1, &w[0]) == 0);					/* letting go after a drag: no Back */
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
		/* remote 0's A+B carry leaves the screen: it goes back (Q32), nothing kept in its pick hand */
		CHECK(mark_hand_step(h, 0, 0, 1, NULL, &out) == MARK_DRAG_LOST && out.item == 5 && h[0].kind == MARK_HAND_EMPTY);
		CHECK(h[mark_remote_pick_slot(0)].kind == MARK_HAND_EMPTY);
		t.item = 5;
		t.chan = 2;
		CHECK(mark_hand_step(h, 2, 1, 1, &t, &out) == MARK_DRAG_TAKE && h[2].item == 5);	/* free again: anyone takes it */
		/* an item of another kind with the same number is another thing: the explorer's thumb 5 is no Mii 5 */
		MarkHand thumb = { MARK_HAND_ITEM, 1, 0, 3, 5, 0, -4, 0, 0 };
		CHECK(mark_hand_step(h, 11, 1, 1, &thumb, &out) == MARK_DRAG_TAKE && !mark_hand_fist(&h[11]));	/* A alone: no fist */
		CHECK(mark_hand_step(h, 11, 1, 0, NULL, &out) == MARK_DRAG_DROP && out.dy == -4);
		CHECK(mark_hand_step(h, MARK_HANDS, 1, 1, &t, &out) == MARK_DRAG_NONE && mark_hand_step(h, -1, 1, 1, &t, &out) == MARK_DRAG_NONE);
		CHECK(!mark_hand_fist(NULL));
		/* The fist the cursor draws (Q12), PointerFist 0 (the default) and 1 */
		for (int on = 0; on <= 1; on++) {
			CHECK(mark_hand_fist_shown(NULL, 3, on) == on);			/* A+B over nothing: only with the setting */
			CHECK(mark_hand_fist_shown(&h[11], 3, on) == on);		/* an empty hand, the same */
			CHECK(!mark_hand_fist_shown(NULL, 2, on) && !mark_hand_fist_shown(NULL, 1, on) && !mark_hand_fist_shown(NULL, 0, on));
			CHECK(mark_hand_fist_shown(&h[2], 3, on) && mark_hand_fist_shown(&h[2], 0, on));	/* a Mii carried: always */
			CHECK(!mark_hand_fist_shown(&thumb, 3, on) && !mark_hand_fist_shown(&thumb, 1, on));	/* A alone's thumb: never */
		}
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

	/* Two Wii Remotes on one Co-Op port (2026-12-10 audit: both were seat 1, so they shared hand 0 and the one with its
	 * buttons up dropped the other's Mii): each Co-Op player has its own seat, so its own hand */
	{
		const int places0 = mark_places(0, 2);					/* Co-Op on port 1, two players */
		const int s0 = mark_player(places0, 0, 0), s1 = mark_player(places0, 0, 1);
		CHECK(s0 == 1 && s1 == 2 && mark_hand_slot(s0, 0) != mark_hand_slot(s1, 1));
		CHECK(mark_color(s0) != mark_color(s1));
		const MarkHand mii5 = { MARK_HAND_MII, 0, 0, 0, 5, -30, -30, 100, 200 };
		const MarkHand mii7 = { MARK_HAND_MII, 0, 0, 0, 7, -30, -30, 300, 200 };
		MarkHand h[MARK_HANDS], out;

		/* Both drag at once (A+B on the same frame), remote 0 lets go first */
		for (int order = 0; order < 2; order++) {
			hands_empty(h);
			CHECK(drag_frame(h, 0, s0, 1, 3, 3, &mii5, &out) == MARK_DRAG_TAKE);
			CHECK(drag_frame(h, 1, s1, 1, 3, 3, &mii7, &out) == MARK_DRAG_TAKE);
			CHECK(mark_hand_of(h, 0) == 0 && mark_hand_of(h, 1) == 1 && h[0].item == 5 && h[1].item == 7);
			for (int f = 0; f < 3; f++) {						/* carried a while: nothing moves */
				CHECK(drag_frame(h, 0, s0, 1, 3, 0, NULL, &out) == MARK_DRAG_NONE);
				CHECK(drag_frame(h, 1, s1, 1, 3, 0, NULL, &out) == MARK_DRAG_NONE);
			}
			const int first = order, second = 1 - order, seat1 = first ? s1 : s0, seat2 = first ? s0 : s1;
			CHECK(drag_frame(h, first, seat1, 1, 2, 0, NULL, &out) == MARK_DRAG_DROP && out.chan == first &&
			      out.item == (first ? 7 : 5));
			CHECK(drag_frame(h, second, seat2, 1, 3, 0, NULL, &out) == MARK_DRAG_NONE);	/* the other still carries */
			CHECK(mark_hand_of(h, second) >= 0 && h[mark_hand_of(h, second)].item == (second ? 7 : 5));
			CHECK(drag_frame(h, first, seat1, 1, 0, 0, NULL, &out) == MARK_DRAG_NONE);	/* idle now */
			CHECK(drag_frame(h, second, seat2, 1, 0, 0, NULL, &out) == MARK_DRAG_DROP && out.chan == second);
			CHECK(mark_hand_of(h, 0) == -1 && mark_hand_of(h, 1) == -1);
		}

		/* B first, then A (the usual order), a frame apart on each remote, remote 1 before remote 0 */
		hands_empty(h);
		CHECK(drag_frame(h, 1, s1, 1, 2, 2, &mii7, &out) == MARK_DRAG_NONE);
		CHECK(drag_frame(h, 0, s0, 1, 2, 2, &mii5, &out) == MARK_DRAG_NONE);
		CHECK(drag_frame(h, 1, s1, 1, 3, 1, &mii7, &out) == MARK_DRAG_TAKE);
		CHECK(drag_frame(h, 0, s0, 1, 3, 1, &mii5, &out) == MARK_DRAG_TAKE);
		CHECK(h[0].item == 5 && h[1].item == 7);

		/* One carries while the other is idle (buttons up, aimed or not): the idle one never drops it */
		hands_empty(h);
		CHECK(drag_frame(h, 0, s0, 1, 3, 3, &mii5, &out) == MARK_DRAG_TAKE);
		for (int f = 0; f < 4; f++) {
			CHECK(drag_frame(h, 1, s1, f & 1, 0, 0, NULL, &out) == MARK_DRAG_NONE);
			CHECK(drag_frame(h, 0, s0, 1, 3, 0, NULL, &out) == MARK_DRAG_NONE && h[0].item == 5 && h[0].chan == 0);
		}
		CHECK(drag_frame(h, 1, s1, 1, 1, 1, &mii5, &out) == MARK_DRAG_NONE);	/* A alone on it: not an A item, and taken */
		CHECK(drag_frame(h, 1, s1, 1, 3, 2, &mii5, &out) == MARK_DRAG_NONE);	/* A+B on the carried Mii: still remote 0's */
		CHECK(h[0].chan == 0 && mark_hand_of(h, 1) == -1);

		/* The old numbering (both remotes seat 1): the idle remote still cannot drop the other's item, and both can
		 * carry (the second in its own hand) */
		hands_empty(h);
		CHECK(drag_frame(h, 0, 1, 1, 3, 3, &mii5, &out) == MARK_DRAG_TAKE && mark_hand_of(h, 0) == 0);
		CHECK(drag_frame(h, 1, 1, 1, 0, 0, NULL, &out) == MARK_DRAG_NONE && h[0].kind == MARK_HAND_MII);
		CHECK(mark_hand_for(h, 1, 1) == MARK_SEATS + 1);
		CHECK(drag_frame(h, 1, 1, 1, 3, 3, &mii7, &out) == MARK_DRAG_TAKE && mark_hand_of(h, 1) == MARK_SEATS + 1);
		CHECK(drag_frame(h, 1, 1, 1, 0, 0, NULL, &out) == MARK_DRAG_DROP && out.item == 7 && h[0].item == 5);
	}

	/* The Players page's marks (C4b): who acted, in order; the first press only shows the mark; the crowd on one item */
	{
		MarkActed a;
		int out[MARK_SOURCES];
		mark_acted_reset(&a);
		for (int s = 0; s < MARK_SOURCES; s++)
			CHECK(a.order[s] == 0);
		CHECK(mark_crowd(&a, ~0u, out) == 0);			/* the page opens with no mark */
		CHECK(mark_act(&a, -1) == -1 && mark_act(&a, MARK_SOURCES) == -1);
		CHECK(mark_act(&a, 0) == 1 && mark_act(&a, 0) == 0);	/* GameCube pad 1 first */
		CHECK(mark_act(&a, 5) == 1);				/* Wii Remote 2 */
		CHECK(mark_act(&a, 1) == 1);				/* GameCube pad 2 */
		CHECK(mark_act(&a, 16) == 1 && mark_act(&a, 5) == 0);	/* the GamePad; the remote again */
		CHECK(a.order[0] == 1 && a.order[5] == 2 && a.order[1] == 3 && a.order[16] == 4 && a.order[2] == 0);
		/* on one item: the acting order, not the source order; one that never acted has no mark */
		const unsigned on = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 5) | (1u << 16);
		CHECK(mark_crowd(&a, on, out) == 4 && out[0] == 0 && out[1] == 5 && out[2] == 1 && out[3] == 16);
		CHECK(mark_crowd(&a, (1u << 16) | (1u << 1), out) == 2 && out[0] == 1 && out[1] == 16);
		CHECK(mark_crowd(&a, 1u << 2, out) == 0);
		CHECK(mark_crowd(&a, 0, out) == 0);
		mark_acted_reset(&a);					/* the page opens again: no marks */
		CHECK(mark_crowd(&a, on, out) == 0 && mark_act(&a, 16) == 1 && a.order[16] == 1);
		/* all seventeen at once */
		mark_acted_reset(&a);
		for (int s = MARK_SOURCES - 1; s >= 0; s--)
			CHECK(mark_act(&a, s) == 1);
		CHECK(mark_crowd(&a, (1u << MARK_SOURCES) - 1, out) == MARK_SOURCES && out[0] == MARK_SOURCES - 1 && out[MARK_SOURCES - 1] == 0);

		/* The first press: only B acts; later ones all do */
		CHECK(!mark_first_press_acts(1, 0) && mark_first_press_acts(1, 1));
		CHECK(mark_first_press_acts(0, 0) && mark_first_press_acts(0, 1));
		CHECK(mark_first_press_acts(-1, 0));			/* no such controller: as before */

		/* The arcs: one is the whole edge, chip on top; 2 split on the diagonal; 3+ start at the top; the gap between */
		float a0, a1, mid;
		mark_arc(1, 0, &a0, &a1, &mid);
		CHECK(a0 == -90.0f && a1 == 270.0f && mid == -90.0f);
		mark_arc(2, 0, &a0, &a1, &mid);
		CHECK(mid == -45.0f && a0 == -128.0f && a1 == 38.0f);
		mark_arc(2, 1, &a0, &a1, &mid);
		CHECK(mid == 135.0f && a0 == 52.0f && a1 == 218.0f);
		mark_arc(3, 0, &a0, &a1, &mid);
		CHECK(mid == -30.0f);
		mark_arc(3, 1, &a0, &a1, &mid);
		CHECK(mid == 90.0f);
		mark_arc(3, 2, &a0, &a1, &mid);
		CHECK(mid == 210.0f && a1 == 263.0f);
		static const float four[4] = { -45.0f, 45.0f, 135.0f, 225.0f };	/* every chip on a diagonal */
		for (int i = 0; i < 4; i++) {
			mark_arc(4, i, &a0, &a1, &mid);
			CHECK(mid == four[i] && a1 - a0 == 90.0f - MARK_ARC_GAP);
		}
		for (int n = 2; n <= MARK_SOURCES; n++) {		/* n arcs never overlap and go round once */
			float p0, p1, pm, prev1 = 0;
			for (int i = 0; i < n; i++) {
				mark_arc(n, i, &p0, &p1, &pm);
				CHECK(p1 > p0 && pm > p0 && pm < p1);
				if (i)
					CHECK(p0 - prev1 > MARK_ARC_GAP - 0.01f && p0 - prev1 < MARK_ARC_GAP + 0.01f);
				prev1 = p1;
			}
			mark_arc(n, 0, &p0, &p1, &pm);
			const float first0 = p0;
			mark_arc(n, n - 1, &p0, &p1, &pm);
			CHECK(first0 + 360.0f - p1 > MARK_ARC_GAP - 0.01f && first0 + 360.0f - p1 < MARK_ARC_GAP + 0.01f);
		}

		/* A box's edge: corners on the diagonals, each side even, the top's middle at -90 */
		float x, y;
		int side;
		mark_edge_point(20, 66, 144, 90, -90.0f, &x, &y, &side);
		CHECK(x == 92.0f && y == 66.0f && side == 3);
		mark_edge_point(20, 66, 144, 90, -45.0f, &x, &y, &side);
		CHECK(x == 164.0f && y == 66.0f && side == 0);
		mark_edge_point(20, 66, 144, 90, 0.0f, &x, &y, &side);
		CHECK(x == 164.0f && y == 111.0f && side == 0);
		mark_edge_point(20, 66, 144, 90, 45.0f, &x, &y, &side);
		CHECK(x == 164.0f && y == 156.0f && side == 1);
		mark_edge_point(20, 66, 144, 90, 135.0f, &x, &y, &side);
		CHECK(x == 20.0f && y == 156.0f && side == 2);
		mark_edge_point(20, 66, 144, 90, 225.0f, &x, &y, &side);
		CHECK(x == 20.0f && y == 66.0f && side == 3);
		mark_edge_point(20, 66, 144, 90, -135.0f, &x, &y, &side);	/* = 225 */
		CHECK(x == 20.0f && y == 66.0f && side == 3);
		mark_edge_point(20, 66, 144, 90, 270.0f + 360.0f, &x, &y, &side);
		CHECK(x == 92.0f && y == 66.0f);
		mark_edge_point(0, 0, 100, 40, 90.0f, &x, &y, NULL);		/* the bottom's middle */
		CHECK(x == 50.0f && y == 40.0f);
	}

	/* Q22: a controller with no seat shows its own id */
	{
		static const struct { int src; const char *id; } ids[] = {
			{ 0, "GC1" }, { 2, "GC3" }, { 3, "GC4" }, { 4, "W1" }, { 5, "W2" }, { 7, "W4" }, { 8, "WU1" }, { 11, "WU4" },
			{ 12, "U1" }, { 15, "U4" }, { 16, "GP" } };
		for (unsigned i = 0; i < sizeof ids / sizeof ids[0]; i++) {
			char l[4] = { 'x', 'x', 'x', 'x' };
			mark_source_label(l, ids[i].src);
			CHECK(strcmp(l, ids[i].id) == 0);
		}
		for (int s = 0; s < MARK_SOURCES; s++) {	/* each its own, and never a seat's label */
			char a[4], b[4];
			mark_source_label(a, s);
			CHECK(strlen(a) >= 2 && strlen(a) <= 3);
			CHECK(strcmp(a, "P1") != 0 && strcmp(a, "1A") != 0);
			for (int t = 0; t < s; t++) {
				mark_source_label(b, t);
				CHECK(strcmp(a, b) != 0);
			}
		}
	}

	/* Q20: one hand per Wii Remote, whichever way it picked */
	{
		MarkHand h[MARK_HANDS], out;
		for (int i = 0; i < MARK_HANDS; i++)
			h[i].kind = MARK_HAND_EMPTY;
		const int w0 = mark_remote_pick_slot(0), w1 = mark_remote_pick_slot(1), pad = mark_key_hand_slot(0);
		CHECK(w0 == mark_key_hand_slot(4) && w1 == mark_key_hand_slot(5) && mark_remote_pick_slot(4) == w0);
		const MarkHand mii3 = { MARK_HAND_MII, 3, 0, 0, 3, -30, -30, 100, 200 };
		const MarkHand mii8 = { MARK_HAND_MII, 3, 0, 0, 8, -30, -30, 100, 200 };
		const MarkHand mii9 = { MARK_HAND_MII, 3, 0, 0, 9, -30, -30, 100, 200 };
		/* remote 1 (no seat) picked 8 with its keys; A+B over nothing keeps it */
		CHECK(mark_hand_key_take(h, w0, MARK_HAND_MII, 8) == 1);
		CHECK(drag_frame(h, 0, 0, 1, 3, 3, NULL, &out) == MARK_DRAG_NONE && h[w0].kind == MARK_HAND_MII && h[w0].item == 8);
		CHECK(drag_frame(h, 0, 0, 1, 0, 0, NULL, &out) == MARK_DRAG_NONE);	/* let go */
		/* A+B on Mii 3: the pick goes back, the pointer carries 3: one Mii in that remote's hand */
		CHECK(drag_frame(h, 0, 0, 1, 3, 3, &mii3, &out) == MARK_DRAG_TAKE && out.item == 3);
		CHECK(h[w0].kind == MARK_HAND_EMPTY && mark_key_holder(h, MARK_HAND_MII, 8) == -1);
		/* while it carries, its keys (its Classic) take nothing; another controller still can take 8 */
		CHECK(mark_hand_key_take(h, w0, MARK_HAND_MII, 8) == 0 && h[w0].kind == MARK_HAND_EMPTY);
		CHECK(mark_hand_key_take(h, w1, MARK_HAND_MII, 8) == 1 && mark_hand_key_take(h, pad, MARK_HAND_MII, 9) == 1);
		CHECK(drag_frame(h, 0, 0, 1, 0, 0, NULL, &out) == MARK_DRAG_DROP && out.item == 3);
		CHECK(mark_hand_key_take(h, w0, MARK_HAND_MII, 3) == 1);		/* the carry over: the keys pick again */
		/* the Mii it picked can be taken by its own pointer (the pick goes back first), never another's pick */
		CHECK(drag_frame(h, 0, 0, 1, 3, 3, &mii3, &out) == MARK_DRAG_TAKE && h[w0].kind == MARK_HAND_EMPTY);
		CHECK(drag_frame(h, 0, 0, 1, 0, 0, NULL, &out) == MARK_DRAG_DROP);
		CHECK(mark_hand_key_take(h, w0, MARK_HAND_MII, 3) == 1);
		CHECK(drag_frame(h, 0, 0, 1, 3, 3, &mii8, &out) == MARK_DRAG_NONE && h[w0].item == 3);	/* remote 2 holds 8 */
		CHECK(drag_frame(h, 0, 0, 1, 0, 0, NULL, &out) == MARK_DRAG_NONE);
		CHECK(drag_frame(h, 0, 0, 1, 3, 3, &mii9, &out) == MARK_DRAG_NONE && h[w0].item == 3);	/* the pad holds 9 */
		CHECK(drag_frame(h, 0, 0, 1, 0, 0, NULL, &out) == MARK_DRAG_NONE);
		/* remote 2's pointer take puts back remote 2's pick only */
		CHECK(drag_frame(h, 1, 0, 1, 3, 3, &mii9, &out) == MARK_DRAG_NONE);	/* the pad's */
		CHECK(drag_frame(h, 1, 0, 1, 0, 0, NULL, &out) == MARK_DRAG_NONE);
		CHECK(h[w1].item == 8 && h[w0].item == 3 && h[pad].item == 9);
		h[pad].kind = MARK_HAND_EMPTY;
		CHECK(drag_frame(h, 1, 0, 1, 3, 3, &mii9, &out) == MARK_DRAG_TAKE && h[w1].kind == MARK_HAND_EMPTY && h[w0].item == 3);
		/* a pad's pick hand is no remote's: a pad takes while a remote carries */
		CHECK(mark_hand_key_take(h, pad, MARK_HAND_MII, 8) == 1);
	}

	/* Q30: one controller, one hold. A remote's pointer carry is what its buttons hold; its buttons' pick is kept when the
	 * pointer leaves; a key swap or drop ends the carry; an A-alone drag (the explorer's thumb) is no hold */
	{
		enum { PAD = 0, WII0 = 4, WII1 = 5 };
		MarkHand h[MARK_HANDS], out;
		hands_empty(h);
		const int w0 = mark_remote_pick_slot(0), pad = mark_key_hand_slot(PAD);
		const MarkHand mii3 = { MARK_HAND_MII, 3, 0, 0, 3, -30, -30, 100, 200 };
		const MarkHand thumb = { MARK_HAND_ITEM, 1, 0, 0, 3, 0, 0, 100, 200 };
		CHECK(mark_hold_slot(h, WII0) == -1 && mark_hold_slot(h, PAD) == -1 && mark_hold_slot(h, -1) == -1);
		CHECK(mark_hold_slot(h, MARK_KEY_HANDS) == -1 && mark_remote_carry_slot(h, PAD) == -1);
		/* remote 1 (seat 1) carries Mii 3 with A+B: that is its buttons' hold, not a pick, and no other's */
		CHECK(drag_frame(h, 0, 1, 1, 3, 3, &mii3, &out) == MARK_DRAG_TAKE);
		const int carry = mark_hand_of(h, 0);
		CHECK(carry == 0 && mark_remote_carry_slot(h, WII0) == carry && mark_hold_slot(h, WII0) == carry);
		CHECK(h[mark_hold_slot(h, WII0)].item == 3 && mark_key_holder(h, MARK_HAND_MII, 3) == -1);
		CHECK(mark_hold_slot(h, WII1) == -1 && mark_remote_carry_slot(h, WII1) == -1);
		CHECK(mark_hand_key_take(h, w0, MARK_HAND_MII, 5) == 0);		/* its hold is full */
		CHECK(mark_hand_key_swap(h, PAD, MARK_HAND_MII, 3) == 0 && h[pad].kind == MARK_HAND_EMPTY);	/* not the pad's */
		/* its buttons pick another Mii: the carry goes back (the hand opens), the pick is held */
		CHECK(mark_hand_key_swap(h, WII0, MARK_HAND_MII, 5) == 1);
		CHECK(mark_hand_of(h, 0) == -1 && h[w0].item == 5 && mark_hold_slot(h, WII0) == w0);
		CHECK(drag_frame(h, 0, 1, 1, 3, 0, NULL, &out) == MARK_DRAG_NONE && mark_hand_of(h, 0) == -1);	/* A+B still held */
		CHECK(drag_frame(h, 0, 1, 1, 0, 0, NULL, &out) == MARK_DRAG_NONE && h[w0].item == 5);		/* let go: still held */
		/* its buttons put it back (B, or seated): the hold is empty */
		mark_hand_key_drop(h, WII0);
		CHECK(mark_hold_slot(h, WII0) == -1 && !mark_hand_holds(h, MARK_HAND_MII, 5));
		/* carry 3 again; the buttons seat it (A on a card): the carry ends with no drop, and A+B held picks nothing */
		CHECK(drag_frame(h, 0, 1, 1, 3, 3, &mii3, &out) == MARK_DRAG_TAKE);
		mark_hand_key_drop(h, WII0);
		CHECK(mark_hand_of(h, 0) == -1 && !mark_hand_holds(h, MARK_HAND_MII, 3));
		CHECK(drag_frame(h, 0, 1, 1, 3, 0, &mii3, &out) == MARK_DRAG_NONE && mark_hand_of(h, 0) == -1);
		CHECK(drag_frame(h, 0, 1, 1, 0, 0, NULL, &out) == MARK_DRAG_NONE);
		/* the very Mii it carries, picked with its buttons: now a pick */
		CHECK(drag_frame(h, 0, 1, 1, 3, 3, &mii3, &out) == MARK_DRAG_TAKE);
		CHECK(mark_hand_key_swap(h, WII0, MARK_HAND_MII, 3) == 1 && mark_hand_of(h, 0) == -1 && h[w0].item == 3);
		mark_hand_key_drop(h, WII0);
		/* the pointer leaves the screen carrying: it goes back (Q32), the hold is empty */
		CHECK(drag_frame(h, 0, 1, 1, 3, 3, &mii3, &out) == MARK_DRAG_TAKE);
		CHECK(drag_frame(h, 0, 1, 0, 3, 0, NULL, &out) == MARK_DRAG_LOST && out.item == 3);
		CHECK(mark_hand_of(h, 0) == -1 && h[w0].kind == MARK_HAND_EMPTY && mark_hold_slot(h, WII0) == -1);
		/* a pick of its buttons stays when the pointer goes away */
		CHECK(mark_hand_key_swap(h, WII0, MARK_HAND_MII, 3) == 1);
		CHECK(drag_frame(h, 0, 1, 0, 0, 0, NULL, &out) == MARK_DRAG_NONE && h[w0].item == 3);	/* pointed away: kept */
		/* another controller cannot take the hold, whichever way it is held */
		CHECK(mark_hand_key_swap(h, PAD, MARK_HAND_MII, 3) == 0 && mark_hand_key_take(h, pad, MARK_HAND_MII, 3) == 0);
		mark_hand_key_drop(h, WII0);
		/* a pad's drop and swap touch only its own pick, never a remote's carry */
		CHECK(drag_frame(h, 0, 1, 1, 3, 3, &mii3, &out) == MARK_DRAG_TAKE);
		CHECK(mark_hand_key_swap(h, PAD, MARK_HAND_MII, 6) == 1 && h[pad].item == 6);
		mark_hand_key_drop(h, PAD);
		CHECK(h[pad].kind == MARK_HAND_EMPTY && mark_hand_of(h, 0) == carry && h[carry].item == 3);
		CHECK(drag_frame(h, 0, 1, 1, 0, 0, NULL, &out) == MARK_DRAG_DROP && out.item == 3);
		/* an A-alone drag is no hold: a key drop leaves it, and it is lost (not kept) off the screen */
		CHECK(drag_frame(h, 0, 1, 1, 1, 1, &thumb, &out) == MARK_DRAG_TAKE && h[mark_hand_of(h, 0)].hold == 1);
		CHECK(mark_remote_carry_slot(h, WII0) == -1 && mark_hold_slot(h, WII0) == -1);
		mark_hand_key_drop(h, WII0);
		CHECK(mark_hand_of(h, 0) >= 0);
		CHECK(drag_frame(h, 0, 1, 0, 1, 0, NULL, &out) == MARK_DRAG_LOST && h[w0].kind == MARK_HAND_EMPTY);
		/* a carry off the screen never touches a pick */
		hands_empty(h);
		h[0] = mii3;
		h[w0] = mii3;
		h[w0].item = 4;
		h[w0].chan = -1;
		h[w0].hold = 0;
		CHECK(mark_hand_step(h, 0, 0, 1, NULL, &out) == MARK_DRAG_LOST && h[w0].item == 4);
	}

	/* Q28: a strip coin is dim when its Mii is seated or in any hand (a pick or a pointer's carry) */
	{
		MarkHand h[MARK_HANDS], out;
		hands_empty(h);
		const MarkHand mii3 = { MARK_HAND_MII, 3, 0, 0, 3, -30, -30, 100, 200 };
		CHECK(!mark_strip_dim(0, 0) && mark_strip_dim(1, 0) && mark_strip_dim(0, 1) && mark_strip_dim(1, 1));
		CHECK(!mark_hand_holds(h, MARK_HAND_MII, 3) && !mark_hand_holds(h, MARK_HAND_EMPTY, 0));
		CHECK(mark_hand_key_take(h, mark_key_hand_slot(2), MARK_HAND_MII, 7) == 1);	/* pad 3's pick */
		CHECK(mark_hand_holds(h, MARK_HAND_MII, 7) && !mark_hand_holds(h, MARK_HAND_ITEM, 7));
		CHECK(drag_frame(h, 1, 2, 1, 3, 3, &mii3, &out) == MARK_DRAG_TAKE);		/* remote 2's carry */
		CHECK(mark_hand_holds(h, MARK_HAND_MII, 3) && mark_strip_dim(0, mark_hand_holds(h, MARK_HAND_MII, 3)));
		CHECK(drag_frame(h, 1, 2, 0, 3, 0, NULL, &out) == MARK_DRAG_LOST);	/* off the screen: back (Q32) */
		CHECK(!mark_hand_holds(h, MARK_HAND_MII, 3) && !mark_strip_dim(0, mark_hand_holds(h, MARK_HAND_MII, 3)));
	}

	/* Where a held Mii is drawn carried at its holder's mark: alone at the bottom right, else by its own arc's chip */
	{
		float a0, a1, mid;
		CHECK(mark_carry_deg(0, 0) == 45.0f && mark_carry_deg(1, 0) == 45.0f);
		mark_arc(2, 1, &a0, &a1, &mid);
		CHECK(mark_carry_deg(2, 1) == mid && mid > a0 && mid < a1);
		mark_arc(4, 3, &a0, &a1, &mid);
		CHECK(mark_carry_deg(4, 3) == mid);
	}

	printf("focus_marks: %d checks, %d failed\n", checks, failed);
	return failed > 255 ? 255 : failed;   /* an exit status is taken mod 256: 256 failures would pass */
}
