/**
 * WiiSX - SettingsFrame.cpp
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

/*
 * The five Settings tabs. Each tab is a table of rows and buttons (pages/SettingsPages.h) bound to the
 * settings by key; every setting label and choice comes from the settings table (GamecubeMain.cpp).
 * This file builds the engine page from a tab, shows it on the page view (MenuPageView.h), runs a click
 * (a generic write of the setting, or the button's own action: settingsClick, by the id the table names).
 */

#include <sys/stat.h>
#include "MenuGlue.h"
#include "MenuPageView.h"

#include "MenuContext.h"
#include "MenuTypes.h"
#include "../../wii/perf_prof.h"
#include "../../wii/ws_file.h"	/* ws_atomic_open: settings.ini; ws_mkdirs */
#include "../../wii/ws_paths.h"	/* WS_ROOT, WS_SUB_SETTINGS_INI, ws_dev_pathf */
#include "../../wii/config_parse.h"	/* config_table: the counts a save shows */
#include "SettingsFrame.h"
#include "OptionsFrame.h"
#include "UsbPadTestFrame.h"	/* Func_UsbPadTest */
#include "MenuEngine.h"	/* before Button.h: its include guard is BUTTON_H, a name the engine uses */
#include "pages/SettingsPages.h"
#include "../libgui/Button.h"
#include "../libgui/TextBox.h"
#include "../libgui/IPLFont.h"
#include <string.h>
#include "../libgui/resources.h"
#include "../libgui/FocusManager.h"
#include "../libgui/CursorManager.h"
#include "../libgui/MessageBox.h"
#include "../i18n/gettext.h"
#include "../../wii/wiiSXconfig.h"
#include "../../core/psxcommon.h"
#include "../../wii/vm/vm.h"

#ifdef SHOW_DEBUG
#include "../../wii/DEBUG.h"
#endif // SHOW_DEBUG
extern "C" {
#include "../../wii/gc_input/controller.h"
#include "../../wii/fileBrowser/fileBrowser.h"
#include "../../wii/fileBrowser/fileBrowser-libfat.h"
#include "../../wii/fileBrowser/fileBrowser-CARD.h"
#include "../../core/gpu.h"
#include "../../../deps/opengx/GL/gl.h"
}

extern void Func_SetPlayGame();

void Func_ReturnFromSettingsFrame();
void SetFrameLimit();

extern "C" void VIDEO_SetTrapFilter(bool enable);

extern BOOL hasLoadedISO;
extern volatile int stop;
extern char menuActive;
extern MenuContext *pMenuContext;

extern "C" {
void SysReset();
int SysInit();
void SysClose();
void SysStartCPU();
void CheckCdrom();
void CheckPsxType();
void LoadCdrom();
void pauseAudio(void);  void pauseInput(void);
void resumeAudio(void); void resumeInput(void);
void IplFont_loadFontFile(FILE* fontFile);
FILE* IplFont_getFontFile(char* sdUsb);
void psxResetRcntRate();
void pl_chg_psxtype(int is_pal_);
void gpuChangePsxType();
void setSpuInterpolation(int spuInterpolation);
void setSpuTempo(int soundTempo);
void SysPrintf(const char *fmt, ...);
}

/* The tab ids are the frame's SUBMENU_* (--page 1..5, setActiveFrame). */
static_assert(SettingsFrame::SUBMENU_GENERAL == SET_TAB_GENERAL && SettingsFrame::SUBMENU_VIDEO == SET_TAB_VIDEO &&
              SettingsFrame::SUBMENU_INPUT == SET_TAB_INPUT && SettingsFrame::SUBMENU_AUDIO == SET_TAB_AUDIO &&
              SettingsFrame::SUBMENU_SAVES == SET_TAB_SAVES, "SettingsFrame::SettingsSubmenus and SetTabId must agree");

/*  What a button shows and does, from its table entry (shared with the Options pages)  */

/* The setting a button edits, or NULL for an action. */
const SettingOption *segSetting(const SetSeg &g)
{
	return g.key ? settingByKey(g.key) : NULL;
}

