/* PS1 timing test disc: measures a console (or an emulator) and shows the results as QR codes.
   README.md says how to run it and tests.def lists what it measures. */
#include "common.h"
#include "qr.h"
#include <stdio.h>
#include <string.h>
#include <psxgpu.h>
#include <psxgte.h>
#include <psxapi.h>
#include <psxetc.h>
#include <psxspu.h>
#include <psxpad.h>

static struct { uint32_t n, min, max; uint64_t sum; } row[NTESTS];
static const char *const name[NTESTS] = {
#define T(id, unit, what) #id,
#include "tests.def"
#undef T
};

void add(int id, uint32_t v)
{
	if (!row[id].n || v < row[id].min) row[id].min = v;
	if (!row[id].n || v > row[id].max) row[id].max = v;
	row[id].sum += v;
	row[id].n++;
}

static uint32_t clk;
static uint16_t clk_last;

void clock_start(void) { TIMER_CTRL(2) = 0x0200; clk_last = 0; }

uint32_t now(void)
{
	uint16_t v = (uint16_t)TIMER_VALUE(2);
	clk += (uint16_t)(v - clk_last);
	clk_last = v;
	return clk;
}

void wait_ticks(uint32_t t)
{
	uint32_t s = now();
	while (now() - s < t) ;
}

void dma_wait(int ch)
{
	for (int i = 0; i < 4000000 && (DMA_CHCR(ch) & (1 << 24)); i++) ;
}

/* ---- tests run between quiet() and loud(): no interrupt reaches the CPU, I_STAT is polled ---- */

static uint16_t old_mask;
static uint32_t quiet_from, measured;

static void quiet(void)
{
	DrawSync(0);
	EnterCriticalSection();
	old_mask = IRQ_MASK;
	IRQ_MASK = 0;
	DMA_DPCR |= 0x08888888;
	clock_start();
	quiet_from = now();
}

static void loud(void)
{
	measured += now() - quiet_from;
	TIMER_CTRL(0) = 0;
	TIMER_CTRL(1) = 0x0100;             /* as the SDK's VSync() left it */
	TIMER_CTRL(2) = 0;
	GPU_GP1 = 0x04000002;
	DMA_DICR = DMA_DICR | 0x7F000000;
	IRQ_STAT = 0;
	IRQ_MASK = old_mask;
	ExitCriticalSection();
}

/* ---- video and timers ---- */

static uint32_t vblank(void)
{
	IRQ_STAT = (uint16_t)~1;
	uint32_t t = now();
	while (!(IRQ_STAT & 1) && now() - t < SEC) ;
	return now();
}

/* psx-spx: a count read while it changes can be wrong, so read until two agree */
static uint16_t hblanks(void)
{
	uint16_t a, b = (uint16_t)TIMER_VALUE(1);
	do { a = b; b = (uint16_t)TIMER_VALUE(1); } while (a != b);
	return a;
}

static uint32_t timer0(void)
{
	uint32_t a, b = TIMER_VALUE(0) & 0xFFFF;
	int k = 0;
	do { a = b; b = TIMER_VALUE(0) & 0xFFFF; } while (b - a > 40 && ++k < 100);
	return a;
}

static void frames(int id_time, int id_hbl, int n)
{
	for (int i = 0; i < 5; i++) vblank();
	TIMER_CTRL(1) = 0x0100;
	uint32_t t = vblank();
	uint16_t h = hblanks();
	for (int i = 0; i < n; i++) {
		uint32_t t2 = vblank();
		uint16_t h2 = hblanks();
		add(id_time, CYC(t2 - t));
		add(id_hbl, (uint16_t)(h2 - h));
		t = t2;
		h = h2;
	}
}

