/* Host stand-in for libogc's ogc/system.h: the MEM2 arena calls src/wii/wpad_queue.c makes
 * (tests/wpad_queue_test.c defines them over an arena of its own). */
#ifndef WS_HOST_OGC_SYSTEM_H
#define WS_HOST_OGC_SYSTEM_H
void *SYS_GetArena2Lo(void);
void *SYS_GetArena2Hi(void);
void SYS_SetArena2Hi(void *newHi);
#endif
