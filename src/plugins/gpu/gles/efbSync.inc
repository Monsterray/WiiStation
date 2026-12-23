/*
 * efbSync.inc -- keeping PlayStation VRAM (psxVuw) right where the GX renderer drew.
 *
 * Included by gpuPlugin.c after gpuTexture.c and before gpuPrim.c: one translation unit.
 *
 * THE PROBLEM. This plugin draws with GX into the EFB, not into psxVuw. A PlayStation game
 * can read what it drew: GP0 C0 (VRAM to CPU), GP0 80 (VRAM to VRAM), a texture page over a
 * frame it drew, and this plugin itself re-uploads VRAM into the EFB after a CPU image load
 * over the screen. For those, the drawn pixels must first be in psxVuw.
 *
 * THE MODEL (replaces gpuVramReadback.inc, 2026-09-27; see Docs/reference/EFB_SYNC.md).
 *  1. Who wrote each 16x16 VRAM tile last: efb_cpu[][] (image loads, fills, the software
 *     rasterizer, VRAM moves, merges) and efb_gx[][] (GX draws), stamped from one counter.
 *     gx > cpu means psxVuw is stale there and the pixels are in the EFB or a snapshot.
 *  2. The EFB holds one VRAM rectangle, "live": origin PSXDisplay.GDrawOffset -- the buffer
 *     being DRAWN, which is where P.E.Op.S. puts the EFB's origin (gpuDraw.c
 *     SetOGLDisplaySettings) -- and the display's size, through the viewport rRatioRect.
 *     The old tracker tied the EFB to the DISPLAYED buffer; a double-buffered game draws
 *     the other one, so its frames were filed under the wrong buffer (Ape Escape: pause
 *     screen blue, fades cut to black).
 *  3. Each GX primitive stamps the tiles of its own bounds (from its GP0 words, clipped to
 *     the drawing area and to live), so a game that uploads its pictures with the CPU and
 *     draws a little over them keeps the rest CPU-owned: stamping the whole drawing area
 *     made FF7's intro copy and convert the whole EFB on every one of its uploads.
 *  4. Snapshots keep EFB content that is about to be lost: at a present (the XFB copy may
 *     clear the EFB), before the drawing moves to another buffer, before the display
 *     geometry changes, and on demand for a read of live. An async GX copy to RAM, in GX
 *     command order, so a copy sees the EFB as it was when queued.
 *  5. efb_sync(rect) before any read of VRAM: for each tile with gx > cpu, take the pixels
 *     from the newest snapshot captured after that GX write (capturing live now if the
 *     tile is live's), then mark the tile in sync and invalidate the texture cache there.
 *
 * POLICY (efb_mode): the tile stamps are always kept (they cost a few stores per event).
 * Snapshots at presents cost a GX copy a frame, so they run when the game needs them:
 *  - database.c game fixes: FIX_EFB_SYNC_ON (Spyro, Ape Escape, Dino Crisis 2, Vagrant
 *    Story) or FIX_EFB_SYNC_OFF;
 *  - otherwise "auto": on from the first read that found GX pixels it could not recover
 *    (reads of live work without any history);
 *  - the setting EfbSync (0 auto, 1 always, 2 never) overrides both, for testing.
 */
#ifndef EFB_SYNC_INC
#define EFB_SYNC_INC

#include <string.h>

extern void RestoreDispCopyInfo(void);   /* gpuPlugin.c */

#define EFB_TILE   16
#define EFB_TX     (1024 / EFB_TILE)
#define EFB_TY     (512 / EFB_TILE)
#define EFB_SNAPS  4

/* A VRAM rectangle and where it lies in the EFB */
typedef struct {
    int x, y, w, h;          /* VRAM, halfwords */
    int vx, vy, vw, vh;      /* EFB viewport, pixels */
} EfbGeom;

typedef struct {
    void *pixels;            /* RGB565 texture of the whole EFB, MEM2 */
    unsigned char *z;        /* Z8 copy beside it (top 8 bits of depth: bit 15, GxMask exact), or NULL */
    int size, zsize, texW, texH;
    int zok;                 /* z holds this snapshot's depth */
    EfbGeom g;
    uint64_t seq;            /* stamp at capture: holds every GX write stamped before it */
    int valid;               /* complete and readable */
    int pending;             /* a GX copy into it is in flight */
} EfbSnap;

enum { EFB_MODE_AUTO = 0, EFB_MODE_ON = 1, EFB_MODE_OFF = 2 };

static uint64_t efb_seq;
static uint64_t efb_cpu[EFB_TY][EFB_TX];
static uint64_t efb_gx[EFB_TY][EFB_TX];
#ifdef PERF_PROF
/* probe: the last EFB_DRAWRING GX draw rects (VRAM, x1/y1 exclusive) and their seq */
#define EFB_DRAWRING 1024
typedef struct { int x0, y0, x1, y1; uint64_t seq; } EfbDrawRec;
static EfbDrawRec efb_drawring[EFB_DRAWRING];
static unsigned efb_drawring_n;
/* 1 = no GX draw since the oldest stale tile's last sync touches the rect (a pixel-exact
 * check would skip the capture), 0 = one does, -1 = the ring no longer reaches back */
static int efb_drawring_clear(int x, int y, int w, int h, uint64_t since)
{
    unsigned n = efb_drawring_n < EFB_DRAWRING ? efb_drawring_n : EFB_DRAWRING, i;
    int reached = efb_drawring_n < EFB_DRAWRING;
    for (i = 0; i < n; i++)
    {
        const EfbDrawRec *r = &efb_drawring[(efb_drawring_n - 1 - i) & (EFB_DRAWRING - 1)];
        if (r->seq <= since) { reached = 1; break; }   /* seqs only grow: older ones too */
        if (r->x0 < x + w && x < r->x1 && r->y0 < y + h && y < r->y1)
            return 0;
    }
    return reached ? 1 : -1;
}
#endif
/* Bit 15 (STP / mask) of synced pixels. GxMask 0 (exact, Docs/reference/STP_BIT15.md): per pixel, from
 * the EFB depth that opengx writes per pass (gc_gl.c OGX_ZC_SET), copied as Z8 with each
 * snapshot. GxMask 1 (the 5.14.0 heuristic): per tile, from the last GX primitive: the E6
 * set-mask bit, or for a textured primitive the texel's STP taken as set. A game that draws
 * one of its frames back as a semi-transparent texture blends only the texels with bit 15
 * (CTR's intro blur: 92% set in Soft's VRAM); the stale bit 0 made the blur opaque. */
