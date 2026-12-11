/* MarkDraw.cpp - the per-controller marks of the Players page (MarkDraw.h; the rules: FocusMarks.h). The sizes follow
 * the C4b mock-up (.runs/mockups/q18_crowd, crowd_b.py): round an item of radius r the arc runs from r + 3 to r + 8.5
 * in the seat color over an ink edge from r + 2 to r + 9.5, the ink 2.2 degrees longer at each end, and the chip sits
 * on the arc's middle. */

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
/* A seat card's frame: the color from 1 to 5 units outside its edge, the ink from 0 to 6 (the cards are 6 to 8 units
 * apart, so two marked neighbors' frames stay off each other's cards) */
const float BOX_IN = 1.0f, BOX_OUT = 5.0f;

GXColor tagColor(const MarkTag &t)
{
	const MarkColor &mc = markColors[t.color >= 0 && t.color < MARK_COLORS ? t.color : 0];
	GXColor c = { mc.r, mc.g, mc.b, 255 };
	return c;
}

void fillF(Graphics &gfx, float x0, float y0, float x1, float y1, GXColor c)
{
	const int ix0 = (int)floorf(x0 + 0.5f), iy0 = (int)floorf(y0 + 0.5f);
	const int ix1 = (int)floorf(x1 + 0.5f), iy1 = (int)floorf(y1 + 0.5f);
	if (ix1 <= ix0 || iy1 <= iy0)
		return;
	gfx.setTEV(GX_PASSCLR);
	gfx.setColor(c);
	gfx.enableBlending(true);
	gfx.fillRect(ix0, iy0, ix1 - ix0, iy1 - iy0);
}

/* The band from offset in to out outside the box (x, y, w, h), between angles d0 and d1 (mark_edge_point's), one
 * straight piece per side it crosses */
void boxBand(Graphics &gfx, float x, float y, float w, float h, float in, float out, float d0, float d1, GXColor c)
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
		if (side == 0) fillF(gfx, x + w + in, top, x + w + out, bot, c);
		else if (side == 1) fillF(gfx, lo, y + h + in, hi, y + h + out, c);
		else if (side == 2) fillF(gfx, x - out, top, x - in, bot, c);
		else fillF(gfx, lo, y - out, hi, y - in, c);
		cur = end;
	}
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
	return t;
}

void drawMarkChip(Graphics &gfx, float cx, float cy, const MarkTag &tag)
{
	const MarkColor &mc = markColors[tag.color >= 0 && tag.color < MARK_COLORS ? tag.color : 0];
	const float w = 8.0f + 8.0f * (float)strlen(tag.label), h = 14.0f;
	fillF(gfx, cx - w / 2 - 1, cy - h / 2 - 1, cx + w / 2 + 1, cy + h / 2 + 1, MC_MARK_INK);
	fillF(gfx, cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2, tagColor(tag));
	IplFont &font = IplFont::getInstance();
	font.drawInit(mc.dark ? MC_MARK_INK : MC_WHITE);
	font.drawString((int)floorf(cx + 0.5f), (int)floorf(cy + 0.5f) + (int)(6 * CHIP_SCALE), (char *)tag.label, CHIP_SCALE, true);
	gfx.setTEV(GX_PASSCLR);
}

void drawMarksRound(Graphics &gfx, float cx, float cy, float r, const MarkTag *tags, int n)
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
		gfx.fillArc(cx, cy, r + 2.0f, r + 9.5f, a0 - e, a1 + e);
	}
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		gfx.setColor(tagColor(tags[i]));
		gfx.fillArc(cx, cy, r + 3.0f, r + 8.5f, a0, a1);
	}
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		const float rad = r + 6.0f, m = mid * (float)M_PI / 180.0f;
		drawMarkChip(gfx, cx + rad * cosf(m), cy + rad * sinf(m), tags[i]);
	}
}

void drawMarksBox(Graphics &gfx, float x, float y, float w, float h, const MarkTag *tags, int n)
{
	if (n <= 0)
		return;
	float a0, a1, mid;
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		const float e = n > 1 ? INK_EXTRA : 0.0f;
		boxBand(gfx, x, y, w, h, BOX_IN - 1.0f, BOX_OUT + 1.0f, a0 - e, a1 + e, MC_MARK_INK);
	}
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		boxBand(gfx, x, y, w, h, BOX_IN, BOX_OUT, a0, a1, tagColor(tags[i]));
	}
	const float c = (BOX_IN + BOX_OUT) / 2;
	for (int i = 0; i < n; i++)
	{
		mark_arc(n, i, &a0, &a1, &mid);
		float px, py;
		mark_edge_point(x - c, y - c, w + 2 * c, h + 2 * c, mid, &px, &py, NULL);
		drawMarkChip(gfx, px, py, tags[i]);
	}
}

} //namespace menu
