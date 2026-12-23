/***************************************************************************
                           gpu.c  -  description
                             -------------------
    begin                : Sun Mar 08 2009
    copyright            : (C) 1999-2009 by Pete Bernert
    email                : BlackDove@addcom.de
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

//*************************************************************************//
// History of changes:
//
// 2009/03/08 - Pete
// - generic cleanup for the Peops release
//
//*************************************************************************//

//#include "gpuStdafx.h"

//#include <mmsystem.h>
//#define _IN_GPU
#define _IN_GPU_LIB

#include <stdlib.h>
#include <malloc.h>   /* memalign */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <gccore.h>

#include "gpuExternals.h"
#include "gpuPlugin.h"
//#include "gpuDraw.h"
//#include "gpuTexture.h"
//#include "gpuPrim.h"

#include "../../../core/gpu.h" // meh
#include "../lib/gpu.h"
#include "../lib/gx_overlay.h"
#include "../soft/oldGpuFps.h"
#include "../../../wii/mem2_manager.h"
#include "../../../wii/wiiSXconfig.h"

//#include "NoPic.h"

#include "../lib/stdafx.h"

#include "../../../features/disc/database.h"
#include "../../../wii/DEBUG.h"
#include "../../../wii/MEM2.h"
#include "../../../wii/perf_prof.h"

extern int gx_vout_open(void); // src/plugins/gpu/soft/drawGX.c
// _Bool, not bool: this file sees "#define bool unsigned short" (2 bytes,
// from gpuPlugin.h/../lib/stdafx.h), but the real definition in
// src/ui/libgui/GraphicsGX.cpp is genuine C++ bool (1 byte) -- writing
// "bool" here would silently declare the wrong parameter width.
extern void switchToTVMode(short dWidth, short dHeight, _Bool retMenu);
extern void applyCopyFilter(void);   /* src/ui/libgui/GraphicsGX.cpp: Deflicker, Deflicker Level */

static short DrawSemiTrans=FALSE;
static short ly0,lx0,ly1,lx1,ly2,lx2,ly3,lx3;        // global psx vertex coords
static int   GlobalTextAddrX, GlobalTextAddrY, GlobalTextTP;
static long  GlobalTextABR,GlobalTextPAGE;
static BOOL  bUsingTWin=FALSE;
static unsigned short usMirror=0;                             // sprite mirror
static TWin_t         TWin;
static int   drawX,drawY,drawW,drawH;                 // offscreen drawing checkers
static int   iFakePrimBusy;
static BOOL  bIsFirstFrame=TRUE;

unsigned int  dwGPUVersion=0;
int           iGPUHeight=512;
int           iGPUHeightMask=511;
int           GlobalTextIL=0;
int           iTileCheat=0;

////////////////////////////////////////////////////////////////////////
// memory image of the PSX vram
////////////////////////////////////////////////////////////////////////

//unsigned char  *psxVSecure;
//unsigned char  *psxVub;
//signed   char  *psxVsb;
//unsigned short *psxVuw;
//unsigned short *psxVuw_eom;
//signed   short *psxVsw;
//unsigned int   *psxVul;
//signed   int   *psxVsl;

// macro for easy access to packet information
#define GPUCOMMAND(x) ((x>>24) & 0xff)

GLfloat         gl_z=0.0f;
BOOL            bNeedInterlaceUpdate=FALSE;
BOOL            bNeedRGB24Update=FALSE;

unsigned long   ulStatusControl[256];

////////////////////////////////////////////////////////////////////////
// global GPU vars
////////////////////////////////////////////////////////////////////////

static long     GPUdataRet;
static unsigned long gpuDataM[256];
static unsigned char gpuCommand = 0;


static long          gpuDataC = 0;
static long          gpuDataP = 0;

int             iDataWriteMode;
int             iDataReadMode;

int             lClearOnSwap;
int             lClearOnSwapColor;
//BOOL            bSkipNextFrame = FALSE;
int             iColDepth;
BOOL            bChangeRes;
BOOL            bWindowMode;

// possible psx display widths
short dispWidths[8] = {256,320,512,640,368,384,512,640};

short           imageX0,imageX1;
short           imageY0,imageY1;
BOOL            bDisplayNotSet = TRUE;
GLuint          uiScanLine=0;
//int             iUseScanLines=0;
//int             lSelectedSlot=0;
unsigned char * pGfxCardScreen=0;
int              cardTexBufSize = 0;
int             iBlurBuffer=0;
int             iScanBlend=0;
int             iRenderFVR=0;
int             iNoScreenSaver=0;
unsigned int    ulGPUInfoVals[16];
int             iRumbleVal    = 0;
int             iRumbleTime   = 0;

static unsigned char clearLargeRange = 0;
static unsigned short largeRangeX1 = 0;
static unsigned short largeRangeX2 = 0;
static unsigned short largeRangeY1 = 0;
static unsigned short largeRangeY2 = 0;

static unsigned short uploadAreaX1 = 0;
static unsigned short uploadAreaX2 = 0;
static unsigned short uploadAreaY1 = 0;
static unsigned short uploadAreaY2 = 0;

static unsigned short screenX = 0;
static unsigned short screenY = 0;
static unsigned short screenX1 = 320;
static unsigned short screenY1 = 240;
static unsigned short screenWidth = 320;
static unsigned short screenHeight = 240;
BOOL    canClearFrameBuf = FALSE;
static BOOL bDisplayNudged = FALSE;   /* the last GP1 05 moved the display within its buffer */

static BOOL    needUploadScreen = FALSE;
static BOOL    uploadedScreen = FALSE;
static BOOL    needFlipEGL = FALSE;
extern int     uploadSkippedWhileOff;                 /* gpuPrim.c UploadScreen: a load came while the display was off */
static unsigned short    RGB24Uploaded = 0;
extern u32 hSyncCount, frame_counter;   /* psxcounters.c: 0 in the picture, 240+ in the vblank (trace); vblanks */
static unsigned short    GPUupdateLace5Flg = 0;
/* Frame Skip: this skipped frame lost something the EFB needed (a drawing command went to
 * primTableSkipGx, or a 24-bit upload waited), so its picture must not be presented. */
static int     skipDropped = 0;

// When display window / display mode has just changed, PreviousPSXDisplay may be stale.
// Skip CheckAgainstScreen() once to avoid matching the wrong previous screen area.
static BOOL    skipPreviousDisplayCheckOnce = FALSE;

#define CHECK_SCREEN_INFO() { \
    screenX = PSXDisplay.DisplayPosition.x; \
    screenY = PSXDisplay.DisplayPosition.y; \
    screenWidth = PSXDisplay.DisplayModeNew.x; \
    screenHeight = PSXDisplay.DisplayModeNew.y; \
    screenX1 = screenX + screenWidth; \
    screenY1 = screenY + screenHeight; \
}

#define CLEAR_SCREEN(x0, y0, x1, y1)  (((screenY1 - 1) <= y1) && (screenY >= y0) && ((screenX1 - 1) <= x1) && (screenX >= x0))

#define INRANGE(x1, x2, y1, y2) ((y2 <= largeRangeY2) && (y1 >= largeRangeY1) && (x2 <= largeRangeX2) && (x1 >= largeRangeX1))

static short   texChgType = 0;

static void efb_reset(void);   /* efbSync.inc, used by gpuDraw.c */
static int FrontModeHiddenLoadToEfb(void);   /* gpuPrim.c, used by gpuDraw.c */
static int FrontModeEnter(void);             /* gpuPrim.c, used at the vblank */
static BOOL bFrontEnterPending = FALSE;      /* gpuDraw.c: the drawing area moved into the displayed buffer over an unshown picture */
static BOOL bHiddenRead = FALSE;             /* a texture was taken from the hidden buffer since the last present */
static void FrontModeHiddenLoadReset(void);  /* gpuPrim.c */
static inline unsigned short ReadGXRGB5A3PixelRaw(
    const unsigned char *buf, int texWidth, int px, int py);
static inline unsigned short GXRGB5A3ToPSX15(unsigned short gx);
extern GXRModeObj *vmode;     /*** Graphics Mode Object ***/

#include "gpuDraw.c"
#include "gpuTexture.c"
#include "efbSync.inc"


#include "gpuPrim.c"

static void flipEGL(void);
extern void (*ogx_draw_submitted_cb)(void);
extern void ogx_state_invalidate(void);   /* deps/opengx/gc_gl.c: the GX state cache */

/* PERF_PROF_GPUSPLIT: the parts of a present, timed from here on (perf.log "gpupres:"). */
#if PERF_PROF_GPUSPLIT
static int UploadScreen_t(int p)
{ int r; PERF_TIME(pres_upload_ticks, r = UploadScreen(p)); g_perf.pres_uploads++; return r; }
static void PrepareFullScreenUpload_t(int p)
{ PERF_TIME(pres_prep_ticks, PrepareFullScreenUpload(p)); }
static int gx_vout_render_t(short c)
{ int r; PERF_TIME(pres_vout_ticks, r = gx_vout_render(c)); return r; }
#define UploadScreen UploadScreen_t
#define PrepareFullScreenUpload PrepareFullScreenUpload_t
#define gx_vout_render gx_vout_render_t
#endif

////////////////////////////////////////////////////////////////////////
// stuff to make this a true PDK module
////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// snapshot funcs (saves screen to bitmap / text infos into file)
////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// save text infos to file
////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// GPU INIT... here starts it all (first func called by emu)
////////////////////////////////////////////////////////////////////////

#define VRAM_SIZE ((1024 * 512 * 2) + 4096)
#define VRAM_ALIGN 16
static uint16_t *vram_ptr_orig = NULL;
// The real definition (src/plugins/gpu/lib/gpulib.c) uses its own, larger VRAM_SIZE/VRAM_ALIGN
// (deliberately doubled there for an overdraw guard), so declaring a size here would
// just be a second, smaller, and wrong bound on the same object. Only &globalVram[0]
// is ever taken in this file -- never subscripted or sizeof'd -- so leave it unsized.
extern uint8_t globalVram[];
extern const unsigned globalVramSize;   /* gpulib.c: sizeof globalVram */

long CALLBACK GL_GPUinit()
{
memset(ulStatusControl,0,256*sizeof(unsigned long));

bChangeRes=FALSE;
bWindowMode=FALSE;

bKeepRatio = TRUE;
// different ways of accessing PSX VRAM

 //!!! ATTENTION !!!
 if (vram_ptr_orig == NULL)
 {
     //vram_ptr_orig = calloc(VRAM_SIZE + (VRAM_ALIGN-1), 1);
     vram_ptr_orig = (uint16_t *)&globalVram[0];
 }

psxVub = (unsigned char *)vram_ptr_orig;
//psxVsb=(signed char *)psxVub;
//psxVsw=(signed short *)psxVub;
//psxVsl=(signed long *)psxVub;
psxVuw=(unsigned short *)psxVub;
//psxVul=(unsigned long *)psxVub;

psxVuw_eom=psxVuw+1024*iGPUHeight;                    // pre-calc of end of vram

/* All of it: OpenPlugins() then points psxVuw at gpulib's gpu.vram (renderer_set_config),
 * 4 KB plus up to 63 bytes further in. A clear of this file's VRAM_SIZE ended short of
 * that VRAM's end, and the last few pixels of row 511 kept the last game's data (how many
 * moved with globalVram's alignment: 7 to 23 pixels, a different VRAM hash per build). */
memset(globalVram,0x00,globalVramSize);
memset(ulGPUInfoVals,0x00,16*sizeof(unsigned long));

//InitFrameCap();                                       // init frame rate stuff

/* Loading another game runs this again, without a power cycle, and the fields the lines
 * below do not name kept the last game's values. updateDisplayIfChangedGl copies
 * InterlacedNew and RGB24New over the reset Interlaced and RGB24, so the next game started
 * "already interlaced": its switch to interlace never raised InterlacedTest, and every
 * line of its line-by-line screen writes went to UploadScreen as a 1-row upload, which is
 * skipped (FF7 after Medievil: 132960 upload calls, 0 done; FF7 first: 554, 553). Zero the
 * lot, as at power-on, then set what this plugin wants. */
memset(&PSXDisplay, 0, sizeof(PSXDisplay));
memset(&PreviousPSXDisplay, 0, sizeof(PreviousPSXDisplay));
memset(&xrUploadArea, 0, sizeof(xrUploadArea));
memset(&xrUploadAreaIL, 0, sizeof(xrUploadAreaIL));
bNeedInterlaceUpdate = bNeedRGB24Update = FALSE;
bNeedUploadAfter = bNeedUploadTest = bNeedWriteUpload = FALSE;
needUploadScreen = uploadedScreen = skipPreviousDisplayCheckOnce = FALSE;
RGB24Uploaded = 0;
FrontModeHiddenLoadReset();
GPUupdateLace5Flg = 0;
iLastRGB24 = 0;
clearMovieGarbageFlg = clearMovieGarbageCnt = 0;

PSXDisplay.RGB24        = 0;                          // init vars
PreviousPSXDisplay.RGB24= 0;
PSXDisplay.Interlaced   = 0;
PSXDisplay.InterlacedTest=0;
PSXDisplay.DrawOffset.x = 0;
PSXDisplay.DrawOffset.y = 0;
PSXDisplay.DrawArea.x0  = 0;
PSXDisplay.DrawArea.y0  = 0;
PSXDisplay.DrawArea.x1  = 320;
PSXDisplay.DrawArea.y1  = 240;
PSXDisplay.DisplayMode.x= 320;
PSXDisplay.DisplayMode.y= 240;
PSXDisplay.Disabled     = FALSE;
PreviousPSXDisplay.Range.x0 =0;
PreviousPSXDisplay.Range.x1 =0;
PreviousPSXDisplay.Range.y0 =0;
PreviousPSXDisplay.Range.y1 =0;
PSXDisplay.Range.x0=0;
PSXDisplay.Range.x1=0;
PSXDisplay.Range.y0=0;
PSXDisplay.Range.y1=0;
PreviousPSXDisplay.DisplayPosition.x = 1;
PreviousPSXDisplay.DisplayPosition.y = 1;
PSXDisplay.DisplayPosition.x = 1;
PSXDisplay.DisplayPosition.y = 1;
PreviousPSXDisplay.DisplayModeNew.y=0;
PSXDisplay.Double=1;
GPUdataRet=0x400;

PSXDisplay.DisplayModeNew.x=0;
PSXDisplay.DisplayModeNew.y=0;

//PreviousPSXDisplay.Height = PSXDisplay.Height = 239;

iDataWriteMode = DR_NORMAL;
/* Also as at power-on: no command half received and no busy countdown left from the last
 * game, which would change how often the next game's first status polls go round. */
iDataReadMode = DR_NORMAL;
gpuCommand = 0; gpuDataC = gpuDataP = 0;
iFakePrimBusy = 0;

// Reset transfer values, to prevent mis-transfer of data
memset(&VRAMWrite,0,sizeof(VRAMLoad_t));
memset(&VRAMRead,0,sizeof(VRAMLoad_t));

// device initialised already !
//lGPUstatusRet = 0x74000000;

STATUSREG = 0x14802000;
GPUIsIdle;
GPUIsReadyForCommands;

return 0;
}


////////////////////////////////////////////////////////////////////////
// OPEN interface func: attention!
// some emus are calling this func in their main Window thread,
// but all other interface funcs (to draw stuff) in a different thread!
// that's a problem, since OGL is thread safe! Therefore we cannot
// initialize the OGL stuff right here, we simply set a "bIsFirstFrame = TRUE"
// flag, to initialize OGL on the first real draw call.
// btw, we also call this open func ourselfes, each time when the user
// is changing between fullscreen/window mode (ENTER key)
// btw part 2: in windows the plugin gets the window handle from the
// main emu, and doesn't create it's own window (if it would do it,
// some PAD or SPU plugins would not work anymore)
////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// I shot the sheriff... last function called from emu
////////////////////////////////////////////////////////////////////////

long CALLBACK GL_GPUshutdown()
{
 //if(psxVSecure) free(psxVSecure);                      // kill emulated vram memory
 //psxVSecure=0;

 if (pGfxCardScreen)
      {
          _mem2_free(pGfxCardScreen);
          pGfxCardScreen = 0;
      }

 vram_ptr_orig = NULL;

 return 0;
}

////////////////////////////////////////////////////////////////////////
// paint it black: simple func to clean up optical border garbage
////////////////////////////////////////////////////////////////////////

void PaintBlackBorders(void)
{
// short s;
// glDisable(GL_SCISSOR_TEST); glError();
// if(bTexEnabled) {glDisable(GL_TEXTURE_2D);bTexEnabled=FALSE;} glError();
// if(bOldSmoothShaded) {glShadeModel(GL_FLAT);bOldSmoothShaded=FALSE;} glError();
// if(bBlendEnable)     {glDisable(GL_BLEND);bBlendEnable=FALSE;} glError();
// glDisable(GL_ALPHA_TEST); glError();
//
// glEnable(GL_ALPHA_TEST); glError();
// glEnable(GL_SCISSOR_TEST); glError();

}

////////////////////////////////////////////////////////////////////////
// helper to draw scanlines
////////////////////////////////////////////////////////////////////////

//__inline void XPRIMdrawTexturedQuad(OGLVertex* vertex1, OGLVertex* vertex2,
//                                    OGLVertex* vertex3, OGLVertex* vertex4)
//{
//
//}

////////////////////////////////////////////////////////////////////////
// scanlines
////////////////////////////////////////////////////////////////////////

void SetScanLines(void)
{
}

////////////////////////////////////////////////////////////////////////
// blur, babe, blur (heavy performance hit for a so-so fullscreen effect)
////////////////////////////////////////////////////////////////////////


////////////////////////////////////////////////////////////////////////
// Update display (swap buffers)... called in interlaced mode on
// every emulated vsync, otherwise whenever the displayed screen region
// has been changed
////////////////////////////////////////////////////////////////////////

int iLastRGB24=0;                                      // special vars for checking when to skip two display updates
int iSkipTwo=0;

void GPUvSinc(void){
updateDisplayGl();
}

/* A flip by GP1 05 is presented once the display settings that come with it are in: PsyQ's
 * PutDispEnv writes GP1 05 and 08 together, and FF7 flips to its first 24-bit video frame
 * with 05 before 08 = 24-bit. Presented at the 05, that frame went out in 15-bit mode (green
 * blotches), and the 24-bit present from the 08 was skipped while that copy was in flight.
 * So 05 only marks it; the next GPU access other than GP1 06-08 presents it, or any present
 * that comes first takes its place. */
static int flip05Pending;
/* The same rule for GP1 03 turning the display back on after an upload was skipped while it
 * was off (5.12.2, Spyro's logos): presented at the 03, a game that turns the display on
 * before its GP1 08 = 24-bit had the hidden 24-bit picture uploaded and presented as 15-bit
 * -- FF7's opening, green again from 5.12.2 until 2026-10-21 (bisected to d9af5fa4). So 03
 * only marks it, and the mode is read when it is presented. */
static int displayOnPending;
static void displayOnPresent(void);
void updateDisplayGl(void);
static void flip05Flush(void)
{
 if (displayOnPending) displayOnPresent();   /* uploads the buffer, then presents */
 else if (flip05Pending) updateDisplayGl();
}

/* The CPU stopped (menu, chained game, reset): the menu or the next game takes the screen,
 * and a present after the menu would show an EFB the menu has used. The EFB's pixels are kept
 * first (efb_before_stop): the menu's Save State and Screenshot read VRAM. */
