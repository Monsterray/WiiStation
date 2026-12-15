#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>
#include <signal.h>
#include <assert.h>
#include <sys/stat.h>

#include "psxcommon.h"
#include "../wii/ws_crash.h"
#include "cdrom.h"
#include "gpu.h"
#include "gte.h"
#include "mdec.h"
#include "psxdma.h"
#include "psxhw.h"
#include "psxmem.h"
#include "r3000a.h"
#include "psxinterpreter.h"
#include "psxhle.h"
#include "../wii/MEM2.h"
#include "../wii/mem2_manager.h"

/* Lightrec's own memory (deps/lightrec/memmanager.c: the blocks, the IR, the MIPS copies, the
 * jitq jobs) and Lightning's compile state live in a pool of their own: LR_POOL bytes of MEM2,
 * taken once and kept, with a TLSF allocator (O(1), deps/lightrec/tlsf). The state with its
 * code LUT and the code buffer stay in MEM1, where every block jump reads them.
 * - In MEM1 they grew with the game until malloc failed (CTR after Spyro in one boot: 0 bytes
 *   of MEM1 left, bench Wii 2026-10-24), and Lightning writes through what it is given.
 * - In the general MEM2 heap (a first-fit list) their thousands of small blocks made every
 *   other MEM2 allocation slow: OpenGX's textures, Tiger Temple's GPU share 20.9% -> 34.6%.
 * lightrec_bound_memory() keeps Lightrec's part under LIGHTREC_DYN_MAX (3 MB); the rest of the
 * pool is Lightning's compile state. Should the pool still be full, an allocation falls back
 * to the MEM2 heap (counted: perf.log lrmem: fallbacks=) rather than returning NULL. jitq's
 * thread allocates too: each pool operation runs with interrupts off (O(1), short). */
#include "../../deps/lightrec/tlsf/tlsf.h"
#include <string.h>
#include <ogc/machine/processor.h>   /* _CPU_ISR_Disable */
#define LR_POOL (4u << 20)
static tlsf_t lr_pool;
static char *lr_pool_mem;
unsigned int lr_pool_fallbacks;

static int lr_in_pool(const void *p)
{
	return lr_pool_mem && (const char *)p >= lr_pool_mem && (const char *)p < lr_pool_mem + LR_POOL;
}

/* perf.log "lrmem:" alloc=: calls to the pool and the time in them (debug builds) */
unsigned int lr_pool_calls;
unsigned long long lr_pool_ticks;
#ifdef PERF_PROF
#define LR_POOL_T0()	unsigned long long lr_t0 = __builtin_ppc_get_timebase()
#define LR_POOL_T1()	(lr_pool_calls++, lr_pool_ticks += __builtin_ppc_get_timebase() - lr_t0)
#else
#define LR_POOL_T0()
#define LR_POOL_T1()
#endif

static void *lr_pool_alloc(size_t len)
{
	void *p = NULL;
	u32 level;
	LR_POOL_T0();
	_CPU_ISR_Disable(level);
	if (lr_pool)
		p = tlsf_malloc(lr_pool, len);
	_CPU_ISR_Restore(level);
	LR_POOL_T1();
	if (!p && (p = _mem2_malloc(len)))
		lr_pool_fallbacks++;
	return p;
}

void lightrec_host_free(void *ptr)
{
	u32 level;
	if (!ptr)
		return;
	if (!lr_in_pool(ptr)) {
		_mem2_free(ptr);
		return;
	}
	{
		LR_POOL_T0();
		_CPU_ISR_Disable(level);
		tlsf_free(lr_pool, ptr);
		_CPU_ISR_Restore(level);
		LR_POOL_T1();
	}
}

void *lightrec_host_malloc(size_t len) { return lr_pool_alloc(len); }

void *lightrec_host_calloc(size_t len)
{
	void *p = lr_pool_alloc(len);
	if (p)
		memset(p, 0, len);
	return p;
}

static void *lightning_alloc(size_t len) { return lr_pool_alloc(len); }

static void *lightning_realloc(void *ptr, size_t len)
{
	size_t old;
	void *p;
	u32 level;
	if (!ptr)
		return lr_pool_alloc(len);
	if (!lr_in_pool(ptr))
		return _mem2_realloc(ptr, len);
	_CPU_ISR_Disable(level);
	p = tlsf_realloc(lr_pool, ptr, len);
	old = tlsf_block_size(ptr);
	_CPU_ISR_Restore(level);
	if (p || !len)
		return p;
	if (!(p = lr_pool_alloc(len)))   /* the pool is full: move it out */
		return NULL;
	memcpy(p, ptr, old < len ? old : len);
	lightrec_host_free(ptr);
	return p;
}

static void lr_pool_init(void)
{
	if (lr_pool)
		return;
	lr_pool_mem = _mem2_memalign(32, LR_POOL);
	if (lr_pool_mem)
		lr_pool = tlsf_create_with_pool(lr_pool_mem, LR_POOL);
}
extern void jit_set_memory_functions(void *(*)(size_t), void *(*)(void *, size_t), void (*)(void *));
#include "../wii/PadSSSPSX.h"
#include "../wii/perf_prof.h"
#include "../wii/wiiSXconfig.h"
#include "../../deps/lightrec/lightrec.h"

#define ARRAY_SIZE(x) (sizeof(x) ? sizeof(x) / sizeof((x)[0]) : 0)

#ifdef __GNUC__
#	define likely(x)       __builtin_expect(!!(x),1)
#	define unlikely(x)     __builtin_expect(!!(x),0)
#else
#	define likely(x)       (x)
#	define unlikely(x)     (x)
#endif

/* The code buffer, in MEM1 (src/wii/MEM2.h LIGHTREC_CODE_SIZE says why and how big). Not static:
 * src/wii/hprof.c tells samples in generated code from the rest by its address. */
