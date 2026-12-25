/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32_GDI_INTERNAL_H
#define W32_GDI_INTERNAL_H
#include <w32/gdi32.h>
#include <w32/services.h>
#include <w32/teb_thread.h>
#include "wine_dib.h"
#define GDI_LIMIT 32767
#define GDI_MAX_RECTS 32768u
enum {
  GDI_PEN = 1,
  GDI_BRUSH = 2,
  GDI_DC = 3,
  GDI_PALETTE = 5,
  GDI_FONT = 6,
  GDI_BITMAP = 7,
  GDI_REGION = 8,
  GDI_METAFILE = 9, /* f5-20B: OBJ_METAFILE */
  GDI_MEMDC = 10,
  GDI_ENHMETAFILE = 13 /* f5-20B: OBJ_ENHMETAFILE */
};
struct region {
  RECT *rects;
  unsigned count, capacity;
};
struct bitmap {
  struct w32_dib dib;
  void *allocation, *section;
  DWORD alloc_size, offset;
  HDC selected_dc;
  int mono, dib_section;
  HDC external_dc; /* D3D memory DC: aliases caller storage, never owns it. */
  SIZE dimension;
};
struct brush {
  LOGBRUSH log;
  struct w32_dib pattern;
  uint8_t pixels[256];
};
struct font {
  struct w32_gdi_font_provider provider;
  void *face;
  unsigned em;
};
struct palette {
  PALETTEENTRY entries[256];
  unsigned count;
  uint8_t mapping[256];
  DWORD realized_epoch;
  unsigned dirty;
};
struct dc_state {
  HGDIOBJ pen, brush, font, bitmap, palette;
  COLORREF bk, text, dcbrush, dcpen;
  int bk_mode, rop2, stretch, fill, map, extra, palette_background;
  unsigned align;
  DWORD layout;
  POINT window_org, viewport_org, brush_org, current;
  SIZE window_ext, viewport_ext;
  struct region clip;
  int has_clip;
  /* fx-gap61 w32r4: the meta region (SetMetaRgn; Wine 10.0 dc->hMetaRgn), device coordinates.
   * The DC's clip is its intersection with the clip region. */
  struct region meta;
  int has_meta;
  int arc_direction;
  uint32_t miter_bits;
  uint8_t color_adjustment[24];
  int justify_extra, justify_breaks;
  /* fx-inst-sysfacts round 2: graphics mode (0 = GM_COMPATIBLE) and the
   * world transform (Windows 98 and NT: SetWorldTransform). GDI32 is built
   * without the FPU, so the XFORM's IEEE single values are kept as given
   * (xform_bits, for GetWorldTransform) and as 16.16 fixed point (xform). */
  int graphics_mode, world;
  uint32_t xform_bits[6];
  int64_t xform[6];
};
struct saved {
  struct saved *next;
  struct dc_state state;
  int level;
  struct gdi_path *path;
};
struct dc {
  struct dc_state s;
  struct saved *saved;
  int level, memory, pixel_format;
  int *window_pixel_format; /* USER owns this slot until the DC is released. */
  struct w32_dib surface;
  struct region visible, shape;
  int has_visible, has_shape;
  POINT origin, screen_origin;
  void (*damage)(void *, const RECT *);
  void (*written)(void *, const RECT *);
  void *opaque;
  void *printer; /* G31 printer lifecycle, independent of saved DC state. */
  struct gdi_recorder *record; /* f5-20B: a metafile DC records its calls */
  /* fx-hlrun: SetBoundsRect/GetBoundsRect accumulation, in buffer
   * coordinates like the damage rectangles; empty when right <= left. */
  RECT bounds;
  int bounds_enabled;
  /* Screen device identity and logical bounds are independent of its
   * placeholder raster target; no composed-screen access is provided. */
  int display;
  uint8_t display_bits[4];
  struct gdi_path *path;
  int (W32API *abort_proc)(HDC, int);
};
struct gdi_path {
  POINT *points;
  uint8_t *types;
  unsigned count, capacity;
  int open, fresh;
};
void gdi_path_free(struct dc *);
void gdi_path_destroy(struct gdi_path *);
struct gdi_path *gdi_path_clone(const struct gdi_path *);
int gdi_path_poly(HDC, const POINT *, unsigned, int, int);
int gdi_path_bezier(HDC, const POINT *, unsigned, int);
int gdi_path_shape(HDC, int, int, int, int, int, int);
BOOL gdi_arc(HDC, int, int, int, int, int, int, int, int, int);
struct object {
  unsigned type, refs, stock;
  union {
    struct bitmap bitmap;
    struct brush brush;
    LOGPEN pen;
    struct font font;
    struct palette palette;
    struct region region;
    struct dc dc;
    struct { /* f5-20B: Windows (16-bit) and enhanced metafile bits */
      uint8_t *bits;
      DWORD size;
    } meta;
  } u;
};
void *gdi_alloc(DWORD);
void gdi_free(void *, DWORD);
/* fx-hlplay round 2: DIB-section bits keep whole zeroed pages of their own
 * (Wine 10.0 win32u/dib.c NtGdiCreateDIBSection: NtAllocateVirtualMemory),
 * while GDI's own objects come from the process heap (gdi_alloc). */
