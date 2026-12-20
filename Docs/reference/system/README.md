# The run-time system map

What is going on inside WiiStation while it runs: where memory goes, who allocates it, which
buffers the CPU shares with the GPU, the DSP, DMA engines, IOS or another thread, and which threads
run. Use it to find a bug fast: a buffer that misses a cache operation, a heap that runs out, a
thread that stalls the emulator.

Started 2026-12-20 on `develop` 85409af0 (libogc v3 build). Each page says when its facts were
checked.

## The pages

| Page | Question it answers | Start here when |
|---|---|---|
| [MEMORY_MAP.md](MEMORY_MAP.md) | What memory the Wii has (L1, L2, locked cache, MEM1, MEM2, TMEM), and the big picture of what WiiStation puts in MEM1 and MEM2 | you need the hardware facts or the MEM2 layout |
| [HEAPS.md](HEAPS.md) | Every allocator, pool and big static array: region, size, where it is made, when it is freed, how perf.log reports it, what happens when it is full | an allocation fails, MEM1 runs low, a pool fills, a chain's later game behaves differently |
| [BUFFERS.md](BUFFERS.md) | Every buffer the CPU shares with another agent (GP, DSP, DMA, IOS, the locked-cache DMA, another thread), with the cache operation on each side | a hardware-only bug, a picture or sound that differs between Dolphin and a Wii, guest state that depends on cache contents (issue #76) |
| [THREADS.md](THREADS.md) | Every thread: priority, stack, what it waits on, what it shares, how it can stall the emulator | a sound dropout, a stall, a new thread |

How they fit together: MEMORY_MAP is the overview. HEAPS lists each consumer of that memory.
BUFFERS takes the subset of those consumers that another agent reads or writes. THREADS lists who
runs; the thread-to-thread rings are in BUFFERS, the thread stacks are in THREADS. Cross-link rows
by name (for example "see HEAPS: MEM2 general heap") rather than copying a fact into two pages.

## Rules for adding an entry

1. **Every fact has a source.** One of:
   - `file:line` in this repo (for example `src/wii/mem2_manager.c:104`), or in a reference source
     with its project (`libogc3-src tuxedo/cache.c:30`);
   - a perf.log line, with the field (`perf.log mem2map: arena2_used_kb`);
   - a measured run: the run name or file, the Wii or Dolphin, and the date (`bench Wii,
     library20.txt, 2026-12-13`);
   - the release ELF (`nm -S build/WiiSXRX_Release.elf`, with the build date).
2. **Unknown values are written `UNKNOWN (how to find out: ...)`.** Say what to run or read. Do
   not guess and do not leave a cell empty. A later session fills it in and replaces the text.
3. **One table row per item.** One buffer, one pool, one thread. If two things share a row today,
   split them when one of them changes.
4. **Dates are absolute** (2026-12-20), never "today" or "last week".
5. **Numbers come from a tool.** Sizes and addresses are printed by `python -c`, `nm` or the code;
   never converted by hand (AGENTS.md, "Numbers and evidence"). Write KiB/MiB for 1024-based sizes.
6. **Mark what is suspect, do not fix it here.** A row that may be wrong gets "suspect" and one line
   why (BUFFERS uses "suspect #76" for the cache-coherency issue). The fix goes in its own branch;
   then update the row with the commit.
7. **Each page ends with "Open items":** the UNKNOWN cells and the questions behind them, one line
   each. Remove an item when its row is filled.
8. **Update the "checked" line** at the top of a page when you re-check its rows against the code.
9. US spelling, plain short sentences.

## Columns (keep them when you add a row)

- HEAPS: Name | Region | Size (fixed or max) | Made at | Freed | perf.log | When full
- BUFFERS: Buffer | Region | Size | Writer | Reader | CPU-side cache op | Other side | Source | Note
  (cache-op values: `DCFlushRange`, `DCStoreRange`, `DCInvalidateRange`, `ICInvalidateRange`,
  `dcbi`, `n/a` (no cache involved), `MISSING`, `UNKNOWN (how to find out: ...)`)
- THREADS: see its table.

## Where the data comes from

- **The code graph** (project `wiistation`, codebase-memory-local) and Grep: who allocates, who
  flushes.
- **The release ELF:** `powerpc-eabi-nm -S --size-sort build/WiiSXRX_Release.elf` lists every
  static array with its size; `powerpc-eabi-objdump -d` shows what a library call really does
  (for example that Lightning's `jit_flush` is empty in this build: BUFFERS).
- **perf.log** (debug builds): `ram:`, `mem2map:`, `lrmem:`, `texmem:`, `gameclose:`, `jitcode:`,
  `jitfull:`, `logw:`, `stack:`, `threads:` (src/wii/perf_prof.c; the lines are listed in HEAPS).
- **Reference sources:** the libogc v3 source (code graph project `libogc3`; paths in these pages
  are relative to its root, written `libogc3-src path:line`).
  The installed libogc v3 was not compared with it line by line; the release ELF's disassembly
  agrees where it was checked.