static void video_suite(void)
{
	GPU_GP1 = 0x08000025;
	frames(VID_FRAME_480I, VID_HBL_480I, 300);
	GPU_GP1 = 0x08000001;
	frames(VID_FRAME_240P, VID_HBL_240P, 600);

	TIMER_CTRL(1) = 0x0100;
	for (int i = 0; i < 100; i++) {
		uint16_t h = hblanks();
		while (hblanks() == h) ;
		uint32_t t = now();
		h = (uint16_t)(h + 65);
		while (hblanks() != h) (void)now();
		add(VID_LINE64, CYC(now() - t));
	}
	for (int m = -1; m < 3; m++)
		for (int i = 0; i < 20; i++) {
			vblank();
			TIMER_CTRL(0) = m < 0 ? 0x0100u : (uint32_t)(1 | m << 1);
			vblank();
			add(m < 0 ? VID_DOTS_FRAME : TMR0_SYNC0 + m, timer0());
		}
	for (int m = 0; m < 3; m++)
		for (int i = 0; i < 20; i++) {
			vblank();
			TIMER_CTRL(1) = (uint32_t)(0x0101 | m << 1);
			vblank();
			wait_ticks(SEC / 120);
			add(TMR1_SYNC0 + m, hblanks());
		}
}

/* ---- CPU: Timer 2 at the CPU clock around straight-line code ---- */

#define RUNS 16
static uint32_t ram_word[4];

/* Two runs to fill the instruction cache, then RUNS kept ones. Kept in an array first: add() could
   push the measured code out of the cache. The jumps through a register change nothing on a PS1 but a few
   cycles (CPU_EMPTY has them too); in a recompiling emulator they end the compiled block, without which
   both timer reads can fall in one block and return the same value. */
#define HERE(n) "la $8," #n "f\njr $8\nnop\n" #n ":\n"
#define TIMED(id, ptr, code) do { \
	static uint16_t v[RUNS + 2]; \
	TIMER_CTRL(2) = 0; \
	for (int i = 0; i < RUNS + 2; i++) { \
		uint32_t a = TIMER_VALUE(2); \
		__asm__ volatile(".set push\n.set noreorder\n" HERE(7) code "\n" HERE(8) ".set pop" \
			:: "r"(ptr) : "$8", "$9", "hi", "lo", "memory"); \
		v[i] = (uint16_t)(TIMER_VALUE(2) - a); \
	} \
	for (int i = 2; i < RUNS + 2; i++) add(id, v[i]); \
} while (0)

__attribute__((noinline, aligned(16))) static void nops(void)
{
	__asm__ volatile(".rept 256\nnop\n.endr");
}

static void cpu_suite(void)
{
	void *spad = (void *)0x1F800000;
	const void *rom = (const void *)0xBFC10000;

	TIMED(CPU_EMPTY, 0, "");
	TIMED(CPU_NOP256, 0, ".rept 256\nnop\n.endr");
	TIMED(CPU_LOOP1000, 0, "li $8,1000\n1: addiu $8,$8,-1\nbnez $8,1b\nnop");
	TIMED(CPU_MULT64, 0, "li $8,12345\n.rept 64\nmult $8,$8\nmflo $9\n.endr");
	TIMED(CPU_MULTBIG64, 0, "li $8,0x7FFFFFFF\n.rept 64\nmult $8,$8\nmflo $9\n.endr");
	TIMED(CPU_DIV64, 0, "li $8,12345\n.rept 64\ndivu $0,$8,$8\nmflo $9\n.endr");
	TIMED(CPU_LW_RAM, ram_word, ".rept 128\nlw $8,0(%0)\n.endr");
	TIMED(CPU_LW_UNC, (void *)((uint32_t)ram_word | 0xA0000000), ".rept 128\nlw $8,0(%0)\n.endr");
	TIMED(CPU_LW_SPAD, spad, ".rept 128\nlw $8,0(%0)\n.endr");
	TIMED(CPU_SW_RAM, ram_word, ".rept 128\nsw $0,0(%0)\n.endr");
	TIMED(CPU_SW_SPAD, spad, ".rept 128\nsw $0,0(%0)\n.endr");
	TIMED(CPU_LW_ROM, rom, ".rept 32\nlw $8,0(%0)\n.endr");
	TIMED(CPU_LBU_ROM, rom, ".rept 32\nlbu $8,0(%0)\n.endr");
	TIMED(CPU_LHU_IRQ, &IRQ_STAT, ".rept 64\nlhu $8,0(%0)\n.endr");
	TIMED(CPU_LW_GPUSTAT, &GPU_GP1, ".rept 64\nlw $8,0(%0)\n.endr");
	TIMED(CPU_LHU_SPU, &SPU_STAT, ".rept 32\nlhu $8,0(%0)\n.endr");
	TIMED(CPU_LBU_CD, &CD_STAT, ".rept 32\nlbu $8,0(%0)\n.endr");
	TIMED(CPU_RTPT32, 0, ".rept 32\n.word 0x4A280030\nmfc2 $8,$24\nnop\n.endr");
	TIMED(CPU_NCDT32, 0, ".rept 32\n.word 0x4AF80416\nmfc2 $8,$24\nnop\n.endr");

	TIMER_CTRL(2) = 0;
	for (int i = 0; i < RUNS; i++) {
		FlushCache();
		uint32_t a = TIMER_VALUE(2);
		nops();
		add(CPU_NOP256_COLD, (TIMER_VALUE(2) - a) & 0xFFFF);
		a = TIMER_VALUE(2);
		((void (*)(void))((uint32_t)nops | 0xA0000000))();
		add(CPU_NOP256_UNC, (TIMER_VALUE(2) - a) & 0xFFFF);
	}
	clock_start();
}