/* The value a button stands for: its seg's, or for a SEG_EACH button the slot's. */
static int segValue(const SetSeg &g, const SettingOption *s, int slot)
{
	return g.value == SEGV_EACH ? s->min + slot : g.value;
}

/* A choice's name, a flag's label or a cycle's current name; an action's text. */
const char *segText(const SetSeg &g, int slot)
{
	if (g.textFn)
		return g.textFn();
	if (g.text)
		return g.text;
	const SettingOption *s = segSetting(g);
	if (!s)
		return g.name;
	if (g.value == SEGV_FLAG)
		return s->label;
	int v = g.value == SEGV_NEXT ? (int)*s->value : segValue(g, s, slot);
	if (v < s->min || v > s->max)
		v = s->min;	/* a value the settings file let through */
	return s->choices[v - s->min];
}

/* Lit: the setting holds this choice, or a flag is on. A cycle and an action are never lit. */
bool segLit(const SetSeg &g, int slot)
{
	if (g.lit)
		return g.lit();
	const SettingOption *s = segSetting(g);
	if (!s || g.value == SEGV_NEXT)
		return false;
	if (g.value == SEGV_FLAG)
		return *s->value == s->max;
	int cur = *s->value;
	if (g.value == SEGV_EACH && (cur < s->min || cur > s->max))
		cur = s->min;	/* a value the settings file parser let through: the first is lit */
	return cur == segValue(g, s, slot);
}

/* A click: the button's own function, or a write of its setting and then its apply function. */
void segPress(const SetSeg &g, int slot)
{
	if (g.act)
	{
		g.act();
		return;
	}
	const SettingOption *s = segSetting(g);
	if (!s)
		return;
	int v;
	if (g.value == SEGV_FLAG)
		v = *s->value == s->max ? s->min : s->max;
	else if (g.value == SEGV_NEXT)
		v = *s->value + 1 > s->max || *s->value + 1 < s->min ? s->min : *s->value + 1;
	else
		v = segValue(g, s, slot);
	*s->value = (char)v;
	if (g.apply)
		g.apply();
}

/* After a click: the texts and lit buttons follow the variables, and the readouts are read again. The layout
 * stays: a button's width is the layout's, a name that changes is drawn in it. */
void syncRows(menu::glue::PageView &view, const SetRow *rows, int n)
{
	for (int r = 0; r < n; r++)
	{
		const SetRow &s = rows[r];
		if (s.kind == eng::ROW_READOUT)
		{
			s.info(view.value(r), menu::glue::PageView::VALUE_LEN);
			continue;
		}
		const int slots = rowSlots(s, segSetting(s.seg[0]));
		for (int c = 0; c < slots; c++)
		{
			const SetSeg &g = s.seg[s.seg[0].value == SEGV_EACH ? 0 : c];
			view.setText(r, c, segText(g, c));
			view.setLit(r, c, segLit(g, c) && !s.noLit);
		}
	}
}

/*  The tab on show  */

static menu::glue::PageView	*view;
static const SetTab			*shown;			/* the tab on show */
static SetPage				SET_BUILT;		/* the tab on show, as the engine sees it (buildSettingsPage) */

/* Lays a tab out on the engine and puts its buttons and labels in place. Done when the tab is shown,
 * never per frame. */
static void showTab(int tabId)
{
	const SetTab &tab = SET_TABS_DEF[tabId];
	shown = &tab;

	view->hideAll();
	const SetBind bind = { segText, segLit, segSetting, NULL, hasLoadedISO != 0, false };
	buildSettingsPage(tabId, bind, SET_BUILT);
	for (int r = 0; r < tab.nRows; r++)
		for (int c = 0; c < setRowSegs(tab.rows[r]); c++)
		{
			const SetSeg &g = tab.rows[r].seg[c];
			view->mark(r, c, (g.value == SEGV_FLAG ? menu::glue::PageView::TOGGLE : 0) |
			                 (g.value == SEGV_NEXT ? menu::glue::PageView::CYCLE : 0) |
			                 (tab.rows[r].noLit ? menu::glue::PageView::FLAT : 0));
		}

	if (!view->show(SET_BUILT.page, true))
	{
		/* The tables are fixed, so this is a programming error. The tab stays hidden. */
		SysPrintf("SettingsFrame: tab %d does not fit the menu engine\n", tabId);
		return;
	}
	/* a row of actions: no segment is the current value */
	for (int r = 0; r < tab.nRows; r++)
		if (tab.rows[r].noLit)
			for (int c = 0; c < setRowSegs(tab.rows[r]); c++)
				view->setLit(r, c, false);
#ifdef PERF_PROF
	{
		static unsigned logged;		/* bit N: tab N has been checked and logged */
		if (!(logged & (1u << tabId)))
		{
			logged |= 1u << tabId;
			menu::glue::logProblems("SettingsFrame", SET_TAB_NAMES[tabId], SET_BUILT.page, view->layout());
		}
	}
#endif
}

