/**
 * WiiSX - MenuContext.cpp
 * Copyright (C) 2009, 2010 sepp256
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

#include "MenuEngine.h"	/* before the libgui headers: Button.h's include guard is BUTTON_H, a name the engine uses */
#include "MenuContext.h"
#include "../libgui/MenuLayout.h"
#include "../../wii/perf_prof.h"
#include "../../wii/hb_probe.h"
#include "../../wii/ws_paths.h"   /* WS_ROOT */
#include "../libgui/FocusManager.h"
#include "../libgui/CursorManager.h"
#include "../libgui/InputManager.h"
#include "../../wii/gc_input/controller.h"
#ifdef PERF_PROF
#include "pages/PlaygroundPages.h"   /* PG_MENUPAGE, PG_COUNT: the Playground's menupage numbers */
#endif

extern bool AutobootBios;      /* GamecubeMain.cpp: autoboot.txt said "BIOS" */
extern int AutobootSmbBench;  /* GamecubeMain.cpp: the chain line's SmbBench=N (bits: 1 reads, 2 mount rounds) */
void Func_ExecuteBios();       /* SettingsFrame.cpp */
void Func_LoadFromSD();        /* ExplorerSources.cpp */
void Func_LoadFromDVD();       /* ExplorerSources.cpp */
void ExitToLoaderNow();       /* MainFrame.cpp: Quit, answered Yes */
void Func_LoadFromSamba();     /* ExplorerSources.cpp */
extern "C" {
#include "../../wii/fileBrowser/fileBrowser-SMB.h"   /* fileBrowser_waitForShare */
#include "../../wii/fileBrowser/smb2dev.h"   /* smb2dev_bench (SmbBench=1 chain lines, PERF_PROF) */
}
extern "C" void glResetCacheRegion(void);
extern int backFromMenu;
extern char originalMode;
#include "../../wii/hbc_home.h"
#include "../../wii/lab_net.h"
void lab_menu_exit(const char *report);   /* GamecubeMain.cpp: menu.log, results, back to HBC */
const char *fileBrowserFrame_LabFolder(void);   /* FileBrowserFrame.cpp: the folder the browser showed last */
void lab_game_exit(void);   /* GamecubeMain.cpp: a single run's report, then the end of a chain's last game */
extern "C" unsigned autoinput_labend_vblank;   /* PadWiiSX.c */
extern "C" int statetool_labend_hit(void);   /* statetool.cpp: the script's "labend" vblank stopped the game */
extern "C" int perf_chain_index(void);   /* GamecubeMain.cpp: 0 = no chain with games */
#include "../../features/achievements/achievements.h"
#include "../../features/achievements/ach_toast.h"
#include "../../features/players/players.h"
#include "AchievementsFrame.h"
extern BOOL hasLoadedISO;      /* GamecubeMain.cpp */
extern volatile char ws_shutdown;          /* GamecubeMain.cpp: 2 = back to the loader, through Gui.cpp's fade */
extern "C" void SysClose();

MenuContext *pMenuContext;