static unsigned char efb_stp[EFB_TY][EFB_TX];
#define EFB_Z_SET(z) ((z) < 0x40)   /* Z8 of OGX_ZC_SET is 0x19; clear 0x7F, cleared 0xFF */
static inline unsigned char efb_snap_z(const unsigned char *z, int texW, int x, int y)
{   /* Z8 texels in 8x4 blocks of 32 bytes */
    return z[(((y >> 2) * ((texW + 7) >> 3) + (x >> 3)) << 5) + ((y & 3) << 3) + (x & 7)];
}
static EfbGeom  efb_live;
static int      efb_live_set;
static uint64_t efb_live_gx;          /* newest GX stamp inside live */
static uint64_t efb_live_saved;       /* stamp of the newest snapshot of live */
static int      efb_seq_is_gx;        /* the current stamp is a GX draw's: the next may share it */
static int      efb_live_foreign;     /* live was set while the EFB still held the other buffer's picture (front-buffer entry pending) */
static uint64_t efb_live_since;       /* the stamp counter when live was set: GX stamps above it are foreign when efb_live_foreign */
static EfbSnap  efb_snap[EFB_SNAPS];
static EfbSnap *efb_inflight;
static volatile int efb_inflight_done;
static u16      efb_token = 0x5100;
static int      efb_learned;          /* auto: a read needed history it did not have */
static int      efb_no_learn;         /* the read is the menu's picture (gpu_screenshot_sync): a miss teaches nothing */
static unsigned efb_misses;           /* GX tiles a read could not recover */
/* A stop for the menu waits for the game's next frame (gpu_menu_stop_wait, issue #19): snapshots
 * on until the displayed buffer can be pictured, at most EFB_PIC_WAIT_VBLANKS */
#define EFB_PIC_WAIT_VBLANKS 6
static int      efb_pic_wait;         /* vblanks left; 0 = not waiting */
static int      efb_pic_waited;       /* vblanks this wait has lasted (perf.log menustop:) */
static int      efb_pic_gaveup;       /* this stop waited its vblanks out: no second wait */
/* Texture pages (64 halfwords by 256 lines: 16 columns, 2 rows) holding a tile stamped GX
 * and not synced since: a textured primitive on a clean page costs one test */
static unsigned efb_page_dirty[2];

extern char efbSyncSetting;           /* settings: EfbSync 0 auto, 1 always, 2 never */
static int efb_last_merged;           /* pixels the last efb_sync() wrote, for the logs */

/* ---- policy --------------------------------------------------------------------------- */

extern int autoinput_dump_n;          /* PadWiiSX.c: "dump <vblank>" lines of this game */

static int efb_mode(void)
{
    if (efbSyncSetting == EFB_MODE_ON || efbSyncSetting == EFB_MODE_OFF)
        return efbSyncSetting;
    /* a scheduled VRAM dump shows what the game drew: a picture a present already cleared out of
     * the EFB is only in the history */
    if (autoinput_dump_n)
        return EFB_MODE_ON;
    /* the game fixes (database.c), read each time: they are set when the game is identified */
    if (dwActFixes & AUTO_FIX_EFB_SYNC_OFF)
        return EFB_MODE_OFF;
    if (dwActFixes & AUTO_FIX_VRAM_READBACK)
        return EFB_MODE_ON;
    return EFB_MODE_AUTO;
}

/* snapshots at presents and at buffer switches (and while a stop for the menu waits for a frame) */
static int efb_history_on(void)
{
    int m = efb_mode();
    return m == EFB_MODE_ON || (m == EFB_MODE_AUTO && (efb_learned || efb_pic_wait));
}

/* ---- geometry ------------------------------------------------------------------------- */

static void efb_geom_now(EfbGeom *g)
{
    g->x = PSXDisplay.GDrawOffset.x;
    g->y = PSXDisplay.GDrawOffset.y;
    g->w = PSXDisplay.DisplayEnd.x - PSXDisplay.DisplayPosition.x;
    g->h = PSXDisplay.DisplayEnd.y - PSXDisplay.DisplayPosition.y;
    g->vx = rRatioRect.left;
    g->vy = iResY - (rRatioRect.top + rRatioRect.bottom);
    g->vw = rRatioRect.right;
    g->vh = rRatioRect.bottom;
}

static int efb_geom_ok(const EfbGeom *g)
{
    return g->w > 0 && g->h > 0 && g->vw > 0 && g->vh > 0;
}

static int efb_geom_eq(const EfbGeom *a, const EfbGeom *b)
{
    return a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h &&
           a->vx == b->vx && a->vy == b->vy && a->vw == b->vw && a->vh == b->vh;
}

/* The origin of the buffer the EFB holds. That is GDrawOffset, except while the drawing area has
 * moved into the displayed buffer over an unshown picture (bFrontEnterPending): GDrawOffset is
 * then the displayed buffer, but the EFB still holds the picture drawn into the other one. */
static void efb_held_origin(int *x, int *y)
{
    if (bFrontEnterPending)
    {
        *x = PreviousPSXDisplay.DisplayPosition.x;
        *y = PreviousPSXDisplay.DisplayPosition.y;
    }
    else
    {
        *x = PSXDisplay.GDrawOffset.x;
        *y = PSXDisplay.GDrawOffset.y;
    }
}

/* GP0 02 (fill): does the rectangle reach the EFB? Exactly when it overlaps the buffer the EFB
 * holds (the display's size), however the game flips. A game that fills the displayed buffer
 * while it draws the other one (Micro Machines V3 moves its drawing area to the displayed buffer,
 * fills it, then flips with GP1 05) fills the next frame's buffer, not the picture in the EFB. */
enum { EFB_FILL_MISSES = 0, EFB_FILL_PART = 1, EFB_FILL_COVERS = 2 };
static int efb_fill_vs_draw_buffer(int x, int y, int w, int h)
{
    int gx, gy;
    const int gw = PSXDisplay.DisplayEnd.x - PSXDisplay.DisplayPosition.x;
    const int gh = PSXDisplay.DisplayEnd.y - PSXDisplay.DisplayPosition.y;
    efb_held_origin(&gx, &gy);
    if (gw <= 0 || gh <= 0 || x >= gx + gw || gx >= x + w || y >= gy + gh || gy >= y + h)
        return EFB_FILL_MISSES;
    return x <= gx && y <= gy && x + w >= gx + gw && y + h >= gy + gh
               ? EFB_FILL_COVERS : EFB_FILL_PART;
}

/* The EFB holds a buffer other than the displayed one (double buffering): the displayed
 * buffer is what the next frame will be drawn into */
static int efb_draws_other_than_displayed(void)
{
    int gx, gy;
    efb_held_origin(&gx, &gy);
    return gx != PSXDisplay.DisplayPosition.x || gy != PSXDisplay.DisplayPosition.y;
}

/* Tile range of a VRAM rect clipped to VRAM (no wrap: every caller clips first) */
static void efb_tiles(int x0, int y0, int x1, int y1, int *tx0, int *ty0, int *tx1, int *ty1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 1024) x1 = 1024;
    if (y1 > 512) y1 = 512;
    *tx0 = x0 / EFB_TILE; *ty0 = y0 / EFB_TILE;
    *tx1 = (x1 + EFB_TILE - 1) / EFB_TILE; *ty1 = (y1 + EFB_TILE - 1) / EFB_TILE;
}

