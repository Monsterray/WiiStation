/***************************************************************************
 *   Copyright (C) 2010 by Blade_Arma                                      *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   51 Franklin Street, Fifth Floor, Boston, MA 02111-1307 USA.           *
 ***************************************************************************/

/*
 * Internal PSX counters.
 */

#include "psxcounters.h"
#include "cdrom.h"
#include "gpu.h"
#include "../wii/DEBUG.h"
#include "../wii/wiiSXconfig.h"
#include "../features/achievements/achievements.h"
#include "../features/cheats/cheats_wii.h"
#include "psxcommon.h"
#include "../wii/perf_prof.h"
#include "../wii/ws_crash.h"

/* Scripted save states (src/wii/statetool.cpp): stops the CPU when one is due. */
void statetool_vblank(void);
void screenshot_vblank(void);   /* src/wii/screenshot.c */
void ach_shot_tick(void);       /* src/features/achievements/ach_shot.c: a slice of an unlock picture */

/******************************************************************************/

enum
{
    RcSyncModeEnable  = 0x0001, // 0
    Rc01BlankPause    = 0 << 1, // 1,2
    Rc01UnblankReset  = 1 << 1, // 1,2
    Rc01UnblankReset2 = 2 << 1, // 1,2
    Rc2Stop           = 0 << 1, // 1,2
    Rc2Stop2          = 3 << 1, // 1,2
    RcCountToTarget   = 0x0008, // 3
    RcIrqOnTarget     = 0x0010, // 4
    RcIrqOnOverflow   = 0x0020, // 5
    RcIrqRegenerate   = 0x0040, // 6
    RcUnknown7        = 0x0080, // 7    ?
    Rc0PixelClock     = 0x0100, // 8    fake implementation
    Rc1HSyncClock     = 0x0100, // 8
    Rc2Unknown8       = 0x0100, // 8    ?
    Rc0Unknown9       = 0x0200, // 9    ?
    Rc1Unknown9       = 0x0200, // 9    ?
    Rc2OneEighthClock = 0x0200, // 9
    RcUnknown10       = 0x0400, // 10   Interrupt request flag (0 disabled or during int, 1 request)
    RcCountEqTarget   = 0x0800, // 11
    RcOverflow        = 0x1000, // 12
    RcUnknown13       = 0x2000, // 13   ? (always zero)
    RcUnknown14       = 0x4000, // 14   ? (always zero)
    RcUnknown15       = 0x8000, // 15   ? (always zero)
};

#define CounterQuantity           ( 5 )
//static const u32 CounterQuantity  = 4;

static const u32 CountToOverflow  = 0;
static const u32 CountToTarget    = 1;

static const u32 FrameRate[]      = { 60, 50 };
static const u32 FrameCycles[]    = { PSXCLK / 60, PSXCLK / 50 };
static const u32 HSyncLineCycles[]= { 8791293, 8836089 };
static const u32 HSyncTotal[]     = { 263, 314 }; // actually one more on odd lines for PAL
#define VBlankStart 240

#define VERBOSE_LEVEL 0

/******************************************************************************/
//#ifdef DRC_DISABLE
Rcnt rcnts[ CounterQuantity ];
//#endif
u32 hSyncCount = 0;
u32 frame_counter = 0;
extern unsigned chain_stop_vbl;   /* GamecubeMain.cpp: the vblank a chained game ends at */
extern int chain_end_vram_sync(unsigned late);   /* GamecubeMain.cpp: the chain's VRAM dump */
extern int stop;
static u32 hsync_steps = 0;

u32 psxNextCounter = 0, psxNextsCounter = 0;

extern int gInterlaceLine;
int gLightgun;

/******************************************************************************/

#define FPS_FRACTIONAL_PAL  (53203425/314./3406) // ~49.75
#define FPS_FRACTIONAL_NTSC (53693175/263./3413) // ~59.81