MenuContext::MenuContext(GXRModeObj *vmode)
		: currentActiveFrame(0),
		  mainFrame(0),
		  fileBrowserFrame(0),
		  currentRomFrame(0),
		  settingsFrame(0),
		  configureInputFrame(0),
		  configureButtonsFrame(0),
		  optionsFrame(0),
		  customizeCoopFrame(0),
		  usbPadTestFrame(0),
		  achievementsFrame(0),
		  playersFrame(0),
		  accountFrame(0),
		  discChangeFrame(0),
		  cheatsFrame(0),
		  cheatValueFrame(0),
		  saveStatesFrame(0),
		  stateSlotFrame(0),
		  shotGridFrame(0),
		  shotViewFrame(0),
		  activeIndex(0),
		  activeSubmenu(0)
{
	pMenuContext = this;
	for (int i = 0; i <= FRAME_LAST; i++)
	{
		focusMemory[i].button = NULL;
		focusMemory[i].submenu = 0;
	}

	menu::Gui::getInstance().setVmode(vmode);
	/* what libgui draws for the layers above it, every menu frame (Gui.h) */
	menu::Gui::getInstance().noticeHook = ach_toast_menu_draw;
	menu::Gui::getInstance().betweenFramesHook = players_between_frames;

	mainFrame = new MainFrame();
	fileBrowserFrame = new FileBrowserFrame();
	currentRomFrame = new CurrentRomFrame();
	settingsFrame = new SettingsFrame();
	configureInputFrame = new ConfigureInputFrame();
	configureButtonsFrame = new ConfigureButtonsFrame();
	optionsFrame = new OptionsFrame();
	customizeCoopFrame = new CustomizeCoopFrame();
	usbPadTestFrame = new UsbPadTestFrame();
	achievementsFrame = new AchievementsFrame();
	playersFrame = new PlayersFrame();
	accountFrame = new AccountFrame();
	discChangeFrame = new DiscChangeFrame();
	cheatsFrame = new CheatsFrame();
	cheatValueFrame = new CheatValueFrame();
	saveStatesFrame = new SaveStatesFrame();
	stateSlotFrame = new StateSlotFrame();
	shotGridFrame = new ShotGridFrame();
	shotViewFrame = new ShotViewFrame();

	menu::Gui::getInstance().addFrame(mainFrame);
	menu::Gui::getInstance().addFrame(fileBrowserFrame);
	menu::Gui::getInstance().addFrame(currentRomFrame);
	menu::Gui::getInstance().addFrame(settingsFrame);
	menu::Gui::getInstance().addFrame(configureInputFrame);
	menu::Gui::getInstance().addFrame(configureButtonsFrame);
	menu::Gui::getInstance().addFrame(optionsFrame);
	menu::Gui::getInstance().addFrame(customizeCoopFrame);
	menu::Gui::getInstance().addFrame(usbPadTestFrame);
	menu::Gui::getInstance().addFrame(achievementsFrame);
	menu::Gui::getInstance().addFrame(playersFrame);
	menu::Gui::getInstance().addFrame(accountFrame);
	menu::Gui::getInstance().addFrame(discChangeFrame);
	menu::Gui::getInstance().addFrame(cheatsFrame);
	menu::Gui::getInstance().addFrame(cheatValueFrame);
	menu::Gui::getInstance().addFrame(saveStatesFrame);
	menu::Gui::getInstance().addFrame(stateSlotFrame);
	menu::Gui::getInstance().addFrame(shotGridFrame);
	menu::Gui::getInstance().addFrame(shotViewFrame);
#ifdef PERF_PROF
	/* debug builds' Playground: built on first open (playgroundView), not here */
	for (int v = 0; v <= FRAME_PLAYGROUND_LAST - FRAME_PLAYGROUND; v++)
		playgroundFrame[v] = NULL;
#endif

	menu::Focus::getInstance().setPointer(-1);

	// Don't show the menu if we autoboot a game.
	if (!strlen(&AutobootROM[0]))
		setActiveFrame(FRAME_MAIN);
}

MenuContext::~MenuContext()
{
#ifdef PERF_PROF
	for (int v = 0; v <= FRAME_PLAYGROUND_LAST - FRAME_PLAYGROUND; v++)
		if (playgroundFrame[v])		/* never opened: never built */
			delete playgroundFrame[v];
#endif
	delete shotViewFrame;
	delete shotGridFrame;
	delete stateSlotFrame;
	delete saveStatesFrame;
	delete cheatValueFrame;
	delete cheatsFrame;
	delete discChangeFrame;
	delete accountFrame;
	delete playersFrame;
	delete achievementsFrame;
	delete usbPadTestFrame;
	delete customizeCoopFrame;
	delete optionsFrame;
	delete configureButtonsFrame;
	delete configureInputFrame;
	delete settingsFrame;
	delete currentRomFrame;
	delete fileBrowserFrame;
	delete mainFrame;
	pMenuContext = NULL;
}

/* sd:/wiistation/autoinput.txt's "menupage <n>": see PadWiiSX.c, where it is parsed. */
extern "C" {
	void autoinput_load(void);
	void autoinput_reset(const char *path);
	extern unsigned autoinput_menupage;
	extern unsigned autoinput_menutour[160], autoinput_menutours;
	extern unsigned autoinput_menuopen_page;
	extern unsigned autoinput_menukeys_frame;
	extern char autoinput_menukeys[64];
	extern char autoinput_menubrowse[96];
	extern int autoinput_labwalk;
	extern char autoinput_menuclick[32];
	extern unsigned autoinput_menuclicks, autoinput_menuclick_frame;
	void SettingsFrame_ScriptClick(const char *name, int n);
}

