/* Host stand-in for newlib's malloc.h: tests/wpad_queue_test.c defines memalign (and can make it fail). */
#ifndef WS_HOST_MALLOC_H
#define WS_HOST_MALLOC_H
#include <stddef.h>
void *memalign(size_t align, size_t size);
#endif
