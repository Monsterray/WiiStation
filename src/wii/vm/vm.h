/**
 * vm.h
 * Copyright (C) 2012  tueidj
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

#ifndef _VM_H_
#define _VM_H_

#include <gctypes.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Maps size bytes of mem at the address virt of the CPU's segments 0-7 (whole 4 KiB pages).
 * 0, -EINVAL (not page aligned) or -ENOMEM. An access to those segments outside every mapping is
 * a DSI, which the HBC agent reports as a crash. */
int lightrec_mmap(void *mem, u32 virt, size_t size);

#ifdef __cplusplus
}
#endif

#endif
