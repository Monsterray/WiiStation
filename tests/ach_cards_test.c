/* ach_cards_test.c -- the failure cards (src/features/achievements/ach_cards.h, ra_why.h): which card a failure gets
 * from rc_client's result code, and that every card text fits the card at the menu font's real widths.
 *
 * The widths are measured as src/ui/libgui/IPLFont.cpp does (getStringWidth: the advance of each
 * glyph + 1, plus 5, times the scale) from the font file release/sd/wiistation/fonts/En.dat. The card's limits are the ones of
 * src/features/achievements/ach_toast.c, read from that file, so a change of the card's size fails here too.
 * Run from the repository root; scripts/test-achievements.sh builds and runs it. */
#define HOSTCHECK_MAIN
#include "host/hostcheck.h"
#include "../src/features/achievements/ach_cards.h"
#include "../src/features/achievements/ra_why.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FONT_FILE "release/sd/wiistation/fonts/En.dat"
#define TOAST_FILE "src/features/achievements/ach_toast.c"
#define GLYPH_BYTES (4 + 24 * 24 * 2)   /* code (2), advance (2), a 24 x 24 IA8 texture */

static int adv[65536];   /* advance + 1 per code; 0: no glyph */

static char *slurp(const char *path, long *size)
{
	FILE *f = fopen(path, "rb");
	long n;
	char *buf;
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	buf = malloc((size_t)n + 1);
	if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
	if (buf) buf[n] = 0;
	if (size) *size = n;
	fclose(f);
	return buf;
}

static int define_value(const char *src, const char *name, double *out)
{
	char pat[40];
	const char *p;
	snprintf(pat, sizeof pat, "#define %s ", name);
	if (!(p = strstr(src, pat))) return 0;
	*out = atof(p + strlen(pat));
	return 1;
}

static int load_font(void)
{
	long i, n = 0;
	unsigned char *d = (unsigned char *)slurp(FONT_FILE, &n);
	if (!d) return 0;
	for (i = 0; i + GLYPH_BYTES <= n; i += GLYPH_BYTES)
		adv[(d[i] << 8) | d[i + 1]] = ((d[i + 2] << 8) | d[i + 3]) + 1;
	free(d);
	return 1;
}

/* the width in pixels of an ASCII text, as IplFont_getStringWidth; -1 when a glyph is missing */
static int text_w(const char *s, float scale)
{
	int w = 0;
	for (; *s; s++) {
		if (!adv[(unsigned char)*s]) return -1;
		w += adv[(unsigned char)*s];
	}
	return (int)((w + 5) * scale);
}

static float title_scale, desc_scale;
static int title_px, desc_px;

static int setup(void)
{
	double card_w, text_x, ts, ds;
	char *toast = slurp(TOAST_FILE, NULL);
	if (!toast || !load_font()) return 0;
	if (!define_value(toast, "CARD_W", &card_w) || !define_value(toast, "TEXT_X", &text_x) ||
	    !define_value(toast, "TITLE_SCALE", &ts) || !define_value(toast, "DESC_SCALE", &ds)) { free(toast); return 0; }
	free(toast);
	title_scale = (float)ts;
	desc_scale = (float)ds;
	/* ach_toast.c fit_face(): the title leaves 12 + 6 px and the room of the points and chip (a
	 * warning card has none); the second line leaves 12 px */
	title_px = (int)(card_w - text_x - 12 - 6);
	desc_px = (int)(card_w - text_x - 12);
	return 1;
}

static void fits_title(const char *s)
{
	int w = text_w(s, title_scale);
	CHECK(w >= 0, "title \"%s\": a character has no glyph in " FONT_FILE, s);
	CHECK(w <= title_px, "title \"%s\" is %d px, the card shows %d", s, w, title_px);
}

static void fits_desc(const char *s)
{
	int w = text_w(s, desc_scale);
	CHECK(w >= 0, "text \"%s\": a character has no glyph in " FONT_FILE, s);
	CHECK(w <= desc_px, "text \"%s\" is %d px, the card shows %d", s, w, desc_px);
}

static void test_card_limits_are_read(void)
{
	CHECK(setup(), "cannot read " FONT_FILE " and the sizes in " TOAST_FILE " (run from the repository root)");
	CHECK(title_px > 200 && desc_px > 200 && desc_px > title_px, "title %d px, text %d px", title_px, desc_px);
}

