/* The two fixed-width names newlib's fdlibm.h takes from <sys/types.h>.
 * Searched after the server's own directories by every DDX port
 * (xddx/build.py); a hosted host build gets the system header, which
 * defines them. */
#if __STDC_HOSTED__ && defined(__has_include_next) && __has_include_next(<sys/types.h>)
#include_next <sys/types.h>
#elif !defined(CIUKI_XDDX_MATH_SYS_TYPES_H)
#define CIUKI_XDDX_MATH_SYS_TYPES_H
/* Some standalone recipes put this directory before include/libc. Use
 * the same freestanding declarations for fdlibm and libdrm in either order. */
#include "../../../include/libc/sys/types.h"
#endif
