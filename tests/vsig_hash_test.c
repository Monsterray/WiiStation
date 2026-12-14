/* Host test: the per-vblank signature's RAM hashes (src/wii/vsig_hash.c) and the locked-cache stream that
 * feeds them on the Wii (src/wii/lc.c lc_stream, here with a DMA that is a memcpy).
 *
 *   1. ram is the old loop's value (FNV-1a over every 8th word): VSG2..VSG5 runs and VSG6 runs compare on it.
 *   2. The same RAM gives the same hashes however it is cut into chunks, and through lc_stream with the
 *      cache free (LockedCache=0: 4 KiB chunks) and behind both regions (LockedCache=3: 2 KiB chunks).
 *   3. Every single-bit flip changes ramw: every bit of the first 64 words and of the last 64, and 20000
 *      random (word, bit) pairs; ram changes for the 8th words only. Single-word changes of any width too.
 *   4. 20000 random two-word changes: ramw never collides (a chance of about 2^-17 for all of them together).
 *   5. Known answers: a fixed RAM pattern's ram / ramw / ramf, pinned (tests/vsig_format_test.py computes the
 *      same values from the definition in vsig_hash.h, in Python).
 *   cc -Itests/host/ogc_stub -o t tests/vsig_hash_test.c src/wii/vsig_hash.c src/wii/lc.c && ./t */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/wii/vsig_hash.h"
#include "../src/wii/lc.h"

static int fails;

/* ---- the libogc stand-ins lc.c calls (as tests/lc_mask_test.c) ---- */
static unsigned char lc_mem[LC_TOTAL_BYTES] __attribute__((aligned(32)));
static int hw_on;
void LCEnable(void) { hw_on = 1; }
void LCDisable(void) { hw_on = 0; }
int LCIsEnable(void) { return hw_on; }
void *LCGetBase(void) { return lc_mem; }
void DCFlushRange(void *p, unsigned n) { (void)p; (void)n; }
void DCInvalidateRange(void *p, unsigned n) { (void)p; (void)n; }
const short gauss[LC_SPU_GAUSS_BYTES / 2] = { 1 };
void SysPrintf(char *fmt, ...) { (void)fmt; }

#define WORDS (VSIG_RAM_BYTES / 4)
static uint32_t ram[WORDS] __attribute__((aligned(32)));

static uint32_t rng = 12345;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

static unsigned nwords = WORDS;   /* the sensitivity tests run on the first SMALL words (16 KiB) */
#define SMALL 4096u
static vsig_hash_t whole(int full)
{
	vsig_hash_t s;
	vsig_hash_init(&s);
	vsig_hash_words(&s, ram, nwords, full);
	return s;
}

static int same(const vsig_hash_t *a, const vsig_hash_t *b)
{
	return a->ram == b->ram && vsig_hash_ramw(a) == vsig_hash_ramw(b) && a->ramf == b->ramf;
}

/* what lc_stream's callback sees must be the RAM in order, chunk after chunk */
static unsigned stream_pos, stream_bad, stream_chunks, stream_max;
static vsig_hash_t stream_h;
static void cb(void *ctx, const void *chunk, unsigned len)
{
	(void)ctx;
	if (memcmp(chunk, (const unsigned char *)ram + stream_pos, len))
		stream_bad++;
	if ((uintptr_t)chunk < (uintptr_t)lc_mem || (uintptr_t)chunk + len > (uintptr_t)lc_mem + sizeof lc_mem)
		stream_bad++;
	stream_pos += len;
	stream_chunks++;
	if (len > stream_max)
		stream_max = len;
	vsig_hash_words(&stream_h, (const uint32_t *)chunk, len / 4, 1);
}

static void stream(unsigned mask, unsigned want_chunk, const vsig_hash_t *want)
{
	int r;
	lc_configure(mask);
	stream_pos = stream_bad = stream_chunks = stream_max = 0;
	vsig_hash_init(&stream_h);
	r = lc_stream(ram, VSIG_RAM_BYTES, cb, NULL);
	if (!r || stream_bad || stream_pos != VSIG_RAM_BYTES || stream_max != want_chunk || !same(&stream_h, want)) {
		printf("FAIL lc_stream mask=%u: ret %d, %u bad chunks, %u of %u bytes, chunk %u (want %u), hashes %s\n",
			mask, r, stream_bad, stream_pos, VSIG_RAM_BYTES, stream_max, want_chunk,
			same(&stream_h, want) ? "same" : "DIFFER");
		fails++;
	}
	if (hw_on != (mask != 0)) {
		printf("FAIL lc_stream mask=%u: the cache is %slocked after it\n", mask, hw_on ? "" : "not ");
		fails++;
	}
}

