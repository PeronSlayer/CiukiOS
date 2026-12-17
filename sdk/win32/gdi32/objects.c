/* Generational process-local objects, recursive serialization and DC state.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "paint.h"
#include "../../../apps/desktop/appearance.h"
#if defined(_WIN32) && !defined(W32_HOST_MODEL)
#define G23_IMPORT __declspec(dllimport)
#else
#define G23_IMPORT extern
#endif
G23_IMPORT void *W32API CreateFileA(const char *,DWORD,DWORD,void *,DWORD,DWORD,void *);
G23_IMPORT BOOL W32API ReadFile(void *,void *,DWORD,DWORD *,void *);
G23_IMPORT BOOL W32API CloseHandle(void *);
G23_IMPORT DWORD W32API GetTickCount(void);
G23_IMPORT DWORD W32API GetLastError(void);
G23_IMPORT DWORD W32API GetEnvironmentVariableA(const char *,char *,DWORD); /* fx-settings-save-2 */
#define SLOTS 4095u
static struct {
  struct object *object;
  DWORD generation;
} slots[SLOTS];
static struct object stocks[21];
static uint8_t mono_pixel[2];
static int initialized;
/* fx-safedisc round 7: GDI-internal globals, so the inline fast path of
 * GDI_GUARD (gdi32/internal.h) reaches them; gdi_lock and gdi_unlock below are
 * unchanged and run every contended acquisition and outermost release. */
volatile DWORD gdi_lock_owner;
unsigned gdi_lock_depth;
static struct w32_dib desktop;
/* fx-hlplay round 2: GDI's own memory (objects, region bands, saved DC
 * states, clip intersections, blit snapshots, font data, render3d requests)
 * comes from a private growable heap of gdi32's own, created once per
 * process. Windows 98 GDI keeps its objects in GDI's own heaps, not in the
 * application's (Windows 98 Resource Kit ch. 26, "Understanding System
 * Performance": regions, physical and logical objects and DCs "formerly
 * stored in the 16-bit graphics device interface (GDI) and User heaps are
 * now stored in 32-bit heaps"); Wine
 * 10.0 win32u allocates objects and region rectangles with malloc (gdiobj.c,
 * region.c). It used to come straight from the services page allocator:
 * every CreateRectRgn, CombineRgn, GetClipBox (4), SaveDC, IntersectClipRect
 * (3) or visible-region update (12) was a W32_VM_ALLOC/W32_VM_FREE pair
 * with a demand-zero fault (upd12a, Half-Life pid 23: 100-550 of each per
 * second during play, 430-735 faults per second). The heap (Wine 10.0's,
 * ntdll/heap.c since fx-q3cpu) reuses freed blocks inside committed subheaps
 * and maps blocks of 512 KiB and more privately. A private heap also keeps
 * GDI's blocks out of the program's HeapWalk/HeapValidate and accounting.
 * The choice is made once per process, so a block is always freed by the
 * allocator that made it; a process without HeapCreate (host fixtures)
 * keeps the services allocator. DIB-section bits stay whole pages
 * (gdi_alloc_pages). */
