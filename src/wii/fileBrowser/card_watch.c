/* card_watch.c - see card_watch.h */
#include <stddef.h>
#include <unistd.h>
#include <ogc/lwp.h>
#include <ogc/mutex.h>
#include <ogc/cond.h>
#include "card_watch.h"

#define WATCH_PRIO      40           /* below the emulator (64): Docs/reference/system/THREADS.md */
#define WATCH_PERIOD_US 1000000

static mutex_t lock = LWP_MUTEX_NULL;   /* pauses, and held while look() runs: a pause waits for it to end */
static cond_t resumed = LWP_COND_NULL;  /* pauses became 0 */
static int pauses;
static void (*look_fn)(void);

static void *watch_main(void *arg)
{
	(void)arg;
	for (;;) {
		usleep(WATCH_PERIOD_US);
		LWP_MutexLock(lock);
		while (pauses)
			LWP_CondWait(resumed, lock);
		look_fn();
		LWP_MutexUnlock(lock);
	}
	return NULL;
}

void card_watch_start(void (*look)(void))
{
	lwp_t thread;

	look_fn = look;
	LWP_MutexInit(&lock, false);
	LWP_CondInit(&resumed);
	LWP_CreateThread(&thread, watch_main, NULL, NULL, 0, WATCH_PRIO);
}

void card_watch_pause(void)
{
	LWP_MutexLock(lock);
	pauses++;
	LWP_MutexUnlock(lock);
}

void card_watch_resume(void)
{
	LWP_MutexLock(lock);
	if (--pauses == 0)
		LWP_CondSignal(resumed);
	LWP_MutexUnlock(lock);
}