/* ---- snapshots ------------------------------------------------------------------------ */

static void efb_copy_done(u16 token)
{
    if (efb_inflight && token == efb_token)
        efb_inflight_done = 1;
}

/* Publish a finished copy. wait: finish it now (a read needs it) */
static void efb_publish(int wait)
{
    EfbSnap *s = efb_inflight;

    if (!s)
        return;
    if (!efb_inflight_done)
    {
        if (!wait)
            return;
        { unsigned long long dd_t0_ = perf_now_ticks();
          GX_DrawDone();        /* the copy is before this in the command stream */
          PERF_ADD(gx_efb_dd_ticks, perf_now_ticks() - dd_t0_); }
        PERF_INC(gx_drawdone);
    }
    DCInvalidateRange(s->pixels, s->size);
    if (s->z && s->zok)
        DCInvalidateRange(s->z, s->zsize);
    s->pending = 0;
    s->valid = 1;
    efb_inflight = NULL;
    efb_inflight_done = 0;
}

/* The slot for a snapshot of g: the one already holding g, else the oldest */
static EfbSnap *efb_slot_for(const EfbGeom *g)
{
    EfbSnap *best = &efb_snap[0];
    int i;

    for (i = 0; i < EFB_SNAPS; i++)
        if (efb_snap[i].valid && efb_geom_eq(&efb_snap[i].g, g))
            return &efb_snap[i];
    for (i = 0; i < EFB_SNAPS; i++)
    {
        if (!efb_snap[i].valid && !efb_snap[i].pending)
            return &efb_snap[i];
        if (efb_snap[i].seq < best->seq)
            best = &efb_snap[i];
    }
    return best;
}

/* Copy the EFB, which holds live, to a snapshot of live. wait: complete before returning */
static int efb_capture_live(int wait)
{
    int copyW = (iResX + 15) & ~15;
    int copyH = (iResY + 1) & ~1;
    /* RGB565: every pixel at full colour. RGB5A3 stores a pixel whose EFB alpha is not
     * full with 4-bit colour, and this EFB's alpha varies per pixel: frames read back
     * came out speckled in the wrong hues (Ape Escape's pause) */
    int size = GX_GetTexBufferSize(copyW, copyH, GX_TF_RGB565, 0, GX_FALSE);
    int zsize = ogx_mask_exact ? GX_GetTexBufferSize(copyW, copyH, GX_TF_Z8, 0, GX_FALSE) : 0;
    EfbSnap *s;

    if (!efb_live_set || !efb_geom_ok(&efb_live))
        return 0;
    if (STATUSREG & GPUSTATUS_RGB24)      /* 24-bit frames are CPU uploads: psxVuw has them */
        return 0;
    efb_publish(1);                       /* one copy in flight at a time */

    s = efb_slot_for(&efb_live);
    if (!s->pixels || s->size < size)
    {
        void *buf = _mem2_malloc(size);
        if (!buf)
            return 0;
        if (s->pixels)
            _mem2_free(s->pixels);
        /* the block's last user may have left dirty lines: written back later, they would land on the GP's copy */
        DCInvalidateRange(buf, size);
        s->pixels = buf;
        s->size = size;
    }
    if (zsize > s->zsize)
    {
        if (s->z)
            _mem2_free(s->z);
        s->z = _mem2_malloc(zsize);
        s->zsize = s->z ? zsize : 0;
        if (s->z)
            DCInvalidateRange(s->z, zsize);
    }
    s->valid = 0;
    s->pending = 1;
    s->g = efb_live;
    s->seq = ++efb_seq;
    efb_seq_is_gx = 0;
    s->texW = copyW;
    s->texH = copyH;
    efb_live_saved = s->seq;

    efb_inflight = s;
    efb_inflight_done = 0;
    if (++efb_token == 0)
        ++efb_token;

    /* no deflicker or vertical filter: they would blur the pixels a game reads back */
    {   /* the mode on the TV: its EFB is multisampled with GxColor 2 (Docs/guide/GX_QUALITY.md) */
        GXRModeObj *m = gx_tv_mode();
        GX_SetCopyFilter(m ? m->aa : GX_FALSE, (m && m->aa) ? m->sample_pattern : NULL, GX_FALSE, NULL);
    }
    GX_SetTexCopySrc(0, 0, iResX, iResY);
    GX_SetTexCopyDst(copyW, copyH, GX_TF_RGB565, GX_FALSE);
    GX_CopyTex(MEM_K0_TO_K1(s->pixels), GX_FALSE);
    s->zok = 0;
    if (zsize && s->z)
    {   /* bit 15 per pixel: the depth's top byte (gc_gl.c OGX_ZC_SET) */
        GX_SetTexCopyDst(copyW, copyH, GX_TF_Z8, GX_FALSE);
        GX_CopyTex(MEM_K0_TO_K1(s->z), GX_FALSE);
        s->zok = 1;
        PERF_INC(efb_zcap);
    }
    GX_PixModeSync();
    GX_SetDrawSyncCallback(efb_copy_done);
    GX_SetDrawSync(efb_token);
    GX_Flush();
    RestoreDispCopyInfo();

    if (wait)
        efb_publish(1);
    return 1;
}

/* ---- stamps --------------------------------------------------------------------------- */

/* Tile columns per page: 64 / EFB_TILE = 4; tile rows per page: 256 / EFB_TILE = 16 */
static void efb_pages_mark(int tx0, int ty0, int tx1, int ty1)
{
    int px, py;
    for (py = ty0 / 16; py <= (ty1 - 1) / 16 && py < 2; py++)
        for (px = tx0 / 4; px <= (tx1 - 1) / 4 && px < 16; px++)
            efb_page_dirty[py] |= 1u << px;
}

/* After a sync: clear the pages of this tile range that have no stale tile left */
static void efb_pages_recheck(int tx0, int ty0, int tx1, int ty1)
{
    int px, py, tx, ty;
    for (py = ty0 / 16; py <= (ty1 - 1) / 16 && py < 2; py++)
        for (px = tx0 / 4; px <= (tx1 - 1) / 4 && px < 16; px++)
        {
            int stale = 0;
            if (!(efb_page_dirty[py] & (1u << px)))
                continue;
            for (ty = py * 16; ty < py * 16 + 16 && !stale; ty++)
                for (tx = px * 4; tx < px * 4 + 4; tx++)
                    if (efb_gx[ty][tx] > efb_cpu[ty][tx]) { stale = 1; break; }
            if (!stale)
                efb_page_dirty[py] &= ~(1u << px);
        }
}


