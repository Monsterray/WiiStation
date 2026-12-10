/* PointerArt.c - see PointerArt.h.
 *
 * The built-in hands are the Homebrew Channel's cursor art, GPL v2 (channelapp's cursor_pic.png,
 * cursor_drag.png and cursor_shade.png, recolor-ready: Hand.bin, scripts/make_pointer_art.py).
 * Credit: Homebrew Channel (GPL v2), https://github.com/fail0verflow/hbc and the maintained fork.
 *
 * The Wii Menu's art is decoded here from the user's own cursor.ash and kept only in memory. */

#include "PointerArt.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail(char *why, size_t cap, const char *msg)
{
	if (why && cap) {
		snprintf(why, cap, "%s", msg);
	}
	return -1;
}

/* ---- ASH0 ----------------------------------------------------------------------------------
 * A header (size in the low 24 bits of word 1, the offset of the second bit stream in word 2),
 * then two MSB-first bit streams: stream A holds the symbol tree and the symbols, stream B the
 * distance tree and the distances. A tree is pre-order: bit 1 = branch (left, right), bit 0 =
 * leaf with the next `width` bits as its value. Symbols below 0x100 are bytes; the others copy
 * (symbol - 0x100 + 3) bytes from distance + 1 back. */

#define ASH_MAX_OUT (256u * 1024)	/* the Menu's cursor.ash unpacks to 42 KB; the size field is not trusted past this */
#define ASH_SYM_WIDTH 9			/* bits of a symbol: 0..0xff a byte, 0x100.. a copy */
#define ASH_DIST_WIDTH 11		/* bits of a copy distance */
#define ASH_SYM_NODES 1023		/* a tree of n leaves has 2n-1 nodes: 512 and 2048 leaves at most */
#define ASH_DIST_NODES 4095
#define ASH_TREE_DEPTH 48

typedef struct {
	const uint8_t *d;
	size_t n, byte;
	int bit;
	int over;		/* read past the end */
} Bits;

static int bit_get(Bits *b)
{
	int v;

	if (b->byte >= b->n) {
		b->over = 1;
		return 0;
	}
	v = (b->d[b->byte] >> (7 - b->bit)) & 1;
	if (++b->bit == 8) {
		b->bit = 0;
		b->byte++;
	}
	return v;
}

static int bits_get(Bits *b, int k)
{
	int v = 0;

	while (k-- > 0) {
		v = (v << 1) | bit_get(b);
	}
	return v;
}

typedef struct {
	int16_t child[2];	/* both -1: a leaf */
	int16_t val;
} Node;

typedef struct {
	Node *nodes;
	int count, cap;
} Tree;

static int tree_build(Bits *b, Tree *t, int width, int depth)
{
	int me;

	if (depth > ASH_TREE_DEPTH || t->count >= t->cap || b->over) {
		return -1;
	}
	me = t->count++;
	t->nodes[me].child[0] = t->nodes[me].child[1] = -1;
	t->nodes[me].val = 0;
	if (bit_get(b)) {
		int l = tree_build(b, t, width, depth + 1);
		int r = l < 0 ? -1 : tree_build(b, t, width, depth + 1);

		if (l < 0 || r < 0) {
			return -1;
		}
		t->nodes[me].child[0] = (int16_t)l;
		t->nodes[me].child[1] = (int16_t)r;
	} else {
		t->nodes[me].val = (int16_t)bits_get(b, width);
	}
	return me;
}

static int tree_read(const Tree *t, Bits *b)
{
	int n = 0;

	while (t->nodes[n].child[0] >= 0) {
		n = t->nodes[n].child[bit_get(b)];
		if (b->over) {
			return -1;
		}
	}
	return t->nodes[n].val;
}

