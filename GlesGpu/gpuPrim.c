/***************************************************************************
                          prim.c  -  description
                             -------------------
    begin                : Sun Mar 08 2009
    copyright            : (C) 1999-2009 by Pete Bernert
    web                  : www.pbernert.com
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

#ifdef _IN_GPU_LIB

#define _IN_PRIMDRAW

#include "../gpulib/stdafx.h"
#include "gpuExternals.h"
#include "gpuPlugin.h"
#include "gpuDraw.h"
#include "gpuTexture.h"
#include "gpuPrim.h"
#include "../gpulib/gpu.h"
#include "../Gamecube/DEBUG.h"
#include "../database.h"

/* A textured polygon's affine map gives texels per EFB pixel along x and y (rho, GX's
 * LOD = log2 rho): lx, ly are their squares. Texture coordinates are taken as 256-texel
 * pages (the sub-texture cache's). 0 for a polygon with no area. */
static int tex_footprint(const OGLVertex *v, float *plx, float *ply, float *parea)
{
 float x1 = v[1].x - v[0].x, y1 = v[1].y - v[0].y, x2 = v[2].x - v[0].x, y2 = v[2].y - v[0].y;
 float u1 = (v[1].sow - v[0].sow) * 256.f, w1 = (v[1].tow - v[0].tow) * 256.f;
 float u2 = (v[2].sow - v[0].sow) * 256.f, w2 = (v[2].tow - v[0].tow) * 256.f;
 float det = x1 * y2 - x2 * y1, sx, sy, dudx, dvdx, dudy, dvdy;
 if (det > -0.5f && det < 0.5f) return 0;
 sx = PSXDisplay.DisplayMode.x ? (float)iResX / PSXDisplay.DisplayMode.x : 1.f;   /* EFB pixels per PS1 pixel */
 sy = PSXDisplay.DisplayMode.y ? (float)iResY / PSXDisplay.DisplayMode.y : 1.f;
 dudx = (u1 * y2 - u2 * y1) / det / sx;  dvdx = (w1 * y2 - w2 * y1) / det / sx;
 dudy = (u2 * x1 - u1 * x2) / det / sy;  dvdy = (w2 * x1 - w1 * x2) / det / sy;
 *plx = dudx * dudx + dvdx * dvdx;  *ply = dudy * dudy + dvdy * dvdy;   /* squared */
 *parea = (det < 0 ? -det : det) * 0.5f * sx * sy;
 return 1;
}

/* GxTexMin 2/3 (anisotropic 2x/4x, Docs/GX_QUALITY.md): OpenGX gives a draw the anisotropic filter
 * only when ogx_aniso_ok is set here: a polygon (not a sprite or a tile) with at least one texel
 * per EFB pixel along an axis. A sprite or a magnified polygon is drawn with the plain filter:
 * the taps cannot help it, and over the two STP passes' transparent texels (GxMask) they blur
 * its cut-out edges (Ape Escape's hand). The flag is cleared after the draw.
 * At most 2 (2x) or 4 (4x) texels per pixel along either axis: the Wii spreads its taps over
 * the footprint, and with no smaller mip level to fall to, far ground (Ape Escape's horizon,
 * tens of texels per pixel) took them from the textures beside it in the cache: rows of
 * coloured dashes on the Wii, never in Dolphin, which filters with the PC's own anisotropy.
 * Farther than that the draw keeps the plain linear filter, clean on the Wii. Mipmaps would
 * let the far ground have taps too (Docs/GX_QUALITY.md). */
extern int ogx_aniso_ok;
extern char gxTexMin;
static void aniso_mark(const OGLVertex *v, int poly)
{
 float lx, ly, area, cap = gxTexMin > 2 ? 16.f : 4.f;   /* squared texels per pixel */
 ogx_aniso_ok = gxTexMin > 1 && poly && tex_footprint(v, &lx, &ly, &area) && (lx >= 1.f || ly >= 1.f) &&
                lx <= cap && ly <= cap;
}

#if PERF_PROF_GPUSPLIT
/* PERF_PROF_GPUSPLIT: every call into an OpenGX draw function and into the texture
 * cache is timed, so a primitive divides into preparation and draw (perf.log
 * "gpudraw:"). The macros below turn each call in this file into the timed form. */
/* Where textures are minified (Docs/GX_QUALITY.md): a textured polygon's EFB area goes in
 * lod_px[] by LOD: <0 magnified, 0-1, 1-2, >=2; lod_px[4] = area with x/y footprint ratio >= 2
 * (anisotropic). Sprites (2D rectangles) are left out. */
static void lod_probe(const OGLVertex *v, int quad)
{
 float lx, ly, rho, area;
 if (!tex_footprint(v, &lx, &ly, &area)) return;
 rho = lx > ly ? lx : ly;
 area *= quad ? 2.f : 1.f;
 g_perf.lod_px[rho < 1.f ? 0 : rho < 4.f ? 1 : rho < 16.f ? 2 : 3] += (unsigned long long)area;
 if (rho >= 1.f && (lx > 4.f * ly || ly > 4.f * lx))
  g_perf.lod_px[4] += (unsigned long long)area;
}
static void glPRIMdrawTexturedQuad_t(void *v, int c) { if (!c) lod_probe(v, 1); aniso_mark(v, !c); PERF_TIME(ogx_draw_ticks, glPRIMdrawTexturedQuad(v, c)); ogx_aniso_ok = 0; g_perf.ogx_draw_calls++; }
static void glPRIMdrawTexturedTri_t(void *v) { lod_probe(v, 0); aniso_mark(v, 1); PERF_TIME(ogx_draw_ticks, glPRIMdrawTexturedTri(v)); ogx_aniso_ok = 0; g_perf.ogx_draw_calls++; }
static void glPRIMdrawTexGouraudTriColor_t(void *v) { lod_probe(v, 0); aniso_mark(v, 1); PERF_TIME(ogx_draw_ticks, glPRIMdrawTexGouraudTriColor(v)); ogx_aniso_ok = 0; g_perf.ogx_draw_calls++; }
static void glPRIMdrawTexGouraudTriColorQuad_t(void *v) { lod_probe(v, 1); aniso_mark(v, 1); PERF_TIME(ogx_draw_ticks, glPRIMdrawTexGouraudTriColorQuad(v)); ogx_aniso_ok = 0; g_perf.ogx_draw_calls++; }
static void glPRIMdrawTri_t(void *v) { PERF_TIME(ogx_draw_ticks, glPRIMdrawTri(v)); g_perf.ogx_draw_calls++; }
static void glPRIMdrawTri2_t(void *v) { PERF_TIME(ogx_draw_ticks, glPRIMdrawTri2(v)); g_perf.ogx_draw_calls++; }
static void glPRIMdrawGouraudTriColor_t(void *v) { PERF_TIME(ogx_draw_ticks, glPRIMdrawGouraudTriColor(v)); g_perf.ogx_draw_calls++; }
static void glPRIMdrawGouraudTri2Color_t(void *v) { PERF_TIME(ogx_draw_ticks, glPRIMdrawGouraudTri2Color(v)); g_perf.ogx_draw_calls++; }
static void glPRIMdrawFlatLine_t(void *v) { PERF_TIME(ogx_draw_ticks, glPRIMdrawFlatLine(v)); g_perf.ogx_draw_calls++; }
static void glPRIMdrawGouraudLine_t(void *v) { PERF_TIME(ogx_draw_ticks, glPRIMdrawGouraudLine(v)); g_perf.ogx_draw_calls++; }
static void glPRIMdrawQuad_t(void *v) { PERF_TIME(ogx_draw_ticks, glPRIMdrawQuad(v)); g_perf.ogx_draw_calls++; }
static GLuint SelectSubTextureS_t(int m, unsigned int c) { GLuint r; PERF_TIME(gpu_tex_ticks, r = SelectSubTextureS(m, c)); return r; }
#define glPRIMdrawTexturedQuad glPRIMdrawTexturedQuad_t
#define glPRIMdrawTexturedTri glPRIMdrawTexturedTri_t
#define glPRIMdrawTexGouraudTriColor glPRIMdrawTexGouraudTriColor_t
#define glPRIMdrawTexGouraudTriColorQuad glPRIMdrawTexGouraudTriColorQuad_t
#define glPRIMdrawTri glPRIMdrawTri_t
#define glPRIMdrawTri2 glPRIMdrawTri2_t
#define glPRIMdrawGouraudTriColor glPRIMdrawGouraudTriColor_t
#define glPRIMdrawGouraudTri2Color glPRIMdrawGouraudTri2Color_t
#define glPRIMdrawFlatLine glPRIMdrawFlatLine_t
#define glPRIMdrawGouraudLine glPRIMdrawGouraudLine_t
#define glPRIMdrawQuad glPRIMdrawQuad_t
#define SelectSubTextureS SelectSubTextureS_t
#else
static void glPRIMdrawTexturedQuad_a(void *v, int c) { aniso_mark(v, !c); glPRIMdrawTexturedQuad(v, c); ogx_aniso_ok = 0; }
static void glPRIMdrawTexturedTri_a(void *v) { aniso_mark(v, 1); glPRIMdrawTexturedTri(v); ogx_aniso_ok = 0; }
static void glPRIMdrawTexGouraudTriColor_a(void *v) { aniso_mark(v, 1); glPRIMdrawTexGouraudTriColor(v); ogx_aniso_ok = 0; }
static void glPRIMdrawTexGouraudTriColorQuad_a(void *v) { aniso_mark(v, 1); glPRIMdrawTexGouraudTriColorQuad(v); ogx_aniso_ok = 0; }
#define glPRIMdrawTexturedQuad glPRIMdrawTexturedQuad_a
#define glPRIMdrawTexturedTri glPRIMdrawTexturedTri_a
#define glPRIMdrawTexGouraudTriColor glPRIMdrawTexGouraudTriColor_a
#define glPRIMdrawTexGouraudTriColorQuad glPRIMdrawTexGouraudTriColorQuad_a
#endif

////////////////////////////////////////////////////////////////////////
// defines
////////////////////////////////////////////////////////////////////////

/* Per-primitive command logging. Each of these turns on a block that builds a line with
 * sprintf and hands it to writeLogFile(), for every primitive of that kind a game draws.
 * writeLogFile() returns at once unless the Debug menu switched logging on, but the
 * sprintf runs either way, and a game draws over a million primitives a minute.
 *
 * They were all defined here, so every debug build paid for them. Ask for the one you
 * want instead:
 *
 *   PROBES="-DCMD_LOG_2D" bash scripts/build.sh debug
 *
 * and turn logging on in the Debug menu, or nothing is written. */
/* #define CMD_LOG_3D      polygons */
/* #define CMD_LOG_2D      rectangles, sprites, fills, image moves */
/* #define CMD_LOG_LINE    lines */
/* #define CMD_LOG_GT4FT4  the two four-point textured polygons */

static short logType = 0;

#define DEFOPAQUEON  glAlphaFunc(GL_EQUAL,0.0f);bBlendEnable=FALSE;glDisable(GL_BLEND);
#define DEFOPAQUEOFF glAlphaFunc(GL_GREATER,0.49f);
#define fpoint(x) x
////////////////////////////////////////////////////////////////////////
// globals
////////////////////////////////////////////////////////////////////////


BOOL           bDrawTextured;                          // current active drawing states
BOOL           bDrawSmoothShaded;
BOOL           bOldSmoothShaded;
BOOL           bDrawNonShaded;
int            iOffscreenDrawing = 0;
int            iDrawnSomething=0;                      // since the last present: 0x1 primitives, 0x2 upload, 0x4 fill, 0x8 image load, 0x10 tile

BOOL           bRenderFrontBuffer = FALSE;             // flag for front buffer rendering

//GLubyte        ubGloAlpha;                             // texture alpha
//GLubyte        ubGloColAlpha;                          // color alpha
int            iFilterType;                            // type of filter
BOOL           bFullVRam = TRUE;                      // sign for tex win
BOOL           bDrawDither;                            // sign for dither
GLuint         gTexName;                               // binded texture
BOOL           bTexEnabled;                            // texture enable flag
BOOL           bBlendEnable;                           // blend enable flag
PSXRect_t      xrUploadArea;                           // rect to upload
PSXRect_t      xrUploadAreaIL;                         // rect to upload
PSXRect_t      xrUploadAreaRGB24;                      // rect to upload rgb24
int            iSpriteTex = 0;                         // flag for "hey, it's a sprite"

BOOL           bNeedUploadAfter = FALSE;               // sign for uploading in next frame
BOOL           bNeedUploadTest = FALSE;                // sign for upload test
BOOL           bUsingMovie = FALSE;                    // movie active flag
/* set around UploadScreen by a VRAM move or an image load: the uploaded pixels are the CPU's
 * own, so black is drawn (LoadTextureMovie) */
int            bUploadOpaque = 0;
/* UploadScreen skipped an upload because the display was off (gpuPlugin.c, GP1 03) */
int            uploadSkippedWhileOff = 0;
PSXRect_t      xrMovieArea;                            // rect for movie upload
short          sSprite_ux2;                            // needed for sprire adjust
short          sSprite_vy2;                            //
unsigned int   ulOLDCOL = 0;                           // active color
unsigned int   ulClutID;                               // clut

//unsigned int  dwActFixes=0;
//unsigned int  dwEmuFixes=0;
BOOL          bUseFixes;

short         sxmin, sxmax, symin, symax;
unsigned int CSVERTEX = 0, CSCOLOR = 0, CSTEXTURE = 0;

static unsigned short noNeedMulConstColor = 0;


void offsetPSX4 ( void )
{
    lx0 += PSXDisplay.DrawOffset.x;
    ly0 += PSXDisplay.DrawOffset.y;
    lx1 += PSXDisplay.DrawOffset.x;
    ly1 += PSXDisplay.DrawOffset.y;
    lx2 += PSXDisplay.DrawOffset.x;
    ly2 += PSXDisplay.DrawOffset.y;
    lx3 += PSXDisplay.DrawOffset.x;
    ly3 += PSXDisplay.DrawOffset.y;
}

////////////////////////////////////////////////////////////////////////
// Update global TP infos
////////////////////////////////////////////////////////////////////////

static inline void UpdateGlobalTP ( unsigned short gdata )
{
    GlobalTextAddrX = ( gdata << 6 ) & 0x3c0;
    GlobalTextAddrY = ( gdata << 4 ) & 0x100;        // "normal" psx gpu

    GlobalTextTP = ( gdata >> 7 ) & 0x3;                  // tex mode (4,8,15)
    if ( GlobalTextTP == 3 ) GlobalTextTP = 2;            // seen in Wild9 :(
    GlobalTextABR = ( gdata >> 5 ) & 0x3;                 // blend mode

    GlobalTexturePage = ( GlobalTextAddrX >> 6 ) + ( GlobalTextAddrY >> 4 );

    STATUSREG &= ~0x01ff;                                 // Clear the necessary bits
    STATUSREG |= ( gdata & 0x01ff );                      // set the necessary bits
}

////////////////////////////////////////////////////////////////////////
// Some ASM color convertion... Lewpy's special...
////////////////////////////////////////////////////////////////////////

#define DoubleBGR2RGB(a) (a)

static inline unsigned short BGR24to16 (uint32_t BGR)
{
    return (unsigned short)(((BGR>>3)&0x1f)|((BGR&0xf80000)>>9)|((BGR&0xf800)>>6));
}


//#define VERTEX_STRIDE    5
//#define VERTEX2_STRIDE   6
//#define VERTEX2_COL_STRIDE   24
//
//////////////////////////////////////////////////////////////////////////
//// OpenGL primitive drawing commands
//////////////////////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawTexturedQuad ( OGLVertex* vertex1, OGLVertex* vertex2,
//        OGLVertex* vertex3, OGLVertex* vertex4 )
//{
//
//
//    Vertex v[4];
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//    v[0].st.x = fpoint ( vertex1->sow );
//    v[0].st.y = fpoint ( vertex1->tow );
//
//    v[1].xyz.x = fpoint ( vertex2->x );
//    v[1].xyz.y = fpoint ( vertex2->y );
//    v[1].xyz.z = fpoint ( vertex2->z );
//    v[1].st.x = fpoint ( vertex2->sow );
//    v[1].st.y = fpoint ( vertex2->tow );
//
//    v[2].xyz.x = fpoint ( vertex4->x );
//    v[2].xyz.y = fpoint ( vertex4->y );
//    v[2].xyz.z = fpoint ( vertex4->z );
//    v[2].st.x = fpoint ( vertex4->sow );
//    v[2].st.y = fpoint ( vertex4->tow );
//
//    v[3].xyz.x = fpoint ( vertex3->x );
//    v[3].xyz.y = fpoint ( vertex3->y );
//    v[3].xyz.z = fpoint ( vertex3->z );
//    v[3].st.x = fpoint ( vertex3->sow );
//    v[3].st.y = fpoint ( vertex3->tow );
//
//#if defined(DISP_DEBUG)
////sprintf(txtbuffer, "Coord1 %2.2f %2.2f %2.2f %2.2f %2.2f %2.2f %2.2f %2.2f\r\n", vertex1->sow, vertex1->tow, vertex2->sow, vertex2->tow, vertex3->sow, vertex3->tow, vertex4->sow, vertex4->tow);
////writeLogFile(txtbuffer);
////sprintf(txtbuffer, "gl_ux %d %d %d %d %d %d %d %d\r\n", gl_ux[0], gl_ux[1], gl_ux[2], gl_ux[3], gl_ux[4], gl_ux[5], gl_ux[6], gl_ux[7]);
////sprintf(txtbuffer, "sizeof(v[0]) %d\r\n", sizeof(v[0]) / sizeof(float));
////DEBUG_print(txtbuffer, DBG_CORE3);
////sprintf(txtbuffer, "Vertex1 %2.2f %2.2f %2.2f %2.2f %2.2f %2.2f %2.2f %2.2f\r\n", vertex1->x, vertex1->y, vertex2->x, vertex2->y, vertex3->x, vertex3->y, vertex4->x, vertex4->y);
////writeLogFile(txtbuffer);
////sprintf(txtbuffer, "gl_uy %d %d %d %d\r\n", gl_vy[0], gl_vy[1], gl_vy[2], gl_vy[3]);
////DEBUG_print(txtbuffer, DBG_GPU1);
//#endif // DISP_DEBUG
//
//    if ( CSCOLOR == 1 ) glDisableClientState ( GL_COLOR_ARRAY );
//    glError();
//    if ( CSTEXTURE == 0 ) glEnableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    glTexCoordPointer ( 2, GL_FLOAT, VERTEX_STRIDE, &v[0].st );
//    glError();
//    glVertexPointer ( 3, GL_FLOAT, VERTEX_STRIDE, &v[0].xyz );
//    glError();
//    glDrawArrays ( GL_TRIANGLE_STRIP, 0, 4 );
//    glError();
//    CSTEXTURE = CSVERTEX = 1;
//    CSCOLOR = 0;
//}
//
///////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawTexturedTri ( OGLVertex* vertex1, OGLVertex* vertex2,
//        OGLVertex* vertex3 )
//{
//    Vertex v[3];
//    if ( vertex1->x == 0 && vertex1->y == 0 && vertex2->x == 0 && vertex2->y == 0 && vertex3->x == 0 && vertex3->y == 0 ) return;
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//    v[0].st.x = fpoint ( vertex1->sow );
//    v[0].st.y = fpoint ( vertex1->tow );
//
//    v[1].xyz.x = fpoint ( vertex2->x );
//    v[1].xyz.y = fpoint ( vertex2->y );
//    v[1].xyz.z = fpoint ( vertex2->z );
//    v[1].st.x = fpoint ( vertex2->sow );
//    v[1].st.y = fpoint ( vertex2->tow );
//
//    v[2].xyz.x = fpoint ( vertex3->x );
//    v[2].xyz.y = fpoint ( vertex3->y );
//    v[2].xyz.z = fpoint ( vertex3->z );
//    v[2].st.x = fpoint ( vertex3->sow );
//    v[2].st.y = fpoint ( vertex3->tow );
//    if ( CSCOLOR == 1 ) glDisableClientState ( GL_COLOR_ARRAY );
//    glError();
//    if ( CSTEXTURE == 0 ) glEnableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    glTexCoordPointer ( 2, GL_FLOAT, VERTEX_STRIDE, &v[0].st );
//    glError();
//    glVertexPointer ( 3, GL_FLOAT, VERTEX_STRIDE, &v[0].xyz );
//    glError();
//#if defined(DISP_DEBUG)
////sprintf(txtbuffer, "Coord2 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->sow, vertex1->tow, vertex2->sow, vertex2->tow, vertex3->sow, vertex3->tow);
////    sprintf ( txtbuffer, "Coord2 %d %d %d %d %d %d\r\n", gl_ux[0], gl_vy[0], gl_ux[1], gl_vy[1], gl_ux[2], gl_vy[2] );
////    DEBUG_print ( txtbuffer, DBG_CORE3 );
////    sprintf ( txtbuffer, "Vertex2 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->x, vertex1->y, vertex2->x, vertex2->y, vertex3->x, vertex3->y );
////    DEBUG_print ( txtbuffer, DBG_GPU1 );
//#endif // DISP_DEBUG
//    glDrawArrays ( GL_TRIANGLES, 0, 3 );
//    glError();
//    CSTEXTURE = CSVERTEX = 1;
//    CSCOLOR = 0;
//
//}
//
///////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawTexGouraudTriColor ( OGLVertex* vertex1, OGLVertex* vertex2,
//        OGLVertex* vertex3 )
//{
//
//    Vertex2 v[3];
//    if ( vertex1->x == 0 && vertex1->y == 0 && vertex2->x == 0 && vertex2->y == 0 && vertex3->x == 0 && vertex3->y == 0 ) return;
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//    v[0].st.x = fpoint ( vertex1->sow );
//    v[0].st.y = fpoint ( vertex1->tow );
//    v[0].rgba.r = vertex1->c.col.b;
//    v[0].rgba.g = vertex1->c.col.g;
//    v[0].rgba.b = vertex1->c.col.r;
//    v[0].rgba.a = vertex1->c.col.a;
//
//    v[1].xyz.x = fpoint ( vertex2->x );
//    v[1].xyz.y = fpoint ( vertex2->y );
//    v[1].xyz.z = fpoint ( vertex2->z );
//    v[1].st.x = fpoint ( vertex2->sow );
//    v[1].st.y = fpoint ( vertex2->tow );
//    v[1].rgba.r = vertex2->c.col.b;
//    v[1].rgba.g = vertex2->c.col.g;
//    v[1].rgba.b = vertex2->c.col.r;
//    v[1].rgba.a = vertex2->c.col.a;
//
//    v[2].xyz.x = fpoint ( vertex3->x );
//    v[2].xyz.y = fpoint ( vertex3->y );
//    v[2].xyz.z = fpoint ( vertex3->z );
//    v[2].st.x = fpoint ( vertex3->sow );
//    v[2].st.y = fpoint ( vertex3->tow );
//    v[2].rgba.r = vertex3->c.col.b;
//    v[2].rgba.g = vertex3->c.col.g;
//    v[2].rgba.b = vertex3->c.col.r;
//    v[2].rgba.a = vertex3->c.col.a;
//
//    if ( CSTEXTURE == 0 ) glEnableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    if ( CSCOLOR == 0 ) glEnableClientState ( GL_COLOR_ARRAY );
//    glError();
//
//    glTexCoordPointer ( 2, GL_FLOAT, VERTEX2_STRIDE, &v[0].st );
//    glError();
//    glVertexPointer ( 3, GL_FLOAT, VERTEX2_STRIDE, &v[0].xyz );
//    glError();
//    glColorPointer ( 4, GL_UNSIGNED_BYTE, VERTEX2_COL_STRIDE, &v[0].rgba );
//    glError();
//#if defined(DISP_DEBUG)
////sprintf(txtbuffer, "Coord3 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->sow, vertex1->tow, vertex2->sow, vertex2->tow, vertex3->sow, vertex3->tow);
////    sprintf ( txtbuffer, "Coord3 %d %d %d %d %d %d\r\n", gl_ux[0], gl_vy[0], gl_ux[1], gl_vy[1], gl_ux[2], gl_vy[2] );
////    DEBUG_print ( txtbuffer, DBG_CORE3 );
////    sprintf ( txtbuffer, "Vertex3 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->x, vertex1->y, vertex2->x, vertex2->y, vertex3->x, vertex3->y );
////    DEBUG_print ( txtbuffer, DBG_GPU1 );
//#endif // DISP_DEBUG
//    glDrawArrays ( GL_TRIANGLES, 0, 3 );
//    glError();
//    CSTEXTURE = CSVERTEX = CSCOLOR = 1;
//}
//
///////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawTexGouraudTriColorQuad ( OGLVertex* vertex1, OGLVertex* vertex2,
//        OGLVertex* vertex3, OGLVertex* vertex4 )
//{
//    Vertex2 v[4];
//    if ( vertex1->x == 0 && vertex1->y == 0 && vertex2->x == 0 && vertex2->y == 0 && vertex3->x == 0 && vertex3->y == 0 && vertex4->x == 0 && vertex4->y == 0 ) return;
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//    v[0].st.x = fpoint ( vertex1->sow );
//    v[0].st.y = fpoint ( vertex1->tow );
//    v[0].rgba.r = vertex1->c.col.b;
//    v[0].rgba.g = vertex1->c.col.g;
//    v[0].rgba.b = vertex1->c.col.r;
//    v[0].rgba.a = vertex1->c.col.a;
//
//    v[1].xyz.x = fpoint ( vertex2->x );
//    v[1].xyz.y = fpoint ( vertex2->y );
//    v[1].xyz.z = fpoint ( vertex2->z );
//    v[1].st.x = fpoint ( vertex2->sow );
//    v[1].st.y = fpoint ( vertex2->tow );
//    v[1].rgba.r = vertex2->c.col.b;
//    v[1].rgba.g = vertex2->c.col.g;
//    v[1].rgba.b = vertex2->c.col.r;
//    v[1].rgba.a = vertex2->c.col.a;
//
//    v[2].xyz.x = fpoint ( vertex4->x );
//    v[2].xyz.y = fpoint ( vertex4->y );
//    v[2].xyz.z = fpoint ( vertex4->z );
//    v[2].st.x = fpoint ( vertex4->sow );
//    v[2].st.y = fpoint ( vertex4->tow );
//    v[2].rgba.r = vertex4->c.col.b;
//    v[2].rgba.g = vertex4->c.col.g;
//    v[2].rgba.b = vertex4->c.col.r;
//    v[2].rgba.a = vertex4->c.col.a;
//
//    v[3].xyz.x = fpoint ( vertex3->x );
//    v[3].xyz.y = fpoint ( vertex3->y );
//    v[3].xyz.z = fpoint ( vertex3->z );
//    v[3].st.x = fpoint ( vertex3->sow );
//    v[3].st.y = fpoint ( vertex3->tow );
//    v[3].rgba.r = vertex3->c.col.b;
//    v[3].rgba.g = vertex3->c.col.g;
//    v[3].rgba.b = vertex3->c.col.r;
//    v[3].rgba.a = vertex3->c.col.a;
//
//    if ( CSTEXTURE == 0 ) glEnableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    if ( CSCOLOR == 0 ) glEnableClientState ( GL_COLOR_ARRAY );
//    glError();
//
//    glTexCoordPointer ( 2, GL_FLOAT, VERTEX2_STRIDE, &v[0].st );
//    glError();
//    glVertexPointer ( 3, GL_FLOAT, VERTEX2_STRIDE, &v[0].xyz );
//    glError();
//    glColorPointer ( 4, GL_UNSIGNED_BYTE, VERTEX2_COL_STRIDE, &v[0].rgba );
//    glError();
//
//#if defined(DISP_DEBUG)
////    sprintf ( txtbuffer, "Coord4 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->sow, vertex1->tow, vertex2->sow, vertex2->tow, vertex3->sow, vertex3->tow, vertex4->sow, vertex4->tow );
////    DEBUG_print ( txtbuffer, DBG_CORE3 );
////sprintf(txtbuffer, "Vertex4 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->x, vertex1->y, vertex2->x, vertex2->y, vertex3->x, vertex3->y, vertex4->x, vertex4->y);
////DEBUG_print(txtbuffer, DBG_GPU1);
//#endif // DISP_DEBUG
//    glDrawArrays ( GL_TRIANGLE_STRIP, 0, 4 );
//    glError();
//    CSTEXTURE = CSVERTEX = CSCOLOR = 1;
//}
//
///////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawTri ( OGLVertex* vertex1, OGLVertex* vertex2, OGLVertex* vertex3 )
//{
//    Vertex2 v[3];
//    if ( vertex1->x == 0 && vertex1->y == 0 && vertex2->x == 0 && vertex2->y == 0 && vertex3->x == 0 && vertex3->y == 0 ) return;
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//
//    v[1].xyz.x = fpoint ( vertex2->x );
//    v[1].xyz.y = fpoint ( vertex2->y );
//    v[1].xyz.z = fpoint ( vertex2->z );
//
//    v[2].xyz.x = fpoint ( vertex3->x );
//    v[2].xyz.y = fpoint ( vertex3->y );
//    v[2].xyz.z = fpoint ( vertex3->z );
//
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    if ( CSTEXTURE == 1 ) glDisableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//    if ( CSCOLOR == 1 ) glDisableClientState ( GL_COLOR_ARRAY );
//    glError();
//
//#if defined(DISP_DEBUG)
////    sprintf ( txtbuffer, "Vertex5 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->x, vertex1->y, vertex2->x, vertex2->y, vertex3->x, vertex3->y );
////    DEBUG_print ( txtbuffer, DBG_GPU1 );
//#endif // DISP_DEBUG
//    glVertexPointer ( 3, GL_FLOAT, VERTEX2_STRIDE, &v[0].xyz );
//    glError();
//    glDrawArrays ( GL_TRIANGLES, 0, 3 );
//    glError();
//    CSVERTEX = 1;
//    CSTEXTURE = CSCOLOR = 0;
//
//}
//
///////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawTri2 ( OGLVertex* vertex1, OGLVertex* vertex2,
//                                    OGLVertex* vertex3, OGLVertex* vertex4 )
//{
//    Vertex2 v[4];
//    if ( vertex1->x == 0 && vertex1->y == 0 && vertex2->x == 0 && vertex2->y == 0 && vertex3->x == 0 && vertex3->y == 0 && vertex4->x == 0 && vertex4->y == 0 ) return;
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//
//
//    v[1].xyz.x = fpoint ( vertex3->x );
//    v[1].xyz.y = fpoint ( vertex3->y );
//    v[1].xyz.z = fpoint ( vertex3->z );
//
//
//    v[2].xyz.x = fpoint ( vertex2->x );
//    v[2].xyz.y = fpoint ( vertex2->y );
//    v[2].xyz.z = fpoint ( vertex2->z );
//
//
//    v[3].xyz.x = fpoint ( vertex4->x );
//    v[3].xyz.y = fpoint ( vertex4->y );
//    v[3].xyz.z = fpoint ( vertex4->z );
//
//
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    if ( CSTEXTURE == 1 ) glDisableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//    if ( CSCOLOR == 1 ) glDisableClientState ( GL_COLOR_ARRAY );
//    glError();
//
//#if defined(DISP_DEBUG)
////    sprintf ( txtbuffer, "Coord6 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->sow, vertex1->tow, vertex3->sow, vertex3->tow, vertex2->sow, vertex2->tow, vertex4->sow, vertex4->tow );
////    DEBUG_print ( txtbuffer, DBG_CORE3 );
////sprintf(txtbuffer, "Vertex6 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->x, vertex1->y, vertex3->x, vertex3->y, vertex2->x, vertex2->y, vertex4->x, vertex4->y);
////DEBUG_print(txtbuffer, DBG_GPU1);
//#endif // DISP_DEBUG
//    glVertexPointer ( 3, GL_FLOAT, VERTEX2_STRIDE, &v[0].xyz );
//    glError();
//    glDrawArrays ( GL_TRIANGLE_STRIP, 0, 4 );
//    glError();
//    CSVERTEX = 1;
//    CSTEXTURE = CSCOLOR = 0;
//}
//
///////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawGouraudTriColor ( OGLVertex* vertex1, OGLVertex* vertex2,
//        OGLVertex* vertex3 )
//{
//    Vertex2 v[3];
//    if ( vertex1->x == 0 && vertex1->y == 0 && vertex2->x == 0 && vertex2->y == 0 && vertex3->x == 0 && vertex3->y == 0 ) return;
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//    v[0].rgba.r = vertex1->c.col.b;
//    v[0].rgba.g = vertex1->c.col.g;
//    v[0].rgba.b = vertex1->c.col.r;
//    v[0].rgba.a = vertex1->c.col.a;
//
//    v[1].xyz.x = fpoint ( vertex2->x );
//    v[1].xyz.y = fpoint ( vertex2->y );
//    v[1].xyz.z = fpoint ( vertex2->z );
//    v[1].rgba.r = vertex2->c.col.b;
//    v[1].rgba.g = vertex2->c.col.g;
//    v[1].rgba.b = vertex2->c.col.r;
//    v[1].rgba.a = vertex2->c.col.a;
//
//    v[2].xyz.x = fpoint ( vertex3->x );
//    v[2].xyz.y = fpoint ( vertex3->y );
//    v[2].xyz.z = fpoint ( vertex3->z );
//    v[2].rgba.r = vertex3->c.col.b;
//    v[2].rgba.g = vertex3->c.col.g;
//    v[2].rgba.b = vertex3->c.col.r;
//    v[2].rgba.a = vertex3->c.col.a;
//
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    if ( CSCOLOR == 0 ) glEnableClientState ( GL_COLOR_ARRAY );
//    glError();
//    if ( CSTEXTURE == 1 ) glDisableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//
//    glVertexPointer ( 3, GL_FLOAT, VERTEX2_STRIDE, &v[0].xyz );
//    glError();
//    glColorPointer ( 4, GL_UNSIGNED_BYTE, VERTEX2_COL_STRIDE, &v[0].rgba );
//    glError();
//
//#if defined(DISP_DEBUG)
////    sprintf ( txtbuffer, "Coord7 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->sow, vertex1->tow, vertex2->sow, vertex2->tow, vertex3->sow, vertex3->tow );
////sprintf(txtbuffer, "Coord7 %d %d %d %d %d %d\r\n", gl_ux[0], gl_vy[0], gl_ux[1], gl_vy[1], gl_ux[2], gl_vy[2]);
////    DEBUG_print ( txtbuffer, DBG_CORE3 );
////sprintf(txtbuffer, "Vertex7 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->x, vertex1->y, vertex2->x, vertex2->y, vertex3->x, vertex3->y);
////DEBUG_print(txtbuffer, DBG_GPU1);
//#endif // DISP_DEBUG
//    glDrawArrays ( GL_TRIANGLES, 0, 3 );
//    glError();
//    CSVERTEX = CSCOLOR = 1;
//    CSTEXTURE = 0;
//}
//
///////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawGouraudTri2Color ( OGLVertex* vertex1, OGLVertex* vertex2,
//        OGLVertex* vertex3, OGLVertex* vertex4 )
//{
//    Vertex2 v[4];
//    if ( vertex1->x == 0 && vertex1->y == 0 && vertex2->x == 0 && vertex2->y == 0 && vertex3->x == 0 && vertex3->y == 0 && vertex4->x == 0 && vertex4->y == 0 ) return;
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//    v[0].rgba.r = vertex1->c.col.b;
//    v[0].rgba.g = vertex1->c.col.g;
//    v[0].rgba.b = vertex1->c.col.r;
//    v[0].rgba.a = vertex1->c.col.a;
//
//    v[1].xyz.x = fpoint ( vertex2->x );
//    v[1].xyz.y = fpoint ( vertex2->y );
//    v[1].xyz.z = fpoint ( vertex2->z );
//    v[1].rgba.r = vertex2->c.col.b;
//    v[1].rgba.g = vertex2->c.col.g;
//    v[1].rgba.b = vertex2->c.col.r;
//    v[1].rgba.a = vertex2->c.col.a;
//
//    v[2].xyz.x = fpoint ( vertex3->x );
//    v[2].xyz.y = fpoint ( vertex3->y );
//    v[2].xyz.z = fpoint ( vertex3->z );
//    v[2].rgba.r = vertex3->c.col.b;
//    v[2].rgba.g = vertex3->c.col.g;
//    v[2].rgba.b = vertex3->c.col.r;
//    v[2].rgba.a = vertex3->c.col.a;
//
//    v[3].xyz.x = fpoint ( vertex4->x );
//    v[3].xyz.y = fpoint ( vertex4->y );
//    v[3].xyz.z = fpoint ( vertex4->z );
//    v[3].rgba.r = vertex4->c.col.b;
//    v[3].rgba.g = vertex4->c.col.g;
//    v[3].rgba.b = vertex4->c.col.r;
//    v[3].rgba.a = vertex4->c.col.a;
//
//    if ( CSTEXTURE == 1 ) glDisableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    if ( CSCOLOR == 0 ) glEnableClientState ( GL_COLOR_ARRAY );
//    glError();
//
//    glVertexPointer ( 3, GL_FLOAT, VERTEX2_STRIDE, &v[0].xyz );
//    glError();
//    glColorPointer ( 4, GL_UNSIGNED_BYTE, VERTEX2_COL_STRIDE, &v[0].rgba );
//    glError();
//
//#if defined(DISP_DEBUG)
////    sprintf ( txtbuffer, "Coord8 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->sow, vertex1->tow, vertex2->sow, vertex2->tow, vertex3->sow, vertex3->tow, vertex4->sow, vertex4->tow );
////    DEBUG_print ( txtbuffer, DBG_CORE3 );
////sprintf(txtbuffer, "Vertex8 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->x, vertex1->y, vertex2->x, vertex2->y, vertex3->x, vertex3->y, vertex4->x, vertex4->y);
////DEBUG_print(txtbuffer, DBG_GPU1);
//#endif // DISP_DEBUG
//    glDrawArrays ( GL_TRIANGLE_STRIP, 0, 4 );
//    glError();
//    CSTEXTURE = 0;
//    CSVERTEX = CSCOLOR = 1;
//}
//
///////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawFlatLine ( OGLVertex* vertex1, OGLVertex* vertex2, OGLVertex* vertex3, OGLVertex* vertex4 )
//{
//    Vertex2 v[4];
//    if ( vertex1->x == 0 && vertex1->y == 0 && vertex2->x == 0 && vertex2->y == 0 && vertex3->x == 0 && vertex3->y == 0 && vertex4->x == 0 && vertex4->y == 0 ) return;
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//    v[0].rgba.r = vertex1->c.col.b;
//    v[0].rgba.g = vertex1->c.col.g;
//    v[0].rgba.b = vertex1->c.col.r;
//    v[0].rgba.a = vertex1->c.col.a;
//
//    v[1].xyz.x = fpoint ( vertex2->x );
//    v[1].xyz.y = fpoint ( vertex2->y );
//    v[1].xyz.z = fpoint ( vertex2->z );
//    v[1].rgba.r = vertex1->c.col.b;
//    v[1].rgba.g = vertex1->c.col.g;
//    v[1].rgba.b = vertex1->c.col.r;
//    v[1].rgba.a = vertex1->c.col.a;
//
//    v[2].xyz.x = fpoint ( vertex4->x );
//    v[2].xyz.y = fpoint ( vertex4->y );
//    v[2].xyz.z = fpoint ( vertex4->z );
//    v[2].rgba.r = vertex1->c.col.b;
//    v[2].rgba.g = vertex1->c.col.g;
//    v[2].rgba.b = vertex1->c.col.r;
//    v[2].rgba.a = vertex1->c.col.a;
//
//    v[3].xyz.x = fpoint ( vertex3->x );
//    v[3].xyz.y = fpoint ( vertex3->y );
//    v[3].xyz.z = fpoint ( vertex3->z );
//    v[3].rgba.r = vertex1->c.col.b;
//    v[3].rgba.g = vertex1->c.col.g;
//    v[3].rgba.b = vertex1->c.col.r;
//    v[3].rgba.a = vertex1->c.col.a;
//
//    if ( CSTEXTURE == 1 ) glDisableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    if ( CSCOLOR == 0 ) glEnableClientState ( GL_COLOR_ARRAY );
//    glError();
//
//    glVertexPointer ( 3, GL_FLOAT, VERTEX2_STRIDE, &v[0].xyz );
//    glError();
//    glColorPointer ( 4, GL_UNSIGNED_BYTE, VERTEX2_COL_STRIDE, &v[0].rgba );
//    glError();
//
//#if defined(DISP_DEBUG)
////    sprintf ( txtbuffer, "Coord9 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->sow, vertex1->tow, vertex2->sow, vertex2->tow, vertex3->sow, vertex3->tow, vertex4->sow, vertex4->tow );
////    DEBUG_print ( txtbuffer, DBG_CORE3 );
////sprintf(txtbuffer, "Vertex9 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->x, vertex1->y, vertex2->x, vertex2->y, vertex3->x, vertex3->y, vertex4->x, vertex4->y);
////DEBUG_print(txtbuffer, DBG_GPU1);
//#endif // DISP_DEBUG
//    glDrawArrays ( GL_TRIANGLE_STRIP, 0, 4 );
//    glError();
//
//    CSTEXTURE = 0;
//    CSVERTEX = CSCOLOR = 1;
//
//}
//
///////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawGouraudLine ( OGLVertex* vertex1, OGLVertex* vertex2, OGLVertex* vertex3, OGLVertex* vertex4 )
//{
//    Vertex2 v[4];
//    if ( vertex1->x == 0 && vertex1->y == 0 && vertex2->x == 0 && vertex2->y == 0 && vertex3->x == 0 && vertex3->y == 0 && vertex4->x == 0 && vertex4->y == 0 ) return;
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//    v[0].rgba.r = vertex1->c.col.b;
//    v[0].rgba.g = vertex1->c.col.g;
//    v[0].rgba.b = vertex1->c.col.r;
//    v[0].rgba.a = vertex1->c.col.a;
//
//    v[1].xyz.x = fpoint ( vertex2->x );
//    v[1].xyz.y = fpoint ( vertex2->y );
//    v[1].xyz.z = fpoint ( vertex2->z );
//    v[1].rgba.r = vertex2->c.col.b;
//    v[1].rgba.g = vertex2->c.col.g;
//    v[1].rgba.b = vertex2->c.col.r;
//    v[1].rgba.a = vertex2->c.col.a;
//
//    v[3].xyz.x = fpoint ( vertex3->x );
//    v[3].xyz.y = fpoint ( vertex3->y );
//    v[3].xyz.z = fpoint ( vertex3->z );
//    v[3].rgba.r = vertex3->c.col.b;
//    v[3].rgba.g = vertex3->c.col.g;
//    v[3].rgba.b = vertex3->c.col.r;
//    v[3].rgba.a = vertex3->c.col.a;
//
//    v[2].xyz.x = fpoint ( vertex4->x );
//    v[2].xyz.y = fpoint ( vertex4->y );
//    v[2].xyz.z = fpoint ( vertex4->z );
//    v[2].rgba.r = vertex4->c.col.b;
//    v[2].rgba.g = vertex4->c.col.g;
//    v[2].rgba.b = vertex4->c.col.r;
//    v[2].rgba.a = vertex4->c.col.a;
//
//    if ( CSTEXTURE == 1 ) glDisableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    if ( CSCOLOR == 0 ) glEnableClientState ( GL_COLOR_ARRAY );
//    glError();
//
//    glVertexPointer ( 3, GL_FLOAT, VERTEX2_STRIDE, &v[0].xyz );
//    glError();
//    glColorPointer ( 4, GL_UNSIGNED_BYTE, VERTEX2_COL_STRIDE, &v[0].rgba );
//    glError();
//
//#if defined(DISP_DEBUG)
////    sprintf ( txtbuffer, "Coord10 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->sow, vertex1->tow, vertex2->sow, vertex2->tow, vertex3->sow, vertex3->tow, vertex4->sow, vertex4->tow );
////    DEBUG_print ( txtbuffer, DBG_CORE3 );
////sprintf(txtbuffer, "Vertex10 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->x, vertex1->y, vertex2->x, vertex2->y, vertex3->x, vertex3->y, vertex4->x, vertex4->y);
////DEBUG_print(txtbuffer, DBG_GPU1);
//#endif // DISP_DEBUG
//    glDrawArrays ( GL_TRIANGLE_STRIP, 0, 4 );
//    glError();
//    CSTEXTURE = 0;
//    CSVERTEX = CSCOLOR = 1;
//}
//
///////////////////////////////////////////////////////////
//
//static __inline void PRIMdrawQuad ( OGLVertex* vertex1, OGLVertex* vertex2,
//                                    OGLVertex* vertex3, OGLVertex* vertex4 )
//{
//    Vertex2 v[4];
//    if ( vertex1->x == 0 && vertex1->y == 0 && vertex2->x == 0 && vertex2->y == 0 && vertex3->x == 0 && vertex3->y == 0 && vertex4->x == 0 && vertex4->y == 0 ) return;
//
//    v[0].xyz.x = fpoint ( vertex1->x );
//    v[0].xyz.y = fpoint ( vertex1->y );
//    v[0].xyz.z = fpoint ( vertex1->z );
//
//    v[1].xyz.x = fpoint ( vertex2->x );
//    v[1].xyz.y = fpoint ( vertex2->y );
//    v[1].xyz.z = fpoint ( vertex2->z );
//
//    v[2].xyz.x = fpoint ( vertex4->x );
//    v[2].xyz.y = fpoint ( vertex4->y );
//    v[2].xyz.z = fpoint ( vertex4->z );
//
//    v[3].xyz.x = fpoint ( vertex3->x );
//    v[3].xyz.y = fpoint ( vertex3->y );
//    v[3].xyz.z = fpoint ( vertex3->z );
//
//    if ( CSTEXTURE == 1 ) glDisableClientState ( GL_TEXTURE_COORD_ARRAY );
//    glError();
//    if ( CSVERTEX == 0 ) glEnableClientState ( GL_VERTEX_ARRAY );
//    glError();
//    if ( CSCOLOR == 1 ) glDisableClientState ( GL_COLOR_ARRAY );
//    glError();
//
//    glVertexPointer ( 3, GL_FLOAT, VERTEX2_STRIDE, &v[0].xyz );
//    glError();
//#if defined(DISP_DEBUG)
////sprintf(txtbuffer, "Vertex11 %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f %2.0f\r\n", vertex1->x, vertex1->y, vertex2->x, vertex2->y, vertex3->x, vertex3->y, vertex4->x, vertex4->y);
////DEBUG_print(txtbuffer, DBG_GPU1);
//#endif // DISP_DEBUG
//    glDrawArrays ( GL_TRIANGLE_STRIP, 0, 4 );
//    glError();
//    CSTEXTURE = 0;
//    CSVERTEX = 1;
//    CSCOLOR = 0;
//}

