# GameCube port: scope and plan

Written 2026-12-06 on `try/gc-port-scope` (from develop 86c9e0c3). Nothing is ported yet. This
doc says what a GameCube build needs, what it costs, and how to test it. The one thing built for
it is a throwaway build attempt (section 1.3), made in a scratch copy and not kept.

## Status (checked 2026-12-06 against develop 86c9e0c3)

Done 0 / partly 1 / open 8 / dropped 0. The items are the steps 0-8 of section 6.

The old GameCube build (cubeSX, `Makefile_GC`) is dead code: its `SOURCES` name folders that no
longer exist. The CPU core, Lightrec, the soft GPU and the SPU are the same PowerPC code on a
Gekko, so they port. What does not port is everything around them: about 40 allocations from
MEM2, fixed MEM2 addresses for the SPU RAM and the BIOS image, the three XFBs in MEM2, the Wii
Remote, USB, network, DVD (`di`) and IOS code, and the test tooling, which talks to the Wii over
a network the GameCube does not have.

## 0. The short answers

| Question | Answer |
|---|---|
| Can a Wii test a GC build faithfully? | Not with the tools in daily use. Nintendont runs in Wii mode (729 MHz, MEM2 under it). True GC clocks and a 24 MB machine need MIOS (the Wii's GameCube mode), which means patching the Wii's NAND. Section 5. |
| What carries the daily loop? | Dolphin in GameCube mode: a plain GC DOL boots as a GC machine (486 MHz clock, 24 MB MEM1, 16 MB ARAM, no MEM2). It finds memory-layout and Wii-only-call bugs fast. It cannot say how fast the build runs. |
| How is speed measured? | A "GC-like Wii" build: the GC code with `HW_RVL` still defined but MEM2 forbidden, run through the normal queue on the dev Wii. Its CPU load times 1.5 (729 / 486) bounds the GC load. Only a MIOS run gives the real number. |
| Does it fit? | Only with work. The Wii build keeps about 5.5 MB of MEM1 free and puts roughly 25 MB in MEM2 at its peak. The GC has 24 MB in all, plus 16 MB of ARAM the CPU cannot address. Section 3. |
| Does it run fast enough? | Most games, on the soft GPU, probably yes (Wii load 30-38 % in the 16-game library; 1.5x is 45-57 %). The heavy ones (Wii load 53-56 %, 80-84 % on a GC) leave no room. Section 4. |

## 1. Build

### 1.1 What `Makefile_GC` is now

`src/wii/Makefile_GC` is the file from the cubeSX days with `-DHW_DOL`. It names `./libgui/`,
`./menu/`, `../cdrmooby28/`, `../ppc/`, `../Peops$(GPU)GPU/` and `../franspu/`, and none of
those paths exist any more (`Docs/reference/SOURCE_LAYOUT.md`). `make GC` is commented out in the
top `Makefile`. The live source list is in `src/wii/Makefile_Wii_common.mk`. A GC target needs:

1. **One shared makefile.** Rename the common part to `Makefile_common.mk`, selected by a
   `WS_PLATFORM` variable (`wii` or `gc`), or write `Makefile_GC_common.mk` that includes
   `$(DEVKITPPC)/gamecube_rules` and copies the source list. The first is better: two source
   lists drifted apart once already. The GC file sets `-DHW_DOL` and not `-DHW_RVL -DWII`, uses
   `-L$(DEVKITPRO)/libogc/lib/cube`, and drops the Wii-only wraps (`wiiuse_accept`,
   `IOS_*`, `VIDEO_Init`, `wiiuse_set_leds`: all of them live in files the GC build leaves out).
2. **A smaller source list.** Leave out `src/wii/HidController`, `src/wii/utils` (mload, usb2storage),
   `deps/mii`, `deps/rcheevos/src/client` + `api` + `hash` (Official mode), the OpenGX plugin
   (`src/plugins/gpu/gles`, `deps/opengx`) and, if it still lives in `src/ui/libgui/gui2`, `biosSelect.cpp` stays (the `src/ui` cleanup
   is moving it to `src/wii/`; the throwaway build compiled it as it was).
3. **Different libraries.** `libogc/lib/cube` has `aesnd, asnd, bba, db, fat, gxflux, iso9660, mad,
   modplay, tinysmb, ogc`. It has no `libdi`, `wiiuse`, `bte`, `wupc`, `wiidrc`, `wiikeyboard`,
   `smb2`, `hbcagent`, `curl`, `mbedtls` or `SDL`. `portlibs/ppc` has `libpng16` and `libz`.
   Rebuild for the cube target: `deps/lightrec`, `deps/lightning`, `deps/libchdr` with zstd, lzma
   and zlib (their `Makefile.wii` files set Wii `MACHDEP`; each needs a `Makefile.gc` or a
   `PLATFORM=` switch). `-lSDL` goes: the CPU sound driver `src/plugins/dfsound/sdl.c` needs an
   AESND-only twin (`cube.c` is the DSP driver and already is AESND).
4. **Wrappers.** `scripts/build.sh gc` and `scripts/wsx.sh build gc [debug|release]` that run the
   GC makefile into `build/WiiStation_gc[_debug].dol`. `wsx.sh run` and `abcheck` already take
   a DOL; they need no change until step 3 of section 6. The top `Makefile` gets a real `GC:`
   rule with its dependencies (`lightrecNoLog.a`, `chdrstatic.a`, ...), and `make clean` cleans it.
5. **The build mirror.** `scripts/build.sh` copies a checkout whose path has a space into
   `/tmp/wiistation-build-<hash>`; the GC build uses the same mirror and a separate object folder
   (`build/gc/`), so Wii objects and GC objects never mix (the 2026-10-24 LTO stale-object lesson,
   `toolchain_lto_stale_objects`).
6. **The gates for the Wii DOLs.** Moving the sources to a shared makefile must leave the Wii DOLs
   byte-identical. Refactor 5 (`Makefile_Wii_common.mk`) used exactly this check.

### 1.2 The `HW_RVL` / `HW_DOL` splits that exist

Outside `src/ui`, `HW_RVL` appears in about 25 files. Most guard Wii-only code; none of them was
ever tested with `HW_RVL` off since the move out of `Gamecube/` (2026-11-29).

| Where | What the split does | GC action |
|---|---|---|
| `src/wii/GamecubeMain.cpp` (about 17 blocks, lines 980-1721) | USB config and the `u` argument (980-1001); loader arguments (1021-1027); `ShutdownWii` and `HIDClose` (1065-1072); the supported-IOS check, IOS 58 / 61 (1099-1108); `smb_shutdown` (1420, 1495); the IOS, `boot_guard` and HID start-up (1518-1574); the network thread (1694-1704) | Keep the `#ifdef`s. Add `HW_DOL` branches only where GC needs its own start-up (card, DVD, no IOS). |
| `src/core/psxcommon.h:71`, `psxmem.h:25,139`, `r3000a.h:84,91,358` | `HW_RVL` or `HW_DOL`: big-endian and PPC paths | Already take both. |
| `src/core/ppc/pR3000A.h:40` | `HW_DOL` selects a dynarec memory layout; `#elif HW_RVL` the Wii one | The old dynarec (Core 2) is cut on GC; nothing to do. |
| `src/ui/libgui/Gui.cpp:237` | the only `HW_DOL` branch in `src/ui` | Read it in step 4. |
| `src/ui/menu/MenuResources.S:15-19` | `wiiSXRX.tx` on Wii, `cubeSXRX.tx` otherwise (the logo) | Already works; `-DHW_RVL` is also set in `ASFLAGS`, so the GC makefile must not set it. |
| `src/wii/fileBrowser/*`, `statetool.cpp`, `ws_file.c`, `PadSSSPSX.c`, `PlugPAD.c`, `controller-*` | USB, SD/USB mount, DVD (`di`), SMB, Wii Remote, Classic, Wii U Pro, Wii U GamePad | See the table of section 2. |
| `src/features/achievements`, `cover_art`, `players` | Official mode, badge pictures, Mii avatars | Cut on GC (section 2). |

`controller-GC.c` and the GC pad path in `PlugPAD.c` have no `HW_RVL` guard: they are the one
part that is already GC code.

### 1.3 Throwaway build attempt

Made in a scratch copy (`C:\devkitPro\msys2\tmp\ws-gcbuild`, outside the repo; nothing committed,
nothing on any Wii). Toolchain: devkitPPC gcc 16.2.0 (r51), libogc 3.1.0; `gamecube_rules` and
`libogc/lib/cube` exist.

**What it took to make `make` start:** a new `Makefile_GC` modelled on `Makefile_Wii_common.mk`:
`include $(DEVKITPPC)/gamecube_rules` (MACHDEP `-mogc`), r41-2's `bin2o`, the Wii `CFLAGS` with
`-DHW_DOL -D__GAMECUBE__` and no `-DWII -DHW_RVL`, `ASFLAGS = -DHW_DOL`, the common source list
minus `HidController`, `plugins/gpu/gles` and `deps/mii`, only the `c_default_exceptionhandler` and
`VIDEO_*` wraps, and `LIBS = -lm -laesnd -lfat -ldb -logc -lpng16 -lz -lLightrecNoLog -llightning
-llzma -lzstd -lzlibstatic -lchdr`. No `wiisd_fix.o` (it is cut from the Wii `libogc.a`).

**The dependencies build for cube** once their makefiles use `gamecube_rules` and `-mogc` instead of
`wii_rules` and `-mrvl`: `lightrec/Makefile.NoLog`, `lightning/Makefile`, the four `libchdr`
`Makefile.wii` files. The JIT stayed in; the interpreter-only fallback was not needed.

**Result:** 189 of 199 objects compiled (188 before one guard on an include). 35 errors in 10
files, **all Wii code with no `HW_RVL` guard; none from a wrong define**:

| # | Cause | First error | Count |
|---|---|---|---|
| 1 | Wii-only video and config calls: `VIDEO_SetGamma`, `VIDEO_SetTrapFilter`, `CONF_GetVideo`, `CONF_GetEuRGB60`, `CONF_GetAspectRatio` | `src/ui/libgui/GraphicsGX.cpp:76` | 12 |
| 2 | WPAD without a guard (`Input::getWpad` is Wii only) | `AchievementsFrame.cpp:510`, `PlayersFrame.cpp:414` | 13 |
| 3 | `cover_art_load`, `cover_art_free` declared only under `HW_RVL` | `OptionsFrame.cpp:297`, `FileBrowserFrame.cpp:1824` | 3 |
| 4 | `controller_HidGC` (the USB HID pad) exists only for Wii | `UsbPadTestFrame.cpp:156`, `controller-HidGC.c:206` | 3 |
| 5 | WiiDRC (GamePad) | `InputManager.cpp:76` | 2 |
| 6 | `PSXR_BUF_LO` comes from `MEM2.h`, included only for Wii | `src/core/psxmem.c:83` | 1 |
| 7 | `SDL/SDL.h`: there is no SDL for cube | `src/plugins/dfsound/sdl.c:21` | 1 |
| 8 | Pass 1 only: the unguarded `HidController/ipc.h` include redefines `struct iovec` | `GamecubeMain.cpp:91` | 1 |

`make -k` does not link while an object fails, so the 189 objects were linked by hand with
`--unresolved-symbols=ignore-all`: **118 undefined symbols, 948 references, every one with a known
cause.** The cascade from the objects that did not compile (`psxM`, `psxH`, `psxMemRLUT`: 469
references from `psxmem.c`; the 34 `menu::Graphics::*` from `GraphicsGX.cpp`; the menu frames); the
parts left out (OpenGX 11, Miis 5, `libhbcagent` 6, WPAD 2); `lab_net.c` with 13 `net_*` and
`if_config` symbols (the cube `libbba.a` has `net_init`, `net_socket` and `if_config` but no
`net_poll`); and six Wii-only libogc calls outside `HW_RVL`, among them `SYS_SetPowerCallback`,
`SYS_SetArena2Lo`, `SYS_GetArena2Hi`, `CONF_Init` and `VIDEO_SetTrapFilter`.

**Size of that link** (a lower bound: 11 objects missing, no OpenGX): text 2 213 135 B, rodata and
data 946 848 B, bss 7 373 920 B (`size`). Section 3 uses these numbers.

So the `HW_RVL` guards the code already has are mostly right; the work is the unguarded code of
section 2, not a second port. The GC build links in the 1.1 sense only after steps 2 and 3 of
section 6.

## 2. Wii-only dependencies: stub, cut or replace

Every row is a place that fails to build or run on a GC. `file:line` are from develop 86c9e0c3.
"Unguarded" means no `#ifdef HW_RVL` around it.

| Dependency | Where | Verdict | How |
|---|---|---|---|
| **MEM2 allocator** `_mem2_malloc`, `_mem2_memalign`, `gx_init_mem2` | `src/wii/mem2_manager.c:74-139`; about 40 call sites: `cdriso.c`, `lightrec.c`, `misc.c` (save states 801-1020), `efbSync.inc`, `gpuTexture.c`, `IPLFont.cpp`, `ach_*`, `cover_art.c`, `PadWiiSX.c`, `screenshot.c`, `statetool.cpp`, `hprof.c`, `perf_prof.c`, `play_log.c`, `ws_file.c`, `ra_transport.c`. `gx_init_mem2` is called unguarded at `GamecubeMain.cpp:1550`. | **Replace** | One header, `ws_mem.h`, with `ws_big_alloc`/`ws_big_free`: MEM2 on a Wii build, `malloc` on a GC build. Move the call sites to it in one mechanical change that leaves the Wii DOL unchanged (step 2). Each site then gets a size decision (section 3). |
| **Fixed MEM2 regions** `MEM2.h` | `MCD1/MCD2` 128 KB each, `HID_BUF` 128 KB, `SPU_BUF` 512 KB (`dfspu.c:1454,1473`), `PSXR_BUF` 512 KB (`psxmem.c:83`). Unguarded, at `0x90080000+`: a load or store there faults on a GC | **Replace** | SPU RAM and the BIOS image become ordinary static or `malloc`ed buffers on GC. Cards: static. `HID_BUF`: cut with HID. |
| **Lightrec pool** | `lightrec.c:39,131` (`LR_POOL` 4 MB TLSF in MEM2, Lightrec part capped at 3 MB by `LIGHTREC_DYN_MAX`); `code_buffer_mem1` 2 MB (`:153`, MEM1 already) | **Replace**, then size | Pool from `ws_big_alloc`. Sizes in section 3. Interpreter (`Core 1`) stays as the fallback, and the GC default if Lightrec does not fit. |
| **OpenGX plugin and its texture pool** | `src/plugins/gpu/gles/*`, `deps/opengx`: `gpuTexture.c:443,449` (`pscSubtexStore`), `efbSync.inc:306-593` (EFB buffers), peak about 22.8 MB of MEM2 on the Wii | **Cut** at first | The soft GPU (`src/plugins/gpu/soft`) is the default (`gpuPlugin = 0`) and needs no MEM2. OpenGX returns only if the texture heap fits in ARAM or a trimmed MEM1; that is not in this plan. |
| **XFBs** | three, 1.8 MB (PAL 2.1 MB), `GraphicsGX.cpp:547` `_mem2_memalign`, falls back to `SYS_AllocateFramebuffer` | **Replace** | MEM1: `SYS_AllocateFramebuffer`. Two XFBs for the menu; the soft GPU wants three (`drawGX.c`) or must wait for the retrace on a GC. 1.2 MB for two, 1.8 MB for three. |
| **CD buffers and read-ahead** | `cdriso.c:233,258` (stdio buffers per track), `:396-413` (read-ahead slots, 32 to 64, MEM2), `:763` (read-ahead LWP thread), `:1459-1679` (compressed index tables, CHD hunks, libchdr through `wii_alloc.h`) | **Replace**, then size | `ws_big_alloc` to `malloc` first. `CdPrefetch` off by default; `CdChdHunks` 2. Read-ahead slots could go to ARAM later (section 3). |
| **SPU: XA ring** | `dfspu.c:1372,1386` (`XABUF_SIZE` 48000 x 4 x 2 = 375 KB, `_mem2_memalign`) | **Replace** | `malloc` in MEM1. Candidates to shrink. |
| **Font glyph heap** | `IPLFont.cpp:93-155` (`_mem2_malloc`; about 430 KB for a Latin font, up to 9 MB for CJK) | **Replace**, **cut** CJK | `malloc`. Latin and the built-in `En.dat` only on GC; a CJK font does not fit. |
| **rcheevos allocator** | `ws_rc_mem.c:32` (MEM2) | **Replace** | `malloc`. The local engine (`rcheevos/src/runtime`) is small; it needs the 2 MB `PSX_RAM_BYTES` view of PS1 RAM only for reads, no copy. Check in step 3. |
| **Achievements, Official mode** | `achievements_official.c` (guarded), `ra_transport.c`, Mbed TLS + curl, `deps/rcheevos/src/{client,api,hash}` | **Cut** | The HTTPS stack needs the network and about 1 MB of MEM2. A BBA could carry it; that is out of scope. |
| **Badge pictures, shots, boards** | `ach_badge.c`, `ach_picture.c`, `ach_shot.c`, `ach_boards.h` (`HW_RVL`) | **Cut** | Already `HW_RVL` only. |
| **Cover art** | `cover_art.c:8,56`; `CA_MALLOC` is `_mem2_malloc` | **Cut** | Pictures from the card are a luxury on a 24 MB machine. |
| **Players and Miis** | `players.c`, `deps/mii`, `ach_players.c` | **Cut** the Miis, **keep** the seats if they cost no memory | The Mii SDK is a Wii system file reader. |
| **Wii Remote, Classic, Wii U Pro, GamePad** | `controller-WiimoteNunchuk.c` (36 `wpad` references), `controller-WUPC.c` (21), `controller-Classic.c`, `controller-WiiDRC.c`, `PlugPAD.c:77,119`, `PadSSSPSX.c:574`, `libgui/InputManager.cpp`, `CursorManager.cpp`, `FocusManager.cpp` | **Cut** | GC pad only (`controller-GC.c`, up to four pads; the multitap rows exist). The menu has no pointer on a GC: it must run on focus alone, and the Wii Remote pointer rows (light gun, mouse) go. Read `FocusManager` and `CursorManager` for what the menu does with no `WPAD` (step 4). |
| **USB HID and USB storage** | `src/wii/HidController` (`KernelHID.c`: 20 `IOS_*` references), `src/wii/utils` (`mload.c`, `usb2storage.c`: 13), `fileBrowser-libfat.c:46-52,204,227,515` | **Cut** | Storage on GC is SD Gecko or SD2SP2 through `libfat` (`__io_gcsda`, `__io_gcsdb`, `__io_gcsd2`) and the front GC memory card slots. |
| **SD/USB mount** | `fileBrowser-libfat.c` | **Replace** the device | Same `libfat` calls, GC devices. The lab folder layout `sd:/wiistation/` stays. |
| **SMB** | `fileBrowser-SMB.c`, `smb2dev.c` (`libsmb2`, `network.h`) | **Cut** at first; **replace** later | GC has `libbba` and `libtinysmb` (SMB1 only; Windows has SMB1 off by default) if a BBA is ever used. |
| **DVD loader** | `fileBrowser-DVD.c:35-374` (Wii `di`, `libiso9660`, 7 `HW_RVL` blocks), `iso9660.c`, `Gui.cpp:46`, `MainFrame.cpp:49` | **Replace** | libogc's own `dvd.h` (`DVD_*`) reads files from a GC disc. This is the way a GC build gets PS1 images in Dolphin's GC mode and from DIOS MIOS (section 5). Not for 1.4 GB mini-discs of PS1 images; it is a test path. |
| **IOS calls** | `GamecubeMain.cpp:1099,1518-1553` (`IOS_ReloadIOS`, 58/61 check), `hb_probe.c` (`-wrap,IOS_*`, debug only), `boot_guard.c`, `hbc_home.c` | **Cut** | None of this exists on a GC. `boot_guard` guarded a Wii-only hang. |
| **HBC agent, lab network, play log** | `deps/hbc_agent`, `hbc_home.c`, `lab_net.c`, `ra_transport.c`, `play_log.c` | **Cut** | The remote agent is how the lab talks to a Wii. A GC has none. Results come from the card or the screen (section 5). |
| **Crash reports, hprof, `vm/`** | `ws_crash.c`, `hprof.c`, `perf_prof.c`, `src/wii/vm` (tueidj's MMU, "for GC/Wii") | **Keep**, check | `vm.c` builds a page table with `mtsrin` and `SDR1`; the header says GC/Wii. Lightrec needs it for guest-address mapping. `hprof` and `perf_prof` write to the card; the `_mem2_malloc` tables (65 536 entries each) become MEM1 or are debug-Wii only. |
| **Video encoder** | `vi_encoder.c:40` (`HW_RVL`: Hollywood video encoder registers, gamma, trap filter) | **Cut** | Wii only. `Gamma` and `TrapFilter` rows vanish on GC. `GraphicsGX.cpp:495` `CONF_Init` and the 16:9 and 480p choices from the Wii menu setting need GC replacements (`VIDEO_GetPreferredMode`, `VIDEO_HaveComponentCable`). |
| **Sound** | `dfsound/cube.c` (AESND, DSP driver), `dfsound/sdl.c` (CPU driver, SDL) | **Keep** `cube.c`; **replace** `sdl.c` | `cube.c` runs on a GC DSP. `Docs/history/LIBOGC3_PLAN.md` says it was written against libogc2 and checked on a Wii; it needs an audio run in Dolphin (`DSP_LLE=1`) on the GC build. The CPU driver needs an AESND-only twin: `SoundDriver 0` is the default, so the default driver has to exist. |
| **Locked cache** | `src/wii/lc.c` | **Keep** | Gekko has the locked cache (HID2, 16 KB at `0xE0000000`) like the Broadway. Off by default (`LockedCache = 0`). |

Not a dependency but a trap: `GamecubeMain.cpp:1550` and `mem2_manager.c` have no guard at all.
The first GC link will fail on them, and on `SYS_SetArena2Lo`/`SYS_GetArena2Hi`, which libogc's
cube build does not export.

## 3. Memory

Gekko: 24 MB of main memory (MEM1, 1T-SRAM, the same part as the Wii's MEM1), 16 MB of ARAM
(slow DRAM behind the DSP; the CPU reaches it only by DMA, `AR_StartDMA`, 32-byte aligned,
slow next to MEM1), no MEM2. Nothing in the code uses ARAM today (`grep AR_` finds nothing).

### 3.1 What the Wii build keeps in each memory

From `Docs/reference/system/MEMORY_MAP.md` and the source (sizes in KB unless marked).

| Item | Size | Where on the Wii | On the GC |
|---|---|---|---|
| The DOL: code, data, bss (debug ELF) | 3 060 + 300 + 8 930 | MEM1 | MEM1; the release is smaller (no `perf_prof`, no 600 KB console). The bss holds the next five rows. |
| PS1 RAM `psxM_buf` | 2 180 | MEM1 (bss) | MEM1; the CPU runs from it. |
| PS1 VRAM `globalVram` | about 2 000 | MEM1 (bss) | MEM1; the soft GPU draws into it. (OpenGX and `oldGpu` variants use 1 024.) |
| Memory LUTs `psxMemRLUT`, `psxMemWLUT` | 512 | MEM1 (bss) | MEM1. Each entry is a pointer: 64K x 4 B x 2. |
| `GXtexture` (soft GPU present texture, 1024 x 512 x 4) | 2 048 | MEM1 (bss) | MEM1. Could go to RGB5A3 or 640 x 480 (1 200 KB less); checked in step 6. |
| `texturepart` (CLUT staging, OpenGX) | 256 | MEM1 (bss) | goes with OpenGX. |
| Lightrec code buffer `code_buffer_mem1` | 2 048 | MEM1 | 1 024-2 048; the five recordings peaked at 1 000 KB, CTR needs 1 500 (`MEM2.h`). |
| Lightrec state and code LUT | about 2 500 | MEM1 | MEM1; set by the PS1 RAM size. |
| Lightrec blocks, IR and Lightning's compile state | 4 096 (Lightrec's part 3 072) | MEM2 | MEM1 or smaller: 2 048 might do; measure. |
| SPU RAM `SPU_BUF` | 512 | MEM2, fixed address | MEM1 (static). The mixer reads and writes it all the time: cannot be ARAM. |
| BIOS image `PSXR_BUF` | 512 | MEM2, fixed address | ARAM (read once at boot when HLE; `GetGameBios()` loads it even in HLE). Or MEM1 and free it. |
| XA ring | 375 | MEM2 | MEM1; could be 4 sectors smaller. |
| Memory cards 1 and 2 | 256 | MEM2, fixed | MEM1 (static). |
| XFBs, three | 1 800 (PAL 2 100) | MEM2 | MEM1: 1 200 for two. |
| Menu: textures in the DOL (14 `.tx` files, `MenuResources.S`) | 320 | in the DOL | the same. `bg.tx` 100, `Just.tx` + `GCon.tx` 90, `PSMouse.tx` 36, `psxCntrl.tx` 34. The three light-gun and mouse pictures are cut with the Wii Remote. |
| Menu: font glyphs (`En.dat`, 95 glyphs) | 110-430 | MEM2 | MEM1 (about 430 with the 319-glyph fonts). |
| Menu: lang files in the DOL | 81 | in the DOL | the same. |
| GX FIFO | 64 | MEM1 (`GX_FIFO_MINSIZE`, `GraphicsGX.cpp:588`) | the same. |
| CD: stdio buffer per track, 16 KB each (`CdBuffer` 0) | 16 x up to 102 | MEM2 | MEM1; one image file opens a few. |
| CD: sub-channel cache | 48 | MEM1 | the same. |
| CD: read-ahead, 32 slots (`CdPrefetch`) | about 64 + slots | MEM2 | off by default on GC. |
| CD: CHD hunks, 2 x 20 | 40 | MEM2 | MEM1. |
| Save states and overlay EFB save | about 3 500 + 1 400 | MEM2 | the save-state buffers become ARAM (see below); the overlay is OpenGX-only. |
| Achievements, cover art, badges, curl, TLS | 1 000+ | MEM2 | cut. |
| Old dynarec (Core 2) | 10 240 | MEM2 on demand | cut. |

**The Wii's free MEM1 in a game is 5.2-5.6 MB** (1.3-1.7 MB in the worst chains, debug build).
That is with the MEM2 residents already out of it. On the GC the MEM2 residents that stay
(SPU, BIOS, cards, XA ring, two XFBs, font, CD, a smaller Lightrec) come to about 0.5 + 0.5 +
0.25 + 0.4 + 1.2 + 0.4 + 0.3 + 2 = **5.6 MB**, which is all of it. The GC has no slack for a
single PS1 game that the Wii has, and no room for the OpenGX plugin.

### 3.2 Budget (24 576 KB), soft GPU, no OpenGX, release

| Item | KB | Note |
|---|---|---|
| DOL code + read-only data | 3 200 | measured in the throwaway link (1.3): text 2 213 + rodata and data 947, without the 11 objects that did not compile |
| bss | 10 010 | measured 7 374 without `psxmem.c` (it did not compile), plus its `psxM_buf` 2 180 and `psxMemRLUT`/`WLUT` 512 and the rest of the object. It holds `globalVram` 2 000, `GXtexture` 2 048 and the Lightrec code buffer 2 048. The Wii debug ELF of 2026-09-21 had 8 930 with OpenGX in it: the bss has grown since |
| Lightrec: state + code LUT | 2 500 | grows with the PS1 RAM, not with the game |
| Lightrec: pool | 2 048 | down from 4 096 |
| XFBs (two) | 1 200 | |
| SPU RAM, XA ring, BIOS, cards | 1 655 | 512 + 375 + 512 + 256; BIOS to ARAM: 1 143 |
| Menu: font, GX FIFO | 500 | |
| CD buffers | 400 | |
| libogc's own (stacks, arena), other `malloc` | 2 000 | estimate; the Wii's remainder is 3.7 MB with the network, TLS and lwIP buffers in it |
| **Total** | **23 513** | **leaves about 1 MB**: too thin. The Wii debug build had 1.3-1.7 MB at worst, and a GC has no MEM2 to fall back on |

Room to find: `GXtexture` at 640 x 480 RGB5A3 instead of 1024 x 512 RGBA8 (about 1.7 MB), the BIOS
image to ARAM (0.5 MB), a 1 MB Lightrec code buffer (1 MB), the pool at 1.5 MB (0.5 MB), the unused
`.eh_frame` (220 KB, `-fno-asynchronous-unwind-tables`). That is 3-4 MB: the budget closes with the
soft GPU and Lightrec, and does not close with OpenGX.

The 2 000 KB row and the Lightrec numbers are estimates; step 2 measures them on the GC-like Wii build.

### 3.3 The three biggest problems

1. **Lightrec: 4.5 MB + a pool.** The state and code LUT scale with the PS1 RAM, the code
   buffer and the pool with the games' code. Options: smaller pool (2 MB), smaller code buffer
   (1 MB, with more cleans in CTR), or the Interpreter. The Interpreter saves about 8.5 MB and
   costs a large factor in speed; keep it as the fallback and as the first GC target.
2. **The soft GPU's 2 MB `GXtexture` + 2 MB `globalVram`.** `globalVram` cannot move. `GXtexture`
   can shrink to the 640 x 480 the present path actually copies (1.7 MB saved as RGB5A3).
3. **ARAM has no equivalent in code.** To use it: an `ws_aram` layer (`AR_Init`, `AR_Alloc`,
   `AR_StartDMA` with a 32-byte aligned MEM1 bounce buffer). Good ARAM tenants: the BIOS image,
   save states (written once, read once), CHD hunks beyond the first few, read-ahead slots, the
   font's glyph cache beyond the first 100 glyphs. Bad tenants: anything the CPU touches per
   instruction (SPU RAM, XA ring, GTE tables). It is a second-phase item; the first GC build
   must run in MEM1 alone.

## 4. Speed

Gekko is 486 MHz, Broadway 729 MHz: the CPU is 1.5x slower. The GPU is 162 MHz, not 243 MHz:
GX work costs 1.5x as much. MEM1 is the same chip class; L1 (32 KB + 32 KB), L2 (256 KB) and the
locked cache are the same sizes, so cache behaviour should be close, but nobody has measured it.

On the Wii (hardware, release, soft GPU): mean load 30.8 % (library20 chain), 38.2 % in an earlier
set; heavy games 48-56 % (MediEvil FMV 53-56 %, `PERFORMANCE_PLAN.md`). The load is the share of
a frame the emulator is busy. A GC gets 1.5x that: 46-57 % on average, 72-84 % for the heavy
ones. Over 100 % means slow motion, and Lightrec's compile thread and the audio thread take
their share too. So a GC build runs most games at full speed on the soft GPU, runs the heavy
ones with no spare time, and cannot run OpenGX-class loads.

Settings that must default differently on a GC (`SETTINGS.md` section 2):

| Setting | Wii default | GC default | Why |
|---|---|---|---|
| `Core` | 0 Lightrec | 0 Lightrec if the memory budget holds, 1 Interpreter for the first build | MEM1, section 3 |
| `gpuPlugin` | 0 Soft Fast | 0 Soft Fast, OpenGX hidden | no texture heap |
| `SoftGpuMode` | 0 Accurate | 2 Fast | CPU cost of Accurate and Hi-Fi |
| `SoundDriver` | 0 CPU | 1 DSP | the DSP driver moves the output off the CPU; the CPU driver needs an AESND twin of `sdl.c` first |
| `Interpolation` | 2 Gaussian | 1 Simple | CPU cost of the mixer |
| `SoundResampler`, `SoundXaResampler`, `SoundMixerPrecision` | Cubic, Hi-Fi, Hi-Fi | Linear, Legacy, Legacy | same; measure each, none has a GC number |
| `SoundReverb` | 1 | 1 | games lose the effect; turn off only for a measured gain |
| `FmvColour` | 1 24-bit | 0 15-bit | MDEC output; on the Wii the 24-bit path is no slower (MediEvil, 2026-10-17), so measure on the GC-like build first |
| `SkipFrames` | 0 | 1 | frame skip when the load tops 100 % |
| `CdPrefetch` | 1 | 0 | the read-ahead thread costs 0.5 MB and CPU |
| `CdBuffer`, `CdChdHunks` | 16 KB, 8 hunks | 16 KB, 2 hunks | MEM1 |
| `GpuTiming`, `CpuTiming`, `SioTiming` | Fast | Fast | already the cheapest |
| `JitDelay`, `JitPending`, `JitFull` | 16, 12, 0 | measure | the background compiler shares a 486 MHz core; a smaller queue frees memory |
| `ScreenMode`, `VideoMode` | from the Wii menu setting | 4:3, Auto (`VIDEO_GetPreferredMode`) | no `CONF_*` on a GC |
| `LockedCache` | 0 | 0 | |

None of the GC values has been measured. They are the first things to try, and each moves only
when a measured gain says so (`feedback_fix_dont_remove`: nothing is removed because it failed once).
The defaults go in the table the settings code already has (`settingDefaults`,
`GamecubeMain.cpp:975`) behind `HW_DOL`, so a GC `settings.ini` and a Wii one stay compatible.

## 5. Testing

The research (`researcher` agent, sources checked in the Nintendont and Dolphin source
trees on this PC) found:

| Method | True 486 MHz | 24 MB MEM1 only | MEM2 hidden | Runs a custom DOL | Notes |
|---|---|---|---|---|---|
| **Dolphin, GC machine** | emulated 486 MHz (`SystemTimers.cpp`) | yes | yes | yes | A DOL with no `mtspr HID4` boots as GC (`DolReader.cpp`). No EXI SD card (device list: memory card, Gecko, BBA, AGP). Timing is approximate. |
| **MIOS (Wii GC mode)**: Wii Gamecube Homebrew Launcher, Wii Swiss Booter, DIOS MIOS | yes: Broadway at 486 MHz, Hollywood at 162 MHz (wiibrew.org MIOS and BC pages) | yes | the bottom 16 MB of MEM2 emulates ARAM; the rest is hidden | launcher: yes; DIOS MIOS: in a GCM | **Patches the NAND (MIOS).** Needs a BootMii NAND backup; 2010-era tools; a bad patch can brick. No network, no IOS, no SD slot access from the DOL. |
| **Nintendont** | **no**: Wii mode, PPC at 729 MHz, timers patched to Wii values (`PatchTimers.c`), kernel in MEM2 | the game sees 24 MB | **no**: MEM2 holds the kernel and ARAM | via a GCM or an FST folder (no bare DOL) | Good for EXI, SI and card checks, not for speed or stray MEM2 accesses. |
| **Devolution** | no (Wii mode, IOS 58) | | no | no (1:1 discs) | Unmaintained. |
| **Swiss** | only in GC mode | | | yes | Needs a GC or the MIOS booter; no documented Wii-mode run. |

### 5.1 What can be checked where

| Question | Method | Faithful? |
|---|---|---|
| Does it build and link, and does it touch no Wii-only call? | GC build, then Dolphin GC mode | yes: a `SYS_GetArena2*` or a store to `0x90...` faults in Dolphin's GC machine |
| Does it fit in 24 MB? | Dolphin GC mode (MEM1 size) and the GC-like Wii build (`ws_big_alloc` = `malloc`, MEM2 never touched, mem log printed) | memory layout yes; free MEM1 as measured on a real Wii (same chip) |
| Are the frames right? | The soft GPU is deterministic: run the same game with the same input on the Wii build in Dolphin Wii mode and on the GC build in Dolphin GC mode, and compare the frame dumps (`wsx.sh frames`). Identical frames prove the port left the emulation alone. | yes, the same method as the A/B gate |
| Is it fast enough? | GC-like Wii build, `wii_run.py` on the dev Wii or the LRWii, with the normal `perf.log`: load x 1.5 bounds the GC. | an estimate: 486 / 729 is exact for the CPU, not for MEM1 latency or the GPU |
| Does it run on real GC hardware? | MIOS launcher on a dev Wii, or a real GameCube | yes, by hand, with the risks above |
| Do the pads, the card, the DVD or SD Gecko path work? | a real GC pad (or a Wii's GC ports), a memory card in a front slot (not on late-model Wiis and not on the Wii Mini or vWii) | partly under Dolphin (pad, card, GCM) |

### 5.2 The test tooling does not carry over

The lab (`wii_lab.py`, `wii_run.py`, the chains) pushes a run with wiiload, and WiiStation
connects back over the network to fetch the script and send the logs (`lab_net.c`). A GC build
has no network, no IOS and no HBC. So:

- **Dolphin GC mode** gets a new, smaller driver: `wsx.sh run --gc`. Dolphin can boot the DOL
  alone; the PS1 images come from a GCM or a Dolphin "folder disc" (`DVD_*` read) and the
  settings and the autoinput file from the same disc. Output logs go to a Dolphin
  memory card (folder cards are allowed) or the Gecko device, which Dolphin lists. This needs
  a small design step; section 6, step 4.
- **The GC-like Wii build** uses all the existing tooling: it is a Wii DOL (`HW_RVL`) that never
  touches MEM2 and reads its GC defaults. `wii_run.py` runs it without change, on the dev Wii
  or the LRWii only, as the rules require.
- **A MIOS run** has no network and no agent: logs would go to a memory card or an SD Gecko in
  a memory-card slot, or be read from the screen with the HDMI capture card
  (`wii_check.py agent --card`). It is a hand test, once per release.

### 5.3 Open facts

- Not found: the L2 cache and locked-cache state under MIOS; whether Nintendont changes cache
  behaviour; whether DIOS MIOS accepts a bare DOL; what a GCM needs around a DOL
  (banner, apploader). All need a bench hour, not more reading.
- Whether the dev Wii and the LRWii have GameCube controller and memory-card ports is not in
  the notes. Late (2011-on) Wii models have none. The answer decides every row of 5.1 that
  needs a real GC pad or card.

## 6. Steps, smallest risk first

Each step ends with a test gate. The Wii DOLs must not change in steps 1-3: every one checks it
(`abcheck`, `wsx.sh`, byte-identical DOLs where the step moves only files).

| # | Step | Gate | Status |
|---|---|---|---|
| 0 | Decide: storage (Q1, answered), scope (Q5, answered: the minimum), whether to patch MIOS on a dev Wii (Q2), whether a real GameCube can be borrowed (Q3), whether the Wiis have GC ports (Q4). | Monty's answers | **[partly]** Q2-Q4 open |
| 1 | **Build plumbing.** Shared makefile with `WS_PLATFORM`, GC dependency archives (`lightrec`, `lightning`, `libchdr`, zstd, lzma, zlib for cube), `scripts/build.sh gc`, `wsx.sh build gc`, a real `GC:` rule. The GC target may fail to link. | Wii debug and release DOLs byte-identical to develop; GC objects compile; the link errors are the list of step 3. | **[open]** |
| 2 | **`ws_mem.h`.** `ws_big_alloc/free` replaces the 40 `_mem2_*` call sites; the fixed MEM2 regions get a `WS_NO_MEM2` switch (static buffers instead). On a Wii the DOL does not change. A `WS_NO_MEM2` Wii build is the "GC-like Wii" build. | Wii DOL identical (or `abcheck` SAME 30); GC-like Wii build runs a 3-game chain on the dev Wii (`--wii devwii`) with no failed allocation and a printed MEM1 free; the numbers replace the estimates of 3.2. | **[open]** |
| 3 | **Cut the Wii-only code** behind `HW_RVL` / `HW_DOL` (section 2): HID, WPAD, network, SMB, Official mode, Miis, IOS, HBC agent, `di`, `vi_encoder`. The GC build links. | GC DOL links and the Wii DOLs are unchanged; host tests pass; the GC DOL starts in Dolphin GC mode to the first menu page (no crash, no fault). | **[open]** |
| 4 | **Input, menu and storage on GC.** GC pad only; the menu on focus alone (no pointer); `libfat` on SD Gecko; `CARD_*` for the memory cards; the DVD path with `DVD_*`; the Dolphin GC driver (`wsx.sh run --gc`) with a GCM and a folder card. | Menu walk (`autoinput` walk) in Dolphin GC: every page reachable with pad input only, frames match a Wii Dolphin walk where the pages are the same. | **[open]** |
| 5 | **A game runs.** Soft GPU, `Core 1` first, then Lightrec with the smaller pool. The CPU sound driver gets its AESND twin or `SoundDriver 1` is the default. | One game (Spyro) 600 vblanks in Dolphin GC: frame dumps identical to the same run in Dolphin Wii mode (soft GPU is deterministic); audio run with `DSP_LLE=1`; `perf.log` shows no allocation failure. Then 3-game chain. | **[open]** |
| 6 | **Fit and speed.** GC defaults (section 4); shrink `GXtexture`, Lightrec pool and code buffer; the first ARAM tenants (BIOS, save states). Measure the GC-like Wii build over the library chain. | Library chain on the dev Wii (GC-like build): MEM1 free stays above 1 MB; load x 1.5 under 100 % for the games the plan says should run; a list of the ones that do not. | **[open]** |
| 7 | **Real GC mode, once.** MIOS launcher or a real GameCube, by hand, after a BootMii NAND backup; the DOL from step 6 plus a GCM or an SD Gecko. | Boots to the menu; one game runs; load within 10 % of the x 1.5 estimate. Skipped if Monty says no to patching MIOS. | **[open]** |
| 8 | **Release shape.** `make_release.py` builds the GC DOL; a README; what a GC player needs (a way to boot homebrew, SD Gecko or a disc route). | The release check script's GC row. | **[open]** |

Order notes: steps 1-3 touch only build files and `#ifdef`s and can be reviewed as three small
changes. Step 2 is the large one (40 call sites) but mechanical. The first working GC game is
step 5; before that nothing is playable.

**The minimum path (Monty, 2026-12-06: the bare minimum that plays PS1 games).** Steps 1, 2, 3
and 5, with step 4 cut to three things: a GC pad (`controller-GC.c`, already there), `libfat` on
SD2SP2 / SD Gecko with `CARD_*` memory cards, and the existing game-pick. The first game starts
from `autoboot.txt` (the chain runs already use it), so the first playable build needs no
menu work at all: the menu is compiled but not yet needed. The menu on a pad only, the read-speed
probe and the Dolphin GC driver follow. Steps 6 (fit and speed) and 7 (real GC mode) are what make
it playable on a real console; step 8 (release shape) waits. Left out of the minimum for good:
OpenGX, Official mode, achievements pictures, cover art, Miis, the network, USB, the Wii pads.

### Questions for Monty (numbered; answer by number)

1. **[answered 2026-12-06]** How does a PS1 game get to a GC? Monty: support the main ways to
   load, and use the fastest media available. In this plan: SD2SP2 and SD Gecko (A, B) through
   `libfat`, the first because it is the fastest card media a GC has and the second because it is the
   most common; the GC disc path (`DVD_*`) as a test route in Dolphin; no Broadband Adapter in the
   minimum. Which of them is fastest is **not measured**: step 4 adds a read-speed probe
   (sequential and random reads of a CHD and a bin) and the numbers decide the order of support.
2. **May a dev Wii get a patched MIOS** (Wii Gamecube Homebrew Launcher), after a BootMii NAND
   backup? Without it, no true-clock test exists; the plan then ends at step 6 and the x 1.5 estimate.
3. **Is a real GameCube available** (or will one be bought) for step 7? It would replace the MIOS
   question and give the speed number for free.
4. **Do the dev Wii and the LRWii have GC controller and memory-card ports?** (Late Wii models have none.)
5. **[answered 2026-12-06]** What does "working GameCube version" mean first? Monty: the bare
   minimum possible that plays PlayStation games. So: soft GPU only, GC pad only, no OpenGX, no
   achievements, cover art or Miis, one working way to pick and start a game, memory cards, sound.
   Section 6 marks the minimum path.

## 7. Risks

- **MEM1 is the whole machine.** 1 MB of slack is a thin margin; a game that needs more Lightrec
  code than the buffer holds interprets blocks (`jit_full`), it does not crash, but a leak or
  NULL from `malloc` in a library (GNU Lightning does not check its allocations) does.
  The Wii hit exactly this in October 2026 (`wiistation_bounded_memory`).
- **Hardware-only bugs again.** Two Wii hangs were seen only on hardware (`__wrap_` files with LTO,
  the SD buffer alignment). A GC build will have its own; Dolphin will not show them. Step 7 exists for this.
- **The untested paths.** Everything behind `#ifndef HW_RVL` is untested since 2026-11-29 and earlier.
  The step 3 gate is a start-up in Dolphin, not a game.
- **Tooling cost.** `wsx.sh run --gc` and the GCM stage are new tools; they need their own tests
  (`tests/`), like the other scripts.
- **The `src/ui` cleanup.** The other session moves `biosSelect.cpp` to `src/wii/` and gettext to
  `src/ui/i18n/`. Step 3 and 4 touch `src/ui` (pointer-free menu, `Gui.cpp:237`); they start after that merge.

## 8. Sources

- Wiibrew: MIOS, BC, Broadway/Clock Speed Control, Memory map, Wii Gamecube Homebrew Launcher
  (wiibrew.org).
- Nintendont (FIX94): `kernel/PatchTimers.c`, `loader/source/main.c`, `kernel/FST.c`
  (a local clone of the nintendont repo).
- Dolphin 2609: `DolReader.cpp`, `SystemTimers.cpp`, `Memmap.h`, `DSP.h`, `EXI_Device.h`
  (the Dolphin source at tag 2609, a local clone).
- Gamebrew: DIOS MIOS, Devolution, Wii Swiss Booter; swiss-gc README (forum and wiki summaries,
  not verified on hardware).
- This repo: `Docs/reference/system/MEMORY_MAP.md`, `BACKENDS.md`, `SOURCE_LAYOUT.md`,
  `Docs/plans/PERFORMANCE_PLAN.md`, `SETTINGS.md`, `src/wii/MEM2.h`, `Makefile_Wii_common.mk`.