/* Returns a malloc'd buffer (size in *outn) or NULL. */
static uint8_t *ash0(const uint8_t *d, size_t n, size_t *outn, char *why, size_t cap)
{
	Bits a, b;
	Tree sym, dist;
	uint8_t *out = NULL;
	size_t size, boff, len = 0;

	if (n < 16 || memcmp(d, "ASH0", 4)) {
		fail(why, cap, "not an ASH0 file");
		return NULL;
	}
	size = ((size_t)d[5] << 16) | ((size_t)d[6] << 8) | d[7];
	boff = ((size_t)d[8] << 24) | ((size_t)d[9] << 16) | ((size_t)d[10] << 8) | d[11];
	if (size == 0 || size > ASH_MAX_OUT || boff < 12 || boff >= n) {
		fail(why, cap, "ASH0 header is not sane");
		return NULL;
	}
	a = (Bits){ d, n, 12, 0, 0 };
	b = (Bits){ d, n, boff, 0, 0 };
	sym.cap = ASH_SYM_NODES;
	dist.cap = ASH_DIST_NODES;
	sym.count = dist.count = 0;
	sym.nodes = (Node *)malloc(sizeof(Node) * (size_t)(sym.cap + dist.cap));
	out = (uint8_t *)malloc(size);
	if (!sym.nodes || !out) {
		free(sym.nodes);
		free(out);
		fail(why, cap, "out of memory");
		return NULL;
	}
	dist.nodes = sym.nodes + sym.cap;
	if (tree_build(&a, &sym, ASH_SYM_WIDTH, 0) < 0 || tree_build(&b, &dist, ASH_DIST_WIDTH, 0) < 0) {
		fail(why, cap, "ASH0 tree is damaged");
		goto bad;
	}
	while (len < size) {
		int s = tree_read(&sym, &a);

		if (s < 0) {
			fail(why, cap, "ASH0 data ends early");
			goto bad;
		}
		if (s < 0x100) {
			out[len++] = (uint8_t)s;
		} else {
			int count = s - 0x100 + 3;
			int back = tree_read(&dist, &b);

			if (back < 0 || (size_t)back + 1 > len) {
				fail(why, cap, "ASH0 copy is out of range");
				goto bad;
			}
			back++;
			while (count-- > 0 && len < size) {
				out[len] = out[len - (size_t)back];
				len++;
			}
		}
	}
	free(sym.nodes);
	*outn = size;
	return out;
bad:
	free(sym.nodes);
	free(out);
	return NULL;
}

/* ---- U8 and TPL ---------------------------------------------------------------------------- */

static uint32_t be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t be16(const uint8_t *p)
{
	return ((uint32_t)p[0] << 8) | p[1];
}

/* A file of the archive by its own name (the names here are unique). 0 = not found. */
static int u8_find(const uint8_t *d, size_t n, const char *name, const uint8_t **data, size_t *size)
{
	uint32_t root, count, names, i;

	if (n < 32 || be32(d) != 0x55AA382Du) {
		return 0;
	}
	root = be32(d + 4);
	if (root > n || n - root < 12) {
		return 0;
	}
	count = be32(d + root + 8);
	if (count == 0 || count > 4096 || (size_t)root + (size_t)count * 12 > n) {
		return 0;
	}
	names = root + count * 12;
	for (i = 1; i < count; i++) {
		const uint8_t *e = d + root + i * 12;
		uint32_t no = ((uint32_t)e[1] << 16) | ((uint32_t)e[2] << 8) | e[3];
		uint32_t off = be32(e + 4), sz = be32(e + 8);
		const char *nm;
		size_t room;

		if (e[0] != 0 || (size_t)names + no >= n) {
			continue;
		}
		nm = (const char *)d + names + no;
		room = n - (names + no);
		if (strnlen(nm, room) >= room || strcmp(nm, name)) {
			continue;
		}
		if (off > n || sz > n - off) {
			return 0;
		}
		*data = d + off;
		*size = sz;
		return 1;
	}
	return 0;
}

/* The first image of a TPL, as planes: ia (w*h bytes of intensity) and al (alpha; 255 for I4).
 * Only I4 (format 0) and IA4 (format 2). */