static void syncTab(void)
{
	if (view && shown)
		syncRows(*view, shown->rows, shown->nRows);
}

/* Every click of the page view: a tab (row -1, slot = the tab's place in the row), or a button of a row. */
static void settingsAct(void *, int row, int slot)
{
	if (row < 0)
	{
		pMenuContext->setActiveFrame(MenuContext::FRAME_SETTINGS, SET_TAB_AT_POS[slot]);
		return;
	}
	segPress(shown->rows[row].seg[slot], slot);
	syncTab();
}

/*  The frame  */

SettingsFrame::SettingsFrame()
		: activeSubmenu(SUBMENU_VIDEO)
{
	view = new menu::glue::PageView(this, settingsAct, NULL,
	                                Func_ReturnFromSettingsFrame, "");
	for (int t = 0; t < SET_TAB_COUNT; t++)
		view->setTabText(t, SET_TAB_NAMES[SET_TAB_AT_POS[t]]);

	setDefaultFocus(view->tab(0));
	setBackFunc(Func_ReturnFromSettingsFrame);
	setEnabled(true);
	activateSubmenu(SUBMENU_VIDEO);
}

int SettingsFrame::logoSpot() const { return SET_LOGO; }

SettingsFrame::~SettingsFrame()
{
	delete view;
	view = NULL;
	shown = NULL;
}

void SettingsFrame::activateSubmenu(int submenu)
{
	if (submenu < 0 || submenu >= SET_TAB_COUNT)
		submenu = SUBMENU_VIDEO;
	activeSubmenu = submenu;
	showTab(submenu);

	/* Focus starts on the tab's own button; the help starts blank (hideAll). */
	setDefaultFocus(view->tab(setTabPos(submenu)));
}

void SettingsFrame::turn(int dir) { view->turn(SET_BUILT.page, dir); }

void SettingsFrame::drawChildren(menu::Graphics &gfx)
{
	if(isVisible())
	{
		view->update(SET_BUILT.page);

		//Draw buttons
		menu::ComponentList::const_iterator iteration;
		for (iteration = componentList.begin(); iteration != componentList.end(); ++iteration)
		{
			(*iteration)->draw(gfx);
		}
	}
}

/*  Buttons that do more than write a setting  */

/* A loaded game starts again with the new BIOS, core or renderer. */
static void restartGame(void)
{
	SysInit();
	CheckCdrom();
	SysReset();
	LoadCdrom();
	Func_SetPlayGame();
	menu::MessageBox::getInstance().setMessage("Game Reset");
}

static void setBiosDevice(int device)
{
	int needInit = 0;
	if (hasLoadedISO && biosDevice != device)
	{
		SysClose();
		needInit = 1;
	}
	biosDevice = device;
	if (hasLoadedISO && needInit)
		restartGame();
}

int biosFolderUsable(const char *dir);   /* biosSelect.cpp */

/* A usable BIOS in the device's BIOS folder, whatever its name: 0, else FILE_BROWSER_ERROR_NO_FILE */
int checkBiosExists(int testDevice)
{
	fileBrowser_file testFile;
	memset(&testFile, 0, sizeof(fileBrowser_file));

	biosFile_dir = (testDevice == BIOSDEVICE_SD) ? &biosDir_libfat_Default : &biosDir_libfat_USB;
	snprintf(&testFile.name[0], sizeof testFile.name, "%s", &biosFile_dir->name[0]);
	biosFile_readFile  = fileBrowser_libfat_readFile;
	biosFile_open      = fileBrowser_libfat_open;
	biosFile_init      = fileBrowser_libfat_init;
	biosFile_deinit    = fileBrowser_libfat_deinit;
	biosFile_init(&testFile);  //initialize the bios device (it might not be the same as ISO device)
	return biosFolderUsable(biosFile_dir->name) ? 0 : FILE_BROWSER_ERROR_NO_FILE;
}

