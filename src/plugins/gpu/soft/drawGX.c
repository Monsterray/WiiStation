/***************************************************************************
    drawGX.m
    PeopsSoftGPU for cubeSX/wiiSX

    Created by sepp256 on Thur Jun 26 2008.
    Copyright (c) 2008 Gil Pedersen.
    Adapted from draw.c by Pete Bernet and drawgl.m by Gil Pedersen.
 ***************************************************************************/

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version. See also the license.txt file for *
 *   additional informations.                                              *
 *                                                                         *
 ***************************************************************************/

#include <gccore.h>
#include "../../../wii/ogc_compat.h"   /* WS_WGPIPE */
#include <malloc.h>
#include <time.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <wiiuse/wpad.h>
#include "../../../core/coredebug.h"
#include "../../../wii/perf_prof.h"
#include "../lib/stdafx.h"
//#define _IN_DRAW
#include "externals.h"
#include "gpu.h"
#include "draw.h"
#include "../../../ui/libgui/IPLFontC.h"
#include "../../../wii/DEBUG.h"
#include "../../../wii/wiiSXconfig.h"
#include "../../../wii/gc_input/controller.h"
#include "../../../core/psxcounters.h"
#include "../lib/plugin_lib.h"

////////////////////////////////////////////////////////////////////////////////////
// misc globals
////////////////////////////////////////////////////////////////////////////////////
int            iResX;
int            iResY;
//long           lLowerpart;
//BOOL           bCheckMask=FALSE;
//unsigned short sSetMask=0;
//unsigned long  lSetMask=0;
int            iDesktopCol=16;
int            iShowFPS=1;
int            iUseNoStretchBlt=0;
int            iFastFwd=0;
int            iDebugMode=0;
int            iFVDisplay=0;
PSXPoint_t     ptCursorPoint[8];
unsigned short usCursorActive=0;
int            backFromMenu=0;

//Some GX specific variables
#define FB_MAX_SIZE (640 * 528 * 4)

#define RESX_MAX 1024	//Vmem width
#define RESY_MAX 512	//Vmem height
int		iResX_Max=RESX_MAX;
int		iResY_Max=RESY_MAX;

// Sized for the largest texture GX_InitTexObj can be given here: the full
// RESX_MAX x RESY_MAX VRAM area at 4 bytes/pixel (GX_TF_RGBA8). The old
// GXRESX_MAX*RESY_MAX*2 sizing (a 1024*1.33 width fudge at 2 bytes/pixel)
// undersized this for large/24bpp frames, corrupting memory past the end
// of the buffer on games like MediEvil PAL.
// deps/opengx/gc_gl.c's MOVIE_BUF_SIZE must be kept in sync with this size.
unsigned char	GXtexture[RESX_MAX*RESY_MAX*4] __attribute__((aligned(32)));
extern u32* xfb[3];	/*** Framebuffers ***/
char *	pCaptionText;

extern char text[DEBUG_TEXT_HEIGHT][DEBUG_TEXT_WIDTH]; /*** DEBUG textbuffer ***/
extern char menuActive;
extern char screenMode;
char fpsInfo[32];

// prototypes
static void GX_Flip(const void *buffer, int pitch, u8 fmt,
		    int x, int y, int width, int height);
void drawLine(float x1, float y1, float x2, float y2, char r, char g, char b);
void drawCircle(int x, int y, int radius, int numSegments, char r, char g, char b);
void drawGunReticles(void);
void ach_toast_draw(void);   /* src/features/achievements/ach_toast.c */

void switchToTVMode(short dWidth, short dHeight, bool retMenu);
void pl_chg_psxtype(int is_pal_); // defined below; used earlier in this file

static int vsync_enable;
static int new_frame;
static volatile int gx_present_inflight;

static void gx_prepare_efb_pixel_state(void)
{
	extern GXRModeObj *vmode;

	if (vmode && vmode->aa)
		GX_SetPixelFmt(GX_PF_RGB565_Z16, GX_ZC_LINEAR);
	else
		GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
	GX_SetZCompLoc(GX_FALSE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZMode(GX_ENABLE, GX_ALWAYS, GX_TRUE);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_COPY);
	GX_SetColorUpdate(GX_ENABLE);
	GX_SetAlphaUpdate(GX_ENABLE);
	GX_SetDstAlpha(GX_DISABLE, 0xff);
}

enum {
	FB_BACK,
	FB_NEXT,
	FB_FRONT,
};

static void gc_vout_vsync(unsigned int)
{
	u32 *tmp;

	if (new_frame) {
		tmp = xfb[FB_FRONT];
		xfb[FB_FRONT] = xfb[FB_NEXT];
		xfb[FB_NEXT] = tmp;
		new_frame = 0;

		VIDEO_SetNextFramebuffer(xfb[FB_FRONT]);
		VIDEO_Flush();
	}
}

