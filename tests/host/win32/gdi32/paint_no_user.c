/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Use native host types but exercise resident.c's real shared-page reads.
 * The DirectDraw PE replays have no USER paint provider or mapped clocks. */
#include <assert.h>
#include "internal.h"
#include "paint.h"
#undef W32_HOST_MODEL
#include "resident.c"
#include <sys/mman.h>

volatile DWORD gdi_lock_owner = 1;

static void idle_call(unsigned kind) {
  gdi_paint_begin(kind);
  assert(!gdi_paint.sequence);
  gdi_resident_end_call();
}

int main(void) {
  void *base = (void *)CIUKI_W32_SHARED;
  size_t bytes = CIUKI_W32_QUEUE_STATUS + 4096u - CIUKI_W32_SHARED;
  assert(mmap(base, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == base);
  idle_call(CIUKI_W32_GDI_CREATE); /* CreateDIBSection */

  /* Verify that a real slow page still records, then withdraw both clocks. */
  assert(!mprotect(base, bytes, PROT_READ | PROT_WRITE));
  struct ciuki_w32_paint q = {.action = CIUKI_W32_PAINT_BEGIN, .hwnd = 1, .owner_tid = gdi_lock_owner};
  assert(!w32_gdi_paint_page(&q, 1));
  ((struct ciuki_w32_kuser *)base)->tick_count.low = CIUKI_W32_PAINT_SLOW_MS;
  gdi_paint_begin(CIUKI_W32_GDI_CREATE);
  gdi_resident_end_call();
  q.action = CIUKI_W32_PAINT_PUBLISH;
  q.wall_ms = CIUKI_W32_PAINT_SLOW_MS;
  const struct ciuki_w32_paint_batch *batch = w32_gdi_paint_page(&q, 0);
  assert(batch && batch->totals[CIUKI_W32_GDI_CREATE].count == 1);
  assert(!mprotect(base, bytes, PROT_NONE));
  idle_call(CIUKI_W32_GDI_OTHER); /* w32_gdi_process_exit */
  assert(!munmap(base, bytes));
}
