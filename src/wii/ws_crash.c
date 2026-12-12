/* ws_crash.c - what WiiStation adds to the HBC agent's crash reports (deps/hbc_agent, 1.9).
 *
 * The agent records an exception, an hbc_agent_fatal() and a hang (hbc_agent_alive() not
 * called for hang_s seconds) in its crash block, keeps the app's last output, and HBC reports
 * both after the reload (`hbc.py crash`, `hbc.py lastlog`). WiiStation adds two things:
 *   - ws_fatal(): its own stops that are no exception (a guest segfault, which Lightrec turned
 *     into exit(1); no sound driver, which was abort()), with the lab's results sent first;
 *   - the crash screens the agent cannot see: libogc's vector code sends an exception taken
 *     with MSR[RI] clear straight to default_exceptionhandler, past the agent's table hook
 *     (the hprof runs of 2026-10-01). The build wraps c_default_exceptionhandler
 *     (-Wl,--wrap in Makefile_Wii*), which every crash screen goes through.
 * `hbc.py crash --elf WiiSXRX_*.elf` resolves the addresses.
 */
#include <gccore.h>
#include <ogc/machine/processor.h>   /* mfspr */
#include <ogc/lwp_watchdog.h>        /* gettime, diff_ticks: uptime_ms */
#include <string.h>
#include <stdio.h>
#include "ogc_compat.h"              /* WS_LIBOGC3 */
#define HBC_AGENT_LAYOUT_ONLY
#include "../../deps/hbc_agent/sdk/hbc_agent/hbc_agent.h"
#include "ws_crash.h"
#include "perf_prof.h"
#if WS_LIBOGC3
#include <tuxedo/ppc/exception.h>    /* PPCExcptCurPanicFn, PPCContext */
#endif

extern int lab_active(void);       /* lab_net.c */
extern void lab_report(void);
void hbc_agent_fatal(u32 code, const char *fmt, ...) __attribute__((noreturn));   /* hbc_agent.h */

/* len bytes at a lie in cached MEM1 or MEM2 (the agent's agent_ram rule). */
static int ram(u32 a, u32 len)
{
	return (a >= 0x80000000 && a < 0x81800000 && len <= 0x81800000 - a) ||
	       (a >= 0x90000000 && a < 0x94000000 && len <= 0x94000000 - a);
}

/* When WiiStation started, for the block's uptime_ms. The agent counts from hbc_agent_init(),
 * whose start time it keeps to itself; this constructor runs a little earlier, before main(). */
static u64 ws_start_ticks;

__attribute__((constructor))
static void ws_crash_clock_start(void)
{
	ws_start_ticks = gettime();
}

/* Fill the crash block the way the agent's agent_record_kind() does for an exception (kind
 * HBC_CRASH_EXCEPTION, code 0), unless the agent already recorded this one (same pc). Both
 * library branches below only unpack their context and call this. Runs inside the exception:
 * integer code only. */
static void ws_record(u32 exid, u32 pc, u32 msr, u32 lr, u32 cr, u32 ctr, u32 sp,
		     const char *reason)
{
	hbc_crash_block *b = (hbc_crash_block *)HBC_CRASH_ADDR;
	u32 i;

	if (b->magic == HBC_CRASH_MAGIC && b->check == hbc_crash_check(b) && b->pc == pc)
		return;
	memset(b, 0, sizeof *b);
	b->magic = HBC_CRASH_MAGIC;
	b->version = HBC_CRASH_VERSION;
	b->kind = HBC_CRASH_EXCEPTION;
	b->code = 0;   /* the agent's exception records carry no code either */
	b->exception = exid;
	b->pc = pc;
	b->msr = msr;
	b->lr = lr;
	b->cr = cr;
	b->ctr = ctr;
	b->dar = mfspr(19);
	b->dsisr = mfspr(18);
	b->sp = sp;
	b->uptime_ms = ws_start_ticks ? (u32)ticks_to_millisecs(diff_ticks(ws_start_ticks, gettime())) : 0;
	/* Return addresses up the stack chain, as the agent walks it, with one addition: libogc's
	 * exception stub links its frame with a physical back chain (exception_handler.S,
	 * `clrlwi r4,sp,2; stwu r4,...`), so a crash inside a handler (the MSR[RI] clear path)
	 * would stop the agent's walk there. OR-ing 0x80000000 maps a physical MEM1/MEM2 address
	 * to its cached view and leaves a cached one unchanged. The read at next + 4 is checked. */
	for (i = 0; i < HBC_CRASH_FRAMES && !(sp & 3) && ram(sp, 4); i++) {
		u32 next = *(u32 *)sp;
		if (!next || (next & 3))
			break;
		next |= 0x80000000;
		if (!ram(next, 8) || next <= sp)
			break;
		b->frames[i] = *(u32 *)(next + 4);
		sp = next;
	}
	strcpy(b->app, "WiiStation");
	strncpy(b->reason, reason, sizeof b->reason - 1);
	b->check = hbc_crash_check(b);
	DCFlushRange(b, sizeof *b);
}

#if WS_LIBOGC3
/* libogc v3 (tuxedo). Every exception reaches PPCExcptCurPanicFn(exid, ctx), including one
 * taken with MSR[RI] clear (PPCExcptDefaultHandler's nested path calls it too), so the
 * libogc2 wrap of c_default_exceptionhandler has no counterpart to wrap. This hook records
 * the crash block the same way and chains to the previous hook. The HBC agent's hook, when
 * hbc_agent_init() has installed it, runs first and chains here, so this record is already
 * there and is left alone. The libogc2 "MSR[RI] clear" reason has no v3 counterpart: the
 * reason here says only that no agent hook was in front. exid is tuxedo's PPC_EXCPT_* number
 * (the vector / 0x100), which is what the crash block holds. */
static PPCExcptPanicFn ws_prev_panic;

static void ws_crash_panic(unsigned exid, PPCContext *ctx)
{
	ws_record(exid, ctx->pc, ctx->msr, ctx->lr, ctx->cr, ctx->ctr, ctx->gpr[1],
		  "no HBC agent hook in front (ws_crash)");
	if (ws_prev_panic)
		ws_prev_panic(exid, ctx);
}

/* Installed before main() by a constructor, like the libogc2 link-time wrap, so an exception
 * before hbc_agent_init() is recorded too. Chaining works whichever hook is installed first. */
__attribute__((constructor))
static void ws_crash_hook_install(void)
{
	ws_prev_panic = PPCExcptCurPanicFn;
	PPCExcptCurPanicFn = ws_crash_panic;
}
#else
void __real_c_default_exceptionhandler(frame_context *ctx);

/* Record the exception the way the agent would, unless the agent already recorded this one. */
void __wrap_c_default_exceptionhandler(frame_context *ctx)
{
	static const u8 vector[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 0x0c, 0x0d, 0x0f, 0x13, 0x14, 0x17 };
	u32 n = ctx->EXCPT_Number;

	ws_record(n < sizeof vector ? vector[n] : n, ctx->SRR0, ctx->SRR1, ctx->LR, ctx->CR, ctx->CTR,
		  ctx->GPR[1], "past the agent's hook (MSR[RI] clear?)");
	__real_c_default_exceptionhandler(ctx);
}
#endif

void ws_fatal(u32 code, const char *reason)
{
	perf_fatal_log(code, reason);   /* a Dolphin run has no HBC to show the report */
	if (lab_active())
		lab_report();   /* the results so far; wii_lab's job then asks HBC for the report */
	hbc_agent_fatal(code, "%s", reason);
}
