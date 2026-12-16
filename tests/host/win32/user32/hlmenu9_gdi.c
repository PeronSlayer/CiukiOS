/* Host-only access to the actual GDI lock and slow-operation aggregator.
 * No surrogate lock and no raster implementation. */
#include "../../../../sdk/win32/gdi32/internal.h"
void hm9_gdi_enter(void) { gdi_lock(); }
void hm9_gdi_leave(void) { gdi_unlock(0); }
int hm9_gdi_owned(void) { return gdi_lock_held(); }
int hm9_gdi_try(void) {
  DWORD tid=gdi_self();
  if (!__sync_bool_compare_and_swap(&gdi_lock_owner,0,tid)) return 0;
  gdi_lock_depth=1;gdi_unlock(0);return 1;
}
void hm9_gdi_slow(void) {
  const struct gdi_slow_request q={.rop=0xcc,.width=100,.height=100};
  gdi_slow_note(GDI_SLOW_COPY,gdi_slow_begin(),0,&q);
}
static void lookup(void) {}
void hm9_gdi_lookup(void) { gdi_outside_lock(lookup); }