/* A BIOS on SD or USB: without the file, HLE stays. */
static void tryBios(int device, const char *missing)
{
	if (checkBiosExists(device) == FILE_BROWSER_ERROR_NO_FILE)
	{
		menu::MessageBox::getInstance().setMessage(missing);
		device = BIOSDEVICE_HLE;
	}
	setBiosDevice(device);
}

bool executedBios = false;
bool executingBios = false;
void biosFileInit();

void Func_ExecuteBios()
{
	if (!hasLoadedISO)
	{
		frameLimit[0] = FRAMELIMIT_AUTO;
	    frameLimit[1] = FRAMELIMIT_AUTO;
		biosFileInit();
	}
	LoadCdBios = BOOTTHRUBIOS_YES;
	if(Config.HLE == BIOS_HLE) {
		menu::MessageBox::getInstance().setMessage("You must select a BIOS, not HLE");
		return;
	}
	if(hasLoadedISO || executedBios) {
		//TODO: Implement yes/no that current game will be reset
		SysClose();
	}

	//TODO: load/save memcards here
	if(SysInit() < 0) {
		menu::MessageBox::getInstance().setMessage("Failed to initialize system.\nTry loading an ISO.");
		return;
	}
	executedBios = true;
	executingBios = true;
	perf_reset();          /* same as go(): fresh counters and a fresh perf.log for this run */
	CheckCdrom();
	SysReset();
	pauseRemovalThread();
	resumeAudio();
	resumeInput();
	menuActive = 0;
	SysStartCPU();
	menuActive = 1;
	pauseInput();
	pauseAudio();
	continueRemovalThread();
}

/* The next language that has its font file on SD or USB, English after the last. */
static void selectLanguage(void)
{
    FILE* fontFile = NULL;
    do
	{
		lang++;
		if (lang > TURKISH)
		{
			lang = ENGLISH;
		}
		else
		{
			fontFile = IplFont_getFontFile("sd");
			if (fontFile == NULL)
			{
				fontFile = IplFont_getFontFile("usb");
			}
		}
	}
	while (lang != ENGLISH && fontFile == NULL);

    IplFont_loadFontFile(fontFile);
    ChangeLanguage();
}

extern void writeConfig(FILE* f);
extern void settingsSaved(void);   /* GamecubeMain.cpp: after a committed writeConfig */

/* A save's settings file before it is written: its settings, to count what the save changed. */
static void readSettingsTable(const char *path, config_table *t)
{
	FILE *f = fopen(path, "r");
	if (f) {
		config_table_read(t, f);
		fclose(f);
	}
}

/* The save's message: what (a whole literal, which the .lang files translate), then how many
 * settings the file holds now and how many of them it did not hold with that value before. */
static void savedMessage(const char *what, const char *path, config_table *before)
{
	config_table after = { 0 };
	char msg[128];
	readSettingsTable(path, &after);
	char counts[64];
	snprintf(counts, sizeof counts, gettext("%d settings, %d changed"), after.n, config_table_changed(before, &after));
	snprintf(msg, sizeof msg, "%s\n%s", gettext(what), counts);
	config_table_free(&after);
	menu::MessageBox::getInstance().setMessage(msg);
}