bool MainFrame_gameStarted();   /* MainFrame.cpp */
void Func_PlayGame();            /* MainFrame.cpp */
extern "C" unsigned autoinput_menutourgap;   /* PadWiiSX.c: "menutourgap <frames>" */
#ifdef PERF_PROF
extern "C" void SysPrintf(const char *fmt, ...);
#endif

#ifdef PERF_PROF
/* The menu's CPU per page of a scripted tour (MENU_PLAN Part 1 step 1, MENU_FORMS_PLAN step 1): Gui::draw's own
 * counters (perf_prof.h menu_*) since the page opened, to tty.log as one line per page when the next page opens
 * or the walk ends: "menucpu: page=P frames=N draw_us=D menu_us=M strings=S". draw_us is the CPU work before
 * swapBuffers; menu_us adds the wait for the vertical blank. Debug builds only; nothing per frame. */
static void menuCpuPage(unsigned next)
{
	static unsigned page, frames0, strings0;
	static unsigned long long draw0, all0;
	if (page)
		SysPrintf("menucpu: page=%u frames=%u draw_us=%llu menu_us=%llu strings=%u\n", page,
			(unsigned)(g_perf.menu_frames - frames0), (unsigned long long)(g_perf.menu_draw_us - draw0),
			(unsigned long long)(g_perf.menu_us - all0), (unsigned)(g_perf.menu_strings - strings0));
	page = next;
	frames0 = g_perf.menu_frames;
	strings0 = g_perf.menu_strings;
	draw0 = g_perf.menu_draw_us;
	all0 = g_perf.menu_us;
}
#endif

/* The state of a lab menu walk (see lab_walk_tick) */
static unsigned labPages, labLastPage, labFrame, labEnd;   /* labEnd: set when the script is read, in isRunning */
static int labShareRc;   /* page 71: what fileBrowser_waitForShare returned (0, or an SMB_ code); only reported once labShareWaited */
static bool labShareWaited;

/* The walk's ends, once per menu frame: isRunning calls it, and so does every modal message box (libgui
 * MessageBox.cpp) in its own draw loop, which never returns to isRunning: a walk that loaded a game stops at the
 * "Game Loaded" box until a button is pressed, and the end below was never reached (2026-11-27). Does not return
 * when it ends the run. */
extern "C" void lab_walk_tick(void)
{
	/* wii_lab.py gave up waiting and sent STOP (lab_net.c): report what there is and go back to HBC. */
	if (lab_stop_requested()) {
		char rep[400];
		snprintf(rep, sizeof rep, "menu walk: ok=0 pages=%u last_page=%u keys=%u frames=%u end=pc stop loaded_game=%d notes=%u folder=%s",
			labPages, labLastPage, (unsigned)strlen(autoinput_menukeys), labFrame, hasLoadedISO ? 1 : 0,
			ach_toast_menu_notes(), fileBrowserFrame_LabFolder());
		lab_menu_exit(rep);
	}

	/* Lab mode (scripts/wii_run.py --menu): the walk is over when its script is (labEnd), or after
	 * 15 minutes whatever happens. Report it, send the results, back to HBC. Not in a lab chain or
	 * a single run: a lab chain that opens the menu in a game (menuopen, the achievements book)
	 * must go on, and a single run ends at its labend. A walk that loaded a game ends with its
	 * script all the same (loaded_game=1, ok=0): it used to sit in the game until someone came.
	 * A walk with a "menubrowse" and a "labwalk" line (the marker of scripts/autoinput/browser_*_walk.txt) ends like a
	 * lab walk in Dolphin too (menu.log on the card); menubrowse alone only picks the start folder. */
	static bool browseWalk;   /* sticky: loading a game resets the script (autoinput_reset), and with it menubrowse */
	if (autoinput_menubrowse[0] && autoinput_labwalk)
		browseWalk = true;
	if ((lab_active() || browseWalk) && !perf_chain_index() && !(hasLoadedISO && autoinput_labend_vblank)) {
		static unsigned long long labT0;
		if (!labT0)
			labT0 = perf_now_us();
		bool late = perf_now_us() - labT0 > 15ULL * 60 * 1000000;
		if (++labFrame >= 30 && ((labEnd && labFrame >= labEnd) || late)) {
			char rep[400];
			bool loaded = hasLoadedISO != 0;
			int n = snprintf(rep, sizeof rep, "menu walk: ok=%d pages=%u last_page=%u keys=%u frames=%u end=%s",
				late || loaded ? 0 : 1, labPages, labLastPage, (unsigned)strlen(autoinput_menukeys), labFrame,
				late ? "time limit" : "script end");
			n += snprintf(rep + n, sizeof rep - n, " loaded_game=%d notes=%u folder=%s", loaded ? 1 : 0,
				ach_toast_menu_notes(), fileBrowserFrame_LabFolder());
			if (labShareWaited)   /* 0 mounted, else an SMB_ code (SMB_CANCELLED = -114: Back in the loading box) */
				snprintf(rep + n, sizeof rep - n, " share_rc=%d", labShareRc);
#ifdef PERF_PROF
			menuCpuPage(0);   /* the last page's line */
			perf_report();    /* tty.log is written only at a report; and perf.log's menu: line */
#endif
			lab_menu_exit(rep);
		}
	}
}

