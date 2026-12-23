/* Host stand-in for libogc's ogc/lwp.h, mutex.h and cond.h: the types; the test defines the calls it needs. */
#ifndef WS_HOST_OGC_LWP_H
#define WS_HOST_OGC_LWP_H
#include <stdbool.h>
typedef unsigned int u32;
typedef int s32;
typedef unsigned char u8;
typedef u32 lwp_t, mutex_t, cond_t;
#define LWP_THREAD_NULL 0xffffffffu
#define LWP_MUTEX_NULL  0xffffffffu
#define LWP_COND_NULL   0xffffffffu
s32 LWP_CreateThread(lwp_t *thread, void *(*entry)(void *), void *arg, void *stack, u32 stack_size, u8 prio);
s32 LWP_MutexInit(mutex_t *mutex, bool recursive);
s32 LWP_MutexLock(mutex_t mutex);
s32 LWP_MutexUnlock(mutex_t mutex);
s32 LWP_CondInit(cond_t *cond);
s32 LWP_CondWait(cond_t cond, mutex_t mutex);
s32 LWP_CondSignal(cond_t cond);
#endif
