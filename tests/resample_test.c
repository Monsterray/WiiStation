/* resample_test.c: the output stage's rate control (src/plugins/dfsound/resample.c, resample_set_ppm), on the host.
 *
 * Why it exists: the A/B test method (Docs/testing/TEST_METHOD_DESIGN.md) cannot prove anything about the rate path. Gate builds always run the
 * resampler at the nominal ratio (SINC, resample_set_ppm never called), so a change to ANY line of src/plugins/dfsound/resample.c that only
 * matters at another ratio (`phase += SINC` for `phase += st`, the output bound `n < max_out`, the chunk size) gives identical gate
 * records. The scanner therefore calls every change in resample.c NOT PROVEN (cov_gate.py BYPASSED["src/plugins/dfsound/resample.c"] = None,
 * the whole file); this test is its real check: the same real resample.c, driven with a ppm that is not 0.
 * tests/menu_engine/run.sh also runs MUTANTS of resample.c through it (RESAMPLE_SRC below) and fails when one of them passes:
 * the output bound `n < 560`, the chunk size hard-coded to 527, `phase += SINC`, `st = SINC`.
 *
 * The test includes resample.c itself (not a copy). The heavy headers of the emulator core (psxcommon.h, wiiSXconfig.h) are
 * replaced by the few definitions resample.c uses; the test reads psxcommon.h and checks that SINC is still defined as it is
 * here. perf_prof.h (the no-op counters) and out.h are the real ones.
 *
 *     clang -std=c11 -Wall -Wextra -O2 -o resample_test tests/resample_test.c && resample_test <repo root>
 *
 * Checks, for each of the three conversion modes (Hold, Linear, Cubic):
 *   - ppm 0: 441000 input frames (10 s at 44100 Hz) give 480000 output frames (48000 Hz);
 *   - a positive ppm plays faster: fewer output frames, by the factor 1 / (1 + ppm / 1e6) (resample.h: "Positive plays faster");
 *   - a negative ppm plays slower: more output frames;
 *   - the clamp: +-25000 ppm is the limit (PPM_LIMIT: what the output buffer holds; the first version of this test showed the old +-50000 guard
 *     overflowed it below -32500), ppm beyond it changes nothing;
 *   - resample_reset() returns to the nominal ratio;
 *   - the count does not depend on how the input is cut into blocks (the phase carries across calls).
 * Exit: 0 pass, 1 a check failed, 2 the repository root is missing.
 */
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

/* what resample.c takes from the emulator core */
#define __PSXCOMMON_H__
#define WIISXCONFIG_H
typedef unsigned int u32;
#define PS_SPU_FREQ     44100
#define WII_SPU_FREQ    48000
#define SINC (((u32)1 << 16) * PS_SPU_FREQ / (WII_SPU_FREQ))
char soundResampler;
enum soundResampler { SOUND_RESAMPLE_HOLD = 0, SOUND_RESAMPLE_LINEAR, SOUND_RESAMPLE_CUBIC };

#ifndef RESAMPLE_SRC
#define RESAMPLE_SRC "../src/plugins/dfsound/resample.c"   /* run.sh: a mutant copy of it, with -I src/plugins/dfsound for its headers */
#endif
#include RESAMPLE_SRC

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static long out_frames;
static int sink_feed(void *data, int bytes) { (void)data; out_frames += bytes / 4; return 0; }
static int sink_init(void) { return 0; }
static void sink_finish(void) {}
static int sink_busy(void) { return 0; }
static struct out_driver sink = { "test", sink_init, sink_finish, sink_busy, sink_feed, 0 };
struct out_driver *out_current = &sink;
int iDisStereo;
void SetupSound(void) {}

#define SECONDS_IN 10
#define N_IN (44100 * SECONDS_IN)

static short in_buf[2 * 4096];

/* Output frames for N_IN input frames at ppm, the input cut into blocks of `block` frames */
static long run_stream(int mode, int ppm, int block)
{
    int left = N_IN, i;
    soundResampler = (char)mode;
    resample_reset();
    resample_set_ppm(ppm);
    out_frames = 0;
    for (i = 0; i < 4096; i++) { in_buf[2 * i] = (short)((i * 37) % 2000 - 1000); in_buf[2 * i + 1] = (short)(-in_buf[2 * i]); }
    while (left > 0) {
        int n = left > block ? block : left;
        resample_feed(in_buf, n);
        left -= n;
    }
    return out_frames;
}

