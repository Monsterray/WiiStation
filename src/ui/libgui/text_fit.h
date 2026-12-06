/* text_fit.h -- menu text fitted to a width: cut with "..." at the end or the start, shrunk, or wrapped in lines.
 *
 * The one implementation of what the menu engine (fitText, cutTextLeft, the explorer's list names), the achievements
 * page (titles, tabs, descriptions), the message box (wrapped messages) and the achievement cards (ach_toast.c) do
 * to a text too wide for its place. Every cut is at a character boundary: a UTF-8 sequence is never split
 * (RetroAchievements titles, disc names and paths are UTF-8). The width comes from the caller's font (IplFont on the Wii, a table in the host tests), so this
 * is plain C with no drawing. Host test: tests/text_fit_test.c (tests/menu_engine/run.sh). */
#ifndef TEXT_FIT_H
#define TEXT_FIT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The width in px of s at scale (the engine's TextWidthFn). An empty string is 0 wide whatever the font says. */
typedef int (*tf_width_fn)(const char *s, float scale, void *ctx);
typedef struct tf_font { tf_width_fn width; void *ctx; } tf_font;

/* The longest text these functions measure or cut, in bytes (longer texts are cut to it) */
#define TF_MAX 512

enum {
	TF_ALWAYS     = 1,	/* tf_fit: add "..." even when the text fits (a text known to go on) */
	TF_DOTS_APART = 2,	/* tf_fit: the cut and the "..." are measured apart and their widths added (the
				 * achievements page; IplFont counts its 5 px margin twice then, so the cut is shorter) */
	TF_TRIM       = 4,	/* tf_fit: the spaces before the "..." go (the achievement cards) */
	TF_WORDS      = 8,	/* tf_line: break between words only, a run of spaces is one; a word too wide for a line
				 * stays whole on its own line (the caller cuts it). Without it, a line breaks at its
				 * last space that fits, else after its last '/', else inside the word, and a '\n'
				 * ends a line (the message box). */
};

int tf_width(const tf_font *f, const char *s, float scale);

/* s when it fits room px (and no TF_ALWAYS); else its longest prefix that fits with "..." after it, followed by
 * "...", written to buf (size bytes; buf may be s) and returned. Nothing fits: "..." alone. */
const char *tf_fit(const tf_font *f, const char *s, float scale, int room, int flags, char *buf, size_t size);

/* s into out (size bytes) when it fits room px; else "..." and the longest tail of s that fits after it. At least
 * the first character goes. */
void tf_fit_left(const tf_font *f, const char *s, float scale, int room, char *out, size_t size);

/* The scale at which s fits room px: scale itself when it fits, else shrunk, but never below minScale */
float tf_fit_scale(const tf_font *f, const char *s, float scale, float minScale, int room);

/* One line of the text at p, at most room px wide (see TF_WORDS for where it breaks), into line (size bytes; a line
 * is never longer, and never cut inside a character). Returns where the next line starts, or NULL when this was the
 * last one. TF_WORDS: call with p at a word (skip the leading spaces first); a text of spaces only has no lines. */
const char *tf_line(const tf_font *f, const char *p, float scale, int room, int flags, char *line, size_t size);

/* s in at most maxLines lines of room px into lines (maxLines rows of lineSize bytes), with tf_line's flags; a line
 * still too wide (a long word) is cut with tf_fit, and when the text does not fit maxLines the last line ends in
 * "..." (TF_DOTS_APART and TF_TRIM apply to those cuts). Returns the line count (0 for an empty text). */
int tf_wrap_lines(const tf_font *f, const char *s, float scale, int room, int flags, char *lines, size_t lineSize,
                  int maxLines);

/* src wrapped to room px into out (cap bytes), the lines joined by '\n' (tf_line without TF_WORDS: the message box).
 * A text longer than out ends at the last whole line that fits. */
void tf_wrap_text(const tf_font *f, const char *src, float scale, int room, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