/* ---- DMA and GPU ---- */

static uint32_t big[8192];

static void gp0_ready(void)
{
	for (int i = 0; i < 4000000 && !(GPU_GP1 & (1 << 26)); i++) ;
}

static void image_dma(void)
{
	gp0_ready();
	GPU_GP1 = 0x04000002;
	GPU_GP0 = 0xA0000000;
	GPU_GP0 = 640;                      /* right of the picture */
	GPU_GP0 = 256 << 16 | 64;
	DMA_MADR(2) = (uint32_t)big;
	DMA_BCR(2) = 512 << 16 | 16;
	DMA_CHCR(2) = 0x01000201;
}

static void gpu_time(int id, const uint32_t *cmd, int n)
{
	for (int i = 0; i < 16; i++) {
		gp0_ready();
		uint32_t t = now();
		for (int k = 0; k < n; k++) GPU_GP0 = cmd[k];
		gp0_ready();
		add(id, CYC(now() - t));
	}
}

/* Textures come from 640,0: a filled area, so no texel is 0 (0 is transparent). Its colors are the palette too. */
static void texture_suite(void)
{
	enum { P4 = 10, P16 = 10 | 2 << 7, PAL = 55 | 200 << 6 };
	static const uint32_t fill[] = { 0x02408020, 640, 256 << 16 | 256 };
	static const uint32_t flat[] = { 0x20806040, 0, 240, 240 << 16 };
	static const uint32_t tex4[] = { 0x24808080, 0, (uint32_t)PAL << 16, 240, P4 << 16 | 240, 240 << 16, 240 << 8 };
	static const uint32_t tex16[] = { 0x24808080, 0, 0, 240, P16 << 16 | 240, 240 << 16, 240 << 8 };
	static const uint32_t gtex[] = { 0x34FF8080, 0, (uint32_t)PAL << 16, 0x0080FF80, 240, P4 << 16 | 240,
		0x008080FF, 240 << 16, 240 << 8 };
	static const uint32_t spr4[] = { 0xE1000000 | P4, 0x64808080, 0, (uint32_t)PAL << 16, 240 << 16 | 240 };
	static const uint32_t spr16[] = { 0xE1000000 | P16, 0x64808080, 0, 0, 240 << 16 | 240 };
	static const uint32_t line[] = { 0x40FFFFFF, 0, 239 << 16 | 239 };
	static const uint32_t copy[] = { 0x80000000, 0, 320, 240 << 16 | 256 };

	gp0_ready();
	for (int i = 0; i < 3; i++) GPU_GP0 = fill[i];
	gpu_time(GPU_TRI_FLAT, flat, 4);
	gpu_time(GPU_TRI_TEX4, tex4, 7);
	gpu_time(GPU_TRI_TEX16, tex16, 7);
	gpu_time(GPU_TRI_GTEX4, gtex, 9);
	gpu_time(GPU_SPR_TEX4, spr4, 5);
	gpu_time(GPU_SPR_TEX16, spr16, 5);
	gpu_time(GPU_LINE, line, 3);
	gpu_time(GPU_COPY, copy, 4);

	gp0_ready();
	GPU_GP0 = 0xE1000000 | P4;
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t *p = &big[i * 4], uv = (i * 8 & 0x78) | (i / 16 * 8) << 8;
		p[0] = 3u << 24 | (i < 255 ? (uint32_t)(p + 4) & 0xFFFFFF : 0xFFFFFF);
		p[1] = 0x74808080;
		p[2] = (i / 16 * 12) << 16 | (i % 16 * 12);
		p[3] = (uint32_t)PAL << 16 | uv;
	}
	for (int i = 0; i < 16; i++) {
		gp0_ready();
		GPU_GP1 = 0x04000002;
		uint32_t t = now();
		DMA_MADR(2) = (uint32_t)big;
		DMA_BCR(2) = 0;
		DMA_CHCR(2) = 0x01000401;
		dma_wait(2);
		gp0_ready();
		add(GPU_SPR8_256, CYC(now() - t));
	}
	for (int i = 0; i < 16; i++) {
		gp0_ready();
		GPU_GP1 = 0x04000000;
		GPU_GP0 = 0xC0000000;
		GPU_GP0 = 640;
		GPU_GP0 = 256 << 16 | 64;
		GPU_GP1 = 0x04000003;
		for (int k = 0; k < 100000 && !(GPU_GP1 & (1 << 27)); k++) ;
		uint32_t t = now();
		DMA_MADR(2) = (uint32_t)big;
		DMA_BCR(2) = 512 << 16 | 16;
		DMA_CHCR(2) = 0x01000200;
		dma_wait(2);
		add(DMA_GPU_READ, CYC(now() - t));
	}
	GPU_GP1 = 0x04000000;
}

