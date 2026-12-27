/**
 * WiiSX - PadWiiSX.c
 * Copyright (C) 1999-2002  Pcsx Team
 * Copyright (C) 2010 sepp256
 * 
 * PAD plugin for WiiSX based on Pcsxbox sources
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../core/psxcommon.h"
#include "../core/psemu_plugin_defs.h"
#include "gc_input/controller.h"
#include "wiiSXconfig.h"
#include "../core/psxcounters.h"
#include "perf_prof.h"
#include "mem2_manager.h"
#include "ws_paths.h"   /* WS_ROOT */
#include "../features/cheats/cheats_wii.h"   /* the "cheat" line */

/* Scripted input for unattended runs: sd:/wiistation/autoinput.txt holds lines
 * "<vblank> <hex button mask>"; from that emulated vblank on, the listed
 * buttons are held on PSX port 1 until the next line. Bits are the PSX pad
 * word (Start 0008, Select 0001, Up 0010, Right 0020, Down 0040, Left 0080,
 * L2 0100, R2 0200, L1 0400, R1 0800, Triangle 1000, Circle 2000,
 * Cross 4000, Square 8000). Together with autoboot.txt this makes a boot
 * deterministic up to any screen -- e.g. Start at the title, Start again in
 * the level to hold the pause menu -- with no host input. A missing file
 * means no effect. Real buttons still work; the script only adds presses.
 * Applied in PadSSSPSX.c (the bound pad plugin) and here.
 *
 * A line "record" makes the run write every change of the real pad on port 1 to
 * sd:/wiistation/autoinput_rec.txt, in this same format: a person plays the game once
 * (scripts/movie_capture.sh), and the file plays it back. It counts emulated vblanks, the
 * clock playback uses; a Dolphin input movie counts host frames, which drift from them
 * whenever the emulation runs below full speed.
 *
 * Port 2 lines are the same with "p2 " in front: "p2 <vblank> <mask>". A recording writes
 * them when port 2 has a controller, starting with its state at the first poll, so a script
 * with any p2 line also stands in for a pad on port 2 (autoinput_active()).
 * Multitap slots: "p1a" is "p1" (port 1, or multitap 1 slot A), "p1b".."p1d" slots B..D,
 * "p2a" = "p2", "p2b".."p2d" multitap 2. Script ports: 0 p1, 1 p2, 2..4 p1b..p1d, 5..7
 * p2b..p2d (PadSSSPSX.c script_port()). A line for a slot stands in for a pad there.
 * ponytail: one mask per vblank. A press and release inside one vblank keep only the
 * release; games poll the pad once a frame, so that has not mattered. */
/* A recording makes 2-5 lines a second: 32768 is about two hours of play. The table (256 KB)
 * comes from the MEM2 heap on the first load, not MEM1, which is kept for what runs hot. */
#define AUTOIN_MAX 32768
static struct autoin_line { unsigned vbl; unsigned short mask; unsigned char port, idx; } *autoin;
/* The pad reads of the current vblank, per port (0 = the first read of the vblank). A game can
 * read a pad twice in one vblank (Crash 3: 3985 reads in 3600 vblanks), so a change is stamped
 * with the read that first saw it ("<vblank> <mask> <read>"; no third field = read 0) and
 * replayed from that same read. Stamped by vblank alone, a change seen at a vblank's second
 * read was replayed from its first, one read early, and ten-minute recordings drifted. */
#define AUTOIN_PORTS 8                  /* script ports: p1, p2, p1b..p1d, p2b..p2d */
static unsigned rd_fc[AUTOIN_PORTS] = { ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u }, rd_n[AUTOIN_PORTS];
static unsigned rd_applied_fc[AUTOIN_PORTS] = { ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u };   /* the vblank a line without a read stamp took effect */

/* Every pad read, first of all (autoinput_record is called before autoinput_mask). */
static void autoinput_read_tick(int port)
{
	if (rd_fc[port] != frame_counter) {
		rd_fc[port] = frame_counter;
		rd_n[port] = 0;
	} else {
		rd_n[port]++;
		/* a second read in a vblank where an unstamped line took effect: that line's read
		 * was ambiguous (perf.log "pad: ... ambiguous") -- an old recording may drift here */
		if (rd_n[port] == 1 && rd_applied_fc[port] == frame_counter)
			PERF_INC(ai_ambiguous);
	}
}
static int autoin_n = -1;
static int autoin_ports;                /* bit per port with at least one line */
static unsigned short autoin_ev_last;   /* the mask last reported to perf.log ("autoinput:") */
static int autoin_ev_first = 1;         /* each game reports its first poll */
static int autoin_cur[AUTOIN_PORTS];           /* autoinput_mask(port): the next line to look at */
static unsigned short autoin_m[AUTOIN_PORTS];  /* ... and the mask the port's lines before it give */
static unsigned autoin_fc[AUTOIN_PORTS];       /* ... at this vblank */
/* "sweep <vblank> <port>...": from that vblank each script port named (p1 p2 p1b..p2d)
 * gets generated input: its buttons one at a time, then its sticks end to end. Each port
 * presses the buttons in its own order, so a controller that turns up in the wrong slot
 * shows (scripts/padtest_dx.py). autoinput_sweep() makes it. */
static unsigned autoin_sweep_vbl[AUTOIN_PORTS];
static int autoin_sweeps;                      /* bit per script port with a sweep */
/* "stick <vblank> <lx> <ly>": port 1's left stick from that vblank on (0..255, 128 at rest),
 * until the next stick line: an analog game's stick, held (MediEvil, scripts/autoinput).
 * Up to 16 lines, in vblank order. A sweep on port 1 wins over them. */
#define AUTOIN_STICKS 16
static struct { unsigned vbl; unsigned char lx, ly; } autoin_stick[AUTOIN_STICKS];
static int autoin_stick_n;
/* "sticks <port> <vblank> <lx> <ly> <rx> <ry> [<read>]": both sticks of port 1 or 2 (0..255,
 * 128 at rest) from that read on, exactly what the game got: a recording writes one at each
 * change (autoinput_record_sticks), so a replay moves as the player did. Stamped with the read
 * of the vblank like a press. In vblank order; the table (1.5 MB) comes from MEM2 on the first
 * such line. 131072 changes is about 35 minutes of a stick never still. */
#define AUTOIN_STKS 131072
static struct autoin_stk { unsigned vbl; unsigned char port, idx, v[4]; } *autoin_stk;
static int autoin_stk_n, autoin_stk_drops;
static int autoin_stk_cur[2];
static unsigned autoin_stk_fc[2];
static unsigned char autoin_stk_now[2][4];
static int autoin_stk_on[2];
static FILE *autoin_rec;            /* "record": the recording, or NULL */
static char autoin_path[128] = WS_ROOT "autoinput.txt";
/* "trace <vblank>" lines: the debug build's primitive trace arms at these
 * vblanks (perf_prof.c reads the table), so a capture can be scheduled
 * right after a scripted press instead of guessing the overlay's shape. */
unsigned autoinput_trace_vbl[8];
int autoinput_trace_n = 0;
/* "tracebox x0 y0 x1 y1": the primitive trace keeps only primitives touching this screen
 * rectangle (PSX pixels), so small objects survive a busy scene (perf_prim_trace) */
int autoinput_tbox[4], autoinput_tbox_on;
/* The schedules below belong to one game: autoinput_reset() empties them, so a chained game's
 * lines start at the first slot, and perf_vblank_tick() walks them with the _next index. */
#define AUTOIN_XFBS 32
#define AUTOIN_REPORTS 64
#define AUTOIN_DUMPS 8
unsigned autoinput_xfb_vbl[AUTOIN_XFBS];   /* "xfb <vblank>": save the TV picture then (perf_vblank_tick) */
int autoinput_xfb_n, autoinput_xfb_next;
unsigned autoinput_xfbcol[2];   /* "xfbcol <from> <to>": the TV picture's mean colour every vblank in the window (perf_vblank_tick) */
unsigned autoinput_report_vbl[AUTOIN_REPORTS];   /* "report <vblank>": a perf report then (counters are cumulative: diff two to get a window) */
int autoinput_report_n, autoinput_report_next;
unsigned autoinput_dump_vbl[AUTOIN_DUMPS];   /* "dump <vblank>": the debug build writes the VRAM and the TV picture then (perf_vram_dump) */
int autoinput_dump_n, autoinput_dump_next;