void GL_flip05Drop(void)
{
 flip05Pending = 0;
 displayOnPending = 0;
 efb_pic_wait = efb_pic_gaveup = 0;   /* the stop is taken: the next one may wait again */
 efb_before_stop();
}

/* Issue #19. With EfbSync auto and no history yet, a double-buffered game's displayed buffer is in
 * no snapshot: its pixels were in the EFB until the next frame was drawn over them. A stop in the
 * middle of that frame left the menu's state picture and screenshot of the displayed buffer with the
 * stale VRAM (the game's fill), and the miss turned history on for good (a GX copy per frame, about
 * 1 ms of GP time on a Wii). So a stop for the menu (menu: the menu combination, Reset, a script's
 * menuopen) runs the game on until the displayed buffer can be pictured -- the next present with
 * snapshots on, or live moved onto it -- at most EFB_PIC_WAIT_VBLANKS (gpu_pic_wait_vblank), and
 * nothing is learned. Not taken: the XFB (the TV picture) is YUV, carries the FPS text and the
 * deflicker, the menu draws into the same XFBs, and Dolphin keeps it out of RAM by default; and
 * snapshots at every present until a picture is wanted are the 1 ms a frame this avoids.
 * go() (GamecubeMain.cpp) calls this each time the CPU loop returns. 1: stop cleared, run on. */
extern volatile int stop;   /* GamecubeMain.cpp */
void PSX_display_rect(int *x, int *y, int *w, int *h, int *rgb24);   /* src/plugins/gpu/lib/oldGpu.c */

static int efb_display_would_miss(void)
{
    int x, y, w, h, rgb24;

    PSX_display_rect(&x, &y, &w, &h, &rgb24);
    if (rgb24 || (STATUSREG & GPUSTATUS_RGB24))   /* 24-bit frames are CPU uploads: no snapshot is taken of them */
        return 0;
    if (w < 1 || w > 640) w = 320;   /* as screenshot.c shot_geometry */
    if (h < 1 || h > 512) h = 240;
    return efb_would_miss(x & 1023, y & 511, w, h);
}

int gpu_menu_stop_wait(int menu)
{
    if (!menu || efb_pic_gaveup)
    {   /* another stop (a script's, the chain's end, shutdown), or the wait is over */
        efb_pic_wait = 0;
        return 0;
    }
    if (!efb_pic_wait)
    {
        if (efb_mode() != EFB_MODE_AUTO || efb_learned || !efb_display_would_miss())
            return 0;   /* the picture is there: the usual stop (history on or off, nothing to wait for) */
        efb_pic_wait = EFB_PIC_WAIT_VBLANKS;
        efb_pic_waited = 0;
    }
    stop = 0;   /* armed, or the combination still held while it waits */
    return 1;
}

/* Each vblank, after its present: the stop a waiting menu stop was held back for */
static void gpu_pic_wait_vblank(void)
{
    int ready;

    if (!efb_pic_wait)
        return;
    efb_pic_waited++;
    ready = !efb_display_would_miss();
    if (!ready && --efb_pic_wait > 0)
        return;
#ifdef PERF_PROF
    {   /* perf.log: how long the stop waited, and whether the picture is there (picture=0: gave up) */
        FILE *lf = perf_log_open();
        if (lf)
        {
            fprintf(lf, "menustop: waited=%d vblanks picture=%d vblank=%u\n",
                    efb_pic_waited, ready, (unsigned)frame_counter);
            perf_log_close(lf);
        }
    }
#endif
    if (!ready)
        efb_pic_gaveup = 1;   /* no frame came: stop as before (the picture misses, nothing is learned) */
    efb_pic_wait = 0;
    stop = 1;
}

/* Frame Skip (setting SkipFrames -> UseFrameSkip), at each frame boundary: every
 * updateDisplayGl, presented or not. When the limiter's schedule says the last vblank ended
 * behind the wall clock (FrameSkipBehind, src/plugins/gpu/soft/oldGpuFps.c), the next frame is not drawn:
 * its drawing commands go to primTableSkipGx (fills, image loads, moves, reads and E1-E6 still
 * run, and off-screen primitives still reach VRAM through OffscreenSoftDraw), a 24-bit upload
 * waits for the next drawn frame (UploadScreen), and the frame is not presented. At most
 * GX_MAX_SKIP in a row, so the picture keeps moving. A frame with fewer than GX_SKIP_DRAWS
 * drawing commands (a 15-bit video, a menu) is not worth skipping: the next one is drawn.
 * Off: bSkipNextFrame stays FALSE. */
#define GX_MAX_SKIP   3
#define GX_SKIP_DRAWS 64
static int skipRun, skipVbl, frameDraws;
static void FrameSkipGx(void)
{
 if (bSkipNextFrame && skipDropped) { skipRun++; PERF_INC(fskip_frames); }
 else skipRun = 0;
 bSkipNextFrame = UseFrameSkip && skipRun < GX_MAX_SKIP &&
                  (frameDraws >= GX_SKIP_DRAWS || PSXDisplay.RGB24) && FrameSkipBehind();
 skipDropped = 0;
 skipVbl = 0;
 frameDraws = 0;
}

void updateDisplayGl(void)                               // UPDATE DISPLAY
{
BOOL bBlur=FALSE;
extern int ogx_tex_alloc_failed;

/* A texture allocation failed (MEM2 pool full, deps/opengx ogx_tex_alloc): drop every
 * cached texture here, before this frame draws, so the pool empties; the textures are
 * rebuilt from VRAM as the frame uses them. */
if (ogx_tex_alloc_failed)
 {
  ogx_tex_alloc_failed = 0;
  ResetTextureArea(TRUE);
  PERF_INC(ogx_tex_flush);
 }

/* GxMask changed in the menu (Docs/reference/STP_BIT15.md): the cached textures were split for the
 * other mode (exact splits every texture by STP; the heuristic only semi-transparent ones) */
{
 extern char gxMask;
 if (ogx_mask_exact != (gxMask == 0))
  {
   ogx_mask_exact = gxMask == 0;
   ResetTextureArea(TRUE);
  }
}

if (flip05Pending)
 {
  flip05Pending = 0;
  skipPreviousDisplayCheckOnce = TRUE;
  FrontModeHiddenLoadFlip();          /* gpuPrim.c: a load into the buffer flipped to */
 }
UnseenLoadShow();                     /* gpuPrim.c: the display moved onto a load no screen showed */


bFakeFrontBuffer=FALSE;
bRenderFrontBuffer=FALSE;

//if(iRenderFVR)                                        // frame buffer read fix mode still active?
// {
//  iRenderFVR--;                                       // -> if some frames in a row without read access: turn off mode
//  if(!iRenderFVR) bFullVRam=FALSE;
// }

if(iLastRGB24 && iLastRGB24!=PSXDisplay.RGB24+1)      // (mdec) garbage check
 {
  iSkipTwo=2;                                         // -> skip two frames to avoid garbage if color mode changes
 }
iLastRGB24=0;

if(PSXDisplay.RGB24)// && !bNeedUploadAfter)          // (mdec) upload wanted?
 {
      PrepareFullScreenUpload(-1);
      UploadScreen(TRUE);                                 // -> the displayed buffer, from psx vram (PrepareFullScreenUpload)
  bNeedUploadTest=FALSE;
  bNeedInterlaceUpdate=FALSE;
  bNeedUploadAfter=FALSE;
  bNeedRGB24Update=FALSE;
 }
else
if(bNeedInterlaceUpdate)                              // smaller upload?
 {
     #ifdef DISP_DEBUG
     //sprintf(txtbuffer, "updateDisplayGl_2 %d %d %d %d %d %d %d %d %d\r\n", PSXDisplay.Disabled, lClearOnSwap, iZBufferDepth, PSXDisplay.Interlaced, bNeedRGB24Update, xrUploadArea.x0, xrUploadArea.x1, xrUploadArea.y0, xrUploadArea.y1);
     //writeLogFile(txtbuffer);
     #endif // DISP_DEBUG
  bNeedInterlaceUpdate=FALSE;
  xrUploadArea=xrUploadAreaIL;                        // -> upload this rect
  UploadScreen(TRUE);
 }


if(PreviousPSXDisplay.Range.x0||                      // paint black borders around display area, if needed
   PreviousPSXDisplay.Range.y0)
 PaintBlackBorders();

if(PSXDisplay.Disabled)                               // display disabled?
 {
  // moved here
  glDisable(GL_SCISSOR_TEST); glError();
  glClearColor2(0,0,0,128); glError();                 // -> clear whole backbuffer
  glClear(uiBufferBits); glError();
  glEnable(GL_SCISSOR_TEST); glError();
  gl_z=0.0f;
  bDisplayNotSet = TRUE;
  #ifdef DISP_DEBUG
  if (logFileEnabled()) {
  sprintf(txtbuffer, "updateDisplayGl Disabled\r\n");
  //DEBUG_print(txtbuffer, DBG_CDR1);
  writeLogFile(txtbuffer);
  }
  #endif // DISP_DEBUG

  //gc_vout_disabled();
  //return;
 }

if(iSkipTwo)                                          // we are in skipping mood?
 {
  iSkipTwo--;
  /* No present of the skipped picture here. 5.12.2 presented a skipped 24-bit picture at
   * the next vblank (for Spyro's logos); in FF7's opening that put out the half-switched
   * first video frame, the green frame again (bisected to d9af5fa4, 2026-10-21). Spyro's
   * logos come through GP1 03 (displayOnPending) and Gex 3's loading screen through
   * bDrawFrontBuffer, so they do not need it. */
  iDrawnSomething=0;                                  // -> simply lie about something drawn
 }

//if(iBlurBuffer && !bSkipNextFrame)                    // "blur display" activated?
// {BlurBackBuffer();bBlur=TRUE;}                       // -> blur it

// if(iUseScanLines) SetScanLines();                     // "scan lines" activated? do it

// if(usCursorActive) ShowGunCursor();                   // "gun cursor" wanted? show 'em

//if(dwActFixes&128)                                    // special FPS limitation mode?
// {
//  if(bUseFrameLimit) PCFrameCap();                    // -> ok, do it
////   if(bUseFrameSkip || ulKeybits&KEY_SHOWFPS)
//   PCcalcfps();
// }

// if(gTexPicName) DisplayPic();                         // some gpu info picture active? display it

// if(bSnapShot) DoSnapShot();                           // snapshot key pressed? cheeeese :)

// if(ulKeybits&KEY_SHOWFPS)                             // wanna see FPS?
 {
//   sprintf(szDispBuf,"%06.1f",fps_cur);
//   DisplayText();                                      // -> show it
 }

//----------------------------------------------------//
// main buffer swapping (well, or skip it)

if(iDrawnSomething && !(bSkipNextFrame && skipDropped)) flipEGL();
FrameSkipGx();

iDrawnSomething=0;

gl_z=0.0f;

//----------------------------------------------------//
// additional uploads immediatly after swapping

if(bNeedUploadAfter)                                  // upload wanted?
 {
  bNeedUploadAfter=FALSE;
  bNeedUploadTest=FALSE;
      #ifdef DISP_DEBUG
      if (logFileEnabled()) {
      sprintf(txtbuffer, "bNeedUploadAfter %d %d %d %d\r\n", xrUploadArea.x0, xrUploadArea.x1, xrUploadArea.y0, xrUploadArea.y1);
      //DEBUG_print(txtbuffer, DBG_CDR2);
      writeLogFile(txtbuffer);
      }
      #endif // DISP_DEBUG
  UploadScreen(-1);                                   // -> upload
 }

if(bNeedUploadTest)
 {
  bNeedUploadTest=FALSE;
  if(PSXDisplay.InterlacedTest &&
     //iOffscreenDrawing>2 &&
     PreviousPSXDisplay.DisplayPosition.x==PSXDisplay.DisplayPosition.x &&
     PreviousPSXDisplay.DisplayEnd.x==PSXDisplay.DisplayEnd.x &&
     PreviousPSXDisplay.DisplayPosition.y==PSXDisplay.DisplayPosition.y &&
     PreviousPSXDisplay.DisplayEnd.y==PSXDisplay.DisplayEnd.y)
   {
       #ifdef DISP_DEBUG
       if (logFileEnabled()) {
       sprintf(txtbuffer, "bNeedUploadTest %d %d %d %d\r\n", xrUploadArea.x0, xrUploadArea.x1, xrUploadArea.y0, xrUploadArea.y1);
       //DEBUG_print(txtbuffer, DBG_CDR2);
       writeLogFile(txtbuffer);
       }
       #endif // DISP_DEBUG

    PrepareFullScreenUpload(TRUE);
    UploadScreen(TRUE);
   }
 }

//----------------------------------------------------//
// rumbling (main emu pad effect)

//if(iRumbleTime)                                       // shake screen by modifying view port
// {
//  int i1=0,i2=0,i3=0,i4=0;
//
//  iRumbleTime--;
//  if(iRumbleTime)
//   {
//    i1=((rand()*iRumbleVal)/RAND_MAX)-(iRumbleVal/2);
//    i2=((rand()*iRumbleVal)/RAND_MAX)-(iRumbleVal/2);
//    i3=((rand()*iRumbleVal)/RAND_MAX)-(iRumbleVal/2);
//    i4=((rand()*iRumbleVal)/RAND_MAX)-(iRumbleVal/2);
//   }
//
//  #ifdef DISP_DEBUG
//       sprintf(txtbuffer, "iRumbleTime\r\n");
//       writeLogFile(txtbuffer);
//       #endif // DISP_DEBUG
//  glViewport(rRatioRect.left+i1,
//             iResY-(rRatioRect.top+rRatioRect.bottom)+i2,
//             rRatioRect.right+i3,
//             rRatioRect.bottom+i4); glError();
// }

//----------------------------------------------------//



// if(ulKeybits&KEY_RESETTEXSTORE) ResetStuff();         // reset on gpu mode changes? do it before next frame is filled
}

////////////////////////////////////////////////////////////////////////
// update front display: smaller update func, if something has changed
// in the frontbuffer... dirty, but hey... real men know no pain
////////////////////////////////////////////////////////////////////////

//void updateFrontDisplayGl(void)
//{
//if(PreviousPSXDisplay.Range.x0||
//   PreviousPSXDisplay.Range.y0)
// PaintBlackBorders();
//
////if(iBlurBuffer) BlurBackBuffer();
//
////if(iUseScanLines) SetScanLines();
//
//// if(usCursorActive) ShowGunCursor();
//
//bFakeFrontBuffer=FALSE;
//bRenderFrontBuffer=FALSE;
//
//// if(gTexPicName) DisplayPic();
//// if(ulKeybits&KEY_SHOWFPS) DisplayText();
//
//if(iDrawnSomething)                                   // linux:
//      flipEGL();
//
//
////if(iBlurBuffer) UnBlurBackBuffer();
//}

////////////////////////////////////////////////////////////////////////
// check if update needed
////////////////////////////////////////////////////////////////////////
void ChangeDispOffsetsXGl(void)                          // CENTER X
{
long lx,l;short sO;

if(!PSXDisplay.Range.x1) return;                      // some range given?

l=PSXDisplay.DisplayMode.x;

l*=(long)PSXDisplay.Range.x1;                         // some funky calculation
l/=2560;lx=l;l&=0xfffffff8;

if(l==PreviousPSXDisplay.Range.x1) return;            // some change?

sO=PreviousPSXDisplay.Range.x0;                       // store old

if(lx>=PSXDisplay.DisplayMode.x)                      // range bigger?
 {
  PreviousPSXDisplay.Range.x1=                        // -> take display width
   PSXDisplay.DisplayMode.x;
  PreviousPSXDisplay.Range.x0=0;                      // -> start pos is 0
 }
else                                                  // range smaller? center it
 {
  PreviousPSXDisplay.Range.x1=l;                      // -> store width (8 pixel aligned)
   PreviousPSXDisplay.Range.x0=                       // -> calc start pos
   (PSXDisplay.Range.x0-500)/8;
  if(PreviousPSXDisplay.Range.x0<0)                   // -> we don't support neg. values yet
   PreviousPSXDisplay.Range.x0=0;

  if((PreviousPSXDisplay.Range.x0+lx)>                // -> uhuu... that's too much
     PSXDisplay.DisplayMode.x)
   {
    PreviousPSXDisplay.Range.x0=                      // -> adjust start
     PSXDisplay.DisplayMode.x-lx;
    PreviousPSXDisplay.Range.x1+=lx-l;                // -> adjust width
   }
 }

if(sO!=PreviousPSXDisplay.Range.x0)                   // something changed?
 {
  bDisplayNotSet=TRUE;                                // -> recalc display stuff
 }
}

////////////////////////////////////////////////////////////////////////

void ChangeDispOffsetsYGl(void)                          // CENTER Y
{
int iT;short sO;                                      // store previous y size

if(PSXDisplay.PAL) iT=48; else iT=28;                 // different offsets on PAL/NTSC

if(PSXDisplay.Range.y0>=iT)                           // crossed the security line? :)
 {
  PreviousPSXDisplay.Range.y1=                        // -> store width
   PSXDisplay.DisplayModeNew.y;

  sO=(PSXDisplay.Range.y0-iT-4)*PSXDisplay.Double;    // -> calc offset
  if(sO<0) sO=0;

  PSXDisplay.DisplayModeNew.y+=sO;                    // -> add offset to y size, too
 }
else sO=0;                                            // else no offset

if(sO!=PreviousPSXDisplay.Range.y0)                   // something changed?
 {
  PreviousPSXDisplay.Range.y0=sO;
  bDisplayNotSet=TRUE;                                // -> recalc display stuff
 }
}

////////////////////////////////////////////////////////////////////////
// Aspect ratio of ogl screen: simply adjusting ogl view port
////////////////////////////////////////////////////////////////////////

void SetAspectRatio(void)
{
float xs,ys,s;RECT r;

if(!PSXDisplay.DisplayModeNew.x) return;
if(!PSXDisplay.DisplayModeNew.y) return;

#if 0
xs=(float)iResX/(float)PSXDisplay.DisplayModeNew.x;
ys=(float)iResY/(float)height;

s=min(xs,ys);
r.right =(int)((float)PSXDisplay.DisplayModeNew.x*s);
r.bottom=(int)((float)height*s);
if(r.right  > iResX) r.right  = iResX;
if(r.bottom > iResY) r.bottom = iResY;
if(r.right  < 1)     r.right  = 1;
if(r.bottom < 1)     r.bottom = 1;

r.left = (iResX-r.right)/2;
r.top  = (iResY-r.bottom)/2;
if(r.bottom<rRatioRect.bottom ||
   r.right <rRatioRect.right)
 {
  RECT rC;
  glClearColor2(0,0,0,128);

  if(r.right <rRatioRect.right)
   {
    rC.left=0;
    rC.top=0;
    rC.right=r.left;
    rC.bottom=iResY;
    glScissor(rC.left,rC.top,rC.right,rC.bottom);
    glClear(uiBufferBits);
    rC.left=iResX-rC.right;
    glScissor(rC.left,rC.top,rC.right,rC.bottom);

    glClear(uiBufferBits);
   }

  if(r.bottom <rRatioRect.bottom)
   {
    rC.left=0;
    rC.top=0;
    rC.right=iResX;
    rC.bottom=r.top;
    glScissor(rC.left,rC.top,rC.right,rC.bottom);

    glClear(uiBufferBits);
    rC.top=iResY-rC.bottom;
    glScissor(rC.left,rC.top,rC.right,rC.bottom);
    glClear(uiBufferBits);
   }

  bSetClip=TRUE;
  bDisplayNotSet=TRUE;
 }

rRatioRect=r;
#else
 // pcsx-rearmed hack
 //if (rearmed_get_layer_pos != NULL)
 //  rearmed_get_layer_pos(&rRatioRect.left, &rRatioRect.top, &rRatioRect.right, &rRatioRect.bottom);
  glScissor(rRatioRect.left,
           iResY-(rRatioRect.top+rRatioRect.bottom),
           rRatioRect.right,rRatioRect.bottom);
#endif

glViewport(rRatioRect.left,
           iResY-(rRatioRect.top+rRatioRect.bottom),
           rRatioRect.right,
           rRatioRect.bottom);               // init viewport
}