static void dma_gpu_suite(void)
{
	static const uint32_t area[] = { 0xE3000000, 0xE4000000 | 511 << 10 | 1023, 0xE5000000, 0xE6000000 };
	static const uint32_t fill[] = { 0x02000000, 0, 240 << 16 | 320 };
	static const uint32_t rect[] = { 0x60204060, 0, 240 << 16 | 256 };
	static const uint32_t semi[] = { 0x62204060, 0, 240 << 16 | 256 };
	static const uint32_t tri[] = { 0x30FF0000, 0, 0x0000FF00, 240, 0x000000FF, 240 << 16 };

	for (int i = 0; i < 16; i++) {
		uint32_t t = now();
		DMA_MADR(6) = (uint32_t)&big[4095];
		DMA_BCR(6) = 4096;
		DMA_CHCR(6) = 0x11000002;
		dma_wait(6);
		add(DMA_OTC4096, CYC(now() - t));
	}
	memset(big, 0, sizeof big);
	for (int i = 0; i < 16; i++) {
		uint32_t t = now();
		image_dma();
		dma_wait(2);
		add(DMA_GPU_IMG, CYC(now() - t));
		image_dma();
		uint32_t n = 0;
		while (DMA_CHCR(2) & (1 << 24)) n++;
		add(DMA_GPU_IMG_CPU, n);
	}
	for (int i = 0; i < 1024; i++) big[i] = i < 1023 ? (uint32_t)&big[i + 1] & 0xFFFFFF : 0xFFFFFF;
	for (int i = 0; i < 16; i++) {
		gp0_ready();
		uint32_t t = now();
		DMA_MADR(2) = (uint32_t)big;
		DMA_BCR(2) = 0;
		DMA_CHCR(2) = 0x01000401;
		dma_wait(2);
		add(DMA_GPU_LIST, CYC(now() - t));
	}
	gp0_ready();
	GPU_GP1 = 0x04000000;
	for (int i = 0; i < 4; i++) GPU_GP0 = area[i];
	gpu_time(GPU_FILL, fill, 3);
	gpu_time(GPU_RECT, rect, 3);
	gpu_time(GPU_RECT_SEMI, semi, 3);
	gpu_time(GPU_TRI_GOURAUD, tri, 6);
	texture_suite();
}

/* ---- SPU ---- */