/* The FrameRate setting (src/wii/wiiSXconfig.h): Auto keeps 60/50 Hz and the per-game
 * fractional fixes; TV runs the TV's own rate (NTSC 60000/1001 = 59.94 Hz, PAL 50 Hz), which
 * src/plugins/gpu/soft/oldGpuFps.c FrameCap then paces one emulated vblank per Wii video retrace; PS1 runs
 * a PlayStation's rate (the GPU's dot clock over its lines and dots: 59.82 / 49.75 Hz). Read
 * every frame, so a change in the menu applies at the next vblank. */
extern char frameRateMode;
#define FPS_TV_NTSC (60000.0 / 1001.0)
#define FPS_TV_PAL  50.0

static inline
u32 frameCycles(void)
{
    int ff = Config.FractionalFramerate >= 0
        ? Config.FractionalFramerate : Config.hacks.fractional_Framerate;
    if (frameRateMode == 1)   /* FRAMERATE_TV */
        return (u32)(PSXCLK / (Config.PsxType ? FPS_TV_PAL : FPS_TV_NTSC));
    if (frameRateMode == 2)   /* FRAMERATE_PS1 */
        ff = 1;
    if (ff)
    {
        if (Config.PsxType)
            return (u32)(PSXCLK / FPS_FRACTIONAL_PAL);
        else
            return (u32)(PSXCLK / FPS_FRACTIONAL_NTSC);
    }
    return Config.PsxType ? (PSXCLK / 50) : (PSXCLK / 60);
}

// used to inform the frontend about the exact framerate
double psxGetFps()
{
    int ff = Config.FractionalFramerate >= 0
        ? Config.FractionalFramerate : Config.hacks.fractional_Framerate;
    if (frameRateMode == 1)
        return Config.PsxType ? FPS_TV_PAL : FPS_TV_NTSC;
    if (frameRateMode == 2)
        ff = 1;
    if (ff)
        return Config.PsxType ? FPS_FRACTIONAL_PAL : FPS_FRACTIONAL_NTSC;
    else
        return Config.PsxType ? 50.0 : 60.0;
}

// to inform the frontend about the exact famerate
static inline u32 lineCycles(void)
{
	// should be more like above, but our timing is already poor anyway
    if (Config.PsxType)
        return PSXCLK / 50 / HSyncTotal[1];
    else
        return PSXCLK / 60 / HSyncTotal[0];
}

static inline void setIrq( u32 irq )
{
    psxHu32ref(0x1070) |= SWAPu32(irq);
}

//static
//void verboseLog( s32 level, const char *str, ... )
//{
//#ifdef PSXHW_LOG
//    if( level <= VerboseLevel )
//    {
//        va_list va;
//        char buf[ 4096 ];
//
//        va_start( va, str );
//        vsnprintf( buf, sizeof(buf), str, va );
//        va_end( va );
//
//        PSXHW_LOG( "%s", buf );
//    }
//#endif
//}

/******************************************************************************/

static inline
void _psxRcntWcount( u32 index, u32 value )
{
    value &= 0xffff;

    rcnts[index].cycleStart  = psxRegs.cycle;
    rcnts[index].cycleStart -= value * rcnts[index].rate;

    // TODO: <=.
    if( value < rcnts[index].target )
    {
        rcnts[index].cycle = rcnts[index].target * rcnts[index].rate;
        rcnts[index].counterState = CountToTarget;
    }
    else
    {
        rcnts[index].cycle = 0x10000 * rcnts[index].rate;
        rcnts[index].counterState = CountToOverflow;
    }
}

static inline
u32 _psxRcntRcount( u32 index )
{
    u32 count;

    count  = psxRegs.cycle;
    count -= rcnts[index].cycleStart;
    if (rcnts[index].rate > 1)
    {
        count /= rcnts[index].rate;
    }
    //if( count > 0x10000 )
    //{
        //verboseLog( 1, "[RCNT %i] rcount > 0xffff: %x\n", index, count );
    //}
    count &= 0xffff;

    return count;
}

