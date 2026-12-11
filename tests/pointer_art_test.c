/* pointer_art_test.c - host test for src/ui/libgui/PointerArt.c.
 *
 *   cc -std=c11 -Wall -Wextra -O2 -I src/ui/libgui -o t tests/pointer_art_test.c \
 *      src/ui/libgui/PointerArt.c && ./t
 *
 * It decodes the built-in hands (src/ui/libgui/resources/Hand.bin) and, when the Wii Menu's
 * cursor.ash is on this PC, those too. That file is Nintendo's: it is read from
 * $GAME_LIBRARY/wii_menu_cursors/ (or $WS_CURSOR_ASH) and never copied into the repository; the
 * Menu half SKIPs when it is absent. Contact sheets (3 poses x 8 seat colors + the gray of no
 * seat, with their labels) go to .runs/pointers/ (gitignored) as PNG. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "PointerArt.h"
#include "../src/ui/libgui/FocusMarks.h"

static int failures;

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static uint8_t *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	uint8_t *b;
	long len;

	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	b = (uint8_t *)malloc((size_t)len);
	if (b && fread(b, 1, (size_t)len, f) != (size_t)len) { free(b); b = NULL; }
	fclose(f);
	*n = (size_t)len;
	return b;
}

/* ---- a small PNG writer (stored deflate blocks) ---- */
static uint32_t crc_table[256];
static void crc_init(void)
{
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t c = i;
		for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
		crc_table[i] = c;
	}
}
static uint32_t crc(uint32_t c, const uint8_t *p, size_t n)
{
	c = ~c;
	while (n--) c = crc_table[(c ^ *p++) & 255] ^ (c >> 8);
	return ~c;
}
static void put32(FILE *f, uint32_t v) { fputc(v >> 24, f); fputc(v >> 16, f); fputc(v >> 8, f); fputc(v, f); }
static void chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n)
{
	uint32_t c = crc(0, (const uint8_t *)type, 4);
	put32(f, n);
	fwrite(type, 1, 4, f);
	if (n) fwrite(d, 1, n, f);
	put32(f, crc(c, d, n));
}
static void write_png(const char *path, const uint8_t *rgb, int w, int h)
{
	FILE *f = fopen(path, "wb");
	size_t row = (size_t)w * 3 + 1, raw = row * h, at = 0;
	uint8_t *z, *flat, ihdr[13] = { 0 };
	uint32_t a = 1, b = 0;

	if (!f) { printf("cannot write %s\n", path); return; }
	flat = (uint8_t *)malloc(raw);
	z = (uint8_t *)malloc(raw + raw / 65535 * 5 + 64);
	for (int y = 0; y < h; y++) {
		flat[y * row] = 0;
		memcpy(flat + y * row + 1, rgb + (size_t)y * w * 3, (size_t)w * 3);
	}
	for (size_t i = 0; i < raw; i++) { a = (a + flat[i]) % 65521; b = (b + a) % 65521; }
	z[at++] = 0x78; z[at++] = 1;
	for (size_t p = 0; p < raw || !p; ) {
		size_t n = raw - p > 65535 ? 65535 : raw - p;
		z[at++] = p + n >= raw;
		z[at++] = n & 255; z[at++] = n >> 8; z[at++] = ~n & 255; z[at++] = (~n >> 8) & 255;
		memcpy(z + at, flat + p, n);
		at += n; p += n;
		if (!n) break;
	}
	z[at++] = b >> 8; z[at++] = b; z[at++] = a >> 8; z[at++] = a;
	ihdr[0] = w >> 24; ihdr[1] = w >> 16; ihdr[2] = w >> 8; ihdr[3] = w;
	ihdr[4] = h >> 24; ihdr[5] = h >> 16; ihdr[6] = h >> 8; ihdr[7] = h;
	ihdr[8] = 8; ihdr[9] = 2;
	fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
	chunk(f, "IHDR", ihdr, 13);
	chunk(f, "IDAT", z, (uint32_t)at);
	chunk(f, "IEND", NULL, 0);
	fclose(f);
	free(flat); free(z);
}

