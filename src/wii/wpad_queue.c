/*
 * wpad_queue.c -- a command queue for every Wii Remote slot on libogc v3.1 (LIBOGC=3 only).
 *
 * libogc 3.1's wiiuse_init (wiiuse/wiiuse.c) gives each of its WPAD_MAX_DEVICES (6) Bluetooth
 * slots a queue of 256 commands (struct cmd_blk_t, 72 B: 18,432 B each) from the kernel
 * workspace heap, KERNEL_HEAP = 64 KiB (libogc/system.c), which it shares with alarms and IPC.
 * Three fit, a fourth never can (73,728 B > 65,536 B). wiiuse_init_cmd_queue (wiiuse/io_wii.c)
 * then returns without building the queue, the slot keeps the zeroed lwp_queue from
 * wiiuse_init's memset, and the first command to a device there (its LEDs, as it connects:
 * wiiuse_set_leds -> __lwp_queue_get) reads address 0. A 4th Wii Remote, or a Balance Board
 * (slot 4), crashes the program on a Wii; Dolphin (MMU off) logs "Invalid read from 0x00000000"
 * and drops the command, so remote 4 gets no LED (issue #40). libogc2 has a 1 MiB kernel heap.
 *
 * Linked with -Wl,-wrap,wiiuse_init_cmd_queue (Makefile_Wii_common.mk, WRAP_WPAD), so the call
 * from inside libwiiuse lands here. libogc builds its queue first, so slots 0-2 are exactly as
 * before; a slot it could not build gets one from the normal heap, once, kept across
 * WPAD_Shutdown/WPAD_Init (the same rule as io_wii.c's __queue_buffer). If that fails too the
 * slot gets an empty queue: __lwp_queue_get returns NULL and wiiuse drops the command
 * (every wiiuse sender checks for NULL) instead of reading address 0.
 *
 * libogc 3.2 changed wiiuse_init_cmd_queue to return int and allocate the queues itself: this
 * void wrap must go when WiiStation moves to 3.2 (hbc-reborn hit it: no remote connected).
 * Same fix as hbc-reborn's channel/channelapp/source/wpadqueue.c (HBC 1.14.1/1.14.2).
 */
#include <malloc.h>
#include <ogc/libversion.h>
#include <ogc/lwp_queue.h>
#include <wiiuse/wiiuse.h>
#include <wiiuse/wpad.h>

#if !defined(_V_MAJOR_) || _V_MAJOR_ != 3 || _V_MINOR_ != 1
#error "wpad_queue.c wraps libogc 3.1's void wiiuse_init_cmd_queue; check the signature for this libogc"
#endif

#define WS_WPAD_SLOTS		WPAD_MAX_DEVICES	/* 6 in libogc 3.1 (io_wii.c MAX_WIIMOTES) */
#define WS_WPAD_COMMANDS	256			/* io_wii.c MAX_COMMANDS */

void __real_wiiuse_init_cmd_queue(struct wiimote_t *wm);
void __wrap_wiiuse_init_cmd_queue(struct wiimote_t *wm);

static void *ws_cmdq_buffer[WS_WPAD_SLOTS];

/* For tests and perf.log: bit N set = slot N runs on a queue from the normal heap. */
unsigned ws_wpad_cmdq_own;

void __wrap_wiiuse_init_cmd_queue(struct wiimote_t *wm)
{
	int slot = wm->unid;
	lwp_queue *q = (lwp_queue *)&wm->cmdq;   /* wiiuse.h marks it const for apps */

	__real_wiiuse_init_cmd_queue(wm);
	if (q->first)   /* libogc built it (a built queue's first points at a node or its own tail) */
		return;

	if (slot >= 0 && slot < WS_WPAD_SLOTS) {
		if (!ws_cmdq_buffer[slot])
			ws_cmdq_buffer[slot] = memalign(32, WS_WPAD_COMMANDS * sizeof(struct cmd_blk_t));
		if (ws_cmdq_buffer[slot]) {
			__lwp_queue_initialize(q, ws_cmdq_buffer[slot], WS_WPAD_COMMANDS, sizeof(struct cmd_blk_t));
			ws_wpad_cmdq_own |= 1u << slot;
			return;
		}
	}
	/* no memory here either: an empty queue, so commands are dropped, not read from 0 */
	__lwp_queue_initialize(q, NULL, 0, sizeof(struct cmd_blk_t));
}
