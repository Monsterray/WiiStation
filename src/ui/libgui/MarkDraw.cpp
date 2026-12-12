/* MarkDraw.cpp - the per-controller marks of the Players page (MarkDraw.h; the rules: FocusMarks.h). The sizes follow
 * the C4b mock-up (.runs/mockups/q18_crowd, crowd_b.py), made thinner on Q26 (Monty 2026-12-11): round an item of
 * radius r the arc runs from r + 3 to r + 7 in the seat color (4 units, as a seat card's frame; it was r + 3 to r + 8.5)
 * over an ink edge from r + 2 to r + 8 (was r + 9.5), the ink 2.2 degrees longer at each end, and the chip sits on the
 * arc's middle. */

#include <math.h>
#include <string.h>
#include "MarkDraw.h"
#include "GraphicsGX.h"
#include "IPLFont.h"
#include "InputManager.h"
#include "MenuColors.h"

namespace menu {

namespace {

const float INK_EXTRA = 2.2f;	/* degrees the ink runs past each end of an arc (more than one arc) */
const float CHIP_SCALE = 0.55f;
/* Round an item: the color band and its ink edge, units outside its radius (Q26) */
const float ARC_IN = 3.0f, ARC_OUT = 7.0f, ARC_INK_IN = 2.0f, ARC_INK_OUT = 8.0f;
/* A Mii a controller's pick hand holds, drawn carried at its mark (MarkTag::carry): its size, how far it lies over the
 * mark's edge (the item stays in sight), its ring in the controller's color */
const float CARRY_SIZE = 34.0f, CARRY_OVER = 6.0f, CARRY_RING = 2.5f;
/* A seat card's frame: the ink from 0 to 6 units outside its edge, the color inside it 1 EFB pixel in from each ink edge
 * (from 1 to 5 units in 4:3). The small cards are 12 units apart (PlayersFrame layout), so two marked neighbors' frames
 * meet and never cover each other. */
const float BOX_INK_IN = 0.0f, BOX_INK_OUT = 6.0f;

GXColor tagColor(const MarkTag &t)
{
	const MarkColor &mc = markColors[t.color >= 0 && t.color < MARK_COLORS ? t.color : 0];
	GXColor c = { mc.r, mc.g, mc.b, 255 };
	return c;
}

/* The box x0..x1, y0..y1 in c, inset EFB pixels in from its edges (Graphics::fillBox: on whole pixels, so a 1-pixel
 * ink edge around a color stays one pixel in 16:9, where a unit is 0.755 px and an edge 1 unit wide came and went
 * with the x it stood at) */
void fillF(Graphics &gfx, float x0, float y0, float x1, float y1, GXColor c, int inset = 0)
{
	gfx.setTEV(GX_PASSCLR);
	gfx.setColor(c);
	gfx.enableBlending(true);
	gfx.fillBox(x0, y0, x1, y1, inset);
}

/* The band from offset in to out outside the box (x, y, w, h), between angles d0 and d1 (mark_edge_point's), one
 * straight piece per side it crosses, each inset EFB pixels in from its edges (the color inside its ink: 1) */
void boxBand(Graphics &gfx, float x, float y, float w, float h, float in, float out, float d0, float d1, GXColor c, int inset)
{
	while (d0 < -45.0f) { d0 += 360.0f; d1 += 360.0f; }
	while (d0 >= 315.0f) { d0 -= 360.0f; d1 -= 360.0f; }
	const float ox = x - out, oy = y - out, ow = w + 2 * out, oh = h + 2 * out;
	for (float cur = d0; cur < d1 - 0.001f;)
	{
		const float next = -45.0f + 90.0f * (floorf((cur + 45.0f) / 90.0f) + 1.0f);
		const float end = d1 < next ? d1 : next;
		float px0, py0, px1, py1;
		int side;
		mark_edge_point(ox, oy, ow, oh, cur, &px0, &py0, &side);
		mark_edge_point(ox, oy, ow, oh, end, &px1, &py1, NULL);	/* at a corner: the next side's start, the same point */
		const float lo = px0 < px1 ? px0 : px1, hi = px0 < px1 ? px1 : px0;
		const float top = py0 < py1 ? py0 : py1, bot = py0 < py1 ? py1 : py0;
		if (side == 0) fillF(gfx, x + w + in, top, x + w + out, bot, c, inset);
		else if (side == 1) fillF(gfx, lo, y + h + in, hi, y + h + out, c, inset);
		else if (side == 2) fillF(gfx, x - out, top, x - in, bot, c, inset);
		else fillF(gfx, lo, y - out, hi, y - in, c, inset);
		cur = end;
	}
}

/* The item tag carries, centered on (x, y): an ink ring, the item (the page draws it), and a ring in tag's color */
void drawCarry(Graphics &gfx, float x, float y, const MarkTag &tag, MarkCarryDraw draw, void *ctx)
{
	const float h = CARRY_SIZE / 2;
	gfx.setTEV(GX_PASSCLR);
	gfx.enableBlending(true);
	gfx.setColor(MC_MARK_INK);
	gfx.fillArc(x, y, h - 1.0f, h + CARRY_RING + 1.0f, 0.0f, 360.0f);
	draw(gfx, tag.carry, (int)floorf(x - h + 0.5f), (int)floorf(y - h + 0.5f), (int)CARRY_SIZE, ctx);
	gfx.setTEV(GX_PASSCLR);
	gfx.enableBlending(true);
	gfx.setColor(tagColor(tag));
	gfx.fillArc(x, y, h, h + CARRY_RING, 0.0f, 360.0f);
}

/* The center of a carried item whose mark is on the edge point (px, py), pushed out from the item's center (ox, oy)
 * so it lies CARRY_OVER units over that edge */
void carryCenter(float ox, float oy, float px, float py, float *x, float *y)
{
	float dx = px - ox, dy = py - oy;
	const float len = sqrtf(dx * dx + dy * dy);
	if (len < 0.5f) { dx = 1.0f; dy = 0.0f; } else { dx /= len; dy /= len; }
	*x = px + dx * (CARRY_SIZE / 2 - CARRY_OVER);
	*y = py + dy * (CARRY_SIZE / 2 - CARRY_OVER);
}

/* A carried item off the right of the screen (the Edit slot is at its edge) takes the mirrored point */
bool carryOff(float x)
{
	return x + CARRY_SIZE / 2 + CARRY_RING > 638.0f;
}

} // namespace

MarkTag markTag(int source)
{
	MarkTag t;
	memset(&t, 0, sizeof t);
	t.color = mark_color(Input::seatOf(source, t.label));
	if (!t.label[0])
	{
		t.label[0] = '-';
		t.label[1] = 0;
	}
	t.carry = -1;
	return t;
}

void drawMarkCarryAtHand(Graphics &gfx, float x, float y, const MarkTag &tag, MarkCarryDraw carry, void *ctx)
{
	if (!carry || tag.carry < 0)
		return;
	/* up left of the tip, its ring touching it: the hand art runs down and right from the tip and would hide the face;
	 * near the screen's left or top edge it goes to that side's other half */
	const float d = (CARRY_SIZE / 2 + CARRY_RING) * 0.7071f;
	const float cx = x - d - CARRY_SIZE / 2 - CARRY_RING < 2.0f ? x + d : x - d;
	const float cy = y - d - CARRY_SIZE / 2 - CARRY_RING < 2.0f ? y + d : y - d;
	drawCarry(gfx, cx, cy, tag, carry, ctx);
}

void drawMarkChip(Graphics &gfx, float cx, float cy, const MarkTag &tag)
{
	const MarkColor &mc = markColors[tag.color >= 0 && tag.color < MARK_COLORS ? tag.color : 0];
	const float w = 8.0f + 8.0f * (float)strlen(tag.label), h = 14.0f;
	fillF(gfx, cx - w / 2 - 1, cy - h / 2 - 1, cx + w / 2 + 1, cy + h / 2 + 1, MC_MARK_INK);
	fillF(gfx, cx - w / 2 - 1, cy - h / 2 - 1, cx + w / 2 + 1, cy + h / 2 + 1, tagColor(tag), 1);
	IplFont &font = IplFont::getInstance();
	font.drawInit(mc.dark ? MC_MARK_INK : MC_WHITE);
	font.drawString((int)floorf(cx + 0.5f), (int)floorf(cy + 0.5f) + (int)(6 * CHIP_SCALE), (char *)tag.label, CHIP_SCALE, true);
	gfx.setTEV(GX_PASSCLR);
}

void drawMarksRound(Graphics &gfx, float cx, float cy, float r, const MarkTag *tags, int n, MarkCarryDraw carry, void *ctx)
{
	if (n <= 0)
		return;
	gfx.setTEV(GX_PASSCLR);
	gfx.enableBlending(true);
	float a0, a1, mid;
	gfx.setColor(MC_MARK_INK);
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		const float e = n > 1 ? INK_EXTRA : 0.0f;
		gfx.fillArc(cx, cy, r + ARC_INK_IN, r + ARC_INK_OUT, a0 - e, a1 + e);
	}
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		gfx.setColor(tagColor(tags[i]));
		gfx.fillArc(cx, cy, r + ARC_IN, r + ARC_OUT, a0, a1);
	}
	const float rad = r + (ARC_IN + ARC_OUT) / 2;
	for (int i = 0; i < n && carry; i++)
	{	/* the carried items under the chips, so every label stays readable */
		if (tags[i].carry < 0)
			continue;
		float d = mark_carry_deg(n, i), m = d * (float)M_PI / 180.0f, x, y;
		carryCenter(cx, cy, cx + (r + ARC_INK_OUT) * cosf(m), cy + (r + ARC_INK_OUT) * sinf(m), &x, &y);
		if (carryOff(x))
		{
			m = (180.0f - d) * (float)M_PI / 180.0f;
			carryCenter(cx, cy, cx + (r + ARC_INK_OUT) * cosf(m), cy + (r + ARC_INK_OUT) * sinf(m), &x, &y);
		}
		drawCarry(gfx, x, y, tags[i], carry, ctx);
	}
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		const float m = mid * (float)M_PI / 180.0f;
		drawMarkChip(gfx, cx + rad * cosf(m), cy + rad * sinf(m), tags[i]);
	}
}