/* the frames a 480000-frame stream (ppm 0) becomes when played (1 + ppm/1e6) times faster; the tolerance covers SINC's own
 * truncation (3 ppm) and the integer step */
static long expect(int ppm) { return (long)(480000.0 / (1.0 + ppm / 1e6) + 0.5); }
#define TOL 30

int main(int argc, char **argv)
{
    static const char *mname[3] = { "Hold", "Linear", "Cubic" };
    static const int ppms[] = { 1000, 5000, 25000, -1000, -5000, -25000 };
    int mode, k;

    if (argc < 2) { printf("usage: resample_test <repo root>\n"); return 2; }
    {   /* SINC as this test defines it is what the emulator defines */
        char path[1024], *txt;
        FILE *f;
        long n;
        snprintf(path, sizeof(path), "%s/src/core/psxcommon.h", argv[1]);
        f = fopen(path, "rb");
        if (!f) { printf("cannot read %s\n", path); return 2; }
        txt = (char *)malloc(1 << 20);
        n = (long)fread(txt, 1, (1 << 20) - 1, f);
        txt[n] = 0;
        fclose(f);
        CHECK(strstr(txt, "#define PS_SPU_FREQ     44100") && strstr(txt, "#define WII_SPU_FREQ    48000")
              && strstr(txt, "#define SINC (((u32)1 << 16) * PS_SPU_FREQ / (WII_SPU_FREQ))"),
              "psxcommon.h defines PS_SPU_FREQ/WII_SPU_FREQ/SINC differently from this test");
        free(txt);
    }

    for (mode = 0; mode < 3; mode++) {
        long base = run_stream(mode, 0, 4096), v;
        CHECK(labs(base - 480000) <= TOL, "%s: ppm 0: %ld output frames for %d input frames (want 480000)", mname[mode], base, N_IN);
        for (k = 0; k < (int)(sizeof(ppms) / sizeof(ppms[0])); k++) {
            v = run_stream(mode, ppms[k], 4096);
            CHECK(labs(v - expect(ppms[k])) <= TOL, "%s: ppm %+d: %ld output frames (want %ld +-%d)", mname[mode], ppms[k], v, expect(ppms[k]), TOL);
            CHECK(ppms[k] > 0 ? v < base : v > base, "%s: ppm %+d must %s the output (%ld vs %ld at ppm 0)", mname[mode], ppms[k],
                  ppms[k] > 0 ? "shorten" : "lengthen", v, base);
        }
        /* clamp: beyond +-25000 the result is the +-25000 one (the same integer step: equal counts) */
        CHECK(run_stream(mode, 1000000, 4096) == run_stream(mode, 25000, 4096), "%s: ppm +1000000 is not clamped to +25000", mname[mode]);
        CHECK(run_stream(mode, INT_MAX, 4096) == run_stream(mode, 25000, 4096), "%s: ppm INT_MAX is not clamped to +25000", mname[mode]);
        CHECK(run_stream(mode, -1000000, 4096) == run_stream(mode, -25000, 4096), "%s: ppm -1000000 is not clamped to -25000", mname[mode]);
        CHECK(run_stream(mode, INT_MIN, 4096) == run_stream(mode, -25000, 4096), "%s: ppm INT_MIN is not clamped to -25000", mname[mode]);
        /* the block cut does not change the count by more than the one frame a block boundary may round */
        v = run_stream(mode, 3000, 1);
        CHECK(labs(v - run_stream(mode, 3000, 4096)) <= 1, "%s: ppm 3000, blocks of 1 frame: %ld output frames, blocks of 4096: %ld", mname[mode], v,
              run_stream(mode, 3000, 4096));
        v = run_stream(mode, -3000, 777);
        CHECK(labs(v - run_stream(mode, -3000, 4096)) <= 1, "%s: ppm -3000, blocks of 777 frames: %ld output frames, blocks of 4096: %ld", mname[mode], v,
              run_stream(mode, -3000, 4096));
        /* reset: the nudge does not outlive the stream */
        soundResampler = (char)mode;
        resample_set_ppm(20000);
        resample_reset();
        out_frames = 0;
        {
            int left = N_IN;
            while (left > 0) { int n = left > 4096 ? 4096 : left; resample_feed(in_buf, n); left -= n; }
        }
        CHECK(labs(out_frames - 480000) <= TOL, "%s: after resample_reset the ratio is still nudged: %ld output frames (want 480000)", mname[mode], out_frames);
    }

    printf("%d checks failed: resample_test\n", fails);
    return fails ? 1 : 0;
}