#define BUF_SIZE LIGHTREC_CODE_SIZE
s8 code_buffer_mem1[BUF_SIZE] __attribute__((aligned(32)));
static s8* code_buffer = code_buffer_mem1;
static struct lightrec_state *lightrec_state;

static char *name = "sd:/WiiStation/WiiStation.elf";

/* Unused for now */
u32 event_cycles[PSXINT_COUNT];
u32 next_interupt;

static bool use_lightrec_interpreter = false;
static bool use_pcsx_interpreter = false;
static bool block_stepping;

enum my_cp2_opcodes {
	OP_CP2_RTPS		= 0x01,
	OP_CP2_NCLIP		= 0x06,
	OP_CP2_OP		= 0x0c,
	OP_CP2_DPCS		= 0x10,
	OP_CP2_INTPL		= 0x11,
	OP_CP2_MVMVA		= 0x12,
	OP_CP2_NCDS		= 0x13,
	OP_CP2_CDP		= 0x14,
	OP_CP2_NCDT		= 0x16,
	OP_CP2_NCCS		= 0x1b,
	OP_CP2_CC		= 0x1c,
	OP_CP2_NCS		= 0x1e,
	OP_CP2_NCT		= 0x20,
	OP_CP2_SQR		= 0x28,
	OP_CP2_DCPL		= 0x29,
	OP_CP2_DPCT		= 0x2a,
	OP_CP2_AVSZ3		= 0x2d,
	OP_CP2_AVSZ4		= 0x2e,
	OP_CP2_RTPT		= 0x30,
	OP_CP2_GPF		= 0x3d,
	OP_CP2_GPL		= 0x3e,
	OP_CP2_NCCT		= 0x3f,
};

static void (*cp2_ops[])(struct psxCP2Regs *) = {
	[OP_CP2_RTPS] = gteRTPS,
	[OP_CP2_NCLIP] = gteNCLIP,
	[OP_CP2_OP] = gteOP,
	[OP_CP2_DPCS] = gteDPCS,
	[OP_CP2_INTPL] = gteINTPL,
	[OP_CP2_MVMVA] = gteMVMVA,
	[OP_CP2_NCDS] = gteNCDS,
	[OP_CP2_CDP] = gteCDP,
	[OP_CP2_NCDT] = gteNCDT,
	[OP_CP2_NCCS] = gteNCCS,
	[OP_CP2_CC] = gteCC,
	[OP_CP2_NCS] = gteNCS,
	[OP_CP2_NCT] = gteNCT,
	[OP_CP2_SQR] = gteSQR,
	[OP_CP2_DCPL] = gteDCPL,
	[OP_CP2_DPCT] = gteDPCT,
	[OP_CP2_AVSZ3] = gteAVSZ3,
	[OP_CP2_AVSZ4] = gteAVSZ4,
	[OP_CP2_RTPT] = gteRTPT,
	[OP_CP2_GPF] = gteGPF,
	[OP_CP2_GPL] = gteGPL,
	[OP_CP2_NCCT] = gteNCCT,
};

static char cache_buf[64 * 1024];

static void cop2_op(struct lightrec_state *state, u32 func)
{
	struct lightrec_registers *regs = lightrec_get_registers(state);

	psxRegs.code = func;

	if (unlikely(!cp2_ops[func & 0x3f])) {
		#ifdef SHOW_DEBUG
		fprintf(stderr, "Invalid CP2 function %u\n", func);
		#endif // SHOW_DEBUG
	} else {
		/* This works because regs->cp2c comes right after regs->cp2d,
		 * so it can be cast to a pcsxCP2Regs pointer. */
		#if PERF_PROF_GTE
		unsigned long long t0 = perf_now_ticks();
		#endif
		cp2_ops[func & 0x3f]((psxCP2Regs *) regs->cp2d);
		#if PERF_PROF_GTE
		g_perf.gte_ticks += perf_now_ticks() - t0;
		g_perf.gte_calls[func & 0x3f]++;
		#endif
	}
}

static bool has_interrupt(void)
{
	struct lightrec_registers *regs = lightrec_get_registers(lightrec_state);

	return ((psxHu32(0x1070) & psxHu32(0x1074)) &&
		(regs->cp0[12] & 0x401) == 0x401) ||
		(regs->cp0[12] & regs->cp0[13] & 0x0300);
}

static void lightrec_tansition_to_pcsx(struct lightrec_state *state)
{
	psxRegs.cycle += lightrec_current_cycle_count(state) / 1024;
	lightrec_reset_cycle_count(state, 0);
}

static void lightrec_tansition_from_pcsx(struct lightrec_state *state)
{
	s32 cycles_left = next_interupt - psxRegs.cycle;

	if (block_stepping || cycles_left <= 0 || has_interrupt())
		lightrec_set_exit_flags(state, LIGHTREC_EXIT_CHECK_INTERRUPT);
	else {
		lightrec_set_target_cycle_count(state, cycles_left * 1024);
	}
}

/* Every hardware-register access made by recompiled code lands in one of the
 * six callbacks below, which is also where all of the I/O emulation runs --
 * including the DMA-channel kick that rasterizes an entire display list. It
 * all happens inside lightrec_execute(), so without this timing it is
 * indistinguishable from JIT time in the profile. */
/* Gated on PERF_PROF_CPU: two time-base reads per hardware access, and there are
 * millions of them. See the sub-gate comments in src/wii/perf_prof.h. */