bool MenuContext::isRunning()
{
	bool isRunning = true;

	/* The game stopped while an achievement pop-up was on screen: open the book on its detail */
	{
		unsigned id = ach_toast_take_jump();
		if (id && achievements_count())
			Func_AchievementsOpenOn(id);
	}

	achievements_idle();   /* Official mode: network completions while the menu is open */

	/* The Homebrew Channel's agent (hbc_home.c): HOME opens its overlay; an exit asked for
	 * from the PC leaves as Exit to Loader does, the game closed first. */
	if (hbc_home_menu_frame()) {
		if (hasLoadedISO)
			SysClose();
		ws_shutdown = 2;
	}
//	printf("MenuContext isRunning\n");


	/* A few frames in, so that the menu has drawn itself once and the video mode has
	 * settled, open the page the script asked for -- then never again. */
	{
		static int framesUntilMenuPage = 30, framesUntilOpenPage = 10;
		unsigned page = 0;
		static unsigned tourI, tourWait;
		if (tourI && tourI < autoinput_menutours && --tourWait == 0) {
			page = autoinput_menutour[tourI++];
			tourWait = autoinput_menutourgap ? autoinput_menutourgap : 60;
		}
		if (framesUntilMenuPage > 0 && --framesUntilMenuPage == 0) {
			perf_stack_log("menu frame 30");
			/* read the script anew: a read before the SD card was mounted (the controller
			 * assignment at power-on asks for scripted ports) found nothing, and kept that */
			autoinput_reset(WS_ROOT "autoinput.txt");
			autoinput_load();
			page = autoinput_menupage;
			const unsigned tourGap = autoinput_menutourgap ? autoinput_menutourgap : 60;
			if (autoinput_menutours) { page = autoinput_menutour[0]; tourI = 1; tourWait = tourGap; }
			/* Lab mode: the walk's last scheduled action plus ~1 s ends the run (labEnd, in menu
			 * frames); a script with nothing to do ends it at once. Without this a menu-only lab
			 * run sat in the menu until someone at the Wii left it (LRWii, 2026-11-04). */
			unsigned e = 0, n = strlen(autoinput_menukeys);
			if (autoinput_menupage || autoinput_menuopen_page) e = 90;
			if (autoinput_menutours && 30 + tourGap * autoinput_menutours + 60 > e) e = 30 + tourGap * autoinput_menutours + 60;
			if (n && autoinput_menukeys_frame + 12 * n + 60 > e) e = autoinput_menukeys_frame + 12 * n + 60;
			if (autoinput_menuclicks) {
				unsigned c = (autoinput_menuclick_frame ? autoinput_menuclick_frame : 40) + 60;
				if (c > e) e = c;
			}
			labEnd = (e ? e : 90) + 30;
		}
		/* "menuopen <vblank> <page>": the game stopped there for it; the page ten frames on */
		if (autoinput_menuopen_page && --framesUntilOpenPage <= 0) {
			page = autoinput_menuopen_page;
			autoinput_menuopen_page = 0;
			framesUntilOpenPage = 10;
		}
		if (page) {
#ifdef PERF_PROF
			SysPrintf("TP page=%u\n", page);   /* a tour page opens: scripts/menu_back_real.py reads the B presses that follow */
			menuCpuPage(page);
#endif
			labPages++;
			labLastPage = page;
			autoinput_menupage = page;
			if (autoinput_menupage >= 1 && autoinput_menupage <= 5)
				setActiveFrame(FRAME_SETTINGS,
					SettingsFrame::SUBMENU_GENERAL + (int)autoinput_menupage - 1);
			else if (autoinput_menupage >= 6 && autoinput_menupage <= 14)   /* 11 GPU, 12 Input, 13 SPU (Advanced tabs), 14 Achievements */
				setActiveFrame(FRAME_OPTIONS,
					OptionsFrame::PAGE_SOUND + (int)autoinput_menupage - 6);
			else if (autoinput_menupage == 15)   /* Current ISO > Achievements: the list */
				setActiveFrame(FRAME_ACHIEVEMENTS, 0);
			else if (autoinput_menupage == 18)   /* Players */
				setActiveFrame(FRAME_PLAYERS, 0);
			else if (autoinput_menupage == 16)   /* Current ISO */
				setActiveFrame(FRAME_CURRENTROM);
			else if (autoinput_menupage == 17)   /* Current ISO > Show ISO Info */
				setActiveFrame(FRAME_OPTIONS, OptionsFrame::PAGE_ISOINFO);
			else if (autoinput_menupage == 19)   /* Current ISO > Slot: the save-state slots */
				setActiveFrame(FRAME_SAVESTATES, 0);
			else if (autoinput_menupage == 20)   /* Configure Input */
				setActiveFrame(FRAME_CONFIGUREINPUT, ConfigureInputFrame::SUBMENU_REINIT);
			else if (autoinput_menupage >= 21 && autoinput_menupage <= 36)   /* Customize Co-Op */
				setActiveFrame(FRAME_CUSTOMIZECOOP, (int)autoinput_menupage - 21);
			else if (autoinput_menupage >= 40 && autoinput_menupage <= 65)
				setActiveFrame(FRAME_CONFIGUREBUTTONS, (int)autoinput_menupage - 40);   /* Configure Buttons, by virtual controller */
			else if (autoinput_menupage == 66)   /* USB Pad Test */
				setActiveFrame(FRAME_USBPADTEST, 0);
			else if (autoinput_menupage == 67)   /* Account (a Mii's login): the first Mii's, as Players > Edit opens it */
			{
				setActiveFrame(FRAME_ACCOUNT, 0);
				/* no Mii yet (they are read in a thread at start-up: menutour 18 67 waits on the Players
				 * page first): the page stays empty, no title and no list */
				if (players_count() > 0)
					accountFrame_Open(players_get(0)->key, players_get(0)->name);
			}
			else if (autoinput_menupage == 68)   /* Current ISO > Cheats (a game with a .cht file) */
				Func_Cheats();
			else if (autoinput_menupage == 69)   /* Cheats > the Value page of the first range cheat */
				Func_CheatsFirstValue();
			else if (autoinput_menupage == 70)
				Func_LoadFromSD();   /* Load ROM > Load from SD: the RomDir folders */
			else if (autoinput_menupage == 72)
				Func_LoadFromDVD();   /* Load ROM > Load from DVD: the disc mounted as dvd: */
			else if (autoinput_menupage == 71)
			{
				/* the share mounts a few seconds after the menu comes up; a Back or a failure to mount opens no browser */
				labShareRc = fileBrowser_waitForShare("smb:/");
				labShareWaited = true;
				if (!labShareRc)
					Func_LoadFromSamba();
			}
#ifdef PERF_PROF
			else if (autoinput_menupage >= PG_MENUPAGE && autoinput_menupage < PG_MENUPAGE + PG_COUNT)
				playground_open((int)autoinput_menupage - PG_MENUPAGE);   /* the Playground: 80 its index, 81-88 its sub-pages */
#endif
			else if (autoinput_menupage == 90)
				ExitToLoaderNow();   /* Main > Quit, answered Yes */
		}
	}

	/* Ten frames after that (or at the script's frame), press what the script asked for: late
	 * enough that the page has drawn itself once, so the frame dump holds both the before and
	 * the after. */
	{
		static unsigned menuFrame;
		if (++menuFrame == (autoinput_menuclick_frame ? autoinput_menuclick_frame : 40) && autoinput_menuclicks)
			SettingsFrame_ScriptClick(autoinput_menuclick, (int)autoinput_menuclicks);
	}

	/* The achievements book is open with a game started: the menu combination (the one that
	 * brought the menu up) goes straight back into the game. It counts as a new press only
	 * after it was seen released here, so the press that opened the menu does not send the
	 * game straight back. */
	{
		static bool armed;
		if (activeIndex != FRAME_ACHIEVEMENTS || !MainFrame_gameStarted())
			armed = false;
		else if (!menu::Input::getInstance().menuComboHeld())
			armed = true;
		else if (armed)
		{
			armed = false;
			Func_PlayGame();
		}
	}

	/* A single run (scripts/wii_run.py --single, a "labend <vblank>" line): the game stops at that vblank and the run
	 * is over. A menu opened in the game (menuopen) is over with its script, whether or not it resumed the game: the
	 * stopped game gets no vblank, so a run that waited for its labend there sat out the queue's 600 s (2026-11-20). */
	if (!perf_chain_index() && hasLoadedISO && autoinput_labend_vblank) {
		static unsigned menuFrames;
		static unsigned long long t0;
		if (!t0)
			t0 = perf_now_us();
		if (statetool_labend_hit() || (++menuFrames >= 30 && labEnd && menuFrames >= labEnd) ||
		    (lab_active() && perf_now_us() - t0 > 15ULL * 60 * 1000000))
			lab_game_exit();
	}

	lab_walk_tick();

	draw();

	return isRunning;
}

