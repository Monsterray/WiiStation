/* Menu text (UTF-8) to the font's wide characters, without a heap block per draw (MENU_FORMS_PLAN.md section 3:
 * a centered label made three new[] copies per frame). A text shorter than WIDE_TEXT_BUF is converted into the
 * caller's stack; a longer one gets a heap block, as every text did before. Plain C; tests/wide_text_test.c. */
#ifndef WIDE_TEXT_H
#define WIDE_TEXT_H

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* dst holds len + 1 wide characters, len is strlen(src). The conversion IplFont::charToWideChar made: mbstowcs,
 * and a text the locale cannot read gets each byte as it is. */
static inline wchar_t *wide_text_convert(wchar_t *dst, const char *src, size_t len)
{
	size_t bt = mbstowcs(dst, src, len);
	if (bt != (size_t)-1) {
		dst[bt] = 0;
		return dst;
	}
	size_t i;
	for (i = 0; i < len; i++)
		dst[i] = src[i];
	dst[i] = 0;
	return dst;
}

#define WIDE_TEXT_BUF 128

typedef struct {
	wchar_t *w;                   /* the text: buf, or a heap block for a long one */
	wchar_t buf[WIDE_TEXT_BUF];
} wide_text;

static inline const wchar_t *wide_text_get(wide_text *t, const char *s)
{
	size_t len = strlen(s);
	t->w = len < WIDE_TEXT_BUF ? NULL : (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
	if (!t->w) {                  /* short, or no memory: the start of it */
		t->w = t->buf;
		if (len >= WIDE_TEXT_BUF)
			len = WIDE_TEXT_BUF - 1;
	}
	return wide_text_convert(t->w, s, len);
}

static inline void wide_text_free(wide_text *t)
{
	if (t->w != t->buf)
		free(t->w);
	t->w = t->buf;
}

#endif