#if !PERF_PROF_CPU
#define HW_TIMED(expr) do { expr; } while (0)
#else
#define HW_TIMED(expr) do { \
	unsigned long long hw_t0_ = perf_now_ticks(), hw_dt_; \
	expr; \
	hw_dt_ = perf_now_ticks() - hw_t0_; \
	PERF_ADD(hw_ticks, hw_dt_); \
	PERF_INC(hw_calls); \
	/* 0x1810: GP0/GP1; 0x10a0: DMA2 -- the two paths that rasterize. */ \
	if ((mem & 0xfff0) == 0x1810 || (mem & 0xfff0) == 0x10a0) { \
		PERF_ADD(hw_gpu_ticks, hw_dt_); \
		PERF_INC(hw_gpu_calls); \
	} \
} while (0)
#endif /* PERF_PROF */

static void hw_write_byte(struct lightrec_state *state,
			  u32 op, void *host, u32 mem, u32 val)
{
	lightrec_tansition_to_pcsx(state);

	HW_TIMED(psxHwWrite8(mem, val));

	lightrec_tansition_from_pcsx(state);
}

static void hw_write_half(struct lightrec_state *state,
			  u32 op, void *host, u32 mem, u32 val)
{
	lightrec_tansition_to_pcsx(state);

	HW_TIMED(psxHwWrite16(mem, val));

	lightrec_tansition_from_pcsx(state);
}

static void hw_write_word(struct lightrec_state *state,
			  u32 op, void *host, u32 mem, u32 val)
{
	lightrec_tansition_to_pcsx(state);

	HW_TIMED(psxHwWrite32(mem, val));

	lightrec_tansition_from_pcsx(state);
}

/* A tight loop that polls the CD-ROM interrupt flags (0x1F801803, index 1) until the drive
 * answers: the BIOS does it while the drive seeks and reads (the shell at 0x80056f98, the
 * kernel at 0xbfc0d6b4). Each pass is two hardware accesses out of recompiled code, so an
 * emulated millisecond of it cost several host ones: FF7/Spyro booted through the BIOS ran
 * at 0.3-0.6x for 3 s, and the sound output ran dry (the chopped boot sound). While no flag
 * is set nothing the loop reads can change before the next scheduled event, so the CPU goes
 * straight there: every interrupt still comes at its own cycle. Only a second poll within a
 * few cycles of the first counts, so a single read of the register never moves time. */
#define CD_POLL_LOOP_CYCLES 64
static u32 cd_poll_cycle;
static int cd_poll_seen;

static void cd_poll_idle(u32 mem, u8 val)
{
	if ((mem & 0x1fffffff) != 0x1f801803)
		return;
	if (val & 7) {
		cd_poll_seen = 0;
		return;
	}
	if (cd_poll_seen && psxRegs.cycle - cd_poll_cycle < CD_POLL_LOOP_CYCLES &&
	    (s32)(next_interupt - psxRegs.cycle) > 0) {
		PERF_ADD(cd_idle_cycles, next_interupt - psxRegs.cycle);
		PERF_INC(cd_idle_skips);
		psxRegs.cycle = next_interupt;
	}
	cd_poll_seen = 1;
	cd_poll_cycle = psxRegs.cycle;
}

static u8 hw_read_byte(struct lightrec_state *state, u32 op, void *host, u32 mem)
{
	u8 val;

	lightrec_tansition_to_pcsx(state);

	HW_TIMED(val = psxHwRead8(mem));
	cd_poll_idle(mem, val);

	lightrec_tansition_from_pcsx(state);

	return val;
}

static u16 hw_read_half(struct lightrec_state *state,
			u32 op, void *host, u32 mem)
{
	u16 val;

	lightrec_tansition_to_pcsx(state);

	HW_TIMED(val = psxHwRead16(mem));

	lightrec_tansition_from_pcsx(state);

	return val;
}

/* The same for the GPU: a game waiting for the GPU (PsyQ DrawSync and the like) polls
 * GPUSTAT until "ready" (bit 26) or DMA channel 2 until its busy bit (24) clears. With
 * GpuTiming Accurate that wait is as long as on a PS1, and the polls cost MediEvil,
 * Crash Bash, Ape Escape and Micro Machines 1.6-3.8% of wall in Dolphin. While the GPU is
 * busy the answer can only change when it goes idle (psxRegs.gpuIdleAfter) or at the next
 * event (the DMA's end is one), so the CPU goes to the sooner of the two. */
static u32 gpu_poll_cycle, gpu_poll_addr;

static void gpu_poll_idle(u32 mem, u32 val)
{
	u32 addr = mem & 0x1fffffff, target = next_interupt;

	if (addr == 0x1f801814) {
		if (val & PSXGPU_nBUSY) { gpu_poll_addr = 0; return; }
		if ((s32)(psxRegs.gpuIdleAfter + 1 - target) < 0)
			target = psxRegs.gpuIdleAfter + 1;
	} else if (addr == 0x1f8010a8) {
		if (!(val & 0x01000000)) { gpu_poll_addr = 0; return; }
	} else
		return;
	if (gpu_poll_addr == addr && psxRegs.cycle - gpu_poll_cycle < CD_POLL_LOOP_CYCLES &&
	    (s32)(target - psxRegs.cycle) > 0) {
		PERF_ADD(gpu_idle_cycles, target - psxRegs.cycle);
		PERF_INC(gpu_idle_skips);
		psxRegs.cycle = target;
	}
	gpu_poll_addr = addr;
	gpu_poll_cycle = psxRegs.cycle;
}

static u32 hw_read_word(struct lightrec_state *state,
			u32 op, void *host, u32 mem)
{
	u32 val;

	lightrec_tansition_to_pcsx(state);

	HW_TIMED(val = psxHwRead32(mem));
	gpu_poll_idle(mem, val);

	lightrec_tansition_from_pcsx(state);

	return val;
}

