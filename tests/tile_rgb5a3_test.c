/* Host test of deps/opengx/tile_rgb5a3.h: the block tiler against the texel-by-texel loop it replaced (kept here
 * only), on every size from 1 to 256, all four mask-bit and hole mixes, both semi-transparency flags, both edge
 * rules, wider textures and unaligned outputs. Same bytes in both copies, nothing outside the rectangle's blocks,
 * same TEX_TYPE bits. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../deps/opengx/tile_rgb5a3.h"

#define MAX_SIDE 256
#define GUARD    64
#define OUT_SIZE ((MAX_SIDE + 32) * MAX_SIDE * 2 + 2 * GUARD)

/* The old loop (gc_gl.c, _ogx_scramble_4b_sub), word for word but for its types. */
static int old_tiler(const unsigned char *src, void *dst, void *semiTransDst, unsigned short semiTransFlg,
                     unsigned width, unsigned height, unsigned oldWidth, int padZero)
{
    unsigned he, wi, blockHe, blockWi;
    unsigned char *p = dst, *semiTransP = semiTransDst;
    int oldWidthBlock = (oldWidth + 3) >> 2, newWidthBlock = (width + 3) >> 2, textureType = 0;

    for (he = 0; he < height; he += 4) {
        for (wi = 0; wi < width; wi += 4)
            for (blockHe = 0; blockHe < 4; blockHe++)
                for (blockWi = 0; blockWi < 4; blockWi++) {
                    if ((wi + blockWi) >= width || (he + blockHe) >= height) {
                        if (padZero) {
                            *(unsigned short *)p = 0;
                            *(unsigned short *)semiTransP = 0;
                        }
                    } else {
                        unsigned short tmpPixel =
                            *(const unsigned short *)(src + ((wi + blockWi) + ((he + blockHe) * width)) * 4 + 2);
                        if (tmpPixel == 0) {
                            *(unsigned short *)semiTransP = 0;
                            *(unsigned short *)p = 0;
                        } else if (semiTransFlg && (tmpPixel & 0x8000) == 0) {
                            *(unsigned short *)semiTransP = tmpPixel | 0x8000;
                            *(unsigned short *)p = 0;
                            textureType |= TEX_TYPE_1;
                        } else {
                            *(unsigned short *)semiTransP = 0;
                            *(unsigned short *)p = tmpPixel | 0x8000;
                            textureType |= TEX_TYPE_2;
                        }
                    }
                    p += 2;
                    semiTransP += 2;
                }
        p += (oldWidthBlock - newWidthBlock) * 32;
        semiTransP += (oldWidthBlock - newWidthBlock) * 32;
    }
    return textureType;
}

static unsigned rnd(void)
{
    static unsigned s = 1;
    s = s * 1103515245u + 12345u;
    return s >> 8;
}

/* The mixes of texels: what decides the branches of the old loop. */
enum { MIX_ANY, MIX_EDGE_VALUES, MIX_HOLES, MIX_STP0, MIX_STP1, MIX_COUNT };

static unsigned short texel(int mix)
{
    static const unsigned short edge[] = { 0x0000, 0x0001, 0x7fff, 0x8000, 0x8001, 0xffff, 0x4000, 0xc000 };
    switch (mix) {
    case MIX_EDGE_VALUES: return edge[rnd() & 7];
    case MIX_HOLES:       return 0;
    case MIX_STP0:        return rnd() & 0x7fff;
    case MIX_STP1:        return rnd() | 0x8000;
    default:              return rnd();
    }
}

static _Alignas(32) unsigned char src[MAX_SIDE * MAX_SIDE * 4];
static _Alignas(32) unsigned char want[2][OUT_SIZE], got[2][OUT_SIZE];

/* One upload through both. align: bytes the outputs are off a cache line. */
static int check(unsigned w, unsigned h, unsigned texW, int mix, int semiFlg, int lcBand, unsigned align)
{
    unsigned i, at = GUARD + align;
    int a, b, semiOk;

    for (i = 0; i < w * h; i++) {
        *(unsigned short *)(src + i * 4) = rnd();       /* the half the tiler must not use */
        *(unsigned short *)(src + i * 4 + 2) = texel(mix);
    }
    memset(want, 0xa5, sizeof want);
    memset(got, 0xa5, sizeof got);
    a = old_tiler(src, want[0] + at, want[1] + at, semiFlg, w, h, texW, lcBand);
    b = tile_rgb5a3(src, got[0] + at, got[1] + at, semiFlg, w, h, texW, lcBand);
    semiOk = !memcmp(want[1], got[1], OUT_SIZE);
    if (a != b || memcmp(want[0], got[0], OUT_SIZE) || !semiOk)
        goto bad;
    if (!semiFlg) {     /* no semi-transparent copy: the opaque one is the same */
        memset(got, 0xa5, sizeof got);
        b = tile_rgb5a3(src, got[0] + at, NULL, 0, w, h, texW, lcBand);
        if (a != b || memcmp(want[0], got[0], OUT_SIZE))
            goto bad;
    }
    return 0;
bad:
    printf("tile_rgb5a3_test: %ux%u in %u, mix %d, semi %d, band %d, align %u: type %d, want %d\n",
           w, h, texW, mix, semiFlg, lcBand, align, b, a);
    return 1;
}

int main(void)
{
    unsigned n = 0, bad = 0, w, h, i;

    for (w = 1; w <= MAX_SIDE && bad < 10; w++)             /* every width and every height */
        for (i = 0; i < 4; i++) {
            bad += check(w, 1 + rnd() % 12, MAX_SIDE, MIX_ANY, i & 1, i >> 1, 0);
            bad += check(1 + rnd() % 12, w, MAX_SIDE, MIX_ANY, i & 1, i >> 1, 0);
            n += 2;
        }
    for (w = 1; w <= 9 && bad < 10; w++)                    /* every small size, every mix */
        for (h = 1; h <= 9; h++)
            for (i = 0; i < MIX_COUNT * 4; i++, n++)
                bad += check(w, h, w + rnd() % 24, i >> 2, i & 1, (i >> 1) & 1, 0);
    for (i = 0; i < 1500 && bad < 10; i++, n++) {
        w = 1 + rnd() % MAX_SIDE;
        h = 1 + rnd() % MAX_SIDE;
        bad += check(w, h, w + rnd() % (MAX_SIDE + 1 - w), rnd() % MIX_COUNT, rnd() & 1, rnd() & 1,
                     (rnd() & 3) ? 0 : (rnd() & 15) * 2);
    }
    if (!bad)
        printf("tile_rgb5a3_test: OK (%u uploads)\n", n);
    return bad != 0;
}