void *gdi_alloc_pages(DWORD);
void gdi_free_pages(void *, DWORD);
void gdi_lock(void);
void gdi_resident_end_call(void);
int gdi_resident_flush(const struct w32_dib *);
void gdi_resident_damage(const struct w32_dib *, const RECT *);
void gdi_unlock(int *);
/* Private conversion CPU attribution; the kernel snapshots the calling
 * task's user/kernel ticks. No clock or object metadata is shared here. */
int gdi_conversion_begin(unsigned);
void gdi_conversion_end(int *);
BOOL gdi_defer_diagnostic(const char *line,const char *phase);
/* Fixed value snapshots under GDI; release detaches before any emitter runs. */
#define GDI_OUTPUT_MAX 8u
#define GDI_OUTPUT_BYTES 512u
struct gdi_output {
  void(W32API *emit)(const void *);
  union { uint64_t align; uint8_t bytes[GDI_OUTPUT_BYTES]; } data;
};
struct gdi_output_batch {
  unsigned count,dropped;
  void(W32API *after_unlock)(const void *); /* reserved control work; never lost to log pressure */
  struct gdi_output records[GDI_OUTPUT_MAX];
};
BOOL W32API w32_gdi_defer_output(void(W32API *)(const void *),const void *,DWORD);
extern BOOL gdi_output_pending;
void gdi_output_take(struct gdi_output_batch *);
void gdi_output_emit(const struct gdi_output_batch *);
/* fx-safedisc round 7: the uncontended GDI lock in the caller.
 *
 * SafeDisc 2.x disassembles every named export of KERNEL32, USER32 and
 * GDI32 and fails when 60 % or more of them call within their first eight
 * instructions (Wine bugs 10273, 27349); 256 GDI32 exports opened with the
 * call to gdi_lock (81 % of them, fx-safedisc round 6). GDI_GUARD now takes
 * a free lock or a recursion in the caller with gdi_lock's first two steps
 * and their rules: the thread id is TEB.ClientId.UniqueThread (the
 * thread_id service of a process, services/ciuki.c tid), 0 counted as 1;
 * the owner word equal to it adds one level; a free word (0) taken by a
 * compare-and-swap starts at depth 1. Anything else calls gdi_lock, whose
 * body is unchanged and re-runs both steps before it waits. A nested
 * release only lowers the depth; the outermost one is gdi_unlock, whose
 * body (resident end, release, wake of a counted waiter, the USER hook)
 * is unchanged. Host models with stand-in gdi_lock/gdi_unlock keep the
 * calls; the production host tests opt in with W32_LOCK_INLINE. */
extern volatile DWORD gdi_lock_owner;
extern unsigned gdi_lock_depth;
void gdi_paint_begin(unsigned);
#if !defined(W32_HOST_MODEL) || defined(W32_LOCK_INLINE)
static inline __attribute__((always_inline)) DWORD gdi_self(void) {
#ifdef W32_HOST_MODEL
  const struct w32_services *s = w32_get_services();
  DWORD tid = s->thread_id ? s->thread_id(s->opaque) : 1;
#else
  DWORD tid = w32_teb_thread_id(); /* TEB.ClientId.UniqueThread (w32/teb_thread.h) */
#endif
  return tid ? tid : 1;
}
static inline __attribute__((always_inline)) void gdi_enter(void) {
  DWORD tid = gdi_self(), held = __atomic_load_n(&gdi_lock_owner, __ATOMIC_ACQUIRE);
  if (held == tid) {
    gdi_lock_depth++;
    return;
  }
  if (__builtin_expect(!held && __sync_bool_compare_and_swap(&gdi_lock_owner, 0, tid), 1)) {
    gdi_lock_depth = 1;
    return;
  }
  gdi_lock();
}
static inline __attribute__((always_inline)) void gdi_leave(int *unused) {
  if (__builtin_expect(gdi_lock_depth != 1, 0)) {
    gdi_lock_depth--;
    return;
  }
  gdi_unlock(unused);
}
#define GDI_GUARD_OP(kind)                                                     \
  int gdi_guard __attribute__((cleanup(gdi_leave))) = (gdi_enter(), gdi_lock_depth==1 ? gdi_paint_begin(kind) : (void)0, 0)
