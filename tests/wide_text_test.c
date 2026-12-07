/* The menu text's wide conversion without a heap block (src/ui/libgui/wide_text.h) against the copy it replaced
 * (IplFont::charToWideChar, a new[] per call): the same wide text for ASCII, UTF-8, bytes the locale cannot read,
 * empty and long texts; the stack buffer for a short text, a heap block only for a long one. */
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/ui/libgui/wide_text.h"

static int fails, checks;

/* IPLFont.cpp before the change, with malloc for new[] */
static wchar_t *old_convert(const char *strChar)
{
	wchar_t *strWChar = (wchar_t *)malloc((strlen(strChar) + 1) * sizeof(wchar_t));
	size_t bt = mbstowcs(strWChar, strChar, strlen(strChar));
	if (bt != (size_t)-1) {
		strWChar[bt] = (wchar_t)'\0';
		return strWChar;
	}
	wchar_t *tempDest = strWChar;
	while ((*tempDest++ = *strChar++));
	return strWChar;
}

static void same(const char *what, const char *s)
{
	wide_text t;
	wchar_t *old = old_convert(s);
	const wchar_t *now = wide_text_get(&t, s);
	const int onStack = now == t.buf;
	checks++;
	if (wcscmp(old, now)) {
		fails++;
		printf("FAIL: %s: the wide text differs\n", what);
	}
	checks++;
	if (onStack != (strlen(s) < WIDE_TEXT_BUF)) {
		fails++;
		printf("FAIL: %s (%u bytes): %s\n", what, (unsigned)strlen(s), onStack ? "a long text on the stack" : "a short text on the heap");
	}
	wide_text_free(&t);
	free(old);
}

int main(void)
{
	char big[600];
	const char *locales[] = { "C", "C.UTF-8", "en_US.UTF-8", ".UTF8" };
	int ran = 0;
	for (size_t l = 0; l < sizeof locales / sizeof locales[0]; l++) {
		if (!setlocale(LC_ALL, locales[l]))
			continue;
		ran++;
		same("empty", "");
		same("ASCII label", "Settings");
		same("help line", "Treats every game as NTSC, even a PAL one. Applies at the next game load.");
		same("UTF-8", "Caf\xc3\xa9 \xe3\x82\xb2\xe3\x83\xbc\xe3\x83\xa0");          /* "Cafe" with an accent, three kana */
		same("invalid UTF-8", "bad \xff\xfe bytes \xc3");
		same("control characters", "line 1\nline 2\t.");
		for (int n = WIDE_TEXT_BUF - 2; n <= WIDE_TEXT_BUF + 1; n++) {   /* around the buffer's size */
			char what[32];
			memset(big, 'a' + n % 26, n);
			big[n] = 0;
			snprintf(what, sizeof what, "%d letters", n);
			same(what, big);
		}
		memset(big, 'x', sizeof big - 1);
		big[sizeof big - 1] = 0;
		same("599 letters", big);
		/* A long text whose bytes the locale cannot read: the byte copy, on the heap */
		memset(big, 0xff, 300);
		big[300] = 0;
		same("300 bytes 0xff", big);
	}
	setlocale(LC_ALL, "C");
	printf("wide_text: %d of %d checks failed (%d locales)\n", fails, checks, ran);
	return fails || !ran ? 1 : 0;
}
