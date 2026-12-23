/* <unistd.h> for host tests built by clang's MSVC target, which has none. Every other compiler gets its own. */
#if __has_include_next(<unistd.h>)
#include_next <unistd.h>
#else
#ifndef WS_SHIM_UNISTD_H
#define WS_SHIM_UNISTD_H
typedef unsigned int useconds_t;
int usleep(useconds_t us);
#endif
#endif