static int tpl_plane(const uint8_t *d, size_t n, int *w, int *h, uint8_t **ia, uint8_t **al)
{
	uint32_t tab, ih, fmt, off;
	int W, H, x, y, bw, bh, bx, by, bpp;
	const uint8_t *p;
	uint8_t *I, *A;

	if (n < 24 || be32(d) != 0x0020AF30u || be32(d + 4) < 1) {
		return 0;
	}
	tab = be32(d + 8);
	if (tab > n || n - tab < 8) {
		return 0;
	}
	ih = be32(d + tab);
	if (ih > n || n - ih < 12) {
		return 0;
	}
	H = (int)be16(d + ih);
	W = (int)be16(d + ih + 2);
	fmt = be32(d + ih + 4);
	off = be32(d + ih + 8);
	if ((fmt != 0 && fmt != 2) || W < 4 || H < 4 || W > 128 || H > 128 || (W | H) & 7) {
		return 0;
	}
	bpp = fmt == 0 ? 4 : 8;		/* bits per pixel */
	if (off > n || (size_t)W * H * bpp / 8 > n - off) {
		return 0;
	}
	I = (uint8_t *)malloc((size_t)W * H);
	A = (uint8_t *)malloc((size_t)W * H);
	if (!I || !A) {
		free(I);
		free(A);
		return 0;
	}
	bw = 8;
	bh = fmt == 0 ? 8 : 4;
	p = d + off;
	for (by = 0; by < H; by += bh) {
		for (bx = 0; bx < W; bx += bw) {
			for (y = 0; y < bh; y++) {
				for (x = 0; x < 8; x += fmt == 0 ? 2 : 1) {
					uint8_t v = *p++;
					uint8_t *i0 = I + (size_t)(by + y) * W + bx + x;
					uint8_t *a0 = A + (size_t)(by + y) * W + bx + x;

					if (fmt == 0) {
						i0[0] = (uint8_t)((v >> 4) * 17);
						i0[1] = (uint8_t)((v & 15) * 17);
						a0[0] = a0[1] = 255;
					} else {
						i0[0] = (uint8_t)((v & 15) * 17);
						a0[0] = (uint8_t)((v >> 4) * 17);
					}
				}
			}
		}
	}
	*w = W;
	*h = H;
	*ia = I;
	*al = A;
	return 1;
}

/* ---- the Wii Menu's hands ------------------------------------------------------------------ */

#define MENU_TEX 64		/* the hand and shadow textures are 64x64 */
#define MENU_SHADOW 3		/* the shadow falls 3 px right and 3 px down */
#define MENU_CANVAS 72		/* the hand and its shadow with room to spare, a multiple of 4 for GX */
#define MENU_SHADOW_ALPHA 90
#define MENU_PANE 54		/* the Menu draws its 64 px textures on 54 px panes */
/* The Menu's player number on the palm: centre, digit height, widest it may be (texture pixels) */
#define MENU_LABEL_X 32
#define MENU_LABEL_Y 42
#define MENU_LABEL_H 17
#define MENU_LABEL_W 23

void pa_free(PaArt *art)
{
	int i;

	for (i = 0; i < PA_POSES; i++) {
		free(art->pose[i].px);
		art->pose[i].px = NULL;
	}
	for (i = 0; i < PA_MENU_DIGITS; i++) {
		free(art->digit[i]);
		art->digit[i] = NULL;
	}
}

static int load_tex(const uint8_t *u8, size_t n, const char *name, uint8_t **ia, uint8_t **al,
		    int *w, int *h)
{
	const uint8_t *d;
	size_t sz;

	return u8_find(u8, n, name, &d, &sz) && tpl_plane(d, sz, w, h, ia, al);
}

/* The fade: the Menu washes its hands with a small white-to-gray texture mapped over the whole
 * 64x64 hand, bilinear. out: MENU_TEX*MENU_TEX bytes, how much of the seat color shows (the
 * pose's m plane: 0 = white, 255 = the color). fw, fh: the fade texture's size. */
