# PSX GPU and plugin architecture facts (established by measurement)

## Plugins and shared state

- Three GPU plugins: Soft Fast (`src/plugins/gpu/lib/oldGpu.c`, `gpuPlugin = 0`, ground truth), Soft Timed
  (`src/plugins/gpu/soft/gpulib_if.c` + `soft.c`/`prim.c`, `gpuPlugin = 1`), OpenGX (`src/plugins/gpu/gles/gpuPlugin.c`,
  a unity build that `#include`s `gpuDraw.c`, `gpuTexture.c`, `efbSync.inc`,
  `gpuPrim.c`; renders through `deps/opengx/gc_gl.c`).
- `psxVuw`/`psxVub` (the 1024x512 16-bit VRAM), `PSXDisplay`, `PreviousPSXDisplay`,
  `lGPUstatusRet` are single globals defined in `src/plugins/gpu/soft/gpulib_if.c` and used by the GX plugin
  through externs. The software rasterizer therefore draws into the GX plugin's VRAM when
  called while OpenGX is active — that is how off-screen primitives are handled.
- `do_cmd_list(list, n, &cycles, &last, &cmd)` (declared in `src/plugins/gpu/lib/gpu.h`) executes raw GP0
  words with the Soft Timed rasterizer, including E1..E6 state words; `cmd_lengths[]` gives
  word counts.

## Display buffers and the GX draw origin

- GP1 05h (display start) makes P.E.Op.S. copy the current `PSXDisplay.DisplayPosition` into
  `PreviousPSXDisplay` and take the new one. The GX plugin then draws relative to
  `PreviousPSXDisplay.DisplayPosition` (`SetOGLDisplaySettings`, `GDrawOffset`), i.e. the
  buffer a double-buffered game is drawing INTO, so between two presents the EFB holds the
  back buffer. A present (`flipEGL`) happens at the display change and clears the EFB.
- The readback machinery's `g_activeMap` is the DISPLAYED buffer, so a game reading the buffer
  it just drew classifies as `MAPPING_PREVIOUS`. `TryCapturePreviousReadRect` accepts that read
  when the drawing area (E3/E4) overlaps the previous display. EFB tile coverage cannot gate
  it: a GP0 02 fill that misses the drawn buffer is not drawn (`primBlkFill`); inside the
  displayed buffer it becomes the clear after the next present, in the fill's colour
  (`lClearOnSwap`/`lClearOnSwapColor`, applied in `flipEGL`), and
  `EfbDiscardedAfterPresent` zeroes the tile arrays.
- Where a fill goes (rule, 2026-11): a GP0 02 reaches the EFB exactly when it overlaps the buffer
  the EFB holds (`efb_fill_vs_draw_buffer`, efbSync.inc: the display's size at `efb_held_origin`),
  however the game flips. The origin is GDrawOffset, except while `bFrontEnterPending`: Micro
  Machines V3 moves its drawing area (E3/E4/E5) to the displayed buffer before its fill, so
  GDrawOffset is the displayed buffer while the EFB still holds the picture just drawn into the
  other one (previous display position). A fill of the DISPLAYED buffer while the game draws the other one is the next
  frame's clear (Micro Machines V3 fills the displayed buffer, then GP1 05; drawing it into the
  EFB wiped every race frame, one dark red). A game that never flips (Ape Escape 480i) or
  flips once and then draws single-buffered has drawn buffer = displayed buffer: its fills draw
  at once. A fill of all of VRAM does both. `lClearOnSwap` is reset at each present and at GPU
  open. Probe: trace entry CA (flags: bit 0 next clear, bits 1-2 reach 0/1/2); a frame dump
  of one flat colour while Soft Fast shows the scene.
- Drawing-area clipping (E3/E4) is applied through `GX_SetScissor` in top-origin coordinates,
  lifted around fills (GP0 02 ignores the drawing area), re-armed on E3/E4. Without it,
  polygons spill into the 8 rows above/below a 224-line drawing area inside a 240-line display.
