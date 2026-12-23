/* card_watch.h - the thread that notices when the SD card or USB drive is pulled out. It looks once a second while
 * nobody holds it paused. Pauses nest and any thread may pause: it looks again when every pause has ended, so a
 * memory-card save inside a game leaves the game's own pause in place. */
#ifndef CARD_WATCH_H
#define CARD_WATCH_H

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the thread: look() is called once a second. Before any other thread uses pause or resume. */
void card_watch_start(void (*look)(void));

/* When this returns, look() is not running and will not run until the matching card_watch_resume(). */
void card_watch_pause(void);
void card_watch_resume(void);

#ifdef __cplusplus
}
#endif

#endif
