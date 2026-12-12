/* Host stand-in for libogc's ogc/cache.h (tests/lc_mask_test.c defines these and counts the calls). */
#ifndef WS_HOST_OGC_CACHE_H
#define WS_HOST_OGC_CACHE_H
void LCEnable(void);
void LCDisable(void);
int LCIsEnable(void);
void *LCGetBase(void);
void DCFlushRange(void *p, unsigned n);
void DCInvalidateRange(void *p, unsigned n);
#endif
