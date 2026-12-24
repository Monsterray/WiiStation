/* tex_epoch.h - which texture writes must wait for the GPU (gc_gl.c; host test: tests/tex_epoch_test.c).
 *
 * The GPU reads a texture from memory when it runs the draw, not when the draw is queued. An
 * epoch is the time between two GX_DrawDone: at a new one, every draw queued before is finished.
 * So a write is safe when no draw of the current epoch reads the texels it changes.
 *
 * A whole texture (new data, freed): safe when no draw of this epoch used the texture.
 *
 * A part of a texture that many small ones share (GlesGpu's 256x256 pages): the owner writes only
 * into space that no live sub-texture holds, and draws read only live ones. A queued draw can read
 * that space only if it was given up in this epoch, after a draw. Other draws from the page do not
 * matter. A new scene in Spyro 3 fills a few pages with 129 to 255 sub-textures, each drawn before
 * the next one is loaded: that was one GX_DrawDone each (issue #64), and is at most one for the lot. */
#ifndef TEX_EPOCH_H
#define TEX_EPOCH_H

typedef struct
{
    unsigned used;    /* epoch of the last draw that used the texture (0 = none) */
    unsigned freed;   /* epoch in which space was last given up after a draw had used the texture */
} tex_epoch;

static inline void tex_epoch_draw(tex_epoch *t, unsigned now)
{
    t->used = now;
}

static inline void tex_epoch_free_space(tex_epoch *t, unsigned now)
{
    if (t->used == now)
        t->freed = now;
}

/* must a rewrite or free of the whole texture wait? */
static inline int tex_epoch_whole_waits(const tex_epoch *t, unsigned now)
{
    return t->used == now;
}

/* must a write into space no live sub-texture holds wait? */
static inline int tex_epoch_part_waits(const tex_epoch *t, unsigned now)
{
    return t->freed == now;
}

#endif
