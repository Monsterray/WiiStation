/**
 * WiiSX - fileBrowser.h
 * Copyright (C) 2007, 2008, 2009 Mike Slegeir
 * Copyright (C) 2007, 2008, 2009 emu_kidid
 *
 * Standard protoypes for accessing files from anywhere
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

#ifndef FILE_BROWSER_H
#define FILE_BROWSER_H

#include <stdint.h>

#define FILE_BROWSER_MAX_PATH_LEN 256

#define FILE_BROWSER_ATTR_DIR     0x10

#define FILE_BROWSER_ERROR         -1
#define FILE_BROWSER_ERROR_NO_FILE -2

#define FILE_BROWSER_SEEK_SET 1
#define FILE_BROWSER_SEEK_CUR 2
#define FILE_BROWSER_SEEK_END 3

#define FILE_BROWSER_ISO_FILE_PTR  0
#define FILE_BROWSER_CDDA_FILE_PTR 1
#define FILE_BROWSER_SUB_FILE_PTR  2

typedef struct {
	char         name[FILE_BROWSER_MAX_PATH_LEN];
	uint64_t discoffset; // Only necessary for DVD
	unsigned int offset; // Keep track of our offset in the file
	unsigned int size;
	unsigned int attr;
} fileBrowser_file;

// When you invoke a fileBrowser for ISOs, it should be invoked with this
extern fileBrowser_file* isoFile_topLevel;

/* A device memory card files are kept on. The two file functions are NULL for SD and USB: the card writer
 * (src/core/mcd_writer.h) reads and writes those by their path. (A half-finished write is <name>.tmp while it
 * happens: ws_atomic_open, src/wii/ws_file.h.) */
typedef struct {
	int id;                  /* NATIVESAVEDEVICE_* */
	fileBrowser_file *dir;   /* the folder of the card files */
	int (*init)(fileBrowser_file*);
	int (*deinit)(fileBrowser_file*);
	int (*readFile)(fileBrowser_file*, void*, unsigned int);
	int (*writeFile)(fileBrowser_file*, void*, unsigned int);
} save_device;

/* mcd_load_all puts both cards of the game into their slots, from the device and the files the settings name now
 * (nativeSaveDevice, memCardFile; a card per game is one for all its discs: card_set.h). It returns the message for what happened: a card that could not be read (sio.h
 * mcd_unreadable) before MCD_MSG_LOADED (one was read) before MCD_MSG_NOT_FOUND (both new).
 * mcd_save_all writes both back to the files they were loaded from, whatever the settings say meanwhile. It returns 1
 * when every card written since the last save was saved, and then clears mcd1/2Written. */
int mcd_load_all(void);
int mcd_save_all(void);

/* The card messages, one per outcome, each naming the device the cards in the slots were loaded from (and are saved
 * to), or the card for the ..._UNREADABLE ones; NULL for no message: a bad msg, or no card was loaded yet. */
enum { MCD_MSG_LOADED, MCD_MSG_NOT_FOUND, MCD_MSG_SAVED, MCD_MSG_AUTOSAVED, MCD_MSG_FOUND, MCD_MSG_DEVICE_COUNT,
       MCD_MSG_1_UNREADABLE = MCD_MSG_DEVICE_COUNT, MCD_MSG_2_UNREADABLE, MCD_MSG_BOTH_UNREADABLE, MCD_MSG_COUNT };
const char *mcd_message(int msg);

/* What the last mcd_load_all did with the cards of a game's discs (sio.h mcd_joined): old card files became part of the
 * game's one card; the disc in the drive uses a card of its own (it cannot be joined, there is no disc 1, or it is a
 * new one on a GameCube card); another disc of the set has one that cannot be joined. */
enum { MCD_JOINED_FILES = 1, MCD_JOINED_APART = 2, MCD_JOINED_OTHER_APART = 4 };

/* The same, one line for the player, or NULL. */
const char *mcd_join_message(void);

// Set this to directory for the bios file(s)
extern fileBrowser_file* biosFile_dir;

// This is the currently loaded CD image
extern fileBrowser_file isoFile;
// This is the currently selected bios file
extern fileBrowser_file* biosFile;

// -- isoFile function pointers --
/* Must be called before any using other functions */
extern int (*isoFile_init)(fileBrowser_file*);

/* open checks if a file exists and fills out the fileBrowser_file* */
extern int (*isoFile_open)(fileBrowser_file*);

/* readDir functions should return the number of directory entries
     or an error of the given file pointer and fill out the file array */
extern int (*isoFile_readDir)(fileBrowser_file*, fileBrowser_file**);

/* readFile returns the status of the read and reads if it can
     arguments: file*, buffer, length */
extern int (*isoFile_readFile)(fileBrowser_file*, void*, unsigned int);

/* seekFile returns the status of the seek and seeks if it can
     arguments: file*, offset, seek type */
extern int (*isoFile_seekFile)(fileBrowser_file*, unsigned int, unsigned int);

/* Should be called after done using other functions */
extern int (*isoFile_deinit)(fileBrowser_file*);

// -- biosFile function pointers --
extern int (*biosFile_init)(fileBrowser_file*);

extern int (*biosFile_open)(fileBrowser_file*);

extern int (*biosFile_readFile)(fileBrowser_file*, void*, unsigned int);

extern int (*biosFile_deinit)(fileBrowser_file*);

#endif

