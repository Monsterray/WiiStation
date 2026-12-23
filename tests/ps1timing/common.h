#pragma once
#include <stdint.h>
#include <hwregs_c.h>

enum {
#define T(name, unit, what) name,
#include "tests.def"
#undef T
	NTESTS
};

/* One reading for a row; rows keep count, smallest, average and largest. */
void add(int id, uint32_t v);

/* The long clock: Timer 2 at 1/8 of the CPU clock, carried on in software. Call it at least every
   15 ms (it is a 16-bit counter). In units of 8 CPU cycles; CYC() makes a difference into cycles. */
void clock_start(void);
uint32_t now(void);
#define CYC(ticks) ((uint32_t)(ticks) * 8u)
#define SEC 4233600u                    /* one second of now() */
void wait_ticks(uint32_t t);

void dma_wait(int ch);
void spu_dma(int read, uint32_t addr, void *buf, int words);   /* words: a multiple of 16 */
int  cd_sound_heard(void);              /* 1: the SPU's CD capture buffer is not silent */

/* extra.c, padtest.c */
void mdec_suite(uint32_t *out);
void port_suite(void);                  /* controller and memory card in port 1; the card is only read */
void padtest_run(void);                 /* does not return */

/* cd.c */
int  cd_poll(void);                     /* interrupt number that came in (acknowledged), or 0 */
void cd_sector_dma(uint32_t *buf);
int  cd_setup(void);                    /* 0: no usable disc */
void cd_suite(void);
void cd_stream_start(void);             /* TONE.XA from its start, 2x, XA sound on */
void cd_pause(void);
int  cd_past_end(void);                 /* ends with cd_setup(), and its result */
