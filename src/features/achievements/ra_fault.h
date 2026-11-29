/* A fixture on the card that plays the RetroAchievements server, for tests (ra_fault.c). Debug and play
 * builds only (PERF_PROF); the release build has none of it (scripts/make_release.py checks). */
#ifndef RA_FAULT_H
#define RA_FAULT_H

/* If sd:/wiistation/achievements/test_fault.txt exists, install it as the transport's request backend
 * (ra_transport_set_backend): no request leaves the console, and the network is not started. */
void ra_fault_install(void);

/* A game load begins: the requests after this are load N (load=N in a rule). */
void ra_fault_load(void);

#endif