////////////////////////////////////////////////////////////////////////
// Transparent blending settings
////////////////////////////////////////////////////////////////////////

static GLenum obm1 = GL_ZERO;
static GLenum obm2 = GL_ZERO;

typedef struct SEMITRANSTAG
{
    GLenum  srcFac;
    GLenum  dstFac;
    GLubyte alpha;
} SemiTransParams;

static SemiTransParams TransSets[4] =
{
    // 0.5B + 0.5F
    {GL_ONE,      GL_ONE, 255},
    // 1.0B + 1.0F
    {GL_ONE,      GL_ONE, 255},
    // B - F was implemented in gc_gl.c
    {GL_ONE,      GL_ONE, 255},
    // 1.0B + 0.25F
    {GL_ONE,      GL_ONE, 255}
};

////////////////////////////////////////////////////////////////////////

static void SetSemiTrans ( void )
{
    /*
    * 0.5 x B + 0.5 x F
    * 1.0 x B + 1.0 x F
    * 1.0 x B - 1.0 x F
    * 1.0 x B +0.25 x F
    */

    if ( !DrawSemiTrans )                                 // no semi trans at all?
    {
        if ( bBlendEnable )
        {
            glDisable ( GL_BLEND );    // -> don't wanna blend
            glError();
            bBlendEnable = FALSE;
        }
        //ubGloAlpha = ubGloColAlpha = 255;                   // -> full alpha
        return;                                             // -> and bye
    }

    //ubGloAlpha = ubGloColAlpha = TransSets[GlobalTextABR].alpha;

    if ( !bBlendEnable )
    {
        glEnable ( GL_BLEND );    // wanna blend
        glError();
        bBlendEnable = TRUE;
    }

//    if ( TransSets[GlobalTextABR].srcFac != obm1 ||
//            TransSets[GlobalTextABR].dstFac != obm2 )
//    {
//        //if(glBlendEquationEXTEx==NULL)
//        {
//            obm1 = TransSets[GlobalTextABR].srcFac;
//            obm2 = TransSets[GlobalTextABR].dstFac;
//            glBlendFunc ( obm1, obm2 );
//            glError();                // set blend func
//        }
//    }
}

void SetScanTrans ( void )                             // blending for scan lines
{
    /* if(glBlendEquationEXTEx!=NULL)
      {
       if(obm2==GL_ONE_MINUS_SRC_COLOR)
        glBlendEquationEXTEx(FUNC_ADD_EXT);
      }
    */
    obm1 = TransSets[0].srcFac;
    obm2 = TransSets[0].dstFac;
    glBlendFunc ( obm1, obm2 );
    glError();                    // set blend func
}

////////////////////////////////////////////////////////////////////////
// Set several rendering stuff including blending
////////////////////////////////////////////////////////////////////////


// For PolyFT3 PolyGT3
static void SetZMask3 ( void )
{
    if ( iUseMask )
    {
        if ( iSetMask || DrawSemiTrans )
        {
            vertex[0].z = vertex[1].z = vertex[2].z = 0.95f;
        }
        else
        {
            vertex[0].z = vertex[1].z = vertex[2].z = gl_z;
            gl_z += 0.00004f;
        }
    }
}

// For PolyF3 PolyG3
static void SetZMask3NT ( void )
{
    if ( iUseMask )
    {
        if ( iSetMask )
        {
            vertex[0].z = vertex[1].z = vertex[2].z = 0.95f;
        }
        else
        {
            vertex[0].z = vertex[1].z = vertex[2].z = gl_z;
            gl_z += 0.00004f;
        }
    }
}

////////////////////////////////////////////////////////////////////////


// For PolyFT4 PolyGT4
static void SetZMask4 ( void )
{
    if ( iUseMask )
    {
        if ( iSetMask || DrawSemiTrans )
        {
            vertex[0].z = vertex[1].z = vertex[2].z = vertex[3].z = 0.95f;
        }
        else
        {
            vertex[0].z = vertex[1].z = vertex[2].z = vertex[3].z = gl_z;
            gl_z += 0.00004f;
        }
    }
}

// For PolyF4 PolyG4 TileS Tile1 Tile8 Tile16 LineGEx LineG2 LineFEx LineF2
static void SetZMask4NT ( void )
{
    if ( iUseMask )
    {
        if ( iSetMask == 1 )
        {
            vertex[0].z = vertex[1].z = vertex[2].z = vertex[3].z = 0.95f;
        }
        else
        {
            vertex[0].z = vertex[1].z = vertex[2].z = vertex[3].z = gl_z;
            gl_z += 0.00004f;
        }
    }
}

// For Sprt8 Sprt16 SprtSRest SprtS
static void SetZMask4SP ( void )
{
    if ( iUseMask )
    {
        if ( iSetMask == 1 )
        {
            vertex[0].z = vertex[1].z = vertex[2].z = vertex[3].z = 0.95f;
        }
        else
        {
            if ( bCheckMask )
            {
                vertex[0].z = vertex[1].z = vertex[2].z = vertex[3].z = gl_z;
                gl_z += 0.00004f;
            }
            else
            {
                vertex[0].z = vertex[1].z = vertex[2].z = vertex[3].z = 0.95f;
            }
        }
    }
}

////////////////////////////////////////////////////////////////////////

static inline void SetRenderState ( unsigned int DrawAttributes )
{
    bDrawNonShaded = ( SHADETEXBIT ( DrawAttributes ) ) ? TRUE : FALSE;
    DrawSemiTrans = ( SEMITRANSBIT ( DrawAttributes ) ) ? TRUE : FALSE;
    glSetGlobalTextABR(DrawSemiTrans + GlobalTextABR);
}


////////////////////////////////////////////////////////////////////////

/* GxColor 1/2 (Docs/GX_QUALITY.md): GX dithers into the RGBA6 or RGB565 EFB where a PS1
 * would dither: Gouraud-shaded or texture-blended polygons and lines, never rectangles, when
 * the Dithering setting says so (Default: the game's E1 bit 9). GX's own pattern at the EFB's
 * resolution, not the PS1's 4x4 table. gx_dither_on -1 = unknown (switchToTVMode clears it). */
extern char gxColor, useDithering;
static int gx_dither_on = -1;
static void GxDitherPrim ( unsigned int DrawAttributes )
{
    unsigned cmd = DrawAttributes >> 24;
    int on;
    if ( !gxColor )
        return;
    on = useDithering == 2 || ( useDithering == 1 && ( STATUSREG & GPUSTATUS_DITHER ) );
    on = on && ( cmd < 0x60 || cmd >= 0x80 ) && ( bDrawSmoothShaded || ( bDrawTextured && !bDrawNonShaded ) );
    if ( on != gx_dither_on )
    {
        GX_SetDither ( on ? GX_TRUE : GX_FALSE );
        gx_dither_on = on;
    }
}

/* PERF_PROF_GPUSPLIT times SetRenderMode through the same kind of wrapper. */
static void SetRenderMode_ ( unsigned int DrawAttributes, BOOL bSCol );
#if PERF_PROF_GPUSPLIT
static void SetRenderMode_t ( unsigned int a, BOOL b ) { PERF_TIME(gpu_mode_ticks, SetRenderMode_(a, b)); }
#define SetRenderMode SetRenderMode_t
#else
#define SetRenderMode SetRenderMode_
#endif
static void SetRenderMode_ ( unsigned int DrawAttributes, BOOL bSCol )
{
#if PERF_PROF_GPU
    {
        unsigned cmd = (DrawAttributes >> 24) & 0xff;
        int nv = (cmd & 0x08) ? 4 : 3, i, x0 = 4096, y0 = 4096, x1 = -4096, y1 = -4096;
        for (i = 0; i < nv; i++) {
            int x = (int)vertex[i].x, y = (int)vertex[i].y;
            if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
        }
        perf_prim_trace(cmd, (DrawSemiTrans ? 1 : 0) | (bDrawTextured ? 2 : 0) | ((cmd & 0x08) ? 4 : 0) | ((cmd & 0x10) ? 8 : 0),
                        GlobalTextABR, DrawAttributes, x0, y0, x1, y1);
    }
#endif
    SetSemiTrans();
    GxDitherPrim ( DrawAttributes );

    glSetTextureMask( sSetMask ? 1 : 0 );

    if ( bDrawTextured )                                  // texture ? build it/get it from cache
    {
        texChgType = 0;
        glSetUploadSemiTrans(DrawSemiTrans);
        int loadTextureType;
        GLuint currTex;
        /* a texture over pixels GX drew (a frame used as a texture): into psxVuw first */
        efb_sync_texture();
        if ( bUsingTWin )       { currTex = LoadTextureWnd ( GlobalTexturePage, GlobalTextTP, ulClutID ); loadTextureType = TEX_TYPE_WIN; }
        else if ( bUsingMovie ) { currTex = LoadTextureMovie(); loadTextureType = TEX_TYPE_MOV; }
        else                    { currTex = SelectSubTextureS ( GlobalTextTP, ulClutID ); loadTextureType = TEX_TYPE_SUB; }
        glSetTextureType(gl_ux[8], loadTextureType, texChgType);

        if ( gTexName != currTex )
        {
            gTexName = currTex;
            glBindTextureBef ( GL_TEXTURE_2D, currTex );
            glError();
        }
        //glCheckLoadTextureObj(loadTextureType, texChgType);

        if ( !bTexEnabled )                                 // -> turn texturing on
        {
            bTexEnabled = TRUE;
            glEnable ( GL_TEXTURE_2D );
            glError();
        }
    }
    else                                                  // no texture ?
    {
        if ( bTexEnabled )
        {
            bTexEnabled = FALSE;    // -> turn texturing off
            glDisable ( GL_TEXTURE_2D );
            glError();
        }
    }

    if ( bSCol )                                          // also set color ?
    {
        if ( bDrawNonShaded ) // -> non shaded?
        {
            vertex[0].c.lcol = 0xffffffff;
            noNeedMulConstColor |= 0x1;
            glNoNeedMulConstColor( noNeedMulConstColor );
        }
        else                                                // -> shaded?
        {
            PUTLE32 ( &vertex[0].c.lcol, 0xff000000 | DoubleBGR2RGB ( DrawAttributes ) );
            noNeedMulConstColor &= 0xFFFE;
            glNoNeedMulConstColor( noNeedMulConstColor );
        }
        //vertex[0].c.col.a = 0xFF;                    // -> set color with
        SETCOL ( vertex[0] );                               //    texture alpha
        #if defined(DISP_DEBUG)
        if (logType)
        {
            sprintf ( txtbuffer, "SetRenderMode %d %d %d %ld %d %d %d %08x %d\r\n", DrawSemiTrans, bDrawTextured, bUsingTWin, GlobalTextABR, bCheckMask, iSetMask, bSCol, vertex[0].c.lcol, gl_ux[8] );
            DEBUG_print ( txtbuffer,  DBG_CDR4 );
            writeLogFile(txtbuffer);
        }
        #endif // DISP_DEBUG
    }
    else
    {
        noNeedMulConstColor &= 0xFFFE;
        glNoNeedMulConstColor( noNeedMulConstColor );
        #if defined(DISP_DEBUG)
        if (logType)
        {
            sprintf ( txtbuffer, "SetRenderMode %d %d %d %ld %d %d %d %08x %d\r\n", DrawSemiTrans, bDrawTextured, bUsingTWin, GlobalTextABR, bCheckMask, iSetMask, bSCol, SWAP32 ( DrawAttributes ), gl_ux[8] );
            DEBUG_print ( txtbuffer,  DBG_CDR4 );
            writeLogFile(txtbuffer);
        }
        #endif // DISP_DEBUG
    }

    if ( bDrawSmoothShaded != bOldSmoothShaded )          // shading changed?
    {
        if ( bDrawSmoothShaded ) glShadeModel ( GL_SMOOTH ); // -> set actual shading
        else                  glShadeModel ( GL_FLAT );
        glError();
        bOldSmoothShaded = bDrawSmoothShaded;
    }
}


////////////////////////////////////////////////////////////////////////
// Fucking stupid screen coord checking
////////////////////////////////////////////////////////////////////////

static BOOL ClipVertexListScreen ( void )
{
    if ( lx0 >= PSXDisplay.DisplayEnd.x )      goto NEXTSCRTEST;
    if ( ly0 >= PSXDisplay.DisplayEnd.y )      goto NEXTSCRTEST;
    if ( lx2 <  PSXDisplay.DisplayPosition.x ) goto NEXTSCRTEST;
    if ( ly2 <  PSXDisplay.DisplayPosition.y ) goto NEXTSCRTEST;

    return TRUE;

NEXTSCRTEST:
    if ( PSXDisplay.InterlacedTest ) return FALSE;

    if ( lx0 >= PreviousPSXDisplay.DisplayEnd.x )      return FALSE;
    if ( ly0 >= PreviousPSXDisplay.DisplayEnd.y )      return FALSE;
    if ( lx2 <  PreviousPSXDisplay.DisplayPosition.x ) return FALSE;
    if ( ly2 <  PreviousPSXDisplay.DisplayPosition.y ) return FALSE;

    return TRUE;
}

////////////////////////////////////////////////////////////////////////

static BOOL bDrawOffscreenFront ( void )
{
    if ( sxmin < PSXDisplay.DisplayPosition.x ) return FALSE; // must be complete in front
    if ( symin < PSXDisplay.DisplayPosition.y ) return FALSE;
    if ( sxmax > PSXDisplay.DisplayEnd.x )      return FALSE;
    if ( symax > PSXDisplay.DisplayEnd.y )      return FALSE;
    return TRUE;
}

static BOOL bOnePointInFront ( void )
{
    if ( sxmax < PSXDisplay.DisplayPosition.x )
        return FALSE;

    if ( symax < PSXDisplay.DisplayPosition.y )
        return FALSE;

    if ( sxmin >= PSXDisplay.DisplayEnd.x )
        return FALSE;

    if ( symin >= PSXDisplay.DisplayEnd.y )
        return FALSE;

    return TRUE;
}


static BOOL bOnePointInBack ( void )
{
    if ( sxmax < PreviousPSXDisplay.DisplayPosition.x )
        return FALSE;

    if ( symax < PreviousPSXDisplay.DisplayPosition.y )
        return FALSE;

    if ( sxmin >= PreviousPSXDisplay.DisplayEnd.x )
        return FALSE;

    if ( symin >= PreviousPSXDisplay.DisplayEnd.y )
        return FALSE;

    return TRUE;
}

static BOOL bDrawOffscreen4 ( void )
{
    BOOL bFront;
    short sW, sH;

    sxmax = max ( lx0, max ( lx1, max ( lx2, lx3 ) ) );
    if ( sxmax < drawX ) return FALSE;
    sxmin = min ( lx0, min ( lx1, min ( lx2, lx3 ) ) );
    if ( sxmin > drawW ) return FALSE;
    symax = max ( ly0, max ( ly1, max ( ly2, ly3 ) ) );
    if ( symax < drawY ) return FALSE;
    symin = min ( ly0, min ( ly1, min ( ly2, ly3 ) ) );
    if ( symin > drawH ) return FALSE;

    if ( PSXDisplay.Disabled ) return TRUE;               // disabled? ever

//    if (iOffscreenDrawing == 1) return bFullVRam;
//
//    if (dwActFixes & 1 && iOffscreenDrawing == 4)
//    {
//        if (PreviousPSXDisplay.DisplayPosition.x==PSXDisplay.DisplayPosition.x &&
//            PreviousPSXDisplay.DisplayPosition.y==PSXDisplay.DisplayPosition.y &&
//            PreviousPSXDisplay.DisplayEnd.x==PSXDisplay.DisplayEnd.x &&
//            PreviousPSXDisplay.DisplayEnd.y==PSXDisplay.DisplayEnd.y)
//        {
//            bRenderFrontBuffer=TRUE;
//            return FALSE;
//        }
//    }

    sW = drawW - 1;
    sH = drawH - 1;

    sxmin = min ( sW, max ( sxmin, drawX ) );
    sxmax = max ( drawX, min ( sxmax, sW ) );
    symin = min ( sH, max ( symin, drawY ) );
    symax = max ( drawY, min ( symax, sH ) );

    if ( bOnePointInBack() ) return bFullVRam;

//    if (iOffscreenDrawing == 2)
        bFront = bDrawOffscreenFront();
//    else
//        bFront = bOnePointInFront();

    if ( bFront )
    {
        if ( PSXDisplay.InterlacedTest ) return bFullVRam;   // -> ok, no need for adjust

        vertex[0].x = lx0 - PSXDisplay.DisplayPosition.x + PreviousPSXDisplay.Range.x0;
        vertex[1].x = lx1 - PSXDisplay.DisplayPosition.x + PreviousPSXDisplay.Range.x0;
        vertex[2].x = lx2 - PSXDisplay.DisplayPosition.x + PreviousPSXDisplay.Range.x0;
        vertex[3].x = lx3 - PSXDisplay.DisplayPosition.x + PreviousPSXDisplay.Range.x0;
        vertex[0].y = ly0 - PSXDisplay.DisplayPosition.y + PreviousPSXDisplay.Range.y0;
        vertex[1].y = ly1 - PSXDisplay.DisplayPosition.y + PreviousPSXDisplay.Range.y0;
        vertex[2].y = ly2 - PSXDisplay.DisplayPosition.y + PreviousPSXDisplay.Range.y0;
        vertex[3].y = ly3 - PSXDisplay.DisplayPosition.y + PreviousPSXDisplay.Range.y0;

//        if (iOffscreenDrawing == 4 && !(dwActFixes & 1))         // -> frontbuffer wanted
//        {
//            bRenderFrontBuffer=TRUE;
//            //return TRUE;
//        }
        return bFullVRam;                                   // -> but no od
    }

    return TRUE;
}

