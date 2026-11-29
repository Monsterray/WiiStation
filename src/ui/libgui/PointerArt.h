/* PointerArt.h - the menu's pointer hands: decode, recolor, GX texture layout. No libogc in here,
 * so a host test runs the same code (C and C++).
 *
 * Two sources, one model. Every pose is four planes per pixel: g (gray shading), a (coverage),
 * m (how much of the seat color washes over the gray), s (the shadow's alpha, black, already
 * placed where it falls on the canvas). A seat color C gives
 *     rgb = g * lerp(1, C, m)          then the hand is put over its shadow.
 *
 *  - The Wii Menu's own hands: HBC saves the System Menu's layout/common/cursor.ash to
 *    sd:/mii/cursor.ash. It is Nintendo's file and is only ever read from the user's SD card at
 *    run time; nothing from it is in this repository or in a release. pa_load_menu decodes it
 *    (ASH0, U8, TPL IA4/I4).
 *  - Fallback: the Homebrew Channel's hands (GPL v2), built into the program (Hand.bin).
 *
 * Poses in use: PA_POINT always, PA_GRAB while A is held (PA_OPEN is loaded but never shown). */

#ifndef POINTERART_H
#define POINTERART_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PA_POINT = 0, PA_OPEN = 1, PA_GRAB = 2, PA_POSES = 3 };

typedef struct {
	int w, h;		/* canvas size in pixels, multiples of 4 */
	int hx, hy;		/* the pointing position, in canvas pixels */
	int lx, ly, lh, lw;	/* the seat label: centre, height of a digit, widest it may be (canvas pixels) */
	uint8_t *px;		/* w*h*4: g, a, m, s */
} PaPose;

typedef struct {
	PaPose pose[PA_POSES];
	float scale;		/* canvas pixel -> 640x480 menu pixel */
	int menu;		/* 1 = the Wii Menu's art, 0 = the built-in hands */
} PaArt;

/* The raw bytes of cursor.ash. 0 = ok; else -1 with a short reason in why (cap bytes). */
int pa_load_menu(PaArt *art, const uint8_t *file, size_t n, char *why, size_t cap);
/* The built-in hands (Hand.bin). Same return. */
int pa_load_builtin(PaArt *art, const uint8_t *blob, size_t n, char *why, size_t cap);
void pa_free(PaArt *art);

/* The glyphs of the seat labels (SeatFont.bin, Selawik Bold, SIL OFL 1.1) */
typedef struct {
	uint8_t ch, w, h, yoff, adv;
	uint8_t *a;		/* w*h coverage */
} PaGlyph;
typedef struct {
	PaGlyph g[16];
	int n;
} PaFont;

int pa_font_load(PaFont *font, const uint8_t *blob, size_t n, char *why, size_t cap);
void pa_font_free(PaFont *font);
/* Draws text ("1", "2", "1A".."2D", "-") in (r,g,b) on the palm of an already composed hand. Our own
 * glyphs, sized and placed like the Wii Menu's player numbers. */
void pa_label(const PaFont *font, const PaPose *pose, const char *text, int r, int g, int b, uint8_t *rgba);

/* The hand to draw: the fist while A is held, else the pointing hand. The open hand is never used. */
int pa_pose_for(int a_held);
/* The canvas pixel that sits on the screen point, the same for every pose (the pointing hand's
 * fingertip), so the pointer does not jump when the pose changes. */
void pa_anchor(const PaArt *art, int *hx, int *hy);

/* rgba: w*h*4, straight alpha, in the order r g b a */
void pa_compose(const PaPose *pose, int r, int g, int b, uint8_t *rgba);
/* GX_TF_RGBA8 layout (4x4 tiles), w*h*4 bytes; w and h multiples of 4 */
void pa_to_gx(const uint8_t *rgba, int w, int h, uint8_t *out);

#ifdef __cplusplus
}
#endif

#endif