////////////////////////////////////////////////////////////////////////
// big ass check, if an ogl swap buffer is needed
////////////////////////////////////////////////////////////////////////

/* The EFB size 240p mode (the TVMode setting) needs for the current PlayStation display:
 * 240 lines for a display of 288 lines or fewer, 480 otherwise or with 240p off. Returns
 * TRUE when iResX/iResY changed. This used to run only when the menu's 240p button had just
 * been pressed (displayModeChanged), while GL_GPUopen() resets the size to 640x480 at every
 * game start and switchToTVMode() puts the TV in 240p whenever the setting is on: with 240p
 * saved in the settings, or on any game after the first, the EFB was drawn at 480 lines
 * for a 240-line TV mode, and the picture was garbage (a purple screen in Spyro, a
 * shifted, cropped one in Crash 3) until the button was pressed again. */
/* switchToTVMode() for the current display, counted in perf.log ("tvmode:"). */
static void SwitchTVModeForDisplay(void)
{
#ifdef PERF_PROF
 if (g_perf.tv_calls < 8)
  {
   g_perf.tv_log[g_perf.tv_calls][0] = PSXDisplay.DisplayModeNew.x;
   g_perf.tv_log[g_perf.tv_calls][1] = PSXDisplay.DisplayModeNew.y;
   g_perf.tv_log[g_perf.tv_calls][2] = (unsigned short)frame_counter;
  }
#endif
 PERF_INC(tv_calls);
 PERF_SET(tv_w, PSXDisplay.DisplayModeNew.x);
 PERF_SET(tv_h, PSXDisplay.DisplayModeNew.y);
 PERF_SET(tv_y0, PSXDisplay.Range.y0);
 PERF_SET(tv_y1, PSXDisplay.Range.y1);
 PERF_SET(tv_height, PSXDisplay.Height);
 PERF_SET(tv_double, PSXDisplay.Double);
 gx_vout_wait_idle();
 switchToTVMode(PSXDisplay.DisplayModeNew.x, PSXDisplay.DisplayModeNew.y, 0);
 gx_dither_on = -1;   /* switchToTVMode turned GX dither off (gpuPrim.c GxDitherPrim) */
}

static BOOL TVModeResolution(void)
{
 int x = 640, y = 480;
 if (originalMode == ORIGINALMODE_ENABLE && PSXDisplay.DisplayModeNew.y <= 288)
  {
   x = (PSXDisplay.DisplayModeNew.x <= 320) ? 640 : PSXDisplay.DisplayModeNew.x;
   y = 240;
  }
 displayModeChanged = 0;
 if (x == iResX && y == iResY)
  return FALSE;
 iResX = x;
 iResY = y;
 rRatioRect.right  = iResX;
 rRatioRect.bottom = iResY;
 return TRUE;
}