/* ---- the sheet ---- */
static PaFont font;

static void px(uint8_t *img, int W, int x, int y, int r, int g, int b)
{
	uint8_t *p = img + ((size_t)y * W + x) * 3;
	p[0] = (uint8_t)r; p[1] = (uint8_t)g; p[2] = (uint8_t)b;
}

static void label_of(int player, char label[4])
{
	if (player) mark_label(label, (player - 1) / 4, (player - 1) % 4, 1);
	else { label[0] = '-'; label[1] = 0; }
}

static void sheet(const PaArt *art, const char *path, int bg, const char *parts)
{
	const int S = 2, CW = (int)(art->pose[0].w * art->scale * S) + 12, CH = (int)(art->pose[0].h * art->scale * S) + 8,
		  W = CW * PA_POSES, H = CH * 9;
	uint8_t *img = (uint8_t *)malloc((size_t)W * H * 3);

	for (int i = 0; i < W * H; i++) { img[i * 3] = img[i * 3 + 1] = img[i * 3 + 2] = (uint8_t)bg; }
	for (int row = 0; row < 9; row++) {
		const MarkColor *mc = &markColors[row];
		char label[4];

		label_of(row, label);
		for (int pose = 0; pose < PA_POSES; pose++) {
			const PaPose *p = &art->pose[pose];
			uint8_t *rgba = (uint8_t *)malloc((size_t)p->w * p->h * 4);
			int ox = pose * CW + 4, oy = row * CH + 2;

			pa_compose(p, mc->r, mc->g, mc->b, rgba);
			pa_label(&font, p, label, mc->r, mc->g, mc->b, rgba);
			if (parts && row >= 1 && row <= 8) {	/* 1:1 canvases on the Menu's gray, for the comparison sheet */
				char name[256];
				uint8_t *flat = (uint8_t *)malloc((size_t)p->w * p->h * 3);
				for (int i = 0; i < p->w * p->h; i++)
					for (int k = 0; k < 3; k++)
						flat[i * 3 + k] = (uint8_t)((rgba[i * 4 + k] * rgba[i * 4 + 3] + 128 * (255 - rgba[i * 4 + 3])) / 255);
				snprintf(name, sizeof name, "%s/ours_p%d_%d.png", parts, row, pose);
				write_png(name, flat, p->w, p->h);
				if (row <= 4) {	/* the plain digit a seat has without a multitap */
					uint8_t *plain = (uint8_t *)malloc((size_t)p->w * p->h * 4);
					char digit[2] = { (char)('0' + row), 0 };
					pa_compose(p, mc->r, mc->g, mc->b, plain);
					pa_label(&font, p, digit, mc->r, mc->g, mc->b, plain);
					for (int i = 0; i < p->w * p->h; i++)
						for (int k = 0; k < 3; k++)
							flat[i * 3 + k] = (uint8_t)((plain[i * 4 + k] * plain[i * 4 + 3] + 128 * (255 - plain[i * 4 + 3])) / 255);
					snprintf(name, sizeof name, "%s/ours_d%d_%d.png", parts, row, pose);
					write_png(name, flat, p->w, p->h);
					free(plain);
				}
				free(flat);
			}
			for (int y = 0; y < (int)(p->h * art->scale * S); y++) {
				for (int x = 0; x < (int)(p->w * art->scale * S); x++) {
					int sx = (int)(x / (art->scale * S)), sy = (int)(y / (art->scale * S));
					const uint8_t *s = rgba + ((size_t)sy * p->w + sx) * 4;
					int dx = ox + x, dy = oy + y;
					if (sx >= p->w || sy >= p->h || dx >= (pose + 1) * CW || dy >= (row + 1) * CH) continue;
					uint8_t *d = img + ((size_t)dy * W + dx) * 3;
					for (int k = 0; k < 3; k++) d[k] = (uint8_t)((s[k] * s[3] + d[k] * (255 - s[3])) / 255);
				}
			}
			{	/* a hotspot cross */
				int hx = ox + (int)(p->hx * art->scale * S), hy = oy + (int)(p->hy * art->scale * S);
				for (int k = -3; k <= 3; k++) {
					if (hx + k >= pose * CW) px(img, W, hx + k, hy, 255, 255, 0);
					px(img, W, hx, hy + k, 255, 255, 0);
				}
			}
			free(rgba);
		}
	}
	write_png(path, img, W, H);
	free(img);
	printf("wrote %s\n", path);
}

