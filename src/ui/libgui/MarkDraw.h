/* MarkDraw.h - the per-controller marks of the Players page (C4b, Monty 2026-12-10; FocusMarks.h, "a mark per
 * controller"): one arc of an item's edge per controller in its seat color, with its label on a chip on the arc. The
 * rules (who acted, the order, where each arc and chip go) are in FocusMarks.h; this only draws them. */

#ifndef MARKDRAW_H
#define MARKDRAW_H

#include "GuiTypes.h"
#include "FocusMarks.h"

namespace menu {

class Graphics;

/* One controller's mark: its color (markColors index, mark_color of its seat), its seat label, and the item its pick
 * hand holds, drawn carried at the mark (the page's own number for it, as MarkHand::item; -1 none) */
struct MarkTag
{
	int color;
	char label[4];
	int carry;
};

/* Draws the page's item (a Mii's coin) in the square (x, y, size): the one part of a carried item the page knows */
typedef void (*MarkCarryDraw)(Graphics &gfx, int item, int x, int y, int size, void *ctx);

/* A controller's mark (Input::seatOf): the color and label of its seat; a controller with no seat is gray with its
 * own id ("GC3", "W2": mark_source_label). carry -1: the page sets it. */
MarkTag markTag(int source);

/* n marks round a round item (a Mii coin, the Edit slot) of radius r at (cx, cy): arc i of n (mark_arc) just outside
 * it, edged in ink, and its chip on the arc. A tag with a carry has that item drawn carried beside the item, at
 * mark_carry_deg, ringed in its color, a little over the arc's edge so the item underneath stays in sight (carry: how
 * the page draws its item; NULL draws no carried items). */
void drawMarksRound(Graphics &gfx, float cx, float cy, float r, const MarkTag *tags, int n, MarkCarryDraw carry = NULL,
		    void *ctx = NULL);
/* The same round a box (a seat card): the arcs split its frame (mark_edge_point: the corners on the diagonals) */
void drawMarksBox(Graphics &gfx, float x, float y, float w, float h, const MarkTag *tags, int n, MarkCarryDraw carry = NULL,
		  void *ctx = NULL);
/* tag's carried item alone at a pointer hand whose tip is (x, y), ringed in its color, up left of the tip and touching
 * it, clear of the hand: an aimed remote on nothing has no mark to carry it at (Q29, Monty 2026-12-11) */
void drawMarkCarryAtHand(Graphics &gfx, float x, float y, const MarkTag &tag, MarkCarryDraw carry, void *ctx);
/* A label chip centered on (cx, cy) in the tag's color, edged in ink */
void drawMarkChip(Graphics &gfx, float cx, float cy, const MarkTag &tag);

} //namespace menu

#endif