static void fade_plane(const uint8_t *fi, int fw, int fh, uint8_t *out)
{
	int x, y;

	for (y = 0; y < MENU_TEX; y++) {
		float fy = (y + 0.5f) * fh / MENU_TEX - 0.5f;
		int y0 = (int)(fy < 0 ? 0 : fy), y1 = y0 + 1 < fh ? y0 + 1 : fh - 1;
		float ty = fy < 0 ? 0 : fy - (float)y0;

		for (x = 0; x < MENU_TEX; x++) {
			float fx = (x + 0.5f) * fw / MENU_TEX - 0.5f;
			int x0 = (int)(fx < 0 ? 0 : fx), x1 = x0 + 1 < fw ? x0 + 1 : fw - 1;
			float tx = fx < 0 ? 0 : fx - (float)x0;
			float f = (fi[y0 * fw + x0] * (1 - tx) + fi[y0 * fw + x1] * tx) * (1 - ty) +
				  (fi[y1 * fw + x0] * (1 - tx) + fi[y1 * fw + x1] * tx) * ty;

			out[y * MENU_TEX + x] = (uint8_t)(255.0f - f + 0.5f);	/* color1 at black, white at white */
		}
	}
}

/* One pose's planes g, a, m, s on its canvas (p->px, zeroed): hand gray hi, hand coverage ha, shadow
 * alpha si (all MENU_TEX square) and the fade's wash. */
static void menu_pose(PaPose *p, const uint8_t *hi, const uint8_t *ha, const uint8_t *si, const uint8_t *wash)
{
	int x, y;

	for (y = 0; y < MENU_TEX; y++) {
		for (x = 0; x < MENU_TEX; x++) {
			uint8_t *q = p->px + ((size_t)y * MENU_CANVAS + x) * 4;
			uint8_t *s = p->px + ((size_t)(y + MENU_SHADOW) * MENU_CANVAS + x + MENU_SHADOW) * 4;

			q[0] = hi[y * MENU_TEX + x];
			q[1] = ha[y * MENU_TEX + x];
			q[2] = wash[y * MENU_TEX + x];
			s[3] = (uint8_t)(si[y * MENU_TEX + x] * MENU_SHADOW_ALPHA / 255);
		}
	}
}

