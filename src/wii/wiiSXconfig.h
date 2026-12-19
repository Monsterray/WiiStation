/**
 * WiiSX - wiiSXconfig.h
 * Copyright (C) 2007, 2008, 2009, 2010 sepp256
 *
 * External declaration and enumeration of config variables
 *
 * WiiSX homepage: http://www.emulatemii.com
 * email address: sepp256@gmail.com
 *
 *
 * This program is free software; you can redistribute it and/
 * or modify it under the terms of the GNU General Public Li-
 * cence as published by the Free Software Foundation; either
 * version 2 of the Licence, or any later version.
 *
 * This program is distributed in the hope that it will be use-
 * ful, but WITHOUT ANY WARRANTY; without even the implied war-
 * ranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public Licence for more details.
 *
**/


#ifndef WIISXCONFIG_H
#define WIISXCONFIG_H


extern char audioEnabled;
enum audioEnabled
{
	AUDIO_DISABLE=0,
	AUDIO_ENABLE
};

/* Which sound output path the SPU emulator feeds (src/plugins/dfsound/out.c): the CPU one, which
 * resamples 44100 -> 48000 itself and goes out through SDL, or the DSP one, which hands
 * the stream to an AESND voice at 44100 and lets the DSP microcode convert it. */
extern char soundHwAccel;
enum soundHwAccel
{
	SOUND_HW_ACCEL_OFF=0,
	SOUND_HW_ACCEL_ON
};

/* SoundOutput: Stereo, or Mono = (L + R) / 2 on both speakers (src/plugins/dfsound/downmix.h,
 * applied in both output drivers' feed). Read when a game starts, with the driver. */
extern char soundOutput;
enum soundOutput
{
	SOUND_OUTPUT_STEREO=0,
	SOUND_OUTPUT_MONO
};

/* dfsound's legacy tempo pull-back (DF_SPUasync): when the output driver runs low, generate
 * extra audio so it never starves. Keeps sound continuous when the core is slower than real
 * time, at the price of the SPU consuming CD-XA faster than the drive delivers it. Off by
 * default since the rate control below replaced it. */
extern char soundTempo;
enum soundTempo
{
	SOUND_TEMPO_OFF=0,
	SOUND_TEMPO_ON
};

/* src/plugins/dfsound/dfspu.c do_samples: whether the SPU's stereo reverb bus (reverb.c) is mixed in.
 * Was hardcoded on; a setting mainly so it can be turned off as an A/B check on a game's
 * reverb effect (echo, hall, room) without also touching anything else. */
extern char soundReverb;
enum soundReverb
{
	SOUND_REVERB_OFF=0,
	SOUND_REVERB_ON
};

/* src/plugins/dfsound/dfspu.c mix_chan/mix_chan_rvb/do_samples_finish: round each per-voice and final
 * volume scale-down to the nearest value instead of truncating (a plain C `>>14` on a
 * signed value always rounds toward -infinity). Halves the average quantisation error at
 * each of those steps; the value's scale is unchanged, so nothing downstream (MixCD,
 * REVERBDo) needs to know or care. Default on: this is pure software bookkeeping with no
 * real-hardware behaviour to be faithful to, so more precision here is free fidelity. */
extern char soundMixerPrecision;
enum soundMixerPrecision
{
	SOUND_MIXER_PRECISION_LEGACY=0,
	SOUND_MIXER_PRECISION_HIFI
};

/* src/plugins/dfsound/xa.c FeedXA: how 37800 Hz stereo/mono CD-XA is stepped up to 44100 Hz. Legacy is
 * nearest-sample or the 4-tap Gaussian FeedXA always had (shared with Interpolation).
 * HiFi replaces it, for 37800 Hz streams only, with the real hardware's own 7-phase,
 * 29-tap "zigzag" FIR (coefficients from DuckStation's ResampleXAADPCM, itself derived from
 * the real chip's behaviour) -- an exact 6-in/7-out ratio (37800*7/6 = 44100). 18900 Hz
 * streams (rare) always use the legacy path regardless of this setting; the real hardware's
 * filter for that rate uses a different, separately-sourced table not included here. */
extern char soundXaResampler;
enum soundXaResampler
{
	SOUND_XA_RESAMPLER_LEGACY=0,
	SOUND_XA_RESAMPLER_HIFI
};