/* settings.ini on SD or USB. The messages stay whole literals: the .lang files translate them as a whole. */
static void saveSettingsTo(bool usb)
{
	const char *root = usb ? WS_USB_ROOT : WS_ROOT;
	const char *ini  = usb ? WS_USB_ROOT WS_SUB_SETTINGS_INI : WS_ROOT WS_SUB_SETTINGS_INI;
	struct stat s;
	ws_mkdirs(root);   /* a new card has no folder yet: make it */
	if (stat(root, &s)) {
		menu::MessageBox::getInstance().setMessage(usb ? "Error opening directory " WS_USB : "Error opening directory " WS_SD);
		return;
	}
	if (fileBrowser_libfat_init(usb ? &saveDir_libfat_USB : &saveDir_libfat_Default)) {   //only if device initialized ok
		char tmp[48];
		config_table before = { 0 };
		readSettingsTable(ini, &before);
		FILE* f = ws_atomic_open(ini, tmp, sizeof tmp);   /* a power cut keeps the old file */
		if(f) {
			writeConfig(f);                                   //write out the config
			if (!ws_atomic_commit(f, tmp, ini)) {
				settingsSaved();   /* only now: a failed save leaves the changes unsaved */
				savedMessage(usb ? "Saved settings to USB" : "Saved settings to SD", ini, &before);
				config_table_free(&before);
				return;
			}
		}
		config_table_free(&before);
	}
	menu::MessageBox::getInstance().setMessage(usb ? "Error saving settings to USB" : "Error saving settings to SD");
}

/* Save the settings for the game that is loaded, to <device>:/wiistation/settings/<CdromId>.ini:
 * only the settings that differ from settings.ini (writeGameConfig, GamecubeMain.cpp). The game
 * reads settings.ini, then this file on top, each time it starts. USB is used when it has the
 * settings folder, otherwise SD; ws_mkdirs creates the folder. */
extern int writeGameConfig(FILE* f);

static void saveGameSettings(void)
{
	struct stat s;
	char settingPathBuf[64], msg[128];
	extern char CdromId[10];
	if (!CdromId[0]) {   /* a PS-X EXE has no ID: "settings/.ini" would be no game's file */
		menu::MessageBox::getInstance().setMessage("This game has no ID: save to SD or USB");
		return;
	}
	bool usb = !stat(WS_USB_ROOT WS_SUB_SETTINGS "/", &s);
	const char* dev = usb ? "USB" : "SD";
	if (ws_dev_pathf(settingPathBuf, sizeof settingPathBuf, usb ? "usb" : "sd", WS_SUB_SETTINGS "/%s.ini", CdromId) &&
	    fileBrowser_libfat_init(usb ? &saveDir_libfat_USB : &saveDir_libfat_Default)) {   //only if device initialized ok
		char tmp[72];
		config_table before = { 0 }, after = { 0 };
		ws_mkdirs(settingPathBuf);
		readSettingsTable(settingPathBuf, &before);
		FILE* f = ws_atomic_open(settingPathBuf, tmp, sizeof tmp);   /* a power cut keeps the old file */
		if (f) {
			int n = writeGameConfig(f);
			if (!ws_atomic_commit(f, tmp, settingPathBuf)) {
				settingsSaved();   /* only now: a failed save leaves the changes unsaved */
				readSettingsTable(settingPathBuf, &after);
				snprintf(msg, sizeof msg, gettext("This game: %d setting(s) saved to %s, %d changed"), n, dev,
				         config_table_diff(&before, &after));
				config_table_free(&before);
				config_table_free(&after);
				menu::MessageBox::getInstance().setMessage(msg);
				return;
			}
		}
		config_table_free(&before);
	}
	snprintf(msg, sizeof msg, "Error saving settings to %s", dev);
	menu::MessageBox::getInstance().setMessage(msg);
}

void SetFrameLimit()
{
    if (gpuPtr == &oldSoftGpu)
    {
        gpuPtr->setframelimit(0);
    }
}

/* The Frame Rate cycle: Auto, PS1, TV, Unlimited, then Auto again. The stored values are the
 * FRAMERATE_ numbers, so the order is written out here. */
static void frameRateCycle(void)
{
	static const char order[] = { FRAMERATE_AUTO, FRAMERATE_PS1, FRAMERATE_TV, FRAMERATE_UNLIMITED };
	int i = 0;
	while (order[i] != frameRateMode)
		i++;
	frameRateMode = order[(i + 1) % 4];
	syncFrameLimit();
	SetFrameLimit();
}

/* The hooks that tell the emulator after the generic write of a setting. */
void applyOriginalMode(void) { displayModeChanged = 1; }

void applyTrapFilter(void)
{
	VIDEO_SetTrapFilter(trapFilter == TRAPFILTER_ENABLE);
}

