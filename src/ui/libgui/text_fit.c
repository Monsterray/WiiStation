/* text_fit.c -- menu text fitted to a width (text_fit.h). Plain C: the Wii build and the host test compile it. */
#include "text_fit.h"

#include <string.h>

static int cont(char c) { return ((unsigned char)c & 0xC0) == 0x80; }

/* The largest character boundary of s at or before byte max (max <= strlen(s)) */
static size_t boundary(const char *s, size_t max)
{
	while (max > 0 && cont(s[max]))
		max--;
	return max;
}

/* s into out (size bytes), cut at a character boundary when it is longer */
static void copy_cut(char *out, size_t size, const char *prefix, const char *s)
{
	size_t np = strlen(prefix), n = strlen(s);
	if (size == 0)
		return;
	if (np > size - 1)
		np = size - 1;
	memcpy(out, prefix, np);
	if (n > size - 1 - np)
		n = boundary(s, size - 1 - np);
	memcpy(out + np, s, n);
	out[np + n] = '\0';
}

int tf_width(const tf_font *f, const char *s, float scale)
{
	return s && *s ? f->width(s, scale, f->ctx) : 0;
}

/* The first n bytes of s fit room: with "..." after them when dots (and the flags' rules), else alone */
static int fits(const tf_font *f, const char *s, size_t n, float scale, int room, int flags, int dots)
{
	char probe[TF_MAX + 4];
	if (dots && (flags & TF_TRIM))
		while (n > 0 && s[n - 1] == ' ')
			n--;
	memcpy(probe, s, n);
	probe[n] = '\0';
	if (!dots)
		return tf_width(f, probe, scale) <= room;
	if (flags & TF_DOTS_APART)
		return tf_width(f, probe, scale) + tf_width(f, "...", scale) <= room;
	memcpy(probe + n, "...", 4);
	return tf_width(f, probe, scale) <= room;
}

/* The longest prefix of s, at most max bytes (max <= strlen(s), <= TF_MAX) and ending at a character boundary,
 * that fits; 0 when none does (0 bytes is never measured). A longer prefix is never narrower, so a binary search
 * over the boundaries finds it. */
static size_t longest(const tf_font *f, const char *s, size_t max, float scale, int room, int flags, int dots)
{
	size_t lo = 0, hi = boundary(s, max);
	while (lo < hi) {
		size_t mid = boundary(s, lo + (hi - lo + 1) / 2);
		if (mid <= lo) {	/* the character at lo reaches past the middle: try it whole */
			mid = lo + 1;
			while (mid < hi && cont(s[mid]))
				mid++;
		}
		if (fits(f, s, mid, scale, room, flags, dots))
			lo = mid;
		else
			hi = boundary(s, mid - 1);
	}
	return lo;
}

const char *tf_fit(const tf_font *f, const char *s, float scale, int room, int flags, char *buf, size_t size)
{
	size_t len = strlen(s), max, n;
	if (!(flags & TF_ALWAYS) && tf_width(f, s, scale) <= room)
		return s;
	if (size < 4) {
		if (size)
			buf[0] = '\0';
		return buf;
	}
	max = size - 4;			/* the prefix, before the three dots and the NUL */
	if (max > TF_MAX)
		max = TF_MAX;
	if (max > len)
		max = len;
	n = longest(f, s, max, scale, room, flags, 1);
	if (flags & TF_TRIM)
		while (n > 0 && s[n - 1] == ' ')
			n--;
	memmove(buf, s, n);
	memcpy(buf + n, "...", 4);
	return buf;
}

void tf_fit_left(const tf_font *f, const char *s, float scale, int room, char *out, size_t size)
{
	size_t lo = 1, hi = strlen(s);
	copy_cut(out, size, "", s);
	if (hi == 0 || tf_width(f, out, scale) <= room)
		return;
	while (lo < hi && cont(s[lo]))	/* at least one character goes */
		lo++;
	/* the smallest character boundary whose tail, with "..." in front, fits (the width only shrinks with it);
	 * lo and hi are always boundaries, and when nothing fits the result is "..." alone */
	while (lo < hi) {
		size_t mid = (lo + hi) / 2;
		while (mid > lo && cont(s[mid]))
			mid--;
		copy_cut(out, size, "...", s + mid);
		if (tf_width(f, out, scale) <= room)
			hi = mid;
		else {
			lo = mid + 1;
			while (lo < hi && cont(s[lo]))
				lo++;
		}
	}
	copy_cut(out, size, "...", s + lo);
}