/* The TV mode is changing (switchToTVMode: the copy settings for the new mode are in place, the
 * VI not yet switched, no copy in flight). The XFB on screen, and any frame waiting in FB_NEXT,
 * were copied for the old mode,
 * and the new mode reads them with the wrong layout until the game's next frame is copied: on
 * a Wii a garbled frame, and in Dolphin -- whose XFB cache has no copy of the size the VI now
 * reads -- a solid purple screen (MediEvil's 240p -> 480i switch before its loading screen).
 * So the waiting frame is dropped, and a black frame is copied for the new mode and shown: the
 * first copy clears the EFB (what it writes to FB_BACK is overwritten by the next frame), the
 * second copies the cleared EFB to the front. A TV blanks while it takes a new mode too. */
void gx_vout_mode_changed(void)
{
#if PERF_PROF_GATE
	/* the buffer the black frame lands in, taken now: a copy-done callback still registered from an
	 * earlier present rotates NEXT/BACK in the DrawDone below and the retrace then swaps FRONT */
	u32 *frm_front = xfb[FB_FRONT];
#endif
	new_frame = 0;
	GX_CopyDisp(xfb[FB_BACK], GX_TRUE);
	GX_CopyDisp(xfb[FB_FRONT], GX_TRUE);
	GX_DrawDone();   /* a finish: Dolphin has written the copies to RAM by now */
#if PERF_PROF_GATE
	perf_frame_present(2, frm_front, 1);   /* VSG5 record: the mode-change frame */
#endif
	VIDEO_SetNextFramebuffer(xfb[FB_FRONT]);
	VIDEO_Flush();
}

#if PERF_PROF_GATE
/* 1 from the soft plugins' present until their copy has landed (gc_vout_copydone, in an interrupt) */
static volatile int gc_present_pending;
#endif

static void gc_vout_copydone(void)
{
	u32 *tmp;

	tmp = xfb[FB_NEXT];
	xfb[FB_NEXT] = xfb[FB_BACK];
	xfb[FB_BACK] = tmp;

	new_frame = 1;
#if PERF_PROF_GATE
	gc_present_pending = 0;
#endif
}

static void gx_vout_copydone(void)
{
	/* GX draw-done callbacks are global.  A lifecycle drain from another
	 * subsystem must not rotate the XFBs when no display copy is pending. */
	if (!gx_present_inflight)
		return;

	gc_vout_copydone();
	gx_present_inflight = 0;
}

static void gc_vout_drawdone(void)
{
	GX_CopyDisp(xfb[FB_BACK], GX_TRUE);
	GX_SetDrawDoneCallback(gc_vout_copydone);
	GX_SetDrawDone();
}

void gc_vout_render(void)
{
	// reset swap table from GUI/DEBUG
	GX_SetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_BLUE, GX_CH_GREEN, GX_CH_RED ,GX_CH_ALPHA);
	GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);

#if PERF_PROF_GATE
	{   /* VSG5: the copy goes to FB_BACK (gc_vout_drawdone, in the interrupt) and nothing moves BACK until
		 * gc_vout_copydone rotates it; wait for that, then hash the buffer taken now, here, not in an interrupt */
		u32 *frm_dst = xfb[FB_BACK];
		int ok;
		gc_present_pending = 1;
		GX_SetDrawDoneCallback(gc_vout_drawdone);
		GX_SetDrawDone();
		ok = perf_frame_wait(&gc_present_pending);
		perf_frame_present(1, frm_dst, ok);
	}
#else
	GX_SetDrawDoneCallback(gc_vout_drawdone);
	GX_SetDrawDone();
#endif
}

/* 1 while a copy to the XFB is in flight: gx_vout_render() would skip the next one */
int gx_vout_busy(void)
{
	return gx_present_inflight;
}

int gx_vout_render(short canSwapFrameBuf)
{
	/* Keep displaying the last completed XFB while the next copy is pending.
	 * In particular, never rotate an XFB merely because GX_CopyDisp was queued. */
	if (gx_present_inflight)
		return 0;
	/* The menu owns the screen. A game loading from the menu (loadISO: SysReset, LoadCdrom) runs
	 * the console and its GPU presents an empty display; that black frame (with the FPS text)
	 * reached the TV and stayed there for the whole load, about a second on a Wii, since the
	 * menu draws nothing until the load returns. Keep the menu's last frame instead. */
	if (menuActive)
		return 0;

	// reset swap table from GUI/DEBUG
	// To improve efficiency, the original BGR pixel format of PS is directly used
	// So the format of SwapModeTable is GX_CH_BLUE, GX_CH_GREEN, GX_CH_RED, GX_CH_ALPHA
	GX_SetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_BLUE, GX_CH_GREEN, GX_CH_RED, GX_CH_ALPHA);
	GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);

#if PERF_PROF_GATE
	u32 *frm_dst = xfb[FB_BACK];   /* VSG5: the copy's target; the copy-done rotation moves it */
#endif
	gx_present_inflight = 1;
	GX_CopyDisp(xfb[FB_BACK], canSwapFrameBuf ? GX_TRUE : GX_FALSE);
	{
		extern void filterTourCopied(u32 *xfbBack, int cleared);   /* src/ui/libgui/GraphicsGX.cpp */
		filterTourCopied(xfb[FB_BACK], canSwapFrameBuf);   /* a Filter Tour GX Color step */
	}
	GX_PixModeSync();
	GX_SetDrawDoneCallback(gx_vout_copydone);
	GX_SetDrawDone();