void applyBilinear(void)
{
	if (gpuPlugin == OPEN_GX)
	{
		extern unsigned int gTexMovieName;
		glChgTextureFilter(gTexMovieName);
	}
}

void applyInterpolation(void) { setSpuInterpolation(spuInterpolation); }

static void forceNtscToggle(void)
{
	long oldPsxType = Config.PsxType;
	if(forceNTSC == FORCENTSC_ENABLE)
	{
		forceNTSC = FORCENTSC_DISABLE;
		if (hasLoadedISO)
		{
			CheckPsxType();
		}
	}
	else
	{
		forceNTSC = FORCENTSC_ENABLE;
		Config.PsxType = PSX_TYPE_NTSC;
	}

	if (hasLoadedISO && oldPsxType != Config.PsxType)
	{
		psxResetRcntRate();
		pl_chg_psxtype(Config.PsxType);
		gpuChangePsxType();

		SetFrameLimit();
	}
}

/* Called once when the Plugins page is left, with the pair the user settled on. Switching
 * either plugin with a game running means tearing the emulator down and building it again,
 * which is why it does not happen on every press of a cycling button. */
void ApplyPluginSelection(char wantCore, char wantGpu)
{
	int needInit = 0;

	if (hasLoadedISO && (dynacore != wantCore || gpuPlugin != wantGpu)) {
		SysClose();
		needInit = 1;
	}
	dynacore  = wantCore;
	gpuPlugin = wantGpu;

	if      (gpuPlugin == OLD_SOFT) gpuPtr = &oldSoftGpu;
	else if (gpuPlugin == NEW_SOFT) gpuPtr = &newSoftGpu;
	else                            gpuPtr = &glesGpu;

	if (hasLoadedISO && needInit) {
		if (dynacore == DYNACORE_DYNAREC)
			VM_Init(1024*1024, 256*1024);
		restartGame();
	}
}

/* What one memory card is, in one button: 0 Off, 1 Shared, 2 Game. Two settings hold it
 * -- whether the card is there at all, and which file it lives in -- because both are
 * written to the settings file under the names they have always had. */
static int cardType(int card)
{
	if (memCard[card] == MEMCARD_DISABLE) return 0;
	return memCardFile[card] == MEMCARDFILE_SHARED ? 1 : 2;
}

/* A memory card's button: "Off" when the card is not there, else its file type's choice. */
static const char *cardText(int card)
{
	int t = cardType(card);
	if (t == 0)
		return settingByKey(card ? "Memcard1" : "Memcard0")->choices[0];
	return settingByKey(card ? "Memcard1File" : "Memcard0File")->choices[t - 1];
}

const char *textCard0(void) { return cardText(0); }
const char *textCard1(void) { return cardText(1); }

/* Off -> Shared -> Game -> Off. The file choice takes effect at the next game load,
 * because the card in memory was read from the old file. */
static void cardTypeCycle(int card)
{
	int next = (cardType(card) + 1) % 3;
	memCard[card] = next ? MEMCARD_ENABLE : MEMCARD_DISABLE;
	if (next) memCardFile[card] = (next == 1) ? MEMCARDFILE_SHARED : MEMCARDFILE_PER_GAME;
}

/* Save Button Configs: the device choice. Each row writes every button file to its device, the
 * same as Configure Buttons' Save, and sets the device that Save uses from now on. */
void saveAllButtonConfigs(const char* dev, bool fade);   /* ConfigureButtonsFrame.cpp */

/* The Audio tab's Enable row: one toggle per sound source, lit when that source plays.
 * The settings file keeps the historical "Audio" / "DisableXa" / "DisableCdda" keys and
 * Config.Xa/Config.Cdda keep their inverted sense, so each toggle writes both (settingsClick). */
bool litXa(void)   { return Config.Xa != XA_DISABLE; }
bool litCdda(void) { return Config.Cdda != CDDA_DISABLE; }

/* Sync: how the sound output keeps pace with the mixer. A three-way group:
 * Off (neither), Tempo (the legacy mixer-clock pull-back, SoundTempo) or Rate (the output-
 * stage rate control, SoundRateControl). The settings file keeps two keys; this is the one
 * place that makes them exclusive. ratectl.c reads soundRateControl itself. */
