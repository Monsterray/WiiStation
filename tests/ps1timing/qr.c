/* A small QR encoder, fixed to one size (ISO/IEC 18004: version 7-L, 2 blocks of 78 data + 20 check
   bytes). Every page of results is one code, so nothing else is needed. */
#include "qr.h"
#include <string.h>

enum { DATA = 156, BLOCKS = 2, BDATA = 78, ECC = 20 };
#define N QR_SIZE

static uint8_t mul(uint8_t a, uint8_t b)
{
	unsigned r = 0;
	for (int i = 7; i >= 0; i--) {
		r = (r << 1) ^ ((r >> 7) * 0x11D);
		r ^= ((b >> i) & 1u) * a;
	}
	return (uint8_t)r;
}

static void ecc(const uint8_t *d, uint8_t *out)
{
	uint8_t g[ECC] = {0}, root = 1;
	g[ECC - 1] = 1;
	for (int i = 0; i < ECC; i++, root = mul(root, 2))
		for (int j = 0; j < ECC; j++) {
			g[j] = mul(g[j], root);
			if (j + 1 < ECC) g[j] ^= g[j + 1];
		}
	memset(out, 0, ECC);
	for (int i = 0; i < BDATA; i++) {
		uint8_t f = d[i] ^ out[0];
		memmove(out, out + 1, ECC - 1);
		out[ECC - 1] = 0;
		for (int j = 0; j < ECC; j++) out[j] ^= mul(g[j], f);
	}
}

static uint8_t used[N][N];

static void put(uint8_t m[N][N], int x, int y, int dark)
{
	if (x < 0 || y < 0 || x >= N || y >= N) return;
	m[y][x] = (uint8_t)(dark != 0);
	used[y][x] = 1;
}

static int far(int a, int b)
{
	a = a < 0 ? -a : a;
	b = b < 0 ? -b : b;
	return a > b ? a : b;
}

void qr_make(const char *text, int len, uint8_t m[N][N])
{
	static uint8_t cw[DATA], check[BLOCKS][ECC], all[DATA + BLOCKS * ECC];
	static const int al[3] = { 6, 22, 38 };

	/* 4 bits mode (0100), 8 bits length, the text, 4 bits end, then padding */
	memset(cw, 0, sizeof cw);
	cw[0] = (uint8_t)(0x40 | (len >> 4));
	cw[1] = (uint8_t)(len << 4);
	for (int i = 0; i < len; i++) {
		cw[1 + i] |= (uint8_t)((uint8_t)text[i] >> 4);
		cw[2 + i] = (uint8_t)(text[i] << 4);
	}
	for (int i = len + 2, p = 0xEC; i < DATA; i++, p ^= 0xEC ^ 0x11) cw[i] = (uint8_t)p;

	int k = 0;
	for (int b = 0; b < BLOCKS; b++) ecc(cw + b * BDATA, check[b]);
	for (int i = 0; i < BDATA; i++) for (int b = 0; b < BLOCKS; b++) all[k++] = cw[b * BDATA + i];
	for (int i = 0; i < ECC; i++) for (int b = 0; b < BLOCKS; b++) all[k++] = check[b][i];

	memset(m, 0, N * N);
	memset(used, 0, sizeof used);
	for (int i = 0; i < N; i++) { put(m, 6, i, !(i & 1)); put(m, i, 6, !(i & 1)); }
	for (int c = 0; c < 3; c++) {                       /* finders with their white border */
		int cx = c == 1 ? N - 4 : 3, cy = c == 2 ? N - 4 : 3;
		for (int y = -4; y <= 4; y++) for (int x = -4; x <= 4; x++) {
			int d = far(x, y);
			put(m, cx + x, cy + y, d != 2 && d != 4);
		}
	}
	for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) {
		if ((a == 0 && b != 1) || (a == 2 && b == 0)) continue;    /* the finders' corners */
		for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++)
			put(m, al[a] + x, al[b] + y, far(x, y) != 1);
	}
	/* format: level L (01), mask 000, BCH(15,5) */
	unsigned rem = 1u << 3;
	for (int i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
	unsigned f = ((1u << 3) << 10 | rem) ^ 0x5412;
#define F(i) ((f >> (i)) & 1u)
	for (int i = 0; i <= 5; i++) put(m, 8, i, (int)F(i));
	put(m, 8, 7, (int)F(6)); put(m, 8, 8, (int)F(7)); put(m, 7, 8, (int)F(8));
	for (int i = 9; i < 15; i++) put(m, 14 - i, 8, (int)F(i));
	for (int i = 0; i < 8; i++) put(m, N - 1 - i, 8, (int)F(i));
	for (int i = 8; i < 15; i++) put(m, 8, N - 15 + i, (int)F(i));
	put(m, 8, N - 8, 1);
	for (int i = 0; i < 18; i++) {                      /* version 7 with its BCH(18,6) */
		int bit = (0x07C94 >> i) & 1, a = N - 11 + i % 3, b = i / 3;
		put(m, a, b, bit); put(m, b, a, bit);
	}
	/* the data, in two-column zigzags from the bottom right */
	int bit = 0;
	for (int right = N - 1; right >= 1; right -= 2) {
		if (right == 6) right = 5;
		for (int v = 0; v < N; v++) for (int j = 0; j < 2; j++) {
			int x = right - j, y = ((right + 1) & 2) ? v : N - 1 - v;
			if (used[y][x]) continue;
			int d = bit < (int)sizeof all * 8 ? (all[bit >> 3] >> (7 - (bit & 7))) & 1 : 0;
			bit++;
			m[y][x] = (uint8_t)(d ^ !((x + y) & 1));
		}
	}
}
