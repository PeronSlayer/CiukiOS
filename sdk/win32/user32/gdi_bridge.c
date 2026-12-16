/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Adapter to f5-10B's published w32_gdi_surface_dc boundary. No engine copy. */
#include "internal.h"
#include "../../../apps/libdeskui/dibparse.h"
extern HANDLE W32API GetModuleHandleA(const char *);
extern HANDLE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HANDLE, const char *);
/* Identical ABI to f5-10B w32/gdi32.h; isolate its DWORD GDI handles from
 * USER's pointer-sized host model typedefs. Actual PE32 handles are 32-bit. */
struct gdi_dib {
  uint8_t *bits;
  DWORD width, height, pitch, size, bpp, top_down, masks[3], colors[256],
      color_count;
};
#ifndef W32_HOST_MODEL
_Static_assert(sizeof(struct gdi_dib) == 1068, "f5-10B DIB ABI");
#endif
struct bitmap_info {
  DWORD size;
  LONG width, height;
  uint16_t planes, bpp;
  DWORD compression, bytes;
  LONG xppm, yppm;
  DWORD colors, important;
};
struct bitmap {
  LONG type, width, height, pitch;
  uint16_t planes, bpp;
  void *bits;
};
struct region_header {
  DWORD size, type, count, bytes;
  RECT bounds;
};
static struct {
  DWORD(W32API *surface_dc)(const struct gdi_dib *, POINT,
                            void (*)(void *, const RECT *), void *);
  BOOL(W32API *surface_write_hook)(DWORD, void (*)(void *, const RECT *));
  BOOL(W32API *window_pixel_format)(DWORD, int *);
  BOOL(W32API *visible)(DWORD, DWORD);
  DWORD(W32API *rect_region)(int, int, int, int);
  int(W32API *combine)(DWORD, DWORD, DWORD, int);
  DWORD(W32API *region_data)(DWORD, DWORD, void *);
  BOOL(W32API *delete_object)(DWORD);
  BOOL(W32API *delete_dc)(DWORD);
  DWORD(W32API *select)(DWORD, DWORD);
  BOOL(W32API *patblt)(DWORD, int, int, int, int, DWORD);
  DWORD(W32API *brush)(DWORD);
  DWORD(W32API *dib_section)(DWORD, const void *, UINT, void **, HANDLE, DWORD);
  DWORD(W32API *bitmap)(int, int, UINT, UINT, const void *);
  int(W32API *object)(DWORD, int, void *);
  int(W32API *get_dibits)(DWORD, DWORD, UINT, UINT, void *, void *, UINT);
  BOOL(W32API *icon)(DWORD, int, int, int, int, DWORD, DWORD);
  int(W32API *set_dibits)(DWORD, DWORD, UINT, UINT, const void *, const void *, UINT);
  DWORD(W32API *compatible_dc)(DWORD);
  BOOL(W32API *stretch)(DWORD, int, int, int, int, DWORD, int, int, int, int, DWORD);
  void(W32API *palette_hook)(void (*)(void *, DWORD, UINT), void *);
  BOOL(W32API *bind_surface)(DWORD, const struct gdi_dib *);
  BOOL(W32API *move_surface)(const struct gdi_dib *, const struct gdi_dib *);
  BOOL(W32API *copy_surface)(const struct gdi_dib *, const struct gdi_dib *, const RECT *);
  BOOL(W32API *surface_transaction)(BOOL (*)(void *), void *);
  BOOL(W32API *resident_surface)(const void *, u32_resident_call, void *);
} g;
typedef BOOL(W32API *output_sink)(void(W32API *)(const void *),const void *,DWORD);
static output_sink volatile defer_output;
BOOL u32_gdi_defer_output(void(W32API *emit)(const void *),const void *data,DWORD size) {
  output_sink hook=__atomic_load_n(&defer_output,__ATOMIC_ACQUIRE);
  return hook && hook(emit,data,size);
}
/* Only USER-owned, non-dispatching staging actions enter here. Synthetic
 * adapters without a GDI engine serialize their own drawing. The production
 * adapter resolves this seam before it installs any window DC callbacks. */
BOOL u32_gdi_transaction(BOOL (*action)(void *), void *opaque) {
  return g.surface_transaction ? g.surface_transaction(action,opaque) : action(opaque);
}
/* fx-hlplay round 2: a USER surface as GDI's DIB layout (XRGB8888 window
 * surfaces, the RGB565 or, round 4, XRGB1555 screen surface of a 16-bit
 * lease). */
