/* Raw GX set-up for what is drawn over a game's picture: the light gun reticle
 * (src/plugins/gpu/soft/drawGX.c, for both GPU plugins), the achievement toast
 * (src/features/achievements/ach_toast.c) and OpenGX's kept frame (src/plugins/gpu/gles/gpuPlugin.c
 * OverlayRestoreEfb). All of it in vertex format 7, which OpenGX itself does not use. */
#ifndef GX_OVERLAY_H
#define GX_OVERLAY_H

#include <gccore.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The mode on the TV: switchToTVMode()'s (g_tv_mode) once set, the menu's vmode before. */
GXRModeObj *gx_tv_mode(void);

/* Viewport and scissor over the whole EFB of the mode on the TV. */
void gx_ovl_viewport_full(void);

/* Flat shapes: guOrtho(top, bottom, left, right), identity position matrix, POS (XY f32) and
 * CLR0 (RGBA8) direct, one TEV stage passing the vertex colour, RGB swap table. blend: 1 = alpha
 * blend (SRCALPHA, INVSRCALPHA), 0 = none. Lines: the caller sets GX_SetLineWidth. */
void gx_ovl_flat_begin(f32 top, f32 bottom, f32 left, f32 right, int blend);

/* A textured quad, texture in GX_TEXMAP0 (load it first, outside Begin/End): POS (XY f32) and
 * TEX0 (ST f32) direct, one TEV stage that replaces with the texel. Matrices, swap table and
 * blend stay as they are (gx_ovl_rgb_state sets the last two). */
void gx_ovl_tex_begin(void);
void gx_ovl_tex_quad(f32 x0, f32 y0, f32 x1, f32 y1, f32 s0, f32 t0, f32 s1, f32 t1);

/* RGB swap table as written, blend as gx_ovl_flat_begin's, no Z, no alpha test, colour on,
 * no culling. */
void gx_ovl_rgb_state(int blend);

/* The plugins' own swap table back (BGR: the PS1's pixel order), on TEV stage 0. */
void gx_ovl_bgr_swap(void);

#ifdef __cplusplus
}
#endif

#endif