/* One line of a vblank schedule, kept in vblank order; a line past the table is said, not dropped silently */
static void sched_add(unsigned *tab, int *n, int max, unsigned vbl, const char *what)
{
	int i;
	if (*n >= max) {
		SysPrintf("autoinput: more than %d \"%s\" lines; \"%s %u\" is ignored\n", max, what, what, vbl);
		return;
	}
	for (i = (*n)++; i > 0 && tab[i - 1] > vbl; i--)
		tab[i] = tab[i - 1];
	tab[i] = vbl;
}
#ifdef PERF_PROF
unsigned autoinput_gpstall_vbl;   /* "gpstall <vblank> [full]": the debug build stops the GP then, to test the stall guard (gpu_gp_stall_test) */
int autoinput_gpstall_full;
#endif
unsigned autoinput_crash_vbl = 0;  /* "crashtest <vblank>": debug build stores through a NULL base then (a DSI) */
/* "padtype <vblank> <port 1|2> <type>": set_port_type() then (perf_prof.c, through
 * autoinput_padtype_due()). Up to eight lines, in vblank order. */
#define AUTOIN_PADTYPES 8
static struct { unsigned vbl, port, type; } autoin_padtype[AUTOIN_PADTYPES];
static int autoin_padtype_n, autoin_padtype_i;
/* "padanalog <vblank> <seat 1..10> <L|R> <source>": set_port_analog() then, the analog source (an
 * index into the controller's analog sources: 0 and 1 its own sticks, "PSX D-pad" last) of that
 * seat's left or right stick, as Configure Buttons sets it. Up to four lines, in vblank order. */
#define AUTOIN_PADANALOGS 4
static struct { unsigned vbl, seat, right, source; } autoin_padanalog[AUTOIN_PADANALOGS];
static int autoin_padanalog_n, autoin_padanalog_i;
unsigned autoinput_hang_vbl = 0;  /* "hangtest <vblank>": debug build spins for good then (ws_crash.c watchdog) */
int autoinput_crumbs = 0;          /* "crumbs": debug build writes crumb.log in WS_DEBUG_DIR (sd:/wiistation/, the play build's debuglogs/) once a second (crash hunts) */
/* "irfake <vblank> <x> <y>": from that vblank, a Wii Remote that reports no pointer points at
 * x, y (640x480 TV pixels) in debug builds -- for the light gun, the mouse and the reticle.
 * Dolphin's emulated remote with no device bound sees no sensor bar, so a scripted run has
 * no pointer otherwise (Docs/testing/GUN_MOUSE_TESTING.md). Up to 8 lines, in vblank order. */
#define AUTOIN_IRFAKES 8
static struct { unsigned vbl; int x, y; } autoin_irfake[AUTOIN_IRFAKES];
static int autoin_irfake_n;
/* "gcpress <vblank> <hex>": GameCube pad 1's driver (controller-GC.c) reads these raw buttons
 * (libogc PAD_BUTTON_* / PAD_TRIGGER_*: 1060 = L+R+Start) on top of the pad for 10 vblanks
 * from then, so a run can press a host combination: the ANALOG button, the screenshot. Up to 64. */
#define AUTOIN_GCPRESSES 64
static struct { unsigned vbl, mask; } autoin_gcpress[AUTOIN_GCPRESSES];
static int autoin_gcpress_n;
/* "ramwatch LO HI" and "ramcell ADDR" (hex, up to 8 cells): who writes that guest RAM
 * (perf_prof.c perf_ram_write, perf.log "rw:" lines; debug builds) */
unsigned autoinput_ramwatch_lo, autoinput_ramwatch_hi, autoinput_ramcell[8], autoinput_ramcells;
/* `cheat "Group\Name" [value]`: that cheat of the game's cheats/<SERIAL>.cht is on in this run, with value in its
 * '?' digits (0x hex or decimal; default the first option). Up to 16 lines; a chained game's script starts with
 * none (src/features/cheats/cheats_wii.c). With "ramcell", perf.log shows the writes land. */
/* "ramwatch LO HI 1": log only each new lowest store into the window (how deep a stack
 * grows); without the 1, every DMA, HLE copy and CPU store into it (perf_prof.c) */
unsigned autoinput_ramwatch_from;
int autoinput_cdlog;   /* "cdlog": each CD-ROM command in perf.log "rw:" lines (cdrom.c cdrWrite1) */
/* "mcdfail <from> <to>": memory card writes fail between these vblanks (mcd_writer.c, debug builds) */
static unsigned autoin_mcdfail_from, autoin_mcdfail_to;
int autoinput_mcdfail_now(void)
{
	return frame_counter >= autoin_mcdfail_from && frame_counter < autoin_mcdfail_to;
}
/* "padsweep <vblank>": from that vblank the GameCube driver reads a generated sweep
 * instead of the pad -- each stick axis end to end, then every button on its own. It is
 * read in controller-GC.c, which is the only place that knows what a raw GameCube pad
 * reading looks like. The point is to exercise the real driver, the real pad plugin and
 * the real PSX packing with input nobody has to hold, on hardware as well as in Dolphin
 * (scripts/padtest.py checks what comes out). 0 means no sweep. */
unsigned autoinput_padsweep_vbl = 0;
int autoinput_padsweep_fast = 0;   /* "padsweep <vblank> fast": controller-GC.c's short sweep */
#ifdef PERF_PROF
/* "gcpads <1..4>": pads 1..N count as plugged in while a script drives pad 1, and pad 2..4 runs the
 * fast padsweep in an order of its own, so a test sees which pad plays a seat (debug builds) */
unsigned autoinput_gcpads = 1;
/* "vbltick <n>": every n vblanks perf_prof.c writes the chain's game, the vblank and what each Wii Remote
 * channel has to Dolphin's log, for a test that drives the emulated remotes from outside (debug builds) */
unsigned autoinput_vbltick = 0;
/* "padgone <port> <from> <to> <none|rest|digital|empty|replug>": the port's controller goes away between those
 * vblanks and comes back; the port is 1 or 2, or 1a..1d, 2a..2d for a multitap's slot, 1 is 1a (perf_prof.h padgone_mode; scripts/pad_hotplug.py; debug builds). One per script. */
struct padgone autoinput_padgone;
const char *const padgone_names[PADGONE_MODES] = { "off", "none", "rest", "digital", "empty", "replug" };
static void padgone_line(const char *args)
{
	struct padgone g;
	char where[4], name[12];
	int m;
	if (sscanf(args, "%3s %u %u %11s", where, &g.from, &g.to, name) == 4 && (where[0] == '1' || where[0] == '2') &&
	    (!where[1] || (where[1] >= 'a' && where[1] <= 'd' && !where[2])) && g.from < g.to)
		for (m = PADGONE_NONE; m < PADGONE_MODES; m++)
			if (!strcmp(name, padgone_names[m])) {
				g.port = where[0] - '1';
				g.slot = where[1] ? where[1] - 'a' : 0;
				g.mode = (enum padgone_mode)m;
				autoinput_padgone = g;
				return;
			}
	SysPrintf("autoinput: bad line \"padgone%s\"\n", args);
}
#endif
/* "menupage <n>": open one Settings tab or Options page a few frames after the menu comes
 * up, so an unattended run can photograph it. Nothing else can -- the menu reads the pads
 * directly rather than through the controller drivers, so padsweep cannot drive it.
 * 1..5 are the Settings tabs in order, 6..14 the Options pages in the order of
 * OptionsFrame::OptionsPages: Advanced Sound, Advanced Graphics, Plugins, CD, Memory, then
 * 11 Advanced GPU, 12 Advanced Input, 13 Advanced SPU, 14 Achievements (General, Achievements).
 * 15 is Current ISO > Achievements, the list of the loaded game's set (with no game: its
 * "No achievement set" line). 16 Current ISO, 17 its ISO Info page, 19 its save-state slots. 20 Configure Input, 21..36 Customize Co-Op, 40..65 Configure
 * Buttons, 66 USB Pad Test, 67 Account, 68 Current ISO > Cheats, 69 the Value page of its first range cheat,
 * 70 Load from SD, 71 Load from SMB, 72 Load from DVD, 80 the Playground (debug builds), 81-88 its sub-pages, 90 Quit (MenuContext.cpp).
 * 0 leaves the menu alone.
 *
 * "menuclick <name> <n> [frame]": press one button of the Settings tabs at that menu frame
 * (default 40: ten frames after the page opens; a later one lets menukeys load a game first,
 * e.g. for Save Settings > This Game). The name is the setting's key ("FPS") or an action's
 * own name ("SaveSettingsSD"); both are in src/ui/menu/pages/SettingsPages.h. A choice
 * takes its value: "menuclick FPS 1" sets Show FPS to 1. Any other button is pressed n times.
 * The menu reads the pads directly rather than through the controller drivers, so nothing
 * else in a scripted run can reach a menu button, and anything that only happens on a press
 * could not be tested at all. */