static struct lightrec_mem_map_ops hw_regs_ops = {
	.sb = hw_write_byte,
	.sh = hw_write_half,
	.sw = hw_write_word,
	.lb = hw_read_byte,
	.lh = hw_read_half,
	.lw = hw_read_word,
};

static u32 cache_ctrl;

static void cache_ctrl_write_word(struct lightrec_state *state,
				  u32 op, void *host, u32 mem, u32 val)
{
	cache_ctrl = val;
}

static u32 cache_ctrl_read_word(struct lightrec_state *state,
				u32 op, void *host, u32 mem)
{
	return cache_ctrl;
}

/* 8/16-bit accesses: as the interpreter (psxmem.c), reads give all ones and writes do
 * nothing. Without them a narrow access called address 0 (ps1-tests cpu/access-time). */
static u8 cache_ctrl_read_byte(struct lightrec_state *state, u32 op, void *host, u32 mem)
{
	return 0xff;
}

static u16 cache_ctrl_read_half(struct lightrec_state *state, u32 op, void *host, u32 mem)
{
	return 0xffff;
}

static void cache_ctrl_write_narrow(struct lightrec_state *state, u32 op, void *host, u32 mem, u32 val)
{
}

static struct lightrec_mem_map_ops cache_ctrl_ops = {
	.sb = cache_ctrl_write_narrow,
	.sh = cache_ctrl_write_narrow,
	.sw = cache_ctrl_write_word,
	.lb = cache_ctrl_read_byte,
	.lh = cache_ctrl_read_half,
	.lw = cache_ctrl_read_word,
};

static struct lightrec_mem_map lightrec_map[] = {
	[PSX_MAP_KERNEL_USER_RAM] = {
		/* Kernel and user memory */
		.pc = 0x00000000,
		.length = 0x200000,
	},
	[PSX_MAP_BIOS] = {
		/* BIOS */
		.pc = 0x1fc00000,
		.length = 0x80000,
	},
	[PSX_MAP_SCRATCH_PAD] = {
		/* Scratch pad */
		.pc = 0x1f800000,
		.length = 0x400,
	},
	[PSX_MAP_PARALLEL_PORT] = {
		/* Parallel port */
		.pc = 0x1f000000,
		.length = 0x10000,
	},
	[PSX_MAP_HW_REGISTERS] = {
		/* Hardware registers */
		.pc = 0x1f801000,
		.length = 0x8000,
		.ops = &hw_regs_ops,
	},
	[PSX_MAP_CACHE_CONTROL] = {
		/* Cache control */
		.pc = 0x5ffe0130,
		.length = 4,
		.ops = &cache_ctrl_ops,
	},

	/* Mirrors of the kernel/user memory */
	[PSX_MAP_MIRROR1] = {
		.pc = 0x00200000,
		.length = 0x200000,
		.mirror_of = &lightrec_map[PSX_MAP_KERNEL_USER_RAM],
	},
	[PSX_MAP_MIRROR2] = {
		.pc = 0x00400000,
		.length = 0x200000,
		.mirror_of = &lightrec_map[PSX_MAP_KERNEL_USER_RAM],
	},
	[PSX_MAP_MIRROR3] = {
		.pc = 0x00600000,
		.length = 0x200000,
		.mirror_of = &lightrec_map[PSX_MAP_KERNEL_USER_RAM],
	},

	/* Mirror of the parallel port. Only used by the PS2/PS3 BIOS */
	[PSX_MAP_PPORT_MIRROR] = {
		.pc = 0x1fa00000,
		.length = 0x10000,
		.mirror_of = &lightrec_map[PSX_MAP_PARALLEL_PORT],
	},

	/* Code buffer */
	[PSX_MAP_CODE_BUFFER] = {
		.length = BUF_SIZE, //sizeof(code_buffer),
	},
};

static void lightrec_enable_ram(struct lightrec_state *state, bool enable)
{
	if (enable)
		memcpy(psxM, cache_buf, sizeof(cache_buf));
	else
		memcpy(cache_buf, psxM, sizeof(cache_buf));
}

static bool lightrec_can_hw_direct(u32 kaddr, bool is_write, u8 size)
{
	if (is_write && size != 32) {
		// force32 so must go through handlers
		if (0x1f801000 <= kaddr && kaddr < 0x1f801024)
			return false;
		if ((kaddr & 0x1fffff80) == 0x1f801080) // dma
			return false;
	}

	switch (size) {
	case 8:
		switch (kaddr) {
		case 0x1f801040:
		case 0x1f801050:
		case 0x1f801800:
		case 0x1f801801:
		case 0x1f801802:
		case 0x1f801803:
			return false;
		default:
			return kaddr < 0x1f801c00 || kaddr >= 0x1f802000;
		}
	case 16:
		switch (kaddr) {
		case 0x1f801040:
		case 0x1f801044:
		case 0x1f801048:
		case 0x1f80104a:
		case 0x1f80104e:
		case 0x1f801050:
		case 0x1f801054:
		case 0x1f80105a:
		case 0x1f80105e:
		case 0x1f801100:
		case 0x1f801104:
		case 0x1f801108:
		case 0x1f801110:
		case 0x1f801114:
		case 0x1f801118:
		case 0x1f801120:
		case 0x1f801124:
		case 0x1f801128:
			return false;
		case 0x1f801070:
		case 0x1f801074:
			return !is_write;
		default:
			return kaddr < 0x1f801c00 || kaddr >= 0x1f802000;
		}
	default:
		switch (kaddr) {
		case 0x1f801040:
		case 0x1f801050:
		case 0x1f801100:
		case 0x1f801104:
		case 0x1f801108:
		case 0x1f801110:
		case 0x1f801114:
		case 0x1f801118:
		case 0x1f801120:
		case 0x1f801124:
		case 0x1f801128:
		case 0x1f801810:
		case 0x1f801814:
		case 0x1f801820:
		case 0x1f801824:
			return false;
		case 0x1f801070:
		case 0x1f801074:
		case 0x1f801088:
		case 0x1f80108c:
		case 0x1f801098:
		case 0x1f80109c:
		case 0x1f8010a8:
		case 0x1f8010ac:
		case 0x1f8010b8:
		case 0x1f8010bc:
		case 0x1f8010c8:
		case 0x1f8010cc:
		case 0x1f8010e8:
		case 0x1f8010ec:
		case 0x1f8010f4:
			return !is_write;
		default:
			return kaddr < 0x1f801c00 || kaddr >= 0x1f802000;
		}
	}
}

