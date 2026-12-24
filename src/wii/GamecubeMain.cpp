/*  Pcsx - Pc Psx Emulator
 *  Copyright (C) 1999-2002  Pcsx Team
 *  Copyright (C) 2009-2010  WiiSX Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include <gccore.h>
#include <ogc/lwp_watchdog.h>   /* gettime, millisecs_to_ticks: the chain step deadline */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unistd.h>
#include <stdarg.h>
#include <errno.h>

#include <time.h>
#include <fat.h>
#include <aesndlib.h>
#include <sys/iosupport.h>

#ifdef DEBUGON
# include <debug.h>
#endif

#include "lab_net.h"
#include "boot_guard.h"   /* start-up's watchdog, until the HBC agent's */
#include "hbc_home.h"
#include "../features/players/players.h"       /* playerSeat: players.ini */
#include "ws_file.h"       /* ws_atomic_open/_recover: settings.ini, players.ini; ws_mkdirs */
#include "ws_paths.h"      /* every path under <dev>:/wiistation/ */
#include "../features/achievements/ach_players.h"   /* who plays, for the achievements */
#include <network.h>
extern "C" void __exception_setreload(int t);
#include "../core/psxcommon.h"
#include "wiiSXconfig.h"
#include "config_parse.h"   /* the two scans in the settings parser */
#include "../features/achievements/achievements.h"
#include "../features/disc/cd_formats.h"
#include "../features/achievements/ach_toast.h"
#include "../core/mcd_writer.h"
#include "../features/achievements/ach_shot.h"
#include "../features/cheats/cheats_wii.h"
#include "screenshot.h"   /* screenshot_sync_vram */
extern "C" char achievementUTCOffset[256];   /* ra_transport.c: Official mode's clock */
#include "../features/achievements/achievements_bench.h"   /* test-only; no-ops in product builds */
#include "../ui/menu/MenuContext.h"
#include "../ui/libgui/IPLFont.h"
#include "../ui/libgui/MessageBox.h"
#include "../ui/libgui/FocusManager.h"

extern const char *GetGameBios(const char *biosPath, const char *fileName);   /* biosSelect.cpp */
extern char* filenameFromAbsPath(char* absPath);
extern u32 __di_check_ahbprot(void);
extern unsigned int cdrIsoMultidiskSelect, cdrIsoMultidiskCount;
extern bool executedBios;

extern "C" {
#include "DEBUG.h"
#include "perf_prof.h"
#include "hb_probe.h"   /* sd:/wiistation/hb.log, debug builds */
#include "disc_change.h"
#include "lc.h"
#include "fileBrowser/fileBrowser.h"
#include "fileBrowser/fileBrowser-libfat.h"
#include "fileBrowser/fileBrowser-DVD.h"
#include "fileBrowser/fileBrowser-CARD.h"
#include "fileBrowser/fileBrowser-SMB.h"
#include "gc_input/controller.h"
#include "buttonfiles.h"
#include "ws_crash.h"
#include "../core/gpu.h"
#include "mem2_manager.h"
}

#include "../ui/i18n/gettext.h"

#include "HidController/KernelHID.h"

#ifdef WII
/* libogc's switch for letting malloc spill into MEM2 (libogc 3.1.0 does spill when it is 1).
 * Keep it 0: it keeps the GX FIFO (memalign in GraphicsGX.cpp) in MEM1, and a FIFO partly in
 * MEM2 hung the GPU at random in HBC. MEM2 goes through mem2_manager instead
 * (Docs/reference/system/MEMORY_MAP.md). */
unsigned int MALLOC_MEM2 = 0;
extern "C" {
#include <di/di.h>
}
#endif //WII

/* function prototypes */
extern "C" {
int SysInit();
void SysReset();
void SysClose();
void *SysLoadLibrary(char *lib);
void *SysLoadSym(void *lib, char *sym);
void SysCloseLibrary(void *lib);
void SysUpdate();
void SysRunGui();
void SysMessage(char *fmt, ...);
void LidInterrupt();
void CheckPsxType();
void psxResetRcntRate();
void plugin_call_rearmed_cbs(unsigned long autoDwActFixes, int cfgUseDithering);
void setSpuInterpolation(int spuInterpolation);
void setSpuTempo(int soundTempo);
void setSpuReverb(int soundReverb);
void VIDEO_SetTrapFilter(bool enable);   /* vi_encoder.c */
}
void applyVideoGamma(void);              /* libgui/GraphicsGX.cpp (C++) */

u32* xfb[3] = { NULL, NULL, NULL };	/*** Framebuffers ***/
GXRModeObj *vmode;				/*** Graphics Mode Object ***/
BOOL hasLoadedISO = FALSE;
fileBrowser_file isoFile;  //the ISO file
fileBrowser_file cddaFile; //the CDDA file
fileBrowser_file subFile;  //the SUB file
fileBrowser_file *biosFile = NULL;  //BIOS file

#if defined (CPU_LOG) || defined(DMA_LOG) || defined(CDR_LOG) || defined(HW_LOG) || \
	defined(PSXBIOS_LOG) || defined(GTE_LOG) || defined(PAD_LOG)
FILE *emuLog;
#endif

PcsxConfig Config;
char dynacore;
char biosDevice;
char LoadCdBios=0;
char frameLimit[2];
char frameSkip;
char useDithering;
char mdecChroma;
char fmvColour;
extern char audioEnabled;   // defined in src/plugins/dfsound/cube.c alongside the output drivers
char soundHwAccel;          // read by src/plugins/dfsound/out.c when it picks an output driver
char soundOutput;           // SoundOutput: 0 Stereo, 1 Mono; read by src/plugins/dfsound/out.c with the driver (iDisStereo)
char soundTempo;            // dfsound: legacy pull-back of the mixer clock when the output runs low
char soundReverb;           // dfsound: SPU reverb bus on/off (Advanced Sound page)
char soundMixerPrecision;   // dfsound: round instead of truncate in the voice mixer (Advanced Sound page)
char soundXaResampler;      // src/plugins/dfsound/xa.c: real hardware zigzag FIR vs the legacy nearest/Gaussian step (Advanced Sound page)
char soundLatency;          // dfsound sdl.c/cube.c: queue depth, aiclock.h ai_queue_ms (Advanced SPU page)
char soundRateControl;      // src/plugins/dfsound/ratectl.c: nudge the output rate from the queue's occupancy
char soundResampler;        // read by src/plugins/dfsound/resample.c on every block it converts
char gpuTiming, cpuTiming, limiterWait, limiterDebt, sioTiming;
char jitDelay, jitQueueAt, jitThreadTest, jitPending, jitPick, jitFull, jitLightning;
char cpuSpeed;   /* CpuSpeed: r3000a.c psxCycleMult */
char frameRateMode;   /* FrameRate: 0 Auto, 1 TV, 2 PS1, 3 Unlimited (no frame limit). psxcounters.c, oldGpuFps.c */
char cdBuffer, cdPrefetch, cdChdHunks;   // read by cdriso.c when an image is opened
char xaDisabled;            // mirrors Config.Xa   (see wiiSXconfig.h)
char cddaDisabled;          // mirrors Config.Cdda
char spuInterpolation;
char showFPSonScreen;
char printToScreen;
char menuActive;
char saveEnabled;
char creditsScrolling;
volatile char padNeedScan=1;   /* the three scan flags: set by ScanPADSandReset (reset callback), polled by the input code */
volatile char wpadNeedScan=1;
volatile char hidPadNeedScan = 1;
volatile char ws_shutdown = 0;   /* set by the menu thread and ShutdownWii, polled by the GUI loop */
char nativeSaveDevice;
char saveStateDevice;
char autoSave;
const char *cardLoadText;    /* newCD: the Game Loaded box's line about the memory cards, or NULL */
const char *cardLoadError;   /* newCD: the same, when a card could not be read (the box shows it as an error) */
static const char *cardsJoinNote;   /* newCD: the notice about the discs' cards the game has to show yet */
static int cardsUnread;      /* newCD: the cards (mcd_unreadable) the game's notice has to name yet */
char screenMode = 0;
char videoMode = 0;
char fileSortMode = 1;
char padAutoAssign;
char padType[10];
char coopPlayers[2], coopType[2][COOP_MAX], coopAssign[2][COOP_MAX], coopLayout[2][COOP_MAX];   /* coop.c */
char coopButtons[2][COOP_MAX][COOP_BUTTONS_SIZE];   /* CoopPButtonsK, for the Custom layout */
char padAssign[10];
char padLightgun[10];
char rumbleEnabled;
/* OpenGX EFB sync into VRAM (src/plugins/gpu/gles/efbSync.inc): 0 auto, 1 always keep frames, 2 never */
extern "C" { char efbSyncSetting = 0; }
/* OpenGX picture trials, off by default, not in the menu (Docs/guide/GX_QUALITY.md):
 * GxTexMin 1 = minified texels filtered linear (magnified ones keep the Bilinear setting),
 * 2/3 = and anisotropic 2x/4x; GxColor 1 = RGBA6 EFB dithered as the game asks, 2 = RGB565
 * anti-aliased EFB (240p mode, at most 264 lines; else as 0) dithered as the game asks */
extern "C" { char gxTexMin = 0, gxColor = 0; }
/* OpenGX bit 15 (STP / mask bit, Docs/reference/STP_BIT15.md): 0 Accurate = kept per pixel in the EFB
 * depth, the mask check exact (deps/opengx/gc_gl.c OGX_ZC_SET); 1 Fast = the 5.14.0 tile guess
 * and P.E.Op.S.'s depth mask. Applied at the next present (the texture cache is rebuilt). */
extern "C" { char gxMask = 0; }
/* GxFifo: the GX command FIFO in MEM1, in 64 KiB steps: 4 = 256 KiB (the default since issue #55: the 64 KiB
 * FIFO filled hundreds of times a game while the GP was mostly idle), 1 = 64 KiB (libogc's minimum, the size
 * before). Not in the menu; a chained autoboot can set it per game. Boot and the menu start on 256 KiB; go()
 * applies the value (gxFifoConfigure, libgui/GraphicsGX.cpp). */
extern "C" { char gxFifo = 4; }
/* The soft GPU plugins' pixel pipeline (src/plugins/gpu/soft/acc.c, SETTINGS.md): 0 Accurate = PS1 rules
 * (the PS1 dither matrix, mask set/check on every write, exact semi-transparency, CLUT and
 * texture caches), 1 Hi-Fi = the same rules without dither and with rounded 8-bit blending,
 * 2 Fast = the P.E.Op.S. code as before 5.16. Read per command list: no restart needed. */
extern "C" { char softGpuMode = 0; }
/* ChainDump: when a chained game's VRAM is dumped (chain_end_vram_sync, chain lines only) */
extern "C" { char chainDump = 0; int chain_fill_wait = 0; }
/* Disc: which disc of a multi-disc PBP a game boots (1-8; chain lines only). Swap CD on the
 * same PBP moves to its next disc (loadISOSwap). */
char chainDisc = 1;
char loadButtonSlot;
char controllerType;
char analogAuto;
char instantTrigger;
char padMirror;
char explorerOpensOn;
char numMultitaps;
char lang = 0;
char fastLoad = 0;
char discChange = DISCCHANGE_ASK;   /* what a game's request for another disc does (disc_change.h) */
char tabWrap = 1;
char pointerFist = 0;   /* PointerFist: 0 = the fist only while the hand carries what it took with A+B (Q12) */
char cheatsSetting = 0;   /* Cheats: 0 = no game loads its cheats (src/features/cheats; the Cheats page's first row) */
char officialCheats = 0;  /* OfficialCheats: 1 = cheats may run in Official achievements mode (settings file only; never in Hardcore) */
char originalMode = 0;
char displayModeChanged = 0;
char bilinearFilter = 1;
char trapFilter = 1;
char interlacedMode = 0;
char deflickerFilter = 1;
char deflickerLevel = DEFLICKERLEVEL_NORMAL;
char filterTour = 0;
char gammaLevel = 0;
char lightGun = 0;
char gunReticle = 1;
char memCard[2];
char memCardFile[2];
char forceNTSC = 0;
char gpuPlugin = 0;

#define CONFIG_STRING_TYPE 0
#define CONFIG_STRING_SIZE 256
char smbUserName[CONFIG_STRING_SIZE];
char smbPassWord[CONFIG_STRING_SIZE];
char smbShareName[CONFIG_STRING_SIZE];
char smbIpAddr[CONFIG_STRING_SIZE];
/* RomDirSD, RomDirUSB: where Load from SD / Load from USB look for games, a comma-separated
 * list of folders on that device ("/wiistation/isos, /roms/psx"). FAT has no links, so this
 * is how games kept outside /wiistation (a shared ROMs folder) are reached.
 * FileBrowserFrame.cpp opens them. */
char romDirSD[CONFIG_STRING_SIZE], romDirUSB[CONFIG_STRING_SIZE], romDirSMB[CONFIG_STRING_SIZE];
char menuFont[CONFIG_STRING_SIZE];   /* MenuFont = "Name": sd:/wiistation/fonts/Name.dat replaces the built-in menu font */

volatile int stop = 0;   /* set by ScanPADSandReset and ShutdownWii, polled by the CPU loop and the removal code */
volatile int stop_menu = 0;   /* with stop: the player asked for the menu (combination, Reset, a script's menuopen); go() reads it */
bool needInitCpu = true;

/* The button texts of the settings in OPTIONS, as the menus show them: choices[value - min]. */
static const char* const OPT_NO_YES[]        = { "No", "Yes" };
static const char* const OPT_OFF_ON[]        = { "Off", "On" };
static const char* const OPT_ACH_MODE[]      = { "Off", "Custom", "Test", "Official", "Local" };   /* achievements.h ACH_OFF..ACH_LOCAL (0-4); 1-3 are the numbers of the settings files before Local existed */
static const char* const OPT_ON_OFF[]        = { "On", "Off" };
static const char* const OPT_FAST_ACCURATE[] = { "Fast", "Accurate" };
static const char* const OPT_MIX[]           = { "Legacy", "Hi-Fi" };
static const char* const OPT_LANG[]          = { "En", "Chs", "Kr", "Es", "Pte", "It", "De", "Cht", "Jp", "Fr", "Br", "Ca", "Tu" };
static const char* const OPT_BIOS[]          = { "HLE", "SD", "USB" };
static const char* const OPT_CORE[]          = { "Lightrec", "Interp.", "Dynarec" };
static const char* const OPT_GPU[]           = { "Soft Fast", "Soft Timed", "OpenGX" };
static const char* const OPT_SCREEN[]        = { "4:3", "16:9", "Force 16:9" };
static const char* const OPT_DITHER[]        = { "None", "Default", "Always" };
static const char* const OPT_BILINEAR[]      = { "Default", "Near", "Bilinear" };
static const char* const OPT_CHROMA[]        = { "Sharp", "Smooth" };
static const char* const OPT_COLOUR[]        = { "15-bit", "24-bit" };
static const char* const OPT_GAMMA[]         = { "1.0", "1.1", "1.2", "1.3", "1.4", "1.5" };
static const char* const OPT_DEFLICKER[]     = { "Normal", "Light", "Strong" };
static const char* const OPT_TEXMIN[]        = { "Off", "Linear", "Aniso 2x", "Aniso 4x" };
static const char* const OPT_GXCOLOR[]       = { "24-bit", "6-bit dither", "AA (240p)" };
static const char* const OPT_SOFTMODE[]      = { "Accurate", "Hi-Fi", "Fast" };
static const char* const OPT_GXMASK[]        = { "Accurate", "Fast" };
static const char* const OPT_VIDEOMODE[]     = { "Auto", "NTSC", "PAL 50", "PAL 60", "480p" };
static const char* const OPT_RESAMPLE[]      = { "Hold", "Linear", "Cubic" };
static const char* const OPT_OUTPUT[]        = { "CPU", "DSP" };
static const char* const OPT_CHANNELS[]      = { "Stereo", "Mono" };
static const char* const OPT_INTERP[]        = { "Simple", "Gaussian" };
static const char* const OPT_SPEED[]         = { "Auto", "50%", "75%", "100%", "125%", "150%", "200%", "300%" };
static const char* const OPT_FRAMERATE[]     = { "Auto", "TV", "PS1", "Unlimited" };
static const char* const OPT_CD_BUFFER[]     = { "16 KB", "64 KB", "256 KB" };
static const char* const OPT_CD_HUNKS[]      = { "2", "4", "8" };
static const char* const OPT_LATENCY[]       = { "Low", "Normal", "High" };
static const char* const OPT_SAVE_DEVICE[]   = { "SD", "USB", "CardA", "CardB" };
static const char* const OPT_STATES_DEVICE[] = { "SD", "USB" };
static const char* const OPT_MEMCARD_TYPE[]  = { "Shared", "Game" };
static const char* const OPT_PAD_ASSIGN[]    = { "Manual", "Automatic" };
static const char* const OPT_CONTROLLER[]    = { "Digital", "Analog", "Stick Pad", "Dual Analog", "Analog Joystick" };
static const char* const OPT_SLOT[]          = { "Slot 1", "Slot 2", "Slot 3", "Slot 4", "Default", "Auto" };
static const char* const OPT_LIGHTGUN[]      = { "Off", "GunCon", "Justifier", "Mouse" };
static const char* const OPT_DISC_CHANGE[]   = { "Ask", "Auto" };