/* "menubrowse <path>": the file browser (Load from SD / USB / SMB) starts in that folder, e.g.
 * "menubrowse sd:/wiistation/isos/DimTest", when the path is a folder on the source's device (FileBrowserFrame.cpp,
 * fileBrowserFrame_OpenRomFolders). A walk then depends on nothing else on the card: without it the first folder of
 * the list is whichever game the card holds, and a press loads that. A missing folder is not an error here: the
 * browser opens as usual and the walk's `#expect folder=...` line on the menu.log report fails. The report
 * (MenuContext.cpp) carries folder=<the folder last shown>, notes=<notices shown> and loaded_game=<0|1>. */
char autoinput_menubrowse[96] = "";
/* "labwalk": the marker of a walk that must end the menu by itself (scripts/autoinput/browser_*_walk.txt, run from
 * wsx.sh or the lab). Without it a "menubrowse" line only chooses the start folder: a leftover lab script on a
 * player's card must never quit WiiStation. */
int autoinput_labwalk = 0;
char autoinput_menuclick[32] = "";
unsigned autoinput_menuclicks = 0;
unsigned autoinput_menuclick_frame = 0;   /* 0 = 40 */
/* "menukeys <frame> <keys>": GameCube-pad presses fed to the menu (libgui InputManager.cpp),
 * from that menu frame on: U D L R A B S(tart) Z < > (the L / R tab buttons) M (the menu combination), each held 6
 * frames then released 6, '.' a 12-frame pause; u d a are held all 12 frames, so a run of them is one long hold. Any screen, any dialog: e.g. "menukeys 60 S . U U A . . R A" is Main > Quit,
 * then Yes on its question (the HBC agent's `key` presses never reach the menu). The pad is a controller like any
 * other: the menu's one focus is lit when a page opens and every press acts (Q7). Most walks start with S, which
 * moves nothing: until Q7 the first press only showed the focus. */
unsigned autoinput_menukeys_frame = 0;
char autoinput_menukeys[64];
/* "menukeysp <pad 1..3> <frame> <keys>": the same keys on GameCube pad 2, 3 or 4, as that pad's own presses
 * (they move the same one focus as pad 1). For tests of several controllers in the menu. */
unsigned autoinput_padkeys_frame[4];
char autoinput_padkeys[4][64];
/*
 * Read in MenuContext.cpp. */
unsigned autoinput_menupage = 0;
/* "menutour <n> <n> ...": menupage for each page in turn, 60 menu frames apart from frame 30
 * (MenuContext.cpp; scripts/menu_pages_walk.sh: one boot photographs every page). */
unsigned autoinput_menutour[160], autoinput_menutours = 0;   /* several "menutour" lines add up */
/* "menutourgap <frames>": the menu frames each tour page stays (default 60). Long enough for a real
 * controller's B presses to arrive (scripts/menu_back_real.py). */
unsigned autoinput_menutourgap = 0;
/* "menuopen <vblank> <page>": stop the game at that vblank, as the menu combination does, and
 * open that menupage (above) in the menu that comes up: e.g. 15, the achievements list of the
 * game being played. */
unsigned autoinput_menuopen_vblank = 0, autoinput_menuopen_page = 0;
static unsigned menuopen_page, menuopen_fired;   /* fired: the vblank of the line that stopped the game, which a reload of the script at the resume must not arm again */

/* "labend <vblank>": the end of a single lab run (scripts/wii_run.py --single). A chain ends its games by their
 * vblank counts; a run of one game with no chain has no end of its own, so the script gives one: at that vblank the
 * game stops and the run reports and goes back to HBC (GamecubeMain.cpp lab_game_exit). Plain data, so the reload
 * of the script when a menu resumes the game finds it again. */
unsigned autoinput_labend_vblank = 0;
/* "shotbench <vblank> [fresh]": debug builds time loading a page of the screenshot grid then, once a boot
 * (StatePic.cpp shot_bench, perf.log "shotbench:" lines; called from perf_prof.c). fresh: the game's thumbnail
 * pack is deleted first, so the page is made from the PNGs again. */
#ifdef PERF_PROF
unsigned autoinput_shotbench_vbl = 0;
int autoinput_shotbench_fresh = 0;
/* "smbdrop <vblank>": debug builds shut the share's socket down then (perf_prof.c, smb2dev_drop; test smb_reconnect) */
unsigned autoinput_smbdrop_vbl = 0;
#endif

/* statetool_vblank, once per vblank: 1 when the game should stop for the menu now */
int autoinput_menuopen_due(void)
{
	if (!autoinput_menuopen_vblank || frame_counter < autoinput_menuopen_vblank)
		return 0;
	menuopen_fired = autoinput_menuopen_vblank;
	autoinput_menuopen_vblank = 0;
	autoinput_menuopen_page = menuopen_page;
	return 1;
}
/* "state save NAME <vblank>", "state load NAME <vblank>", "statecheck <vblank> <n>" (and the
 * old "statetest <vblank>", now statecheck with n = 120): src/wii/statetool.cpp. */
void statetool_request(int op, const char *name, unsigned vbl, unsigned n);
void statetool_reset(void);
void statetool_achdump(unsigned vbl);
unsigned autoinput_atrace_vbl = 0; /* "atrace <vblank>": debug build starts the audio timeline (perf_prof.c) */
/* A script port's name: p1 (or p1a), p2 (or p2a), p1b..p1d, p2b..p2d. -1 if it is none. */
static int script_port_name(const char *q)
{
	int port, slot = 0;
	if (q[0] != 'p' || (q[1] != '1' && q[1] != '2'))
		return -1;
	port = q[1] - '1';
	if (q[2] >= 'a' && q[2] <= 'd' && !q[3])
		slot = q[2] - 'a';
	else if (q[2])
		return -1;
	if (!slot)
		return port;
	return (port ? 5 : 2) + slot - 1;
}

/* Parse the script once. Called from the pad plugin's open (so the trace and
 * dump schedules exist even before the first pad poll, e.g. in the BIOS
 * shell) and lazily from autoinput_mask(). */
