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
#include "../card_set.h"

#ifndef NULL   /* the host test's C library has one */
#define NULL 0
#endif

fileBrowser_file* isoFile_topLevel;
fileBrowser_file* biosFile_dir;

int (*isoFile_init)(fileBrowser_file*) = NULL;
int (*isoFile_open)(fileBrowser_file*) = NULL;
int (*isoFile_readDir)(fileBrowser_file*, fileBrowser_file**) = NULL;
int (*isoFile_readFile)(fileBrowser_file*, void*, unsigned int) = NULL;
int (*isoFile_seekFile)(fileBrowser_file*, unsigned int, unsigned int) = NULL;
int (*isoFile_deinit)(fileBrowser_file*) = NULL;

/* In the order of NATIVESAVEDEVICE_* */
static const save_device save_devices[] = {
	{ NATIVESAVEDEVICE_SD, &saveDir_libfat_Default, fileBrowser_libfat_init, fileBrowser_libfat_deinit, NULL, NULL },
	{ NATIVESAVEDEVICE_USB, &saveDir_libfat_USB, fileBrowser_libfat_init, fileBrowser_libfat_deinit, NULL, NULL },
	{ NATIVESAVEDEVICE_CARDA, &saveDir_CARD_SlotA, fileBrowser_CARD_init, fileBrowser_CARD_deinit,
	  fileBrowser_CARD_readFile, fileBrowser_CARD_writeFile },
	{ NATIVESAVEDEVICE_CARDB, &saveDir_CARD_SlotB, fileBrowser_CARD_init, fileBrowser_CARD_deinit,
	  fileBrowser_CARD_readFile, fileBrowser_CARD_writeFile },
};

extern int LoadMcd(int mcd, const save_device *dev, const card_set *set);   /* sio.c */
extern int SaveMcd(int mcd);
extern const save_device *McdDevice(int mcd);
extern char mcd1Written, mcd2Written;
extern int mcd_joined;

int mcd_load_all(void)
{
	/* a value that is no device: SD */
	const save_device *dev = &save_devices[nativeSaveDevice >= NATIVESAVEDEVICE_SD && nativeSaveDevice <= NATIVESAVEDEVICE_CARDB
	                                       ? nativeSaveDevice : NATIVESAVEDEVICE_SD];
	card_set set = { 0 };
	int card1, card2;
	if (memCardFile[0] == MEMCARDFILE_PER_GAME || memCardFile[1] == MEMCARDFILE_PER_GAME)
		card_set_current(&set);
	mcd_joined = 0;
	dev->init(dev->dir);
	card1 = LoadMcd(1, dev, &set);
	card2 = LoadMcd(2, dev, &set);
	dev->deinit(dev->dir);
	if (card1 == MCD_FILE_UNREADABLE)
		return card2 == MCD_FILE_UNREADABLE ? MCD_MSG_BOTH_UNREADABLE : MCD_MSG_1_UNREADABLE;
	if (card2 == MCD_FILE_UNREADABLE)
		return MCD_MSG_2_UNREADABLE;
	return card1 == MCD_FILE_READ || card2 == MCD_FILE_READ ? MCD_MSG_LOADED : MCD_MSG_NOT_FOUND;
}

int mcd_save_all(void)
{
	const save_device *dev = McdDevice(1);   /* card 2's too: mcd_load_all loads both from one device */
	int saved1, saved2;
	if (!dev)
		return !mcd1Written && !mcd2Written;   /* no card was loaded: there is no file to save to */
	dev->init(dev->dir);
	saved1 = SaveMcd(1);
	saved2 = SaveMcd(2);
	dev->deinit(dev->dir);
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

const char *mcd_message(int msg)
{
	const save_device *dev = McdDevice(1);
	if (!dev || msg < 0 || msg >= MCD_MSG_COUNT)
		return NULL;
	if (msg >= MCD_MSG_DEVICE_COUNT)
		return mcd_unreadable_text[msg - MCD_MSG_DEVICE_COUNT];
	return mcd_text[dev->id][msg];
}

/* A notice in the game shows one line of about 35 characters, and cuts off the rest */
const char *mcd_join_message(void)
{
	const int files = mcd_joined & MCD_JOINED_FILES;
	if (mcd_joined & MCD_JOINED_APART)
		return files ? "Cards joined, except for this disc" : "This disc keeps its own memory card";
	if (mcd_joined & MCD_JOINED_OTHER_APART)
		return files ? "Cards joined, except for one disc" : "Another disc keeps its own card";
	return files ? "Memory cards of the discs joined" : NULL;
}

int (*biosFile_init)(fileBrowser_file*) = NULL;
int (*biosFile_open)(fileBrowser_file*) = NULL;
int (*biosFile_readFile)(fileBrowser_file*, void*, unsigned int) = NULL;
int (*biosFile_deinit)(fileBrowser_file*) = NULL;