static SettingOption OPTIONS[] =
{
  { "General", NULL, 0, 0, "The menu and the emulator." },
  { "lang", &lang, ENGLISH, TURKISH, NULL, "Select Language", OPT_LANG, "The language of the menu text." },
  { "MenuFont", menuFont, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "FileSortMode", &fileSortMode, FILESORT_DIRS_MIXED, FILESORT_DIRS_FIRST },
  { "TabWrap", &tabWrap, 0, 1 },
  { "PointerFist", &pointerFist, 0, 1, NULL, "A+B Fist", OPT_OFF_ON, "On: the pointer makes a fist for A+B over nothing too." },	/* the row's own help: OptionsPages.h */
  { "Cheats", &cheatsSetting, 0, 1, NULL, "Cheats", OPT_OFF_ON, "Run the cheats turned on below. Off: no game runs any." },
  { "OfficialCheats", &officialCheats, 0, 1 },   /* no menu row: a settings-file key (SETTINGS.md) */
#ifdef PERF_PROF
  { "PmcSet", &perf_pmc_set, 0, 5 },   /* debug builds only (perf_prof.h): which Broadway counter set a pmc build reads */
#endif
  { "Core", &dynacore, DYNACORE_DYNAREC, DYNACORE_DYNAREC_OLD, NULL, "CPU Core", OPT_CORE, "Lightrec: fastest. Interpreter: exact but slow. Dynarec: old. Restarts the game." },
  { "fastLoad", &fastLoad, 0, 1, NULL, "Fast Load", OPT_OFF_ON, "Shorter CD drive waits, at once. Some games break with it on." },
  { "DiscChange", &discChange, DISCCHANGE_ASK, DISCCHANGE_AUTO, NULL, "Disc Change", OPT_DISC_CHANGE, "For a game that asks for another disc. Ask waits; Auto counts down, then swaps." },
  { "Files", NULL, 0, 0, "Where WiiStation finds the games and the BIOS." },
  { "RomDirSD", romDirSD, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "RomDirUSB", romDirUSB, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  /* No menu row: a settings.ini key (SETTINGS.md) */
  { "ExplorerOpensOn", &explorerOpensOn, EXPLOREROPENS_LAST, EXPLOREROPENS_RECENT },
  { "BiosDevice", &biosDevice, BIOSDEVICE_HLE, BIOSDEVICE_USB, NULL, "Select BIOS", OPT_BIOS, "Where the BIOS file is read from. HLE needs none, and is used if the file is missing." },
  { "BootThruBios", &LoadCdBios, BOOTTHRUBIOS_NO, BOOTTHRUBIOS_YES, NULL, "Boot Through BIOS", OPT_OFF_ON, "On: runs the BIOS start screen before a game. Needs a BIOS file, not HLE." },
  { "Video", NULL, 0, 0, "The picture: the renderer, the TV signal and the filters." },
  { "gpuPlugin", &gpuPlugin, OLD_SOFT, OPEN_GX, NULL, "GPU Plugin", OPT_GPU, "OpenGX draws on the Wii GPU, Soft on the CPU. A change restarts the game." },
  { "VideoMode", &videoMode, VIDEOMODE_AUTO, VIDEOMODE_PROGRESSIVE, NULL, "Video Mode", OPT_VIDEOMODE, "The TV signal. Auto is the Wii's. 480p needs a component cable. Read at start-up." },
  { "TVMode", &originalMode, ORIGINALMODE_DISABLE, ORIGINALMODE_ENABLE, NULL, "240p", OPT_OFF_ON, "On: pictures of 288 lines or fewer show at 240p. Applies when the game resumes." },
  { "ForceNTSC", &forceNTSC, FORCENTSC_DISABLE, FORCENTSC_ENABLE, NULL, "NTSC", OPT_OFF_ON, "Treats every game as NTSC, even a PAL one. Applies at the next game load." },
  { "ScreenMode", &screenMode, SCREENMODE_4x3, SCREENMODE_16x9_PILLARBOX, NULL, "Screen Mode", OPT_SCREEN, "16:9 fills a widescreen TV. Force 16:9 keeps the game 4:3 with side bars (soft GPUs)." },
  { "Interlaced", &interlacedMode, INTERLACED_DISABLE, INTERLACED_ENABLE, NULL, "Interlaced", OPT_OFF_ON, "On: 480-line pictures are drawn one field at a time, as an interlaced signal." },
  { "DeflickerFilter", &deflickerFilter, DEFLICKER_DISABLE, DEFLICKER_ENABLE, NULL, "Deflicker", OPT_OFF_ON, "On: blends neighboring lines to cut flicker. Interlaced modes only." },
  { "TrapFilter", &trapFilter, TRAPFILTER_DISABLE, TRAPFILTER_ENABLE, NULL, "Trap", OPT_OFF_ON, "Composite and S-Video only: less color crawl, softer detail." },
  { "BilinearFilter", &bilinearFilter, BILINEARFILTER_DISABLE, BILINEARFILTER_ENABLE, NULL, "Bilinear", OPT_BILINEAR, "Near: sharp. Bilinear: smooth. Default: smooth in OpenGX (movies sharp), sharp in the soft GPUs. 240p is always Near." },
  { "Dithering", &useDithering, USEDITHER_NONE, USEDITHER_ALWAYS, NULL, "Dithering", OPT_DITHER, "None: never. Default: when the game asks. Always: every draw. Used by Soft Mode Fast (next game load) and OpenGX with GX Color 6-bit." },
  { "MdecChroma", &mdecChroma, MDECCHROMA_SHARP, MDECCHROMA_SMOOTH, NULL, "MDEC Chroma", OPT_CHROMA, "Sharp: each color sample covers a 2x2 block of pixels. Smooth: blends the color between blocks and costs more. Applies at once." },
  { "FmvColour", &fmvColour, FMVCOLOUR_15BIT, FMVCOLOUR_24BIT, NULL, "Video Color", OPT_COLOUR, "OpenGX, for movies a game decodes in 24-bit: 24-bit is full color. 15-bit shows bands in dark scenes." },
  { "Gamma", &gammaLevel, 0, 5, NULL, "Gamma", OPT_GAMMA, "Brightens the whole picture, menu too, in steps from 1.0 (no change) to 1.5. Applies at once." },
  { "DeflickerLevel", &deflickerLevel, DEFLICKERLEVEL_NORMAL, DEFLICKERLEVEL_STRONG, NULL, "Deflicker Level", OPT_DEFLICKER, "Normal is the video mode's own filter. Light blurs less, Strong more. Interlaced modes only; needs Deflicker." },
  { "FilterTour", &filterTour, 0, 1, NULL, "Filter Tour", OPT_OFF_ON, "Starts at the next game start or resume: every 4 seconds it changes the picture filters and names them under the FPS counter. Your settings come back when the game stops." },
  { "SkipFrames", &frameSkip, FRAMESKIP_DISABLE, FRAMESKIP_ENABLE, NULL, "Frame Skip", OPT_OFF_ON, "Skips frames when the Wii is too slow." },
  { "FPS", &showFPSonScreen, FPS_HIDE, FPS_SHOW, NULL, "Show FPS", OPT_OFF_ON, "Shows the frame rate on the screen." },
  { "EfbSync", &efbSyncSetting, 0, 2 },
  { "GxTexMin", &gxTexMin, 0, 3, NULL, "Far Textures", OPT_TEXMIN, "OpenGX, shrunk textures. Off: plain. Linear: smooth. Aniso: sharp on slants." },
  { "GxColor", &gxColor, 0, 2, NULL, "GX Color", OPT_GXCOLOR, "OpenGX. 24-bit: full color. 6-bit: dithered as Dithering says. AA: 240p only." },
  { "GxMask", &gxMask, 0, 1, NULL, "GX Mask Bit", OPT_GXMASK, "OpenGX: Accurate keeps the PS1 mask bit per pixel. Fast guesses it." },
  { "SoftGpuMode", &softGpuMode, 0, 2, NULL, "Soft Mode", OPT_SOFTMODE, "Soft GPUs only, at once. Accurate: PS1 drawing rules, with dither. Hi-Fi: the same, but no dither and finer colors. Fast: the old quicker code." },
  { "Audio", NULL, 0, 0, "The sound." },
  { "Audio", &audioEnabled, AUDIO_DISABLE, AUDIO_ENABLE, NULL, "Audio", OPT_OFF_ON, "Turns the sound output on or off." },
  { "SoundDriver", &soundHwAccel, SOUND_HW_ACCEL_OFF, SOUND_HW_ACCEL_ON, NULL, "Sound Driver", OPT_OUTPUT, "CPU: converts to 48000 Hz and plays through SDL. DSP: sends 44100 Hz to the Wii's DSP. The PS1 sound is the same. Read when a game starts." },
  { "SoundOutput", &soundOutput, SOUND_OUTPUT_STEREO, SOUND_OUTPUT_MONO, NULL, "Output", OPT_CHANNELS, "Mono: both speakers play the left and right channels mixed. For one speaker or one ear. Read when a game starts." },
  { "SoundResampler", &soundResampler, SOUND_RESAMPLE_HOLD, SOUND_RESAMPLE_CUBIC, NULL, "Output Resampler", OPT_RESAMPLE, "Turns the mixer's 44100 Hz into 48000 Hz. Hold repeats samples, Linear blends two, Cubic blends four (cleanest, most CPU). Applies at once." },
  { "SoundRateControl", &soundRateControl, SOUND_RATE_CONTROL_OFF, SOUND_RATE_CONTROL_ON, NULL, "Rate", OPT_OFF_ON, "Keeps the sound queue at its target by changing the playback rate by up to 0.5%." },
  { "SoundLatency", &soundLatency, SOUND_LATENCY_LOW, SOUND_LATENCY_HIGH, NULL, "Sound Latency", OPT_LATENCY, "How much sound waits in the queue. Low: 50 ms, less delay. Normal: 75 ms. High: 125 ms, rides out longer stalls. Read when a game starts." },
  { "SoundTempo", &soundTempo, SOUND_TEMPO_OFF, SOUND_TEMPO_ON, NULL, "Tempo", OPT_OFF_ON, "Legacy. When the sound queue runs low, makes extra sound so it never runs dry. Speech (XA) can get gaps. Rate replaces it." },
  { "SoundReverb", &soundReverb, SOUND_REVERB_OFF, SOUND_REVERB_ON, NULL, "Reverb", OPT_OFF_ON, "Turns the SPU reverb on or off." },
  { "SoundMixerPrecision", &soundMixerPrecision, SOUND_MIXER_PRECISION_LEGACY, SOUND_MIXER_PRECISION_HIFI, NULL, "Mixer Precision", OPT_MIX, "Legacy cuts off the low bits when the mixer scales a voice's volume. Hi-Fi rounds to the nearest value instead: slightly less noise." },
  { "SoundXaResampler", &soundXaResampler, SOUND_XA_RESAMPLER_LEGACY, SOUND_XA_RESAMPLER_HIFI, NULL, "XA Resampler", OPT_MIX, "Converts 37800 Hz XA streams to 44100 Hz. Legacy: the old nearest or Gaussian step. Hi-Fi: the PS1's own 29-tap filter. 18900 Hz streams always use Legacy." },
  { "Interpolation", &spuInterpolation, SIMPLE_INTERPOLATION, GAUSSI_INTERPOLATION, NULL, "Interpolation", OPT_INTERP, "Simple is faster. Gaussian is the PS1's own and smoother." },
  { "DisableXa", &xaDisabled, XA_ENABLE, XA_DISABLE, NULL, "XA", OPT_ON_OFF, "Plays or mutes the XA streams of the disc." },
  { "DisableCdda", &cddaDisabled, CDDA_ENABLE, CDDA_DISABLE, NULL, "CDDA", OPT_ON_OFF, "Plays or mutes the CD audio tracks." },
  { "Timing", NULL, 0, 0, "Fast timing or PlayStation timing. Fast is the default." },
  { "CpuTiming", &cpuTiming, CPU_TIMING_FAST, CPU_TIMING_ACCURATE, NULL, "CPU Timing", OPT_FAST_ACCURATE, "Accurate: 3D math (GTE) and multiply waits as on a PS1. Lightrec only." },
  { "GpuTiming", &gpuTiming, GPU_TIMING_FAST, GPU_TIMING_ACCURATE, NULL, "GPU Timing", OPT_FAST_ACCURATE, "Accurate: the GPU is busy as long as on a PS1." },
  { "SioTiming", &sioTiming, SIO_TIMING_FAST, SIO_TIMING_ACCURATE, NULL, "Port Timing", OPT_FAST_ACCURATE, "Accurate: each byte on a controller port takes as long as on a PS1." },
  { "CpuSpeed", &cpuSpeed, CPU_SPEED_AUTO, CPU_SPEED_300, NULL, "CPU Speed", OPT_SPEED, "Emulated CPU speed. Over 100% eases slowdown at more Wii CPU cost." },
  { "FrameRate", &frameRateMode, FRAMERATE_AUTO, FRAMERATE_UNLIMITED, NULL, "Frame Rate", OPT_FRAMERATE, "Auto: 60 or 50 Hz. TV: 59.94 or 50 Hz, one frame per Wii picture. PS1: 59.82 or 49.75 Hz. Unlimited: Auto's rate, no frame limit." },
  { "Performance", NULL, 0, 0, "Disc reads and the frame limiter. Keep the defaults." },
  { "CdBuffer", &cdBuffer, CD_BUFFER_16K, CD_BUFFER_256K, NULL, "CD Read Buffer", OPT_CD_BUFFER, "Image read buffer. 16 KB is best; more reads more than needed. Next load." },
  { "CdPrefetch", &cdPrefetch, CD_PREFETCH_OFF, CD_PREFETCH_ON, NULL, "CD Read-Ahead", OPT_OFF_ON, "Reads sectors ahead on a thread. Not for SMB or DVD. Next game load." },
  { "CdChdHunks", &cdChdHunks, CD_CHD_HUNKS_2, CD_CHD_HUNKS_8, NULL, "CHD Hunk Cache", OPT_CD_HUNKS, "Decoded CHD hunks kept in memory (CHD only). 8 is best. Next load." },
  { "LimiterWait", &limiterWait, LIMITER_WAIT_SPIN, LIMITER_WAIT_SLEEP },
  /* Lightrec's background compiler (deps/lightrec/lightrec.c jitq): not in the menu */
  { "JitDelay", &jitDelay, 0, 127 },
  { "JitQueueAt", &jitQueueAt, 1, 2 },
  { "JitThreadTest", &jitThreadTest, 0, 100 },
  { "JitPending", &jitPending, 1, 127 },
  { "JitPick", &jitPick, 0, 1 },
  { "JitFull", &jitFull, 0, 1 },
  { "JitLightning", &jitLightning, 0, 127 },   /* test only: bit per GNU Lightning speed-up (deps/lightning LIGHTNING_OPT_*), 0x40 = verify */
  { "LimiterDebt", &limiterDebt, LIMITER_DEBT_SHORT, LIMITER_DEBT_LONG },   /* 1 = Auto: wiiSXconfig.h */
  /* The locked cache: one bit per region in src/wii/lc.c's table, 0 = all off. Not in the
   * menu -- it is for measuring, and a chained autoboot can set it per game. */
  { "LockedCache", &lockedCache, 0, 127 },
  /* The GX command FIFO in 64 KiB steps, 4 = 256 KiB (gxFifo above): not in the menu, a chain line can set it per game */
  { "GxFifo", &gxFifo, 1, 4 },
  /* When a chained game's VRAM is dumped (chain_end_vram_sync): for chain lines only */
  { "ChainDump", &chainDump, 0, 1 },
  /* The disc a multi-disc PBP boots: for chain lines only */
  { "Disc", &chainDisc, 1, 8 },
  { "Saves", NULL, 0, 0, "Memory cards and save states." },
  { "NativeDevice", &nativeSaveDevice, NATIVESAVEDEVICE_SD, NATIVESAVEDEVICE_CARDB, NULL, "Save Memcards To", OPT_SAVE_DEVICE, "Where the memory card files are saved. Next load." },
  { "StatesDevice", &saveStateDevice, SAVESTATEDEVICE_SD, SAVESTATEDEVICE_USB, NULL, "Save States Device", OPT_STATES_DEVICE, "Where the save state files are saved." },
  { "AutoSave", &autoSave, AUTOSAVE_DISABLE, AUTOSAVE_ENABLE, NULL, "Memcard Autosave", OPT_OFF_ON, "Saves the memory cards automatically." },
  { "Memcard0", &memCard[0], MEMCARD_DISABLE, MEMCARD_ENABLE, NULL, "Memcard 1", OPT_OFF_ON, "Turns memory card 1 on or off." },
  { "Memcard0File", &memCardFile[0], MEMCARDFILE_SHARED, MEMCARDFILE_PER_GAME, NULL, "Memcard Type", OPT_MEMCARD_TYPE, "Shared: one card file for all games. Game: one per game. Next load." },
  { "Memcard1", &memCard[1], MEMCARD_DISABLE, MEMCARD_ENABLE, NULL, "Memcard 2", OPT_OFF_ON, "Turns memory card 2 on or off." },
  { "Memcard1File", &memCardFile[1], MEMCARDFILE_SHARED, MEMCARDFILE_PER_GAME, NULL, "Memcard Type", OPT_MEMCARD_TYPE, "Shared: one card file for all games. Game: one per game. Next load." },
  { "Controllers", NULL, 0, 0, "The PlayStation ports and the controllers on them." },
  { "PadAutoAssign", &padAutoAssign, PADAUTOASSIGN_MANUAL, PADAUTOASSIGN_AUTOMATIC, NULL, "Pad Assignment", OPT_PAD_ASSIGN, "Automatic assigns the controllers to the ports." },
  { "ControllerType", &controllerType, CONTROLLERTYPE_STANDARD, CONTROLLERTYPE_JOYSTICK, NULL, "PSX Pad Type", OPT_CONTROLLER, "Analog: DualShock. Stick Pad: stick = D-pad. Dual Analog, Joystick: older analog pads." },
  { "AnalogAuto", &analogAuto, ANALOGAUTO_OFF, ANALOGAUTO_ALWAYS },
  { "PadMirror", &padMirror, 0, 1 },
  { "RumbleEnabled", &rumbleEnabled, RUMBLE_DISABLE, RUMBLE_ENABLE, NULL, "Enable Rumble", OPT_OFF_ON, "Turns the controller rumble on or off." },
  { "InstantTrigger", &instantTrigger, 0, 1, NULL, "Instant Trigger", OPT_OFF_ON, "A light pull of an analog L or R trigger presses the button." },
  { "LoadButtonSlot", &loadButtonSlot, LOADBUTTON_SLOT0, LOADBUTTON_AUTO, NULL, "Auto Load Slot", OPT_SLOT, "The button mapping that loads at start: a slot, the default, or Auto (this game's own)." },
  { "LightGun", &lightGun, LIGHTGUN_DISABLE, LIGHTGUN_MOUSE, NULL, "Light Gun", OPT_LIGHTGUN, "Sets the light gun type. Off uses the pad." },
  { "GunReticle", &gunReticle, 0, 1, NULL, "Gun Reticle", OPT_OFF_ON, "Shows where the Wii Remote points while it is a light gun or mouse." },
  /* PadAssign: a physical controller, 0..3: 4..9 indexed the drivers' 4-entry available[] past its end */
  { "PadType1", &padType[0], PADTYPE_NONE, PADTYPE_COOP },
  { "PadAssign1", &padAssign[0], 0, 3 },
  { "PadLightgun1", &padLightgun[0], PADLIGHTGUN_DISABLE, PADLIGHTGUN_ENABLE },
  { "PadType2", &padType[1], PADTYPE_NONE, PADTYPE_COOP },
  { "PadAssign2", &padAssign[1], 0, 3 },
  { "PadLightgun2", &padLightgun[1], PADLIGHTGUN_DISABLE, PADLIGHTGUN_ENABLE },
  { "PadType3", &padType[2], PADTYPE_NONE, PADTYPE_MULTITAP },
  { "PadAssign3", &padAssign[2], 0, 3 },
  { "PadLightgun3", &padLightgun[2], PADLIGHTGUN_DISABLE, PADLIGHTGUN_ENABLE },
  { "PadType4", &padType[3], PADTYPE_NONE, PADTYPE_MULTITAP },
  { "PadAssign4", &padAssign[3], 0, 3 },
  { "PadLightgun4", &padLightgun[3], PADLIGHTGUN_DISABLE, PADLIGHTGUN_ENABLE },
  { "PadType5", &padType[4], PADTYPE_NONE, PADTYPE_MULTITAP },
  { "PadAssign5", &padAssign[4], 0, 3 },
  { "PadLightgun5", &padLightgun[4], PADLIGHTGUN_DISABLE, PADLIGHTGUN_ENABLE },
  { "PadType6", &padType[5], PADTYPE_NONE, PADTYPE_MULTITAP },
  { "PadAssign6", &padAssign[5], 0, 3 },
  { "PadLightgun6", &padLightgun[5], PADLIGHTGUN_DISABLE, PADLIGHTGUN_ENABLE },
  { "PadType7", &padType[6], PADTYPE_NONE, PADTYPE_MULTITAP },
  { "PadAssign7", &padAssign[6], 0, 3 },
  { "PadLightgun7", &padLightgun[6], PADLIGHTGUN_DISABLE, PADLIGHTGUN_ENABLE },
  { "PadType8", &padType[7], PADTYPE_NONE, PADTYPE_MULTITAP },
  { "PadAssign8", &padAssign[7], 0, 3 },
  { "PadLightgun8", &padLightgun[7], PADLIGHTGUN_DISABLE, PADLIGHTGUN_ENABLE },
  { "PadType9", &padType[8], PADTYPE_NONE, PADTYPE_MULTITAP },
  { "PadAssign9", &padAssign[8], 0, 3 },
  { "PadLightgun9", &padLightgun[8], PADLIGHTGUN_DISABLE, PADLIGHTGUN_ENABLE },
  { "PadType10", &padType[9], PADTYPE_NONE, PADTYPE_MULTITAP },
  { "PadAssign10", &padAssign[9], 0, 3 },
  { "PadLightgun10", &padLightgun[9], PADLIGHTGUN_DISABLE, PADLIGHTGUN_ENABLE },
  { "Co-Op", NULL, 0, 0, "More than one controller on one PlayStation port." },
  /* Co-Op (coop.c): players per port, then each player's controller type, controller and layout */
  { "CoopPlayers1", &coopPlayers[0], 1, COOP_MAX },
  { "CoopPlayers2", &coopPlayers[1], 1, COOP_MAX },
  { "Coop1Type1", &coopType[0][0], PADTYPE_NONE, PADTYPE_HID },
  { "Coop1Assign1", &coopAssign[0][0], 0, 3 },
  { "Coop1Layout1", &coopLayout[0][0], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop1Buttons1", coopButtons[0][0], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop1Type2", &coopType[0][1], PADTYPE_NONE, PADTYPE_HID },
  { "Coop1Assign2", &coopAssign[0][1], 0, 3 },
  { "Coop1Layout2", &coopLayout[0][1], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop1Buttons2", coopButtons[0][1], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop1Type3", &coopType[0][2], PADTYPE_NONE, PADTYPE_HID },
  { "Coop1Assign3", &coopAssign[0][2], 0, 3 },
  { "Coop1Layout3", &coopLayout[0][2], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop1Buttons3", coopButtons[0][2], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop1Type4", &coopType[0][3], PADTYPE_NONE, PADTYPE_HID },
  { "Coop1Assign4", &coopAssign[0][3], 0, 3 },
  { "Coop1Layout4", &coopLayout[0][3], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop1Buttons4", coopButtons[0][3], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop1Type5", &coopType[0][4], PADTYPE_NONE, PADTYPE_HID },
  { "Coop1Assign5", &coopAssign[0][4], 0, 3 },
  { "Coop1Layout5", &coopLayout[0][4], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop1Buttons5", coopButtons[0][4], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop1Type6", &coopType[0][5], PADTYPE_NONE, PADTYPE_HID },
  { "Coop1Assign6", &coopAssign[0][5], 0, 3 },
  { "Coop1Layout6", &coopLayout[0][5], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop1Buttons6", coopButtons[0][5], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop1Type7", &coopType[0][6], PADTYPE_NONE, PADTYPE_HID },
  { "Coop1Assign7", &coopAssign[0][6], 0, 3 },
  { "Coop1Layout7", &coopLayout[0][6], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop1Buttons7", coopButtons[0][6], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop1Type8", &coopType[0][7], PADTYPE_NONE, PADTYPE_HID },
  { "Coop1Assign8", &coopAssign[0][7], 0, 3 },
  { "Coop1Layout8", &coopLayout[0][7], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop1Buttons8", coopButtons[0][7], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop2Type1", &coopType[1][0], PADTYPE_NONE, PADTYPE_HID },
  { "Coop2Assign1", &coopAssign[1][0], 0, 3 },
  { "Coop2Layout1", &coopLayout[1][0], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop2Buttons1", coopButtons[1][0], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop2Type2", &coopType[1][1], PADTYPE_NONE, PADTYPE_HID },
  { "Coop2Assign2", &coopAssign[1][1], 0, 3 },
  { "Coop2Layout2", &coopLayout[1][1], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop2Buttons2", coopButtons[1][1], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop2Type3", &coopType[1][2], PADTYPE_NONE, PADTYPE_HID },
  { "Coop2Assign3", &coopAssign[1][2], 0, 3 },
  { "Coop2Layout3", &coopLayout[1][2], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop2Buttons3", coopButtons[1][2], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop2Type4", &coopType[1][3], PADTYPE_NONE, PADTYPE_HID },
  { "Coop2Assign4", &coopAssign[1][3], 0, 3 },
  { "Coop2Layout4", &coopLayout[1][3], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop2Buttons4", coopButtons[1][3], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop2Type5", &coopType[1][4], PADTYPE_NONE, PADTYPE_HID },
  { "Coop2Assign5", &coopAssign[1][4], 0, 3 },
  { "Coop2Layout5", &coopLayout[1][4], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop2Buttons5", coopButtons[1][4], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop2Type6", &coopType[1][5], PADTYPE_NONE, PADTYPE_HID },
  { "Coop2Assign6", &coopAssign[1][5], 0, 3 },
  { "Coop2Layout6", &coopLayout[1][5], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop2Buttons6", coopButtons[1][5], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop2Type7", &coopType[1][6], PADTYPE_NONE, PADTYPE_HID },
  { "Coop2Assign7", &coopAssign[1][6], 0, 3 },
  { "Coop2Layout7", &coopLayout[1][6], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop2Buttons7", coopButtons[1][6], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Coop2Type8", &coopType[1][7], PADTYPE_NONE, PADTYPE_HID },
  { "Coop2Assign8", &coopAssign[1][7], 0, 3 },
  { "Coop2Layout8", &coopLayout[1][7], COOP_LAYOUT_FULL, COOP_LAYOUT_COUNT - 1 },
  { "Coop2Buttons8", coopButtons[1][7], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Achievements", NULL, 0, 0, "Achievements. Local: RetroAchievements' set, nothing sent, every player earns into the Local journal (1 = Custom, 2 = Test, 3 = Official, 4 = Local). Custom: your own definition file, unlocks kept. Test: the same, nothing kept. Official: RetroAchievements, Casual rules only (an account linked to a Mii in Players, or ra_account.ini, and a TLS seed on the card)." },
  { "Achievements", &achievementsEnabled, 0, 4, NULL, "Mode", OPT_ACH_MODE, "Off, Custom (your own definition file; unlocks are kept; nothing is downloaded), Test (try a set; nothing is kept), Official (downloads the RetroAchievements set, Casual rules only, no Hardcore; sent to an account linked to a Mii in Players or ra_account.ini, and needs the TLS seed) or Local (the RetroAchievements set, saved on the card; nothing is ever sent; every player earns into the Local journal; needs one download, so a login the first time). Load the game again after a change." },
  { "AchievementUnofficial", &achievementUnofficial, 0, 1, NULL, "Unofficial", OPT_OFF_ON, "Official and Local modes: also the set's Unofficial achievements (not yet approved by RetroAchievements; their unlocks are not kept on the site). Load the game again after a change." },
  { "AchievementEncore", &achievementEncore, 0, 1, NULL, "Encore", OPT_OFF_ON, "Official mode: achievements you already have can be earned again this session (the card shows again; nothing new is sent to the site). Also on while a Local Mii is seated next to the Official one. Load the game again after a change." },
  { "AchievementChallenge", &achievementChallenge, 0, 1, NULL, "Challenge icons", OPT_OFF_ON, "Shows the flashing icon for an achievement that is one step away (often a missable one). Off hides it, at once. The unlock card and the progress pop-up stay." },
  { "AchievementSpectator", &achievementSpectator, 0, 1 },
  { "AchievementFile", achievementFile, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "AchievementLog", achievementLog, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "AchievementUTCOffset", achievementUTCOffset, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
#ifdef ACHIEVEMENTS_BENCH
  { "AchievementBenchRoot", achievementBenchRoot, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
#endif
  { "Players", NULL, 0, 0, "Who plays on each port: the key of a Mii seated in the Players menu, empty for Guest." },
  { "Player1", playerSeat[0], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2", playerSeat[1], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1A", playerSeat[2], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1B", playerSeat[3], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1C", playerSeat[4], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1D", playerSeat[5], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2A", playerSeat[6], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2B", playerSeat[7], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2C", playerSeat[8], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2D", playerSeat[9], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1P1", playerSeat[10], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1P2", playerSeat[11], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1P3", playerSeat[12], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1P4", playerSeat[13], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1P5", playerSeat[14], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1P6", playerSeat[15], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1P7", playerSeat[16], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player1P8", playerSeat[17], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2P1", playerSeat[18], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2P2", playerSeat[19], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2P3", playerSeat[20], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2P4", playerSeat[21], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2P5", playerSeat[22], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2P6", playerSeat[23], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2P7", playerSeat[24], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Player2P8", playerSeat[25], CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "PlayersRecent", playersRecent, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "PlayersOfficial", playersOfficial, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "Network", NULL, 0, 0, "Games from a network share (SMB)." },
  { "smbipaddr", smbIpAddr, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "smbsharename", smbShareName, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "smbusername", smbUserName, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "smbpassword", smbPassWord, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE },
  { "RomDirSMB", romDirSMB, CONFIG_STRING_TYPE, CONFIG_STRING_TYPE }
};

const SettingOption* settingByKey(const char* key)
{
	for (unsigned int i = 0; i < sizeof(OPTIONS) / sizeof(OPTIONS[0]); i++)
		if (OPTIONS[i].value && !strcmp(OPTIONS[i].key, key))	/* a section row has no value */
			return &OPTIONS[i];
	return NULL;
}

/* Unsaved menu changes. A game load reads a settings file over every setting, so a setting the
 * menu changed and did not save would lose its value. settingBase holds what the settings file
 * last gave, or what the last save wrote. Before the read, every setting that differs from it is
 * kept (setOption skips it); after the read, the values the file gave become the base again,
 * except for the kept settings, whose base stays as it was: their menu value is still unsaved. */
#define OPTION_COUNT ((int)(sizeof(OPTIONS) / sizeof(OPTIONS[0])))
static char settingBaseNum[OPTION_COUNT];
static char *settingBaseStr[OPTION_COUNT];   /* a string setting's base: a copy each */
static char settingKeep[OPTION_COUNT];       /* 1 = setOption skips this setting in the read */
static bool settingBaseSet;
static char settingRead[OPTION_COUNT];       /* Load Settings: 1 = the file it reads set this setting */
static char countingReads;                   /* setOption marks settingRead */

static bool settingUnsaved(int i)
{
	if (!settingBaseSet || !OPTIONS[i].value)
		return false;
	if (OPTIONS[i].max == CONFIG_STRING_TYPE)
		return settingBaseStr[i] && strcmp(OPTIONS[i].value, settingBaseStr[i]) != 0;
	return *OPTIONS[i].value != settingBaseNum[i];
}

static void settingRemember(int i)
{
	if (!OPTIONS[i].value)
		return;
	if (OPTIONS[i].max == CONFIG_STRING_TYPE) {
		free(settingBaseStr[i]);
		settingBaseStr[i] = strdup(OPTIONS[i].value);
	} else
		settingBaseNum[i] = *OPTIONS[i].value;
}

static void keepUnsavedSettings(void)
{
	for (int i = 0; i < OPTION_COUNT; i++)
		settingKeep[i] = settingUnsaved(i);
}

static void rememberFileSettings(void)
{
	for (int i = 0; i < OPTION_COUNT; i++)
		if (!settingKeep[i])
			settingRemember(i);
	memset(settingKeep, 0, sizeof settingKeep);
	settingBaseSet = true;
}

void handleConfigPair(char* kv);
void readConfig(FILE* f);
static void readPlayers(void);
static const char* playersDev = "sd";   /* the boot device: players.ini's */
void writeConfig(FILE* f);
int checkBiosExists(int testDevice);
static void loadSeparatelySetting();
static bool loadSeparatelySettingItem(const char* path);
void biosFileInit();

/* What the settings files hold (SETTINGS.md 1.4).
 * FilterTour is a demonstration, Off at every boot: no file writes or reads it.
 * The global-only keys belong to the Wii, not to a game: the menu (language, font, file list),
 * the folders of the games, saves, states and achievement files, and the network share and its
 * login. Save Settings > This Game never writes them and a game's own file is not read for them,
 * so a full game file from 5.14.0 or before cannot hold back the share's login or a folder.
 * scripts/settings_check.py reads both lists. */
static const char* const UNSTORED_KEYS[] = { "FilterTour" };
/* What a lab run takes from the Wii's own settings.ini; every one is also global-only (settings_check.py checks). */
static const char* const SHARE_KEYS[] = { "smbipaddr", "smbsharename", "smbusername", "smbpassword", "RomDirSMB" };
static const char* const GLOBAL_ONLY_KEYS[] = {
	"lang", "MenuFont", "FileSortMode", "TabWrap", "PointerFist", "Cheats", "OfficialCheats", "RomDirSD", "RomDirUSB", "ExplorerOpensOn",
	"NativeDevice", "StatesDevice", "AchievementFile", "AchievementLog", "AchievementUTCOffset", "AchievementBenchRoot",
	"smbipaddr", "smbsharename", "smbusername", "smbpassword", "RomDirSMB",
	"Player1", "Player2", "Player1A", "Player1B", "Player1C", "Player1D", "Player2A", "Player2B", "Player2C", "Player2D",
	"Player1P1", "Player1P2", "Player1P3", "Player1P4", "Player1P5", "Player1P6", "Player1P7", "Player1P8",
	"Player2P1", "Player2P2", "Player2P3", "Player2P4", "Player2P5", "Player2P6", "Player2P7", "Player2P8", "PlayersRecent", "PlayersOfficial" };

static bool keyIn(const char* key, const char* const* list, int n)
{
	for (int i = 0; i < n; i++)
		if (!strcmp(key, list[i]))
			return true;
	return false;
}

/* gameFile false: a key settings.ini holds. True: a key a game's own file holds. */
static bool settingStored(const char* key, bool gameFile)
{
	return !keyIn(key, UNSTORED_KEYS, sizeof UNSTORED_KEYS / sizeof *UNSTORED_KEYS) &&
	       !(gameFile && keyIn(key, GLOBAL_ONLY_KEYS, sizeof GLOBAL_ONLY_KEYS / sizeof *GLOBAL_ONLY_KEYS));
}

static bool readingFile, readingGameFile;   /* setOption: what readConfig reads now */

/* Every setting's value at one moment: the defaults (taken before boot reads a file), or the
 * menu's values while Save > This Game reads the global file to compare with. */
struct SettingValues { char num[OPTION_COUNT]; char* str[OPTION_COUNT]; };
static SettingValues settingDefaults;

static void settingsTake(SettingValues* v)
{
	for (int i = 0; i < OPTION_COUNT; i++) {
		if (!OPTIONS[i].value)
			continue;
		if (OPTIONS[i].max == CONFIG_STRING_TYPE) {
			free(v->str[i]);
			v->str[i] = strdup(OPTIONS[i].value);
		} else
			v->num[i] = *OPTIONS[i].value;
	}
}

/* Back to v, except the menu's unsaved changes that a game load keeps (settingKeep) and the
 * settings no file holds. */
/* A Players seat (Player1 ... Player2P8). Save Settings writes the seats to settings.ini ([Players])
 * and the next start seats the same Miis; players.ini seats no one (readPlayers; an old file's
 * Player1= ... lines are read and ignored). The Players menu, a chain's setting or a settings file
 * seats a Mii, and the seat stays across game loads. A seated Mii that is no longer on the Wii
 * plays as Guest (ach_players.c) and the Players menu empties its seat. */
static bool isSeat(int i)
{
	return OPTIONS[i].value >= playerSeat[0] && OPTIONS[i].value <= playerSeat[PLAYERS_SEATS - 1];
}
static bool seatsIgnored;   /* readPlayers is reading players.ini */
static void readSettingsIni(FILE* f)
{
	readConfig(f);
}

static void settingsPut(const SettingValues* v)
{
	for (int i = 0; i < OPTION_COUNT; i++) {
		if (!OPTIONS[i].value || settingKeep[i] || isSeat(i) || !settingStored(OPTIONS[i].key, false))
			continue;
		if (OPTIONS[i].max != CONFIG_STRING_TYPE)
			*OPTIONS[i].value = v->num[i];
		else if (v->str[i])
			strcpy(OPTIONS[i].value, v->str[i]);
	}
}

/* A lab run (scripts/wii_lab.py, on any Wii) brings its settings as lab_settings.ini: then
 * that file over the defaults is all there is, and the card's settings.ini and the games' own
 * files are not read (nor written: the lab never saves settings). */
#define LAB_SETTINGS WS_ROOT "lab_settings.ini"
static bool labSettings(void)
{
	struct stat s;
	return lab_active() && !stat(LAB_SETTINGS, &s);
}

/* A save cut off between its remove and rename leaves only <path>.tmp: put it back before a read.
 * Never in a lab run: lab runs do not change the Wii's own files (the next normal boot recovers it). */
static void recover_save(const char *path)
{
	if (!lab_active())
		ws_atomic_recover(path);
}

/* A lab run that brings no share of its own (smbipaddr empty) uses the one the Wii's own
 * settings.ini holds: the login is read where it already lives and goes nowhere, so a lab
 * run on a player's Wii can open the share without the PC sending or the card gaining it.
 * Only the share's keys are taken; every other line of settings.ini stays unread. */
static bool readingShareOnly;   /* setOption: only the share's keys */
static bool isShareKey(const char* key)
{
	return keyIn(key, SHARE_KEYS, sizeof SHARE_KEYS / sizeof *SHARE_KEYS);
}
static void labShareFromCard(void)
{
	if (smbIpAddr[0])
		return;
	readingShareOnly = true;
	if (!loadSeparatelySettingItem(WS_USB_ROOT WS_SUB_SETTINGS_INI))   /* USB before SD, as loadGlobalSettings */
		loadSeparatelySettingItem(WS_ROOT WS_SUB_SETTINGS_INI);
	readingShareOnly = false;
}

/* The global layer: the defaults, then settings.ini, USB before SD. A game's own file goes on
 * top of it (loadGameSettings), and This Game saves only what differs from it. */
static void loadGlobalSettings(void)
{
	settingsPut(&settingDefaults);
	if (labSettings()) {
		loadSeparatelySettingItem(LAB_SETTINGS);
		labShareFromCard();
	} else if (!loadSeparatelySettingItem(WS_USB_ROOT WS_SUB_SETTINGS_INI))
		loadSeparatelySettingItem(WS_ROOT WS_SUB_SETTINGS_INI);
	readPlayers();
}

/* This game's own file (Save Settings > This Game), USB before SD. Save -> This Game wrote
 * <CD-ROM ID>.cfg from 5.6.1 to 5.13.1 while the reader took .ini, so a game with no .ini takes
 * its .cfg. NULL for none; a PS-X EXE has no ID and so no file of its own. recover: before the
 * game's settings are read (not for a page that only shows the name), finish a This Game save
 * cut off before its rename (only <id>.ini.tmp is there). */
extern "C" { extern char CdromId[10]; }   /* libpcsxcore: the disc serial, set when the disc opens */
static const char* gameSettingsFile(bool recover = false)
{
	static const char* const where[] = {
		WS_USB_ROOT WS_SUB_SETTINGS "/%s.ini", WS_USB_ROOT WS_SUB_SETTINGS "/%s.cfg",
		WS_ROOT WS_SUB_SETTINGS "/%s.ini", WS_ROOT WS_SUB_SETTINGS "/%s.cfg" };
	static char path[64];
	struct stat s;
	if (labSettings())
		return NULL;
	for (unsigned i = 0; CdromId[0] && i < sizeof where / sizeof *where; i++) {
		snprintf(path, sizeof path, where[i], CdromId);
		if (recover)
			recover_save(path);
		if (!stat(path, &s))
			return path;
	}
	return NULL;
}

/* For the ISO Info page (RomInfo.cpp): the loaded game's own settings file, or NULL */
const char *romGameSettingsPath(void) { return gameSettingsFile(); }

/* Built-in per-game defaults: the layer between settings.ini and the game's own file. The menu
 * shows them like any value, and This Game saves a change from them. One "Key=Value" per row, so
 * a game that wants a pad type and AnalogAuto takes two rows with the same ids, e.g. a game made for
 * the Dual Analog: { { "SLUS00000" }, "ControllerType=3" }, { { "SLUS00000" }, "AnalogAuto=1" }.
 * ControllerType and AnalogAuto are per-game keys like the rest (not in GLOBAL_ONLY_KEYS). */
static const struct { const char* ids[8]; const char* kv; } gameDefaults[] = {
	/* Crash Team Racing: 4-player races hold the game's 30 fps cap at 150% (25 at 100%);
	 * LRWii 68% busy, 86% worst second (2026-11-05) */
	{ { "SCUS94426", "SCUS94459", "SCES02105", "SCPS45470", "SCPS10118", "SCPS91230", "SCPS91328" },
	  "CpuSpeed=5" },
};

static void loadGameDefaults(void)
{
	char kv[48];
	readingFile = readingGameFile = true;   /* setOption: a game file's keys, unsaved menu values kept */
	for (unsigned i = 0; CdromId[0] && i < sizeof gameDefaults / sizeof *gameDefaults; i++)
		for (unsigned j = 0; j < 8 && gameDefaults[i].ids[j]; j++)
			if (!strcmp(CdromId, gameDefaults[i].ids[j])) {
				snprintf(kv, sizeof kv, "%s", gameDefaults[i].kv);
				handleConfigPair(kv);
			}
	readingFile = readingGameFile = false;
}

/* The game's file over the global layer; its global-only keys are not read. */
static bool loadGameSettings(const char* path)
{
	readingGameFile = true;
	bool ok = path && loadSeparatelySettingItem(path);
	readingGameFile = false;
	return ok;
}

static void setGpuPlugin()
{
    // Set Gpu Plugin
    if (gpuPlugin == OLD_SOFT)
    {
        gpuPtr = &oldSoftGpu;
    }
    if (gpuPlugin == NEW_SOFT)
    {
        gpuPtr = &newSoftGpu;
    }
    if (gpuPlugin == OPEN_GX)
    {
        gpuPtr = &glesGpu;
    }
}

/* The Auto Load Slot whose key mapping is loaded now (loadSettings, loadSeparatelySetting) */
static char mappingSlot = -1;

/* The device the button files were read from and are saved to: "usb" or "sd". The one Save
 * writes here, so the set that is read and the set that is written are always the same. */
const char* buttonDevice = "sd";

static int buttonFileExists(const char* path)
{
    struct stat s;
    return stat(path, &s) == 0;
}

static bool buttonDeviceReady(const char* dev)
{
    return fileBrowser_libfat_init(strcmp(dev, "usb") == 0 ? &saveDir_libfat_USB : &saveDir_libfat_Default) != 0;
}

/* Reads the slot files of every controller type on this build from one device: pref when it has
 * them all, else the other device (button_read_device). A type with no file keeps its mapping. */
static void loadControllerMapping(const char* pref)
{
    char ids[num_controller_t + 1];
    char path[256];
    for (int i = 0; i < num_controller_t; i++)
        ids[i] = controller_ts[i]->identifier;
    ids[num_controller_t] = '\0';

    buttonDeviceReady(pref);
    buttonDeviceReady(button_other_device(pref));
    buttonDevice = button_read_device(pref, ids, buttonFileExists);
    for (int i = 0; i < num_controller_t; i++) {
        controller_t* c = controller_ts[i];
        if (!button_slot_read(path, sizeof path, buttonDevice, c->identifier, buttonFileExists))
            continue;
        FILE* f = fopen(path, "rb");
        if (f) {
            load_configurations(f, c);
            fclose(f);
        }
    }
}

void loadSettings(int argc, char *argv[])
{
	// Default Settings
	audioEnabled     = 1; // Audio
	soundHwAccel     = SOUND_HW_ACCEL_OFF; // CPU sound path; the DSP one is opt-in
	soundOutput      = SOUND_OUTPUT_STEREO; // the PS1's own stereo; Mono is opt-in
	soundTempo       = SOUND_TEMPO_OFF;    // legacy; the rate control below replaced it (2026-09-20)
	soundReverb      = SOUND_REVERB_ON;    // matches the hardcoded behaviour before this setting existed
	soundMixerPrecision = SOUND_MIXER_PRECISION_HIFI;  // free fidelity: see wiiSXconfig.h
	soundXaResampler    = SOUND_XA_RESAMPLER_HIFI;     // matches real hardware's own XA filter for 37800 Hz streams
	soundRateControl = SOUND_RATE_CONTROL_ON;
	/* High (125 ms; DSP 5 buffers, about develop's depth before try/audio-latency): in same-boot
	 * devwii pairs Normal had heard gaps High did not (Spyro 3 vbl 880, Spyro 2 idle vbl 3899:
	 * 120 ms dry against 48) and more dry time in all 4 pairs. Low and Normal stay for the menu. */
	soundLatency     = SOUND_LATENCY_HIGH;
	soundResampler   = SOUND_RESAMPLE_CUBIC; // hi-fi default: Hold is what both paths always did, Cubic is materially cleaner
	/* The better of the two voice interpolators. Measured on Crash 3 with PERF_PROF_SPU:
	 * the SPU is about 8% of wall time, of which the ADPCM decode and interpolation is
	 * 5.2%, and choosing Gaussian over Simple is 2.1% of that. An older comment here said
	 * the whole SPU was under 1% of a frame, which the measurement does not support. */
	spuInterpolation = GAUSSI_INTERPOLATION;
	/* The CD defaults, measured 2026-09-22 on eleven games (SETTINGS.md section 2):
	 * 16 KB -- libfat reads the card in 32 KB pages whatever stdio asks, so a larger buffer
	 *   only reads more (256 KB: +20% card commands); the counts are the same on a Wii.
	 * read-ahead off -- it takes 77-90% of the card waits off the emulator thread with
	 *   99.7% hits and no change in behaviour, but it is a disc-path thread only a Wii can
	 *   clear: scripts/chains/cd_ab.txt decides it.
	 * 8 hunks -- a true LRU never misses more with more ways; 8 cost about 160 KB of MEM2. */
	cdBuffer         = CD_BUFFER_16K;
	cdPrefetch       = CD_PREFETCH_ON;   /* bench Wii hw_cd_ab: Spyro waits on the card 7.4 -> 1.3% of wall, Medievil 7.9 -> 1.4% */
	gpuTiming        = GPU_TIMING_FAST;   /* until the eleven games and the recordings pass on Accurate */
	cpuTiming        = CPU_TIMING_FAST;   /* the same */
	cpuSpeed         = CPU_SPEED_AUTO;
	frameRateMode    = FRAMERATE_AUTO;
	sioTiming        = SIO_TIMING_FAST;   /* the same: Accurate is three times as long per pad byte */
	jitDelay         = 16;  /* deps/lightrec jitq: bench Wii 2026-10-19, Spyro spike 107 -> 7 ms lost (Docs/reference/BACKENDS.md) */
	jitQueueAt       = 2;
	jitThreadTest    = 0;
	jitPending       = 12;  /* x64 compiles that may wait for their install (768) */
	jitPick          = 0;
	jitFull          = 0;
	jitLightning     = 63;  /* all of deps/lightning's guest-identical speed-ups */
	limiterWait      = LIMITER_WAIT_SLEEP; /* bench Wii 2026-09-30: same speed, 54% of the time to other threads */
	limiterDebt      = LIMITER_DEBT_AUTO;  /* follows SoundLatency (oldGpuFps.c); was LONG: chains/limiter_debt_ab.txt, speed 1.000 vs 0.995 with the old 125 ms queue */
	cdChdHunks       = CD_CHD_HUNKS_8;
	xaDisabled       = XA_ENABLE;    // XA and CDDA audio both on by default
	cddaDisabled     = CDDA_ENABLE;
#ifdef RELEASE
	showFPSonScreen  = 0; // Don't show FPS on Screen
#else
	showFPSonScreen  = 1; // Show FPS on Screen
#endif
	printToScreen    = 1; // Show DEBUG text on screen
	printToSD        = 0; // Disable SD logging
	frameSkip		 = 0; // Disable frame skipping
	useDithering		 = 1; // Default dithering (set to 0 (disabled) in PEOPSgpu)
	mdecChroma		 = MDECCHROMA_SHARP;   /* what the console does */
	fmvColour		 = FMVCOLOUR_24BIT;    /* what the console does */
	saveEnabled      = 0; // Don't save game
	nativeSaveDevice = 0; // SD
	saveStateDevice	 = 0; // SD
	autoSave         = 1; // Auto Save Game
	creditsScrolling = 0; // Normal menu for now
	dynacore         = 0; // Dynarec
	screenMode		 = 0; // Stretch FB horizontally
	videoMode		 = VIDEOMODE_AUTO;
	fileSortMode	 = FILESORT_DIRS_FIRST;
	padAutoAssign	 = PADAUTOASSIGN_AUTOMATIC;
	menuFont[0]		 = 0;              // built-in font
	strcpy(romDirSD, WS_REL WS_SUB_ISOS);
	strcpy(romDirUSB, WS_REL WS_SUB_ISOS);
	romDirSMB[0] = 0;   /* the top of the share */
	for (int i = 0; i < 10; i++){
		padType[i]		 = PADTYPE_NONE;
		padAssign[i]	 = PADASSIGN_INPUT0;
		padLightgun[i]	 = PADLIGHTGUN_ENABLE;
	}
	padAssign[1]	 = PADASSIGN_INPUT1;
	/* A multitap's slots A..D (2..5 on port 1, 6..9 on port 2) start as GameCube pads 1..4 */
	for (int i = 0; i < 4; i++){
		padType[2 + i] = padType[6 + i] = PADTYPE_GAMECUBE;
		padAssign[2 + i] = padAssign[6 + i] = (char)i;
	}
	/* Co-Op: two players to start with. Every player has the whole pad; players 1..4 are
	 * GameCube pads 1..4, players 5..8 Wii controllers 1..4. */
	for (int p = 0; p < 2; p++){
		coopPlayers[p] = 2;
		for (int k = 0; k < COOP_MAX; k++){
			coopType[p][k] = k < 4 ? PADTYPE_GAMECUBE : PADTYPE_WII;
			coopAssign[p][k] = (char)(k % 4);
			coopLayout[p][k] = COOP_LAYOUT_FULL;
			coopButtons[p][k][0] = 0;
		}
	}
	memCard[0]		 = MEMCARD_ENABLE;
	memCard[1]		 = MEMCARD_ENABLE;
	memCardFile[0]	 = MEMCARDFILE_PER_GAME;   /* what WiiStation always did */
	memCardFile[1]	 = MEMCARDFILE_SHARED;
	rumbleEnabled	 = RUMBLE_ENABLE;
	loadButtonSlot	 = LOADBUTTON_AUTO;
	controllerType	 = CONTROLLERTYPE_STANDARD;
	analogAuto	 = ANALOGAUTO_CONFIG;
	instantTrigger	 = 0;
	padMirror	 = 0;
	explorerOpensOn	 = EXPLOREROPENS_LAST;
	numMultitaps	 = MULTITAPS_NONE;
	menuActive = 1;
	forceNTSC 		 = FORCENTSC_DISABLE;
	gpuPlugin        = OLD_SOFT;
	gpuPtr           = &oldSoftGpu;

	//PCSX-specific defaults
	memset(&Config, 0, sizeof(PcsxConfig));
	Config.Cpu=dynacore;		//Dynarec core
	strcpy(Config.Net,"Disabled");
	Config.PsxOut = 1;
	Config.HLE = 1;
	Config.Xa = xaDisabled;     // from the settings file; see wiiSXconfig.h
	Config.Cdda = cddaDisabled;
	Config.cycle_multiplier = CYCLE_MULT_DEFAULT;
	Config.PsxAuto = 1; //Autodetect
	Config.FractionalFramerate = -1;
	LoadCdBios = BOOTTHRUBIOS_NO;
	lang = 0;
	fastLoad = 0;
	discChange = DISCCHANGE_ASK;
	originalMode = 0;
	settingsTake(&settingDefaults);   /* what a game start puts back before it reads settings.ini */

	//config stuff
	int (*configFile_init)(fileBrowser_file*) = fileBrowser_libfat_init;
	fileBrowser_file* configFile_file = &saveDir_libfat_USB;
#ifdef HW_RVL
    // Because it is necessary to read the HID INI configuration file of the USB,
    // it is always necessary to initialize the USB
    //int usbInitRet = configFile_init(configFile_file);
	if(argc && argv[0][0] == 'u') {  //assume USB
		if(configFile_init(configFile_file)) {                //only if device initialized ok
            memset(Config.PatchesDir, '\0', sizeof(Config.PatchesDir));
            strcpy(Config.PatchesDir, WS_USB_ROOT WS_SUB_PPF "/");
			recover_save(WS_USB_ROOT WS_SUB_SETTINGS_INI);
			FILE* f = fopen( WS_USB_ROOT WS_SUB_SETTINGS_INI, "r" );  //attempt to open file
			if(f) {        //open ok, read it
				readSettingsIni(f);
				fclose(f);
			}
			playersDev = "usb";
			readPlayers();
			loadControllerMapping("usb");
			mappingSlot = loadButtonSlot;
		}
	}
	else /*if((argv[0][0]=='s') || (argv[0][0]=='/'))*/
#endif //HW_RVL
	{ //assume SD
		configFile_file = &saveDir_libfat_Default;
		if(configFile_init(configFile_file)) {                //only if device initialized ok
            // add xjsxjs197 start
            memset(Config.PatchesDir, '\0', sizeof(Config.PatchesDir));
            strcpy(Config.PatchesDir, WS_ROOT WS_SUB_PPF "/");
            // add xjsxjs197 end
			recover_save(WS_ROOT WS_SUB_SETTINGS_INI);
			FILE* f = fopen( WS_ROOT WS_SUB_SETTINGS_INI, "r" );  //attempt to open file
			if(f) {        //open ok, read it
				readSettingsIni(f);
				fclose(f);
			}
			readPlayers();

			loadControllerMapping("sd");
			mappingSlot = loadButtonSlot;
		}
	}
#ifdef HW_RVL
	// Handle options passed in through arguments
	int i;
	for(i=1; i<argc; ++i){
		handleConfigPair(argv[i]);
	}
#endif

	//Test for Bios file
	if(biosDevice != BIOSDEVICE_HLE)
		if(checkBiosExists((int)biosDevice) == FILE_BROWSER_ERROR_NO_FILE)
			biosDevice = BIOSDEVICE_HLE;

	//Sync settings with config
	Config.Cpu=dynacore;
	Config.Xa = xaDisabled;     /* the file's DisableXa/DisableCdda: the copy above was the default */
	Config.Cdda = cddaDisabled;
	// Seed the live frame-limit value from the just-loaded setting. go() also
	// refreshes it on every gameplay entry, but this boot-time seed is still
	// required: SysInit() -> OpenPlugins() runs BEFORE the first go(), and the
	// old/P.E.Op.S. GPU plugins latch UseFrameLimit from frameLimit[0] at
	// plugin-open time (PEOPS_GPUopen -> GPUsetframelimit). Without this they
	// would open with the zero-initialised FRAMELIMIT_NONE and never correct
	// it, since their per-frame re-check only fires on a *change*.
	syncFrameLimit();
	//iUseDither = useDithering;
	setSpuInterpolation(spuInterpolation);
	setSpuTempo(soundTempo);
	setSpuReverb(soundReverb);

	// Set Gpu Plugin
	setGpuPlugin();
}

void ScanPADSandReset(u32 dummy)
{
//	PAD_ScanPads();
	padNeedScan = wpadNeedScan = 1;
	hidPadNeedScan = 1;
	if(!((*(u32*)0xCC003000)>>16))
		stop = stop_menu = 1;
	hbc_home_retrace();   /* `hbc.py exit` from the PC: the game comes back to the menu */
}

#ifdef HW_RVL
void ShutdownWii()
{
    HIDClose(0);
    ws_shutdown = 1;
    stop = 1;
}
#endif

void video_mode_init(GXRModeObj *videomode, u32 *fb1, u32 *fb2, u32 *fb3)
{
	vmode = videomode;
	xfb[0] = fb1;
	xfb[1] = fb2;
	xfb[2] = fb3;
}

// Plugin structure
extern "C" {
#include "GamecubePlugins.h"
PluginTable plugins[] =
	{ PLUGIN_SLOT_0,
	  PLUGIN_SLOT_1,
	  PLUGIN_SLOT_2,
	  PLUGIN_SLOT_3,
	  PLUGIN_SLOT_4,
	  //PLUGIN_SLOT_5,
	  PLUGIN_SLOT_6,
	  PLUGIN_SLOT_7 };
}

/****************************************************************************
 * IOS Check
 ***************************************************************************/
#ifdef HW_RVL
bool SupportedIOS(u32 ios)
{
        if(ios == 58 || ios == 61)
                return true;

        return false;
}

#endif

bool Autoboot;
bool AutobootBios;        /* autoboot.txt first line "BIOS": run the BIOS shell, no disc */
char AutobootROM[1024];
char AutobootPath[1024];

/* A chained autoboot: autoboot.txt can list several games to run one after another in
 * one boot. The first line is CHAIN, then three lines per game:
 *
 *   CHAIN
 *   3600 sd:/wiistation/spyro_title.txt
 *   sd:/wiistation/isos/Spyro the Dragon
 *   Spyro the Dragon [NTSC-U] [SCUS-94228].cue
 *   3600
 *   sd:/wiistation/isos/Medievil
 *   Medievil [U] [SCUS-94227].cue
 *
 * The first line of each game is how many vblanks to run it for, then optionally an
 * autoinput script of its own (without one, the game gets no scripted input) and up to
 * CHAIN_SETS settings for that game alone, as KEY=VALUE with the settings file's names:
 *
 *   3600 sd:/wiistation/spyro_title.txt LockedCache=3
 *
 * A setting a game changes goes back to the settings file's value before the next game, so
 * each line says everything that differs for its game. That is what lets one boot compare a
 * setting on and off: the same game twice, once with it. Blank lines and lines that start
 * with '#' are skipped.
 *
 * Games use their memory cards as usual -- a game with no card can stop at a warning (Spyro
 * does: "progress will not be saved") and the input script then runs past a screen it was
 * not written for. sio.c notes every card file a chained game loads or saves, and when the
 * game ends the chain deletes them. So every game starts from freshly created cards -- the
 * same game listed twice (an A/B) boots the same way both times, which it did not when the
 * second run found the card the first had made -- and a chain leaves no cards behind.
 *
 * Each game starts with a vblank count of zero, so its script means the same as it would
 * in a run of its own, and its section of perf.log ends with the line
 *
 *   === chain <n>/<total> end vblanks=<ran> [set=<K=V,...>] rom=<file> ===
 *
 * which scripts/chain_table.py splits the log on. After the last game the console powers
 * off. Dolphin in batch mode then exits, and a Wii is off with its SD card ready to take
 * out: on hardware, moving the card is the slow part, so one boot should collect every
 * game. */
#define CHAIN_MAX 64   /* entries past it are dropped: ps1tests_gpu.txt has 42 */
#define CHAIN_SETS 17   /* a PadTest DX matrix cell sets 16: PadType1..10, PadAssign x4, PadAutoAssign, ... */
struct chainEntry {
	unsigned vbl; char input[128]; char path[256]; char rom[256]; char state[48]; char discprompt[48];
	char set[CHAIN_SETS][32]; int nset;
	int smbBench;   /* SmbBench=N, bits: PERF_PROF builds first run the share's raw-read benchmark (1, smb2dev_bench)
	                 * and the mount rounds (2, smb2dev_mount_bench) */
};
int AutobootSmbBench;   /* the running entry's smbBench, read by MenuContext::Autoboot */
static chainEntry *chainList;   /* CHAIN_MAX of them (75 KB) in MEM2, taken by chainLoad */

/* A chain step is timed in vblanks, which stop while a modal page (the disc change prompt) waits for a press. So
 * each step also has a wall-clock deadline, a multiple of its vblank budget plus a fixed boot allowance, past
 * which anything that waits on a person gives up and the step ends. */
#define CHAIN_DEADLINE_SLACK 3      /* times the step's own length: a slow game runs at a third of full speed */
#define CHAIN_DEADLINE_BOOT_SECS 60 /* load, BIOS and the first disc */
static u64 chainDeadline;

/* The settings a chain entry changed, with the values to put back. */
static struct { char *value; char orig; } chainSaved[CHAIN_SETS * CHAIN_MAX];
static int chainSavedN;
void setOption(char* key, char* valuePointer);
extern "C" void mcd_track_begin(void);   /* sio.c: note the card files games use */
extern "C" void mcd_track_delete(void);  /* sio.c: delete them */
static int chainN, chainI;
static bool chainVramDumped;
extern "C" unsigned short *psxVuw;   /* the PlayStation's VRAM, every GPU plugin */
/* ChainDump (a chain-line setting, not in the menu): 0 = a chained game's VRAM is dumped at
 * its last vblank; 1 = at the first GP0 02 fill after it (the clear that starts the next
 * frame, so the dump holds a whole drawn frame), or 60 vblanks later if no fill comes. A test
 * program that redraws every frame and takes longer than a vblank to draw (ps1-tests
 * gpu/lines under WiiStation) is half drawn at any vblank. */

extern "C" int gpu_gp_check(const char *where, unsigned ms);   /* src/plugins/gpu/gles/gpuPlugin.c */
extern "C" void SysPrintf(const char *fmt, ...);
static void chain_vram_dump(void)
{
	char vp[40];
	FILE *f;
	chain_fill_wait = 0;
	if (!chainN || !psxVuw || chainVramDumped)
		return;
	/* A stopped GP would hold the EFB sync's GX_DrawDone, and the chain with it, forever
	 * (ps1-tests gpu/bandwidth on the bench Wiis, 2026-12-19): check it first, and after a stall
	 * dump psxVuw as it is. */
	if (gpuPlugin != OPEN_GX || gpu_gp_check("chain-dump", 2000))
		screenshot_sync_vram();
	else
		hb_phase("gp stalled at the chain's VRAM dump", "");
	if (ws_pathf(vp, sizeof vp, WS_ROOT "vram_%02d.bin", chainI + 1) && (f = fopen(vp, "wb"))) {
		fwrite(psxVuw, 2, 1024 * 512, f);
		fclose(f);
	}
	chainVramDumped = true;
}

/* The chained game's VRAM: sd:/wiistation/vram_NN.bin, which scripts/chain_table.py and
 * scripts/ps1tests_gpu_check.py read. Called by psxcounters.c at every vblank from the stop
 * vblank on (late = vblanks past it); returns 1 when the game may stop. Taken inside the game,
 * not after go() returns: the CPU runs on for a while after the stop. OpenGX keeps its picture
 * in the EFB until a VRAM read, so all of VRAM is synced first, while the live EFB is still
 * the game's. */
extern "C" int chain_end_vram_sync(unsigned late)
{
	if (!chainVramDumped && chainDump) {
		if (late == 0)
			chain_fill_wait = 1;
		if (late < 60)
			return 0;
	}
	chain_vram_dump();
	return 1;
}

/* The fills of every GPU plugin call this while chain_fill_wait is set (ChainDump = 1) */
extern "C" void chain_fill_hook(void)
{
	chain_vram_dump();
}
extern "C" int perf_chain_index(void) { return chainN ? chainI + 1 : 0; }   /* perf_prof.c breadcrumb */
extern "C" int chain_step_overdue(void) { return chainN && (s64)(gettime() - chainDeadline) >= 0; }
extern "C" const char *chain_discprompt(void) { return chainN ? chainList[chainI].discprompt : ""; }
extern "C" {
	unsigned chain_stop_vbl;                   /* psxcounters.c stops the game here; 0 = never */
	void autoinput_reset(const char *path);    /* PadWiiSX.c */
	int statetool_service(void);               /* statetool.cpp */
	int statetool_pending(void);               /* statetool.cpp */
	void SysPrintf(const char *fmt, ...);      /* below: tty.log in a debug build */
	void statetool_request(int op, const char *name, unsigned vbl, unsigned n);
	extern u32 frame_counter;                  /* psxcounters.c: +1 per vblank */
	extern unsigned short *psxVuw;             /* the PlayStation's VRAM, every GPU plugin */
}

/* The next line that is not blank and not a comment (config_chain_line). A data line that does not fit the
 * buffer is an error, not a shorter line: its tail would read as a line of its own, and a chain that lost its
 * settings or its path would run something other than what its file says. chainTooLong tells chainLoad, which
 * says so and starts no chain. */
static bool chainTooLong;
static bool chainLine(FILE *f, char *buf, int n)
{
	int r = config_chain_line(buf, n, f);

	if (r < 0) {
		char msg[128];   /* stdout is the HBC agent's last log; SysPrintf is tty.log in a debug build */
		snprintf(msg, sizeof msg, "chain: ERROR a line is longer than %d characters, starting \"%.40s\" (shorten it: scripts/chains)\n", n - 2, buf);
		fputs(msg, stdout);
		SysPrintf("%s", msg);
		chainTooLong = true;
	}
	return r > 0;
}

static int chainLoad(FILE *f)
{
	char line[CONFIG_LINE_MAX];
	if (!chainList && !(chainList = (chainEntry *)_mem2_calloc(CHAIN_MAX, sizeof *chainList)))
		return 0;
	while (chainN < CHAIN_MAX && chainLine(f, line, sizeof line)) {
		auto *e = &chainList[chainN];
		char *tok = strtok(line, " \t");
		e->input[0] = 0;
		e->state[0] = 0;
		e->discprompt[0] = 0;
		e->nset = 0;
		e->smbBench = 0;
		e->vbl = tok ? strtoul(tok, NULL, 10) : 0;
		if (!e->vbl)
			continue;
		while ((tok = strtok(NULL, " \t"))) {
			if (!strncasecmp(tok, "State=", 6))   /* start from a save state (statetool.cpp) */
				snprintf(e->state, sizeof e->state, "%s", tok + 6);
			else if (!strncasecmp(tok, "DiscPrompt=", 11))   /* the disc change prompt's keys: "R.A" (disc_change.h) */
				snprintf(e->discprompt, sizeof e->discprompt, "%s", tok + 11);
			else if (!strncasecmp(tok, "SmbBench=", 9))
				e->smbBench = atoi(tok + 9);
			else if (strchr(tok, '=')) {
				if (e->nset < CHAIN_SETS)
					snprintf(e->set[e->nset++], sizeof e->set[0], "%s", tok);
			} else
				snprintf(e->input, sizeof e->input, "%s", tok);
		}
		if (!chainLine(f, e->path, sizeof e->path) || !chainLine(f, e->rom, sizeof e->rom))
			break;
		chainN++;
	}
	if (chainTooLong) {   /* the message is printed: no chain, rather than the games before the bad line */
		chainTooLong = false;
		chainN = 0;
		return 0;
	}
	/* The log belongs to this chain from here. A debug build starts it with its header again
	 * (perf_prof.c): the start-up's settings read already wrote it, so nothing later would, and
	 * lab runs had no "# version" line (2026-12-13, Docs/testing/PROBE_COST.md). */
	if (chainN && !PERF_PLAY) {
#ifdef PERF_PROF
		perf_log_restart();   /* log_restart (play_log.c): the writer truncates perf.log at its next write */
#else
		FILE *p = fopen(WS_ROOT "perf.log", "w");   /* release: no writer, no header; empty it here */
		if (p) fclose(p);
#endif
	}
	return chainN;
}

/* Set KEY to VALUE for this game, remembering what it was. Only the settings file's numeric
 * settings and the Players seats (Player1="key", Player2="" for Guest; per-Mii achievement
 * tests, scripts/chains/ach_players.txt): other string settings have no business differing
 * per game. */
/* Keys that were renamed: a file or chain line with the old name still sets the setting. In place,
 * so each new name is no longer than its old one. */
static void renamedKey(char *key)
{
	if (!strcmp(key, "SoundHwAccel"))	/* its name up to 5.13.1 */
		strcpy(key, "SoundDriver");
}

static char chainSeatSaved[PLAYERS_SEATS][256];   /* the seats before the chain's first seat setting */
static bool chainSeatsKept;

static void chainOverride(char *kv, bool remember)
{
	char key[32], *val;
	unsigned i;
	snprintf(key, sizeof key, "%s", kv);
	val = strchr(key, '=');
	if (!val)
		return;
	*val++ = 0;
	renamedKey(key);
	for (i = 0; i < sizeof(OPTIONS) / sizeof(OPTIONS[0]); i++) {
		if (OPTIONS[i].value && !strcmp(OPTIONS[i].key, key) && OPTIONS[i].max == CONFIG_STRING_TYPE &&
		    OPTIONS[i].value >= playerSeat[0] && OPTIONS[i].value <= playerSeat[PLAYERS_SEATS - 1]) {
			if (!chainSeatsKept) {   /* chainStart puts them back before the next game */
				memcpy(chainSeatSaved, playerSeat, sizeof playerSeat);
				chainSeatsKept = true;
			}
			char seat[PLAYERS_KEY + 2];
			if (val[0] == '"' && val[1] == '#') {   /* "#2": the console's second Mii, for a run on a Wii whose Miis are not known beforehand */
				snprintf(seat, sizeof seat, "\"%s\"", players_key_nth((unsigned)atoi(val + 2)));
				val = seat;
			}
			setOption(key, val);
			return;
		}
		if (!OPTIONS[i].value || strcmp(OPTIONS[i].key, key) || OPTIONS[i].max == CONFIG_STRING_TYPE)
			continue;
		if (remember && chainSavedN < (int)(sizeof chainSaved / sizeof chainSaved[0])) {
			chainSaved[chainSavedN].value = OPTIONS[i].value;
			chainSaved[chainSavedN].orig = *OPTIONS[i].value;
			chainSavedN++;
		}
		setOption(key, val);
		return;
	}
}

/* Loading the game reads the settings file again (loadSeparatelySetting), which put back
 * every setting of this game's line that the file also names -- PadAutoAssign, which the
 * staged settings of a scripted run always set, was silently undone. So they are applied
 * again after it. The originals were saved the first time. */
static void chainReapply(void)
{
	int k;
	if (chainI < chainN)
		for (k = 0; k < chainList[chainI].nset; k++)
			chainOverride(chainList[chainI].set[k], false);
}

static void chainStart(int i)
{
	int k;
	/* Undo the last game's settings, newest first, then apply this one's. */
	while (chainSavedN > 0) {
		chainSavedN--;
		*chainSaved[chainSavedN].value = chainSaved[chainSavedN].orig;
	}
	if (chainSeatsKept)
		memcpy(playerSeat, chainSeatSaved, sizeof playerSeat);
	for (k = 0; k < chainList[i].nset; k++)
		chainOverride(chainList[i].set[k], true);
	mcd_track_begin();
	snprintf(AutobootPath, sizeof AutobootPath, "%s", chainList[i].path);
	snprintf(AutobootROM, sizeof AutobootROM, "%s", chainList[i].rom);
	chain_stop_vbl = chainList[i].vbl;
	chainDeadline = gettime() + millisecs_to_ticks((u64)((chainList[i].vbl * CHAIN_DEADLINE_SLACK / 59.94 + CHAIN_DEADLINE_BOOT_SECS) * 1000));
	AutobootSmbBench = chainList[i].smbBench;
	chainVramDumped = false;
	chain_fill_wait = 0;
	frame_counter = 0;
	hb_phase("chain start", chainList[i].path);
	/* stdout: the HBC agent keeps the end of it for `hbc.py lastlog` after a crash or hang */
	printf("chain %d/%d: %s, %u vblanks\n", i + 1, chainN, chainList[i].rom, (unsigned)chainList[i].vbl);
	autoinput_reset(chainList[i].input);
	if (chainList[i].state[0])   /* load it once the game has booted: its first vblank */
		statetool_request(2, chainList[i].state, 1, 0);
	Autoboot = true;
}

/* The end of a game that ran: what it had in VRAM, the state hashes, the timeline, the report. n is its
 * number in the run (a chain's step, 1 for a single run). */
static void gameEndReport(int n)
{
	FILE *f;
	/* What the game had in VRAM at the end: scripts/chain_table.py turns it into a
	 * picture, which is how a table row says what the numbers were measured on. */
	char vp[40];
	if (!chainVramDumped && psxVuw && ws_pathf(vp, sizeof vp, WS_ROOT "vram_%02d.bin", n) && (f = fopen(vp, "wb"))) {
		screenshot_sync_vram();
		fwrite(psxVuw, 2, 1024 * 512, f);
		fclose(f);
	}
	perf_state_log(n);   /* perf.log "state:": guest RAM and VRAM hashes */
	perf_stack_log("game end");
	perf_vtl_flush(n);   /* the per-vblank timeline: vtl_NN.bin */
	perf_report();
	perf_share_lists();
	log_sync();          /* the log writer's queue (play_log.c): the game's logs are on the card now */
}

/* The end of the run, after its last game: back to the Homebrew Channel (a lab run sends its results first)
 * or power off. Shared by the end of a chain and of a single run (lab_game_exit). */
static void runExit(void)
{
	chain_stop_vbl = 0;
	autoinput_reset(NULL);   /* closes a recording ("record"), before the card is unmounted */
	play_session_end("chain_end");   /* the play build's queued logs, before the unmount */
#ifdef HW_RVL
	smb_shutdown();   /* log off from the share before every way out below */
#endif
	/* Unmount first: a Wii that powers off with the FAT cache dirty loses the log. */
	if (lab_active()) {   /* send the results, then back to the Homebrew Channel for the next test */
		hb_phase("lab report", "");
		lab_report();
		hb_phase("exit", "lab");
		net_deinit();
		fatUnmount("sd");
		exit(0);
	}
	if (achievements_bench_hbc_return()) {
		fatUnmount("sd");
		exit(0);
	}
	fatUnmount("sd");
	SYS_ResetSystem(SYS_POWEROFF, 0, 0);
}

/* A chained game has come back from go(). Close its section of the log and start the
 * next one; after the last, power off. Returns true when there is another game to boot. */
static bool chainNext(void)
{
	FILE *f;
	if (!chainN)
		return false;
	/* frame_counter is zero only when the game never ran -- a missing file, most often --
	 * and then g_perf still holds the previous game, so no report. */
	if (frame_counter) {
		gameEndReport(chainI + 1);
	} else {
		log_files_dirty();   /* tty.log says why it never ran; no later report writes it when it is the last game */
		log_sync();
	}
	discChange_logSummary();   /* its own line of this game's section, before the end marker */
	f = perf_log_open();
	if (f) {
		achievements_bench_chain_end(f, chainList[chainI].input[0] != 0);
		char sets[CHAIN_SETS * 32 + 8] = "";
		int k;
		for (k = 0; k < chainList[chainI].nset; k++) {
			strcat(sets, k ? "," : " set=");
			strcat(sets, chainList[chainI].set[k]);
		}
		char when[32];
		perf_datetime(when, sizeof when);
		when[10] = 'T';   /* one token: at=2026-09-28T19:50:01 */
		fprintf(f, "=== chain %d/%d end vblanks=%u%s at=%s rom=%s ===\n", chainI + 1, chainN,
			(unsigned)frame_counter, sets, when, chainList[chainI].rom);
		perf_log_close(f);
	}
	mcd_track_delete();   /* the memory cards this game used */
	hb_phase("chain end", chainList[chainI].path);
	if (++chainI < chainN) {
		chainStart(chainI);
		return true;
	}
	runExit();
	return false;
}

/* A lab run with no game (a menu walk: scripts/wii_run.py --menu): the input script is over.
 * Write what the walk did to sd:/wiistation/menu.log, send the results and go back to HBC, as
 * the end of a chain does. Called by MenuContext::isRunning(); does not return. */
void lab_menu_exit(const char *report)
{
	FILE *f = fopen(WS_ROOT "menu.log", "w");
	if (f) {
		fprintf(f, "%s\n", report);
		fclose(f);
	}
	hb_phase("lab menu report", report);
	autoinput_reset(NULL);
	log_sync();   /* perf.log and the rest from the log writer's queue (play_log.c): on the card before lab_report sends them */
	lab_report();
	if (hasLoadedISO)   /* a walk that loaded a game: close it (its files, the card's saves) before the unmount */
		SysClose();
	hb_phase("exit", "lab");
#ifdef HW_RVL
	smb_shutdown();
#endif
	net_deinit();
	fatUnmount("sd");
	exit(0);
}

/* A single run (a two-line autoboot.txt, scripts/wii_run.py --single) has reached the script's "labend" vblank
 * and the game is stopped: end the run as the last game of a chain ends it (gameEndReport, runExit: results to
 * the PC and back to HBC on a lab run, power off otherwise). Called by MenuContext::isRunning(); does not return. */
void lab_game_exit(void)
{
	if (frame_counter)
		gameEndReport(1);
	discChange_logSummary();
	hb_phase("single run end", "");
	runExit();
}

int main(int argc, char *argv[])
{
	/* INITIALIZE */
#ifdef HW_RVL
	boot_guard_start();   /* a hang from here to the menu goes back to HBC by itself, with its stage */
	/* a game is "FOLDER ROM"; KEY=VALUE arguments alone are settings (loadSettings) */
	if(argc > 2 && argv[1] != NULL && argv[2] != NULL && !strchr(argv[1], '=') && !strchr(argv[2], '='))
	{
		Autoboot = true;
		snprintf(AutobootPath, sizeof(AutobootPath), "%s", argv[1]);
		snprintf(AutobootROM, sizeof(AutobootROM), "%s", argv[2]);
	}
	else
	{
		Autoboot = false;
		memset(AutobootPath, 0, sizeof(AutobootPath));
		memset(AutobootROM, 0, sizeof(AutobootROM));
	}

		boot_guard_stage("L2Enhance");
		L2Enhance();

		boot_guard_stage("IOS reload");
        u32 ios = IOS_GetVersion();

        if(!SupportedIOS(ios))
        {
            IOS_ReloadIOS(58);
        }

	#endif

#ifdef HW_RVL
	boot_guard_stage("MEM2 and controllers");
#endif
	gx_init_mem2();
#ifdef POISON_HEAP
	heap_poison(0xA5C3E1F7);   /* a debug test: no read of memory WiiStation never wrote (mem2_manager.c) */
#endif

	control_info_init(); //Perform controller auto assignment at least once at startup.

	/* before loadSettings: its handleConfigPair() cuts every argument at its '=' in place, so
	 * "lab=HOST:PORT" read afterwards was only "lab" and lab mode never started on a Wii */
	lab_args(argc, argv);
#ifdef HW_RVL
	/* Before loadSettings: its usb: mount starts libogc's USB (USB_Initialize), which opens
	 * /dev/usb/hid and keeps it, and IOS gives that device to one opener only: HIDInit then
	 * failed with -4 and no USB pad was ever read (bench Wii, 5.14.0, libogc 2 and 3 alike).
	 * libogc carries on without its HID handle; USB storage is on /dev/usb/ven. The IOS is
	 * the one now running, after the reload above. */
	boot_guard_stage("HIDInit");
	HIDInit(IOS_GetVersion());
	boot_guard_stage("settings (SD/USB mount)");
#endif
	loadSettings(argc, argv);
	perf_stack_log("settings");
#ifdef HW_RVL
	boot_guard_stage("lab");
#endif

	/* A Wii on the bench (scripts/wii_lab.py): "lab=HOST:PORT" from wiiload fetches this
	 * run's files -- autoboot.txt among them -- before it is read, and a crash goes back
	 * to the Homebrew Channel after 10 s instead of waiting for a button. */
	if (lab_active()) {
		__exception_setreload(10);
		if (lab_fetch() < 0) {   /* no PC to drive it: back to HBC, not to a menu no one is at */
			net_deinit();
			fatUnmount("sd");
			exit(0);
		}
		/* loadSettings() above read the last run's settings.ini; this run's came with the
		 * files. Games read it again when they load, but what is decided before that -- the
		 * share (init_network_thread below) -- needs it now. lab_settings.ini replaces
		 * the player's settings, not adds to them. */
		loadGlobalSettings();
	}

	rememberFileSettings();   /* what the boot read is the file's: the base for unsaved changes */

	/* Test automation: a bare .dol booted by Dolphin gets no loader argv, so
	 * sd:/wiistation/autoboot.txt -- two lines, the ISO's directory and its
	 * filename -- stands in for argv[1]/argv[2] and boots straight into the
	 * game with no menu input. Delete the file to boot to the menu as usual.
	 * A first line of just "BIOS" runs the BIOS shell instead (the menu's
	 * "Execute Bios"), for testing the shell's own screens.
	 * Read here rather than in main()'s argv block because the SD card is
	 * only mounted once loadSettings() has run. */
	if (!Autoboot) {
		FILE *ab = fopen(WS_ROOT "autoboot.txt", "r");
		if (ab) {
			if (fgets(AutobootPath, sizeof(AutobootPath), ab)) {
				AutobootPath[strcspn(AutobootPath, "\r\n")] = 0;
				if (strcasecmp(AutobootPath, "BIOS") == 0) {
					AutobootBios = true;
					Autoboot = true;
				} else if (strcasecmp(AutobootPath, "CHAIN") == 0) {
					if (chainLoad(ab))
						chainStart(0);
					else
						AutobootPath[0] = 0;
				} else if (fgets(AutobootROM, sizeof(AutobootROM), ab)) {
					AutobootROM[strcspn(AutobootROM, "\r\n")] = 0;
					Autoboot = AutobootPath[0] && AutobootROM[0];
				}
			}
			fclose(ab);
			/* wii_lab.py sends autoboot.txt with every run; left on the card, the next
			 * start from the Homebrew Channel ran the lab's chain instead of the menu */
			if (lab_active())
				remove(WS_ROOT "autoboot.txt");
		}
	}

	/* Read autoinput.txt now that the card is mounted, whatever started the run (argv, autoboot.txt, BIOS):
	 * control_info_init looked for it before the mount, found nothing and never looks again. A chain gave its
	 * first game that game's own script already (chainStart); the menu reads the file itself (isRunning). */
	if (Autoboot && !chainN)
		autoinput_reset(WS_ROOT "autoinput.txt");

	#ifdef HW_RVL
	perf_stack_log("hid");
#ifdef PERF_PROF
	{	/* the USB pad reader: 9 = running, otherwise where HIDInit stopped (KernelHID.c) */
		char l[96];
		snprintf(l, sizeof l, "hid: init stage %d, value %d (0x%x), ios %d\n",
			hid_init_stage, hid_init_ret, (unsigned)hid_init_ret, (int)IOS_GetVersion());
		perf_tty(l);
	}
#endif

	#endif // HW_RVL

#ifdef HW_RVL
	boot_guard_stage("language and menu");
#endif
	LoadLanguage();
	ChangeLanguage();

	unsigned long long menuT0 = perf_now_us();
	MenuContext *menu = new MenuContext(vmode);
	perf_menu_init_us(perf_now_us() - menuT0);
	perf_stack_log("menu");
	VIDEO_SetPostRetraceCallback (ScanPADSandReset);

	/* The Homebrew Channel's agent (hbc_home.c): after lab mode, which starts the network
	 * itself, and before the SMB thread below, which waits for the agent's start-up. And
	 * after the menu's VIDEO_Init() (GraphicsGX.cpp), which clears the post-retrace callback:
	 * the agent's frame pacing (`hbc.py status`) wraps the callback set just above. */
#ifdef HW_RVL
	boot_guard_stage("HBC agent");
#endif
	hbc_home_start();
#ifdef HW_RVL
	boot_guard_done();   /* the agent's hang watchdog from here (armed at the menu's first frame) */
#endif
	perf_stack_log("agent");
	hb_start();
	hb_phase("menu", "start-up");
	perf_log_begin();

#ifndef WII
	DVD_Init();
#endif

#ifdef DEBUGON
	/* The GDB stub can also run over TCP, on port 2828, which needs the network up
	 * before this point. USB Gecko is used instead because it works before the
	 * network does, and a hang in the network stack is one of the things worth
	 * attaching a debugger to. */
	//DEBUG_Init(GDBSTUB_DEVICE_TCP,GDBSTUB_DEF_TCPPORT);
	DEBUG_Init(GDBSTUB_DEVICE_USB, 1);
	_break();
#endif

	// Start up AESND (inited here because its used in SPU and CD)
	//AESND_Init();

#ifdef HW_RVL
	// Initialize the network if the user has specified something in their SMB settings
	if(strlen(&smbShareName[0]) && strlen(&smbIpAddr[0])) {
	  init_network_thread();
  }
#if PERF_PROF_NETWAIT
	/* Two seconds, on this thread, before the menu: the network thread is suspended for
	 * the whole of a game, so it is not a place a measurement can finish. */
	net_wait_measure();
#endif
#endif

	if(Autoboot)
	{
		do
			menu->Autoboot();
		while (chainNext());
		Autoboot = false;
	}
	/* An autoboot opens no page before its game (MenuContext's constructor), and one that started nothing (no such
	 * game, a file that cannot be loaded) may have opened none since: the menu loop would draw a black screen. */
	if (!menu->shownFrame())
		menu->setActiveFrame(MenuContext::FRAME_MAIN);

	while (menu->isRunning()) {}

	// Shut down AESND
	//AESND_Reset();

	#ifdef HW_RVL
	HIDClose(1);
	#endif // HW_RVL

    menu::IplFont obj = menu::IplFont::getInstance();
	delete &obj;

	delete menu;

	ReleaseLanguage();

	return 0;
}

void psxCpuInit()
{
	psxCpuSelect();

    psxCpu->Init();
}

void biosFileInit()
{
	biosFile_dir = &biosDir_libfat_Default;
	if (biosDevice != BIOSDEVICE_HLE) {
		Config.HLE = BIOS_USER_DEFINED;
		biosFile_dir = (biosDevice == BIOSDEVICE_SD) ? &biosDir_libfat_Default : &biosDir_libfat_USB;
	} else {
		Config.HLE = BIOS_HLE;
	}

	// Even in HLE mode, the corresponding BIOS file needs to be loaded for games
	// that have modified the BIOS font library
	biosFile_readFile  = fileBrowser_libfat_readFile;
	biosFile_open      = fileBrowser_libfat_open;
	biosFile_init      = fileBrowser_libfat_init;
	biosFile_deinit    = fileBrowser_libfat_deinit;
	if (biosFile) {
		free(biosFile);
 	}
	biosFile = (fileBrowser_file*)memalign(32,sizeof(fileBrowser_file));
	memcpy(biosFile,biosFile_dir,sizeof(fileBrowser_file));
	{
		size_t used = strlen(biosFile->name);
		size_t avail = (used < sizeof(biosFile->name)) ? sizeof(biosFile->name) - used - 1 : 0;
		const char *tail = GetGameBios(biosFile->name, filenameFromAbsPath(isoFile.name));
		if (avail > 0 && tail && tail[0])
			snprintf(biosFile->name + used, avail + 1, "%s", tail);
	}
	biosFile_init(biosFile);  //initialize the bios device (it might not be the same as ISO device)
}

/* The Game file of this game: one file per CD-ROM ID, with every type's Game slot. */
static bool writeGameButtons(const char* dev)
{
	char path[256];
	FILE* f;
	if (!CdromId[0] || !button_game_path(path, sizeof path, dev, CdromId, 0))
		return false;
	ws_mkdirs(path);
	f = fopen(path, "wb");
	if (!f)
		return false;
	for (int i = 0; i < num_controller_t; i++)
		save_game_slot(f, controller_ts[i]);
	fclose(f);
	return true;
}

/* The one Save of the button mappings: every type's four slot files and this game's Game file,
 * on dev. Every write is tried. Returns 1 when all were written, 2 when the slot files were
 * written but no game is loaded (so there is no Game file), 0 when a write failed. Every Save
 * goes through here. */
int saveButtonConfigs(const char* dev)
{
	char path[256];
	bool slotsOk = buttonDeviceReady(dev);
	buttonDevice = dev;
	for (int i = 0; slotsOk && i < num_controller_t; i++) {
		controller_t* c = controller_ts[i];
		FILE* f = NULL;
		if (button_slot_path(path, sizeof path, dev, c->identifier, 0)) {
			ws_mkdirs(path);
			f = fopen(path, "wb");
		}
		if (!f) {
			slotsOk = false;
			break;
		}
		save_configurations(f, c);
		fclose(f);
	}
	if (!CdromId[0])
		return slotsOk ? 2 : 0;
	bool gameOk = writeGameButtons(dev);
	return slotsOk && gameOk ? 1 : 0;
}

/* The Game file of the game that starts: the device the buttons are read from first, then the
 * other. The old name (<CdromId>.btn beside the slot files) is read when the new one is missing. */
static FILE* openGameButtons(void)
{
	char path[256];
	if (!CdromId[0])
		return NULL;
	for (int d = 0; d < 2; d++) {
		const char* dev = d == 0 ? buttonDevice : button_other_device(buttonDevice);
		if (!buttonDeviceReady(dev) || !button_game_read(path, sizeof path, dev, CdromId, buttonFileExists))
			continue;
		FILE* f = fopen(path, "rb");
		if (f)
			return f;
	}
	return NULL;
}

/* At each game start, every controller's Game slot is the game's own, or the default when the
 * game has no file (so the menu's Game slot shows this game's). Auto Load Slot = Auto copies it
 * to the mapping. Once per game start, not per frame. */
static void loadGameButtons(void)
{
	FILE* f = openGameButtons();
	bool loaded = f != NULL;
	for (int i = 0; loaded && i < num_controller_t; i++)
		loaded = load_game_slot(f, controller_ts[i]);
	if (f)
		fclose(f);
	for (int i = 0; i < num_controller_t; i++) {
		controller_t* c = controller_ts[i];
		if (!loaded)
			memcpy(&c->config_slot[CONTROLLER_GAME_SLOT], &c->config_slot[CONTROLLER_DEFAULT_SLOT], sizeof(controller_config_t));
		/* Auto: this game's mapping, or the default when it has none -- never the previous game's.
		 * Default: the user's default (the built-in mapping until Save on Default overwrites it). */
		if (loadButtonSlot == LOADBUTTON_AUTO)
			for (int j = 0; j < 4; j++)
				memcpy(&c->config[j], &c->config_slot[CONTROLLER_GAME_SLOT], sizeof(controller_config_t));
		else if (loadButtonSlot == LOADBUTTON_DEFAULT)
			for (int j = 0; j < 4; j++)
				memcpy(&c->config[j], &c->config_slot[CONTROLLER_DEFAULT_SLOT], sizeof(controller_config_t));
	}
}

/* One settings file read over the settings: settings.ini, settings/<CD-ROM ID>.ini */
static bool loadSeparatelySettingItem(const char* settingPathBuf)
{
    struct stat s;
    fileBrowser_file* configFile_file;
    recover_save(settingPathBuf);
    if (stat(settingPathBuf, &s))
    {
        return false;
    }

    configFile_file = settingPathBuf[0] == 'u' ? &saveDir_libfat_USB : &saveDir_libfat_Default;
    int (*configFile_init)(fileBrowser_file*) = fileBrowser_libfat_init;
    if (configFile_init(configFile_file)) {        //only if device initialized ok
        FILE* f = fopen( settingPathBuf, "r" );   //attempt to open file
        if (f) {
            readSettingsIni(f);
            fclose(f);
#ifdef PERF_PROF
            perf_log_begin();   /* before the game's first go(), which would start the log anew */
            if ((f = perf_log_open())) {   /* which file a game start read */
                fprintf(f, "settings: %s\n", settingPathBuf);
                perf_log_close(f);
            }
#endif
            return true;
        }
    }
    return false;
}

static void loadSeparatelySetting()
{
    // The menu's unsaved changes survive the reads below (setOption skips them).
    keepUnsavedSettings();

    // The defaults, settings.ini, then the game's own file (Save Settings -> This Game) on top:
    // it holds only what differs, so a change to settings.ini reaches every game.
    loadGlobalSettings();
    loadGameDefaults();
    loadGameSettings(gameSettingsFile(true));
    rememberFileSettings();
    chainReapply();   /* a chained game's own settings win over the file */

    // If the Auto Load Slot differs from the one whose mapping is loaded, reload the key mapping.
    // Compared with mappingSlot: the menu's value may have survived the read above.
    if (mappingSlot != loadButtonSlot)
    {
        mappingSlot = loadButtonSlot;
        // The set of the device it was last read from (buttonDevice): never a mix of USB and SD
        loadControllerMapping(buttonDevice);
    }

    loadGameButtons();   /* the Game slot of the button mappings: this game's, and Auto applies it */

    Config.pR3000Fix = 0;
    Config.Cpu = dynacore;

    // Init biosFile pointers and stuff
    biosFileInit();

    // FORCE NTSC
    if(forceNTSC == FORCENTSC_ENABLE)
    {
        Config.PsxType = PSX_TYPE_NTSC;
    }
    else
    {
        CheckPsxType();
    }
    psxResetRcntRate();

    extern bool lightrec_mmap_inited;
    if (Config.Cpu == DYNACORE_DYNAREC && !lightrec_mmap_inited) // Lightrec
    {
        psxMemInit();
    }
    psxCpuInit();
    needInitCpu = true;

    // Setting the following values in OpenPlugins is incorrect because the CdromId has not been obtained yet
    // Only after Apply_Hacks_Cdrom was executed , dwActFixes and iUseDither set the correct values
    // Setting variables directly in the GPU is not good......
    extern uint32_t dwActFixes;
    extern int iUseDither;
    dwActFixes = Config.hacks.dwActFixes;
    iUseDither = useDithering;

    // The settings that act only through a call, as loadSettings and the menu make it: a game's
    // own file (or a settings.ini changed since boot) set them, and nothing else would apply them.
    Config.Xa = xaDisabled;
    Config.Cdda = cddaDisabled;
    setSpuInterpolation(spuInterpolation);
    setSpuTempo(soundTempo);
    setSpuReverb(soundReverb);
    VIDEO_SetTrapFilter(trapFilter);
    applyVideoGamma();
    syncFrameLimit();

    // Set Gpu Plugin
    setGpuPlugin();
    if (gpuPtr == &oldSoftGpu)   /* Soft Fast took SkipFrames when SysInit opened it */
        gpuPtr->setframelimit(0);
}

// loadISOSwapDisc puts an image in the drive as a disc change. pbpDisc >= 0 names the disc inside a multi-disc
// PBP (the disc change prompt knows it); -1 lets the file name decide.
int loadISOSwapDisc(fileBrowser_file* file, int pbpDisc) {
	const fileBrowser_file previous = isoFile;           /* kept: a swap to a missing image must not strand the game */
	const unsigned previousDisc = cdrIsoMultidiskSelect;
	char previousId[sizeof CdromId];
	memcpy(previousId, CdromId, sizeof previousId);
	char previousPath[FILE_BROWSER_MAX_PATH_LEN];
	snprintf(previousPath, sizeof previousPath, "%s", CdromGetGamePath());

	/* A multi-disc PBP holds every disc in one file. Without a named disc, picking the file that is in the
	 * drive moves to its next disc (handlepbp wraps past the last to disc 1); another file starts at its
	 * disc 1. Before, every PBP opened disc 1, so discs 2+ were unreachable. */
	if (pbpDisc >= 0)
		cdrIsoMultidiskSelect = pbpDisc;
	else
		cdrIsoMultidiskSelect = !strcmp(isoFile.name, file->name) ? cdrIsoMultidiskSelect + 1 : 0;

  // Refresh file pointers
	memset(&isoFile, 0, sizeof(fileBrowser_file));
	memset(&cddaFile, 0, sizeof(fileBrowser_file));
	memset(&subFile, 0, sizeof(fileBrowser_file));

	memcpy(&isoFile, file, sizeof(fileBrowser_file) );

    CdromId[0] = '\0';
    CdromLabel[0] = '\0';

	SetIsoFile(&file->name[0]);
	CdromSetGamePath(file->name);   /* the new disc's own file: its serial is the name rule's input */

	if (ReloadCdromPlugin() < 0 || CDR_open() < 0) {
		/* The new image is missing or damaged: put the old disc back, so the game goes on from it */
		isoFile = previous;
		cdrIsoMultidiskSelect = previousDisc;
		SetIsoFile(&isoFile.name[0]);
		memcpy(CdromId, previousId, sizeof previousId);
		CdromSetGamePath(previousPath);
		if (ReloadCdromPlugin() < 0 || CDR_open() < 0)
			achievements_close();   /* not even the old one opens: nothing left to earn on */
		perf_event("disc", perf_vblank_now(), "swap ok=0 id=%s file=%s\n", CdromId[0] ? CdromId : "-", file->name);
		return -1;
	}
	/* Official mode keeps the set through the swap if the disc is the same game's; a Local set
	 * names one disc and closes. Before the game reads the new disc. */
	if (CdromReadId() != 0)   /* the new disc's serial now (ISO Info, a Local set); the lid close reads it again */
		CdromId[0] = '\0';
	achievements_change_media(isoFile.name, CdromId);
	cheats_disc_change(CdromId);   /* each disc has its own serial: its own cheat file */

	SetCdOpenCaseTime(time(NULL) + 2);
	LidInterrupt();
	perf_event("disc", perf_vblank_now(), "swap ok=1 id=%s disc=%u/%u file=%s\n", CdromId[0] ? CdromId : "-",
		cdrIsoMultidiskCount > 1 ? (unsigned)cdrIsoMultidiskSelect + 1 : 1u, cdrIsoMultidiskCount ? cdrIsoMultidiskCount : 1u,
		isoFile.name);   /* disc n/of: a multi-disc PBP's, else 1/1 */

	return 0;
}

// loadISOSwap: the menu's Swap CD, a test script's swap.
int loadISOSwap(fileBrowser_file* file) {
	return loadISOSwapDisc(file, -1);
}


// loadISO loads an ISO, resets the system and loads the save.
int loadISO(fileBrowser_file* picked)
{
	// An .m3u playlist boots its first disc and keeps its discs for the disc change prompt. A playlist that does
	// not resolve is refused here, before the game that runs is closed. The caller's entry keeps the playlist's name.
	fileBrowser_file disc1 = *picked;
	fileBrowser_file* file = &disc1;
	int rc = fileBrowser_waitForShare(picked->name);   /* a game on the share, right after boot */
	if (rc)
		return rc;
	rc = discChange_openPlaylist(file);
	if (rc < 0)
		return rc;

	// Refresh file pointers
	memset(&isoFile, 0, sizeof(fileBrowser_file));
	memset(&cddaFile, 0, sizeof(fileBrowser_file));
	memset(&subFile, 0, sizeof(fileBrowser_file));

	memcpy(&isoFile, file, sizeof(fileBrowser_file) );
	CdromSetGamePath(picked->name);   /* the id's name rule sees the file the explorer listed (the .m3u itself) */
	hb_phase("load: close the last game", "");

	if(hasLoadedISO || executedBios) {
		SysClose();
		hasLoadedISO = FALSE;
		perf_mem_closed();   /* debug builds: perf.log "gameclose:", the same after every game */
	}
	/* The last game is closed: its serial goes with it. A disc that then fails to open or read must not
	 * inherit it (per-game settings, cards, achievements, perf.log's cdrom=). */
	CdromId[0] = '\0';
	CdromLabel[0] = '\0';
	needInitCpu = false;
	cdrIsoMultidiskSelect = chainDisc > 1 ? chainDisc - 1 : 0;   /* a multi-disc PBP boots disc 1 unless a chain line says Disc= */
	hb_phase("load: SysInit (opens the image)", isoFile.name);
	if(SysInit() < 0)
		return -1;
	hasLoadedISO = TRUE;
	hb_phase("load: CheckCdrom", isoFile.name);

	char *tempStr = &file->name[0];
	bool isExe = cd_is_exe(tempStr) != 0;		/* by extension: strstr matched "Tools.exe/Game.cue" too */
	/* A PS-X EXE has no disc ID: no per-game settings file, and not the last game's.
	 * It needs loadSeparatelySetting() as a disc does: that makes the CPU core
	 * (psxCpuInit), the BIOS file's reader and the chain line's settings. Without it,
	 * Lightrec ran on a NULL state (2026-10-01: every EXE stopped at its first block). */
	if (isExe)
		CdromId[0] = '\0';
	else
		CheckCdrom();
	play_session_begin(CdromId, isoFile.name);   /* the play build's play.log (play_log.c) */

	gpu_t *oldGpuPtr = gpuPtr;

	loadSeparatelySetting();

	gpu_t *newGpuPtr = gpuPtr;
	if (newGpuPtr != oldGpuPtr)
	{
		// Gpu Plugin changed
		oldGpuPtr->shutdown();
		oldGpuPtr->close();
		newGpuPtr->init();
		newGpuPtr->open();
	}

	hb_phase("load: SysReset + LoadCdrom", isoFile.name);
	SysReset();
	if (isExe)
		Load(file);
	else
		LoadCdrom();
	hb_phase("load: memory cards and state", isoFile.name);
	ach_toast_clear();          /* a toast still queued from the last game */
	snprintf(achievementImage, sizeof achievementImage, "%s", isoFile.name);   /* Official mode hashes it */
	achievements_notify = ach_toast_push;
	achievements_players = ach_players_get;   /* Local mode: the seated Miis on connected pads earn (a Guest if none) */
	achievements_player_lookup = players_lookup;   /* the Official Mii's name, whichever seat it is on */
	achievements_load(CdromId); /* after settings and boot; a wrong/absent game ID rejects the set */
	achievements_bench_isolate_cards();
	cheats_game_load(CdromId);   /* the game's .cht file and the cheats that are on (src/features/cheats) */

	/* Both of this game's cards, with Memcard Autosave off too: that setting is about the write (PlayGame_run). The Game Loaded box says what was found; a card that
	 * could not be read gets a notice in the game too, as an autoboot shows no box. */
	cardLoadText = cardLoadError = cardsJoinNote = NULL;
	int msg = mcd_load_all();
	if (msg == MCD_MSG_LOADED)
		cardLoadText = mcd_message(MCD_MSG_FOUND);
	else if (msg != MCD_MSG_NOT_FOUND)   /* a card could not be read */
		cardLoadError = mcd_message(msg);
	if (const char *joined = mcd_join_message()) {   /* the discs' old cards: under the line above */
		static char text[160];
		snprintf(text, sizeof text, "%s%s\n", cardLoadText ? cardLoadText : "", joined);
		cardLoadText = text;
		if (Autoboot)
			cardsJoinNote = joined;   /* no box: a notice in the game */
	}
	cardsUnread = mcd_unreadable;

	return 0;
}

void setOption(char* key, char* valuePointer){
	bool isString = valuePointer[0] == '"';
	renamedKey(key);
	char value = 0;

	if(isString)
		valuePointer = config_unquote(valuePointer);
	else
		value = atoi(valuePointer);

	for(unsigned int i=0; i<sizeof(OPTIONS)/sizeof(OPTIONS[0]); i++){
		if(OPTIONS[i].value && !strcmp(OPTIONS[i].key, key)){   /* a section row has no value */
			if (settingKeep[i])   /* an unsaved menu change: the read leaves it */
				break;
			if (readingShareOnly && !isShareKey(key))   /* labShareFromCard */
				break;
			if (seatsIgnored && isSeat(i))   /* players.ini's old Player1= ... lines are ignored: the seats are settings.ini's */
				break;
			if (readingFile && !settingStored(key, readingGameFile))   /* not this file's to set */
				break;
			if(isString) {
				if(OPTIONS[i].max == CONFIG_STRING_TYPE) {
					strncpy(OPTIONS[i].value, valuePointer,
					        CONFIG_STRING_SIZE-1);
					settingRead[i] |= countingReads;
				}
			} else if(value >= OPTIONS[i].min && value <= OPTIONS[i].max) {
				*OPTIONS[i].value = value;
				settingRead[i] |= countingReads;
			}
			break;
		}
	}
}

void handleConfigPair(char* kv){
	/* A line with no separator holds no setting. A blank line is the common one, and it
	 * used to walk off the end of the buffer. */
	char* vs = config_split(kv);

	if(vs)
		setOption(kv, vs);
}

void readConfig(FILE* f){
	char line[CONFIG_LINE_MAX];
	bool limitOff = false;
	readingFile = true;
	while(config_getline(line, CONFIG_LINE_MAX, f)){   /* whole lines only: config_parse.h */
		char* l = config_line(line);   /* config_parse.h: blank, comment and [section] lines hold none */
		if(l){
			/* Files from before Frame Rate had Unlimited: "LimitFrames = 0" was the limit off */
			char* eq = strchr(l, '=');
			if(eq && !readingShareOnly && !strncmp(l, "LimitFrames", 11) && atoi(eq + 1) == 0)
				limitOff = true;
			handleConfigPair(l);
		}
	}
	readingFile = false;
	if(limitOff)
		frameRateMode = FRAMERATE_UNLIMITED;
}

/* players.ini, beside settings.ini on the boot device, holds the recent list, the Official Mii and
 * the account links. The seats are settings.ini's (Save Settings, isSeat); an old players.ini's
 * seat lines are read and ignored. The Players menu writes the file when it closes. */
static bool isPlayersRow(int i)
{
	if (!OPTIONS[i].value)
		return !strcmp(OPTIONS[i].key, "Players");
	return (OPTIONS[i].value >= playerSeat[0] && OPTIONS[i].value <= playerSeat[PLAYERS_SEATS - 1]) ||
	       OPTIONS[i].value == playersRecent || OPTIONS[i].value == playersOfficial;
}

static void readPlayers(void)
{
	char path[40];
	if (!ws_path(path, sizeof path, playersDev, WS_SUB_PLAYERS_INI))
		return;
	recover_save(path);
	FILE* f = fopen(path, "r");
	if (!f)
		return;
	seatsIgnored = true;
	readConfig(f);   /* PlayersRecent and PlayersOfficial; the seats are not read; the [Accounts] lines match no setting */
	seatsIgnored = false;
	rewind(f);
	char line[CONFIG_LINE_MAX];
	bool accounts = false;
	players_links_clear();
	while (config_getline(line, CONFIG_LINE_MAX, f)) {
		char* l = line + strspn(line, " \t");
		if (*l == '[')
			accounts = !strncmp(l, "[Accounts]", 10);
		else if (accounts && (l = config_line(l))) {
			char* v = config_split(l);
			if (v && *v == '"')
				players_link(l, config_unquote(v));
		}
	}
	playersLinksChanged = 0;
	fclose(f);
}

/* The Miis last seated (players_used), the Official Mii and the account links to players.ini,
 * when one changed since the file was read or written. The seats are not written here: they stay
 * unsaved until Save Settings writes them to settings.ini (a game load keeps them, settingKeep). */
bool writePlayers(void)
{
	char path[40], tmp[48];
	bool changed = playersLinksChanged;
	players_used();
	for (int i = 0; i < OPTION_COUNT; i++)
		changed |= isPlayersRow(i) && !isSeat(i) && settingUnsaved(i);
	if (!changed)
		return true;
	if (!ws_path(path, sizeof path, playersDev, WS_SUB_PLAYERS_INI))
		return false;
	FILE* f = ws_atomic_open(path, tmp, sizeof tmp);   /* a power cut keeps the old file */
	if (!f)
		return false;
	fprintf(f, "; WiiStation: the Miis last seated, the Official Mii and the accounts linked to Miis.\n"
	           "; The seats are in settings.ini (Save Settings). The Players menu writes this file.\n"
	           "; SETTINGS.md (Players) tells the keys.\n");
	for (int i = 0; i < OPTION_COUNT; i++)
		if (isPlayersRow(i) && OPTIONS[i].value && !isSeat(i))
			fprintf(f, "%s = \"%s\"\n", OPTIONS[i].key, OPTIONS[i].value);
	const char *key, *name;
	fprintf(f, "\n[Accounts]\n; A Mii's RetroAchievements account: achievements/ra/<name>.ini, \"*\" ra_account.ini\n");
	for (int i = 0; (key = players_link_at(i, &name)); i++)
		fprintf(f, "%s = \"%s\"\n", key, name);
	if (ws_atomic_commit(f, tmp, path))
		return false;   /* nothing is marked saved: the next save tries again */
	for (int i = 0; i < OPTION_COUNT; i++)
		if (isPlayersRow(i) && OPTIONS[i].value && !isSeat(i))
			settingRemember(i);
	playersLinksChanged = 0;
	return true;
}

/* seats: the [Players] section and its seats (settings.ini); a state's copy leaves them out. */
static void writeSettingLines(FILE* f, bool seats){
	fprintf(f, "; WiiStation settings. Write one \"key = value\" on each line.\n"
	           "; example_settings.ini and SETTINGS.md tell what each setting does.\n");
	for(int i=0; i<OPTION_COUNT; ++i){
		if(isPlayersRow(i) && !(seats && (OPTIONS[i].value ? isSeat(i) : true)))   /* the rest is players.ini's */
			continue;
		else if(!OPTIONS[i].value)   /* a section: its name and its comment */
			fprintf(f, "\n[%s]\n; %s\n", OPTIONS[i].key, OPTIONS[i].note);
		else if(!settingStored(OPTIONS[i].key, false))
			continue;
		else if(OPTIONS[i].max == CONFIG_STRING_TYPE)
			fprintf(f, "%s = \"%s\"\n", OPTIONS[i].key, OPTIONS[i].value);
		else
			fprintf(f, "%s = %d\n", OPTIONS[i].key, *OPTIONS[i].value);
	}
}

/* A save to a settings file. The caller calls settingsSaved() once the file is committed. */
void writeConfig(FILE* f){
	writeSettingLines(f, true);
}

/* settings.ini was written (writeConfig) and committed: from here the menu's values are the
 * file's, so none is unsaved. Not after a failed save: the changes stay unsaved. */
void settingsSaved(void){
	for (int i = 0; i < OPTION_COUNT; i++)
		settingRemember(i);
	settingBaseSet = true;
}

/* Save Settings > This Game: only the settings whose value differs from the global layer (the
 * defaults, then settings.ini, then the built-in game defaults, as a game start reads them), never a global-only one. The game
 * reads this file over that layer. How many settings it wrote; 0 leaves a file with only the
 * header comment, which still hides an old full .cfg of the game. */
int writeGameConfig(FILE* f){
	static SettingValues now, global;
	const char* section = NULL;
	int n = 0;
	settingsTake(&now);
	loadGlobalSettings();
	loadGameDefaults();   /* a built-in game default is the base too: Auto over CTR's 150% is saved */
	settingsTake(&global);
	settingsPut(&now);
	for (int i = 0; i < OPTION_COUNT; i++)   /* settingsPut leaves the seats, and settings.ini's were read */
		if (OPTIONS[i].value && isSeat(i) && now.str[i])
			strcpy(OPTIONS[i].value, now.str[i]);
	fprintf(f, "; WiiStation settings for one game: only what differs from settings.ini.\n"
	           "; The game reads settings.ini, then this file. SETTINGS.md tells what each setting does.\n");
	for (int i = 0; i < OPTION_COUNT; i++) {
		bool text = OPTIONS[i].max == CONFIG_STRING_TYPE;
		if (!OPTIONS[i].value) {
			section = OPTIONS[i].key;
			continue;
		}
		if (!settingStored(OPTIONS[i].key, true) ||
		    (text ? global.str[i] && !strcmp(OPTIONS[i].value, global.str[i]) : *OPTIONS[i].value == global.num[i]))
			continue;
		if (section)
			fprintf(f, "\n[%s]\n", section);
		section = NULL;
		if (text)
			fprintf(f, "%s = \"%s\"\n", OPTIONS[i].key, OPTIONS[i].value);
		else
			fprintf(f, "%s = %d\n", OPTIONS[i].key, *OPTIONS[i].value);
		n++;
	}
	return n;   /* the caller calls settingsSaved() once the file is committed */
}

/* The settings written into a save state: a copy, not a save, so the menu's changes stay unsaved. */
void writeConfigCopy(FILE* f){
	writeSettingLines(f, false);
}

/* Load Settings (the General tab): one settings file read over every setting it names, now, and
 * applied as boot applies them. dev "sd" or "usb": <dev>:/wiistation/settings.ini. NULL: this
 * game's own file as a game start reads it: the defaults, settings.ini, then the game's file
 * (gameSettingsFile) on top. The values read become the saved ones (nothing unsaved). The CPU
 * core and renderer are the caller's to apply (SettingsFrame.cpp: ApplyPluginSelection); the
 * BIOS, as at boot, at the next game start. False when there is no such file.
 * read: how many settings the file set (this game's: its own file's); changed: how many settings
 * differ from the ones in effect before, after all of it (the BIOS fallback to HLE included). */
extern "C" void VIDEO_SetTrapFilter(bool enable);
void applyVideoGamma(void);
bool loadSettingsNow(const char *dev, int *read, int *changed)
{
	static SettingValues before;
	char path[40];
	bool ok;
	settingsTake(&before);
	memset(settingRead, 0, sizeof settingRead);
	if (!dev) {
		const char* game = gameSettingsFile(true);
		ok = game != NULL;
		if (ok) {
			loadGlobalSettings();
			loadGameDefaults();
			countingReads = 1;
			loadGameSettings(game);
		}
	} else {
		countingReads = 1;
		ok = ws_path(path, sizeof path, dev, WS_SUB_SETTINGS_INI) && loadSeparatelySettingItem(path);
	}
	countingReads = 0;
	if (!ok)
		return false;
	rememberFileSettings();

	if (biosDevice != BIOSDEVICE_HLE && checkBiosExists((int)biosDevice) == FILE_BROWSER_ERROR_NO_FILE)
		biosDevice = BIOSDEVICE_HLE;
	Config.Xa = xaDisabled;
	Config.Cdda = cddaDisabled;
	syncFrameLimit();
	setSpuInterpolation(spuInterpolation);
	setSpuTempo(soundTempo);
	setSpuReverb(soundReverb);
	VIDEO_SetTrapFilter(trapFilter == TRAPFILTER_ENABLE);
	applyVideoGamma();
	*read = *changed = 0;
	for (int i = 0; i < OPTION_COUNT; i++) {
		if (!OPTIONS[i].value)
			continue;
		*read += settingRead[i];
		if (OPTIONS[i].max == CONFIG_STRING_TYPE ? before.str[i] && strcmp(OPTIONS[i].value, before.str[i])
		                                         : *OPTIONS[i].value != before.num[i])
			(*changed)++;
	}
	return true;
}

#if PERF_PLAY
/* The play build's play.log (play_log.c), at each start from the menu and each return to it:
 * the game's vblank and every numeric setting in force. String settings (folders, names,
 * logins) are left out. */
static void playLogGo(const char *what)
{
	FILE *f = perf_log_open();
	char when[32];
	unsigned i;
	if (!f)
		return;
	perf_datetime(when, sizeof when);
	fprintf(f, "play: %s at=%s vblank=%u game=%s", what, when, (unsigned)frame_counter, CdromId);
	if (!strcmp(what, "go")) {
		fprintf(f, " set:");
		for (i = 0; i < sizeof(OPTIONS) / sizeof(OPTIONS[0]); i++)
			if (OPTIONS[i].value && OPTIONS[i].max != CONFIG_STRING_TYPE)
				fprintf(f, " %s=%d", OPTIONS[i].key, (int)*OPTIONS[i].value);
	}
	fprintf(f, "\n");
	perf_log_close(f);
}
#endif

extern "C" {
//System Functions
extern "C" void GL_flip05Drop(void);
int gpu_menu_stop_wait(int menu);		/* src/plugins/gpu/gles/gpuPlugin.c */
void applyCopyFilter(void);			/* libgui/GraphicsGX.cpp: Deflicker, Deflicker Level */
void gxFifoConfigure(int steps);	/* libgui/GraphicsGX.cpp: the GxFifo setting */
void filterTourStart(void);
void filterTourStop(void);

/* The CPU loop returned. A stop for the menu under OpenGX may run the game on to its next frame, so
 * that the menu's state picture and screenshot find the displayed buffer (issue #19,
 * gpu_menu_stop_wait). 1: go on. Every other stop is taken at once. */
static int menu_stop_wait(void)
{
	int menu = stop_menu;

	stop_menu = 0;   /* the combination sets it again while it is held */
	return gpuPlugin == OPEN_GX && !ws_shutdown && gpu_menu_stop_wait(menu);
}

void go(void) {
	Config.PsxOut = 0;
	stop_menu = 0;
	/* A stop left over from the last stretch is dropped, but a scripted request that came due while the game
	 * booted (a chain's State=, due at vblank 1, inside the boot before this loop) keeps its stop: the CPU loop
	 * returns at once and statetool_service carries it out. Clearing it here left the request waiting for the
	 * chain's own stop, so the load ran at the step's end. */
	stop = statetool_pending();
	achievements_wait_loaded(8000);   /* Official: the set parses here, not in the game (the menu waited already) */
	players_idle();   /* the Mii faces thread and its models: menu only */
	gxFifoConfigure(gxFifo);   /* the FIFO size this game runs with, before perf_reset's counters start */
	perf_reset();
	lc_configure((unsigned char)lockedCache);   /* the regions this game runs with */

	// Refresh live state from the persisted settings on every entry, the same
	// way frameskip/dithering are refreshed below -- reaching the settings
	// menu means leaving go(), so anything refreshed here is current by the
	// time gameplay resumes. Unconditional (not inside the newSoftGpu guard):
	// every GPU plugin reads frameLimit[0], unlike gc_rearmed_cbs which is
	// newSoftGpu-only.
	syncFrameLimit();

	// The menu (and every other plugin path) drew with raw GX since the last
	// session: OpenGX's TMEM slot tags start from scratch on every entry into
	// the emulator loop (see ogx_on_frame_present in deps/opengx/gc_gl.c).
	void resetTexCacheInfo(void);
	resetTexCacheInfo();

#ifdef PERF_PROF
	g_carry.pad[0] = virtualControllers[0].inUse;
	g_carry.pad[1] = (virtualControllers[0].inUse && virtualControllers[0].control)
		? (unsigned char)virtualControllers[0].control->identifier : 0;
	g_carry.pad[2] = gc_connected;
	g_carry.pad[3] = controller_GC.available[0];
#endif

	/* Controllers are assigned once at power-on, often before a pad has answered its first
	 * scan, and after that only while the menu is drawn. An autoboot (a loader's arguments,
	 * autoboot.txt, a chain) never draws the menu, so its game started with no pad. */
	if (padAutoAssign == PADAUTOASSIGN_AUTOMATIC)
		auto_assign_controllers();
	else
		manual_assign_controllers();
	/* The seats (the Players menu) or the pads may have changed since the set loaded: the
	 * achievements go to the Miis on connected pads now */
	achievements_players_changed();
	cheats_resume();   /* the Achievements mode may have changed: cheats follow its block (Q81) */

	if (gpuPtr == &newSoftGpu)
    {
        plugin_call_rearmed_cbs(Config.hacks.dwActFixes, useDithering);
    }

	/* CPU Timing may have changed in the menu; Lightrec recompiles only if it did */
	psxCpu->ApplyConfig();

	/* The menu may have changed Deflicker: in 480i nothing else sets the copy filter again */
	applyCopyFilter();
	filterTourStart();

	/* A scripted save or load (statetool.cpp) stops the CPU at its vblank; it is carried out
	 * here, with the CPU stopped as the menu has it, and the game goes on. */
	hb_phase("game", isoFile.name);
#if PERF_PLAY
	playLogGo("go");
#endif
	perf_cov_window(1);         /* coverage window: from here to the end of the Execute loop */
	do {
		psxCpu->Execute();
		achievements_flush();
	} while (statetool_service() || menu_stop_wait());
	perf_cov_window(0);
	mcd_writer_flush();         /* the game's queued card writes are done before anything else runs; what failed, PlayGame_run says */
	ach_shot_flush();           /* the unlock pictures of this stretch are files before the book can show them */
	ach_toast_menu_opened();    /* a pop-up on screen: the menu opens the book on its achievement */
	hb_phase("menu", "game stopped");
#if PERF_PLAY
	perf_report();   /* this stretch's counters: the next start from the menu zeroes them */
	playLogGo("menu");
#endif
	filterTourStop();
	GL_flip05Drop();   /* src/plugins/gpu/gles/gpuPlugin.c: a GP1 05 flip not yet presented */

	// remove this callback to avoid any issues when returning to the menu.
	GX_SetDrawDoneCallback(NULL);
}

int SysInit() {
#if defined (CPU_LOG) || defined(DMA_LOG) || defined(CDR_LOG) || defined(HW_LOG) || \
	defined(PSXBIOS_LOG) || defined(GTE_LOG) || defined(PAD_LOG)
	emuLog = fopen(WS_ROOT "emu.log", "w");
#endif
	Config.Cpu = dynacore;  //cpu may have changed
	psxInit();
	LoadPlugins();
	if(OpenPlugins() < 0)
		return -1;

	return 0;
}

extern void pl_timing_prepare(int is_pal_);
int g_emu_resetting;

void SysReset() {
    g_emu_resetting = 1;
	// reset can run code, timing must be set
	pl_timing_prepare(Config.PsxType);

	psxReset();

	g_emu_resetting = 0;
}

void SysStartCPU() {
	go();
}

extern "C" void quit_crumb(const char *fmt, ...);   /* libgui/Gui.cpp: the Quit log (a no-op unless quitting) */

void SysClose()
{
	play_session_end("closed");   /* the play build: a new game is loading, or Quit */
	quit_crumb("SysClose: psxShutdown");
	psxShutdown();
	quit_crumb("SysClose: ClosePlugins");
	ClosePlugins();
	quit_crumb("SysClose: ReleasePlugins");
	ReleasePlugins();
#if defined (CPU_LOG) || defined(DMA_LOG) || defined(CDR_LOG) || defined(HW_LOG) || \
	defined(PSXBIOS_LOG) || defined(GTE_LOG) || defined(PAD_LOG)
	if (emuLog != NULL) fclose(emuLog);
#endif
}

void SysPrintf(const char *fmt, ...)
{
#ifdef PERF_PROF
	{
		va_list tl;
		char tm[512];
		va_start(tl, fmt);
		vsnprintf(tm, sizeof tm, fmt, tl);
		va_end(tl);
		perf_tty(tm);   /* perf_prof.c: sd:/wiistation/tty.log */
	}
#endif
#ifdef PRINTGECKO
	va_list list;
	char msg[512];

	va_start(list, fmt);
	vsprintf(msg, fmt, list);
	va_end(list);

	//if (Config.PsxOut) printf ("%s", msg);
	DEBUG_print(msg, DBG_USBGECKO);
#if defined (CPU_LOG) || defined(DMA_LOG) || defined(CDR_LOG) || defined(HW_LOG) || \
	defined(PSXBIOS_LOG) || defined(GTE_LOG) || defined(PAD_LOG)
	fprintf(emuLog, "%s", msg);
#endif
#endif
}

void *SysLoadLibrary(char *lib)
{
	int i;
	for(i=0; i<NUM_PLUGINS; i++)
		if((plugins[i].lib != NULL) && (!strcmp(lib, plugins[i].lib)))
			return (void*)i;
	return NULL;
}

void *SysLoadSym(void *lib, char *sym)
{
	PluginTable* plugin = plugins + (int)lib;
	int i;
	for(i=0; i<plugin->numSyms; i++)
		if(plugin->syms[i].sym && !strcmp(sym, plugin->syms[i].sym))
			return plugin->syms[i].pntr;
	return NULL;
}

int framesdone = 0;
/* "Memory card 1 not saved" and the like; false when the notice has no room: again at the next vblank */
static bool cardNotice(int cards, const char *what, const char *desc)
{
	char title[40];

	snprintf(title, sizeof title, "Memory card%s %s", cards == 3 ? "s" : cards == 2 ? " 2" : " 1", what);
	return ach_toast_note(title, desc) != 0;
}

/* A memory card could not be written (mcd_writer.h): say so once. The writer tries again by itself. */
static void cardFailureNotice(void)
{
	int cards = mcd_writer_failed;

	if (cardNotice(cards, "not saved", McdDevice(1)->id == NATIVESAVEDEVICE_USB ? "Check the USB drive. Trying again."
	                                                                     : "Check the SD card. Trying again."))
		mcd_writer_told(cards);
}

void SysUpdate()
{
	framesdone++;
	if (mcd_writer_failed)
		cardFailureNotice();
	if (cardsUnread && cardNotice(cardsUnread, "not read", cardsUnread == 3 ? "Saves to them are off." : "Saves to it are off."))
		cardsUnread = 0;
	if (cardsJoinNote && ach_toast_note("Memory cards", cardsJoinNote))
		cardsJoinNote = NULL;
	// reamed hack
	if (gpuPtr == &newSoftGpu)
    {
		extern void pl_frame_limit(void);
		// Contains the FrameCap() spin-wait. This runs from the VBlank rcnt
		// callback, i.e. inside a CPU slice, so it is timed separately or it
		// shows up in the profile as scheduler cost.
		unsigned long long limit_t0 = perf_now_ticks();
		pl_frame_limit();
		PERF_ADD(limit_ticks, perf_now_ticks() - limit_t0);
		PERF_INC(limit_calls);
	}
#ifdef PROFILE
	refresh_stat();
#endif
}

void SysRunGui() {}
void SysMessage(char *fmt, ...) {}
void SysCloseLibrary(void *lib) {}
char *SysLibError(void) {	return NULL; }

} //extern "C"