/* A CPU-side write of psxVuw: an image load, a fill, the software rasterizer, a move */
static void efb_cpu_write(int x, int y, int w, int h)
{
    int tx0, ty0, tx1, ty1, tx, ty;

    if (w <= 0 || h <= 0)
        return;
    ++efb_seq;
    efb_seq_is_gx = 0;
    /* VRAM wraps: split at the right and bottom edges */
    if (x + w > 1024) { efb_cpu_write(0, y, x + w - 1024, h); w = 1024 - x; }
    if (y + h > 512)  { efb_cpu_write(x, 0, w, y + h - 512); h = 512 - y; }
    efb_tiles(x, y, x + w, y + h, &tx0, &ty0, &tx1, &ty1);
    for (ty = ty0; ty < ty1; ty++)
        for (tx = tx0; tx < tx1; tx++)
            efb_cpu[ty][tx] = efb_seq;
}

/* Before live changes (another buffer, another viewport): keep what the EFB holds */
static void efb_save_live_if_needed(void)
{
    if (efb_live_set && efb_live_gx > efb_live_saved && efb_history_on())
        efb_capture_live(0);
}

/* A GX primitive from the display list (gpuPlugin.c dispatcher), before it is drawn, with
 * its VRAM bounds (x1, y1 exclusive; the drawing area when unknown) */
static void efb_gx_draw(int x0, int y0, int x1, int y1, int stp)
{
    EfbGeom g;
    int tx0, ty0, tx1, ty1, tx, ty;

    efb_geom_now(&g);
    if (!efb_geom_ok(&g))
        return;
    if (!efb_live_set || !efb_geom_eq(&g, &efb_live))
    {
        efb_save_live_if_needed();
        efb_live = g;
        efb_live_set = 1;
#ifdef PERF_PROF
        g_perf.efb_live_geom[0] = g.x; g_perf.efb_live_geom[1] = g.y;
        g_perf.efb_live_geom[2] = g.w; g_perf.efb_live_geom[3] = g.h;
        g_perf.efb_live_geom[4] = PSXDisplay.DrawArea.y0; g_perf.efb_live_geom[5] = PSXDisplay.DrawArea.y1;
        g_perf.efb_live_changes++;
#endif
        efb_live_gx = 0;
        efb_live_saved = 0;
        /* The drawing area moved into the displayed buffer over an unshown picture drawn into the
         * other one (gpuDraw.c bFrontEnterPending): live now maps the displayed buffer, but the EFB
         * still holds that other picture until FrontModeEnter uploads the displayed buffer. What GX
         * draws until then stamps tiles whose EFB pixels are the other buffer's. */
        efb_live_foreign = bFrontEnterPending;
        if (efb_live_foreign)
        {
            efb_live_since = ++efb_seq;
            efb_seq_is_gx = 0;
        }
    }
    /* within the drawing area (inclusive end) and within live */
    if (x0 < PSXDisplay.DrawArea.x0) x0 = PSXDisplay.DrawArea.x0;
    if (y0 < PSXDisplay.DrawArea.y0) y0 = PSXDisplay.DrawArea.y0;
    if (x1 > PSXDisplay.DrawArea.x1 + 1) x1 = PSXDisplay.DrawArea.x1 + 1;
    if (y1 > PSXDisplay.DrawArea.y1 + 1) y1 = PSXDisplay.DrawArea.y1 + 1;
    if (x0 < g.x) x0 = g.x;
    if (y0 < g.y) y0 = g.y;
    if (x1 > g.x + g.w) x1 = g.x + g.w;
    if (y1 > g.y + g.h) y1 = g.y + g.h;
    if (x1 <= x0 || y1 <= y0)
        return;
    if (!efb_seq_is_gx)
    {
        ++efb_seq;
        efb_seq_is_gx = 1;
    }
#ifdef PERF_PROF
    {   /* probe: the rects GX drew, for efb_sync's "would a pixel-exact check skip this" */
        EfbDrawRec *r = &efb_drawring[efb_drawring_n++ & (EFB_DRAWRING - 1)];
        r->x0 = x0; r->y0 = y0; r->x1 = x1; r->y1 = y1; r->seq = efb_seq;
    }
#endif
    efb_tiles(x0, y0, x1, y1, &tx0, &ty0, &tx1, &ty1);
    for (ty = ty0; ty < ty1; ty++)
        for (tx = tx0; tx < tx1; tx++)
        {
            efb_gx[ty][tx] = efb_seq;
            efb_stp[ty][tx] = (unsigned char)stp;
        }
    efb_live_gx = efb_seq;
    efb_pages_mark(tx0, ty0, tx1, ty1);
}

/* ---- the events the plugin reports ---------------------------------------------------- */

/* A present, before the copy to the XFB (which may clear the EFB) */
static void efb_present(void)
{
    efb_publish(0);
    efb_live_foreign = 0;   /* what the EFB holds is what the TV gets */
    if (efb_live_set && efb_live_gx > efb_live_saved && efb_history_on())
        efb_capture_live(0);
    /* vramio C4: a present; a = history kept (snapshots), b = a read has missed pixels */
    perf_vram_event(0xC4, efb_live.x, efb_live.y, efb_live.w, efb_live.h,
                    efb_history_on(), efb_misses != 0);
}

/* FrontModeEnter (gpuPrim.c), before it uploads the displayed buffer into the EFB. Primitives
 * drawn since the drawing area moved into the displayed buffer were GX's by the stamps, but the
 * EFB under them was the other buffer's picture (efb_live_foreign): a snapshot of it would be
 * filed under the displayed buffer's rectangle and its tiles merged into VRAM, and the upload
 * would send them to the TV (Ape Escape's CRT turn-on: the first strip is a line of no width,
 * 1x5 pixels, two tiles, and the lab scene showed through the black as a 16x32 rectangle).
 * Those stamps are dropped: VRAM, uploaded next, is the truth for the displayed buffer. */
static void efb_front_enter_drop(void)
{
    int tx, ty;

    if (!efb_live_foreign)
        return;
    efb_live_foreign = 0;
    for (ty = 0; ty < EFB_TY; ty++)
        for (tx = 0; tx < EFB_TX; tx++)
            if (efb_gx[ty][tx] > efb_live_since && efb_gx[ty][tx] > efb_cpu[ty][tx])
                efb_gx[ty][tx] = efb_cpu[ty][tx];
    if (efb_live_gx > efb_live_since)
        efb_live_gx = efb_live_saved;
    efb_pages_recheck(0, 0, EFB_TX, EFB_TY);
}

/* The CPU stopped (GL_flip05Drop): the menu draws into the EFB next. What GX drew into live since its
 * last snapshot is copied now, history or not, so a read from the menu (a save state's picture, a
 * screenshot) or after it finds it in that snapshot: a copy of live then would take the menu's pixels
 * into VRAM. */
static void efb_before_stop(void)
{
    if (efb_live_set && efb_live_gx > efb_live_saved && efb_mode() != EFB_MODE_OFF)
        efb_capture_live(1);
}

/* The display's size or position mapping is about to change (GP1 05-08, resolution) */
static void efb_before_geometry_change(void)
{
    PERF_TIME(flip_geom_ticks, efb_save_live_if_needed());   /* gpuflip: geom_us */
}