extern void DCFlushRange(void *ptr, u32 len);
extern void ICInvalidateRange(void *ptr, u32 len);

static void lightrec_code_inv(void *ptr, uint32_t len)
{
	DCFlushRange(ptr, len);
	ICInvalidateRange(ptr, len);
}

static const struct lightrec_ops lightrec_ops = {
	.cop2_op = cop2_op,
	.enable_ram = lightrec_enable_ram,
	.hw_direct = lightrec_can_hw_direct,
	.code_inv = lightrec_code_inv,
};

static int lightrec_plugin_init(void)
{
#if 0
	lightrec_map[PSX_MAP_KERNEL_USER_RAM].address = psxM;
	lightrec_map[PSX_MAP_BIOS].address = psxR;
	lightrec_map[PSX_MAP_SCRATCH_PAD].address = psxH;
	lightrec_map[PSX_MAP_HW_REGISTERS].address = psxH + 0x1000;
	lightrec_map[PSX_MAP_PARALLEL_PORT].address = psxP;
	lightrec_map[PSX_MAP_CODE_BUFFER].address = code_buffer;
	/*
	lightrec_map[PSX_MAP_MIRROR1].address = psxM + 0x200000;
	lightrec_map[PSX_MAP_MIRROR2].address = psxM + 0x400000;
	lightrec_map[PSX_MAP_MIRROR3].address = psxM + 0x600000;
	*/
#else
	lightrec_map[PSX_MAP_KERNEL_USER_RAM].address = (void *)0x0;
	lightrec_map[PSX_MAP_MIRROR1].address = (void *)0x200000;
	lightrec_map[PSX_MAP_MIRROR2].address = (void *)0x400000;
	lightrec_map[PSX_MAP_MIRROR3].address = (void *)0x600000;

	lightrec_map[PSX_MAP_BIOS].address = (void *)0x1fc00000;
	lightrec_map[PSX_MAP_SCRATCH_PAD].address = (void *)0x1f800000;
	lightrec_map[PSX_MAP_HW_REGISTERS].address = (void *)0x1f801000;
	lightrec_map[PSX_MAP_PARALLEL_PORT].address = psxP;
	lightrec_map[PSX_MAP_CODE_BUFFER].address = code_buffer; // RECMEM2_LO;
#endif

	{	/* the background compiler (deps/lightrec/lightrec.c jitq), read at init */
		extern unsigned int lightrec_jitq_delay, lightrec_jitq_queue_at,
			lightrec_jitq_test_sleep_us, lightrec_jitq_max_pending, lightrec_jitq_pick,
			lightrec_jitq_defer;
		extern unsigned int lightning_opts;
		lightning_opts = (unsigned int)jitLightning;
		lightrec_jitq_max_pending = jitPending * 64;
		lightrec_jitq_pick = jitPick;
		lightrec_jitq_defer = jitFull;
		lightrec_jitq_delay = jitDelay;
		lightrec_jitq_queue_at = jitQueueAt;
		lightrec_jitq_test_sleep_us = jitThreadTest * 1000;
	}
	lr_pool_init();
	jit_set_memory_functions(lightning_alloc, lightning_realloc, lightrec_host_free);
	lightrec_state = lightrec_init(name,
			lightrec_map, ARRAY_SIZE(lightrec_map),
			&lightrec_ops);
	/* No caller checks the result, and a NULL state does not fault on the Wii: address 0
	 * is the PS1's RAM (src/wii/vm/vm.c), so Lightrec read its fields from guest memory
	 * and stopped later as "fault 6 ... (block 00000000)", a map count of 0. */
	if (!lightrec_state)
		ws_fatal(WS_CRASH_CPU_INIT, "Lightrec: no memory for its state");

	lightrec_set_unsafe_opt_flags(lightrec_state, Config.hacks.lightrec_hacks);

	signal(SIGPIPE, exit);

	return 0;
}

static void lightrec_plugin_sync_regs_to_pcsx(bool need_cp2);
static void lightrec_plugin_sync_regs_from_pcsx(bool need_cp2);

static void schedule_timeslice(void)
{
	u32 i, c = psxRegs.cycle;
	u32 irqs = psxRegs.interrupt;
	s32 min, dif;

	min = PSXCLK;
	for (i = 0; irqs != 0; i++, irqs >>= 1) {
		if (!(irqs & 1))
			continue;
		dif = event_cycles[i] - c;
		if (0 < dif && dif < min)
			min = dif;
	}
	next_interupt = c + min;
}

static void irqNoOp() {
}

typedef void (irq_func)();

/* perf_prof.h sizes its per-event histogram without including r3000a.h, so
 * verify the two agree here, where both are visible. */
_Static_assert(PSXINT_COUNT <= PERF_IRQ_SLOTS,
	"PERF_IRQ_SLOTS too small for PSXINT_COUNT");

