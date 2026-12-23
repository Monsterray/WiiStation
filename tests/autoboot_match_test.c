/* Host test of the autoboot file lookup (src/wii/fileBrowser/autoboot_match.c).
 *   autoboot_match_test        exit status = failed checks */
#include "../src/wii/fileBrowser/autoboot_match.h"

#include <stdio.h>
#include <string.h>

static int checks, failed;

#define MAX_ENTRIES 8
/* A listing: paths as the browser holds them, up to a NULL; one that ends in '/' is a folder. */
typedef const char *listing[MAX_ENTRIES];

static const char *entry(void *ud, int i)
{
	const char *path = (*(listing *)ud)[i];
	return path[strlen(path) - 1] == '/' ? NULL : path;
}

/* wanted finds the entry `want` (NULL: nothing) */
static void finds(listing *l, const char *wanted, const char *want)
{
	int n = 0, i;
	const char *got;
	while (n < MAX_ENTRIES && (*l)[n])
		n++;
	i = autoboot_match(wanted, n, entry, l);
	got = i < 0 ? NULL : i < n ? (*l)[i] : "(index out of range)";
	checks++;
	if (got != want && (!got || !want || strcmp(got, want))) {
		failed++;
		printf("FAIL: \"%s\" found %s, not %s\n", wanted, got ? got : "nothing", want ? want : "nothing");
	}
}

int main(void)
{
	/* a longer name sorts first */
	listing frogs = { "sd:/isos/A Frogger.cue", "sd:/isos/Frogger.cue", "sd:/isos/Frogger 2.cue" };
	listing renamed = { "sd:/isos/Super Frogger.cue" };
	/* the folder is named like the game */
	listing folder = { "sd:/isos/Frogger.cue/Read me.iso", "sd:/isos/Frogger.cue/Frogger.cue" };
	listing subfolder = { "sd:/isos/Frogger.cue/", "sd:/isos/Frogger/" };
	listing sheets = { "sd:/isos/A Game.mds", "sd:/isos/Game.cue", "sd:/isos/Game.mds", "sd:/isos/Game.toc" };
	listing data = { "sd:/isos/Game.bin", "sd:/isos/Game.cue" };
	listing tracks = { "sd:/isos/Game 2.cue", "sd:/isos/Game.cue", "sd:/isos/Game.toc" };
	listing empty = { NULL };

	finds(&frogs, "Frogger.cue", "sd:/isos/Frogger.cue");
	finds(&frogs, "FROGGER.CUE", "sd:/isos/Frogger.cue");
	finds(&frogs, "usb:/other/Frogger 2.cue", "sd:/isos/Frogger 2.cue");
	finds(&folder, "Frogger.cue", "sd:/isos/Frogger.cue/Frogger.cue");

	/* a complete name that is not there starts no other game */
	finds(&renamed, "Frogger.cue", NULL);
	finds(&renamed, "Frogger.bin", NULL);
	finds(&subfolder, "Frogger.cue", NULL);
	finds(&subfolder, "Frogger", NULL);
	finds(&empty, "Frogger.cue", NULL);
	finds(&frogs, "", NULL);
	finds(&frogs, "sd:/isos/", NULL);

	/* a data file hidden behind its sheet; a listed one is taken itself */
	finds(&sheets, "Game.mdf", "sd:/isos/Game.mds");
	finds(&sheets, "game.BIN", "sd:/isos/Game.cue");
	finds(&sheets, "Game.img", "sd:/isos/Game.cue");
	finds(&sheets, "Game.iso", NULL);
	finds(&data, "Game.bin", "sd:/isos/Game.bin");

	/* a track of a multi-track rip: its .cue, no other game's */
	finds(&tracks, "Game (Track 1).bin", "sd:/isos/Game.cue");
	finds(&tracks, "GAME (track 12).BIN", "sd:/isos/Game.cue");
	finds(&tracks, "Game 3 (Track 1).bin", NULL);
	finds(&tracks, "Game (Track 1).iso", NULL);
	finds(&data, "Game (Track 1).bin", "sd:/isos/Game.cue");

	/* part of a name, with no disc-image extension */
	finds(&frogs, "frogger 2", "sd:/isos/Frogger 2.cue");
	finds(&renamed, "Frogger", "sd:/isos/Super Frogger.cue");
	finds(&folder, "isos", NULL);

	printf("autoboot_match: %d checks, %d failed\n", checks, failed);
	return failed;
}
