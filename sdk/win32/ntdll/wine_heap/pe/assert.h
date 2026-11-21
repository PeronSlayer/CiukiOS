/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Freestanding PE build of Wine's heap.c (no C library in ntdll): its only
 * assert() is reached under TRACE_ON(heap), which is 0 (wine_heap_glue.h). */
#ifndef CIUKI_WINE_HEAP_ASSERT_H
#define CIUKI_WINE_HEAP_ASSERT_H
#define assert(e) ((void)sizeof(e))
#endif
