/* ws_paths.c - card paths built at run time, never cut short (ws_paths.h).
 *
 * Plain C, no Wii calls. tests/ws_paths_test.c builds it on the host.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ws_paths.h"

static int vpathf(char *out, size_t size, const char *fmt, va_list ap)
{
	int n;

	if (!out || !size)
		return 0;
	n = vsnprintf(out, size, fmt, ap);
	if (n < 0 || (size_t)n >= size) {
		out[0] = 0;   /* no partial path: opening it would name another file */
		return 0;
	}
	return 1;
}

int ws_pathf(char *out, size_t size, const char *fmt, ...)
{
	va_list ap;
	int ok;

	va_start(ap, fmt);
	ok = vpathf(out, size, fmt, ap);
	va_end(ap);
	return ok;
}

int ws_path(char *out, size_t size, const char *dev, const char *rest)
{
	if (!dev || !*dev) {
		if (out && size)
			out[0] = 0;
		return 0;
	}
	return ws_pathf(out, size, "%s:" WS_REL "%s", dev, rest ? rest : "");
}

int ws_dev_pathf(char *out, size_t size, const char *dev, const char *fmt, ...)
{
	va_list ap;
	size_t n;
	int ok;

	if (!ws_path(out, size, dev, ""))
		return 0;
	n = strlen(out);   /* < size: the root fitted */
	va_start(ap, fmt);
	ok = vpathf(out + n, size - n, fmt, ap);
	va_end(ap);
	if (!ok)
		out[0] = 0;
	return ok;
}