#if PERF_PROF_GATE
	/* gate and cov builds: the present is synchronous (no host-timed inflight skip) and its finished
	 * copy is hashed here, in the main thread (perf_prof.c, FRM1) */
	perf_frame_present(0, frm_dst, perf_frame_wait(&gx_present_inflight));
#endif
	return 1;
}

void gx_vout_wait_idle(void)
{
	int had_pending_copy = gx_present_inflight;

	/* Mode changes may replace/reconfigure the XFBs.  Finish an already
	 * submitted copy first and publish only that completed buffer.  Detach
	 * the global callback before draining so an older menu/plugin draw-done
	 * token cannot be mistaken for this XFB copy.  This is a rare lifecycle
	 * boundary, not a per-frame synchronization point. */
	GX_SetDrawDoneCallback(NULL);
	{
		unsigned long long dd_t0 = perf_now_us();
		GX_DrawDone();
		PERF_INC(gx_drawdone);
		PERF_ADD(gx_drawdone_us, perf_now_us() - dd_t0);
	}
	if (had_pending_copy && gx_present_inflight)
	{
		gc_vout_copydone();
		gx_present_inflight = 0;
	}

	if (new_frame)
		gc_vout_vsync(0);
}

void gc_vout_disabled(void)
{
    extern GXRModeObj *vmode;     /*** Graphics Mode Object ***/
    memset(MEM_K1_TO_K0(xfb[FB_BACK]), 0, VIDEO_PadFramebufferWidth(vmode->fbWidth) * vmode->xfbHeight * 2);

	gc_vout_copydone();
	gc_vout_vsync(0);
}

extern void filterTourDraw(void);   /* src/ui/libgui/GraphicsGX.cpp: the Filter Tour */
void showFpsAndDebugInfo(void)
{
	filterTourDraw();
	//Write menu/debug text on screen
	if (showFPSonScreen == FPS_SHOW)
    {
        GXColor fontColor = {150,255,150,255};
	    IplFont_drawInit(fontColor);
		IplFont_drawString(10,35,fpsInfo, 1.0, false);
		#ifdef SHOW_DEBUG
		int i = 0;
        DEBUG_update();
        for (i=0;i<DEBUG_TEXT_HEIGHT;i++)
		{
            IplFont_drawString(10,(24*i+60),text[i], 0.5, false);
		}
		#endif // SHOW_DEBUG
    }
	{	/* the ANALOG button's note (src/wii/PadSSSPSX.c), red when the light is on */
		extern const char *pad_note(int *red);
		int red;
		const char *note = pad_note(&red);
		if (note) {
			IplFont_drawInit(red ? (GXColor){ 255, 90, 90, 255 } : (GXColor){ 230, 230, 230, 255 });
			IplFont_drawString(10, 85, note, 1.0, false);
			IplFont_drawString(11, 85, note, 1.0, false);	/* bold, as the Filter Tour's */
		}
	}
}

////////////////////////////////////////////////////////////////////////
static int screen_w, screen_h;