static struct gdi_dib surface_dib(const struct u32_surface *s) {
  BOOL rgb565 = s->format == U32_SURFACE_RGB565, x555 = s->format == U32_SURFACE_XRGB1555;
  return (struct gdi_dib){.bits = s->pixels,
                          .width = s->width,
                          .height = s->height,
                          .pitch = s->pitch,
                          /* Views can start inside a row. Include the last
                           * pixel, not a trailing full stride that could
                           * falsely overlap an adjacent allocation. */
                          .size = s->height ? (s->height-1)*s->pitch+
                              s->width*(rgb565 || x555 ? 2u : 4u) : 0,
                          .bpp = rgb565 || x555 ? 16 : 32,
                          .top_down = 1,
                          .masks = {rgb565 ? 0xf800 : x555 ? 0x7c00 : 0xff0000,
                                    rgb565 ? 0x7e0 : x555 ? 0x3e0 : 0xff00,
                                    rgb565 || x555 ? 0x1f : 0xff}};
}
BOOL u32_gdi_resident_surface(const struct u32_surface *s, u32_resident_call call, void *opaque) {
  if (!g.resident_surface) return 0;
  struct gdi_dib dib=surface_dib(s);
  return g.resident_surface(&dib,call,opaque);
}
struct binding {
  DWORD dc;
  struct u32_window *window; /* stable slot; DCs close before window destruction/reuse */
  struct u32_region touched;
  DWORD since; /* fx-hlplay: tick of the first unpublished drawing */
};
static struct binding bindings[64];
/* fx-hlplay: GDI records damage under its own lock on the drawing thread
 * while USER may harvest a held DC's damage from another thread under the
 * USER lock; this innermost lock covers the touched rectangles only. */
static volatile LONG bindings_lock;
static volatile LONG held_pending;
static void bindings_enter(void) {
  while (__sync_lock_test_and_set(&bindings_lock, 1))
    /* The presenter can outrank the GDI writer holding this lock. Sleep
     * gives that writer CPU time; a high-priority pure spin cannot. */
    u32_backend.pause(1);
}
static void bindings_leave(void) { __sync_lock_release(&bindings_lock); }
#ifdef W32_HOST_MODEL
/* Test scheduler: preempt a writer at this real lock, without substituting
 * either the lock or the presenter's acquisition path. */
void u32_host_bindings_hold(void (*preempt)(void)) {
  bindings_enter();preempt();bindings_leave();
}
#endif
static void written(void *opaque, const RECT *r) {
  struct binding *b = opaque;
  (void)r;
  /* The common post-write callback runs inside GDI's drawing lock, for
   * every clipped write, including temporary nonclient/band DCs. Never
   * acquire USER here: another thread may own it while waiting for GDI.
   * Preserve the write's tick even if USER cannot harvest until later. */
  if (b->window) {
    DWORD now=u32_ticks();
    __atomic_store_n(&b->window->paint_write_at,now ? now : 1u,__ATOMIC_RELEASE);
  }
}
static void damage(void *opaque, const RECT *r) {
  struct binding *b = opaque;
  bindings_enter();
  if (!b->touched.n)
    b->since = u32_ticks();
  u32_region_add(&b->touched, *r);
  bindings_leave();
  __atomic_store_n(&held_pending, 1, __ATOMIC_RELEASE);
}
static DWORD region(const RECT *r, UINT n) {
  DWORD all = g.rect_region(0, 0, 0, 0);
  if (!all)
    return 0;
  for (UINT i = 0; i < n; i++) {
    DWORD one = g.rect_region(r[i].left, r[i].top, r[i].right, r[i].bottom);
    if (!one || !g.combine(all, all, one, 2)) {
      if (one)
        g.delete_object(one);
      g.delete_object(all);
      return 0;
    }
    g.delete_object(one);
  }
  return all;
}
static HDC acquire(const struct u32_surface *s, POINT origin, const RECT *r,
                   UINT n, const RECT *exclude, UINT excludes) {
  if (!s || !s->pixels) return 0;
  struct binding *b = 0;
  for (UINT i = 0; i < 64; i++)
    if (!bindings[i].dc) {
      b = &bindings[i];
      break;
    }
  if (!b)
    return 0;
  struct gdi_dib dib = surface_dib(s);
  DWORD clip = region(r, n);
  if (!clip)
    return 0;
  for (UINT i = 0; i < excludes; i++) {
    DWORD one = g.rect_region(exclude[i].left, exclude[i].top, exclude[i].right,
                              exclude[i].bottom);
    if (!one || !g.combine(clip, clip, one, 4)) {
      if (one)
        g.delete_object(one);
      g.delete_object(clip);
      return 0;
    }
    g.delete_object(one);
  }
  b->touched.n = 0;
  b->window = 0;
  b->dc = g.surface_dc(&dib, origin, damage, b);
  if (!b->dc || !g.surface_write_hook(b->dc,written) || !g.visible(b->dc, clip)) {
    if (b->dc)
      g.delete_dc(b->dc);
    b->dc = 0;
  }
  g.delete_object(clip);
  return (HDC)(uintptr_t)b->dc;
}
/* All USER window surfaces enter GDI here, whether the caller needs a
 * client DC or an internal band. Ownership is independent of origin and
 * survives surface moves/retargets. Clipboard/memory DCs have no owner. */