void autoinput_load(void)
{
	FILE *f;
	char line[320];   /* a discswap line holds a whole path (FILE_BROWSER_MAX_PATH_LEN 256) */
	if (autoin_n >= 0) return;
	autoin_n = 0;
	autoin_ports = 0;
	autoin_sweeps = 0;
	autoin_stick_n = 0;
	autoin_stk_n = autoin_stk_drops = 0;
	autoin_stk_cur[0] = autoin_stk_cur[1] = 0;
	autoin_stk_on[0] = autoin_stk_on[1] = 0;
	autoin_irfake_n = 0;
	autoin_gcpress_n = 0;
	autoin_padtype_n = autoin_padtype_i = 0;
	autoin_padanalog_n = autoin_padanalog_i = 0;
	if (!autoin)
		autoin = (struct autoin_line *)_mem2_malloc(AUTOIN_MAX * sizeof(*autoin));
	f = (autoin && autoin_path[0]) ? fopen(autoin_path, "r") : NULL;
	if (f) {
		while (autoin_n < AUTOIN_MAX && fgets(line, sizeof line, f)) {
			unsigned v, k;
			if (!strncmp(line, "record", 6)) {
				if (!autoin_rec)
					autoin_rec = fopen(WS_ROOT "autoinput_rec.txt", "w");
				continue;
			}
			if (sscanf(line, "dump %u", &v) == 1) { sched_add(autoinput_dump_vbl, &autoinput_dump_n, AUTOIN_DUMPS, v, "dump"); continue; }
#ifdef PERF_PROF
			if (sscanf(line, "gcpads %u", &v) == 1) { if (v >= 1 && v <= 4) autoinput_gcpads = v; continue; }
			if (sscanf(line, "vbltick %u", &v) == 1) { autoinput_vbltick = v; continue; }
			if (!strncmp(line, "padgone ", 8)) { padgone_line(line + 7); continue; }
			if (sscanf(line, "gpstall %u", &v) == 1) { autoinput_gpstall_vbl = v; autoinput_gpstall_full = strstr(line, "full") != NULL; continue; }
#endif
			if (sscanf(line, "crashtest %u", &v) == 1) { autoinput_crash_vbl = v; continue; }
			if (sscanf(line, "hangtest %u", &v) == 1) { autoinput_hang_vbl = v; continue; }
			{
				unsigned pp, tt;
				if (sscanf(line, "padtype %u %u %u", &v, &pp, &tt) == 3 && pp >= 1 && pp <= 2 && tt <= 4) {
					if (autoin_padtype_n < AUTOIN_PADTYPES) {
						autoin_padtype[autoin_padtype_n].vbl = v;
						autoin_padtype[autoin_padtype_n].port = pp - 1;
						autoin_padtype[autoin_padtype_n].type = tt;
						autoin_padtype_n++;
					}
					continue;
				}
			}
			{
				unsigned seat, src;
				char lr;
				int off, sp;
				char *q;
				if (sscanf(line, "padanalog %u %u %c %u", &v, &seat, &lr, &src) == 4 &&
				    seat >= 1 && seat <= 10 && (lr == 'L' || lr == 'R')) {
					if (autoin_padanalog_n < AUTOIN_PADANALOGS) {
						autoin_padanalog[autoin_padanalog_n].vbl = v;
						autoin_padanalog[autoin_padanalog_n].seat = seat - 1;
						autoin_padanalog[autoin_padanalog_n].right = lr == 'R';
						autoin_padanalog[autoin_padanalog_n].source = src;
						autoin_padanalog_n++;
					}
					continue;
				}
				if (sscanf(line, "sweep %u%n", &v, &off) == 1) {
					for (q = strtok(line + off, " \t\r\n"); q; q = strtok(NULL, " \t\r\n"))
						if ((sp = script_port_name(q)) >= 0) {
							autoin_sweep_vbl[sp] = v;
							autoin_sweeps |= 1 << sp;
						}
					continue;
				}
			}
			{
				unsigned p, a[4], rd = 0;
				if (sscanf(line, "sticks %u %u %u %u %u %u %u", &p, &v, &a[0], &a[1], &a[2], &a[3], &rd) >= 6) {
					if (!autoin_stk)
						autoin_stk = (struct autoin_stk *)_mem2_malloc(AUTOIN_STKS * sizeof(*autoin_stk));
					if (autoin_stk && autoin_stk_n < AUTOIN_STKS && (p == 1 || p == 2)) {
						struct autoin_stk *s = &autoin_stk[autoin_stk_n++];
						int i;
						s->vbl = v;
						s->port = (unsigned char)(p - 1);
						s->idx = (unsigned char)(rd > 255 ? 255 : rd);
						for (i = 0; i < 4; i++)
							s->v[i] = (unsigned char)(a[i] > 255 ? 255 : a[i]);
					} else
						autoin_stk_drops++;
					continue;
				}
			}
			{
				unsigned lx, ly;
				if (sscanf(line, "stick %u %u %u", &v, &lx, &ly) == 3) {
					if (autoin_stick_n < AUTOIN_STICKS) {
						autoin_stick[autoin_stick_n].vbl = v;
						autoin_stick[autoin_stick_n].lx = (unsigned char)(lx > 255 ? 255 : lx);
						autoin_stick[autoin_stick_n].ly = (unsigned char)(ly > 255 ? 255 : ly);
						autoin_stick_n++;
					}
					continue;
				}
			}
			{
				int ix, iy;
				if (sscanf(line, "irfake %u %d %d", &v, &ix, &iy) == 3) {
					if (autoin_irfake_n < AUTOIN_IRFAKES) {
						autoin_irfake[autoin_irfake_n].vbl = v;
						autoin_irfake[autoin_irfake_n].x = ix;
						autoin_irfake[autoin_irfake_n].y = iy;
						autoin_irfake_n++;
					}
					continue;
				}
			}
			if (!strncmp(line, "crumbs", 6)) { autoinput_crumbs = 1; continue; }
			if (!strncmp(line, "cdlog", 5)) { autoinput_cdlog = 1; continue; }
			if (sscanf(line, "ramwatch %x %x %u", &autoinput_ramwatch_lo, &autoinput_ramwatch_hi,
				   &autoinput_ramwatch_from) >= 2) {
				autoinput_ramwatch_lo &= 0x1fffff; autoinput_ramwatch_hi &= 0x1fffff;
				continue;
			}
			if (sscanf(line, "ramcell %x", &v) == 1) {
				if (autoinput_ramcells < 8)
					autoinput_ramcell[autoinput_ramcells++] = v;
				continue;
			}
			if (!strncmp(line, "cheat \"", 7)) {   /* cheat "Group\Name" [value]: on in this game (cheats_wii.c) */
				char *name = line + 7, *end = strchr(name, '"');
				if (end) {
					char *rest = end + 1, *after;
					unsigned long val;
					*end = 0;
					rest += strspn(rest, " \t");
					val = strtoul(rest, &after, rest[0] == '0' && (rest[1] == 'x' || rest[1] == 'X') ? 16 : 10);
					cheats_script(name, after != rest, (uint32_t)val);
				}
				continue;
			}
			if (sscanf(line, "gcpress %u %x", &v, &k) == 2) {
				if (autoin_gcpress_n < AUTOIN_GCPRESSES) {
					autoin_gcpress[autoin_gcpress_n].vbl = v;
					autoin_gcpress[autoin_gcpress_n].mask = k;
					autoin_gcpress_n++;
				}
				continue;
			}
			if (sscanf(line, "padsweep %u", &v) == 1) {
				autoinput_padsweep_vbl = v;
				autoinput_padsweep_fast = strstr(line, "fast") != NULL;
				continue;
			}
			if (sscanf(line, "mcdfail %u %u", &autoin_mcdfail_from, &autoin_mcdfail_to) == 2) continue;
			if (sscanf(line, "menupage %u", &v) == 1) { autoinput_menupage = v; continue; }
			if (!strncmp(line, "labwalk", 7)) { autoinput_labwalk = 1; continue; }
			if (sscanf(line, "menubrowse %95[^\r\n]", autoinput_menubrowse) == 1) continue;
			if (sscanf(line, "menutourgap %u", &v) == 1) { autoinput_menutourgap = v; continue; }
			if (!strncmp(line, "menutour", 8)) {
				const char *s = line + 8; int w;
				while (autoinput_menutours < 160 && sscanf(s, "%u%n", &v, &w) == 1)
					{ autoinput_menutour[autoinput_menutours++] = v; s += w; }
				continue;
			}
			if (sscanf(line, "menuopen %u %u", &v, &k) == 2) {
				if (!(v == menuopen_fired && frame_counter >= v)) { autoinput_menuopen_vblank = v; menuopen_page = k; }
				continue;
			}
			if (sscanf(line, "labend %u", &v) == 1) { autoinput_labend_vblank = v; continue; }
#ifdef PERF_PROF
			{
				char word[8] = "";
				if (sscanf(line, "shotbench %u %7s", &v, word) >= 1) {
					autoinput_shotbench_vbl = v;
					autoinput_shotbench_fresh = !strcmp(word, "fresh");
					continue;
				}
			}
			if (sscanf(line, "smbdrop %u", &v) == 1) { autoinput_smbdrop_vbl = v; continue; }
#endif
			if (sscanf(line, "achdump %u", &v) == 1) { statetool_achdump(v); continue; }
			{
				unsigned pad, fr;
				char keys[64];
				if (sscanf(line, "menukeysp %u %u %63[^\r\n]", &pad, &fr, keys) == 3 && pad >= 1 && pad < 4)
					{ strcpy(autoinput_padkeys[pad], keys); autoinput_padkeys_frame[pad] = fr; continue; }
			}
			if (sscanf(line, "menukeys %u %63[^\r\n]", &v, autoinput_menukeys) == 2)
				{ autoinput_menukeys_frame = v; continue; }
			{
				char name[32];
				unsigned t, fr = 0;
				if (sscanf(line, "menuclick %31s %u %u", name, &t, &fr) >= 2)
					{ strcpy(autoinput_menuclick, name); autoinput_menuclicks = t; autoinput_menuclick_frame = fr; continue; }
			}
			{   /* save states (statetool.cpp) */
				char nm[48];
				unsigned n2;
				if (sscanf(line, "state save %47s %u", nm, &v) == 2) { statetool_request(1, nm, v, 0); continue; }
				if (sscanf(line, "state load %47s %u", nm, &v) == 2) { statetool_request(2, nm, v, 0); continue; }
				if (sscanf(line, "statecheck %u %u", &v, &n2) == 2) { statetool_request(3, "", v, n2); continue; }
				if (sscanf(line, "statetest %u", &v) == 1) { statetool_request(3, "", v, 120); continue; }
				if (sscanf(line, "statefp %u", &v) == 1) { statetool_request(4, "", v, strstr(line, "dump") != NULL); continue; }
				if (!strncmp(line, "discswapauto ", 13)) {   /* swap when the game asks for another disc */
					char *path = line + 13;
					path[strcspn(path, "\r\n")] = 0;
					statetool_request(6, path, 0, 0);
					continue;
				}
				{	/* "discswap <vblank> <path>": Swap CD to that image at that vblank (the path may hold spaces) */
					int at = 0;
					if (sscanf(line, "discswap %u %n", &v, &at) == 1 && at) {
						char *path = line + at;
						path[strcspn(path, "\r\n")] = 0;
						statetool_request(5, path, v, 0);
						continue;
					}
				}
			}
			if (sscanf(line, "atrace %u", &v) == 1) { autoinput_atrace_vbl = v; continue; }
			if (sscanf(line, "filtertour %u", &v) == 1) {   /* the Filter Tour, v seconds a step (GraphicsGX.cpp) */
				extern char filterTour; extern unsigned filterTourVbl; void filterTourStart(void);
				filterTour = 1; filterTourVbl = v ? v * 60 : 240; filterTourStart(); continue;
			}
			if (!strncmp(line, "ogxnomask", 9)) { extern int iUseMask; iUseMask = 0; continue; }   /* test: OpenGX mask-bit emulation off (src/plugins/gpu/gles/gpuDraw.c) */
			if (sscanf(line, "xfbcol %u %u", &autoinput_xfbcol[0], &autoinput_xfbcol[1]) == 2) continue;
			if (sscanf(line, "xfb %u", &v) == 1) { sched_add(autoinput_xfb_vbl, &autoinput_xfb_n, AUTOIN_XFBS, v, "xfb"); continue; }
			if (sscanf(line, "report %u", &v) == 1) { sched_add(autoinput_report_vbl, &autoinput_report_n, AUTOIN_REPORTS, v, "report"); continue; }
#ifdef PERF_PROF
			{   /* "hprof <from> <to>": the sampling profiler counts only these vblanks (hprof.c) */
				unsigned a, b; extern unsigned hprof_win_lo[8], hprof_win_hi[8]; extern int hprof_win_n;
				extern unsigned hprof_watch_addr, hprof_watch_size, hprof_event;
				if (sscanf(line, "hprofwatch %x %x", &a, &b) == 2) { hprof_watch_addr = a; hprof_watch_size = b; continue; }
				if (sscanf(line, "hprofevent %u", &a) == 1) { hprof_event = a; continue; }   /* 0 cycles, 1 L1D misses, 2 L2 data misses, 3 MEM2 loads */
				if (sscanf(line, "hprof %u %u", &a, &b) == 2) { if (hprof_win_n < 8) { hprof_win_lo[hprof_win_n] = a; hprof_win_hi[hprof_win_n++] = b; } continue; }
			}
#else
			if (!strncmp(line, "hprof", 5)) continue;   /* the profiler's lines: release has no profiler (hprof.c) */
#endif
			if (sscanf(line, "tracebox %d %d %d %d", &autoinput_tbox[0], &autoinput_tbox[1], &autoinput_tbox[2], &autoinput_tbox[3]) == 4) { autoinput_tbox_on = 1; continue; }
			if (sscanf(line, "trace %u", &v) == 1) { if (autoinput_trace_n < 8) autoinput_trace_vbl[autoinput_trace_n++] = v; continue; }
			{
				int port = 0, skip = 0;
				unsigned rd = 0;
				if (line[0] == 'p') {   /* "p2 ", "p1b " ...: the script port; none is p1 */
					char name[8];
					if (sscanf(line, "%7s%n", name, &skip) != 1 || (port = script_port_name(name)) < 0) continue;
				}
				if (line[0] == '#' || sscanf(line + skip, "%u %x %u", &v, &k, &rd) < 2) continue;
				autoin[autoin_n].vbl = v; autoin[autoin_n].mask = (unsigned short)k;
				autoin[autoin_n].port = (unsigned char)port;
				autoin[autoin_n].idx = (unsigned char)(rd > 255 ? 255 : rd); autoin_n++;
				autoin_ports |= 1 << port;
			}
		}
		if (autoin_n == AUTOIN_MAX && !feof(f))   /* tty.log: playback would stop pressing here */
			SysPrintf("autoinput: %s has more than %d lines; the rest is ignored\n", autoin_path, AUTOIN_MAX);
		if (autoin_stk_drops)
			SysPrintf("autoinput: %d \"sticks\" lines ignored (more than %d, or no memory)\n", autoin_stk_drops, AUTOIN_STKS);
		fclose(f);
	}
}
/* A chained autoboot (GamecubeMain.cpp) gives each game its own script, or none: an
 * empty path. Everything the parser sets goes back to its default, so nothing one game's
 * script scheduled happens in the next. */