void updateDisplayIfChangedGl(void)
{
BOOL bUp;

if ((PSXDisplay.DisplayMode.y == PSXDisplay.DisplayModeNew.y) &&
    (PSXDisplay.DisplayMode.x == PSXDisplay.DisplayModeNew.x))
 {
  if((PSXDisplay.RGB24      == PSXDisplay.RGB24New) &&
     (PSXDisplay.Interlaced == PSXDisplay.InterlacedNew))
     return;                                          // nothing has changed? fine, no swap buffer needed

  if (PSXDisplay.RGB24 != PSXDisplay.RGB24New)
   {
    efb_before_geometry_change();
   }
 }
else                                                  // some res change?
 {
    efb_before_geometry_change();

    if (originalMode == ORIGINALMODE_ENABLE)
		SwitchTVModeForDisplay();
    TVModeResolution();   /* 240 or 480 lines, from the TVMode setting */

  glMatrixMode(GL_PROJECTION);
  glLoadIdentity(); glError();
  glOrtho(0,PSXDisplay.DisplayModeNew.x,              // -> new psx resolution
            PSXDisplay.DisplayModeNew.y, 0, -1, 1); glError();
  #ifdef DISP_DEBUG
  if (logFileEnabled()) {
  sprintf(txtbuffer, "DisplayChanged glOrtho %d %d\r\n", PSXDisplay.DisplayModeNew.x, PSXDisplay.DisplayModeNew.y);
  writeLogFile(txtbuffer);
  sprintf(txtbuffer, "DisplayChanged GX_SetScissor %d %d %d %d\r\n", rRatioRect.left,
           iResY-(rRatioRect.top+rRatioRect.bottom),
           rRatioRect.right,rRatioRect.bottom);
  writeLogFile(txtbuffer);
  }
  #endif // DISP_DEBUG
  if(bKeepRatio) SetAspectRatio();
 }

bDisplayNotSet = TRUE;                                // re-calc offsets/display area

bUp=FALSE;
if(PSXDisplay.RGB24!=PSXDisplay.RGB24New)             // clean up textures, if rgb mode change (usually mdec on/off)
 {
  PreviousPSXDisplay.RGB24=0;                         // no full 24 frame uploaded yet
  ResetTextureArea(FALSE);
  bUp=TRUE;
 }
 #ifdef DISP_DEBUG
  if (logFileEnabled()) {
  sprintf(txtbuffer, "updateDisplayIfChangedGl %d %d\r\n", PSXDisplay.RGB24, PSXDisplay.RGB24New);
  //DEBUG_print(txtbuffer, DBG_SPU3);
  writeLogFile(txtbuffer);
  }
  #endif // DISP_DEBUG

PSXDisplay.RGB24         = PSXDisplay.RGB24New;       // get new infos
PSXDisplay.DisplayMode.y = PSXDisplay.DisplayModeNew.y;
PSXDisplay.DisplayMode.x = PSXDisplay.DisplayModeNew.x;
PSXDisplay.Interlaced    = PSXDisplay.InterlacedNew;

PSXDisplay.DisplayEnd.x=                              // calc new ends
 PSXDisplay.DisplayPosition.x+ PSXDisplay.DisplayMode.x;
PSXDisplay.DisplayEnd.y=
 PSXDisplay.DisplayPosition.y+ PSXDisplay.DisplayMode.y+PreviousPSXDisplay.DisplayModeNew.y;
PreviousPSXDisplay.DisplayEnd.x=
 PreviousPSXDisplay.DisplayPosition.x+ PSXDisplay.DisplayMode.x;
PreviousPSXDisplay.DisplayEnd.y=
 PreviousPSXDisplay.DisplayPosition.y+ PSXDisplay.DisplayMode.y+PreviousPSXDisplay.DisplayModeNew.y;

ChangeDispOffsetsXGl();

if(iFrameLimit==2) SetAutoFrameCap();                 // set new fps limit vals (depends on interlace)

 if(bUp)
{
    #ifdef DISP_DEBUG
    if (logFileEnabled()) {
    sprintf(txtbuffer, "updateDisplayIfChangedGl swap buffer\r\n");
    writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG
    updateDisplayGl();                              // yeah, real update (swap buffer)
}

}

////////////////////////////////////////////////////////////////////////
// window mode <-> fullscreen mode (windows)
////////////////////////////////////////////////////////////////////////


////////////////////////////////////////////////////////////////////////
// swap update check (called by psx vsync function)
////////////////////////////////////////////////////////////////////////

//BOOL bSwapCheck(void)
//{
//static int iPosCheck=0;
//static PSXPoint_t pO;
//static PSXPoint_t pD;
//static int iDoAgain=0;
//
//if(PSXDisplay.DisplayPosition.x==pO.x &&
//   PSXDisplay.DisplayPosition.y==pO.y &&
//   PSXDisplay.DisplayEnd.x==pD.x &&
//   PSXDisplay.DisplayEnd.y==pD.y)
//     iPosCheck++;
//else iPosCheck=0;
//
//pO=PSXDisplay.DisplayPosition;
//pD=PSXDisplay.DisplayEnd;
//
//if(iPosCheck<=4) return FALSE;
//
//iPosCheck=4;
//
//if(PSXDisplay.Interlaced) return FALSE;
//
//if (bNeedInterlaceUpdate||
//    bNeedRGB24Update ||
//    bNeedUploadAfter||
//    bNeedUploadTest ||
//    iDoAgain
//   )
// {
//  iDoAgain=0;
//  if(bNeedUploadAfter)
//   iDoAgain=1;
//  if(bNeedUploadTest && PSXDisplay.InterlacedTest)
//   iDoAgain=1;
//
//  bDisplayNotSet = TRUE;
//  updateDisplayGl();
//
//  PreviousPSXDisplay.DisplayPosition.x=PSXDisplay.DisplayPosition.x;
//  PreviousPSXDisplay.DisplayPosition.y=PSXDisplay.DisplayPosition.y;
//  PreviousPSXDisplay.DisplayEnd.x=PSXDisplay.DisplayEnd.x;
//  PreviousPSXDisplay.DisplayEnd.y=PSXDisplay.DisplayEnd.y;
//  pO=PSXDisplay.DisplayPosition;
//  pD=PSXDisplay.DisplayEnd;
//
//  return TRUE;
// }
//
//return FALSE;
//}
////////////////////////////////////////////////////////////////////////
// gun cursor func: player=0-7, x=0-511, y=0-255
////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// update lace is called every VSync. Basically we limit frame rate
// here, and in interlaced mode we swap ogl display buffers.
////////////////////////////////////////////////////////////////////////

#define CALLBACK
extern void CALLBACK GPUsetframelimit(unsigned long option);
static unsigned short usFirstPos=2;

/* OverlayToastIdle (below): the pop-up's drawing while the game does not present */
#define IDLE_VBL 5
extern int ach_toast_animating(void);
static u32 lastPresentVbl;
static void OverlayToastIdle(void);

void CALLBACK GL_GPUupdateLace(void)
{
#if PERF_PROF_GPUSPLIT
    unsigned long long rcu_lf0_ = perf_now_ticks();
#endif
flip05Flush();
#if PERF_PROF_GPUSPLIT
    PERF_ADD(rcu_lace_flush_ticks, perf_now_ticks() - rcu_lf0_);
    rcu_lf0_ = perf_now_ticks();
#endif
if(!(dwActFixes&AUTO_FIX_CHRONO_CROSS))
 STATUSREG^=0x80000000;                               // interlaced bit toggle, if the CC game fix is not active (see gpuReadStatus)

    /* -1 is a sentinel no frameLimit value takes, so the limiter is always
     * applied on the first lace. It used to start at 1 == FRAMELIMIT_AUTO,
     * the default, so with AUTO from boot the compare was never true and
     * GPUsetframelimit() never ran: this plugin then inherited whatever
     * UseFrameLimit the previous plugin's close left behind (0), and ran
     * unthrottled at ~180% while the FPS display sat clamped at 59.94. */
    static char oldframeLimit = -1;

    if ( frameLimit[0] != oldframeLimit)
        GPUsetframelimit(0);
    oldframeLimit = frameLimit[0];
    UseFrameSkip = frameSkip;   /* GPUsetframelimit latches it only when the limit changes:
                                 * the menu and a chain line's SkipFrames= would not reach it */

 GxCheckFrameRate();                                  // src/plugins/gpu/soft/oldGpuFps.c
#if PERF_PROF_GPUSPLIT
    PERF_ADD(rcu_lace_limit_ticks, perf_now_ticks() - rcu_lf0_);
    rcu_lf0_ = perf_now_ticks();
#endif

//if(iOffscreenDrawing==4)                              // special check if high offscreen drawing is on
// {
//  if(bSwapCheck()) return;
// }

if(PSXDisplay.Interlaced)                             // interlaced mode?
 {
  if(PSXDisplay.DisplayMode.x>0 && PSXDisplay.DisplayMode.y>0)
   {
       #ifdef DISP_DEBUG
       if (logFileEnabled()) {
       sprintf ( txtbuffer, "GPUupdateLace1 %d %x\r\n", iDrawnSomething, RGB24Uploaded);
       writeLogFile ( txtbuffer );
       }
       #endif // DISP_DEBUG
       updateDisplayGl();                                  // -> swap buffers (new frame)
   }
 }
else if(usFirstPos==1)                                // initial updates (after startup)
 {
     #ifdef DISP_DEBUG
    if (logFileEnabled()) {
    sprintf ( txtbuffer, "GPUupdateLace3\r\n");
    writeLogFile ( txtbuffer );
    }
    #endif // DISP_DEBUG
  updateDisplayGl();
 }
 else
 {
     #ifdef DISP_DEBUG
     if (logFileEnabled()) {
     sprintf ( txtbuffer, "GPUupdateLace5 %x %d %d %d %x\r\n", iDrawnSomething, PSXDisplay.Interlaced, PSXDisplay.Disabled, PSXDisplay.InterlacedTest, RGB24Uploaded);
     writeLogFile ( txtbuffer );
     }
     #endif // DISP_DEBUG
     GPUupdateLace5Flg = 0;
     {
     /* A 24-bit picture the game changes with image loads and never flips (Spyro's logos
      * fade in and change while the display start stays put): once the display has not
      * flipped for 8 vblanks, present each vblank that brought a whole new picture (0x1/0x2:
      * a load reaching the right edge; an MDEC frame's earlier slices set only 0x4/0x8, and
      * presenting those made Frogger's and MediEvil's movies black). A movie flips
      * every 2-4 vblanks and never gets here: a vblank present between its frames showed
      * black (Frogger, MediEvil -- the EFB is cleared after a 24-bit present). */
     static int still_vbl;
     static PSXPoint_t rgb24_pos;
     if (PSXDisplay.DisplayPosition.x != rgb24_pos.x || PSXDisplay.DisplayPosition.y != rgb24_pos.y)
      { rgb24_pos = PSXDisplay.DisplayPosition; still_vbl = 0; }
     else if (still_vbl < 1000)
      still_vbl++;
     if (PSXDisplay.RGB24 && (RGB24Uploaded & 0x3) && !PSXDisplay.Disabled && still_vbl >= 8)
      updateDisplayGl();
     /* Frame Skip: a game that stops flipping (it draws where it displays, or shows a still)
      * gets its drawing back within a few vblanks */
     if (bSkipNextFrame && (bDrawFrontBuffer || ++skipVbl > 8))
      { bSkipNextFrame = FALSE; PERF_INC(fskip_guard); }
     /* The 15-bit still: a load into the displayed buffer waits for the next swap
      * (bNeedUploadAfter), and a game that shows a still without drawing or flipping never
      * swaps (Spyro 3's Universal logo: loaded into both buffers at each fade step, then
      * 160 vblanks with no draw and no flip -- black under OpenGX). Once the display has
      * not moved for 8 vblanks, upload the displayed buffer and present it, as a CRT
      * shows VRAM. */
     int stillUp = 0;
     if (!PSXDisplay.RGB24 && bNeedUploadAfter && !PSXDisplay.Disabled && !bDrawFrontBuffer && still_vbl >= 8)
      {
       bNeedUploadAfter = FALSE;
       PrepareFullScreenUpload(TRUE);
       UploadScreen(TRUE);
       stillUp = 1;
      }
     int fullUp = (CheckFullScreenUpload() ? 1 : 0) | stillUp;
     /* vramio F1, one per vblank: x,y display, w,h draw offset, a = iDrawnSomething,
      * b = 1 full-screen upload, 2 a present was pending, 4 presented here, 8 drawing into
      * the displayed buffer */
     /* Drawing into the displayed buffer began while the EFB held a picture drawn into the other
      * one and not shown (Ape Escape's CRT turn-on: the new scene, then thin strips of it into
      * the displayed buffer). No flip came, so this vblank would show that picture whole. */
     if (bFrontEnterPending)
      {
       bFrontEnterPending = FALSE;
       /* the drawing area as it is now, not as the last primitive's setup saw it */
       if (bDrawFrontBuffer && bHiddenRead &&
           PSXDisplay.DrawArea.x0 >= PSXDisplay.DisplayPosition.x && PSXDisplay.DrawArea.x0 < PSXDisplay.DisplayEnd.x &&
           PSXDisplay.DrawArea.y0 >= PSXDisplay.DisplayPosition.y && PSXDisplay.DrawArea.y0 < PSXDisplay.DisplayEnd.y)
        FrontModeEnter();
      }
     int why = fullUp | (needFlipEGL == TRUE ? 2 : 0) | (bDrawFrontBuffer ? 8 : 0);
     int drawn = iDrawnSomething;
     /* drawing into the displayed buffer: no flip will come, so what was drawn is shown
      * at the vblank (as a CRT scans VRAM out). Not for a 24-bit display: its picture
      * reaches the EFB only as the upload at each flip, and the present after that clears
      * the EFB, so a vblank present showed the game's tiles over black between the video's
      * frames (FF7's opening video flashed black on every other frame, since ec16be0). */
     if (fullUp || (needFlipEGL == TRUE && (iDrawnSomething & 0x1) == 0) ||
         (bDrawFrontBuffer && !PSXDisplay.RGB24 && (iDrawnSomething & 0x11)))
     {
         GPUupdateLace5Flg = 1;
         flipEGL();
         iDrawnSomething = 0;
         why |= 4;
     }
      perf_vram_event(0xF1, PSXDisplay.DisplayPosition.x, PSXDisplay.DisplayPosition.y,
                      PSXDisplay.GDrawOffset.x, PSXDisplay.GDrawOffset.y, drawn, why);
      }
  }
#if PERF_PROF_GPUSPLIT
    PERF_ADD(rcu_lace_flip_ticks, perf_now_ticks() - rcu_lf0_);
#endif
    if (frame_counter - lastPresentVbl >= IDLE_VBL && ach_toast_animating())
        OverlayToastIdle();
    gpu_pic_wait_vblank();   /* a stop for the menu waiting for this frame (issue #19) */
}

////////////////////////////////////////////////////////////////////////
// process read request from GPU status register
////////////////////////////////////////////////////////////////////////

unsigned long CALLBACK GL_GPUreadStatus(void)
{
if(dwActFixes&AUTO_FIX_CHRONO_CROSS)                                 // CC game fix
 {
  static int iNumRead=0;
  if((iNumRead++)==2)
   {
    iNumRead=0;
    STATUSREG^=0x80000000;                            // interlaced bit toggle... we do it on every second read status... needed by some games (like ChronoCross)
   }
 }

if(iFakePrimBusy)                                     // 27.10.2007 - emulating some 'busy' while drawing... pfff... not perfect, but since our emulated dma is not done in an extra thread...
 {
  iFakePrimBusy--;

  if(iFakePrimBusy&1)                                 // we do a busy-idle-busy-idle sequence after/while drawing prims
   {
    GPUIsBusy;
    GPUIsNotReadyForCommands;
   }
  else
   {
    GPUIsIdle;
    GPUIsReadyForCommands;
   }
 }

return STATUSREG;
}

////////////////////////////////////////////////////////////////////////
// processes data send to GPU status register
// these are always single packet commands.
////////////////////////////////////////////////////////////////////////

/* PERF_PROF_GPUSPLIT times GP1 and GPUREAD through wrappers named like the entry points,
 * which keep the entry points own names, so the plugin table and every caller use them. */
static void GL_GPUwriteStatus_(unsigned long gdata);
static unsigned long GL_GPUreadData_(void);
/* PERF_PROF_GPUSPLIT: the three things a display flip does, timed from here on. */
#if PERF_PROF_GPUSPLIT
static void updateDisplayGl_t(void)
{ PERF_TIME(flip_present_ticks, updateDisplayGl()); g_perf.flip_presents++; }
#define updateDisplayGl updateDisplayGl_t
#endif
/* The display came back on after a skipped upload (GP1 03, displayOnPending): upload the
 * displayed buffer in the mode it has now, and present it. */
static void displayOnPresent(void)
{
 displayOnPending = 0;
 if (PSXDisplay.RGB24)
  RGB24Uploaded |= 0x1;                               /* updateDisplayGl uploads a 24-bit display */
 else
  {
   PrepareFullScreenUpload(TRUE);
   UploadScreen(TRUE);
  }
 updateDisplayGl();
}
void CALLBACK GL_GPUwriteStatus(unsigned long gdata)
{
#if PERF_PROF_GPUSPLIT
 PERF_TIME(gpu_gp1_ticks, GL_GPUwriteStatus_(gdata));
 g_perf.gpu_gp1_calls++;
#else
 GL_GPUwriteStatus_(gdata);
#endif
}
unsigned long CALLBACK GL_GPUreadData(void)
{
 unsigned long r;
#if PERF_PROF_GPUSPLIT
 PERF_TIME(gpu_read_ticks, r = GL_GPUreadData_());
 g_perf.gpu_read_calls++;
#else
 r = GL_GPUreadData_();
#endif
 return r;
}

static void GL_GPUwriteStatus_(unsigned long gdata)
{
unsigned long lCommand=(gdata>>24)&0xff;

if(bIsFirstFrame) GLinitialize(NULL, NULL);           // real ogl startup (needed by some emus)

if (lCommand < 0x06 || lCommand > 0x08) flip05Flush();

ulStatusControl[lCommand]=gdata;

switch(lCommand)
 {
  //--------------------------------------------------//
  // reset gpu
  case 0x00:
   memset(ulGPUInfoVals,0x00,16*sizeof(unsigned long));
   lGPUstatusRet=0x14802000;
   PSXDisplay.Disabled=1;
   iDataWriteMode=iDataReadMode=DR_NORMAL;
   PSXDisplay.DrawOffset.x=PSXDisplay.DrawOffset.y=0;
   drawX=drawY=0;drawW=drawH=0;
   sSetMask=0;lSetMask=0;bCheckMask=FALSE;iSetMask=0;
   usMirror=0;
   GlobalTextAddrX=0;GlobalTextAddrY=0;
   GlobalTextTP=0;GlobalTextABR=0;
   PSXDisplay.RGB24=FALSE;
   PSXDisplay.Interlaced=FALSE;
   bUsingTWin = FALSE;
   return;

  // dis/enable display
  case 0x03:
   PreviousPSXDisplay.Disabled = PSXDisplay.Disabled;
   PSXDisplay.Disabled = (gdata & 1);
   perf_prim_trace(0xF3, 0, 0, gdata, (int)(gdata & 1), 0, (int)hSyncCount, 0);   /* F3 = display on (0) / off (1); x1 = scanline */

   if(PSXDisplay.Disabled)
        STATUSREG|=GPUSTATUS_DISPLAYDISABLED;
   else STATUSREG&=~GPUSTATUS_DISPLAYDISABLED;

   /* The display comes back on after an upload was skipped while it was off: a picture
    * loaded with the display off (Spyro's Sony and Universal logos, Gex 3's loading screen:
    * display off, image load, 24-bit mode, display on, then no flip and nothing drawn) never
    * reached the EFB and nothing presented it -- black until the game drew again. Upload the
    * displayed buffer from VRAM and present it -- once the mode that comes with it is in
    * (displayOnPending, see flip05Pending). */
   if (PreviousPSXDisplay.Disabled && !PSXDisplay.Disabled && uploadSkippedWhileOff)
    {
     uploadSkippedWhileOff = 0;
     displayOnPending = 1;
    }
   else if (iOffscreenDrawing==4 &&
        PreviousPSXDisplay.Disabled &&
       !(PSXDisplay.Disabled))
    {

     if(!PSXDisplay.RGB24)
      {
       PrepareFullScreenUpload(TRUE);
       #ifdef DISP_DEBUG
       if (logFileEnabled()) {
       sprintf(txtbuffer, "dis/enable display %d %d %d %d\r\n", xrUploadArea.x0, xrUploadArea.x1, xrUploadArea.y0, xrUploadArea.y1);
       //DEBUG_print(txtbuffer, DBG_CDR2);
       writeLogFile(txtbuffer);
       }
       #endif // DISP_DEBUG
       UploadScreen(TRUE);
       updateDisplayGl();
      }
    }

   return;

  // setting transfer mode
  case 0x04:
   gdata &= 0x03;                                     // only want the lower two bits

   iDataWriteMode=iDataReadMode=DR_NORMAL;
   if(gdata==0x02) iDataWriteMode=DR_VRAMTRANSFER;
   if(gdata==0x03) iDataReadMode =DR_VRAMTRANSFER;

   STATUSREG&=~GPUSTATUS_DMABITS;                     // clear the current settings of the DMA bits
   STATUSREG|=(gdata << 29);                          // set the DMA bits according to the received data

   return;

  // setting display position
  case 0x05:
   perf_prim_trace(0xF5, 0, 0, gdata, (int)(gdata & 0x3ff), (int)((gdata >> 10) & 0x1ff), (int)hSyncCount, 0);
   {
    short sx=(short)(gdata & 0x3ff);
    short sy;

    if(iGPUHeight==1024)
     {
      if(dwGPUVersion==2)
           sy = (short)((gdata>>12)&0x3ff);
      else sy = (short)((gdata>>10)&0x3ff);
     }
    else sy = (short)((gdata>>10)&0x3ff);             // really: 0x1ff, but we adjust it later

    if (sy & 0x200)
     {
      sy|=0xfc00;
      PreviousPSXDisplay.DisplayModeNew.y=sy/PSXDisplay.Double;
      sy=0;
     }
    else PreviousPSXDisplay.DisplayModeNew.y=0;

    if(sx>1000) sx=0;

    if(usFirstPos)
     {
      usFirstPos--;
      if(usFirstPos)
       {
        efb_before_geometry_change();

        PreviousPSXDisplay.DisplayPosition.x = sx;
        PreviousPSXDisplay.DisplayPosition.y = sy;
        PSXDisplay.DisplayPosition.x = sx;
        PSXDisplay.DisplayPosition.y = sy;

       }
     }

     {
      if((!PSXDisplay.Interlaced) &&
         PSXDisplay.DisplayPosition.x == sx  &&
         PSXDisplay.DisplayPosition.y == sy)
       return;
      efb_before_geometry_change();

      PreviousPSXDisplay.DisplayPosition.x = PSXDisplay.DisplayPosition.x;
      PreviousPSXDisplay.DisplayPosition.y = PSXDisplay.DisplayPosition.y;
      PSXDisplay.DisplayPosition.x = sx;
      PSXDisplay.DisplayPosition.y = sy;

      /* A move by less than half the display is the same buffer nudged, not a flip
       * (UploadWentToDisplay uses the same test). The GX draw origin is the previous
       * position: left there, CTR (BIOS display y 2, the game's 0) had every load and
       * move into its displayed buffer drawn 2 lines high in the EFB, and VRAM rows
       * 216-217 (font textures) shown as a strip of noise along the bottom. Not for an
       * interlaced display: its InterlacedTest countdown below needs Previous != current.
       * bDisplayNudged keeps the vblank present for drawing into the displayed buffer
       * (bDrawFrontBuffer), which a nudge got before through Previous != current. */
      bDisplayNudged = !PSXDisplay.Interlaced &&
          abs(sx - PreviousPSXDisplay.DisplayPosition.x) * 2 < PSXDisplay.DisplayMode.x &&
          abs(sy - PreviousPSXDisplay.DisplayPosition.y) * 2 < PSXDisplay.DisplayMode.y;
      if (bDisplayNudged)
       {
        PreviousPSXDisplay.DisplayPosition.x = sx;
        PreviousPSXDisplay.DisplayPosition.y = sy;
       }
     }

    PSXDisplay.DisplayEnd.x=
     PSXDisplay.DisplayPosition.x+ PSXDisplay.DisplayMode.x;
    PSXDisplay.DisplayEnd.y=
     PSXDisplay.DisplayPosition.y+ PSXDisplay.DisplayMode.y+PreviousPSXDisplay.DisplayModeNew.y;

    PreviousPSXDisplay.DisplayEnd.x=
     PreviousPSXDisplay.DisplayPosition.x+ PSXDisplay.DisplayMode.x;
    PreviousPSXDisplay.DisplayEnd.y=
     PreviousPSXDisplay.DisplayPosition.y+ PSXDisplay.DisplayMode.y+PreviousPSXDisplay.DisplayModeNew.y;


    bDisplayNotSet = TRUE;

    if (!(PSXDisplay.Interlaced))
     {
         #ifdef DISP_DEBUG
         if (logFileEnabled()) {
         sprintf(txtbuffer, "settingDispInfo05 %d %d %d %d\r\n", PSXDisplay.DisplayPosition.x, PSXDisplay.DisplayPosition.y, PSXDisplay.DisplayMode.x * PSXDisplay.Range.x1 / 2560, PSXDisplay.Height);
         //DEBUG_print(txtbuffer, DBG_CDR2);
         writeLogFile(txtbuffer);
         }
         #endif // DISP_DEBUG
         CHECK_SCREEN_INFO();

         /* vramio F5: x,y new display, w,h draw offset, a = iDrawnSomething,
          * b = 1 presented (updateDisplayGl) */
         if (GPUupdateLace5Flg && (iDrawnSomething & ~0x4) == 0)
         {
             perf_vram_event(0xF5, sx, sy, PSXDisplay.GDrawOffset.x, PSXDisplay.GDrawOffset.y, iDrawnSomething, 0);
         }
         else
         {
             perf_vram_event(0xF5, sx, sy, PSXDisplay.GDrawOffset.x, PSXDisplay.GDrawOffset.y, iDrawnSomething, 1);
             flip05Pending = 1;
         }
     }
    else
    if(PSXDisplay.InterlacedTest &&
       ((PreviousPSXDisplay.DisplayPosition.x != PSXDisplay.DisplayPosition.x)||
        (PreviousPSXDisplay.DisplayPosition.y != PSXDisplay.DisplayPosition.y)))
     PSXDisplay.InterlacedTest--;

    return;
   }

  // setting width
  case 0x06:
   perf_prim_trace(0xF6, 0, 0, gdata, (int)(gdata & 0xfff), (int)((gdata >> 12) & 0xfff), 0, 0);
   {
    short oldRangeX0 = PSXDisplay.Range.x0;
    short oldRangeX1 = PSXDisplay.Range.x1;

    PSXDisplay.Range.x0=gdata & 0x7ff;      //0x3ff;
    PSXDisplay.Range.x1=(gdata>>12) & 0xfff;//0x7ff;

    PSXDisplay.Range.x1-=PSXDisplay.Range.x0;

    if (oldRangeX0 != PSXDisplay.Range.x0 ||
        oldRangeX1 != PSXDisplay.Range.x1)
        efb_before_geometry_change();

    CHECK_SCREEN_INFO();
    #ifdef DISP_DEBUG
      if (logFileEnabled()) {
      sprintf(txtbuffer, "settingDispInfo06 width %d %d\r\n", screenWidth, screenHeight);
      writeLogFile(txtbuffer);
      }
      #endif // DISP_DEBUG
    ChangeDispOffsetsXGl();


    return;
   }

  // setting height
  case 0x07:
   perf_prim_trace(0xF7, 0, 0, gdata, (int)(gdata & 0x3ff), (int)((gdata >> 10) & 0x3ff), 0, 0);
   {

    PreviousPSXDisplay.Height = PSXDisplay.Height;

    PSXDisplay.Range.y0=gdata & 0x3ff;
    PSXDisplay.Range.y1=(gdata>>10) & 0x3ff;

    PSXDisplay.Height = PSXDisplay.Range.y1 -
                        PSXDisplay.Range.y0 +
                        PreviousPSXDisplay.DisplayModeNew.y;

    if (PreviousPSXDisplay.Height != PSXDisplay.Height)
     {
      efb_before_geometry_change();

      PSXDisplay.DisplayModeNew.y=PSXDisplay.Height*PSXDisplay.Double;
      ChangeDispOffsetsYGl();

      #ifdef DISP_DEBUG
      if (logFileEnabled()) {
      sprintf(txtbuffer, "settingDispInfo07 height %d %d\r\n", screenWidth, screenHeight);
      writeLogFile(txtbuffer);
      }
      #endif // DISP_DEBUG
      CHECK_SCREEN_INFO();

      skipPreviousDisplayCheckOnce = TRUE;
      updateDisplayIfChangedGl();

     }

    return;
   }

  // setting display infos
  case 0x08:
   perf_prim_trace(0xF8, 0, 0, gdata, 0, 0, (int)hSyncCount, 0);   /* x1 = scanline: 0 in the picture, 240+ in the vblank */
   {

    efb_before_geometry_change();

    PSXDisplay.DisplayModeNew.x = dispWidths[(gdata & 0x03) | ((gdata & 0x40) >> 4)];

   if (gdata&0x04) PSXDisplay.Double=2;
   else            PSXDisplay.Double=1;
   PSXDisplay.DisplayModeNew.y = PSXDisplay.Height*PSXDisplay.Double;

   ChangeDispOffsetsYGl();

   PSXDisplay.PAL           = (gdata & 0x08)?TRUE:FALSE; // if 1 - PAL mode, else NTSC
   PSXDisplay.RGB24New      = (gdata & 0x10)?TRUE:FALSE; // if 1 - TrueColor
   PSXDisplay.InterlacedNew = ((gdata & 0x24) ^ 0x24)?FALSE:TRUE; // if 0 - Interlace

   STATUSREG&=~GPUSTATUS_WIDTHBITS;                   // clear the width bits

   STATUSREG|=
              (((gdata & 0x03) << 17) |
              ((gdata & 0x40) << 10));                // set the width bits

   PreviousPSXDisplay.InterlacedNew=FALSE;
   if (PSXDisplay.InterlacedNew)
    {
     if(!PSXDisplay.Interlaced)
      {
       PSXDisplay.InterlacedTest=2;
       PreviousPSXDisplay.DisplayPosition.x = PSXDisplay.DisplayPosition.x;
       PreviousPSXDisplay.DisplayPosition.y = PSXDisplay.DisplayPosition.y;
       PreviousPSXDisplay.InterlacedNew=TRUE;
      }

     STATUSREG|=GPUSTATUS_INTERLACED;
    }
   else
    {
     PSXDisplay.InterlacedTest=0;
     STATUSREG&=~GPUSTATUS_INTERLACED;
    }

   if (PSXDisplay.PAL)
        STATUSREG|=GPUSTATUS_PAL;
   else STATUSREG&=~GPUSTATUS_PAL;

   if (PSXDisplay.Double==2)
        STATUSREG|=GPUSTATUS_DOUBLEHEIGHT;
   else STATUSREG&=~GPUSTATUS_DOUBLEHEIGHT;

   if (PSXDisplay.RGB24New)
        STATUSREG|=GPUSTATUS_RGB24;
   else STATUSREG&=~GPUSTATUS_RGB24;

     CHECK_SCREEN_INFO();
     #ifdef DISP_DEBUG
     if (logFileEnabled()) {
     sprintf(txtbuffer, "settingDispInfo08 %d %d %d %d\r\n", PSXDisplay.DisplayPosition.x, PSXDisplay.DisplayPosition.y, screenWidth, screenHeight);
     writeLogFile(txtbuffer);
     }
     #endif // DISP_DEBUG

   skipPreviousDisplayCheckOnce = TRUE;
   updateDisplayIfChangedGl();


   return;
   }

  //--------------------------------------------------//
  // ask about GPU version and other stuff
  case 0x10:

   gdata&=0xff;

   switch(gdata)
    {
     case 0x02:
      GPUdataRet=ulGPUInfoVals[INFO_TW];              // tw infos
      return;
     case 0x03:
      GPUdataRet=ulGPUInfoVals[INFO_DRAWSTART];       // draw start
      return;
     case 0x04:
      GPUdataRet=ulGPUInfoVals[INFO_DRAWEND];         // draw end
      return;
     case 0x05:
     case 0x06:
      GPUdataRet=ulGPUInfoVals[INFO_DRAWOFF];         // draw offset
      return;
     case 0x07:
      if(dwGPUVersion==2)
           GPUdataRet=0x01;
      else GPUdataRet=0x02;                           // gpu type
      return;
     case 0x08:
     case 0x0F:                                       // some bios addr?
      GPUdataRet=0xBFC03720;
      return;
    }
   return;
  //--------------------------------------------------//
 }
}

////////////////////////////////////////////////////////////////////////
// vram read/write helpers
////////////////////////////////////////////////////////////////////////

BOOL bNeedWriteUpload=FALSE;

/* The lowest and highest pixel the current CPU->VRAM transfer changed (the copy loop in
 * GL_GPUwriteDataMem); none while cmax is NULL. CheckWriteUpdate uses them. */
unsigned short *vw_cmin = (unsigned short *)~(uintptr_t)0, *vw_cmax = NULL;
int vw_tracked = 1;   /* 0: some of the transfer ran without noting changes: take it whole */

#if PERF_PROF_GPUSPLIT
static unsigned vw_changed;   /* pixels the current CPU->VRAM transfer changed */
static void vw_dirty(const unsigned short *p)   /* grow the changed-pixel box (FF7 probe) */
{
 int o = (int)(p - psxVuw), x = o & 1023, y = o >> 10;
 if (g_perf.vw_dx1 <= g_perf.vw_dx0) { g_perf.vw_dx0 = x; g_perf.vw_dy0 = y; g_perf.vw_dx1 = x + 1; g_perf.vw_dy1 = y + 1; return; }
 if (x < g_perf.vw_dx0) g_perf.vw_dx0 = x;
 if (y < g_perf.vw_dy0) g_perf.vw_dy0 = y;
 if (x + 1 > g_perf.vw_dx1) g_perf.vw_dx1 = x + 1;
 if (y + 1 > g_perf.vw_dy1) g_perf.vw_dy1 = y + 1;
}
#endif

static __inline void FinishedVRAMWrite(void)
{
#if PERF_PROF_GPUSPLIT
 if (vw_changed) g_perf.vload_changed++; else g_perf.vload_same++;
 g_perf.vload_px_changed += vw_changed;
 vw_changed = 0;
#endif
#if PERF_PROF_GPUSPLIT
 unsigned long long fv_t0_ = perf_now_ticks();
 g_perf.gpu_vramfin_calls++;
#endif
 efb_cpu_write(VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height);   /* efbSync.inc */

 if(bNeedWriteUpload)
  {
   bNeedWriteUpload=FALSE;
#if PERF_PROF_GPUSPLIT
   { unsigned long long cw_t0_ = perf_now_ticks();
#endif
   CheckWriteUpdate();
#if PERF_PROF_GPUSPLIT
   g_perf.gpu_cwu_ticks += perf_now_ticks() - cw_t0_; }
#endif
  }
 vw_cmin = (unsigned short *)~(uintptr_t)0;   /* the next transfer starts with none */
 vw_cmax = NULL;
 vw_tracked = 1;

 // set register to NORMAL operation
 iDataWriteMode = DR_NORMAL;

 // reset transfer values, to prevent mis-transfer of data
 VRAMWrite.ColsRemaining = 0;
 VRAMWrite.RowsRemaining = 0;
#if PERF_PROF_GPUSPLIT
 g_perf.gpu_vramfin_ticks += perf_now_ticks() - fv_t0_;
#endif
}

static __inline void FinishedVRAMRead(void)
{
 // set register to NORMAL operation
 iDataReadMode = DR_NORMAL;
 // reset transfer values, to prevent mis-transfer of data
 VRAMRead.x = 0;
 VRAMRead.y = 0;
 VRAMRead.Width = 0;
 VRAMRead.Height = 0;
 VRAMRead.ColsRemaining = 0;
 VRAMRead.RowsRemaining = 0;

 // indicate GPU is no longer ready for VRAM data in the STATUS REGISTER
 STATUSREG&=~GPUSTATUS_READYFORVRAM;
}

////////////////////////////////////////////////////////////////////////
// vram read check ex (reading from card's back/frontbuffer if needed...
// slow!)
////////////////////////////////////////////////////////////////////////

void CheckVRamReadEx(int x, int y, int dx, int dy)
{
    #ifdef DISP_DEBUG
    //sprintf(txtbuffer, "CheckVRamReadEx  \r\n");
    //DEBUG_print(txtbuffer, DBG_CORE2);
    #endif // DISP_DEBUG
}

////////////////////////////////////////////////////////////////////////
// vram read check (reading from card's back/frontbuffer if needed...
// slow!)
////////////////////////////////////////////////////////////////////////

// don't do GL vram read
//void CheckVRamRead(int x, int y, int dx, int dy, bool bFront)
//{
//}

void RestoreDispCopyInfo(void)
{
    /* The mode on the TV now: in 240p that is switchToTVMode()'s, not the menu's vmode,
     * which put the display copy back to 480 lines after every EFB capture. The source goes
     * first, because GX_SetDispCopyYScale() reads its height. */
    GXRModeObj *m = gx_tv_mode();
    GX_SetDispCopySrc(0,0,m->fbWidth,m->efbHeight);
    float yscale = GX_GetYScaleFactor(m->efbHeight,m->xfbHeight);
    GX_SetDispCopyYScale(yscale);   /* its return value is wrong in libogc v3.1.0 (GraphicsGX.cpp switchToTVMode) */
    GX_SetScissor(0,0,m->fbWidth,m->efbHeight);
    GX_SetDispCopyDst(VIDEO_PadFramebufferWidth(m->fbWidth),m->xfbHeight);
    // Honour the user's Deflicker setting rather than forcing it on: this runs
    // after every EFB snapshot capture in the VRAM-readback path, i.e. during
    // gameplay, so hardcoding GX_TRUE here silently re-enabled deflicker on
    // this plugin whenever a readback happened. (GraphicsGX.cpp deliberately
    // forces GX_TRUE for menu / return-to-menu contexts -- that stays as is.)
    applyCopyFilter();
    GX_SetFieldMode(m->field_rendering,((m->viHeight==2*m->xfbHeight)?GX_ENABLE:GX_DISABLE));
}

static inline unsigned short ReadGXRGB5A3PixelRaw(const unsigned char* buf, int texWidth, int px, int py)
{
    int blocksPerRow = texWidth >> 2;
    int blockIndex   = (py >> 2) * blocksPerRow + (px >> 2);
    int blockOffset  = blockIndex << 5;
    int pixelOffset  = (((py & 3) << 2) + (px & 3)) << 1;

    const unsigned char* p = buf + blockOffset + pixelOffset;

    return (unsigned short)(((unsigned short)p[0] << 8) | (unsigned short)p[1]);
}

static inline unsigned short GXRGB5A3ToPSX15(unsigned short gx)
{
    unsigned short psx;

    if (gx & 0x8000)
    {
        unsigned short r5 = (gx >> 10) & 0x1F;
        unsigned short g5 = (gx >> 5) & 0x1F;
        unsigned short b5 = gx & 0x1F;

        /* GX RGB5A3 stores RGB from high to low bits, while PS1 VRAM
         * stores red in bits 0-4 and blue in bits 10-14. */
        psx = (unsigned short)(r5 | (g5 << 5) | (b5 << 10));
    }
    else
    {
        unsigned short r4 = (gx >> 8) & 0xF;
        unsigned short g4 = (gx >> 4) & 0xF;
        unsigned short b4 = (gx >> 0) & 0xF;

        unsigned short r5 = (r4 << 1) | (r4 >> 3);
        unsigned short g5 = (g4 << 1) | (g4 >> 3);
        unsigned short b5 = (b4 << 1) | (b4 >> 3);
        psx = (unsigned short)(r5 | (g5 << 5) | (b5 << 10));
    }

    return psx;
}

static inline void CheckVRamRead(int x, int y, int dx, int dy)
{
 efb_sync_from = 1;
 efb_sync(x, y, dx - x, dy - y);
 efb_sync_from = 0;
}

////////////////////////////////////////////////////////////////////////
// core read from vram
////////////////////////////////////////////////////////////////////////

void CALLBACK GL_GPUreadDataMem(unsigned long * pMem, int iSize)
{
int i;

flip05Flush();

if(iDataReadMode!=DR_VRAMTRANSFER) return;

GPUIsBusy;


// adjust read ptr, if necessary
while(VRAMRead.ImagePtr>=psxVuw_eom)
 VRAMRead.ImagePtr-=iGPUHeight*1024;
while(VRAMRead.ImagePtr<psxVuw)
 VRAMRead.ImagePtr+=iGPUHeight*1024;

//if((iSize>1) &&
//   !(VRAMRead.x      == VRAMWrite.x     &&
//     VRAMRead.y      == VRAMWrite.y     &&
//     VRAMRead.Width  == VRAMWrite.Width &&
//     VRAMRead.Height == VRAMWrite.Height))
// if (iSize > 1)
// CheckVRamRead(VRAMRead.x,VRAMRead.y,
//               VRAMRead.x+VRAMRead.RowsRemaining,
//               VRAMRead.y+VRAMRead.ColsRemaining);

for(i=0;i<iSize;i++)
 {
  // do 2 seperate 16bit reads for compatibility (wrap issues)
  if ((VRAMRead.ColsRemaining > 0) && (VRAMRead.RowsRemaining > 0))
   {
    // lower 16 bit
    GPUdataRet=(unsigned long)GETLE16(VRAMRead.ImagePtr);

    VRAMRead.ImagePtr++;
    if(VRAMRead.ImagePtr>=psxVuw_eom) VRAMRead.ImagePtr-=iGPUHeight*1024;
    VRAMRead.RowsRemaining --;

    if(VRAMRead.RowsRemaining<=0)
     {
      VRAMRead.RowsRemaining = VRAMRead.Width;
      VRAMRead.ColsRemaining--;
      VRAMRead.ImagePtr += 1024 - VRAMRead.Width;
      if(VRAMRead.ImagePtr>=psxVuw_eom) VRAMRead.ImagePtr-=iGPUHeight*1024;
     }

    // higher 16 bit (always, even if it's an odd width)
    GPUdataRet|=(unsigned long)GETLE16(VRAMRead.ImagePtr)<<16;
    PUTLE32(pMem, GPUdataRet); pMem++;

    if(VRAMRead.ColsRemaining <= 0)
     {FinishedVRAMRead();goto ENDREAD_GL;}

    VRAMRead.ImagePtr++;
    if(VRAMRead.ImagePtr>=psxVuw_eom) VRAMRead.ImagePtr-=iGPUHeight*1024;
    VRAMRead.RowsRemaining--;
    if(VRAMRead.RowsRemaining<=0)
     {
      VRAMRead.RowsRemaining = VRAMRead.Width;
      VRAMRead.ColsRemaining--;
      VRAMRead.ImagePtr += 1024 - VRAMRead.Width;
      if(VRAMRead.ImagePtr>=psxVuw_eom) VRAMRead.ImagePtr-=iGPUHeight*1024;
     }
    if(VRAMRead.ColsRemaining <= 0)
     {FinishedVRAMRead();goto ENDREAD_GL;}
   }
  else {FinishedVRAMRead();goto ENDREAD_GL;}
 }

ENDREAD_GL:
GPUIsIdle;
 #ifdef DISP_DEBUG
 //sprintf(txtbuffer, "GL_GPUreadDataMem %08x \r\n", GPUdataRet);
 //writeLogFile(txtbuffer);
 #endif // DISP_DEBUG
}

static unsigned long GL_GPUreadData_(void)
{
 unsigned long l;
 GL_GPUreadDataMem(&l,1);
 return GPUdataRet;
}

////////////////////////////////////////////////////////////////////////
// helper table to know how much data is used by drawing commands
////////////////////////////////////////////////////////////////////////
extern const unsigned char primTableCX[];
//const unsigned char primTableCX[256] =
//{
//    // 00
//    0,0,3,0,0,0,0,0,
//    // 08
//    0,0,0,0,0,0,0,0,
//    // 10
//    0,0,0,0,0,0,0,0,
//    // 18
//    0,0,0,0,0,0,0,0,
//    // 20
//    4,4,4,4,7,7,7,7,
//    // 28
//    5,5,5,5,9,9,9,9,
//    // 30
//    6,6,6,6,9,9,9,9,
//    // 38
//    8,8,8,8,12,12,12,12,
//    // 40
//    3,3,3,3,0,0,0,0,
//    // 48
////    5,5,5,5,6,6,6,6,      //FLINE
//    254,254,254,254,254,254,254,254,
//    // 50
//    4,4,4,4,0,0,0,0,
//    // 58
////    7,7,7,7,9,9,9,9,    //    LINEG3    LINEG4
//    255,255,255,255,255,255,255,255,
//    // 60
//    3,3,3,3,4,4,4,4,    //    TILE    SPRT
//    // 68
//    2,2,2,2,3,3,3,3,    //    TILE1
//    // 70
//    2,2,2,2,3,3,3,3,
//    // 78
//    2,2,2,2,3,3,3,3,
//    // 80
//    4,0,0,0,0,0,0,0,
//    // 88
//    0,0,0,0,0,0,0,0,
//    // 90
//    0,0,0,0,0,0,0,0,
//    // 98
//    0,0,0,0,0,0,0,0,
//    // a0
//    3,0,0,0,0,0,0,0,
//    // a8
//    0,0,0,0,0,0,0,0,
//    // b0
//    0,0,0,0,0,0,0,0,
//    // b8
//    0,0,0,0,0,0,0,0,
//    // c0
//    3,0,0,0,0,0,0,0,
//    // c8
//    0,0,0,0,0,0,0,0,
//    // d0
//    0,0,0,0,0,0,0,0,
//    // d8
//    0,0,0,0,0,0,0,0,
//    // e0
//    0,1,1,1,1,1,1,0,
//    // e8
//    0,0,0,0,0,0,0,0,
//    // f0
//    0,0,0,0,0,0,0,0,
//    // f8
//    0,0,0,0,0,0,0,0
//};

////////////////////////////////////////////////////////////////////////
// processes data send to GPU data register
////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// Off-screen primitives -> software rasterizer.
//
// GX only renders what lands in the display buffers; a primitive whose
// destination is VRAM outside both buffers never reaches the EFB and the
// software copy of VRAM (psxVuw) does not get it either. Games and the BIOS
// shell draw into such areas on purpose -- the shell renders its spheres and
// button splashes off-screen and then paints them as 15-bit textures, which
// this port then sampled as black. Those primitives are rasterized here with
// the New Soft renderer (src/plugins/gpu/soft/gpulib_if.c, same psxVuw), preceded by the
// current E1..E6 state so its clip/texture/offset match. Lines are left to
// GX (their word count is only known to the primitive itself).
////////////////////////////////////////////////////////////////////////

/* do_cmd_list() comes from ../lib/gpu.h (src/plugins/gpu/soft/gpulib_if.c implements it) */
static uint32_t g_gp0TexWindow;            /* last GP0 E2 word (little-endian) */

static inline int Gp0SignExtend11(unsigned int v)
{
    return ((int)(v & 0x7FF) << 21) >> 21;
}

static int OffscreenPrimBounds(unsigned char cmd, const unsigned long *d, int n,
                               int *bx0, int *by0, int *bx1, int *by1)
{
    int x0 = 4096, y0 = 4096, x1 = -4096, y1 = -4096;
    int k, nv, stride, idx;
    uint32_t w;

    if (cmd >= 0x20 && cmd <= 0x3F)
    {
        nv = (cmd & 0x08) ? 4 : 3;
        stride = 1 + ((cmd & 0x04) ? 1 : 0) + ((cmd & 0x10) ? 1 : 0);
        if (1 + (nv - 1) * stride >= n) return 0;
        for (k = 0, idx = 1; k < nv; k++, idx += stride)
        {
            int x, y;
            w = GETLE32(&d[idx]);
            x = Gp0SignExtend11(w) + PSXDisplay.DrawOffset.x;
            y = Gp0SignExtend11(w >> 16) + PSXDisplay.DrawOffset.y;
            if (x < x0) x0 = x;
            if (y < y0) y0 = y;
            if (x + 1 > x1) x1 = x + 1;
            if (y + 1 > y1) y1 = y + 1;
        }
    }
    else if (cmd >= 0x60 && cmd <= 0x7F)
    {
        int sw, sh;
        if (n < 2) return 0;
        w = GETLE32(&d[1]);
        x0 = Gp0SignExtend11(w) + PSXDisplay.DrawOffset.x;
        y0 = Gp0SignExtend11(w >> 16) + PSXDisplay.DrawOffset.y;
        switch ((cmd >> 3) & 3)
        {
            case 0:
                idx = 2 + ((cmd & 0x04) ? 1 : 0);
                if (idx >= n) return 0;
                w = GETLE32(&d[idx]);
                sw = w & 0x3FF; sh = (w >> 16) & 0x1FF;
                break;
            case 1: sw = sh = 1; break;
            case 2: sw = sh = 8; break;
            default: sw = sh = 16; break;
        }
        x1 = x0 + sw; y1 = y0 + sh;
    }
    else
        return 0;

    if (x1 <= x0 || y1 <= y0) return 0;
    *bx0 = x0; *by0 = y0; *bx1 = x1; *by1 = y1;
    return 1;
}

/* GX draws into the EFB, so there it no longer mirrors psxVuw. A primitive inside the
 * displayed rectangle only grows mirror_gx (the box the next partial upload also covers,
 * gpuPrim.c CheckWriteUpdate), from the first upload of a mirror (ogx_efb_mirror 2) on:
 * FF7's logos draw one fade band a frame over the field they upload, so the mirror never
 * got whole and each of those frames was uploaded whole. Anything else ends the mirror. */
int mirror_gx_x0, mirror_gx_y0, mirror_gx_x1, mirror_gx_y1, mirror_gx_any;
static void mirror_gx_draw(int x0, int y0, int x1, int y1)
{
    x0 = max(x0, PSXDisplay.DrawArea.x0); y0 = max(y0, PSXDisplay.DrawArea.y0);
    x1 = min(x1, PSXDisplay.DrawArea.x1 + 1); y1 = min(y1, PSXDisplay.DrawArea.y1 + 1);
    if (x1 <= x0 || y1 <= y0 || !ogx_efb_mirror)
        return;               /* clipped away; or no mirror, and the uploads that make one cover it */
    if (PSXDisplay.RGB24 ||
        x0 < PSXDisplay.DisplayPosition.x || y0 < PSXDisplay.DisplayPosition.y ||
        x1 > PSXDisplay.DisplayEnd.x || y1 > PSXDisplay.DisplayEnd.y)
    {
        MIRROR_OFF(1);
        return;
    }
    /* GX may fill the right and bottom edge a PS1 leaves out: one pixel more each way */
    x0 = max(x0 - 1, PSXDisplay.DisplayPosition.x); y0 = max(y0 - 1, PSXDisplay.DisplayPosition.y);
    x1 = min(x1 + 1, PSXDisplay.DisplayEnd.x);      y1 = min(y1 + 1, PSXDisplay.DisplayEnd.y);
    if (!mirror_gx_any)
    {
        mirror_gx_x0 = x0; mirror_gx_y0 = y0; mirror_gx_x1 = x1; mirror_gx_y1 = y1;
        mirror_gx_any = 1;
        return;
    }
    mirror_gx_x0 = min(mirror_gx_x0, x0); mirror_gx_y0 = min(mirror_gx_y0, y0);
    mirror_gx_x1 = max(mirror_gx_x1, x1); mirror_gx_y1 = max(mirror_gx_y1, y1);
}

/* Before a GX primitive (20h-7Fh) from the display list: it writes the buffer being drawn.
 * The display offset is applied first, as the primitive's offset function would, so the EFB
 * sync sees the buffer it lands in; its bounds come from its GP0 words (lines, whose bounds
 * are not worked out here, take the drawing area). */
static void EfbBeforeGxCommand(unsigned char cmd, unsigned long *data, int n)
{
    int x0, y0, x1, y1;

    if (cmd < 0x20 || cmd > 0x7F)
        return;
    if (!OffscreenPrimBounds(cmd, data, n, &x0, &y0, &x1, &y1))
    {
        x0 = PSXDisplay.DrawArea.x0; y0 = PSXDisplay.DrawArea.y0;
        x1 = PSXDisplay.DrawArea.x1 + 1; y1 = PSXDisplay.DrawArea.y1 + 1;
    }
    /* An interlaced display's CPU loads wait in psxVuw for the vblank's upload
     * (bNeedInterlaceUpdate, gpuPrim.c CheckWriteUpdateRect). A primitive over them now
     * would draw on an EFB without them and stamp their tiles GX's (below), so that upload's
     * EFB sync would copy the EFB back over the loaded lines. FF8's opening loads its
     * pictures line by line and draws one rectangle (62h) over them each frame: every
     * upload put back the black it started from, black from the publisher screen to the
     * FMV. The pending rect goes into the EFB first, as a non-interlaced load does at once. */
    if (bNeedInterlaceUpdate && !PSXDisplay.RGB24 &&
        x0 < xrUploadAreaIL.x1 && x1 > xrUploadAreaIL.x0 &&
        y0 < xrUploadAreaIL.y1 && y1 > xrUploadAreaIL.y0)
    {
        PSXRect_t keep = xrUploadArea;
        bNeedInterlaceUpdate = FALSE;
        xrUploadArea = xrUploadAreaIL;
        UploadScreen(TRUE);
        xrUploadArea = keep;
        PERF_INC(upl_il_early);
    }
    if (bDisplayNotSet)
        SetOGLDisplaySettings(1);
    /* bit 15 a PS1 writes: set-mask, or a texel's STP (polygons and rectangles +04) */
    efb_gx_draw(x0, y0, x1, y1, sSetMask != 0 || ((cmd < 0x40 || cmd >= 0x60) && (cmd & 0x04)));
    mirror_gx_draw(x0, y0, x1, y1);
}

/* Returns 1 when the primitive was consumed by the software rasterizer. */
static int OffscreenSoftDraw(unsigned char cmd, unsigned long *data, int n)
{
    uint32_t list[6 + 16];
    int x0, y0, x1, y1, k, cs = 0, cl = 0, lc = 0;
    EfbGeom g;

    if (cmd < 0x20 || cmd > 0x7F || (cmd >= 0x40 && cmd <= 0x5F) || n > 16)
        return 0;
    /* no display set up yet (boot): nothing is "off-screen" */
    if (PSXDisplay.DisplayEnd.x <= PSXDisplay.DisplayPosition.x ||
        PSXDisplay.DisplayEnd.y <= PSXDisplay.DisplayPosition.y)
        return 0;
    /* The usual case: the drawing area is inside the buffer GX draws. Then a primitive
     * either reaches that buffer or is clipped away (see below), so none is drawn here, and
     * its bounds need not be worked out. */
    if (bDisplayNotSet)
        SetOGLDisplaySettings(1);
    efb_geom_now(&g);
    if (!efb_geom_ok(&g))
        return 0;
    if (PSXDisplay.DrawArea.x0 >= g.x && PSXDisplay.DrawArea.x1 < g.x + g.w &&
        PSXDisplay.DrawArea.y0 >= g.y && PSXDisplay.DrawArea.y1 < g.y + g.h)
    {
        PERF_INC(off_soft_inside);
        return 0;
    }
    if (!OffscreenPrimBounds(cmd, data, n, &x0, &y0, &x1, &y1))
        return 0;
    /* GX draws only the buffer the EFB holds (efbSync.inc "live": the one at GDrawOffset);
     * a primitive anywhere else -- off-screen, or in the displayed buffer while the game
     * draws the other one (Ape Escape darkening its paused frame) -- is drawn in software
     * into VRAM. It used to go to GX unless it missed both display buffers, and GX put a
     * primitive outside live at coordinates outside the EFB: it was lost. */
    if (x0 < g.x + g.w && x1 > g.x && y0 < g.y + g.h && y1 > g.y)
        return 0;
    /* The GPU clips every primitive to the drawing area (E4's end is inclusive), so only
     * that part can change VRAM. A primitive whose box went past the edge of VRAM used to
     * be sent to GX, which never writes VRAM: MediEvil's headstone draws its menu text
     * off-screen that way and lost part of every letter. */
    if (x0 < PSXDisplay.DrawArea.x0) x0 = PSXDisplay.DrawArea.x0;
    if (y0 < PSXDisplay.DrawArea.y0) y0 = PSXDisplay.DrawArea.y0;
    if (x1 > PSXDisplay.DrawArea.x1 + 1) x1 = PSXDisplay.DrawArea.x1 + 1;
    if (y1 > PSXDisplay.DrawArea.y1 + 1) y1 = PSXDisplay.DrawArea.y1 + 1;
    if (x1 <= x0 || y1 <= y0)
    {
        PERF_INC(off_soft_rejected);   /* draws nothing: GX culls it too */
        return 0;
    }

    /* E1 texpage/dither/mask-out-of-status, E2 window, E3/E4 draw area,
     * E5 offset, E6 mask -- the state the software primitive functions read */
    PUTLE32(&list[0], 0xE1000000u | (lGPUstatusRet & 0x7FFu) | (((lGPUstatusRet >> 15) & 1u) << 11));
    list[1] = g_gp0TexWindow ? g_gp0TexWindow : 0;
    if (!list[1]) PUTLE32(&list[1], 0xE2000000u);
    PUTLE32(&list[2], 0xE3000000u | ((uint32_t)(PSXDisplay.DrawArea.y0 & 0x3FF) << 10) | (PSXDisplay.DrawArea.x0 & 0x3FF));
    PUTLE32(&list[3], 0xE4000000u | ((uint32_t)(PSXDisplay.DrawArea.y1 & 0x3FF) << 10) | (PSXDisplay.DrawArea.x1 & 0x3FF));
    PUTLE32(&list[4], 0xE5000000u | ((uint32_t)(PSXDisplay.DrawOffset.y & 0x7FF) << 11) | (PSXDisplay.DrawOffset.x & 0x7FF));
    PUTLE32(&list[5], 0xE6000000u | ((lGPUstatusRet >> 11) & 3u));
    for (k = 0; k < n; k++)
        list[6 + k] = (uint32_t)data[k];          /* already little-endian (PUTLE32 on receive) */

    /* the pixels under it may be GX's (a frame in a snapshot): VRAM gets them first, so a
     * semi-transparent primitive blends with the real picture and the tiles it touches
     * can be marked as written by the CPU without losing GX pixels next to it */
    efb_sync_from = 2;
    efb_sync(x0, y0, x1 - x0, y1 - y0);
    efb_sync_from = 0;

    do_cmd_list(list, 6 + n, &cs, &cl, &lc);

    ogx_inv_src = 6;
    InvalidateTextureArea(x0, y0, x1 - x0, y1 - y0);
    efb_cpu_write(x0, y0, x1 - x0, y1 - y0);
    PERF_INC(off_soft_prims);
#if PERF_PROF_GPU
    perf_prim_trace(0xC8, cmd & 0x04 ? 2 : 0, 0, (unsigned)cmd, x0, y0, x1, y1);   /* C8 = software-rasterized off-screen primitive */
#endif
    return 1;
}

/* PERF_PROF_GPUSPLIT: time the parts of the loop below that do the work. Whatever is
 * left over is the reading of the display list itself, charged to `parse` at the end, so
 * the parts add up to the whole call. */
#if PERF_PROF_GPUSPLIT
static unsigned long long gp_last_;     /* what the last GPU_PART took */
#define GPU_PART(field, calls, expr) do { \
	unsigned long long gp_t0_ = perf_now_ticks(); \
	expr; \
	gp_last_ = perf_now_ticks() - gp_t0_; \
	g_perf.field += gp_last_; \
	gp_other_ += gp_last_; \
	g_perf.calls++; \
} while (0)
#else
#define GPU_PART(field, calls, expr) do { expr; } while (0)
#endif