float tf_fit_scale(const tf_font *f, const char *s, float scale, float minScale, int room)
{
	int w = tf_width(f, s, scale);
	float k;
	if (w <= room)
		return scale;
	k = scale * room / w;
	return k < minScale ? minScale : k;
}

/* TF_WORDS: the words of p while the line, one space between them, fits */
static const char *line_words(const tf_font *f, const char *p, float scale, int room, char *line, size_t size)
{
	char test[TF_MAX + 1];
	size_t o = 0;
	line[0] = '\0';
	while (*p) {
		const char *e = p;
		size_t wl;
		while (*e && *e != ' ')
			e++;
		wl = (size_t)(e - p);
		if (o == 0) {		/* the first word is taken whole, however wide (cut only to the buffer) */
			o = wl < size - 1 ? wl : boundary(p, size - 1);
			memcpy(line, p, o);
			line[o] = '\0';
		} else {
			size_t tl = o + 1 + wl;
			if (tl > size - 1 || tl > TF_MAX)
				break;
			memcpy(test, line, o);
			test[o] = ' ';
			memcpy(test + o + 1, p, wl);
			test[tl] = '\0';
			if (tf_width(f, test, scale) > room)
				break;
			memcpy(line, test, tl + 1);
			o = tl;
		}
		for (p = e; *p == ' '; )
			p++;
	}
	return *p ? p : NULL;
}

/* Without TF_WORDS: the longest part of the line up to '\n' that fits, moved back to a space or after a '/' */
static const char *line_break(const tf_font *f, const char *p, float scale, int room, char *line, size_t size)
{
	const char *e = strchr(p, '\n');
	size_t len = e ? (size_t)(e - p) : strlen(p), lim = len, n;
	if (lim > size - 1)
		lim = size - 1;
	if (lim > TF_MAX)
		lim = TF_MAX;
	if (lim == len && fits(f, p, len, scale, room, 0, 0))
		n = len;
	else {
		size_t i;
		long sp = -1, sl = -1;
		n = longest(f, p, lim, scale, room, 0, 0);
		if (n < 1) {		/* not even one character fits: it goes alone, whole */
			n = 1;
			while (n < len && cont(p[n]))
				n++;
			if (n > size - 1)
				n = 0;
		}
		for (i = 0; i < n; i++) {
			if (p[i] == ' ') sp = (long)i;
			if (p[i] == '/') sl = (long)i + 1;
		}
		if (p[n] == ' ') sp = (long)n;
		if (sp > 0) n = (size_t)sp;
		else if (sl > 0) n = (size_t)sl;
	}
	memcpy(line, p, n);
	line[n] = '\0';
	if (n < len) {
		p += n;
		if (*p == ' ')
			p++;
		return p;
	}
	return e ? e + 1 : NULL;
}

const char *tf_line(const tf_font *f, const char *p, float scale, int room, int flags, char *line, size_t size)
{
	if (size == 0)
		return NULL;
	if (flags & TF_WORDS)
		return line_words(f, p, scale, room, line, size);
	return line_break(f, p, scale, room, line, size);
}

int tf_wrap_lines(const tf_font *f, const char *s, float scale, int room, int flags, char *lines, size_t lineSize,
                  int maxLines)
{
	const int cut = flags & (TF_DOTS_APART | TF_TRIM);
	const char *p = s;
	int n = 0, i;
	if (flags & TF_WORDS) {
		while (*p == ' ')
			p++;
		if (!*p)
			return 0;
	}
	while (p && n < maxLines) {
		p = tf_line(f, p, scale, room, flags & TF_WORDS, lines + n * lineSize, lineSize);
		n++;
	}
	if (p && n > 0) {	/* more text than lines: the last one is cut */
		char *last = lines + (n - 1) * lineSize;
		tf_fit(f, last, scale, room, cut | TF_ALWAYS, last, lineSize);
	}
	for (i = 0; i < n; i++)
		tf_fit(f, lines + i * lineSize, scale, room, cut, lines + i * lineSize, lineSize);
	return n;
}

void tf_wrap_text(const tf_font *f, const char *src, float scale, int room, char *out, size_t cap)
{
	char line[TF_MAX + 1];
	const char *p = src;
	size_t o = 0;
	if (cap == 0)
		return;
	out[0] = '\0';
	while (p) {
		size_t n;
		p = tf_line(f, p, scale, room, 0, line, sizeof line);
		n = strlen(line);
		if (n > 0 && o + n + 2 >= cap)
			break;
		memcpy(out + o, line, n);
		o += n;
		if (p) {
			if (o + 2 >= cap)
				break;
			out[o++] = '\n';
		}
	}
	out[o] = '\0';
}