static void soundSyncSelect(int which)
{
	soundTempo       = (which == 1) ? SOUND_TEMPO_ON : SOUND_TEMPO_OFF;
	soundRateControl = (which == 2) ? SOUND_RATE_CONTROL_ON : SOUND_RATE_CONTROL_OFF;
	setSpuTempo(soundTempo);
}

bool litSyncRate(void)  { return soundRateControl != 0; }
bool litSyncTempo(void) { return !soundRateControl && soundTempo; }
bool litSyncOff(void)   { return !soundRateControl && !soundTempo; }

void Func_ReturnFromSettingsFrame()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_MAIN);
}

/* Load Settings: one settings file read over the settings now, as at boot or a game load
 * (loadSettingsNow, GamecubeMain.cpp). A new CPU core or renderer is applied as the Advanced
 * pages apply it (a loaded game restarts), a new language loads its font, and the General tab
 * shows the values read. dev NULL: this game's own file. The message says how many settings the
 * file set and how many settings now differ from the ones in effect before. */
extern bool loadSettingsNow(const char *dev, int *read, int *changed);

static void loadSettingsFrom(const char *dev, const char *loaded, const char *missing)
{
	char core = dynacore, gpu = gpuPlugin, language = lang;
	char msg[128];
	int read, changed;

	if (!loadSettingsNow(dev, &read, &changed))
	{
		menu::MessageBox::getInstance().setMessage(missing);
		return;
	}
	if (lang != language)
	{
		FILE *fontFile = IplFont_getFontFile((char*)"sd");
		if (!fontFile)
			fontFile = IplFont_getFontFile((char*)"usb");
		IplFont_loadFontFile(fontFile);
		ChangeLanguage();
	}
	{
		char wantCore = dynacore, wantGpu = gpuPlugin;
		bool reset = hasLoadedISO && (wantCore != core || wantGpu != gpu);
		dynacore = core;
		gpuPlugin = gpu;
		ApplyPluginSelection(wantCore, wantGpu);
		char counts[64];
		snprintf(counts, sizeof counts, gettext("%d settings, %d changed"), read, changed);
		snprintf(msg, sizeof msg, "%s\n%s%s%s", gettext(loaded), counts,
		         reset ? "\n" : "", reset ? gettext("Game Reset") : "");
	}
	showTab(SET_TAB_GENERAL);
	menu::MessageBox::getInstance().setMessage(msg);
}

static void openFrame(int frame, int submenu)
{
	pMenuContext->setActiveFrame(frame, submenu);
}