/* The seats a pointer can show: label and player color. No multitap: "1", "2"; a multitap on port 1: "1A".."1D" and
 * port 2 is player 5; two multitaps: "2A".."2D" too; "W2": a remote with no seat (gray, its own id, Q22); "-" the
 * old gray label. */
static const struct { const char *label; int player; } seat_list[] = {
	{ "1", 1 }, { "2", 2 }, { "1A", 1 }, { "1B", 2 }, { "1C", 3 }, { "1D", 4 },
	{ "2", 5 }, { "2A", 5 }, { "2B", 6 }, { "2C", 7 }, { "2D", 8 }, { "-", 0 }, { "W2", 0 } };
#define SEATS (int)(sizeof seat_list / sizeof seat_list[0])

/* Pixels of a hand within reach of its seat color and not near the gray of the hand: the number on its back */
static int ink_pixels(const uint8_t *rgba, int n, const MarkColor *mc)
{
	int count = 0;
	for (int i = 0; i < n; i++) {
		const uint8_t *o = rgba + (size_t)i * 4;
		int d = abs(o[0] - mc->r) + abs(o[1] - mc->g) + abs(o[2] - mc->b);
		int gray = abs(o[0] - o[1]) + abs(o[1] - o[2]) < 12;
		if (o[3] > 200 && d < 60 && !gray) count++;
	}
	return count;
}

/* The seat number (pa_hand): every seat's number is on the pointing hand and on the fist; the Menu's art uses its own
 * numbers for "1" and "2", our glyphs for "1A".."2D" and "-"; the built-in art always our glyphs. Each seat's point and
 * fist go to dir as PNGs (2x, on the Menu's gray), and one sheet of them all. */
