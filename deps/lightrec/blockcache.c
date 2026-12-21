// SPDX-License-Identifier: LGPL-2.1-or-later
/*
 * Copyright (C) 2015-2021 Paul Cercueil <paul@crapouillou.net>
 */

#include "blockcache.h"
#include "debug.h"
#include "lightrec-private.h"
#include "memmanager.h"
#include "reaper.h"
#include "recompiler.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* Must be power of two */
#define LUT_SIZE 0x4000

struct blockcache {
	struct lightrec_state *state;
	struct block * lut[LUT_SIZE];
};

u16 lightrec_get_lut_entry(const struct block *block)
{
	return (kunseg(block->pc) >> 2) & (LUT_SIZE - 1);
}

struct block * lightrec_find_block(struct blockcache *cache, u32 pc)
{
	struct block *block;

	pc = kunseg(pc);

	for (block = cache->lut[(pc >> 2) & (LUT_SIZE - 1)];
	     block; block = block->next)
		if (kunseg(block->pc) == pc)
			return block;

	return NULL;
}

struct block * lightrec_find_block_from_lut(struct blockcache *cache,
					    u16 lut_entry, u32 addr_in_block)
{
	struct block *block;
	u32 pc;

	addr_in_block = kunseg(addr_in_block);

	for (block = cache->lut[lut_entry]; block; block = block->next) {
		pc = kunseg(block->pc);
		if (addr_in_block >= pc &&
		    addr_in_block < pc + (block->nb_ops << 2))
			return block;
	}

	return NULL;
}

void remove_from_code_lut(struct blockcache *cache, struct block *block)
{
	struct lightrec_state *state = cache->state;
	u32 offset = lut_offset(block->pc);

	if (block->function) {
		memset(lut_address(state, offset), 0,
		       block->nb_ops * lut_elm_size(state));
	}
}

void lightrec_register_block(struct blockcache *cache, struct block *block)
{
	u32 pc = kunseg(block->pc);
	struct block *old;

	old = cache->lut[(pc >> 2) & (LUT_SIZE - 1)];
	if (old)
		block->next = old;

	cache->lut[(pc >> 2) & (LUT_SIZE - 1)] = block;

	remove_from_code_lut(cache, block);
}

void lightrec_unregister_block(struct blockcache *cache, struct block *block)
{
	u32 pc = kunseg(block->pc);
	struct block *old = cache->lut[(pc >> 2) & (LUT_SIZE - 1)];

	if (old == block) {
		cache->lut[(pc >> 2) & (LUT_SIZE - 1)] = old->next;
		return;
	}

	for (; old; old = old->next) {
		if (old->next == block) {
			old->next = block->next;
			return;
		}
	}

	pr_err("Block at "PC_FMT" is not in cache\n", block->pc);
}

/* WiiStation: precompile_date and lightrec_age_now() are PS1 cycles that keep counting
 * across slices (lightrec-private.h says why the old current_cycle test was random) */
static bool lightrec_block_is_old(const struct lightrec_state *state,
				  const struct block *block, u32 min_age)
{
	return lightrec_age_now(state) - block->precompile_date > min_age;
}

static void lightrec_free_blocks(struct blockcache *cache,
				 const struct block *except, bool all, u32 min_age)
{
	struct lightrec_state *state = cache->state;
	struct block *block, *next;
	bool outdated = all;
	unsigned int i;
	u8 old_flags;

	for (i = 0; i < LUT_SIZE; i++) {
		for (block = cache->lut[i]; block; block = next) {
			next = block->next;

			if (except && block == except)
				continue;

			if (!all) {
				outdated = lightrec_block_is_old(state, block, min_age) ||
					lightrec_block_is_outdated(state, block);
			}

			if (!outdated)
				continue;

			old_flags = block_set_flags(block, BLOCK_IS_DEAD);

			if (!(old_flags & BLOCK_IS_DEAD)) {
				if (ENABLE_THREADED_COMPILER)
					lightrec_recompiler_remove(state->rec, block);

				pr_debug("Freeing outdated block at "PC_FMT"\n", block->pc);
				remove_from_code_lut(cache, block);
				lightrec_unregister_block(cache, block);
				lightrec_free_block(state, block);
			}
		}
	}
}

