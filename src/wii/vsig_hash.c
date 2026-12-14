/* The per-vblank signature's RAM hashes: definitions in vsig_hash.h. */
#include "vsig_hash.h"

static inline uint32_t rotl32(uint32_t x, int r) { return (x << r) | (x >> (32 - r)); }

#define STEP(h, a, b) h = rotl32(((h) ^ (a)) * VSIG_K + (b), VSIG_ROT)

void vsig_hash_init(vsig_hash_t *s)
{
	int i;
	s->ram = s->ramf = VSIG_FNV_BASIS;
	for (i = 0; i < 4; i++)
		s->lane[i] = VSIG_LANE0 + (uint32_t)i;
}

void vsig_hash_words(vsig_hash_t *s, const uint32_t *w, unsigned n, int full)
{
	uint32_t r = s->ram, a = s->lane[0], b = s->lane[1], c = s->lane[2], d = s->lane[3];
	unsigned i;
	for (i = 0; i < n; i += 8, w += 8) {
		r = (r ^ w[0]) * VSIG_FNV_PRIME;
		STEP(a, w[0], w[1]);
		STEP(b, w[2], w[3]);
		STEP(c, w[4], w[5]);
		STEP(d, w[6], w[7]);
	}
	s->ram = r;
	s->lane[0] = a; s->lane[1] = b; s->lane[2] = c; s->lane[3] = d;
	if (full) {
		uint32_t f = s->ramf;
		w -= n;
		for (i = 0; i < n; i++)
			f = (f ^ w[i]) * VSIG_FNV_PRIME;
		s->ramf = f;
	}
}

uint32_t vsig_hash_ramw(const vsig_hash_t *s)
{
	uint32_t h = VSIG_FNV_BASIS;
	int i;
	for (i = 0; i < 4; i++)
		h = (h ^ s->lane[i]) * VSIG_FNV_PRIME;
	h ^= h >> 16; h *= 0x85EBCA6Bu;   /* fmix32 */
	h ^= h >> 13; h *= 0xC2B2AE35u;
	h ^= h >> 16;
	return h;
}