static
void _psxRcntWmode( u32 index, u32 value )
{
    rcnts[index].mode = value;

    switch( index )
    {
        case 0:
            if( value & Rc0PixelClock )
            {
                rcnts[index].rate = 5;
            }
            else
            {
                rcnts[index].rate = 1;
            }
        break;
        case 1:
            if( value & Rc1HSyncClock )
            {
                rcnts[index].rate = lineCycles();
            }
            else
            {
                rcnts[index].rate = 1;
            }
        break;
        case 2:
            if( value & Rc2OneEighthClock )
            {
                rcnts[index].rate = 8;
            }
            else
            {
                rcnts[index].rate = 1;
            }

            // TODO: wcount must work.
            if( (value & 7) == (RcSyncModeEnable | Rc2Stop) ||
                (value & 7) == (RcSyncModeEnable | Rc2Stop2) )
            {
                rcnts[index].rate = 0xffffffff;
            }
        break;
    }
}

/******************************************************************************/

static
void psxRcntSet()
{
    s32 countToUpdate;
    u32 i;

    psxNextsCounter = psxRegs.cycle;
    psxNextCounter  = 0x7fffffff;

    for( i = 0; i < CounterQuantity; ++i )
    {
        countToUpdate = rcnts[i].cycle - (psxNextsCounter - rcnts[i].cycleStart);

        if( countToUpdate < 0 )
        {
            psxNextCounter = 0;
            break;
        }

        if( countToUpdate < (s32)psxNextCounter )
        {
            psxNextCounter = countToUpdate;
        }
    }

    set_event(PSXINT_RCNT, psxNextCounter);
}

/******************************************************************************/

static
void psxRcntReset( u32 index )
{
    u32 rcycles;

    PERF_INC(rcnt_fire[index]);
    rcnts[index].mode |= RcUnknown10;

    if( rcnts[index].counterState == CountToTarget )
    {
        rcycles = psxRegs.cycle - rcnts[index].cycleStart;
        if( rcnts[index].mode & RcCountToTarget )
        {
            rcycles -= rcnts[index].target * rcnts[index].rate;
            rcnts[index].cycleStart = psxRegs.cycle - rcycles;
        }
        else
        {
            rcnts[index].cycle = 0x10000 * rcnts[index].rate;
            rcnts[index].counterState = CountToOverflow;
        }

        if( rcnts[index].mode & RcIrqOnTarget )
        {
            if( (rcnts[index].mode & RcIrqRegenerate) || (!rcnts[index].irqState) )
            {
                //verboseLog( 3, "[RCNT %i] irq\n", index );
                setIrq( rcnts[index].irq );
                rcnts[index].irqState = 1;
            }
        }

        rcnts[index].mode |= RcCountEqTarget;

        if( rcycles < 0x10000 * rcnts[index].rate )
            return;
    }

    if( rcnts[index].counterState == CountToOverflow )
    {
        rcycles = psxRegs.cycle - rcnts[index].cycleStart;
        rcycles -= 0x10000 * rcnts[index].rate;

        rcnts[index].cycleStart = psxRegs.cycle - rcycles;

        if( rcycles < rcnts[index].target * rcnts[index].rate )
        {
            rcnts[index].cycle = rcnts[index].target * rcnts[index].rate;
            rcnts[index].counterState = CountToTarget;
        }

        if( rcnts[index].mode & RcIrqOnOverflow )
        {
            if( (rcnts[index].mode & RcIrqRegenerate) || (!rcnts[index].irqState) )
            {
                //verboseLog( 3, "[RCNT %i] irq\n", index );
                setIrq( rcnts[index].irq );
                rcnts[index].irqState = 1;
            }
        }

        rcnts[index].mode |= RcOverflow;
    }
}

