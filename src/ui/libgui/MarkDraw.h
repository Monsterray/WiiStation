/* MarkDraw.h - the per-controller marks of the Players page (C4b, Monty 2026-12-10; FocusMarks.h, "a mark per
 * controller"): one arc of an item's edge per controller in its seat color, with its label on a chip on the arc. The
 * rules (who acted, the order, where each arc and chip go) are in FocusMarks.h; this only draws them. */

#ifndef MARKDRAW_H
#define MARKDRAW_H

#include "GuiTypes.h"
#include "FocusMarks.h"

namespace menu {

class Graphics;

/* One controller's mark: its color (markColors index, mark_color of its seat) and its seat label */
struct MarkTag
{
	int color;
	char label[4];
};

/* A controller's mark (Input::seatOf): the color and label of its seat; a controller with no seat is gray, "-" */
MarkTag markTag(int source);

/* n marks round a round item (a Mii coin, the Edit slot) of radius r at (cx, cy): arc i of n (mark_arc) just outside
 * it, edged in ink, and its chip on the arc */
void drawMarksRound(Graphics &gfx, float cx, float cy, float r, const MarkTag *tags, int n);
/* The same round a box (a seat card): the arcs split its frame (mark_edge_point: the corners on the diagonals) */
void drawMarksBox(Graphics &gfx, float x, float y, float w, float h, const MarkTag *tags, int n);
/* A label chip centered on (cx, cy) in the tag's color, edged in ink */
void drawMarkChip(Graphics &gfx, float cx, float cy, const MarkTag &tag);

} //namespace menu

#endif