HDC u32_window_dc(struct u32_window *w, const struct u32_surface *s, POINT origin,
                  const RECT *r, UINT n, const RECT *exclude, UINT excludes) {
  HDC dc=u32_gdi->acquire(s,origin,r,n,exclude,excludes);
  if (dc && u32_gdi_tracks_writes())
    for (UINT i=0;i<64;i++) if (bindings[i].dc==U32_PTR(dc)) {
      bindings[i].window=w;
      break;
    }
  return dc;
}
BOOL u32_gdi_tracks_writes(void) {
  return u32_gdi && u32_gdi->acquire==acquire;
}
static UINT release(HDC dc, RECT *out, UINT cap) {
  for (UINT i = 0; i < 64; i++)
    if (bindings[i].dc == U32_PTR(dc)) {
      struct binding *b = &bindings[i];
      bindings_enter();
      UINT count = b->touched.n;
      if (count > cap) {
        bindings_leave();
        return count;
      }
      for (UINT j = 0; j < count; j++)
        out[j] = b->touched.r[j];
      b->touched.n = 0;
      bindings_leave();
      g.delete_dc(b->dc);
      b->dc = 0;
      return count;
    }
  return 0;
}
/* fx-hlplay (v5): what a DC USER still holds has drawn so far, taken out of
 * it once that drawing is MIN_AGE ms old; the DC stays valid. Wine 10.0
 * win32u/dce.c window_surface_flush publishes and resets a surface's bounds
 * the same way while the program keeps its DC (a CS_OWNDC window, Quake's
 * and SciTech MGL's windowed DC held for the whole session). */
static UINT touched(HDC dc, RECT *out, UINT cap, DWORD min_age) {
  for (UINT i = 0; i < 64; i++)
    if (bindings[i].dc == U32_PTR(dc)) {
      struct binding *b = &bindings[i];
      bindings_enter();
      UINT count = b->touched.n;
      if (!count || count > cap || (DWORD)(u32_ticks() - b->since) < min_age) {
        bindings_leave();
        return count > cap ? count : 0;
      }
      for (UINT j = 0; j < count; j++)
        out[j] = b->touched.r[j];
      b->touched.n = 0;
      bindings_leave();
      return count;
    }
  return 0;
}
/* fx-hlplay: GDI's post-unlock hook (w32_gdi_unlock_hook). Cheap unless a
 * window DC drew since the last publication. */