/* Before a read of VRAM rect (x,y,w,h): put the GX-drawn pixels there into psxVuw.
 * Returns the pixels written. */
/* A capture of part of live: the EFB under VRAM rect [rx0,rx1) x [ry0,ry1) only, into a small
 * buffer of its own, finished before returning. efb_sync merges from it for the tiles it holds.
 * A full capture copies the whole EFB (640x480, plus its depth with GxMask exact): about 1 ms
 * of GP time on a Wii, and CTR's Tiger Temple read 8x32 strips it had just drawn ~50 times a
 * frame, 1-3 pixels each (62,000 full copies in 7000 vblanks, 61 s of a 143 s run). Any scale:
 * the copy keeps live's mapping, moved to where it starts. Only for a rect under a quarter of
 * live; efb_live_saved is not advanced, so what this did not copy is still captured when it is
 * read. efb_mini_cov: the VRAM tiles it serves. 0 = not done (use a full one). */
static EfbSnap efb_mini;
static int efb_mini_cov[4];   /* x0, y0, x1, y1 */

static int efb_capture_rect(int rx0, int ry0, int rx1, int ry1)
{
    const EfbGeom *g = &efb_live;
    int ex0, ey0, ex1, ey1, ax0, ay0, cw, ch, size, zsize;
    int cx0 = rx0, cy0 = ry0, cx1 = rx1, cy1 = ry1;   /* the tiles asked for, before clipping */

    if (!efb_live_set || !efb_geom_ok(g) || g->w <= 0 || g->h <= 0)
        return 0;
    if (STATUSREG & GPUSTATUS_RGB24)
        return 0;
    if (rx0 < g->x) rx0 = g->x;
    if (ry0 < g->y) ry0 = g->y;
    if (rx1 > g->x + g->w) rx1 = g->x + g->w;
    if (ry1 > g->y + g->h) ry1 = g->y + g->h;
    if (rx1 <= rx0 || ry1 <= ry0)
        return 0;
    if ((rx1 - rx0) * (ry1 - ry0) * 4 > g->w * g->h)
        return 0;                          /* a big read: a full capture serves it as well */
    /* the snapshot mapping (tx = vx + nx * vw / w), and one texel more at the far side */
    ex0 = g->vx + ((rx0 - g->x) * g->vw) / g->w;
    ey0 = g->vy + ((ry0 - g->y) * g->vh) / g->h;
    ex1 = g->vx + ((rx1 - g->x) * g->vw + g->w - 1) / g->w + 1;
    ey1 = g->vy + ((ry1 - g->y) * g->vh + g->h - 1) / g->h + 1;
    if (ex0 < 0) ex0 = 0;
    if (ey0 < 0) ey0 = 0;
    if (ex1 > iResX) ex1 = iResX;
    if (ey1 > iResY) ey1 = iResY;
    if (ex1 <= ex0 || ey1 <= ey0)
        return 0;
    ax0 = ex0 & ~7;                        /* Z8 blocks are 8x4, RGB565 4x4; copies start even */
    ay0 = ey0 & ~3;
    cw = ((ex1 - ax0) + 7) & ~7;
    ch = ((ey1 - ay0) + 3) & ~3;
    if (ax0 + cw > iResX) cw = ((iResX - ax0) + 1) & ~1;
    if (ay0 + ch > iResY) ch = ((iResY - ay0) + 1) & ~1;
    if (cw <= 0 || ch <= 0)
        return 0;
    size = GX_GetTexBufferSize(cw, ch, GX_TF_RGB565, 0, GX_FALSE);
    zsize = ogx_mask_exact ? GX_GetTexBufferSize(cw, ch, GX_TF_Z8, 0, GX_FALSE) : 0;
    if (efb_mini.size < size)
    {
        void *buf = _mem2_malloc(size);
        if (!buf)
            return 0;
        if (efb_mini.pixels)
            _mem2_free(efb_mini.pixels);
        DCInvalidateRange(buf, size);      /* as efb_capture_live */
        efb_mini.pixels = buf;
        efb_mini.size = size;
    }
    if (efb_mini.zsize < zsize)
    {
        if (efb_mini.z)
            _mem2_free(efb_mini.z);
        efb_mini.z = _mem2_malloc(zsize);
        efb_mini.zsize = efb_mini.z ? zsize : 0;
        if (efb_mini.z)
            DCInvalidateRange(efb_mini.z, zsize);
    }
#if PERF_PROF_GPUSPLIT
    unsigned long long mt0_ = perf_now_ticks(), mt1_;
#endif
    efb_publish(1);                        /* a full copy in flight first (one at a time) */
#if PERF_PROF_GPUSPLIT
    mt1_ = perf_now_ticks();
    g_perf.efb_mini_ticks[1] += mt1_ - mt0_;   /* waiting for a full copy in flight */
#endif
    {
        GXRModeObj *m = gx_tv_mode();
        GX_SetCopyFilter(m ? m->aa : GX_FALSE, (m && m->aa) ? m->sample_pattern : NULL, GX_FALSE, NULL);
    }
    GX_SetTexCopySrc(ax0, ay0, cw, ch);
    GX_SetTexCopyDst(cw, ch, GX_TF_RGB565, GX_FALSE);
    GX_CopyTex(MEM_K0_TO_K1(efb_mini.pixels), GX_FALSE);
    efb_mini.zok = 0;
    if (zsize && efb_mini.z)
    {
        GX_SetTexCopyDst(cw, ch, GX_TF_Z8, GX_FALSE);
        GX_CopyTex(MEM_K0_TO_K1(efb_mini.z), GX_FALSE);
        efb_mini.zok = 1;
        PERF_INC(efb_zcap);
    }
#if PERF_PROF_GPUSPLIT
    g_perf.efb_mini_ticks[2] += perf_now_ticks() - mt1_;   /* setting up and queueing the copies */
    mt1_ = perf_now_ticks();
#endif
    GX_PixModeSync();
    { unsigned long long dd_t0_ = perf_now_ticks();
      GX_DrawDone();
      PERF_ADD(gx_efb_dd_ticks, perf_now_ticks() - dd_t0_); }
    PERF_INC(gx_drawdone);
#if PERF_PROF_GPUSPLIT
    g_perf.efb_mini_ticks[3] += perf_now_ticks() - mt1_;   /* the stall: the GPU drains */
#endif
    RestoreDispCopyInfo();
    DCInvalidateRange(efb_mini.pixels, size);
    if (efb_mini.zok)
        DCInvalidateRange(efb_mini.z, zsize);
    /* live's geometry, its EFB origin moved to the copy's corner */
    efb_mini.g = *g;
    efb_mini.g.vx = g->vx - ax0;
    efb_mini.g.vy = g->vy - ay0;
    efb_mini_cov[0] = cx0;
    efb_mini_cov[1] = cy0;
    efb_mini_cov[2] = cx1;
    efb_mini_cov[3] = cy1;
    efb_mini.texW = cw;
    efb_mini.texH = ch;
    efb_mini.seq = ++efb_seq;
    efb_seq_is_gx = 0;
    efb_mini.valid = 1;
    efb_mini.pending = 0;
    PERF_INC(efb_mini_calls);
#if PERF_PROF_GPUSPLIT
    g_perf.efb_mini_ticks[0] += perf_now_ticks() - mt0_;   /* the whole partial capture */
#endif
    return 1;
}

