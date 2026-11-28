/* utf8_cut.h -- drop the last character of a UTF-8 string, never a part of one.
 * The "..." cutters that shorten a text a character at a time (AchievementsFrame.cpp clip, ach_toast.c fit) use it,
 * so a title with an accent or a CJK character is never cut inside its byte sequence (RetroAchievements titles
 * are UTF-8). Host test: tests/utf8_cut_test.c (tests/menu_engine/run.sh). */
#ifndef UTF8_CUT_H
#define UTF8_CUT_H

#include <stddef.h>

/* Ends s, len bytes long, before its last character (the whole UTF-8 sequence); returns the new length. */
static inline size_t utf8_drop_last(char *s, size_t len)
{
	if (len == 0)
		return 0;
	do
		len--;
	while (len > 0 && ((unsigned char)s[len] & 0xC0) == 0x80);
	s[len] = '\0';
	return len;
}

#endif