static irq_func * const irq_funcs[] = {
	[PSXINT_SIO]	= sioInterrupt,
	[PSXINT_CDR]	= cdrInterrupt,
	[PSXINT_CDREAD]	= cdrPlayReadInterrupt,
	[PSXINT_GPUDMA]	= gpuInterrupt,
	[PSXINT_MDECOUTDMA] = mdec1Interrupt,
	[PSXINT_SPUDMA]	= spuInterrupt,
	[PSXINT_MDECINDMA] = mdec0Interrupt,
	[PSXINT_GPUOTCDMA] = gpuotcInterrupt,
	[PSXINT_CDRDMA] = cdrDmaInterrupt,
	[PSXINT_NEWDRC_CHECK] = irqNoOp,
	[PSXINT_CDRLID] = cdrLidSeekInterrupt,
	[PSXINT_SPU_UPDATE] = spuUpdate,
	[PSXINT_SPU_IRQ] = spuDelayedIrq,
	[PSXINT_RCNT] = psxRcntUpdate,
	[PSXINT_LIGHTGUN] = lightgunInterrupt,
};

/* The interrupt controller half of irq_test: the Cause bit that follows I_STAT & I_MASK,
 * and the exception that bit causes. It reads two hardware registers, which any store from
 * recompiled code can change, so it has to be looked at on every pass -- unlike the event
 * list, which cannot change its answer until the cycle count moves far enough. */
static void irq_test_line(psxCP0Regs *cp0)
{
	cp0->n.Cause &= ~0x400;
	if (psxHu32(0x1070) & psxHu32(0x1074))
		cp0->n.Cause |= 0x400;
	if (((cp0->n.Cause | 1) & cp0->n.SR & 0x401) == 0x401) {
		PERF_TIME(irq_line_ticks, psxException(0, 0, cp0));
		//pending_exception = 1;
	}
}

/* local dupe of psxBranchTest, using event_cycles */
void irq_test(psxCP0Regs *cp0)
{
	u32 cycle = psxRegs.cycle;
	u32 irq, irq_bits;

	for (irq = 0, irq_bits = psxRegs.interrupt; irq_bits != 0; irq++, irq_bits >>= 1) {
		if (!(irq_bits & 1))
			continue;
		if ((s32)(cycle - event_cycles[irq]) >= 0) {
			// note: irq_funcs() also modify psxRegs.interrupt
			psxRegs.interrupt &= ~(1u << irq);
			PERF_INC(irq_fires[irq]);
			PERF_TIME(irq_ticks[irq], irq_funcs[irq]());
		}
	}

	irq_test_line(cp0);
}

void gen_interupt(psxCP0Regs *cp0)
{
	//printf("%08x, %u->%u (%d)\r\n", psxRegs.pc, psxRegs.cycle,
	//	next_interupt, next_interupt - psxRegs.cycle);

	/* Both of these walk every pending event, and neither can reach a different answer
	 * until the cycle count gets to the soonest one. set_event() pulls next_interupt
	 * back whenever something sooner is scheduled, so it is exactly that cycle and the
	 * test below is not an approximation.
	 *
	 * It is here for the HLE exception handlers. They step one basic block at a time
	 * through ExecuteBlock -- 35 blocks per interrupt, 2,393,115 of them in a 1800-frame
	 * Spyro run -- and each block was paying for both walks. */
	if ((s32)(psxRegs.cycle - next_interupt) >= 0) {
		irq_test(cp0);
		schedule_timeslice();
	}
	else
		irq_test_line(cp0);
}

