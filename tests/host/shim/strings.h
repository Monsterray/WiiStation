/* <strings.h> for host tests built by clang's MSVC target, which has none. Every other compiler gets its own. */
#if __has_include_next(<strings.h>)
#include_next <strings.h>
#else
#ifndef WS_SHIM_STRINGS_H
#define WS_SHIM_STRINGS_H
#include <string.h>
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#endif
#endif
