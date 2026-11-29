/**
 * WiiStation - m3u.c
 * The .m3u playlist parser (m3u.h).
 **/

#include "m3u.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* How many bytes of m3u_path come before the file name: through its last slash, or through its device's colon. */
static size_t folderLength(const char *m3u_path)
{
	const char *slash = strrchr(m3u_path, '/');
	const char *colon = strchr(m3u_path, ':');
	if (slash)
		return (size_t)(slash - m3u_path) + 1;
	return colon ? (size_t)(colon - m3u_path) + 1 : 0;
}

/* How many bytes of m3u_path name its device ("sd:"), 0 when it has none. */
static size_t deviceLength(const char *m3u_path)
{
	const char *colon = strchr(m3u_path, ':');
	const char *slash = strchr(m3u_path, '/');
	return colon && (!slash || colon < slash) ? (size_t)(colon - m3u_path) + 1 : 0;
}

/* line[0..len) is one entry as written; writes its full path. False when it does not fit. */
static int joinPath(const char *line, size_t len, const char *m3u_path, char out[M3U_PATH])
{
	const char *colon = memchr(line, ':', len);
	const char *slash;
	size_t base = 0, i, n = 0;

	for (slash = line; slash < line + len && *slash != '/' && *slash != '\\'; slash++)
		;
	if (colon && colon < slash)		/* "sd:/a/b.cue": has its device */
		base = 0;
	else if (len && (line[0] == '/' || line[0] == '\\'))
		base = deviceLength(m3u_path);	/* "/a/b.cue": the playlist's device */
	else
	{
		base = folderLength(m3u_path);	/* "b.cue", "./b.cue", "sub/b.cue": next to the playlist */
		while (len >= 2 && line[0] == '.' && (line[1] == '/' || line[1] == '\\'))
		{
			line += 2;
			len -= 2;
		}
	}
	if (base + len >= M3U_PATH)
		return 0;
	memcpy(out, m3u_path, base);
	n = base;
	for (i = 0; i < len; i++)
		out[n++] = line[i] == '\\' ? '/' : line[i];
	out[n] = 0;
	return 1;
}

/* m3u_parse, and the number of the first entry whose path does not fit (0 when all do): *too_long may be NULL. */
static int parse(const char *text, unsigned n, const char *m3u_path, char (*out)[M3U_PATH], int max, int *too_long)
{
	unsigned i = 0;
	int entries = 0;
	char scratch[M3U_PATH];

	if (too_long)
		*too_long = 0;
	if (n >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3))		/* a UTF-8 byte order mark */
		i = 3;
	while (i < n && text[i])
	{
		unsigned s = i, e;

		while (i < n && text[i] && text[i] != '\n' && text[i] != '\r')
			i++;
		e = i;
		while (i < n && (text[i] == '\n' || text[i] == '\r'))
			i++;
		while (s < e && (text[s] == ' ' || text[s] == '\t'))
			s++;
		while (e > s && (text[e - 1] == ' ' || text[e - 1] == '\t'))
			e--;
		if (e == s || text[s] == '#')
			continue;
		if (out && entries < max)
		{
			if (!joinPath(text + s, e - s, m3u_path, out[entries]))
				out[entries][0] = 0;
			if (!out[entries][0] && too_long && !*too_long)
				*too_long = entries + 1;
		}
		else if (out && too_long && !*too_long && !joinPath(text + s, e - s, m3u_path, scratch))
			*too_long = entries + 1;
		entries++;
	}
	return entries;
}

int m3u_parse(const char *text, unsigned n, const char *m3u_path, char (*out)[M3U_PATH], int max)
{
	return parse(text, n, m3u_path, out, max, NULL);
}

int m3u_count(const char *text, unsigned n)
{
	return m3u_parse(text, n, NULL, NULL, 0);
}

int m3u_load(const char *path, char (*out)[M3U_PATH], int max, struct m3u_report *rep)
{
	char *text;
	FILE *f = fopen(path, "rb");
	size_t n;
	int entries, too_long = 0;

	if (rep)
		rep->too_long = rep->cut = 0;
	if (!f)
		return -1;
	text = (char *)malloc(M3U_READ + 1);
	if (!text)
	{
		fclose(f);
		return -1;
	}
	n = fread(text, 1, M3U_READ + 1, f);
	fclose(f);
	if (n > M3U_READ)
	{
		/* longer than we read: end at the last whole line, so a half line is no entry */
		n = M3U_READ;
		while (n > 0 && text[n - 1] != '\n' && text[n - 1] != '\r')
			n--;
		if (rep)
			rep->cut = 1;
	}
	entries = parse(text, (unsigned)n, path, out, max, &too_long);
	free(text);
	if (rep)
		rep->too_long = too_long;
	return entries;
}

int m3u_read(const char *path, char (*out)[M3U_PATH], int max)
{
	return m3u_load(path, out, max, NULL);
}
