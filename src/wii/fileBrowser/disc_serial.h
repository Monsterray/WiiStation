/* disc_serial.h -- a game file's PlayStation serial ("SCUS94423", the CdromId form the cover pack is
 * keyed by), for the explorer's cover. Three entry points:
 *   ds_game_serial: THE function to call: the disc beats the file name (see below).
 *   ds_name_serial: from the names ("Game [SCUS-94423].cue", or its folder's name); no read.
 *   ds_read_serial: from the disc itself: SYSTEM.CNF's BOOT line, read through the one image reader
 *     that fits the file (cue/bin/iso/img with the sector layout found by looking, ccd, mds, toc,
 *     m3u -> its first line, PBP: the first disc's SYSTEM.CNF (PARAM.SFO's DISC_ID only when the image cannot be
 *     read at all), CBN/CBIN (CISO; compressed blocks and CHD on the Wii only)).
 *     It opens its own handle and keeps nothing: the game being played is not touched.
 * Plain C: the host test (tests/disc_serial_test.c) runs the same code as the Wii. */
#ifndef DISC_SERIAL_H
#define DISC_SERIAL_H

#ifdef __cplusplus
extern "C" {
#endif

#define DS_SERIAL_MAX 12

/* 1 and *out = the serial, or 0 when no name carries one */
int ds_name_serial(const char *path, char out[DS_SERIAL_MAX]);

/* 1 and *out = the serial read from the disc, or 0 (no such file, a format not read here, no
 * SYSTEM.CNF, a PS-X EXE disc) */
int ds_read_serial(const char *path, char out[DS_SERIAL_MAX]);

/* The same for disc number disc (0 is the first) of a multi-disc PBP; for any other file, and with disc -1,
 * ds_read_serial's. */
int ds_read_serial_disc(const char *path, int disc, char out[DS_SERIAL_MAX]);

/* THE decision, for everything that wants a game's serial before it is loaded (the explorer's cover): the disc
 * wins over its file name, because names lie ("Crash Bandicoot 3 [SLUS-94244].cue" is SCUS94244 on the disc).
 * Order:
 * It is the same rule as the emulator's cd_game_id (cd_boot.h): disc standard serial > serial in the name > none.
 *   1. known: the serial the emulator stored when it last loaded this file (the Recent list: the emulator's
 *      CdromId), taken as it is, no read, but only when it has the standard shape (cd_serial_is_standard):
 *      an old homebrew-shaped id (PADTESTEX, Homebrew) is looked up again. DS_SRC_KNOWN.
 *   2. the disc itself (ds_read_serial's readers): its standard serial, DS_SRC_DISC.
 *   3. the file's or folder's name (ds_name_serial), only when the disc gives no standard serial: it cannot be
 *      read (no such file, a format not read here, a sidecar missing, a failed read, the share down) or it reads
 *      fine but boots something else (a homebrew PS-X EXE disc): DS_SRC_NAME. Homebrew whose name has no
 *      serial stays DS_SRC_NONE.
 * allow_read 0 stops before the read and returns DS_SRC_PENDING (ask again later): the explorer reads only once
 * the focus has rested, so scrolling never touches the card or the network.
 * *out holds the serial for KNOWN, DISC and NAME, "" otherwise. A NULL or empty known is no known serial. */
enum { DS_SRC_PENDING = -1, DS_SRC_NONE = 0, DS_SRC_KNOWN = 1, DS_SRC_DISC = 2, DS_SRC_NAME = 3 };
int ds_game_serial(const char *path, const char *known, int allow_read, char out[DS_SERIAL_MAX]);

/* The image-independent part: a reader of one raw sector frame (the 2048 data bytes sit at some
 * offset in it) and the walk from the volume descriptor to the BOOT line. rd returns the bytes it
 * put in frame (at most DS_FRAME), 0 or less for a failed read. Returns 1 and the serial, 0 for a
 * volume without a standard serial, -1 when lba 16 is no ISO 9660 volume descriptor or a read failed. */
#define DS_FRAME 2448
typedef int (*ds_frame_fn)(void *ctx, unsigned long lba, unsigned char *frame);
int ds_serial_from_frames(ds_frame_fn rd, void *ctx, char out[DS_SERIAL_MAX]);

#ifdef __cplusplus
}
#endif
#endif