/* src/plugins/dfsound/ratectl.c: keep the output driver's queue at its target by nudging the playback
 * rate by at most +-0.5 %, from the queue's occupancy. The mixer stays on emulated time. */
extern char soundRateControl;
enum soundRateControl
{
	SOUND_RATE_CONTROL_OFF=0,
	SOUND_RATE_CONTROL_ON
};

/* How much sound the output driver keeps queued (src/plugins/dfsound/aiclock.h ai_queue_ms):
 * less is a shorter delay from the game to the speakers, more rides out longer stalls of the
 * emulator. Read when a game starts. Settings -> Advanced -> SPU. */
extern char soundLatency;
enum soundLatency
{
	SOUND_LATENCY_LOW=0,     /* ~50 ms */
	SOUND_LATENCY_NORMAL,    /* ~75 ms */
	SOUND_LATENCY_HIGH       /* ~125 ms: the depth before try/audio-latency */
};

/* How the mixer's 44100 Hz output is converted to the audio interface's 48000 Hz
 * (src/plugins/dfsound/resample.c). Hold is what both paths always did; the other two interpolate on
 * the CPU. Settings -> Audio -> Advanced. */
extern char soundResampler;
enum soundResampler
{
	SOUND_RESAMPLE_HOLD=0,
	SOUND_RESAMPLE_LINEAR,
	SOUND_RESAMPLE_CUBIC
};

/* Settings-file mirrors of Config.Xa/Config.Cdda. Those are longs inside PCSX's config
 * struct and the settings table writes a char, so they are stored here and copied across
 * at startup, the same way dynacore mirrors Config.Cpu. Without this the two menu toggles
 * worked for the session and were forgotten on the next boot. */
extern char xaDisabled;
extern char cddaDisabled;

enum ConfigXa //Config.Xa
{
	XA_ENABLE=0,
	XA_DISABLE
};

enum ConfigCdda //Config.Cdda
{
	CDDA_ENABLE=0,
	CDDA_DISABLE
};

/* Storage (cdriso.c). All three take effect when the next game is loaded. */
extern char cdBuffer;            /* stdio buffer per image handle */
enum cdBuffer
{
	CD_BUFFER_16K=0,
	CD_BUFFER_64K,
	CD_BUFFER_256K
};
extern char frameRateMode;       /* the emulated refresh rate and its pacing (psxcounters.c) */
enum frameRateMode
{
	FRAMERATE_AUTO=0,       /* 60.00 / 50.00 Hz, timer-paced (and the per-game fractional fixes) */
	FRAMERATE_TV,           /* the TV's 59.94 / 50 Hz, one emulated vblank per Wii video retrace */
	FRAMERATE_PS1,          /* a PlayStation's own 59.82 / 49.75 Hz, timer-paced */
	FRAMERATE_UNLIMITED     /* Auto's rate, and the frame limit off (syncFrameLimit) */
};
extern char cpuSpeed;            /* CPU overclock/underclock (r3000a.c psxCycleMult) */
enum cpuSpeed
{
	CPU_SPEED_AUTO=0,       /* normal speed, plus the built-in per-game fixes (database.c) */
	CPU_SPEED_50,
	CPU_SPEED_75,
	CPU_SPEED_100,          /* normal speed, without the per-game fixes */
	CPU_SPEED_125,
	CPU_SPEED_150,
	CPU_SPEED_200,
	CPU_SPEED_300
};
extern char cpuTiming;           /* whether Lightrec charges GTE and mult/div waits */
enum cpuTiming
{
	CPU_TIMING_FAST=0,      /* as before: every instruction costs the same */
	CPU_TIMING_ACCURATE     /* plus the cycles a PS1 waits for its GTE and its mult/div unit */
};
extern char jitDelay;            /* deps/lightrec jitq: visits before compiled code runs, 0 = compile at once */
extern char jitQueueAt;
extern char jitPending, jitPick, jitFull;     /* deps/lightrec jitq: compiles allowed to wait, in 64s; the order the thread takes them in */
extern char jitLightning;        /* test only: deps/lightning LIGHTNING_OPT_* bits, 63 = all on, 0x40 adds a self-check */
extern char jitThreadTest;       /* test only: the jitq thread sleeps this many ms before each compile */          /* deps/lightrec jitq: interpreted visits before the compile is queued */
extern char limiterWait;         /* how the frame limiter waits (src/plugins/gpu/soft/oldGpuFps.c FrameCap) */
enum limiterWait
{
	LIMITER_WAIT_SPIN=0,     /* busy-wait the whole time: exact, but no other thread runs */
	LIMITER_WAIT_SLEEP       /* sleep on a timer alarm until 0.2 ms before the frame is due, then spin */
};
extern char limiterDebt;         /* how much lateness the frame limiter pays back (src/plugins/gpu/soft/oldGpuFps.c) */
enum limiterDebt
{
	LIMITER_DEBT_SHORT=0,    /* 12.5 ms: a longer stall is dropped (the value since 2026-09-20) */
	LIMITER_DEBT_AUTO,       /* the default: follows SoundLatency, Low 12.5 / Normal 40 / High 125 ms (chains audio_latency_debt*) */
	LIMITER_DEBT_MID,        /* 40 ms: about half of the 75 ms queue */
	LIMITER_DEBT_LONG        /* 125 ms: the old sound queue depth (before try/audio-latency) */
};
/* Value 1 was LONG, the old default, so every settings.ini saved before has "LimiterDebt = 1"
 * (Save Settings writes every key; the key is in no menu, so nobody chose 1). Making 1 AUTO moves
 * those files to the new default with no settings version; 0 keeps its meaning. */
