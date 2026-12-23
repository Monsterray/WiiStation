/* MEM2.h - MEM2 boundaries for different chunks of memory
   by Mike Slegeir for Mupen64-Wii adapted for WiiSX by emu_kidid
 */

#ifndef MEM2_H
#define MEM2_H

// Define a KiloByte (KB) and a MegaByte (MB)
#define KB (1024)
#define MB (1024*1024)

// MEM2 begins at MEM2_LO, the Starlet's Dedicated Memory begins at MEM2_HI
#define MEM2_LO   ((char*)0x90080000)
#define MEM2_HI   ((char*)0x933E0000)
#define MEM2_SIZE (MEM2_HI - MEM2_LO)

// We want 128KB for our MEMCARD 1
#define MCD1_SIZE     (128*KB)
#define MCD1_LO       (MEM2_LO)
#define MCD1_HI       (MCD1_LO + MCD1_SIZE)

// We want 128KB for our MEMCARD 2
#define MCD2_SIZE     (128*KB)
#define MCD2_LO       (MCD1_HI)
#define MCD2_HI       (MCD2_LO + MCD2_SIZE)

// We want 128KB for HID BUF
#define HID_BUF_SIZE  (128*KB)
#define HID_BUF_LO    (MCD2_HI)
#define HID_BUF_HI    (HID_BUF_LO + HID_BUF_SIZE)

// The menu font's glyph heap is no longer a fixed region: IPLFont.cpp takes a block of the
// general MEM2 heap sized to the loaded font (0.1-0.4 MB for a Latin menu, up to ~8 MB for a
// full CJK font), so the 9 MB this region reserved goes to the heap. CN_FONT_SIZE is only
// the most a font may take.
#define CN_FONT_SIZE (9*MB)

// The old PPC dynarec's 10 MB is no longer a fixed region either: src/core/ppc/pR3000A.c takes it
// from the general MEM2 heap when that core starts (Core = 2) and frees it at shutdown.
#define RECMEM2_SIZE (10*MB)

// We want 512KB for the SPU buffer
#define SPU_BUF_SIZE (512*KB)
#define SPU_BUF_LO   (HID_BUF_HI)
#define SPU_BUF_HI   (SPU_BUF_LO + SPU_BUF_SIZE)

// Lightrec's code buffer is in MEM1 (lightrec.c), not here: an instruction-cache miss in
// compiled code is served faster from MEM1 -- every one of eleven games ran 0.3-1.3 load
// points lower on the Wii (2026-09-30). Its code peaked at 1.0 MB in the five recordings.
// 2 MB since 5.9.3: Crash Team Racing filled 1.5 MB at every race load (1.28 MB live,
// TLSF fragmentation does the rest), and each clean recompiled the race (250-410 ms
// stalls). A full buffer frees the oldest blocks, then all (lightrec.c lightrec_emit_code;
// perf.log jitcode: cleans/fails). MEM1 free at its lowest on current code was 1323 KB
// (bench Wii, CTR, debug lab build with its 600 KB console), so 2 MB leaves ~800 KB
// there and ~1.3 MB in a release build; 2.5 MB needs ~0.9 MB moved to MEM2 first.
#define LIGHTREC_CODE_SIZE (2048*KB)

// We want 512KB for the PSX BIOS ROM image. It's read-mostly data that HLE
// mode -- the hardcoded default -- never fetches as code, so it doesn't
// need MEM1's speed; only opt-in LLE mode (a user-supplied BIOS dump) walks
// it as executable CPU-core input, and only briefly at boot.
#define PSXR_BUF_SIZE (512*KB)
#define PSXR_BUF_LO   (SPU_BUF_HI)
#define PSXR_BUF_HI   (PSXR_BUF_LO + PSXR_BUF_SIZE)

// 132KB for the card writer (src/core/mcd_writer.c): the copy of the card it is writing, after
// room for the longest header a card file can have (3904 bytes)
#define MCDW_BUF_SIZE (132*KB)
#define MCDW_BUF_LO   (PSXR_BUF_HI)
#define MCDW_BUF_HI   (MCDW_BUF_LO + MCDW_BUF_SIZE)

#define NEW_MEM2_LO MCDW_BUF_HI

#endif