/* who called efb_sync, for the capture counts: 1 texture read (CheckVRamRead), 2 off-screen
 * soft draw, 3 outside the plugin, 4 present upload, 5 GP0 C0, 6 GP0 80 move; 0 other */
static int efb_sync_from;
static int efb_sync(int x, int y, int w, int h)
{
    int tx0, ty0, tx1, ty1, tx, ty, merged = 0, stale = 0, need_live = 0, missed = 0;
    int ix0 = 1024, iy0 = 512, ix1 = 0, iy1 = 0;   /* what was merged, for the texture cache */
    int nx0 = 64, ny0 = 32, nx1 = 0, ny1 = 0;      /* the tiles that need live (efb_capture_rect) */

    efb_last_merged = 0;
    if (w <= 0 || h <= 0 || efb_mode() == EFB_MODE_OFF)
        return 0;
    if (x + w > 1024 || y + h > 512)   /* a wrapped read: each part on its own */
    {
        int a = x + w > 1024 ? 1024 - x : w, b = y + h > 512 ? 512 - y : h;
        merged = efb_sync(x, y, a, b);
        if (x + w > 1024) merged += efb_sync(0, y, x + w - 1024, b);
        if (y + h > 512) merged += efb_sync(x, 0, a, y + h - 512);
        if (x + w > 1024 && y + h > 512) merged += efb_sync(0, 0, x + w - 1024, y + h - 512);
        efb_last_merged = merged;
        return merged;
    }
    efb_publish(0);
    efb_tiles(x, y, x + w, y + h, &tx0, &ty0, &tx1, &ty1);

    /* what is stale, and whether live's EFB must be copied for it */
    for (ty = ty0; ty < ty1; ty++)
        for (tx = tx0; tx < tx1; tx++)
            if (efb_gx[ty][tx] > efb_cpu[ty][tx])
            {
                stale++;
                /* live only for pixels this read asks for that live can hold: GX draws are
                 * clipped to live, so a tile on live's edge (CTR's 216-line picture shares tile
                 * row 208-223 with strips at 216+ that it reads as textures) needs no copy of
                 * live for the part outside it. That edge cost a full EFB copy per read: ~50 a
                 * frame, 61 s of a 143 s Tiger Temple run on the bench Wii. */
                if (efb_live_set && efb_gx[ty][tx] > efb_live_saved &&
                    max(tx * EFB_TILE, max(x, efb_live.x)) < min((tx + 1) * EFB_TILE, min(x + w, efb_live.x + efb_live.w)) &&
                    max(ty * EFB_TILE, max(y, efb_live.y)) < min((ty + 1) * EFB_TILE, min(y + h, efb_live.y + efb_live.h)))
                {
                    need_live = 1;
                    if (tx < nx0) nx0 = tx;
                    if (ty < ny0) ny0 = ty;
                    if (tx + 1 > nx1) nx1 = tx + 1;
                    if (ty + 1 > ny1) ny1 = ty + 1;
                }
            }
    if (!stale)
        return 0;
#ifdef PERF_PROF
    if (need_live)
    {   /* probe: would a pixel-exact check (the draw rects since the oldest stale tile's last
         * sync) have found nothing drawn over this read? (efbexact:) */
        uint64_t since = ~(uint64_t)0;
        int r;
        for (ty = ty0; ty < ty1; ty++)
            for (tx = tx0; tx < tx1; tx++)
                if (efb_gx[ty][tx] > efb_cpu[ty][tx] && efb_cpu[ty][tx] < since)
                    since = efb_cpu[ty][tx];
        r = efb_drawring_clear(x, y, w, h, since);
        g_perf.efb_exact[r < 0 ? 2 : r]++;
    }
#endif
    efb_mini.valid = 0;
    if (need_live && efb_capture_rect(nx0 * EFB_TILE, ny0 * EFB_TILE, nx1 * EFB_TILE, ny1 * EFB_TILE))
    {
#ifdef PERF_PROF
        /* probe: who asked for each partial capture, and how big the read was (efbmini:) */
        int a = w * h;
        g_perf.efb_mini_by[efb_sync_from & 7]++;
        g_perf.efb_mini_area[a <= 4 ? 0 : a <= 16 ? 1 : a <= 64 ? 2 : a <= 256 ? 3 : a <= 4096 ? 4 : 5]++;
#endif
    }
    else if (need_live)
    {
        PERF_TIME(efb_cap_ticks, efb_capture_live(1));
        PERF_INC(efb_cap_calls);
#ifdef PERF_PROF
        g_perf.efb_cap_by[efb_sync_from & 7]++;
#endif
    }
    else
        efb_publish(1);

    for (ty = ty0; ty < ty1; ty++)
        for (tx = tx0; tx < tx1; tx++)
        {
            const EfbSnap *best = NULL;
            int i, px, py, px0, py0, px1, py1;
            unsigned short stp = efb_stp[ty][tx] ? 0x8000 : 0;

            if (efb_gx[ty][tx] <= efb_cpu[ty][tx])
                continue;
            if (efb_mini.valid && efb_mini.seq >= efb_gx[ty][tx] &&
                tx * EFB_TILE >= efb_mini_cov[0] && (tx + 1) * EFB_TILE <= efb_mini_cov[2] &&
                ty * EFB_TILE >= efb_mini_cov[1] && (ty + 1) * EFB_TILE <= efb_mini_cov[3])
                best = &efb_mini;
            else
            for (i = 0; i < EFB_SNAPS; i++)
                if (efb_snap[i].valid && efb_snap[i].seq >= efb_gx[ty][tx] &&
                    (!best || efb_snap[i].seq > best->seq) &&
                    tx * EFB_TILE < efb_snap[i].g.x + efb_snap[i].g.w &&
                    (tx + 1) * EFB_TILE > efb_snap[i].g.x &&
                    ty * EFB_TILE < efb_snap[i].g.y + efb_snap[i].g.h &&
                    (ty + 1) * EFB_TILE > efb_snap[i].g.y)
                    best = &efb_snap[i];
            if (!best)
            {
                missed++;
                continue;
            }
            /* The whole tile, then it is in sync. Pixels outside the snapshot stay: GX draws are
             * clipped to live, which is what snapshots hold, so those were never GX's (the
             * right edge of a 368-wide display leaves most of its last tile outside) */
            px0 = tx * EFB_TILE; py0 = ty * EFB_TILE; px1 = px0 + EFB_TILE; py1 = py0 + EFB_TILE;
            if (best->g.vw == best->g.w && best->g.vh == best->g.h)
            {
                /* A snapshot at VRAM's own scale (the usual case): texel = pixel + offset, so
                 * the tile is clipped to the snapshot once and read row by row. The same pixels
                 * as the scaled path below, without its two divides and bounds checks per
                 * pixel: FF7's logos merge 58,000 pixels a frame, 9 ms on a Wii. */
                int ox = best->g.vx - best->g.x, oy = best->g.vy - best->g.y;
                int qx0 = max(px0, max(best->g.x, -ox)), qx1 = min(px1, min(best->g.x + best->g.w, best->texW - ox));
                int qy0 = max(py0, max(best->g.y, -oy)), qy1 = min(py1, min(best->g.y + best->g.h, best->texH - oy));
                for (py = qy0; py < qy1; py++)
                {
                    unsigned short *d = &psxVuw[(py << 10) + qx0];
                    /* this line's rows: RGB565 in 4x4 blocks, Z8 in 8x4 blocks, 32 bytes a block
                     * (ReadGXRGB5A3PixelRaw, efb_snap_z with the row worked out once) */
                    const unsigned char *cr = (const unsigned char *)best->pixels +
                        ((((py + oy) >> 2) * (best->texW >> 2)) << 5) + (((py + oy) & 3) << 3);
                    const unsigned char *zr = best->zok ? best->z + ((((py + oy) >> 2) * ((best->texW + 7) >> 3)) << 5)
                                                          + (((py + oy) & 3) << 3) : NULL;
                    for (px = qx0; px < qx1; px++, d++)
                    {
                        int tx = px + ox;
                        unsigned short c = *(const unsigned short *)(cr + ((tx >> 2) << 5) + ((tx & 3) << 1));
                        c = (unsigned short)((c >> 11) | (((c >> 6) & 0x1F) << 5) | ((c & 0x1F) << 10));
                        if (zr)
                            c |= EFB_Z_SET(zr[((tx >> 3) << 5) + (tx & 7)]) ? 0x8000 : 0;
                        else
                            c |= stp;
                        PUTLE16(d, c);
                    }
                }
                if (qx1 > qx0 && qy1 > qy0)
                {
                    int mx0 = max(qx0, x), mx1 = min(qx1, x + w), my0 = max(qy0, y), my1 = min(qy1, y + h);
                    if (mx1 > mx0 && my1 > my0)
                        merged += (mx1 - mx0) * (my1 - my0);
                }
            }
            else
            {
                /* A snapshot at another scale (CTR: 512 VRAM pixels on 640 EFB pixels): the
                 * snapshot's mapping (tx = vx + nx * vw / w), worked out once per column and
                 * row of the tile (32 divides) instead of twice per pixel (512); the same
                 * pixels. Tiger Temple's two short slow spots read ~23,500 frame pixels a
                 * vblank; this loop was the unexplained ~5 ms of their 8.8 ms extra on the
                 * bench Wii (2026-10-20). sx/sy: -1 = outside the snapshot. */
                int colx[EFB_TILE], rowy[EFB_TILE], i;
                for (i = 0; i < EFB_TILE; i++)
                {
                    int nx = px0 + i - best->g.x, ny = py0 + i - best->g.y, t;
                    colx[i] = rowy[i] = -1;
                    if (nx >= 0 && nx < best->g.w)
                    {
                        t = best->g.vx + (nx * best->g.vw) / best->g.w;
                        if (t >= 0 && t < best->texW)
                            colx[i] = t;
                    }
                    if (ny >= 0 && ny < best->g.h)
                    {
                        t = best->g.vy + (ny * best->g.vh) / best->g.h;
                        if (t >= 0 && t < best->texH)
                            rowy[i] = t;
                    }
                }
                for (py = py0; py < py1; py++)
                {
                    int sy = rowy[py - py0];
                    const unsigned char *cr, *zr;
                    if (sy < 0)
                        continue;
                    /* RGB565 in 4x4 blocks, Z8 in 8x4 blocks, 32 bytes a block (as above) */
                    cr = (const unsigned char *)best->pixels + ((((sy >> 2) * (best->texW >> 2)) << 5) + ((sy & 3) << 3));
                    zr = best->zok ? best->z + ((((sy >> 2) * ((best->texW + 7) >> 3)) << 5) + ((sy & 3) << 3)) : NULL;
                    for (px = px0; px < px1; px++)
                    {
                        int sx = colx[px - px0];
                        unsigned short c;
                        if (sx < 0)
                            continue;
                        c = *(const unsigned short *)(cr + ((sx >> 2) << 5) + ((sx & 3) << 1));
                        c = (unsigned short)((c >> 11) | (((c >> 6) & 0x1F) << 5) | ((c & 0x1F) << 10));
                        /* psxVuw is in PlayStation byte order (little-endian) on this big-endian
                         * CPU; bit 15 from the depth, or from the tile's primitive (efb_stp) */
                        if (zr)
                            c |= EFB_Z_SET(zr[((sx >> 3) << 5) + (sx & 7)]) ? 0x8000 : 0;
                        else
                            c |= stp;
                        PUTLE16(&psxVuw[(py << 10) + px], c);
                        if (px >= x && px < x + w && py >= y && py < y + h)
                            merged++;
                    }
                }
            }
            efb_cpu[ty][tx] = efb_gx[ty][tx];
            if (px0 < ix0) ix0 = px0;
            if (py0 < iy0) iy0 = py0;
            if (px1 > ix1) ix1 = px1;
            if (py1 > iy1) iy1 = py1;
        }
    if (ix1 > ix0)
    {
        ogx_inv_src = 5;
        InvalidateTextureArea(ix0, iy0, ix1 - ix0, iy1 - iy0);
    }
    efb_pages_recheck(tx0, ty0, tx1, ty1);
    if (missed)
    {
        efb_misses += missed;
        if (efb_mode() == EFB_MODE_AUTO && !efb_learned && !efb_no_learn)
            efb_learned = 1;   /* from now on, keep the history this read did not have */
    }
    /* vramio C1: a = tiles that were stale, b = tiles no snapshot could fill;
     * C2: a = percent of the read rect written, b = live had to be copied for it */
    perf_vram_event(0xC1, x, y, w, h, stale, missed);
    perf_vram_event(0xC2, x, y, w, h, w * h ? (int)(100u * (unsigned)merged / (unsigned)(w * h)) : 0, need_live);
    efb_last_merged = merged;
    return merged;
}