#if defined(_WIN32) && !defined(W32_HOST_MODEL)
G23_IMPORT void *W32API HeapCreate(DWORD, DWORD, DWORD);
G23_IMPORT BOOL W32API HeapDestroy(void *);
G23_IMPORT void *W32API HeapAlloc(void *, DWORD, DWORD);
G23_IMPORT BOOL W32API HeapFree(void *, DWORD, void *);
#define GDI_HEAP_LINKED 1
#else
extern void *W32API HeapCreate(DWORD, DWORD, DWORD) __attribute__((weak));
extern BOOL W32API HeapDestroy(void *) __attribute__((weak));
extern void *W32API HeapAlloc(void *, DWORD, DWORD) __attribute__((weak));
extern BOOL W32API HeapFree(void *, DWORD, void *) __attribute__((weak));
#define GDI_HEAP_LINKED (HeapCreate && HeapDestroy && HeapAlloc && HeapFree)
#endif
static void *volatile gdi_heap_handle;
static volatile LONG gdi_heap_mode; /* 0 undecided, 1 GDI heap, 2 services */
static void *gdi_heap(void) {
  LONG mode = __atomic_load_n(&gdi_heap_mode, __ATOMIC_ACQUIRE);
  if (!mode) {
    void *heap = GDI_HEAP_LINKED ? HeapCreate(0, 0, 0) : 0, *none = 0;
    if (heap && !__atomic_compare_exchange_n(&gdi_heap_handle, &none, heap, 0,
                                             __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
      HeapDestroy(heap); /* another thread's heap won */
    LONG expected = 0;
    __atomic_compare_exchange_n(&gdi_heap_mode, &expected,
                                __atomic_load_n(&gdi_heap_handle, __ATOMIC_ACQUIRE) ? 1 : 2, 0,
                                __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    mode = __atomic_load_n(&gdi_heap_mode, __ATOMIC_ACQUIRE);
  }
  return mode == 1 ? gdi_heap_handle : 0;
}
/* fx-gap61 w32r4: FreeLibrary of GDI32 (DllMain detach, lpReserved NULL)
 * releases every object first (w32_gdi_process_exit), so no block of the
 * private heap is live any more: the heap itself goes too, and a later load
 * makes a new one. Before, the heap header and its first segment outlived
 * the DLL (the H1 attach/detach census counted allocations=4 for every DLL
 * that loads GDI32 through comctl32: two KERNEL32 command-line buffers and
 * this heap). Microsoft Learn, DllMain: on DLL_PROCESS_DETACH after
 * FreeLibrary "the DLL should free ... resources"; on process termination
 * (lpReserved non-NULL) the system reclaims them and nothing is freed. */
static void gdi_heap_release(void) {
  void *heap = __atomic_exchange_n(&gdi_heap_handle, (void *)0, __ATOMIC_ACQ_REL);
  __atomic_store_n(&gdi_heap_mode, 0, __ATOMIC_RELEASE);
  if (heap && GDI_HEAP_LINKED)
    HeapDestroy(heap);
}
void *gdi_alloc(DWORD n) {
  if (!n)
    return 0;
  void *heap = gdi_heap();
  if (heap)
    return HeapAlloc(heap, 8 /* HEAP_ZERO_MEMORY */, n);
  const struct w32_services *s = w32_get_services();
  void *p = s->alloc(s->opaque, n);
  if (p)
    w32_fill(p, 0, n);
  return p;
}
void gdi_free(void *p, DWORD n) {
  if (!p)
    return;
  void *heap = gdi_heap();
  if (heap) {
    HeapFree(heap, 0, p);
    return;
  }
  const struct w32_services *s = w32_get_services();
  s->free(s->opaque, p, n);
}
void *gdi_alloc_pages(DWORD n) {
  const struct w32_services *s = w32_get_services();
  void *p = n ? s->alloc(s->opaque, n) : 0;
  if (p)
    w32_fill(p, 0, n);
  return p;
}
void gdi_free_pages(void *p, DWORD n) {
  if (p) {
    const struct w32_services *s = w32_get_services();
    s->free(s->opaque, p, n);
  }
}
/* fx-q3mesa: waiters are counted, so an uncontended unlock issues no
 * W32_WORD wake (each one was an int 0x80). A waiter counts itself before
 * its CAS; the owner clears the word with XCHG and then reads the count, so
 * a waiter it does not see finds the word free (see ntdll/critical.c). */
static volatile uint32_t lock_waiters;
void gdi_lock(void) {
  const struct w32_services *s = w32_get_services();
  DWORD tid = s->thread_id ? s->thread_id(s->opaque) : 1;
  if (!tid)
    tid = 1;
  if (__atomic_load_n(&gdi_lock_owner, __ATOMIC_ACQUIRE) == tid) {
    gdi_lock_depth++;
    return;
  }
  if (__sync_bool_compare_and_swap(&gdi_lock_owner, 0, tid)) {
    gdi_lock_depth = 1;
    return;
  }
  __atomic_add_fetch(&lock_waiters, 1, __ATOMIC_SEQ_CST);
  for (;;) {
    DWORD owner = __sync_val_compare_and_swap(&gdi_lock_owner, 0, tid);
    if (!owner)
      break;
    /* fx-exitproc: an owner other than the ExitProcess thread is dead. */
    if (owner != tid && w32_exit_takeover() &&
        __sync_bool_compare_and_swap(&gdi_lock_owner, owner, tid))
      break;
    if (s->wait_word) {
      gdi_defer_diagnostic(0,"wait");
      s->wait_word(s->opaque, &gdi_lock_owner, owner);
    }
  }
  __atomic_sub_fetch(&lock_waiters, 1, __ATOMIC_SEQ_CST);
  gdi_lock_depth = 1;
}
/* fx-hlplay: Wine 10.0 dlls/win32u/dibdrv/dc.c unlock_surface flushes a
 * window surface from the drawing thread once the GDI call is done ("gdi_lock
 * should not be locked"). USER registers HOOK; it runs after the outermost
 * GDI call of a thread has released the GDI lock, so it may take USER's lock
 * without inverting the USER -> GDI order. */
/* fx-hltrain: does the calling thread hold GDI's lock? A seam into USER
 * must not be crossed while it does (pixelformat.c screen_depth); the host
 * tests' USER stand-ins check it. */
int gdi_lock_held(void) {
  const struct w32_services *s = w32_get_services();
  DWORD tid = s->thread_id ? s->thread_id(s->opaque) : 1;
  return __atomic_load_n(&gdi_lock_owner, __ATOMIC_ACQUIRE) == (tid ? tid : 1);
}
static void(W32API *volatile unlock_hook)(void);
void W32API w32_gdi_unlock_hook(void(W32API *hook)(void)) {
  __atomic_store_n(&unlock_hook, hook, __ATOMIC_SEQ_CST);
}
BOOL W32API w32_gdi_system_brush(HBRUSH h, COLORREF colour) {
  GDI_GUARD;
  struct object *o = gdi_object(h, GDI_BRUSH);
  if (!o || o->u.brush.log.lbStyle != BS_SOLID || (o >= stocks && o < stocks + 21))   /* never a stock object */
    return 0;
  o->stock = 1;   /* never freed: the selection count no longer matters */
  o->refs = 0;
  o->u.brush.log.lbColor = colour & 0xffffffu;
  return 1;
}
static void release_gdi(void) {
  __atomic_exchange_n(&gdi_lock_owner, 0, __ATOMIC_SEQ_CST);
  const struct w32_services *s = w32_get_services();
  if (s->wake_word && __atomic_load_n(&lock_waiters, __ATOMIC_SEQ_CST))
    s->wake_word(s->opaque, &gdi_lock_owner);
}
static __attribute__((noinline)) void release_gdi_output(void) {
  struct gdi_output_batch batch;
  gdi_output_take(&batch);
  release_gdi();
  gdi_output_emit(&batch);
}
void gdi_unlock(int *unused) {
  (void)unused;
  if (--gdi_lock_depth) return;
  gdi_resident_end_call();
  if (gdi_output_pending) release_gdi_output();
  else release_gdi();
  void(W32API *hook)(void) = __atomic_load_n(&unlock_hook, __ATOMIC_SEQ_CST);
  if (hook)
    hook();
}
static void init(void) {
  if (initialized)
    return;
  initialized = 1;
  for (unsigned i = 0; i < 21; i++) {
    slots[i].object = &stocks[i];
    slots[i].generation = 1;
    stocks[i].stock = 1;
  }
  DWORD gray[] = {0xffffff, 0xc0c0c0, 0x808080, 0x404040, 0};
  for (unsigned i = 0; i < 6; i++) {
    stocks[i].type = GDI_BRUSH;
    stocks[i].u.brush.log = (LOGBRUSH){i == 5 ? BS_NULL : BS_SOLID,
                                       i < 5 ? gdi_colorref(gray[i]) : 0, 0};
  }
  for (unsigned i = 6; i <= 8; i++) {
    stocks[i].type = GDI_PEN;
    stocks[i].u.pen = (LOGPEN){
        i == 8 ? PS_NULL : PS_SOLID, {1, 0}, i == 6 ? RGB(255, 255, 255) : 0};
  }
  static const unsigned fonts[] = {10, 11, 12, 13, 14, 16, 17};
  for (unsigned i = 0; i < sizeof(fonts) / sizeof(*fonts); i++) {
    stocks[fonts[i]].type = GDI_FONT;
    gdi_font_stock(fonts[i], &stocks[fonts[i]].u.font);
  }
  stocks[15].type = GDI_PALETTE;
  DWORD system[256];
  gdi_system_palette(system);
  stocks[15].u.palette.count = 20;
  for (unsigned i = 0; i < 20; i++) {
    DWORD c = system[i < 10 ? i : 246 + i - 10];
    stocks[15].u.palette.entries[i] =
        (PALETTEENTRY){(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c, 0};
  }
  stocks[18].type = GDI_BRUSH;
  stocks[18].u.brush.log = (LOGBRUSH){BS_SOLID, RGB(255, 255, 255), 0};
  stocks[19].type = GDI_PEN;
  stocks[19].u.pen = (LOGPEN){PS_SOLID, {1, 0}, 0};
  stocks[20].type = GDI_BITMAP;
  stocks[20].u.bitmap.dib = (struct w32_dib){.bits = mono_pixel,
                                             .width = 1,
                                             .height = 1,
                                             .pitch = 2,
                                             .size = 2,
                                             .bpp = 1,
                                             .top_down = 1,
                                             .colors = {0, 0xffffff},
                                             .color_count = 2};
  stocks[20].u.bitmap.mono = 1;
}
/* fx-hltrain round 2: which requests reach the per-pixel engine, and what
 * they cost. The trial's profile names pages of gdi32 ("[3d] prof ...
 * 703b1000:91,703b2000:89"), never the request that made the engine run.
 * Every entry into a pixel-by-pixel path counts under its reason; at most
 * once a second (and only when something was counted) one line reports the
 * window: per reason calls/pixels/thousands of TSC cycles, and the costliest
 * request with its raster operation, stretch mode, sizes, depths and the
 * destination surface (size and the DC's origin on it: which window).
 *   [gdi32] slow window_ms=1012 calls=37 px=91200 kcyc=48211 key=0/0/0 ...
 *   worst=rop:5a mode=1 size=196x26 from=196x26@8 to=640x480@16 at=50,180 kcyc=901
 * Dividing kcyc by the machine's "tsc_per_ms" gives milliseconds. */
#ifndef W32_HOST_MODEL
#include <ciuki/abi.h>
extern DWORD w32r_gate(DWORD, DWORD, DWORD, DWORD);
#endif
static const char *const slow_names[GDI_SLOW_COUNT] = {"key", "coverage", "mirror", "shrink", "halftone", "outside",
    "overlap", "depth", "stretch-rop", "rop", "copy", "maskblt", "dibits", "brush"};
static struct {
  uint32_t calls[GDI_SLOW_COUNT], pixels[GDI_SLOW_COUNT];
  uint64_t cycles[GDI_SLOW_COUNT];
  unsigned total[GDI_SLOW_COUNT];
  DWORD started;
  int any;
  uint64_t worst_cycles;
  enum gdi_slow worst;
  struct gdi_slow_request request;
  unsigned to_width, to_height, to_bpp;
  int at_x, at_y;
} slow;
uint64_t gdi_slow_begin(void) { return __builtin_ia32_rdtsc(); }
unsigned gdi_slow_calls(enum gdi_slow reason) { return reason < GDI_SLOW_COUNT ? slow.total[reason] : 0; }
static unsigned slow_text(char *out, unsigned at, unsigned cap, const char *s) {
  while (*s && at + 1 < cap)
    out[at++] = *s++;
  return at;
}
static unsigned slow_number(char *out, unsigned at, unsigned cap, uint64_t v, unsigned base) {
  char digits[24];
  unsigned n = 0;
  do {
    unsigned k = (unsigned)(v % base);
    digits[n++] = (char)(k < 10 ? '0' + k : 'a' + k - 10);
    v /= base;
  } while (v && n < sizeof(digits));
  while (n && at + 1 < cap)
    out[at++] = digits[--n];
  return at;
}
static void slow_report(DWORD now) {
  char line[420];
  unsigned at = 0, cap = sizeof(line);
  uint64_t calls = 0, pixels = 0, cycles = 0;
  for (unsigned i = 0; i < GDI_SLOW_COUNT; i++)
    calls += slow.calls[i], pixels += slow.pixels[i], cycles += slow.cycles[i];
#define T(s) at = slow_text(line, at, cap, s)
#define N(v) at = slow_number(line, at, cap, (uint64_t)(v), 10)
  T("[gdi32] slow window_ms="); N(now - slow.started);
  T(" calls="); N(calls); T(" px="); N(pixels); T(" kcyc="); N(cycles / 1000);
  for (unsigned i = 0; i < GDI_SLOW_COUNT; i++) {
    if (!slow.calls[i])
      continue;
    T(" "); T(slow_names[i]); T("="); N(slow.calls[i]); T("/"); N(slow.pixels[i]); T("/"); N(slow.cycles[i] / 1000);
  }
  T(" worst="); T(slow_names[slow.worst]); T(" rop="); at = slow_number(line, at, cap, slow.request.rop, 16);
  T(" mode="); N(slow.request.mode);
  T(" size="); N(slow.request.width < 0 ? -slow.request.width : slow.request.width); T("x");
  N(slow.request.height < 0 ? -slow.request.height : slow.request.height);
  T(" from="); N(slow.request.source_width < 0 ? -slow.request.source_width : slow.request.source_width); T("x");
  N(slow.request.source_height < 0 ? -slow.request.source_height : slow.request.source_height); T("@"); N(slow.request.source_bpp);
  T(" to="); N(slow.to_width); T("x"); N(slow.to_height); T("@"); N(slow.to_bpp);
  T(" at="); if (slow.at_x < 0) T("-"); N(slow.at_x < 0 ? -slow.at_x : slow.at_x); T(",");
  if (slow.at_y < 0) T("-"); N(slow.at_y < 0 ? -slow.at_y : slow.at_y);
  T(" kcyc="); N(slow.worst_cycles / 1000);
#undef T
#undef N
  line[at] = 0;
  if (gdi_defer_diagnostic(line,0)) return;
#ifdef W32_HOST_MODEL
  const struct w32_services *s = w32_get_services();
  if (s && s->diagnostic)
    s->diagnostic(s->opaque, "info", "gdi32.dll", line);
#else
  (void)w32r_gate(CIUKI_SYS_DEBUG_WRITE, (DWORD)(uintptr_t)line, at, 0);
#endif
}
void gdi_slow_note(enum gdi_slow reason, uint64_t began, struct dc *d, const struct gdi_slow_request *q) {
  uint64_t cycles = __builtin_ia32_rdtsc() - began;
  DWORD now = GetTickCount();
  if (reason >= GDI_SLOW_COUNT)
    return;
  /* The window that ended before this request is reported first. */
  if (slow.any && (DWORD)(now - slow.started) >= 1000u) {
    slow_report(now);
    w32_fill(slow.calls, 0, sizeof(slow.calls));
    w32_fill(slow.pixels, 0, sizeof(slow.pixels));
    w32_fill(slow.cycles, 0, sizeof(slow.cycles));
    slow.any = 0;
    slow.worst_cycles = 0;
  }
  if (!slow.any) {
    slow.any = 1;
    slow.started = now;
  }
  int64_t area = (int64_t)(q->width < 0 ? -q->width : q->width) * (q->height < 0 ? -q->height : q->height);
  slow.calls[reason]++;
  slow.total[reason]++;
  slow.pixels[reason] += area > 0x7fffffff ? 0x7fffffffu : (uint32_t)area;
  slow.cycles[reason] += cycles;
  if (cycles >= slow.worst_cycles) {
    const struct w32_dib *to = d ? gdi_target_raw(d) : 0;
    slow.worst_cycles = cycles;
    slow.worst = reason;
    slow.request = *q;
    slow.to_width = to ? to->width : 0;
    slow.to_height = to ? to->height : 0;
    slow.to_bpp = to ? to->bpp : 0;
    slow.at_x = d ? d->origin.x : 0;
    slow.at_y = d ? d->origin.y : 0;
  }
}
/* fx-hltrain round 2: a first-use lookup through the loader (LoadLibraryA,
 * GetProcAddress) runs with GDI's lock released. The loader's lock comes
 * before GDI's (a DllMain runs under the loader's lock and may draw); a
 * lookup made under GDI's lock is the inverse order, the same class as the
 * GDI -> USER wait that stopped Half-Life's start. The lock is given up
 * for the lookup only, once per table and process: no unlock hook and no
 * end-of-call work run (the caller's GDI call is not over), and the nesting
 * depth is restored. Another thread's GDI call may run meanwhile, as it may
 * before any GDI call begins; the callers look up before they change state. */
void gdi_outside_lock(void (*lookup)(void)) {
  if (!gdi_lock_held()) {
    lookup();
    return;
  }
  unsigned depth = gdi_lock_depth;
  struct ciuki_w32_paint_call interrupted=gdi_paint;
  struct gdi_paint_interval saved_interval=gdi_interval;
  gdi_paint.sequence=0;
  gdi_lock_depth = 0;
  if (gdi_output_pending) release_gdi_output();
  else release_gdi();
  lookup();
  gdi_lock();
  gdi_lock_depth = depth;
  gdi_paint=interrupted;
  gdi_interval=saved_interval;
}
static HGDIOBJ stock_handle(unsigned i) { return (1u << 12) | (i + 1); }
/* fx-uiperf: the DC_BRUSH stock handle without GetStockObject's lock and
 * init (gdi_brush_pixel asked for it for every pixel the per-pixel engine
 * and the patterned fills drew: two nested lock round trips a pixel). The
 * handle is a constant; no brush the caller holds can equal it before the
 * stocks exist. */
HGDIOBJ gdi_dc_brush_stock(void) { return stock_handle(DC_BRUSH); }
/* fx-pointprint c35: the GetStockObject index of a stock object (the EMF recorder references it, metafile.c), -1 for any
 * other object (a system-colour brush marked stock by w32_gdi_system_brush is not one). */
int gdi_stock_index(HGDIOBJ h) {
  struct object *o = gdi_object(h, 0);
  return o && o >= stocks && o < stocks + 20 ? (int)(o - stocks) : -1;
}
struct object *gdi_object(HGDIOBJ h, unsigned type) {
  init();
  unsigned index = (h & 4095u);
  if (!index || index > SLOTS)
    return 0;
  if (slots[index - 1].generation != (h >> 12))
    return 0;
  struct object *o = slots[index - 1].object;
  return o && (!type || o->type == type) ? o : 0;
}
struct object *gdi_new(unsigned type, HGDIOBJ *h) {
  init();
  for (unsigned i = 21; i < SLOTS; i++)
    if (!slots[i].object && slots[i].generation < 0xfffff) {
      struct object *o = gdi_alloc(sizeof(*o));
      if (!o)
        return 0;
      o->type = type;
      slots[i].object = o;
      slots[i].generation++;
      *h = (slots[i].generation << 12) | (i + 1);
      return o;
    }
  return 0;
}
void gdi_ref(HGDIOBJ h, int delta) {
  struct object *o = gdi_object(h, 0);
  if (o && !o->stock) {
    o->refs = (unsigned)((int)o->refs + delta);
    if (o->type == GDI_BITMAP && !o->refs)
      o->u.bitmap.selected_dc = 0;
  }
}
struct dc *gdi_dc(HDC h) {
  struct object *o = gdi_object(h, 0);
  return o && (o->type == GDI_DC || o->type == GDI_MEMDC) ? &o->u.dc : 0;
}
struct w32_dib *gdi_target_raw(struct dc *d) {
  if (!d)
    return 0;
  if (!d->memory)
    return &d->surface;
  struct object *o = gdi_object(d->s.bitmap, GDI_BITMAP);
  return o ? &o->u.bitmap.dib : 0;
}
struct w32_dib *gdi_target(struct dc *d) {
  struct w32_dib *s=gdi_target_raw(d);
  return gdi_resident_read(s) ? s : 0;
}
DWORD gdi_color(COLORREF c) {
  return ((c & 255) << 16) | (c & 0xff00) | ((c >> 16) & 255);
}
DWORD gdi_device_bpp(struct dc *d) {
  struct w32_dib *s=gdi_target_raw(d);
  return d && d->printer ? (s ? s->bpp : 0) : desktop.bpp ? desktop.bpp : s ? s->bpp : 0;
}
COLORREF gdi_colorref(DWORD c) { return gdi_color(c); }
HGDIOBJ W32API GetStockObject(int n) {
  GDI_GUARD;
  init();
  /* f5-10C: the font stocks are distinct realized logical fonts. */
  return n >= 0 && n < 20 && stocks[n].type ? stock_handle((unsigned)n) : 0;
}
static void state_refs(struct dc_state *s, int delta) {
  gdi_ref(s->pen, delta);
  gdi_ref(s->brush, delta);
  gdi_ref(s->font, delta);
  gdi_ref(s->bitmap, delta);
  gdi_ref(s->palette, delta);
}
static void dc_defaults(struct dc *d) {
  d->s = (struct dc_state){.pen = stock_handle(7),
                           .brush = stock_handle(0),
                           .font = stock_handle(13),
                           .bitmap = stock_handle(20),
                           .palette = stock_handle(15),
                           .bk = RGB(255, 255, 255),
                           .dcbrush = RGB(255, 255, 255),
                           .bk_mode = OPAQUE,
                           .rop2 = 13,
                           .stretch = COLORONCOLOR,
                           .fill = ALTERNATE,
                           .arc_direction = 1,
                           .miter_bits = 0x41200000u,
                           .color_adjustment = {24,0,0,0,0,0,0x10,0x27,0x10,0x27,0x10,0x27,0,0,0x10,0x27},
                           .map = MM_TEXT,
                           .window_ext = {1, 1},
                           .viewport_ext = {1, 1}};
}
void gdi_dc_reset_state(struct dc *d) {
  gdi_path_free(d);state_refs(&d->s,-1);gdi_region_free(&d->s.clip);gdi_region_free(&d->s.meta);
  while(d->saved){struct saved *s=d->saved;d->saved=s->next;state_refs(&s->state,-1);
    gdi_region_free(&s->state.clip);gdi_region_free(&s->state.meta);gdi_path_destroy(s->path);gdi_free(s,sizeof(*s));}
  d->level=0;dc_defaults(d);
}
static HDC new_dc(int memory, const struct w32_dib *surface) {
  HDC h;
  struct object *o = gdi_new(memory ? GDI_MEMDC : GDI_DC, &h);
  if (!o)
    return 0;
  struct dc *d = &o->u.dc;
  d->memory = memory;
  if (surface)
    d->surface = *surface;
  dc_defaults(d);
  return h;
}
HDC W32API CreateCompatibleDC(HDC ref) {
  GDI_GUARD;
  if (ref && !gdi_dc(ref))
    return 0;
  return new_dc(1, 0);
}
/* USER's screen DC and CreateDC(DISPLAY) are device DCs (Wine 10.0
 * NtGdiOpenDCW). Logical clipping uses the display extent; raster work
 * remains bounded by this private placeholder until screen access exists. */
HDC W32API w32_gdi_display_dc(void) {
  GDI_GUARD;
  HDC h = new_dc(0, 0);
  struct dc *d = gdi_dc(h);
  if (d) {
    d->display = 1;
    /* A device DC's private placeholder has the device's pixel format,
     * not the stock monochrome bitmap of a new memory DC. Its physical
     * extent remains one pixel until screen access is bound; logical caps
     * and compatible bitmap creation use the complete display extent. */
    gdi_display_layout(&d->surface);
    d->surface.width=d->surface.height=1;
    d->surface.pitch=d->surface.size=sizeof(d->display_bits);
    d->surface.top_down=1;
    d->surface.bits=d->display_bits;
  }
  return h;
}
static int surface_layout(struct w32_dib *out, const struct w32_dib *in) {
  if (!in)
    return 0;
  *out = *in;
  if (!out->masks[0] && !out->masks[1] && !out->masks[2] && out->bpp >= 16) {
    out->masks[0] = out->bpp == 16 ? 0x7c00 : 0xff0000;
    out->masks[1] = out->bpp == 16 ? 0x3e0 : 0xff00;
    out->masks[2] = out->bpp == 16 ? 31 : 255;
  }
  return w32_dib_validate(out);
}
HDC W32API w32_gdi_surface_dc(const struct w32_dib *surface, POINT origin,
                              void (*damage)(void *, const RECT *),
                              void *opaque) {
  GDI_GUARD;
  struct w32_dib layout;
  if (!surface_layout(&layout, surface) || origin.x < -GDI_LIMIT ||
      origin.x > GDI_LIMIT || origin.y < -GDI_LIMIT || origin.y > GDI_LIMIT)
    return 0;
  HDC h = new_dc(0, &layout);
  struct dc *d = gdi_dc(h);
  if (d) {
    d->origin = origin;
    d->screen_origin = origin;
    d->damage = damage;
    d->opaque = opaque;
  }
  return h;
}
BOOL W32API w32_gdi_set_screen_origin(HDC h, POINT p) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d)
    return 0;
  d->screen_origin = p;
  return 1;
}
BOOL W32API w32_gdi_surface_write_hook(HDC h, void (*written)(void *, const RECT *)) {
  GDI_GUARD;
  struct dc *d=gdi_dc(h);
  if (!d || d->memory) return 0;
  d->written=written;
  return 1;
}
BOOL W32API w32_gdi_bind_surface(HDC h, const struct w32_dib *s) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  struct w32_dib layout;
  if (!d || d->memory || !surface_layout(&layout, s))
    return 0;
  d->surface = layout;
  return 1;
}
/* fx-hlplay round 2: USER moves a window's drawing between its XRGB8888
 * window surface and the leased screen's RGB565 surface (the primary
 * surface of a 16-bit full-screen mode, where Windows 98 GDI draws window
 * DCs directly). The pixels are converted once, FROM to TO, by the SRCCOPY
 * row path, and every window DC that draws on FROM draws on TO from then on.
 * Both happen under the GDI lock, so a drawing thread's blit lands wholly
 * before the move (and is converted) or wholly after it (on TO). */
BOOL W32API w32_gdi_move_surface(const struct w32_dib *from, const struct w32_dib *to) {
  GDI_GUARD_OP(CIUKI_W32_GDI_SURFACE);
  init();
  struct w32_dib a, b;
  if (!surface_layout(&a, from) || !surface_layout(&b, to) || a.width != b.width ||
      a.height != b.height || a.bits == b.bits)
    return 0;
  struct gdi_dib_copy copy;
  gdi_paint_surface(&a,&b,(RECT){0,0,(LONG)b.width,(LONG)b.height});
  if (!gdi_resident_read(&a)) return 0;
  if (!gdi_dib_copy_prepare(&copy, &b, 0, 0, (int)b.width, (int)b.height, &a, 0, 0,
                            (int)a.width, (int)a.height, 3 /* COLORONCOLOR */))
    return 0;
  gdi_dib_copy_rect(&copy, &(RECT){0, 0, (LONG)b.width, (LONG)b.height});
  if (!gdi_resident_written(&b,&(RECT){0,0,(LONG)b.width,(LONG)b.height})) return 0;
  for (unsigned i = 21; i < SLOTS; i++) {
    struct object *o = slots[i].object;
    if (o && o->type == GDI_DC && !o->u.dc.memory && o->u.dc.surface.bits == a.bits)
      o->u.dc.surface = b;
  }
  return 1;
}
/* USER owns its outer lock for this complete, non-dispatching action. */
BOOL W32API w32_gdi_surface_transaction(BOOL (*action)(void *), void *opaque) {
  GDI_GUARD;
  return action ? action(opaque) : 0;
}
/* fx-hlplay round 3: the back-to-front copy of a double-buffered primary
 * surface. AREA of FROM is converted into TO (same size) under the GDI lock,
 * so a drawing thread's blit into FROM is wholly before or wholly after the
 * copy; no DC changes surface. A same-format area is a row copy (Wine 10.0
 * dibdrv primitives.c copy_rect_16/copy_rect_32: memmove per row). */
BOOL W32API w32_gdi_copy_surface(const struct w32_dib *from, const struct w32_dib *to,
                                 const RECT *area) {
  GDI_GUARD_OP(CIUKI_W32_GDI_SURFACE);
  init();
  struct w32_dib a, b;
  if (!area || !surface_layout(&a, from) || !surface_layout(&b, to) || a.width != b.width ||
      a.height != b.height || a.bits == b.bits)
    return 0;
  RECT r = {area->left < 0 ? 0 : area->left, area->top < 0 ? 0 : area->top,
            area->right > (LONG)b.width ? (LONG)b.width : area->right,
            area->bottom > (LONG)b.height ? (LONG)b.height : area->bottom};
  if (r.left >= r.right || r.top >= r.bottom)
    return 1;
  struct gdi_dib_copy copy;
  gdi_paint_surface(&a,&b,r);
  if (!gdi_resident_read(&a)) return 0;
  if (!gdi_dib_copy_prepare(&copy, &b, 0, 0, (int)b.width, (int)b.height, &a, 0, 0,
                            (int)a.width, (int)a.height, 3 /* COLORONCOLOR */))
    return 0;
  /* A complete opaque copy supersedes stale RAM. Only discard it
   * after the converter accepted the layout and the source is current. */
  DWORD mask=b.masks[0]|b.masks[1]|b.masks[2];
  BOOL full=!r.left && !r.top && (DWORD)r.right==b.width && (DWORD)r.bottom==b.height &&
      (b.bpp==8 || (b.bpp==16 && mask==0xffff) || (b.bpp==24 && mask==0xffffff));
  if (!(full ? gdi_resident_overwrite(&b) : gdi_resident_read(&b))) return 0;
  gdi_dib_copy_rect(&copy, &r);
  return gdi_resident_written(&b,&r);
}
BOOL W32API w32_gdi_set_desktop(const struct w32_dib *s) {
  GDI_GUARD;
  struct w32_dib layout;
  if (!surface_layout(&layout, s))
    return 0;
  desktop = layout;
  return 1;
}
/* fx-d3dsav round 2: CreateDC's lpszDriver is "either DISPLAY or the name of
 * a specific display device" (Microsoft, CreateDCA/CreateDCW), the name
 * EnumDisplayDevices returns: USER's single display is \\.\DISPLAY1
 * (user32 display.c). Wine's WineD3D opens that name to set and read the
 * device gamma ramp (dlls/wined3d/directx.c wined3d_output_set_gamma_ramp);
 * it was taken for a printer driver. lpszDevice must then be NULL or the same
 * device name. */
static int display_driver(const char *driver, const char *device) {
  if (!driver)
    return 0;
  if (!w32_stricmp(driver, "DISPLAY"))
    return 1;
  return !w32_stricmp(driver, "\\\\.\\DISPLAY1") && (!device || !*device || !w32_stricmp(device, driver));
}
HDC W32API CreateDCA(const char *driver, const char *device, const char *output,
                     const void *mode) {
  GDI_GUARD;
  if (!display_driver(driver, device))
    return gdi_printer_create(driver, device, output, mode, 0);
  if (output)
    return 0;
  /* fx-demoshield: DISPLAY is a device, independent of application window
   * surfaces (Microsoft CreateDC; Wine 10.0 NtGdiOpenDCW). Runtime USER
   * never installs the host model's desktop DIB. Use its GetDC(NULL)
   * display DC so compatible canvases take the display's colour format. */
  if (!w32_dib_validate(&desktop))
    return w32_gdi_display_dc();
  return new_dc(0, &desktop);
}
HDC W32API CreateDCW(const WCHAR *driver, const WCHAR *device,
                     const WCHAR *output, const void *mode) {
  char names[3][260];
  const WCHAR *input[3] = {driver, device, output};
  for (unsigned n = 0; n < 3; n++) {
    unsigned i = 0;
    if (input[n]) {
      for (; i < 259 && input[n][i]; i++) {
        int c = gdi_cp1252_ansi(input[n][i]);
        if (c < 0)
          return 0;
        names[n][i] = (char)c;
      }
      if (input[n][i])
        return 0;
    }
    names[n][i] = 0;
  }
  if (!driver || !display_driver(names[0], device ? names[1] : 0)) {
    GDI_GUARD;
    return gdi_printer_create(driver ? names[0] : 0, device ? names[1] : 0,
                              output ? names[2] : 0, mode, 1);
  }
  return CreateDCA(names[0], device ? names[1] : 0, output ? names[2] : 0, mode);
}

BOOL W32API DeleteDC(HDC h) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d)
    return 0;
  gdi_printer_free(d);
  gdi_record_free(d);
  gdi_path_free(d);
  state_refs(&d->s, -1);
  gdi_region_free(&d->s.clip);
  gdi_region_free(&d->s.meta);
  gdi_region_free(&d->visible);
  gdi_region_free(&d->shape);
  while (d->saved) {
    struct saved *s = d->saved;
    d->saved = s->next;
    state_refs(&s->state, -1);
    gdi_region_free(&s->state.clip);
    gdi_region_free(&s->state.meta);
    gdi_path_destroy(s->path);
    gdi_free(s, sizeof(*s));
  }
  struct object *o = gdi_object(h, 0);
  slots[(h & 4095) - 1].object = 0;
  gdi_free(o, sizeof(*o));
  return 1;
}
int W32API SaveDC(HDC h) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d || d->level >= 1024)
    return 0;
  gdi_record(d, 0x001eu, 0, 0);
  struct saved *s = gdi_alloc(sizeof(*s));
  if (!s)
    return 0;
  s->state = d->s;
  s->state.clip = (struct region){0};
  s->state.meta = (struct region){0};
  if (!gdi_region_copy(&s->state.clip, &d->s.clip) ||
      !gdi_region_copy(&s->state.meta, &d->s.meta)) { /* fx-gap61 w32r4: the meta region is saved too */
    gdi_region_free(&s->state.clip);
    gdi_free(s, sizeof(*s));
    return 0;
  }
  s->path=gdi_path_clone(d->path);
  if(d->path && !s->path) {
    gdi_region_free(&s->state.clip);gdi_region_free(&s->state.meta);gdi_free(s,sizeof(*s));return 0;
  }
  state_refs(&s->state, 1);
  s->level = ++d->level;
  s->next = d->saved;
  d->saved = s;
  return s->level;
}
BOOL W32API RestoreDC(HDC h, int index) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d || !index)
    return 0;
  if (d->record) {
    int16_t v[1] = {(int16_t)index};
    gdi_record(d, 0x0127u, v, 1);
  }
  int target = index < 0 ? d->level + 1 + index : index;
  if (target <= 0 || target > d->level)
    return 0;
  while (d->saved) {
    struct saved *s = d->saved;
    d->saved = s->next;
    if (s->level == target) {
      state_refs(&d->s, -1);
      gdi_region_free(&d->s.clip);
      gdi_region_free(&d->s.meta);
      d->s = s->state;
      gdi_path_free(d);d->path=s->path;
      d->level = target - 1;
      gdi_free(s, sizeof(*s));
      return 1;
    }
    state_refs(&s->state, -1);
    gdi_region_free(&s->state.clip);
    gdi_region_free(&s->state.meta);
    gdi_path_destroy(s->path);
    gdi_free(s, sizeof(*s));
  }
  return 0;
}
HGDIOBJ W32API SelectObject(HDC h, HGDIOBJ obj) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  struct object *o = gdi_object(obj, 0);
  if (!d || !o)
    return 0;
  if (o->type == GDI_REGION)
    return (HGDIOBJ)SelectClipRgn(h, obj);
  if (d->record) /* f5-20B metafile DC */
    gdi_record_select(h, d, obj);
  HGDIOBJ *p = o->type == GDI_PEN                   ? &d->s.pen
               : o->type == GDI_BRUSH               ? &d->s.brush
               : o->type == GDI_FONT                ? &d->s.font
               : o->type == GDI_BITMAP && d->memory ? &d->s.bitmap
                                                    : 0;
  if (!p || (o->type == GDI_BITMAP && !o->stock && o->u.bitmap.selected_dc &&
             o->u.bitmap.selected_dc != h))
    return 0;
  HGDIOBJ old = *p;
  gdi_ref(obj, 1);
  if (o->type == GDI_BITMAP && !o->stock)
    o->u.bitmap.selected_dc = h;
  gdi_ref(old, -1);
  *p = obj;
  return old;
}
HGDIOBJ W32API GetCurrentObject(HDC h, unsigned type) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d)
    return 0;
  return type == GDI_PEN       ? d->s.pen
         : type == GDI_BRUSH   ? d->s.brush
         : type == GDI_FONT    ? d->s.font
         : type == GDI_BITMAP  ? d->s.bitmap
         : type == GDI_PALETTE ? d->s.palette
                               : 0;
}
DWORD W32API GetObjectType(HGDIOBJ h) {
  GDI_GUARD;
  struct object *o = gdi_object(h, 0);
  /* f5-20B: a metafile DC reports OBJ_METADC. */
  return o ? (o->type == GDI_MEMDC && o->u.dc.record ? 4u : o->type) : 0;
}
#if defined(_WIN32) && !defined(W32_HOST_MODEL)
__declspec(dllimport) BOOL W32API UnmapViewOfFile(const void *);
#else
extern BOOL W32API UnmapViewOfFile(const void *);
#endif
BOOL W32API DeleteObject(HGDIOBJ h) {
  GDI_GUARD_OP(CIUKI_W32_GDI_DELETE);
  struct object *o = gdi_object(h, 0);
  if (!o || o->refs || o->type == GDI_DC || o->type == GDI_MEMDC)
    return 0;
  if (o->stock)
    return 1;
  if (o->type == GDI_BITMAP) {
    gdi_paint_bitmap(&o->u.bitmap,0,1);
    if (o->u.bitmap.section)
      UnmapViewOfFile(o->u.bitmap.allocation);
    else if (o->u.bitmap.dib_section)
      gdi_free_pages(o->u.bitmap.allocation, o->u.bitmap.alloc_size);
    else
      gdi_free(o->u.bitmap.allocation, o->u.bitmap.alloc_size);
  }
  if (o->type == GDI_REGION)
    gdi_region_free(&o->u.region);
  if (o->type == GDI_METAFILE || o->type == GDI_ENHMETAFILE)
    gdi_free(o->u.meta.bits, o->u.meta.size);
  if (o->type == GDI_PALETTE)
    UnrealizeObject(h);
  if (o->type == GDI_FONT && o->u.font.provider.release)
    o->u.font.provider.release(o->u.font.face);
  slots[(h & 4095) - 1].object = 0;
  gdi_free(o, sizeof(*o));
  return 1;
}
DWORD W32API w32_gdi_live_objects(void) {
  GDI_GUARD;
  DWORD n = 0;
  for (unsigned i = 21; i < SLOTS; i++)
    if (slots[i].object)
      n++;
  return n;
}
DWORD W32API w32_gdi_surface_bytes(void) {
  GDI_GUARD;
  DWORD bytes = 0;
  for (unsigned i = 21; i < SLOTS; i++)
    if (slots[i].object && slots[i].object->type == GDI_BITMAP)
      bytes += slots[i].object->u.bitmap.dib.size;
  return bytes;
}
void gdi_palette_targets(void) {
  DWORD colors[256];
  gdi_system_palette(colors);
  for (unsigned i = 21; i < SLOTS; i++) {
    struct object *o = slots[i].object;
    if (!o || (o->type != GDI_DC && o->type != GDI_MEMDC))
      continue;
    struct dc *d = &o->u.dc;
    struct w32_dib *s = gdi_target_raw(d);
    if (!s || s->bpp != 8)
      continue;
    struct object *bitmap = d->memory ? gdi_object(d->s.bitmap, GDI_BITMAP) : 0;
    if (bitmap && bitmap->u.bitmap.dib_section)
      continue;
    w32_copy(s->colors, colors, sizeof(colors));
    s->color_count = 256;
    gdi_repaint(d, (RECT){0, 0, (LONG)s->width, (LONG)s->height});
  }
}
void W32API w32_gdi_process_exit(void) {
  GDI_GUARD;
  init();
  for (unsigned i = 21; i < SLOTS; i++)
    if (slots[i].object &&
        (slots[i].object->type == GDI_DC || slots[i].object->type == GDI_MEMDC))
      DeleteDC((slots[i].generation << 12) | (i + 1));
  for (unsigned i = 21; i < SLOTS; i++)
    if (slots[i].object)
      DeleteObject((slots[i].generation << 12) | (i + 1));
  static const unsigned fonts[] = {10, 11, 12, 13, 14, 16, 17};
  for (unsigned i = 0; i < sizeof(fonts) / sizeof(*fonts); i++) {
    struct font *font = &stocks[fonts[i]].u.font;
    if (font->provider.release)
      font->provider.release(font->face);
    *font = (struct font){0};
  }
  gdi_font_exit();
  for (unsigned i = 0; i < sizeof(fonts) / sizeof(*fonts); i++)
    gdi_font_stock(fonts[i], &stocks[fonts[i]].u.font);
  gdi_printer_exit();
  desktop = (struct w32_dib){0};
  gdi_palette_reset();
  gdi_resident_reset();
}
/* fx-exitq3b: lpReserved non-NULL is ExitProcess. The other threads are
 * terminated, perhaps inside GDI with an object half updated. Microsoft,
 * DllMain: when the process is terminating "it is not safe for the DLL to
 * clean up the resources. Instead, the DLL should allow the operating
 * system to reclaim the memory"; Wine 10.0 gdi32's DllMain does nothing at
 * detach. GDI frees no object, font or DC then. The one effect outside the
 * process, an open print job's spool files, is still removed, and only when
 * no terminated thread held the GDI lock: otherwise the printer table may be
 * half updated and nothing is touched. FreeLibrary (lpReserved NULL) still
 * releases everything. */
