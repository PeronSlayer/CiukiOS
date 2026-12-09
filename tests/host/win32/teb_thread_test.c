/* fx-safedisc round 8 (L4): the USER and GDI inline locks read the calling
 * thread's id from TEB.ClientId.UniqueThread through FS without a call
 * (user32/internal.h u32_self, in teb_thread_user32.c because the USER and
 * GDI headers do not share a unit, and gdi32/internal.h gdi_self). This i386 Linux
 * program compiles w32/ntdll.h in its target mode (its static asserts,
 * offset 0x24 included) and runs those production reads on a TEB that FS
 * addresses through an LDT descriptor, as tests/host/i740_vendor/pe32.c.
 * Built with -m32; glibc's syscall() is declared here (unistd.h and
 * ciuki/abi.h both define the _SC_ names).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <asm/ldt.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <w32/ntdll.h>
#include "../../../sdk/win32/gdi32/internal.h"
long syscall(long, ...);
uint32_t teb_user32_self(void); /* teb_thread_user32.c: user32/internal.h u32_self */
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
_Static_assert(offsetof(struct w32_teb, ClientId.UniqueThread) == 0x24, "TEB.ClientId.UniqueThread");
static _Alignas(4096) union { struct w32_teb teb; uint8_t bytes[8192]; } storage;
int main(void) {
  struct w32_teb *teb = &storage.teb;
  teb->Tib.Self = &teb->Tib;
  struct user_desc d;
  memset(&d, 0, sizeof d);
  d.entry_number = 0;
  d.base_addr = (unsigned)(uintptr_t)teb;
  d.limit = 0x1fff;
  d.seg_32bit = 1;
  d.useable = 1;
  if (syscall(SYS_modify_ldt, 1, &d, sizeof d)) {
    perror("modify_ldt");
    return 77; /* no LDT on this host: the runner reports a skip */
  }
  unsigned short old, selector = (0 << 3) | 4 | 3;
  __asm__ volatile("movw %%fs, %0" : "=r"(old));
  __asm__ volatile("movw %0, %%fs" : : "r"(selector));
  static const uint32_t ids[] = {0x24, 0x1234, 0xfffffffcu};
  for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
    teb->ClientId.UniqueThread = (void *)(uintptr_t)ids[i];
    __asm__ volatile("" ::: "memory");
    CHECK(NtCurrentTeb() == teb);
    CHECK(w32_teb_thread_id() == ids[i] && teb_user32_self() == ids[i] && gdi_self() == ids[i]);
  }
  /* gdi_self keeps a thread id of 0 apart from "unowned" (0): 1. */
  teb->ClientId.UniqueThread = 0;
  __asm__ volatile("" ::: "memory");
  CHECK(w32_teb_thread_id() == 0 && teb_user32_self() == 0 && gdi_self() == 1);
  __asm__ volatile("movw %0, %%fs" : : "r"(old));
  puts("PASS fx-safedisc round 8 TEB thread id: offset 0x24 asserted, u32_self and gdi_self read TEB.ClientId.UniqueThread through FS");
  return 0;
}