//////////////////////////////////////////////////////////////////////

static BOOL bDrawOffscreen3 ( void )
{
    BOOL bFront;
    short sW, sH;

    sxmax = max ( lx0, max ( lx1, lx2 ) );
    if ( sxmax < drawX ) return FALSE;
    sxmin = min ( lx0, min ( lx1, lx2 ) );
    if ( sxmin > drawW ) return FALSE;
    symax = max ( ly0, max ( ly1, ly2 ) );
    if ( symax < drawY ) return FALSE;
    symin = min ( ly0, min ( ly1, ly2 ) );
    if ( symin > drawH ) return FALSE;

    if ( PSXDisplay.Disabled ) return TRUE;               // disabled? ever

    //if (iOffscreenDrawing == 1) return bFullVRam;

    sW = drawW - 1;
    sH = drawH - 1;
    sxmin = min ( sW, max ( sxmin, drawX ) );
    sxmax = max ( drawX, min ( sxmax, sW ) );
    symin = min ( sH, max ( symin, drawY ) );
    symax = max ( drawY, min ( symax, sH ) );

    if ( bOnePointInBack() ) return bFullVRam;

//    if (iOffscreenDrawing == 2)
        bFront=bDrawOffscreenFront();
//    else
//        bFront = bOnePointInFront();

    if ( bFront )
    {
        if ( PSXDisplay.InterlacedTest ) return bFullVRam;  // -> ok, no need for adjust

        vertex[0].x = lx0 - PSXDisplay.DisplayPosition.x + PreviousPSXDisplay.Range.x0;
        vertex[1].x = lx1 - PSXDisplay.DisplayPosition.x + PreviousPSXDisplay.Range.x0;
        vertex[2].x = lx2 - PSXDisplay.DisplayPosition.x + PreviousPSXDisplay.Range.x0;
        vertex[0].y = ly0 - PSXDisplay.DisplayPosition.y + PreviousPSXDisplay.Range.y0;
        vertex[1].y = ly1 - PSXDisplay.DisplayPosition.y + PreviousPSXDisplay.Range.y0;
        vertex[2].y = ly2 - PSXDisplay.DisplayPosition.y + PreviousPSXDisplay.Range.y0;

//        if (iOffscreenDrawing == 4)                            // -> frontbuffer wanted
//        {
//            bRenderFrontBuffer=TRUE;
//            //  return TRUE;
//        }

        return bFullVRam;                                   // -> but no od
    }

    return TRUE;
}


#if PERF_PROF_GPU
/* Probe (render-to-texture investigation). kind 1/2: a quad/tri whose
 * destination is outside the visible buffers -- offsetPSX*() makes lx and ly
 * absolute VRAM coordinates and bDrawOffscreen*() applies the same test the
 * disabled soft-drawing path used, leaving the rect in sxmin/symin/sxmax/
 * symax. Safe after offset*(): the GX draw already took its coordinates
 * from vertex[]. kind 0: a GP0 fill, tested against the display rects. */
static void probe_offscreen(int kind, unsigned int color)
{
    /* Passive: bDrawOffscreen*'s front-buffer branch rewrites vertex[], so
     * snapshot and restore it. Its return value is NOT used -- it yields
     * bFullVRam for on-screen primitives -- only its clamp of sxmin..symax
     * to the drawing area is wanted. Off-screen = the rect misses BOTH
     * display buffers. */
    OGLVertex saved[4];
    short x0, y0, x1, y1;
    int hit_cur, hit_prev, off, roi;
    memcpy(saved, vertex, sizeof(saved));
    if (kind == 1) { offsetPSX4(); bDrawOffscreen4(); }
    else if (kind == 2) { offsetPSX4(); bDrawOffscreen3(); }   /* no offsetPSX3 in this port; slot 3 unused for tris */
    if (kind) memcpy(vertex, saved, sizeof(saved));
    if (kind == 0) { sxmin = sprtX; symin = sprtY; sxmax = sprtX + sprtW; symax = sprtY + sprtH; }
    x0 = sxmin; y0 = symin; x1 = sxmax; y1 = symax;
    hit_cur  = x0 < PSXDisplay.DisplayEnd.x && x1 > PSXDisplay.DisplayPosition.x &&
               y0 < PSXDisplay.DisplayEnd.y && y1 > PSXDisplay.DisplayPosition.y;
    hit_prev = x0 < PreviousPSXDisplay.DisplayEnd.x && x1 > PreviousPSXDisplay.DisplayPosition.x &&
               y0 < PreviousPSXDisplay.DisplayEnd.y && y1 > PreviousPSXDisplay.DisplayPosition.y;
    off = !hit_cur && !hit_prev;
    roi = x1 >= 768 && x0 <= 895 && y1 >= 0 && y0 <= 255;
    if (kind == 0) { PERF_INC(ogx_fill_all); if (off) PERF_INC(ogx_fill_off); }
    if (!off) return;
    if (kind) { PERF_INC(ogx_off_prim); if (bDrawTextured) PERF_INC(ogx_off_prim_tex); }
    if (roi) PERF_INC(ogx_off_roi);
    if (roi && g_perf.ogx_op_n < 8) {
        unsigned k = g_perf.ogx_op_n++;
        g_perf.ogx_op[k].kind = kind; g_perf.ogx_op[k].tex = kind ? (bDrawTextured != 0) : 0;
        g_perf.ogx_op[k].x0 = x0; g_perf.ogx_op[k].y0 = y0; g_perf.ogx_op[k].x1 = x1; g_perf.ogx_op[k].y1 = y1;
        g_perf.ogx_op[k].color = (uint16_t)BGR24to16(color);
    }
}
#else
static inline void probe_offscreen(int kind, unsigned int color) { (void)kind; (void)color; }
#endif /* PERF_PROF */

////////////////////////////////////////////////////////////////////////
static PSXRect_t xUploadArea;

BOOL FastCheckAgainstScreen ( short imageX0, short imageY0, short imageX1, short imageY1 )
{
    imageX1 += imageX0;
    imageY1 += imageY0;

    if ( imageX0 < PreviousPSXDisplay.DisplayPosition.x )
        xUploadArea.x0 = PreviousPSXDisplay.DisplayPosition.x;
    else if ( imageX0 > PreviousPSXDisplay.DisplayEnd.x )
        xUploadArea.x0 = PreviousPSXDisplay.DisplayEnd.x;
    else
        xUploadArea.x0 = imageX0;

    if ( imageX1 < PreviousPSXDisplay.DisplayPosition.x )
        xUploadArea.x1 = PreviousPSXDisplay.DisplayPosition.x;
    else if ( imageX1 > PreviousPSXDisplay.DisplayEnd.x )
        xUploadArea.x1 = PreviousPSXDisplay.DisplayEnd.x;
    else
        xUploadArea.x1 = imageX1;

    if ( imageY0 < PreviousPSXDisplay.DisplayPosition.y )
        xUploadArea.y0 = PreviousPSXDisplay.DisplayPosition.y;
    else if ( imageY0 > PreviousPSXDisplay.DisplayEnd.y )
        xUploadArea.y0 = PreviousPSXDisplay.DisplayEnd.y;
    else
        xUploadArea.y0 = imageY0;

    if ( imageY1 < PreviousPSXDisplay.DisplayPosition.y )
        xUploadArea.y1 = PreviousPSXDisplay.DisplayPosition.y;
    else if ( imageY1 > PreviousPSXDisplay.DisplayEnd.y )
        xUploadArea.y1 = PreviousPSXDisplay.DisplayEnd.y;
    else
        xUploadArea.y1 = imageY1;

    if ( ( xUploadArea.x0 != xUploadArea.x1 ) && ( xUploadArea.y0 != xUploadArea.y1 ) )
        return TRUE;
    else return FALSE;
}

BOOL CheckAgainstScreen ( short imageX0, short imageY0, short imageX1, short imageY1 )
{
    imageX1 += imageX0;
    imageY1 += imageY0;

    if ( imageX0 < PreviousPSXDisplay.DisplayPosition.x )
        xrUploadArea.x0 = PreviousPSXDisplay.DisplayPosition.x;
    else if ( imageX0 > PreviousPSXDisplay.DisplayEnd.x )
        xrUploadArea.x0 = PreviousPSXDisplay.DisplayEnd.x;
    else
        xrUploadArea.x0 = imageX0;

    if ( imageX1 < PreviousPSXDisplay.DisplayPosition.x )
        xrUploadArea.x1 = PreviousPSXDisplay.DisplayPosition.x;
    else if ( imageX1 > PreviousPSXDisplay.DisplayEnd.x )
        xrUploadArea.x1 = PreviousPSXDisplay.DisplayEnd.x;
    else
        xrUploadArea.x1 = imageX1;

    if ( imageY0 < PreviousPSXDisplay.DisplayPosition.y )
        xrUploadArea.y0 = PreviousPSXDisplay.DisplayPosition.y;
    else if ( imageY0 > PreviousPSXDisplay.DisplayEnd.y )
        xrUploadArea.y0 = PreviousPSXDisplay.DisplayEnd.y;
    else
        xrUploadArea.y0 = imageY0;

    if ( imageY1 < PreviousPSXDisplay.DisplayPosition.y )
        xrUploadArea.y1 = PreviousPSXDisplay.DisplayPosition.y;
    else if ( imageY1 > PreviousPSXDisplay.DisplayEnd.y )
        xrUploadArea.y1 = PreviousPSXDisplay.DisplayEnd.y;
    else
        xrUploadArea.y1 = imageY1;

    if ( ( xrUploadArea.x0 != xrUploadArea.x1 ) && ( xrUploadArea.y0 != xrUploadArea.y1 ) )
        return TRUE;
    else return FALSE;
}

BOOL FastCheckAgainstFrontScreen ( short imageX0, short imageY0, short imageX1, short imageY1 )
{
    imageX1 += imageX0;
    imageY1 += imageY0;

    if ( imageX0 < PSXDisplay.DisplayPosition.x )
        xUploadArea.x0 = PSXDisplay.DisplayPosition.x;
    else if ( imageX0 > PSXDisplay.DisplayEnd.x )
        xUploadArea.x0 = PSXDisplay.DisplayEnd.x;
    else
        xUploadArea.x0 = imageX0;

    if ( imageX1 < PSXDisplay.DisplayPosition.x )
        xUploadArea.x1 = PSXDisplay.DisplayPosition.x;
    else if ( imageX1 > PSXDisplay.DisplayEnd.x )
        xUploadArea.x1 = PSXDisplay.DisplayEnd.x;
    else
        xUploadArea.x1 = imageX1;

    if ( imageY0 < PSXDisplay.DisplayPosition.y )
        xUploadArea.y0 = PSXDisplay.DisplayPosition.y;
    else if ( imageY0 > PSXDisplay.DisplayEnd.y )
        xUploadArea.y0 = PSXDisplay.DisplayEnd.y;
    else
        xUploadArea.y0 = imageY0;

    if ( imageY1 < PSXDisplay.DisplayPosition.y )
        xUploadArea.y1 = PSXDisplay.DisplayPosition.y;
    else if ( imageY1 > PSXDisplay.DisplayEnd.y )
        xUploadArea.y1 = PSXDisplay.DisplayEnd.y;
    else
        xUploadArea.y1 = imageY1;

    if ( ( xUploadArea.x0 != xUploadArea.x1 ) && ( xUploadArea.y0 != xUploadArea.y1 ) )
        return TRUE;
    else return FALSE;
}

BOOL CheckAgainstFrontScreen ( short imageX0, short imageY0, short imageX1, short imageY1 )
{
    imageX1 += imageX0;
    imageY1 += imageY0;

    if ( imageX0 < PSXDisplay.DisplayPosition.x )
        xrUploadArea.x0 = PSXDisplay.DisplayPosition.x;
    else if ( imageX0 > PSXDisplay.DisplayEnd.x )
        xrUploadArea.x0 = PSXDisplay.DisplayEnd.x;
    else
        xrUploadArea.x0 = imageX0;

    if ( imageX1 < PSXDisplay.DisplayPosition.x )
        xrUploadArea.x1 = PSXDisplay.DisplayPosition.x;
    else if ( imageX1 > PSXDisplay.DisplayEnd.x )
        xrUploadArea.x1 = PSXDisplay.DisplayEnd.x;
    else
        xrUploadArea.x1 = imageX1;

    if ( imageY0 < PSXDisplay.DisplayPosition.y )
        xrUploadArea.y0 = PSXDisplay.DisplayPosition.y;
    else if ( imageY0 > PSXDisplay.DisplayEnd.y )
        xrUploadArea.y0 = PSXDisplay.DisplayEnd.y;
    else
        xrUploadArea.y0 = imageY0;

    if ( imageY1 < PSXDisplay.DisplayPosition.y )
        xrUploadArea.y1 = PSXDisplay.DisplayPosition.y;
    else if ( imageY1 > PSXDisplay.DisplayEnd.y )
        xrUploadArea.y1 = PSXDisplay.DisplayEnd.y;
    else
        xrUploadArea.y1 = imageY1;

    if ( ( xrUploadArea.x0 != xrUploadArea.x1 ) && ( xrUploadArea.y0 != xrUploadArea.y1 ) )
        return TRUE;
    else return FALSE;
}

////////////////////////////////////////////////////////////////////////
int CheckFullScreenUpload ( void )
{
    if (PSXDisplay.Disabled || PSXDisplay.RGB24)
    {
        return 0;
    }

    if (needUploadScreen == TRUE && uploadedScreen == FALSE)
    {
        if (screenX == PreviousPSXDisplay.DisplayPosition.x && screenY == PreviousPSXDisplay.DisplayPosition.y
            && (screenX1 - 4) <= PreviousPSXDisplay.DisplayEnd.x && (screenY1 - 4) <= PreviousPSXDisplay.DisplayEnd.y)
        {
            #if defined(DISP_DEBUG)
            if (logFileEnabled()) {
            sprintf(txtbuffer, "Upload Full Screen Pre\r\n");
            writeLogFile(txtbuffer);
            }
            #endif // DISP_DEBUG

            uploadedScreen = TRUE;

            xrUploadArea.x0 = screenX;
            xrUploadArea.x1 = screenX1;
            xrUploadArea.y0 = screenY;
            xrUploadArea.y1 = screenY1;
            UploadScreen(PSXDisplay.Interlaced);              // -> upload whole screen from psx vram

            return 1;
        }
        else if (screenX == PSXDisplay.DisplayPosition.x && screenY == PSXDisplay.DisplayPosition.y
                    && (screenX1 - 4) <= PSXDisplay.DisplayEnd.x && (screenY1 - 4) <= PSXDisplay.DisplayEnd.y)
        {
            #if defined(DISP_DEBUG)
            if (logFileEnabled()) {
            sprintf(txtbuffer, "Upload Full Screen Cur\r\n");
            writeLogFile(txtbuffer);
            }
            #endif // DISP_DEBUG

            uploadedScreen = TRUE;

            xrUploadArea.x0 = screenX;
            xrUploadArea.x1 = screenX1;
            xrUploadArea.y0 = screenY;
            xrUploadArea.y1 = screenY1;
            UploadScreen(PSXDisplay.Interlaced);              // -> upload whole screen from psx vram

            return 1;
        }
    }

    return 0;
}

void PrepareFullScreenUpload ( int Position )
{
    if ( Position == -1 )                                 // rgb24
    {
        /* The buffer on screen now. Non-interlaced, this took PreviousPSXDisplay: the
         * buffer GP1 05 just flipped away from, so every 24-bit frame was shown one flip
         * late. Unseen while fills of the next screen skipped psxVuw; since they reach it
         * (75f2796), a game that clears the old front buffer right before the flip
         * (Frogger's FMV) showed each frame black. */
        {
            xrUploadArea.x0 = PSXDisplay.DisplayPosition.x;
            xrUploadArea.x1 = PSXDisplay.DisplayEnd.x;
            xrUploadArea.y0 = PSXDisplay.DisplayPosition.y;
            xrUploadArea.y1 = PSXDisplay.DisplayEnd.y;
        }

        if ( bNeedRGB24Update )
        {
            if ( lClearOnSwap )
            {
//       lClearOnSwap=0;
            }
            else if ( PSXDisplay.Interlaced && PreviousPSXDisplay.RGB24 < 2 ) // in interlaced mode we upload at least two full frames (GT1 menu)
            {
                PreviousPSXDisplay.RGB24++;
            }
            else
            {
                xrUploadArea.y1 = min ( xrUploadArea.y0 + xrUploadAreaRGB24.y1, xrUploadArea.y1 );
                xrUploadArea.y0 += xrUploadAreaRGB24.y0;
            }
        }
    }
    else if ( Position )
    {
        xrUploadArea.x0 = PSXDisplay.DisplayPosition.x;
        xrUploadArea.x1 = PSXDisplay.DisplayEnd.x;
        xrUploadArea.y0 = PSXDisplay.DisplayPosition.y;
        xrUploadArea.y1 = PSXDisplay.DisplayEnd.y;
    }
    else
    {
        xrUploadArea.x0 = PreviousPSXDisplay.DisplayPosition.x;
        xrUploadArea.x1 = PreviousPSXDisplay.DisplayEnd.x;
        xrUploadArea.y0 = PreviousPSXDisplay.DisplayPosition.y;
        xrUploadArea.y1 = PreviousPSXDisplay.DisplayEnd.y;
    }

    if ( xrUploadArea.x0 < 0 )               xrUploadArea.x0 = 0;
    else if ( xrUploadArea.x0 > 1023 )            xrUploadArea.x0 = 1023;

    if ( xrUploadArea.x1 < 0 )               xrUploadArea.x1 = 0;
    else if ( xrUploadArea.x1 > 1024 )            xrUploadArea.x1 = 1024;

    if ( xrUploadArea.y0 < 0 )               xrUploadArea.y0 = 0;
    else if ( xrUploadArea.y0 > iGPUHeightMask )  xrUploadArea.y0 = iGPUHeightMask;

    if ( xrUploadArea.y1 < 0 )               xrUploadArea.y1 = 0;
    else if ( xrUploadArea.y1 > iGPUHeight )      xrUploadArea.y1 = iGPUHeight;

    if ( PSXDisplay.RGB24 )
    {
        InvalidateTextureArea ( xrUploadArea.x0, xrUploadArea.y0, xrUploadArea.x1 - xrUploadArea.x0, xrUploadArea.y1 - xrUploadArea.y0 );
    }
}

////////////////////////////////////////////////////////////////////////
// Upload screen (MDEC and such)
////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
static short clearMovieGarbageFlg = 0;
static short clearMovieGarbageCnt = 0;
static short clearMovieGarbageX0 = 0;
static short clearMovieGarbageX1 = 0;
static short clearMovieGarbageY0 = 0;
static short clearMovieGarbageY1 = 0;

#ifdef PERF_PROF
/* The state UploadScreen's early returns read, at the first call of a game (slot 0) and
 * at the latest (slot 1). Printed as uplst0/uplst1 in perf.log. */
static void UploadScreenSnapshot(int Position)
{
    extern unsigned int frame_counter;
    int32_t *v = g_perf.upl_st[g_perf.upl_st_n++ ? 1 : 0];
    v[0] = PSXDisplay.Disabled;       v[1] = iOffscreenDrawing;
    v[2] = bSkipNextFrame;            v[3] = PSXDisplay.RGB24;
    v[4] = RGB24Uploaded;             v[5] = clearMovieGarbageFlg;
    v[6] = clearMovieGarbageCnt;      v[7] = PSXDisplay.Interlaced;
    v[8] = PSXDisplay.InterlacedTest; v[9] = UseFrameSkip;
    v[10] = PreviousPSXDisplay.DisplayPosition.x; v[11] = PreviousPSXDisplay.DisplayPosition.y;
    v[12] = PreviousPSXDisplay.DisplayEnd.x;      v[13] = PreviousPSXDisplay.DisplayEnd.y;
    v[14] = PSXDisplay.DisplayPosition.x;         v[15] = PSXDisplay.DisplayPosition.y;
    v[16] = xrUploadArea.x0; v[17] = xrUploadArea.y0;
    v[18] = xrUploadArea.x1; v[19] = xrUploadArea.y1;
    v[20] = (int32_t)frame_counter;   v[21] = Position;
}
#endif

/* The display geometry the EFB mirror was built under (UploadScreen): the displayed and
 * previous rectangles, the range, the viewport, the colour depth, interlace. A partial
 * upload needs the same; an upload under another one starts the mirror again. Compared,
 * not cleared at every GP1 05: an interlaced game sends it each frame, unchanged. */
typedef struct { PSXPoint_t p, e, pp, pe; PSXRect_t range; RECT vp; int rgb24, il; } MirrorGeom;
static MirrorGeom mirror_g;
static void mirror_geom_now(MirrorGeom *g)
{
    memset(g, 0, sizeof *g);
    g->p = PSXDisplay.DisplayPosition; g->e = PSXDisplay.DisplayEnd;
    g->pp = PreviousPSXDisplay.DisplayPosition; g->pe = PreviousPSXDisplay.DisplayEnd;
    g->range = PreviousPSXDisplay.Range; g->vp = rRatioRect;
    g->rgb24 = PSXDisplay.RGB24; g->il = PSXDisplay.Interlaced;
}
static int mirror_geom_same(void)
{
    MirrorGeom g;
    mirror_geom_now(&g);
    return memcmp(&g, &mirror_g, sizeof g) == 0;
}

/* UploadScreen(FALSE) offsets by PreviousPSXDisplay: when that is the displayed buffer
 * (a game drawing where it displays), the upload changed what is on screen. The same
 * buffer if the display start moved by less than half the display: a game can move it by a
 * line or two without flipping (CTR's Sony screen: y 2 -> 0), and a double buffer's halves
 * can share a few rows (FF7's video: y 0 and 232, 240 high -- taken as one buffer, the first
 * 24-bit frame decoded into the hidden half was presented in 15-bit mode, green). */
static int UploadWentToDisplay(void)
{
    int dx = PSXDisplay.DisplayPosition.x - PreviousPSXDisplay.DisplayPosition.x;
    int dy = PSXDisplay.DisplayPosition.y - PreviousPSXDisplay.DisplayPosition.y;
    return abs(dx) * 2 < PSXDisplay.DisplayMode.x && abs(dy) * 2 < PSXDisplay.DisplayMode.y;
}