void MenuContext::setActiveFrame(int frameIndex)
{
	enterFrame(frameIndex, 0);
}

void MenuContext::enterFrame(int frameIndex, int submenu)
{
	menu::Focus &focus = menu::Focus::getInstance();
	bool back = focus.actionIsBack();
	menu::Component *returnTo = NULL;
#ifdef PERF_PROF
	SysPrintf("EF frame=%d sub=%d back=%d\n", frameIndex, submenu, back ? 1 : 0);   /* every page change: scripts/menu_back_real.py --flow */
#endif

	/* A screen left by a press that is not B remembers the button pressed, so that a Back to
	 * it can return there. A screen left with no press (a script) remembers nothing. */
	if (activeIndex && !back)
	{
		focusMemory[activeIndex].button = focus.actionTarget();
		focusMemory[activeIndex].submenu = activeSubmenu;
	}

	/* A Back takes what the screen remembers, but only for the tab it was left from. */
	if (back && frameIndex >= FRAME_MAIN && frameIndex <= FRAME_LAST)
	{
		if (focusMemory[frameIndex].submenu == submenu)
			returnTo = focusMemory[frameIndex].button;
		focusMemory[frameIndex].button = NULL;
	}

	if(currentActiveFrame)
		currentActiveFrame->hideFrame();

	switch(frameIndex) {
	case FRAME_MAIN:
		currentActiveFrame = mainFrame;
		break;
	case FRAME_FILEBROWSER:
		currentActiveFrame = fileBrowserFrame;
		break;
	case FRAME_CURRENTROM:
		currentActiveFrame = currentRomFrame;
		break;
	case FRAME_SETTINGS:
		currentActiveFrame = settingsFrame;
		break;
	case FRAME_CONFIGUREINPUT:
		currentActiveFrame = configureInputFrame;
		break;
	case FRAME_CONFIGUREBUTTONS:
		currentActiveFrame = configureButtonsFrame;
		break;
	case FRAME_OPTIONS:
		currentActiveFrame = optionsFrame;
		break;
	case FRAME_CUSTOMIZECOOP:
		currentActiveFrame = customizeCoopFrame;
		break;
	case FRAME_USBPADTEST:
		currentActiveFrame = usbPadTestFrame;
		break;
	case FRAME_ACHIEVEMENTS:
		currentActiveFrame = achievementsFrame;
		break;
	case FRAME_PLAYERS:
		currentActiveFrame = playersFrame;
		break;
	case FRAME_ACCOUNT:
		currentActiveFrame = accountFrame;
		break;
	case FRAME_DISCCHANGE:
		currentActiveFrame = discChangeFrame;
		break;
	case FRAME_CHEATS:
		currentActiveFrame = cheatsFrame;
		break;
	case FRAME_CHEATVALUE:
		currentActiveFrame = cheatValueFrame;
		break;
	case FRAME_SAVESTATES:
		currentActiveFrame = saveStatesFrame;
		break;
	case FRAME_STATESLOT:
		currentActiveFrame = stateSlotFrame;
		break;
	case FRAME_SHOTGRID:
		currentActiveFrame = shotGridFrame;
		break;
	case FRAME_SHOTVIEW:
		currentActiveFrame = shotViewFrame;
		break;
	default:
#ifdef PERF_PROF
		if (frameIndex >= FRAME_PLAYGROUND && frameIndex <= FRAME_PLAYGROUND_LAST)
		{
			currentActiveFrame = playgroundView(frameIndex);
			break;
		}
#endif	/* 0: no screen yet (a game started by an autoboot, with the menu never shown) */
		currentActiveFrame = NULL;
		break;
	}

	/* The logo goes where the frame's page table says (Frame::logoSpot: top right, bottom right, or
	 * none). Only this switch shows or hides it: a frame's own activateSubmenu() must not (Configure
	 * Input's constructor lays itself out with one, and hid the logo from start-up on).
	 * tests/menu_engine/run.sh checks every shipped page against the logo's box. */
	{
		const int spot = currentActiveFrame ? currentActiveFrame->logoSpot() : menu::engine::LOGO_SPOT_TOP;
		const bool bottom = spot == menu::engine::LOGO_SPOT_BOTTOM;
		menu::Gui::getInstance().menuLogo->setVisible(spot != menu::engine::LOGO_SPOT_NONE);
		menu::Gui::getInstance().menuLogo->setLocation(
			bottom ? LOGO_PAGE_X : LOGO_MAIN_X,
			bottom ? LOGO_PAGE_Y : LOGO_MAIN_Y, LOGO_Z);
	}

	if(currentActiveFrame)
	{
		currentActiveFrame->showFrame();
		menu::Focus::getInstance().setCurrentFrame(currentActiveFrame);
		menu::Cursor::getInstance().setCurrentFrame(currentActiveFrame);
	}

	focus.setReturnFocus(returnTo);
	activeIndex = frameIndex;
	activeSubmenu = submenu;
}