void CALLBACK GL_GPUwriteDataMem(unsigned long * pMem, int iSize)
{
unsigned char command;
unsigned long gdata=0;

flip05Flush();
int i=0;
#if PERF_PROF_GPUSPLIT
/* The image transfer is a loop with a goto through it, so it is timed by hand rather
 * than with GPU_PART: opened where the transfer starts, closed at ENDVRAM_GL. */
unsigned long long gp_call_ = perf_now_ticks(), gp_other_ = 0, gp_vram_t0_ = 0;
int gp_vram_i0_ = 0, gp_vram_open_ = 0;
#endif
GPUIsBusy;
GPUIsNotReadyForCommands;

STARTVRAM_GL:

if(iDataWriteMode==DR_VRAMTRANSFER)
 {
#if PERF_PROF_GPUSPLIT
  gp_vram_t0_ = perf_now_ticks(); gp_vram_i0_ = i; gp_vram_open_ = 1;
#endif
//    #if defined(DISP_DEBUG)
//    sprintf ( txtbuffer, "GPUwriteDataMem DR_VRAMTRANSFER %d \r\n", iSize );
//    writeLogFile(txtbuffer);
//    #endif // DISP_DEBUG

  // make sure we are in vram
  while(VRAMWrite.ImagePtr>=psxVuw_eom)
   VRAMWrite.ImagePtr-=iGPUHeight*1024;
  while(VRAMWrite.ImagePtr<psxVuw)
   VRAMWrite.ImagePtr+=iGPUHeight*1024;

  /* The transfer runs on local copies of VRAMWrite. PUTLE16 is an asm store with a
   * "memory" clobber (src/plugins/gpu/lib/gpu.h), so with the globals every field, psxVuw_eom and
   * iGPUHeight were stored and loaded again around each pixel: about 63 cycles a word on a
   * Wii (FF7: 3.7 s of 67). The steps are the same; the copies go back at every exit.
   * It notes the pixels it changes (CheckWriteUpdate) only while the EFB mirrors psxVuw
   * (ogx_efb_mirror 1): only then does that range save work, and comparing every pixel
   * doubled the loop for an FMV, which rewrites the whole frame (Gex 1.3 -> 2.4 s). Else
   * the transfer counts as changed everywhere (vw_tracked 0). The address only grows on
   * the change path (a wrapped transfer is taken whole), so cmax is simply the last one. */
  {
   unsigned short *ip = VRAMWrite.ImagePtr;
   unsigned short * const eom = psxVuw_eom;
   short rr = VRAMWrite.RowsRemaining, cr = VRAMWrite.ColsRemaining;
   const short wd = VRAMWrite.Width;
   const int wx = VRAMWrite.Width + VRAMWrite.x, wrap = iGPUHeight * 1024;
   unsigned short *cmin = vw_cmin, *cmax = vw_cmax;
#define VW_SAVE() (VRAMWrite.ImagePtr = ip, VRAMWrite.RowsRemaining = rr, VRAMWrite.ColsRemaining = cr, \
                   vw_cmin = cmin, vw_cmax = cmax)
#if PERF_PROF_GPUSPLIT   /* probes: pixels this transfer changed (texinv:), their box (uplcheck:) */
#define VW_SEEN(d) (vw_changed++, vw_dirty(d))
#else
#define VW_SEEN(d) ((void)0)
#endif
#define VW_PUT_TRACK(d, v) do { unsigned short *d_ = (d); unsigned short v_ = (v); \
                                if (GETLE16(d_) != v_) { if (!cmax) cmin = d_; cmax = d_; VW_SEEN(d_); } \
                                PUTLE16(d_, v_); } while (0)
#define VW_PUT_PLAIN(d, v) PUTLE16((d), (v))
/* Plain mode only: two little-endian pixels in VRAM are the bytes of the little-endian word
 * that carries them, so whole pairs inside one row (aligned, no x wrap, before the end of
 * VRAM) are copied as words, without the byte swaps and per-pixel tests. Rows still end
 * after an even pixel, as in the loop below; a word that straddles two rows (odd width) goes
 * through the loop. gdata is the last word read, as the loop leaves it (GPUdataRet). */
#define VW_FAST_NONE
#define VW_FAST_COPY \
       if (rr >= 2 && !(((uintptr_t)ip) & 3) && wx - rr + 1 < 1024) \
        { \
         int n_ = rr >> 1, k_; \
         if (n_ > iSize - i) n_ = iSize - i; \
         if (n_ > (int)((eom - ip) >> 1)) n_ = (int)((eom - ip) >> 1); \
         if (n_ > ((1024 - (wx - rr)) >> 1)) n_ = (1024 - (wx - rr)) >> 1; \
         if (n_ > 0) \
          { \
           for (k_ = 0; k_ < n_; k_++) ((uint32_t *)ip)[k_] = ((const uint32_t *)pMem)[k_]; \
           pMem += n_; i += n_; ip += 2 * n_; rr -= 2 * n_; \
           gdata = GETLE32(pMem - 1); \
           if (ip >= eom) ip -= wrap; \
           continue; \
          } \
        }
/* The tracking mode's fast path: the same pairs, compared as words. Equal words change
 * nothing; otherwise each changed pixel (the first pixel's two bytes are the high half of
 * the big-endian word) is noted in address order, as VW_PUT_TRACK does, and the word is
 * stored. FF7 on the bench
 * Wii spent 1.6 s of 10 s in this loop pixel by pixel (2026-10-01). */
#define VW_FAST_TRACK \
       if (rr >= 2 && !(((uintptr_t)ip) & 3) && wx - rr + 1 < 1024) \
        { \
         int n_ = rr >> 1, k_; \
         if (n_ > iSize - i) n_ = iSize - i; \
         if (n_ > (int)((eom - ip) >> 1)) n_ = (int)((eom - ip) >> 1); \
         if (n_ > ((1024 - (wx - rr)) >> 1)) n_ = (1024 - (wx - rr)) >> 1; \
         if (n_ > 0) \
          { \
           for (k_ = 0; k_ < n_; k_++) \
            { \
             uint32_t *d_ = (uint32_t *)ip + k_; \
             uint32_t s_ = ((const uint32_t *)pMem)[k_], o_ = *d_; \
             if (s_ != o_) \
              { \
               unsigned short *p_ = (unsigned short *)d_; \
               if ((s_ ^ o_) & 0xFFFF0000u) { if (!cmax) cmin = p_; cmax = p_; VW_SEEN(p_); } \
               if ((s_ ^ o_) & 0x0000FFFFu) { if (!cmax) cmin = p_ + 1; cmax = p_ + 1; VW_SEEN(p_ + 1); } \
               *d_ = s_; \
              } \
            } \
           pMem += n_; i += n_; ip += 2 * n_; rr -= 2 * n_; \
           gdata = GETLE32(pMem - 1); \
           if (ip >= eom) ip -= wrap; \
           continue; \
          } \
        }
#define VW_LOOP(VW_PUT, VW_FAST) \
   while (cr > 0) \
    { \
     while (rr > 0) \
      { \
       VW_FAST \
       if (i >= iSize) { VW_SAVE(); goto ENDVRAM_GL; } \
       i++; \
       gdata = GETLE32(pMem); pMem++; \
       /* odd pixel; past the GPU width it wraps to the start of the row */ \
       if (wx - rr >= 1024) \
        VW_PUT((ip++) - 1024, (unsigned short)gdata); \
       else \
        VW_PUT(ip++, (unsigned short)gdata); \
       if (ip >= eom) ip -= wrap; \
       rr--; \
       if (rr <= 0) \
        { \
         cr--; \
         if (cr <= 0)                                 /* last pixel is odd width */ \
          { \
           gdata = (gdata & 0xFFFF) | (((unsigned long)GETLE16(ip)) << 16); \
           VW_SAVE(); \
           FinishedVRAMWrite(); \
           goto ENDVRAM_GL; \
          } \
         rr = wd; \
         ip += 1024 - wd; \
        } \
       /* even pixel */ \
       if (wx - rr >= 1024) \
        VW_PUT((ip++) - 1024, (unsigned short)(gdata >> 16)); \
       else \
        VW_PUT(ip++, (unsigned short)(gdata >> 16)); \
       if (ip >= eom) ip -= wrap; \
       rr--; \
      } \
     rr = wd; \
     cr--; \
     ip += 1024 - wd; \
    }

/* E6 on a CPU-to-VRAM load (GP0 A0), as on a PS1: bit 15 set with the set-mask bit, and no
 * write over a pixel whose bit 15 is set while check-mask is on (primLoadImage synced the
 * rect from the EFB first). ps1-tests gpu/mask-bit writes its pixels this way. */
#define VW_PUT_MASK(d, v) do { unsigned short *d_ = (d); \
                               if (!bCheckMask || !(GETLE16(d_) & 0x8000)) \
                                PUTLE16(d_, (unsigned short)((v) | sSetMask)); } while (0)
   if (sSetMask || bCheckMask)
    {
     vw_tracked = 0;
     VW_LOOP(VW_PUT_MASK, VW_FAST_NONE)
    }
   else if (ogx_efb_mirror == 1 && !PSXDisplay.RGB24)
    {
     VW_LOOP(VW_PUT_TRACK, VW_FAST_TRACK)
    }
   else
    {
     vw_tracked = 0;
     VW_LOOP(VW_PUT_PLAIN, VW_FAST_COPY)
    }
   VW_SAVE();
