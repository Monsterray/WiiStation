/* Finds the other discs of the game that is playing (for "the game asks for disc N").
 *
 * Pure C with no libogc and no file system calls: the caller gives a listing function, so the host test
 * can feed it the real folder names. Layouts it understands, under a game folder G:
 *     G/<Game> (Disc N)/<Game> (Disc N).cue      one folder per disc (the share's layout, and the library's)
 *     G/<Game> [U] [Disc N] [SLUS-xxxxx]/<same>.cue
 *     G/<Game> (Disc N).chd                       loose files, flat
 * The game folder is only looked at when the disc's own folder is named like the game; a flat file's parent is
 * never listed. Names are matched after dropping every (...) and [...] group and the extension, so a disc number, a
 * serial, a region tag and "Disc N of M" never matter. A multi-disc PBP is ONE file: the lookup returns
 * just that file, and the caller advances cdrIsoMultidiskSelect (loadISOSwap does) instead. */
#ifndef NEXT_DISC_H
#define NEXT_DISC_H

#ifdef __cplusplus
extern "C" {
#endif

#define ND_NAME 128
#define ND_PATH 384
#define ND_MAX  16

/* A folder's listing, streamed: calls visit(ctx, name, isdir) once for each entry (name is only valid during the
 * call), returns how many, or < 0 if the folder cannot be read. dir has no trailing slash. Streaming means no
 * buffer to outgrow: a folder of a thousand games is read whole. */
typedef void (*nd_visit_fn)(void *ctx, const char *name, int isdir);
typedef int (*nd_list_fn)(void *ud, const char *dir, nd_visit_fn visit, void *ctx);

typedef struct {
	char path[ND_PATH];   /* the image file to load */
	int  disc;            /* disc number from the name, 0 if it has none */
	int  total;           /* "of M" from the name, 0 if it has none */
	int  current;         /* 1 for the image that is playing */
} nd_disc;

/* Lowercase key of a file or folder name: extension and bracket groups dropped, spaces collapsed.
 * *disc / *total (may be NULL) get the disc number and "of M" if a group holds one. */
void nd_key(const char *name, char *out, int outlen, int *disc, int *total);

/* The game's name to show in titles, from a file or folder name: the extension and every (...) and [...] group
 * dropped, spaces collapsed, case kept, and " (Disc N)" added when the name holds a disc number:
 * "Final Fantasy IX [U] [Disc 1] [SLUS-01251].cue" -> "Final Fantasy IX (Disc 1)",
 * "Spyro the Dragon [NTSC-U] [SCUS-94228].cue" -> "Spyro the Dragon". A name that is all tags stays as it is. */
void nd_title(const char *name, char *out, int outlen);

/* The release a disc image's name stands for: the name up to its "(Disc N)" or "[Disc N]", lowercase, without a
 * serial: "Final Fantasy VII (Europe) (Disc 2).cue" -> "final fantasy vii (europe)". Two discs with one key (nd_key)
 * but another release are not one game's: the USA's disc 1 and Europe's disc 2. What follows the number is the
 * disc's own ("(Disc 1) (Arcade Mode)"). Returns the disc number; 0, and "", when no bracket group has one
 * ("Magazine Demo Disc 5.cue" does not say that it is one game's fifth disc) or no title is before it
 * ("[SLUS-00892] (Disc 1).cue" could be any game's). */
int nd_release(const char *name, char *out, int outlen);

/* 1 if the extension is one the loader opens. */
int nd_is_image(const char *name);

/* The discs of the game whose image is cur_path, ordered by disc number (ties by name), the current one
 * marked. When two images have one disc number, the current disc's release (nd_release) wins, then the better
 * extension. Returns the count (>= 1: the current image is always in the list), 0 if cur_path is not a
 * path with a file name. */
int nd_find(const char *cur_path, nd_list_fn list, void *ud, nd_disc *out, int max);

#ifdef __cplusplus
}
#endif
#endif
