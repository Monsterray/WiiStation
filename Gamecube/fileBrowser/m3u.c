/**
 * WiiStation - m3u.c
 * The .m3u playlist parser (m3u.h).
 **/

#include "m3u.h"

#include <stdio.h>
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

int m3u_parse(const char *text, unsigned n, const char *m3u_path, char (*out)[M3U_PATH], int max)
{
	unsigned i = 0;
	int entries = 0;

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
		if (out && entries < max && !joinPath(text + s, e - s, m3u_path, out[entries]))
			out[entries][0] = 0;
		entries++;
	}
	return entries;
}

int m3u_count(const char *text, unsigned n)
{
	return m3u_parse(text, n, NULL, NULL, 0);
}

int m3u_read(const char *path, char (*out)[M3U_PATH], int max)
{
	char text[M3U_READ];
	FILE *f = fopen(path, "rb");
	size_t n;

	if (!f)
		return -1;
	n = fread(text, 1, sizeof text, f);
	fclose(f);
	return m3u_parse(text, (unsigned)n, path, out, max);
}