static void W32API drawn(void) {
  if (!__atomic_load_n(&held_pending, __ATOMIC_ACQUIRE))
    return;
  __atomic_store_n(&held_pending, 0, __ATOMIC_RELEASE);
  if (!u32_held_drawn())
    __atomic_store_n(&held_pending, 1, __ATOMIC_RELEASE);
}
static BOOL W32API diagnostic(const char *line,const char *phase) {
  if (!line && phase && !__builtin_strcmp(phase,"paint-active")) {
#ifdef W32_HOST_MODEL
    /* Historical comparison fixtures can omit the metrics unit. */
    extern volatile DWORD u32_paint_active __attribute__((weak));
    if (!&u32_paint_active) return 0;
#else
    extern volatile DWORD u32_paint_active;
#endif
    return __atomic_load_n(&u32_paint_active,__ATOMIC_ACQUIRE)!=0;
  }
  return u32_gdi_diagnostic(line,phase);
}
static BOOL fill(HDC dc, const RECT *r, HBRUSH brush) {
  DWORD temporary = 0, h = U32_PTR(brush);
  if (h && h <= 29) {
    temporary = g.brush(GetSysColor(h - 1));
    h = temporary;
  }
  if (!h)
    return 0;
  DWORD old = g.select(U32_PTR(dc), h);
  BOOL ok = g.patblt(U32_PTR(dc), r->left, r->top, r->right - r->left,
                     r->bottom - r->top, 0x00f00021);
  if (old)
    g.select(U32_PTR(dc), old);
  if (temporary)
    g.delete_object(temporary);
  return ok;
}
static HANDLE create_bitmap(const struct u32_surface *s) {
  struct bitmap_info info = {.size = 40,
                             .width = s->width,
                             .height = -(LONG)s->height,
                             .planes = 1,
                             .bpp = 32};
  void *bits = 0;
  DWORD h = g.dib_section(0, &info, 0, &bits, 0, 0);
  if (h && bits)
    for (UINT y = 0; y < s->height; y++)
      w32_copy((uint8_t *)bits + y * s->width * 4,
               (uint8_t *)s->pixels + y * s->pitch, s->width * 4);
  return (HANDLE)(uintptr_t)h;
}
static BOOL bitmap_view(HANDLE h, struct u32_surface *s, BOOL release) {
  if (release) {
    if (!s)
      return g.delete_object(U32_PTR(h));
    if (s->fd == -2)
      u32_free(s->pixels);
    w32_fill(s, 0, sizeof(*s));
    return 1;
  }
  struct bitmap b = {0};
  if (!s || g.object(U32_PTR(h), sizeof(b), &b) != sizeof(b) || b.width <= 0 ||
      b.height <= 0 || b.width > 2048 || b.height > 2048)
    return 0;
  DWORD bytes = (DWORD)b.width * b.height * 4;
  void *pixels = u32_alloc(bytes);
  if (!pixels)
    return 0;
  struct bitmap_info info = {.size = 40,
                             .width = b.width,
                             .height = -b.height,
                             .planes = 1,
                             .bpp = 32};
  if (g.get_dibits(0, U32_PTR(h), 0, b.height, pixels, &info, 0) != b.height) {
    u32_free(pixels);
    return 0;
  }
  *s = (struct u32_surface){pixels, b.width, b.height, b.width * 4, 1, -2};
  return 1;
}
static BOOL icon(HDC dc, int x, int y, int width, int height,
                 const DWORD *pixels, const uint8_t *and, UINT size,
                 UINT flags) {
  if (size != 32 || flags & ~0xf || !(flags & 3))
    return 0;
  struct u32_surface s = {(void *)pixels, 32, 32, 128, 1, -1};
  DWORD color = U32_PTR(create_bitmap(&s));
  uint8_t mask[128];
  w32_fill(mask, 0, 128);
  for (UINT p = 0; p < 1024; p++)
    if (and[p])
      mask[p / 8] |= 128 >> (p & 7);
  DWORD mono = g.bitmap(32, 32, 1, 1, mask);
  BOOL ok = 0;
  if (color && mono) {
    if ((flags & 3) == 3) ok = g.icon(U32_PTR(dc), x, y, width, height, color, mono);
    else {
      DWORD source = g.compatible_dc(0);
      if (source) {
        DWORD old = g.select(source, flags & 2 ? color : mono);
        ok = old && g.stretch(U32_PTR(dc), x, y, width, height, source, 0, 0, 32, 32, 0x00cc0020);
        if (old) g.select(source, old);
        g.delete_dc(source);
      }
    }
  }
  if (mono)
    g.delete_object(mono);
  if (color)
    g.delete_object(color);
  return ok;
}
static UINT rects(HRGN handle, RECT *out, UINT cap) {
  DWORD size = g.region_data(U32_PTR(handle), 0, 0);
  if (size < sizeof(struct region_header))
    return UINT32_MAX;
  uint8_t *data = u32_alloc(size);
  if (!data)
    return UINT32_MAX;
  if (g.region_data(U32_PTR(handle), size, data) != size) {
    u32_free(data);
    return UINT32_MAX;
  }
  struct region_header *header = (void *)data;
  UINT count = header->count;
  if (header->size != sizeof(*header) ||
      sizeof(*header) + (uint64_t)count * sizeof(RECT) > size) {
    u32_free(data);
    return UINT32_MAX;
  }
  if (count <= cap)
    w32_copy(out, data + sizeof(*header), count * sizeof(RECT));
  u32_free(data);
  return count;
}
static BOOL set_region(HRGN handle, const RECT *r, UINT n) {
  DWORD source = region(r, n);
  if (!source)
    return 0;
  BOOL ok = g.combine(U32_PTR(handle), source, 0, 5) != 0;
  g.delete_object(source);
  return ok;
}
static BOOL window_pixel_format(HDC dc, int *slot) {
  return g.window_pixel_format(U32_PTR(dc),slot);
}
static BOOL visible(HDC dc, const RECT *r, UINT n) {
  for (UINT i = 0; i < 64; i++)
    if (bindings[i].dc && bindings[i].dc == U32_PTR(dc)) {
      DWORD clip = region(r, n);
      if (!clip)
        return 0;
      BOOL ok = g.visible(bindings[i].dc, clip);
      g.delete_object(clip);
      return ok;
    }
  return 0;
}
/* fx-wormsauto: a DC a program still holds when its window is resized
 * draws into the new surface (f5-10B w32_gdi_bind_surface), as a Windows DC
 * keeps working across a SetWindowPos of its window. */
