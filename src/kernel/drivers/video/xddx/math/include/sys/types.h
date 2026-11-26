/* The two fixed-width names newlib's fdlibm.h takes from <sys/types.h>.
 * Searched after the server's own directories by every DDX port
 * (xddx/build.py); a hosted host build gets the system header, which
 * defines them. */
#if __STDC_HOSTED__ && defined(__has_include_next) && __has_include_next(<sys/types.h>)
#include_next <sys/types.h>
#elif !defined(CIUKI_XDDX_MATH_SYS_TYPES_H)
#define CIUKI_XDDX_MATH_SYS_TYPES_H
#include <stdint.h>
typedef int32_t __int32_t;
typedef uint32_t __uint32_t;
#endif