int pa_load_menu(PaArt *art, const uint8_t *file, size_t n, char *why, size_t cap)
{
	static const char *const hand[PA_POSES] = {
		"defcursor_final64_a.tpl", "defcursor_final64_c.tpl", "defcursor_final64_b.tpl" };
	static const char *const shade[PA_POSES] = {
		"defcursor_sd_a.tpl", "defcursor_sd_c.tpl", "defcursor_sd_b.tpl" };
	/* the pointing positions in the 64 px textures, in pose order: the fingertip (_a), the open
	 * hand's palm (_c), the middle of the fist (_b) */
	static const int hot[PA_POSES][2] = { { 22, 8 }, { 29, 30 }, { 32, 37 } };
	uint8_t *u8 = NULL, *fi = NULL, *fa = NULL, *wash = NULL;
	size_t u8n = 0;
	int fw = 0, fh = 0, i, ok = 0;

	memset(art, 0, sizeof *art);
	u8 = ash0(file, n, &u8n, why, cap);
	if (!u8) {
		return -1;
	}
	if (!load_tex(u8, u8n, "defcursor_final_p0.tpl", &fi, &fa, &fw, &fh)) {
		fail(why, cap, "cursor.ash has no usable fade texture");
		goto done;
	}
	wash = (uint8_t *)malloc((size_t)MENU_TEX * MENU_TEX);
	if (!wash) {
		fail(why, cap, "out of memory");
		goto done;
	}
	fade_plane(fi, fw, fh, wash);	/* the same for every pose: made once */
	for (i = 0; i < PA_POSES; i++) {
		uint8_t *hi = NULL, *ha = NULL, *si = NULL, *sa = NULL;
		int hw = 0, hh = 0, sw = 0, sh = 0;
		PaPose *p = &art->pose[i];

		if (!load_tex(u8, u8n, hand[i], &hi, &ha, &hw, &hh) ||
		    !load_tex(u8, u8n, shade[i], &si, &sa, &sw, &sh) ||
		    hw != MENU_TEX || hh != MENU_TEX || sw != MENU_TEX || sh != MENU_TEX) {
			free(hi); free(ha); free(si); free(sa);
			fail(why, cap, "cursor.ash lacks a hand or shadow texture");
			goto done;
		}
		p->w = p->h = MENU_CANVAS;
		p->hx = hot[i][0];
		p->hy = hot[i][1];
		p->lx = MENU_LABEL_X;
		p->ly = MENU_LABEL_Y;
		p->lh = MENU_LABEL_H;
		p->lw = MENU_LABEL_W;
		p->px = (uint8_t *)calloc((size_t)MENU_CANVAS * MENU_CANVAS, 4);
		if (p->px) {
			menu_pose(p, hi, ha, si, wash);
		}
		free(hi); free(ha); free(si); free(sa);
		if (!p->px) {
			fail(why, cap, "out of memory");
			goto done;
		}
	}
	/* The Menu's numbered hands: defcursor_final_p1..p4 are the fade with the player number in black, washed over
	 * the hand as p0 is, so the number comes out in the seat color on the back of every pose. Without one, that
	 * number is drawn with our glyphs (pa_label). */
	for (i = 0; i < PA_MENU_DIGITS; i++) {
		char name[32];
		uint8_t *di = NULL, *da = NULL, *plane;
		int dw = 0, dh = 0, y;

		snprintf(name, sizeof name, "defcursor_final_p%d.tpl", i + 1);
		if (!load_tex(u8, u8n, name, &di, &da, &dw, &dh)) {
			continue;
		}
		plane = (uint8_t *)calloc((size_t)MENU_CANVAS * MENU_CANVAS, 1);
		if (plane) {
			fade_plane(di, dw, dh, wash);	/* wash is free to reuse: every pose has its copy */
			for (y = 0; y < MENU_TEX; y++) {
				memcpy(plane + (size_t)y * MENU_CANVAS, wash + (size_t)y * MENU_TEX, MENU_TEX);
			}
		}
		art->digit[i] = plane;
		free(di);
		free(da);
	}
	art->scale = (float)MENU_PANE / MENU_TEX;
	art->menu = 1;
	ok = 1;
done:
	free(wash);
	free(fi);
	free(fa);
	free(u8);
	if (!ok) {
		pa_free(art);
		return -1;
	}
	return 0;
}

/* ---- the built-in hands -------------------------------------------------------------------
 * "HND1", the scale in 1/1000, then per pose (point, open, grab): w, h, hx, hy, lx, ly, lh, lw as u16 and
 * w*h*4 bytes g, a, m, s. */

int pa_load_builtin(PaArt *art, const uint8_t *blob, size_t n, char *why, size_t cap)
{
	size_t at = 8;
	int i;

	memset(art, 0, sizeof *art);
	if (n < 8 || memcmp(blob, "HND1", 4)) {
		return fail(why, cap, "built-in hands are damaged");
	}
	art->scale = (float)be32(blob + 4) / 1000.0f;
	for (i = 0; i < PA_POSES; i++) {
		PaPose *p = &art->pose[i];
		size_t bytes;

		if (n - at < 16) {
			pa_free(art);
			return fail(why, cap, "built-in hands are cut short");
		}
		p->w = (int)be16(blob + at);
		p->h = (int)be16(blob + at + 2);
		p->hx = (int)be16(blob + at + 4);
		p->hy = (int)be16(blob + at + 6);
		p->lx = (int)be16(blob + at + 8);
		p->ly = (int)be16(blob + at + 10);
		p->lh = (int)be16(blob + at + 12);
		p->lw = (int)be16(blob + at + 14);
		at += 16;
		bytes = (size_t)p->w * p->h * 4;
		if (p->w < 4 || p->h < 4 || ((p->w | p->h) & 3) || p->w > 128 || p->h > 128 ||
		    p->hx >= p->w || p->hy >= p->h || p->lx >= p->w || p->ly >= p->h || !p->lh || !p->lw ||
		    n - at < bytes) {
			pa_free(art);
			return fail(why, cap, "built-in hands are cut short");
		}
		p->px = (uint8_t *)malloc(bytes);
		if (!p->px) {
			pa_free(art);
			return fail(why, cap, "out of memory");
		}
		memcpy(p->px, blob + at, bytes);
		at += bytes;
	}
	return 0;
}

