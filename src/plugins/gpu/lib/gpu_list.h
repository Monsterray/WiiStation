/* gpu_list.h - the walk of a GPU DMA linked list, shared by every renderer (GL_GPUdmaChain,
 * PEOPS_GPUdmaChain, LIB_GPUdmaChain).
 *
 *     GpuList l;
 *     uint32_t *gp0;
 *     gpu_list_start(&l, madr);
 *     while ((gp0 = gpu_list_next(&l, ram)) != NULL)
 *         ... l.words GP0 words at gp0; `break` stops the walk, l.addr is where to go on
 *
 * A packet is a header (next address in bits 0-23, number of GP0 words in bits 24-31) and its
 * words. The list ends at any address with bit 23 set: games use other markers than 0xffffff.
 *
 * A list that runs in a circle keeps a PS1's DMA busy until the game stops it; here the walk
 * would never return. So one earlier address is remembered, moved forward after 1, 2, 4, 8...
 * more packets, and meeting it again ends the walk (Brent's cycle detection: every circle is
 * found, a list without one never is). l.addr then has bit 23 clear. perf.log counts these
 * walks: "gpulist: loops=". */
#ifndef GPU_LIST_H
#define GPU_LIST_H

#include <stddef.h>
#include <stdint.h>
#include "gpu.h"                        /* GETLE32 */
#include "../../../wii/perf_prof.h"

#define GPU_LIST_END 0x800000u

typedef struct {
	uint32_t addr;                  /* of the next packet, or an end marker */
	uint32_t words;                 /* GP0 words of the packet returned last */
	uint32_t mark;                  /* the remembered address */
	uint32_t left, step;            /* packets until it moves, and how many that was */
} GpuList;

static inline void gpu_list_start(GpuList *l, uint32_t addr)
{
	l->addr = addr;
	l->words = 0;
	l->mark = GPU_LIST_END;         /* no packet's address */
	l->left = l->step = 1;
}

/* The next packet's GP0 words, or NULL at the end of the list. ram: the PS1's 2 MB. */
static inline uint32_t *gpu_list_next(GpuList *l, uint32_t *ram)
{
	uint32_t *packet;
	uint32_t header;

	if (l->addr & GPU_LIST_END)
		return NULL;
	if (l->addr == l->mark) {
		PERF_INC(gpu_list_loops);
		return NULL;
	}
	if (--l->left == 0) {
		l->mark = l->addr;
		l->left = l->step *= 2;
	}
	packet = ram + (l->addr & 0x1ffffc) / 4;
	header = GETLE32(packet);
	l->words = header >> 24;
	l->addr = header & 0xffffff;
	return packet + 1;
}

#endif