static BOOL retarget(HDC dc, const struct u32_surface *s) {
  if (!g.bind_surface || !s || !s->pixels)
    return 0;
  for (UINT i = 0; i < 64; i++)
    if (bindings[i].dc && bindings[i].dc == U32_PTR(dc)) {
      struct gdi_dib dib = surface_dib(s);
      return g.bind_surface(bindings[i].dc, &dib);
    }
  return 0;
}
/* fx-hlplay round 2 (v6): see w32_gdi_move_surface. */
static BOOL move(const struct u32_surface *from, const struct u32_surface *to) {
  if (!g.move_surface || !from || !to || !from->pixels || !to->pixels)
    return 0;
  struct gdi_dib a = surface_dib(from), b = surface_dib(to);
  return g.move_surface(&a, &b);
}
/* fx-hlplay round 3 (v7): see w32_gdi_copy_surface. */
static BOOL copy(const struct u32_surface *from, const struct u32_surface *to, const RECT *r) {
  if (!g.copy_surface || !from || !to || !r || !from->pixels || !to->pixels)
    return 0;
  struct gdi_dib a = surface_dib(from), b = surface_dib(to);
  return g.copy_surface(&a, &b, r);
}
static const struct u32_gdi adapter = {7,          acquire,     release,
                                       fill,       icon,        rects,
                                       set_region, bitmap_view, create_bitmap, window_pixel_format,
                                       visible,    retarget,    touched,     move,
                                       copy};
/* CF_BITMAP synthesised from CF_DIB (Microsoft GetClipboardData/CreateDIBitmap):
 * the DIB's depth, colour table, BI_BITFIELDS masks and orientation are
 * converted by the gdi32 engine into a display-compatible bitmap. The USER
 * desktop is XRGB8888, so the result is a 32-bpp top-down GDI bitmap. */
HANDLE u32_dib_bitmap(const void *data, DWORD bytes) {
  u32_gdi_ensure();
  struct dib_layout d;
  const uint8_t *p=data;
  if (!g.set_dibits || !dib_layout_read(data,bytes,0,&d) || d.width>2048 || d.height>2048 ||
      !dib_pixels_valid(&d,p+d.offset,bytes-d.offset)) return 0;
  /* A packed RLE DIB with zero biSizeImage can still be bounded by the
   * clipboard block. Give GDI a private header carrying that real bound. */
  uint8_t header[124+256*4];
  const void *source=data;
  if ((d.compression==1 || d.compression==2) && !d.image_bytes) {
    if (d.offset>sizeof(header)) return 0;
    w32_copy(header,data,d.offset); w32_put32(header+20,bytes-d.offset); source=header;
  }
  UINT lines=d.height;
  struct bitmap_info info = {.size = 40,
                             .width = (LONG)d.width,
                             .height = -(LONG)lines,
                             .planes = 1,
                             .bpp = 32};
  void *bits = 0;
  DWORD h = g.dib_section(0, &info, 0, &bits, 0, 0);
  if (!h || !bits) {
    if (h)
      g.delete_object(h);
    return 0;
  }
  if (g.set_dibits(0, h, 0, lines, p + d.offset, source, 0) != (int)lines) {
    g.delete_object(h);
    return 0;
  }
  return (HANDLE)(uintptr_t)h;
}
/* gdi32 reports palette realisation while holding its own lock, and USER
 * calls into gdi32 under the USER lock: taking the USER lock here could
 * deadlock (lock-order inversion). The callback therefore only appends to a
 * single-producer ring (producers are serialised by the gdi32 lock) that
 * USER drains under its own lock before any queue is examined. */