static void gdi_process_terminate(void) {
  if (__atomic_load_n(&gdi_lock_owner, __ATOMIC_ACQUIRE))
    return;
  GDI_GUARD;
  gdi_printer_exit();
}
BOOL W32API GdiDllMain(void *module, DWORD reason, void *reserved) {
  (void)module;
  if (!reason && reserved)
    gdi_process_terminate();
  else if (!reason) {
    w32_gdi_process_exit();
    gdi_heap_release();
  }
  return 1;
}
int W32API GetObjectA(HGDIOBJ h, int bytes, void *out) {
  GDI_GUARD;
  struct object *o = gdi_object(h, 0);
  if (!o)
    return 0;
  if (o->type == GDI_FONT)
    return o->u.font.provider.get_object
               ? o->u.font.provider.get_object(o->u.font.face, bytes, out, 0)
               : 0;
  const void *p = 0;
  int size = 0;
  DIBSECTION ds = {0};
  uint16_t count;
  if (o->type == GDI_BITMAP) {
    struct bitmap *b = &o->u.bitmap;
    struct w32_dib *d = &b->dib;
    ds.dsBm = (BITMAP){0,
                       (LONG)d->width,
                       (LONG)d->height,
                       (LONG)d->pitch,
                       1,
                       (uint16_t)d->bpp,
                       b->dib_section ? d->bits : 0};
    ds.dsBmih = (BITMAPINFOHEADER){
        40,
        (LONG)d->width,
        d->top_down ? -(LONG)d->height : (LONG)d->height,
        1,
        (uint16_t)d->bpp,
        d->bpp == 16 && (d->masks[0] != 0x7c00 || d->masks[1] != 0x3e0 ||
                         d->masks[2] != 31)
            ? BI_BITFIELDS
            : BI_RGB,
        d->size,
        0,
        0,
        d->bpp <= 8 ? d->color_count : 0,
        0};
    for (unsigned i = 0; i < 3; i++)
      ds.dsBitfields[i] = d->masks[i];
    ds.dshSection = b->section;
    ds.dsOffset = b->offset;
    size = b->dib_section && bytes >= (int)sizeof(ds) ? sizeof(ds)
                                                      : sizeof(BITMAP);
    p = &ds;
  } else if (o->type == GDI_PEN) {
    p = &o->u.pen;
    size = sizeof(LOGPEN);
  } else if (o->type == GDI_BRUSH) {
    p = &o->u.brush.log;
    size = sizeof(LOGBRUSH);
  } else if (o->type == GDI_PALETTE) {
    count = (uint16_t)o->u.palette.count;
    p = &count;
    size = sizeof(count);
  }
  if (!out)
    return size;
  if (bytes < size || !size)
    return 0;
  w32_copy(out, p, (DWORD)size);
  return size;
}
int W32API GetObjectW(HGDIOBJ h, int bytes, void *out) {
  GDI_GUARD;
  struct object *o = gdi_object(h, GDI_FONT);
  if (o)
    return o->u.font.provider.get_object
               ? o->u.font.provider.get_object(o->u.font.face, bytes, out, 1)
               : 0;
  return GetObjectA(h, bytes, out);
}
/* Windows 98 font DPI is established when a GUI process starts. */
static unsigned display_effects=AP_SMOOTH;
static unsigned display_dpi(void) {
  static unsigned dpi; static DWORD last;
  DWORD now=GetTickCount();
  if(dpi && (DWORD)(now-last)<1000) return dpi;
  if(!dpi) dpi=96;
  last=now;
  char *text=gdi_alloc(AP_SETTINGS_MAX+1); if(!text) return dpi;
  /* fx-settings-save-2: the user's own Settings\desktop.cfg (where USER's
   * SystemParametersInfo and the Control Panel write), else the machine
   * default, as regional_io.h reads the regional formats. */
  void *file=(void *)(intptr_t)-1;
  char own[224]; DWORD saved=GetLastError(), length=GetEnvironmentVariableA("USERPROFILE",own,sizeof(own)-24);
  if(length && length<sizeof(own)-24) {
    static const char leaf[]="\\Settings\\desktop.cfg";
    for(unsigned i=0;i<sizeof(leaf);i++) own[length+i]=leaf[i];
    file=CreateFileA(own,0x80000000u,7,0,3,0,0);
  }
  if(file==(void *)(intptr_t)-1) file=CreateFileA("C:\\system\\settings\\desktop.cfg",0x80000000u,7,0,3,0,0);
  SetLastError(saved);
  DWORD n=0;
  if(file!=(void *)(intptr_t)-1) {
    if(ReadFile(file,text,AP_SETTINGS_MAX,&n,0) && n<=AP_SETTINGS_MAX) {
      text[n]=0;
      struct appearance a;
      if(ap_settings_decode(&a,text,n)) { dpi=a.dpi; display_effects=a.effects; }
    }
    CloseHandle(file);
  }
  gdi_free(text,AP_SETTINGS_MAX+1); return dpi;
}
int gdi_smoothing(void) { (void)display_dpi(); return !!(display_effects&AP_SMOOTH); }
/* f7: a display DC (the screen DC of GetDC(NULL), a window DC or a memory
 * DC compatible with the display) reports the display device, as Windows
 * GetDeviceCaps does for HORZRES, VERTRES and BITSPIXEL; not the 1x1
 * monochrome default bitmap of a memory DC or the window surface. USER owns
 * the display query (w32_user_display_caps: width, height, bits per pixel
 * as programs see the composed desktop); read at most every 250 ms. */