/* WiiStation: how often the code buffer filled (the per-vblank signature, perf_prof.c) */
unsigned int lightrec_code_cleans;

void lightrec_remove_outdated_blocks(struct blockcache *cache,
				     const struct block *except, u32 min_age)
{
	pr_info("Running out of code space. Cleaning block cache...\n");
	lightrec_code_cleans++;

	lightrec_free_blocks(cache, except, false, min_age);
}

/* WiiStation: the last step of the clean (lightrec_emit_code): every block but the one
 * being compiled. Safe: a block's code is reached only through its own LUT range, which
 * remove_from_code_lut() clears, and no compiled block is on the host stack while a block
 * compiles (blocks are entered and left by jumps; HLE soft calls run after the slice). */
void lightrec_free_all_blocks_except(struct blockcache *cache,
				     const struct block *except)
{
	lightrec_code_cleans++;
	lightrec_free_blocks(cache, except, true, 0);
}

/* WiiStation (issue #83): which code is still in use, for the code zones (lightrec.c
 * cz_advance). The age ladder alone freed every block compiled more than 4 s ago, which is
 * every hot block: one clean in a 10-minute Spyro 2 run dropped 890 KB of code, all compiled
 * again at once (4 frames of 85 ms, the sound ran dry).
 * A mark takes the head of each linked compiled block out of the code LUT and sets its cold
 * byte. The next jump to that head goes through get_next_block_func(), whose lookup
 * (lightrec_get_block -> lightrec_block_is_outdated) puts the entry back after a hash check,
 * and clears the byte. A block still cold, with its head still out of the LUT, was not entered
 * at its head since the mark. The slow path runs the same compiled code; what can move is the
 * jitq stale-install check, which runs on every slow-path entry and so may switch a waiting
 * compile in a few blocks earlier. Marks fall where the code counts set them, so a run still
 * does not depend on the jitq thread's speed. A block entered only at an inner entry point
 * looks cold too, and so does one whose entry was already out of the LUT at the mark. */
unsigned int lightrec_cold_marks;	/* perf.log */

void lightrec_mark_cold_blocks(struct blockcache *cache, const struct block *except)
{
	struct lightrec_state *state = cache->state;
	struct block *block;
	unsigned int i;
	u32 offset;

	lightrec_cold_marks++;

	for (i = 0; i < LUT_SIZE; i++) {
		for (block = cache->lut[i]; block; block = block->next) {
			block->cold = 0;

			if (block == except || !block->function || block->job ||
			    block_has_flag(block, BLOCK_IS_DEAD))
				continue;

			/* An entry already NULL (a RAM write or a cache flush cleared it, and
			 * no lookup has put it back) is cold too: counted hot, the dead code of
			 * an old level kept its zone and a zone of live code went instead */
			offset = lut_offset(block->pc);
			if (lut_read(state, offset) == (void *) block->function)
				lut_write(state, offset, NULL);
			else if (lut_read(state, offset))
				continue;

			block->cold = 1;
		}
	}
}

/* Per zone of `size` bytes from `base`: the code of the blocks entered since the mark (or
 * compiled since, or whose entry another path put back) */
void lightrec_zone_hot(struct blockcache *cache, const char *base, unsigned int size,
		       unsigned int zones, unsigned int *hot)
{
	struct lightrec_state *state = cache->state;
	const struct block *block;
	unsigned int i, z;

	memset(hot, 0, zones * sizeof(*hot));

	for (i = 0; i < LUT_SIZE; i++) {
		for (block = cache->lut[i]; block; block = block->next) {
			if (!block->function)
				continue;
			z = ((const char *) block->function - base) / size;
			if (z >= zones)
				continue;
			if (!block->cold || lut_read(state, lut_offset(block->pc)))
				hot[z] += block->code_size;
		}
	}
}