void MenuContext::setActiveFrame(int frameIndex, int submenu)
{
	enterFrame(frameIndex, submenu);
	if(currentActiveFrame) currentActiveFrame->activateSubmenu(submenu);
}

menu::Frame* MenuContext::getFrame(int frameIndex)
{
	menu::Frame* pFrame = NULL;
	switch(frameIndex) {
	case FRAME_MAIN:
		pFrame = mainFrame;
		break;
	case FRAME_FILEBROWSER:
		pFrame = fileBrowserFrame;
		break;
	case FRAME_CURRENTROM:
		pFrame = currentRomFrame;
		break;
	case FRAME_SETTINGS:
		pFrame = settingsFrame;
		break;
	case FRAME_CONFIGUREINPUT:
		pFrame = configureInputFrame;
		break;
	case FRAME_CONFIGUREBUTTONS:
		pFrame = configureButtonsFrame;
		break;
	case FRAME_OPTIONS:
		pFrame = optionsFrame;
		break;
	case FRAME_CUSTOMIZECOOP:
		pFrame = customizeCoopFrame;
		break;
	case FRAME_USBPADTEST:
		pFrame = usbPadTestFrame;
		break;
	case FRAME_ACHIEVEMENTS:
		pFrame = achievementsFrame;
		break;
	case FRAME_PLAYERS:
		pFrame = playersFrame;
		break;
	case FRAME_ACCOUNT:
		pFrame = accountFrame;
		break;
	case FRAME_DISCCHANGE:
		pFrame = discChangeFrame;
		break;
	case FRAME_CHEATS:
		pFrame = cheatsFrame;
		break;
	case FRAME_CHEATVALUE:
		pFrame = cheatValueFrame;
		break;
	case FRAME_SAVESTATES:
		pFrame = saveStatesFrame;
		break;
	case FRAME_STATESLOT:
		pFrame = stateSlotFrame;
		break;
	case FRAME_SHOTGRID:
		pFrame = shotGridFrame;
		break;
	case FRAME_SHOTVIEW:
		pFrame = shotViewFrame;
		break;
	default:
#ifdef PERF_PROF
		if (frameIndex >= FRAME_PLAYGROUND && frameIndex <= FRAME_PLAYGROUND_LAST)
			pFrame = playgroundView(frameIndex);
#endif
		break;
	}

	return pFrame;
}