extern char gpuTiming;           /* how long the core keeps the GPU busy (psxdma.c, GL_GPUdmaChain) */
enum gpuTiming
{
	GPU_TIMING_FAST=0,      /* as before: OpenGX lists end at their length in words, and the
	                         * GPU reads idle between lists, during block uploads too */
	GPU_TIMING_ACCURATE     /* gpulib's per-command costs, and busy for every transfer */
};
extern char sioTiming;           /* how long a controller port byte takes (sio.c) */
enum sioTiming
{
	SIO_TIMING_FAST=0,      /* as before: the reply is there at once, /ACK 535 cycles later */
	SIO_TIMING_ACCURATE     /* the byte takes its 8 bits at the baud rate (32 us at the BIOS's
	                         * 250 kHz), then the controller's /ACK comes 450 cycles later */
};
extern char cdPrefetch;          /* read-ahead thread for raw images */
enum cdPrefetch
{
	CD_PREFETCH_OFF=0,
	CD_PREFETCH_ON
};
extern char cdChdHunks;          /* CHD decoded-hunk cache depth */
enum cdChdHunks
{
	CD_CHD_HUNKS_2=0,
	CD_CHD_HUNKS_4,
	CD_CHD_HUNKS_8
};

extern char spuInterpolation;
enum spuInterpolationEnum
{
	SIMPLE_INTERPOLATION=1,
	GAUSSI_INTERPOLATION
};

extern char showFPSonScreen;
enum showFPSonScreen
{
	FPS_HIDE=0,
	FPS_SHOW
};

extern char printToScreen;
enum printToScreen
{
	DEBUG_HIDE=0,
	DEBUG_SHOW
};

extern char printToSD;
enum printToSD
{
	SDLOG_DISABLE=0,
	SDLOG_ENABLE
};

extern char frameLimit[2];
enum frameLimit
{
	FRAMELIMIT_NONE=0,
	FRAMELIMIT_AUTO
};

/* The one Frame Rate setting also sets the frame limit: Unlimited turns it off. frameLimit[1] is
 * what a game starts with and what the controller button restores; frameLimit[0] is the live copy. */
static inline void syncFrameLimit(void)
{
	frameLimit[1] = frameRateMode == FRAMERATE_UNLIMITED ? FRAMELIMIT_NONE : FRAMELIMIT_AUTO;
	frameLimit[0] = frameLimit[1];
}

extern char frameSkip;
enum frameSkip
{
	FRAMESKIP_DISABLE=0,
	FRAMESKIP_ENABLE
};

extern int iUseDither;
/* How the MDEC turns its 4:2:0 output into pixels, for the full-motion video in a game.
 * SHARP is what the console does: one colour sample covers a 2x2 block of pixels, which
 * is what makes PS1 video look blocky. SMOOTH interpolates between the colour samples, so
 * the video looks better than it ever did on hardware, and costs more per pixel. */