/* Would efb_sync(x, y, w, h) miss tiles now? Nothing is copied or marked: a tile GX drew is
 * recoverable when a snapshot (finished or in flight) taken after its last GX write covers it,
 * or when it lies in live (a read copies live on demand, and efb_before_stop copies it at a
 * stop). Mini captures are not counted: efb_sync drops them first. */
static int efb_would_miss(int x, int y, int w, int h)
{
    int tx0, ty0, tx1, ty1, tx, ty, i;

    if (w <= 0 || h <= 0 || efb_mode() == EFB_MODE_OFF)
        return 0;
    if (x + w > 1024 || y + h > 512)   /* a wrapped rect: each part on its own, as efb_sync */
    {
        int a = x + w > 1024 ? 1024 - x : w, b = y + h > 512 ? 512 - y : h;
        return efb_would_miss(x, y, a, b) ||
               (x + w > 1024 && efb_would_miss(0, y, x + w - 1024, b)) ||
               (y + h > 512 && efb_would_miss(x, 0, a, y + h - 512)) ||
               (x + w > 1024 && y + h > 512 && efb_would_miss(0, 0, x + w - 1024, y + h - 512));
    }
    efb_tiles(x, y, x + w, y + h, &tx0, &ty0, &tx1, &ty1);
    for (ty = ty0; ty < ty1; ty++)
        for (tx = tx0; tx < tx1; tx++)
        {
            int ok = 0;
            if (efb_gx[ty][tx] <= efb_cpu[ty][tx])
                continue;
            if (efb_live_set &&
                tx * EFB_TILE < efb_live.x + efb_live.w && (tx + 1) * EFB_TILE > efb_live.x &&
                ty * EFB_TILE < efb_live.y + efb_live.h && (ty + 1) * EFB_TILE > efb_live.y)
                continue;
            for (i = 0; i < EFB_SNAPS && !ok; i++)
                ok = (efb_snap[i].valid || efb_snap[i].pending) && efb_snap[i].seq >= efb_gx[ty][tx] &&
                     tx * EFB_TILE < efb_snap[i].g.x + efb_snap[i].g.w &&
                     (tx + 1) * EFB_TILE > efb_snap[i].g.x &&
                     ty * EFB_TILE < efb_snap[i].g.y + efb_snap[i].g.h &&
                     (ty + 1) * EFB_TILE > efb_snap[i].g.y;
            if (!ok)
                return 1;
        }
    return 0;
}