static void GX_Flip(const void *buffer, int pitch, u8 fmt,
		    int x, int y, int width, int height)
{
	int h, w;
	static int oldwidth=0;
	static int oldheight=0;
	static int oldformat=-1;
	static GXTexObj GXtexobj;

	if((width == 0) || (height == 0))
		return;


	unsigned long long convert_t0 = perf_now_us();

	if ((oldwidth != width) || (oldheight != height) || (oldformat != fmt))
	{ //adjust texture conversion
		oldwidth = width;
		oldheight = height;
		oldformat = fmt;
		memset(GXtexture,0,sizeof(GXtexture));
		GX_InitTexObj(&GXtexobj, GXtexture, width, height, fmt, GX_CLAMP, GX_CLAMP, GX_FALSE);
		PERF_INC(gx_tex_resets);
	}

	if (originalMode == ORIGINALMODE_ENABLE || bilinearFilter != BILINEARFILTER_ENABLE)
		GX_InitTexObjFilterMode(&GXtexobj, GX_NEAR, GX_NEAR);
	else
		GX_InitTexObjFilterMode(&GXtexobj, GX_LINEAR, GX_LINEAR);

	if(fmt==GX_TF_RGBA8) {
		vu8 *wgPipePtr = WS_WGPIPE(GX_RedirectWriteGatherPipe(GXtexture));
		u8 *image = (u8 *) buffer;
		for (h = 0; h < (height >> 2); h++)
		{
			for (w = 0; w < (width >> 2); w++)
			{
				// Convert from RGB888 to GX_TF_RGBA8 texel format
				for (int texelY = 0; texelY < 4; texelY++)
				{
					for (int texelX = 0; texelX < 4; texelX++)
					{
						// AR
						int pixelAddr = (((w*4)+(texelX))*3) + (texelY*pitch);
						*wgPipePtr = 0xFF;	// A
						*wgPipePtr = image[pixelAddr+2]; // R (which is B in little endian)
					}
				}

				for (int texelY = 0; texelY < 4; texelY++)
				{
					for (int texelX = 0; texelX < 4; texelX++)
					{
						// GB
						int pixelAddr = (((w*4)+(texelX))*3) + (texelY*pitch);
						*wgPipePtr = image[pixelAddr+1]; // G
						*wgPipePtr = image[pixelAddr]; // B (which is R in little endian)
					}
				}
			}
			image+=pitch*4;
		}
	}
	else {
		vu32 *wgPipePtr = WS_WGPIPE(GX_RedirectWriteGatherPipe(GXtexture));
		u32 *src1 = (u32 *) buffer;
		u32 *src2 = (u32 *) (buffer + pitch);
		u32 *src3 = (u32 *) (buffer + (pitch * 2));
		u32 *src4 = (u32 *) (buffer + (pitch * 3));
		int rowpitch = (pitch) - (width >> 1);
		u32 alphaMask = 0x00800080;
		for (h = 0; h < height; h += 4)
		{
			for (w = 0; w < (width >> 2); w++)
			{
				// Convert from BGR555 LE data to BGR BE, we OR the first bit with "1" to send RGB5A3 mode into RGB555 on the GP (GC/Wii)
				__asm__ (
					"lwz 3, 0(%1)\n"
					"lwz 4, 4(%1)\n"
					"lwz 5, 0(%2)\n"
					"lwz 6, 4(%2)\n"

					"rlwinm 3, 3, 16, 0, 31\n"
					"rlwinm 4, 4, 16, 0, 31\n"
					"rlwinm 5, 5, 16, 0, 31\n"
					"rlwinm 6, 6, 16, 0, 31\n"

					"or 3, 3, %5\n"
					"or 4, 4, %5\n"
					"or 5, 5, %5\n"
					"or 6, 6, %5\n"

					"stwbrx 3, 0, %0\n"
					"stwbrx 4, 0, %0\n"
					"stwbrx 5, 0, %0\n"
					"stwbrx 6, 0, %0\n"

					"lwz 3, 0(%3)\n"
					"lwz 4, 4(%3)\n"
					"lwz 5, 0(%4)\n"
					"lwz 6, 4(%4)\n"

					"rlwinm 3, 3, 16, 0, 31\n"
					"rlwinm 4, 4, 16, 0, 31\n"
					"rlwinm 5, 5, 16, 0, 31\n"
					"rlwinm 6, 6, 16, 0, 31\n"

					"or 3, 3, %5\n"
					"or 4, 4, %5\n"
					"or 5, 5, %5\n"
					"or 6, 6, %5\n"

					"stwbrx 3, 0, %0\n"
					"stwbrx 4, 0, %0\n"
					"stwbrx 5, 0, %0\n"
					"stwbrx 6, 0, %0"
					: : "r" (wgPipePtr), "r" (src1), "r" (src2), "r" (src3), "r" (src4), "r" (alphaMask) : "memory", "r3", "r4", "r5", "r6");
					//         %0             %1            %2          %3          %4           %5
				src1+=2;
				src2+=2;
				src3+=2;
				src4+=2;
			}

		  src1 += rowpitch;
		  src2 += rowpitch;
		  src3 += rowpitch;
		  src4 += rowpitch;
		}
	}
	GX_RestoreWriteGatherPipe();

	// The loops above are the per-frame cost on this plugin: the PSX
	// framebuffer is converted into GX texel order by the CPU. The OpenGX
	// texture counters in gc_gl.c never move here, so account for it directly.
	PERF_ADD(gx_convert_us, perf_now_us() - convert_t0);
	PERF_INC(gx_tex_loads);
	PERF_ADD(gx_tex_bytes, (unsigned long long)width * height *
			 ((fmt == GX_TF_RGBA8) ? 4 : 2));
	PERF_INC(gx_batches);

	GX_LoadTexObj(&GXtexobj, GX_TEXMAP0);

	Mtx44	GXprojIdent;
	Mtx		GXmodelIdent;
	guMtxIdentity(GXprojIdent);
	guMtxIdentity(GXmodelIdent);
	GXprojIdent[2][2] = 0.5;
	GXprojIdent[2][3] = -0.5;
	GX_LoadProjectionMtx(GXprojIdent, GX_ORTHOGRAPHIC);
	GX_LoadPosMtxImm(GXmodelIdent,GX_PNMTX0);

	GX_SetCullMode(GX_CULL_NONE);
	gx_prepare_efb_pixel_state();

	GX_InvalidateTexAll();
	GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);


	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_PTNMTXIDX, GX_PNMTX0);
	GX_SetVtxDesc(GX_VA_TEX0MTXIDX, GX_IDENTITY);
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);

	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);

	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);

	float xcoord = 1.0;
	float ycoord = 1.0;
	if(screenMode == SCREENMODE_16x9_PILLARBOX) xcoord = 640.0/848.0;

	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	  GX_Position2f32(-xcoord, ycoord);
	  GX_TexCoord2f32( 0.0, 0.0);
	  GX_Position2f32( xcoord, ycoord);
	  GX_TexCoord2f32( 1.0, 0.0);
	  GX_Position2f32( xcoord,-ycoord);
	  GX_TexCoord2f32( 1.0, 1.0);
	  GX_Position2f32(-xcoord,-ycoord);
	  GX_TexCoord2f32( 0.0, 1.0);
	GX_End();

	drawGunReticles();

	//Write menu/debug text on screen
	showFpsAndDebugInfo();
	ach_toast_draw();   /* src/features/achievements/ach_toast.c: an achievement just unlocked */

	gc_vout_render();
}