static void lightrec_plugin_execute_internal(bool block_only)
{
	struct lightrec_registers *regs;
	u32 flags, cycles_pcsx;
	unsigned long long t_start = perf_now_ticks(), t_sched, t_jit, t_end;

	/* HLE softCall()/softCallInException() re-enter this function through
	 * ExecuteBlock while an outer slice is still open. That inner time is
	 * already inside the outer slice's t_end - t_start, so only the
	 * outermost level may accumulate or every nested slice counts twice. */
	static int depth;
#ifdef PERF_PROF
	unsigned long long limit0 = g_perf.limit_ticks;   /* the frame limiter's wait inside this slice */
#endif
	depth++;

	regs = lightrec_get_registers(lightrec_state);
	gen_interupt((psxCP0Regs *)regs->cp0);
	t_sched = perf_now_ticks();
	cycles_pcsx = next_interupt - psxRegs.cycle;
	assert((s32)cycles_pcsx > 0);

	/* Record the budget the scheduler actually chose, before block_stepping
	 * overrides it below -- that override is an early-boot special case, not
	 * what governs steady-state slice length. */
	PERF_ADD(slice_cycles, cycles_pcsx);
	if (cycles_pcsx < SLICE_TINY_CYCLES)
		PERF_INC(slice_tiny);

	// step during early boot so that 0x80030000 fastboot hack works
	block_stepping = block_only;
	if (block_only)
		cycles_pcsx = 0;

	u32 cycles_lightrec = cycles_pcsx * 1024;
#ifdef PERF_PROF
	{	/* "ramwatch LO HI": every guest store into the window, with its PC (perf.log "rw:");
		 * only Lightrec's interpreter sends every store through lightrec_rw */
		extern unsigned autoinput_ramwatch_lo, autoinput_ramwatch_hi;
		extern u32 lightrec_store_watch_lo, lightrec_store_watch_hi;
		extern void (*lightrec_store_watch_cb)(u32 addr, u32 data, u32 pc);
		void perf_store_watch(u32 addr, u32 data, u32 pc);
		if (autoinput_ramwatch_hi > autoinput_ramwatch_lo && !lightrec_store_watch_cb) {
			/* the recompiler then sends every store through lightrec_rw (optimizer.c
			 * and lightrec_rw tag them as I/O): slow, but it keeps the JIT's timing */
			lightrec_store_watch_lo = autoinput_ramwatch_lo;
			lightrec_store_watch_hi = autoinput_ramwatch_hi;
			lightrec_store_watch_cb = perf_store_watch;
			lightrec_invalidate_all(lightrec_state);   /* recompile what was tagged before */
		}
	}
#endif
	if (unlikely(use_lightrec_interpreter)) {
			PERF_INC(jit_interp_fallbacks);
			psxRegs.pc = lightrec_run_interpreter(lightrec_state,
						      psxRegs.pc,
						      cycles_lightrec);
	} else {
		psxRegs.pc = lightrec_execute(lightrec_state,
					      psxRegs.pc, cycles_lightrec);
	}
	t_jit = perf_now_ticks();

	lightrec_tansition_to_pcsx(lightrec_state);

		flags = lightrec_exit_flags(lightrec_state);

	if (flags == LIGHTREC_EXIT_NORMAL)
		PERF_INC(exit_normal);
	if (flags & LIGHTREC_EXIT_CHECK_INTERRUPT)
		PERF_INC(exit_check_irq);

	if (flags & LIGHTREC_EXIT_SEGFAULT) {
		#ifdef SHOW_DEBUG
		fprintf(stderr, "Exiting at cycle 0x%08x\n",
				psxRegs.cycle);
		#endif // SHOW_DEBUG
		/* deps/lightrec: site 1 load/store to no memory, 2 rw_generic without a block,
		 * 3 block not compilable, 4 load-delay block, 5 pc outside its block */
		extern u32 lightrec_segv_addr, lightrec_segv_block, lightrec_segv_site;
		char why[96];
		snprintf(why, sizeof(why), "Lightrec: fault %u at %08x (block %08x)",
			 (unsigned)lightrec_segv_site, (unsigned)lightrec_segv_addr,
			 (unsigned)lightrec_segv_block);
		{	/* the guest's registers at the fault, for reading it against a disassembly */
			const u32 *g = lightrec_get_registers(lightrec_state)->gpr;
			int r;
			for (r = 0; r < 32; r += 8)
				SysPrintf("segv r%02d: %08x %08x %08x %08x %08x %08x %08x %08x\n", r,
					g[r], g[r + 1], g[r + 2], g[r + 3], g[r + 4], g[r + 5], g[r + 6], g[r + 7]);
		}
		ws_fatal(WS_CRASH_GUEST_SEGFAULT, why);   /* was exit(1) */
	}

	if (flags & LIGHTREC_EXIT_SYSCALL) {
		PERF_INC(jit_exceptions);
		psxException(R3000E_Syscall << 2, 0, (psxCP0Regs *)regs->cp0);
	}
	if (flags & LIGHTREC_EXIT_BREAK) {
		PERF_INC(jit_exceptions);
		psxException(R3000E_Bp << 2, 0, (psxCP0Regs *)regs->cp0);
	}
	else if (flags & LIGHTREC_EXIT_UNKNOWN_OP) {
		u32 op = intFakeFetch(psxRegs.pc);
		u32 hlec = op & 0x03ffffff;
		if ((op >> 26) == 0x3b && hlec < ARRAY_SIZE(psxHLEt) && Config.HLE) {
			PERF_INC(jit_hle);
#if PERF_PROF_BIOS
			{
				unsigned long long t0 = perf_now_us();
#endif
			lightrec_plugin_sync_regs_to_pcsx(0);
			psxHLEt[hlec]();
			lightrec_plugin_sync_regs_from_pcsx(0);
#if PERF_PROF_BIOS
				/* Only at the outermost level. An HLE exception handler
				 * steps its blocks back through this function, and one of
				 * those blocks can be another HLE call, whose time is
				 * already inside the outer one's -- counting both put the
				 * BIOS total above the post-slice time that contains it. */
				unsigned long long dt = depth == 1 ? perf_now_us() - t0 : 0;
				PERF_ADD(bios_us, dt);
				/* 1,2,3 are hleA0/B0/C0 and 24,25,26 their trap forms; everything
				 * else on this table is an exception or boot hook.
				 * The soft-call trap (hleop_softcall_end) is neither: it is
				 * where a handler returns to, and it costs nothing. */
				if (!(hlec == 1 || hlec == 2 || hlec == 3 ||
				      hlec == 24 || hlec == 25 || hlec == 26 ||
				      hlec == hleop_softcall_end)) {
					PERF_ADD(bios_exc_us, dt);
					PERF_INC(bios_exc_calls);
				}
			}
#endif
		}
		else {
			PERF_INC(jit_exceptions);
			psxException(R3000E_RI << 2, 0, (psxCP0Regs *)regs->cp0);
		}
	}

	if ((regs->cp0[13] & regs->cp0[12] & 0x300) && (regs->cp0[12] & 0x1)) {
		/* Handle software interrupts */
		regs->cp0[13] &= ~0x7c;
		psxException(regs->cp0[13], 0, (psxCP0Regs *)regs->cp0);
	}

	PERF_INC(jit_slices);
	t_end = perf_now_ticks();
	if (--depth == 0) {
		PERF_ADD(slice_sched_ticks, t_sched - t_start);
		PERF_ADD(slice_jit_ticks,   t_jit   - t_sched);
		PERF_ADD(slice_post_ticks,  t_end   - t_jit);
		PERF_ADD(cpu_ticks,         t_end   - t_start);
		PERF_MAX(slice_max_ticks, (uint32_t)(t_end - t_start));
	} else {
		PERF_INC(jit_nested);
		PERF_ADD(slice_nested_sched_ticks, t_sched - t_start);
		PERF_ADD(slice_nested_jit_ticks,   t_jit   - t_sched);
#ifdef PERF_PROF
		/* a vblank inside an HLE handler's run spins the frame limiter there: that wait
		 * is in the nested scheduler time above, and is not the handler's cost */
		g_perf.slice_nested_limit_ticks += g_perf.limit_ticks - limit0;
#endif
	}
}