- A GP1 05 move by less than half the display is a nudge of one buffer, not a flip: Previous
  follows the new position (gpuPlugin.c; not interlaced, whose InterlacedTest countdown needs
  Previous != current; `bDisplayNudged` keeps bDrawFrontBuffer's vblank present). Before, CTR (BIOS display y 2, game 0) had its
  displayed buffer drawn into the EFB 2 lines high, with VRAM rows 216-217 (fonts) as bottom
  noise; the trace showed it as EA (0,2)-... uploads landing at ED (0,0). (2026-10-13)
- `IsCompleteInsideNextScreen` (P.E.Op.S.) accepts a full-width fill covering only part of the
  displayed height, and a "next screen" fill is not drawn: it becomes the clear after the
  present. With display == previous (a game that never flips: Ape Escape's 480i intro clears
  with two fills, rows 0-255 and 256-511) that left the old top half on the TV until the next
  present ~60 vblanks later. Such a fill is now drawn when the game does not flip. (2026-10-13)

- The EFB sync's tile model (efbSync.inc) assumes the EFB held psxVuw's pixels wherever GX
  then draws: a tile stamped GX-newer is taken from the EFB. A CPU load into live that is
  waiting for its upload breaks that. Interlaced displays defer loads to the vblank
  (`xrUploadAreaIL`), so `EfbBeforeGxCommand` uploads an overlapping pending rect before the
  primitive. Without it FF8's opening and FF7's SCEA screen (loads, then one rectangle over
  them a frame) had every upload copy the black EFB back over the new lines. Signature in
  vramio: `C1 <the upload rect> <hundreds of tiles> 0` before every upload of a picture that
  is only loaded, never drawn. Any other deferred upload (`bNeedUploadAfter`, `hiddenLoad`)
  carries the same risk. (2026-10-21)

## VRAM readback (src/plugins/gpu/gles/efbSync.inc; gpuVramReadback.inc until 75f27965, see Docs/reference/EFB_SYNC.md)

Gated per game by `dwActFixes & AUTO_FIX_VRAM_READBACK` (`database.c`
`special_game_hack_vram_readback`: Dino Crisis 2, Vagrant Story, Spyro). Snapshots of the EFB
are taken with `GX_CopyTex` into MEM2 (async, draw-sync token, `GX_DrawDone` +
`DCInvalidateRange` before a read), tracked as 16x16 tiles keyed by VRAM coordinates, and
merged into psxVuw on a GP0 C0 read (`MergeReadbackToPsxVuw`, `BestOwningSnapshotForPixel`).
Under Dolphin the copy only reaches RAM with EFB-to-texture-only OFF.

## Bit 15 under OpenGX (GxMask, 2026-10-19)

With `GxMask` 0 (default) the EFB depth is the mask bit: every GX pass writes one of two constant
depths (`gc_gl.c` `OGX_ZC_SET` -0.9 = bit 1, `OGX_ZC_CLEAR` -0.5 = bit 0; clears leave the far
plane = bit 0), through the z row of the projection, so vertex z is ignored. Every texture is split
by texel STP (`upload_semi_flag` returns 1): pass 0 the STP 0 texels (`semiTransData`, bit E6.0),
pass 1 the STP 1 texels (`data`, bit 1), also for opaque draws. E6.1 = depth LESS (bit-1 pass) or
LEQUAL (bit-0 pass); fills (`OGX_MASK_FILL`) and UploadScreen (`OGX_MASK_UPLOAD`) write their own
bit with no check. `efb_capture_live` copies Z8 (top byte; 0x19 set, 0x7F clear, 0xFF cleared)
beside the RGB565 snapshot; `efb_sync` takes bit 15 per pixel from it. The EFB colour format is
untouched, so TV pictures are the same as `GxMask` 1 (the 5.14.0 per-tile guess). The game-start
`clearEFB` now clears depth to far: a depth of 0 reads as bit 1 everywhere (Spyro's letterbox bars
came back as 0x8000).

## Off-screen primitives

`OffscreenSoftDraw()` in `gpuPlugin.c`: polygon/rect commands (0x20-0x3F, 0x60-0x7F) whose
bounding box (raw words + DrawOffset) misses both display rects, with a display set up and the
box inside VRAM, are prefixed with E1 (from `lGPUstatusRet`), E2 (last captured word), E3/E4/E5
(from `PSXDisplay`), E6 (from status bits 11-12) and sent to `do_cmd_list`, then
`InvalidateTextureArea` + `MarkCpuVramWrite`. Lines stay with GX. The PSX BIOS shell renders its
spheres and button splashes this way at x 640..830 and paints them as 15-bit textured quads.

## Textures

- Converter/cache/placement were verified texel-exact against VRAM (`ogxeq mism=0`); GX
  texels are the PSX 1555 word with bit 15 set, texel 0 transparent.
- Spyro uses flat-CLUT textured polygons for Gouraud surfaces: a uniform-texture draw is not a
  bug by itself.
- P.E.Op.S. "framebuffer textures" (`iFrameTexType` 2/3) do not work in this port: opengx has
  no `glCopyTexSubImage2D`, `CheckVRamReadEx` is a stub. The off-screen rasterizer and the
  readback machinery are the replacements.

## Input path

- Pad plugin bound in `src/wii/GamecubePlugins.h` is SSSPSX (`PadSSSPSX.c`); `PadWiiSX.c`
  holds the scripted-input parser (`autoinput_load/mask/active`) that both use.
- `sio.c` answers the pad-select byte from the plugin only when `padType[0] != 0`
  (`PadType1` setting); otherwise 0xFF, no SIO interrupt, and the title sees no controller.
  `auto_assign_controllers()` (`src/wii/PlugPAD.c`, at boot and every 15 menu frames while
  `PadAutoAssign = 1`) sets `padType` to NONE for ports with no host controller.
- The BIOS shell polls ~2x per vblank; with a pad present `sio: start` grows accordingly.

## GP0/GP1 cheat sheet for traces

| Word | Meaning |
|---|---|
| 01 | clear cache; 02 fill rect (ignores drawing area and mask) |
| 20-3F | polygons: +08 quad, +10 gouraud, +04 textured, +02 semi-transparent, +01 raw texture |
| 40-5F | lines (48-4F / 58-5F polylines terminated by 5000 5000) |
| 60-7F | rectangles: 60-67 variable size, 68 1x1, 70 8x8, 78 16x16; +04 textured, +02 semi |
| 80 | VRAM→VRAM move; A0 CPU→VRAM; C0 VRAM→CPU (readback) |
| E1 | texpage/ABR/dither (mirrors status bits 0-10); E2 texture window; E3/E4 drawing area; E5 draw offset; E6 mask bits |
| ABR (semi-transparency) | 0 = B/2+F/2, 1 = B+F, 2 = B-F, 3 = B+F/4 |
| GP1 05 | display start (x, y) — the swap; F5 in the trace; F8 display mode |

Trace geometry: `(x0,y0)-(x1,y1)` are VRAM coordinates after the draw offset.