/* A click on a button with its own action (the tables' setAct<id>, pages/SettingsPages.h). */
void settingsClick(int id)
{
	switch (id)
	{
	case SA_PLUGINS_PAGE:		openFrame(MenuContext::FRAME_OPTIONS, OptionsFrame::PAGE_PLUGINS); break;
	case SA_ACHIEVEMENTS_PAGE:	openFrame(MenuContext::FRAME_OPTIONS, OptionsFrame::PAGE_ACHIEVEMENTS); break;
	case SA_MEMORY_PAGE:		openFrame(MenuContext::FRAME_OPTIONS, OptionsFrame::PAGE_MEMORY); break;
	case SA_ADV_GFX_PAGE:		openFrame(MenuContext::FRAME_OPTIONS, OptionsFrame::PAGE_ADVGFX); break;
	case SA_ADVANCED_SOUND:		openFrame(MenuContext::FRAME_OPTIONS, OptionsFrame::PAGE_SOUND); break;
	case SA_CONFIGURE_INPUT:	openFrame(MenuContext::FRAME_CONFIGUREINPUT, ConfigureInputFrame::SUBMENU_REINIT); break;
	case SA_CONFIGURE_BUTTONS:	openFrame(MenuContext::FRAME_CONFIGUREBUTTONS, ConfigureButtonsFrame::SUBMENU_PSX_PADNONE); break;
	case SA_BIOS_HLE:			setBiosDevice(BIOSDEVICE_HLE); break;
	case SA_BIOS_SD:			tryBios(BIOSDEVICE_SD, "BIOS not found on SD"); break;
	case SA_BIOS_USB:			tryBios(BIOSDEVICE_USB, "BIOS not found on USB"); break;
	case SA_BIOS_DVD:			menu::MessageBox::getInstance().setMessage("DVD BIOS not implemented"); break;
	case SA_EXECUTE_BIOS:		Func_ExecuteBios(); break;
	case SA_SAVE_SETTINGS_SD:	saveSettingsTo(false); break;
	case SA_SAVE_SETTINGS_USB:	saveSettingsTo(true); break;
	case SA_SAVE_SETTINGS_GAME:	saveGameSettings(); break;
	case SA_LOAD_SETTINGS_SD:	loadSettingsFrom("sd", "Loaded settings from SD", "No settings file on SD"); break;
	case SA_LOAD_SETTINGS_USB:	loadSettingsFrom("usb", "Loaded settings from USB", "No settings file on USB"); break;
	case SA_LOAD_SETTINGS_GAME:	loadSettingsFrom(NULL, "Loaded this game's settings", "No settings file for this game"); break;
	case SA_LANGUAGE:			selectLanguage(); break;
	case SA_FRAME_RATE:			frameRateCycle(); break;
	case SA_FORCE_NTSC:			forceNtscToggle(); break;
	case SA_SAVE_BUTTONS_SD:	saveAllButtonConfigs("sd", false); break;
	case SA_SAVE_BUTTONS_USB:	saveAllButtonConfigs("usb", false); break;
	case SA_TOGGLE_XA:			/* was muted -> turn it on */
		Config.Xa = xaDisabled = Config.Xa == XA_DISABLE ? XA_ENABLE : XA_DISABLE;
		break;
	case SA_TOGGLE_CDDA:
		Config.Cdda = cddaDisabled = Config.Cdda == CDDA_DISABLE ? CDDA_ENABLE : CDDA_DISABLE;
		break;
	case SA_SYNC_OFF:			soundSyncSelect(0); break;
	case SA_SYNC_TEMPO:			soundSyncSelect(1); break;
	case SA_SYNC_RATE:			soundSyncSelect(2); break;
	case SA_CARD_TYPE1:			cardTypeCycle(0); break;
	case SA_CARD_TYPE2:			cardTypeCycle(1); break;
	case SA_USB_PAD_TEST:		Func_UsbPadTest(); break;
	}
}

/* Press one Settings button from a script (autoinput.txt "menuclick <name> <n>", see PadWiiSX.c).
 * Nothing else in an unattended run can reach a menu button: the menu reads the pads
 * directly, not through the controller drivers that autoinput feeds. A choice (a button with a
 * setting and a value) is pressed by its value: the one segment whose value is n. Any other
 * button is pressed n times. */
bool scriptPress(const SetSeg &g, const char *name, int n)
{
	if (!g.name || strcmp(g.name, name))	/* a readout row has no button */
		return false;
	if (g.value == SEGV_EACH)
	{
		const SettingOption *s = segSetting(g);
		if (!s || n < 0 || n >= choiceCount(s))
			return false;
		segPress(g, n);		/* a radio row's button for the value n */
		return true;
	}
	if (g.key && g.value >= 0)
	{
		if (g.value != n)
			return false;
		segPress(g, 0);
		return true;
	}
	for (int i = 0; i < n; i++)
		segPress(g, 0);
	return true;
}

extern "C" void SettingsFrame_ScriptClick(const char *name, int n)
{
	bool done = false;
	for (int t = 0; t < SET_TAB_COUNT && !done; t++)
		for (int r = 0; r < SET_TABS_DEF[t].nRows && !done; r++)
			for (int c = 0; c < setRowSegs(SET_TABS_DEF[t].rows[r]) && !done; c++)
				done = scriptPress(SET_TABS_DEF[t].rows[r].seg[c], name, n);
	for (int i = 0; i < SET_COUNT(SET_SCRIPT_ONLY) && !done; i++)
		done = scriptPress(SET_SCRIPT_ONLY[i], name, n);
	if (done)
		syncTab();
	else if (!OptionsFrame_ScriptClick(name, n))
		SysPrintf("menuclick: no button named '%s'\n", name);
}