#define PALETTE_EVENTS 16u
static struct {
  DWORD dc;
  UINT message;
} palette_events[PALETTE_EVENTS];
static DWORD palette_head, palette_tail, palette_overflow;
static void palette_notify(void *opaque, DWORD dc, UINT message) {
  (void)opaque;
  DWORD tail = __atomic_load_n(&palette_tail, __ATOMIC_RELAXED);
  if (tail - __atomic_load_n(&palette_head, __ATOMIC_ACQUIRE) >=
      PALETTE_EVENTS) {
    __atomic_store_n(&palette_overflow, 1, __ATOMIC_RELEASE);
    return;
  }
  palette_events[tail % PALETTE_EVENTS].dc = dc;
  palette_events[tail % PALETTE_EVENTS].message = message;
  __atomic_store_n(&palette_tail, tail + 1, __ATOMIC_RELEASE);
}
static void palette_broadcast(UINT message, HWND source) {
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle && !u32_windows[i].parent &&
        !u32_windows[i].destroying)
      PostMessageA(u32_windows[i].handle, message, (WPARAM)source, 0);
}
/* gdi32 0x030f = a foreground realisation is about to replace the system
 * palette (WM_PALETTEISCHANGING to the top-level windows); 0x0311 = the
 * system palette changed (WM_PALETTECHANGED to every top-level window,
 * including the source, wParam = the window that caused the change). The
 * messages are posted: Microsoft's synchronous send would re-enter
 * RealizePalette's caller inside gdi32. */
