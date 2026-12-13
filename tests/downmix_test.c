/* downmix_test.c: the Mono output setting's mix (src/plugins/dfsound/downmix.h), on the host.
 *
 * Both output drivers play mono through this one header (sdl.c writes M to both channels, cube.c fills a VOICE_MONO16
 * ring), so a wrong mix here is wrong on both. Checks:
 *   - M = floor((L + R) / 2) for every pair of a dense sweep and a million random pairs (the reference in 64-bit);
 *   - no clipping and no wrap: M lies between L and R, full-scale L = R gives full scale (32767, -32768);
 *   - rounding is downward, the same for negative sums (an arithmetic shift, not C's truncating /);
 *   - downmix_frames gives one sample per stereo frame, in order, and works in place (dst == src).
 * tests/menu_engine/run.sh also builds MUTANTS of downmix.h (DOWNMIX_H below) and fails when one of them passes.
 *
 *     cc -std=c11 -Wall -Wextra -O2 -o downmix_test tests/downmix_test.c && ./downmix_test
 * Exit: 0 pass, 1 a check failed.
 */
#include <stdio.h>
#include <stdlib.h>

#ifdef DOWNMIX_H
#include DOWNMIX_H
#else
#include "../src/plugins/dfsound/downmix.h"
#endif

static int fails;

static void check(int ok, const char *what, long a, long b, long got, long want)
{
	if (!ok && fails++ < 10)
		printf("FAIL %s: L=%ld R=%ld got %ld want %ld\n", what, a, b, got, want);
}

static long ref(long l, long r)
{
	long s = l + r;                            /* floor(s / 2) for either sign */
	return s >= 0 ? s / 2 : -((-s + 1) / 2);
}

static unsigned rng = 12345u;
static int rnd16(void)
{
	rng = rng * 1103515245u + 12345u;
	return (int)(short)(rng >> 8);
}

int main(void)
{
	long l, r;
	int i;
	unsigned n = 0;

	/* a dense sweep, the edges included */
	for (l = -32768; l <= 32767; l += 257)
		for (r = -32768; r <= 32767; r += 263) {
			long m = downmix_sample((int)l, (int)r);
			check(m == ref(l, r), "sweep", l, r, m, ref(l, r));
			check(m >= (l < r ? l : r) && m <= (l > r ? l : r), "between L and R", l, r, m, ref(l, r));
			n++;
		}
	for (i = 0; i < 1000000; i++) {
		int a = rnd16(), b = rnd16();
		long m = downmix_sample(a, b);
		check(m == ref(a, b), "random", a, b, m, ref(a, b));
		n++;
	}
	/* full scale, mixed signs, odd negative sums */
	{
		static const int c[][3] = { { 32767, 32767, 32767 }, { -32768, -32768, -32768 }, { 32767, -32768, -1 },
		                            { -1, -2, -2 }, { -3, 0, -2 }, { 1, 2, 1 }, { 0, 0, 0 }, { 32767, 32766, 32766 } };
		for (i = 0; i < (int)(sizeof c / sizeof c[0]); i++) {
			long m = downmix_sample(c[i][0], c[i][1]);
			check(m == c[i][2], "edge", c[i][0], c[i][1], m, c[i][2]);
			n++;
		}
	}
	/* frames: order, count, in place */
	{
		short st[2 * 64], mono[64], inplace[2 * 64];
		for (i = 0; i < 2 * 64; i++)
			st[i] = inplace[i] = (short)rnd16();
		mono[63] = 0x5A5A;
		downmix_frames(mono, st, 63);              /* 63 frames: the 64th sample is untouched */
		for (i = 0; i < 63; i++)
			check(mono[i] == ref(st[2 * i], st[2 * i + 1]), "frames", st[2 * i], st[2 * i + 1], mono[i], ref(st[2 * i], st[2 * i + 1]));
		check(mono[63] == 0x5A5A, "frames writes past its count", 0, 0, mono[63], 0x5A5A);
		downmix_frames(inplace, inplace, 64);
		for (i = 0; i < 64; i++)
			check(inplace[i] == ref(st[2 * i], st[2 * i + 1]), "in place", st[2 * i], st[2 * i + 1], inplace[i], ref(st[2 * i], st[2 * i + 1]));
		n += 128;
	}

	printf("%s: downmix %u checks, %d failed\n", fails ? "FAIL" : "ok", n, fails);
	return fails ? 1 : 0;
}