#undef VW_LOOP
#undef VW_PUT_TRACK
#undef VW_PUT_PLAIN
#undef VW_PUT_MASK
#undef VW_FAST_NONE
#undef VW_FAST_TRACK
#undef VW_FAST_COPY
#undef VW_SAVE
#undef VW_SEEN
  }

  FinishedVRAMWrite();
 }

ENDVRAM_GL:

#if PERF_PROF_GPUSPLIT
if(gp_vram_open_)
 {
  unsigned long long gp_dt_ = perf_now_ticks() - gp_vram_t0_;
  g_perf.gpu_vram_ticks += gp_dt_;
  gp_other_ += gp_dt_;
  g_perf.gpu_vram_words += (unsigned)(i - gp_vram_i0_);
  gp_vram_open_ = 0;
 }
#endif

if(iDataWriteMode==DR_NORMAL)
 {
//    #if defined(DISP_DEBUG)
//    sprintf ( txtbuffer, "GPUwriteDataMem DR_NORMAL %d \r\n", iSize );
//    writeLogFile(txtbuffer);
//    #endif // DISP_DEBUG

  void (* *primFunc)(unsigned char *);
  if(bSkipNextFrame) primFunc=primTableSkipGx;
  else               primFunc=primTableJGx;

  for(;i<iSize;)
   {
    if(iDataWriteMode==DR_VRAMTRANSFER) goto STARTVRAM_GL;

     gdata=GETLE32(pMem); pMem++; i++;

    if(gpuDataC == 0)
     {
      command = (unsigned char)((gdata>>24) & 0xff);

      if(primTableCX[command])
       {
        gpuDataC = primTableCX[command];
        gpuCommand = command;
         PUTLE32(&gpuDataM[0], gdata);
        gpuDataP = 1;
        if (command == 0xE2) PUTLE32(&g_gp0TexWindow, gdata);   /* for OffscreenSoftDraw */
       }
      else continue;
     }
    else
     {
       PUTLE32(&gpuDataM[gpuDataP], gdata);
      if(gpuDataC>128)
       {
        if((gpuDataC==254 && gpuDataP>=3) ||
           (gpuDataC==255 && gpuDataP>=4 && !(gpuDataP&1)))
         {
           if((gdata & 0xF000F000) == 0x50005000)
           gpuDataP=gpuDataC-1;
         }
       }
      gpuDataP++;
     }

    if(gpuDataP == gpuDataC)
     {
      int nWords = gpuDataC;
      gpuDataC=gpuDataP=0;
      if (nWords <= 128)
       {
        int gp_done_ = 0;
        GPU_PART(gpu_off_ticks, gpu_off_calls,
                 gp_done_ = OffscreenSoftDraw(gpuCommand, gpuDataM, nWords));
        if (gp_done_)
         continue;                                 /* drawn into VRAM by the software rasterizer */
       }
      if ((unsigned)(gpuCommand - 0x20) < 0x60)    /* Frame Skip: drawing commands for GX */
       {
        frameDraws++;
        if (primFunc != primTableJGx) { skipDropped = 1; PERF_INC(fskip_cmds); }   /* left out */
       }
      GPU_PART(gpu_prim_ticks, gpu_prim_calls,
               (EfbBeforeGxCommand(gpuCommand, gpuDataM, nWords),
                primFunc[gpuCommand]((unsigned char *)gpuDataM)));
#if PERF_PROF_GPUSPLIT
      /* GPU_PART just charged gp_other_ with this call; split the same amount out by
       * class of command, so the classes add up to prim. */
      g_perf.gpu_cls_ticks[gpuCommand >> 5] += gp_last_;
      g_perf.gpu_cls_calls[gpuCommand >> 5]++;
#endif

       if (dwActFixes & AUTO_FIX_GPU_BUSY)      // hack for emulating "gpu busy" in some games
       iFakePrimBusy=4;
     }
   }
 }