/* ---- the seat label ------------------------------------------------------------------------
 * "SGL0", count (u8), then per glyph ch, w, h, yoff, adv (u8) and w*h coverage bytes, on a grid
 * where a digit is 34 px tall (twice the Menu's 17 px in its 64 px textures). */

#define GLYPH_H 34
#define GLYPH_GAP 3

void pa_font_free(PaFont *font)
{
	int i;

	for (i = 0; i < font->n; i++) {
		free(font->g[i].a);
	}
	memset(font, 0, sizeof *font);
}

int pa_font_load(PaFont *font, const uint8_t *blob, size_t n, char *why, size_t cap)
{
	size_t at = 5;
	int i, count;

	memset(font, 0, sizeof *font);
	if (n < 5 || memcmp(blob, "SGL0", 4) || blob[4] == 0 || blob[4] > 16) {
		return fail(why, cap, "seat font is damaged");
	}
	count = blob[4];
	for (i = 0; i < count; i++) {
		PaGlyph *g = &font->g[i];
		size_t bytes;

		if (n - at < 5) {
			pa_font_free(font);
			return fail(why, cap, "seat font is cut short");
		}
		g->ch = blob[at]; g->w = blob[at + 1]; g->h = blob[at + 2]; g->yoff = blob[at + 3]; g->adv = blob[at + 4];
		at += 5;
		bytes = (size_t)g->w * g->h;
		if (!bytes || n - at < bytes) {
			pa_font_free(font);
			return fail(why, cap, "seat font is cut short");
		}
		g->a = (uint8_t *)malloc(bytes);
		if (!g->a) {
			pa_font_free(font);
			return fail(why, cap, "out of memory");
		}
		memcpy(g->a, blob + at, bytes);
		at += bytes;
		font->n = i + 1;
	}
	return 0;
}

static float cover(const PaGlyph *g, float u, float v)	/* bilinear, 0 outside */
{
	int x0 = (int)floorf(u), y0 = (int)floorf(v), k;
	float fx = u - (float)x0, fy = v - (float)y0, s = 0;

	for (k = 0; k < 4; k++) {
		int x = x0 + (k & 1), y = y0 + (k >> 1);
		float w = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);

		if (x >= 0 && x < g->w && y >= 0 && y < g->h) {
			s += w * g->a[y * g->w + x];
		}
	}
	return s / 255.0f;
}

void pa_label(const PaFont *font, const PaPose *pose, const char *text, int r, int gr, int b, uint8_t *rgba)
{
	const PaGlyph *seq[4];
	int ox[4], n = 0, total = 0, i, x, y;
	float scale, left, top;
	const int c[3] = { r, gr, b };

	for (i = 0; text && text[i] && n < 4; i++) {
		int k;

		for (k = 0; k < font->n && font->g[k].ch != (uint8_t)text[i]; k++) {
		}
		if (k == font->n) {
			continue;
		}
		seq[n] = &font->g[k];
		ox[n] = total;
		total += font->g[k].w + GLYPH_GAP;
		n++;
	}
	if (!n) {
		return;
	}
	total -= GLYPH_GAP;
	scale = (float)pose->lh / GLYPH_H;
	if ((float)total * scale > (float)pose->lw) {
		scale = (float)pose->lw / (float)total;
	}
	left = (float)pose->lx - (float)total * scale / 2;
	top = (float)pose->ly - (float)GLYPH_H * scale / 2;
	for (y = 0; y < pose->h; y++) {
		for (x = 0; x < pose->w; x++) {
			float u = ((float)x + 0.5f - left) / scale, v = ((float)y + 0.5f - top) / scale, cv = 0;
			uint8_t *o = rgba + ((size_t)y * pose->w + x) * 4;

			if (u < 0 || u >= (float)total || v < -1 || v > GLYPH_H + 1 || !o[3]) {
				continue;
			}
			for (i = 0; i < n; i++) {
				if (u >= (float)ox[i] - 1 && u < (float)(ox[i] + seq[i]->w) + 1) {
					float s = cover(seq[i], u - (float)ox[i] - 0.5f, v - (float)seq[i]->yoff - 0.5f);

					if (s > cv) {
						cv = s;
					}
				}
			}
			for (i = 0; i < 3; i++) {
				o[i] = (uint8_t)(o[i] + ((float)c[i] - (float)o[i]) * cv + 0.5f);
			}
		}
	}
}