void autoinput_reset(const char *path)
{
	snprintf(autoin_path, sizeof autoin_path, "%s", path ? path : "");
	autoin_n = -1;
	cheats_script_reset();
	autoin_ev_first = 1;
	memset(autoin_cur, 0, sizeof autoin_cur);
	memset(autoin_m, 0, sizeof autoin_m);
	memset(autoin_fc, 0, sizeof autoin_fc);
	if (autoin_rec) {
		fclose(autoin_rec);
		autoin_rec = NULL;
	}
	autoinput_trace_n = 0;
	autoinput_dump_n = autoinput_dump_next = 0;
	autoinput_xfb_n = autoinput_xfb_next = 0;
	autoinput_report_n = autoinput_report_next = 0;
#ifdef PERF_PROF
	autoinput_gpstall_vbl = 0;
#endif
	autoinput_crash_vbl = 0;
	autoin_padtype_n = autoin_padtype_i = 0;
	autoin_padanalog_n = autoin_padanalog_i = 0;
	autoin_sweeps = 0;
	autoinput_hang_vbl = 0;
	autoinput_crumbs = 0;
	autoinput_ramwatch_lo = autoinput_ramwatch_hi = autoinput_ramcells = autoinput_ramwatch_from = 0;
	autoinput_cdlog = 0;
	autoin_mcdfail_from = autoin_mcdfail_to = 0;
	autoinput_padsweep_vbl = 0;
	autoinput_padsweep_fast = 0;
#ifdef PERF_PROF
	autoinput_gcpads = 1;
	autoinput_vbltick = 0;
	autoinput_padgone.mode = PADGONE_OFF;
#endif
	autoinput_menupage = 0;
	autoinput_menubrowse[0] = 0;
	autoinput_labwalk = 0;
	autoinput_menutours = 0;
	autoinput_menutourgap = 0;
	autoinput_menuopen_vblank = menuopen_page = 0;
	autoinput_labend_vblank = 0;
	autoinput_menuclick[0] = 0;
	autoinput_menuclicks = autoinput_menuclick_frame = 0;
	autoinput_menukeys_frame = 0;
	autoinput_menukeys[0] = 0;
	memset(autoinput_padkeys, 0, sizeof(autoinput_padkeys));
	memset(autoinput_padkeys_frame, 0, sizeof(autoinput_padkeys_frame));
	autoinput_atrace_vbl = 0;
#ifdef PERF_PROF
	autoinput_smbdrop_vbl = 0;
#endif
	statetool_reset();
	/* Parse it now, not at the first pad poll: a game that polls late (FF7: vblank 876)
	 * otherwise learns of a "dump 700" after vblank 700, and a chain's game can end
	 * before the line takes effect. */
	if (autoin_path[0])
		autoinput_load();
}

