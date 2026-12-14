/* The RAM hashes of the per-vblank signature (perf_prof.c vsig_take, vsig_NN.bin). Plain C with no
 * libogc, so tests/vsig_hash_test.c checks them on the host.
 *
 *   ram   FNV-1a 32 (offset basis 2166136261, prime 16777619) over every 8th u32 of the 2 MiB RAM
 *         (words 0, 8, 16, ...): the VSG1..VSG5 field, unchanged, so old and new runs compare on it.
 *   ramw  every u32 of the RAM (VSG6/VSG7). Four lanes; word pair k (words 2k, 2k+1) goes to lane k % 4:
 *             h = rotl32((h ^ w0) * VSIG_K + w1, VSIG_ROT)
 *         lanes start at VSIG_LANE0 + lane; the result is fmix32 (MurmurHash3's finalizer) of FNV-1a over
 *         the four lane states. Every step is a bijection of h for fixed words, of w0 for fixed h and w1, and
 *         of w1 for fixed h and w0 (VSIG_K is odd), and the end is a bijection of each lane: so a change in
 *         any ONE word, any number of its bits, always changes ramw. Changes in several words collide by
 *         chance only (about 2^-32 per comparison). The constant fits mulli's 16-bit immediate: Broadway's
 *         multiplier finishes early on it. A lane step costs about as much as the DMA that feeds it
 *         (perf_prof.c VSIG_BENCH: the stream with the lanes alone 2.08 ms, with ram too 2.37 ms).
 *   ramf  FNV-1a 32 over every u32 (the gate preset's VSG5 field, unchanged).
 *
 * The hash is fed in chunks (vsig_hash_words) of any multiple of 8 words, in address order. */
#ifndef WIISTATION_VSIG_HASH_H
#define WIISTATION_VSIG_HASH_H

#include <stdint.h>

#define VSIG_FNV_BASIS 2166136261u
#define VSIG_FNV_PRIME 16777619u
#define VSIG_K         0x6A09u        /* odd, < 0x8000: mulli */
#define VSIG_ROT       13
#define VSIG_LANE0     0x9E3779B9u
#define VSIG_RAM_BYTES 0x200000u

typedef struct {
	uint32_t ram;       /* FNV-1a, every 8th word */
	uint32_t lane[4];   /* ramw's lanes */
	uint32_t ramf;      /* FNV-1a, every word (only when vsig_hash_words is asked for it) */
} vsig_hash_t;

void vsig_hash_init(vsig_hash_t *s);
/* n: a multiple of 8. full: also ramf (the gate preset; a serial multiply per word, about 4x the rest) */
void vsig_hash_words(vsig_hash_t *s, const uint32_t *w, unsigned n, int full);
uint32_t vsig_hash_ramw(const vsig_hash_t *s);

#endif
