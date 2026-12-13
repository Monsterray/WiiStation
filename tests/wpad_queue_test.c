/* Host test: every Wii Remote slot gets a command queue on libogc 3.1 (src/wii/wpad_queue.c, issue #40).
 *
 * libogc 3.1's wiiuse_init_cmd_queue (wiiuse/io_wii.c) takes each slot's 256-command queue from a
 * 64 KiB kernel heap; three fit, slots 3-5 keep a zeroed lwp_queue and their first command reads
 * address 0. __real_wiiuse_init_cmd_queue below is that function with the kernel heap as a byte
 * budget, and __lwp_queue_initialize/__lwp_queue_get are libogc's (libogc/lwp_queue.c, lwp_queue.inl).
 *
 *   Part 1: stock libogc, no wrap: slots 3-5 are left zeroed (the bug the wrap must see).
 *   Part 2: wiiuse_init through the wrap with memalign failing for slot 5: slots 0-2 keep libogc's
 *           queue, 3-4 get one from the heap, 5 an empty queue (get returns NULL, nothing read from 0).
 *   Part 3: WPAD_Shutdown + WPAD_Init again: the buffers are reused, slot 5 now gets one.
 *   Every built queue hands out exactly 256 commands inside its own buffer, then NULL.
 *
 *   cc -Itests/host/ogc_stub -Itests/host/memalign_stub -o t tests/wpad_queue_test.c src/wii/wpad_queue.c && ./t */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <wiiuse/wiiuse.h>
#include <wiiuse/wpad.h>

#define SLOTS 6
#define COMMANDS 256
#define KERNEL_HEAP (64 * 1024)
#define KERNEL_USED_BEFORE 4096   /* alarms, IPC, the wiimote_t table: anything; 3 queues still fit */
#define WII_CMD_BLK 72            /* sizeof(struct cmd_blk_t) on the Wii (devkitPPC, libogc 3.1 headers); 88 on a 64-bit host */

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
static size_t kernel_left = KERNEL_HEAP - KERNEL_USED_BEFORE;
static unsigned char *kernel_queue[SLOTS];   /* io_wii.c __queue_buffer */

void __real_wiiuse_init_cmd_queue(struct wiimote_t *wm)
{
	if (!kernel_queue[wm->unid]) {
		size_t wii_size = COMMANDS * WII_CMD_BLK + 8;   /* what it takes on the Wii, + the heap's block header */
		if (wii_size > kernel_left)
			return;
		kernel_left -= wii_size;
		kernel_queue[wm->unid] = malloc(COMMANDS * sizeof(struct cmd_blk_t));
	}
	__lwp_queue_initialize((lwp_queue *)&wm->cmdq, kernel_queue[wm->unid], COMMANDS, sizeof(struct cmd_blk_t));
}
void __wrap_wiiuse_init_cmd_queue(struct wiimote_t *wm);
extern unsigned ws_wpad_cmdq_own;

/* ---- newlib's memalign, failing on request ---- */
static int memalign_calls, memalign_fail_slot = -1, memalign_slot;
void *memalign(size_t align, size_t size)
{
	memalign_calls++;
	if (memalign_slot == memalign_fail_slot)
		return NULL;
	(void)align;
	return malloc(size);
}

static struct wiimote_t wm[SLOTS];

static void wiiuse_init(int wrapped)   /* wiiuse.c wiiuse_init: memset, unid, the queue */
{
	for (int i = 0; i < SLOTS; i++) {
		memset(&wm[i], 0, sizeof wm[i]);
		wm[i].unid = i;
		memalign_slot = i;
		if (wrapped)
			__wrap_wiiuse_init_cmd_queue(&wm[i]);
		else
			__real_wiiuse_init_cmd_queue(&wm[i]);
	}
}

static int drain(int slot, void **buffer)   /* the commands a queue hands out; all must lie in one buffer */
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
	while ((c = __lwp_queue_get(q)) != NULL) {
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
	void *buf, *first_round[SLOTS];
	int i, n;

	/* Part 1: libogc as shipped */
	wiiuse_init(0);
	for (i = 0; i < SLOTS; i++) {
		if (i < 3)
			CHECK(wm[i].cmdq.first != NULL, "stock: slot %d should have libogc's queue", i);
		else
			CHECK(wm[i].cmdq.first == NULL, "stock: slot %d should be zeroed (the bug), first=%p", i, (void *)wm[i].cmdq.first);
	}

	/* Part 2: through the wrap; memalign fails for slot 5 */
	memalign_fail_slot = 5;
	memalign_calls = 0;
	wiiuse_init(1);
	CHECK(memalign_calls == 3, "memalign called %d times, expected 3 (slots 3-5)", memalign_calls);
	CHECK(ws_wpad_cmdq_own == 0x18, "own-queue bits %#x, expected 0x18 (slots 3, 4)", ws_wpad_cmdq_own);
	for (i = 0; i < SLOTS; i++) {
		CHECK(wm[i].cmdq.first != NULL, "wrap: slot %d left zeroed", i);
		n = drain(i, &buf);
		first_round[i] = buf;
		if (i < 5)
			CHECK(n == COMMANDS, "slot %d handed out %d commands, expected %d", i, n, COMMANDS);
		else
			CHECK(n == 0 && buf == NULL, "slot 5 (no memory) handed out %d commands, expected none", n);
		if (i < 3)
			CHECK(buf == kernel_queue[i], "slot %d does not use libogc's own queue", i);
		else if (i < 5)
			CHECK(buf && buf != kernel_queue[i], "slot %d has no queue of its own", i);
	}

	/* Part 3: WPAD_Shutdown + WPAD_Init: same buffers, no new allocation but slot 5's retry */
	memalign_fail_slot = -1;
	memalign_calls = 0;
	wiiuse_init(1);
	CHECK(memalign_calls == 1, "second init called memalign %d times, expected 1 (slot 5)", memalign_calls);
	CHECK(ws_wpad_cmdq_own == 0x38, "own-queue bits %#x, expected 0x38", ws_wpad_cmdq_own);
	for (i = 0; i < SLOTS; i++) {
		n = drain(i, &buf);
		CHECK(n == COMMANDS, "second init: slot %d handed out %d commands", i, n);
		if (i < 5)
			CHECK(buf == first_round[i], "second init: slot %d got a new buffer", i);
	}

	printf("%s: wpad_queue, 6 slots, libogc 3.1 kernel heap of %d bytes\n", fails ? "FAIL" : "ok", KERNEL_HEAP);
	return fails ? 1 : 0;
}