int UploadScreen ( int Position )
{
    short x, y, YStep, XStep, U, s, UStep, ux[4], vy[4];
    short xa, xb, ya, yb;

    if ( xrUploadArea.x0 > 1023 ) xrUploadArea.x0 = 1023;
    if ( xrUploadArea.x1 > 1024 ) xrUploadArea.x1 = 1024;
    if ( xrUploadArea.y0 > iGPUHeightMask )  xrUploadArea.y0 = iGPUHeightMask;
    if ( xrUploadArea.y1 > iGPUHeight )      xrUploadArea.y1 = iGPUHeight;

    if ( xrUploadArea.x0 == xrUploadArea.x1 ) return 0;
    if ( xrUploadArea.y0 == xrUploadArea.y1 ) return 0;

    /* the upload copies psxVuw into the EFB: GX-drawn pixels there must be in psxVuw first
     * (efbSync.inc) -- or a paused game's frozen frame is uploaded as its clear colour */
    if (!PSXDisplay.RGB24)
    {
        efb_sync_upload = 1;
        PERF_TIME(pres_sync_ticks, efb_sync(xrUploadArea.x0, xrUploadArea.y0,
                 xrUploadArea.x1 - xrUploadArea.x0, xrUploadArea.y1 - xrUploadArea.y0));
        efb_sync_upload = 0;
    }
    PERF_INC(upl_calls);
#ifdef PERF_PROF
    UploadScreenSnapshot(Position);
#endif
    perf_prim_trace(0xEA, (Position ? 1 : 0) | (PSXDisplay.RGB24 ? 2 : 0), 0,
                    0,
                    xrUploadArea.x0, xrUploadArea.y0,
                    xrUploadArea.x1, xrUploadArea.y1);   /* EA = screen re-upload asked for */

    if (PSXDisplay.Disabled && iOffscreenDrawing < 4)
    {
        #if defined(DISP_DEBUG)
        if (logFileEnabled()) {
        sprintf ( txtbuffer, "UploadScreen Dis %d %d %d %d\r\n", xrUploadArea.x0, xrUploadArea.y0, xrUploadArea.x1 - xrUploadArea.x0, xrUploadArea.y1 - xrUploadArea.y0);
        writeLogFile ( txtbuffer );
        }
        #endif // DISP_DEBUG
        PERF_INC(upl_r_dis);
        MIRROR_OFF(5);        /* psxVuw changed, the EFB did not */
        uploadSkippedWhileOff = 1;   /* GP1 03 uploads it when the display comes back on */
        return 0;
    }

    iLastRGB24 = PSXDisplay.RGB24 + 1;

    /* Frame Skip: a 24-bit display is uploaded whole at the next drawn frame's present
     * (updateDisplayGl), so this one can wait. A 15-bit upload may be the only one its
     * picture gets (a still, a load into the displayed buffer): it is always done. */
    if ( bSkipNextFrame && PSXDisplay.RGB24 ) { PERF_INC(upl_r_skip); MIRROR_OFF(5); skipDropped = 1; return 0; }

    // Clear Movie garbage
    if (PSXDisplay.RGB24)
    {
        if (RGB24Uploaded == 0)
        {
            PERF_INC(upl_r_rgb24);
            return 1;
        }

        if (clearMovieGarbageFlg == 1 && clearMovieGarbageCnt++ < 3)
        {
            int realMovieHeight = clearMovieGarbageY1 - clearMovieGarbageY0;
            int clearH = (xrUploadArea.y1 - xrUploadArea.y0 - realMovieHeight);

            // clear top area
            int startY = xrUploadArea.y0;
            for (; startY < xrUploadArea.y0 + clearH; startY++)
            {
                memset(psxVuw + (startY << 10) + clearMovieGarbageX0, 0, (clearMovieGarbageX1 - clearMovieGarbageX0) * 2);
            }

            // clear bottom area
            startY = xrUploadArea.y1 - clearH;
            int endY = xrUploadArea.y1;
            for (; startY < endY; startY++)
            {
                memset(psxVuw + (startY << 10) + clearMovieGarbageX0, 0, (clearMovieGarbageX1 - clearMovieGarbageX0) * 2);
            }
        }

        #if defined(DISP_DEBUG)
        if (logFileEnabled()) {
        sprintf ( txtbuffer, "UploadScreen24 %d %d %d %d %d\r\n", xrUploadArea.x0, xrUploadArea.y0, xrUploadArea.x1 - xrUploadArea.x0, xrUploadArea.y1 - xrUploadArea.y0, bUsingTWin);
        writeLogFile ( txtbuffer );
        }
        #endif // DISP_DEBUG
    }
    else
    {
        clearMovieGarbageCnt = 0;
        #if defined(DISP_DEBUG)
        sprintf ( txtbuffer, "UploadScreen16 %d %d %d %d %d\r\n", xrUploadArea.x0, xrUploadArea.y0, xrUploadArea.x1 - xrUploadArea.x0, xrUploadArea.y1 - xrUploadArea.y0, bUsingTWin);
        DEBUG_print ( txtbuffer, DBG_GPU3 );
        writeLogFile ( txtbuffer );
        #endif // DISP_DEBUG

        /* 1-pixel strips used to be skipped here: they crashed Dino Crisis 2 and Resident
         * Evil 3. The cause was opengx sizing 16-bit textures from w*h instead of whole 4x4
         * blocks (gc_gl.c ogx_tex16_bytes), so the tiler overran the buffer; fixed there. */

    }

    iDrawnSomething |= 0x2;
    PERF_INC(upl_done);
#if PERF_PROF_TEXCHECK
    {   /* FF7 probe: would skipping this upload have changed the picture? */
        static uint32_t last_h, last_prims, last_clears;
        static short lx0, ly0, lx1, ly1;
        uint32_t h = 2166136261u;
        int x, y;
        for (y = xrUploadArea.y0; y < xrUploadArea.y1; y++)
            for (x = xrUploadArea.x0; x < xrUploadArea.x1; x++)
                h = (h ^ psxVuw[(y << 10) + x]) * 16777619u;
        h ^= PSXDisplay.RGB24;
        g_perf.upl_checked++;
#if PERF_PROF_GPUSPLIT
        {   /* the part of this upload that CPU loads changed since the last one */
            int ax0 = xrUploadArea.x0, ay0 = xrUploadArea.y0, ax1 = xrUploadArea.x1, ay1 = xrUploadArea.y1;
            int dx0 = g_perf.vw_dx0 > ax0 ? g_perf.vw_dx0 : ax0, dy0 = g_perf.vw_dy0 > ay0 ? g_perf.vw_dy0 : ay0;
            int dx1 = g_perf.vw_dx1 < ax1 ? g_perf.vw_dx1 : ax1, dy1 = g_perf.vw_dy1 < ay1 ? g_perf.vw_dy1 : ay1;
            g_perf.upl_area_px += (uint64_t)(ax1 - ax0) * (ay1 - ay0);
            if (dx1 > dx0 && dy1 > dy0) g_perf.upl_dirty_px += (uint64_t)(dx1 - dx0) * (dy1 - dy0);
            g_perf.vw_dx0 = g_perf.vw_dx1 = 0;
        }
#endif
        if (h == last_h && lx0 == xrUploadArea.x0 && ly0 == xrUploadArea.y0 && lx1 == xrUploadArea.x1 &&
            ly1 == xrUploadArea.y1 && last_clears == g_perf.pres_clear)
        {
            g_perf.upl_same_content++;   /* same rect, same VRAM, no clear: primitives may differ */
            if (last_prims == g_perf.gpu_prim_calls)
                g_perf.upl_redundant++;
        }
        last_h = h; last_prims = g_perf.gpu_prim_calls; last_clears = g_perf.pres_clear;
        lx0 = xrUploadArea.x0; ly0 = xrUploadArea.y0; lx1 = xrUploadArea.x1; ly1 = xrUploadArea.y1;
    }
#endif
    perf_prim_trace(0xEB, (Position ? 1 : 0) | (PSXDisplay.RGB24 ? 2 : 0), 0,
                    0,
                    xrUploadArea.x0, xrUploadArea.y0,
                    xrUploadArea.x1, xrUploadArea.y1);   /* EB = re-upload reached the EFB */



    bUsingMovie       = TRUE;
    bDrawTextured     = TRUE;                             // just doing textures
    bDrawSmoothShaded = FALSE;

    vertex[0].c.lcol = 0xffffffff;
    SETCOL ( vertex[0] );

    glSetRGB24( PSXDisplay.RGB24 );
    noNeedMulConstColor |= 0x2;
    glNoNeedMulConstColor( noNeedMulConstColor );

    #if defined(DISP_DEBUG)
    if (logFileEnabled()) {
    sprintf ( txtbuffer, "DrawOffset BEF_SetOGLD %d %d %d %d %d %d %d %d\r\n", PSXDisplay.DrawOffset.x, PSXDisplay.DrawOffset.y, PSXDisplay.GDrawOffset.x, PSXDisplay.GDrawOffset.y,
              PreviousPSXDisplay.Range.x0, PreviousPSXDisplay.Range.y0, PSXDisplay.CumulOffset.x, PSXDisplay.CumulOffset.y);
    writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG
    SetOGLDisplaySettings ( 0 );
    #if defined(DISP_DEBUG)
    if (logFileEnabled()) {
    sprintf ( txtbuffer, "DrawOffset AFT_SetOGLD %d %d %d %d %d %d %d %d\r\n", PSXDisplay.DrawOffset.x, PSXDisplay.DrawOffset.y, PSXDisplay.GDrawOffset.x, PSXDisplay.GDrawOffset.y,
              PreviousPSXDisplay.Range.x0, PreviousPSXDisplay.Range.y0, PSXDisplay.CumulOffset.x, PSXDisplay.CumulOffset.y);
    writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG

    YStep = 256;                                          // max texture size
    XStep = 256;

    UStep = ( PSXDisplay.RGB24 ? 128 : 0 );

    ya = xrUploadArea.y0;
    yb = xrUploadArea.y1;
    xa = xrUploadArea.x0;
    xb = xrUploadArea.x1;

#ifdef DISP_DEBUG
    /* Hashes every byte of the frame: only when the log will be written. */
    if (logFileEnabled())
    {
        unsigned int sourceNonZero = 0;
        unsigned int sourceHash = 2166136261u;
        int sourceBytesPerRow = (xb - xa) * (PSXDisplay.RGB24 ? 3 : 2);
        int sourceY;

        for (sourceY = ya; sourceY < yb; sourceY++)
        {
            const unsigned char *source =
                (const unsigned char *)&psxVuw[(sourceY << 10) + xa];
            int sourceIndex;

            for (sourceIndex = 0; sourceIndex < sourceBytesPerRow; sourceIndex++)
            {
                unsigned int value = source[sourceIndex];

                if (value != 0)
                    sourceNonZero++;
                sourceHash = (sourceHash ^ value) * 16777619u;
            }
        }
        sprintf(txtbuffer, "UpSrc rgb=%d rect=%d,%d-%d,%d nz=%u hash=%08X\r\n",
                PSXDisplay.RGB24, xa, ya, xb, yb,
                sourceNonZero, sourceHash);
        writeLogFile(txtbuffer);
    }
#endif

    glSetMaskMode ( OGX_MASK_UPLOAD );   /* VRAM's own bit 15 per pixel, no mask check (gc_gl.c) */
    for ( y = ya; y <= yb; y += YStep )                   // loop y
    {
        U = 0;
        for ( x = xa; x <= xb; x += XStep )                 // loop x
        {
            ly0 = ly1 = y;                                    // -> get y coords
            ly2 = y + YStep;
            if ( ly2 > yb ) ly2 = yb;
            ly3 = ly2;

            lx0 = lx3 = x;                                    // -> get x coords
            lx1 = x + XStep;
            if ( lx1 > xb ) lx1 = xb;

            lx2 = lx1;

            ux[0] = ux[3] = ( xa - x );                       // -> set tex x coords
            if ( ux[0] < 0 ) ux[0] = ux[3] = 0;
            ux[2] = ux[1] = ( xb - x );
            if ( ux[2] > 256 ) ux[2] = ux[1] = 256;

            vy[0] = vy[1] = ( ya - y );                       // -> set tex y coords
            if ( vy[0] < 0 ) vy[0] = vy[1] = 0;
            vy[2] = vy[3] = ( yb - y );
            if ( vy[2] > 256 ) vy[2] = vy[3] = 256;

            if ( ( ux[0] >= ux[2] ) ||                        // -> cheaters never win...
                    ( vy[0] >= vy[2] ) ) continue;                //    (but winners always cheat...)

            xrMovieArea.x0 = lx0 + U;
            xrMovieArea.y0 = ly0;
            xrMovieArea.x1 = lx2 + U;
            xrMovieArea.y1 = ly2;

            s = ux[2] - ux[0];
            if ( s > 255 ) s = 255;

            gl_ux[2] = gl_ux[1] = s;
            s = vy[2] - vy[0];
            if ( s > 255 ) s = 255;
            gl_vy[2] = gl_vy[3] = s;
            gl_ux[0] = gl_ux[3] = gl_vy[0] = gl_vy[1] = 0;

            SetRenderState ( ( unsigned int ) 0x01000000 );
            SetRenderMode ( ( unsigned int ) 0x01000000, FALSE ); // upload texture data
            offsetScreenUpload ( Position );
            assignTextureVRAMWrite();

#ifdef DISP_DEBUG
            /* Hashes every byte of the tile: only when the log will be written. */
            if (logFileEnabled())
            {
                const unsigned char *textureBytes = texturepart;
                unsigned int textureNonZero = 0;
                unsigned int textureHash = 2166136261u;
                int textureWidth = xrMovieArea.x1 - xrMovieArea.x0;
                int textureHeight = xrMovieArea.y1 - xrMovieArea.y0;
                int textureSize = textureWidth * textureHeight * 4;
                int textureIndex;

                for (textureIndex = 0; textureIndex < textureSize; textureIndex++)
                {
                    unsigned int value = textureBytes[textureIndex];

                    if (value != 0)
                        textureNonZero++;
                    textureHash = (textureHash ^ value) * 16777619u;
                }
                sprintf(txtbuffer,
                        "UpTex part=%d,%d-%d,%d id=%u type=%d dim=%dx%d nz=%u hash=%08X\r\n",
                        lx0, ly0, lx2, ly2, gTexName, gl_ux[8],
                        textureWidth, textureHeight,
                        textureNonZero, textureHash);
                writeLogFile(txtbuffer);
            }
#endif

            glPRIMdrawTexturedQuad ( &vertex[0], 1 );
            /* ED = where this upload quad landed in the EFB (after the display offset) */
            perf_prim_trace(0xED, 0, 0, ((unsigned)(ly0 & 0xfff) << 12) | (unsigned)(lx0 & 0xfff),
                            (int)vertex[0].x, (int)vertex[0].y, (int)vertex[2].x, (int)vertex[2].y);

            U += UStep;
        }
    }

    glSetMaskMode ( OGX_MASK_DRAW );
    bUsingMovie = FALSE;                                  // done...
    bDisplayNotSet = TRUE;

    /* Once uploads since the EFB last stopped mirroring (ogx_efb_mirror 0) cover the whole
     * displayed rectangle (16-bit), it mirrors psxVuw: 2 while they add up, 1 then. FF7's
     * interlaced uploads cover rows 1-479 and 0-478 in turn: two of them. */
    if (ogx_efb_mirror && !mirror_geom_same())
    {
#ifdef PERF_PROF
        MirrorGeom g; unsigned k;
        mirror_geom_now(&g);
        for (k = 0; k < sizeof g / sizeof(int); k++)
            if (((int *)&g)[k] != ((int *)&mirror_g)[k]) break;
        g_perf.mirror_geom_restarts++;
        g_perf.mirror_diff_word = k;
#endif
        ogx_efb_mirror = 0;   /* an upload under another geometry: start again */
    }
    if (!PSXDisplay.RGB24 && Position != -1 && ogx_efb_mirror != 1)
    {
        static int cx0, cy0, cx1, cy1;
        const PSXPoint_t *dp = Position ? &PSXDisplay.DisplayPosition : &PreviousPSXDisplay.DisplayPosition;
        const PSXPoint_t *de = Position ? &PSXDisplay.DisplayEnd : &PreviousPSXDisplay.DisplayEnd;
        if (ogx_efb_mirror == 0)
        {
            cx0 = xa; cy0 = ya; cx1 = xb; cy1 = yb;
            mirror_geom_now(&mirror_g);
            ogx_efb_mirror = 2;
            mirror_gx_any = 0;    /* GX pixels from before: the uploads to come cover them */
        }
        else
        {
            cx0 = min(cx0, xa); cy0 = min(cy0, ya); cx1 = max(cx1, xb); cy1 = max(cy1, yb);
        }
        if (cx0 <= dp->x && cy0 <= dp->y && cx1 >= min(de->x, 1024) && cy1 >= min(de->y, iGPUHeight))
        {
            ogx_efb_mirror = 1;
            PERF_INC(mirror_set);
        }
    }
    noNeedMulConstColor &= ~0x2;
    glNoNeedMulConstColor( noNeedMulConstColor );


    #if defined(DISP_DEBUG)
    sprintf ( txtbuffer, "UploadScreen end\r\n");
    DEBUG_print ( txtbuffer, DBG_GPU3 );
    writeLogFile ( txtbuffer );
    #endif // DISP_DEBUG

    return 1;
}

////////////////////////////////////////////////////////////////////////
// Detect next screen
////////////////////////////////////////////////////////////////////////

static BOOL IsCompleteInsideNextScreen ( short x, short y, short xoff, short yoff )
{
    if ( x > PSXDisplay.DisplayPosition.x + 1 )     return FALSE;
    if ( ( x + xoff ) < PSXDisplay.DisplayEnd.x - 1 ) return FALSE;
    yoff += y;
    if ( y >= PSXDisplay.DisplayPosition.y &&
            y <= PSXDisplay.DisplayEnd.y )
    {
        if ( ( yoff ) >= PSXDisplay.DisplayPosition.y &&
                ( yoff ) <= PSXDisplay.DisplayEnd.y ) return TRUE;
    }
    if ( y > PSXDisplay.DisplayPosition.y + 1 ) return FALSE;
    if ( yoff < PSXDisplay.DisplayEnd.y - 1 )   return FALSE;
    return TRUE;
}

static BOOL IsPrimCompleteInsideNextScreen ( short x, short y, short xoff, short yoff )
{
    x += PSXDisplay.DrawOffset.x;
    if ( x > PSXDisplay.DisplayPosition.x + 1 ) return FALSE;
    y += PSXDisplay.DrawOffset.y;
    if ( y > PSXDisplay.DisplayPosition.y + 1 ) return FALSE;
    xoff += PSXDisplay.DrawOffset.x;
    if ( xoff < PSXDisplay.DisplayEnd.x - 1 )   return FALSE;
    yoff += PSXDisplay.DrawOffset.y;
    if ( yoff < PSXDisplay.DisplayEnd.y - 1 )   return FALSE;
    return TRUE;
}

static BOOL IsInsideNextScreen ( short x, short y, short xoff, short yoff )
{
    if ( x > PSXDisplay.DisplayEnd.x ) return FALSE;
    if ( y > PSXDisplay.DisplayEnd.y ) return FALSE;
    if ( ( x + xoff ) < PSXDisplay.DisplayPosition.x ) return FALSE;
    if ( ( y + yoff ) < PSXDisplay.DisplayPosition.y ) return FALSE;
    return TRUE;
}

////////////////////////////////////////////////////////////////////////
// mask stuff...
////////////////////////////////////////////////////////////////////////

//Mask1    Set mask bit while drawing. 1 = on
//Mask2    Do not draw to mask areas. 1= on

static inline void cmdSTP ( unsigned char * baseAddr )
{
    uint32_t gdata = GETLE32 ( ( uint32_t* ) baseAddr );

    STATUSREG &= ~0x1800;                                 // clear the necessary bits
    STATUSREG |= ( ( gdata & 0x03 ) << 11 );              // set the current bits
#if PERF_PROF_GPU
    perf_prim_trace(0xE6, 0, 0, gdata, (int)(gdata & 1), (int)((gdata >> 1) & 1), iUseMask, 0);   /* E6: x0 = set mask, y0 = check mask, x1 = OpenGX mask emulation on */
#endif

    if ( !iUseMask ) return;

    if ( gdata & 1 )
    {
        sSetMask = 0x8000;
        lSetMask = 0x80008000;
        iSetMask = 1;
    }
    else
    {
        sSetMask = 0;
        lSetMask = 0;
        iSetMask = 0;
    }

    if ( gdata & 2 )
    {
        if ( ! ( gdata & 1 ) ) iSetMask = 2;
        bCheckMask = TRUE;
        //if ( iDepthFunc == 0 ) return;
        iDepthFunc = 0;
        glEnable(GL_DEPTH_TEST);
        glDepthFunc ( GL_LESS );
        glError();
    }
    else
    {
        bCheckMask = FALSE;
        //if ( iDepthFunc == 1 ) return;
        glDisable(GL_DEPTH_TEST);
        glDepthFunc ( GL_ALWAYS );
        glError();
        iDepthFunc = 1;
    }
    #if defined(DISP_DEBUG)
    if (logFileEnabled()) {
    sprintf ( txtbuffer, "cmdSTP %d %d\r\n", iSetMask, bCheckMask);
    writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG
}

////////////////////////////////////////////////////////////////////////
// cmd: Set texture page infos
////////////////////////////////////////////////////////////////////////

static void cmdTexturePage ( unsigned char * baseAddr )
{
    #if defined(DISP_DEBUG)
    if (logFileEnabled()) {
    sprintf ( txtbuffer, "cmdTexturePage \r\n");
    writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG
    uint32_t gdata = GETLE32 ( ( uint32_t* ) baseAddr );

    usMirror = gdata & 0x3000;
    STATUSREG &= ~0x07ff;                                 // Clear the necessary bits
    STATUSREG |= ( gdata & 0x07ff );                      // set the necessary bits

    UpdateGlobalTP ( ( unsigned short ) gdata );
//GlobalTextREST = (gdata&0x00ffffff)>>9;
}

////////////////////////////////////////////////////////////////////////
// cmd: turn on/off texture window
////////////////////////////////////////////////////////////////////////

static void cmdTextureWindow ( unsigned char *baseAddr )
{
    #if defined(DISP_DEBUG)
    if (logFileEnabled()) {
    sprintf ( txtbuffer, "cmdTextureWindow \r\n");
    writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG
    uint32_t gdata = GETLE32 ( ( uint32_t* ) baseAddr );
    uint32_t YAlign, XAlign;

    ulGPUInfoVals[INFO_TW] = gdata & 0xFFFFF;

    if ( gdata & 0x020 )
        TWin.Position.y1 = 8;    // xxxx1
    else if ( gdata & 0x040 )
        TWin.Position.y1 = 16;   // xxx10
    else if ( gdata & 0x080 )
        TWin.Position.y1 = 32;   // xx100
    else if ( gdata & 0x100 )
        TWin.Position.y1 = 64;   // x1000
    else if ( gdata & 0x200 )
        TWin.Position.y1 = 128;  // 10000
    else
        TWin.Position.y1 = 256;  // 00000

    // Texture window size is determined by the least bit set of the relevant 5 bits

    if ( gdata & 0x001 )
        TWin.Position.x1 = 8;    // xxxx1
    else if ( gdata & 0x002 )
        TWin.Position.x1 = 16;   // xxx10
    else if ( gdata & 0x004 )
        TWin.Position.x1 = 32;   // xx100
    else if ( gdata & 0x008 )
        TWin.Position.x1 = 64;   // x1000
    else if ( gdata & 0x010 )
        TWin.Position.x1 = 128;  // 10000
    else
        TWin.Position.x1 = 256;  // 00000

// Re-calculate the bit field, because we can't trust what is passed in the data

    YAlign = ( unsigned int ) ( 32 - ( TWin.Position.y1 >> 3 ) );
    XAlign = ( unsigned int ) ( 32 - ( TWin.Position.x1 >> 3 ) );

// Absolute position of the start of the texture window

    TWin.Position.y0 = ( short ) ( ( ( gdata >> 15 ) & YAlign ) << 3 );
    TWin.Position.x0 = ( short ) ( ( ( gdata >> 10 ) & XAlign ) << 3 );

    if ( ( TWin.Position.x0 == 0 &&                       // tw turned off
            TWin.Position.y0 == 0 &&
            TWin.Position.x1 == 0 &&
            TWin.Position.y1 == 0 ) ||
            ( TWin.Position.x1 == 256 &&
              TWin.Position.y1 == 256 ) )
    {
        bUsingTWin = FALSE;                                 // -> just do it

#ifdef OWNSCALE
        TWin.UScaleFactor = 1.0f;
        TWin.VScaleFactor = 1.0f;
#else
        TWin.UScaleFactor =
            TWin.VScaleFactor = 1.0f / 256.0f;
#endif
    }
    else                                                  // tw turned on
    {
        bUsingTWin = TRUE;

        TWin.OPosition.y1 = TWin.Position.y1;               // -> get psx sizes
        TWin.OPosition.x1 = TWin.Position.x1;

        if ( TWin.Position.x1 <= 2 )   TWin.Position.x1 = 2; // -> set OGL sizes
        else if ( TWin.Position.x1 <= 4 )   TWin.Position.x1 = 4;
        else if ( TWin.Position.x1 <= 8 )   TWin.Position.x1 = 8;
        else if ( TWin.Position.x1 <= 16 )  TWin.Position.x1 = 16;
        else if ( TWin.Position.x1 <= 32 )  TWin.Position.x1 = 32;
        else if ( TWin.Position.x1 <= 64 )  TWin.Position.x1 = 64;
        else if ( TWin.Position.x1 <= 128 ) TWin.Position.x1 = 128;
        else if ( TWin.Position.x1 <= 256 ) TWin.Position.x1 = 256;

        if ( TWin.Position.y1 <= 2 )   TWin.Position.y1 = 2;
        else if ( TWin.Position.y1 <= 4 )   TWin.Position.y1 = 4;
        else if ( TWin.Position.y1 <= 8 )   TWin.Position.y1 = 8;
        else if ( TWin.Position.y1 <= 16 )  TWin.Position.y1 = 16;
        else if ( TWin.Position.y1 <= 32 )  TWin.Position.y1 = 32;
        else if ( TWin.Position.y1 <= 64 )  TWin.Position.y1 = 64;
        else if ( TWin.Position.y1 <= 128 ) TWin.Position.y1 = 128;
        else if ( TWin.Position.y1 <= 256 ) TWin.Position.y1 = 256;

#ifdef OWNSCALE
        TWin.UScaleFactor = ( float ) TWin.Position.x1;
        TWin.VScaleFactor = ( float ) TWin.Position.y1;
#else
        TWin.UScaleFactor = ( ( float ) TWin.Position.x1 ) / 256.0f; // -> set scale factor
        TWin.VScaleFactor = ( ( float ) TWin.Position.y1 ) / 256.0f;
#endif

        #if defined(DISP_DEBUG)
        if (logFileEnabled()) {
        sprintf ( txtbuffer, "cmdTextureWindow %d %d %d %d %d %d\r\n", TWin.Position.x0, TWin.Position.y0, TWin.Position.x1, TWin.Position.y1, TWin.OPosition.x1, TWin.OPosition.y1);
        writeLogFile ( txtbuffer );
        }
        #endif // DISP_DEBUG
    }
}

////////////////////////////////////////////////////////////////////////
// mmm, Lewpy uses that in TileS ... I don't ;)
////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// Check draw area dimensions
////////////////////////////////////////////////////////////////////////

static void ClampToPSXScreen ( short *x0, short *y0, short *x1, short *y1 )
{
    if ( *x0 < 0 )               *x0 = 0;
    else if ( *x0 > 1023 )            *x0 = 1023;

    if ( *x1 < 0 )               *x1 = 0;
    else if ( *x1 > 1023 )            *x1 = 1023;

    if ( *y0 < 0 )               *y0 = 0;
    else if ( *y0 > iGPUHeightMask )  *y0 = iGPUHeightMask;

    if ( *y1 < 0 )               *y1 = 0;
    else if ( *y1 > iGPUHeightMask )  *y1 = iGPUHeightMask;
}

////////////////////////////////////////////////////////////////////////
// Used in Load Image and Blk Fill
////////////////////////////////////////////////////////////////////////

static void ClampToPSXScreenOffset ( short *x0, short *y0, short *x1, short *y1 )
{
    if ( *x0 < 0 )
    {
        *x1 += *x0;
        *x0 = 0;
    }
    else if ( *x0 > 1023 )
    {
        *x0 = 1023;
        *x1 = 0;
    }

    if ( *y0 < 0 )
    {
        *y1 += *y0;
        *y0 = 0;
    }
    else if ( *y0 > iGPUHeightMask )
    {
        *y0 = iGPUHeightMask;
        *y1 = 0;
    }

    if ( *x1 < 0 ) *x1 = 0;

    if ( ( *x1 + *x0 ) > 1024 ) *x1 = ( 1024 -  *x0 );

    if ( *y1 < 0 ) *y1 = 0;

    if ( ( *y1 + *y0 ) > iGPUHeight )  *y1 = ( iGPUHeight -  *y0 );
}

////////////////////////////////////////////////////////////////////////
// cmd: start of drawing area... primitives will be clipped inside
////////////////////////////////////////////////////////////////////////

static void cmdDrawAreaStart ( unsigned char * baseAddr )
{
    uint32_t gdata = GETLE32 ( ( uint32_t* ) baseAddr );

    drawX = gdata & 0x3ff;                                // for soft drawing
    if ( drawX >= 1024 ) drawX = 1023;

    if ( dwGPUVersion == 2 )
    {
        ulGPUInfoVals[INFO_DRAWSTART] = gdata & 0x3FFFFF;
        drawY  = ( gdata >> 12 ) & 0x3ff;
    }
    else
    {
        ulGPUInfoVals[INFO_DRAWSTART] = gdata & 0xFFFFF;
        drawY  = ( gdata >> 10 ) & 0x3ff;
    }

    if ( drawY >= iGPUHeight ) drawY = iGPUHeightMask;

    PreviousPSXDisplay.DrawArea.y0 = PSXDisplay.DrawArea.y0;
    PreviousPSXDisplay.DrawArea.x0 = PSXDisplay.DrawArea.x0;

    PSXDisplay.DrawArea.y0 = ( short ) drawY;             // for OGL drawing
    PSXDisplay.DrawArea.x0 = ( short ) drawX;
    perf_prim_trace(0xE3, 0, 0, gdata, drawX, drawY, 0, 0);
    bDisplayNotSet = TRUE;                                // -> re-apply the drawing-area clip

    #if defined(DISP_DEBUG)
    if (logFileEnabled()) {
    sprintf ( txtbuffer, "cmdDrawAreaStart %d %d\r\n", drawX, drawY);
    writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG
}

////////////////////////////////////////////////////////////////////////
// cmd: end of drawing area... primitives will be clipped inside
////////////////////////////////////////////////////////////////////////

static void cmdDrawAreaEnd ( unsigned char * baseAddr )
{
    uint32_t gdata = GETLE32 ( ( uint32_t* ) baseAddr );

    drawW = gdata & 0x3ff;                                // for soft drawing
    if ( drawW >= 1024 ) drawW = 1023;

    if ( dwGPUVersion == 2 )
    {
        ulGPUInfoVals[INFO_DRAWEND] = gdata & 0x3FFFFF;
        drawH  = ( gdata >> 12 ) & 0x3ff;
    }
    else
    {
        ulGPUInfoVals[INFO_DRAWEND] = gdata & 0xFFFFF;
        drawH  = ( gdata >> 10 ) & 0x3ff;
    }

    if ( drawH >= iGPUHeight ) drawH = iGPUHeightMask;

    PSXDisplay.DrawArea.y1 = ( short ) drawH;             // for OGL drawing
    PSXDisplay.DrawArea.x1 = ( short ) drawW;
    perf_prim_trace(0xE4, 0, 0, gdata, drawW, drawH, 0, 0);
    bDisplayNotSet = TRUE;                                // -> re-apply the drawing-area clip

    #if defined(DISP_DEBUG)
    if (logFileEnabled()) {
    sprintf ( txtbuffer, "cmdDrawAreaEnd %d %d\r\n", drawW, drawH);
    writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG

    if ((PSXDisplay.DrawArea.x1 == 1023 && PSXDisplay.DrawArea.y1 == 511)
        || (PSXDisplay.DrawArea.x1 == 0 && PSXDisplay.DrawArea.y1 == 0))
    {
        needUploadScreen = FALSE;
    }
    else
    {
        screenX = PSXDisplay.DrawArea.x0;
        screenY = PSXDisplay.DrawArea.y0;
        screenX1 = PSXDisplay.DrawArea.x1 + 1;
        screenY1 = PSXDisplay.DrawArea.y1 + 1;
        screenWidth = screenX1 - screenX;
        screenHeight = screenY1 - screenY;
        needUploadScreen = FALSE;
    }

    ClampToPSXScreen ( &PSXDisplay.DrawArea.x0,           // clamp
                       &PSXDisplay.DrawArea.y0,
                       &PSXDisplay.DrawArea.x1,
                       &PSXDisplay.DrawArea.y1 );

    bDisplayNotSet = TRUE;
}

////////////////////////////////////////////////////////////////////////
// cmd: draw offset... will be added to prim coords
////////////////////////////////////////////////////////////////////////

static void cmdDrawOffset ( unsigned char * baseAddr )
{
    uint32_t gdata = GETLE32 ( ( uint32_t* ) baseAddr );

    PreviousPSXDisplay.DrawOffset.x =
        PSXDisplay.DrawOffset.x = ( short ) ( gdata & 0x7ff );

    if ( dwGPUVersion == 2 )
    {
        ulGPUInfoVals[INFO_DRAWOFF] = gdata & 0x7FFFFF;
        PSXDisplay.DrawOffset.y = ( short ) ( ( gdata >> 12 ) & 0x7ff );
    }
    else
    {
        ulGPUInfoVals[INFO_DRAWOFF] = gdata & 0x3FFFFF;
        PSXDisplay.DrawOffset.y = ( short ) ( ( gdata >> 11 ) & 0x7ff );
    }

    PSXDisplay.DrawOffset.x = ( short ) ( ( ( int ) PSXDisplay.DrawOffset.x << 21 ) >> 21 );
    PSXDisplay.DrawOffset.y = ( short ) ( ( ( int ) PSXDisplay.DrawOffset.y << 21 ) >> 21 );

    PSXDisplay.CumulOffset.x =                            // new OGL prim offsets
        PSXDisplay.DrawOffset.x - PSXDisplay.GDrawOffset.x + PreviousPSXDisplay.Range.x0;
    PSXDisplay.CumulOffset.y =
        PSXDisplay.DrawOffset.y - PSXDisplay.GDrawOffset.y + PreviousPSXDisplay.Range.y0;

    #if defined(DISP_DEBUG)
    if (logFileEnabled()) {
    sprintf ( txtbuffer, "cmdDrawOffset %d %d %d %d %d %d %d %d\r\n", PSXDisplay.DrawOffset.x, PSXDisplay.DrawOffset.y, PSXDisplay.GDrawOffset.x, PSXDisplay.GDrawOffset.y,
              PreviousPSXDisplay.Range.x0, PreviousPSXDisplay.Range.y0, PSXDisplay.CumulOffset.x, PSXDisplay.CumulOffset.y);
    writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG

#if defined(DISP_DEBUG)
//sprintf(txtbuffer, "drawOffset %d %d %d %d %d %d %d %d\r\n", PSXDisplay.CumulOffset.x, PSXDisplay.CumulOffset.y, PSXDisplay.DrawOffset.x, PSXDisplay.DrawOffset.y, PreviousPSXDisplay.Range.x0, PreviousPSXDisplay.Range.y0, PSXDisplay.GDrawOffset.x, PSXDisplay.GDrawOffset.y);
//DEBUG_print(txtbuffer, DBG_GPU2);
#endif // DISP_DEBUG
    perf_prim_trace(0xE5, 0, 0, 0, PSXDisplay.DrawOffset.x, PSXDisplay.DrawOffset.y, 0, 0);
}

////////////////////////////////////////////////////////////////////////
// cmd: load image to vram
////////////////////////////////////////////////////////////////////////

static void primLoadImage ( unsigned char * baseAddr )
{
    unsigned short *sgpuData = ( ( unsigned short * ) baseAddr );

    VRAMWrite.x      = GETLEs16 ( &sgpuData[2] ) & 0x03ff;
    VRAMWrite.y      = GETLEs16 ( &sgpuData[3] ) &iGPUHeightMask;
    VRAMWrite.Width  = GETLEs16 ( &sgpuData[4] );
    VRAMWrite.Height = GETLEs16 ( &sgpuData[5] );

    // clear movie garbage
    if (PSXDisplay.RGB24)
    {
        #if defined(DISP_DEBUG)
        sprintf ( txtbuffer, "primLoadImage24 %d %d %d %d\r\n", VRAMWrite.x * 2 / 3, VRAMWrite.y, VRAMWrite.Width * 2 / 3, VRAMWrite.Height);
        DEBUG_print ( txtbuffer, DBG_SPU1 );
        writeLogFile(txtbuffer);
        #endif // DISP_DEBUG

        if ((clearMovieGarbageFlg == 0 || clearMovieGarbageCnt == 1) && (VRAMWrite.Height > 100 && VRAMWrite.Height < PSXDisplay.Height))
        {
            clearMovieGarbageFlg = 1;
            if (clearMovieGarbageCnt == 1) clearMovieGarbageCnt = 2;
            clearMovieGarbageX0 = VRAMWrite.x;
            clearMovieGarbageY0 = VRAMWrite.y;
            clearMovieGarbageY1 = VRAMWrite.y + VRAMWrite.Height;
        }
        if (clearMovieGarbageFlg == 1)
        {
            clearMovieGarbageX1 = VRAMWrite.x + VRAMWrite.Width;
        }
    }
    else
    {
        #if defined(DISP_DEBUG)
        if (clearMovieGarbageFlg == 1)
        {
            sprintf ( txtbuffer, "primLoadImage end\r\n");
            DEBUG_print ( txtbuffer, DBG_SPU1 );
            writeLogFile(txtbuffer);
        }
        #endif // DISP_DEBUG
        #if defined(DISP_DEBUG)
        sprintf ( txtbuffer, "primLoadImage16 %d %d %d %d %d %d %d\r\n", VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height, PSXDisplay.DisplayMode.x * PSXDisplay.Range.x1 / 2560, PSXDisplay.Height, iSetMask );
        DEBUG_print ( txtbuffer, DBG_SPU1 );
        writeLogFile(txtbuffer);
        #endif // DISP_DEBUG
        clearMovieGarbageFlg = 0;
        clearMovieGarbageCnt = 0;
    }

    /* check-mask (E6.1): the load skips pixels whose bit 15 is set, so GX's pixels there must
     * be in psxVuw first (gpuPlugin.c VW_PUT_MASK) */
    if ( bCheckMask && !PSXDisplay.RGB24 )
        efb_sync ( VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height );

    iDataWriteMode = DR_VRAMTRANSFER;
    VRAMWrite.ImagePtr = psxVuw + ( VRAMWrite.y << 10 ) + VRAMWrite.x;
    VRAMWrite.RowsRemaining = VRAMWrite.Width;
    VRAMWrite.ColsRemaining = VRAMWrite.Height;

    bNeedWriteUpload = TRUE;
}

////////////////////////////////////////////////////////////////////////

static void PrepareRGB24Upload ( void )
{
    VRAMWrite.x = ( VRAMWrite.x * 2 ) / 3;
    VRAMWrite.Width = ( VRAMWrite.Width * 2 ) / 3;

    if ( !PSXDisplay.InterlacedTest && // NEW
            CheckAgainstScreen ( VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height ) )
    {
        xrUploadArea.x0 -= PreviousPSXDisplay.DisplayPosition.x;
        xrUploadArea.x1 -= PreviousPSXDisplay.DisplayPosition.x;
        xrUploadArea.y0 -= PreviousPSXDisplay.DisplayPosition.y;
        xrUploadArea.y1 -= PreviousPSXDisplay.DisplayPosition.y;
        if (VRAMWrite.x + VRAMWrite.Width >= PreviousPSXDisplay.DisplayEnd.x)
        {
            RGB24Uploaded |= 0x1;
            canClearFrameBuf = TRUE;
        }
        RGB24Uploaded |= 0x4;
    }
    else if ( CheckAgainstFrontScreen ( VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height ) )
    {
        xrUploadArea.x0 -= PSXDisplay.DisplayPosition.x;
        xrUploadArea.x1 -= PSXDisplay.DisplayPosition.x;
        xrUploadArea.y0 -= PSXDisplay.DisplayPosition.y;
        xrUploadArea.y1 -= PSXDisplay.DisplayPosition.y;
        if (VRAMWrite.x + VRAMWrite.Width >= PSXDisplay.DisplayEnd.x)
        {
            RGB24Uploaded |= 0x2;
            canClearFrameBuf = TRUE;
        }
        RGB24Uploaded |= 0x8;
    }

    #if defined(DISP_DEBUG)
    if (logFileEnabled()) {
    sprintf ( txtbuffer, "PrepareRGB24Upload %x\r\n", RGB24Uploaded);
    writeLogFile ( txtbuffer );
    }
    #endif // DISP_DEBUG
}

////////////////////////////////////////////////////////////////////////

static void CheckWriteUpdateRect(void);


/* A CPU load into the buffer NOT displayed, made while the EFB held the displayed one
 * (CheckWriteUpdateRect, bDrawFrontBuffer): VRAM rect, uploaded at the next flip */
static struct { short x0, y0, x1, y1; int pending; } hiddenLoad;

/* CPU loads that touched neither the displayed nor the previous display's buffer reached
 * psxVuw only (right: nothing showed them). When the display later moves onto one, the EFB
 * still holds the old buffer and the picture never appears -- Vagrant Story's title, loaded
 * at vblank 1083 and shown from 3424: only the menu text drawn over it was seen. VRAM in
 * 64x32 tiles, bit x of row y. */
static unsigned short unseenLoad[16];

static void UnseenLoadTiles(int x0, int y0, int x1, int y1, int set)
{
    int tx, ty;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 1024) x1 = 1024;
    if (y1 > 512) y1 = 512;
    for (ty = y0 >> 5; ty <= ((y1 - 1) >> 5) && x1 > x0 && y1 > y0; ty++)
        for (tx = x0 >> 6; tx <= ((x1 - 1) >> 6); tx++)
        {
            if (set) unseenLoad[ty] |= 1 << tx;
            else unseenLoad[ty] &= ~(1 << tx);
        }
}

static int RectsMeet(int ax0, int ay0, int ax1, int ay1, int bx0, int by0, int bx1, int by1)
{
    return ax0 < bx1 && bx0 < ax1 && ay0 < by1 && by0 < ay1;
}

/* CheckWriteUpdateRect: a 15-bit load that misses both buffers */
static void UnseenLoadMark(int x, int y, int w, int h)
{
    if (RectsMeet(x, y, x + w, y + h, PSXDisplay.DisplayPosition.x, PSXDisplay.DisplayPosition.y,
                  PSXDisplay.DisplayEnd.x, PSXDisplay.DisplayEnd.y) ||
        RectsMeet(x, y, x + w, y + h, PreviousPSXDisplay.DisplayPosition.x, PreviousPSXDisplay.DisplayPosition.y,
                  PreviousPSXDisplay.DisplayEnd.x, PreviousPSXDisplay.DisplayEnd.y))
        return;
    UnseenLoadTiles(x, y, x + w, y + h, 1);
}

/* updateDisplayGl, before the present: the display is on such a load -> upload it whole
 * (UploadScreen syncs any GX pixels there into psxVuw first) */
static void UnseenLoadShow(void)
{
    int x0 = PSXDisplay.DisplayPosition.x, y0 = PSXDisplay.DisplayPosition.y;
    int x1 = PSXDisplay.DisplayEnd.x, y1 = PSXDisplay.DisplayEnd.y, ty, hit = 0;
    unsigned short cols;
    if (PSXDisplay.RGB24 || PSXDisplay.Disabled || x1 <= x0 || y1 <= y0)
        return;
    cols = (unsigned short)(((1u << (((min(x1, 1024) - 1) >> 6) + 1)) - 1) & ~((1u << (x0 >> 6)) - 1));
    for (ty = y0 >> 5; ty <= ((min(y1, 512) - 1) >> 5); ty++)
        hit |= unseenLoad[ty] & cols;
    if (!hit)
        return;
    UnseenLoadTiles(x0, y0, x1, y1, 0);
    PERF_INC(upl_unseen);
    PrepareFullScreenUpload(TRUE);
    bUploadOpaque = 1;
    UploadScreen(TRUE);
    bUploadOpaque = 0;
}

/* the plugin reset at a game load: a load the last game left pending is not this game's */
static void FrontModeHiddenLoadReset(void)
{
    hiddenLoad.pending = 0;
    memset(unseenLoad, 0, sizeof(unseenLoad));
}

/* updateDisplayGl at a GP1 05 flip, before the present: if the display flipped to the
 * buffer such a load went to, the EFB (still the other buffer) gets it now */
static void FrontModeHiddenLoadFlip(void)
{
    if (!hiddenLoad.pending)
        return;
    hiddenLoad.pending = 0;
    if (PSXDisplay.RGB24 || PSXDisplay.InterlacedTest)
        return;
    if (!CheckAgainstFrontScreen(hiddenLoad.x0, hiddenLoad.y0,
                                 hiddenLoad.x1 - hiddenLoad.x0, hiddenLoad.y1 - hiddenLoad.y0))
        return;
    bUploadOpaque = 1;
    UploadScreen(TRUE);
    bUploadOpaque = 0;
}

/* SetOGLDisplaySettings (gpuDraw.c), when the EFB is the previous buffer again without a
 * flip (the drawing area moved there): such a load goes in now, at the previous display's
 * offset, before anything is drawn over it -- where the code before front-buffer drawing
 * put it at once. Returns 1 if it uploaded (the caller then sets its state up again). */
static int FrontModeHiddenLoadToEfb(void)
{
    if (!hiddenLoad.pending)
        return 0;
    hiddenLoad.pending = 0;
    if (PSXDisplay.RGB24 || PSXDisplay.InterlacedTest)
        return 0;
    if (!CheckAgainstScreen(hiddenLoad.x0, hiddenLoad.y0,
                            hiddenLoad.x1 - hiddenLoad.x0, hiddenLoad.y1 - hiddenLoad.y0))
        return 0;
    efb_before_geometry_change();   /* keep the GX pixels of the buffer the EFB held */
    bUploadOpaque = 1;
    UploadScreen(FALSE);
    bUploadOpaque = 0;
    return 1;
}

/* SetOGLDisplaySettings (gpuDraw.c), when the game starts drawing into the displayed buffer
 * while the EFB held the other one (Ape Escape's CRT turn-on: the new scene is drawn into the
 * hidden buffer, then thin textured strips of it into the displayed one, widening each frame).
 * The EFB held the hidden buffer's picture and iDrawnSomething still said "drawn": the vblank
 * present of front-buffer mode (updateDisplayGl) showed that picture, the whole new scene, one
 * vblank before the first strip -- the scene before its transition. The hidden buffer's GX
 * pixels are kept for later reads, what it drew is not for the TV, and the EFB takes the
 * displayed buffer from VRAM, as a CRT scans it. Returns 1 if it uploaded (the caller then
 * sets its state up again). */
static int FrontModeEnter(void)
{
    if (PSXDisplay.RGB24 || PSXDisplay.InterlacedTest || PSXDisplay.Disabled)
        return 0;
    /* vramio F9: x,y display, wxh previous display, a = iDrawnSomething, b = drawing area y0 */
    perf_vram_event(0xF9, PSXDisplay.DisplayPosition.x, PSXDisplay.DisplayPosition.y,
                    PreviousPSXDisplay.DisplayPosition.x, PreviousPSXDisplay.DisplayPosition.y,
                    iDrawnSomething, PSXDisplay.DrawArea.y0);
    efb_front_enter_drop();
    efb_before_geometry_change();
    iDrawnSomething = 0;
    bHiddenRead = FALSE;
    PrepareFullScreenUpload(TRUE);
    bUploadOpaque = 1;
    UploadScreen(TRUE);
    bUploadOpaque = 0;
    PERF_INC(front_enter);
    return 1;
}

/* A CPU->VRAM transfer is done. What it changed: the copy loop's lowest and highest changed
 * pixel (gpuPlugin.c vw_cmin/vw_cmax) give a one-row transfer's exact columns, a taller one
 * its own columns and the changed rows; a wrapped one counts whole. A texture holds only
 * VRAM texels, so only those need dropping. While the EFB mirrors psxVuw (ogx_efb_mirror,
 * nearest-sampled uploads, one display buffer), only they need uploading: FF7's logos write
 * 240 rows a frame and change 4% of the screen, and each frame was uploaded whole. */
void CheckWriteUpdate()
{
    short wx = VRAMWrite.x, wy = VRAMWrite.y, ww = VRAMWrite.Width, wh = VRAMWrite.Height;
    short cx = wx, cy = wy, cw = ww, ch = wh;
    int changed = vw_cmax != NULL || !vw_tracked;
    int partial;

    if (vw_tracked && changed && wx + ww <= 1024 && wy + wh <= iGPUHeight)
    {
        int o0 = (int)(vw_cmin - psxVuw), o1 = (int)(vw_cmax - psxVuw);
        cy = o0 >> 10;
        ch = (o1 >> 10) - cy + 1;
        if (wh == 1)
        {
            cx = o0 & 1023;
            cw = (o1 & 1023) - cx + 1;
        }
    }
    if (changed)
    {
        ogx_inv_src = 1;
        InvalidateTextureArea ( cx, cy, cw, ch );
    }

    partial = vw_tracked && ogx_efb_mirror == 1 && !PSXDisplay.RGB24 && glUploadFilterNear() && mirror_geom_same() &&
              PreviousPSXDisplay.DisplayPosition.x == PSXDisplay.DisplayPosition.x &&
              PreviousPSXDisplay.DisplayPosition.y == PSXDisplay.DisplayPosition.y;
    PERF_INC(upl_partial_calls);
    if (!partial)
    {
        CheckWriteUpdateRect();
        return;
    }
    PERF_INC(upl_partial_used);
    if (mirror_gx_any)
    {
        /* what GX drew since the last upload: a full upload would have covered it too */
        int x0 = mirror_gx_x0, y0 = mirror_gx_y0, x1 = mirror_gx_x1, y1 = mirror_gx_y1;
        if (changed)
        {
            x0 = min(x0, cx); y0 = min(y0, cy); x1 = max(x1, cx + cw); y1 = max(y1, cy + ch);
        }
        cx = x0; cy = y0; cw = x1 - x0; ch = y1 - y0;
        changed = 1;
        mirror_gx_any = 0;
    }
    if (!changed)
    {
        skipPreviousDisplayCheckOnce = FALSE;   /* the EFB already shows it */
        return;
    }
    VRAMWrite.x = cx; VRAMWrite.y = cy; VRAMWrite.Width = cw; VRAMWrite.Height = ch;
    CheckWriteUpdateRect();
    VRAMWrite.x = wx; VRAMWrite.y = wy; VRAMWrite.Width = ww; VRAMWrite.Height = wh;
}

/* The screen side of a finished transfer, for the rectangle in VRAMWrite */
static void CheckWriteUpdateRect(void)
{

    #if defined(DISP_DEBUG)
    if (logFileEnabled())
    {
    sprintf ( txtbuffer, "CheckWriteUpdate %d %d %d %d %d %d %d %d %d %d %d %d\r\n",
             PreviousPSXDisplay.DisplayPosition.x, PreviousPSXDisplay.DisplayPosition.y, PreviousPSXDisplay.DisplayEnd.x, PreviousPSXDisplay.DisplayEnd.y,
             PSXDisplay.DisplayPosition.x,         PSXDisplay.DisplayPosition.y,         PSXDisplay.DisplayEnd.x,         PSXDisplay.DisplayEnd.y,
             PSXDisplay.Interlaced, PSXDisplay.InterlacedTest, bCheckMask, sSetMask);
    writeLogFile ( txtbuffer );
    sprintf ( txtbuffer, "screenInfo %d %d %d %d\r\n",
             screenX, screenY, screenWidth, screenHeight);
    writeLogFile ( txtbuffer );
    }
    #endif // DISP_DEBUG

    //if (PSXDisplay.Interlaced && !iOffscreenDrawing) return;

    if ( PSXDisplay.RGB24 )
    {
        PrepareRGB24Upload();
        return;
    }

    /* trace A0: a CPU->VRAM image load finished; rect = where it went */
    perf_prim_trace(0xA0, 0, 0, 0, VRAMWrite.x, VRAMWrite.y,
                    VRAMWrite.x + VRAMWrite.Width, VRAMWrite.y + VRAMWrite.Height);
    perf_vram_event(0xA0, VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height, 0, 0);
    UnseenLoadMark(VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height);

    int uploaded = 0;
    #if defined(DISP_DEBUG)
    if (skipPreviousDisplayCheckOnce)
    {
        sprintf(txtbuffer, "Skip CheckAgainstScreen once\r\n");
        writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG

    /* While the game draws into the displayed buffer (bDrawFrontBuffer, gpuDraw.c), the
     * EFB holds THAT buffer, not the previous one the code below uploads to. A load over
     * the displayed buffer goes into the EFB at the display position and is presented at
     * the vblank (no flip will come); a load over the other buffer stays in psxVuw: put
     * into the EFB at the previous display's offset it painted the wrong buffer over the
     * picture. Gex 3's LOADING picture: display 0,0 after flips between 0,0 and 0,256, the
     * picture loaded at 0,0 and 0,240, never flipped -- the 0,0 load waited for a flip
     * (bNeedUploadAfter) and the 0,240 one put rows 256-495 into the EFB, never presented:
     * black for 300 vblanks. A load over the other buffer is uploaded when the display
     * flips to it (FrontModeHiddenLoadFlip): before, it reached the EFB at once, which was
     * right only for a game that flips to it next without drawing. */
    if (bDisplayNotSet)
    {
        efb_before_geometry_change();   /* the EFB may move to another buffer: keep its GX pixels */
        SetOGLDisplaySettings(1);       /* bDrawFrontBuffer as the next primitive will see it */
    }
    if (bDrawFrontBuffer && !PSXDisplay.InterlacedTest)
    {
        if (CheckAgainstScreen(VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height))
        {
            if (!hiddenLoad.pending)
            {
                hiddenLoad.x0 = xrUploadArea.x0; hiddenLoad.y0 = xrUploadArea.y0;
                hiddenLoad.x1 = xrUploadArea.x1; hiddenLoad.y1 = xrUploadArea.y1;
                hiddenLoad.pending = 1;
            }
            else
            {
                hiddenLoad.x0 = min(hiddenLoad.x0, xrUploadArea.x0); hiddenLoad.y0 = min(hiddenLoad.y0, xrUploadArea.y0);
                hiddenLoad.x1 = max(hiddenLoad.x1, xrUploadArea.x1); hiddenLoad.y1 = max(hiddenLoad.y1, xrUploadArea.y1);
            }
        }
        if (CheckAgainstFrontScreen(VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height))
        {
            bUploadOpaque = 1;
            if (UploadScreen(TRUE))
            {
                needFlipEGL = TRUE;
                needUploadScreen = FALSE;
                uploadedScreen = FALSE;
            }
            bUploadOpaque = 0;
        }
        skipPreviousDisplayCheckOnce = FALSE;
        return;
    }

    //if ( !PSXDisplay.InterlacedTest && ((skipPreviousDisplayCheckOnce == FALSE && CheckAgainstScreen ( VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height ))
    //                                    || (skipPreviousDisplayCheckOnce == TRUE && CheckAgainstFrontScreen ( VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height ))) )
    if ( !PSXDisplay.InterlacedTest && CheckAgainstScreen ( VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height ))
    {
        bUploadOpaque = 1;
        uploaded = UploadScreen ( FALSE );
        bUploadOpaque = 0;
        if (uploaded && UploadWentToDisplay())
            needFlipEGL = TRUE;   /* a CPU load into the displayed buffer: no flip may come (CTR's Sony screen) */

        if (uploaded)
        {
            needUploadScreen = FALSE;
            uploadedScreen = FALSE;
        }
        else
        {
            // need upload screen ?
            needUploadScreen = TRUE;
            uploadedScreen = FALSE;
            uploadAreaX1 = xrUploadArea.x0;
            uploadAreaX2 = xrUploadArea.x1;
            uploadAreaY1 = xrUploadArea.y0;
            uploadAreaY2 = xrUploadArea.y1;
            #if defined(DISP_DEBUG)
            if (logFileEnabled()) {
            sprintf ( txtbuffer, "needUploadScreen\r\n" );
            writeLogFile ( txtbuffer );
            }
            #endif // DISP_DEBUG
        }

    }
    //else if ( iOffscreenDrawing )
    else if ( 1 )
    {
        if ( CheckAgainstFrontScreen  ( VRAMWrite.x, VRAMWrite.y, VRAMWrite.Width, VRAMWrite.Height ) )
        {
            #if defined(DISP_DEBUG)
            if (logFileEnabled()) {
            sprintf ( txtbuffer, "CheckWriteUpdate2 %d %d %d %d %d %d %d %d %d %d %d %d\r\n",
                     PreviousPSXDisplay.DisplayPosition.x, PreviousPSXDisplay.DisplayPosition.y, PreviousPSXDisplay.DisplayEnd.x, PreviousPSXDisplay.DisplayEnd.y,
                     PSXDisplay.DisplayPosition.x,         PSXDisplay.DisplayPosition.y,         PSXDisplay.DisplayEnd.x,         PSXDisplay.DisplayEnd.y,
                     PSXDisplay.Interlaced, PSXDisplay.InterlacedTest, bCheckMask, sSetMask);
            writeLogFile ( txtbuffer );
            }
            #endif // DISP_DEBUG
            if ( PSXDisplay.InterlacedTest )
            {
                if ( PreviousPSXDisplay.InterlacedNew )
                {
                    PreviousPSXDisplay.InterlacedNew = FALSE;
                    bNeedInterlaceUpdate = TRUE;
                    xrUploadAreaIL.x0 = PSXDisplay.DisplayPosition.x;
                    xrUploadAreaIL.y0 = PSXDisplay.DisplayPosition.y;
                    xrUploadAreaIL.x1 = PSXDisplay.DisplayPosition.x + PSXDisplay.DisplayModeNew.x;
                    xrUploadAreaIL.y1 = PSXDisplay.DisplayPosition.y + PSXDisplay.DisplayModeNew.y;
                    if ( xrUploadAreaIL.x1 > 1023 ) xrUploadAreaIL.x1 = 1023;
                    if ( xrUploadAreaIL.y1 > 511 )  xrUploadAreaIL.y1 = 511;
                }

                if ( bNeedInterlaceUpdate == FALSE )
                {
                    xrUploadAreaIL = xrUploadArea;
                    bNeedInterlaceUpdate = TRUE;
                }
                else
                {
                    xrUploadAreaIL.x0 = min ( xrUploadAreaIL.x0, xrUploadArea.x0 );
                    xrUploadAreaIL.x1 = max ( xrUploadAreaIL.x1, xrUploadArea.x1 );
                    xrUploadAreaIL.y0 = min ( xrUploadAreaIL.y0, xrUploadArea.y0 );
                    xrUploadAreaIL.y1 = max ( xrUploadAreaIL.y1, xrUploadArea.y1 );
                }
                #if defined(DISP_DEBUG)
                if (logFileEnabled()) {
                sprintf ( txtbuffer, "CheckWriteUpdate3 %d %d %d %d\r\n", xrUploadAreaIL.x0, xrUploadAreaIL.x1, xrUploadAreaIL.y0, xrUploadAreaIL.y1 );
                writeLogFile ( txtbuffer );
                }
                #endif // DISP_DEBUG
                return;
            }

            if ( !bNeedUploadAfter )
            {
                bNeedUploadAfter = TRUE;
                xrUploadArea.x0 = VRAMWrite.x;
                xrUploadArea.x1 = VRAMWrite.x + VRAMWrite.Width;
                xrUploadArea.y0 = VRAMWrite.y;
                xrUploadArea.y1 = VRAMWrite.y + VRAMWrite.Height;
            }
            else
            {
                xrUploadArea.x0 = min ( xrUploadArea.x0, VRAMWrite.x );
                xrUploadArea.x1 = max ( xrUploadArea.x1, VRAMWrite.x + VRAMWrite.Width );
                xrUploadArea.y0 = min ( xrUploadArea.y0, VRAMWrite.y );
                xrUploadArea.y1 = max ( xrUploadArea.y1, VRAMWrite.y + VRAMWrite.Height );
            }
            #if defined(DISP_DEBUG)
            if (logFileEnabled()) {
            sprintf(txtbuffer, "CheckWriteUpdate4 %d %d %d %d %d %d %d %d\r\n", xrUploadArea.x0, xrUploadArea.x1, xrUploadArea.y0, xrUploadArea.y1,
                           VRAMWrite.x, VRAMWrite.Width, VRAMWrite.y, VRAMWrite.Height);
            writeLogFile ( txtbuffer );
            }
            #endif // DISP_DEBUG

//            if ( dwActFixes & 0x8000 )
//            {
//                if ( ( xrUploadArea.x1 - xrUploadArea.x0 ) >= ( PSXDisplay.DisplayMode.x - 32 ) &&
//                        ( xrUploadArea.y1 - xrUploadArea.y0 ) >= ( PSXDisplay.DisplayMode.y - 32 ) )
//                {
//                    UploadScreen ( -1 );
//                    updateFrontDisplayGl();
//                }
//            }
        }
    }

    skipPreviousDisplayCheckOnce = FALSE;

//    if (uploaded == 0 &&
//        ((VRAMWrite.y + VRAMWrite.Height) <= screenY1)
//        && (VRAMWrite.y >= screenY)
//        && ((VRAMWrite.x + VRAMWrite.Width) <= screenX1)
//        && (VRAMWrite.x >= screenX))
//    {
//        // need upload screen ?
//        needUploadScreen = TRUE;
//        uploadedScreen = FALSE;
//        #if defined(DISP_DEBUG)
//        sprintf ( txtbuffer, "needUploadScreen\r\n" );
//        writeLogFile ( txtbuffer );
//        #endif // DISP_DEBUG
//    }
}

////////////////////////////////////////////////////////////////////////
// cmd: vram -> psx mem
////////////////////////////////////////////////////////////////////////

static void primStoreImage ( unsigned char * baseAddr )
{
    unsigned short *sgpuData = ( ( unsigned short * ) baseAddr );

    VRAMRead.x      = GETLEs16 ( &sgpuData[2] ) & 0x03ff;
    VRAMRead.y      = GETLEs16 ( &sgpuData[3] ) &iGPUHeightMask;
    VRAMRead.Width  = GETLEs16 ( &sgpuData[4] );
    VRAMRead.Height = GETLEs16 ( &sgpuData[5] );

    //#if defined(DISP_DEBUG)
    //sprintf ( txtbuffer, "primStoreImage %d %d %d %d\r\n", VRAMRead.x, VRAMRead.y, VRAMRead.Width, VRAMRead.Height );
    //writeLogFile(txtbuffer);
    //#endif // DISP_DEBUG

    VRAMRead.ImagePtr = psxVuw + ( VRAMRead.y << 10 ) + VRAMRead.x;
    VRAMRead.RowsRemaining = VRAMRead.Width;
    VRAMRead.ColsRemaining = VRAMRead.Height;

    iDataReadMode = DR_VRAMTRANSFER;
    perf_prim_trace(0xC0, 0, 0, 0, VRAMRead.x, VRAMRead.y, VRAMRead.x + VRAMRead.Width, VRAMRead.y + VRAMRead.Height);   /* VRAM->CPU read */
    perf_vram_event(0xC0, VRAMRead.x, VRAMRead.y, VRAMRead.Width, VRAMRead.Height, 0, 0);

    /* the CPU reads psxVuw: put what GX drew there into it first (efbSync.inc) */
    efb_sync_from = 5;
    efb_sync(VRAMRead.x, VRAMRead.y, VRAMRead.Width, VRAMRead.Height);
    efb_sync_from = 0;

    STATUSREG |= GPUSTATUS_READYFORVRAM;
}

////////////////////////////////////////////////////////////////////////
// cmd: blkfill - NO primitive! Doesn't care about draw areas...
////////////////////////////////////////////////////////////////////////


static inline void BlkFillArea(short x0, short y0, short width, short height, unsigned short fillCol)
{
    int x, y;

    if ( width <= 0 ) return;
    if ( height <= 0 ) return;

    if ( y0 >= 512 )   return;
    if ( x0 >= 1024 )   return;

    if (y0 < 0) y0 = 0;
    if (x0 < 0) x0 = 0;

    if ( (y0 + height) > 512 ) height = 512 - y0;
    if ( (x0 + width) > 1024 ) width = 1024 - x0;

    ogx_inv_src = 3;
    InvalidateTextureArea(x0, y0, width, height);

    /* GP0 02 masks x to 16 pixels and rounds the width up to 16 (primBlkFill), so each row
     * is whole 32-byte cache lines when psxVuw is 32-byte aligned. Then dcbz claims each line
     * without reading it from memory first (the bench Wii spent 37-120 ms per 10 s in this
     * fill, hprof 2026-10-01) and eight 32-bit stores of the byte-swapped colour pair fill it:
     * the same bytes as PUTLE16 per pixel. Anything else takes the old loop. */
#ifdef __powerpc__
    if (!(((uintptr_t)(psxVuw + (y0 << 10) + x0)) & 31) && !(width & 15))
    {
        unsigned short s = (unsigned short)((fillCol >> 8) | (fillCol << 8));
        uint32_t pat = ((uint32_t)s << 16) | s;

        for (y = y0; y < y0 + height; y++)
        {
            uint32_t *w = (uint32_t *)(psxVuw + (y << 10) + x0);
            uint32_t *end = w + (width >> 1);
            for (; w < end; w += 8)
            {
                __asm__ volatile ("dcbz 0,%0" : : "r" (w) : "memory");
                if (pat)
                {
                    w[0] = pat; w[1] = pat; w[2] = pat; w[3] = pat;
                    w[4] = pat; w[5] = pat; w[6] = pat; w[7] = pat;
                }
            }
        }
        return;
    }
#endif
    // clear area
    if (fillCol == 0)
    {
        for (y = y0; y < y0 + height; y++)
        {
            memset(psxVuw + (y << 10) + x0, 0, width * 2);
        }
    }
    else
    {
        for (y = y0; y < y0 + height; y++)
        {
            unsigned short *ptr = psxVuw + (y << 10) + x0;
            for (x = 0; x < width; x++)
                PUTLE16(ptr++, fillCol);
        }
    }
}

extern int chain_fill_wait; void chain_fill_hook ( void );   /* GamecubeMain.cpp, ChainDump */

static void primBlkFill ( unsigned char * baseAddr )
{
    uint32_t *gpuData = ( ( unsigned long * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    if ( chain_fill_wait ) chain_fill_hook();

    iDrawnSomething |= 0x4;

    // https://psx-spx.consoledev.net/graphicsprocessingunitgpu/#masking-and-rounding-for-fill-command-parameters
    sprtX = GETLEs16 ( &sgpuData[2] ) & 0x3f0;
    sprtY = GETLEs16 ( &sgpuData[3] ) & iGPUHeightMask;
    sprtW = GETLEs16 ( &sgpuData[4] ) & 0x3ff;
    sprtH = GETLEs16 ( &sgpuData[5] ) & iGPUHeightMask;

    probe_offscreen(0, GETLE32 ( &gpuData[0] ));
    perf_prim_trace(0x02, 0, 0, GETLE32(&gpuData[0]), sprtX, sprtY, sprtX + sprtW, sprtY + sprtH);
    if (sprtW == 0 || sprtH == 0)
    {
        #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
        logType = 1;
        sprintf ( txtbuffer, "primBlkFill0 %d %d %d %d\r\n", sprtX, sprtY, sprtW, sprtH);
        writeLogFile(txtbuffer);
        #else
        logType = 0;
        #endif // DISP_DEBUG
        return;
    }

    sprtW = (sprtW + 0x0F) & ~0x0F;

    // x and y of start
    ly0 = ly1 = sprtY;
    ly2 = ly3 = ( sprtY + sprtH );
    lx0 = lx3 = sprtX;
    lx1 = lx2 = ( sprtX + sprtW );


    offsetBlk();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    sprintf ( txtbuffer, "DrawOffset %d %d %d %d %d %d %d %d\r\n", PSXDisplay.DrawOffset.x, PSXDisplay.DrawOffset.y, PSXDisplay.GDrawOffset.x, PSXDisplay.GDrawOffset.y,
              PreviousPSXDisplay.Range.x0, PreviousPSXDisplay.Range.y0, PSXDisplay.CumulOffset.x, PSXDisplay.CumulOffset.y);
    writeLogFile(txtbuffer);
    logType = 1;
    sprintf ( txtbuffer, "primBlkFill %d %d %d %d %08x %d %d %d %d\r\n",
             sprtX, sprtY, sprtW, sprtH, gpuData[0] & ~0xFF,
             screenX, screenY, screenX1, screenY1);
    DEBUG_print ( txtbuffer, DBG_SPU3 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

    // mmm... will clean all stuff, also if not all _should_ be cleaned...
    /* "Next screen" is the displayed buffer, which a double-buffered game draws into after
     * the next flip: its fill becomes the clear after the present. A game that does not
     * flip (displayed = drawn buffer) clears the screen it is drawing, now: Ape Escape's
     * 480i intro clears (0,0)-(640,256) and (0,256)-(640,512); the first was deferred to
     * after the present, which showed the old picture's top half for the ~60 vblanks
     * until the next one. */
    BOOL clearNext = IsCompleteInsideNextScreen(sprtX, sprtY, sprtW, sprtH) &&
                     (PSXDisplay.DisplayPosition.x != PreviousPSXDisplay.DisplayPosition.x ||
                      PSXDisplay.DisplayPosition.y != PreviousPSXDisplay.DisplayPosition.y);
    /* A fill of the displayed buffer while the game flips is the "next screen" clear (deferred to
     * the present). It must not also be drawn now: the EFB holds the picture being drawn for the
     * next present, and Micro Machines V3 fills the displayed buffer BEFORE its GP1 05 flip, so
     * drawing it wiped every race frame (all dark red). */
    BOOL clearCurrent = !clearNext && CLEAR_SCREEN(sprtX, sprtY, sprtX + sprtW, sprtY + sprtH);
    perf_prim_trace(0xCA, (clearNext ? 1 : 0) | (clearCurrent ? 2 : 0), 0,
                    (unsigned)(PSXDisplay.DisplayPosition.y & 0xfff) | ((unsigned)(PreviousPSXDisplay.DisplayPosition.y & 0xfff) << 12),
                    screenX, screenY, screenX1, screenY1);   /* CA = a fill's verdict: S next, T current; col = display y | previous y << 12 */

    if (clearNext)
    {
        #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
        sprintf(txtbuffer, "clear Next Screen\r\n");
        writeLogFile(txtbuffer);
        #endif // DISP_DEBUG
        lClearOnSwapColor = COLOR(GETLE32(&gpuData[0]));
        lClearOnSwap = 1;
        canClearFrameBuf = TRUE;
    }

    if (clearCurrent)
    {
        #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
        sprintf(txtbuffer, "clear Current Screen\r\n");
        writeLogFile(txtbuffer);
        #endif // DISP_DEBUG

        needUploadScreen = FALSE;
        uploadedScreen = FALSE;

        // Clear all Screen
        if ((sprtX + sprtW) >= 1023 && (sprtY + sprtH) >= 511)
        {
            unsigned char g, b, r;
            r = baseAddr[0];
            g = baseAddr[1];
            b = baseAddr[2];

            PERF_TIME(gpu_fill_gx_ticks,
                      (glClearColor2 ( r, g, b, 255 ),
                       glClear ( uiBufferBits )));
        }
        else
        {
            bDrawTextured     = FALSE;
            bDrawSmoothShaded = FALSE;
            SetRenderState ( ( unsigned int ) 0x01000000 );
            SetRenderMode ( ( unsigned int ) 0x01000000, FALSE );
            glScissor(rRatioRect.left, rRatioRect.top, rRatioRect.right, rRatioRect.bottom); /* GP0 02 ignores the drawing area */
            vertex[0].c.lcol = gpuData[0] | 0xFF;
            SETCOL ( vertex[0] );
            glSetMaskMode ( OGX_MASK_FILL );   /* bit 15 = 0, no mask check (gc_gl.c) */
            PERF_TIME(gpu_fill_gx_ticks, glPRIMdrawQuad ( &vertex[0] ));
            glSetMaskMode ( OGX_MASK_DRAW );
            bSetClip = TRUE; bDisplayNotSet = TRUE;                  /* next primitive re-applies the clip */
        }
        gl_z = 0.0f;
    }
    else if (!clearNext)
    {
        #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
        sprintf(txtbuffer, "clear Part Screen\r\n");
        writeLogFile(txtbuffer);
        #endif // DISP_DEBUG

        CheckFullScreenUpload();
        //CheckClearUploadArea(lx0, ly0, lx1, ly2);

        // Clear part of screen
        bDrawTextured     = FALSE;
        bDrawSmoothShaded = FALSE;
        SetRenderState ( ( unsigned int ) 0x01000000 );
        SetRenderMode ( ( unsigned int ) 0x01000000, FALSE );
        glScissor(rRatioRect.left, rRatioRect.top, rRatioRect.right, rRatioRect.bottom); /* GP0 02 ignores the drawing area */
        vertex[0].c.lcol = gpuData[0] | 0xFF;
        SETCOL ( vertex[0] );
        glSetMaskMode ( OGX_MASK_FILL );   /* bit 15 = 0, no mask check (gc_gl.c) */
        PERF_TIME(gpu_fill_gx_ticks, glPRIMdrawQuad ( &vertex[0] ));
        glSetMaskMode ( OGX_MASK_DRAW );
        bSetClip = TRUE; bDisplayNotSet = TRUE;                  /* next primitive re-applies the clip */
    }

    /* psxVuw gets the fill too, the next screen's included (it used to be skipped there:
     * that screen's pixels then stayed as the last frame left them in psxVuw) */
    {
        // use software blkFill
        unsigned short fillCol = BGR24to16(GETLE32(&gpuData[0]));
        PERF_TIME(gpu_fill_sw_ticks, BlkFillArea(sprtX, sprtY, sprtW, sprtH, fillCol));
        PERF_TIME(gpu_fill_mark_ticks, efb_cpu_write(sprtX, sprtY, sprtW, sprtH));
    }

}

////////////////////////////////////////////////////////////////////////
// cmd: move image vram -> vram
////////////////////////////////////////////////////////////////////////

static void MoveImageWrapped ( short imageX0, short imageY0,
                        short imageX1, short imageY1,
                        short imageSX, short imageSY )
{
    int i, j, imageXE, imageYE;

    for ( j = 0; j < imageSY; j++ )
        for ( i = 0; i < imageSX; i++ )
            psxVuw [ ( 1024 * ( ( imageY1 + j ) &iGPUHeightMask ) ) + ( ( imageX1 + i ) & 0x3ff )] =
                psxVuw[ ( 1024 * ( ( imageY0 + j ) &iGPUHeightMask ) ) + ( ( imageX0 + i ) & 0x3ff )];

    if ( !PSXDisplay.RGB24 )
    {
        imageXE = imageX1 + imageSX;
        imageYE = imageY1 + imageSY;

        if ( imageYE > iGPUHeight && imageXE > 1024 )
        {
            ogx_inv_src = 2;
            InvalidateTextureArea ( 0, 0,
                                    ( imageXE & 0x3ff ),
                                    ( imageYE & iGPUHeightMask ) );
        }

        if ( imageXE > 1024 )
        {
            ogx_inv_src = 2;
            InvalidateTextureArea ( 0, imageY1,
                                    ( imageXE & 0x3ff ),
                                    ( ( imageYE > iGPUHeight ) ? iGPUHeight : imageYE ) - imageY1 );
        }

        if ( imageYE > iGPUHeight )
        {
            ogx_inv_src = 2;
            InvalidateTextureArea ( imageX1, 0,
                                    ( ( imageXE > 1024 ) ? 1024 : imageXE ) - imageX1,
                                    ( imageYE & iGPUHeightMask ) );
        }

        ogx_inv_src = 2;
        InvalidateTextureArea ( imageX1, imageY1,
                                ( ( imageXE > 1024 ) ? 1024 : imageXE ) - imageX1,
                                ( ( imageYE > iGPUHeight ) ? iGPUHeight : imageYE ) - imageY1 );
    }
}

////////////////////////////////////////////////////////////////////////

static void primMoveImage ( unsigned char * baseAddr )
{
    short *sgpuData = ( ( short * ) baseAddr );
    short imageY0, imageX0, imageY1, imageX1, imageSX, imageSY, i, j;

    long setMask32 = GETLEs32(&lSetMask);
    short setMask16 = GETLEs16(&sSetMask);

    imageX0 = GETLEs16 ( &sgpuData[2] ) & 0x03ff;
    imageY0 = GETLEs16 ( &sgpuData[3] ) &iGPUHeightMask;
    imageX1 = GETLEs16 ( &sgpuData[4] ) & 0x03ff;
    imageY1 = GETLEs16 ( &sgpuData[5] ) &iGPUHeightMask;
    imageSX = GETLEs16 ( &sgpuData[6] );
    imageSY = GETLEs16 ( &sgpuData[7] );

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    logType = 1;
    sprintf ( txtbuffer, "primMoveImage %d %d %d %d %d %d %d %d\r\n", bCheckMask, sSetMask, imageX0, imageY0, imageX1, imageY1, imageSX, imageSY);
    writeLogFile ( txtbuffer );
    sprintf ( txtbuffer, "DisplayInfo %d %d %d %d %d %d %d %d\r\n",
             PreviousPSXDisplay.DisplayPosition.x, PreviousPSXDisplay.DisplayPosition.y, PreviousPSXDisplay.DisplayEnd.x, PreviousPSXDisplay.DisplayEnd.y,
             PSXDisplay.DisplayPosition.x,         PSXDisplay.DisplayPosition.y,         PSXDisplay.DisplayEnd.x,         PSXDisplay.DisplayEnd.y);
    writeLogFile ( txtbuffer );
    sprintf ( txtbuffer, "screenInfo %d %d %d %d\r\n", screenX, screenY, screenWidth, screenHeight);
    writeLogFile ( txtbuffer );
    #else
    logType = 0;
    #endif // DISP_DEBUG

    if (imageSX == 2 && imageSY == 1)
    {
        iDrawnSomething &= ~0x8;
    }

    if ( ( imageX0 == imageX1 ) && ( imageY0 == imageY1 ) ) return;
    if ( imageSX <= 0 ) return;
    if ( imageSY <= 0 ) return;
    /* trace: rect = destination, col = source x << 12 | y */
    perf_prim_trace(0x80, 0, 0, ((unsigned)imageX0 << 12) | (unsigned)imageY0,
                    imageX1, imageY1, imageX1 + imageSX, imageY1 + imageSY);
    perf_vram_event(0x80, imageX1, imageY1, imageSX, imageSY, imageX0, imageY0);

    /* the move reads psxVuw: put what GX drew in the source there first (efbSync.inc).
     * A tile the CPU wrote last (an animation frame uploaded by the game) is left as it
     * is: that is what the old DC2-only rule was protecting. */
    /* a source the sync could not fill (GX drew it, no snapshot holds it) leaves stale
     * pixels in psxVuw: the copy is then not the CPU's own, and its upload must not paint
     * that stale black opaque (bUploadOpaque below) */
    unsigned move_misses = efb_misses;
    efb_sync_from = 6;
    efb_sync(imageX0, imageY0, imageSX, imageSY);
    efb_sync_from = 0;
    int move_src_ok = efb_misses == move_misses;


    if ( ( imageY0 + imageSY ) > iGPUHeight ||
            ( imageX0 + imageSX ) > 1024       ||
            ( imageY1 + imageSY ) > iGPUHeight ||
            ( imageX1 + imageSX ) > 1024 )
    {
        MoveImageWrapped ( imageX0, imageY0, imageX1, imageY1, imageSX, imageSY );
        if ( ( imageY0 + imageSY ) > iGPUHeight ) imageSY = iGPUHeight - imageY0;
        if ( ( imageX0 + imageSX ) > 1024 )       imageSX = 1024 - imageX0;
        if ( ( imageY1 + imageSY ) > iGPUHeight ) imageSY = iGPUHeight - imageY1;
        if ( ( imageX1 + imageSX ) > 1024 )       imageSX = 1024 - imageX1;
    }
    else if ( bCheckMask )   /* E6.1: no write over a pixel whose bit 15 is set */
    {
        efb_sync ( imageX1, imageY1, imageSX, imageSY );   /* GX's bits there first */
        for ( j = 0; j < imageSY; j++ )
            for ( i = 0; i < imageSX; i++ )
            {
                unsigned short *d = psxVuw + 1024 * ( imageY1 + j ) + imageX1 + i;
                if ( !( GETLE16 ( d ) & 0x8000 ) )
                    *d = psxVuw[1024 * ( imageY0 + j ) + imageX0 + i] | setMask16;
            }
    }
    else if ( (imageSX | imageX0 | imageX1) & 1 ) // not dword aligned? slower func
    {
        unsigned short *SRCPtr, *DSTPtr;
        unsigned short LineOffset;

        SRCPtr = psxVuw + ( 1024 * imageY0 ) + imageX0;
        DSTPtr = psxVuw + ( 1024 * imageY1 ) + imageX1;

        LineOffset = 1024 - imageSX;

        for ( j = 0; j < imageSY; j++ )
        {
            for ( i = 0; i < imageSX; i++ ) *DSTPtr++ = (*SRCPtr++) | setMask16;
            SRCPtr += LineOffset;
            DSTPtr += LineOffset;
        }
    }
    else
    {
        unsigned int *SRCPtr, *DSTPtr;
        unsigned short LineOffset;
        int dx = imageSX >> 1;

        SRCPtr = ( unsigned int * ) ( psxVuw + ( 1024 * imageY0 ) + imageX0 );
        DSTPtr = ( unsigned int * ) ( psxVuw + ( 1024 * imageY1 ) + imageX1 );

        LineOffset = 512 - dx;

        for ( j = 0; j < imageSY; j++ )
        {
            for ( i = 0; i < dx; i++ ) *DSTPtr++ = (*SRCPtr++) | setMask32;
            SRCPtr += LineOffset;
            DSTPtr += LineOffset;
        }
    }

    efb_cpu_write(imageX1, imageY1, imageSX, imageSY);


    if ( !PSXDisplay.RGB24 )
    {
        ogx_inv_src = 2;
        InvalidateTextureArea ( imageX1, imageY1, imageSX, imageSY );

        int uploaded = 0;
        if ( CheckAgainstScreen ( imageX1, imageY1, imageSX, imageSY ) )
        {
//            if ((screenX == PreviousPSXDisplay.DisplayPosition.x && screenY == PreviousPSXDisplay.DisplayPosition.y
//             && screenX1 == PreviousPSXDisplay.DisplayEnd.x && screenY1 == PreviousPSXDisplay.DisplayEnd.y)
//            || (screenX == PSXDisplay.DisplayPosition.x && screenY == PSXDisplay.DisplayPosition.y
//                && screenX1 == PSXDisplay.DisplayEnd.x && screenY1 == PSXDisplay.DisplayEnd.y))
            {
                bUploadOpaque = move_src_ok;
                uploaded = UploadScreen ( FALSE );
                bUploadOpaque = 0;
                if (uploaded && UploadWentToDisplay())
                    needFlipEGL = TRUE;

                //bNeedUploadTest = TRUE;
            }

//            if ( imageX1 >= PreviousPSXDisplay.DisplayPosition.x &&
//                    imageX1 < PreviousPSXDisplay.DisplayEnd.x &&
//                    imageY1 >= PreviousPSXDisplay.DisplayPosition.y &&
//                    imageY1 < PreviousPSXDisplay.DisplayEnd.y )
//            {
//                imageX1 += imageSX;
//                imageY1 += imageSY;
//
//                if ( imageX1 >= PreviousPSXDisplay.DisplayPosition.x &&
//                        imageX1 <= PreviousPSXDisplay.DisplayEnd.x &&
//                        imageY1 >= PreviousPSXDisplay.DisplayPosition.y &&
//                        imageY1 <= PreviousPSXDisplay.DisplayEnd.y )
//                {
//                    if ( ! (
//                                imageX0 >= PSXDisplay.DisplayPosition.x &&
//                                imageX0 < PSXDisplay.DisplayEnd.x &&
//                                imageY0 >= PSXDisplay.DisplayPosition.y &&
//                                imageY0 < PSXDisplay.DisplayEnd.y
//                            ) )
//                    {
//                        if ( bRenderFrontBuffer )
//                        {
//                            updateFrontDisplayGl();
//                        }
//
//                        UploadScreen ( FALSE );
//                    }
//                    else bFakeFrontBuffer = TRUE;
//                }
//            }
//
//            bNeedUploadTest = TRUE;
        }

        if (uploaded == 0 &&
            ((imageY1 + imageSY) <= screenY1)
            && (imageY1 >= screenY)
            && ((imageX1 + imageSX) <= screenX1)
            && (imageX1 >= screenX))
        {
            xrUploadArea.x0 = imageX1;
            xrUploadArea.y0 = imageY1;
            xrUploadArea.x1 = imageX1 + imageSX;
            xrUploadArea.y1 = imageY1 + imageSY;
            bUploadOpaque = move_src_ok;
            uploaded = UploadScreen ( FALSE );
            bUploadOpaque = 0;
            if (uploaded && UploadWentToDisplay())
            {
                needFlipEGL = TRUE;
            }

            #if defined(DISP_DEBUG)
            if (logFileEnabled()) {
            sprintf ( txtbuffer, "MoveImage UploadedScreen\r\n" );
            writeLogFile ( txtbuffer );
            }
            #endif // DISP_DEBUG
        }
//        else if ( iOffscreenDrawing )
//        {
//            if ( CheckAgainstFrontScreen ( imageX1, imageY1, imageSX, imageSY ) )
//            {
//                if ( !PSXDisplay.InterlacedTest &&
////          !bFullVRam &&
//                        ( (
//                              imageX0 >= PreviousPSXDisplay.DisplayPosition.x &&
//                              imageX0 < PreviousPSXDisplay.DisplayEnd.x &&
//                              imageY0 >= PreviousPSXDisplay.DisplayPosition.y &&
//                              imageY0 < PreviousPSXDisplay.DisplayEnd.y
//                          ) ||
//                          (
//                              imageX0 >= PSXDisplay.DisplayPosition.x &&
//                              imageX0 < PSXDisplay.DisplayEnd.x &&
//                              imageY0 >= PSXDisplay.DisplayPosition.y &&
//                              imageY0 < PSXDisplay.DisplayEnd.y
//                          ) ) )
//                    return;
//
//                bNeedUploadTest = TRUE;
//
//                if ( !bNeedUploadAfter )
//                {
//                    bNeedUploadAfter = TRUE;
//                    xrUploadArea.x0 = imageX0;
//                    xrUploadArea.x1 = imageX0 + imageSX;
//                    xrUploadArea.y0 = imageY0;
//                    xrUploadArea.y1 = imageY0 + imageSY;
//                }
//                else
//                {
//                    xrUploadArea.x0 = min ( xrUploadArea.x0, imageX0 );
//                    xrUploadArea.x1 = max ( xrUploadArea.x1, imageX0 + imageSX );
//                    xrUploadArea.y0 = min ( xrUploadArea.y0, imageY0 );
//                    xrUploadArea.y1 = max ( xrUploadArea.y1, imageY0 + imageSY );
//                }
//            }
//        }
    }
    else
    {
        iDrawnSomething |= 0x8;
        if (imageSX == screenWidth || imageSY == screenHeight)
        {
            RGB24Uploaded = TRUE;
        }
    }
}


////////////////////////////////////////////////////////////////////////
// cmd: draw free-size Tile
////////////////////////////////////////////////////////////////////////

static inline BOOL ShouldDoSoftTitleFill(short x0, short y0, short w, short h)
{
    if (PSXDisplay.RGB24)
        return FALSE;

    if (w <= 0 || h <= 0)
        return FALSE;

    if (DrawSemiTrans || bCheckMask)
        return FALSE;

    if ((w == 1 && h == 1) || (w == 8 && h == 8))
        return FALSE;

    //if (w < 48 || h < 12)
    //    return FALSE;

    if (x0 >= PSXDisplay.DrawArea.x1 || y0 >= PSXDisplay.DrawArea.y1)
        return FALSE;
    if ((x0 + w) <= PSXDisplay.DrawArea.x0 || (y0 + h) <= PSXDisplay.DrawArea.y0)
        return FALSE;

    return TRUE;
}

static inline void TitleFillArea(short x0, short y0, short width, short height, unsigned short colInfo)
{
    // special fix for pinball game... emu protection???
    if (width == 1 && height == 1 && x0 == 1020 && y0 == 511)
    {
        static int iCheat = 0;
        colInfo += iCheat;
        iCheat ^= 1;
    }

    int x1 = x0 + width;
    int y1 = y0 + height;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 1024) x1 = 1024;
    if (y1 > 512)  y1 = 512;

    // PS1 drawing area
    if (x0 < PSXDisplay.DrawArea.x0) x0 = PSXDisplay.DrawArea.x0;
    if (y0 < PSXDisplay.DrawArea.y0) y0 = PSXDisplay.DrawArea.y0;
    if (x1 > PSXDisplay.DrawArea.x1) x1 = PSXDisplay.DrawArea.x1;
    if (y1 > PSXDisplay.DrawArea.y1) y1 = PSXDisplay.DrawArea.y1;

    width  = x1 - x0;
    height = y1 - y0;

    if (width <= 0 || height <= 0)
        return;

    if (!bCheckMask && !DrawSemiTrans)
    {
        unsigned short colTmp = SWAP16_C(colInfo) | GETLEs16(&sSetMask);   /* E6.0: bit 15 */
        ogx_inv_src = 3;
        InvalidateTextureArea(x0, y0, width, height);

        for (int yy = y0; yy < y1; yy++)
        {
            unsigned short *ptr = psxVuw + (yy << 10) + x0;
            for (int xx = 0; xx < width; xx++)
                *ptr++ = colTmp;
        }
    }
    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    else
    {
        sprintf ( txtbuffer, "bCheckMask or DrawSemiTrans %d %d\r\n", bCheckMask, DrawSemiTrans);
        writeLogFile(txtbuffer);
    }
    #endif // DISP_DEBUG
}

static void primTileS ( unsigned char * baseAddr )
{
    unsigned int *gpuData = ( ( unsigned int* ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    sprtX = GETLEs16 ( &sgpuData[2] );
    sprtY = GETLEs16 ( &sgpuData[3] );
    sprtW = GETLEs16 ( &sgpuData[4] ) & 0x3ff;
    sprtH = GETLEs16 ( &sgpuData[5] ) & iGPUHeightMask;

    /* The GPU reads a vertex as 11-bit signed (-1024..1023) and clips what lies outside
     * the drawing area. This used to pin x <= -1024 to 0 and y <= -512 to 0; the GTE
     * saturates an off-screen star to exactly -1024, so Crash 3's off-screen stars were
     * drawn on the left and top edges of the screen (Docs/GPU_REVIEW_BRIEF.md, bug 1). */
    sprtX = (short)((int)((unsigned)sprtX << 21) >> 21);
    sprtY = (short)((int)((unsigned)sprtY << 21) >> 21);

    sprtW = (sprtW == 0 ? screenWidth : sprtW);
    sprtW = (sprtW == 1023 ? 1024 : sprtW);
    sprtH = (sprtH == 0 ? screenHeight : sprtH);
    sprtH = (sprtH == 511 ? 512 : sprtH);

// x and y of start

    lx0 = sprtX;
    ly0 = sprtY;

    offsetST();


    if (CLEAR_SCREEN(sprtX, sprtY, sprtX + sprtW, sprtY + sprtH))
    {
        needUploadScreen = FALSE;
        uploadedScreen = FALSE;
    }
    else
    {
        CheckFullScreenUpload();
    }

    bDrawTextured = FALSE;
    bDrawSmoothShaded = FALSE;

    SetRenderState ( GETLE32 ( &gpuData[0] ) );

//        if ( IsPrimCompleteInsideNextScreen ( lx0, ly0, lx2, ly2 ) ||
//            ( ly0 == -6 && ly2 == 10 ) )                     // OH MY GOD... I DIDN'T WANT TO DO IT... BUT I'VE FOUND NO OTHER WAY... HACK FOR GRADIUS SHOOTER :(
//        {
//            lClearOnSwapColor = COLOR ( gpuData[0] );
//            lClearOnSwap = 1;
//        }

    offsetPSX4();
    if (ShouldDoSoftTitleFill(lx0, ly0, sprtW, sprtH))
    {
        TitleFillArea(lx0, ly0, sprtW, sprtH, BGR24to16(GETLE32(&gpuData[0])));
    }

//        if ( bDrawOffscreen4() )
//        {
//            if ( ! ( iTileCheat && sprtH == 32 && gpuData[0] == SWAP32_C(0x60ffffff) ) ) // special cheat for certain ZiNc games
//            {
//                InvalidateTextureAreaEx();
//                FillSoftwareAreaTrans ( lx0, ly0, lx2, ly2, BGR24to16 ( GETLE32 ( &gpuData[0] ) ));
//            }
//            #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
//            else
//            {
//                sprintf ( txtbuffer, "primTileS Not FillSoftwareAreaTrans\r\n");
//                writeLogFile(txtbuffer);
//            }
//            #endif // DISP_DEBUG
//        }
//        #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
//        else
//        {
//            sprintf ( txtbuffer, "primTileS Not bDrawOffscreen4\r\n");
//            writeLogFile(txtbuffer);
//        }
//        #endif // DISP_DEBUG

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    logType = 1;
    #else
    logType = 0;
    #endif // DISP_DEBUG
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4NT();

    if ( bIgnoreNextTile )
    {
        bIgnoreNextTile = FALSE;
        return;
    }

    vertex[0].c.lcol = gpuData[0] | 0xFF;
    //vertex[0].c.col.a = 0xFF;
    SETCOL ( vertex[0] );

    // is clear screen?
//    clearLargeRange = 0;
//    if (DrawSemiTrans && (sprtX == 0 || sprtY == 0) && sprtW > 200 && sprtH > 200)
//    {
//        clearLargeRange = 1;
//        largeRangeX1 = sprtX;
//        largeRangeX2 = sprtX + sprtW;
//        largeRangeY1 = sprtY;
//        largeRangeY2 = sprtY + sprtH;
//    }

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    sprintf ( txtbuffer, "DrawOffset %d %d %d %d %d %d %d %d\r\n", PSXDisplay.DrawOffset.x, PSXDisplay.DrawOffset.y, PSXDisplay.GDrawOffset.x, PSXDisplay.GDrawOffset.y,
              PreviousPSXDisplay.Range.x0, PreviousPSXDisplay.Range.y0, PSXDisplay.CumulOffset.x, PSXDisplay.CumulOffset.y);
    writeLogFile(txtbuffer);
    sprintf ( txtbuffer, "primTileS %d %d %d %d %08x %d %d %d %d\r\n",
             sprtX, sprtY, sprtW, sprtH, vertex[0].c.lcol,
             screenX, screenY, screenX1, screenY1 );
    DEBUG_print ( txtbuffer, DBG_SPU3 );
    writeLogFile(txtbuffer);
    #endif // DISP_DEBUG

    glPRIMdrawQuad ( &vertex[0] );

    iDrawnSomething |= 0x10;                  // a tile: a fade or a flash can be tiles only
}

////////////////////////////////////////////////////////////////////////
// cmd: draw 1 dot Tile (point)
////////////////////////////////////////////////////////////////////////

static void primTile1 ( unsigned char * baseAddr )
{
    CheckFullScreenUpload();

    unsigned int *gpuData = ( ( unsigned int* ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    sprtX = GETLEs16 ( &sgpuData[2] );
    sprtY = GETLEs16 ( &sgpuData[3] );
    /* 11-bit signed, as the GPU reads it (see primTileS) */
    sprtX = (short)((int)((unsigned)sprtX << 21) >> 21);
    sprtY = (short)((int)((unsigned)sprtY << 21) >> 21);
    sprtW = 1;
    sprtH = 1;

    lx0 = sprtX;
    ly0 = sprtY;

    offsetST();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    logType = 1;
    sprintf ( txtbuffer, "primTile1 %d %d 1 1\r\n", lx0 + PSXDisplay.CumulOffset.x, ly0 + PSXDisplay.CumulOffset.y);
    DEBUG_print ( txtbuffer, DBG_SPU3 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

    bDrawTextured = FALSE;
    bDrawSmoothShaded = FALSE;

    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    offsetPSX4();

//        if ( bDrawOffscreen4() )
//        {
//            InvalidateTextureAreaEx();
//            FillSoftwareAreaTrans ( lx0, ly0, lx2, ly2, BGR24to16 ( GETLE32 ( &gpuData[0] ) ));
//        }
//        #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
//        else
//        {
//            sprintf ( txtbuffer, "primTile1 Not bDrawOffscreen4\r\n");
//            writeLogFile(txtbuffer);
//        }
//        #endif // DISP_DEBUG

    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4NT();

    vertex[0].c.lcol = gpuData[0] | 0xFF;
    //vertex[0].c.col.a = 0xFF;
    SETCOL ( vertex[0] );

    /* Drop only a dot that lies wholly beyond the picture, judged in SCREEN
     * coordinates -- the ones offsetST() put in vertex[] (raw + DrawOffset -
     * GDrawOffset + Range). At this point lx0/ly0 have had offsetPSX4() add the
     * draw offset a second time (they are VRAM coordinates now), and CumulOffset
     * already contains it, so the old test lx0 + CumulOffset counted the draw
     * offset twice. With a back buffer at VRAM x=512 and a draw offset of 512,
     * that sum crossed 640 for every dot right of screen x~300, on alternate
     * presents only: Crash 3's title starfield (297 GP0 68 one-pixel rectangles)
     * blinked across the right 70% of the screen under OpenGX and was steady
     * under both soft renderers, which have no such test. Measured with
     * scripts/dot_flicker.py over 16 presents: right-third stars lost between
     * consecutive presents 88 of 88 before, New Soft 0 of 176. */
    if (vertex[0].x > 640 || vertex[0].y > 480 || vertex[0].x < -640 || vertex[0].y < -480)
    {
        return;
    }
    glPRIMdrawQuad ( &vertex[0] );

    iDrawnSomething |= 0x10;                  // a tile: a fade or a flash can be tiles only
}

////////////////////////////////////////////////////////////////////////
// cmd: draw 8 dot Tile (small rect)
////////////////////////////////////////////////////////////////////////

static void primTile8 ( unsigned char * baseAddr )
{
    CheckFullScreenUpload();

#if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    logType = 1;
    sprintf ( txtbuffer, "primTile8 0\r\n" );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
#else
    logType = 0;
#endif // DISP_DEBUG
    unsigned int *gpuData = ( ( unsigned int* ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    sprtX = GETLEs16 ( &sgpuData[2] );
    sprtY = GETLEs16 ( &sgpuData[3] );
    /* 11-bit signed, as the GPU reads it (see primTileS) */
    sprtX = (short)((int)((unsigned)sprtX << 21) >> 21);
    sprtY = (short)((int)((unsigned)sprtY << 21) >> 21);
    sprtW = 8;
    sprtH = 8;

    lx0 = sprtX;
    ly0 = sprtY;

    offsetST();

    bDrawTextured = FALSE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    offsetPSX4();

//        if ( bDrawOffscreen4() )
//        {
//            InvalidateTextureAreaEx();
//            FillSoftwareAreaTrans ( lx0, ly0, lx2, ly2, BGR24to16 ( GETLE32 ( &gpuData[0] ) ));
//        }
//        #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
//        else
//        {
//            sprintf ( txtbuffer, "primTile8 Not bDrawOffscreen4\r\n");
//            writeLogFile(txtbuffer);
//        }
//        #endif // DISP_DEBUG

    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4NT();

    vertex[0].c.lcol = gpuData[0] | 0xFF;
    //vertex[0].c.col.a = 0xFF;
    SETCOL ( vertex[0] );

    glPRIMdrawQuad ( &vertex[0] );

    iDrawnSomething |= 0x10;                  // a tile: a fade or a flash can be tiles only
}

////////////////////////////////////////////////////////////////////////
// cmd: draw 16 dot Tile (medium rect)
////////////////////////////////////////////////////////////////////////

static void primTile16 ( unsigned char * baseAddr )
{
    CheckFullScreenUpload();

#if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    logType = 1;
    sprintf ( txtbuffer, "primTile16 0\r\n" );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
#else
    logType = 0;
#endif // DISP_DEBUG
    unsigned int *gpuData = ( ( unsigned int* ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    sprtX = GETLEs16 ( &sgpuData[2] );
    sprtY = GETLEs16 ( &sgpuData[3] );
    /* 11-bit signed, as the GPU reads it (see primTileS) */
    sprtX = (short)((int)((unsigned)sprtX << 21) >> 21);
    sprtY = (short)((int)((unsigned)sprtY << 21) >> 21);
    sprtW = 16;
    sprtH = 16;
// x and y of start
    lx0 = sprtX;
    ly0 = sprtY;

    offsetST();

    bDrawTextured = FALSE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    offsetPSX4();

//        if ( bDrawOffscreen4() )
//        {
//            InvalidateTextureAreaEx();
//            FillSoftwareAreaTrans ( lx0, ly0, lx2, ly2, BGR24to16 ( GETLE32 ( &gpuData[0] ) ));
//        }
//        #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
//        else
//        {
//            sprintf ( txtbuffer, "primTile16 Not bDrawOffscreen4\r\n");
//            writeLogFile(txtbuffer);
//        }
//        #endif // DISP_DEBUG

    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4NT();

    vertex[0].c.lcol = gpuData[0] | 0xFF;
    //vertex[0].c.col.a = 0xFF;
    SETCOL ( vertex[0] );

    glPRIMdrawQuad ( &vertex[0] );

    iDrawnSomething |= 0x10;                  // a tile: a fade or a flash can be tiles only
}

////////////////////////////////////////////////////////////////////////

#define   POFF 0.375f


////////////////////////////////////////////////////////////////////////
// cmd: small sprite (textured rect)
////////////////////////////////////////////////////////////////////////

static void primSprt8 ( unsigned char * baseAddr )
{
    CheckFullScreenUpload();

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );
    short s;

    iSpriteTex = 1;

    sprtX = GETLEs16 ( &sgpuData[2] );
    sprtY = GETLEs16 ( &sgpuData[3] );
    sprtW = 8;
    sprtH = 8;

    lx0 = sprtX;
    ly0 = sprtY;

    offsetST();

// do texture stuff
    gl_ux[0] = gl_ux[3] = baseAddr[8]; //gpuData[2]&0xff;

    if ( usMirror & 0x1000 )
    {
        s = gl_ux[0];
        s -= sprtW - 1;
        if ( s < 0 )
        {
            s = 0;
        }
        gl_ux[0] = gl_ux[3] = s;
    }

    sSprite_ux2 = s = gl_ux[0] + sprtW;
    if ( s )     s--;
    if ( s > 255 ) s = 255;
    gl_ux[1] = gl_ux[2] = s;
// Y coords
    gl_vy[0] = gl_vy[1] = baseAddr[9]; //(gpuData[2]>>8)&0xff;

    if ( usMirror & 0x2000 )
    {
        s = gl_vy[0];
        s -= sprtH - 1;
        if ( s < 0 )
        {
            s = 0;
        }
        gl_vy[0] = gl_vy[1] = s;
    }

    sSprite_vy2 = s = gl_vy[0] + sprtH;
    if ( s )     s--;
    if ( s > 255 ) s = 255;
    gl_vy[2] = gl_vy[3] = s;

    ulClutID = GETLE16 ( &sgpuData[5] );

    bDrawTextured = TRUE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    /* if(iOffscreenDrawing)
      {
       offsetPSX4();

       if(bDrawOffscreen4())
        {
         InvalidateTextureAreaEx();
         SetRenderColor(gpuData[0]);
         lx0-=PSXDisplay.DrawOffset.x;
         ly0-=PSXDisplay.DrawOffset.y;

         if(bUsingTWin) DrawSoftwareSpriteTWin(baseAddr,8,8);
         else
         if(usMirror)   DrawSoftwareSpriteMirror(baseAddr,8,8);
         else
         DrawSoftwareSprite(baseAddr,8,8,baseAddr[8],baseAddr[9]);
        }
      }
    */
    SetRenderMode ( GETLE32 ( &gpuData[0] ), TRUE );
    SetZMask4SP();

    sSprite_ux2 = gl_ux[0] + sprtW;
    sSprite_vy2 = gl_vy[0] + sprtH;

    assignTextureSprite();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    logType = 1;
    sprintf ( txtbuffer, "primSprt8 %d %d 8 8\r\n", sprtX, sprtY );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);

    sprintf ( txtbuffer, "XY (%d %d) (%d %d) (%d %d) (%d %d)\r\n",
        lx0+PSXDisplay.CumulOffset.x,ly0+PSXDisplay.CumulOffset.y,
        lx1+PSXDisplay.CumulOffset.x,ly1+PSXDisplay.CumulOffset.y,
        lx2+PSXDisplay.CumulOffset.x,ly2+PSXDisplay.CumulOffset.y,
        lx3+PSXDisplay.CumulOffset.x,ly3+PSXDisplay.CumulOffset.y);
    writeLogFile(txtbuffer);
    sprintf ( txtbuffer, "TEX (%d %d) (%d %d) (%d %d) (%d %d)\r\n",
            gl_ux[0],gl_vy[0],sSprite_ux2,gl_vy[0],sSprite_ux2,sSprite_vy2,gl_ux[0],sSprite_vy2);
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

//    if ( iFilterType > 4 )
//        DrawMultiFilterSprite();
//    else
        glPRIMdrawTexturedQuad ( &vertex[0], 1 );

    iSpriteTex = 0;
    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: medium sprite (textured rect)
////////////////////////////////////////////////////////////////////////

static void primSprt16 ( unsigned char * baseAddr )
{
    CheckFullScreenUpload();

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );
    short s;

    iSpriteTex = 1;

    sprtX = GETLEs16 ( &sgpuData[2] );
    sprtY = GETLEs16 ( &sgpuData[3] );
    sprtW = 16;
    sprtH = 16;

    lx0 = sprtX;
    ly0 = sprtY;

    offsetST();

// do texture stuff
    gl_ux[0] = gl_ux[3] = baseAddr[8]; //gpuData[2]&0xff;

    if ( usMirror & 0x1000 )
    {
        s = gl_ux[0];
        s -= sprtW - 1;
        if ( s < 0 )
        {
            s = 0;
        }
        gl_ux[0] = gl_ux[3] = s;
    }

    sSprite_ux2 = s = gl_ux[0] + sprtW;
    if ( s )     s--;
    if ( s > 255 ) s = 255;
    gl_ux[1] = gl_ux[2] = s;
// Y coords
    gl_vy[0] = gl_vy[1] = baseAddr[9]; //(gpuData[2]>>8)&0xff;

    if ( usMirror & 0x2000 )
    {
        s = gl_vy[0];
        s -= sprtH - 1;
        if ( s < 0 )
        {
            s = 0;
        }
        gl_vy[0] = gl_vy[1] = s;
    }

    sSprite_vy2 = s = gl_vy[0] + sprtH;
    if ( s )     s--;
    if ( s > 255 ) s = 255;
    gl_vy[2] = gl_vy[3] = s;

    ulClutID = GETLE16 ( &sgpuData[5] );

    bDrawTextured = TRUE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    /* if(iOffscreenDrawing)
      {
       offsetPSX4();

       if(bDrawOffscreen4())
        {
         InvalidateTextureAreaEx();
         SetRenderColor(gpuData[0]);
         lx0-=PSXDisplay.DrawOffset.x;
         ly0-=PSXDisplay.DrawOffset.y;
         if(bUsingTWin) DrawSoftwareSpriteTWin(baseAddr,16,16);
         else
         if(usMirror)   DrawSoftwareSpriteMirror(baseAddr,16,16);
         else
         DrawSoftwareSprite(baseAddr,16,16,baseAddr[8],baseAddr[9]);
        }
      }
    */
    SetRenderMode ( GETLE32 ( &gpuData[0] ), TRUE );
    SetZMask4SP();

    sSprite_ux2 = gl_ux[0] + sprtW;
    sSprite_vy2 = gl_vy[0] + sprtH;

    assignTextureSprite();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    logType = 1;
    sprintf ( txtbuffer, "primSprt16 %d %d 16 16\r\n", sprtX, sprtY );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);

    sprintf ( txtbuffer, "XY (%d %d) (%d %d) (%d %d) (%d %d)\r\n",
        lx0+PSXDisplay.CumulOffset.x,ly0+PSXDisplay.CumulOffset.y,
        lx1+PSXDisplay.CumulOffset.x,ly1+PSXDisplay.CumulOffset.y,
        lx2+PSXDisplay.CumulOffset.x,ly2+PSXDisplay.CumulOffset.y,
        lx3+PSXDisplay.CumulOffset.x,ly3+PSXDisplay.CumulOffset.y);
    writeLogFile(txtbuffer);
    sprintf ( txtbuffer, "TEX (%d %d) (%d %d) (%d %d) (%d %d)\r\n",
            gl_ux[0],gl_vy[0],sSprite_ux2,gl_vy[0],sSprite_ux2,sSprite_vy2,gl_ux[0],sSprite_vy2);
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

//    if ( iFilterType > 4 )
//        DrawMultiFilterSprite();
//    else
        glPRIMdrawTexturedQuad ( &vertex[0], 1 );

    iSpriteTex = 0;
    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: free-size sprite (textured rect)
////////////////////////////////////////////////////////////////////////

static void primSprtSRest ( unsigned char * baseAddr, unsigned short type )
{
    CheckFullScreenUpload();

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );
    short s;
    unsigned short sTypeRest = 0;

    sprtX = GETLEs16 ( &sgpuData[2] );
    sprtY = GETLEs16 ( &sgpuData[3] );
    sprtW = GETLEs16 ( &sgpuData[6] ) & 0x3ff;
    sprtH = GETLEs16 ( &sgpuData[7] ) & 0x1ff;

// do texture stuff
    switch ( type )
    {
    case 1:
        gl_vy[0] = gl_vy[1] = baseAddr[9];
        s = 256 - baseAddr[8];
        sprtW -= s;
        sprtX += s;
        gl_ux[0] = gl_ux[3] = 0;
        break;
    case 2:
        gl_ux[0] = gl_ux[3] = baseAddr[8];
        s = 256 - baseAddr[9];
        sprtH -= s;
        sprtY += s;
        gl_vy[0] = gl_vy[1] = 0;
        break;
    case 3:
        s = 256 - baseAddr[8];
        sprtW -= s;
        sprtX += s;
        gl_ux[0] = gl_ux[3] = 0;
        s = 256 - baseAddr[9];
        sprtH -= s;
        sprtY += s;
        gl_vy[0] = gl_vy[1] = 0;
        break;

    case 4:
        gl_vy[0] = gl_vy[1] = baseAddr[9];
        s = 512 - baseAddr[8];
        sprtW -= s;
        sprtX += s;
        gl_ux[0] = gl_ux[3] = 0;
        break;
    case 5:
        gl_ux[0] = gl_ux[3] = baseAddr[8];
        s = 512 - baseAddr[9];
        sprtH -= s;
        sprtY += s;
        gl_vy[0] = gl_vy[1] = 0;
        break;
    case 6:
        s = 512 - baseAddr[8];
        sprtW -= s;
        sprtX += s;
        gl_ux[0] = gl_ux[3] = 0;
        s = 512 - baseAddr[9];
        sprtH -= s;
        sprtY += s;
        gl_vy[0] = gl_vy[1] = 0;
        break;

    }

    if ( usMirror & 0x1000 )
    {
        s = gl_ux[0];
        s -= sprtW - 1;
        if ( s < 0 ) s = 0;
        gl_ux[0] = gl_ux[3] = s;
    }
    if ( usMirror & 0x2000 )
    {
        s = gl_vy[0];
        s -= sprtH - 1;
        if ( s < 0 )
        {
            s = 0;
        }
        gl_vy[0] = gl_vy[1] = s;
    }

    sSprite_ux2 = s = gl_ux[0] + sprtW;
    if ( s > 255 ) s = 255;
    gl_ux[1] = gl_ux[2] = s;
    sSprite_vy2 = s = gl_vy[0] + sprtH;
    if ( s > 255 ) s = 255;
    gl_vy[2] = gl_vy[3] = s;

    if ( !bUsingTWin )
    {
        if ( sSprite_ux2 > 256 )
        {
            sprtW = 256 - gl_ux[0];
            sSprite_ux2 = 256;
            sTypeRest += 1;
        }
        if ( sSprite_vy2 > 256 )
        {
            sprtH = 256 - gl_vy[0];
            sSprite_vy2 = 256;
            sTypeRest += 2;
        }
    }

    lx0 = sprtX;
    ly0 = sprtY;

    offsetST();


    ulClutID = GETLE16 ( &sgpuData[5] );

    bDrawTextured = TRUE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    /* if(iOffscreenDrawing)
      {
       offsetPSX4();

       if(bDrawOffscreen4())
        {
         InvalidateTextureAreaEx();
         SetRenderColor(gpuData[0]);
         lx0-=PSXDisplay.DrawOffset.x;
         ly0-=PSXDisplay.DrawOffset.y;
         if(bUsingTWin) DrawSoftwareSpriteTWin(baseAddr,sprtW,sprtH);
         else
         if(usMirror)   DrawSoftwareSpriteMirror(baseAddr,sprtW,sprtH);
         else
         DrawSoftwareSprite(baseAddr,sprtW,sprtH,baseAddr[8],baseAddr[9]);
        }
      }
    */
    SetRenderMode ( GETLE32 ( &gpuData[0] ), TRUE );
    SetZMask4SP();

    sSprite_ux2 = gl_ux[0] + sprtW;
    sSprite_vy2 = gl_vy[0] + sprtH;

    assignTextureSprite();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    logType = 1;
    sprintf ( txtbuffer, "primSprtSRest %d %d %d %d\r\n", sprtX, sprtY, sprtW, sprtH );
    DEBUG_print ( txtbuffer, DBG_SPU1 );
    writeLogFile(txtbuffer);

    sprintf ( txtbuffer, "XY (%d %d) (%d %d) (%d %d) (%d %d)\r\n",
        lx0+PSXDisplay.CumulOffset.x,ly0+PSXDisplay.CumulOffset.y,
        lx1+PSXDisplay.CumulOffset.x,ly1+PSXDisplay.CumulOffset.y,
        lx2+PSXDisplay.CumulOffset.x,ly2+PSXDisplay.CumulOffset.y,
        lx3+PSXDisplay.CumulOffset.x,ly3+PSXDisplay.CumulOffset.y);
    writeLogFile(txtbuffer);
    sprintf ( txtbuffer, "TEX (%d %d) (%d %d) (%d %d) (%d %d)\r\n",
            gl_ux[0],gl_vy[0],sSprite_ux2,gl_vy[0],sSprite_ux2,sSprite_vy2,gl_ux[0],sSprite_vy2);
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

//    if ( iFilterType > 4 )
//        DrawMultiFilterSprite();
//    else
        glPRIMdrawTexturedQuad ( &vertex[0], 1 );

    if ( sTypeRest && type < 4 )
    {
        if ( sTypeRest & 1  && type == 1 ) primSprtSRest ( baseAddr, 4 );
        if ( sTypeRest & 2  && type == 2 ) primSprtSRest ( baseAddr, 5 );
        if ( sTypeRest == 3 && type == 3 ) primSprtSRest ( baseAddr, 6 );
    }
}

static void primSprtS ( unsigned char * baseAddr )
{
    CheckFullScreenUpload();

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    short s;
    unsigned short sTypeRest = 0;

    sprtX = GETLEs16 ( &sgpuData[2] );
    sprtY = GETLEs16 ( &sgpuData[3] );
    sprtW = GETLEs16 ( &sgpuData[6] ) & 0x3ff;
    sprtH = GETLEs16 ( &sgpuData[7] ) & 0x1ff;

    if ( !sprtH ) return;
    if ( !sprtW ) return;

    // Dino Crisis 2 uploads this 64x48 block as VRAM work data, not a sprite.
    if ((dwActFixes & AUTO_FIX_DINO_CRISIS2) &&
        sprtW == 64 && sprtH == 48)
    {
#ifdef PERF_PROF
        g_perf.hack_dc2++;
        g_perf.hack_dc2_x = (uint16_t)(sprtX + PSXDisplay.DrawOffset.x);
        g_perf.hack_dc2_y = (uint16_t)(sprtY + PSXDisplay.DrawOffset.y);
#endif
        return;
    }

    iSpriteTex = 1;

// do texture stuff
    gl_ux[0] = gl_ux[3] = baseAddr[8]; //gpuData[2]&0xff;
    gl_vy[0] = gl_vy[1] = baseAddr[9]; //(gpuData[2]>>8)&0xff;

    if ( usMirror & 0x1000 )
    {
        s = gl_ux[0];
        s -= sprtW - 1;
        if ( s < 0 )
        {
            s = 0;
        }
        gl_ux[0] = gl_ux[3] = s;
    }
    if ( usMirror & 0x2000 )
    {
        s = gl_vy[0];
        s -= sprtH - 1;
        if ( s < 0 )
        {
            s = 0;
        }
        gl_vy[0] = gl_vy[1] = s;
    }

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    //sprintf ( txtbuffer, "primSprtSOldInfo %d %d %d %d\r\n", baseAddr[8], baseAddr[9], usMirror, bUsingTWin);
    //writeLogFile(txtbuffer);
    #endif // DISP_DEBUG

    sSprite_ux2 = s = gl_ux[0] + sprtW;
    if ( s )     s--;
    if ( s > 255 ) s = 255;
    gl_ux[1] = gl_ux[2] = s;
    sSprite_vy2 = s = gl_vy[0] + sprtH;
    if ( s )     s--;
    if ( s > 255 ) s = 255;
    gl_vy[2] = gl_vy[3] = s;

    if ( !bUsingTWin )
    {
        if ( sSprite_ux2 > 256 )
        {
            sprtW = 256 - gl_ux[0];
            sSprite_ux2 = 256;
            sTypeRest += 1;
        }
        if ( sSprite_vy2 > 256 )
        {
            sprtH = 256 - gl_vy[0];
            sSprite_vy2 = 256;
            sTypeRest += 2;
        }
    }

    lx0 = sprtX;
    ly0 = sprtY;

    offsetST();


    ulClutID = GETLE16 ( &sgpuData[5] );

    bDrawTextured = TRUE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    logType = 1;
    #else
    logType = 0;
    #endif // DISP_DEBUG
    SetRenderMode ( GETLE32 ( &gpuData[0] ), TRUE );
    SetZMask4SP();

//    if ( ( dwActFixes & 1 ) && gTexFrameName && gTexName == gTexFrameName )
//    {
//        iSpriteTex = 0;
//        return;
//    }

    sSprite_ux2 = gl_ux[0] + sprtW;
    sSprite_vy2 = gl_vy[0] + sprtH;

    assignTextureSprite();

    // is screen cleared?
//    if (clearLargeRange && INRANGE(sprtX, sprtX + sprtW, sprtY, sprtY + sprtH))
//    {
//        // Which game was this fix intended for? I can't recall.
//        //glSetVramClearedFlg();
//    }

    #if defined(DISP_DEBUG) && defined(CMD_LOG_2D)
    sprintf ( txtbuffer, "DrawOffset %d %d %d %d %d %d %d %d\r\n", PSXDisplay.DrawOffset.x, PSXDisplay.DrawOffset.y, PSXDisplay.GDrawOffset.x, PSXDisplay.GDrawOffset.y,
          PreviousPSXDisplay.Range.x0, PreviousPSXDisplay.Range.y0, PSXDisplay.CumulOffset.x, PSXDisplay.CumulOffset.y);
    writeLogFile(txtbuffer);
    sprintf ( txtbuffer, "primSprtS %d %d %d %d %04x\r\n", sprtX, sprtY, sprtW, sprtH, usMirror);
    DEBUG_print ( txtbuffer, DBG_SPU1 );
    writeLogFile(txtbuffer);

    sprintf ( txtbuffer, "XY (%d %d) (%d %d) (%d %d) (%d %d)\r\n",
            lx0+PSXDisplay.CumulOffset.x,ly0+PSXDisplay.CumulOffset.y,
            lx1+PSXDisplay.CumulOffset.x,ly1+PSXDisplay.CumulOffset.y,
            lx2+PSXDisplay.CumulOffset.x,ly2+PSXDisplay.CumulOffset.y,
            lx3+PSXDisplay.CumulOffset.x,ly3+PSXDisplay.CumulOffset.y);
    writeLogFile(txtbuffer);
    sprintf ( txtbuffer, "TEX (%d %d) (%d %d) (%d %d) (%d %d)\r\n",
            gl_ux[0],gl_vy[0],sSprite_ux2,gl_vy[0],sSprite_ux2,sSprite_vy2,gl_ux[0],sSprite_vy2);
    writeLogFile(txtbuffer);
    #endif // DISP_DEBUG


//    if ( iFilterType > 4 )
//        DrawMultiFilterSprite();
//    else
        glPRIMdrawTexturedQuad ( &vertex[0], 1 );

    if ( sTypeRest )
    {
        if ( sTypeRest & 1 )  primSprtSRest ( baseAddr, 1 );
        if ( sTypeRest & 2 )  primSprtSRest ( baseAddr, 2 );
        if ( sTypeRest == 3 ) primSprtSRest ( baseAddr, 3 );
    }

    iSpriteTex = 0;
    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: flat shaded Poly4
////////////////////////////////////////////////////////////////////////

static void primPolyF4 ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    lx0 = GETLEs16 ( &sgpuData[2] );
    ly0 = GETLEs16 ( &sgpuData[3] );
    lx1 = GETLEs16 ( &sgpuData[4] );
    ly1 = GETLEs16 ( &sgpuData[5] );
    lx2 = GETLEs16 ( &sgpuData[6] );
    ly2 = GETLEs16 ( &sgpuData[7] );
    lx3 = GETLEs16 ( &sgpuData[8] );
    ly3 = GETLEs16 ( &sgpuData[9] );

    #if defined(DISP_DEBUG) && defined(CMD_LOG_3D)
    sprintf ( txtbuffer, "primPolyF4 Bef %d %d %d %d %d %d %d %d\r\n", lx0, ly0, lx1, ly1, lx2, ly2, lx3, ly3);
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #endif // DISP_DEBUG

    if ( offset4() ) return;


    bDrawTextured = FALSE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    probe_offscreen(1, GETLE32 ( &gpuData[0] ));

    /* if(iOffscreenDrawing)
      {
       offsetPSX4();
       if(bDrawOffscreen4())
        {
         InvalidateTextureAreaEx();
         drawPoly4F(gpuData[0]);
        }
      }
    */
    #if defined(DISP_DEBUG) && defined(CMD_LOG_3D)
    logType = 1;
    #else
    logType = 0;
    #endif // DISP_DEBUG
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4NT();

    vertex[0].c.lcol = gpuData[0] | 0xFF;
    //vertex[0].c.col.a = 0xFF;
    SETCOL ( vertex[0] );
    #if defined(DISP_DEBUG) && defined(CMD_LOG_3D)
    sprintf ( txtbuffer, "primPolyF4 %d %d %d %d %d %d %d %d %08x \r\n", lx0, ly0, lx1, ly1, lx2, ly2, lx3, ly3, vertex[0].c.lcol );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #endif // DISP_DEBUG

    glPRIMdrawTri2 ( &vertex[0] );

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: smooth shaded Poly4
////////////////////////////////////////////////////////////////////////

static void primPolyG4 ( unsigned char * baseAddr );

static void primPolyG4 ( unsigned char * baseAddr )
{
    CheckFullScreenUpload();

    unsigned int *gpuData = ( unsigned int * ) baseAddr;
    short *sgpuData = ( ( short * ) baseAddr );

    lx0 = GETLEs16 ( &sgpuData[2] );
    ly0 = GETLEs16 ( &sgpuData[3] );
    lx1 = GETLEs16 ( &sgpuData[6] );
    ly1 = GETLEs16 ( &sgpuData[7] );
    lx2 = GETLEs16 ( &sgpuData[10] );
    ly2 = GETLEs16 ( &sgpuData[11] );
    lx3 = GETLEs16 ( &sgpuData[14] );
    ly3 = GETLEs16 ( &sgpuData[15] );

    if ( offset4() ) return;


    bDrawTextured = FALSE;
    bDrawSmoothShaded = TRUE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    probe_offscreen(1, GETLE32 ( &gpuData[0] ));

    /* if(iOffscreenDrawing)
      {
       offsetPSX4();

       if(bDrawOffscreen4())
        {
         InvalidateTextureAreaEx();
         drawPoly4G(gpuData[0], gpuData[2], gpuData[4], gpuData[6]);
        }
      }
    */
    #if defined(DISP_DEBUG) && defined(CMD_LOG_3D)
    logType = 1;
    #else
    logType = 0;
    #endif // DISP_DEBUG
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4NT();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_3D)
    sprintf ( txtbuffer, "primPolyG4 (%f %f) (%f %f) (%f %f) (%f %f)\r\n",
             vertex[0].x, vertex[0].y, vertex[1].x, vertex[1].y, vertex[2].x, vertex[2].y, vertex[3].x, vertex[3].y );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #endif // DISP_DEBUG

    vertex[0].c.lcol = gpuData[0] | 0xFF;
    vertex[1].c.lcol = gpuData[2] | 0xFF;
    vertex[2].c.lcol = gpuData[4] | 0xFF;
    vertex[3].c.lcol = gpuData[6] | 0xFF;

    //vertex[0].c.col.a = vertex[1].c.col.a = vertex[2].c.col.a = vertex[3].c.col.a = 0xFF;


    glPRIMdrawGouraudTri2Color ( &vertex[0] );

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: flat shaded Texture3
////////////////////////////////////////////////////////////////////////

static BOOL DoLineCheck ( unsigned int * gpuData )
{
    BOOL bQuad = FALSE;
    short dx, dy;

    if ( lx0 == lx1 )
    {
        dx = lx0 - lx2;
        if ( dx < 0 ) dx = -dx;

        if ( ly1 == ly2 )
        {
            dy = ly1 - ly0;
            if ( dy < 0 ) dy = -dy;
            if ( dx <= 1 )
            {
                vertex[3] = vertex[2];
                vertex[2] = vertex[0];
                vertex[2].x = vertex[3].x;
            }
            else if ( dy <= 1 )
            {
                vertex[3] = vertex[2];
                vertex[2].y = vertex[0].y;
            }
            else return FALSE;

            bQuad = TRUE;
        }
        else if ( ly0 == ly2 )
        {
            dy = ly0 - ly1;
            if ( dy < 0 ) dy = -dy;
            if ( dx <= 1 )
            {
                vertex[3] = vertex[1];
                vertex[3].x = vertex[2].x;
            }
            else if ( dy <= 1 )
            {
                vertex[3] = vertex[2];
                vertex[3].y = vertex[1].y;
            }
            else return FALSE;

            bQuad = TRUE;
        }
    }

    if ( lx0 == lx2 )
    {
        dx = lx0 - lx1;
        if ( dx < 0 ) dx = -dx;

        if ( ly2 == ly1 )
        {
            dy = ly2 - ly0;
            if ( dy < 0 ) dy = -dy;
            if ( dx <= 1 )
            {
                vertex[3] = vertex[1];
                vertex[1] = vertex[0];
                vertex[1].x = vertex[3].x;
            }
            else if ( dy <= 1 )
            {
                vertex[3] = vertex[1];
                vertex[1].y = vertex[0].y;
            }
            else return FALSE;

            bQuad = TRUE;
        }
        else if ( ly0 == ly1 )
        {
            dy = ly2 - ly0;
            if ( dy < 0 ) dy = -dy;
            if ( dx <= 1 )
            {
                vertex[3] = vertex[2];
                vertex[3].x = vertex[1].x;
            }
            else if ( dy <= 1 )
            {
                vertex[3] = vertex[1];
                vertex[3].y = vertex[2].y;
            }
            else return FALSE;

            bQuad = TRUE;
        }
    }

    if ( lx1 == lx2 )
    {
        dx = lx1 - lx0;
        if ( dx < 0 ) dx = -dx;

        if ( ly1 == ly0 )
        {
            dy = ly1 - ly2;
            if ( dy < 0 ) dy = -dy;

            if ( dx <= 1 )
            {
                vertex[3] = vertex[2];
                vertex[2].x = vertex[0].x;
            }
            else if ( dy <= 1 )
            {
                vertex[3] = vertex[2];
                vertex[2] = vertex[0];
                vertex[2].y = vertex[3].y;
            }
            else return FALSE;

            bQuad = TRUE;
        }
        else if ( ly2 == ly0 )
        {
            dy = ly2 - ly1;
            if ( dy < 0 ) dy = -dy;

            if ( dx <= 1 )
            {
                vertex[3] = vertex[1];
                vertex[1].x = vertex[0].x;
            }
            else if ( dy <= 1 )
            {
                vertex[3] = vertex[1];
                vertex[1] = vertex[0];
                vertex[1].y = vertex[3].y;
            }
            else return FALSE;

            bQuad = TRUE;
        }
    }

    if ( !bQuad ) return FALSE;

    glPRIMdrawTexturedQuad ( &vertex[0], 0 );

    iDrawnSomething |= 0x1;

    return TRUE;
}

////////////////////////////////////////////////////////////////////////

static void primPolyFT3 ( unsigned char * baseAddr )
{
    CheckFullScreenUpload();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_3D)
    logType = 1;
    sprintf ( txtbuffer, "primPolyFT3 \r\n" );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    lx0 = GETLEs16 ( &sgpuData[2] );
    ly0 = GETLEs16 ( &sgpuData[3] );
    lx1 = GETLEs16 ( &sgpuData[6] );
    ly1 = GETLEs16 ( &sgpuData[7] );
    lx2 = GETLEs16 ( &sgpuData[10] );
    ly2 = GETLEs16 ( &sgpuData[11] );

    if ( offset3() ) return;

// do texture UV coordinates stuff
    gl_ux[0] = gl_ux[3] = baseAddr[8]; //gpuData[2]&0xff;
    gl_vy[0] = gl_vy[3] = baseAddr[9]; //(gpuData[2]>>8)&0xff;
    gl_ux[1] = baseAddr[16]; //gpuData[4]&0xff;
    gl_vy[1] = baseAddr[17]; //(gpuData[4]>>8)&0xff;
    gl_ux[2] = baseAddr[24]; //gpuData[6]&0xff;
    gl_vy[2] = baseAddr[25]; //(gpuData[6]>>8)&0xff;

    UpdateGlobalTP ( ( unsigned short ) ( GETLE32 ( &gpuData[4] ) >> 16 ) );
    ulClutID = GETLE16 ( &sgpuData[5] );

    bDrawTextured = TRUE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    probe_offscreen(2, GETLE32 ( &gpuData[0] ));

    /* if(iOffscreenDrawing)
      {
       offsetPSX3();
       if(bDrawOffscreen3())
        {
         InvalidateTextureAreaEx();
         SetRenderColor(gpuData[0]);
         drawPoly3FT(baseAddr);
        }
      }
    */
    SetRenderMode ( GETLE32 ( &gpuData[0] ), TRUE );
    SetZMask3();

    assignTexture3();

    if ( DoLineCheck ( gpuData ) ) return;

    glPRIMdrawTexturedTri ( &vertex[0] );

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: flat shaded Texture4
////////////////////////////////////////////////////////////////////////

#define ST_FAC             255.99f

static void RectTexAlign ( void )
{
    int UFlipped = FALSE;
    int VFlipped = FALSE;

    if ( gTexName == gTexFrameName ) return;

    if ( ly0 == ly1 )
    {
        if ( ! ( ( lx1 == lx3 && ly3 == ly2 && lx2 == lx0 ) ||
                 ( lx1 == lx2 && ly2 == ly3 && lx3 == lx0 ) ) )
            return;

        if ( ly0 < ly2 )
        {
            if ( vertex[0].tow > vertex[2].tow )
                VFlipped = 1;
        }
        else
        {
            if ( vertex[0].tow < vertex[2].tow )
                VFlipped = 2;
        }
    }
    else if ( ly0 == ly2 )
    {
        if ( ! ( ( lx2 == lx3 && ly3 == ly1 && lx1 == lx0 ) ||
                 ( lx2 == lx1 && ly1 == ly3 && lx3 == lx0 ) ) )
            return;

        if ( ly0 < ly1 )
        {
            if ( vertex[0].tow > vertex[1].tow )
                VFlipped = 3;
        }
        else
        {
            if ( vertex[0].tow < vertex[1].tow )
                VFlipped = 4;
        }
    }
    else if ( ly0 == ly3 )
    {
        if ( ! ( ( lx3 == lx2 && ly2 == ly1 && lx1 == lx0 ) ||
                 ( lx3 == lx1 && ly1 == ly2 && lx2 == lx0 ) ) )
            return;

        if ( ly0 < ly1 )
        {
            if ( vertex[0].tow > vertex[1].tow )
                VFlipped = 5;
        }
        else
        {
            if ( vertex[0].tow < vertex[1].tow )
                VFlipped = 6;
        }
    }
    else return;

    if ( lx0 == lx1 )
    {
        if ( lx0 < lx2 )
        {
            if ( vertex[0].sow > vertex[2].sow )
                UFlipped = 1;
        }
        else
        {
            if ( vertex[0].sow < vertex[2].sow )
                UFlipped = 2;
        }
    }
    else if ( lx0 == lx2 )
    {
        if ( lx0 < lx1 )
        {
            if ( vertex[0].sow > vertex[1].sow )
                UFlipped = 3;
        }
        else
        {
            if ( vertex[0].sow < vertex[1].sow )
                UFlipped = 4;
        }
    }
    else if ( lx0 == lx3 )
    {
        if ( lx0 < lx1 )
        {
            if ( vertex[0].sow > vertex[1].sow )
                UFlipped = 5;
        }
        else
        {
            if ( vertex[0].sow < vertex[1].sow )
                UFlipped = 6;
        }
    }

    if ( UFlipped )
    {
#ifdef OWNSCALE
        if ( bUsingTWin )
        {
            switch ( UFlipped )
            {
            case 1:
                vertex[2].sow += 0.95f / TWin.UScaleFactor;
                vertex[3].sow += 0.95f / TWin.UScaleFactor;
                break;
            case 2:
                vertex[0].sow += 0.95f / TWin.UScaleFactor;
                vertex[1].sow += 0.95f / TWin.UScaleFactor;
                break;
            case 3:
                vertex[1].sow += 0.95f / TWin.UScaleFactor;
                vertex[3].sow += 0.95f / TWin.UScaleFactor;
                break;
            case 4:
                vertex[0].sow += 0.95f / TWin.UScaleFactor;
                vertex[2].sow += 0.95f / TWin.UScaleFactor;
                break;
            case 5:
                vertex[1].sow += 0.95f / TWin.UScaleFactor;
                vertex[2].sow += 0.95f / TWin.UScaleFactor;
                break;
            case 6:
                vertex[0].sow += 0.95f / TWin.UScaleFactor;
                vertex[3].sow += 0.95f / TWin.UScaleFactor;
                break;
            }
        }
        else
        {
            switch ( UFlipped )
            {
            case 1:
                vertex[2].sow += 1.0f / ST_FAC;
                vertex[3].sow += 1.0f / ST_FAC;
                break;
            case 2:
                vertex[0].sow += 1.0f / ST_FAC;
                vertex[1].sow += 1.0f / ST_FAC;
                break;
            case 3:
                vertex[1].sow += 1.0f / ST_FAC;
                vertex[3].sow += 1.0f / ST_FAC;
                break;
            case 4:
                vertex[0].sow += 1.0f / ST_FAC;
                vertex[2].sow += 1.0f / ST_FAC;
                break;
            case 5:
                vertex[1].sow += 1.0f / ST_FAC;
                vertex[2].sow += 1.0f / ST_FAC;
                break;
            case 6:
                vertex[0].sow += 1.0f / ST_FAC;
                vertex[3].sow += 1.0f / ST_FAC;
                break;
            }
        }
#else
        if ( bUsingTWin )
        {
            switch ( UFlipped )
            {
            case 1:
                vertex[2].sow += 1.0f / TWin.UScaleFactor;
                vertex[3].sow += 1.0f / TWin.UScaleFactor;
                break;
            case 2:
                vertex[0].sow += 1.0f / TWin.UScaleFactor;
                vertex[1].sow += 1.0f / TWin.UScaleFactor;
                break;
            case 3:
                vertex[1].sow += 1.0f / TWin.UScaleFactor;
                vertex[3].sow += 1.0f / TWin.UScaleFactor;
                break;
            case 4:
                vertex[0].sow += 1.0f / TWin.UScaleFactor;
                vertex[2].sow += 1.0f / TWin.UScaleFactor;
                break;
            case 5:
                vertex[1].sow += 1.0f / TWin.UScaleFactor;
                vertex[2].sow += 1.0f / TWin.UScaleFactor;
                break;
            case 6:
                vertex[0].sow += 1.0f / TWin.UScaleFactor;
                vertex[3].sow += 1.0f / TWin.UScaleFactor;
                break;
            }
        }
        else
        {
            switch ( UFlipped )
            {
            case 1:
                vertex[2].sow += 1.0f;
                vertex[3].sow += 1.0f;
                break;
            case 2:
                vertex[0].sow += 1.0f;
                vertex[1].sow += 1.0f;
                break;
            case 3:
                vertex[1].sow += 1.0f;
                vertex[3].sow += 1.0f;
                break;
            case 4:
                vertex[0].sow += 1.0f;
                vertex[2].sow += 1.0f;
                break;
            case 5:
                vertex[1].sow += 1.0f;
                vertex[2].sow += 1.0f;
                break;
            case 6:
                vertex[0].sow += 1.0f;
                vertex[3].sow += 1.0f;
                break;
            }
        }
#endif
    }

    if ( VFlipped )
    {
#ifdef OWNSCALE
        if ( bUsingTWin )
        {
            switch ( VFlipped )
            {
            case 1:
                vertex[2].tow += 0.95f / TWin.VScaleFactor;
                vertex[3].tow += 0.95f / TWin.VScaleFactor;
                break;
            case 2:
                vertex[0].tow += 0.95f / TWin.VScaleFactor;
                vertex[1].tow += 0.95f / TWin.VScaleFactor;
                break;
            case 3:
                vertex[1].tow += 0.95f / TWin.VScaleFactor;
                vertex[3].tow += 0.95f / TWin.VScaleFactor;
                break;
            case 4:
                vertex[0].tow += 0.95f / TWin.VScaleFactor;
                vertex[2].tow += 0.95f / TWin.VScaleFactor;
                break;
            case 5:
                vertex[1].tow += 0.95f / TWin.VScaleFactor;
                vertex[2].tow += 0.95f / TWin.VScaleFactor;
                break;
            case 6:
                vertex[0].tow += 0.95f / TWin.VScaleFactor;
                vertex[3].tow += 0.95f / TWin.VScaleFactor;
                break;
            }
        }
        else
        {
            switch ( VFlipped )
            {
            case 1:
                vertex[2].tow += 1.0f / ST_FAC;
                vertex[3].tow += 1.0f / ST_FAC;
                break;
            case 2:
                vertex[0].tow += 1.0f / ST_FAC;
                vertex[1].tow += 1.0f / ST_FAC;
                break;
            case 3:
                vertex[1].tow += 1.0f / ST_FAC;
                vertex[3].tow += 1.0f / ST_FAC;
                break;
            case 4:
                vertex[0].tow += 1.0f / ST_FAC;
                vertex[2].tow += 1.0f / ST_FAC;
                break;
            case 5:
                vertex[1].tow += 1.0f / ST_FAC;
                vertex[2].tow += 1.0f / ST_FAC;
                break;
            case 6:
                vertex[0].tow += 1.0f / ST_FAC;
                vertex[3].tow += 1.0f / ST_FAC;
                break;
            }
        }
#else
        if ( bUsingTWin )
        {
            switch ( VFlipped )
            {
            case 1:
                vertex[2].tow += 1.0f / TWin.VScaleFactor;
                vertex[3].tow += 1.0f / TWin.VScaleFactor;
                break;
            case 2:
                vertex[0].tow += 1.0f / TWin.VScaleFactor;
                vertex[1].tow += 1.0f / TWin.VScaleFactor;
                break;
            case 3:
                vertex[1].tow += 1.0f / TWin.VScaleFactor;
                vertex[3].tow += 1.0f / TWin.VScaleFactor;
                break;
            case 4:
                vertex[0].tow += 1.0f / TWin.VScaleFactor;
                vertex[2].tow += 1.0f / TWin.VScaleFactor;
                break;
            case 5:
                vertex[1].tow += 1.0f / TWin.VScaleFactor;
                vertex[2].tow += 1.0f / TWin.VScaleFactor;
                break;
            case 6:
                vertex[0].tow += 1.0f / TWin.VScaleFactor;
                vertex[3].tow += 1.0f / TWin.VScaleFactor;
                break;
            }
        }
        else
        {
            switch ( VFlipped )
            {
            case 1:
                vertex[2].tow += 1.0f;
                vertex[3].tow += 1.0f;
                break;
            case 2:
                vertex[0].tow += 1.0f;
                vertex[1].tow += 1.0f;
                break;
            case 3:
                vertex[1].tow += 1.0f;
                vertex[3].tow += 1.0f;
                break;
            case 4:
                vertex[0].tow += 1.0f;
                vertex[2].tow += 1.0f;
                break;
            case 5:
                vertex[1].tow += 1.0f;
                vertex[2].tow += 1.0f;
                break;
            case 6:
                vertex[0].tow += 1.0f;
                vertex[3].tow += 1.0f;
                break;
            }
        }
#endif
    }

}

static void primPolyFT4 ( unsigned char * baseAddr )
{
    CheckFullScreenUpload();

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    lx0 = GETLEs16 ( &sgpuData[2] );
    ly0 = GETLEs16 ( &sgpuData[3] );
    lx1 = GETLEs16 ( &sgpuData[6] );
    ly1 = GETLEs16 ( &sgpuData[7] );
    lx2 = GETLEs16 ( &sgpuData[10] );
    ly2 = GETLEs16 ( &sgpuData[11] );
    lx3 = GETLEs16 ( &sgpuData[14] );
    ly3 = GETLEs16 ( &sgpuData[15] );

    if ( offset4() ) return;


    gl_vy[0] = baseAddr[9]; //((gpuData[2]>>8)&0xff);
    gl_vy[1] = baseAddr[17]; //((gpuData[4]>>8)&0xff);
    gl_vy[2] = baseAddr[25]; //((gpuData[6]>>8)&0xff);
    gl_vy[3] = baseAddr[33]; //((gpuData[8]>>8)&0xff);

    gl_ux[0] = baseAddr[8]; //(gpuData[2]&0xff);
    gl_ux[1] = baseAddr[16]; //(gpuData[4]&0xff);
    gl_ux[2] = baseAddr[24]; //(gpuData[6]&0xff);
    gl_ux[3] = baseAddr[32]; //(gpuData[8]&0xff);

    UpdateGlobalTP ( ( unsigned short ) ( GETLE32 ( &gpuData[4] ) >> 16 ) );
    ulClutID = GETLE16 ( &sgpuData[5] );

    bDrawTextured = TRUE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    probe_offscreen(1, GETLE32 ( &gpuData[0] ));

    /* if(iOffscreenDrawing)
      {
       offsetPSX4();
       if(bDrawOffscreen4())
        {
         InvalidateTextureAreaEx();
         SetRenderColor(gpuData[0]);
         drawPoly4FT(baseAddr);
        }
      }
    */
    #if defined(DISP_DEBUG) && defined(CMD_LOG_GT4FT4)
    logType = 1;
    #else
    logType = 0;
    #endif // DISP_DEBUG
    SetRenderMode ( GETLE32 ( &gpuData[0] ), TRUE );

    SetZMask4();

    assignTexture4();
    #if defined(DISP_DEBUG) && defined(CMD_LOG_GT4FT4)
    //sprintf ( txtbuffer, "primPolyFT4 (%d %d) (%d %d) (%d %d) (%d %d)\r\n", gl_ux[0], gl_vy[0], gl_ux[1], gl_vy[1], gl_ux[2], gl_vy[2], gl_ux[3], gl_vy[3] );
    sprintf ( txtbuffer, "primPolyFT4 (%d %d) (%d %d) (%d %d) (%d %d)\r\n", lx0, ly0, lx1, ly1, lx2, ly2, lx3, ly3 );
    //DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    //sprintf ( txtbuffer, "TexPos (%f %f) (%f %f) (%f %f) (%f %f)\r\n", vertex[0].sow, vertex[0].tow, vertex[1].sow, vertex[1].tow, vertex[2].sow, vertex[2].tow, vertex[3].sow, vertex[3].tow );
    //writeLogFile(txtbuffer);
    #endif // DISP_DEBUG

    RectTexAlign();

    glPRIMdrawTexturedQuad ( &vertex[0], 0 );

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: smooth shaded Texture3
////////////////////////////////////////////////////////////////////////

static void primPolyGT3 ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_3D)
    logType = 1;
    sprintf ( txtbuffer, "primPolyGT3 \r\n" );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    lx0 = GETLEs16 ( &sgpuData[2] );
    ly0 = GETLEs16 ( &sgpuData[3] );
    lx1 = GETLEs16 ( &sgpuData[8] );
    ly1 = GETLEs16 ( &sgpuData[9] );
    lx2 = GETLEs16 ( &sgpuData[14] );
    ly2 = GETLEs16 ( &sgpuData[15] );

    if ( offset3() ) return;

// do texture stuff
    gl_ux[0] = gl_ux[3] = baseAddr[8]; //gpuData[2]&0xff;
    gl_vy[0] = gl_vy[3] = baseAddr[9]; //(gpuData[2]>>8)&0xff;
    gl_ux[1] = baseAddr[20]; //gpuData[5]&0xff;
    gl_vy[1] = baseAddr[21]; //(gpuData[5]>>8)&0xff;
    gl_ux[2] = baseAddr[32]; //gpuData[8]&0xff;
    gl_vy[2] = baseAddr[33]; //(gpuData[8]>>8)&0xff;

    UpdateGlobalTP ( ( unsigned short ) ( GETLE32 ( &gpuData[5] ) >> 16 ) );
    ulClutID = GETLE16 ( &sgpuData[5] );

    bDrawTextured = TRUE;
    bDrawSmoothShaded = TRUE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    probe_offscreen(2, GETLE32 ( &gpuData[0] ));

    /* if(iOffscreenDrawing)
      {
       offsetPSX3();
       if(bDrawOffscreen3())
        {
         InvalidateTextureAreaEx();
         drawPoly3GT(baseAddr);
        }
      }
    */
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask3();

    assignTexture3();

    if ( bDrawNonShaded )
    {
        noNeedMulConstColor |= 0x1;
        glNoNeedMulConstColor( noNeedMulConstColor );
        vertex[0].c.lcol = 0xffffffff;
        //vertex[0].c.col.a = 0xFF;
        SETCOL ( vertex[0] );

        glPRIMdrawTexturedTri ( &vertex[0] );

//        if ( ubOpaqueDraw )
//        {
//            SetZMask3O();
//            DEFOPAQUEON
//            PRIMdrawTexturedTri ( &vertex[0], &vertex[1], &vertex[2] );
//            DEFOPAQUEOFF
//        }
        noNeedMulConstColor &= 0xFFFE;
        glNoNeedMulConstColor( noNeedMulConstColor );
        return;
    }

    vertex[0].c.lcol = gpuData[0] | 0xFF; // DoubleBGR2RGB
    vertex[1].c.lcol = gpuData[3] | 0xFF; // DoubleBGR2RGB
    vertex[2].c.lcol = gpuData[6] | 0xFF; // DoubleBGR2RGB
    //vertex[0].c.col.a = vertex[1].c.col.a = vertex[2].c.col.a = 0xFF;

    glPRIMdrawTexGouraudTriColor ( &vertex[0] );

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: smooth shaded Poly3
////////////////////////////////////////////////////////////////////////

static void primPolyG3 ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_3D)
    logType = 1;
    sprintf ( txtbuffer, "primPolyG3 \r\n" );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    lx0 = GETLEs16 ( &sgpuData[2] );
    ly0 = GETLEs16 ( &sgpuData[3] );
    lx1 = GETLEs16 ( &sgpuData[6] );
    ly1 = GETLEs16 ( &sgpuData[7] );
    lx2 = GETLEs16 ( &sgpuData[10] );
    ly2 = GETLEs16 ( &sgpuData[11] );

    if ( offset3() ) return;

    bDrawTextured = FALSE;
    bDrawSmoothShaded = TRUE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    probe_offscreen(2, GETLE32 ( &gpuData[0] ));

    /* if(iOffscreenDrawing)
      {
       offsetPSX3();
       if(bDrawOffscreen3())
        {
         InvalidateTextureAreaEx();
         drawPoly3G(gpuData[0], gpuData[2], gpuData[4]);
        }
      }
    */
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask3NT();

    vertex[0].c.lcol = gpuData[0] | 0xFF;
    vertex[1].c.lcol = gpuData[2] | 0xFF;
    vertex[2].c.lcol = gpuData[4] | 0xFF;
    //vertex[0].c.col.a = vertex[1].c.col.a = vertex[2].c.col.a = 0xFF;

    glPRIMdrawGouraudTriColor ( &vertex[0] );

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: smooth shaded Texture4
////////////////////////////////////////////////////////////////////////

static void primPolyGT4 ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_GT4FT4)
    logType = 1;
    #else
    logType = 0;
    #endif // DISP_DEBUG

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    lx0 = GETLEs16 ( &sgpuData[2] );
    ly0 = GETLEs16 ( &sgpuData[3] );
    lx1 = GETLEs16 ( &sgpuData[8] );
    ly1 = GETLEs16 ( &sgpuData[9] );
    lx2 = GETLEs16 ( &sgpuData[14] );
    ly2 = GETLEs16 ( &sgpuData[15] );
    lx3 = GETLEs16 ( &sgpuData[20] );
    ly3 = GETLEs16 ( &sgpuData[21] );

    if ( offset4() ) return;


// do texture stuff
    gl_ux[0] = baseAddr[8]; //gpuData[2]&0xff;
    gl_vy[0] = baseAddr[9]; //(gpuData[2]>>8)&0xff;
    gl_ux[1] = baseAddr[20]; //gpuData[5]&0xff;
    gl_vy[1] = baseAddr[21]; //(gpuData[5]>>8)&0xff;
    gl_ux[2] = baseAddr[32]; //gpuData[8]&0xff;
    gl_vy[2] = baseAddr[33]; //(gpuData[8]>>8)&0xff;
    gl_ux[3] = baseAddr[44]; //gpuData[11]&0xff;
    gl_vy[3] = baseAddr[45]; //(gpuData[11]>>8)&0xff;

    UpdateGlobalTP ( ( unsigned short ) ( GETLE32 ( &gpuData[5] ) >> 16 ) );
    ulClutID = GETLE16 ( &sgpuData[5] );

    bDrawTextured     = TRUE;
    bDrawSmoothShaded = TRUE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    probe_offscreen(1, GETLE32 ( &gpuData[0] ));

    /* if(iOffscreenDrawing)
      {
       offsetPSX4();
       if(bDrawOffscreen4())
        {
         InvalidateTextureAreaEx();
         drawPoly4GT(baseAddr);
        }
      }
    */
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4();

    assignTexture4();

    RectTexAlign();

    if ( bDrawNonShaded )
    {
        noNeedMulConstColor |= 0x1;
        glNoNeedMulConstColor( noNeedMulConstColor );
        vertex[0].c.lcol = 0xffffffff;
        //vertex[0].c.col.a = 0xFF;
        SETCOL ( vertex[0] );

        #if defined(DISP_DEBUG) && defined(CMD_LOG_GT4FT4)
        sprintf ( txtbuffer, "primPolyGT4 1 \r\n" );
        writeLogFile(txtbuffer);
        #endif // DISP_DEBUG
        glPRIMdrawTexturedQuad ( &vertex[0], 0 );

//        if ( ubOpaqueDraw )
//        {
//            SetZMask4O();
//            ubGloAlpha = ubGloColAlpha = 0xff;
//            DEFOPAQUEON
//            PRIMdrawTexturedQuad ( &vertex[0], &vertex[1], &vertex[3], &vertex[2] );
//            DEFOPAQUEOFF
//        }
        noNeedMulConstColor &= 0xFFFE;
        glNoNeedMulConstColor( noNeedMulConstColor );
        return;
    }


    vertex[0].c.lcol= gpuData[0] | 0xFF; // DoubleBGR2RGB
    vertex[1].c.lcol= gpuData[3] | 0xFF; // DoubleBGR2RGB
    vertex[2].c.lcol= gpuData[6] | 0xFF; // DoubleBGR2RGB
    vertex[3].c.lcol= gpuData[9] | 0xFF; // DoubleBGR2RGB
    //vertex[0].c.col.a = vertex[1].c.col.a = vertex[2].c.col.a = vertex[3].c.col.a = 0xFF;

    #if defined(DISP_DEBUG) && defined(CMD_LOG_GT4FT4)
    sprintf ( txtbuffer, "primPolyGT4 2 \r\n" );
    writeLogFile(txtbuffer);
    #endif // DISP_DEBUG
    glPRIMdrawTexGouraudTriColorQuad ( &vertex[0] );

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: smooth shaded Poly3
////////////////////////////////////////////////////////////////////////

static void primPolyF3 ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    lx0 = GETLEs16 ( &sgpuData[2] );
    ly0 = GETLEs16 ( &sgpuData[3] );
    lx1 = GETLEs16 ( &sgpuData[4] );
    ly1 = GETLEs16 ( &sgpuData[5] );
    lx2 = GETLEs16 ( &sgpuData[6] );
    ly2 = GETLEs16 ( &sgpuData[7] );

    if ( offset3() ) return;

    #if defined(DISP_DEBUG) && defined(CMD_LOG_3D)
    logType = 1;
    sprintf ( txtbuffer, "primPolyF3 (%f %f) (%f %f) (%f %f)\r\n",
             vertex[0].x, vertex[0].y, vertex[1].x, vertex[1].y, vertex[2].x, vertex[2].y);
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

    bDrawTextured     = FALSE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );

    probe_offscreen(2, GETLE32 ( &gpuData[0] ));

    /* if(iOffscreenDrawing)
      {
       offsetPSX3();
       if(bDrawOffscreen3())
        {
         InvalidateTextureAreaEx();
         drawPoly3F(gpuData[0]);
        }
      }
    */
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask3NT();

    vertex[0].c.lcol = gpuData[0] | 0xFF;
    //vertex[0].c.col.a = 0xFF;
    SETCOL ( vertex[0] );

    glPRIMdrawTri ( &vertex[0] );

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: skipping shaded polylines
////////////////////////////////////////////////////////////////////////

static void primLineGSkip ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_LINE)
    logType = 1;
    sprintf ( txtbuffer, "primLineGSkip \r\n" );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG
    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );
    int iMax = 255;
    int i = 2;

    lx1 = GETLE16 ( &sgpuData[2] );
    ly1 = GETLE16 ( &sgpuData[3] );

    while ( ! ( ( ( GETLE32 ( &gpuData[i] ) & 0xF000F000 ) == 0x50005000 ) && i >= 4 ) )
    {
        i++;

        ly1 = ( short ) ( ( GETLE32 ( &gpuData[i] ) >> 16 ) & 0xffff );
        lx1 = ( short ) ( GETLE32 ( &gpuData[i] ) & 0xffff );

        i++;
        if ( i > iMax ) break;
    }
}

////////////////////////////////////////////////////////////////////////
// cmd: shaded polylines
////////////////////////////////////////////////////////////////////////

static void primLineGEx ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_LINE)
    logType = 1;
    sprintf ( txtbuffer, "primLineGEx \r\n" );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    int iMax = 255;
    short cx0, cx1, cy0, cy1;
    int i;
    BOOL bDraw = TRUE;

    bDrawTextured = FALSE;
    bDrawSmoothShaded = TRUE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4NT();

    vertex[0].c.lcol = vertex[3].c.lcol = gpuData[0] | 0xFF;
    //vertex[0].c.col.a = vertex[3].c.col.a = 0xFF;
    ly1 = ( short ) ( ( GETLE32 ( &gpuData[1] ) >> 16 ) & 0xffff );
    lx1 = ( short ) ( GETLE32 ( &gpuData[1] ) & 0xffff );

    i = 2;

    // currently best way to check for poly line end:
    while ( ! ( ( ( GETLE32 ( &gpuData[i] ) & 0xF000F000 ) == 0x50005000 ) && i >= 4 ) )
    {
        ly0 = ly1;
        lx0 = lx1;
        vertex[1].c.lcol = vertex[2].c.lcol = vertex[0].c.lcol;
        vertex[0].c.lcol = vertex[3].c.lcol = gpuData[i] | 0xFF;
        //vertex[0].c.col.a = vertex[3].c.col.a = 0xFF;

        i++;

        ly1 = ( short ) ( ( GETLE32 ( &gpuData[i] ) >> 16 ) & 0xffff );
        lx1 = ( short ) ( GETLE32 ( &gpuData[i] ) & 0xffff );

        if ( offsetline() ) bDraw = FALSE;
        else bDraw = TRUE;

        if ( bDraw && ( ( lx0 != lx1 ) || ( ly0 != ly1 ) ) )
        {
            /*     if(iOffscreenDrawing)
                  {
                   cx0=lx0;cx1=lx1;cy0=ly0;cy1=ly1;
                   offsetPSXLine();
                   if(bDrawOffscreen4())
                    {
                     InvalidateTextureAreaEx();
                     drawPoly4G(gpuData[i-3],gpuData[i-1],gpuData[i-3],gpuData[i-1]);
                    }
                   lx0=cx0;lx1=cx1;ly0=cy0;ly1=cy1;
                  }*/

            glPRIMdrawGouraudLine ( &vertex[0] );
        }
        i++;

        if ( i > iMax ) break;
    }

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: shaded polyline2
////////////////////////////////////////////////////////////////////////

static void primLineG2 ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    lx0 = GETLEs16 ( &sgpuData[2] );
    ly0 = GETLEs16 ( &sgpuData[3] );
    lx1 = GETLEs16 ( &sgpuData[6] );
    ly1 = GETLEs16 ( &sgpuData[7] );

    #if defined(DISP_DEBUG) && defined(CMD_LOG_LINE)
    logType = 1;
    sprintf ( txtbuffer, "primLineG2 %d %d %d %d \r\n", lx0, ly0, lx1, ly1 );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

    vertex[0].c.lcol = vertex[3].c.lcol = gpuData[0] | 0xFF;
    vertex[1].c.lcol = vertex[2].c.lcol = gpuData[2] | 0xFF;
    //vertex[0].c.col.a = vertex[1].c.col.a = vertex[2].c.col.a = vertex[3].c.col.a = 0xFF;

    bDrawTextured = FALSE;
    bDrawSmoothShaded = TRUE;

    if ( ( lx0 == lx1 ) && ( ly0 == ly1 ) ) return;

    if ( offsetline() ) return;

    SetRenderState ( GETLE32 ( &gpuData[0] ) );
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4NT();

    /* if(iOffscreenDrawing)
      {
       offsetPSXLine();
       if(bDrawOffscreen4())
        {
         InvalidateTextureAreaEx();
         drawPoly4G(gpuData[0],gpuData[2],gpuData[0],gpuData[2]);
        }
      }
    */
//if(ClipVertexList4())
    glPRIMdrawGouraudLine ( &vertex[0] );

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: skipping flat polylines
////////////////////////////////////////////////////////////////////////

static void primLineFSkip ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_LINE)
    logType = 1;
    sprintf ( txtbuffer, "primLineFSkip \r\n" );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG
    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    int i = 2, iMax = 255;

    ly1 = ( short ) ( ( GETLE32 ( &gpuData[1] ) >> 16 ) & 0xffff );
    lx1 = ( short ) ( GETLE32 ( &gpuData[1] ) & 0xffff );

    while ( ! ( ( ( GETLE32 ( &gpuData[i] ) & 0xF000F000 ) == 0x50005000 ) && i >= 3 ) )
    {
        ly1 = ( short ) ( ( GETLE32 ( &gpuData[i] ) >> 16 ) & 0xffff );
        lx1 = ( short ) ( GETLE32 ( &gpuData[i] ) & 0xffff );
        i++;
        if ( i > iMax ) break;
    }
}

////////////////////////////////////////////////////////////////////////
// cmd: drawing flat polylines
////////////////////////////////////////////////////////////////////////

static void primLineFEx ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_LINE)
    logType = 1;
    sprintf ( txtbuffer, "primLineFEx \r\n" );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    int iMax;
    short cx0, cx1, cy0, cy1;
    int i;

    iMax = 255;

    bDrawTextured = FALSE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4NT();

    vertex[0].c.lcol = gpuData[0] | 0xFF;
    //vertex[0].c.col.a = 0xFF;

    ly1 = ( short ) ( ( GETLE32 ( &gpuData[1] ) >> 16 ) & 0xffff );
    lx1 = ( short ) ( GETLE32 ( &gpuData[1] ) & 0xffff );

    i = 2;

    // currently best way to check for poly line end:
    while ( ! ( ( ( GETLE32 ( &gpuData[i] ) & 0xF000F000 ) == 0x50005000 ) && i >= 3 ) )
    {
        ly0 = ly1;
        lx0 = lx1;
        ly1 = ( short ) ( ( GETLE32 ( &gpuData[i] ) >> 16 ) & 0xffff );
        lx1 = ( short ) ( GETLE32 ( &gpuData[i] ) & 0xffff );

        if ( !offsetline() )
        {
            /*     if(iOffscreenDrawing)
                  {
                   cx0=lx0;cx1=lx1;cy0=ly0;cy1=ly1;
                   offsetPSXLine();
                   if(bDrawOffscreen4())
                    {
                     InvalidateTextureAreaEx();
                     drawPoly4F(gpuData[0]);
                    }
                   lx0=cx0;lx1=cx1;ly0=cy0;ly1=cy1;
                  }*/
            glPRIMdrawFlatLine ( &vertex[0] );
        }

        i++;
        if ( i > iMax ) break;
    }

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: drawing flat polyline2
////////////////////////////////////////////////////////////////////////

static void primLineF2 ( unsigned char *baseAddr )
{
    CheckFullScreenUpload();

    #if defined(DISP_DEBUG) && defined(CMD_LOG_LINE)
    logType = 1;
    sprintf ( txtbuffer, "primLineF2 \r\n" );
    DEBUG_print ( txtbuffer, DBG_CORE2 );
    writeLogFile(txtbuffer);
    #else
    logType = 0;
    #endif // DISP_DEBUG

    unsigned int *gpuData = ( ( unsigned int * ) baseAddr );
    short *sgpuData = ( ( short * ) baseAddr );

    lx0 = GETLEs16 ( &sgpuData[2] );
    ly0 = GETLEs16 ( &sgpuData[3] );
    lx1 = GETLEs16 ( &sgpuData[4] );
    ly1 = GETLEs16 ( &sgpuData[5] );

    if ( offsetline() ) return;

    bDrawTextured = FALSE;
    bDrawSmoothShaded = FALSE;
    SetRenderState ( GETLE32 ( &gpuData[0] ) );
    SetRenderMode ( GETLE32 ( &gpuData[0] ), FALSE );
    SetZMask4NT();

    vertex[0].c.lcol = gpuData[0] | 0xFF;
    //vertex[0].c.col.a = 0xFF;

    /* if(iOffscreenDrawing)
      {
       offsetPSXLine();
       if(bDrawOffscreen4())
        {
         InvalidateTextureAreaEx();
         drawPoly4F(gpuData[0]);
        }
      }
    */
//if(ClipVertexList4())
    glPRIMdrawFlatLine ( &vertex[0] );

    iDrawnSomething |= 0x1;
}

////////////////////////////////////////////////////////////////////////
// cmd: well, easiest command... not implemented
////////////////////////////////////////////////////////////////////////

static void primNI ( unsigned char *bA )
{
}

////////////////////////////////////////////////////////////////////////
// cmd func ptr table
////////////////////////////////////////////////////////////////////////

void ( *primTableJGx[256] ) ( unsigned char * ) =
{
    // 00
    primNI, primNI, primBlkFill, primNI, primNI, primNI, primNI, primNI,
    // 08
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 10
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 18
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 20
    primPolyF3, primPolyF3, primPolyF3, primPolyF3, primPolyFT3, primPolyFT3, primPolyFT3, primPolyFT3,
    // 28
    primPolyF4, primPolyF4, primPolyF4, primPolyF4, primPolyFT4, primPolyFT4, primPolyFT4, primPolyFT4,
    // 30
    primPolyG3, primPolyG3, primPolyG3, primPolyG3, primPolyGT3, primPolyGT3, primPolyGT3, primPolyGT3,
    // 38
    primPolyG4, primPolyG4, primPolyG4, primPolyG4, primPolyGT4, primPolyGT4, primPolyGT4, primPolyGT4,
    // 40
    primLineF2, primLineF2, primLineF2, primLineF2, primNI, primNI, primNI, primNI,
    // 48
    primLineFEx, primLineFEx, primLineFEx, primLineFEx, primLineFEx, primLineFEx, primLineFEx, primLineFEx,
    // 50
    primLineG2, primLineG2, primLineG2, primLineG2, primNI, primNI, primNI, primNI,
    // 58
    primLineGEx, primLineGEx, primLineGEx, primLineGEx, primLineGEx, primLineGEx, primLineGEx, primLineGEx,
    // 60
    primTileS, primTileS, primTileS, primTileS, primSprtS, primSprtS, primSprtS, primSprtS,
    // 68
    primTile1, primTile1, primTile1, primTile1, primNI, primNI, primNI, primNI,
    // 70
    primTile8, primTile8, primTile8, primTile8, primSprt8, primSprt8, primSprt8, primSprt8,
    // 78
    primTile16, primTile16, primTile16, primTile16, primSprt16, primSprt16, primSprt16, primSprt16,
    // 80
    primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage,
    // 88
    primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage,
    // 90
    primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage,
    // 98
    primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage,
    // a0
    primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage,
    // a8
    primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage,
    // b0
    primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage,
    // b8
    primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage,
    // c0
    primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage,
    // c8
    primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage,
    // d0
    primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage,
    // d8
    primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage,
    // e0
    primNI, cmdTexturePage, cmdTextureWindow, cmdDrawAreaStart, cmdDrawAreaEnd, cmdDrawOffset, cmdSTP, primNI,
    // e8
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // f0
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // f8
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI
};

////////////////////////////////////////////////////////////////////////
// cmd func ptr table for skipping
////////////////////////////////////////////////////////////////////////

void ( *primTableSkipGx[256] ) ( unsigned char * ) =
{
    // 00
    primNI, primNI, primBlkFill, primNI, primNI, primNI, primNI, primNI,
    // 08
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 10
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 18
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 20
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 28
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 30
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 38
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 40
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 48
    primLineFSkip, primLineFSkip, primLineFSkip, primLineFSkip, primLineFSkip, primLineFSkip, primLineFSkip, primLineFSkip,
    // 50
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 58
    primLineGSkip, primLineGSkip, primLineGSkip, primLineGSkip, primLineGSkip, primLineGSkip, primLineGSkip, primLineGSkip,
    // 60
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 68
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 70
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 78
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // 80
    primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage,
    // 88
    primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage,
    // 90
    primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage,
    // 98
    primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage, primMoveImage,
    // a0
    primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage,
    // a8
    primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage,
    // b0
    primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage,
    // b8
    primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage, primLoadImage,
    // c0
    primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage,
    // c8
    primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage,
    // d0
    primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage,
    // d8
    primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage, primStoreImage,
    // e0
    primNI, cmdTexturePage, cmdTextureWindow, cmdDrawAreaStart, cmdDrawAreaEnd, cmdDrawOffset, cmdSTP, primNI,
    // e8
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // f0
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI,
    // f8
    primNI, primNI, primNI, primNI, primNI, primNI, primNI, primNI
};

#endif // _IN_GPU_LIB
