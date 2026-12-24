/* card_set.c - see card_set.h. */
#include "card_set.h"
#include "fileBrowser/disc_serial.h"
#include "fileBrowser/next_disc.h"

#include <stdio.h>
#include <string.h>

typedef char serial_fits[CARD_SET_SERIAL >= DS_SERIAL_MAX ? 1 : -1];

static int release_of(const char *path, char release[ND_NAME])
{
	const char *slash = strrchr(path, '/');
	return nd_release(slash ? slash + 1 : path, release, ND_NAME);
}

int card_set_possible(const char *path)
{
	char release[ND_NAME];
	return release_of(path, release) != 0;
}

int card_set_serials_fit(const char *a, const char *b)
{
	if (strlen(a) != 9 || strlen(b) != 9 || a[2] != b[2])   /* SCUS, SLUS; SCES, SLES; SLPS, SCPS, SLPM */
		return 0;
	return a[2] != 'E' || !strcmp(a + 5, b + 5);
}

const char *card_set_find(card_set *set, const card_set_disc *discs, int n, const char *id)
{
	char mine[ND_NAME] = "", release[ND_NAME], serial[DS_SERIAL_MAX];
	int number[CARD_SET_DISCS], first = -1, count = 0, i, j;

	memset(set, 0, sizeof *set);
	if (n > CARD_SET_DISCS)
		n = CARD_SET_DISCS;
	for (i = 0; i < n; i++)
		if (discs[i].current)
			release_of(discs[i].path, mine);
	for (i = 0; i < n; i++) {
		number[i] = discs[i].pbpDisc >= 0 ? discs[i].pbpDisc + 1 : release_of(discs[i].path, release);
		if (discs[i].pbpDisc < 0 && strcmp(release, mine))
			number[i] = 0;
		if (number[i] == 1 && first < 0)
			first = i;
		count += number[i] > 0;
		set->several |= count > 1 || (discs[i].current && number[i] > 1);
	}
	if (first < 0)
		return "no disc 1 of the same release";
	if (discs[first].current)
		snprintf(serial, sizeof serial, "%s", id);
	else if (!ds_read_serial_disc(discs[first].path, discs[first].pbpDisc, serial))
		return "disc 1's serial cannot be read";
	if (!card_set_serials_fit(serial, id))
		return "disc 1 is another game";
	strcpy(set->serial[set->n++], serial);
	for (i = 0; i < n; i++) {
		if (i == first || number[i] < 1)
			continue;
		if (discs[i].current)
			snprintf(serial, sizeof serial, "%s", id);
		else if (!ds_read_serial_disc(discs[i].path, discs[i].pbpDisc, serial) || !card_set_serials_fit(serial, set->serial[0]))
			continue;
		for (j = 0; j < set->n && strcmp(set->serial[j], serial); j++) {}
		if (j == set->n)   /* some games have one serial on every disc */
			strcpy(set->serial[set->n++], serial);
	}
	return NULL;
}