void spu_dma(int read, uint32_t addr, void *b, int words)
{
	uint16_t ctrl = (uint16_t)(SPU_CTRL & ~0x30);
	SPU_DMA_CTRL = 4;
	BUS_SPU_CFG = read ? 0x220931E1 : 0x200931E1;   /* psx-spx: SPU DMA reads need the first */
	SPU_CTRL = ctrl;
	for (int i = 0; i < 1000 && (SPU_STAT & 0x30); i++) ;
	SPU_ADDR = (uint16_t)(addr >> 3);
	ctrl = (uint16_t)(ctrl | (read ? 0x30 : 0x20));
	SPU_CTRL = ctrl;
	for (int i = 0; i < 1000 && (SPU_STAT & 0x30) != (ctrl & 0x30); i++) ;
	DMA_MADR(4) = (uint32_t)b;
	DMA_BCR(4) = (uint32_t)(words / 16) << 16 | 16;
	DMA_CHCR(4) = read ? 0x01000200 : 0x01000201;
	dma_wait(4);
}

int cd_sound_heard(void)
{
	static int16_t cap[512];
	spu_dma(1, 0, cap, 256);
	for (int i = 0; i < 512; i++) if (cap[i] > 256 || cap[i] < -256) return 1;
	return 0;
}

/* not 1000h: SpuInit() leaves all 24 voices looping there, and each would raise the SPU IRQ */
enum { SAMPLE = 0x8000, SCRATCH = 0x2000 };

static void spu_suite(void)
{
	static uint8_t adpcm[16 * 16];
	memset(adpcm, 0, sizeof adpcm);
	adpcm[1] = 4;                       /* loop start */
	adpcm[15 * 16 + 1] = 3;             /* end, back to the start */

	for (int i = 0; i < 8; i++) {
		uint32_t t = now();
		spu_dma(0, SCRATCH, big, 4096);
		add(DMA_SPU_WR, CYC(now() - t));
		t = now();
		spu_dma(1, SCRATCH, big, 4096);
		add(DMA_SPU_RD, CYC(now() - t));
	}
	spu_dma(0, SAMPLE, adpcm, sizeof adpcm / 4);
	SPU_CH_VOL_L(0) = 0;
	SPU_CH_VOL_R(0) = 0;
	SPU_CH_FREQ(0) = 0x1000;
	SPU_CH_ADDR(0) = SAMPLE >> 3;
	SPU_CH_ADSR1(0) = 0x00FF;
	SPU_CH_ADSR2(0) = 0;
	for (int i = 0; i < 10; i++) {
		SPU_KEY_OFF1 = 1;
		wait_ticks(SEC / 100);
		uint32_t t = now();
		SPU_KEY_ON1 = 1;
		wait_ticks(SEC / 1000);         /* key on clears the old ENDX */
		while (!(SPU_CHAN_STATUS1 & 1) && now() - t < SEC) ;
		add(SPU_ENDX_448, CYC(now() - t));
	}
	SPU_IRQ_ADDR = SAMPLE >> 3;
	uint32_t last = 0;
	for (int i = 0; i < 201; i++) {
		SPU_CTRL = (uint16_t)(SPU_CTRL & ~0x40);
		for (int k = 0; k < 1000 && (SPU_STAT & 0x40); k++) ;
		IRQ_STAT = (uint16_t)~(1 << 9);
		SPU_CTRL = (uint16_t)(SPU_CTRL | 0x40);
		uint32_t t = now();
		while (!(IRQ_STAT & (1 << 9)) && now() - t < SEC) ;
		if (!(IRQ_STAT & (1 << 9))) break;
		t = now();
		if (i) add(SPU_IRQ_448, CYC(t - last));
		last = t;
		wait_ticks(SEC / 400);          /* until the voice has left the block */
	}
	SPU_CTRL = (uint16_t)(SPU_CTRL & ~0x40);
	SPU_KEY_OFF1 = 1;
}

/* ---- a frame of game-like work: CPU, drawing, sound and disc streaming together ---- */

static uint32_t sector[512], got, lost, want;

static void load_disc(void)
{
	(void)now();
	if (cd_poll() != 1) return;
	cd_sector_dma(sector);
	uint32_t n = sector[0];
	got++;
	if (n > want) lost += (n - want) - (n / 8 - want / 8);
	want = n % 8 == 7 ? n + 2 : n + 1;
}

