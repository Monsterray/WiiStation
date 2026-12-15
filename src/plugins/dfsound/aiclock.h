#ifndef __P_AICLOCK_H__
#define __P_AICLOCK_H__

/* The Wii's audio interface plays exactly 48000.0 Hz, locked to the CPU time base
 * (wii-bench facts timing.ai-sample-counter.read and timing.ai-dma.blocks-left: 48000.0 Hz
 * against the time base within 0.00006 %; 6000.00 DMA blocks a second; fact
 * timing.ai-sample-counter.drift, wii-bench d132101: deviation under 0.0001 ppm over 600 s
 * on devwii and lrwii). So how far a
 * driver's output has advanced between two events is known from the time base alone, to
 * the tick, with no sample counter read. The drivers stamp the moment their consumer
 * (AESND callback, SDL callback) takes a block and measure the queue in frames from that:
 * a 24 ms staircase becomes a ramp. Nothing here touches PS1 timing; emulated cycles stay
 * the only clock the mixer and the PS1 timers see. */

#include <ogc/lwp_watchdog.h>

#define AI_OUT_HZ    48000u               /* the AI sample rate: exact, not "close" */
#define AI_TB_HZ     (TB_TIMER_CLOCK * 1000u)   /* 60,750,000 ticks a second */

/* the low 32 bits of the time base: differences stay valid up to 70 s; a driver only ever
 * subtracts stamps that are milliseconds apart. Cheap and safe at interrupt time. */
static inline unsigned ai_tick(void) { return (unsigned)gettick(); }

/* frames a stream running at hz advances in `ticks` time-base ticks */
static inline unsigned ai_ticks_to_frames(unsigned ticks, unsigned hz)
{
    return (unsigned)(((unsigned long long)ticks * hz) / AI_TB_HZ);
}

/* The queue depth the drivers aim for, from the SoundLatency setting (wiiSXconfig.h), read at
 * the driver's init: Low 50 ms, Normal 75 ms, High 125 ms. */
extern char soundLatency;
static inline unsigned ai_queue_ms(void)
{
    return soundLatency == 0 ? 50u : soundLatency == 2 ? 125u : 75u;
}

#endif
