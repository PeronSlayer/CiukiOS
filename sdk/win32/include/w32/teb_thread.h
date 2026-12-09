/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#ifndef CIUKI_W32_TEB_THREAD_H
#define CIUKI_W32_TEB_THREAD_H
#include <stdint.h>
/* fx-safedisc round 8 (L4): the calling thread's id from
 * TEB.ClientId.UniqueThread through FS, without a call: the USER and GDI
 * inline locks (user32/internal.h u32_self, gdi32/internal.h gdi_self).
 * w32/ntdll.h asserts the offset against struct w32_teb; the i386 host test
 * tests/host/win32/teb_thread_test.c runs this read on an FS-based TEB. */
#define W32_TEB_THREAD_ID 0x24u
#ifdef __i386__
static inline __attribute__((always_inline)) uint32_t w32_teb_thread_id(void) {
  return *(const uint32_t __seg_fs *)W32_TEB_THREAD_ID;
}
#endif
#endif
