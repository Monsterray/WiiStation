/* Host test: every Wii Remote slot gets a command queue on libogc 3.1.0 (src/wii/wpad_queue.c, issue #40).
 *
 * libogc 3.1.0's wiiuse_init_cmd_queue (wiiuse/io_wii.c) takes each slot's 256-command queue from a
 * 64 KiB kernel heap; three fit, slots 3-5 keep a zeroed lwp_queue and their first command reads
 * address 0. __real_wiiuse_init_cmd_queue below is that function with the kernel heap as a byte
 * budget; __lwp_queue_initialize/__lwp_queue_get are libogc's (libogc/lwp_queue.c, lwp_queue.inl);
 * the MEM2 arena is a buffer of this test's, with libogc's SYS_GetArena2Lo/Hi and SYS_SetArena2Hi.
 * The source is included, so each part can start from a fresh program (its statics reset).
 *
 *   Part 1: stock libogc, no wrap: slots 3-5 are left zeroed (the bug the wrap must fix).
 *   Part 2: the wrap with room in MEM2: one block from the arena's top holds all six queues,
 *           libogc's function and its kernel heap are never used.
 *   Part 3: WPAD_Shutdown + WPAD_Init again (half the commands still out): the same block, no
 *           new MEM2, every queue full again.
 *   Part 4: no room in MEM2: the arena is left alone, slots 0-2 get libogc's queue, 3-5 an empty
 *           one (get returns NULL, nothing read from 0); a later init does not move any slot.
 *   Every built queue hands out exactly 256 commands inside its own buffer, then NULL.
 *
 *   cc -Itests/host/ogc_stub -o t tests/wpad_queue_test.c && ./t */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../src/wii/wpad_queue.c"

#define SLOTS 6
#define COMMANDS 256
#define KERNEL_HEAP (64 * 1024)
#define KERNEL_USED_BEFORE 4096   /* alarms, IPC, the wiimote_t table: anything; 3 queues still fit */
#define WII_CMD_BLK 72            /* sizeof(struct cmd_blk_t) on the Wii (devkitPPC, libogc 3.1 headers); 88 on a 64-bit host */
#define QBYTES (COMMANDS * sizeof(struct cmd_blk_t))

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- libogc/lwp_queue.c and lwp_queue.inl, as in v3.1.0 ---- */
void __lwp_queue_initialize(lwp_queue *queue, void *start_addr, unsigned num_nodes, unsigned node_size)
{
	unsigned count = num_nodes;
	lwp_node *curr = (lwp_node *)queue;   /* __lwp_queue_head: the queue itself, first == next */
	lwp_node *next = (lwp_node *)start_addr;

	queue->perm_null = NULL;
	while (count--) {
		curr->next = next;
		next->prev = curr;
		curr = next;
		next = (lwp_node *)((char *)next + node_size);
	}
	curr->next = (lwp_node *)&queue->perm_null;   /* __lwp_queue_tail */
	queue->last = curr;
}

lwp_node *__lwp_queue_get(lwp_queue *queue)
{
	lwp_node *ret, *new_first;

	if (queue->first == (lwp_node *)&queue->perm_null)   /* __lwp_queue_isempty */
		return NULL;
	ret = queue->first;           /* __lwp_queue_firstnodeI: on a zeroed queue this is NULL ... */
	new_first = ret->next;        /* ... and this reads address 0 (issue #40) */
	queue->first = new_first;
	new_first->prev = (lwp_node *)queue;
	return ret;
}

/* ---- libogc's wiiuse_init_cmd_queue, the kernel heap a byte budget ---- */
static size_t kernel_left;
static unsigned char *kernel_queue[SLOTS];   /* io_wii.c __queue_buffer */
static int real_calls;

void __real_wiiuse_init_cmd_queue(struct wiimote_t *wm)
{
	real_calls++;
	if (!kernel_queue[wm->unid]) {
		size_t wii_size = COMMANDS * WII_CMD_BLK + 8;   /* what it takes on the Wii, + the heap's block header */
		if (wii_size > kernel_left)
			return;
		kernel_left -= wii_size;
		kernel_queue[wm->unid] = malloc(QBYTES);
	}
	__lwp_queue_initialize((lwp_queue *)&wm->cmdq, kernel_queue[wm->unid], COMMANDS, sizeof(struct cmd_blk_t));
}

/* ---- libogc's MEM2 arena (libogc/system.c), over a buffer ---- */
static unsigned char *mem2;
static uintptr_t arena2_lo, arena2_hi;
void *SYS_GetArena2Lo(void) { return (void *)arena2_lo; }
void *SYS_GetArena2Hi(void) { return (void *)arena2_hi; }
void SYS_SetArena2Hi(void *newHi) { arena2_hi = (uintptr_t)newHi; }

static struct wiimote_t wm[SLOTS];

static void fresh_program(size_t arena2_bytes)   /* a new boot: statics, kernel heap, MEM2 arena */
{
	for (int i = 0; i < SLOTS; i++)
		free(kernel_queue[i]), kernel_queue[i] = NULL;
	kernel_left = KERNEL_HEAP - KERNEL_USED_BEFORE;
	wpadq_block = NULL;
	wpadq_tried = 0;
	wpadq_mem2_slots = 0;
	free(mem2);
	mem2 = malloc(arena2_bytes + 64);
	arena2_lo = (uintptr_t)mem2;
	arena2_hi = arena2_lo + arena2_bytes + 13;   /* a top that is not 32-byte aligned */
}