static void scheduleRcntBase(void)
{
    // Schedule next call, in hsyncs
    if (hSyncCount < VBlankStart)
        hsync_steps = VBlankStart - hSyncCount;
    else
        hsync_steps = HSyncTotal[Config.PsxType] - hSyncCount;

    if (hSyncCount + hsync_steps == HSyncTotal[Config.PsxType])
    {
        //rcnts[3].cycle = Config.PsxType ? PSXCLK / 50 : PSXCLK / 60;
		rcnts[3].cycle = frameCycles();
    }
    else
    {
        // clk / 50 / 314 ~= 2157.25
        // clk / 60 / 263 ~= 2146.31
        //u32 mult = Config.PsxType ? 8836089 : 8791293;
        rcnts[3].cycle = (hsync_steps * HSyncLineCycles[Config.PsxType] >> 12);
    }
}

void psxRcntUpdate()
{
    u32 cycle, cycles_passed;

    cycle = psxRegs.cycle;

#if PERF_PROF_GPUSPLIT
    unsigned long long rcu_t0_ = perf_now_ticks();
    u32 rcu_loop_fires_ = 0;
#endif

    // rcnt 0.
    cycles_passed = cycle - rcnts[0].cycleStart;
    while( cycles_passed >= rcnts[0].cycle )
    {
#if PERF_PROF_GPUSPLIT
        rcu_loop_fires_++;
#endif
        if (((rcnts[0].mode & 7) == (RcSyncModeEnable | Rc01UnblankReset) ||
             (rcnts[0].mode & 7) == (RcSyncModeEnable | Rc01UnblankReset2))
            && cycles_passed > lineCycles())
        {
            u32 q = cycles_passed / (lineCycles() + 1u);
            rcnts[0].cycleStart += q * lineCycles();
            break;
        }
        else
            psxRcntReset( 0 );

        cycles_passed = cycle - rcnts[0].cycleStart;
    }

    // rcnt 1.
    while( cycle - rcnts[1].cycleStart >= rcnts[1].cycle )
    {
#if PERF_PROF_GPUSPLIT
        rcu_loop_fires_++;
#endif
        psxRcntReset( 1 );
    }

    // rcnt 2.
    while( cycle - rcnts[2].cycleStart >= rcnts[2].cycle )
    {
#if PERF_PROF_GPUSPLIT
        rcu_loop_fires_++;
#endif
        psxRcntReset( 2 );
    }

#if PERF_PROF_GPUSPLIT
    PERF_ADD(rcu_loop_ticks, perf_now_ticks() - rcu_t0_);
    g_perf.rcu_loop_fires += rcu_loop_fires_;
#endif

    // rcnt base.
    if( cycle - rcnts[3].cycleStart >= rcnts[3].cycle )
    {
#if PERF_PROF_GPUSPLIT
        unsigned long long rcu_b0_ = perf_now_ticks();
        g_perf.rcu_base_fires++;
#endif
        hSyncCount += hsync_steps;

        // VSync irq.
        if( hSyncCount == VBlankStart )
        {
            PERF_INC(vblanks);
#ifdef PERF_PROF
            g_perf.psx_pal = Config.PsxType;
#endif
#if PERF_PROF_GPUSPLIT
            rcu_t0_ = perf_now_ticks();
#endif
            perf_vblank_tick();
            HW_GPU_STATUS &= SWAP32(~PSXGPU_LCF);
            gInterlaceLine = !((frame_counter+1) & 0x1);
            //GPU_vBlank( 1, 0 );
            setIrq( 0x01 );
#if PERF_PROF_GPUSPLIT
            PERF_ADD(rcu_vbpre_ticks, perf_now_ticks() - rcu_t0_);
            rcu_t0_ = perf_now_ticks();
#endif

            gpuPtr->updateLace();
#if PERF_PROF_GPUSPLIT
            rcu_t0_ = perf_now_ticks();
#endif
            SysUpdate();
#if PERF_PROF_GPUSPLIT
            PERF_ADD(rcu_vbsys_ticks, perf_now_ticks() - rcu_t0_);
#endif

            if (lightGun == LIGHTGUN_JUST){
                psxRegs.interrupt |= (1 << PSXINT_LIGHTGUN);
                set_event(PSXINT_LIGHTGUN, (Config.PsxType ? 2157: 2146)*12);
                gLightgun = 5;
            }

//            if( SPU_async )
//            {
//                SPU_async( cycle, 1 , Config.PsxType);
//            }
#if PERF_PROF_GPUSPLIT
            PERF_ADD(rcu_vblank_ticks, perf_now_ticks() - rcu_b0_);
            rcu_b0_ = perf_now_ticks();
#endif
        }

        // Update lace.
        else if( hSyncCount >= HSyncTotal[Config.PsxType] )
        {
            u32 status, field = 0;
            rcnts[3].cycleStart += frameCycles();
            hSyncCount = 0;
            frame_counter++;
            achievements_frame(); /* every emulated frame, including skipped displays */
            CHEATS_VBLANK();      /* the cheats that are on (EndFrame); one branch when none is */
            {
                extern unsigned char pad_unplug[2];   /* src/wii/PlugPAD.c set_port_type() */
                if (pad_unplug[0]) pad_unplug[0]--;
                if (pad_unplug[1]) pad_unplug[1]--;
            }
            {
                extern void pad_vblank(void);   /* src/wii/PadSSSPSX.c: rumble duty cycle, Wii Remote LEDs */
                pad_vblank();
            }
            ws_alive();   /* progress, for the HBC agent's hang watchdog (src/wii/ws_crash.h) */
            statetool_vblank();
            cdrDiscWatchVblank();
            screenshot_vblank();
            ach_shot_tick();
            perf_pc_sample(psxRegs.pc);
            /* A chained autoboot's game is over: back to GamecubeMain.cpp for the next. */
            if (chain_stop_vbl && frame_counter >= chain_stop_vbl && !stop)
                stop = chain_end_vram_sync(frame_counter - chain_stop_vbl);

            gpuSyncPluginSR();
            status = SWAP32(HW_GPU_STATUS) | PSXGPU_FIELD;
            if ((status & PSXGPU_ILACE_BITS) == PSXGPU_ILACE_BITS) {
                field = frame_counter & 1;
                status |= field << 31;
                status ^= field << 13;
            }
            HW_GPU_STATUS = SWAP32(status);
            //GPU_vBlank(0, field);
            if ((s32)(psxRegs.gpuIdleAfter - psxRegs.cycle) < 0)
                psxRegs.gpuIdleAfter = psxRegs.cycle - 1; // prevent overflow

            if ((rcnts[0].mode & 7) == (RcSyncModeEnable | Rc01UnblankReset) ||
                (rcnts[0].mode & 7) == (RcSyncModeEnable | Rc01UnblankReset2))
            {
                rcnts[0].cycleStart = rcnts[3].cycleStart;
            }

            if ((rcnts[1].mode & 7) == (RcSyncModeEnable | Rc01UnblankReset) ||
                (rcnts[1].mode & 7) == (RcSyncModeEnable | Rc01UnblankReset2))
            {
                rcnts[1].cycleStart = rcnts[3].cycleStart;
            }
            else if (rcnts[1].mode & Rc1HSyncClock)
            {
                // adjust to remove the rounding error
                _psxRcntWcount(1, (psxRegs.cycle - rcnts[1].cycleStart) / rcnts[1].rate);
            }
        }

#if PERF_PROF_GPUSPLIT
        PERF_ADD(rcu_frame_ticks, perf_now_ticks() - rcu_b0_);
        rcu_b0_ = perf_now_ticks();
#endif

        scheduleRcntBase();
#if PERF_PROF_GPUSPLIT
        PERF_ADD(rcu_sched_ticks, perf_now_ticks() - rcu_b0_);
        PERF_ADD(rcu_base_ticks, perf_now_ticks() - rcu_t0_);
#endif
    }

    if ((cycle - rcnts[4].cycleStart) >= rcnts[4].cycle) {
        /* The whole audio mixer runs here, every 46080 cycles (60 samples,
         * ~735 times a second, 12 per NTSC frame), inside the rcnt
         * callback -- i.e. inside a CPU slice. Timed so it can be separated
         * from scheduler cost in the profile. */
        unsigned long long spu_t0 = perf_now_ticks();
        SPU_async(cycle, 1, Config.PsxType);
        PERF_ADD(spu_ticks, perf_now_ticks() - spu_t0);
        PERF_INC(spu_calls);
        psxRcntReset(4);
    }

    /* PERF_TIME resolves to a no-op wrapper when GPUSPLIT is off, so the call
     * is compiled either way. */
    PERF_TIME(rcu_set_ticks, psxRcntSet());

//#ifndef NDEBUG
//    DebugVSync();
//#endif
}