#ifdef W32_HOST_MODEL
extern BOOL W32API w32_user_display_caps(DWORD *) __attribute__((weak));
extern BOOL W32API w32_user_display_format(DWORD *) __attribute__((weak));
#else
extern void *W32API GetModuleHandleA(const char *);
extern void *W32API GetProcAddress(void *, const char *);
#endif
/* fx-hltrain: USER's two value-only display queries, registered by USER
 * when it binds gdi32 (user32 gdi_bridge.c u32_gdi_ensure) and kept.
 *
 * GDI asks for them inside its own lock. Looking them up there on every
 * call (GetModuleHandleA + GetProcAddress) took the loader's lock under
 * GDI's, while a DllMain, which runs under the loader's lock, may call GDI
 * (see user32 paint.c u32_held_drawn): the same inversion as GDI -> USER,
 * open exactly while a program loads a DLL and another of its threads
 * draws (Half-Life: hw.dll's load against the launcher's animation
 * thread). Windows: a DLL finds another DLL's entry points once, through
 * its import table at load, never per call. A process without USER's
 * registration (a GDI-only program) still resolves them itself, once per
 * query, and keeps the answer. */
static BOOL(W32API *volatile user_caps)(DWORD *);
static BOOL(W32API *volatile user_format)(DWORD *);
void W32API w32_gdi_user_display(BOOL(W32API *caps)(DWORD *), BOOL(W32API *format)(DWORD *)) {
  __atomic_store_n(&user_caps, caps, __ATOMIC_SEQ_CST);
  __atomic_store_n(&user_format, format, __ATOMIC_SEQ_CST);
}
typedef BOOL(W32API *user_query)(DWORD *);
#ifndef W32_HOST_MODEL
/* Without USER's registration: both queries, once, outside GDI's lock. A
 * process whose USER is not loaded yet asks again at the next call. */