static void check_seats(const PaArt *art, const char *dir, const char *tag)
{
	static const int poses[2] = { PA_POINT, PA_GRAB };
	const int S = 2, CW = (int)(art->pose[0].w * art->scale * S) + 8, CH = (int)(art->pose[0].h * art->scale * S) + 8;
	const int W = CW * SEATS, H = CH * 2;
	uint8_t *sheetpx = (uint8_t *)malloc((size_t)W * H * 3);
	char path[512];

	CHECK(pa_menu_digit(art, "1") == (art->menu ? 1 : 0));
	CHECK(pa_menu_digit(art, "2") == (art->menu ? 2 : 0));
	CHECK(pa_menu_digit(art, "1A") == 0 && pa_menu_digit(art, "-") == 0 && pa_menu_digit(art, "") == 0);
	CHECK(pa_menu_digit(art, "0") == 0 && pa_menu_digit(art, "5") == 0 && pa_menu_digit(art, NULL) == 0);
	for (int i = 0; i < W * H * 3; i++) sheetpx[i] = 128;
	for (int s = 0; s < SEATS; s++) {
		const MarkColor *mc = &markColors[seat_list[s].player];
		for (int k = 0; k < 2; k++) {
			const PaPose *p = &art->pose[poses[k]];
			const int n = p->w * p->h;
			uint8_t *bare = (uint8_t *)malloc((size_t)n * 4), *hand = (uint8_t *)malloc((size_t)n * 4);
			uint8_t *flat = (uint8_t *)malloc((size_t)n * 3);

			pa_compose(p, mc->r, mc->g, mc->b, bare);
			pa_hand(art, &font, poses[k], seat_list[s].label, mc->r, mc->g, mc->b, hand);
			if (seat_list[s].player) {	/* the number shows: more of the seat color than the bare hand has */
				const int more = ink_pixels(hand, n, mc) - ink_pixels(bare, n, mc);
				if (more < 12) printf("  seat %s pose %d: only %d more pixels of its color\n", seat_list[s].label, poses[k], more);
				CHECK(more >= 12);
			} else
				CHECK(memcmp(bare, hand, (size_t)n * 4) != 0);	/* "-" on the gray hand */
			{	/* the label never moves the hand: coverage is the same as the bare one's */
				int same = 1;
				for (int i = 0; i < n; i++) same &= bare[i * 4 + 3] == hand[i * 4 + 3];
				CHECK(same);
			}
			pa_hand(art, NULL, poses[k], "1A", mc->r, mc->g, mc->b, hand);	/* no font: no label, no crash */
			CHECK(memcmp(bare, hand, (size_t)n * 4) == 0);
			pa_hand(art, &font, poses[k], seat_list[s].label, mc->r, mc->g, mc->b, hand);
			for (int i = 0; i < n; i++)
				for (int c = 0; c < 3; c++)
					flat[i * 3 + c] = (uint8_t)((hand[i * 4 + c] * hand[i * 4 + 3] + 128 * (255 - hand[i * 4 + 3])) / 255);
			if (dir) {
				uint8_t *big = (uint8_t *)malloc((size_t)n * 3 * S * S);
				for (int y = 0; y < p->h * S; y++)
					for (int x = 0; x < p->w * S; x++)
						memcpy(big + ((size_t)y * p->w * S + x) * 3, flat + ((size_t)(y / S) * p->w + x / S) * 3, 3);
				snprintf(path, sizeof path, "%s/%s_seat%s_p%d_%s.png", dir, tag, seat_list[s].label[0] == '-' ? "none" : seat_list[s].label,
				         seat_list[s].player, k ? "fist" : "point");
				write_png(path, big, p->w * S, p->h * S);
				free(big);
			}
			for (int y = 0; y < (int)(p->h * art->scale * S); y++)
				for (int x = 0; x < (int)(p->w * art->scale * S); x++) {
					int sx = (int)(x / (art->scale * S)), sy = (int)(y / (art->scale * S));
					if (sx >= p->w || sy >= p->h || x + 4 >= CW || y + 4 >= CH) continue;
					memcpy(sheetpx + ((size_t)(k * CH + 4 + y) * W + s * CW + 4 + x) * 3, flat + ((size_t)sy * p->w + sx) * 3, 3);
				}
			free(bare); free(hand); free(flat);
		}
	}
	if (dir) {
		snprintf(path, sizeof path, "%s/%s_seats.png", dir, tag);
		write_png(path, sheetpx, W, H);
		printf("wrote %s (and a PNG per seat and pose)\n", path);
	}
	free(sheetpx);
}

