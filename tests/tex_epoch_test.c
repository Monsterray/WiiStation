/* tex_epoch_test.c - deps/opengx/tex_epoch.h: which texture writes wait for the GPU.
 *
 *     cc -O2 -o tex_epoch_test tests/tex_epoch_test.c && ./tex_epoch_test
 *
 * A model of GlesGpu's shared texture pages with the slowest possible GPU: a queued draw reads its
 * texels only at the next GX_DrawDone. A write to texels that a queued draw still reads is an error.
 * Random draws, uploads, frees and rewrites check that the rules never allow one, and the same
 * sequence with a rule that never waits must find some (the model can see the fault). Then the exact
 * number of waits for the cases the rule is for. */
#include <stdio.h>
#include <string.h>
#include "../deps/opengx/tex_epoch.h"

enum { PAGES = 4, SLOTS = 32 };
enum rule { RULE_NEVER, RULE_WHOLE, RULE_PART };   /* what a sub-upload does; RULE_WHOLE = before #64 */

static struct {
    tex_epoch epoch[PAGES];
    unsigned char live[PAGES][SLOTS];     /* a sub-texture holds this space */
    unsigned char queued[PAGES][SLOTS];   /* a queued draw reads it */
    unsigned now, waits, faults;
    enum rule rule;
} m;

static unsigned seed;

static void start(enum rule rule)
{
    memset(&m, 0, sizeof m);
    m.now = 1;
    m.rule = rule;
    seed = 20261224;
}

static void wait_if(int waits)
{
    if (!waits)
        return;
    memset(m.queued, 0, sizeof m.queued);
    m.now++;
    m.waits++;
}

static void draw(int p, int s)
{
    tex_epoch_draw(&m.epoch[p], m.now);
    m.queued[p][s] = 1;
}

static void upload(int p, int s)
{
    wait_if(m.rule == RULE_PART  ? tex_epoch_part_waits(&m.epoch[p], m.now) :
            m.rule == RULE_WHOLE ? tex_epoch_whole_waits(&m.epoch[p], m.now) : 0);
    m.faults += m.queued[p][s];
    m.live[p][s] = 1;
}

static void free_slot(int p, int s)
{
    m.live[p][s] = 0;
    tex_epoch_free_space(&m.epoch[p], m.now);
}

static void free_page(int p)
{
    memset(m.live[p], 0, SLOTS);
    tex_epoch_free_space(&m.epoch[p], m.now);
}

/* new data for the whole texture, as glTexImage2D and glDeleteTextures */
static void rewrite(int p)
{
    int s;
    wait_if(m.rule != RULE_NEVER && tex_epoch_whole_waits(&m.epoch[p], m.now));
    for (s = 0; s < SLOTS; s++)
        m.faults += m.queued[p][s];
    memset(m.live[p], 0, SLOTS);
}

static unsigned rnd(unsigned n)
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) % n;
}

static void random_run(enum rule rule)
{
    int i;
    start(rule);
    for (i = 0; i < 2000000; i++) {
        int p = rnd(PAGES), s = rnd(SLOTS), op = rnd(1000);
        if (op < 2)
            rewrite(p);
        else if (op < 5)
            free_page(p);
        else if (op < 60 && m.live[p][s])
            free_slot(p, s);
        else if (m.live[p][s])
            draw(p, s);
        else if (op < 300) {
            upload(p, s);
            draw(p, s);
        }
    }
}

/* a scene is on the screen, its textures are dropped, and the new ones load one by one, each drawn
 * before the next is loaded: the waits that takes */
static unsigned new_scene(enum rule rule, int freed)
{
    int p, s;
    start(rule);
    for (p = 0; p < PAGES; p++)
        for (s = 0; s < SLOTS / 2; s++) {
            upload(p, s);
            draw(p, s);
        }
    if (freed)
        for (p = 0; p < PAGES; p++)
            free_page(p);
    m.waits = 0;
    for (p = 0; p < PAGES; p++)
        for (s = freed ? 0 : SLOTS / 2; s < SLOTS; s++) {
            upload(p, s);
            draw(p, s);
        }
    return m.waits;
}

static int bad;
static void check(const char *what, unsigned got, unsigned want)
{
    if (got != want) {
        printf("tex_epoch_test: %s: got %u, want %u\n", what, got, want);
        bad++;
    }
}

int main(void)
{
    unsigned part, whole;

    random_run(RULE_NEVER);
    if (!m.faults) { printf("tex_epoch_test: the model does not see a missing wait\n"); bad++; }
    random_run(RULE_WHOLE);
    whole = m.waits;
    check("faults, whole-texture rule", m.faults, 0);
    random_run(RULE_PART);
    part = m.waits;
    check("faults, freed-space rule", m.faults, 0);

    check("new scene over the old one", new_scene(RULE_PART, 1), 1);
    check("... faults", m.faults, 0);
    check("new scene in space never used", new_scene(RULE_PART, 0), 0);
    /* every upload waited but the first of each page */
    check("new scene, the rule before", new_scene(RULE_WHOLE, 1), PAGES * (SLOTS - 1));

    /* space freed before any draw of this epoch used the page: later draws read other space */
    start(RULE_PART);
    upload(0, 0); upload(0, 1);
    free_slot(0, 0);
    draw(0, 1);
    upload(0, 0);
    check("freed, then drawn", m.waits, 0);

    if (!bad)
        printf("tex_epoch_test: OK (random run: %u waits, %u with the whole-texture rule)\n", part, whole);
    return bad != 0;
}
