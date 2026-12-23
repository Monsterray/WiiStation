/**
 * WiiSX - fileBrowser.c
 * Copyright (C) 2007, 2008, 2009 Mike Slegeir
 * Copyright (C) 2007, 2008, 2009 emu_kidid
 * 
 * Actual declarations of all the fileBrowser function pointers, etc
 *
 * Wii64 homepage: http://www.emulatemii.com
 * email address: tehpola@gmail.com
 *                emukidid@gmail.com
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

#include "fileBrowser.h"
#include "fileBrowser-libfat.h"
#include "fileBrowser-CARD.h"
#include "../wiiSXconfig.h"
#include "../../core/mcd_writer.h"   /* MCD_FILE_* */

#ifndef NULL   /* the host test's C library has one */
#define NULL 0
#endif

fileBrowser_file* isoFile_topLevel;
fileBrowser_file* saveFile_dir;
fileBrowser_file* biosFile_dir;

int (*isoFile_init)(fileBrowser_file*) = NULL;
int (*isoFile_open)(fileBrowser_file*) = NULL;
int (*isoFile_readDir)(fileBrowser_file*, fileBrowser_file**) = NULL;
int (*isoFile_readFile)(fileBrowser_file*, void*, unsigned int) = NULL;
int (*isoFile_seekFile)(fileBrowser_file*, unsigned int, unsigned int) = NULL;
int (*isoFile_deinit)(fileBrowser_file*) = NULL;

int (*saveFile_init)(fileBrowser_file*) = NULL;
//int (*saveFile_exists)(fileBrowser_file*) = NULL;
int (*saveFile_readFile)(fileBrowser_file*, void*, unsigned int) = NULL;
int (*saveFile_writeFile)(fileBrowser_file*, void*, unsigned int) = NULL;
int (*saveFile_deinit)(fileBrowser_file*) = NULL;

/* Point the saveFile_* calls at the device the player chose. Memory cards and button
 * configurations both go through these, and four places used to repeat the same switch
 * before every save and every load. Call this once before saveFile_init(). */
void setSaveDevice(void)
{
	switch (nativeSaveDevice)
	{
	case NATIVESAVEDEVICE_CARDA:
	case NATIVESAVEDEVICE_CARDB:
		saveFile_dir       = (nativeSaveDevice == NATIVESAVEDEVICE_CARDA)
		                   ? &saveDir_CARD_SlotA : &saveDir_CARD_SlotB;
		saveFile_readFile  = fileBrowser_CARD_readFile;
		saveFile_writeFile = fileBrowser_CARD_writeFile;
		saveFile_init      = fileBrowser_CARD_init;
		saveFile_deinit    = fileBrowser_CARD_deinit;
		break;
	case NATIVESAVEDEVICE_SD:
	case NATIVESAVEDEVICE_USB:
	default:
		saveFile_dir       = (nativeSaveDevice == NATIVESAVEDEVICE_USB)
		                   ? &saveDir_libfat_USB : &saveDir_libfat_Default;
		saveFile_readFile  = fileBrowser_libfat_readFile;
		saveFile_writeFile = fileBrowser_libfat_writeFile;
		saveFile_init      = fileBrowser_libfat_init;
		saveFile_deinit    = fileBrowser_libfat_deinit;
		break;
	}
}

extern int LoadMcd(int mcd, fileBrowser_file *savepath);   /* sio.c */
extern int SaveMcd(int mcd, fileBrowser_file *savepath);
extern char mcd1Written, mcd2Written;

int mcd_load_all(void)
{
	int card1, card2;
	setSaveDevice();
	saveFile_init(saveFile_dir);
	card1 = LoadMcd(1, saveFile_dir);
	card2 = LoadMcd(2, saveFile_dir);
	saveFile_deinit(saveFile_dir);
	if (card1 == MCD_FILE_UNREADABLE)
		return card2 == MCD_FILE_UNREADABLE ? MCD_MSG_BOTH_UNREADABLE : MCD_MSG_1_UNREADABLE;
	if (card2 == MCD_FILE_UNREADABLE)
		return MCD_MSG_2_UNREADABLE;
	return card1 == MCD_FILE_READ || card2 == MCD_FILE_READ ? MCD_MSG_LOADED : MCD_MSG_NOT_FOUND;
}

int mcd_save_all(void)
{
	int saved1, saved2;
	setSaveDevice();
	saveFile_init(saveFile_dir);
	saved1 = SaveMcd(1, saveFile_dir);
	saved2 = SaveMcd(2, saveFile_dir);
	saveFile_deinit(saveFile_dir);
	/* Each card on its own: card 2 saved does not make up for card 1's save that failed */
	if (saved1) mcd1Written = 0;
	if (saved2) mcd2Written = 0;
	return !mcd1Written && !mcd2Written;
}

/* One row per save device. MCD_ROW joins each message from a prefix and the device name at
 * compile time; the result is the whole sentence the .lang files translate (msgid "Loaded save
 * from SD card"), so a grep for a full msgid does not find this table: grep for the prefix. */
#define MCD_ROW(dev) { "Loaded save from " dev, "No saves found on " dev, "Saved game to " dev, \
                       "Automatically saved to " dev, "Found & loaded save from " dev "\n" }
static const char *const mcd_text[][MCD_MSG_DEVICE_COUNT] = {
	MCD_ROW("SD card"),             /* NATIVESAVEDEVICE_SD */
	MCD_ROW("USB device"),          /* NATIVESAVEDEVICE_USB */
	MCD_ROW("memcard in slot A"),   /* NATIVESAVEDEVICE_CARDA */
	MCD_ROW("memcard in slot B"),   /* NATIVESAVEDEVICE_CARDB */
};

static const char *const mcd_unreadable_text[] = {   /* from MCD_MSG_1_UNREADABLE on */
	"Memory card 1 could not be read. Saves to it are off.",
	"Memory card 2 could not be read. Saves to it are off.",
	"The memory cards could not be read. Saves to them are off.",
};

const char *mcd_message(int msg, int dev)
{
	if (dev < NATIVESAVEDEVICE_SD || dev > NATIVESAVEDEVICE_CARDB || msg < 0 || msg >= MCD_MSG_COUNT)
		return NULL;
	if (msg >= MCD_MSG_DEVICE_COUNT)
		return mcd_unreadable_text[msg - MCD_MSG_DEVICE_COUNT];
	return mcd_text[dev - NATIVESAVEDEVICE_SD][msg];
}

int (*biosFile_init)(fileBrowser_file*) = NULL;
int (*biosFile_open)(fileBrowser_file*) = NULL;
int (*biosFile_readFile)(fileBrowser_file*, void*, unsigned int) = NULL;
int (*biosFile_deinit)(fileBrowser_file*) = NULL;