/* The light gun reticle: where a Wii Remote points, a small cross, and a ring around it for
 * a gun, for each PlayStation port or multitap slot whose light gun or mouse takes that
 * remote's pointer -- the same test as PadSSSPSX.c UpdateState: LightGun set, the port's
 * PadLightgun on, a Wii Remote (with or without Nunchuk) assigned to it. GunReticle = 0 turns
 * it off. The pointer is in 640x480 TV pixels whatever the picture's shape, and the reticle
 * is drawn in those over the whole viewport: GX_Flip (the soft plugins) has the whole picture
 * as its viewport, and flipEGL (OpenGX, src/plugins/gpu/gles/gpuPlugin.c) sets one for it. The colour is
 * the remote's: green, red, blue, yellow for remotes 1 to 4. Raw GX in vertex format 7,
 * which the OpenGX overlay code also takes and OpenGX itself does not use. */
/* PlugPAD.c: not here, where src/plugins/gpu/lib/stdafx.h makes BOOL (virtualControllers_t.inUse) a short */
extern int pad_gun_chan(int pad);

int gunReticleWanted(void)
{
	int pad;
	if (!gunReticle || !lightGun || menuActive)
		return 0;
	for (pad = 0; pad < 10; pad++)
		if (pad_gun_chan(pad) >= 0)
			return 1;
	return 0;
}

void drawGunReticles(void)
{
	static const u8 colour[4][3] = { {0,255,0}, {255,0,0}, {0,96,255}, {255,255,0} };
	Mtx44 proj;
	Mtx mv;
	int pad;

	if (!gunReticleWanted())
		return;

	guOrtho(proj, 1, -1, -1, 1, 0, 1);   /* x, y as given: -1..1 */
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
	GX_SetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
	GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetColorUpdate(GX_TRUE);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetLineWidth(12, GX_TO_ZERO);

	for (pad = 0; pad < 10; pad++)
	{
		const int ch = pad_gun_chan(pad);
		WPADData *wpad;
		int x, y;
		char r, g, b;
		if (ch < 0)
			continue;
		wpad = WPAD_Data(ch);
#ifdef PERF_PROF
		{	/* tty.log: where the pointer is, once a second of presents */
			static unsigned n;
			if (n++ % 60 == 0) {
				char l[96];
				snprintf(l, sizeof l, "reticle vbl=%lu pad=%d chan=%d err=%d data=%x dots=%d valid=%d x=%d y=%d\n",
					(unsigned long)g_perf.vblanks, pad, ch, wpad ? wpad->err : -99,
					wpad ? (unsigned)wpad->data_present : 0, wpad ? wpad->ir.num_dots : -1,
					wpad ? wpad->ir.valid : -1,
					wpad ? (int)wpad->ir.x : 0, wpad ? (int)wpad->ir.y : 0);
				perf_tty(l);
			}
		}
#endif
#ifdef PERF_PROF
		{
			extern int autoinput_irfake(int *x, int *y);   /* PadWiiSX.c "irfake" */
			if (wpad && !wpad->ir.valid && autoinput_irfake(&x, &y))
				goto draw;
		}
#endif
		if (!wpad || !wpad->ir.valid)
			continue;
		x = wpad->ir.x;
		y = wpad->ir.y;
#ifdef PERF_PROF
draw:
#endif
		r = colour[ch][0]; g = colour[ch][1]; b = colour[ch][2];
		drawLine(x, y - 5, x, y + 5, r, g, b);
		drawLine(x - 5, y, x + 5, y, r, g, b);
		if (lightGun == LIGHTGUN_GUNCON || lightGun == LIGHTGUN_JUST)
		{
			drawCircle(x, y, 20, 16, r, g, b);
			drawLine(x + 20, y, x + 14, y, r, g, b);
			drawLine(x - 20, y, x - 14, y, r, g, b);
			drawLine(x, y + 20, x, y + 14, r, g, b);
			drawLine(x, y - 20, x, y - 14, r, g, b);
		}
	}
}

void drawCircle(int x, int y, int radius, int numSegments, char r, char g, char b)
{

	GX_Begin(GX_LINESTRIP, GX_VTXFMT7, numSegments+1);

	for (int i = 0; i<=numSegments; i++)
	{
		float angle, point_x, point_y;
		angle = 2*3.14 * i/numSegments;
		point_x = (float)x + (float)radius * cos( angle );
		point_y = (float)y + (float)radius * sin( angle );

		point_x = (point_x/320)-1;
		point_y = ((point_y/240)-1)*-1;

		GX_Position2f32((float) point_x,(float) point_y);
		GX_Color4u8(r, g, b, 0xFF);
	}

	GX_End();
}

