/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Freestanding PE build of Wine's heap.c: ntdll's own memcpy/memset (rtl.c). */
#ifndef CIUKI_WINE_HEAP_STRING_H
#define CIUKI_WINE_HEAP_STRING_H
#include <stddef.h>
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
#endif
