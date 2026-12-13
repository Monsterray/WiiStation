/* Host stand-in for libogc v3.1's wiiuse/wiiuse.h: only the parts src/wii/wpad_queue.c uses.
 * struct cmd_blk_t keeps libogc's layout (72 bytes on the Wii); wiimote_t only unid and cmdq. */
#ifndef WS_HOST_WIIUSE_H
#define WS_HOST_WIIUSE_H
#include "../ogc/lwp_queue.h"

struct cmd_blk_t {
	lwp_node node;
	unsigned char data[48];
	unsigned len;
	int state;
	void *cb;
	struct cmd_blk_t *next;
};

struct wiimote_t {
	int unid;
	const lwp_queue cmdq;   /* WCONST in libogc's header */
};
#endif
