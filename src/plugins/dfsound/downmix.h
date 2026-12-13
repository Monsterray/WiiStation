/* downmix.h -- the Mono output setting's stereo-to-mono mix (SoundOutput, Settings -> Audio).
 *
 * One function for both output drivers, so the CPU path (sdl.c) and the DSP path (cube.c)
 * play the same mono: M = (L + R) / 2, rounded down (an arithmetic shift). The sum of two
 * 16-bit samples fits in an int and half of it fits back in 16 bits, so there is nothing to
 * clip: full-scale L and R give full scale, never a wrapped sample.
 *
 * Where it runs: in each driver's feed, after the 44100 -> 48000 conversion (resample.c), so
 * the converter's history and the rate control see the same stereo stream in both modes.
 * Mono of the converted stream equals the conversion of the mono stream for Hold and Linear,
 * and for Cubic to within the converter's own rounding.
 *
 * No dependencies: tests/downmix_test.c includes it on the host. */
#ifndef DFSOUND_DOWNMIX_H
#define DFSOUND_DOWNMIX_H

static inline short downmix_sample(int l, int r)
{
	return (short)((l + r) >> 1);
}

/* frames stereo frames (L, R interleaved) at src -> frames mono samples at dst.
 * dst may equal src (each output lands at or before the input it came from). */
static inline void downmix_frames(short *dst, const short *src, int frames)
{
	int i;
	for (i = 0; i < frames; i++)
		dst[i] = downmix_sample(src[2 * i], src[2 * i + 1]);
}

#endif
