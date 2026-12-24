/***************************************************************************
 *   Copyright (C) 2007 Ryan Schultz, PCSX-df Team, PCSX team              *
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


#ifndef _SIO_H_
#define _SIO_H_

#ifdef __cplusplus
extern "C" {
#endif

#include "psxcommon.h"
#include "r3000a.h"
#include "psxmem.h"
#include "plugins.h"
#include "psemu_plugin_defs.h"
#include "../wii/fileBrowser/fileBrowser.h"

#include "../wii/card_set.h"
#include "mcd_writer.h"   /* MCD_SIZE */

// Status Flags
#define TX_RDY		0x0001
#define RX_RDY		0x0002
#define TX_EMPTY	0x0004
#define PARITY_ERR	0x0008
#define RX_OVERRUN	0x0010
#define FRAMING_ERR	0x0020
#define SYNC_DETECT	0x0040
#define DSR			0x0080
#define CTS			0x0100
#define IRQ			0x0200

// Control Flags
#define TX_PERM		0x0001
#define DTR			0x0002
#define RX_PERM		0x0004
#define BREAK		0x0008
#define RESET_ERR	0x0010
#define RTS			0x0020
#define SIO_RESET	0x0040

extern unsigned short StatReg;
extern unsigned short ModeReg;
extern unsigned short CtrlReg;
extern unsigned short BaudReg;
extern char McdDisable[2];

#ifdef HW_RVL
#include "../wii/MEM2.h"
extern char *Mcd1Data;
extern char *Mcd2Data;
#else
extern char Mcd1Data[MCD_SIZE], Mcd2Data[MCD_SIZE];
#endif

extern unsigned char sioRead8();
extern void sioWrite8(unsigned char value);
extern void sioWriteCtrl16(unsigned short value);
extern void sioInterrupt();
extern int sioFreeze(gzFile f, int Mode);
extern void sioReset(void);

/* Puts the card file of slot mcd (1 or 2) into the slot. The result is mcd_file_read's (mcd_writer.h):
 * MCD_FILE_READ; MCD_FILE_NONE: a new blank card, and its file made (set: the game's discs, card_set.h); MCD_FILE_UNREADABLE: the slot is empty
 * until a later LoadMcd works, as below. */
extern int LoadMcd(int mcd, const save_device *dev, const card_set *set);

/* The discs' old card files, since mcd_load_all began (it clears this): MCD_JOINED_FILES, some were put into the
 * game's card, and each is kept as <its name>-old1.mcd; MCD_JOINED_APART, the disc in the drive goes on with its own
 * card, because the two could not be one (mcd_join.h) or the device failed. */
extern int mcd_joined;

/* The device slot mcd's file is on; NULL while the slot has no file: nothing was loaded into it yet. The slot keeps
 * its file, device and name, until the next LoadMcd: SaveMcd, SaveMcdByNum and FormatMcd write there and nowhere
 * else, whatever the settings (Save Memcards To, Memcard Type) and the disc's serial have become meanwhile. */
extern const save_device *McdDevice(int mcd);

/* The cards (bit 0 card 1, bit 1 card 2) whose files are there, or may be, but could not be read. Such a card is
 * out of its slot: the game is told there is no card, so it cannot save into a blank one, and SaveMcd and
 * SaveMcdByNum write nothing: whatever is in the file stays as it is. */
extern int mcd_unreadable;

/* Is there a card in the slot, for the game: the setting is on, no game hack took it out, its file was
 * read (or made) */
extern int McdInserted(int mcd);

extern int SaveMcdByNum(int mcd);   /* SD/USB: handed to the card writer (mcd_writer.h), so 1 is not "written" yet */

extern int SaveMcd(int mcd);        /* 1: written. A GameCube card must be mounted (its device's init) */
extern void FormatMcd(int mcd);     /* the BIOS's format(): a blank card in the slot, and in its file */
extern void ConvertMcd(char *mcd, char *data);

typedef struct {
	char Title[48 + 1]; // Title in ASCII
	char sTitle[48 * 2 + 1]; // Title in Shift-JIS
	char ID[12 + 1];
	char Name[16 + 1];
	int IconCount;
	short Icon[16*16*3];
	unsigned char Flags;
} McdBlock;

extern void GetMcdBlockInfo(int mcd, int block, McdBlock *info);

#ifdef __cplusplus
}
#endif
#endif
