/* Minimal <stdio.h> for the native utility's C runtime formatter (printf/putchar appear under PED_VERBOSE, never defined). */
#ifndef CIUKI_FATRESIZE_STDIO_H
#define CIUKI_FATRESIZE_STDIO_H
#include <stddef.h>
#include <stdarg.h>
int snprintf(char *, size_t, const char *, ...);
int vsnprintf(char *, size_t, const char *, va_list);
#endif
