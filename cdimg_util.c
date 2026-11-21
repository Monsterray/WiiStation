/**
 * WiiStation - cdimg_util.c
 * The pure helpers of cdriso.c (cdimg_util.h).
 **/

#include "cdimg_util.h"

#include <ctype.h>
#include <string.h>

#ifdef _WIN32
#define SEEK64(f, pos, whence) _fseeki64((f), (pos), (whence))
#define TELL64(f) _ftelli64(f)
#else
#define SEEK64(f, pos, whence) fseeko((f), (off_t)(pos), (whence))
#define TELL64(f) ((int64_t)ftello(f))
#endif

int cd_ext_is(const char *path, const char *ext)
{
	size_t pl = path ? strlen(path) : 0, el = strlen(ext), i;

	if (pl < el)
		return 0;
	for (i = 0; i < el; i++)
		if (tolower((unsigned char)path[pl - el + i]) != tolower((unsigned char)ext[i]))
			return 0;
	return 1;
}

char *cd_fgets_line(char *buf, int n, FILE *f)
{
	size_t len;

	if (fgets(buf, n, f) == NULL)
		return NULL;
	len = strlen(buf);
	if (len > 0 && buf[len - 1] != '\n' && !feof(f)) {
		int c;
		while ((c = fgetc(f)) != EOF && c != '\n')
			;
	}
	return buf;
}

static int isSpace(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int isFileType(const char *s, size_t len)
{
	static const char *const types[] = { "BINARY", "MOTOROLA", "AIFF", "WAVE", "MP3" };
	size_t i, j;

	for (i = 0; i < sizeof types / sizeof types[0]; i++) {
		if (strlen(types[i]) != len)
			continue;
		for (j = 0; j < len && toupper((unsigned char)s[j]) == types[i][j]; j++)
			;
		if (j == len)
			return 1;
	}
	return 0;
}

int cd_cue_file_name(const char *line, char *out, size_t n)
{
	const char *p = line, *end;
	size_t len;

	while (isSpace(*p))
		p++;
	if (strncmp(p, "FILE", 4) != 0 || !isSpace(p[4]))
		return 0;
	p += 4;
	while (isSpace(*p))
		p++;
	if (*p == '"') {
		p++;
		end = strchr(p, '"');
		if (end == NULL)
			end = p + strlen(p);
	} else {
		end = p + strlen(p);
		while (end > p && isSpace(end[-1]))
			end--;
		/* the file type is the last word, and only when a name comes before it */
		{
			const char *w = end;
			while (w > p && !isSpace(w[-1]))
				w--;
			if (w > p && isFileType(w, (size_t)(end - w))) {
				end = w;
				while (end > p && isSpace(end[-1]))
					end--;
			}
		}
	}
	len = (size_t)(end - p);
	if (len == 0 || len >= n)
		return 0;
	memcpy(out, p, len);
	out[len] = 0;
	return 1;
}

int cd_cue_paths(const char *cue_path, const char *name, char out[2][1024], size_t n)
{
	size_t dirlen = 0, i, count = 0;
	const char *slash = strrchr(cue_path, '/'), *bslash = strrchr(cue_path, '\\');
	const char *base, *rel = name;
	int hasFolder, absolute;
	char tmp[1024];

	if (n > 1024)
		n = 1024;
	if (bslash && (!slash || bslash > slash))
		slash = bslash;
	if (slash)
		dirlen = (size_t)(slash - cue_path) + 1;

	/* the name with its slashes made forward ones, and a leading "./" dropped */
	if (strlen(name) >= sizeof tmp)
		return 0;
	for (i = 0; name[i]; i++)
		tmp[i] = name[i] == '\\' ? '/' : name[i];
	tmp[i] = 0;
	rel = tmp;
	while (rel[0] == '.' && rel[1] == '/')
		rel += 2;
	absolute = rel[0] == '/' || strchr(rel, ':') != NULL;
	base = strrchr(rel, '/');
	hasFolder = base != NULL;
	base = base ? base + 1 : rel;
	if (*base == 0)
		return 0;

	if (!absolute) {
		if (dirlen + strlen(rel) >= n)
			return 0;
		memcpy(out[count], cue_path, dirlen);
		strcpy(out[count] + dirlen, rel);
		count++;
	}
	if (absolute || hasFolder) {
		if (dirlen + strlen(base) >= n)
			return (int)count;
		memcpy(out[count], cue_path, dirlen);
		strcpy(out[count] + dirlen, base);
		count++;
	}
	return (int)count;
}

int64_t cd_sector_offset(uint64_t base, int sector, int size)
{
	return (int64_t)(base + (uint64_t)((int64_t)sector * size));
}

int64_t cd_file_size(FILE *f)
{
	if (SEEK64(f, 0, SEEK_END) != 0)
		return -1;
	return TELL64(f);
}