static void lightrec_plugin_execute(void)
{
	extern int stop;

	lightrec_set_unsafe_opt_flags(lightrec_state, Config.hacks.lightrec_hacks);

	while (!stop)
		lightrec_plugin_execute_internal(false);
}

static void lightrec_plugin_execute_block(enum blockExecCaller caller)
{
	/* EXEC_CALLER_HLE_RUN: an HLE soft call known to return to its ROM trap
	 * (psxbios.c, SOFTCALL_END). Run it with a normal budget; the recompiler exits
	 * on the trap by itself. Everything else is one block. */
	lightrec_plugin_execute_internal(caller != EXEC_CALLER_HLE_RUN);
}

static void lightrec_plugin_clear(u32 addr, u32 size)
{
	if ((addr == 0 && size == UINT32_MAX)
	    || (Config.hacks.lightrec_hacks & LIGHTREC_OPT_INV_DMA_ONLY)) {
		PERF_INC(jit_resets_full);
		lightrec_invalidate_all(lightrec_state);
	}
	else {
		PERF_INC(jit_resets_partial);
		/* size * 4: PCSX uses DMA units */
		lightrec_invalidate(lightrec_state, addr, size * 4);
	}
}

static void lightrec_plugin_notify(enum R3000Anote note, void *data)
{
	switch (note)
	{
	case R3000ACPU_NOTIFY_CACHE_ISOLATED:
		// Sent from psxDma3().
		break;
	case R3000ACPU_NOTIFY_CACHE_UNISOLATED:
		/* data != NULL: the HLE BIOS's FlushCache (A(44h)). The real BIOS isolates the cache
		 * there, and lightrec_mtc0 drops every block when SR bit 16 goes back to 0; the HLE
		 * one did nothing, so code a game patched with CPU stores ran stale (ps1-tests
		 * gte/test-all writes each GTE command into its code: test 52 ran test 51's). */
		if (data)
			lightrec_plugin_clear(0, UINT32_MAX);
		break;
	case R3000ACPU_NOTIFY_BEFORE_SAVE:
		/* non-null 'data' means this is HLE related sync */
		lightrec_plugin_sync_regs_to_pcsx(data == NULL);
		break;
	case R3000ACPU_NOTIFY_AFTER_LOAD:
		lightrec_plugin_sync_regs_from_pcsx(data == NULL);
		if (data == NULL)
			lightrec_invalidate_all(lightrec_state);
		break;
	}
}

static void lightrec_plugin_apply_config()
{
	static u32 cycles_per_op_old;
	u32 cycle_mult = psxCycleMult();
	u32 cycles_per_op = cycle_mult * 1024 / 100;
	assert(cycles_per_op);

	if (cycles_per_op_old && cycles_per_op_old != cycles_per_op) {
		SysPrintf("lightrec: reinit block cache for cycles_per_op %.2f\n",
			cycles_per_op / 1024.f);
	}
	cycles_per_op_old = cycles_per_op;
	lightrec_set_cycles_per_opcode(lightrec_state, cycles_per_op);
	lightrec_set_stall_cycles(lightrec_state, cpuTiming == CPU_TIMING_ACCURATE);
}

static void lightrec_plugin_shutdown(void)
{
	lightrec_destroy(lightrec_state);
}

static void lightrec_plugin_reset(void)
{
	struct lightrec_registers *regs;

	regs = lightrec_get_registers(lightrec_state);

	/* Invalidate all blocks */
	lightrec_invalidate_all(lightrec_state);

	/* Reset registers */
	memset(regs, 0, sizeof(*regs));

	regs->cp0[12] = 0x10900000; // COP0 enabled | BEV = 1 | TS = 1
	regs->cp0[15] = 0x00000002; // PRevID = Revision ID, same as R3000A

	lightrec_set_unsafe_opt_flags(lightrec_state, Config.hacks.lightrec_hacks);
}

static void lightrec_plugin_sync_regs_from_pcsx(bool need_cp2)
{
	struct lightrec_registers *regs;

	regs = lightrec_get_registers(lightrec_state);
	memcpy(regs->gpr, &psxRegs.GPR, sizeof(regs->gpr));
	memcpy(regs->cp0, &psxRegs.CP0, sizeof(regs->cp0));
	if (need_cp2)
		memcpy(regs->cp2d, &psxRegs.CP2, sizeof(regs->cp2d) + sizeof(regs->cp2c));
}

static void lightrec_plugin_sync_regs_to_pcsx(bool need_cp2)
{
	struct lightrec_registers *regs;

	regs = lightrec_get_registers(lightrec_state);
	memcpy(&psxRegs.GPR, regs->gpr, sizeof(regs->gpr));
	memcpy(&psxRegs.CP0, regs->cp0, sizeof(regs->cp0));
	if (need_cp2)
		memcpy(&psxRegs.CP2, regs->cp2d, sizeof(regs->cp2d) + sizeof(regs->cp2c));
}

R3000Acpu psxLightrec =
{
	lightrec_plugin_init,
	lightrec_plugin_reset,
	lightrec_plugin_execute,
	lightrec_plugin_execute_block,
	lightrec_plugin_clear,
	lightrec_plugin_notify,
	lightrec_plugin_apply_config,
	lightrec_plugin_shutdown,
};

/* Implement the sysconf() symbol which is needed by GNU Lightning */
long sysconf(int name)
{
	switch (name) {
	case _SC_PAGE_SIZE:
		return 4096;
	default:
		return -EINVAL;
	}
}

mode_t umask(mode_t mask)
{
	return mask;
}