void drawLine(float x1, float y1, float x2, float y2, char r, char g, char b)
{
	x1 = (x1/320)-1;
	y1 = ((y1/240)-1) *-1;
	x2 = (x2/320)-1;
	y2 = ((y2/240)-1) *-1;
	GX_Begin(GX_LINES, GX_VTXFMT7, 2);
		GX_Position2f32((float) x1,(float) y1);
		GX_Color4u8(r, g, b, 0xFF);
		GX_Position2f32((float) x2,(float) y2);
		GX_Color4u8(r, g, b, 0xFF);
	GX_End();
}

// =============================================================================================

int gc_vout_open(void) {
	memset(GXtexture,0,sizeof(GXtexture));
	VIDEO_SetPreRetraceCallback(gc_vout_vsync);
	return 0;
}

int gx_vout_open(void) {
	new_frame = 0;
	gx_present_inflight = 0;
	VIDEO_SetPreRetraceCallback(gc_vout_vsync);
	return 0;
}

static void gc_vout_close(void) {}

static void gc_vout_flip(const void *vram, int stride, int bgr24,
			      int x, int y, int w, int h, int dims_changed) {
	if (vram == NULL) {
		memset(GXtexture,0,sizeof(GXtexture));
		if (menuActive) return;

		// Write menu/debug text on screen
		if (showFPSonScreen == FPS_SHOW)
		{
			GXColor fontColor = {150,255,150,255};
			IplFont_drawInit(fontColor);
			IplFont_drawString(10,35,fpsInfo, 1.0, false);
			#ifdef SHOW_DEBUG
			int i = 0;
			DEBUG_update();
			for (i=0;i<DEBUG_TEXT_HEIGHT;i++)
			{
				IplFont_drawString(10,(24*i+60),text[i], 0.5, false);
			}
			#endif // SHOW_DEBUG
		}
		ach_toast_draw();   /* a blanked display (a game loading) is black, and the pop-up still moves on it */

		gc_vout_render();
		return;
	}
	if (menuActive) return;

	GX_Flip(vram, stride * 2, bgr24 ? GX_TF_RGBA8 : GX_TF_RGB5A3, x, y, w, h);
}

// For old softGpu
void DoBufferSwap(void)                                // SWAP BUFFERS
{                                                      // (we don't swap... we blit only)
	static int iOldDX=0;
	static int iOldDY=0;
	long x = PSXDisplay.DisplayPosition.x;
	long y = PSXDisplay.DisplayPosition.y;
	short iDX = PreviousPSXDisplay.Range.x1 & 0xFFF8;
	if (iDX < PreviousPSXDisplay.Range.x1)
		iDX += 8;
	short iDY = PreviousPSXDisplay.DisplayMode.y;
	unsigned long long swap_t0;

	if (menuActive) return;
	swap_t0 = perf_now_us();

	if(iOldDX!=iDX || iOldDY!=iDY)
	{
		memset(GXtexture, 0, sizeof(GXtexture));
		iOldDX=iDX;iOldDY=iDY;
		backFromMenu = 1;
	}

//	if (showFPSonScreen == FPS_SHOW)
//	{
//		if(szDebugText[0] && ((time(NULL) - tStart) < 2))
//		{
//			strcpy(szDispBuf,szDebugText);
//		}
//		else
//		{
//			szDebugText[0]=0;
//			strcat(szDispBuf,szMenuBuf);
//		}
//	}

	u8 *imgPtr = (u8*)(psxVuw + ((y<<10) + x));
	if(PSXDisplay.RGB24) {
		long lPitch=iResX_Max<<1;

		if(PreviousPSXDisplay.Range.y0)                       // centering needed?
		{
			imgPtr+=PreviousPSXDisplay.Range.y0*lPitch;
			iDY-=PreviousPSXDisplay.Range.y0;
		}
		imgPtr+=PreviousPSXDisplay.Range.x0<<1;
	}

    // Check if TVMode needs to be changed (240 or 480 lines)
	if (originalMode == ORIGINALMODE_ENABLE)
	{
		backFromMenu = 0;
        switchToTVMode(iDX, iDY, 0);
	}

	GX_Flip(imgPtr, iResX_Max*2, PSXDisplay.RGB24 ? GX_TF_RGBA8 : GX_TF_RGB5A3, 0, 0, iDX, iDY);
	perf_present_tick(perf_now_us() - swap_t0);
	{ extern unsigned int ws_presents; ws_presents++; }   /* the FPS counter */
}

// For old softGpu
void DoClearFrontBuffer(void)                          // CLEAR DX BUFFER
{
	if (menuActive) return;

	//Write menu/debug text on screen
	if (showFPSonScreen == FPS_SHOW)
	{
	    GXColor fontColor = {150,255,150,255};
        IplFont_drawInit(fontColor);
		IplFont_drawString(10,35,fpsInfo, 1.0, false);
		#ifdef SHOW_DEBUG
		int i = 0;
        DEBUG_update();
        for (i=0;i<DEBUG_TEXT_HEIGHT;i++)
		{
            IplFont_drawString(10,(24*i+60),text[i], 0.5, false);
		}
		#endif // SHOW_DEBUG
	}

    gc_vout_render();
}

static void gc_vout_set_mode(int w, int h, int raw_w, int raw_h, int bpp) {
    screen_w = raw_w;
    screen_h = raw_h;

    if (menuActive) return;

    // Check if TVMode needs to be changed (240 or 480 lines)
    if (originalMode == ORIGINALMODE_ENABLE)
    {
        backFromMenu = 0;
        switchToTVMode(w, h, 0);
    }
}