static void test_failure_cards_fit(void)
{
	const ach_card_text *sets[2] = { ACH_CARDS_LOCAL, ACH_CARDS_OFFICIAL };
	int s, k;
	CHECK(setup(), "setup");
	for (s = 0; s < 2; s++)
		for (k = 0; k < ACH_FAIL_KINDS; k++) {
			const ach_card_text *t = &sets[s][k];
			CHECK(t->title && t->state, "kind %d has no title or state", k);
			CHECK(t->desc || t->desc_none, "kind %d has no second line", k);
			fits_title(t->title);
			if (t->desc) fits_desc(t->desc);
			if (t->desc_none) fits_desc(t->desc_none);
		}
	fits_title(ACH_CARD_EXE_TITLE); fits_desc(ACH_CARD_EXE_DESC);
	fits_title(ACH_CARD_NOHASH_TITLE); fits_desc(ACH_CARD_NOHASH_DESC);
	fits_title(ACH_CARD_JOURNAL_TITLE); fits_desc(ACH_CARD_JOURNAL_DESC);
}

static void test_transport_reasons_fit(void)
{
	char buf[96];
	size_t i;
	CHECK(setup(), "setup");
	for (i = 0; i < sizeof RA_WHY_START_TEXTS / sizeof RA_WHY_START_TEXTS[0]; i++) fits_desc(RA_WHY_START_TEXTS[i]);
	for (i = 0; i < sizeof RA_WHY_CURL_TEXTS / sizeof RA_WHY_CURL_TEXTS[0]; i++) {
		snprintf(buf, sizeof buf, RA_WHY_CURL_FMT, RA_WHY_CURL_TEXTS[i], 77);   /* the widest codes are two digits */
		fits_desc(buf);
	}
	snprintf(buf, sizeof buf, RA_WHY_HTTP_FMT, 599);
	fits_desc(buf);
}

/* rc_client's code decides the card; the words of an error never do */
static void test_kind_from_result_code(void)
{
	CHECK(ach_fail_classify(RC_INVALID_CREDENTIALS, 0) == ACH_FAIL_CREDENTIALS, "invalid credentials");
	CHECK(ach_fail_classify(RC_EXPIRED_TOKEN, 0) == ACH_FAIL_CREDENTIALS, "expired token");
	CHECK(ach_fail_classify(RC_ACCESS_DENIED, 0) == ACH_FAIL_DENIED, "access denied");
	CHECK(ach_fail_classify(RC_NO_GAME_LOADED, 0) == ACH_FAIL_NO_GAME, "unknown game");
	/* a server answer is never called a lost connection, even if an earlier request failed */
	CHECK(ach_fail_classify(RC_INVALID_CREDENTIALS, 1) == ACH_FAIL_CREDENTIALS, "credentials, an earlier network failure");
	CHECK(ach_fail_classify(RC_ACCESS_DENIED, 1) == ACH_FAIL_DENIED, "denied, an earlier network failure");
	CHECK(ach_fail_classify(RC_NO_GAME_LOADED, 1) == ACH_FAIL_NO_GAME, "no game, an earlier network failure");
	CHECK(ach_fail_classify(RC_NO_RESPONSE, 1) == ACH_FAIL_NETWORK, "no response, transport down");
	CHECK(ach_fail_classify(RC_API_FAILURE, 1) == ACH_FAIL_NETWORK, "failure, transport down");
	CHECK(ach_fail_classify(RC_NOT_FOUND, 0) == ACH_FAIL_OTHER, "any other answer");
	CHECK(ach_fail_classify(RC_NO_RESPONSE, 0) == ACH_FAIL_OTHER, "no response, transport fine (an HTTP 4xx, no body)");
}

static const struct hc_test tests[] = {
	{ "card_limits_are_read", test_card_limits_are_read, false },
	{ "failure_cards_fit", test_failure_cards_fit, false },
	{ "transport_reasons_fit", test_transport_reasons_fit, false },
	{ "kind_from_result_code", test_kind_from_result_code, false },
};

int main(int argc, char **argv)
{
	return hc_main(tests, HC_COUNT(tests), argc, argv, NULL);
}