GPUdataRet=gdata;

GPUIsReadyForCommands;
GPUIsIdle;
#if PERF_PROF_GPUSPLIT
g_perf.gpu_parse_ticks += (perf_now_ticks() - gp_call_) - gp_other_;
#endif
}

////////////////////////////////////////////////////////////////////////

void CALLBACK GL_GPUwriteData(unsigned long gdata)
{
 PUTLE32(&gdata, gdata);
 GL_GPUwriteDataMem(&gdata,1);
}


////////////////////////////////////////////////////////////////////////
// Pete Special: make an 'intelligent' dma chain check (<-Tekken3)
////////////////////////////////////////////////////////////////////////

static unsigned long lUsedAddr[3];

static __inline BOOL CheckForEndlessLoop(unsigned long laddr)
{
if(laddr==lUsedAddr[1]) return TRUE;
if(laddr==lUsedAddr[2]) return TRUE;

if(laddr<lUsedAddr[0]) lUsedAddr[1]=laddr;
else                   lUsedAddr[2]=laddr;
lUsedAddr[0]=laddr;
return FALSE;
}

////////////////////////////////////////////////////////////////////////
// core gives a dma chain to gpu: same as the gpuwrite interface funcs
////////////////////////////////////////////////////////////////////////

#include "../lib/gpu_timing.h"

/* The GPU time of one DMA packet, with the costs gpulib gives its commands. The core keeps
 * the GPU busy for this time (psxdma.c: gpuIdleAfter) and ends the DMA after it. Used when
 * GpuTiming is Accurate; Fast returns the list's length in words, as P.E.Op.S. did, which
 * ends every list early. */
static void gl_dma_cost(const uint32_t *list, int count, int *sum, int *last)
{
 const uint32_t *end = list + count;
 while (list < end)
  {
   uint32_t w = GETLE32(list);
   unsigned int cmd = w >> 24, len = cmd_lengths[cmd], c;
   if (list + 1 + len > end || (cmd >= 0x80 && cmd < 0xe0)) break;
   switch (cmd >> 2)
    {
     case 0x02>>2: c = cmd == 0x02 ? gput_fill(GETLE32(&list[2]) & 0x3ff, (GETLE32(&list[2]) >> 16) & 0x1ff) : 0; break;
     case 0x20>>2: case 0x28>>2: c = gput_poly_base(); break;
     case 0x24>>2: case 0x2C>>2: c = gput_poly_base_t(); break;
     case 0x30>>2: case 0x38>>2: c = gput_poly_base_g(); break;
     case 0x34>>2: case 0x3C>>2: c = gput_poly_base_gt(); break;
     case 0x40>>2: case 0x44>>2: case 0x50>>2: case 0x54>>2: c = gput_line(0); break;
     case 0x48>>2: case 0x4C>>2: case 0x58>>2: case 0x5C>>2:
      {
       /* A polyline ends at the 0x5xxx5xxx word; one line per vertex after the first two. */
       unsigned int step = (cmd & 0x10) ? 2 : 1;
       const uint32_t *v = list + 1 + len;
       while (v < end && (GETLE32(v) & 0xf000f000) != 0x50005000) { *sum += *last; *last = gput_line(0); v += step; }
       if (v >= end) return;
       len = v - list;
       c = gput_line(0);
       break;
      }
     case 0x60>>2: c = gput_sprite(GETLE32(&list[2]) & 0x3ff, (GETLE32(&list[2]) >> 16) & 0x1ff); break;
     case 0x64>>2: c = gput_sprite(GETLE32(&list[3]) & 0x3ff, (GETLE32(&list[3]) >> 16) & 0x1ff); break;
     case 0x68>>2: case 0x6C>>2: c = gput_sprite(1, 1); break;
     case 0x70>>2: case 0x74>>2: c = gput_sprite(8, 8); break;
     case 0x78>>2: case 0x7C>>2: c = gput_sprite(16, 16); break;
     default: c = 0; break;
    }
   if (c) gput_sum(*sum, *last, c);
   list += 1 + len;
  }
}

long CALLBACK GL_GPUdmaChain(unsigned long * baseAddrL, unsigned long addr, uint32_t *progress_addr, int32_t *cycles_last_cmd)
{
 unsigned char * baseAddrB;
 unsigned int DMACommandCounter = 0;
 long dmaWords = 0;
 int cyc_sum = 0, cyc_last = 0, accurate = gpuTiming == GPU_TIMING_ACCURATE;


if(bIsFirstFrame) GLinitialize(NULL, NULL);

GPUIsBusy;

lUsedAddr[0]=lUsedAddr[1]=lUsedAddr[2]=0xffffff;

baseAddrB = (unsigned char*) baseAddrL;

do
 {
  if(iGPUHeight==512) addr&=0x1FFFFC;

  if(DMACommandCounter++ > 2000000) break;
  if(CheckForEndlessLoop(addr)) break;

   short count = baseAddrB[addr+3];
   dmaWords += 1 + count;
   cyc_sum += 10;

   unsigned long dmaMem=addr+4;

  if(count>0)
   {
    cyc_sum += 5 + count;
    if (accurate) gl_dma_cost(&baseAddrL[dmaMem>>2], count, &cyc_sum, &cyc_last);
    GL_GPUwriteDataMem(&baseAddrL[dmaMem>>2],count);
   }

   addr = GETLE32(&baseAddrL[addr>>2])&0xffffff;
   /* Games that edit the list while the GPU walks it (database.c gpu_slow_llist_db,
    * Crash Bash's pause menu among them) get it in slices, as gpulib walks it: about
    * 512 cycles, then psxdma.c's gpuInterrupt() goes on from *progress_addr. */
   if (progress_addr && cyc_sum > 512) break;
  }
 while (!(addr & 0x800000)); // contrary to some documentation, the end-of-linked-list marker is not actually 0xFF'FFFF
                             // any pointer with bit 23 set will do.

 GPUIsIdle;

 if (progress_addr)
  {
   *progress_addr = addr;
   *cycles_last_cmd = cyc_last;
   return cyc_sum;
  }
 if (!accurate) return dmaWords;
 *cycles_last_cmd = cyc_last;
 return cyc_sum;
}

////////////////////////////////////////////////////////////////////////
// save state funcs
////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////

long CALLBACK GL_GPUfreeze(unsigned long ulGetFreezeData,GPUFreeze_t * pF)
{
flip05Flush();
if(ulGetFreezeData==2)
 {
  long lSlotNum=*((long *)pF);
  if(lSlotNum<0) return 0;
  if(lSlotNum>8) return 0;
  //lSelectedSlot=lSlotNum+1;
  return 1;
 }

if(!pF)                    return 0;
if(pF->ulFreezeVersion!=1) return 0;

if(ulGetFreezeData==1)
 {
  pF->ulStatus=STATUSREG;
  memcpy(pF->ulControl,ulStatusControl,256*sizeof(unsigned long));
  //memcpy(pF->psxVRam,  psxVub,         1024*iGPUHeight*2);

  /* The drawing environment, GP0 E1-E6, in slots 0xE1-0xE6 that GP1 never uses -- where
   * gpulib keeps it too. Without it a state loaded into another boot drew with that boot's
   * draw area, offset and texture window until the game set its own again. */
  pF->ulControl[0xE1] = 0xE1000000u | (STATUSREG & 0x7FFu) | (((STATUSREG >> 15) & 1u) << 11);
  pF->ulControl[0xE2] = g_gp0TexWindow ? GETLE32(&g_gp0TexWindow) : 0xE2000000u;
  pF->ulControl[0xE3] = 0xE3000000u | ((uint32_t)(PSXDisplay.DrawArea.y0 & 0x3FF) << 10) | (PSXDisplay.DrawArea.x0 & 0x3FF);
  pF->ulControl[0xE4] = 0xE4000000u | ((uint32_t)(PSXDisplay.DrawArea.y1 & 0x3FF) << 10) | (PSXDisplay.DrawArea.x1 & 0x3FF);
  pF->ulControl[0xE5] = 0xE5000000u | ((uint32_t)(PSXDisplay.DrawOffset.y & 0x7FF) << 11) | (PSXDisplay.DrawOffset.x & 0x7FF);
  pF->ulControl[0xE6] = 0xE6000000u | ((STATUSREG >> 11) & 3u);
  return 1;
 }

if(ulGetFreezeData!=0) return 0;
MIRROR_OFF(4);                                        /* a state load: psxVuw changes under the EFB */

STATUSREG=pF->ulStatus;
memcpy(ulStatusControl,pF->ulControl,256*sizeof(unsigned long));
//memcpy(psxVub,         pF->psxVRam,  1024*iGPUHeight*2);

ResetTextureArea(TRUE);

 {
  /* The replay starts with GP1(00), a reset, which clears the draw-mode bits of the status
   * (texture page, dither, mask, texture disable: bits 0-12 and 15) that GP0 E1 and E6 set.
   * They are put back after it; a game that reads the status before its next E1 sees them. */
  unsigned long drawmode = pF->ulStatus & 0x9FFF;
 GL_GPUwriteStatus(ulStatusControl[0]);
 GL_GPUwriteStatus(ulStatusControl[1]);
 GL_GPUwriteStatus(ulStatusControl[2]);
 GL_GPUwriteStatus(ulStatusControl[3]);
 GL_GPUwriteStatus(ulStatusControl[8]);
 GL_GPUwriteStatus(ulStatusControl[6]);
 GL_GPUwriteStatus(ulStatusControl[7]);
 GL_GPUwriteStatus(ulStatusControl[5]);
 GL_GPUwriteStatus(ulStatusControl[4]);
  STATUSREG = (STATUSREG & ~0x9FFFUL) | drawmode;
 }
 /* The drawing environment (above). An older state has zeros there: it keeps the one it had. */
 if ((pF->ulControl[0xE1] >> 24) == 0xE1)
  {
   int k;
   for (k = 0; k < 6; k++)
    {
     uint32_t w;
     PUTLE32(&w, (uint32_t)pF->ulControl[0xE1 + k]);
     if (k == 1) g_gp0TexWindow = w;
     primTableJGx[0xE1 + k]((unsigned char *)&w);
    }
  }
 memset(&ulStatusControl[0xE1], 0, 6 * sizeof(ulStatusControl[0]));   /* not GP1 history */
 return 1;
}

/* Save states, section GPU1 (misc.c): what this plugin keeps between GP0/GP1 accesses and
 * GL_GPUfreeze does not -- a command half received, a VRAM transfer part done, and the
 * busy/ready countdown a status poll sees after drawing (iFakePrimBusy), which decides how
 * many times a game's GPUSTAT loop goes round. gpulib flushes the first two on a save; here
 * all three are kept. Only a state saved and loaded with this plugin carries it. */
struct gl_extra {
 uint32_t version;
 int32_t  fakebusy, dataret, command, dataC, dataP, writeMode, readMode;
 int16_t  w[6], r[6];      /* VRAMWrite, VRAMRead: x y Width Height RowsRemaining ColsRemaining */
 int32_t  wptr, rptr;      /* their ImagePtr as an offset into VRAM, -1 = none */
 uint32_t status;          /* the whole status register */
 uint32_t dataM[256];
};

static void gl_vram_get(int16_t *o, int32_t *ptr, const VRAMLoad_t *v)
{
 o[0] = v->x; o[1] = v->y; o[2] = v->Width; o[3] = v->Height;
 o[4] = v->RowsRemaining; o[5] = v->ColsRemaining;
 *ptr = v->ImagePtr ? (int32_t)(v->ImagePtr - psxVuw) : -1;
}

static void gl_vram_put(VRAMLoad_t *v, const int16_t *o, int32_t ptr)
{
 v->x = o[0]; v->y = o[1]; v->Width = o[2]; v->Height = o[3];
 v->RowsRemaining = o[4]; v->ColsRemaining = o[5];
 v->ImagePtr = (ptr >= 0 && ptr < 1024 * iGPUHeight) ? psxVuw + ptr : NULL;
}

int GL_GPUfreezeExtra(int save, void *data, int len)
{
 struct gl_extra e;
 int k;

 if (!data) return sizeof(e);
 if (save) {
  e.version = 1;
  e.fakebusy = iFakePrimBusy;
  e.dataret = GPUdataRet;
  e.command = gpuCommand;
  e.dataC = gpuDataC;
  e.dataP = gpuDataP;
  e.writeMode = iDataWriteMode;
  e.readMode = iDataReadMode;
  gl_vram_get(e.w, &e.wptr, &VRAMWrite);
  gl_vram_get(e.r, &e.rptr, &VRAMRead);
  e.status = (uint32_t)STATUSREG;
  for (k = 0; k < 256; k++) e.dataM[k] = (uint32_t)gpuDataM[k];
  memcpy(data, &e, sizeof(e));
  return sizeof(e);
 }
 if (len != (int)sizeof(e)) return -1;
 memcpy(&e, data, sizeof(e));
 if (e.version != 1) return -1;
 iFakePrimBusy = e.fakebusy;
 GPUdataRet = e.dataret;
 gpuCommand = (unsigned char)e.command;
 gpuDataC = e.dataC;
 gpuDataP = e.dataP;
 iDataWriteMode = e.writeMode;
 iDataReadMode = e.readMode;
 gl_vram_put(&VRAMWrite, e.w, e.wptr);
 gl_vram_put(&VRAMRead, e.r, e.rptr);
 STATUSREG = e.status;
 for (k = 0; k < 256; k++) gpuDataM[k] = e.dataM[k];
 return 0;
}

////////////////////////////////////////////////////////////////////////
// special "emu infos" / "emu effects" functions
////////////////////////////////////////////////////////////////////////

// pcsx-rearmed callbacks
void CALLBACK GL_GPUrearmedCallbacks(const struct rearmed_cbs *_cbs)
{
   #ifdef DISP_DEBUG
 //writeLogFile("GL_GPUrearmedCallbacks 0\r\n");
 #endif // DISP_DEBUG
//   gpu.frameskip.set = _cbs->frameskip;
//  gpu.frameskip.advice = &_cbs->fskip_advice;
//  gpu.frameskip.force = &_cbs->fskip_force;
//  gpu.frameskip.dirty = (void *)&_cbs->fskip_dirty;
//  gpu.frameskip.active = 0;
//  gpu.frameskip.frame_ready = 1;
//  gpu.state.hcnt = _cbs->gpu_hcnt;
//  gpu.state.frame_count = _cbs->gpu_frame_count;
//  gpu.state.allow_interlace = _cbs->gpu_neon.allow_interlace;
//  gpu.state.enhancement_enable = _cbs->gpu_neon.enhancement_enable;
//  if (gpu.state.screen_centering_type != _cbs->screen_centering_type
//      || gpu.state.screen_centering_x != _cbs->screen_centering_x
//      || gpu.state.screen_centering_y != _cbs->screen_centering_y) {
//    gpu.state.screen_centering_type = _cbs->screen_centering_type;
//    gpu.state.screen_centering_x = _cbs->screen_centering_x;
//    gpu.state.screen_centering_y = _cbs->screen_centering_y;
//    update_width();
//    update_height();
//  }
//
//  gpu.mmap = _cbs->mmap;
//  gpu.munmap = _cbs->munmap;
//  gpu.gpu_state_change = _cbs->gpu_state_change;
//
//  // delayed vram mmap
//  if (gpu.vram == NULL)
//    map_vram();
//
//  if (_cbs->pl_vout_set_raw_vram)
//    _cbs->pl_vout_set_raw_vram(gpu.vram);
  #ifdef DISP_DEBUG
 //writeLogFile("GL_GPUrearmedCallbacks 1\r\n");
 #endif // DISP_DEBUG
  renderer_set_config(_cbs);
  #ifdef DISP_DEBUG
 //writeLogFile("GL_GPUrearmedCallbacks 2\r\n");
 #endif // DISP_DEBUG
  vout_set_config(_cbs);
}

/* The FPS and debug text go on the picture sent to the TV, not into the game's frame.
 * They are drawn into the EFB just before its copy to the XFB, and the EFB is also the
 * frame the game goes on drawing into when it does not clear it. The text used to stay
 * there: it was only drawn on frames where the game had redrawn the top-left corner (a
 * guess, so it flashed on and off), and the frame was marked unfit for readback while it
 * was there (Ape Escape's pause screen reads its frame back: it got the blue clear).
 * Now the EFB is copied to a texture before the text, and drawn back after the copy to
 * the XFB -- unless that copy clears the EFB anyway. The cost, only with the overlay on
 * and only on such presents: one EFB-sized copy and one full-screen textured quad. */
static void *ovl_buf;
static int ovl_cap, ovl_w, ovl_h;
static int ovl_valid;          /* ovl_buf holds the last frame presented with the overlay saved (OverlayToastIdle) */
static void *ovl_tmp;          /* OverlayToastIdle: the EFB as the game left it, while the last frame is shown again */

/* the whole EFB into buf (ovl_w x ovl_h, RGBA8), by the GP */
static void OverlayCopyEfb(void *buf)
{
    GXRModeObj *m = gx_tv_mode();

    /* no vertical filter or deflicker: they would soften the frame each time it is kept */
    GX_SetCopyFilter(m->aa, m->aa ? m->sample_pattern : NULL, GX_FALSE, NULL);
    GX_SetTexCopySrc(0, 0, ovl_w, ovl_h);
    GX_SetTexCopyDst(ovl_w, ovl_h, GX_TF_RGBA8, GX_FALSE);
    GX_CopyTex(buf, GX_FALSE);
    GX_PixModeSync();
    RestoreDispCopyInfo();
}

static int OverlaySaveEfb(void)
{
    GXRModeObj *m = gx_tv_mode();   /* the mode on the TV */
    int size = GX_GetTexBufferSize(m->fbWidth, m->efbHeight, GX_TF_RGBA8, 0, GX_FALSE);

    if (size > ovl_cap)
    {
        /* Once, for the largest picture (640 x 576, PAL), and kept: the buffer was given back
         * and asked for again at each EFB size change, and with MEM1 nearly full while a game
         * ran the larger one failed -- from then on no overlay was ever drawn (bench Wii,
         * 2026-10-24: the achievement toast drawn 25 times in 1600 vblanks, then never). In
         * MEM2: 1.4 MB of MEM1 took CTR after Spyro down to 192 KB free. */
        int most = GX_GetTexBufferSize(640, 576, GX_TF_RGBA8, 0, GX_FALSE);
        if (ovl_buf || size > most)
            return 0;
        ovl_buf = _mem2_memalign(32, most);
        ovl_cap = ovl_buf ? most : 0;
        if (!ovl_buf) return 0;
        /* only the GP touches it from here on: no CPU line may be written back over it */
        DCInvalidateRange(ovl_buf, most);
    }
    ovl_w = m->fbWidth;
    ovl_h = m->efbHeight;
    OverlayCopyEfb(ovl_buf);
    ovl_valid = 1;
    return 1;
}

/* the plugin's viewport and clip, after an overlay drew with its own */
static void OverlayPluginViewport(void)
{
    glViewport(rRatioRect.left, iResY - (rRatioRect.top + rRatioRect.bottom),
               rRatioRect.right, rRatioRect.bottom);
    bSetClip = TRUE;
    bDisplayNotSet = TRUE;   /* the next primitive looks at bSetClip only then */
}