/******************************************************************************/

void psxRcntWcount( u32 index, u32 value )
{
    //verboseLog( 2, "[RCNT %i] wcount: %x\n", index, value );

    _psxRcntWcount( index, value );
    psxRcntSet();
}

void psxRcntWmode( u32 index, u32 value )
{
    //verboseLog( 1, "[RCNT %i] wmode: %x\n", index, value );

    _psxRcntWmode( index, value );
    _psxRcntWcount( index, 0 );

    rcnts[index].irqState = 0;
    psxRcntSet();
}

void psxRcntWtarget( u32 index, u32 value )
{
    //verboseLog( 1, "[RCNT %i] wtarget: %x\n", index, value );

    rcnts[index].target = value;

    _psxRcntWcount( index, _psxRcntRcount( index ) );
    psxRcntSet();
}

/******************************************************************************/

u32 psxRcntRcount( u32 index )
{
    u32 count;

    if (index == 0)
    {
        if ((rcnts[0].mode & 7) == (RcSyncModeEnable | Rc01UnblankReset) ||
            (rcnts[0].mode & 7) == (RcSyncModeEnable | Rc01UnblankReset2))
        {
            count = psxRegs.cycle - rcnts[0].cycleStart;
            //count = ((16u * count) % (16u * PSXCLK / 60 / 263)) / 16u;
            count = count % lineCycles();
            rcnts[0].cycleStart = psxRegs.cycle - count;
        }
        else
        {
            count = _psxRcntRcount( 0 );
        }
    }
    else
    {
        count = _psxRcntRcount( index );
        // For the old dynamic compilation core,
        // and multipliers_override hack is applied to the timer 2
        if (Config.Cpu == DYNACORE_DYNAREC_OLD
            && index == 2 && rcnts[2].counterState == CountToTarget
            && Config.cycle_multiplier_override)
        {
            count = count * Config.cycle_multiplier_override / 200;
        }
    }

    //verboseLog( 2, "[RCNT %i] rcount: %x\n", index, count );

    return count;
}

