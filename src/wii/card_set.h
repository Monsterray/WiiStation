/* card_set.h - which memory card file a game with several discs uses (Memcard Type = Game).
 *
 * The card belongs to the game: its file has the serial of disc 1, whichever disc is in the drive. The discs come
 * from the list the disc change prompt uses (disc_change.h). Two games must never share a card, so a disc counts only
 * when both of these hold; what does not is left out, and without a sure disc 1 the disc in the drive keeps its own
 * serial:
 *   - the names say one release: "Title (USA) (Disc N)", the same up to the disc number (nd_release), or the discs
 *     are inside one PBP;
 *   - the serials, read from the discs, can be one game's: the same region, and for Europe the same last four digits
 *     (SCES-00867, 10867, 20867). In a list of 562 sets every real one has the first, 197 of 198 the second. */
#ifndef CARD_SET_H
#define CARD_SET_H

#ifdef __cplusplus
extern "C" {
#endif

#define CARD_SET_DISCS 8        /* DC_MAX_DISCS */
#define CARD_SET_SERIAL 12      /* DS_SERIAL_MAX */

typedef struct {
	int n;                                          /* 0: no sure disc 1, the disc's own serial (CdromId) names the card */
	int several;                                    /* the disc in the drive is one of several, also when n is 0 */
	char serial[CARD_SET_DISCS][CARD_SET_SERIAL];   /* [0]: disc 1's, the card's; then the other discs' */
} card_set;

typedef struct {
	const char *path;
	int pbpDisc;        /* the disc inside the PBP at path, -1 for an image of its own */
	int current;        /* the disc in the drive */
} card_set_disc;

/* The set of discs[0..n-1]; id is the serial of the disc in the drive (CdromId). It reads the other discs' serials,
 * so ask card_set_possible first. NULL, or why disc 1's card is not used, for the log. */
const char *card_set_find(card_set *set, const card_set_disc *discs, int n, const char *id);

/* From the name alone: could this image be one disc of several? A game on one disc ends here, at no cost. */
int card_set_possible(const char *path);

/* Can the two serials be discs of one game? */
int card_set_serials_fit(const char *a, const char *b);

/* The set of the game that is loaded now (disc_change.cpp). */
void card_set_current(card_set *set);

#ifdef __cplusplus
}
#endif
#endif