/* A textured primitive is about to sample (SetRenderMode, gpuPrim.c): if the texels it
 * reads lie where GX drew -- a game using one of its frames as a texture -- sync them.
 * The rect is the primitive's UV bounds in VRAM halfwords (4-bit texels are a quarter of
 * one, 8-bit a half), or the whole page under a texture window. */
static void efb_sync_texture(void)
{
    int shift = GlobalTextTP == 0 ? 2 : (GlobalTextTP == 1 ? 1 : 0);
    int x0 = GlobalTextAddrX, y0 = GlobalTextAddrY, x1, y1, i, px, py = y0 >> 8;
    unsigned cols;

    if (py > 1)
        return;
    /* the page columns this texture page spans: 1 (4-bit), 2 (8-bit), 4 (15-bit) */
    px = x0 >> 6;
    cols = ((1u << (4 >> shift)) - 1u) << px;
    if (!(efb_page_dirty[py] & cols))
        return;
    if (bUsingTWin)
    {
        x1 = x0 + (256 >> shift);
        y1 = y0 + 256;
    }
    else
    {
        int u0 = 255, u1 = 0, v0 = 255, v1 = 0;
        for (i = 0; i < 4; i++)
        {
            if (gl_ux[i] < u0) u0 = gl_ux[i];
            if (gl_ux[i] > u1) u1 = gl_ux[i];
            if (gl_vy[i] < v0) v0 = gl_vy[i];
            if (gl_vy[i] > v1) v1 = gl_vy[i];
        }
        x1 = x0 + (u1 >> shift) + 1;
        y1 = y0 + v1 + 1;
        x0 += u0 >> shift;
        y0 += v0;
    }
    /* a texture taken from the buffer not on screen, a third of the display or more: its
     * picture is source material for the game, not a frame for the TV (Ape Escape's CRT turn-on
     * draws strips of the new scene, sampled from the buffer it drew it in, into the displayed
     * buffer: FrontModeEnter). Not a small part of it: Spyro 3's cinematics sample a 256x40
     * strip of the other buffer (a title bar) and draw into the displayed one, and there the
     * hidden picture is the one to show. */
    if (!PSXDisplay.RGB24 &&
        3 * (x1 - x0) * (y1 - y0) >= (PSXDisplay.DisplayEnd.x - PSXDisplay.DisplayPosition.x) *
                                      (PSXDisplay.DisplayEnd.y - PSXDisplay.DisplayPosition.y) &&
        x0 < PreviousPSXDisplay.DisplayEnd.x && x1 > PreviousPSXDisplay.DisplayPosition.x &&
        y0 < PreviousPSXDisplay.DisplayEnd.y && y1 > PreviousPSXDisplay.DisplayPosition.y &&
        !(x0 < PSXDisplay.DisplayEnd.x && x1 > PSXDisplay.DisplayPosition.x &&
          y0 < PSXDisplay.DisplayEnd.y && y1 > PSXDisplay.DisplayPosition.y))
        bHiddenRead = TRUE;
    efb_sync_from = 7;
#ifdef PERF_PROF
    {   /* probe: the texture mode of the reads that needed a partial capture (efbmini: mode) */
        uint32_t before = g_perf.efb_mini_by[7];
        efb_sync(x0, y0, x1 - x0, y1 - y0);
        if (g_perf.efb_mini_by[7] != before)
        {
            int qx, qy;
            g_perf.efb_mini_mode[GlobalTextTP & 3]++;
            if (DrawSemiTrans)
                g_perf.efb_texrd[0]++;
            /* the texels it then samples: bit 15 set, and 0x0000 (a transparent texel) */
            for (qy = y0; qy < y1 && qy < 512; qy++)
                for (qx = x0; qx < x1 && qx < 1024; qx++)
                {
                    unsigned short t = GETLE16(&psxVuw[(qy << 10) + qx]);
                    g_perf.efb_texrd[1]++;
                    if (t & 0x8000) g_perf.efb_texrd[2]++;
                    if (!t) g_perf.efb_texrd[3]++;
                }
        }
    }
#else
    efb_sync(x0, y0, x1 - x0, y1 - y0);
#endif
    efb_sync_from = 0;
}

static void efb_reset(void)
{
    MIRROR_OFF(7);
    int i;

    efb_publish(1);
    for (i = 0; i < EFB_SNAPS; i++)
    {
        efb_snap[i].valid = 0;
        efb_snap[i].pending = 0;
        efb_snap[i].seq = 0;
    }
    memset(efb_cpu, 0, sizeof(efb_cpu));
    memset(efb_gx, 0, sizeof(efb_gx));
    memset(efb_stp, 0, sizeof(efb_stp));
    efb_seq = 0;
    efb_live_set = 0;
    efb_live_gx = efb_live_saved = 0;
    efb_seq_is_gx = 0;
    efb_learned = 0;
    efb_pic_wait = efb_pic_gaveup = 0;
    efb_misses = 0;
    efb_page_dirty[0] = efb_page_dirty[1] = 0;
}

#endif /* EFB_SYNC_INC */
