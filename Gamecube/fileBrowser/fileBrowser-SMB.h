/**
 * WiiSX - fileBrowser-SMB.h
 * Copyright (C) 2010 emu_kidid
 * 
 * fileBrowser module for Samba based shares
 *
 * WiiSX homepage: http://www.emulatemii.com
 * email address:  emukidid@gmail.com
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


#ifndef FILE_BROWSER_SMB_H
#define FILE_BROWSER_SMB_H

#include "fileBrowser.h"
#include "../perf_prof.h"   /* PERF_PROF_NETWAIT */

// error codes
#define SMB_NETINITERR -110
#define SMB_SMBCFGERR  -111
#define SMB_SMBERR -112
#define SMB_SMBRETRY   -113   /* the share is not ready yet, or has gone away */
#define SMB_CANCELLED  -114   /* the player gave up waiting for it */

extern fileBrowser_file topLevel_SMB;

int fileBrowser_SMB_readDir(fileBrowser_file*, fileBrowser_file**);
int fileBrowser_SMB_open(fileBrowser_file* file);
int fileBrowser_SMB_readFile(fileBrowser_file*, void*, unsigned int);
int fileBrowser_SMB_seekFile(fileBrowser_file*, unsigned int, unsigned int);
int fileBrowser_SMB_init(fileBrowser_file* file);
int fileBrowser_SMB_deinit(fileBrowser_file* file);

void init_network_thread(void);
/* The one wait for the share, for any caller handed an smb: path (a load, an autoboot, a script's page) while the
 * network thread is still bringing it up after start-up. 0 at once when the path is not on the share or it is
 * mounted; else blocks, with the loading box up, until it is: 0, or why not (SMB_SMBCFGERR nothing configured,
 * SMB_NETINITERR no network address, SMB_SMBERR the share did not answer in 30 s: smb2dev_error(), SMB_CANCELLED
 * the player pressed B). */
#ifdef HW_RVL
int fileBrowser_waitForShare(const char *path);
#else
static inline int fileBrowser_waitForShare(const char *path) { (void)path; return 0; }
#endif
#if PERF_PROF_NETWAIT
void net_wait_measure(void);   /* what the old wait cost, and what the new one costs */
#endif
void smb_shutdown(void);       /* Wii only: log off and close the share's socket before the program leaves */
void pause_netinit_thread(void);
void resume_netinit_thread(void);

#endif