static void load_pass(void)
{
	uint32_t late = 0;
	got = lost = 0;
	want = 1;
	cd_stream_start();
	vblank();
	for (int f = 0; f < 1080; f++) {
		IRQ_STAT = (uint16_t)~1;
		uint32_t t = now();
		DMA_MADR(6) = (uint32_t)&big[1023];
		DMA_BCR(6) = 1024;
		DMA_CHCR(6) = 0x11000002;
		dma_wait(6);
		for (int k = 0; k < 20; k++) {      /* sums over 4 KB of RAM, as game logic would */
			for (int i = 1024; i < 2048; i++) big[i] = big[i] * 5 + (uint32_t)k;
			load_disc();
			gp0_ready();
			GPU_GP0 = 0x62000000u | (uint32_t)(f * 8 + k * 0x050301);
			GPU_GP0 = (uint32_t)((k * 9) << 16 | ((f + k * 13) & 255));
			GPU_GP0 = 64 << 16 | 64;
		}
		gp0_ready();
		(void)cd_sound_heard();
		add(LOAD_WORK, CYC(now() - t));
		if (IRQ_STAT & 1) late++;
		while (!(IRQ_STAT & 1)) load_disc();
	}
	cd_pause();
	add(LOAD_LATE, late);
	add(LOAD_SECTORS, got);
	add(LOAD_LOST, lost);
}

/* ---- results: rows, a CRC-32, base64, one QR code per page ---- */

enum { HEAD = 10, CHUNK = 144 };        /* "PT1 01/12 " + text = QR_MAX */
static uint8_t raw[4096];
static char text[6000];
static int pages;

static uint8_t *var(uint8_t *p, uint32_t v)
{
	for (; v > 127; v >>= 7) *p++ = (uint8_t)(v | 128);
	*p++ = (uint8_t)v;
	return p;
}

static void pack(void)
{
	static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	uint8_t *p = raw;
	printf("PS1TIMING 1 begin\n");
	for (int i = 0; i < NTESTS; i++) {
		if (!row[i].n) { printf("PT %s 0\n", name[i]); continue; }
		uint32_t avg = (uint32_t)((row[i].sum + row[i].n / 2) / row[i].n);
		printf("PT %s %u %u %u %u\n", name[i], (unsigned)row[i].n, (unsigned)row[i].min, (unsigned)avg,
			(unsigned)row[i].max);
		p = var(p, (uint32_t)i);
		p = var(p, row[i].n);
		p = var(p, row[i].min);
		p = var(p, avg - row[i].min);
		p = var(p, row[i].max - avg);
	}
	printf("PS1TIMING 1 end\nmeasured for %u seconds\n", (unsigned)(measured / SEC));
	uint32_t crc = 0xFFFFFFFF;
	for (uint8_t *q = raw; q < p; q++) {
		crc ^= *q;
		for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320 & (0u - (crc & 1)));
	}
	crc = ~crc;
	for (int k = 0; k < 4; k++) *p++ = (uint8_t)(crc >> (8 * k));
	int n = (int)(p - raw), o = 0;
	p[0] = p[1] = 0;
	for (int i = 0; i < n; i += 3) {
		uint32_t w = (uint32_t)(raw[i] << 16 | raw[i + 1] << 8 | raw[i + 2]);
		for (int k = 0; k < 4; k++) text[o++] = i + k > n ? '=' : b64[(w >> (18 - 6 * k)) & 63];
	}
	text[o] = 0;
	pages = (o + CHUNK - 1) / CHUNK;
}

/* ---- screen ---- */

static int msg_font, page_font;
static uint8_t padbuf[2][34];
static uint16_t prev_buttons = 0xFFFF;

/* the button newly pressed, alone on controller 1; 0: none */
static uint16_t pressed(void)
{
	const PADTYPE *pad = (const PADTYPE *)padbuf[0];
	uint16_t b = pad->stat == 0 ? pad->btn : 0xFFFF;
	uint16_t hit = prev_buttons == 0xFFFF ? (uint16_t)~b : 0;
	prev_buttons = b;
	return hit;
}

static void screen(int r, int g, int b)
{
	DISPENV disp;
	DRAWENV draw;
	SetDefDispEnv(&disp, 0, 0, 320, 240);
	SetDefDrawEnv(&draw, 0, 0, 320, 240);
	setRGB0(&draw, r, g, b);
	draw.isbg = 1;
	PutDispEnv(&disp);
	PutDrawEnv(&draw);
	DrawSync(0);
	SetDispMask(1);
}