extern u32 hSyncCount;
extern u32 frame_counter;
extern void gpu_state_change(int what, int cycles);

static struct rearmed_cbs gc_rearmed_cbs = {
   .pl_vout_open     = gc_vout_open,
   .pl_vout_set_mode = gc_vout_set_mode,
   .pl_vout_flip     = gc_vout_flip,
   .pl_vout_close    = gc_vout_close,
   //.mmap             = gc_mmap,
   //.munmap           = gc_munmap,
   /* from psxcounters */
   .gpu_hcnt         = &hSyncCount,
   .gpu_frame_count  = &frame_counter,
   .gpu_state_change = gpu_state_change,

   .gpu_unai = {
	   .lighting = 1,
	   .blending = 1,
   },
};

// Frame limiting/calculation routines, taken from plugin_lib.c, adapted for Wii/GC.
extern int g_emu_resetting;
static int vsync_cnt;
static int is_pal, frame_interval, frame_interval1024;
static int vsync_usec_time;
#define MAX_LAG_FRAMES 3

#define tvdiff(tv, tv_old) \
	((tv.tv_sec - tv_old.tv_sec) * 1000000 + tv.tv_usec - tv_old.tv_usec)

#define       MAXSKIP 120
#define       MAXLACE 16
static DWORD  dwLaceCnt = 0;
static BOOL   bInitCap = TRUE;
static float  fps_skip = 0;
static float  fps_cur  = 0;

static unsigned long timeGetTime()
{
    /* the same tick as src/plugins/gpu/soft/oldGpuFps.c timeGetTime(), which says why it counts from the
     * first call (the time base starts at the RTC, not at zero) */
    static unsigned long long tb0;
    unsigned long long t = (unsigned long long)gettime();
    if (!tb0) tb0 = t;
#ifdef HW_RVL
    return (unsigned)(((t - tb0) * 441869ULL) >> 28);
#else
    return (unsigned)(((t - tb0) * 662804ULL) >> 28);
#endif
}

/* Soft Timed takes the limiter the other plugins use (src/plugins/gpu/soft/oldGpuFps.c): it keeps a
 * schedule with a bounded debt (LimiterDebt) and sleeps (LimiterWait). The copy that was here
 * waited a full frame after each call whatever the frame before had cost, so a game that
 * alternates a slow and a fast vblank lost the difference every pair: Crash Bash's arena ran
 * at 0.8x on the bench Wii, about 6.6 ms of each 42 ms pair spent waiting; with this, the
 * whole session runs at 1.00x there instead of 0.91x (2026-10-02).
 * iFrameLimit 2 = the rate the core emulates (psxGetFps), which this path never set. */
void FrameCap(void);
extern int iFrameLimit;

static void SoftTimedFrameCap(void)
{
    iFrameLimit = 2;
    FrameCap();
}

static void CalcFps(void)
{
    static unsigned long _ticks_since_last_update;
    static unsigned long fps_cnt = 0;
    static unsigned long fps_tck = 1;
    {
        static unsigned long lastticks;
        static unsigned long curticks;

        curticks = timeGetTime();
        _ticks_since_last_update = curticks - lastticks;

        if (gc_rearmed_cbs.frameskip && (frameLimit[0] != FRAMELIMIT_AUTO) && _ticks_since_last_update)
            fps_skip = min(fps_skip, ((float)TIMEBASE / (float)_ticks_since_last_update + 1.0f));

        lastticks = curticks;
    }

    if (gc_rearmed_cbs.frameskip && (frameLimit[0] == FRAMELIMIT_AUTO))
    {
        static unsigned long fpsskip_cnt = 0;
        static unsigned long fpsskip_tck = 1;

        fpsskip_tck += _ticks_since_last_update;

        if (++fpsskip_cnt == 2)
        {
            fps_skip = (float)2000 / (float)fpsskip_tck;
            fps_skip += 6.0f;
            fpsskip_cnt = 0;
            fpsskip_tck = 1;
        }
    }

    fps_tck += _ticks_since_last_update;

    if (++fps_cnt == 10)
    {
        fps_cur = (float)(TIMEBASE * 10) / (float)fps_tck;

        fps_cnt = 0;
        fps_tck = 1;

    }

    {   /* the shared, unclamped counter (src/plugins/gpu/soft/oldGpuFps.c) */
        extern void ws_fps_vblank(void);
        ws_fps_vblank();
    }
}

void CheckFrameRate(void)
{
//    if (gc_rearmed_cbs.frameskip)                           // skipping mode?
//    {
//        dwLaceCnt++;                                     // -> store cnt of vsync between frames
//        if (dwLaceCnt >= MAXLACE && frameLimit[0] == FRAMELIMIT_AUTO)       // -> if there are many laces without screen toggling,
//        {                                                //    do std frame limitation
//            if (dwLaceCnt == MAXLACE) bInitCap = TRUE;
//
//            FrameCap();
//        }
//        CalcFps();        // -> calc fps display in skipping mode
//        if (fps_cur < gc_rearmed_cbs.gpu_peops.fFrameRateHz)
//            gc_rearmed_cbs.fskip_advice = 1;
//        else
//            gc_rearmed_cbs.fskip_advice = 0;
//    }
//    else                                                  // non-skipping mode:
    {
        if (frameLimit[0] == FRAMELIMIT_AUTO) SoftTimedFrameCap();             // -> do it
        if (showFPSonScreen == FPS_SHOW) CalcFps();          // -> and calc fps display
    }
}