static void user_seam_lookup(void) {
  void *m = GetModuleHandleA("user32.dll");
  if (!m)
    return;
  user_query caps = (user_query)GetProcAddress(m, "w32_user_display_caps"),
             format = (user_query)GetProcAddress(m, "w32_user_display_format");
  if (caps && !__atomic_load_n(&user_caps, __ATOMIC_SEQ_CST))
    __atomic_store_n(&user_caps, caps, __ATOMIC_SEQ_CST);
  if (format && !__atomic_load_n(&user_format, __ATOMIC_SEQ_CST))
    __atomic_store_n(&user_format, format, __ATOMIC_SEQ_CST);
}
#endif
static user_query user_seam(user_query volatile *slot, const char *name) {
  user_query f = __atomic_load_n(slot, __ATOMIC_SEQ_CST);
  if (f)
    return f;
#ifdef W32_HOST_MODEL
  (void)name;
  f = slot == &user_caps ? w32_user_display_caps : w32_user_display_format;
#else
  (void)name;
  gdi_outside_lock(user_seam_lookup);
  f = __atomic_load_n(slot, __ATOMIC_SEQ_CST);
#endif
  return f;
}
/* Private USER query: width, height, bpp, red/green/blue masks. Keep the
 * older three-value caps query as a fallback for older USER binaries. */
