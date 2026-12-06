/* Host test of src/ui/libgui/text_fit.c, the menu's one text cut / fit / wrap, with the real menu font's widths.
 *
 * 1. ASCII: every function gives what the copy it replaced gave (the old copies are below, as they were): the menu
 *    engine's cutText and cutTextLeft, the achievements page's clip and wrap, the achievement cards' fit and the
 *    message box's wrapInto, over thousands of generated texts, scales and widths.
 * 2. UTF-8: cuts and lines are whole characters, prefixes (or tails) of the text, and fit their width.
 * 3. Exact fit, empty strings, small buffers.
 *
 *     text_fit_test FONT.dat     exit status = failed checks */
#include "../src/ui/libgui/text_fit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; if (failed < 30) printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
#define CHECKS(c, a, b) do { checks++; if (!(c)) { failed++; if (failed < 30) printf("FAIL line %d: %s\n  got  [%s]\n  want [%s]\n", __LINE__, #c, a, b); } } while (0)

/* ---- the font: release/sd/wiistation/fonts/En.dat, measured as IplFont::getStringWidth does ---- */

static unsigned char glyphWidth[256];

static int load_font(const char *path)
{
	const size_t REC = 1152 + 4;
	unsigned char *buf;
	long len;
	int have[256] = {0};
	size_t i;
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
	buf = (unsigned char *)malloc(len > 0 ? (size_t)len : 1);
	if (!buf || fread(buf, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(buf); return 0; }
	fclose(f);
	for (i = 0; i + REC <= (size_t)len; i += REC) {
		unsigned code = ((unsigned)buf[i] << 8) | buf[i + 1];
		if (code < 256) { glyphWidth[code] = buf[i + 3]; have[code] = 1; }
	}
	free(buf);
	for (i = 0; i < 256; i++)
		if (!have[i]) glyphWidth[i] = have[' '] ? glyphWidth[' '] : 0;
	return have[' '];
}

/* sum of (advance + 1) per character (UTF-8 decoded; beyond the font: the blank), plus 5, times the scale. Like
 * IplFont, an empty string is 5 x scale wide: the old copies that called it directly saw that. */
static int raw_width(const char *s, float scale)
{
	const unsigned char *p = (const unsigned char *)s;
	int sum = 0;
	while (*p) {
		unsigned cp = *p++;
		if (cp >= 0xC0) {
			int more = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : 1;
			cp &= 0x3F >> more;
			while (more-- && (*p & 0xC0) == 0x80) cp = (cp << 6) | (*p++ & 0x3F);
		}
		sum += (cp < 256 ? glyphWidth[cp] : glyphWidth[' ']) + 1;
	}
	return (int)((sum + 5) * scale);
}
static int font_width(const char *s, float scale, void *ctx) { (void)ctx; return raw_width(s, scale); }
static const tf_font FONT = { font_width, NULL };
static int measure(const char *s, float scale) { return s && *s ? raw_width(s, scale) : 0; }   /* the engine's */
static int cont(char c) { return ((unsigned char)c & 0xC0) == 0x80; }

/* ---- the old copies, as they were before text_fit.c ---- */

/* src/ui/utf8_cut.h utf8_drop_last: ends s before its last character, returns the new length */
static size_t utf8_drop_last(char *s, size_t len)
{
	if (len == 0) return 0;
	do len--; while (len > 0 && cont(s[len]));
	s[len] = '\0';
	return len;
}

/* MenuEngine.cpp cutText */
static const char *old_cutText(const char *text, float scale, int room, char *buf, int bufSize)
{
	int lo = 0, hi, len;
	char probe[128];
	if (measure(text, scale) <= room) return text;
	len = (int)strlen(text);
	hi = len < bufSize - 4 ? len : bufSize - 4;
	while (lo < hi) {
		const int mid = (lo + hi + 1) / 2;
		int n = mid;
		while (n > 0 && cont(text[n])) n--;
		memcpy(probe, text, n);
		strcpy(probe + n, "...");
		if (measure(probe, scale) <= room) lo = mid; else hi = mid - 1;
	}
	while (lo > 0 && cont(text[lo])) lo--;
	memcpy(buf, text, lo);
	strcpy(buf + lo, "...");
	return buf;
}

/* MenuEngine.cpp cutTextLeft */
static void old_cutTextLeft(const char *text, float scale, int room, char *out, int size)
{
	int lo = 1, hi = (int)strlen(text);
	snprintf(out, size, "%s", text);
	if (hi == 0 || measure(out, scale) <= room) return;
	while (lo < hi && cont(text[lo])) lo++;
	while (lo < hi) {
		int mid = (lo + hi) / 2;
		while (mid > lo && cont(text[mid])) mid--;
		snprintf(out, size, "...%s", text + mid);
		if (measure(out, scale) <= room) hi = mid;
		else { lo = mid + 1; while (lo < hi && cont(text[lo])) lo++; }
	}
	snprintf(out, size, "...%s", text + lo);
}

/* AchievementsFrame.cpp clip (glue::width is IplFont's) */
static void old_clip(char *s, float scale, int maxw, int always)
{
	size_t n;
	if (!always && raw_width(s, scale) <= maxw) return;
	n = strlen(s);
	while (n > 0 && raw_width(s, scale) + raw_width("...", scale) > maxw)
		n = utf8_drop_last(s, n);
	strcat(s, "...");
}

/* ach_toast.c fit */
static void old_fit(char *s, size_t size, float scale, int width)
{
	char cut[128];
	size_t len;
	if (measure(s, scale) <= width) return;
	snprintf(cut, sizeof cut, "%s", s);
	len = strlen(cut);
	while (len > 0) {
		len = utf8_drop_last(cut, len);
		while (len > 0 && cut[len - 1] == ' ') cut[--len] = 0;
		snprintf(s, size, "%s...", cut);
		if (measure(s, scale) <= width) return;
	}
}

/* AchievementsFrame.cpp wrap */
typedef char Line[100];
static int old_wrap(const char *s, float scale, int maxw, Line *lines, int maxLines)
{
	int n = 0, i;
	const char *p = s;
	while (*p == ' ') p++;
	while (*p && n < maxLines) {
		char cur[96] = "";
		while (*p) {
			const char *e = p;
			char test[200];
			while (*e && *e != ' ') e++;
			snprintf(test, sizeof test, "%s%s%.*s", cur, cur[0] ? " " : "", (int)(e - p), p);
			if (cur[0] && raw_width(test, scale) > maxw) break;
			snprintf(cur, sizeof cur, "%s", test);
			for (p = e; *p == ' '; ) p++;
		}
		snprintf(lines[n++], sizeof(Line), "%s", cur);
	}
	if (*p && n > 0) {
		char last[sizeof(Line) + 4];
		snprintf(last, sizeof last, "%s", lines[n - 1]);
		old_clip(last, scale, maxw, 1);
		snprintf(lines[n - 1], sizeof(Line), "%s", last);
	}
	for (i = 0; i < n; i++) old_clip(lines[i], scale, maxw, 0);
	return n;
}

/* MessageBox.cpp wrapInto */
static void old_wrapInto(const char *src, char *out, int cap, int maxW, float scale)
{
	char tmp[512];
	int o = 0;
	const char *p = src;
	while (1) {
		const char *e = strchr(p, '\n');
		int len = e ? (int)(e - p) : (int)strlen(p);
		while (len > 0) {
			int n = 0, sp = -1, sl = -1, i;
			memcpy(tmp, p, len); tmp[len] = '\0';
			if (raw_width(tmp, scale) <= maxW) n = len;
			else {
				for (i = 1; i <= len; i++) {
					tmp[i] = '\0';
					if ((p[i] & 0xC0) == 0x80) { tmp[i] = p[i]; continue; }
					if (raw_width(tmp, scale) > maxW) break;
					n = i;
					tmp[i] = p[i];
				}
				if (n < 1) n = 1;
				for (i = 0; i < n; i++) { if (p[i] == ' ') sp = i; if (p[i] == '/') sl = i + 1; }
				if (p[n] == ' ') sp = n;
				if (sp > 0) n = sp; else if (sl > 0) n = sl;
			}
			if (o + n + 2 >= cap) { n = 0; len = 0; break; }
			memcpy(out + o, p, n); o += n;
			p += n; len -= n;
			if (len > 0) { out[o++] = '\n'; if (*p == ' ') { p++; len--; } }
		}
		if (!e || o + 2 >= cap) break;
		out[o++] = '\n';
		p = e + 1;
	}
	out[o] = '\0';
}

/* ---- generated texts ---- */

static unsigned rng = 12345;
static unsigned rnd(unsigned n) { rng = rng * 1103515245u + 12345u; return (rng >> 16) % n; }

static const char *const WORDS[] = { "a", "I", "of", "the", "Spyro", "Crash", "Bandicoot", "Final", "Fantasy", "VII",
	"sd:/wiistation/isos/", "Disc", "1", "WWWWWWWW", "iiiiiiii", "Collect", "all", "100", "gems", "in", "Artisans",
	"Home", "(USA)", "[SLUS-00594]", "-", "...", "Metal", "Gear", "Solid", "path/to/a/folder", "x", "mmmmmmmmmmmmmmmm" };

static void gen_ascii(char *out, size_t size, int maxWords)
{
	int n = (int)rnd(maxWords + 1), i;
	size_t o = 0;
	out[0] = '\0';
	if (rnd(8) == 0) out[o++] = ' ';
	for (i = 0; i < n; i++) {
		const char *w = WORDS[rnd(sizeof WORDS / sizeof WORDS[0])];
		size_t wl = strlen(w);
		int sep = i == 0 ? 0 : rnd(10) == 0 ? 2 : rnd(25) == 0 ? -1 : 1;	/* -1: a newline */
		if (o + wl + 3 >= size) break;
		if (sep == -1) out[o++] = '\n';
		while (sep-- > 0) out[o++] = ' ';
		memcpy(out + o, w, wl);
		o += wl;
	}
	if (rnd(10) == 0 && o + 2 < size) out[o++] = ' ';
	out[o] = '\0';
}

static const float SCALES[] = { 0.42f, 0.5f, 0.6f, 0.7f, 0.75f, 0.8f, 0.9f, 1.0f, 1.35f };
static const int ROOMS[] = { 0, 5, 12, 30, 50, 90, 150, 250, 300, 408, 500, 600 };
#define NS (int)(sizeof SCALES / sizeof SCALES[0])
#define NR (int)(sizeof ROOMS / sizeof ROOMS[0])

static int no_newline(const char *s) { return strchr(s, '\n') == NULL; }

static void ascii_same(void)
{
	int t, si, ri;
	for (t = 0; t < 600; t++) {
		char s[120];
		gen_ascii(s, sizeof s, 14);
		for (si = 0; si < NS; si++)
			for (ri = 0; ri < NR; ri++) {
				const float sc = SCALES[si];
				const int room = ROOMS[ri];
				char a[128], b[128];
				const char *ra, *rb;
				/* the engine's cut (bufSize 128, as the explorer list and the facts box give) */
				ra = old_cutText(s, sc, room, a, sizeof a);
				rb = tf_fit(&FONT, s, sc, room, 0, b, sizeof b);
				CHECKS(strcmp(ra, rb) == 0, rb, ra);
				/* the engine's left cut */
				old_cutTextLeft(s, sc, room, a, sizeof a);
				tf_fit_left(&FONT, s, sc, room, b, sizeof b);
				CHECKS(strcmp(a, b) == 0, b, a);
				/* the achievements page's clip, both modes. Its width of "" was IplFont's 5 x scale, so an empty
				 * text in a room narrower than that became "...": no place on the page is that narrow. */
				if (no_newline(s) && (s[0] || room >= 12)) {
					int always;
					for (always = 0; always < 2; always++) {
						snprintf(a, sizeof a, "%s", s);
						snprintf(b, sizeof b, "%s", s);
						old_clip(a, sc, room, always);
						tf_fit(&FONT, b, sc, room, TF_DOTS_APART | (always ? TF_ALWAYS : 0), b, sizeof b);
						CHECKS(strcmp(a, b) == 0, b, a);
					}
				}
				/* the cards' fit */
				snprintf(a, sizeof a, "%s", s);
				snprintf(b, sizeof b, "%s", s);
				old_fit(a, sizeof a, sc, room);
				tf_fit(&FONT, b, sc, room, TF_TRIM, b, sizeof b);
				CHECKS(strcmp(a, b) == 0, b, a);
			}
	}
}

static void ascii_wrap_same(void)
{
	int t, si, ri, i;
	for (t = 0; t < 500; t++) {
		char s[200];
		gen_ascii(s, sizeof s, 30);
		for (si = 0; si < NS; si++)
			for (ri = 0; ri < NR; ri++) {
				const float sc = SCALES[si];
				const int room = ROOMS[ri];
				if (no_newline(s)) {	/* achievement descriptions: words only, 1 to 5 lines */
					int maxLines = 1 + (int)rnd(5), na, nb;
					Line la[5], lb[5];
					int full = 0;
					na = old_wrap(s, sc, room, la, maxLines);
					nb = tf_wrap_lines(&FONT, s, sc, room, TF_WORDS | TF_DOTS_APART, &lb[0][0], sizeof(Line), maxLines);
					/* the old wrap built a line in 96 bytes and dropped what did not go in (inside a character
					 * too); a Line holds 99 now, so lines that long are not compared (the page's 398 px at 0.5
					 * hold about 72 characters of real text) */
					for (i = 0; i < na; i++)
						full |= strlen(la[i]) >= 94;
					if (full)
						continue;
					CHECK(na == nb);
					for (i = 0; i < na && i < nb; i++)
						CHECKS(strcmp(la[i], lb[i]) == 0, lb[i], la[i]);
				}
				if (room >= 30) {	/* messages: the box is 500 wide; texts well inside the 512 bytes */
					char a[512], b[512];
					old_wrapInto(s, a, sizeof a, room, sc);
					tf_wrap_text(&FONT, s, sc, room, b, sizeof b);
					CHECKS(strcmp(a, b) == 0, b, a);
				}
			}
	}
}

/* ---- UTF-8 ---- */

static int valid_utf8(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;
	while (*p) {
		int more = *p < 0x80 ? 0 : (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : (*p & 0xF8) == 0xF0 ? 3 : -1;
		if (more < 0) return 0;
		p++;
		while (more--) { if ((*p & 0xC0) != 0x80) return 0; p++; }
	}
	return 1;
}

static const char *const UTF8_TEXTS[] = {
	"Pok\xC3\xA9mon Stadium: \xC3\xA9\xC3\xA8\xC3\xAA\xC3\xAB \xC3\xA0 la fa\xC3\xA7on",
	"\xE3\x83\x95\xE3\x82\xA1\xE3\x82\xA4\xE3\x83\x8A\xE3\x83\xAB\xE3\x83\x95\xE3\x82\xA1\xE3\x83\xB3\xE3\x82\xBF\xE3\x82\xB8\xE3\x83\xBC VII \xE3\x82\xAF\xE3\x83\xA9\xE3\x82\xA6\xE3\x83\x89",
	"Gold \xF0\x9F\x8F\x86 trophy \xF0\x9F\x8F\x86\xF0\x9F\x8F\x86 for every \xF0\x9F\x92\x8E gem",
	"\xC5\xBB\xC3\xB3\xC5\x82\xC4\x87 g\xC4\x99\xC5\x9Bl\xC4\x85 ja\xC5\xBA\xC5\x84 \xE2\x80\x94 Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87",
	"sd:/wiistation/isos/\xE3\x82\xB2\xE3\x83\xBC\xE3\x83\xA0/\xC3\x89" "dition sp\xC3\xA9" "ciale (Disc 1).cue",
};

static void utf8_cuts(void)
{
	size_t t;
	int si, ri, i;
	for (t = 0; t < sizeof UTF8_TEXTS / sizeof UTF8_TEXTS[0]; t++) {
		const char *s = UTF8_TEXTS[t];
		for (si = 0; si < NS; si++)
			for (ri = 0; ri < NR; ri++) {
				const float sc = SCALES[si];
				const int room = ROOMS[ri];
				int flags;
				char b[128];
				for (flags = 0; flags < 8; flags++) {
					const char *r = tf_fit(&FONT, s, sc, room, flags, b, sizeof b);
					size_t n = strlen(r);
					CHECK(valid_utf8(r));
					if (r != s) {
						CHECK(n >= 3 && strcmp(r + n - 3, "...") == 0);
						CHECK(strncmp(r, s, n - 3) == 0);
						if (n > 3 && !(flags & TF_DOTS_APART))	/* a cut that is more than the dots fits */
							CHECK(tf_width(&FONT, r, sc) <= room);
					}
				}
				tf_fit_left(&FONT, s, sc, room, b, sizeof b);
				CHECK(valid_utf8(b));
				if (strcmp(b, s) != 0) {
					size_t n = strlen(b), sl = strlen(s);
					CHECK(strncmp(b, "...", 3) == 0 && n - 3 < sl && strcmp(s + sl - (n - 3), b + 3) == 0);
				}
				{	/* small buffers: a cut is never longer than the buffer, never cut inside a character */
					char small[9];
					size_t k;
					for (k = 4; k <= sizeof small; k++) {
						const char *r = tf_fit(&FONT, s, sc, room, TF_ALWAYS, small, k);
						CHECK(strlen(r) < k && valid_utf8(r));
						tf_fit_left(&FONT, s, sc, room, small, k);
						CHECK(strlen(small) < k && valid_utf8(small));
					}
				}
				if (room >= 30) {
					Line lb[5];
					char w[512];
					int n = tf_wrap_lines(&FONT, s, sc, room, TF_WORDS | TF_DOTS_APART, &lb[0][0], sizeof(Line), 5);
					for (i = 0; i < n; i++)
						CHECK(valid_utf8(lb[i]));
					tf_wrap_text(&FONT, s, sc, room, w, sizeof w);
					CHECK(valid_utf8(w));
					{	/* the lines are the text, cut only where a space or a newline went */
						char joined[512];
						size_t o = 0, k;
						for (k = 0; w[k]; k++) if (w[k] != '\n' && w[k] != ' ') joined[o++] = w[k];
						joined[o] = '\0';
						o = 0;
						for (k = 0; s[k]; k++) if (s[k] != ' ') CHECK(s[k] == joined[o++]);
					}
				}
			}
	}
	{	/* a description of 2-byte characters: the old wrap cut its 96-byte line buffer inside a character */
		char s[400], *p = s;
		Line lb[3];
		int n;
		for (i = 0; i < 60; i++) { memcpy(p, "\xC3\xA9t\xC3\xA9 ", 6); p += 6; }
		*p = '\0';
		n = tf_wrap_lines(&FONT, s, 0.5f, 600, TF_WORDS | TF_DOTS_APART, &lb[0][0], sizeof(Line), 3);
		CHECK(n == 3);
		for (i = 0; i < n; i++)
			CHECK(valid_utf8(lb[i]) && strlen(lb[i]) < sizeof(Line));
	}
	{	/* a message whose first character is wider than the box: it goes whole, not its first byte */
		char w[64];
		tf_wrap_text(&FONT, "\xE3\x82\xB2\xE3\x83\xBC", 1.0f, 1, w, sizeof w);
		CHECK(valid_utf8(w));
		CHECK(strcmp(w, "\xE3\x82\xB2\n\xE3\x83\xBC") == 0);
	}
}

/* ---- exact fits and empty texts ---- */

static void edges(void)
{
	char b[64], lines[3][32];
	const char *s = "Crash Bandicoot";
	int w = tf_width(&FONT, s, 1.0f);
	CHECK(tf_fit(&FONT, s, 1.0f, w, 0, b, sizeof b) == s);	/* exactly as wide as the room: whole */
	CHECK(tf_fit(&FONT, s, 1.0f, w - 1, 0, b, sizeof b) == b);	/* one pixel less: cut */
	CHECK(strcmp(b + strlen(b) - 3, "...") == 0 && tf_width(&FONT, b, 1.0f) <= w - 1);
	tf_fit_left(&FONT, s, 1.0f, w, b, sizeof b);
	CHECK(strcmp(b, s) == 0);
	CHECK(tf_fit_scale(&FONT, s, 1.0f, 0.5f, w) == 1.0f);
	CHECK(tf_fit_scale(&FONT, s, 1.0f, 0.5f, w / 4) == 0.5f);
	{
		float k = tf_fit_scale(&FONT, s, 1.0f, 0.0f, w / 2);
		CHECK(k > 0.45f && k < 0.55f);
	}
	CHECK(tf_width(&FONT, "", 1.0f) == 0);
	CHECK(strcmp(tf_fit(&FONT, "", 1.0f, 0, 0, b, sizeof b), "") == 0);
	CHECK(strcmp(tf_fit(&FONT, "", 1.0f, 100, TF_ALWAYS, b, sizeof b), "...") == 0);
	CHECK(strcmp(tf_fit(&FONT, s, 1.0f, 0, 0, b, sizeof b), "...") == 0);	/* nothing fits: the dots alone */
	tf_fit_left(&FONT, "", 1.0f, 0, b, sizeof b);
	CHECK(strcmp(b, "") == 0);
	CHECK(tf_wrap_lines(&FONT, "", 1.0f, 100, TF_WORDS, &lines[0][0], sizeof lines[0], 3) == 0);
	CHECK(tf_wrap_lines(&FONT, "   ", 1.0f, 100, TF_WORDS, &lines[0][0], sizeof lines[0], 3) == 0);
	CHECK(tf_wrap_lines(&FONT, "one two", 1.0f, 1000, TF_WORDS, &lines[0][0], sizeof lines[0], 3) == 1);
	CHECK(strcmp(lines[0], "one two") == 0);
	tf_wrap_text(&FONT, "", 1.0f, 100, b, sizeof b);
	CHECK(strcmp(b, "") == 0);
	tf_wrap_text(&FONT, "a\n\nb\n", 1.0f, 100, b, sizeof b);
	CHECK(strcmp(b, "a\n\nb\n") == 0);
	tf_wrap_text(&FONT, "sd:/wiistation/isos/a/very/long/path/without/spaces", 1.0f, 120, b, sizeof b);
	CHECK(strchr(b, '\n') != NULL && b[strchr(b, '\n') - b - 1] == '/');	/* broken after a '/' */
}

int main(int argc, char **argv)
{
	if (argc < 2 || !load_font(argv[1])) {
		printf("usage: text_fit_test FONT.dat (the menu font, release/sd/wiistation/fonts/En.dat)\n");
		return 2;
	}
	ascii_same();
	ascii_wrap_same();
	utf8_cuts();
	edges();
	printf("text_fit_test: %d checks, %d failed\n", checks, failed);
	return failed > 255 ? 255 : failed;
}
