/**
 * WiiStation - cd_boot.c
 * The SYSTEM.CNF boot line and a disc's serial (cd_boot.h).
 **/

#include "cd_boot.h"

#include <ctype.h>
#include <string.h>

static int is_space(int c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\0';
}

static int lower(int c)
{
	return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

/* The literal (lower case) at s, in any case, within the n bytes: returns its length or 0. */
static size_t match_ci(const char *s, size_t n, const char *lit)
{
	size_t k = strlen(lit), i;
	if (n < k)
		return 0;
	for (i = 0; i < k; i++)
		if (lower((unsigned char)s[i]) != lit[i])
			return 0;
	return k;
}

/* At "cdrom", "cdrom0", ... up to and including the colon: returns the bytes used, 0 when it is not a cdrom device. */
static size_t cdrom_device(const char *s, size_t n)
{
	size_t k = match_ci(s, n, "cdrom");
	if (!k)
		return 0;
	while (k < n && s[k] >= '0' && s[k] <= '9')
		k++;
	return k < n && s[k] == ':' ? k + 1 : 0;
}

/* The device's end for the BOOT line: "BOOT", optional spaces, "=", optional spaces, "cdrom:". Returns the offset
 * just after the colon, 0 when line (n bytes from its first character) is not that line. */
static size_t boot_line_value(const char *s, size_t n)
{
	size_t i = 0, k;
	while (i < n && (s[i] == ' ' || s[i] == '\t'))
		i++;
	k = match_ci(s + i, n - i, "boot");
	if (!k)
		return 0;
	i += k;
	while (i < n && (s[i] == ' ' || s[i] == '\t'))
		i++;
	if (i >= n || s[i] != '=')
		return 0;
	i++;
	while (i < n && (s[i] == ' ' || s[i] == '\t'))
		i++;
	k = cdrom_device(s + i, n - i);
	return k ? i + k : 0;
}

/* Where the boot file's name starts: after the colon of the BOOT line's "cdrom:", else of any "cdrom:" in the text.
 * Returns the offset, or (size_t)-1. */
static size_t find_value(const char *text, size_t n)
{
	size_t i, line;
	for (line = 0; line < n && text[line];) {
		size_t end = line, v;
		while (end < n && text[end] && text[end] != '\n' && text[end] != '\r')
			end++;
		v = boot_line_value(text + line, end - line);
		if (v)
			return line + v;
		line = end;
		while (line < n && (text[line] == '\n' || text[line] == '\r'))
			line++;
	}
	for (i = 0; i < n && text[i]; i++) {
		size_t v = cdrom_device(text + i, n - i);
		if (v)
			return i + v;
	}
	return (size_t)-1;
}

static void serial_of(const char *exe, cd_boot *b)
{
	const char *name = exe, *p;
	char s[64];
	size_t k = 0, i;
	for (p = exe; *p; p++)
		if (*p == '\\')
			name = p + 1;
	for (p = name; *p && *p != ';' && k < sizeof s - 1; p++)
		if ((unsigned char)*p < 128 && isalnum((unsigned char)*p))
			s[k++] = (char)toupper((unsigned char)*p);
	s[k] = 0;
	b->standard = k >= 9;
	for (i = 0; b->standard && i < 9; i++)
		if (i < 4 ? !isalpha((unsigned char)s[i]) : !isdigit((unsigned char)s[i]))
			b->standard = 0;
	if (b->standard || k) {
		memcpy(b->serial, s, k < 9 ? k : 9);
		b->serial[k < 9 ? k : 9] = 0;
	} else
		strcpy(b->serial, "SLUS99999");
}

int cd_boot_parse(const char *text, size_t n, cd_boot *b)
{
	size_t i, k = 0;
	memset(b, 0, sizeof *b);
	if (!text)
		return 0;
	i = find_value(text, n);
	if (i == (size_t)-1)
		return 0;
	while (i < n && (text[i] == ' ' || text[i] == '\t' || text[i] == '\\' || text[i] == '/'))
		i++;
	for (; i < n && !is_space((unsigned char)text[i]) && k < sizeof b->exe - 1; i++)
		b->exe[k++] = text[i] == '/' ? '\\' : text[i];
	b->exe[k] = 0;
	if (!k)
		return 0;
	serial_of(b->exe, b);
	return 1;
}

void cd_boot_psxexe(cd_boot *b)
{
	memset(b, 0, sizeof *b);
	strcpy(b->exe, "PSX.EXE;1");
	strcpy(b->serial, "SLUS99999");
}

/* ---- the id ---- */

/* Four letters, an optional '-', '_' or ' ', five digits ("SLUS-00892", "scus94423"), standing alone
 * (no letter or digit just before or after). A serial starts with S or P. */
static int serial_in(const char *s, char out[CD_ID_MAX])
{
	const char *p;
	for (p = s; *p; p++)
	{
		const char *q = p;
		int i;
		if ((p != s && isalnum((unsigned char)p[-1])) || (toupper((unsigned char)*p) != 'S' && toupper((unsigned char)*p) != 'P'))
			continue;
		for (i = 0; i < 4; i++)
			if (!isalpha((unsigned char)q[i]))
				break;
		if (i < 4)
			continue;
		q += 4;
		if (*q == '-' || *q == '_' || *q == ' ')
			q++;
		for (i = 0; i < 5; i++)
			if (!isdigit((unsigned char)q[i]))
				break;
		if (i < 5 || isalnum((unsigned char)q[5]))
			continue;
		for (i = 0; i < 4; i++)
			out[i] = (char)toupper((unsigned char)p[i]);
		memcpy(out + 4, q, 5);
		out[9] = 0;
		return 1;
	}
	return 0;
}

int cd_name_serial(const char *path, char out[CD_ID_MAX])
{
	const char *base = path, *p, *dirStart = path, *dirEnd = path;
	char tmp[256];
	size_t n;
	if (!path || !out)
		return 0;
	for (p = path; *p; p++)
		if (*p == '/' || *p == '\\')
		{
			dirStart = base;		/* the component before the last separator starts where the last file name did */
			dirEnd = p;
			base = p + 1;
		}
	if (serial_in(base, out))
		return 1;
	/* the folder holding the file: between the last two separators */
	n = (size_t)(dirEnd - dirStart);
	if (dirEnd > dirStart && n > 0 && n < sizeof tmp)
	{
		memcpy(tmp, dirStart, n);
		tmp[n] = 0;
		if (serial_in(tmp, out))
			return 1;
	}
	return 0;
}

int cd_serial_is_standard(const char *s)
{
	int i;
	if (!s)
		return 0;
	for (i = 0; i < 9; i++)
		if (i < 4 ? !isalpha((unsigned char)s[i]) : !isdigit((unsigned char)s[i]))
			return 0;
	return s[9] == 0;
}

int cd_game_id(const char *path, const cd_boot *disc, char out[CD_ID_MAX])
{
	out[0] = 0;
	if (disc && disc->standard && disc->serial[0]) {
		memcpy(out, disc->serial, CD_BOOT_SERIAL_MAX);
		return CD_ID_DISC;
	}
	if (path && cd_name_serial(path, out))
		return CD_ID_NAME;
	out[0] = 0;
	if (disc && disc->serial[0]) {
		memcpy(out, disc->serial, CD_BOOT_SERIAL_MAX);
		return CD_ID_HOMEBREW;
	}
	return CD_ID_NONE;
}