#ifdef PERF_PROF
/* A Playground view's frame, built and added to the Gui the first time it is asked for, then kept */
PlaygroundFrame *MenuContext::playgroundView(int frameIndex)
{
	PlaygroundFrame *&f = playgroundFrame[frameIndex - FRAME_PLAYGROUND];
	if (!f)
	{
		f = new PlaygroundFrame(frameIndex - FRAME_PLAYGROUND);
		menu::Gui::getInstance().addFrame(f);
	}
	return f;
}
#endif

void MenuContext::draw()
{
	menu::Gui::getInstance().draw();
}

void MenuContext::Autoboot()
{
	/* The menu's first frame makes this object, and its constructor is what calls PAD_Init and WPAD_Init.
	 * A game started from argv or autoboot.txt draws no menu frame first: SysReset then read the pads with
	 * libogc's driver not set up and jumped to 0 (devwii, 2026-12-22, every build tried). */
	menu::Input::getInstance();

	if(AutobootBios)
	{
		/* Same preamble as enterGame() (PlayGame.cpp): one GUI frame so the video output
		 * is set up, a cleared EFB, the TV-mode switch request and a fresh
		 * texture cache. Without it the BIOS runs but the screen stays black. */
		AutobootBios = false;
		menu::Gui::getInstance().draw();
		menu::Gui::getInstance().gfx->clearEFB(MC_BLACK, GX_MAX_Z24);   /* far: OpenGX reads depth as bit 15 = 0 there (STP_BIT15.md) */
		if (originalMode)
			backFromMenu = 1;
		glResetCacheRegion();
		Func_ExecuteBios();
		return;
	}
	hb_phase("autoboot: open the folder", AutobootPath);
	if(strcasestr(AutobootPath,"sd:/") != NULL)
		Func_LoadFromSD();
	else if(strcasestr(AutobootPath,"smb:/") != NULL)
	{
		fileBrowser_waitForShare("smb:/");   /* a game on the share: the network thread mounts it after start-up */
#ifdef PERF_PROF
		if (AutobootSmbBench & 2) {   /* SmbBench=2: the mount rounds (connect, list, stat, open), test smb_mount_timing */
			/* In a chain the last game is still loaded, its image open on the share, and the rounds need none open
			 * ("smbmnt: skipped", games 2-5 of .runs/smbt_ref_dev1): close it as loadISO() would, which then has
			 * nothing to close. Not after a BIOS shell run (executedBios): loadISO() closes again then. */
			extern bool executedBios;   /* SettingsFrame.cpp */
			if (hasLoadedISO && !executedBios) {
				hb_phase("smb mount rounds: close the last game", "");
				SysClose();
				hasLoadedISO = FALSE;
				perf_mem_closed();   /* "gameclose:", as loadISO() prints it */
			}
			int r = smb2dev_mount_bench(AutobootPath);
			hb_phase("smb mount rounds", r ? "failed" : "done");
		}
		if (AutobootSmbBench & 1) {   /* SmbBench=1: the raw reads, over the game's folder */
			int r = smb2dev_bench(AutobootPath);
			hb_phase("smb bench", r ? "failed" : "done");
		}
		AutobootSmbBench = 0;
#endif
		Func_LoadFromSamba();
	}
	else if(strcasestr(AutobootPath,"dvd:/") != NULL)
		Func_LoadFromDVD();
	else
		Func_LoadFromUSB();

	hb_phase("autoboot: load the game", AutobootROM);
	fileBrowserFrame_AutoBootFile();
	hb_phase("autoboot: done", AutobootROM);
}