void u32_palette_deliver(void) {
  DWORD head = __atomic_load_n(&palette_head, __ATOMIC_RELAXED);
  while (head != __atomic_load_n(&palette_tail, __ATOMIC_ACQUIRE)) {
    DWORD dc = palette_events[head % PALETTE_EVENTS].dc;
    UINT message = palette_events[head % PALETTE_EVENTS].message;
    __atomic_store_n(&palette_head, ++head, __ATOMIC_RELEASE);
    struct u32_window *w =
        u32_root(u32_window(dc ? u32_dc_window((HDC)(uintptr_t)dc) : 0));
    HWND source = w ? w->handle : u32_foreground;
    if (message == 0x30f && source)
      palette_broadcast(WM_PALETTEISCHANGING, source);
    else if (message == 0x311)
      palette_broadcast(WM_PALETTECHANGED, source);
  }
  if (__atomic_exchange_n(&palette_overflow, 0, __ATOMIC_ACQ_REL))
    palette_broadcast(WM_PALETTECHANGED, u32_foreground);
}
void u32_gdi_ensure(void) {
  if (u32_gdi)
    return;
  HANDLE module = GetModuleHandleA("gdi32.dll");
  if (!module)
    module = LoadLibraryA("gdi32.dll");
  if (!module)
    return;
#define RESOLVE(field, name)                                                   \
  do {                                                                         \
    *(void **)(&g.field) = GetProcAddress(module, name);                       \
    if (!g.field)                                                              \
      return;                                                                  \
  } while (0)
  RESOLVE(surface_dc, "w32_gdi_surface_dc");
  RESOLVE(surface_write_hook, "w32_gdi_surface_write_hook");
  RESOLVE(surface_transaction, "w32_gdi_surface_transaction");
  RESOLVE(window_pixel_format, "w32_gdi_gl_window_format");
  RESOLVE(visible, "w32_gdi_set_visible_region");
  RESOLVE(rect_region, "CreateRectRgn");
  RESOLVE(combine, "CombineRgn");
  RESOLVE(region_data, "GetRegionData");
  RESOLVE(delete_object, "DeleteObject");
  RESOLVE(delete_dc, "DeleteDC");
  RESOLVE(select, "SelectObject");
  RESOLVE(patblt, "PatBlt");
  RESOLVE(brush, "CreateSolidBrush");
  RESOLVE(dib_section, "CreateDIBSection");
  RESOLVE(bitmap, "CreateBitmap");
  RESOLVE(object, "GetObjectA");
  RESOLVE(get_dibits, "GetDIBits");
  RESOLVE(icon, "w32_gdi_draw_icon");
  RESOLVE(set_dibits, "SetDIBits");
  RESOLVE(compatible_dc, "CreateCompatibleDC");
  RESOLVE(stretch, "StretchBlt");
  RESOLVE(palette_hook, "w32_gdi_palette_hook");
#undef RESOLVE
  /* Optional: without it a held DC keeps deferring its window's resize. */
  *(void **)(&g.bind_surface) = GetProcAddress(module, "w32_gdi_bind_surface");
  /* fx-hlplay round 2, optional: without it a 16-bit lease keeps composing
   * its windows' XRGB8888 surfaces. */
  *(void **)(&g.move_surface) = GetProcAddress(module, "w32_gdi_move_surface");
  *(void **)(&g.copy_surface) = GetProcAddress(module, "w32_gdi_copy_surface");
  *(void **)(&g.resident_surface) = GetProcAddress(module, "w32_gdi_resident_surface");
  u32_set_gdi(&adapter);
  g.palette_hook(palette_notify, 0);
  /* fx-hlplay, optional: without it a held DC's drawing is published at the
   * thread's idle points only. */
  void(W32API * unlock_hook)(void(W32API *)(void));
  *(void **)(&unlock_hook) = GetProcAddress(module, "w32_gdi_unlock_hook");
  if (unlock_hook)
    unlock_hook(drawn);
  void(W32API *diagnostic_hook)(BOOL(W32API *)(const char *,const char *));
  output_sink output;
  *(void **)(&output)=GetProcAddress(module,"w32_gdi_defer_output");
  __atomic_store_n(&defer_output,output,__ATOMIC_RELEASE);
  *(void **)(&diagnostic_hook)=GetProcAddress(module,"w32_gdi_diagnostic_hook");
  if (diagnostic_hook) diagnostic_hook(diagnostic);
  /* fx-hltrain, optional: GDI gets USER's display queries here, once, and
   * never looks them up through the loader inside its own lock. */
  void(W32API * user_display)(BOOL(W32API *)(DWORD *), BOOL(W32API *)(DWORD *));
  *(void **)(&user_display) = GetProcAddress(module, "w32_gdi_user_display");
  if (user_display)
    user_display(w32_user_display_caps, w32_user_display_format);
}

/* Owner-display renders in the owner's local GDI DC, then the viewer draws
 * the returned DIB in its own DC. No process-local HDC crosses the channel. */
BOOL u32_clip_display_blit(HDC dc,const void *data,DWORD bytes,const RECT *paint)
{
  u32_gdi_ensure();
  if (!g.compatible_dc || bytes<40) return 0;
  HANDLE bitmap=u32_dib_bitmap(data,bytes); if (!bitmap) return 0;
  DWORD source=g.compatible_dc(0),old=source ? g.select(source,U32_PTR(bitmap)) : 0;
  BOOL ok=0;
  if (old) {
    LONG width=w32_u32((const uint8_t *)data+4),height=w32_u32((const uint8_t *)data+8);
    if (height<0) height=-height;
    RECT r=paint ? *paint : (RECT){0,0,width,height};
    if (r.left<0) r.left=0; if (r.top<0) r.top=0;
    if (r.right>width) r.right=width; if (r.bottom>height) r.bottom=height;
    if (r.right>r.left && r.bottom>r.top)
      ok=g.stretch(U32_PTR(dc),r.left,r.top,r.right-r.left,r.bottom-r.top,source,r.left,r.top,r.right-r.left,r.bottom-r.top,0x00cc0020);
    g.select(source,old);
  }
  if (source) g.delete_dc(source);
  g.delete_object(U32_PTR(bitmap)); return ok;
}
