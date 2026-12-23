/**
 * vm.c - A page table that puts the PS1's memory at its own addresses
 * Copyright (C) 2012  tueidj
 * Changed for WiiStation: only the mapping is left. The pager (a window of virtual memory at
 * 0x7F000000 that swapped to ARAM, which a Wii does not have) is gone: nothing used it.
 * 
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 * 
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 * 
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin St, Fifth Floor,
 * Boston, MA  02110-1301, USA.
 *
**/

#include <gccore.h>
#include <errno.h>
#include <malloc.h>
#include <ogc/machine/processor.h>
#include "vm.h"

#define PAGE_SIZE        4096
#define HTAB_SIZE        65536   /* the smallest table the CPU takes (SDR1's mask 0), aligned to its size */
#define HTAB_GROUPS      (HTAB_SIZE / sizeof(PTEG))

typedef union
{
	u32 data[2];
	struct
	{
		u32 valid  :  1;
		u32 VSID   : 24;
		u32 hash   :  1;
		u32 API    :  6;

		u32 RPN    : 20;
		u32 pad0   :  3;
		u32 R      :  1;
		u32 C      :  1;
		u32 WIMG   :  4;
		u32 pad1   :  1;
		u32 PP     :  2;
	};
} PTE;
typedef PTE PTEG[8];

static PTEG *htab;

/* The table is made at the first mapping and never freed: the segments mapped through it stay on
 * until the console leaves the program. */
static int htab_init(void)
{
	if (htab)
		return 0;
	htab = memalign(HTAB_SIZE, HTAB_SIZE);
	if (!htab)
		return -ENOMEM;
	DCZeroRange(htab, HTAB_SIZE);
	asm volatile("sync; mtspr 25,%0; isync" :: "r"(MEM_VIRTUAL_TO_PHYSICAL(htab)));   /* SDR1 */
	return 0;
}

static int map_page(u32 virtual, u32 physical)
{
	u32 vsid = virtual >> 28;
	u32 hash = ((virtual >> 12) & 0xFFFF) ^ vsid;
	int secondary, i;

	for (secondary = 0; secondary < 2; secondary++, hash = ~hash)
	{
		PTE *group = htab[hash % HTAB_GROUPS];
		PTE p = {{0}};

		p.valid = 1;
		p.VSID = vsid;
		p.hash = secondary;
		p.API = virtual >> 22;
		p.RPN = physical >> 12;
		p.PP = 0b10;   /* read and write */

		for (i = 0; i < 8; i++)
		{
			if (group[i].valid)
				continue;
			asm volatile("tlbie %0" :: "r"(virtual));
			group[i].data[1] = p.data[1];
			group[i].data[0] = p.data[0];
			return 0;
		}
	}

	return -ENOMEM;
}

int lightrec_mmap(void *mem, u32 virtual, size_t size)
{
	u32 phys = MEM_VIRTUAL_TO_PHYSICAL(mem);
	u32 i;

	if (((u32)mem | virtual) & (PAGE_SIZE - 1))
		return -EINVAL;
	if (htab_init())
		return -ENOMEM;

	for (i = 0; i < size; i += PAGE_SIZE)
		if (map_page(virtual + i, phys + i))
			return -ENOMEM;

	asm volatile("mtsrin %0,%1" :: "r"(virtual >> 28), "r"(virtual));

	return 0;
}
