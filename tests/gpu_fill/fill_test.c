/*
 * gpu_fill: where does a GP0 02 fill reach the picture?
 *
 * Seven phases of PHASE_FRAMES frames each, one frame per vblank. Every frame is what a double-
 * buffered game does: right after the vblank, draw the next picture into the buffer that is not
 * displayed, fill a buffer, then flip (GP1 05). Real PlayStation VRAM decides what the TV shows:
 *
 *   phase  what the frame does                                       the TV shows
 *   0 RED   full-screen red tile                                      red
 *   1 BLUE  full-screen blue tile                                     blue
 *   2 FILLB full-screen blue tile, then fill the DISPLAYED buffer     blue  (Micro Machines V3: the fill
 *           red, then flip                                             is the next frame's background)
 *   3 WIDE  as 2, with a drawing area of all of VRAM (the draw       blue
 *           offset picks the buffer: where the plugin cannot take
 *           the screen from the drawing area)
 *   4 HALF  left-half blue tile, then fill the DISPLAYED buffer red   left blue, right red (the red
 *           background reaches the next frame's picture)
 *   5 ALL   fill ALL of VRAM red, then left-half blue tile            left blue, right red
 *   6 ONCE  flip once, then single-buffered in the displayed buffer:  left blue, right red
 *           fill it red, then left-half blue tile (no more flips)
 *
 * tests/gpu_fill/check.py reads the picture's mean colour at each vblank (autoinput "xfbcol")
 * and compares phases 2-6 with what phases 0 and 1 measured. Colours are not compared with
 * numbers from the code: phases 0 and 1 calibrate the screen (border, scaling, colour space).
 */
#include <stdint.h>
#include <psxgpu.h>

#define PHASE_FRAMES 40
#define PHASES 7
#define W 320
#define H 240

static DISPENV disp[2];
static DRAWENV draw[2];

static void gp0(uint32_t w0, uint32_t w1, uint32_t w2)
{
	uint32_t p[4] = { 3u << 24, w0, w1, w2 };   /* tag word: 3 words follow */
	DrawPrim(p);
	DrawSync(0);
}

/* GP0 02: absolute VRAM coordinates, ignores the draw offset and area */
static void fill(int x, int y, int w, int h, uint32_t bgr)
{
	gp0(0x02000000u | bgr, (uint32_t)(y << 16 | x), (uint32_t)(h << 16 | w));
}

/* GP0 60: a tile in the current draw buffer (draw offset applies) */
static void tile(int w, uint32_t bgr)
{
	gp0(0x60000000u | bgr, 0, (uint32_t)(H << 16 | w));
}

/* GP0 E3/E4: the drawing area is all of VRAM; the draw offset (set by PutDrawEnv) still picks the buffer */
static void wide_drawing_area(void)
{
	uint32_t e3[2] = { 1u << 24, 0xe3000000u };
	uint32_t e4[2] = { 1u << 24, 0xe4000000u | (511u << 10) | 1023u };
	DrawPrim(e3);
	DrawPrim(e4);
	DrawSync(0);
}

#define RED  0x0000ffu
#define BLUE 0xff0000u

static void frame(int phase, int back)
{
	int shown = back ^ 1;   /* displayed until the flip */
	switch (phase)
	{
	case 0: tile(W, RED); break;
	case 1: tile(W, BLUE); break;
	case 2:
	case 3: tile(W, BLUE); fill(0, shown * H, W, H, RED); break;
	case 4: tile(W / 2, BLUE); fill(0, shown * H, W, H, RED); break;
	case 5: fill(0, 0, 1024, 512, RED); tile(W / 2, BLUE); break;
	}
}

int main(void)
{
	int phase, f, back = 1;

	ResetGraph(0);
	SetVideoMode(MODE_NTSC);
	SetDefDispEnv(&disp[0], 0, 0, W, H);
	SetDefDispEnv(&disp[1], 0, H, W, H);
	SetDefDrawEnv(&draw[0], 0, 0, W, H);
	SetDefDrawEnv(&draw[1], 0, H, W, H);
	draw[0].isbg = draw[1].isbg = 0;
	draw[0].dfe = draw[1].dfe = 1;   /* a game may draw into the displayed buffer */
	SetDispMask(1);

	for (phase = 0; phase < PHASES; phase++)
		for (f = 0; f < PHASE_FRAMES; f++)
		{
			VSync(0);
			if (phase < PHASES - 1)
			{
				PutDrawEnv(&draw[back]);
				if (phase == 3)
					wide_drawing_area();
				frame(phase, back);
				PutDispEnv(&disp[back]);   /* GP1 05: the picture just drawn is shown */
				back ^= 1;
			}
			else
			{
				/* flip once (first frame), then draw into the displayed buffer only */
				if (f == 0)
				{
					PutDrawEnv(&draw[back]);
					tile(W / 2, BLUE);
					PutDispEnv(&disp[back]);
				}
				fill(0, back * H, W, H, RED);
				tile(W / 2, BLUE);
			}
		}
	for (;;)
		VSync(0);
}
