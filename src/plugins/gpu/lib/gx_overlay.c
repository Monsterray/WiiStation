/* Raw GX set-up shared by the overlays over a game's picture: gx_overlay.h. */
#include "gx_overlay.h"

extern GXRModeObj *vmode;       /* GamecubeMain.cpp: the menu's mode */
extern GXRModeObj *g_tv_mode;   /* src/ui/libgui/GraphicsGX.cpp: switchToTVMode()'s, NULL until then */

GXRModeObj *gx_tv_mode(void)
{
	return g_tv_mode ? g_tv_mode : vmode;
}

void gx_ovl_viewport_full(void)
{
	GXRModeObj *m = gx_tv_mode();
	GX_SetViewport(0, 0, m->fbWidth, m->efbHeight, 0.0f, 1.0f);
	GX_SetScissor(0, 0, m->fbWidth, m->efbHeight);
}

void gx_ovl_rgb_state(int blend)
{
	GX_SetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
	GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
	if (blend)
		GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	else
		GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetColorUpdate(GX_TRUE);
	GX_SetCullMode(GX_CULL_NONE);
}

void gx_ovl_flat_begin(f32 top, f32 bottom, f32 left, f32 right, int blend)
{
	Mtx44 proj;
	Mtx mv;
	guOrtho(proj, top, bottom, left, right, 0, 1);
	GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
	guMtxIdentity(mv);
	GX_LoadPosMtxImm(mv, GX_PNMTX0);
	GX_SetCurrentMtx(GX_PNMTX0);
	GX_InvVtxCache();
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT7, GX_VA_POS, GX_POS_XY, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT7, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(0);
	GX_SetNumIndStages(0);
	GX_SetNumTevStages(1);
	GX_SetTevDirect(GX_TEVSTAGE0);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
	/* RGB as written; gc_vout_render / gx_vout_render put the plugins' BGR table back */
	gx_ovl_rgb_state(blend);
}

void gx_ovl_tex_begin(void)
{
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT7, GX_VA_POS, GX_POS_XY, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT7, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
	GX_SetNumChans(0);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
	GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
}

void gx_ovl_tex_quad(f32 x0, f32 y0, f32 x1, f32 y1, f32 s0, f32 t0, f32 s1, f32 t1)
{
	GX_Begin(GX_QUADS, GX_VTXFMT7, 4);
	GX_Position2f32(x0, y0); GX_TexCoord2f32(s0, t0);
	GX_Position2f32(x1, y0); GX_TexCoord2f32(s1, t0);
	GX_Position2f32(x1, y1); GX_TexCoord2f32(s1, t1);
	GX_Position2f32(x0, y1); GX_TexCoord2f32(s0, t1);
	GX_End();
}

void gx_ovl_bgr_swap(void)
{
	GX_SetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_BLUE, GX_CH_GREEN, GX_CH_RED, GX_CH_ALPHA);
	GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
}
