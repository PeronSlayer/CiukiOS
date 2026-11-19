/* wab32.dll: the Address Book interchange formats of Mail and News
 * (apps/mail/wab_format.c, libc-free since fx-gap61 round 3) built into the
 * DLL with its private heap as the port. One source for both programs.
 * SPDX-License-Identifier: LGPL-2.1-or-later (this wrapper; the included
 * format code is MIT, compatible). */
#define WAB_FORMAT_FREESTANDING 1
#include "internal.h"
#include "../../../apps/mail/wab_format.c"

void *wab_port_alloc(size_t n) { return wab_heap((uint32_t)n); }
void wab_port_free(void *p) { wab_heap_free(p); }
int wab_port_charset(const char *charset, const char *in, size_t n, char *out, size_t cap)
{ return wab_charset_builtin(charset, in, n, out, cap); }