#else
#define GDI_GUARD_OP(kind)                                                     \
  int gdi_guard __attribute__((cleanup(gdi_unlock))) = (gdi_lock(), 0)
#endif
#define GDI_GUARD GDI_GUARD_OP(0)
int gdi_lock_held(void); /* fx-hltrain */
void gdi_outside_lock(void (*lookup)(void)); /* fx-hltrain round 2: loader lookups never under GDI's lock */
struct object *gdi_object(HGDIOBJ, unsigned);
struct object *gdi_new(unsigned, HGDIOBJ *);
struct dc *gdi_dc(HDC);
struct w32_dib *gdi_target(struct dc *);
struct w32_dib *gdi_target_raw(struct dc *);
typedef int (W32API *gdi_resident_call)(void *, unsigned, const RECT *, const void *, const POINT *, DWORD);
BOOL W32API w32_gdi_resident_surface(const void *, gdi_resident_call, void *);
int gdi_resident_overwrite(const struct w32_dib *);
int gdi_resident_read(const struct w32_dib *);
void gdi_resident_reset(void);
int gdi_resident_written(const struct w32_dib *, const RECT *);
int gdi_resident_fill(struct w32_dib *, const RECT *, DWORD);
/* STORED remains true if CPU staging was written before a refused upload. */
int gdi_resident_copy_written(struct w32_dib *, const RECT *, const struct w32_dib *, POINT, int *stored);
int gdi_resident_copy(struct w32_dib *, const RECT *, const struct w32_dib *, POINT);
void gdi_ref(HGDIOBJ, int);
int gdi_region_copy(struct region *, const struct region *);
void gdi_region_free(struct region *);
int gdi_region_add(struct region *, RECT);
int gdi_region_combine(struct region *, const struct region *,
                       const struct region *, int);
int gdi_region_point(const struct region *, int, int);
RECT gdi_region_box(const struct region *);
int gdi_region_type(const struct region *);
int gdi_region_shift(struct region *, int, int);
int gdi_visible(void *, int, int);
void gdi_clip_rects(struct dc *, RECT, void (*)(void *, const RECT *), void *);
int gdi_transform(struct dc *, POINT *, int, int);
RECT gdi_rect(struct dc *, RECT);
void gdi_damage(struct dc *, RECT);
void gdi_damage_bounds(struct dc *, RECT); /* conservative API bounds only */
/* R is already clipped, and every pixel in it has actually been stored. */
void gdi_written(struct dc *, RECT);
/* The resident engine already handled staging/upload coherence. */
void gdi_native_written(struct dc *, RECT);
/* Sparse primitives already submit conservative damage at completion.
 * Exact store spans renew progress without resubmitting each pixel row. */
void gdi_span_written(struct dc *, RECT);
/* Sparse raster loops coalesce adjacent stores into exact horizontal spans.
 * Cleanup reports the last span on every return, including failures. */