u32 psxRcntRmode( u32 index )
{
    u16 mode;

    mode = rcnts[index].mode;
    rcnts[index].mode &= 0xe7ff;

    //verboseLog( 2, "[RCNT %i] rmode: %x\n", index, mode );

    return mode;
}

u32 psxRcntRtarget( u32 index )
{
    //verboseLog( 2, "[RCNT %i] rtarget: %x\n", index, rcnts[index].target );

    return rcnts[index].target;
}

/******************************************************************************/

void psxResetRcntRate()
{
    if (rcnts[1].rate > 1)
    {
        rcnts[1].rate = lineCycles();
    }

    rcnts[4].rate = 768 * FrameRate[Config.PsxType];
}

void psxRcntInit()
{
    s32 i;

#ifdef PERF_PROF
    for (i = 0; i < 3; i++) {
        g_carry.rcnt[i][0] = rcnts[i].mode;
        g_carry.rcnt[i][1] = rcnts[i].target;
        g_carry.rcnt[i][2] = rcnts[i].irqState;
        g_carry.rcnt[i][3] = rcnts[i].counterState;
    }
    g_carry.frame_counter = frame_counter;
#endif
    /* A reset is a power-on: the counters start from zero, as they do the first time (BSS).
     * Only rate and irq used to be set here, so a second game in the same boot (a chain, or
     * a game loaded from the menu) inherited the last game's mode, target and irqState,
     * and a counter the new game never reprogrammed kept firing on the old game's target.
     * frame_counter drives the interlace field and the chained runs' vblank limits. */
    memset(rcnts, 0, sizeof(rcnts));
    frame_counter = 0;

    // rcnt 0.
    rcnts[0].rate   = 1;
    rcnts[0].irq    = 0x10;

    // rcnt 1.
    rcnts[1].rate   = 1;
    rcnts[1].irq    = 0x20;

    // rcnt 2.
    rcnts[2].rate   = 1;
    rcnts[2].irq    = 0x40;

    // rcnt base.
    rcnts[3].rate   = 1;


    // spu timer
    rcnts[4].rate = 768 * FrameRate[Config.PsxType];
    rcnts[4].target = 1;
    rcnts[4].mode = 0x58;

    for( i = 0; i < CounterQuantity; ++i )
    {
        _psxRcntWcount( i, 0 );
    }

    hSyncCount = 0;
    hsync_steps = 1;

    scheduleRcntBase();
    psxRcntSet();
}

