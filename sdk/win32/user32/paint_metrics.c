/* Lease-scoped page summaries. USER only sends page boundaries.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <w32/controls.h>
/* Presenter substitutes have no resident storage or readbacks. */
extern uint64_t u32_display_read_bytes(void) __attribute__((weak));
extern BOOL u32_display_desktop_composing(void) __attribute__((weak));
static uint64_t read_bytes(void) {return u32_display_read_bytes ? u32_display_read_bytes() : 0;}
/* Historical host comparisons can substitute an older GDI adapter. */
#ifdef W32_HOST_MODEL
#pragma weak u32_gdi_paint_page
#endif
extern const struct ciuki_w32_paint_batch *(W32API *u32_gdi_paint_page)(const struct ciuki_w32_paint *,DWORD);
static void record(struct u32_window *w, DWORD action) {
  struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_PAINT};
  w->paint_metrics.action=action;
  w32_copy(a.payload,&w->paint_metrics,sizeof(w->paint_metrics));
  DWORD saved=GetLastError();
#ifdef W32_HOST_MODEL
  BOOL bound=&u32_gdi_paint_page && u32_gdi_paint_page;
#else
  BOOL bound=u32_gdi_paint_page!=0;
#endif
  if (bound && action!=CIUKI_W32_PAINT_BEGIN) {
    DWORD ptr=U32_PTR(u32_gdi_paint_page(&w->paint_metrics,0));
    if (ptr) w32_copy(a.payload+sizeof(w->paint_metrics),&ptr,sizeof(ptr));
  }
  /* BEGIN, CANCEL and PUBLISH only change attribution state. PUBLISH
   * freezes the owner's counters here even when a peer is presenting.
   * Only DRAIN may write to the serial queue. */
  if (!u32_backend.call(&a,sizeof(a)) && a.status) {
    if (action==CIUKI_W32_PAINT_PUBLISH) u32_paint_report_pending();
    else if (bound && action==CIUKI_W32_PAINT_BEGIN) u32_gdi_paint_page(&w->paint_metrics,a.status);
  }
  SetLastError(saved);
}
void u32_paint_page_begin(struct u32_window *w) {
  if (!w || w->parent || !u32_display_leased()) return;
  if (!w->paint_measuring) {
    w->paint_metrics=(struct ciuki_w32_paint){.hwnd=U32_PTR(w->handle),.owner_tid=w->tid};
    w->paint_present_pending.n=0;
    w->paint_exposed_at=u32_ticks();
    w->paint_read_start=read_bytes();
    w->paint_measuring=1;
    if (!++w->paint_metric_epoch) w->paint_metric_epoch=1;
    record(w,CIUKI_W32_PAINT_BEGIN);
  }
  w->paint_published_at=0;
  w->paint_stage_epoch=w->paint_desktop_epoch=0;
}
void u32_paint_page_invalidate(HWND h, DWORD caller) {
  struct u32_window *w=u32_window(h);
  if (!w || w->parent || !w->paint_measuring || !w->update.n) return;
  if (!w->paint_metrics.invalidations) w->paint_metrics.first_caller=caller;
  w->paint_metrics.invalidations++;
  w->paint_metrics.last_caller=caller;
}
void u32_paint_page_hold(struct u32_window *w, DWORD ms) {
  if (w->paint_measuring) w->paint_metrics.hold_ms+=ms;
}
void u32_paint_page_desktop(struct u32_window *w) {
  if (!w || !w->paint_measuring || w->damage.n) return;
  w->paint_desktop_epoch=w->paint_metric_epoch;
  if (!u32_display_leased() || (u32_display_desktop_composing && u32_display_desktop_composing()))
    u32_paint_page_end(w,1);
}
void u32_paint_page_end(struct u32_window *w, BOOL published) {
  if (!w || !w->paint_measuring) return;
  if (!published) {
    record(w,CIUKI_W32_PAINT_CANCEL);
    w->paint_measuring=0;w->paint_metric_depth=0;return;
  }
  if (!w->paint_published_at) w->paint_published_at=u32_ticks() ? u32_ticks() : 1;
  if (w->paint_metric_depth) return; /* include the callback that published */
  uint64_t reads=read_bytes()-w->paint_read_start;
  w->paint_metrics.vram_read_lo=(DWORD)reads;
  w->paint_metrics.vram_read_hi=(DWORD)(reads>>32);
  DWORD elapsed=w->paint_published_at-w->paint_exposed_at;
  w->paint_metrics.wall_ms=(int32_t)elapsed<0 ? 0 : elapsed;
  if (w->paint_hold_at) {
    DWORD held=w->paint_published_at-w->paint_hold_at;
    if ((int32_t)held>0) w->paint_metrics.hold_ms+=held;
  }
  record(w,CIUKI_W32_PAINT_PUBLISH);
  w->paint_measuring=0;
}
DWORD u32_paint_page_message(HWND h, UINT m, DWORD ms, BOOL enter, DWORD epoch) {
  struct u32_window *w=u32_root(u32_window(h));
  if (!w || !w->paint_measuring) return 0;
  if (enter) {w->paint_metric_depth++;return w->paint_metric_epoch;}
  /* A callback can hide/show its root, starting a different page. Its old
   * completion must neither count toward nor finish that new transaction. */
  if (!epoch || epoch!=w->paint_metric_epoch) return 0;
  if (m==WM_ERASEBKGND && h==w->handle) {w->paint_metrics.erase_count++;w->paint_metrics.erase_ms+=ms;}
  if (m==WM_PAINT) {w->paint_metrics.paint_count++;w->paint_metrics.paint_ms+=ms;}
  if (m==WM_DRAWITEM) {w->paint_metrics.draw_count++;w->paint_metrics.draw_ms+=ms;}
  if (w->paint_metric_depth) w->paint_metric_depth--;
  if (w->paint_published_at) u32_paint_page_end(w,1);
  return epoch;
}