extern char mdecChroma;
enum mdecChroma
{
	MDECCHROMA_SHARP=0,
	MDECCHROMA_SMOOTH
};

/* How a 24-bit display (most full-motion video) reaches the screen. 24BIT keeps all eight
 * bits of each colour, as the console shows it: the movie texture is RGBA8. 15BIT cuts each
 * colour to five bits (RGB5A3, half the texture size), which shows as banding in dark or
 * smooth scenes. */
extern char fmvColour;
enum fmvColour
{
	FMVCOLOUR_15BIT=0,
	FMVCOLOUR_24BIT
};

extern char useDithering;
enum iUseDither
{
	USEDITHER_NONE=0,
	USEDITHER_DEFAULT,
	USEDITHER_ALWAYS
};

extern char saveEnabled;	//???

extern char nativeSaveDevice;
enum nativeSaveDevice
{
	NATIVESAVEDEVICE_NONE=-1,
	NATIVESAVEDEVICE_SD,
	NATIVESAVEDEVICE_USB,
	NATIVESAVEDEVICE_CARDA,
	NATIVESAVEDEVICE_CARDB
};

extern char saveStateDevice;
enum saveStateDevice
{
	SAVESTATEDEVICE_SD=0,
	SAVESTATEDEVICE_USB
};

extern char autoSave;
enum autoSave
{
	AUTOSAVE_DISABLE=0,
	AUTOSAVE_ENABLE
};

extern char creditsScrolling;	//deprecated?

extern char dynacore;
enum dynacore
{

	DYNACORE_DYNAREC=0, // Lightrec
	DYNACORE_INTERPRETER, // Interpreter
	DYNACORE_DYNAREC_OLD // 'new' PPC dynarec
};

extern char discChange;   /* DiscChange: what a game's request for another disc does (disc_change.h) */
enum discChange
{
	DISCCHANGE_ASK=0, // the prompt page waits for an answer
	DISCCHANGE_AUTO   // the prompt page counts down, then swaps to the next disc
};

extern char biosDevice;
enum biosDevice
{
	BIOSDEVICE_HLE=0,
	BIOSDEVICE_SD,
	BIOSDEVICE_USB
};

extern char LoadCdBios;
enum loadCdBios
{
	BOOTTHRUBIOS_NO=0,
	BOOTTHRUBIOS_YES
};

extern char screenMode;
enum screenMode
{
	SCREENMODE_4x3=0,
	SCREENMODE_16x9,
	SCREENMODE_16x9_PILLARBOX
};

extern char videoMode;
enum videoMode
{
	VIDEOMODE_AUTO=0,
	VIDEOMODE_NTSC,
	VIDEOMODE_PAL50,
	VIDEOMODE_PAL60,
	VIDEOMODE_PROGRESSIVE
};

extern char fileSortMode;
enum fileSortMode
{
	FILESORT_DIRS_MIXED=0,
	FILESORT_DIRS_FIRST
};

extern char padAutoAssign;
enum padAutoAssign
{
	PADAUTOASSIGN_MANUAL=0,
	PADAUTOASSIGN_AUTOMATIC
};

extern char padType[10];
extern char romDirSD[256], romDirUSB[256], romDirSMB[256];   // RomDirSD/USB/SMB: game folders, comma-separated
extern char menuFont[];          // menu font file name without .dat (empty = built-in)
enum padType
{
	PADTYPE_NONE=0,
	PADTYPE_GAMECUBE,
	PADTYPE_WII,
	PADTYPE_HID,
	PADTYPE_MULTITAP,
	PADTYPE_COOP      /* ports only: several controllers make one PlayStation pad (coop.c) */
};

/* Co-Op (src/wii/coop.c): per PlayStation port, up to COOP_MAX players. Each has a
 * controller type (PADTYPE_NONE/GAMECUBE/WII/HID), a physical controller (0..3) and a
 * layout (COOP_LAYOUT_*: which PlayStation buttons and sticks that player works). */
#define COOP_MAX 8
extern char coopPlayers[2];
extern char coopType[2][COOP_MAX];
extern char coopAssign[2][COOP_MAX];
extern char coopLayout[2][COOP_MAX];
/* CoopPButtonsK: player K's own buttons when its layout is COOP_LAYOUT_CUSTOM, a list of
 * names ("L1,Up,Cross,LStick", coop.c coop_buttons_parse); the size of a settings string */