static int display_format(DWORD *out, int fresh) {
  static DWORD cached[6], last;
  static int valid;
  DWORD now = GetTickCount();
  if (!fresh && valid && (DWORD)(now - last) < 250) {
    w32_copy(out, cached, sizeof(cached));
    return 1;
  }
  user_query query = user_seam(&user_caps, "w32_user_display_caps"),
             format = user_seam(&user_format, "w32_user_display_format");
  DWORD v[6] = {0};
  if (!(format && format(v)) && !(query && query(v)))
    return 0;
  if (!v[0] || !v[1] || !v[2])
    return 0;
  w32_copy(cached, v, sizeof(v));
  last = now;
  valid = 1;
  w32_copy(out, v, sizeof(v));
  return 1;
}
static int display_caps(DWORD *out) {
  DWORD shown[6];
  if (!display_format(shown, 0)) return 0;
  w32_copy(out, shown, 3 * sizeof(DWORD));
  return 1;
}
void gdi_display_layout(struct w32_dib *out) {
  DWORD shown[6] = {1, 1, 32, 0, 0, 0};
  if (desktop.bpp) {
    *out = desktop;
    return;
  }
  /* A bitmap made immediately after a mode change must use that mode,
   * even when a capabilities query populated the short-lived cache. */
  (void)display_format(shown, 1);
  unsigned bpp = shown[2];
  bpp = bpp <= 1 ? 1 : bpp <= 4 ? 4 : bpp <= 8 ? 8 : bpp <= 16 ? 16 : bpp <= 24 ? 24 : 32;
  *out = (struct w32_dib){.width = shown[0], .height = shown[1], .bpp = bpp};
  if (bpp >= 16) {
    out->masks[0] = shown[3] ? shown[3] : bpp == 16 ? 0x7c00 : 0xff0000;
    out->masks[1] = shown[4] ? shown[4] : bpp == 16 ? 0x3e0 : 0xff00;
    out->masks[2] = shown[5] ? shown[5] : bpp == 16 ? 0x1f : 0xff;
  } else {
    DWORD system[256];
    gdi_system_palette(system);
    out->color_count = 1u << bpp;
    for (unsigned i = 0; i < out->color_count; i++)
      out->colors[i] = bpp == 1 ? (i ? 0xffffff : 0) : system[i];
  }
}
RECT gdi_dc_bounds(struct dc *d) {
  if (d->display) {
    if (desktop.width && desktop.height)
      return (RECT){0, 0, (LONG)desktop.width, (LONG)desktop.height};
    DWORD shown[6] = {1, 1, 32, 0, 0, 0};
    (void)display_format(shown, 0);
    return (RECT){0, 0, (LONG)shown[0], (LONG)shown[1]};
  }
  struct w32_dib *s = gdi_target_raw(d);
  return s ? (RECT){0, 0, (LONG)s->width, (LONG)s->height} : (RECT){0};
}
int W32API GetDeviceCaps(HDC h, int cap) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  struct w32_dib *s = gdi_target_raw(d);
  if (!s)
    return 0;
  if (d->printer)
    return gdi_printer_caps(d, cap);
  DWORD width = desktop.width ? desktop.width : s->width,
        height = desktop.height ? desktop.height : s->height,
        bpp = desktop.bpp ? desktop.bpp : s->bpp, shown[3];
  if (!desktop.bpp && (cap == 4 || cap == 6 || cap == 8 || cap == 10 || cap == 12 ||
                       cap == 24 || cap == 38 || cap == 104 || cap == 106 ||
                       cap == 108 || cap == 117 || cap == 118) &&
      display_caps(shown)) {
    width = shown[0];
    height = shown[1];
    bpp = shown[2];
  }
  switch (cap) {
  case 0:
    return 0x400;
  case 2:
    return 1;
  case 4:
    return (int)(width * 254 / (display_dpi()*10));
  case 6:
    return (int)(height * 254 / (display_dpi()*10));
  case 8:
    return (int)width;
  case 10:
    return (int)height;
  case 12:
    return (int)bpp;
  case 14:
    return 1;
  case 16:
  case 18:
  case 20:
  case 22:
    return -1;
  case 24:
    return bpp <= 8 ? (1 << bpp) : -1;
  case 26:
    return 0;
  case 28:
    return 0x3e;
  case 30:
    return 0x1e;
  case 32:
    return 0x7f;
  case 34:
    return 0x1ff;
  case 38:
    return bpp <= 8 ? 0xbf99 : 0xbe99;
  case 88:
  case 90:
    return (int)display_dpi();
  case 104:
    return bpp <= 8 ? 256 : 0;
  case 106:
    return bpp <= 8 ? 20 : 0;
  case 108:
    return (int)bpp;
  case 116:
    return 0; /* VBE firmware default; an EDID timing is not scanout state. */
  case 117:
    return (int)height;
  case 118:
    return (int)width;
  default:
    return 0;
  }
}
BOOL W32API GetDCOrgEx(HDC h, POINT *p) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d || !p)
    return 0;
  *p = d->screen_origin;
  return 1;
}
/* fx-hlrun: bounding-rectangle accumulation (Windows 3.1+ GDI, kept by
 * Windows 98; Wine 10.0 dlls/win32u/dc.c NtGdiSetBoundsRect and
 * NtGdiGetBoundsRect). While enabled, every drawing operation of the DC adds
 * the device rectangle it touched; SetBoundsRect(DCB_ACCUMULATE) adds a
 * logical rectangle. The rectangle is a DC attribute (SaveDC/RestoreDC keep
 * it) and is reported clipped to the DC's visible area, in logical units. */