/* A script with at least one line for a port stands in for a plugged-in digital
 * pad on that port (0 = port 1, 1 = port 2): the BIOS shell (and some games) only
 * accept input from a port that answers the pad-ID poll, which the pad plugin refuses
 * when no host controller is mapped -- the usual state of an unattended Dolphin run. */
int autoinput_active(int port)
{
	autoinput_load();
	return port >= 0 && port < AUTOIN_PORTS && ((autoin_ports | autoin_sweeps) >> port & 1);
}

/* perf_prof.c, once a vblank: the next "padtype" line that is due, if any. */
int autoinput_padtype_due(unsigned now, unsigned *port, unsigned *type)
{
	if (autoin_padtype_i >= autoin_padtype_n || now < autoin_padtype[autoin_padtype_i].vbl)
		return 0;
	*port = autoin_padtype[autoin_padtype_i].port;
	*type = autoin_padtype[autoin_padtype_i].type;
	autoin_padtype_i++;
	return 1;
}

/* perf_prof.c, once a vblank: the next "padanalog" line that is due, if any. */
int autoinput_padanalog_due(unsigned now, unsigned *seat, unsigned *right, unsigned *source)
{
	if (autoin_padanalog_i >= autoin_padanalog_n || now < autoin_padanalog[autoin_padanalog_i].vbl)
		return 0;
	*seat = autoin_padanalog[autoin_padanalog_i].seat;
	*right = autoin_padanalog[autoin_padanalog_i].right;
	*source = autoin_padanalog[autoin_padanalog_i].source;
	autoin_padanalog_i++;
	return 1;
}

/* The order "sweep" presses the buttons in (PSX bits: Select 0001, Start 0008, L2 0100, R2
 * 0200, L1 0400, R1 0800, Triangle 1000, Circle 2000, Cross 4000, Square 8000, then the
 * D-pad Up 0010, Right 0020, Down 0040, Left 0080): the same fourteen the GameCube padsweep
 * reaches. Script port k > 0 swaps the pair at k - 1 and k, so no two ports press them in
 * the same cyclic order; the D-pad stays last, where Stick D-pad presses it from the stick. */
static const unsigned short SWEEP_ORDER[14] = {
	0x0001, 0x0008, 0x0100, 0x0200, 0x0400, 0x0800, 0x1000, 0x2000, 0x4000, 0x8000,
	0x0010, 0x0020, 0x0040, 0x0080,
};
#define SWEEP_HOLD   3                    /* vblanks each button is held, and released, for */
#define SWEEP_BTN    (14 * 2 * SWEEP_HOLD)
#define SWEEP_STEP   4                    /* stick values 0, 4, .. 252, 255 */
#define SWEEP_RAMP   (256 / SWEEP_STEP + 1)
#define SWEEP_PERIOD (SWEEP_BTN + 2 * SWEEP_RAMP)

/* "sweep": this vblank's generated presses (PSX order, a set bit is held) and sticks (LX LY
 * RX RY, 0..255, 128 at rest) for a script port. Each period: the buttons one at a time,
 * then LX and RX together end to end, then LY and RY. Returns 0 when the port has none. */
int autoinput_sweep(int port, unsigned short *press, unsigned char *sticks)
{
	unsigned t;
	int i;
	autoinput_load();
	if (port == 0 && autoin_stick_n && frame_counter >= autoin_stick[0].vbl &&
	    !(autoin_sweeps & 1 && frame_counter >= autoin_sweep_vbl[0])) {
		i = autoin_stick_n - 1;
		while (i > 0 && frame_counter < autoin_stick[i].vbl)
			i--;
		sticks[0] = autoin_stick[i].lx;
		sticks[1] = autoin_stick[i].ly;
		sticks[2] = sticks[3] = 128;
		*press = 0;
		return 1;
	}
	if (port < 0 || port >= AUTOIN_PORTS || !(autoin_sweeps >> port & 1) || frame_counter < autoin_sweep_vbl[port])
		return 0;
	t = (frame_counter - autoin_sweep_vbl[port]) % SWEEP_PERIOD;
	sticks[0] = sticks[1] = sticks[2] = sticks[3] = 128;
	*press = 0;
	if (t < SWEEP_BTN) {
		if ((t / SWEEP_HOLD) & 1)   /* every other step is a release, so each press is its own */
			return 1;
		i = (int)(t / SWEEP_HOLD / 2);
		if (port > 0 && i == port - 1)
			i++;
		else if (port > 0 && i == port)
			i--;
		*press = SWEEP_ORDER[i];
		return 1;
	}
	t -= SWEEP_BTN;
	{
		unsigned v = (t % SWEEP_RAMP) * SWEEP_STEP;
		int a = t < SWEEP_RAMP ? 0 : 1;   /* 0: the X axes, 1: the Y axes */
		if (v > 255) v = 255;
		sticks[a] = sticks[a + 2] = (unsigned char)v;
	}
	return 1;
}
/* The script drives GameCube pad 1 (padsweep, gcpress): it counts as plugged in. Dolphin's
 * emulated pad with no host device bound (the test profiles) reports none (controller-GC.c). */
int autoinput_gcpad(void)
{
	return autoinput_padsweep_vbl || autoin_gcpress_n;
}

/* "gcpress": the raw GameCube buttons the script holds now */
unsigned autoinput_gcpress(void)
{
	unsigned m = 0;
	int i;
	for (i = 0; i < autoin_gcpress_n; i++)
		if (frame_counter >= autoin_gcpress[i].vbl && frame_counter - autoin_gcpress[i].vbl < 10)
			m |= autoin_gcpress[i].mask;
	return m;
}

/* "irfake": the pointer the script gives now, 1 if there is one */
int autoinput_irfake(int *x, int *y)
{
	int i;
	autoinput_load();
	if (!autoin_irfake_n || frame_counter < autoin_irfake[0].vbl)
		return 0;
	for (i = autoin_irfake_n - 1; i > 0 && frame_counter < autoin_irfake[i].vbl; i--)
		;
	*x = autoin_irfake[i].x;
	*y = autoin_irfake[i].y;
	return 1;
}

/* The lines are in vblank order (a recording always is), so the mask is found by walking
 * forward from the last poll, not by reading the whole script every time. */
unsigned short autoinput_mask(int port)
{
	unsigned short m;
	if (port < 0 || port >= AUTOIN_PORTS)
		return 0;
	PERF_INC(ai_calls);
	autoinput_load();
	if (frame_counter < autoin_fc[port]) {    /* the clock went back: a state load, a new game */
		autoin_cur[port] = 0;
		autoin_m[port] = 0;
	}
	autoin_fc[port] = frame_counter;
	while (autoin_cur[port] < autoin_n && (frame_counter > autoin[autoin_cur[port]].vbl ||
	       (frame_counter == autoin[autoin_cur[port]].vbl && rd_n[port] >= autoin[autoin_cur[port]].idx))) {
		if (autoin[autoin_cur[port]].port == port) {
			autoin_m[port] = autoin[autoin_cur[port]].mask;
			if (!autoin[autoin_cur[port]].idx && autoin[autoin_cur[port]].vbl == frame_counter)
				rd_applied_fc[port] = frame_counter;
		}
		autoin_cur[port]++;
	}
	m = autoin_m[port];
	if (port == 0 && (autoin_ev_first || m != autoin_ev_last)) {   /* perf.log: port 1 only */
		perf_autoinput_event(frame_counter, m);
		autoin_ev_last = m;
		autoin_ev_first = 0;
	}
	return m;
}

