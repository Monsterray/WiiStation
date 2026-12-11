/* PointerArt.h - the menu's pointer hands: decode, recolor, GX texture layout. No libogc in here,
 * so a host test runs the same code (C and C++).
 *
 * Two sources, one model. Every pose is four planes per pixel: g (gray shading), a (coverage),
 * m (how much of the seat color washes over the gray), s (the shadow's alpha, black, already
 * placed where it falls on the canvas). A seat color C gives
 *     rgb = g * lerp(1, C, m)          then the hand is put over its shadow.
 *
 *  - The Wii Menu's own hands: HBC's "Save Wii Menu art" (HOME > HBC) copies the System Menu's
 *    layout/common/cursor.ash to sd:/wiimenu/pointer/cursor.ash (HBC 1.16.2 and later; before,
 *    sd:/mii/cursor.ash, which a newer save removes). PA_MENU_PATHS lists both, newest first. It is
 *    Nintendo's file and is only ever read from the user's SD card at run time; nothing from it is
 *    in this repository or in a release. pa_load_menu decodes it (ASH0, U8, TPL IA4/I4): the three
 *    hands, their shadows, the fade and the Menu's own player numbers 1..4 (defcursor_final_p1..p4).
 *  - Fallback: the Homebrew Channel's hands (GPL v2), built into the program (Hand.bin).
 *
 * Poses in use: PA_POINT, and PA_GRAB (the fist) only while the hand carries something it took with A+B,
 * a Players Mii (FocusMarks.h mark_hand_fist). A click, A+B over nothing (unless the PointerFist setting:
 * mark_hand_fist_shown) and an item taken with A alone keep PA_POINT. PA_OPEN is loaded but never shown. Every hand carries its seat number on its back (pa_hand). */

#ifndef POINTERART_H
#define POINTERART_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PA_POINT = 0, PA_OPEN = 1, PA_GRAB = 2, PA_POSES = 3 };

/* Where to look for the Wii Menu's cursor.ash, in order: where HBC 1.16.2 and later save it, then where older HBCs
 * did. The first that loads wins; none: the built-in hands. */
#define PA_MENU_PATHS { "sd:/wiimenu/pointer/cursor.ash", "sd:/mii/cursor.ash" }
#define PA_MENU_NPATHS 2
#define PA_MENU_DIGITS 4	/* the Menu draws player numbers 1..4 */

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
	uint8_t *digit[PA_MENU_DIGITS];	/* the Menu's art: the m plane (w*h of a pose) with player number 1..4 washed in,
					 * as the Menu draws its numbered hands; NULL when absent (built-in art) */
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
#define PA_FONT_MAX 24	/* glyphs a seat font may hold */
typedef struct {
	PaGlyph g[PA_FONT_MAX];
	int n;
} PaFont;

int pa_font_load(PaFont *font, const uint8_t *blob, size_t n, char *why, size_t cap);
void pa_font_free(PaFont *font);
/* Draws text ("1", "2", "1A".."2D", "P1".."P8", a remote with no seat "W1".."W4") in (r,g,b) on the palm of an
 * already composed hand. Our own
 * glyphs, sized and placed like the Wii Menu's player numbers. */
void pa_label(const PaFont *font, const PaPose *pose, const char *text, int r, int g, int b, uint8_t *rgba);

/* The hand to draw: the fist while the hand holds something it took with A+B (fist: FocusMarks.h mark_hand_fist_shown, a
 * Players Mii being carried; with PointerFist also A+B over nothing), else the pointing hand, also for a click. The open hand is
 * never used. */
int pa_pose_for(int fist);
/* The canvas pixel that sits on the screen point, the same for every pose (the pointing hand's
 * fingertip), so the pointer does not jump when the pose changes. */
void pa_anchor(const PaArt *art, int *hx, int *hy);

/* rgba: w*h*4, straight alpha, in the order r g b a */
void pa_compose(const PaPose *pose, int r, int g, int b, uint8_t *rgba);
/* The Wii Menu's own number for a seat label: 1..4 when the label is that one digit and the art has the Menu's
 * number, else 0 (the label is drawn with pa_label: "1A".."2D", "-", or the built-in art). */
int pa_menu_digit(const PaArt *art, const char *label);
/* One hand as the pointer shows it: pose in the seat color (r,g,b) with the seat label on its back, the Menu's own
 * number when it has one (pa_menu_digit), else font's glyphs (font may be NULL: no label then). rgba: the pose's
 * w*h*4. */
void pa_hand(const PaArt *art, const PaFont *font, int pose, const char *label, int r, int g, int b, uint8_t *rgba);
/* GX_TF_RGBA8 layout (4x4 tiles), w*h*4 bytes; w and h multiples of 4 */
void pa_to_gx(const uint8_t *rgba, int w, int h, uint8_t *out);

#ifdef __cplusplus
}
#endif

#endif