/* ---- color and layout ---------------------------------------------------------------------- */

/* m: the wash plane to use instead of the pose's own (w*h), or NULL */
static void compose(const PaPose *pose, const uint8_t *m, int r, int g, int b, uint8_t *rgba)
{
	const int c[3] = { r, g, b };
	int i, k, count = pose->w * pose->h;

	for (i = 0; i < count; i++) {
		const uint8_t *s = pose->px + (size_t)i * 4;
		uint8_t *o = rgba + (size_t)i * 4;
		int ah = s[1], sa = s[3], ao = ah + sa * (255 - ah) / 255, mi = m ? m[i] : s[2];

		for (k = 0; k < 3; k++) {
			int wash = (255 * (255 - mi) + c[k] * mi) / 255;
			int col = s[0] * wash / 255;

			o[k] = (uint8_t)(ao ? col * ah / ao : 0);
		}
		o[3] = (uint8_t)ao;
	}
}

void pa_compose(const PaPose *pose, int r, int g, int b, uint8_t *rgba)
{
	compose(pose, NULL, r, g, b, rgba);
}

int pa_menu_digit(const PaArt *art, const char *label)
{
	int n;

	if (!art || !label || label[0] < '1' || label[0] > '0' + PA_MENU_DIGITS || label[1]) {
		return 0;
	}
	n = label[0] - '0';
	return art->digit[n - 1] ? n : 0;
}

void pa_hand(const PaArt *art, const PaFont *font, int pose, const char *label, int r, int g, int b, uint8_t *rgba)
{
	const PaPose *p = &art->pose[pose];
	const int n = pa_menu_digit(art, label);

	if (n) {
		compose(p, art->digit[n - 1], r, g, b, rgba);	/* the digit planes are a menu canvas, as every menu pose */
		return;
	}
	compose(p, NULL, r, g, b, rgba);
	if (font && label && label[0]) {
		pa_label(font, p, label, r, g, b, rgba);
	}
}

void pa_to_gx(const uint8_t *rgba, int w, int h, uint8_t *out)
{
	int bx, by, x, y;

	for (by = 0; by < h; by += 4) {
		for (bx = 0; bx < w; bx += 4) {
			for (y = 0; y < 4; y++) {
				for (x = 0; x < 4; x++) {
					const uint8_t *s = rgba + ((size_t)(by + y) * w + bx + x) * 4;
					int k = y * 4 + x;

					out[k * 2] = s[3];
					out[k * 2 + 1] = s[0];
					out[32 + k * 2] = s[1];
					out[32 + k * 2 + 1] = s[2];
				}
			}
			out += 64;
		}
	}
}

/* ---- which hand, and where it hangs ---------------------------------------------------------- */

int pa_pose_for(int a_held, int b_held)
{
	return a_held && b_held ? PA_GRAB : PA_POINT;
}

void pa_anchor(const PaArt *art, int *hx, int *hy)
{
	*hx = art->pose[PA_POINT].hx;
	*hy = art->pose[PA_POINT].hy;
}
