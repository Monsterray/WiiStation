/* The video decoder (MDEC), and the controller and memory card port. Register use follows psx-spx. */
#include "common.h"
#include <string.h>

/* ---- MDEC ---- */

enum { BLOCKS = 32 * 6 };               /* 32 macroblocks of 6 blocks */

static const int16_t scale[64] = {
	0x5A82, 0x5A82, 0x5A82, 0x5A82, 0x5A82, 0x5A82, 0x5A82, 0x5A82,
	0x7D8A, 0x6A6D, 0x471C, 0x18F8, -0x18F9, -0x471D, -0x6A6E, -0x7D8B,
	0x7641, 0x30FB, -0x30FC, -0x7642, -0x7642, -0x30FC, 0x30FB, 0x7641,
	0x6A6D, -0x18F9, -0x7D8B, -0x471D, 0x471C, 0x7D8A, 0x18F8, -0x6A6E,
	0x5A82, -0x5A83, -0x5A83, 0x5A82, 0x5A82, -0x5A83, -0x5A83, 0x5A82,
	0x471C, -0x7D8B, 0x18F8, 0x6A6D, -0x6A6E, -0x18F9, 0x7D8A, -0x471D,
	0x30FB, -0x7642, 0x7641, -0x30FC, -0x30FC, 0x7641, -0x7642, 0x30FB,
	0x18F8, -0x471D, 0x6A6D, -0x7D8B, 0x7D8A, -0x6A6E, 0x471C, -0x18F9,
};

static int mdec_idle(void)
{
	uint32_t t = now();
	while ((MDEC1 & (1u << 29)) && now() - t < SEC / 10) ;
	return !(MDEC1 & (1u << 29));
}

static void mdec_put(uint32_t w)
{
	for (int i = 0; i < 10000 && (MDEC1 & (1u << 30)); i++) ;
	MDEC0 = w;
}

static void mdec_time(int id, uint32_t cmd, uint32_t *in, int in_words, uint32_t *out, int out_words)
{
	for (int i = 0; i < 16; i++) {
		if (!mdec_idle()) return;
		uint32_t t = now();
		mdec_put(cmd | (uint32_t)in_words);
		DMA_MADR(0) = (uint32_t)in;
		DMA_BCR(0) = (uint32_t)(in_words / 32) << 16 | 32;
		DMA_CHCR(0) = 0x01000201;
		DMA_MADR(1) = (uint32_t)out;
		DMA_BCR(1) = (uint32_t)(out_words / 32) << 16 | 32;
		DMA_CHCR(1) = 0x01000200;
		while ((DMA_CHCR(1) & (1 << 24)) && now() - t < SEC / 10) ;
		if (DMA_CHCR(1) & (1 << 24)) {      /* it hangs: no value, and nothing left running */
			DMA_CHCR(0) = DMA_CHCR(1) = 0;
			return;
		}
		add(id, CYC(now() - t));
	}
}

void mdec_suite(uint32_t *out)              /* out: 6144 words */
{
	static uint32_t easy[BLOCKS], busy[BLOCKS * 8];
	uint32_t w[32];

	for (int i = 0; i < BLOCKS; i++) {
		easy[i] = 0xFE000440;               /* DC 40h at quantizer 1, end of block */
		busy[i * 8] = 0x00040440;
		for (int k = 1; k < 7; k++) busy[i * 8 + k] = 0x00040004;
		busy[i * 8 + 7] = 0xFE000004;
	}
	for (int k = 0; k < 2; k++) {
		MDEC1 = 0x80000000;
		MDEC1 = 0x60000000;
		mdec_put(0x40000001);
		for (int i = 0; i < 32; i++) mdec_put(0x02020202);
		mdec_put(0x60000000);
		memcpy(w, scale, sizeof w);
		for (int i = 0; i < 32; i++) mdec_put(w[i]);
		uint32_t cmd = k ? 0x30000000 : 0x38000000;
		int words = k ? 6144 : 4096;
		mdec_time(k ? MDEC_24_EASY : MDEC_15_EASY, cmd, easy, BLOCKS, out, words);
		mdec_time(k ? MDEC_24_BUSY : MDEC_15_BUSY, cmd, busy, BLOCKS * 8, out, words);
	}
	MDEC1 = 0x80000000;
}