/* called on every vsync */
void pl_frame_limit(void)
{
	static struct timeval tv_old, tv_expect;
	static int vsync_cnt_prev, drc_active_vsyncs;
	struct timeval now;
	int diff, usadj;

	if (g_emu_resetting)
		return;

    // used by P.E.Op.S. frame limit code
    CheckFrameRate();

//	vsync_cnt++;
//	gettimeofday(&now, 0);
//
//	if (now.tv_sec != tv_old.tv_sec) {
//		diff = tvdiff(now, tv_old);
//		gc_rearmed_cbs.vsps_cur = 0.0f;
//		if (0 < diff && diff < 2000000)
//			gc_rearmed_cbs.vsps_cur = 1000000.0f * (vsync_cnt - vsync_cnt_prev) / diff;
//		vsync_cnt_prev = vsync_cnt;
//
//		gc_rearmed_cbs.flips_per_sec = gc_rearmed_cbs.flip_cnt;
//		sprintf(fpsInfo, "FPS %.2f", gc_rearmed_cbs.vsps_cur);
//
//		gc_rearmed_cbs.flip_cnt = 0;
//
//		tv_old = now;
//		//new_dynarec_print_stats();
//	}
//
//	// tv_expect uses usec*1024 units instead of usecs for better accuracy
//	tv_expect.tv_usec += frame_interval1024;
//	if (tv_expect.tv_usec >= (1000000 << 10)) {
//		tv_expect.tv_usec -= (1000000 << 10);
//		tv_expect.tv_sec++;
//	}
//	diff = (tv_expect.tv_sec - now.tv_sec) * 1000000 + (tv_expect.tv_usec >> 10) - now.tv_usec;
//
//	if (diff > MAX_LAG_FRAMES * frame_interval || diff < -MAX_LAG_FRAMES * frame_interval) {
//		//printf("pl_frame_limit reset, diff=%d, iv %d\n", diff, frame_interval);
//		tv_expect = now;
//		diff = 0;
//		// try to align with vsync
//		usadj = vsync_usec_time;
//		while (usadj < tv_expect.tv_usec - frame_interval)
//			usadj += frame_interval;
//		tv_expect.tv_usec = usadj << 10;
//	}
//
//	if (frameLimit[0] == FRAMELIMIT_AUTO && diff > frame_interval) {
//		//if (vsync_enable)
//		//	VIDEO_WaitVSync();
//		//else
//			usleep(diff - frame_interval);
//	}

//	if (gc_rearmed_cbs.frameskip) {
//		if (diff < -frame_interval)
//			gc_rearmed_cbs.fskip_advice = 1;
//		else if (diff >= 0)
//			gc_rearmed_cbs.fskip_advice = 0;
//	}
}

double max_vid_fps;

void pl_timing_prepare(int is_pal_)
{
	double max_vid_fps;
	gc_rearmed_cbs.fskip_advice = 0;
	gc_rearmed_cbs.flips_per_sec = 0;
	gc_rearmed_cbs.cpu_usage = 0;

    pl_chg_psxtype(is_pal_);
}

void pl_chg_psxtype(int is_pal_)
{
	is_pal = is_pal_;
	max_vid_fps = psxGetFps();
	frame_interval = (int)(1000000.0 / max_vid_fps);
	frame_interval1024 = (int)(1000000.0 * 1024.0 / max_vid_fps);

	// used by P.E.Op.S. frame limit code
	if (PSXDisplay.Interlaced)
	{
		gc_rearmed_cbs.gpu_peops.fFrameRateHz = is_pal ? 50.00238f : 59.94146f;
	}
	else
	{
		gc_rearmed_cbs.gpu_peops.fFrameRateHz = (float)max_vid_fps;
	}

	gc_rearmed_cbs.gpu_peops.dwFrameRateTicks =
		(int) (TIMEBASE / gc_rearmed_cbs.gpu_peops.fFrameRateHz);

	//vsync_enable = !is_pal && frameLimit[0] == FRAMELIMIT_AUTO;
}

void plugin_call_rearmed_cbs(unsigned long autoDwActFixes, int cfgUseDithering)
{
	gc_rearmed_cbs.screen_centering_type_default =
		Config.hacks.gpu_centering ? 1 : 0;

	extern void LIB_GPUrearmedCallbacks(const struct rearmed_cbs *cbs);
	gc_rearmed_cbs.gpu_peops.dwActFixes = autoDwActFixes;
	gc_rearmed_cbs.gpu_peops.iUseDither = cfgUseDithering;
	gc_rearmed_cbs.frameskip = frameSkip;

	LIB_GPUrearmedCallbacks(&gc_rearmed_cbs);
}