#define COOP_BUTTONS_SIZE 256
extern char coopButtons[2][COOP_MAX][COOP_BUTTONS_SIZE];
enum coopLayout
{
	COOP_LAYOUT_FULL=0,
	COOP_LAYOUT_LEFT,
	COOP_LAYOUT_RIGHT,
	COOP_LAYOUT_DPAD_STICKS,
	COOP_LAYOUT_ACTION,
	COOP_LAYOUT_SHOULDERS,
	COOP_LAYOUT_CUSTOM,     /* the buttons in coopButtons, each turned on or off in the menu */
	COOP_LAYOUT_COUNT
};

extern char padAssign[10];
enum padAssign
{
	PADASSIGN_INPUT0=0,
	PADASSIGN_INPUT1,
	PADASSIGN_INPUT0A,
	PADASSIGN_INPUT0B,
	PADASSIGN_INPUT0C,
	PADASSIGN_INPUT0D,
	PADASSIGN_INPUT1A,
	PADASSIGN_INPUT1B,
	PADASSIGN_INPUT1C,
	PADASSIGN_INPUT1D
};

extern char padLightgun[10];
enum padLightgun
{
	PADLIGHTGUN_DISABLE=0,
	PADLIGHTGUN_ENABLE

};

/* InstantTrigger: an analog L/R trigger presses at a light pull (gc_input/psx_trigger.h) */
extern char instantTrigger;

extern char rumbleEnabled;
enum rumbleEnabled
{
	RUMBLE_DISABLE=0,
	RUMBLE_ENABLE
};

extern char loadButtonSlot;
enum loadButtonSlot
{
	LOADBUTTON_SLOT0=0,
	LOADBUTTON_SLOT1,
	LOADBUTTON_SLOT2,
	LOADBUTTON_SLOT3,
	LOADBUTTON_DEFAULT,
	LOADBUTTON_AUTO      /* the game's own Game slot when it has one, else the default */
};

extern char controllerType;
enum controllerType
{
	CONTROLLERTYPE_STANDARD=0,
	CONTROLLERTYPE_ANALOG,
	CONTROLLERTYPE_STICKDPAD,  /* a digital pad whose D-pad also follows the left stick */
	CONTROLLERTYPE_DUALANALOG, /* SCPH-1150 Dual Analog: 41h / 73h red / 53h green, no config commands, one motor */
	CONTROLLERTYPE_JOYSTICK    /* SCPH-1110 Analog Joystick: 41h / 53h, no config commands, no motor */
};
/* The types that have an analog mode (an ANALOG button or switch) */
#define CONTROLLERTYPE_HAS_ANALOG(t) ((t) == CONTROLLERTYPE_ANALOG || (t) == CONTROLLERTYPE_DUALANALOG || (t) == CONTROLLERTYPE_JOYSTICK)

/* AnalogAuto: when a pad with an analog mode starts in it (PadSSSPSX.c; per type in SETTINGS.md) */
extern char analogAuto;
/* PadMirror 1: every pad with no controller of its own plays port 1's (SETTINGS.md) */
extern char padMirror;
/* ExplorerOpensOn: the tab the Load ISO / Swap CD explorer opens on (settings.ini only) */
extern char explorerOpensOn;
enum explorerOpensOn
{
	EXPLOREROPENS_LAST=0,   /* the tab last used (the default) */
	EXPLOREROPENS_SD,
	EXPLOREROPENS_USB,
	EXPLOREROPENS_DVD,
	EXPLOREROPENS_NETWORK,
	EXPLOREROPENS_RECENT
};
enum analogAuto
{
	ANALOGAUTO_OFF=0,     /* as a DualShock: digital until the game or the ANALOG combination says otherwise */
	ANALOGAUTO_CONFIG,    /* a game that uses the DualShock's config commands gets analog when it leaves config mode */
	ANALOGAUTO_ALWAYS     /* every game starts in analog mode (red light) */
};

extern char numMultitaps;
enum numMultitaps
{
	MULTITAPS_NONE=0,
	MULTITAPS_ONE,
	MULTITAPS_TWO
};

