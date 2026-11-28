/* Host test of utf8_drop_last (Gamecube/utf8_cut.h), the step the "..." cutters of the achievements page (clip)
 * and the achievement cards (ach_toast.c fit) shorten a title by: with accented, CJK and 4-byte titles, every step
 * leaves valid UTF-8, a prefix of the title, one character shorter.   utf8_cut_test   exit status = failed checks */
#include "../Gamecube/utf8_cut.h"

#include <stdio.h>
#include <string.h>

static int checks, failed;

#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* 1 when s is whole UTF-8 sequences (lead byte, then the continuation bytes it announces) */
static int valid_utf8(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;
	while (*p) {
		int more = *p < 0x80 ? 0 : (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : (*p & 0xF8) == 0xF0 ? 3 : -1;
		if (more < 0) return 0;
		p++;
		while (more--) {
			if ((*p & 0xC0) != 0x80) return 0;
			p++;
		}
	}
	return 1;
}

static int chars(const char *s)
{
	int n = 0;
	for (; *s; s++)
		n += ((unsigned char)*s & 0xC0) != 0x80;
	return n;
}

/* Drops the title's characters one at a time down to nothing; each step is checked */
static void drop_all(const char *title)
{
	char buf[128];
	size_t len;
	int steps = 0, want = chars(title);

	snprintf(buf, sizeof buf, "%s", title);
	len = strlen(buf);
	while (len > 0) {
		size_t before = len;
		len = utf8_drop_last(buf, len);
		steps++;
		CHECK(len < before);
		CHECK(strlen(buf) == len);
		CHECK(valid_utf8(buf));
		CHECK(strncmp(buf, title, len) == 0);
		CHECK(chars(buf) == want - steps);
	}
	CHECK(steps == want);
	CHECK(utf8_drop_last(buf, 0) == 0 && buf[0] == '\0');
}

/* clip()'s loop as AchievementsFrame.cpp runs it, with a width of 10 px per character: the cut title is valid UTF-8
 * and ends in a whole accented character where the old byte cut split it */
static void clip_like(const char *title, int maxw, const char *want)
{
	char s[128];
	size_t n;

	snprintf(s, sizeof s, "%s", title);
	n = strlen(s);
	while (n > 0 && chars(s) * 10 + 30 > maxw)
		n = utf8_drop_last(s, n);
	strcat(s, "...");
	CHECK(valid_utf8(s));
	CHECK(strcmp(s, want) == 0);
	if (strcmp(s, want) != 0) printf("     got \"%s\", want \"%s\"\n", s, want);
}

int main(void)
{
	CHECK(valid_utf8("Pok\xC3\xA9mon"));
	CHECK(!valid_utf8("Pok\xC3"));   /* the old byte cut's result for "Pokémon" at 4 bytes */

	drop_all("");
	drop_all("Plain ASCII title");
	drop_all("Pok\xC3\xA9mon Caf\xC3\xA9");                        /* Pokémon Café: 2-byte é */
	drop_all("\xC3\x89t\xC3\xA9 \xC3\xA0 l'h\xC3\xB4tel");          /* Été à l'hôtel */
	drop_all("\xE5\xA4\xA7\xE5\x86\x92\xE9\x99\xBA \xE2\x98\x85");   /* 大冒険 ★: 3-byte CJK and a star */
	drop_all("Win \xF0\x9F\x8E\xAE now");                          /* a 4-byte game controller emoji */

	/* "Pokémon" at room for 4 characters + "...": 4 whole characters, not "Pok" plus half of é */
	clip_like("Pok\xC3\xA9mon", 70, "Pok\xC3\xA9...");
	clip_like("Pok\xC3\xA9mon", 60, "Pok...");
	clip_like("\xE5\xA4\xA7\xE5\x86\x92\xE9\x99\xBA", 50, "\xE5\xA4\xA7\xE5\x86\x92...");

	printf("utf8_cut: %d checks, %d failed\n", checks, failed);
	return failed;
}