#define DCB_RESET 1u
#define DCB_ACCUMULATE 2u
#define DCB_SET 3u
#define DCB_ENABLE 4u
#define DCB_DISABLE 8u
static void bounds_add(RECT *b, RECT r) {
  if (r.left >= r.right || r.top >= r.bottom)
    return;
  if (b->left >= b->right || b->top >= b->bottom) {
    *b = r;
    return;
  }
  if (r.left < b->left)
    b->left = r.left;
  if (r.top < b->top)
    b->top = r.top;
  if (r.right > b->right)
    b->right = r.right;
  if (r.bottom > b->bottom)
    b->bottom = r.bottom;
}
DWORD W32API SetBoundsRect(HDC h, const RECT *r, DWORD flags) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d || ((flags & DCB_ENABLE) && (flags & DCB_DISABLE)))
    return 0;
  DWORD old = (d->bounds_enabled ? DCB_ENABLE : DCB_DISABLE) |
             (d->bounds.left < d->bounds.right && d->bounds.top < d->bounds.bottom
                  ? DCB_SET
                  : DCB_RESET);
  if (flags & DCB_RESET)
    d->bounds = (RECT){0, 0, 0, 0};
  if ((flags & DCB_ACCUMULATE) && r)
    bounds_add(&d->bounds, gdi_rect(d, *r));
  if (flags & DCB_ENABLE)
    d->bounds_enabled = 1;
  if (flags & DCB_DISABLE)
    d->bounds_enabled = 0;
  return old;
}
DWORD W32API GetBoundsRect(HDC h, RECT *r, DWORD flags) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  struct w32_dib *s = gdi_target_raw(d);
  if (!d)
    return 0;
  DWORD result = 0;
  if (r) {
    RECT b = d->bounds;
    RECT area = {0, 0, s ? (LONG)s->width : 0, s ? (LONG)s->height : 0};
    if (d->has_visible) {
      RECT v = gdi_region_box(&d->visible);
      area = (RECT){v.left > area.left ? v.left : area.left, v.top > area.top ? v.top : area.top,
                    v.right < area.right ? v.right : area.right, v.bottom < area.bottom ? v.bottom : area.bottom};
    } else {
      area.left = d->origin.x > 0 ? d->origin.x : 0;
      area.top = d->origin.y > 0 ? d->origin.y : 0;
    }
    if (b.left >= b.right || b.top >= b.bottom) {
      *r = (RECT){0, 0, 0, 0};
      result = DCB_RESET;
    } else {
      if (b.left < area.left)
        b.left = area.left;
      if (b.top < area.top)
        b.top = area.top;
      if (b.right > area.right)
        b.right = area.right;
      if (b.bottom > area.bottom)
        b.bottom = area.bottom;
      POINT p[2] = {{b.left, b.top}, {b.right, b.bottom}};
      if (!gdi_transform(d, p, 2, 1))
        return 0;
      *r = (RECT){p[0].x, p[0].y, p[1].x, p[1].y};
      result = DCB_SET;
    }
  }
  if (flags & DCB_RESET)
    d->bounds = (RECT){0, 0, 0, 0};
  return result;
}
static void resident_damage(void *s, const RECT *r) { gdi_resident_damage(s,r); }
void gdi_damage_bounds(struct dc *d, RECT r) {
  if (d && d->bounds_enabled) bounds_add(&d->bounds,r);
}
static void report_written(struct dc *d, RECT r, int cpu) {
  if (!d || r.left>=r.right || r.top>=r.bottom) return;
  struct w32_dib *target=gdi_target_raw(d);
  if (cpu && target) gdi_resident_damage(target,&r);
  gdi_damage_bounds(d,r);
  if (d->written) d->written(d->opaque,&r);
  if (d->damage) d->damage(d->opaque,&r);
}
void gdi_written(struct dc *d, RECT r) { report_written(d,r,1); }
void gdi_native_written(struct dc *d, RECT r) { report_written(d,r,0); }
void gdi_span_written(struct dc *d, RECT r) {
  if (d && d->written && r.left<r.right && r.top<r.bottom) d->written(d->opaque,&r);
}
void gdi_damage(struct dc *d, RECT r) {
  struct w32_dib *target=gdi_target_raw(d);
  if (target) gdi_clip_rects(d,r,resident_damage,target);
  gdi_damage_bounds(d,r);
  /* Drawing cannot change pixels outside the DC clip. Palette changes
   * still use gdi_repaint: they can change the entire backing surface. */
  if (d && d->damage)
    gdi_clip_rects(d, r, d->damage, d->opaque);
}
void gdi_repaint(struct dc *d, RECT r) {
  struct w32_dib *s = gdi_target_raw(d);
  if (!s || !d->damage)
    return;
  if (r.left < 0)
    r.left = 0;
  if (r.top < 0)
    r.top = 0;
  if (r.right > (LONG)s->width)
    r.right = (LONG)s->width;
  if (r.bottom > (LONG)s->height)
    r.bottom = (LONG)s->height;
  if (r.left < r.right && r.top < r.bottom)
    d->damage(d->opaque, &r);
}
#define COLOR_ACCESS(Name, field, meta)                                      \
  COLORREF W32API Set##Name(HDC h, COLORREF c) {                               \
    GDI_GUARD;                                                                 \
    struct dc *d = gdi_dc(h);                                                  \
    if (!d)                                                                    \
      return CLR_INVALID;                                                      \
    if (meta && d->record) { /* f5-20B metafile DC */                        \
      int16_t v[2] = {(int16_t)(c & 0xffff), (int16_t)(c >> 16)};              \
      gdi_record(d, meta, v, 2);                                             \
    }                                                                          \
    COLORREF old = d->s.field;                                                 \
    d->s.field = c;                                                            \
    return old;                                                                \
  }                                                                            \
  COLORREF W32API Get##Name(HDC h) {                                           \
    GDI_GUARD;                                                                 \
    struct dc *d = gdi_dc(h);                                                  \
    return d ? d->s.field : CLR_INVALID;                                       \
  }
COLOR_ACCESS(BkColor, bk, 0x0201u)
COLOR_ACCESS(TextColor, text, 0x0209u)
/* fx-pointprint c36: on a metafile DC the call records (enhanced) or fails with CLR_INVALID (Windows metafile), metafile.c */
#define DC_COLOR_ACCESS(Name, field, pen)                                    \
  COLORREF W32API Set##Name(HDC h, COLORREF c) {                               \
    GDI_GUARD;                                                                 \
    struct dc *d = gdi_dc(h);                                                  \
    if (!d || gdi_record_dc_color(d, pen, c) < 0)                              \
      return CLR_INVALID;                                                      \
    COLORREF old = d->s.field;                                                 \
    d->s.field = c;                                                            \
    return old;                                                                \
  }                                                                            \
  COLORREF W32API Get##Name(HDC h) {                                           \
    GDI_GUARD;                                                                 \
    struct dc *d = gdi_dc(h);                                                  \
    return d ? d->s.field : CLR_INVALID;                                       \
  }
DC_COLOR_ACCESS(DCBrushColor, dcbrush, 0)
DC_COLOR_ACCESS(DCPenColor, dcpen, 1)
#define INT_ACCESS(Name, field, lo, hi, meta)                                \
  int W32API Set##Name(HDC h, int value) {                                     \
    GDI_GUARD;                                                                 \
    struct dc *d = gdi_dc(h);                                                  \
    if (!d || value < lo || value > hi)                                        \
      return 0;                                                                \
    if (d->record) {                                                           \
      int16_t v[1] = {(int16_t)value};                                         \
      gdi_record(d, meta, v, 1);                                             \
    }                                                                          \
    int old = d->s.field;                                                      \
    d->s.field = value;                                                        \
    return old;                                                                \
  }                                                                            \
  int W32API Get##Name(HDC h) {                                                \
    GDI_GUARD;                                                                 \
    struct dc *d = gdi_dc(h);                                                  \
    return d ? d->s.field : 0;                                                 \
  }
INT_ACCESS(BkMode, bk_mode, 1, 2, 0x0102u)
INT_ACCESS(ROP2, rop2, 1, 16, 0x0104u)
INT_ACCESS(StretchBltMode, stretch, 1, 4, 0x0107u)
INT_ACCESS(PolyFillMode, fill, 1, 2, 0x0106u)
int W32API GetMapMode(HDC h) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  return d ? ((d->s.layout & 1) && d->s.map == 1 ? 8 : d->s.map) : 0;
}
int W32API SetMapMode(HDC h, int mode) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d || mode < 1 || mode > 8)
    return 0;
  if (d->record) {
    int16_t v[1] = {(int16_t)mode};
    gdi_record(d, 0x0103u, v, 1);
  }
  int old = d->s.map;
  d->s.map = mode;
  if (mode <= MM_TWIPS) {
    static const int units[] = {1, 1, 254, 2540, 100, 1000, 1440};
    int u = units[mode];
    d->s.window_ext = (SIZE){u, u};
    d->s.viewport_ext =
        (SIZE){mode == MM_TEXT ? 1 : 96, mode == MM_TEXT ? 1 : -96};
  }
  return old;
}
static void isotropic(struct dc *d) {
  if (d->s.map != MM_ISOTROPIC)
    return;
  int64_t wx = d->s.window_ext.cx, wy = d->s.window_ext.cy,
          vx = d->s.viewport_ext.cx, vy = d->s.viewport_ext.cy;
  int sx = vx < 0 ? -1 : 1, sy = vy < 0 ? -1 : 1;
  if (wx < 0)
    wx = -wx;
  if (wy < 0)
    wy = -wy;
  if (vx < 0)
    vx = -vx;
  if (vy < 0)
    vy = -vy;
  if (vx * wy > vy * wx)
    d->s.viewport_ext.cx = (LONG)(sx * (vy * wx / wy));
  else
    d->s.viewport_ext.cy = (LONG)(sy * (vx * wy / wx));
  if (!d->s.viewport_ext.cx)
    d->s.viewport_ext.cx = sx;
  if (!d->s.viewport_ext.cy)
    d->s.viewport_ext.cy = sy;
}
#define POINT_ACCESS(Name, field, meta)                                      \
  BOOL W32API Set##Name##Ex(HDC h, int x, int y, POINT *old) {                 \
    GDI_GUARD;                                                                 \
    struct dc *d = gdi_dc(h);                                                  \
    if (!d || x < -GDI_LIMIT || x > GDI_LIMIT || y < -GDI_LIMIT ||             \
        y > GDI_LIMIT)                                                         \
      return 0;                                                                \
    if (meta && d->record) {                                                 \
      int16_t v[2] = {(int16_t)y, (int16_t)x};                                 \
      gdi_record(d, meta, v, 2);                                             \
    }                                                                          \
    if (old)                                                                   \
      *old = d->s.field;                                                       \
    d->s.field = (POINT){x, y};                                                \
    return 1;                                                                  \
  }                                                                            \
  BOOL W32API Get##Name##Ex(HDC h, POINT *p) {                                 \
    GDI_GUARD;                                                                 \
    struct dc *d = gdi_dc(h);                                                  \
    if (!d || !p)                                                              \
      return 0;                                                                \
    *p = d->s.field;                                                           \
    return 1;                                                                  \
  }
POINT_ACCESS(ViewportOrg, viewport_org, 0x020du)
POINT_ACCESS(WindowOrg, window_org, 0x020bu)
POINT_ACCESS(BrushOrg, brush_org, 0)
#define SIZE_ACCESS(Name, field, meta)                                       \
  BOOL W32API Set##Name##Ex(HDC h, int x, int y, SIZE *old) {                  \
    GDI_GUARD;                                                                 \
    struct dc *d = gdi_dc(h);                                                  \
    if (!d || !x || !y || x < -GDI_LIMIT || x > GDI_LIMIT || y < -GDI_LIMIT || \
        y > GDI_LIMIT)                                                         \
      return 0;                                                                \
    if (d->record) {                                                           \
      int16_t v[2] = {(int16_t)y, (int16_t)x};                                 \
      gdi_record(d, meta, v, 2);                                             \
    }                                                                          \
    if (old)                                                                   \
      *old = d->s.field;                                                       \
    if (d->s.map >= MM_ISOTROPIC) {                                            \
      d->s.field = (SIZE){x, y};                                               \
      isotropic(d);                                                            \
    }                                                                          \
    return 1;                                                                  \
  }                                                                            \
  BOOL W32API Get##Name##Ex(HDC h, SIZE *p) {                                  \
    GDI_GUARD;                                                                 \
    struct dc *d = gdi_dc(h);                                                  \
    if (!d || !p)                                                              \
      return 0;                                                                \
    *p = d->s.field;                                                           \
    return 1;                                                                  \
  }
SIZE_ACCESS(ViewportExt, viewport_ext, 0x020eu)
SIZE_ACCESS(WindowExt, window_ext, 0x020cu)
/* fx-inst-sysfacts round 2: world transforms (Windows 98/NT GDI;
 * Microsoft "SetGraphicsMode", "SetWorldTransform", "ModifyWorldTransform";
 * semantics after Wine 10.0 dlls/win32u/dc.c set_graphics_mode,
 * NtGdiGetTransform 0x203 and dlls/win32u/mapping.c
 * NtGdiModifyWorldTransform/combine_transform). Floats are converted by
 * their IEEE 754 bits: GDI32 is built without the x87 FPU. */