extern char tabWrap;   /* TabWrap: L/R past the last tab go to the first (menu::glue::PageView::turn) */
extern char pointerFist;   /* PointerFist: 1 = the menu pointer makes a fist for A+B over nothing too (FocusMarks.h mark_hand_fist_shown) */
extern char cheatsSetting;   /* Cheats: 0 = no game loads its cheats (src/features/cheats/cheats_wii.c) */
extern char officialCheats;  /* OfficialCheats: 1 = cheats may run in Official achievements mode (settings file only) */

extern char lang;
enum lang
{
	ENGLISH=0,
	SIMP_CHINESE,
	KOREAN,
	SPANISH,
	PORTUGUESE,
	ITALIAN,
	GERMAN,
	TRAD_CHINESE,
	JAPANESE,
	FRENCH,
	BRAZILIAN_PORTUGUESE,
	CATALAN,
	TURKISH
};

extern char originalMode;
extern char displayModeChanged;
enum originalMode
{
	ORIGINALMODE_DISABLE=0,
	ORIGINALMODE_ENABLE
};

extern char bilinearFilter;
enum bilinearFilter
{
	BILINEARFILTER_DISABLE=0,
	BILINEARFILTER_NEAR,
	BILINEARFILTER_ENABLE
};

extern char trapFilter;
enum trapFilter
{
	TRAPFILTER_DISABLE=0,
	TRAPFILTER_ENABLE
};

/* The Wii video encoder's gamma (VIDEO_SetGamma, src/wii/vi_encoder.c): 0..5 is 1.0..1.5,
 * brighter as it rises. 0 is the encoder as it starts: nothing is written for it at boot. */
extern char gammaLevel;

extern char interlacedMode;
enum interlacedMode
{
	INTERLACED_DISABLE=0,
	INTERLACED_ENABLE
};

extern char deflickerFilter;
enum deflickerFilter
{
	DEFLICKER_DISABLE=0,
	DEFLICKER_ENABLE
};

/* The vertical filter of the frame copy while Deflicker is on, in an interlaced mode (a 240p or
 * 480p mode has no filter of its own and keeps none). The weights of the line above, the line
 * and the line below, in 64ths: NORMAL the mode's own 16/32/16, LIGHT 8/48/8, STRONG 21/22/21.
 * GraphicsGX.cpp videoCopyTaps(). */
extern char deflickerLevel;
enum deflickerLevel
{
	DEFLICKERLEVEL_NORMAL=0,
	DEFLICKERLEVEL_LIGHT,
	DEFLICKERLEVEL_STRONG
};

/* Filter Tour: while a game runs, step through the picture settings that apply to the renderer
 * (texture filter, Soft Mode, GPU Timing, Far Textures, GX Color) alone and in a few
 * combinations every few seconds, the current ones written under the FPS counter.
 * The player's own values come back when the game stops (GraphicsGX.cpp filterTour*). */
extern char filterTour;

extern char lightGun;
enum lightGun
{
	LIGHTGUN_DISABLE=0,
	LIGHTGUN_GUNCON,
	LIGHTGUN_JUST,
	LIGHTGUN_MOUSE
};
extern char gunReticle;   /* GunReticle: 1 draws where a light gun's Wii Remote points (src/plugins/gpu/soft/drawGX.c) */

extern char memCard[2];
enum memCard
{
	MEMCARD_DISABLE=0,
	MEMCARD_ENABLE
};

/* Which file each memory card lives in. PER_GAME gives every game its own card, which is
 * what a real console owner does with one card per game. SHARED gives one card that every
 * game sees, which is how a real card works when it is moved between games -- and it is
 * the only way a game can read another game's save, which a few of them do.
 * The defaults keep what WiiStation always did: card 1 per game, card 2 shared. */
extern char memCardFile[2];
enum memCardFile
{
	MEMCARDFILE_SHARED=0,
	MEMCARDFILE_PER_GAME
};

extern char forceNTSC;
enum forceNTSC
{
	FORCENTSC_DISABLE=0,
	FORCENTSC_ENABLE
};

extern char gpuPlugin;
enum gpuPlugin
{
	OLD_SOFT=0,
	NEW_SOFT,
	OPEN_GX
};

extern const unsigned char En_dat[];
extern const unsigned int  En_dat_size;

#endif //WIISXCONFIG_H
