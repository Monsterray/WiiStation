/***************************************************************************
 *   Copyright (C) 2007 PCSX-df Team                                       *
 *   Copyright (C) 2009 Wei Mingzhi                                        *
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

#ifndef CDRISO_H
#define CDRISO_H

#ifdef __cplusplus
extern "C" {
#endif

/* Why the last image open failed, in words for the user ("" = no reason recorded): a .cue naming a
 * track file that is not next to it. Valid until the next open. */
const char *cdrIsoLoadError(void);

/* The image the last open took, for perf.log's "image:" line: "kind=pbp tracks=1 file=Game.Pbp" ("" = none). */
const char *cdrIsoImageInfo(void);

void cdrIsoInit(void);
int cdrIsoActive(void);

/* An image on the smb: share (cue/bin, ccd/img, iso): 1 if sector time (BCD msf) can be read
 * without waiting for the network; 0 = not yet, the fetch has started. See cdriso.c. */
int cdrIsoNetImage(void);
int cdrIsoNetReady(const unsigned char *time, int wanted);

extern unsigned int cdrIsoMultidiskCount;
extern unsigned int cdrIsoMultidiskSelect;

#ifdef __cplusplus
}
#endif
#endif