static void check_art(const PaArt *art, int menu)
{
	CHECK(art->menu == menu);
	CHECK(art->scale > 0.5f && art->scale < 1.5f);
	/* the hand: the finger always, the fist only while it carries something taken with A+B (mark_hand_fist), never
	 * the open hand */
	CHECK(pa_pose_for(0) == PA_POINT && pa_pose_for(1) == PA_GRAB);
	CHECK(pa_pose_for(0) != PA_OPEN && pa_pose_for(1) != PA_OPEN);
	/* one hotspot for every pose: the fingertip's, so the pointer does not move on a click */
	{
		int hx = -1, hy = -1;
		pa_anchor(art, &hx, &hy);
		CHECK(hx == art->pose[PA_POINT].hx && hy == art->pose[PA_POINT].hy);
		CHECK(hx > 0 && hx < art->pose[PA_GRAB].w && hy > 0 && hy < art->pose[PA_GRAB].h);
	}
	for (int i = 0; i < PA_POSES; i++) {
		const PaPose *p = &art->pose[i];
		int opaque = 0;
		CHECK(p->px && p->w >= 4 && p->h >= 4 && !((p->w | p->h) & 3));
		CHECK(p->hx > 0 && p->hx < p->w && p->hy > 0 && p->hy < p->h);
		/* the drawn hand is about 48 menu pixels tall */
		int top = p->h, bot = 0;
		for (int y = 0; y < p->h; y++)
			for (int x = 0; x < p->w; x++)
				if (p->px[((size_t)y * p->w + x) * 4 + 1] > 40) { opaque++; if (y < top) top = y; if (y > bot) bot = y; }
		CHECK(opaque > 200);
		float tall = (bot - top + 1) * art->scale;
		printf("  pose %d: %dx%d hot (%d,%d) hand %.0f px tall on the menu\n", i, p->w, p->h, p->hx, p->hy, tall);
		CHECK(i != PA_POINT || (tall > 46 && tall < 58));
		/* a GX layout round trip of the white-on-nothing corner */
		uint8_t *rgba = (uint8_t *)malloc((size_t)p->w * p->h * 4), *gx = (uint8_t *)malloc((size_t)p->w * p->h * 4);
		pa_compose(p, 255, 0, 0, rgba);
		pa_to_gx(rgba, p->w, p->h, gx);
		CHECK(gx[0] == rgba[3] && gx[1] == rgba[0] && gx[32] == rgba[1] && gx[33] == rgba[2]);
		free(rgba); free(gx);
	}
}

static void robust(const uint8_t *ash, size_t n)
{
	/* a damaged file is a fallback, never a crash */
	char why[80];
	PaArt art;

	for (size_t cut = 0; cut < n; cut += n / 37 + 1) {
		int rc = pa_load_menu(&art, ash, cut, why, sizeof why);
		if (rc == 0) pa_free(&art); else CHECK(why[0]);
	}
	uint8_t *copy = (uint8_t *)malloc(n);
	unsigned seed = 7;
	for (int t = 0; t < 400; t++) {
		memcpy(copy, ash, n);
		for (int k = 0; k < 3; k++) { seed = seed * 1103515245u + 12345u; copy[(seed >> 8) % n] ^= (uint8_t)(1u << (seed % 8)); }
		if (pa_load_menu(&art, copy, n, why, sizeof why) == 0) pa_free(&art);
	}
	free(copy);
	CHECK(pa_load_menu(&art, (const uint8_t *)"ASH0", 4, why, sizeof why) != 0);
	CHECK(pa_load_menu(&art, (const uint8_t *)"", 0, NULL, 0) != 0);
}