int main(void)
{
	vsig_hash_t a, b, base;
	uint32_t old, k, w0;
	unsigned i, c, bit, misses8 = 0, flips = 0;
	static const unsigned cuts[] = { 8, 64, 1024, 1000 * 8 };

	for (k = 0; k < WORDS; k++)
		ram[k] = k * 2654435761u;   /* the known-answer pattern */

	/* 5. known answers (also tests/vsig_format_test.py) */
	base = whole(1);
	printf("known: ram=%08x ramw=%08x ramf=%08x\n", base.ram, vsig_hash_ramw(&base), base.ramf);
	if (base.ram != 0x1d249dc5u || vsig_hash_ramw(&base) != 0x2f7839e3u || base.ramf != 0xfa249dc5u) {
		printf("FAIL known answers changed: the vsig hash is not the one old runs hold\n");
		fails++;
	}

	for (k = 0; k < WORDS; k++)
		ram[k] = rnd();

	/* 1. ram = the old loop (perf_prof.c before VSG6) */
	old = 2166136261u;
	for (k = 0; k < WORDS; k += 8)
		old = (old ^ ram[k]) * 16777619u;
	base = whole(1);
	if (base.ram != old) {
		printf("FAIL ram %08x, the old loop gives %08x\n", base.ram, old);
		fails++;
	}
	old = 2166136261u;
	for (k = 0; k < WORDS; k++)
		old = (old ^ ram[k]) * 16777619u;
	if (base.ramf != old) {
		printf("FAIL ramf %08x, the gate's old loop gives %08x\n", base.ramf, old);
		fails++;
	}

	/* 2. chunking and the stream */
	a = whole(1);
	if (!same(&a, &base)) {
		printf("FAIL the same RAM hashed twice differs\n");
		fails++;
	}
	for (c = 0; c < sizeof cuts / sizeof cuts[0]; c++) {
		vsig_hash_init(&b);
		for (k = 0; k < WORDS; k += cuts[c])
			vsig_hash_words(&b, ram + k, WORDS - k < cuts[c] ? WORDS - k : cuts[c], 1);
		if (!same(&b, &base)) {
			printf("FAIL chunks of %u words give other hashes\n", cuts[c]);
			fails++;
		}
	}
	stream(0, 4096, &base);
	stream(3, 2048, &base);
	stream(1, 4096, &base);   /* 2 KiB region: 14 KiB room, 3 chunks of 4 KiB */
	lc_configure(0);
	if (lc_stream(ram + 1, 64, cb, NULL)) {
		printf("FAIL lc_stream took an unaligned source\n");
		fails++;
	}

	/* 3. single-bit and single-word sensitivity: 64 random flips over the whole 2 MiB, then the rest on 16 KiB */
	for (i = 0; i < 64; i++) {
		k = rnd() % WORDS;
		bit = rnd() % 32;
		ram[k] ^= 1u << bit;
		a = whole(0);
		ram[k] ^= 1u << bit;
		if (vsig_hash_ramw(&a) == vsig_hash_ramw(&base) || (a.ram != base.ram) != (k % 8 == 0)) {
			printf("FAIL 2 MiB: a flip of bit %u of word %u\n", bit, k);
			fails++;
		}
	}
	nwords = SMALL;
	base = whole(0);
	for (i = 0; i < 128 + 20000; i++) {
		k = i < 64 ? i : i < 128 ? SMALL - 128 + i : rnd() % SMALL;
		for (bit = 0; bit < 32; bit++) {
			if (i >= 128 && bit != rnd() % 32)
				continue;
			ram[k] ^= 1u << bit;
			a = whole(0);
			ram[k] ^= 1u << bit;
			flips++;
			if (vsig_hash_ramw(&a) == vsig_hash_ramw(&base)) {
				printf("FAIL ramw misses a flip of bit %u of word %u\n", bit, k);
				fails++;
			}
			if ((a.ram != base.ram) != (k % 8 == 0))
				misses8++;
		}
	}
	if (misses8) {
		printf("FAIL ram: %u flips where 'changed' is not 'an 8th word'\n", misses8);
		fails++;
	}
	for (i = 0; i < 2000; i++) {   /* a whole word replaced */
		k = rnd() % SMALL;
		w0 = ram[k];
		do ram[k] = rnd(); while (ram[k] == w0);
		a = whole(0);
		ram[k] = w0;
		if (vsig_hash_ramw(&a) == vsig_hash_ramw(&base)) {
			printf("FAIL ramw misses word %u replaced\n", k);
			fails++;
		}
	}

	/* 4. two-word changes */
	for (i = 0; i < 20000; i++) {
		uint32_t k2, w2;
		k = rnd() % SMALL;
		do k2 = rnd() % SMALL; while (k2 == k);
		w0 = ram[k]; w2 = ram[k2];
		ram[k] ^= rnd() | 1u; ram[k2] ^= (i & 1) ? 0x80000000u : rnd() | 1u;   /* half of them a sign flip: FNV's blind spot */
		a = whole(0);
		ram[k] = w0; ram[k2] = w2;
		if (vsig_hash_ramw(&a) == vsig_hash_ramw(&base)) {
			printf("FAIL ramw collides for words %u and %u\n", k, k2);
			fails++;
		}
	}

	printf("vsig_hash: 64 + %u single-bit flips, 2000 word replacements, 20000 two-word changes, 3 stream layouts: %s\n",
		flips, fails ? "FAILED" : "ok");
	return fails != 0;
}