/******************************************************************************/

/* The timers exactly as a state held them. psxRcntFreeze recomputes them on a load (below),
 * which rounds each counter's phase and moves the next timer event -- by 8077 cycles in Gex,
 * and every game then drifts. A state that says its timers are exact (misc.c, section TIM1)
 * gets these back instead; an older state keeps the recomputation it always had. */
static Rcnt rcntExact[CounterQuantity];
static u32 hSyncExact, nextCounterExact, nextsCounterExact;

void psxRcntRestoreExact(void)
{
    memcpy(rcnts, rcntExact, sizeof(rcnts));
    hSyncCount = hSyncExact;
    psxNextCounter = nextCounterExact;
    psxNextsCounter = nextsCounterExact;
}

s32 psxRcntFreeze( gzFile f, s32 Mode )
{
    u32 spuSyncCount = 0;
    u32 count;
    s32 i;

    gzfreeze( &rcnts, sizeof(Rcnt) * CounterQuantity );
    gzfreeze( &hSyncCount, sizeof(hSyncCount) );
    gzfreeze( &spuSyncCount, sizeof(spuSyncCount) );
    gzfreeze( &psxNextCounter, sizeof(psxNextCounter) );
    gzfreeze( &psxNextsCounter, sizeof(psxNextsCounter) );

    if (Mode == 0)
    {
        memcpy(rcntExact, rcnts, sizeof(rcntExact));
        hSyncExact = hSyncCount;
        nextCounterExact = psxNextCounter;
        nextsCounterExact = psxNextsCounter;
        // rcnt base.
        rcnts[3].rate = 1;
        // spu timer
        rcnts[4].rate = 768 * FrameRate[Config.PsxType];
        rcnts[4].target = 1;
        rcnts[4].mode = 0x58;
        for( i = 0; i < CounterQuantity; ++i )
        {
            if (i == 3) continue; // rcnt base No need for restore ?
            _psxRcntWmode( i, rcnts[i].mode );
            count = (psxRegs.cycle - rcnts[i].cycleStart) / rcnts[i].rate;
            if (i <= 2 && count > 0x1000)
            {
                _psxRcntWcount( i, count & 0xffff );
            }
            else
            {
                _psxRcntWcount( i, count );
            }
        }
        scheduleRcntBase();
        psxRcntSet();
    }

    return 0;
}

/******************************************************************************/
