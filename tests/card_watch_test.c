/* card_watch_test.c - when the card-removal thread looks (src/wii/fileBrowser/card_watch.c), on the host.
 *
 *     sh tests/menu_engine/run.sh card_watch
 *
 * The thread's own code runs here, on stand-ins for libogc's calls. Each time it sleeps or waits it has given the CPU
 * away: the stand-in then runs the next step of the game's script, as another thread would. Checked: one look a second
 * in the menu; none in a game, also after the memory-card saves inside it (each a pause and a resume); no wake-up at
 * all while paused; a look only under the lock a pause takes, so a pause waits for it.
 * Exit status = the number of failed checks. */
#include <setjmp.h>
#include <stdio.h>
#include <unistd.h>
#include <ogc/lwp.h>
#include "../src/wii/fileBrowser/card_watch.h"

static int failures, checks;
static void check(int ok, const char *what, int got, int want)
{
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL: %s (%d, want %d)\n", what, got, want);
	}
}

static jmp_buf script_end;
static void *(*thread_main)(void *);
static int locked, looks, sleeps, slept_us, waits, signals;

s32 LWP_CreateThread(lwp_t *t, void *(*entry)(void *), void *arg, void *stack, u32 size, u8 prio)
{
	(void)arg; (void)stack; (void)size;
	*t = 1;
	thread_main = entry;
	check(prio < 64, "below the emulator", prio, 63);
	return 0;
}
s32 LWP_MutexInit(mutex_t *m, bool recursive) { (void)recursive; *m = 1; return 0; }
s32 LWP_CondInit(cond_t *c) { *c = 1; return 0; }
s32 LWP_MutexLock(mutex_t m) { check(m == 1 && !locked, "lock: free when taken", locked, 0); locked = 1; return 0; }
s32 LWP_MutexUnlock(mutex_t m) { check(m == 1 && locked, "unlock: held", locked, 1); locked = 0; return 0; }
s32 LWP_CondSignal(cond_t c) { (void)c; signals++; return 0; }

static void look(void)
{
	check(locked, "a look holds the lock", locked, 1);
	looks++;
}

static void save_card(void)
{
	card_watch_pause();
	card_watch_resume();
}

int usleep(useconds_t us)   /* the thread sleeps between two looks: the menu's steps */
{
	check(!locked, "asleep without the lock", locked, 0);
	slept_us = (int)us;
	switch (++sleeps) {
	case 1: case 2: case 3:          /* the menu, files read there */
		check(looks == sleeps - 1, "menu: one look per second", looks, sleeps - 1);
		save_card();
		break;
	case 4:                          /* a game starts */
		card_watch_pause();
		looks = signals = 0;
		break;
	default:
		longjmp(script_end, 1);
	}
	return 0;
}

s32 LWP_CondWait(cond_t c, mutex_t m)   /* the thread waits for the end of the pauses: the game's steps */
{
	(void)c;
	LWP_MutexUnlock(m);
	waits++;
	check(waits == 1, "in a game the thread wakes once, at its end", waits, 1);
	save_card();
	save_card();
	check(looks == 0, "in a game, after two card saves: no look", looks, 0);
	check(signals == 0, "in a game, after two card saves: the thread sleeps on", signals, 0);
	card_watch_resume();             /* back in the menu */
	check(signals == 1, "the game's end wakes the thread", signals, 1);
	LWP_MutexLock(m);
	return 0;
}

int main(void)
{
	card_watch_start(look);
	if (!setjmp(script_end))
		thread_main(NULL);
	check(waits == 1, "the game's pause was waited out", waits, 1);
	check(looks == 1, "after the game: it looks again", looks, 1);
	check(slept_us == 1000000, "one second between looks", slept_us, 1000000);
	printf("card_watch: %d checks, %d failed\n", checks, failures);
	return failures > 255 ? 255 : failures;
}
