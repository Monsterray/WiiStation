/* <sys/param.h> for host tests: clang's MSVC target has none. Every other compiler gets its own. */
#if __has_include_next(<sys/param.h>)
#include_next <sys/param.h>
#else
#ifndef MAXPATHLEN
#define MAXPATHLEN 1024
#endif
#endif