static void say(const char *line, int step)
{
	screen(0, 0, 60);
	FntPrint(msg_font, "PS1 TIMING TEST 1\n\n%s\n\n", line);
	if (step) FntPrint(msg_font, "STEP %d OF 7\n\nTHE PICTURE MAY JUMP OR GO DARK.\nDO NOT OPEN THE LID.\n", step);
	FntFlush(msg_font);
	DrawSync(0);
	VSync(0);
}

static void show_page(int i)
{
	enum { M = QR_SIZE + 8, W = M * 4 };        /* 4 white modules around the code, 4 pixels each */
	static uint8_t m[QR_SIZE][QR_SIZE];
	static uint16_t pic[W * W];
	static char s[QR_MAX + 1];
	sprintf(s, "PT1 %02d/%02d ", i + 1, pages);
	strncpy(s + HEAD, text + i * CHUNK, CHUNK);
	s[HEAD + CHUNK] = 0;
	qr_make(s, (int)strlen(s), m);
	for (int y = 0; y < W; y++)
		for (int x = 0; x < W; x++) {
			int a = x / 4 - 4, b = y / 4 - 4;
			int dark = a >= 0 && b >= 0 && a < QR_SIZE && b < QR_SIZE && m[b][a];
			pic[y * W + x] = dark ? 0x0000 : 0x7FFF;
		}
	RECT r = { (320 - W) / 2, 6, W, W };
	screen(0, 0, 60);
	LoadImage(&r, (const uint32_t *)pic);
	DrawSync(0);
	FntPrint(page_font, "PAGE %d OF %d   START: 10 MIN TEST", i + 1, pages);
	FntFlush(page_font);
	DrawSync(0);
}

int main(void)
{
	ResetGraph(0);
	SetVideoMode(MODE_NTSC);
	InitGeom();
	SpuInit();
	SPU_CD_VOL_L = SPU_CD_VOL_R = 0x2000;
	SPU_CTRL = 0xC001;
	FntLoad(960, 0);
	msg_font = FntOpen(16, 24, 300, 200, 0, 256);
	page_font = FntOpen(24, 222, 290, 16, 0, 64);
	InitPAD(padbuf[0], 34, padbuf[1], 34);
	StartPAD();
	ChangeClearPAD(0);

	say("STARTS BY ITSELF IN 10 SECONDS.\nABOUT 7 MINUTES. THEN FILM THE CODES\nWITH A PHONE.\n\n"
		"START:  BEGIN NOW\nSELECT: PADTEST DX\n        (CONTROLLER TESTER)", 0);
	for (int i = 0; i < 600; i++) {
		VSync(0);
		uint16_t b = pressed();
		if (b == PAD_SELECT) padtest_run();
		if (b == PAD_START) break;
	}

	add(ENV_BIOS_DATE, *(volatile uint32_t *)0xBFC00100);
	GPU_GP1 = 0x10000007;
	add(ENV_GPU, GPU_GP0 & 0xFFFFFF);

	say("VIDEO AND TIMERS", 1); quiet(); video_suite(); loud();
	say("PROCESSOR", 2); quiet(); cpu_suite(); loud();
	say("DRAWING AND TRANSFERS", 3); quiet(); dma_gpu_suite(); mdec_suite(big); loud();
	say("SOUND CHIP", 4); quiet(); spu_suite(); loud();
	say("CONTROLLER AND MEMORY CARD", 5); quiet(); port_suite(); loud();
	say("DISC (ABOUT 5 MINUTES)", 6);
	quiet();
	int disc = cd_setup();
	if (disc) cd_suite();
	loud();
	if (disc) {
		say("EVERYTHING AT ONCE", 7); quiet(); load_pass(); disc = cd_past_end(); loud();
	}

	for (;;) {
		pack();
		for (int i = 0, again = 0; !again; i = (i + 1) % pages) {
			show_page(i);
			for (int k = 0; k < 120 && !again; k++) {
				VSync(0);
				again = disc && pressed() == PAD_START;
			}
		}
		for (int k = 1; k <= 33; k++) {
			char s[64];
			sprintf(s, "10 MINUTE TEST: PASS %d OF 33", k);
			say(s, 0); quiet(); load_pass(); loud();
		}
	}
}