/* ---- port 1: controller, memory card. The card is only read; no write command is in this program. ---- */

static int reply;

/* Sends a byte, keeps the reply, and waits for the device's /ACK. 0: none came. */
static int port_byte(int out, int id, uint32_t limit)
{
	uint32_t t = now();
	while (!(SIO_STAT(0) & 1) && now() - t < SEC / 1000) ;
	SIO_DATA(0) = (uint8_t)out;
	while (!(SIO_STAT(0) & 2) && now() - t < SEC / 500) ;
	t = now();
	reply = SIO_DATA(0);
	if (id < 0) return 1;                   /* the last byte has no /ACK */
	while (!(IRQ_STAT & 0x80) && now() - t < limit) ;
	if (!(IRQ_STAT & 0x80)) return 0;
	add(id, CYC(now() - t));
	t = now();
	while ((SIO_STAT(0) & 0x80) && now() - t < SEC / 1000) ;   /* /ACK high again */
	SIO_CTRL(0) = SIO_CTRL(0) | 0x10;
	IRQ_STAT = (uint16_t)~0x80;
	return 1;
}

static void port_select(void)
{
	SIO_CTRL(0) = 0x1013;                   /* send, select port 1, /ACK interrupt; clear an old one */
	while (SIO_STAT(0) & 2) (void)SIO_DATA(0);
	IRQ_STAT = (uint16_t)~0x80;
	wait_ticks(SEC / 25000);
}

static void port_release(void)
{
	SIO_CTRL(0) = 0;
	wait_ticks(SEC / 200);
}

static void pad_poll(void)
{
	static const uint8_t cmd[5] = { 0x01, 0x42 };
	port_select();
	uint32_t t = now();
	int id = -1, i;
	for (i = 0; i < 5; i++) {
		if (!port_byte(cmd[i], i < 4 ? PAD_ACK : -1, SEC / 5000)) break;
		if (i == 1) id = reply;
	}
	if (i == 5) {
		add(PAD_POLL, CYC(now() - t));
		add(PAD_ID, (uint32_t)id);
	}
	port_release();
}

static int card_read(int sector)
{
	port_select();
	uint32_t t = now();
	int i;
	for (i = 0; i < 140; i++) {
		int out = i == 0 ? 0x81 : i == 1 ? 0x52 : i == 5 ? sector : 0;
		if (!port_byte(out, i == 139 ? -1 : i < 10 ? CARD_HEAD_ACK : CARD_DATA_ACK, SEC / 50)) break;
	}
	int good = i == 140 && reply == 'G';
	if (good) add(CARD_READ, CYC(now() - t));
	port_release();
	return i ? good : -1;                   /* -1: no card */
}

void port_suite(void)
{
	uint16_t mode = SIO_MODE(0), baud = SIO_BAUD(0), ctrl = SIO_CTRL(0);
	uint32_t good = 0;
	SIO_CTRL(0) = 0;
	SIO_MODE(0) = 0x000D;
	SIO_BAUD(0) = 0x0088;
	port_release();
	for (int i = 0; i < 60; i++) pad_poll();
	for (int i = 0; i < 16; i++) {
		int r = card_read(i);
		if (r < 0) break;
		good += (uint32_t)r;
		if (i == 15) add(CARD_GOOD, good);
	}
	SIO_MODE(0) = mode;
	SIO_BAUD(0) = baud;
	SIO_CTRL(0) = ctrl;
	IRQ_STAT = (uint16_t)~0x80;
}
