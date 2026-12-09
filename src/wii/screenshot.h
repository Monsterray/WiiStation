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

/* The thumbnail pack (MENU_PLAN 3.4, the screenshot grid): one file per game, screenshots/thumbs/<CdromId>.pak
 * (WS_SCREENSHOT_THUMBS; format in shot_pack.h), lists the game's screenshot numbers, holds a 128 x 96 thumbnail
 * for each (the state picture: SHOT_THUMB_BYTES of RGB, rows top to bottom, each channel a 5-bit value widened to
 * 8) and the next screenshot number. screenshot_save adds its picture (from VRAM, as screenshot_thumb makes it);
 * a screenshot without one gets it made once from its PNG. A missing or damaged pack is made again from one
 * listing of the screenshots folder (no stat per file). Whatever deletes a screenshot calls
 * screenshot_thumb_forget. All of these read the card: menu or emulator thread, one at a time. */
#define SHOT_THUMB_BYTES (SHOT_THUMB_W * SHOT_THUMB_H * 3)
/* Game id's screenshot numbers (the n of <id>_<n>.png), newest first, up to max into nums; how many. rescan: list
 * the folder once more to take in PNGs copied onto or deleted from the card by hand (the pack does not see those). */
int screenshot_list(const char *id, unsigned short *nums, int max, int rescan);
/* A page of thumbnails in one open of the pack: game id's screenshots nums[0..n) (n 1 to 64) into buf (room for n
 * thumbnails, n * SHOT_THUMB_BYTES; 32-byte aligned reads fastest). pic[i] points into buf at nums[i]'s picture
 * (NULL: none), how[i] is 1 read from the pack, 2 made from the PNG now (and kept), 0 none. Returns the pictures. */
int screenshot_thumbs(const char *id, const unsigned short *nums, int n, unsigned char *buf, unsigned char **pic,
                      unsigned char *how);
/* One thumbnail, of the screenshot at png ("<id>_<n>.png", a path or a name) into rgb (SHOT_THUMB_BYTES): 1 read
 * from the pack; 2 made from the PNG now (and kept); 0 neither (rgb is then not a picture). */
int screenshot_thumb_load(const char *png, unsigned char *rgb);
/* The screenshot at png is gone: the pack drops it (its record is reused). 1 dropped, 0 was not listed. */
int screenshot_thumb_forget(const char *png);

/* Before the CPU reads all of psxVuw (a VRAM dump): OpenGX keeps its newest pixels in the EFB
 * until a read, so they are copied into psxVuw first. Other renderers draw into psxVuw. */
void screenshot_sync_vram(void);

/* Saves a picture that a button combination asked for. Called at each vblank. */
void screenshot_vblank(void);

#ifdef __cplusplus
}
#endif

#endif