extern virtualControllers_t virtualControllers[NUM_VIRTUAL_CONTROLLERS];

/* "record": the real pad's buttons on a port (0 = port 1, 1 = port 2; PSX order, a set bit
 * is a press), called on every poll. Each change is written and synced at once, so a run
 * that is closed early keeps what was recorded up to then. Port 2 is written only while it
 * has a controller: a playback then connects port 2 exactly when the recording had it. */
void autoinput_record(int port, unsigned short real)
{
	static int last[2] = { -1, -1 };
	static unsigned alive, synced;
	if (port < 0 || port > 1)
		return;
	autoinput_read_tick(port);   /* every read, recording or playing back */
	if (!autoin_rec) {
		last[port] = -1;
		return;
	}
	/* Every 5 seconds: how far the recording got, so one ended by closing the window says
	 * where it stopped (scripts/movie_capture.sh takes the length from it). The lines go to
	 * the card every 30 s, not at each change: an fsync stalls the frame, and one per button
	 * press was a stutter while recording. A chain that ends normally unmounts the card and
	 * writes everything; a window closed early can lose its last 30 s. */
	if (frame_counter >= alive + 300) {
		alive = frame_counter;
		fprintf(autoin_rec, "# alive %u\n", (unsigned)frame_counter);
		fflush(autoin_rec);
		if (frame_counter >= synced + 1800) {
			synced = frame_counter;
			fsync(fileno(autoin_rec));
		}
	}
	if (real == last[port] || (port == 1 && !virtualControllers[1].inUse))
		return;
	if (last[port] < 0)   /* the first poll: say whether the recording can see a pad at all */
		fprintf(autoin_rec, "# recorded by WiiStation (\"record\"); port %d %s"
			" (automatic assignment %s, GameCube pad %d %s)\n", port + 1,
			virtualControllers[port].inUse ? "has a controller" :
			"has NO controller, so no press is seen",
			padAutoAssign ? "on" : "off", port + 1,
			controller_GC.available[port] ? "seen" : "not seen");
	last[port] = real;
	if (rd_n[port])   /* not the vblank's first read: say which, so playback uses the same one */
		fprintf(autoin_rec, "%s%u %04x %u\n", port ? "p2 " : "", (unsigned)frame_counter, real, rd_n[port]);
	else
		fprintf(autoin_rec, "%s%u %04x\n", port ? "p2 " : "", (unsigned)frame_counter, real);
}

/* "record": the sticks the game gets on a port (LX LY RX RY), after autoinput_record on the
 * same read (it counts the reads). A line at each change, and one at the first read. */
void autoinput_record_sticks(int port, const unsigned char st[4])
{
	static int have[2];
	static unsigned char last[2][4];
	if (port < 0 || port > 1)
		return;
	if (!autoin_rec) {
		have[port] = 0;
		return;
	}
	if (!CONTROLLERTYPE_HAS_ANALOG(controllerType))   /* a digital pad: the game reads no sticks */
		return;
	if ((port == 1 && !virtualControllers[1].inUse) || (have[port] && !memcmp(last[port], st, 4)))
		return;
	have[port] = 1;
	memcpy(last[port], st, 4);
	if (rd_n[port])
		fprintf(autoin_rec, "sticks %d %u %u %u %u %u %u\n", port + 1, (unsigned)frame_counter,
			st[0], st[1], st[2], st[3], rd_n[port]);
	else
		fprintf(autoin_rec, "sticks %d %u %u %u %u %u\n", port + 1, (unsigned)frame_counter,
			st[0], st[1], st[2], st[3]);
}

/* "sticks" lines: the sticks a script holds on a port now. Returns 0 when it has none for this
 * port (yet): the controller's own sticks stay. Called after autoinput_mask on the same read. */
int autoinput_sticks(int port, unsigned char st[4])
{
	int i;
	if (port < 0 || port > 1 || !autoin_stk_n)
		return 0;
	if (frame_counter < autoin_stk_fc[port]) {   /* the clock went back: a state load, a new game */
		autoin_stk_cur[port] = 0;
		autoin_stk_on[port] = 0;
	}
	autoin_stk_fc[port] = frame_counter;
	for (i = autoin_stk_cur[port]; i < autoin_stk_n && (frame_counter > autoin_stk[i].vbl ||
	     (frame_counter == autoin_stk[i].vbl && rd_n[port] >= autoin_stk[i].idx)); i++)
		if (autoin_stk[i].port == port) {
			memcpy(autoin_stk_now[port], autoin_stk[i].v, 4);
			autoin_stk_on[port] = 1;   /* from its first line on, the script drives this port's sticks */
		}
	autoin_stk_cur[port] = i;
	if (autoin_stk_on[port])
		memcpy(st, autoin_stk_now[port], 4);
	return autoin_stk_on[port];
}

extern volatile int stop;
extern volatile int stop_menu;   /* GamecubeMain.cpp: this stop is for the menu (go() menu_stop_wait) */

