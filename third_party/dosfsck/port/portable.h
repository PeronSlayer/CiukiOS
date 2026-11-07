/* Portable packed disk layouts for the Open Watcom port. GPL-2.0-or-later. */
#include <stddef.h>
#ifdef __WATCOMC__
#define __signed__ signed
#define __attribute(x)
#define __attribute__(x)
#endif
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
