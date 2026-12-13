/* Host stand-in for libogc v3.1's ogc/lwp_queue.h: the queue layout (copied) and the calls
 * src/wii/wpad_queue.c makes; tests/wpad_queue_test.c defines them as libogc does. */
#ifndef WS_HOST_OGC_LWP_QUEUE_H
#define WS_HOST_OGC_LWP_QUEUE_H
typedef struct _lwpnode {
	struct _lwpnode *next;
	struct _lwpnode *prev;
} lwp_node;

typedef struct _lwpqueue {
	lwp_node *first;
	lwp_node *perm_null;
	lwp_node *last;
} lwp_queue;

void __lwp_queue_initialize(lwp_queue *, void *, unsigned, unsigned);
lwp_node *__lwp_queue_get(lwp_queue *);
#endif
