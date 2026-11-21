/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine 10.0 dlls/ntdll/ntdll_misc.h as heap.c uses it: the thread-detach hook
 * (Wine's loader.c LdrShutdownThread calls it; the CiukiOS loader calls it
 * through w32_heap_thread_detach). See wine_heap_glue.h. */
#include "wine_heap_glue.h"
void heap_thread_detach(void);