int main(void)
{
	size_t n = 0;
	char why[80];
	PaArt art;
	const char *env = getenv("WS_CURSOR_ASH");
	const char *shots = getenv("WS_POINTER_SHOTS") ? getenv("WS_POINTER_SHOTS") : ".runs/pointers/seats";
	uint8_t *blob = slurp("src/ui/libgui/resources/Hand.bin", &n);
	uint8_t *ash;
	size_t an = 0;

	setvbuf(stdout, NULL, _IONBF, 0);
	crc_init();
	/* where the art is looked for: HBC 1.16.2's folder first, the old one as the fallback */
	{
		static const char *const paths[PA_MENU_NPATHS] = PA_MENU_PATHS;
		CHECK(!strcmp(paths[0], "sd:/wiimenu/pointer/cursor.ash"));
		CHECK(!strcmp(paths[PA_MENU_NPATHS - 1], "sd:/mii/cursor.ash"));
	}
	{
		size_t fn = 0;
		uint8_t *fb = slurp("src/ui/libgui/resources/SeatFont.bin", &fn);
		CHECK(fb && pa_font_load(&font, fb, fn, why, sizeof why) == 0);
		free(fb);
		CHECK(pa_font_load(&font, (const uint8_t *)"SGL0", 4, why, sizeof why) != 0);
		fb = slurp("src/ui/libgui/resources/SeatFont.bin", &fn);
		CHECK(fb && pa_font_load(&font, fb, fn, why, sizeof why) == 0);
		free(fb);
		/* every character a seat label holds (FocusMarks.h mark_label, mark_coop_label, pad_menu_seat's "-") has a
		 * glyph: pa_label skips a missing one, so a Co-Op "P2" read as port 2's "2" */
		for (const char *c = "12345678ABCD-P"; *c; c++) {
			int k = 0;
			while (k < font.n && font.g[k].ch != (uint8_t)*c) k++;
			CHECK(k < font.n);
		}
		/* and every id of a controller with no seat (mark_source_label, Q22: "GC3", "W2", "WU1", "U4", "GP") */
		for (int s = 0; s < 17; s++) {
			char id[4];
			mark_source_label(id, s);
			for (const char *c = id; *c; c++) {
				int k = 0;
				while (k < font.n && font.g[k].ch != (uint8_t)*c) k++;
				CHECK(k < font.n);
			}
		}
		CHECK(font.n <= PA_FONT_MAX);
	}
	if (!blob) blob = slurp("../src/ui/libgui/resources/Hand.bin", &n);
	CHECK(blob != NULL);
	if (blob) {
		printf("built-in hands:\n");
		CHECK(pa_load_builtin(&art, blob, n, why, sizeof why) == 0);
		check_art(&art, 0);
		check_seats(&art, shots, "builtin");
		sheet(&art, ".runs/pointers/fallback_sheet.png", 90, NULL);
		pa_free(&art);
		CHECK(pa_load_builtin(&art, blob, n / 2, why, sizeof why) != 0);
		CHECK(pa_load_builtin(&art, blob, 7, why, sizeof why) != 0);
		/* the first pose's hotspot (offset 4 of its header), label height (12) or label width (14)
		 * out of range: refused, not drawn with */
		for (int k = 0; k < 3; k++) {
			static const size_t field[3] = { 4, 12, 14 };
			uint8_t *bad = (uint8_t *)malloc(n);

			memcpy(bad, blob, n);
			bad[8 + field[k]] = k ? 0 : 0xff;
			bad[8 + field[k] + 1] = k ? 0 : 0xff;
			CHECK(pa_load_builtin(&art, bad, n, why, sizeof why) != 0);
			free(bad);
		}
		free(blob);
	}

	ash = env ? slurp(env, &an) : NULL;
	if (!env && getenv("GAME_LIBRARY") && *getenv("GAME_LIBRARY")) {
		static const char *const sub[2] = { "raw", "extracted" };
		for (int k = 0; k < 2 && !ash; k++) {
			char p[1024];
			snprintf(p, sizeof p, "%s/wii_menu_cursors/%s/cursor.ash", getenv("GAME_LIBRARY"), sub[k]);
			ash = slurp(p, &an);
		}
	}
	if (!ash) {
		printf("SKIP pointer_art's Wii Menu half: no %s (set WS_CURSOR_ASH)\n",
		       env ? env : "$GAME_LIBRARY/wii_menu_cursors/{raw,extracted}/cursor.ash");
	} else {
		printf("Wii Menu hands (%zu bytes):\n", an);
		CHECK(pa_load_menu(&art, ash, an, why, sizeof why) == 0);
		if (!failures) {
			check_art(&art, 1);
			for (int k = 0; k < PA_MENU_DIGITS; k++)
				CHECK(art.digit[k] != NULL);	/* the Menu's numbers 1..4 (defcursor_final_p1..p4) */
			check_seats(&art, shots, "menu");
			sheet(&art, ".runs/pointers/menu_sheet.png", 90, ".runs/pointers/parts");
			pa_free(&art);
			for (int k = 0; k < PA_MENU_DIGITS; k++)
				CHECK(art.digit[k] == NULL);
		}
		robust(ash, an);
		free(ash);
	}
	printf(failures ? "pointer_art_test: %d FAILED\n" : "pointer_art_test: ok\n", failures);
	return failures ? 1 : 0;
}
