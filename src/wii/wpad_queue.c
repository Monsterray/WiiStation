/*
 * The Wii Remotes' command queues, from the top of MEM2 (libogc 3.1.0 only).
 *
 * Twin files, kept byte-identical: WiiStation src/wii/wpad_queue.c and hbc-reborn
 * channel/channelapp/source/wpadqueue.c. Change both.
 *
 * The bug: libogc 3.1.0's wiiuse_init (wiiuse/wiiuse.c) calls wiiuse_init_cmd_queue
 * (wiiuse/io_wii.c) for each of its six Bluetooth slots (WPAD_MAX_DEVICES: four Wii Remotes,
 * the Balance Board, one more). Each takes a queue of 256 commands (256 x 72 B = 18,432 B on
 * the Wii) from the kernel workspace heap: 64 KiB (libogc/system.c KERNEL_HEAP), which also
 * holds the wiimote_t structs, alarms and the IPC async callback data. Three queues fit; slots
 * 3-5 keep the zeroed lwp_queue from wiiuse_init's memset, and the first command to a device
 * there (its LEDs, as it connects) makes __lwp_queue_get read address 0. A fourth Wii Remote,
 * or a Balance Board, crashes the program as it connects.
 *
 * The fix: the program links with -Wl,--wrap=wiiuse_init_cmd_queue, so the call from inside
 * libwiiuse comes here. The first call takes one block for all six queues (110,592 B) from
 * the top of MEM2, as libogc's own Bluetooth buffers are taken in the same WPAD_Init
 * (lwbt/physbusif.c __initUsbIOBuffer):
 *   - no MEM1: the queues are only read and written by the CPU (bte_senddata copies a
 *     command into a pbuf to send it), so MEM2 is enough;
 *   - no malloc: WPAD_Init runs this with interrupts off, where newlib's malloc lock must
 *     not be taken;
 *   - the kernel heap keeps the 55 KB that libogc's three queues took, for IPC and alarms;
 *   - taken once, kept: WPAD_Shutdown + WPAD_Init build the queues again in the same block.
 * If MEM2 has no room, libogc's own function runs (slots 0-2 as before), and a slot that it
 * could not build gets an empty queue: __lwp_queue_get returns NULL and wiiuse drops the
 * command (every sender checks) instead of reading address 0.
 *
 * libogc 3.2 allocates the queues itself and returns int from wiiuse_init_cmd_queue: this
 * void wrap would make wiiuse_init read junk, and no remote connects (hbc-reborn issue 26).
 * The build stops on any libogc but 3.1.0: remove this file and its --wrap with that move.
 * Compile without LTO, as every file with a __wrap_ function (-fno-lto).
 */
#include <stdint.h>
#include <ogc/libversion.h>
#include <ogc/lwp_queue.h>
#include <ogc/system.h>
#include <ogc/machine/processor.h>
#include <wiiuse/wiiuse.h>
#include <wiiuse/wpad.h>

#if !defined(_V_MAJOR_) || _V_MAJOR_ != 3 || _V_MINOR_ != 1 || _V_PATCH_ != 0
#error "This wraps libogc 3.1.0's void wiiuse_init_cmd_queue. libogc 3.2 returns int and allocates the queues itself: remove this file and its --wrap, or check wiiuse/io_wii.c of this libogc."
#endif

#define WPADQ_SLOTS	WPAD_MAX_DEVICES	/* 6: what WPAD_Init passes to wiiuse_init */
#define WPADQ_COMMANDS	256			/* io_wii.c MAX_COMMANDS */
#define WPADQ_BYTES	(WPADQ_COMMANDS * sizeof(struct cmd_blk_t))

void __real_wiiuse_init_cmd_queue(struct wiimote_t *wm);
void __wrap_wiiuse_init_cmd_queue(struct wiimote_t *wm);

static unsigned char *wpadq_block;	/* the six queues in MEM2, or NULL */
static int wpadq_tried;			/* MEM2 is asked once, so no slot moves later */

/* Bit N set: slot N's queue is in the MEM2 block (for tests and logs). */
unsigned wpadq_mem2_slots;

static unsigned char *wpadq_take(void)
{
	uintptr_t size = WPADQ_SLOTS * WPADQ_BYTES, hi, lo, p = 0;
	u32 level;

	_CPU_ISR_Disable(level);
	hi = (uintptr_t)SYS_GetArena2Hi();
	lo = (uintptr_t)SYS_GetArena2Lo();
	if (hi >= lo + size + 32) {
		p = (hi - size) & ~(uintptr_t)31;
		SYS_SetArena2Hi((void *)p);
	}
	_CPU_ISR_Restore(level);
	return (unsigned char *)p;
}

void __wrap_wiiuse_init_cmd_queue(struct wiimote_t *wm)
{
	int slot = wm->unid;
	lwp_queue *q = (lwp_queue *)&wm->cmdq;	/* wiiuse.h marks it const for apps */

	if (!wpadq_tried) {
		wpadq_tried = 1;
		wpadq_block = wpadq_take();
	}
	if (wpadq_block && slot >= 0 && slot < WPADQ_SLOTS) {
		__lwp_queue_initialize(q, wpadq_block + slot * WPADQ_BYTES, WPADQ_COMMANDS, sizeof(struct cmd_blk_t));
		wpadq_mem2_slots |= 1u << slot;
		return;
	}

	__real_wiiuse_init_cmd_queue(wm);
	if (!q->first)	/* libogc had no room either (wiiuse_init zeroed the queue before) */
		__lwp_queue_initialize(q, NULL, 0, sizeof(struct cmd_blk_t));
}