// Use to invoke func on the mapped controller with args
#define DO_CONTROL(Control,func,args...) \
	virtualControllers[Control].control->func( \
		virtualControllers[Control].number, ## args)

void assign_controller(int wv, controller_t* type, int wp);

static BUTTONS PAD_1;
static BUTTONS PAD_2;

//extern unsigned int m_psxfix_controller1 ;
//extern unsigned int m_psxfix_controller2 ;
//extern unsigned int m_psxfix_controller3 ;
//extern unsigned int m_psxfix_controller4 ;
//extern unsigned int m_psxfix_multitap ;


static unsigned char buf[256];
unsigned char stdpar[10] = { 0x00, 0x41, 0x5a, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
unsigned char mousepar[8] = { 0x00, 0x12, 0x5a, 0xff, 0xff, 0xff, 0xff };
unsigned char analogpar[10] = { 0x00, 0xff, 0x5a, 0xff, 0xff,0xff,0xff,0xff,0xff };
//unsigned char multipar[36] = { 0x00, 0x80, 0x5a, 0xff, 0xff,0xff,0xff,0xff,0xff };

static int bufcount, bufc;

//PadDataS padd1, padd2;
//int readnopoll( int port );
//void xbox_read_sticks( unsigned int port, unsigned char *lx, unsigned char *ly, unsigned char *rx, unsigned char *ry ) ;

long PAD__readPort1(PadDataS* ppad)
{
	int Control = 0;
#if defined(WII) && !defined(NO_BT)
	//Need to switch between Classic and WiimoteNunchuck if user swapped extensions
	if (padType[virtualControllers[Control].number] == PADTYPE_WII)
	{
		if (virtualControllers[Control].control != &controller_WiiUPro &&
			virtualControllers[Control].control != &controller_WiiUGamepad)
		{
			if (virtualControllers[Control].control == &controller_Classic &&
				!controller_Classic.available[virtualControllers[Control].number] &&
				controller_WiimoteNunchuk.available[virtualControllers[Control].number])
				assign_controller(Control, &controller_WiimoteNunchuk, virtualControllers[Control].number);
			else if (virtualControllers[Control].control == &controller_WiimoteNunchuk &&
				!controller_WiimoteNunchuk.available[virtualControllers[Control].number] &&
				controller_Classic.available[virtualControllers[Control].number])
				assign_controller(Control, &controller_Classic, virtualControllers[Control].number);
		}
	}
#endif
	if(virtualControllers[Control].inUse)
		if(DO_CONTROL(Control, GetKeys, (BUTTONS*)&PAD_1, virtualControllers[Control].config))
			stop = stop_menu = 1;


    autoinput_record(0, ~PAD_1.btns.All & 0xFFFF);
    ppad->buttonStatus = (PAD_1.btns.All&0xFFFF) & ~autoinput_mask(0);   /* active low: clearing a bit presses it */
	if ( controllerType == CONTROLLERTYPE_ANALOG )
	{
		ppad->controllerType = PSE_PAD_TYPE_ANALOGPAD; 
		//ppad->controllerType = PSE_PAD_TYPE_ANALOGJOY ;
		ppad->leftJoyX = PAD_1.leftStickX; ppad->leftJoyY = PAD_1.leftStickY;
		ppad->rightJoyX = PAD_1.rightStickX; ppad->rightJoyY = PAD_1.rightStickY;
	}
	else
	{
		ppad->controllerType = PSE_PAD_TYPE_STANDARD; // standard
		ppad->rightJoyX = ppad->rightJoyY = ppad->leftJoyX = ppad->leftJoyY = 128 ;
	}

	return 0 ;
}

long PAD__readPort2(PadDataS* ppad)
{
	int Control = 1;
#if defined(WII) && !defined(NO_BT)
	//Need to switch between Classic and WiimoteNunchuck if user swapped extensions
	if (padType[virtualControllers[Control].number] == PADTYPE_WII)
	{
		if (virtualControllers[Control].control != &controller_WiiUPro &&
			virtualControllers[Control].control != &controller_WiiUGamepad)
		{
			if (virtualControllers[Control].control == &controller_Classic &&
				!controller_Classic.available[virtualControllers[Control].number] &&
				controller_WiimoteNunchuk.available[virtualControllers[Control].number])
				assign_controller(Control, &controller_WiimoteNunchuk, virtualControllers[Control].number);
			else if (virtualControllers[Control].control == &controller_WiimoteNunchuk &&
				!controller_WiimoteNunchuk.available[virtualControllers[Control].number] &&
				controller_Classic.available[virtualControllers[Control].number])
				assign_controller(Control, &controller_Classic, virtualControllers[Control].number);
		}
	}
#endif
	if(virtualControllers[Control].inUse)
		if(DO_CONTROL(Control, GetKeys, (BUTTONS*)&PAD_2, virtualControllers[Control].config))
			stop = stop_menu = 1;


    autoinput_record(1, ~PAD_2.btns.All & 0xFFFF);
    ppad->buttonStatus = (PAD_2.btns.All&0xFFFF) & ~autoinput_mask(1);
	if ( controllerType == CONTROLLERTYPE_ANALOG )
	{
		ppad->controllerType = PSE_PAD_TYPE_ANALOGPAD; 
		//ppad->controllerType = PSE_PAD_TYPE_ANALOGJOY ;
		ppad->leftJoyX = PAD_2.leftStickX; ppad->leftJoyY = PAD_2.leftStickY;
		ppad->rightJoyX = PAD_2.rightStickX; ppad->rightJoyY = PAD_2.rightStickY;
	}
	else
	{
		ppad->controllerType = PSE_PAD_TYPE_STANDARD; // standard
		ppad->rightJoyX = ppad->rightJoyY = ppad->leftJoyX = ppad->leftJoyY = 128 ;
	}

	return 0 ;
}

unsigned char _PADstartPoll(PadDataS *pad, unsigned int ismultitap) {
	//int i ;
	//unsigned short value ;
	bufc = 0;

	if ( ismultitap )
	{
/* TODO: Implement 0,1,or 2 multitaps and integrate with gc_input
		buf[0] = 0x00 ;
		buf[1] = 0x80 ;
		buf[2] = 0x5a ;

		for ( i = 0 ; i < 4 ; i++ )
		{
			value = readnopoll( i ) ;
			buf[ (i*8) + 3] = 0x41 ;
			buf[ (i*8) + 4] = 0x5a ;
			buf[ (i*8) + 5] = value & 0xff ;
			buf[ (i*8) + 6] = value >> 8 ;
			buf[ (i*8) + 7] = 0xFF ;
			buf[ (i*8) + 8] = 0xFF ;
			buf[ (i*8) + 9] = 0xFF ;
			buf[ (i*8) + 10]= 0xFF ;
		}

		if ( m_psxfix_controller1 )
		{
			buf[ (0*8) + 3] = 0x73 ;
//			xbox_read_sticks( 0, &(buf[ (0*8) + 9]), &(buf[ (0*8) + 10]), &(buf[ (0*8) + 7]), &(buf[ (0*8) + 8]) ) ;
		}
		if ( m_psxfix_controller2 )
		{
			buf[ (1*8) + 3] = 0x73 ;
//			xbox_read_sticks( 1, &(buf[ (1*8) + 9]), &(buf[ (1*8) + 10]), &(buf[ (1*8) + 7]), &(buf[ (1*8) + 8]) ) ;
		}
		if ( m_psxfix_controller3 )
		{
			buf[ (2*8) + 3] = 0x73 ;
//			xbox_read_sticks( 2, &(buf[ (2*8) + 9]), &(buf[ (2*8) + 10]), &(buf[ (2*8) + 7]), &(buf[ (2*8) + 8]) ) ;
		}
		if ( m_psxfix_controller4 )
		{
			buf[ (3*8) + 3] = 0x73 ;
//			xbox_read_sticks( 3, &(buf[ (3*8) + 9]), &(buf[ (3*8) + 10]), &(buf[ (3*8) + 7]), &(buf[ (3*8) + 8]) ) ;
		}
		bufcount = 34;
*/
	}
	else
	{
		switch (pad->controllerType) {
			case PSE_PAD_TYPE_MOUSE:
				mousepar[3] = pad->buttonStatus & 0xff;
				mousepar[4] = pad->buttonStatus >> 8;
				mousepar[5] = pad->moveX;
				mousepar[6] = pad->moveY;

				memcpy(buf, mousepar, 7);
				bufcount = 6;
				break;
			case PSE_PAD_TYPE_ANALOGPAD: // scph1150
				analogpar[1] = 0x73;
				analogpar[3] = pad->buttonStatus & 0xff;
				analogpar[4] = pad->buttonStatus >> 8;
				analogpar[5] = pad->rightJoyX;
				analogpar[6] = pad->rightJoyY;
				analogpar[7] = pad->leftJoyX;
				analogpar[8] = pad->leftJoyY;

				memcpy(buf, analogpar, 9);
				bufcount = 8;
				break;
			case PSE_PAD_TYPE_ANALOGJOY: // scph1110
				analogpar[1] = 0x53;
				analogpar[3] = pad->buttonStatus & 0xff;
				analogpar[4] = pad->buttonStatus >> 8;
				analogpar[5] = pad->rightJoyX;
				analogpar[6] = pad->rightJoyY;
				analogpar[7] = pad->leftJoyX;
				analogpar[8] = pad->leftJoyY;

				memcpy(buf, analogpar, 9);
				bufcount = 8;
				break;
			case 0 : //nothing plugged in
				buf[0] = 0xFF ;
				buf[1] = 0xFF ;
				buf[2] = 0xFF ;
				buf[3] = 0xFF ;
				buf[4] = 0xFF ;
				bufcount = 4 ;
				break ;
			case PSE_PAD_TYPE_STANDARD:
			default:
				stdpar[3] = pad->buttonStatus & 0xff;
				stdpar[4] = pad->buttonStatus >> 8;

				memcpy(buf, stdpar, 5);
				bufcount = 4;
		}
	}

	//writexbox("ending padpoll\r\n") ;
	return buf[bufc++];
}

unsigned char PAD__poll(const unsigned char value) {
	//writexbox("padpoll\r\n") ;
	if (bufc > bufcount) return 0xff;
	return buf[bufc++];
}

unsigned char PAD__startPoll(int pad) {
	PadDataS padd;

	//writexbox("pad1 startpoll\r\n") ;

	memset( &padd, 0, sizeof(padd) ) ;

	if (pad == 1)	PAD__readPort1(&padd);
	else			PAD__readPort2(&padd);

//	return _PADstartPoll(&padd, m_psxfix_multitap);
	return _PADstartPoll(&padd, 0);
}