static void OverlayRestoreEfb(void *buf)
{
    GXRModeObj *m = gx_tv_mode();
    GXTexObj tex;
    Mtx44 proj;
    Mtx mv;

    /* the mode changed between the save and now (SwitchTVModeForDisplay): nothing to restore */
    if (m->fbWidth != ovl_w || m->efbHeight != ovl_h)
        return;

    GX_InvalidateTexAll();   /* the texture cache may hold last present's copy at this address */
    GX_InitTexObj(&tex, buf, ovl_w, ovl_h, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjFilterMode(&tex, GX_NEAR, GX_NEAR);
    GX_LoadTexObj(&tex, GX_TEXMAP0);

    /* EFB pixels exactly: its own viewport and projection, the plugin's put back below */
    GX_SetViewport(0, 0, ovl_w, ovl_h, 0.0f, 1.0f);
    GX_SetScissor(0, 0, ovl_w, ovl_h);
    guOrtho(proj, 0, ovl_h, 0, ovl_w, 0, 1);
    GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
    guMtxIdentity(mv);
    GX_LoadPosMtxImm(mv, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);

    gx_ovl_tex_begin();
    /* the copy holds the EFB's own channel order: no swap on the way back */
    gx_ovl_rgb_state(0);
    gx_ovl_tex_quad(0, 0, (f32)ovl_w, (f32)ovl_h, 0, 0, 1, 1);

    /* the plugin's state: the BGR swap table (gx_vout_render), its viewport, its clip */
    gx_ovl_bgr_swap();
    OverlayPluginViewport();
}

/* The light gun reticle (src/plugins/gpu/soft/drawGX.c) over the whole picture, with the plugin's viewport
 * put back after it as OverlayRestoreEfb does */
extern int gunReticleWanted(void);
extern void drawGunReticles(void);
extern const char *pad_note(int *red);   /* src/wii/PadSSSPSX.c: the ANALOG button's note */
static void OverlayGunReticles(void)
{
    if (!gunReticleWanted())
        return;
    gx_ovl_viewport_full();
    drawGunReticles();
    OverlayPluginViewport();
}

/* The achievement toast (src/features/achievements/ach_toast.c) over the whole picture: it sets its own
 * viewport, and the plugin's is put back after it as OverlayGunReticles does */
extern int ach_toast_wanted(void);
extern void ach_toast_draw(void);
static void OverlayAchToast(void)
{
    if (!ach_toast_wanted())
        return;
    /* GX dither (GxColor 1/2, GxDitherPrim) may be left on by the game's last primitive: not for
     * the pop-up's text and flat shapes, whose pixels it would speckle in a 6 or 5 bit EFB */
    GX_SetDither(GX_FALSE);
    gx_dither_on = -1;
    ach_toast_draw();
    OverlayPluginViewport();
}

/* A pop-up that is moving while the game does not present (loading: the console runs on, its
 * vblanks come, the picture does not change) would freeze: its clock and its drawing are the
 * present's. Once the game has not presented for IDLE_VBL vblanks, each vblank shows the last
 * frame it presented again, with the pop-up (and the FPS text) over it, as a present would.
 * The frame is the copy OverlaySaveEfb made before the overlay, kept while a pop-up animates
 * (flipEGL saves it for a clearing present too); the EFB the game was drawing meanwhile is
 * put aside and back, so nothing the game draws is touched. A present that is still on its way
 * to the XFB, or a mode change since the copy, skips the vblank. No cost while the game
 * presents: the vblank path adds one compare. */
static void OverlayToastIdle(void)
{
    GXRModeObj *m = gx_tv_mode();

    if (!ovl_valid || m->fbWidth != ovl_w || m->efbHeight != ovl_h || gx_vout_busy())
        return;
    if (!ovl_tmp)
    {
        ovl_tmp = _mem2_memalign(32, ovl_cap);
        if (!ovl_tmp)
            return;
        DCInvalidateRange(ovl_tmp, ovl_cap);
    }
    OverlayCopyEfb(ovl_tmp);
    OverlayRestoreEfb(ovl_buf);
    showFpsAndDebugInfo();
    OverlayAchToast();
    gx_vout_render(FALSE);
    OverlayRestoreEfb(ovl_tmp);
    {
        extern void ogx_on_frame_present(int evicted0);   /* deps/opengx/gc_gl.c */
        ogx_on_frame_present(1);
    }
    ogx_state_invalidate();
    glSetLoadMtxFlg();
    PERF_INC(toast_idle);
}

static void flipEGL(void)
{
    int presentSubmitted;
    int overlaySaved = 0;
    int font_drew = 0;
    int overlayRestored = 0;
    unsigned long long flip_t0 = perf_now_us();
    bHiddenRead = FALSE;   /* a present: what was taken before it is shown or gone */
    #ifdef DISP_DEBUG
    sprintf(txtbuffer, "flipEGL %d \r\n", canClearFrameBuf);
    DEBUG_print(txtbuffer, DBG_SPU3);
    writeLogFile(txtbuffer);
    #endif // DISP_DEBUG

    efb_present();   /* efbSync.inc: keep the frame the copy to the XFB may clear */

    /* a frame that will not reach the TV gets no text */
    if ((showFPSonScreen == 1 || gunReticleWanted() || pad_note(NULL) || ach_toast_wanted()) && !gx_vout_busy())
    {
        /* a copy that clears the EFB takes the text with it; otherwise keep what it covers */
        if (!canClearFrameBuf || ach_toast_animating())
            overlaySaved = OverlaySaveEfb();
        if (overlaySaved || canClearFrameBuf)
        {
            font_drew = 1;
            showFpsAndDebugInfo();
            OverlayGunReticles();
            OverlayAchToast();
        }
    }

    /* The 240p button was pressed in the menu: a game that does not change its display mode
     * again would otherwise keep the old EFB size. */
    if (displayModeChanged && TVModeResolution() && bKeepRatio)
        SetAspectRatio();

    // Check if TVMode needs to be changed (240 or 480 lines)
    if (originalMode == ORIGINALMODE_ENABLE)
    {
        extern int backFromMenu;
        if(backFromMenu)
        {
            backFromMenu = 0;
            SwitchTVModeForDisplay();
        }
    }

    /* The copy that clears the EFB leaves the colour of the fill of the next frame's buffer
     * (gpuPrim.c primBlkFill); any other clear (a 24-bit upload) leaves black, the menu's. */
    if (canClearFrameBuf)
    {
        GXColor clear = { 0, 0, 0, 0xFF };
        if (lClearOnSwap)
        {
            clear.r = RED(lClearOnSwapColor);
            clear.g = GREEN(lClearOnSwapColor);
            clear.b = BLUE(lClearOnSwapColor);
        }
        GX_SetCopyClear(clear, GX_MAX_Z24);
    }
    presentSubmitted = gx_vout_render(canClearFrameBuf);
    if (presentSubmitted && canClearFrameBuf)
        MIRROR_OFF(2);       /* the copy cleared the EFB */
    /* the text is in the XFB copy (or the copy was skipped): take it out of the game's frame */
    overlayRestored = overlaySaved && (!presentSubmitted || !canClearFrameBuf);
    if (overlayRestored)
        OverlayRestoreEfb(ovl_buf);
    if (presentSubmitted)
        lastPresentVbl = frame_counter;

#ifdef PERF_PROF
    /* EC = one entry per present: what the present did (flags), how much had been
     * drawn, and the emulated vblank it happened at -- the vblank is what tells an
     * even 30 fps cadence from a stutter, since a frame dump is one image per
     * PRESENT, not one per vblank. */
    perf_prim_trace(0xEC,
                    (canClearFrameBuf ? 1 : 0) | (presentSubmitted ? 2 : 0) |
                    (uploadedScreen ? 4 : 0) | (needFlipEGL ? 8 : 0),
                    (unsigned)(iDrawnSomething & 0xff), (unsigned)g_perf.vblanks,
                    PreviousPSXDisplay.DisplayPosition.x, PreviousPSXDisplay.DisplayPosition.y,
                    PSXDisplay.DisplayPosition.x, PSXDisplay.DisplayPosition.y);
    PERF_INC(pres_total);
    if (canClearFrameBuf) PERF_INC(pres_clear);
    if (!presentSubmitted) PERF_INC(pres_skipped);
#endif


    clearLargeRange = 0;
    uploadedScreen = FALSE;
    needFlipEGL = presentSubmitted ? FALSE : TRUE;
    if (presentSubmitted)
    {
        canClearFrameBuf = FALSE;
        lClearOnSwap = 0;   /* the pending fill's clear went out with this copy */
    }
    RGB24Uploaded = 0;
    glSetLoadMtxFlg();

    extern void ogx_on_frame_present(int evicted0);   /* deps/opengx/gc_gl.c */
    /* The TMEM slot tags survive the present: uploads drop their own tags
     * (ogx_drop_tex_tags), and the only plain-GX TMEM loads during a present are
     * the FPS overlay (IPLFont, texCacheRegionS[0]) and OverlayRestoreEfb
     * (GX_TEXMAP0 = region 0); then only region 0's tag dies. */
    ogx_on_frame_present(font_drew || overlayRestored);
    /* The copy to the TV and the FPS overlay above set GX state with raw GX calls, past
     * OpenGX's state cache: it has to forget what it last set (deps/opengx/gc_gl.c). */
    ogx_state_invalidate();
    perf_present_tick(perf_now_us() - flip_t0);
    { extern unsigned int ws_presents; ws_presents++; }   /* the FPS counter (src/plugins/gpu/soft/oldGpuFps.c) */
}

#include "../../../wii/wiiSXconfig.h"
extern char screenMode;

long GL_GPUopen()
{
 MIRROR_OFF(3);
 int ret;

 InitFPS();

 GPUsetframelimit(0);

 iResX = 640;
 iResY = 480;
 rRatioRect.left   = 0;
// if (screenMode != SCREENMODE_4x3)
// {
//     rRatioRect.left   = -104;
//     iResX = 744;
// }
 iOffscreenDrawing = 0;
 rRatioRect.top=0;
 rRatioRect.right  = iResX;
 rRatioRect.bottom = iResY;

 bIsFirstFrame = TRUE;
 bDisplayNotSet = TRUE;
 bSetClip = TRUE;
 CSTEXTURE = CSVERTEX = CSCOLOR = 0;
 canClearFrameBuf = FALSE;
 lClearOnSwap = 0;
 bDisplayNudged = FALSE;

 InitializeTextureStore();                             // init texture mem
 { extern char gxMask; ogx_mask_exact = gxMask == 0; }  /* GxMask: the textures now are split by it */

 ret = GLinitialize(NULL, NULL);

 gx_vout_open();

 return ret;
}

long GL_GPUclose(void)
{
 MIRROR_OFF(3);
 efb_reset();
 GLcleanup();                                          // close OGL
 return 0;
}

gpu_t glesGpu = {
    GL_GPUopen,
    GL_GPUinit,
    GL_GPUshutdown,
    GL_GPUclose,
    GL_GPUwriteStatus,
    GL_GPUwriteData,
    GL_GPUreadStatus,
    GL_GPUreadData,
    GL_GPUdmaChain,
    GL_GPUupdateLace,
    GL_GPUfreeze,
    GL_GPUreadDataMem,
    GL_GPUwriteDataMem,
    GPUsetframelimit
};

/* Screenshots (src/wii/screenshot.c): the GX-drawn pixels of a VRAM rect go into psxVuw
 * before the picture is read. This is the copy every VRAM read makes (efb_sync). */
static int shot_stats[4];   /* the last gpu_screenshot_sync: tiles, tiles GX had drawn, tiles it could not fill, history on */
extern char menuActive;     /* GamecubeMain.cpp: the menu is up (the game stopped) */
int gpu_screenshot_sync(int x, int y, int w, int h)
{
    int r, tx0, ty0, tx1, ty1, tx, ty, stale = 0;
    unsigned missed0 = efb_misses;

    efb_tiles(x, y, x + w, y + h, &tx0, &ty0, &tx1, &ty1);
    for (ty = ty0; ty < ty1; ty++)
        for (tx = tx0; tx < tx1; tx++)
            if (efb_gx[ty][tx] > efb_cpu[ty][tx])
                stale++;
    efb_sync_from = 3;
    efb_no_learn = menuActive;   /* the menu's picture: a miss there is no read of the game's (issue #19) */
    r = efb_sync(x, y, w, h);
    efb_no_learn = 0;
    efb_sync_from = 0;
    shot_stats[0] = (tx1 - tx0) * (ty1 - ty0);
    shot_stats[1] = stale;
    shot_stats[2] = (int)(efb_misses - missed0);
    shot_stats[3] = efb_history_on();
    return r;
}

/* For the screenshot's log line (src/wii/screenshot.c): what the last sync found */
void gpu_screenshot_stats(int out[4])
{
    memcpy(out, shot_stats, sizeof shot_stats);
}

#include <ogc/lwp_watchdog.h>
#include <unistd.h>

static volatile u16 *const cpReg = (volatile u16 *)0xCC000000;   /* the GP's command processor */
static volatile u16 *const peReg = (volatile u16 *)0xCC001000;   /* its pixel engine */
#define CP_REG32(i)  (cpReg[i] | (u32)cpReg[(i) + 1] << 16)
#define CP_FIFO_BASE 0x10
#define CP_FIFO_END  0x12
#define CP_FIFO_HIGH 0x14   /* the high watermark: past it libogc suspends the thread that writes */
#define CP_FIFO_DIST 0x18   /* bytes written and not yet read */
#define CP_FIFO_WR   0x1a
#define CP_FIFO_RD   0x1c
#define PE_TOKEN     7

/* A token through the FIFO, its arrival polled in the PE token register (no interrupt), for up to
 * ms. The token is never the last one that arrived nor efbSync's next, which counts up from there. */
static int gp_answers(unsigned ms)
{
    const u16 tok = peReg[PE_TOKEN] ^ 0x8000;
    const u64 t0 = gettime();

    GX_SetDrawSync(tok);   /* flushes */
    while (peReg[PE_TOKEN] != tok)
    {
        if (ticks_to_millisecs(gettime() - t0) >= ms)
            return 0;
        usleep(1000);
    }
    return 1;
}

/* The CP state and the FIFO words around the GP's read pointer (what it stopped on) */
static void gp_stall_line(char *line, int n, const char *where, unsigned ms)
{
    u32 rd = CP_REG32(CP_FIFO_RD);
    const u32 *w;
    int k, len;

    len = snprintf(line, n, "gpstall: at=%s ms=%u cpsr=%04x cpcr=%04x pe_token=%04x fifo=%08x-%08x rd=%08x wr=%08x dist=%u high=%u efb_inflight=%d present_inflight=%d words@rd-32:",
                   where, ms, cpReg[0], cpReg[1], peReg[PE_TOKEN], CP_REG32(CP_FIFO_BASE), CP_REG32(CP_FIFO_END),
                   rd, CP_REG32(CP_FIFO_WR), CP_REG32(CP_FIFO_DIST), CP_REG32(CP_FIFO_HIGH),
                   efb_inflight != NULL, gx_vout_busy());
    rd &= 0x1fffffe0;
    if ((rd >= 32 && rd + 32 <= 0x01800000) || (rd >= 0x10000020 && rd + 32 <= 0x14000000))   /* MEM1, MEM2 */
    {
        w = (const u32 *)MEM_PHYSICAL_TO_K1(rd - 32);
        for (k = 0; k < 16 && len < n - 10; k++)
            len += snprintf(line + len, n - len, " %08x", (unsigned)w[k]);
    }
}

/* Reset the GP and drop what it had not read. Those commands are lost, so whatever remembers
 * sending one has to forget it: the copies in flight (efbSync's snapshot, the present's), OpenGX's
 * state cache, the EFB format and the copy settings. The frame being drawn is lost with them. */
static void gp_abort(void)
{
    extern void ogx_gp_reset(void);          /* deps/opengx/gc_gl.c */
    extern void gxFifoReinstall(void);       /* src/ui/libgui/GraphicsGX.cpp */
    extern void gxApplyEfbFormat(int game);

    GX_AbortFrame();
    gxFifoReinstall();
    gx_vout_abort();
    if (efb_inflight)
    {
        efb_inflight->pending = 0;
        efb_inflight = NULL;
        efb_inflight_done = 0;
    }
    ogx_gp_reset();
    gxApplyEfbFormat(1);
    gx_dither_on = -1;
    RestoreDispCopyInfo();
    OverlayPluginViewport();
}

/* Is the GP still working? 1 = yes; 0 = it did not answer for ms: perf.log gets a "gpstall:" line and
 * the GP is reset, for the game to go on with its next frame. ps1-tests gpu/bandwidth under OpenGX
 * stopped the GP on both bench Wiis (2026-12-19; Dolphin runs it to the end): nothing waits on the GP
 * after the test's last present, so the chain's VRAM dump at the last vblank was the first
 * GX_DrawDone, and it never returned (hb.log: psxvbl frozen at the chain's count).
 * The CP interrupt is off meanwhile: with a FIFO near its high watermark the token itself crosses it,
 * and libogc would suspend this thread until the stopped GP has read half of the FIFO. The 16 KiB
 * above the watermark hold the token. */
int gpu_gp_check(const char *where, unsigned ms)
{
    char line[400];
    int alive, back;
    FILE *f;

    __MaskIrq(IRQMASK(IRQ_PI_CP));
    alive = gp_answers(ms);
    if (!alive)
    {
        gp_stall_line(line, sizeof line, where, ms);
        gp_abort();
        back = gp_answers(ms);
        if ((f = perf_log_open()))
        {
            fprintf(f, "%s\ngpstall: after the reset the GP %s, high=%u\n", line, back ? "answers" : "is still stopped", CP_REG32(CP_FIFO_HIGH));
            perf_log_close(f);
        }
    }
    __UnmaskIrq(IRQMASK(IRQ_PI_CP));
    return alive;
}

#ifdef PERF_PROF
/* The input script's "gpstall <vblank> [full]" (PadWiiSX.c): stop the GP for real, with a breakpoint
 * just ahead of what is in the FIFO. One vblank later, with that vblank's commands queued behind it
 * (full: and the FIFO filled to its high watermark), gpu_gp_check has to bring it back. A game that
 * waits for the GP in between (GX_DrawDone) hangs: pick another vblank. */
void gpu_gp_stall_test(unsigned vblank, int full)
{
    int k;

    if (gpuPtr != &glesGpu)
        return;
    if (frame_counter == vblank)
    {
        GXFifoObj fifo;
        void *rd, *wr;
        u8 *at, *end;

        GX_Flush();
        GX_GetCPUFifo(&fifo);
        GX_GetFifoPtrs(&fifo, &rd, &wr);
        at = (u8 *)wr + 64;
        end = (u8 *)GX_GetFifoBase(&fifo) + GX_GetFifoSize(&fifo);
        GX_EnableBreakPt(at < end ? at : at - GX_GetFifoSize(&fifo));
        for (k = 0; k < 4; k++)
            GX_Flush();   /* on past the breakpoint */
    }
    else if (frame_counter == vblank + 1)
    {
        if (full)
        {   /* NOPs, one 32-byte burst short of the watermark; the last 24 bytes stay in the CPU's
             * write-gather pipe, so that the token goes over it */
            while (CP_REG32(CP_FIFO_DIST) + 32 < CP_REG32(CP_FIFO_HIGH))
                wgPipe->U8 = 0;
            for (k = 0; k < 24; k++)
                wgPipe->U8 = 0;
        }
        gpu_gp_check("test", 2000);
    }
}
#endif
