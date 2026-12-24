/* tile_rgb5a3.h - a sub-texture upload's texels into the GX's 4x4 blocks (gc_gl.c; host test:
 * tests/tile_rgb5a3_test.c).
 *
 * The source has 4 bytes a texel; the halfword at offset 2 is the PS1's 1555 color. The output is
 * RGB5A3, and there are two of them: the opaque copy and the semi-transparent copy.
 *   0                               0 in both (a hole)
 *   semi-transparent draw, STP 0    the semi-transparent copy (bit 15 set, the GX's "opaque"), 0 in the other
 *   everything else                 the opaque copy (bit 15 set), 0 in the other
 *
 * A block is 32 bytes, one cache line, and nearly all blocks are written whole. Two things made
 * the texel-by-texel loop slow (issue #64): the first store into each block missed the cache and
 * read the line from memory only to overwrite it (7 times the cost of a claimed line in MEM2,
 * where the textures are), and each texel had four to five branches. So a whole block claims its
 * lines with dcbz and does two texels at a time without a branch. */
#ifndef TILE_RGB5A3_H
#define TILE_RGB5A3_H

#include <stdint.h>
#include <string.h>

/* what the copies hold: the returned bits */
#define TEX_TYPE_1  0x1   /* the semi-transparent copy has texels */
#define TEX_TYPE_2  0x2   /* the opaque copy has texels */
#define TEX_TYPE_D0 0x4   /* GxMask exact: the data texels are all STP 0 (a one-class screen upload) */

/* Make a line that is about to be overwritten whole present in the cache without reading it. */
static inline void tile_claim_line(void *line)
{
#ifdef __powerpc__
    __asm__ volatile ("dcbz 0,%0" : : "r" (line) : "memory");
#else
    (void)line;
#endif
}

/* Two texels, the first in the upper half: one store on the Wii. */
static inline void tile_put_two(uint16_t *out, uint32_t two)
{
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    memcpy(out, &two, 4);
#else
    out[0] = two >> 16;
    out[1] = two;
#endif
}

/* One whole block; semi is written only with semiFlg. Two texels share a 32-bit word, one in each
 * half; no step carries from one half into the other. */
static inline __attribute__((always_inline))
unsigned tile_whole_block(const unsigned char *src, unsigned srcPitch, uint16_t *opq, uint16_t *semi, int semiFlg)
{
    uint32_t anyOpq = 0, anySemi = 0;
    unsigned y, x;

    for (y = 0; y < 4; y++, src += srcPitch)
        for (x = 0; x < 4; x += 2, opq += 2) {
            const uint16_t *s = (const uint16_t *)(src + x * 4);
            uint32_t two = ((uint32_t)s[1] << 16) | s[3];
            /* bit 15 set in each half that is not 0: 0x7fff + 1..0x7fff reaches it, 0x7fff + 0 does not */
            uint32_t out = two | (((two & 0x7fff7fffu) + 0x7fff7fffu) & 0x80008000u);
            if (semiFlg) {
                uint32_t stp = two & 0x80008000u;
                uint32_t keep = stp | (stp - (stp >> 15));      /* 0xffff in each half with STP 1 */
                uint32_t half = out & ~keep;
                out &= keep;
                anySemi |= half;
                tile_put_two(semi, half);
                semi += 2;
            }
            anyOpq |= out;
            tile_put_two(opq, out);
        }
    return (anySemi ? TEX_TYPE_1 : 0) | (anyOpq ? TEX_TYPE_2 : 0);
}

/* A block the rectangle covers only in part: its first w x h texels. The others are left alone, or
 * set to 0 with padZero. */
static inline unsigned tile_part_block(const unsigned char *src, unsigned srcPitch, uint16_t *opq, uint16_t *semi,
                                       int semiFlg, unsigned w, unsigned h, int padZero)
{
    unsigned type = 0, i;

    for (i = 0; i < 16; i++) {
        unsigned x = i & 3, y = i >> 2, texel = 0, isSemi;
        if (x < w && y < h)
            texel = *(const uint16_t *)(src + y * srcPitch + x * 4 + 2);
        else if (!padZero)
            continue;
        isSemi = semiFlg && !(texel & 0x8000);
        if (texel) {
            type |= isSemi ? TEX_TYPE_1 : TEX_TYPE_2;
            texel |= 0x8000;
        }
        opq[i] = isSemi ? 0 : texel;
        if (semi)
            semi[i] = isSemi ? texel : 0;
    }
    return type;
}

/* Tile width x height texels (src: rows of `width` texels) into the block at dst of a texture
 * texWidth wide, and into the same place of its semi-transparent copy. semi may be NULL when
 * semiFlg is 0: no texel can go there. Returns the TEX_TYPE bits.
 *
 * lcBand: the output is a locked-cache band, whose blocks go out whole. So the texels past the
 * rectangle are set to 0 (else the result would depend on what the band held before), and no line
 * is claimed: the band never misses. In a texture they are left alone; the reservation is rounded
 * up to blocks, so they are this sub-texture's own padding, never a neighbor's texel. */
static inline int tile_rgb5a3(const unsigned char *src, void *dst, void *semi, int semiFlg,
                              unsigned width, unsigned height, unsigned texWidth, int lcBand)
{
    const unsigned srcPitch = width * 4;
    const unsigned rowTexels = ((texWidth + 3) & ~3u) * 4;      /* one row of blocks in the texture */
    const int claim = !lcBand && !(((uintptr_t)dst | (uintptr_t)semi) & 31);
    uint16_t *opqRow = (uint16_t *)dst, *semiRow = (uint16_t *)semi;
    unsigned type = 0, y, x;

    for (y = 0; y < height; y += 4, src += srcPitch * 4, opqRow += rowTexels) {
        const unsigned h = height - y;
        for (x = 0; x < width; x += 4) {
            const unsigned char *s = src + x * 4;
            uint16_t *o = opqRow + x * 4;
            uint16_t *t = semiRow ? semiRow + x * 4 : 0;
            if (h < 4 || width - x < 4) {
                type |= tile_part_block(s, srcPitch, o, t, semiFlg, width - x, h, lcBand);
                continue;
            }
            if (claim) {
                tile_claim_line(o);
                if (t)
                    tile_claim_line(t);
            }
            if (semiFlg) {
                type |= tile_whole_block(s, srcPitch, o, t, 1);
            } else {
                if (t)
                    memset(t, 0, 32);
                type |= tile_whole_block(s, srcPitch, o, t, 0);
            }
        }
        if (semiRow)
            semiRow += rowTexels;
    }
    return type;
}

#endif
