/**
 * WiiStation - screenshot.h
 *
 * Saves the picture on screen as a PNG file (screenshot.c).
 **/

#ifndef SCREENSHOT_H
#define SCREENSHOT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Saves the picture now. name (when not NULL) gets the file's name. Returns 0, or -1 on failure. */
int screenshot_save(char *name, unsigned size);

/* For the unlock pictures (ach_shot.c): the picture as PNG scanlines (MEM2, free with _mem2_free), and
 * the PNG file made around a deflate stream that sits SHOT_PNG_HEAD bytes into buf (see screenshot.c). */
#define SHOT_PNG_HEAD 41
#define SHOT_PNG_TAIL 16
unsigned char *screenshot_grab(unsigned *w, unsigned *h);
unsigned long screenshot_png_seal(unsigned char *buf, unsigned long idat_len, unsigned w, unsigned h);

/* The save-state picture (misc.c, GPU__getScreenPic): the displayed picture boxed down to 128 x 96,
 * 3 bytes a pixel (R, G, B, each a 5-bit value widened to 8), into rgb. With OpenGX the pixels it
 * drew are copied into psxVuw first, as for a screenshot. Returns 0, or -1 when there is no VRAM. */
#define SHOT_THUMB_W 128
#define SHOT_THUMB_H 96
int screenshot_thumb(unsigned char *rgb);

/* The thumbnail sidecar (MENU_PLAN 3.4, the screenshot grid): next to each screenshot <name>.png, <name>.thumb
 * holds the same 128 x 96 picture as the state picture: SHOT_THUMB_BYTES of raw RGB, rows top to bottom, no
 * header, each channel a 5-bit value widened to 8. screenshot_save writes it with the PNG (from VRAM, the picture
 * screenshot_thumb makes). Nothing lists .thumb as a screenshot or a game; a file of another size is not a
 * sidecar. Whatever deletes a screenshot deletes its sidecar too. */
#define SHOT_THUMB_EXT ".thumb"
#define SHOT_THUMB_BYTES (SHOT_THUMB_W * SHOT_THUMB_H * 3)
/* png's sidecar name (".png" replaced, else ".thumb" added) in out. 0, or -1 when it does not fit. */
int screenshot_thumb_path(const char *png, char *out, unsigned size);
/* The thumbnail of the screenshot at png into rgb (SHOT_THUMB_BYTES): 1 read from its sidecar; 2 the sidecar was
 * missing or damaged, so the PNG was decoded (once) and the sidecar written for next time; 0 neither (rgb is then
 * not a picture). Menu or emulator thread; reads the card. */
int screenshot_thumb_load(const char *png, unsigned char *rgb);

/* Before the CPU reads all of psxVuw (a VRAM dump): OpenGX keeps its newest pixels in the EFB
 * until a read, so they are copied into psxVuw first. Other renderers draw into psxVuw. */
void screenshot_sync_vram(void);

/* Saves a picture that a button combination asked for. Called at each vblank. */
void screenshot_vblank(void);

#ifdef __cplusplus
}
#endif

#endif
