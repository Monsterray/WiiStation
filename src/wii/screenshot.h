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

/* Before the CPU reads all of psxVuw (a VRAM dump): OpenGX keeps its newest pixels in the EFB
 * until a read, so they are copied into psxVuw first. Other renderers draw into psxVuw. */
void screenshot_sync_vram(void);

/* Saves a picture that a button combination asked for. Called at each vblank. */
void screenshot_vblank(void);

#ifdef __cplusplus
}
#endif

#endif