void drawMarksBox(Graphics &gfx, float x, float y, float w, float h, const MarkTag *tags, int n, MarkCarryDraw carry, void *ctx)
{
	if (n <= 0)
		return;
	float a0, a1, mid;
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		const float e = n > 1 ? INK_EXTRA : 0.0f;
		boxBand(gfx, x, y, w, h, BOX_INK_IN, BOX_INK_OUT, a0 - e, a1 + e, MC_MARK_INK, 0);
	}
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		boxBand(gfx, x, y, w, h, BOX_INK_IN, BOX_INK_OUT, a0, a1, tagColor(tags[i]), 1);
	}
	const float c = (BOX_INK_IN + BOX_INK_OUT) / 2;
	for (int i = 0; i < n && carry; i++)
	{	/* the carried items, beyond the frame's edge, under the chips */
		if (tags[i].carry < 0)
			continue;
		const float d = mark_carry_deg(n, i), o = BOX_INK_OUT;
		float px, py, cx, cy;
		mark_edge_point(x - o, y - o, w + 2 * o, h + 2 * o, d, &px, &py, NULL);
		carryCenter(x + w / 2, y + h / 2, px, py, &cx, &cy);
		if (carryOff(cx))
		{
			mark_edge_point(x - o, y - o, w + 2 * o, h + 2 * o, 180.0f - d, &px, &py, NULL);
			carryCenter(x + w / 2, y + h / 2, px, py, &cx, &cy);
		}
		drawCarry(gfx, cx, cy, tags[i], carry, ctx);
	}
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		float px, py;
		mark_edge_point(x - c, y - c, w + 2 * c, h + 2 * c, mid, &px, &py, NULL);
		drawMarkChip(gfx, px, py, tags[i]);
	}
}

} //namespace menu