#define XF_ONE 65536LL
static int float_fixed(uint32_t bits, int64_t *out) {
  int exponent = (int)((bits >> 23) & 255);
  int64_t mantissa = (int64_t)(bits & 0x7fffffu) | 0x800000;
  if (exponent == 255)
    return 0;                                   /* infinity or NaN */
  if (!exponent) {
    *out = 0;                                   /* zero and denormals */
    return 1;
  }
  int shift = exponent - 134;                   /* 2^(e-127-23) in 16.16 */
  int64_t v;
  if (shift >= 0) {
    if (shift > 38)
      return 0;
    v = mantissa << shift;
  } else
    v = -shift >= 63 ? 0 : mantissa >> -shift;
  *out = (bits >> 31) ? -v : v;
  return 1;
}
static uint32_t fixed_float(int64_t v) {
  if (!v)
    return 0;
  uint32_t sign = v < 0 ? 0x80000000u : 0;
  uint64_t a = v < 0 ? (uint64_t)-v : (uint64_t)v;
  int top = 63;
  while (!(a >> top))
    top--;
  uint64_t mantissa = top > 23 ? a >> (top - 23) : a << (23 - top);
  return sign | (uint32_t)(top - 16 + 127) << 23 | (uint32_t)(mantissa & 0x7fffffu);
}
static const uint32_t xform_identity_bits[6] = {0x3f800000u, 0, 0, 0x3f800000u, 0, 0};
static void world_identity(struct dc *d) {
  d->s.world = 0;
  for (int i = 0; i < 6; i++)
    d->s.xform_bits[i] = xform_identity_bits[i];
  d->s.xform[0] = d->s.xform[3] = XF_ONE;
  d->s.xform[1] = d->s.xform[2] = d->s.xform[4] = d->s.xform[5] = 0;
}
static int world_store(struct dc *d, const int64_t m[6]) {
  for (int i = 0; i < 6; i++) {
    d->s.xform[i] = m[i];
    d->s.xform_bits[i] = fixed_float(m[i]);
  }
  d->s.world = !(m[0] == XF_ONE && m[3] == XF_ONE && !m[1] && !m[2] && !m[4] && !m[5]);
  return 1;
}
/* result = a * b (Wine combine_transform); 16.16 operands. */
static int combine(int64_t r[6], const int64_t a[6], const int64_t b[6]) {
  int64_t t[6];
  t[0] = (a[0] * b[0] + a[1] * b[2]) / XF_ONE;
  t[1] = (a[0] * b[1] + a[1] * b[3]) / XF_ONE;
  t[2] = (a[2] * b[0] + a[3] * b[2]) / XF_ONE;
  t[3] = (a[2] * b[1] + a[3] * b[3]) / XF_ONE;
  t[4] = (a[4] * b[0] + a[5] * b[2]) / XF_ONE + b[4];
  t[5] = (a[4] * b[1] + a[5] * b[3]) / XF_ONE + b[5];
  for (int i = 0; i < 6; i++)
    r[i] = t[i];
  return 1;
}
static int world_point(const struct dc *d, POINT p, int reverse, POINT *out) {
  const int64_t *m = d->s.xform;
  int64_t x, y;
  if (!reverse) {
    x = ((int64_t)p.x * m[0] + (int64_t)p.y * m[2] + m[4]) / XF_ONE;
    y = ((int64_t)p.x * m[1] + (int64_t)p.y * m[3] + m[5]) / XF_ONE;
  } else {
    int64_t det = (m[0] * m[3] - m[1] * m[2]) / XF_ONE;  /* 16.16 */
    if (!det)
      return 0;
    int64_t X = (int64_t)p.x * XF_ONE - m[4], Y = (int64_t)p.y * XF_ONE - m[5];
    x = (X * m[3] - Y * m[2]) / XF_ONE / det;
    y = (Y * m[0] - X * m[1]) / XF_ONE / det;
  }
  if (x < -GDI_LIMIT || x > GDI_LIMIT || y < -GDI_LIMIT || y > GDI_LIMIT)
    return 0;
  *out = (POINT){(LONG)x, (LONG)y};
  return 1;
}
int W32API GetGraphicsMode(HDC h) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  return d ? (d->s.graphics_mode ? d->s.graphics_mode : 1) : 0;
}
int W32API SetGraphicsMode(HDC h, int mode) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d)
    return 0;
  int previous = d->s.graphics_mode ? d->s.graphics_mode : 1;
  if (mode == previous)
    return previous;
  if (mode <= 0 || mode > 2)              /* GM_COMPATIBLE 1, GM_ADVANCED 2 (GM_LAST) */
    return 0;
  /* As Windows (Wine set_graphics_mode): returning to GM_COMPATIBLE does
   * not reset the world transform. */
  d->s.graphics_mode = mode;
  return previous;
}
BOOL W32API GetWorldTransform(HDC h, uint32_t *xform) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d || !xform)
    return 0;
  for (int i = 0; i < 6; i++)
    xform[i] = d->s.world || d->s.xform_bits[0] ? d->s.xform_bits[i] : xform_identity_bits[i];
  return 1;
}
static BOOL modify_world(HDC h, const uint32_t *xform, DWORD mode) {
  if (!xform && mode != 1)
    return 0;
  struct dc *d = gdi_dc(h);
  if (!d)
    return 0;
  int64_t m[6], current[6];
  if (mode == 1) {                         /* MWT_IDENTITY */
    world_identity(d);
    return 1;
  }
  for (int i = 0; i < 6; i++)
    if (!float_fixed(xform[i], &m[i]))
      return 0;
  for (int i = 0; i < 6; i++)
    current[i] = d->s.world || d->s.xform_bits[0] ? d->s.xform[i] : (i == 0 || i == 3 ? XF_ONE : 0);
  switch (mode) {
  case 2:                                  /* MWT_LEFTMULTIPLY: xform * world */
    return combine(m, m, current) && world_store(d, m);
  case 3:                                  /* MWT_RIGHTMULTIPLY: world * xform */
    return combine(m, current, m) && world_store(d, m);
  case 4:                                  /* MWT_SET (SetWorldTransform) */
    if (d->s.graphics_mode != 2 || m[0] * m[3] == m[1] * m[2])
      return 0;
    world_store(d, m);
    for (int i = 0; i < 6; i++)
      d->s.xform_bits[i] = xform[i];      /* the caller's exact values */
    return 1;
  }
  return 0;
}
/* MWT_SET (4) is Wine's internal mode for SetWorldTransform only. */
BOOL W32API ModifyWorldTransform(HDC h, const uint32_t *xform, DWORD mode) {
  GDI_GUARD;
  return mode >= 1 && mode <= 3 ? modify_world(h, xform, mode) : 0;
}
BOOL W32API SetWorldTransform(HDC h, const uint32_t *xform) {
  GDI_GUARD;
  return xform ? modify_world(h, xform, 4) : 0;
}
DWORD W32API SetLayout(HDC h, DWORD layout) {
  GDI_GUARD;
  struct dc *d=gdi_dc(h);
  if (!d) return 0xffffffffu;
  DWORD previous=d->s.layout;
  d->s.layout=layout;
  return previous;
}
static int transform_one(struct dc *d, POINT p, int reverse, POINT *out,
                         int buffer) {
  int rtl=(d->s.layout & 1)!=0;
  int64_t mirror=rtl ? (int64_t)gdi_dc_bounds(d).right-1 : 0;
  if (reverse && rtl) p.x=(LONG)(mirror-p.x);
  if (d->s.world && !reverse && !world_point(d, p, 0, &p))
    return 0;
  POINT a = reverse ? d->s.viewport_org : d->s.window_org,
        b = reverse ? d->s.window_org : d->s.viewport_org;
  SIZE from = reverse ? d->s.viewport_ext : d->s.window_ext,
       to = reverse ? d->s.window_ext : d->s.viewport_ext;
  int64_t ox = buffer ? d->origin.x : 0, oy = buffer ? d->origin.y : 0;
  int64_t x = ((int64_t)p.x - a.x - (reverse ? ox : 0)) * to.cx / from.cx +
              b.x + (reverse ? 0 : ox),
          y = ((int64_t)p.y - a.y - (reverse ? oy : 0)) * to.cy / from.cy +
              b.y + (reverse ? 0 : oy);
  if (!reverse && rtl) x=mirror-x;
  if (x < -GDI_LIMIT || x > GDI_LIMIT || y < -GDI_LIMIT || y > GDI_LIMIT)
    return 0;
  *out = (POINT){(LONG)x, (LONG)y};
  if (d->s.world && reverse)
    return world_point(d, *out, 1, out);
  return 1;
}
static int map_points(struct dc *d, POINT *p, int count, int reverse,
                      int buffer) {
  if (!d || !p || count < 0 || count > 65536)
    return 0;
  POINT temp;
  for (int i = 0; i < count; i++)
    if (!transform_one(d, p[i], reverse, &temp, buffer))
      return 0;
  for (int i = 0; i < count; i++) {
    transform_one(d, p[i], reverse, &temp, buffer);
    p[i] = temp;
  }
  return 1;
}
int gdi_transform(struct dc *d, POINT *p, int count, int reverse) {
  return map_points(d, p, count, reverse, 1);
}
BOOL W32API LPtoDP(HDC h, POINT *p, int n) {
  GDI_GUARD;
  return map_points(gdi_dc(h), p, n, 0, 0);
}
BOOL W32API DPtoLP(HDC h, POINT *p, int n) {
  GDI_GUARD;
  return map_points(gdi_dc(h), p, n, 1, 0);
}
RECT gdi_rect(struct dc *d, RECT r) {
  POINT p[2] = {{r.left, r.top}, {r.right, r.bottom}};
  if (!gdi_transform(d, p, 2, 0))
    return (RECT){0};
  if (d->s.layout & 1) { p[0].x++; p[1].x++; }
  return (RECT){
      p[0].x < p[1].x ? p[0].x : p[1].x, p[0].y < p[1].y ? p[0].y : p[1].y,
      p[0].x > p[1].x ? p[0].x : p[1].x, p[0].y > p[1].y ? p[0].y : p[1].y};
}

/* fx-w32exports: Windows 9x GDI32 exports SetObjectOwner, which hands a GDI
 * object to another 16-bit task. CiukiOS objects belong to their process;
 * Wine 10.0 dlls/gdi32/objects.c SetObjectOwner likewise does nothing. */
void W32API SetObjectOwner(void *object, void *owner) {
  (void)object;
  (void)owner;
}