/* Frees every block (but `except`) whose code is in [lo, lo + size); adds the blocks and the
 * bytes of code freed to *nblocks and *nbytes */
void lightrec_free_zone_blocks(struct blockcache *cache, const struct block *except,
			       const char *lo, unsigned int size,
			       unsigned int *nblocks, unsigned int *nbytes)
{
	struct lightrec_state *state = cache->state;
	struct block *block, *next;
	unsigned int i;
	u8 old_flags;

	for (i = 0; i < LUT_SIZE; i++) {
		for (block = cache->lut[i]; block; block = next) {
			next = block->next;

			if (block == except || !block->function ||
			    (const char *) block->function < lo ||
			    (const char *) block->function >= lo + size)
				continue;

			old_flags = block_set_flags(block, BLOCK_IS_DEAD);
			if (!(old_flags & BLOCK_IS_DEAD)) {
				(*nblocks)++;
				*nbytes += block->code_size;
				remove_from_code_lut(cache, block);
				lightrec_unregister_block(cache, block);
				lightrec_free_block(state, block);
			}
		}
	}
}

void lightrec_free_all_blocks(struct blockcache *cache)
{
	lightrec_free_blocks(cache, NULL, true, 0);
}

void lightrec_free_block_cache(struct blockcache *cache)
{
	lightrec_free_all_blocks(cache);
	lightrec_free(cache->state, MEM_FOR_LIGHTREC, sizeof(*cache), cache);
}

struct blockcache * lightrec_blockcache_init(struct lightrec_state *state)
{
	struct blockcache *cache;

	cache = lightrec_calloc(state, MEM_FOR_LIGHTREC, sizeof(*cache));
	if (!cache)
		return NULL;

	cache->state = state;

	return cache;
}

u32 lightrec_calculate_block_hash(const struct block *block)
{
	const u32 *code = block->code;
	u32 hash = 0xffffffff;
	unsigned int i;

	/* Jenkins one-at-a-time hash algorithm */
	for (i = 0; i < block->nb_ops; i++) {
		hash += *code++;
		hash += (hash << 10);
		hash ^= (hash >> 6);
	}

	hash += (hash << 3);
	hash ^= (hash >> 11);
	hash += (hash << 15);

	return hash;
}

static void lightrec_reset_lut_offset(struct lightrec_state *state, void *d)
{
	u32 pc = (u32)(uintptr_t) d;
	struct block *block;
	void *addr;

	block = lightrec_find_block(state->block_cache, pc);
	if (!block)
		return;

	if (block_has_flag(block, BLOCK_IS_DEAD))
		return;

	addr = block->function ?: state->get_next_block;
	lut_write(state, lut_offset(pc), addr);
}

bool lightrec_block_is_outdated(struct lightrec_state *state, struct block *block)
{
	u32 offset = lut_offset(block->pc);
	bool outdated;

	if (lut_read(state, offset))
		return false;

	outdated = block->hash != lightrec_calculate_block_hash(block);
	if (likely(!outdated)) {
		/* The block was marked as outdated, but the content is still
		 * the same */

		if (ENABLE_THREADED_COMPILER) {
			/*
			 * When compiling a block that covers ours, the threaded
			 * compiler will set the LUT entries of the various
			 * entry points. Therefore we cannot write the LUT here,
			 * as we would risk overwriting the new entry points.
			 * Leave it to the reaper to re-install the LUT entries.
			 */

			lightrec_reaper_add(state->reaper,
					    lightrec_reset_lut_offset,
					    (void *)(uintptr_t) block->pc);
		} else if (block->function) {
			lut_write(state, offset, block->function);
		} else {
			lut_write(state, offset, state->get_next_block);
		}
	}

	return outdated;
}