struct gdi_write { struct dc *dc; RECT span; };
static inline void gdi_write_end(struct gdi_write *w) {
  if (w->span.left>=w->span.right) return;
  gdi_span_written(w->dc,w->span);
  w->span=(RECT){0};
}
static inline void gdi_write_pixel(struct gdi_write *w, int x, int y) {
  if (!w->dc) return;
  if (w->span.top==y && w->span.right==x && w->span.left<w->span.right)
    w->span.right++;
  else {
    gdi_write_end(w);
    w->span=(RECT){x,y,x+1,y+1};
  }
}
#define GDI_WRITE(d) struct gdi_write written __attribute__((cleanup(gdi_write_end))) = {(d),{0}}
void gdi_repaint(struct dc *, RECT); /* damage without drawing bounds */
void gdi_display_layout(struct w32_dib *); /* dimensions, depth and masks; no pixels */
RECT gdi_dc_bounds(struct dc *); /* logical device extent, independent of backing storage */
DWORD gdi_color(COLORREF);
DWORD gdi_resolve_color(struct dc *, COLORREF);
DWORD gdi_encode_color(struct dc *, COLORREF);
DWORD gdi_device_bpp(struct dc *);
void gdi_brush_pattern(struct dc *, struct w32_dib *, void *);
COLORREF gdi_colorref(DWORD);
int gdi_fill(struct dc *, RECT, HBRUSH, int);
int gdi_fill_value(struct dc *, RECT, DWORD); /* fx-hltrain round 2 */
/* fx-hltrain round 2: the requests that reach the per-pixel engine, named
 * (objects.c gdi_slow_note; one "[gdi32] slow" line a second at most). */
enum gdi_slow {
  GDI_SLOW_KEY,      /* colour key (TransparentBlt, GdiTransparentBlt) */
  GDI_SLOW_COVERAGE, /* RLE coverage (skipped pixels keep the destination) */
  GDI_SLOW_MIRROR,   /* negative extents */
  GDI_SLOW_SHRINK,   /* shrinking outside COLORONCOLOR (sampled averages) */
  GDI_SLOW_HALFTONE, /* HALFTONE with a size change */
  GDI_SLOW_OUTSIDE,  /* source rectangle partly outside its bitmap */
  GDI_SLOW_OVERLAP,  /* source and destination share storage */
  GDI_SLOW_DEPTH,    /* a 1- or 4-bit destination */
  GDI_SLOW_STRETCH_ROP, /* a raster operation with a size change */
  GDI_SLOW_ROP,      /* a raster operation the row engine refused */
  GDI_SLOW_COPY,     /* a plain copy the row paths refused for another reason */
  GDI_SLOW_MASKBLT,  /* MaskBlt: two per-pixel passes over a copy of the source */
  GDI_SLOW_DIBITS,   /* SetDIBits/GetDIBits pixel by pixel */
  GDI_SLOW_BRUSH,    /* a pattern or hatch fill pixel by pixel */
  GDI_SLOW_COUNT
};
struct gdi_slow_request {
  unsigned rop, mode, source_bpp;
  int width, height, source_width, source_height;
};
uint64_t gdi_slow_begin(void);
void gdi_slow_note(enum gdi_slow, uint64_t began, struct dc *, const struct gdi_slow_request *);
unsigned gdi_slow_calls(enum gdi_slow); /* since the process started (tests) */
extern int gdi_text_rows;                     /* fx-hltrain round 2: 0 keeps the per-pixel text reference */
int gdi_brush_pixel(struct dc *, HBRUSH, int, int, DWORD *);
BOOL gdi_blt(struct dc *, int, int, int, int, const struct w32_dib *, int, int,
             int, int, DWORD, int64_t);
/* fx-hlplay: SRCCOPY row path (dib.c). prepare refuses (0) every request
 * the per-pixel engine must keep: reflections, averaging stretch modes, a
 * source rectangle not wholly inside the source, an overlapping source, a
 * destination below 8 bits per pixel. copy_rect is a gdi_clip_rects visitor
 * and writes exactly the values gdi_dib_blt_covered would. */
struct gdi_dib_copy {
  struct w32_dib *d;
  const struct w32_dib *s;
  int dx, dy, dw, dh, sx, sy, sw, sh;
  unsigned kind; /* 1 palette table, 2 same 5/6/8-bit layout, 3 convert */
  DWORD mask, table[256];
};
int gdi_dib_copy_prepare(struct gdi_dib_copy *, struct w32_dib *, int, int,
                         int, int, const struct w32_dib *, int, int, int, int,
                         unsigned);
void gdi_dib_copy_rect(void *, const RECT *);
/* area3d round 2: nonzero (the default) sends raster operations, solid
 * fills and DIB transfers to the Wine 10.0 DIB engine (wine_dibdrv.c);
 * host tests clear it to compare with the per-pixel engine. */
