/* Freestanding <stdio.h> for the vendored parted resizer: the kernel's
 * formatter only (printf/putchar appear under PED_VERBOSE, never defined). */
#ifndef CIUKI_FATRESIZE_STDIO_H
#define CIUKI_FATRESIZE_STDIO_H
#include <stddef.h>
#include <stdarg.h>
int ksnprintf(char *, size_t, const char *, ...);
int kvsnprintf(char *, size_t, const char *, va_list);
#define snprintf ksnprintf
#define vsnprintf kvsnprintf
#endif