static void wiiuse_init(int wrapped)   /* wiiuse.c wiiuse_init: memset, unid, the queue */
{
	real_calls = 0;
	for (int i = 0; i < SLOTS; i++) {
		memset(&wm[i], 0, sizeof wm[i]);
		wm[i].unid = i;
		if (wrapped)
			__wrap_wiiuse_init_cmd_queue(&wm[i]);
		else
			__real_wiiuse_init_cmd_queue(&wm[i]);
	}
}

static int drain(int slot, int max, unsigned char **buffer)   /* commands handed out; all must lie in one buffer */
{
	lwp_queue *q = (lwp_queue *)&wm[slot].cmdq;
	unsigned char *lo = NULL;
	int n = 0;
	lwp_node *c;

	*buffer = NULL;
	if (!q->first) {   /* __lwp_queue_get would read address 0 here, as on the Wii */
		CHECK(0, "slot %d has a zeroed queue: its first command reads address 0", slot);
		return -1;
	}
	while (n < max && (c = __lwp_queue_get(q)) != NULL) {
		if (!lo)
			lo = (unsigned char *)c;
		CHECK((unsigned char *)c == lo + n * sizeof(struct cmd_blk_t), "slot %d command %d out of place", slot, n);
		if (++n > COMMANDS)
			break;
	}
	*buffer = lo;
	return n;
}

int main(void)
{
	unsigned char *buf, *block;
	uintptr_t hi0;
	int i, n;

	/* Part 1: libogc as shipped */
	fresh_program(1 << 20);
	wiiuse_init(0);
	for (i = 0; i < SLOTS; i++) {
		if (i < 3)
			CHECK(wm[i].cmdq.first != NULL, "stock: slot %d should have libogc's queue", i);
		else
			CHECK(wm[i].cmdq.first == NULL, "stock: slot %d should be zeroed (the bug), first=%p", i, (void *)wm[i].cmdq.first);
	}

	/* Part 2: through the wrap, room in MEM2 */
	fresh_program(1 << 20);
	hi0 = arena2_hi;
	wiiuse_init(1);
	block = (unsigned char *)arena2_hi;
	CHECK(real_calls == 0, "libogc's function ran %d times, expected none", real_calls);
	CHECK(kernel_left == KERNEL_HEAP - KERNEL_USED_BEFORE, "the kernel heap gave %zu bytes", KERNEL_HEAP - KERNEL_USED_BEFORE - kernel_left);
	CHECK(arena2_hi == ((hi0 - SLOTS * QBYTES) & ~(uintptr_t)31), "Arena2Hi %#zx, expected the six queues below %#zx, 32-byte aligned",
		(size_t)(arena2_hi - arena2_lo), (size_t)(hi0 - arena2_lo));
	CHECK(wpadq_mem2_slots == 0x3f, "MEM2 bits %#x, expected 0x3f", wpadq_mem2_slots);
	for (i = 0; i < SLOTS; i++) {
		n = drain(i, COMMANDS + 1, &buf);
		CHECK(n == COMMANDS, "slot %d handed out %d commands, expected %d", i, n, COMMANDS);
		CHECK(buf == block + i * QBYTES, "slot %d's queue is not its slice of the MEM2 block", i);
		CHECK(buf + QBYTES <= (unsigned char *)hi0, "slot %d's queue ends above the old Arena2Hi", i);
	}

	/* Part 3: WPAD_Shutdown + WPAD_Init, with half of each queue still handed out before */
	wiiuse_init(1);
	for (i = 0; i < SLOTS; i++)
		CHECK(drain(i, COMMANDS / 2, &buf) == COMMANDS / 2, "slot %d: half its commands", i);
	wiiuse_init(1);
	CHECK(arena2_hi == (uintptr_t)block, "a second init took MEM2 again");
	CHECK(real_calls == 0, "a second init ran libogc's function %d times", real_calls);
	for (i = 0; i < SLOTS; i++) {
		n = drain(i, COMMANDS + 1, &buf);
		CHECK(n == COMMANDS && buf == block + i * QBYTES, "second init: slot %d handed out %d commands", i, n);
	}

	/* Part 4: no room in MEM2 (one byte short), then room again at the next init */
	fresh_program(SLOTS * QBYTES + 31);
	hi0 = arena2_hi;
	arena2_lo = hi0 - (SLOTS * QBYTES + 31);
	wiiuse_init(1);
	CHECK(arena2_hi == hi0, "Arena2Hi moved without room for the block");
	CHECK(real_calls == SLOTS, "libogc's function ran %d times, expected %d", real_calls, SLOTS);
	CHECK(wpadq_mem2_slots == 0, "MEM2 bits %#x without a block", wpadq_mem2_slots);
	for (i = 0; i < SLOTS; i++) {
		CHECK(wm[i].cmdq.first != NULL, "no room: slot %d left zeroed", i);
		n = drain(i, COMMANDS + 1, &buf);
		if (i < 3)
			CHECK(n == COMMANDS && buf == kernel_queue[i], "no room: slot %d should keep libogc's queue (%d commands)", i, n);
		else
			CHECK(n == 0 && buf == NULL, "no room: slot %d handed out %d commands, expected none", i, n);
	}
	arena2_lo = (uintptr_t)mem2;
	wiiuse_init(1);
	CHECK(arena2_hi == hi0 && wpadq_mem2_slots == 0, "a later init moved slots to MEM2 (asked once only)");
	for (i = 0; i < 3; i++) {
		n = drain(i, COMMANDS + 1, &buf);
		CHECK(n == COMMANDS && buf == kernel_queue[i], "no room, second init: slot %d (%d commands)", i, n);
	}

	printf("%s: wpad_queue, 6 slots, MEM2 block %zu bytes, libogc 3.1 kernel heap of %d bytes\n", fails ? "FAIL" : "ok",
		(size_t)(SLOTS * QBYTES), KERNEL_HEAP);
	return fails ? 1 : 0;
}