extern int gdi_wine_engine;
static inline struct wine_dib wine_of(const struct w32_dib *d) {
  return (struct wine_dib){d->bits, (int)d->width, (int)d->height, (int)d->pitch,
                           (int)d->top_down, (int)d->bpp, {d->masks[0], d->masks[1], d->masks[2]},
                           d->colors, d->color_count};
}
int gdi_wine_alpha(struct dc *, RECT, const struct w32_dib *, int, int, DWORD);
/* Private source coverage: set bits mark pixels written by RLE runs. */
BOOL gdi_dib_blt_covered(struct w32_dib *, int, int, int, int,
    const struct w32_dib *, int, int, int, int, unsigned, unsigned,
    const struct w32_dib *, POINT, DWORD, int64_t,
    int (*)(void *, int, int), void *, const struct w32_dib *);
BOOL gdi_dib_blt_written(struct dc *, struct w32_dib *, int, int, int, int,
    const struct w32_dib *, int, int, int, int, unsigned, unsigned,
    const struct w32_dib *, POINT, DWORD, int64_t,
    int (*)(void *, int, int), void *, const struct w32_dib *);
int gdi_source(HDC, const BITMAPINFO *, unsigned, const void *, struct w32_dib *, void **);
int gdi_info(HDC, const BITMAPINFO *, unsigned, void *, struct w32_dib *);
void gdi_system_palette(DWORD *);
void gdi_halftone_colors(DWORD *);
void gdi_palette_targets(void);
void gdi_palette_reset(void);
int gdi_smoothing(void);
int gdi_text(HDC, int, int, unsigned, const RECT *, const void *, unsigned,
             const int *, int);
/* f5-10C selection layer (font.c). */
void gdi_font_stock(unsigned, struct font *);
void gdi_font_exit(void);
int gdi_font_validate(const void *, DWORD);
/* f5-10C2 PE-to-native font bridge (bridge.c): the guest's default backend. */
extern const struct w32_gdi_face_backend gdi_bridge_backend;
/* fx-w32first2: glyphs per bridge request (bridge.c) and the selection
 * layer's prefetch of a string's missing glyphs (font.c, from text.c). */
#define GDI_BRIDGE_BATCH 4u
unsigned gdi_bridge_raster_batch(void *, const unsigned *, unsigned, unsigned,
                                 struct w32_gdi_glyph *);
void gdi_font_prefetch(const struct font *, const DWORD *, unsigned, int);
/* f5-20B. */
#if defined(_WIN32) && !defined(W32_HOST_MODEL)
__declspec(dllimport) void W32API SetLastError(DWORD);
#else
void W32API SetLastError(DWORD);
#endif
DWORD gdi_cp1252_unicode(unsigned);
int gdi_cp1252_ansi(DWORD);
/* Metafile recording (metafile.c): each hook returns nonzero when the DC
 * is a metafile DC and the call was recorded (its result in *result). */
struct gdi_recorder;
int gdi_record(struct dc *, unsigned function, const int16_t *params,
               unsigned count);
int gdi_record_select(HDC, struct dc *, HGDIOBJ);
/* fx-pointprint c36: SetDCBrushColor/SetDCPenColor on a metafile DC (metafile.c): -1 when the DC records a Windows metafile
 * (the call fails with CLR_INVALID, as Windows), else 0 after recording what an enhanced metafile records. */
int gdi_record_dc_color(struct dc *, int pen, COLORREF);
int gdi_stock_index(HGDIOBJ);   /* fx-pointprint c35: GetStockObject index of a stock object, else -1 (objects.c) */
HGDIOBJ gdi_dc_brush_stock(void);   /* fx-uiperf: the DC_BRUSH stock handle, no lock (objects.c) */
int gdi_record_text(struct dc *, int, int, unsigned, const RECT *,
                    const void *, unsigned, const int *, int);
int gdi_record_poly(struct dc *, unsigned function, const POINT *,
                    const int *, unsigned);
int gdi_record_dib(struct dc *, int, int, int, int, int, int, int, int,
                   const void *, const BITMAPINFO *, unsigned, DWORD);
int gdi_record_bitmap(struct dc *, int, int, int, int, const struct w32_dib *,
                      int, int, int, int, DWORD);
void gdi_record_free(struct dc *);
HDC gdi_printer_create(const char *, const char *, const char *, const void *, int);
HDC gdi_printer_reset(HDC, const void *, int);
void gdi_dc_reset_state(struct dc *);
void gdi_printer_free(struct dc *);
int gdi_printer_caps(struct dc *, int);
void gdi_printer_exit(void);
int gdi_printer_text(struct dc *, int, int, unsigned, const RECT *, const void *, unsigned, const int *, int);
#endif
