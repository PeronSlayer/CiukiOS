/* SPDX-License-Identifier: MIT
 * CiukPaint native port of src/apps/paint.c. Drawing, shape previews, saved-row
 * undo, selections, transforms, tool glyphs and option geometry preserve the
 * 0.8 implementation. Flat heap images and libdeskui replace DOS/XMS and CAPP.
 * One editor per process, with the same implementation in the host harness. */
#include "paint.h"
#include "../desktop/caption.h"
#include "l10n.h"
#if defined(__i386__) || defined(CIUKI_SYSTEM_CLIPBOARD)
#define SYSTEM_CLIPBOARD 1
#include "../libdeskui/clipboard.h"
#include "../libdeskui/clipstore.h"
#endif
#include "../libdeskui/textarea.h"
#include "default_font.h"
#include "xform.h"
#include "../libdeskui/job.h"
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"   /* CIUKI_USER_METRIC: the default paper */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#ifdef __linux__
/* The host unistd enum and native ABI use the same sysconf selector names. */
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include <unistd.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef u32 *fptr;
#define MAX_W 2048
#define MAX_H 1200
#define DEF_W 512
#define DEF_H 384
#define LEGACY_COLORS 144
#define WHITE 0xffffffu
#define BLACK 0u
static struct du_ui *ui;
static void (*quit_cb)(void *);
static void (*decline_cb)(void *);
static void (*printing_cb)(void *,int);
static void (*title_cb)(void *, const char *);
static void *callback_host;
static int (*wallpaper_cb)(void *, const char *, int);
static void *wallpaper_host;
static const char *wallpaper_folder;
static int (*page_cb)(void *, struct paint_page *);   /* Print Preview: the page the printing service would use */
static int (*send_cb)(void *, const char *);          /* File > Send: mails one file */
static const char *send_folder;                       /* where the copy of a changed picture is written */
static void fmt_u32(char *out, u32 n) { sprintf(out, "%u", (unsigned)n); }
static void no_memory(void);
static void layout(void);
static void open_finish(void);
static void clamp_scroll(void);
static void finish_pending(void);
static void drop_selection(void);
static void set_zoom(int z, int x, int y);
static int zoom_step(int dir);
static void context_menu(int x, int y);

static int iabs(int v) { return v < 0 ? -v : v; }
static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }
static long isqrt(long n)
{
    long x = 0, b = 1L << 30;
    if (n <= 0) return 0;
    while (b > n) b >>= 2;
    while (b) {
        if (n >= x + b) { n -= x + b; x = (x >> 1) + b; } else x >>= 1;
        b >>= 2;
    }
    return x;
}
static u16 seed = 12345;
static int rnd(int n) { seed = seed * 25173u + 13849u; return (int)((seed >> 4) % (u16)n); }

static u32 legacy_rgb(const u8 *p)
{
    unsigned r=(p[0]<<2)|(p[0]>>4), g=(p[1]<<2)|(p[1]>>4), b=(p[2]<<2)|(p[2]>>4);
    return r<<16 | g<<8 | b;
}
/* Keep the established 28 default swatches, converted once from their legacy
 * six-bit appearance. User edits and picked colors use full eight-bit RGB. */
#define NSWATCH 28
static const u8 swatch_rgb[NSWATCH * 3] = {
    0, 0, 0,    32, 32, 32,  32, 0, 0,    32, 32, 0,   0, 32, 0,    0, 32, 32,  0, 0, 32,
    32, 0, 32,  32, 32, 16,  0, 16, 16,   0, 32, 63,   0, 16, 32,   16, 0, 63,  32, 16, 0,
    63, 63, 63, 48, 48, 48,  63, 0, 0,    63, 63, 0,   0, 63, 0,    0, 63, 63,  0, 0, 63,
    63, 0, 63,  63, 63, 32,  0, 63, 32,   32, 63, 63,  32, 32, 63,  63, 0, 32,  63, 32, 16 };
static u32 swatch[NSWATCH];
static unsigned selected_swatch;
static u32 fg = BLACK, bg = WHITE;
static void choose_swatches(void)
{
    for (int i = 0; i < NSWATCH; i++) swatch[i] = legacy_rgb(swatch_rgb + i * 3);
}

/* Flat, bounded RGB images; swatches never define stored picture colors. */
static struct paint_image cv, old, pool, flt, clip;
static void img_free(struct paint_image *m) { free(m->pixels); memset(m, 0, sizeof(*m)); }
static int img_alloc(struct paint_image *m, int w, int h)
{
    if (w < 1 || h < 1 || w > PAINT_MAX_AXIS || h > PAINT_MAX_AXIS || (unsigned)w * (unsigned)h > PAINT_MAX_PIXELS) return 0;
    u32 *p = malloc((size_t)w * (size_t)h * sizeof(*p));
    if (!p) return 0;
    *m = (struct paint_image){w, h, p}; return 1;
}
static fptr rowp(struct paint_image *m, int y) { return m->pixels + (size_t)y * (size_t)m->w; }
static void pixel_fill(u32 *p, size_t n, u32 c) { for (size_t i=0;i<n;i++) p[i]=c; }
static void img_fill(struct paint_image *m, u32 c) { pixel_fill(m->pixels,(size_t)m->w*(size_t)m->h,c); }
#define U_NONE 0
#define U_ROWS 1
#define U_IMAGE 2
static u16 slot_of[PAINT_MAX_AXIS], row_of[PAINT_MAX_AXIS];
static int nslots, op_open, op_ok, undo_kind, undone, dirty;
static void pool_free(void) { img_free(&pool); }
static int pool_cap(void) { return pool.w == cv.w ? pool.h : 0; }
static int pool_grow(void)
{
    if (pool.w != cv.w) pool_free();
    int rows = imin(cv.h, pool.h + 32);
    if (rows <= pool.h) return 0;
    u32 *p = realloc(pool.pixels, (size_t)rows * (size_t)cv.w * sizeof(*p));
    if (!p) return 0;
    pool = (struct paint_image){cv.w, rows, p}; return 1;
}
static void pool_put(int k, int y) { memcpy(rowp(&pool, k), rowp(&cv, y), (size_t)cv.w * sizeof(u32)); }
static void pool_get(int k, int y) { memcpy(rowp(&cv, y), rowp(&pool, k), (size_t)cv.w * sizeof(u32)); }
static void pool_trim(void) { if (!nslots) pool_free(); }

static void drop_undo(void)
{
    int i;
    for (i = 0; i < nslots; i++) slot_of[row_of[i]] = 0;
    nslots = 0;
    if (undo_kind == U_IMAGE) img_free(&old);
    undo_kind = U_NONE;
    undone = 0;
}
static int alloc_retry(struct paint_image *m, int w, int h)
{
    if (img_alloc(m, w, h)) return 1;
    if (!op_open) { if (undo_kind == U_ROWS) drop_undo(); pool_trim(); }
    return img_alloc(m, w, h);
}

static uint64_t image_revision;
static int dx0, dy0, dx1, dy1 = -1;          /* image area to show again */
static int bx0, by0, bx1, by1 = -1;          /* what the preview drew */
static void dmg_add(int x0, int y0, int x1, int y1)
{
    image_revision++;
    if (dy1 < dy0 || dx1 < dx0) { dx0 = x0; dy0 = y0; dx1 = x1; dy1 = y1; return; }
    if (x0 < dx0) dx0 = x0;
    if (y0 < dy0) dy0 = y0;
    if (x1 > dx1) dx1 = x1;
    if (y1 > dy1) dy1 = y1;
}
static void dmg_all(void) { dmg_add(0, 0, cv.w - 1, cv.h - 1); }

/* Save each row before writing it. If the undo allocation fails, the entire
 * operation is rolled back, including preview rows saved earlier. */
static void restore_all(void);
static int begin_op(int preview)
{
    (void)preview;
    drop_undo();
    op_open = 1; op_ok = 1;
    bx0 = by0 = 0; bx1 = by1 = -1;
    return 1;
}
static int touch(int y)                      /* 0: leave this row alone */
{
    u16 k;
    if (!op_open) return 1;
    if (!op_ok) return 0;
    if (slot_of[y]) return 1;
    if (nslots >= pool_cap() && !pool_grow()) {
        restore_all();
        op_ok = 0;
        return 0;
    }
    k = nslots;
    pool_put(k, y);
    row_of[k] = y;
    slot_of[y] = k + 1;
    nslots++;
    return 1;
}
static void restore_all(void)
{
    int k;
    for (k = 0; k < nslots; k++)
        pool_get(k, row_of[k]);
    if (by1 >= by0) dmg_add(bx0, by0, bx1, by1);
    bx0 = by0 = 0; bx1 = by1 = -1;
}
static char status[100];
static void commit_op(void)
{
    if (!op_open) return;
    if (!op_ok) {
        restore_all(); op_open=0; drop_undo();
        strcpy(status,_("There was not enough memory. The operation was cancelled."));
        return;
    }
    op_open = 0;
    if (nslots) dirty = 1;
    if (op_ok && nslots) { undo_kind = U_ROWS; undone = 0; }
    else {
        drop_undo();
    }
}
static void cancel_op(void)
{
    if (!op_open) return;
    restore_all();
    op_open = 0;
    drop_undo();
}
static void swap_rows(void)
{
    for (int k = 0; k < nslots; k++) {
        fptr a = rowp(&cv, row_of[k]), b = rowp(&pool, k);
        for (int i = 0; i < cv.w; i++) { u32 t = a[i]; a[i] = b[i]; b[i] = t; }
    }
}

/* Drawing into the picture                                            */
static int pen_replace = -1;                 /* >= 0: only this colour changes */
static void hspan(int x0, int x1, int y, u32 c)
{
    fptr p;
    int x;
    if (y < 0 || y >= cv.h) return;
    if (x0 > x1) { x = x0; x0 = x1; x1 = x; }
    if (x0 < 0) x0 = 0;
    if (x1 >= cv.w) x1 = cv.w - 1;
    if (x0 > x1 || !touch(y)) return;
    if (pen_replace >= 0) {
        p = rowp(&cv, y);
        for (x = x0; x <= x1; x++) if (p[x] == (u32)pen_replace) p[x] = c;
    } else pixel_fill(rowp(&cv, y) + x0, (size_t)(x1 - x0 + 1), c);
    dmg_add(x0, y, x1, y);
    if (by1 < by0) { bx0 = x0; by0 = y; bx1 = x1; by1 = y; }
    else {
        if (x0 < bx0) bx0 = x0;
        if (y < by0) by0 = y;
        if (x1 > bx1) bx1 = x1;
        if (y > by1) by1 = y;
    }
}
static void plot(int x, int y, u32 c) { hspan(x, x, y, c); }
static u32 pixel(int x, int y)
{
    if (x < 0 || y < 0 || x >= cv.w || y >= cv.h) return bg;
    return rowp(&cv, y)[x];
}
static void fill_rect(int x0, int y0, int x1, int y1, u32 c)
{
    int y;
    for (y = y0; y <= y1; y++) hspan(x0, x1, y, c);
}

/* Pens: a dot, a square, a disc or a diagonal of pen_size pixels. */
#define PEN_DOT    0
#define PEN_SQUARE 1
#define PEN_ROUND  2
#define PEN_SLASH  3
#define PEN_BACK   4
static int pen_kind, pen_size = 1;
static void disc(int cx, int cy, int d, u32 c)
{
    int j, i, yy, xx, first, last;
    long dd = (long)d * d;
    for (j = 0; j < d; j++) {
        yy = 2 * j - (d - 1);
        first = -1; last = -1;
        for (i = 0; i < d; i++) {
            xx = 2 * i - (d - 1);
            if ((long)xx * xx + (long)yy * yy <= dd + d / 2) { if (first < 0) first = i; last = i; }
        }
        if (first >= 0) hspan(cx - d / 2 + first, cx - d / 2 + last, cy - d / 2 + j, c);
    }
}
static void stamp(int x, int y, u32 c)
{
    int i, s = pen_size, h = s / 2;
    switch (pen_kind) {
    case PEN_DOT: plot(x, y, c); break;
    case PEN_SQUARE: fill_rect(x - h, y - h, x - h + s - 1, y - h + s - 1, c); break;
    case PEN_ROUND: if (s <= 2) fill_rect(x, y, x + s - 1, y + s - 1, c); else disc(x, y, s, c); break;
    case PEN_SLASH: for (i = 0; i < s; i++) hspan(x - h + i, x - h + i + 1, y + h - i, c); break;
    case PEN_BACK: for (i = 0; i < s; i++) hspan(x - h + i, x - h + i + 1, y - h + i, c); break;
    }
}
static void line(int x0, int y0, int x1, int y1, u32 c)
{
    int dx = iabs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -iabs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, e2;
    for (;;) {
        stamp(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Shapes by rows: the span of row y of a rectangle, ellipse or rounded
 * rectangle filling the box x0..x1, y0..y1. */
#define SH_RECT    0
#define SH_ELLIPSE 1
#define SH_RRECT   2
static int shape_span(int kind, int x0, int y0, int x1, int y1, int r, int y, int *a, int *b)
{
    int w = x1 - x0 + 1, h = y1 - y0 + 1, j = y - y0, inset = 0;
    if (y < y0 || y > y1 || w <= 0 || h <= 0) return 0;
    if (kind == SH_ELLIPSE) {
        long v = 2L * j + 1 - h, s = isqrt((long)h * h - v * v), q = (long)w * s / h;
        inset = q >= w ? 0 : (int)((w - q) / 2);
    } else if (kind == SH_RRECT && r > 0) {
        int k = j < r ? j : (h - 1 - j < r ? h - 1 - j : -1);
        if (k >= 0) {
            long vv = 2L * (r - k) - 1, s = isqrt(4L * r * r - vv * vv);
            inset = (int)((2L * r - s + 1) / 2);
        }
    }
    *a = x0 + inset; *b = x1 - inset;
    return *a <= *b;
}
#define ST_OUTLINE 0
#define ST_BOTH    1
#define ST_SOLID   2
static int line_w = 1, fill_style;
/* The outline is the shape minus its erosion by a diamond of the line width,
 * so a 4-connected fill cannot leak through it. */
static void draw_shape(int kind, int x0, int y0, int x1, int y1, u32 cl, u32 cf)
{
    int y, a, b, c, d, t, j, r = 0, lw = line_w, ok;
    if (x0 > x1) { t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { t = y0; y0 = y1; y1 = t; }
    if (kind == SH_RRECT) r = imin(12, imin(x1 - x0 + 1, y1 - y0 + 1) / 2);
    for (y = imax(y0, 0); y <= imin(y1, cv.h - 1); y++) {
        if (!shape_span(kind, x0, y0, x1, y1, r, y, &a, &b)) continue;
        if (fill_style == ST_SOLID) { hspan(a, b, y, cl); continue; }
        c = a + lw; d = b - lw; ok = 1;
        for (j = 1; j <= lw && ok; j++) {
            int p, q;
            if (!shape_span(kind, x0, y0, x1, y1, r, y - j, &p, &q)) ok = 0;
            else { c = imax(c, p + lw - j); d = imin(d, q - lw + j); }
            if (!shape_span(kind, x0, y0, x1, y1, r, y + j, &p, &q)) ok = 0;
            else { c = imax(c, p + lw - j); d = imin(d, q - lw + j); }
        }
        if (ok && c <= d) {
            hspan(a, c - 1, y, cl);
            hspan(d + 1, b, y, cl);
            if (fill_style == ST_BOTH) hspan(c, d, y, cf);
        } else hspan(a, b, y, cl);
    }
}

/* Polygons: vertices, outline with the line pen, even-odd fill. */
#define MAXPT 64
static int ptx[MAXPT], pty[MAXPT], npt;
static void poly_fill(int n, u32 c)
{
    int y, i, j, k, m, ymin = 32767, ymax = -32767, xs[MAXPT];
    for (i = 0; i < n; i++) { ymin = imin(ymin, pty[i]); ymax = imax(ymax, pty[i]); }
    ymin = imax(ymin, 0); ymax = imin(ymax, cv.h - 1);
    for (y = ymin; y <= ymax; y++) {
        m = 0;
        for (i = 0; i < n; i++) {
            j = (i + 1) % n;
            if ((pty[i] <= y && pty[j] > y) || (pty[j] <= y && pty[i] > y))
                xs[m++] = ptx[i] + (int)((long)(y - pty[i]) * (ptx[j] - ptx[i]) / (pty[j] - pty[i]));
        }
        for (i = 1; i < m; i++) for (k = i; k > 0 && xs[k] < xs[k - 1]; k--) { j = xs[k]; xs[k] = xs[k - 1]; xs[k - 1] = j; }
        for (i = 0; i + 1 < m; i += 2) hspan(xs[i], xs[i + 1], y, c);
    }
}
static void set_line_pen(void)
{
    pen_kind = line_w <= 1 ? PEN_DOT : PEN_ROUND;
    pen_size = line_w;
}

/* Curves: cubic Bezier by halving (coordinates in eighths). */
static int fx8(long v) { return (int)((v + (v >= 0 ? 4 : -4)) / 8); }
static void bezier(long x0, long y0, long x1, long y1, long x2, long y2, long x3, long y3, int depth, u32 c)
{
    long ax, ay, bx, by, cx, cy, dx, dy, ex, ey, mx, my;
    if (!depth) { line(fx8(x0), fx8(y0), fx8(x3), fx8(y3), c); return; }
    ax = (x0 + x1) / 2; ay = (y0 + y1) / 2;
    bx = (x1 + x2) / 2; by = (y1 + y2) / 2;
    cx = (x2 + x3) / 2; cy = (y2 + y3) / 2;
    dx = (ax + bx) / 2; dy = (ay + by) / 2;
    ex = (bx + cx) / 2; ey = (by + cy) / 2;
    mx = (dx + ex) / 2; my = (dy + ey) / 2;
    bezier(x0, y0, ax, ay, dx, dy, mx, my, depth - 1, c);
    bezier(mx, my, ex, ey, cx, cy, x3, y3, depth - 1, c);
}

/* Four-connected scanline fill. Grow the pending stack rather than silently
 * losing areas when the legacy 8192-point stack was full. */
static void flood(int x, int y, u32 c)
{
    if (x < 0 || y < 0 || x >= cv.w || y >= cv.h || pixel(x, y) == c) return;
    size_t cap = 8192, n = 1;
    u32 *stack = malloc(cap * sizeof(*stack));
    if (!stack) { cancel_op(); no_memory(); return; }
    u32 target = pixel(x, y);
    stack[0] = (u32)y * (u32)cv.w + (u32)x;
    while (n) {
        u32 at = stack[--n]; y = (int)(at / (u32)cv.w); x = (int)(at % (u32)cv.w);
        fptr row = rowp(&cv, y);
        if (row[x] != target) continue;
        int left = x, right = x;
        while (left && row[left - 1] == target) left--;
        while (right + 1 < cv.w && row[right + 1] == target) right++;
        hspan(left, right, y, c);
        if (!op_ok) { free(stack); cancel_op(); no_memory(); return; }
        for (int yy = y - 1; yy <= y + 1; yy += 2) {
            if (yy < 0 || yy >= cv.h) continue;
            int in = 0; row = rowp(&cv, yy);
            for (int i = left; i <= right; i++) {
                if (row[i] == target) {
                    if (!in) {
                        if (n == cap) {
                            size_t next = cap * 2;
                            u32 *p = realloc(stack, next * sizeof(*stack));
                            if (!p) { free(stack); cancel_op(); no_memory(); return; }
                            stack = p; cap = next;
                        }
                        stack[n++] = (u32)yy * (u32)cv.w + (u32)i;
                    }
                    in = 1;
                } else in = 0;
            }
        }
    }
    free(stack);
}

static int air_size = 1;                     /* 0 small, 1 medium, 2 large */
static void spray(int x, int y, u32 c)
{
    int r = 4 + air_size * 4, n = r + 2, dx, dy;
    while (n--) {
        do { dx = rnd(2 * r + 1) - r; dy = rnd(2 * r + 1) - r; } while (dx * dx + dy * dy > r * r);
        plot(x + dx, y + dy, c);
    }
}
static void spray_line(int x0,int y0,int x1,int y1,u32 c)
{
    int dx=iabs(x1-x0),dy=iabs(y1-y0),sx=x0<x1?1:-1,sy=y0<y1?1:-1,err=dx-dy;
    for (;;) {
        spray(x0,y0,c);
        if (x0==x1 && y0==y1) break;
        int e2=2*err;
        if (e2>-dy) { err-=dy; x0+=sx; }
        if (e2<dx) { err+=dx; y0+=sy; }
    }
}

/* Original CFN glyphs, scale 1..4, regular/bold and opaque/transparent. */
#define TEXT_MAX 200
static struct du_textarea text_edit;
static char *text;
#define text_len ((int)text_edit.len)
static int text_on, tx, ty, text_scale = 1, text_bold, opaque = 1;
static u8 fnt[3135];
static int fnt_synth, fnt_loaded;
static char font_file[256];
static const char font_dir[] = "/system/fonts/";
static int font_load(void)
{
    fnt_loaded = 0; fnt_synth = 0;
    char p[DU_TEXT_MAX]; u8 h[64];
    snprintf(p, sizeof(p), "%s%s", font_dir, font_file[0] ? font_file : "CIUKIOS.CFN");
    FILE *f = fopen(p, "rb");
    if (f) {
        if (fread(h, 1, 64, f) == 64 && !memcmp(h, "CIUKFNT1", 8)) {
            unsigned flags = h[44] | ((unsigned)h[45] << 8);
            fnt_synth = text_bold && !(flags & 1);
            if (!fseek(f, 64 + (text_bold && (flags & 1) ? 3135 : 0), SEEK_SET))
                fnt_loaded = fread(fnt, 1, 3135, f) == 3135;
        }
        fclose(f);
    }
    if (!fnt_loaded) {
        memcpy(fnt, paint_default_font + (text_bold ? 3135 : 0), sizeof(fnt));
        fnt_synth = 0; fnt_loaded = 1;
    }
    return fnt_loaded;
}
static int glyph_w(char ch)
{
    if (ch < 32 || ch > 126) ch = '?';
    return fnt[(unsigned char)ch - 32] + fnt_synth;
}
static void text_extent(int *w, int *h, int *last_w)
{
    int i, lw = 0, lines = 1;
    *w = 0;
    for (i = 0; i < text_len; i++) {
        if (text[i] == '\n') { lines++; lw = 0; continue; }
        lw += glyph_w(text[i]);
        if (lw > *w) *w = lw;
    }
    *w *= text_scale;
    *h = lines * 16 * text_scale;
    *last_w = lw * text_scale;
}
static void text_position(int p, int *x, int *y)
{
    int i;
    *x = tx; *y = ty;
    for (i = 0; i < p; i++) {
        if (text[i] == '\n') { *x = tx; *y += 16 * text_scale; }
        else *x += glyph_w(text[i]) * text_scale;
    }
}
static int text_at(int x, int y)
{
    int p = 0, px = tx, py = ty, w;
    if (y < ty) return 0;
    while (p < text_len) {
        if (y < py + 16 * text_scale) {
            if (text[p] == '\n') return p;
            w = glyph_w(text[p]) * text_scale;
            if (x < px + (w + 1) / 2) return p;
            px += w;
        } else if (text[p] == '\n') { px = tx; py += 16 * text_scale; }
        p++;
    }
    return p;
}
static int text_contains(int x, int y)
{
    int w, h, last;
    text_extent(&w, &h, &last);
    return x >= tx && x < tx + imax(w, 8) && y >= ty && y < ty + h;
}
static void draw_glyph(int x, int y, char ch, u32 c)
{
    int r, col, start, k, s = text_scale, gw;
    u16 base, bits;
    if (ch < 32 || ch > 126) ch = '?';
    base = 95 + (u16)(ch - 32) * 32;
    gw = imin(16, glyph_w(ch));
    for (r = 0; r < 16; r++) {
        bits = (u16)(fnt[base + r * 2] | ((u16)fnt[base + r * 2 + 1] << 8));
        if (fnt_synth) bits |= bits >> 1;
        col = 0;
        while (col < gw) {
            if (!(bits & (0x8000u >> col))) { col++; continue; }
            start = col;
            while (col < gw && (bits & (0x8000u >> col))) col++;
            for (k = 0; k < s; k++) hspan(x + start * s, x + col * s - 1, y + r * s + k, c);
        }
    }
}
static void text_render(void)
{
    int i, x, y, w, h, lw;
    restore_all();
    if (!fnt_loaded) return;
    text_extent(&w, &h, &lw);
    if (opaque && w) fill_rect(tx, ty, tx + w - 1, ty + h - 1, bg);
    x = tx; y = ty;
    for (i = 0; i < text_len; i++) {
        if (text[i] == '\n') { x = tx; y += 16 * text_scale; continue; }
        draw_glyph(x, y, text[i], fg);
        x += glyph_w(text[i]) * text_scale;
    }
}
static void text_finish(void)
{
    if (!text_on) return;
    text_on = 0;
    if (!text_len) { cancel_op(); return; }
    text[text_len] = 0;
    commit_op();
}

/* The selection; a floating one is lifted into flt and drawn over the */
/* picture at each move (the preview of the operation that lifted it). */
static int sel_on, selx, sely, selw, selh, floating, hole, holex, holey, holew, holeh;
static struct paint_image selection_mask;
static int free_select;
#define LASSO_POINTS 256
static int lassox[LASSO_POINTS],lassoy[LASSO_POINTS],lasso_count;
#define MASKED_PIXEL 0x1000000u
static void lasso_point(int x,int y)
{
    x=imax(0,imin(cv.w-1,x)); y=imax(0,imin(cv.h-1,y));
    if (lasso_count && lassox[lasso_count-1]==x && lassoy[lasso_count-1]==y)return;
    if (lasso_count==LASSO_POINTS) {
        for (int i=0;i<LASSO_POINTS/2;i++) { lassox[i]=lassox[2*i]; lassoy[i]=lassoy[2*i]; }
        lasso_count=LASSO_POINTS/2;
    }
    lassox[lasso_count]=x; lassoy[lasso_count++]=y;
    int x0=x,x1=x,y0=y,y1=y;
    for (int i=0;i<lasso_count;i++) { x0=imin(x0,lassox[i]); x1=imax(x1,lassox[i]); y0=imin(y0,lassoy[i]); y1=imax(y1,lassoy[i]); }
    selx=x0; sely=y0; selw=x1-x0+1; selh=y1-y0+1;
}
static void lasso_segment(int x0,int y0,int x1,int y1)
{
    int dx=iabs(x1-x0),dy=iabs(y1-y0),sx=x0<x1?1:-1,sy=y0<y1?1:-1,err=dx-dy;
    for (;;) {
        lasso_point(x0,y0);
        if (x0==x1 && y0==y1) break;
        int e2=2*err;
        if (e2>-dy) { err-=dy; x0+=sx; }
        if (e2<dx) { err+=dx; y0+=sy; }
    }
}
static void lasso_finish(void)
{
    if (lasso_count<3) { sel_on=0; lasso_count=0; return; }
    if (!img_alloc(&selection_mask,selw,selh)) { no_memory(); sel_on=0; lasso_count=0; return; }
    img_fill(&selection_mask,0);
    int selected=0;
    for (int y=0;y<selh;y++) {
        int cuts[LASSO_POINTS],count=0,scan=2*(sely+y)+1;
        for (int i=0,j=lasso_count-1;i<lasso_count;j=i++) {
            int ya=2*lassoy[i],yb=2*lassoy[j];
            if ((ya>scan)==(yb>scan))continue;
            int cut=2*lassox[i]+(scan-ya)*(lassox[j]-lassox[i])/(lassoy[j]-lassoy[i]);
            int at=count++;
            while (at && cuts[at-1]>cut) { cuts[at]=cuts[at-1]; at--; }
            cuts[at]=cut;
        }
        for (int i=0;i+1<count;i+=2) {
            int left=imax(0,cuts[i]/2-selx),right=imin(selw,cuts[i+1]/2-selx);
            if (right>left) { pixel_fill(rowp(&selection_mask,y)+left,(size_t)(right-left),1); selected=1; }
        }
    }
    lasso_count=0;
    if (!selected) { img_free(&selection_mask); sel_on=0; }
}
static u32 hole_c;
static void mark(int x0, int x1, int y)
{
    dmg_add(x0, y, x1, y);
    if (by1 < by0) { bx0 = x0; by0 = y; bx1 = x1; by1 = y; }
    else { bx0 = imin(bx0, x0); by0 = imin(by0, y); bx1 = imax(bx1, x1); by1 = imax(by1, y); }
}
static void sel_damage(void)
{
    if (sel_on) dmg_add(selx - 1, sely - 1, selx + selw, sely + selh);
}
static void float_render(void)
{
    int y, x, x0, x1, cy;
    fptr s, d;
    restore_all();
    if (hole) {
        if (!selection_mask.pixels) fill_rect(holex, holey, holex + holew - 1, holey + holeh - 1, hole_c);
        else for (y=0;y<holeh;y++) for (x=0;x<holew;x++)
            if (selection_mask.pixels[y*holew+x])plot(holex+x,holey+y,hole_c);
    }
    for (y = 0; y < flt.h; y++) {
        cy = sely + y;
        if (cy < 0 || cy >= cv.h) continue;
        x0 = imax(0, -selx); x1 = imin(flt.w, cv.w - selx);
        if (x0 >= x1 || !touch(cy)) continue;
        {
            s = rowp(&flt, y); d = rowp(&cv, cy);
            for (x = x0; x < x1; x++) if (s[x] != MASKED_PIXEL && (opaque || s[x] != bg)) d[selx + x] = s[x];
        }
        mark(selx + x0, selx + x1 - 1, cy);
    }
}
static void no_memory(void);
static int lift(int copy)
{
    int y;
    if (floating) return 1;
    if (!sel_on || selw <= 0 || selh <= 0) return 0;
    if (!alloc_retry(&flt, selw, selh)) { no_memory(); return 0; }
    for (y = 0; y < selh; y++)
        memcpy(rowp(&flt, y), rowp(&cv, sely + y) + selx, (size_t)selw * sizeof(u32));
    if (selection_mask.pixels) for (y=0;y<selh;y++) for (int x=0;x<selw;x++)
        if (!selection_mask.pixels[y*selw+x])rowp(&flt,y)[x]=MASKED_PIXEL;
    begin_op(1);

    floating = 1;
    hole = !copy; holex = selx; holey = sely; holew = selw; holeh = selh; hole_c = bg;
    float_render();
    return 1;
}
static void drop_selection(void)
{
    sel_damage();
    if (floating) {
        commit_op();
        img_free(&flt);
        floating = 0;
        }
    sel_on = 0;
    img_free(&selection_mask); lasso_count=0;
}
/* Copy the selection (or the floating pixels) to the clipboard. */
/* The selected pixels as an image of their own (unselected pixels of a free-form selection MASKED_PIXEL). */
static int selection_image(struct paint_image *dst)
{
    int y;
    struct paint_image *src = floating ? &flt : &cv;
    int x0 = floating ? 0 : selx, y0 = floating ? 0 : sely;
    if (!sel_on) return 0;
    struct paint_image next;
    if (!img_alloc(&next, selw, selh)) { no_memory(); return 0; }
    img_free(dst); *dst=next;
    for (y = 0; y < selh; y++)
        memcpy(rowp(dst, y), rowp(src, y0 + y) + x0, (size_t)selw * sizeof(u32));
    if (!floating && selection_mask.pixels) for (y=0;y<selh;y++) for (int x=0;x<selw;x++)
        if (!selection_mask.pixels[y*selw+x])rowp(dst,y)[x]=MASKED_PIXEL;
    return 1;
}
static int copy_selection(void)
{
    if (!selection_image(&clip)) return 0;
#ifdef SYSTEM_CLIPBOARD
    uint32_t *rgb=malloc((size_t)clip.w*clip.h*4);
    void *dib=NULL; uint32_t bytes=0; int error=-ENOMEM;
    if (rgb) {
        for (int yy=0;yy<clip.h;yy++) for (int x=0;x<clip.w;x++) {
            unsigned c=rowp(&clip,yy)[x]; if (c==MASKED_PIXEL) c=bg;
            rgb[yy*clip.w+x]=c;
        }
        error=clip_dib_encode(rgb,clip.w,clip.w,clip.h,&dib,&bytes); free(rgb);
    }
    if (!error) {
        error=du_clip_open();
        if (!error) { error=du_clip_empty(); if (!error) error=du_clip_put(DESK_CF_DIB,dib,bytes); int closed=du_clip_close(); if (!error) error=closed; }
    }
    free(dib);
    if (error) { du_message(ui,999,_("Clipboard"),_("The picture could not be copied to the clipboard."),DU_DLG_ICON_INFO,NULL,0,0,0); return 0; }
#endif
    return 1;
}
static void clear_selection(void)
{
    if (!sel_on) return;
    sel_damage();
    if (floating) {
        img_free(&flt);
        flt.h = 0;
        float_render();                        /* the hole alone */
        floating = 0;
        commit_op();
    } else {
        begin_op(0);
        if (!selection_mask.pixels) fill_rect(selx, sely, selx + selw - 1, sely + selh - 1, bg);
        else for (int y=0;y<selh;y++) for (int x=0;x<selw;x++)
            if (selection_mask.pixels[y*selw+x])plot(selx+x,sely+y,bg);
        commit_op();
    }
    sel_on = 0;
    img_free(&selection_mask); lasso_count=0;
}

/* ------------------------------------------------------------------ */
/* Whole-picture changes                                               */
static int scx, scy;
/* A new canvas replaces the picture; the old one is the undo copy. */
static void replace_canvas(struct paint_image *n)
{
    old = cv;
    cv = *n;
    undo_kind = U_IMAGE; undone = 0; dirty = 1;
    sel_on = 0;
    scx = scy = 0;
}
static int make_room(void)
{
    if (op_open) return 0;
    drop_undo();
    pool_free();
    return 1;
}
/* 1 flip horizontal, 2 flip vertical, 3 rotate 90, 4 rotate 180, 5 rotate 270, 6 invert */
static void rotate_into(struct paint_image *src, struct paint_image *dst, int kind)
{
    int x, y;
    fptr d;
    for (y = 0; y < dst->h; y++) {
        d = rowp(dst, y);
        for (x = 0; x < dst->w; x++)
            d[x] = kind == 3 ? rowp(src, src->h - 1 - x)[y] : rowp(src, x)[src->w - 1 - y];
    }
}
static void transform_rows(struct paint_image *m, int kind, int canvas)
{
    int y, x, n;
    fptr a, b;
    u32 t;
    if (kind == 4) { transform_rows(m, 1, canvas); transform_rows(m, 2, canvas); return; }
    if (kind == 2) {
        for (y = 0; y < m->h / 2; y++) {
            if (canvas && (!touch(y) || !touch(m->h - 1 - y))) return;
            a = rowp(m, y); b = rowp(m, m->h - 1 - y);
            for (x = 0; x < m->w; x++) { t = a[x]; a[x] = b[x]; b[x] = t; }
        }
        return;
    }
    for (y = 0; y < m->h; y++) {
        if (canvas && !touch(y)) continue;
        a = rowp(m, y);
        if (kind == 1) for (x = 0, n = m->w - 1; x < n; x++, n--) { t = a[x]; a[x] = a[n]; a[n] = t; }
        else for (x = 0; x < m->w; x++) a[x] = a[x] != MASKED_PIXEL ? a[x] ^ 0xffffffu : a[x];
    }
}
static void transform(int kind)
{
    struct paint_image n;
    if (sel_on) {
        if (!lift(0)) return;
        if (kind == 3 || kind == 5) {
            if (!img_alloc(&n, flt.h, flt.w)) { no_memory(); return; }
            rotate_into(&flt, &n, kind);
            img_free(&flt);
            flt = n;
            selx += (selw - flt.w) / 2; sely += (selh - flt.h) / 2;
            sel_damage();
            selw = flt.w; selh = flt.h;
        } else transform_rows(&flt, kind, 0);
        sel_damage();
        float_render();
        return;
    }
    if (kind == 3 || kind == 5) {
        if (op_open) return;
        if (!img_alloc(&n, cv.h, cv.w)) { no_memory(); return; }
        make_room();
        rotate_into(&cv, &n, kind);
        replace_canvas(&n);
        dmg_all();
        return;
    }
    begin_op(0);
    transform_rows(&cv, kind, 1);
    dmg_all();
    commit_op();
}
static int resize_canvas(int w, int h)
{
    struct paint_image n;
    int y;
    if (op_open) return 0;
    if (!img_alloc(&n, w, h)) { no_memory(); return 0; }
    make_room();
    img_fill(&n, bg);
    for (y = 0; y < imin(h, cv.h); y++) memcpy(rowp(&n, y), rowp(&cv, y), (size_t)imin(w, cv.w) * sizeof(u32));
    replace_canvas(&n);
    return 1;
}

static const char *const tool_names[NTOOLS] = {
    N_("Select"), N_("Eraser"), N_("Fill"), N_("Pick Colour"), N_("Magnifier"), N_("Pencil"), N_("Brush"), N_("Airbrush"),
    N_("Text"), N_("Line"), N_("Curve"), N_("Rectangle"), N_("Polygon"), N_("Ellipse"), N_("Rounded Rectangle") };
static const char *const tool_hints[NTOOLS] = {
    N_("Drag to select a rectangle; drag inside it to move it (Ctrl: a copy)."),
    N_("Erases to the background colour. Right button: only the foreground colour."),
    N_("Fills a closed area with the colour."),
    N_("Takes a colour from the picture."),
    N_("Left click: closer. Right click: farther."),
    N_("Draws freehand lines one pixel wide."),
    N_("Paints with the brush shape chosen below."),
    N_("Sprays the colour; hold the button to spray more."),
    N_("Click where the text goes, then type. Click again to place it."),
    N_("Draws a straight line with the width chosen below."),
    N_("Draw a line, then drag twice to bend it."),
    N_("Draws a rectangle in the style chosen below."),
    N_("Drag the first side, click each corner, double-click to close."),
    N_("Draws an ellipse in the style chosen below."),
    N_("Draws a rectangle with rounded corners.") };
/* Tool box pictures, 16 x 16: . face  # ink  + shadow  o paper  p rose
 * y yellow  w brown  b blue  l light. */
static const char *const glyph_src[NTOOLS] = {
    /* select */
    "................"
    "................"
    "..##.##.##.###.."
    "..#..........#.."
    "................"
    "..#..........#.."
    "..#..........#.."
    "................"
    "..#..........#.."
    "..#..........#.."
    "................"
    "..#..........#.."
    "..#..........#.."
    "..##.##.##.##..."
    "................"
    "................",
    /* eraser */
    "................"
    "................"
    "................"
    "......#########."
    ".....#ooooooo#.."
    ".....#ooooooo#.."
    "....#ooooooo#..."
    "....#ooooooo#..."
    "...##########..."
    "...#ppppppp#...."
    "..##pppppp#....."
    "..#ppppppp#....."
    ".#########......"
    ".+++++++++......"
    "................"
    "................",
    /* fill */
    "................"
    ".........#..#..."
    "........#o##.#.."
    "......##oll#..#."
    ".....#ooll#l#..."
    "....#ollllll#..."
    "...bollllllll#.."
    "..b.#lllllllll#."
    "..b.#llllllll#.."
    ".b...#llllll#..."
    ".bb...#llll#...."
    ".bb....#ll#....."
    ".b.....#l#......"
    ".b......#......."
    "................"
    "................",
    /* pick */
    "................"
    "...........###.."
    "..........#####."
    "..........#####."
    ".........######."
    "........#o####.."
    ".......#ooo#...."
    "......#obo#....."
    ".....#obo#......"
    "....#obo#......."
    "...#obo#........"
    "....#o#........."
    "...#.#.........."
    "..b............."
    ".#.............."
    "................",
    /* zoom */
    "................"
    "....####........"
    "...#llll#......."
    "..#lollll#......"
    ".#lollllll#....."
    ".#lollllll#....."
    ".#llllllll#....."
    ".#llllllll#....."
    "..#llllll#......"
    "...#llll#.w....."
    "....####.#ww...."
    "..........#ww..."
    "...........#ww.."
    "............#ww."
    ".............#ww"
    "..............w.",
    /* pencil */
    "................"
    "................"
    "...........pp..."
    "..........#opp.."
    ".........#oyypp."
    "........#oyyyyp."
    ".......#oyyyy#.."
    "......#oyyyy#..."
    ".....#oyyyy#...."
    "....#oyyyy#....."
    "....##yyy#......"
    "...#ww#y#......."
    "...#ww##........"
    "..#w##.........."
    ".###............"
    "................",
    /* brush */
    "................"
    ".............w#."
    "............w#w."
    "...........w#w.."
    "..........w#w..."
    ".........w#w...."
    ".......#w#w....."
    "......#+#w......"
    ".....#+++#......"
    "....###+#......."
    "...#####........"
    "..#####........."
    "..####.........."
    ".####..........."
    ".#.............."
    "................",
    /* air */
    "................"
    "....b.....#....."
    "......b..####..."
    "..b......####..."
    ".....b...####..."
    ".b......######.."
    "...b..b.#o+++#.."
    "........#o+++#.."
    ".b..b...#o+++#.."
    "........#o+++#.."
    "........#o+++#.."
    "........#o+++#.."
    "........#o+++#.."
    "........#o+++#.."
    "........######.."
    "................",
    /* text */
    "................"
    "................"
    ".......##......."
    ".......###......"
    "......##.#......"
    "......##.##....."
    "......##.##....."
    ".....##...##...."
    ".....##...##...."
    "....########...."
    "....##.....##..."
    "....##.....##..."
    "...##.......##.."
    "..####.....####."
    "................"
    "................",
    /* line */
    "................"
    "................"
    ".............#.."
    "............#..."
    "...........#...."
    "..........#....."
    ".........#......"
    "........#......."
    ".......#........"
    "......#........."
    ".....#.........."
    "....#..........."
    "...#............"
    "..#............."
    "................"
    "................",
    /* curve */
    "................"
    "................"
    "................"
    ".............#.."
    ".............#.."
    ".............#.."
    "......##.....#.."
    ".....#..#....#.."
    "....#....#..#..."
    "....#.....##...."
    "...#............"
    "...#............"
    "..#............."
    "................"
    "................"
    "................",
    /* rect */
    "................"
    "................"
    "................"
    "..############.."
    "..#..........#.."
    "..#..........#.."
    "..#..........#.."
    "..#..........#.."
    "..#..........#.."
    "..#..........#.."
    "..#..........#.."
    "..#..........#.."
    "..############.."
    "................"
    "................"
    "................",
    /* poly */
    "................"
    "................"
    "........##......"
    "....####..#....."
    "..##.......#...."
    "...##......#...."
    ".....#......#..."
    "......#......#.."
    ".....#......#..."
    ".....#......#..."
    "....#......#...."
    "...##.....#....."
    ".....###..#....."
    "........##......"
    "................"
    "................",
    /* ellipse */
    "................"
    "................"
    "................"
    ".....######....."
    "...##......##..."
    "..#..........#.."
    ".#............#."
    ".#............#."
    ".#............#."
    ".#............#."
    "..#..........#.."
    "...##......##..."
    ".....######....."
    "................"
    "................"
    "................",
    /* rrect */
    "................"
    "................"
    "................"
    "...##########..."
    "..#..........#.."
    ".#............#."
    ".#............#."
    ".#............#."
    ".#............#."
    ".#............#."
    ".#............#."
    "..#..........#.."
    "...##########..."
    "................"
    "................"
    "................",
};
static int tool = T_PENCIL, prev_tool = T_PENCIL, tool_hot = -1;
static int eraser_size = 1, brush_kind = PEN_ROUND, brush_size = 1, zoom = 1;
static const int eraser_px[4] = { 4, 6, 8, 10 };
static const int brush_px[3] = { 8, 5, 2 };
static const int zooms[5] = { 1, 2, 4, 6, 8 };

/* Client coordinates: same 60px toolbox, 44px palette, 20px status. */
#define TB_W 60
#define CB_H 44
#define SB_H 20
#define OPT_W 52
#define OPT_H 80
static int show_tools = 1, show_colors = 1, show_status = 1, show_grid;
/* fx-gap61 G3 round 2: View > Zoom > Show Thumbnail, View > View Bitmap and File > Print Preview. */
static int show_thumb, view_bitmap, preview_on;
static char mru[PAINT_MRU][DU_TEXT_MAX]; static unsigned mru_count;   /* File menu: the recent files, newest first */
static char mru_label[PAINT_MRU][72];
static int W, H, tby, optx, opty, cby, sby, vx, vy, vw, vh;
static int partial_layout;
static int ptr_x = -1, ptr_y;
static int page_w(void) { return imax(1, (vw - 8) / zoom); }
static int page_h(void) { return imax(1, (vh - 8) / zoom); }
static void clamp_scroll(void)
{
    scx = imax(0, imin(scx, cv.w - page_w()));
    scy = imax(0, imin(scy, cv.h - page_h()));
}
static int i2sx(int ix) { return vx + 4 + (ix - scx) * zoom; }
static int i2sy(int iy) { return vy + 4 + (iy - scy) * zoom; }
static int s2i(int d, int sc) { return sc + (d >= 0 ? d / zoom : -((zoom - 1 - d) / zoom)); }
static void to_img(int sx, int sy, int *x, int *y) { *x = s2i(sx - vx - 4, scx); *y = s2i(sy - vy - 4, scy); }
/* View > Zoom > Show Thumbnail: the whole picture at normal size (reduced to fit when it is larger) in the lower right corner
 * of the picture area, under a caption. Windows 98 shows it in a small window; the picture area is this window's own surface. */
#define THUMB_CAP 14
static void thumb_size(int *pw, int *ph)
{
    int mw = imin(160, imax(8, (vw - 16) / 2)), mh = imin(120, imax(8, (vh - 16 - THUMB_CAP) / 2));
    int w = cv.w, h = cv.h;
    if (w > mw || h > mh) {
        if ((long)w * mh > (long)h * mw) { h = imax(1, (int)((long)h * mw / w)); w = mw; }
        else { w = imax(1, (int)((long)w * mh / h)); h = mh; }
    }
    *pw = w; *ph = h;
}
static struct du_rect thumb_box(void)
{
    int w, h; thumb_size(&w, &h);
    int ow = imax(w, du_text_width(_("Thumbnail")) + 8) + 4, oh = h + 4 + THUMB_CAP;
    return (struct du_rect){vx + vw - ow - 8, vy + vh - oh - 8, ow, oh};
}
static void flush(void)
{
    if (dx1>=dx0 && dy1>=dy0) {
        struct du_rect r={vx+4+(dx0-scx)*zoom,vy+4+(dy0-scy)*zoom,
                          (dx1-dx0+1)*zoom,(dy1-dy0+1)*zoom};
        du_invalidate(ui,du_intersection(r,(struct du_rect){vx,vy,vw,vh}));
        if (show_thumb && zoom>1 && !view_bitmap && !preview_on) du_invalidate(ui,thumb_box());
    }
    dx0=dy0=0; dx1=dy1=-1;
}
static void scroll_canvas(int old_x, int old_y)
{
    clamp_scroll(); int dx=(old_x-scx)*zoom,dy=(old_y-scy)*zoom;
    if (!dx && !dy) return;
    struct du_rect viewport={vx+4,vy+4,vw-4,vh-4};
    du_scroll(ui,viewport,dx,dy);
    /* The brush preview stays at the pointer while the image moves. */
    if (tool==T_BRUSH || tool==T_ERASER || tool==T_AIR) {
        int radius=20*zoom;
        struct du_rect r={ui->mouse_x-radius,ui->mouse_y-radius,2*radius+1,2*radius+1};
        du_invalidate(ui,du_intersection(viewport,r)); r.x+=dx;r.y+=dy;
        du_invalidate(ui,du_intersection(viewport,r));
    }
}

static char path[DU_TEXT_MAX], status_title[DESK_TITLE_MAX + 1];
static void update_title(void)
{
    const char *name = strrchr(path, '/'); name = name ? name + 1 : path;
    snprintf(status_title, sizeof(status_title), "%.70s - CiukPaint", path[0] ? name : _("Untitled"));
    desk_caption_clean(status_title);
    if (title_cb) title_cb(callback_host, status_title);
}
static void message(const char *msg) { du_message(ui, 999, "CiukPaint", msg, DU_DLG_ICON_INFO, NULL, 0, 0, 0); }
static void no_memory(void) { message(_("There is not enough memory. Make the picture smaller or close other programs.")); }

static int curve_stage, drag, drag_mode;
static void finish_pending(void);

static int new_image(int w, int h)
{
    struct paint_image next = {0};
    if (!img_alloc(&next, w, h)) { no_memory(); return 0; }
    finish_pending(); drop_selection(); drop_undo(); pool_free(); img_free(&cv);
    cv = next; img_fill(&cv, WHITE);
    image_revision++; path[0] = 0; dirty = 0; scx = scy = 0; update_title(); return 1;
}
static void set_zoom(int z, int cx, int cy)
{
    int i;
    if (z < 1) z = 1;
    if (z > 8) z = 8;
    for (i = 0; i < 5 && zooms[i] < z; i++) ;
    z = zooms[i < 5 ? i : 4];
    if (z == zoom) return;
    zoom = z;
    layout();
    scx = cx - page_w() / 2; scy = cy - page_h() / 2;
    clamp_scroll();

}
static int zoom_step(int dir)
{
    int i;
    for (i = 0; i < 5 && zooms[i] != zoom; i++) ;
    i += dir;
    return zooms[i < 0 ? 0 : i > 4 ? 4 : i];
}
static void select_tool(int t)
{
    if (t == tool) return;
    finish_pending();
    if (t != T_SELECT) drop_selection();
    if (tool != T_PICK && tool != T_ZOOM) prev_tool = tool;
    tool = t;
    status[0] = 0;
}

static void undo(int redo)
{
    if (!redo && op_open) {                 /* the operation in progress */
        if (text_on) { text_on = 0; }
        if (floating) { img_free(&flt); floating = 0; }
        npt = 0; curve_stage = 0;
        sel_on = 0;
        cancel_op();
        img_free(&selection_mask); lasso_count=0;
        dmg_all();
        return;
    }
    if (!undo_kind || undone != redo) return;
    sel_on = 0; img_free(&selection_mask); lasso_count=0;
    if (undo_kind == U_ROWS) swap_rows();
    else { struct paint_image t = old; old = cv; cv = t; clamp_scroll(); }
    undone = !redo;
    dirty = 1;
    dmg_all();
}
static int text_paste_available(void)
{
#ifdef SYSTEM_CLIPBOARD
    return du_clip_available(DESK_CF_UNICODETEXT)>0;
#else
    return !!du_clipboard_get()[0];
#endif
}
static int bitmap_paste_available(void)
{
#ifdef SYSTEM_CLIPBOARD
    return du_clip_available(DESK_CF_DIB)>0;
#else
    return !!clip.pixels;
#endif
}
static void paste_clip(void);
static void paste(void)
{
#ifdef SYSTEM_CLIPBOARD
    void *dib=NULL; uint32_t bytes=0,*rgb=NULL; unsigned width=0,height=0;
    int error=du_clip_open(); if (error) return;
    error=du_clip_get(DESK_CF_DIB,&dib,&bytes); du_clip_close();
    if (!error) error=clip_dib_decode(dib,bytes,&rgb,&width,&height);
    free(dib);
    if (error || width>PAINT_MAX_AXIS || height>PAINT_MAX_AXIS || (uint64_t)width*height>PAINT_MAX_PIXELS) { free(rgb); return; }
    struct paint_image image={(int)width,(int)height,rgb};
    img_free(&clip); clip=image;
#endif
    paste_clip();
}
/* The floating selection made of `clip` at the top left of the view (Edit > Paste and Paste From). */
static void paste_clip(void)
{
    int y;
    if (!clip.pixels) return;
    struct paint_image next;
    if (!img_alloc(&next, clip.w, clip.h)) { no_memory(); return; }
    for (y = 0; y < clip.h; y++) memcpy(rowp(&next, y), rowp(&clip, y), (size_t)clip.w * sizeof(u32));
    finish_pending();
    drop_selection();
    flt=next;
    begin_op(1);

    floating = 1; hole = 0;
    sel_on = 1; selx = scx; sely = scy; selw = clip.w; selh = clip.h;
    if (tool != T_SELECT) { prev_tool = tool; tool = T_SELECT; }
    float_render();
    sel_damage();

}

/* Pointer on the picture                                              */
#define DM_NONE   0
#define DM_FREE   1
#define DM_SHAPE  2
#define DM_NEWSEL 3
#define DM_MOVE   4
#define DM_CURVE  5
#define DM_POLY   6
static int ax, ay, lx, ly, offx, offy, drag_btn;
static int cvx[4], cvy[4], rbx, rby;         /* curve points; polygon rubber point */
static u32 c1, c2;
static uint64_t poly_tick;
static int shape_btn;             /* the button that started a curve or polygon */
static void set_tool_pen(void)
{
    pen_replace = -1;
    if (tool == T_PENCIL) { pen_kind = PEN_DOT; pen_size = 1; }
    else if (tool == T_BRUSH) { pen_kind = brush_kind; pen_size = brush_px[brush_size]; if (pen_size == 2 && brush_kind == PEN_ROUND) pen_kind = PEN_SQUARE; }
    else if (tool == T_ERASER) { pen_kind = PEN_SQUARE; pen_size = eraser_px[eraser_size]; if (drag_btn == 2) pen_replace = fg; }
    else set_line_pen();
}
static void constrain(int *x, int *y, int line45)
{
    int dx = *x - ax, dy = *y - ay, m;
    if (!(ui->modifiers & DU_SHIFT)) return;
    if (line45) {
        if (iabs(dx) > 2 * iabs(dy)) { *y = ay; return; }
        if (iabs(dy) > 2 * iabs(dx)) { *x = ax; return; }
    }
    m = imin(iabs(dx), iabs(dy));
    *x = ax + (dx < 0 ? -m : m);
    *y = ay + (dy < 0 ? -m : m);
}
static void render_shape(int x, int y)
{
    restore_all();
    set_line_pen();
    constrain(&x, &y, tool == T_LINE);
    lx = x; ly = y;
    if (tool == T_LINE) line(ax, ay, x, y, c1);
    else draw_shape(tool == T_RECT ? SH_RECT : tool == T_ELLIPSE ? SH_ELLIPSE : SH_RRECT, ax, ay, x, y, c1, c2);
}
static void render_curve(void)
{
    restore_all();
    set_line_pen();
    bezier(cvx[0] * 8L, cvy[0] * 8L, cvx[1] * 8L, cvy[1] * 8L, cvx[2] * 8L, cvy[2] * 8L,
           cvx[3] * 8L, cvy[3] * 8L, 6, c1);
}
static void render_poly(int close)
{
    int i;
    restore_all();
    set_line_pen();
    if (close) {
        if (fill_style != ST_OUTLINE) poly_fill(npt, fill_style == ST_SOLID ? c1 : c2);
        if (fill_style != ST_SOLID) for (i = 0; i < npt; i++) line(ptx[i], pty[i], ptx[(i + 1) % npt], pty[(i + 1) % npt], c1);
        return;
    }
    for (i = 0; i + 1 < npt; i++) line(ptx[i], pty[i], ptx[i + 1], pty[i + 1], c1);
    line(ptx[npt - 1], pty[npt - 1], rbx, rby, c1);
}
static void poly_finish(void)
{
    if (!npt) return;
    if (npt >= 2) {

        render_poly(1);
        commit_op();

    } else cancel_op();
    npt = 0;
}
static void curve_finish(void)
{
    if (!curve_stage) return;
    commit_op();
    curve_stage = 0;
}
static void finish_pending(void)
{
    text_finish();
    poly_finish();
    curve_finish();
}

static int inside_sel(int x, int y)
{
    if (!sel_on || x<selx || x>=selx+selw || y<sely || y>=sely+selh)return 0;
    if (floating)return rowp(&flt,y-sely)[x-selx]!=MASKED_PIXEL;
    return !selection_mask.pixels || rowp(&selection_mask,y-sely)[x-selx];
}
static void tool_down(int x, int y, int btn)
{
    u32 c;
    c1 = btn == 1 ? fg : bg; c2 = btn == 1 ? bg : fg;
    ax = lx = x; ay = ly = y;
    drag_btn = btn;
    drag_mode = DM_NONE;
    set_tool_pen();
    switch (tool) {
    case T_SELECT:
        if (inside_sel(x, y)) {
            if (!floating && !lift((ui->modifiers & DU_CTRL) != 0)) return;
            offx = x - selx; offy = y - sely;
            drag_mode = DM_MOVE;
        } else {
            drop_selection();
            x = imax(0, imin(x, cv.w - 1)); y = imax(0, imin(y, cv.h - 1));
            ax = x; ay = y;
            sel_on = 1; selx = x; sely = y; selw = selh = 1;
            if (free_select)lasso_point(x,y);
            drag_mode = DM_NEWSEL;
        }
        break;
    case T_ERASER:
        begin_op(0); stamp(x, y, bg); drag_mode = DM_FREE; break;
    case T_PENCIL: case T_BRUSH:
        begin_op(0); stamp(x, y, c1); drag_mode = DM_FREE; break;
    case T_AIR:
        begin_op(0); spray(x, y, c1); drag_mode = DM_FREE; break;
    case T_FILL:
        begin_op(0); flood(x, y, c1); commit_op();

        return;
    case T_PICK:
        if (x < 0 || y < 0 || x >= cv.w || y >= cv.h) return;
        c = pixel(x, y);
        if (btn == 1) fg = c; else bg = c;

        tool = prev_tool;

        return;
    case T_ZOOM:
        set_zoom(zoom_step(btn == 1 ? 1 : -1), x, y);
        tool = prev_tool;

        return;
    case T_TEXT:
        if (text_on) { text_finish(); return; }
        if (!fnt_loaded) font_load();
        begin_op(1);

        du_ta_set_text(&text_edit, "", 0);
        text_on = 1; tx = x; ty = y;

        return;
    case T_LINE: case T_RECT: case T_ELLIPSE: case T_RRECT:
        begin_op(1);

        drag_mode = DM_SHAPE;
        render_shape(x, y);
        break;
    case T_CURVE:
        if (!curve_stage) {
            begin_op(1);

            cvx[0] = cvx[1] = cvx[2] = cvx[3] = x; cvy[0] = cvy[1] = cvy[2] = cvy[3] = y;
            shape_btn = btn;
        } else {
            c1 = shape_btn == 1 ? fg : bg;
            cvx[curve_stage] = x; cvy[curve_stage] = y;
            if (curve_stage == 1) { cvx[2] = x; cvy[2] = y; }
        }
        drag_mode = DM_CURVE;
        render_curve();
        break;
    case T_POLY:
        if (!npt) {
            begin_op(1);
            ptx[0] = x; pty[0] = y; npt = 1; shape_btn = btn;
            rbx = x; rby = y;
            poly_tick = (ui->now / 1000000ull);
            render_poly(0);
            drag_mode = DM_POLY;
            break;
        }
        c1 = shape_btn == 1 ? fg : bg; c2 = shape_btn == 1 ? bg : fg;
        if (((ui->now / 1000000ull) - poly_tick < (unsigned)500 && iabs(x - rbx) <= 3 && iabs(y - rby) <= 3) ||
            (npt > 2 && iabs(x - ptx[0]) <= 3 && iabs(y - pty[0]) <= 3) || npt >= MAXPT - 1) {
            poly_finish();
            return;
        }
        poly_tick = (ui->now / 1000000ull);
        rbx = x; rby = y;
        render_poly(0);
        drag_mode = DM_POLY;
        break;
    }
    drag = btn;
}
static void tool_move(int x, int y)
{
    ptr_x = x; ptr_y = y;
    switch (drag_mode) {
    case DM_FREE:
        set_tool_pen();
        if (tool == T_AIR) spray_line(lx,ly,x,y,c1);
        else line(lx, ly, x, y, tool == T_ERASER ? bg : c1);
        lx = x; ly = y;
        break;
    case DM_SHAPE: render_shape(x, y); break;
    case DM_NEWSEL:
        sel_damage();
        x = imax(0, imin(x, cv.w - 1)); y = imax(0, imin(y, cv.h - 1));
        if (free_select) { lasso_segment(lx,ly,x,y); lx=x; ly=y; }
        else {
            selx = imin(ax, x); sely = imin(ay, y);
            selw = iabs(x - ax) + 1; selh = iabs(y - ay) + 1;
        }
        sel_damage();
        break;
    case DM_MOVE:
        if (x - offx == selx && y - offy == sely) break;
        sel_damage();
        selx = x - offx; sely = y - offy;
        sel_damage();
        float_render();
        break;
    case DM_CURVE:
        if (!curve_stage) { cvx[3] = cvx[2] = x; cvy[3] = cvy[2] = y; }
        else { cvx[curve_stage] = x; cvy[curve_stage] = y; if (curve_stage == 1) { cvx[2] = x; cvy[2] = y; } }
        render_curve();
        break;
    case DM_POLY: rbx = x; rby = y; render_poly(0); break;
    }
}
static void tool_up(int x, int y)
{
    int m = drag_mode;
    tool_move(x, y);
    drag = 0;
    drag_mode = DM_NONE;
    switch (m) {
    case DM_FREE: commit_op(); pen_replace = -1;  break;
    case DM_SHAPE: commit_op();  break;
    case DM_NEWSEL:
        if (free_select)lasso_finish();
        else if (selw < 2 && selh < 2) sel_on = 0;
        break;
    case DM_MOVE:

        break;
    case DM_CURVE:
        if (++curve_stage == 3) curve_finish();
        break;
    case DM_POLY:
        if (npt < MAXPT - 1 && (npt == 1 || rbx != ptx[npt - 1] || rby != pty[npt - 1])) { ptx[npt] = rbx; pty[npt] = rby; npt++; }
        break;
    }

}

/* Native menus. Scan codes match libdeskui's keymap/accelerator handling. */
#define ITEM(label, id, key, mod) {label, id, key, mod, 0}
#define SEP {"", 0, 0, 0, DU_ITEM_SEPARATOR}
/* fx-gap61 G3 round 2: the Windows 98 File menu (Print Preview, Send, the recent files before Exit). file_base is the fixed
 * part; mru_sync builds file_items from it and the recent file list. */
static struct du_menu_item file_base[] = {
    ITEM(NC_("menu:paint-file", "&New"), M_NEW, 0x31, DU_CTRL), ITEM(NC_("menu:paint-file", "&Open..."), M_OPEN, 0x18, DU_CTRL),
    ITEM(NC_("menu:paint-file", "&Save"), M_SAVE, 0x1f, DU_CTRL), ITEM(NC_("menu:paint-file", "Save &As..."), M_SAVEAS, 0, 0), SEP,
    ITEM(NC_("menu:paint-file", "Print Pre&view"), M_PREVIEW, 0, 0),
    ITEM(NC_("menu:paint-file", "Page Set&up..."), M_PAGESETUP, 0, 0), ITEM(NC_("menu:paint-file", "&Print..."), M_PRINT, 0x19, DU_CTRL),
    ITEM(NC_("menu:paint-file", "Sen&d..."), M_SEND, 0, 0), SEP,
    ITEM(NC_("menu:paint-file", "Set As &Wallpaper (Tiled)"), M_WALL_TILE, 0, 0), ITEM(NC_("menu:paint-file", "Set As Wallpaper (&Centered)"), M_WALL_CENTER, 0, 0), SEP,
    ITEM(NC_("menu:paint-file", "E&xit"), M_EXIT, DU_KEY_F4, DU_ALT) };
#define FILE_BASE_N (sizeof(file_base) / sizeof(file_base[0]))
static struct du_menu_item file_items[FILE_BASE_N + PAINT_MRU + 1];
static struct du_menu_item edit_items[] = {
    ITEM(NC_("menu:paint-edit", "&Undo"), M_UNDO, 0x2c, DU_CTRL), ITEM(NC_("menu:paint-edit", "&Repeat"), M_REDO, 0x15, DU_CTRL), SEP,
    ITEM(NC_("menu:paint-edit", "Cu&t"), M_CUT, 0x2d, DU_CTRL), ITEM(NC_("menu:paint-edit", "&Copy"), M_COPY, 0x2e, DU_CTRL),
    ITEM(NC_("menu:paint-edit", "&Paste"), M_PASTE, 0x2f, DU_CTRL), ITEM(NC_("menu:paint-edit", "C&lear Selection"), M_CLEARSEL, DU_KEY_DELETE, 0),
    ITEM(NC_("menu:paint-edit", "Select &All"), M_SELALL, 0x1e, DU_CTRL), SEP,
    ITEM(NC_("menu:paint-edit", "C&opy To..."), M_COPYTO, 0, 0), ITEM(NC_("menu:paint-edit", "Paste &From..."), M_PASTEFROM, 0, 0) };
static struct du_menu_item view_items[] = {
    ITEM(NC_("menu:paint-view", "&Tool Box"), M_TOOLBOX, 0x14, DU_CTRL), ITEM(NC_("menu:paint-view", "&Colour Box"), M_COLORBOX, 0x26, DU_CTRL),
    ITEM(NC_("menu:paint-view", "&Status Bar"), M_STATUS, 0, 0), SEP, ITEM(NC_("menu:paint-view", "Zoom &In"), M_ZOOMIN, DU_KEY_PGDN, DU_CTRL),
    ITEM(NC_("menu:paint-view", "Zoom &Out"), M_ZOOMOUT, DU_KEY_PGUP, DU_CTRL), ITEM(NC_("menu:paint-view", "&1x (Actual Size)"), M_Z1, 0, 0),
    ITEM("&2x", M_Z2, 0, 0), ITEM("&4x", M_Z4, 0, 0), ITEM("&6x", M_Z6, 0, 0), ITEM("&8x", M_Z8, 0, 0), /* l10n-ignore: zoom factors */
    ITEM(NC_("menu:paint-view", "C&ustom Zoom..."), M_ZOOM_CUSTOM, 0, 0), SEP,
    ITEM(NC_("menu:paint-view", "Show &Grid"), M_GRID, 0x22, DU_CTRL), ITEM(NC_("menu:paint-view", "Show T&humbnail"), M_THUMB, 0, 0), SEP,
    ITEM(NC_("menu:paint-view", "View &Bitmap"), M_VIEWBMP, 0x21, DU_CTRL), ITEM(NC_("menu:paint-view", "Text &Font..."), M_FONT, 0, 0) };
static struct du_menu_item image_items[] = {
    ITEM(NC_("menu:paint-image", "&Flip/Rotate..."), M_FLIP, 0x13, DU_CTRL), ITEM(NC_("menu:paint-image", "&Stretch/Skew..."), M_STRETCH, 0x11, DU_CTRL), ITEM(NC_("menu:paint-image", "&Invert Colours"), M_INVERT, 0x17, DU_CTRL),
    ITEM(NC_("menu:paint-image", "&Attributes..."), M_ATTR, 0x12, DU_CTRL), ITEM(NC_("menu:paint-image", "&Clear Image"), M_CLEARIMG, 0, 0), SEP,
    ITEM(NC_("menu:paint-image", "&Draw Opaque"), M_OPAQUE, 0, 0) };
static struct du_menu_item color_items[] = {ITEM(NC_("menu:paint-colors", "&Edit Colors..."), M_COLOURS, 0, 0)};
static struct du_menu_item help_items[] = {ITEM(NC_("menu:paint-help", "&Help Topics"), M_HELP, DU_KEY_F1, 0), SEP, ITEM(NC_("menu:paint-help", "&About CiukPaint"), M_ABOUT, 0, 0)};
#define MENU(label, items) {label, items, sizeof(items) / sizeof(items[0])}
static struct du_menu menus[] = {MENU(NC_("menu:paint-bar", "&File"), file_items), MENU(NC_("menu:paint-bar", "&Edit"), edit_items), MENU(NC_("menu:paint-bar", "&View"), view_items), MENU(NC_("menu:paint-bar", "&Image"), image_items), MENU(NC_("menu:paint-bar", "&Colors"), color_items), MENU(NC_("menu:paint-bar", "&Help"), help_items)};
static struct du_menu_item context_items[] = {
    ITEM(NC_("menu:paint-context", "Cu&t"), M_CUT, 0, 0), ITEM(NC_("menu:paint-context", "&Copy"), M_COPY, 0, 0), ITEM(NC_("menu:paint-context", "&Paste"), M_PASTE, 0, 0),
    ITEM(NC_("menu:paint-context", "C&lear Selection"), M_CLEARSEL, 0, 0), ITEM(NC_("menu:paint-context", "Select &All"), M_SELALL, 0, 0), SEP,
    ITEM(NC_("menu:paint-context", "&Flip/Rotate..."), M_FLIP, 0, 0), ITEM(NC_("menu:paint-context", "&Invert Colours"), M_INVERT, 0, 0) };
/* The File menu: the fixed items, then (when there are any) the recent files between the last separator and Exit. */
static void mru_sync(void)
{
    unsigned n = 0, last = (unsigned)FILE_BASE_N - 1;
    for (unsigned i = 0; i < last; i++) file_items[n++] = file_base[i];
    if (mru_count) {
        for (unsigned i = 0; i < mru_count; i++) {
            size_t len = strlen(mru[i]);
            const char *shown = mru[i];
            if (len > 40) shown = mru[i] + len - 40;               /* the end of a long path, which names the picture */
            snprintf(mru_label[i], sizeof(mru_label[i]), "&%u %s%s", i + 1, shown == mru[i] ? "" : "...", shown);
            file_items[n++] = (struct du_menu_item){mru_label[i], (int)(M_RECENT1 + i), 0, 0, 0};
        }
        file_items[n++] = (struct du_menu_item){"", 0, 0, 0, DU_ITEM_SEPARATOR};
    }
    file_items[n++] = file_base[last];
    menus[0].count = n;
}
/* The tables above hold the English labels; they are translated in place when the window attaches.
 * The pristine labels are kept so that attaching again (or after a language change) starts from English. */
#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))
static void translate_items(struct du_menu_item *items, unsigned count, const char *context, const char **orig)
{
    for (unsigned i = 0; i < count; i++) {
        if (!items[i].label && !orig[i]) continue;
        if (!orig[i]) orig[i] = items[i].label;
        items[i].label = C_(context, orig[i]);
    }
}
static void translate_menus(void)
{
    static const char *file_en[COUNT_OF(file_base)], *edit_en[COUNT_OF(edit_items)], *view_en[COUNT_OF(view_items)], *image_en[COUNT_OF(image_items)],
                      *color_en[COUNT_OF(color_items)], *help_en[COUNT_OF(help_items)], *context_en[COUNT_OF(context_items)], *bar_en[COUNT_OF(menus)];
    translate_items(file_base, COUNT_OF(file_base), "menu:paint-file", file_en);
    mru_sync();
    translate_items(edit_items, COUNT_OF(edit_items), "menu:paint-edit", edit_en);
    translate_items(view_items, COUNT_OF(view_items), "menu:paint-view", view_en);
    translate_items(image_items, COUNT_OF(image_items), "menu:paint-image", image_en);
    translate_items(color_items, COUNT_OF(color_items), "menu:paint-colors", color_en);
    translate_items(help_items, COUNT_OF(help_items), "menu:paint-help", help_en);
    translate_items(context_items, COUNT_OF(context_items), "menu:paint-context", context_en);
    for (unsigned i = 0; i < COUNT_OF(menus); i++) {
        if (!bar_en[i]) bar_en[i] = menus[i].label;
        menus[i].label = C_("menu:paint-bar", bar_en[i]);
    }
}
static void flag(struct du_menu_item *m, unsigned bit, int yes) { if (yes) m->flags |= bit; else m->flags &= ~bit; }
static void update_menus(void)
{
    flag(&edit_items[0], DU_ITEM_DISABLED, !(op_open || (undo_kind && !undone)));
    flag(&edit_items[1], DU_ITEM_DISABLED, !(undo_kind && undone && !op_open));
    for (int i = 3; i <= 6; i++) flag(&edit_items[i], DU_ITEM_DISABLED,
        i == 5 ? (text_on ? !text_paste_available() : !bitmap_paste_available()) : (text_on ? !du_ta_has_selection(&text_edit) : !sel_on));
    flag(&edit_items[9], DU_ITEM_DISABLED, text_on || !sel_on);   /* Copy To needs a selection */
    flag(&edit_items[10], DU_ITEM_DISABLED, text_on);
    for (int i = 0; i < 5; i++) context_items[i].flags = edit_items[i + 3].flags;
    flag(&view_items[0], DU_ITEM_CHECKED, show_tools); flag(&view_items[1], DU_ITEM_CHECKED, show_colors);
    flag(&view_items[2], DU_ITEM_CHECKED, show_status);
    for (unsigned i = 0; i < COUNT_OF(view_items); i++) {
        struct du_menu_item *m = &view_items[i];
        if (m->id >= M_Z1 && m->id <= M_Z8) flag(m, DU_ITEM_CHECKED, zoom == zooms[m->id - M_Z1]);
        else if (m->id == M_GRID) { flag(m, DU_ITEM_CHECKED, show_grid); flag(m, DU_ITEM_DISABLED, zoom < 4); }
        else if (m->id == M_THUMB) { flag(m, DU_ITEM_CHECKED, show_thumb); flag(m, DU_ITEM_DISABLED, zoom < 2); }
        else if (m->id == M_VIEWBMP) flag(m, DU_ITEM_CHECKED, view_bitmap);
    }
    flag(&image_items[6], DU_ITEM_CHECKED, opaque);
    for (unsigned i=0;i<COUNT_OF(file_items);i++) {
        if (file_items[i].id==M_WALL_TILE || file_items[i].id==M_WALL_CENTER)
            flag(&file_items[i],DU_ITEM_DISABLED,!wallpaper_cb);
        else if (file_items[i].id==M_PRINT || file_items[i].id==M_PAGESETUP)
            flag(&file_items[i],DU_ITEM_DISABLED,!printing_cb);
        else if (file_items[i].id==M_PREVIEW) flag(&file_items[i],DU_ITEM_DISABLED,!printing_cb || !page_cb);
        else if (file_items[i].id==M_SEND) flag(&file_items[i],DU_ITEM_DISABLED,!send_cb);
    }
}
static void context_menu(int x, int y) { update_menus(); du_popup(ui, context_items, 8, x, y, P_CANVAS); }

static void layout(void)
{
    W = ui->canvas.width; H = ui->canvas.height;
    int top = 20, bottom = H;
    sby = bottom - SB_H; if (show_status) bottom = sby;
    cby = bottom - CB_H; if (show_colors) bottom = cby;
    tby = top; optx = 4; opty = tby + 4 + 8 * 26 + 4;
    vx = (show_tools ? TB_W : 0) + 1; vy = top + 1;
    vw = imax(8, W - 16 - vx); vh = imax(8, bottom - 16 - vy);
    clamp_scroll();
    struct du_widget *canvas=du_get(ui,P_CANVAS);
    canvas->box = (struct du_rect){vx, vy, vw, vh};
    static const unsigned cursors[NTOOLS] = {
        DESK_CURSOR_CROSSHAIR, DESK_CURSOR_ERASER, DESK_CURSOR_FILL, DESK_CURSOR_PICK,
        DESK_CURSOR_ZOOM, DESK_CURSOR_PENCIL, DESK_CURSOR_BRUSH, DESK_CURSOR_PRECISION,
        DESK_CURSOR_TEXT, DESK_CURSOR_CROSSHAIR, DESK_CURSOR_CROSSHAIR, DESK_CURSOR_CROSSHAIR,
        DESK_CURSOR_CROSSHAIR, DESK_CURSOR_CROSSHAIR, DESK_CURSOR_CROSSHAIR
    };
    canvas->pointer_cursor=cursors[tool];
    canvas->cursor_box=(struct du_rect){vx+4,vy+4,imax(0,imin(cv.w-scx,(vw-4)/zoom))*zoom,
        imax(0,imin(cv.h-scy,(vh-4)/zoom))*zoom};
    /* View Bitmap and Print Preview take the whole client area below the menu bar: the canvas widget covers it (a click
     * returns from View Bitmap), every other control is hidden, and the picture tool's cursor box is empty. */
    int overlay = view_bitmap || preview_on;
    if (overlay) { canvas->box = (struct du_rect){0, top, W, imax(0, H - top)}; canvas->cursor_box = (struct du_rect){0, 0, 0, 0}; }
    struct du_widget *hs = du_get(ui, P_HSCROLL), *vs = du_get(ui, P_VSCROLL);
    hs->box = (struct du_rect){vx, vy + vh, vw, 16}; hs->vertical = 0;
    hs->hidden = overlay; vs->hidden = overlay;
    hs->total = cv.w; hs->page = page_w(); hs->value = scx;
    vs->box = (struct du_rect){vx + vw, vy, 16, vh}; vs->vertical = 1;
    vs->total = cv.h; vs->page = page_h(); vs->value = scy;
    struct du_widget *st = du_get(ui, P_STATUS);
    st->box = (struct du_rect){0, sby, W, SB_H}; st->hidden = !show_status || overlay;
    st->panels[0] = imax(1, W - 212); st->panels[1] = 104;
    char hint[100], position[32] = "", size[40];
    snprintf(hint, sizeof(hint), "%s", status[0] ? status : tool==T_SELECT && free_select ?
             _("Drag to select a free-form area; drag inside it to move (Ctrl: copy).") : _(tool_hints[tool]));
    if (ptr_x >= 0) snprintf(position, sizeof(position), "%d, %d", ptr_x, ptr_y);
    snprintf(size, sizeof(size), "%d x %d", sel_on ? selw : cv.w, sel_on ? selh : cv.h);
    char status_text[sizeof(st->text)];
    snprintf(status_text,sizeof(status_text),"%s\t%s\t%s",hint,position,size);
    if (strcmp(st->text,status_text)) { du_set_text(st,status_text); if (!st->hidden) du_invalidate(ui,st->box); }
    for (int i = 0; i < NTOOLS; i++) {
        struct du_widget *w = du_get(ui, P_TOOL + i);
        w->hidden = !show_tools || overlay; w->box = (struct du_rect){4 + (i & 1) * 26, top + 4 + (i >> 1) * 26, 25, 25};
    }
    struct du_widget *opt = du_get(ui, P_OPTIONS);
    opt->hidden = !show_tools || overlay; opt->box = (struct du_rect){optx, opty, OPT_W, OPT_H};
    for (int i = 0; i < NSWATCH; i++) {
        struct du_widget *w = du_get(ui, P_SWATCH + i);
        w->hidden = !show_colors || overlay; w->box = (struct du_rect){50 + (i % 14) * 17, cby + 6 + (i / 14) * 18, 16, 16};
    }
    /* Print Preview's buttons (Windows 98: Print, Page Setup and Close of the preview toolbar). */
    static const int pv_x[3] = {6, 96, 220}, pv_w[3] = {84, 118, 80};
    for (int i = 0; i < 3; i++) {
        struct du_widget *w = du_get(ui, P_PREVIEW + i);
        w->hidden = !preview_on; w->box = (struct du_rect){pv_x[i], top + 3, pv_w[i], 24};
    }
    update_menus();
    if (!partial_layout) ui->dirty=1;
    flush();
}
static void relayout(struct du_ui *u, void *arg) { (void)u; (void)arg; layout(); }

/* Preserve the original option and glyph drawings, using native theme roles. */
#define C_FACE DU_FACE
#define C_PAPER DU_WINDOW
#define C_SHADOW DU_SHADOW
#define C_INK DU_INK
#define C_TITLE DU_SELECT
#define C_LIGHT DU_LIGHT
#define C_RED 0xa33e3au
#define C_YELLOW 0xeac263u
#define C_BLUE 0x638bbau
#define C_BROWN 0xa87442u
#define C_GREEN 0x4d8659u
#define C_CYAN 0x69b2b2u
#define C_ROSE 0xbc888fu
static void ui_rect(int x, int y, int w, int h, uint32_t color) { du_fill(&ui->canvas, (struct du_rect){x,y,w,h}, color); }
static void ui_text(int x, int y, const char *str, uint32_t color) { du_text(&ui->canvas, x, y, str, color); }
static int ui_measure(const char *str) { return du_text_width(str); }
static void sunken(int x, int y, int w, int h, uint32_t fill)
{ du_fill(&ui->canvas, (struct du_rect){x,y,w,h}, fill); du_edge(&ui->canvas, (struct du_rect){x,y,w,h}, DU_SUNKEN_THIN); }

static const int brush_kinds[4] = {PEN_ROUND, PEN_SQUARE, PEN_SLASH, PEN_BACK};
static void opt_row(int i, int rh, int on)   /* highlight of an option row */
{
    if (on) ui_rect(optx + 2, opty + 2 + i * rh, OPT_W - 4, rh, C_TITLE);
}
static void paint_options(void)
{
    int ox = optx + 2, oy = opty + 2, i, k, on; uint32_t c;
    sunken(optx, opty, OPT_W, OPT_H, C_FACE);
    switch (tool) {
    case T_LINE: case T_CURVE:
        for (i = 0; i < 5; i++) {
            on = line_w == i + 1;
            opt_row(i, 15, on);
            ui_rect(ox + 6, oy + i * 15 + 7 - i / 2, 36, i + 1, on ? C_PAPER : C_INK);
        }
        break;
    case T_RECT: case T_POLY: case T_ELLIPSE: case T_RRECT:
        for (i = 0; i < 3; i++) {
            on = fill_style == i;
            opt_row(i, 25, on);
            c = on ? C_PAPER : C_INK;
            if (i < 2) {
                ui_rect(ox + 7, oy + i * 25 + 5, 34, 15, c);
                ui_rect(ox + 8, oy + i * 25 + 6, 32, 13, i ? C_SHADOW : (on ? C_TITLE : C_FACE));
            } else ui_rect(ox + 7, oy + i * 25 + 5, 34, 15, C_SHADOW);
        }
        break;
    case T_ERASER:
        for (i = 0; i < 4; i++) {
            on = eraser_size == i;
            opt_row(i, 19, on);
            k = eraser_px[i];
            ui_rect(ox + 24 - k / 2, oy + i * 19 + 9 - k / 2, k, k, on ? C_PAPER : C_INK);
        }
        break;
    case T_ZOOM:
        for (i = 0; i < 5; i++) {
            char t[4];
            on = zoom == zooms[i];
            opt_row(i, 15, on);
            fmt_u32(t, (u32)zooms[i]); strcat(t, "x");
            ui_text(ox + 24 - ui_measure(t) / 2, oy + i * 15 - 1, t, on ? C_PAPER : C_INK);
        }
        break;
    case T_BRUSH:
        for (i = 0; i < 12; i++) {
            int cx = ox + (i % 3) * 16 + 8, cy = oy + (i / 3) * 19 + 9, kind = brush_kinds[i / 3], s = brush_px[i % 3];
            on = brush_kind == kind && brush_size == i % 3;
            if (on) ui_rect(cx - 8, cy - 9, 16, 19, C_TITLE);
            c = on ? C_PAPER : C_INK;
            if (kind == PEN_ROUND) { ui_rect(cx - s / 2 + 1, cy - s / 2, imax(1, s - 2), s, c); ui_rect(cx - s / 2, cy - s / 2 + 1, s, imax(1, s - 2), c); }
            else if (kind == PEN_SQUARE) ui_rect(cx - s / 2, cy - s / 2, s, s, c);
            else for (k = 0; k < s; k++) ui_rect(cx - s / 2 + k, kind == PEN_SLASH ? cy + s / 2 - k : cy - s / 2 + k, 1, 1, c);
        }
        break;
    case T_AIR:
        for (i = 0; i < 3; i++) {
            static const signed char dots[24] = { 0,0, 2,1, -2,2, 1,-3, -3,-1, 3,3, -1,4, 4,-2, -4,3, 2,-4, -2,-4, 4,1 };
            int r = 2 + i * 2;
            on = air_size == i;
            opt_row(i, 25, on);
            for (k = 0; k < 12; k++) ui_rect(ox + 24 + dots[k * 2] * r / 4, oy + i * 25 + 12 + dots[k * 2 + 1] * r / 4, 1, 1, on ? C_PAPER : C_INK);
        }
        break;
    case T_SELECT:
        for (i=0;i<2;i++) {
            on=free_select==i; opt_row(i,18,on);
            ui_text(ox+3,oy+i*18+4,i?_("Free"):_("Rect"),on?C_PAPER:C_INK);
        }
        for (i=0;i<2;i++) {
            on=opaque==!i; if(on)ui_rect(ox,oy+36+i*20,OPT_W-4,20,C_TITLE);
            ui_text(ox+3,oy+40+i*20,i?_("Clear"):_("Opaque"),on?C_PAPER:C_INK);
        }
        break;
    case T_TEXT:
        for (i = 0; i < 2; i++) {
            on = opaque == !i;
            opt_row(i, 38, on);
            if (!i) ui_rect(ox + 6, oy + 7, 36, 24, C_PAPER);
            ui_rect(ox + 10, oy + i * 38 + 11, 14, 12, C_RED);
            ui_rect(ox + 20, oy + i * 38 + 16, 16, 11, C_BLUE);
        }
        break;
    }
}

static uint32_t glyph_color(char ch)
{
    switch (ch) {
    case '#': return C_INK;
    case '+': return C_SHADOW;
    case 'o': return C_PAPER;
    case 'r': return C_RED;
    case 'y': return C_YELLOW;
    case 'b': return C_BLUE;
    case 'w': return C_BROWN;
    case 'g': return C_GREEN;
    case 'c': return C_CYAN;
    case 'l': return C_LIGHT;
    case 'p': return C_ROSE;
    }
    return C_FACE;
}
static uint32_t rgb(u32 c) { return c; }
static void marquee(int x, int y, int w, int h)
{
    struct du_rect r = {x,y,w,h}; du_outline(&ui->canvas, r, DU_WINDOW); du_dotted(&ui->canvas, r);
}
static int selection_member(int x,int y)
{
    if(x<0 || y<0 || x>=selw || y>=selh)return 0;
    return floating?rowp(&flt,y)[x]!=MASKED_PIXEL:selection_mask.pixels?rowp(&selection_mask,y)[x]!=0:1;
}
static void selection_outline(void)
{
    if(!sel_on)return;
    if(lasso_count) {
        for(int i=1;i<lasso_count;i++) {
            int x=i2sx(lassox[i-1]),y=i2sy(lassoy[i-1]),xx=i2sx(lassox[i]),yy=i2sy(lassoy[i]);
            int dx=iabs(xx-x),sx=x<xx?1:-1,dy=-iabs(yy-y),sy=y<yy?1:-1,err=dx+dy;
            for(;;) {
                ui_rect(x,y,1,1,(x+y)&1?DU_INK:DU_WINDOW);
                if(x==xx && y==yy)break;
                int e=2*err; if(e>=dy) { err+=dy; x+=sx; } if(e<=dx) { err+=dx; y+=sy; }
            }
        }
        return;
    }
    if(!selection_mask.pixels) { marquee(i2sx(selx)-1,i2sy(sely)-1,selw*zoom+2,selh*zoom+2); return; }
    for(int y=imax(0,scy-sely);y<imin(selh,scy-sely+(vh-4)/zoom);y++)
        for(int x=imax(0,scx-selx);x<imin(selw,scx-selx+(vw-4)/zoom);x++) {
            if(!selection_member(x,y))continue;
            int sx=i2sx(selx+x),sy=i2sy(sely+y); uint32_t ink=(x+y)&1?DU_INK:DU_WINDOW;
            if(!selection_member(x-1,y))ui_rect(sx,sy,1,zoom,ink);
            if(!selection_member(x+1,y))ui_rect(sx+zoom-1,sy,1,zoom,ink);
            if(!selection_member(x,y-1))ui_rect(sx,sy,zoom,1,ink);
            if(!selection_member(x,y+1))ui_rect(sx,sy+zoom-1,zoom,1,ink);
        }
}
static int footprint_member(int kind,int size,int x,int y)
{
    int h=size/2;
    if (kind==PEN_SLASH) {
        int i=h-y;
        return i>=0 && i<size && x>=-h+i && x<=-h+i+1;
    }
    if (kind==PEN_BACK) {
        int i=y+h;
        return i>=0 && i<size && x>=-h+i && x<=-h+i+1;
    }
    if (x < -h || y < -h || x >= size-h || y >= size-h) return 0;
    if (kind!=PEN_ROUND) return 1;
    int xx=2*(x+h)-(size-1), yy=2*(y+h)-(size-1);
    return xx*xx+yy*yy<=size*size+size/2;
}
static void footprint(void)
{
    struct du_widget *w=du_get(ui,P_CANVAS);
    if (!ui->focused_window || ui->dialog.kind || ui->menu>=0 || ui->popup ||
        !du_contains(w->cursor_box,ui->mouse_x,ui->mouse_y)) return;
    if (tool!=T_BRUSH && tool!=T_ERASER && tool!=T_AIR) return;
    int cx,cy; to_img(ui->mouse_x,ui->mouse_y,&cx,&cy);
    int size=tool==T_ERASER?eraser_px[eraser_size]:brush_px[brush_size];
    int kind=tool==T_ERASER?PEN_SQUARE:brush_kind;
    if (size==2 && kind==PEN_ROUND)kind=PEN_SQUARE;
    int radius=4+air_size*4,extent=tool==T_AIR?radius+1:size+1;
    struct du_canvas *c=&ui->canvas; struct du_rect saved=c->clip;
    c->clip=du_intersection(saved,w->cursor_box);
    for (int y=-extent; y<=extent; y++) for (int x=-extent; x<=extent; x++) {
        int inside=tool==T_AIR?x*x+y*y<=radius*radius:footprint_member(kind,size,x,y);
        if (!inside)continue;
        static const int dx[4]={-1,1,0,0},dy[4]={0,0,-1,1};
        int border[4];
        for (int edge=0; edge<4; edge++) {
            int nx=x+dx[edge],ny=y+dy[edge];
            border[edge]=!(tool==T_AIR?nx*nx+ny*ny<=radius*radius:footprint_member(kind,size,nx,ny));
        }
        for(int yy=0;yy<zoom;yy++)for(int xx=0;xx<zoom;xx++)
            if((border[0] && !xx) || (border[1] && xx==zoom-1) || (border[2] && !yy) || (border[3] && yy==zoom-1)) {
                int sx=i2sx(cx+x)+xx,sy=i2sy(cy+y)+yy;
                if(du_contains(c->clip,sx,sy))c->pixels[(size_t)sy*c->width+sx]^=0xffffffu;
            }
    }
    c->clip=saved;
}
static struct du_rect paint_caret(struct du_ui *u,const struct du_widget *w,void *ctx)
{
    (void)u;(void)ctx;
    if(w->id!=P_CANVAS || !text_on || du_ta_has_selection(&text_edit))return (struct du_rect){0};
    int x,y;text_position((int)text_edit.cursor,&x,&y);
    return du_intersection(w->cursor_box,(struct du_rect){i2sx(x),i2sy(y),imax(1,zoom),16*text_scale*zoom});
}
/* View > View Bitmap: the picture at normal size from its top left corner over the whole client area, nothing else. */
static void view_bitmap_render(struct du_ui *u)
{
    struct du_canvas *c = &u->canvas;
    struct du_rect all = {0, 20, W, imax(0, H - 20)}, r = du_intersection(c->clip, all);
    if (r.w <= 0 || r.h <= 0) return;
    du_fill(c, r, DU_SHADOW);
    for (int y = r.y; y < r.y + r.h; y++) {
        int sy = y - all.y;
        if (sy >= cv.h) break;
        uint32_t *dst = c->pixels + (size_t)y * c->width;
        for (int x = r.x; x < r.x + r.w && x < cv.w; x++) dst[x] = rgb(pixel(x, sy));
    }
}
/* File > Print Preview: the page as the printing service lays it out (libprint cp_submit_image: the picture fitted to the
 * printable area, aspect kept, from the top left margin). The page comes from the host (the default printer's paper and
 * margins, or what Page Setup changed). */
#define PV_BAR 30
static const char *pv_text[3]; static int pv_down = -1;   /* the toolbar buttons' labels (translated at attach); the one held down */
static void pv_button(struct du_canvas *c, int i)
{
    struct du_rect b = du_get(ui, P_PREVIEW + i)->box;
    if (du_intersection(c->clip, b).w <= 0) return;
    du_raised(c, b, pv_down == i, 0);
    char label[48]; size_t n = 0;
    for (const char *t = pv_text[i]; *t && n + 1 < sizeof(label); t++) if (*t != '&') label[n++] = *t;
    label[n] = 0;
    du_text(c, b.x + (b.w - du_text_width(label)) / 2 + (pv_down == i), b.y + 4 + (pv_down == i), label, DU_INK);
}
static int preview_page(struct paint_page *pg)
{
    memset(pg, 0, sizeof(*pg));
    if (page_cb && !page_cb(callback_host, pg) && pg->width >= 72 && pg->height >= 72 &&
        pg->left + pg->right < pg->width && pg->top + pg->bottom < pg->height) return 0;
    /* Letter, or A4 in a metric region (sizefmt.h CIUKI_USER_METRIC), one inch margins */
    *pg = CIUKI_USER_METRIC() ? (struct paint_page){595, 842, 0, 72, 72, 72, 72} : (struct paint_page){612, 792, 0, 72, 72, 72, 72};
    return 1;
}
static void preview_render(struct du_ui *u)
{
    struct du_canvas *c = &u->canvas;
    struct du_rect all = {0, 20, W, imax(0, H - 20)};
    struct du_rect clip = du_intersection(c->clip, all);
    if (clip.w <= 0 || clip.h <= 0) return;
    du_fill(c, clip, DU_SHADOW);
    struct du_rect bar = {0, 20, W, PV_BAR};
    du_fill(c, du_intersection(clip, bar), DU_FACE);
    du_fill(c, du_intersection(clip, (struct du_rect){0, 20 + PV_BAR - 1, W, 1}), DU_SHADOW);
    for (int i = 0; i < 3; i++) pv_button(c, i);
    struct paint_page pg; preview_page(&pg);
    struct du_rect area = {12, 20 + PV_BAR + 10, imax(8, W - 24), imax(8, H - 20 - PV_BAR - 10 - SB_H - 10)};
    long pw = pg.width, ph = pg.height;
    int w, h;
    if (pw * area.h > ph * area.w) { w = area.w; h = (int)(ph * area.w / pw); } else { h = area.h; w = (int)(pw * area.h / ph); }
    w = imax(w, 8); h = imax(h, 8);
    struct du_rect paper = {area.x + (area.w - w) / 2, area.y + (area.h - h) / 2, w, h};
    du_fill(c, du_intersection(clip, (struct du_rect){paper.x + 3, paper.y + 3, w, h}), DU_INK);   /* the page's shadow */
    du_fill(c, du_intersection(clip, paper), WHITE);
    du_outline(c, paper, DU_INK);
    long dw = (long)pg.width - pg.left - pg.right, dh = (long)pg.height - pg.top - pg.bottom;
    if (dw > 0 && dh > 0 && cv.w > 0 && cv.h > 0) {
        if (dw * cv.h > dh * cv.w) dw = dh * cv.w / cv.h; else dh = dw * cv.h / cv.w;
        struct du_rect pic = {paper.x + (int)((long)pg.left * w / pw), paper.y + (int)((long)pg.top * h / ph),
                              imax(1, (int)(dw * w / pw)), imax(1, (int)(dh * h / ph))};
        struct du_rect r = du_intersection(du_intersection(clip, paper), pic);
        for (int y = r.y; y < r.y + r.h; y++) {
            uint32_t *dst = c->pixels + (size_t)y * c->width;
            int sy = (int)((long)(y - pic.y) * cv.h / pic.h);
            for (int x = r.x; x < r.x + r.w; x++) dst[x] = rgb(pixel((int)((long)(x - pic.x) * cv.w / pic.w), sy));
        }
    }
    struct du_rect strip = {0, H - SB_H, W, SB_H};
    du_fill(c, du_intersection(clip, strip), DU_FACE);
    du_fill(c, du_intersection(clip, (struct du_rect){0, H - SB_H, W, 1}), DU_HILITE);
    char text[64]; snprintf(text, sizeof(text), "%s", _("Page 1 of 1"));
    if (du_intersection(clip, strip).h > 0) du_text(c, 6, H - SB_H + 3, text, DU_INK);
}
/* View > Zoom > Show Thumbnail, drawn over the lower right corner of the picture area while the picture is magnified. */
static void thumbnail_render(struct du_canvas *c)
{
    struct du_rect o = thumb_box();
    if (!show_thumb || zoom < 2 || du_intersection(c->clip, o).w <= 0) return;
    du_fill(c, o, DU_FACE);
    du_edge(c, o, DU_RAISED);
    struct du_rect cap = {o.x + 2, o.y + 2, o.w - 4, THUMB_CAP};
    du_fill(c, cap, DU_SELECT);
    du_text(c, cap.x + 3, cap.y, _("Thumbnail"), DU_SELECT_INK);
    int w, h; thumb_size(&w, &h);
    struct du_rect pic = {o.x + 2 + (o.w - 4 - w) / 2, o.y + 2 + THUMB_CAP, w, h};
    struct du_rect r = du_intersection(c->clip, pic);
    for (int y = r.y; y < r.y + r.h; y++) {
        uint32_t *dst = c->pixels + (size_t)y * c->width;
        int sy = (int)((long)(y - pic.y) * cv.h / h);
        for (int x = r.x; x < r.x + r.w; x++) dst[x] = rgb(pixel((int)((long)(x - pic.x) * cv.w / w), sy));
    }
    /* The part of the picture the editor shows now. */
    struct du_rect view = {pic.x + (int)((long)scx * w / cv.w), pic.y + (int)((long)scy * h / cv.h),
                           imax(2, (int)((long)imin(page_w(), cv.w) * w / cv.w)), imax(2, (int)((long)imin(page_h(), cv.h) * h / cv.h))};
    view = du_intersection(view, pic);
    if (view.w > 0 && view.h > 0 && du_intersection(c->clip, o).w > 0) du_outline(c, view, DU_SELECT);
}
/* A click in the thumbnail centres the editor on that place of the picture. */
static int thumbnail_click(int sx, int sy)
{
    struct du_rect o = thumb_box();
    if (!show_thumb || zoom < 2 || !du_contains(o, sx, sy)) return 0;
    int w, h; thumb_size(&w, &h);
    int px = o.x + 2 + (o.w - 4 - w) / 2, py = o.y + 2 + THUMB_CAP;
    if (sy < py) return 1;   /* the caption */
    int ix = (int)((long)(sx - px) * cv.w / imax(1, w)), iy = (int)((long)(sy - py) * cv.h / imax(1, h));
    int ox = scx, oy = scy;
    scx = ix - page_w() / 2; scy = iy - page_h() / 2; clamp_scroll();
    scroll_canvas(ox, oy);
    return 1;
}
static void render(struct du_ui *u, void *arg)
{
    (void)arg; struct du_canvas *c = &u->canvas; struct du_rect saved = c->clip;
    if (view_bitmap) { view_bitmap_render(u); return; }
    if (preview_on) { preview_render(u); return; }
    c->clip = du_intersection(saved, (struct du_rect){vx,vy,vw,vh});
    du_fill(c, c->clip, DU_SHADOW);
    int cols = imax(0, imin(cv.w - scx, (vw - 4) / zoom));
    int rows = imax(0, imin(cv.h - scy, (vh - 4) / zoom));
    /* DIB-style clipped row writes. No per-pixel toolkit calls and no
     * pixel sampling outside the update region. */
    struct du_rect image=du_intersection(c->clip,(struct du_rect){vx+4,vy+4,cols*zoom,rows*zoom});
    for (int y=image.y;y<image.y+image.h;y++) {
        uint32_t *dst=c->pixels+(size_t)y*c->width;
        int sy=scy+(y-vy-4)/zoom;
        for (int x=image.x;x<image.x+image.w;x++) dst[x]=rgb(pixel(scx+(x-vx-4)/zoom,sy));
    }
    if (show_grid && zoom >= 4) {
        for (int x = 1; x < cols; x++) ui_rect(vx + 4 + x * zoom, vy + 4, 1, rows * zoom, DU_SHADOW);
        for (int y = 1; y < rows; y++) ui_rect(vx + 4, vy + 4 + y * zoom, cols * zoom, 1, DU_SHADOW);
    }
    selection_outline();
    if (text_on) {
        int w,h,last,cx,cy; text_extent(&w,&h,&last);
        marquee(i2sx(tx) - 2, i2sy(ty) - 2, imax(w,8) * zoom + 4, h * zoom + 4);
        size_t a,b; du_ta_selection(&text_edit,&a,&b);
        int px = tx, py = ty;
        for (int i = 0; i < text_len; i++) {
            int cell = text[i] == '\n' ? 4 : glyph_w(text[i]);
            if ((size_t)i >= a && (size_t)i < b) {
                ui_rect(i2sx(px),i2sy(py),cell * text_scale * zoom,16 * text_scale * zoom,DU_SELECT);
                if (text[i] != '\n') {
                    unsigned char ch = (unsigned char)text[i]; if (ch < 32 || ch > 126) ch = '?';
                    int base = 95 + (ch - 32) * 32;
                    for (int r = 0; r < 16; r++) {
                        unsigned bits = fnt[base + r * 2] | ((unsigned)fnt[base + r * 2 + 1] << 8);
                        if (fnt_synth) bits |= bits >> 1;
                        for (int col = 0; col < imin(16,cell); col++) if (bits & (0x8000u >> col))
                            ui_rect(i2sx(px + col * text_scale),i2sy(py + r * text_scale),text_scale * zoom,text_scale * zoom,DU_SELECT_INK);
                    }
                }
            }
            if (text[i] == '\n') { px = tx; py += 16 * text_scale; } else px += cell * text_scale;
        }
        if (u->input_caret_on && !du_ta_has_selection(&text_edit) && u->focused_window && !u->dialog.kind && du_focused(u)==P_CANVAS) {
            text_position((int)text_edit.cursor,&cx,&cy);
            ui_rect(i2sx(cx), i2sy(cy), imax(1,zoom), 16 * text_scale * zoom, DU_INK);
        }
    }
    footprint();
    thumbnail_render(c);
    c->clip = saved;
    du_outline(c, (struct du_rect){vx - 1,vy - 1,vw + 17,vh + 17}, DU_SHADOW);
    if (show_tools && saved.x<TB_W && saved.x+saved.w>0 && saved.y<imax(vy+vh+17,opty+OPT_H) && saved.y+saved.h>tby) {
        du_fill(c, (struct du_rect){0, tby, TB_W, vh + 17}, DU_FACE);
        for (int i = 0; i < NTOOLS; i++) {
            struct du_widget *w = du_get(u,P_TOOL+i); int x=w->box.x,y=w->box.y;
            if (i == tool) sunken(x,y,25,25,DU_FACE);
            else if (i == tool_hot) du_raised(c,w->box,0,1);
            for (int k=0;k<256;k++) if (glyph_src[i][k] != '.')
                ui_rect(x+4+(i==tool)+k%16,y+4+(i==tool)+k/16,1,1,glyph_color(glyph_src[i][k]));
        }
        paint_options();
    }
    if (show_colors && saved.y<cby+CB_H && saved.y+saved.h>cby) {
        ui_rect(0,cby,W,CB_H,DU_FACE); ui_rect(0,cby,W,1,DU_HILITE);
        sunken(6,cby+5,36,35,DU_FACE);
        ui_rect(19,cby+17,18,18,DU_INK); ui_rect(20,cby+18,16,16,rgb(bg));
        ui_rect(11,cby+10,18,18,DU_INK); ui_rect(12,cby+11,16,16,rgb(fg));
        for (int i=0;i<NSWATCH;i++) {
            struct du_rect r=du_get(u,P_SWATCH+i)->box;
            sunken(r.x,r.y,16,16,DU_FACE); ui_rect(r.x+2,r.y+2,13,13,rgb(swatch[i]));
        }
    }
}

/* Modal controls on libdeskui. The accept hook reads values before release. */
enum { D_CHANGES=500, D_OPEN, D_SAVE, D_OVERWRITE, D_FORMAT, D_ATTR, D_FLIP, D_FONT, D_STRETCH, D_COLOURS, D_SETTINGS, D_COPYTO, D_PASTEFROM, D_ZOOM };
enum { A_NONE, A_NEW, A_OPEN, A_EXIT, A_DROP, A_RECENT };
static char dropped_path[DU_TEXT_MAX];   /* fx-19: a picture dropped on the window */
static char recent_path[DU_TEXT_MAX];    /* File > recent file: the entry chosen, kept while the unsaved-changes question is open */
static int candidate_zoom;
static int pending, closing, candidate_w, candidate_h, candidate_transform;
static enum paint_format save_format = PAINT_BMP24, candidate_format;
static char pending_path[DU_TEXT_MAX];
static struct du_item font_rows[32];
static char font_files[32][256], font_names[32][40];
static unsigned nfonts, candidate_font;
static int candidate_scale, candidate_bold;
static int candidate_stretch[4];     /* stretch % h/v, skew degrees h/v; red green blue */
static uint32_t custom_colors[16];
static int jpeg_quality, candidate_quality;
static char settings_path[PAINT_PATH_MAX];
/* Explicit byte layout, independent of host endianness or struct padding. */
#define SETTINGS_BYTES (9 + (NSWATCH + 16) * 3)
#define LEGACY_SETTINGS_BYTES (9 + LEGACY_COLORS * 3 + NSWATCH + 16 * 3)
static void mru_load(void);
int paint_settings_load(const char *file)
{
    if (!ui || !file) return -EINVAL;
    if (strlen(file)>=sizeof(settings_path)) return -ENAMETOOLONG;
    if (dirty || op_open || path[0]) return -EBUSY;
    strcpy(settings_path,file);
    mru_load();
    FILE *f=fopen(file,"rb"); if (!f) return -errno;
    u8 data[LEGACY_SETTINGS_BYTES];
    size_t n=fread(data,1,sizeof(data),f);
    int extra=fgetc(f), failed=ferror(f);
    if (fclose(f)) failed=1;
    if (failed) return -EIO;
    if (n<9 || extra!=EOF || data[8]<1 || data[8]>100) return -EINVAL;
    u32 colors[NSWATCH]; unsigned at;
    if (n==LEGACY_SETTINGS_BYTES && !memcmp(data,"CIUKPNT1",8)) {
        for (unsigned i=9;i<9+LEGACY_COLORS*3;i++) if (data[i]>63) return -EINVAL;
        at=9+LEGACY_COLORS*3;
        for (unsigned i=0;i<NSWATCH;i++) {
            if (data[at+i]>=LEGACY_COLORS) return -EINVAL;
            colors[i]=legacy_rgb(data+9+data[at+i]*3);
        }
        for (unsigned i=0;i<3;i++) if (data[9+79*3+i] || data[9+80*3+i]!=63) return -EINVAL;
        at+=NSWATCH;
    } else if (n==SETTINGS_BYTES && !memcmp(data,"CIUKPNT2",8)) {
        at=9;
        for (unsigned i=0;i<NSWATCH;i++,at+=3)
            colors[i]=(u32)data[at]<<16 | (u32)data[at+1]<<8 | data[at+2];
    } else return -EINVAL;
    memcpy(swatch,colors,sizeof(swatch));
    for (unsigned i=0;i<16;i++,at+=3) custom_colors[i]=(u32)data[at]<<16 | (u32)data[at+1]<<8 | data[at+2];
    jpeg_quality=data[8]; fg=swatch[selected_swatch];
    dmg_all(); layout(); return 0;
}
static int settings_save(void)
{
    if (!settings_path[0]) return 0;
    u8 data[SETTINGS_BYTES]; memcpy(data,"CIUKPNT2",8); data[8]=(u8)jpeg_quality;
    unsigned at=9;
    for (unsigned i=0;i<NSWATCH+16;i++,at+=3) {
        u32 color=i<NSWATCH ? swatch[i] : custom_colors[i-NSWATCH];
        data[at]=(u8)(color>>16); data[at+1]=(u8)(color>>8); data[at+2]=(u8)color;
    }
    char temp[PAINT_PATH_MAX+32]; static unsigned serial; int fd=-1;
    for (unsigned i=0;i<32;i++) {
        snprintf(temp,sizeof(temp),"%s.%u.tmp",settings_path,++serial);
        fd=open(temp,O_WRONLY|O_CREAT|O_EXCL,0600);
        if (fd>=0) break;
        if (errno!=EEXIST) return -errno;
    }
    if (fd<0) return -EEXIST;
    FILE *f=fdopen(fd,"wb");
    if (!f) { int r=-errno; close(fd); unlink(temp); return r; }
    int r=fwrite(data,1,sizeof(data),f)==sizeof(data) ? 0 : -EIO;
    if (fclose(f)) r=-EIO;
    if (!r && rename(temp,settings_path)) r=-errno;
    if (r) unlink(temp);
    return r;
}
/* File > recent files: MFC's CRecentFileList (four entries, newest first; a reopened file moves to the top). They are kept
 * with the program settings, one absolute path per line in "<settings file>.recent" (the settings file itself is a fixed
 * binary record), so a profile without settings keeps the list for the session only. */
static int mru_file(char *out, size_t cap)
{
    int n=settings_path[0] ? snprintf(out,cap,"%s.recent",settings_path) : -1;
    return n>0 && (size_t)n<cap ? 0 : -1;
}
static void mru_save(void)
{
    char file[PAINT_PATH_MAX+16]; if (mru_file(file,sizeof(file))) return;
    char temp[PAINT_PATH_MAX+32]; snprintf(temp,sizeof(temp),"%s.tmp",file);
    FILE *f=fopen(temp,"wb"); if (!f) return;
    int bad=0;
    for (unsigned i=0;i<mru_count && !bad;i++) bad=fprintf(f,"%s\n",mru[i])<0;
    if (fclose(f)) bad=1;
    if (bad || rename(temp,file)) unlink(temp);
}
static void mru_load(void)
{
    char file[PAINT_PATH_MAX+16]; mru_count=0; memset(mru,0,sizeof(mru));
    if (mru_file(file,sizeof(file))) { mru_sync(); return; }
    FILE *f=fopen(file,"rb");
    char line[DU_TEXT_MAX+2];
    while (f && mru_count<PAINT_MRU && fgets(line,sizeof(line),f)) {
        size_t n=strlen(line); while (n && (line[n-1]=='\n' || line[n-1]=='\r')) line[--n]=0;
        if (n && n<DU_TEXT_MAX && line[0]=='/') snprintf(mru[mru_count++],sizeof(mru[0]),"%s",line);
    }
    if (f) fclose(f);
    mru_sync();
}
static void mru_remove(const char *file)
{
    for (unsigned i=0;i<mru_count;i++) if (!strcmp(mru[i],file)) {
        memmove(mru[i],mru[i+1],(size_t)(mru_count-i-1)*sizeof(mru[0])); mru_count--; i--;
    }
    mru_sync(); mru_save();
}
static void mru_add(const char *file)
{
    if (!file[0] || file[0]!='/' || strlen(file)>=DU_TEXT_MAX) return;
    char keep[DU_TEXT_MAX]; snprintf(keep,sizeof(keep),"%s",file);
    for (unsigned i=0;i<mru_count;i++) if (!strcmp(mru[i],keep)) {
        memmove(mru[i],mru[i+1],(size_t)(mru_count-i-1)*sizeof(mru[0])); mru_count--; i--;
    }
    if (mru_count==PAINT_MRU) mru_count--;
    memmove(mru[1],mru[0],(size_t)mru_count*sizeof(mru[0]));
    snprintf(mru[0],sizeof(mru[0]),"%s",keep); mru_count++;
    mru_sync(); mru_save();
}
static const char *format_ext(enum paint_format f)
{ return f==PAINT_PNG ? ".png" : f==PAINT_GIF ? ".gif" : f==PAINT_JPEG ? ".jpg" : ".bmp"; }
/* 1 and the format for a known extension; BMP keeps the current bitmap depth. */
static int format_of(const char *ext, enum paint_format *f)
{
    if (!ext) return 0;
    if (!strcasecmp(ext,".png")) *f=PAINT_PNG;
    else if (!strcasecmp(ext,".gif")) *f=PAINT_GIF;
    else if (!strcasecmp(ext,".jpg") || !strcasecmp(ext,".jpeg") || !strcasecmp(ext,".jpe")) *f=PAINT_JPEG;
    else if (!strcasecmp(ext,".bmp")) { if (*f==PAINT_PNG || *f==PAINT_GIF || *f==PAINT_JPEG) *f=PAINT_BMP24; }
    else return 0;
    return 1;
}
static void file_dialog(int save);
static void picture_dialog(int id, int save);   /* the picture dialogs of Copy To / Paste From */
static void run_pending(void);
static void error_message(int r)
{
    if (r == -ENOMEM) no_memory();
    else if (r == -EFBIG) message(_("This picture is too large. Maximum: 2048 x 1200 pixels (either orientation)."));
    else if (r == -EINVAL) message(_("Cannot read this picture. CiukPaint opens BMP, PNG, GIF and JPEG files."));
    else if (r) message(ciuki_strerror(-r));
}
static void custom_dialog(int id, const char *title, int w, int h)
{
    const char *buttons[] = {"OK", _("Cancel")};   /* l10n-ignore: OK is the same in Italian */
    du_message(ui,id,title,"",0,buttons,2,0,1);
    struct du_dialog *d=&ui->dialog;
    w=imin(w,ui->canvas.width-8); h=imin(h,ui->canvas.height-8);
    du_dialog_place(ui,w,h);   /* fx-owned-dialogs-2: centred in the window, or its own owned window */
    d->items[0].box=(struct du_rect){d->box.x+w-174,d->box.y+h-34,75,23};
    d->items[1].box=(struct du_rect){d->box.x+w-93,d->box.y+h-34,75,23};
    d->focus=2;
}
static struct du_widget *control(unsigned index, enum du_kind kind, const char *label, int x, int y, int w, int h)
{
    struct du_dialog *d=&ui->dialog; struct du_widget *it=&d->items[index];
    memset(it,0,sizeof(*it)); it->kind=kind; it->id=-8000-(int)index; it->total=1;
    it->box=(struct du_rect){d->box.x+x,d->box.y+y,w,h}; du_set_text(it,label);
    if (index>=d->count) d->count=index+1;
    return it;
}
static int number(const char *s, int max)
{
    char *end; long value=strtol(s,&end,10);
    return *s && !*end && value>0 && value<=max ? (int)value : 0;
}
/* A whole number from lo to hi (zero and negatives allowed); 1 and *out when valid. */
static int integer(const char *s, int lo, int hi, int *out)
{
    char *end; long value=strtol(s,&end,10);
    if (!*s || *end || value<lo || value>hi) return 0;
    *out=(int)value; return 1;
}
static int accept_controls(struct du_ui *u, int button, void *arg)
{
    (void)arg; struct du_dialog *d=&u->dialog;
    if (button == d->cancel) return 0;
    if (d->id == D_ATTR) {
        if (button==2) { du_set_text(&d->items[3],"512"); du_set_text(&d->items[5],"384"); return 1; }
        candidate_w=number(d->items[3].text,MAX_W); candidate_h=number(d->items[5].text,MAX_H);
        if (!candidate_w || !candidate_h) {
            du_set_text(&d->items[6],_("Width: 1-2048. Height: 1-1200.")); return 1;
        }
    } else if (d->id==D_FLIP) {
        for (int i=0;i<5;i++) if (d->items[2+i].value) candidate_transform=i+1;
    } else if (d->id==D_STRETCH) {
        static const int lo[4]={PAINT_STRETCH_MIN,PAINT_STRETCH_MIN,-PAINT_SKEW_MAX,-PAINT_SKEW_MAX}, hi[4]={PAINT_STRETCH_MAX,PAINT_STRETCH_MAX,PAINT_SKEW_MAX,PAINT_SKEW_MAX};
        for (int i=0;i<4;i++) if (!integer(d->items[3+i*2].text,lo[i],hi[i],&candidate_stretch[i])) {
            du_set_text(&d->items[2+i*2],_("Out of range - see the limits:")); return 1;
        }
    } else if (d->id==D_FORMAT) {
        for (int i=0;i<5;i++) if (d->items[2+i].value) candidate_format=(enum paint_format)i;
        candidate_quality=jpeg_quality;
        if (candidate_format==PAINT_JPEG && !integer(d->items[8].text,1,100,&candidate_quality)) {
            du_set_text(&d->items[7],_("JPEG quality must be 1-100:")); d->focus=8; return 1;
        }
    } else if (d->id==D_ZOOM) {
        for (int i=0;i<5;i++) if (d->items[3+i].value) candidate_zoom=zooms[i];
    } else if (d->id==D_FONT) {
        candidate_font=d->items[2].active; candidate_scale=number(d->items[4].text,4);
        candidate_bold=d->items[5].value;
        if (!candidate_scale) { du_set_text(&d->items[3],_("Scale (1-4):")); return 1; }
    }
    return 0;
}
static void attributes_dialog(void)
{
    /* Default is a third button, matching the original Attributes panel. */
    custom_dialog(D_ATTR,_("Attributes"),400,210);
    struct du_dialog *d=&ui->dialog;
    d->items[2]=d->items[0]; d->items[2].id=-1002; d->items[2].def=0; du_set_text(&d->items[2],_("&Default"));   /* fx-w98audit: OK stays the only default button */
    d->items[0].box.x-=80; d->items[1].box.x-=80;
    d->items[2].box.x=d->box.x+d->box.w-93;
    d->buttons=3; d->cancel=1;
    /* Put the third button last among button slots, fields start at 3. */
    char width[12],height[12]; snprintf(width,sizeof(width),"%d",cv.w); snprintf(height,sizeof(height),"%d",cv.h);
    control(3,DU_EDIT,width,92,60,70,22); control(4,DU_LABEL,_("&Height:"),174,60,56,22);
    control(5,DU_EDIT,height,235,60,70,22); control(6,DU_LABEL,_("Units: pixels. Colours: 24-bit RGB."),14,108,370,22);
    control(7,DU_LABEL,_("&Width:"),14,60,70,22);
    d->focus=3; d->accept=accept_controls;
}
static void flip_dialog(void)
{
    custom_dialog(D_FLIP,_("Flip and Rotate"),350,210);
    static const char *const labels[]={NC_("dialog:paint-flip", "Flip &horizontal"),NC_("dialog:paint-flip", "Flip &vertical"),NC_("dialog:paint-flip", "Rotate &90 degrees"),NC_("dialog:paint-flip", "Rotate &180 degrees"),NC_("dialog:paint-flip", "Rotate &270 degrees")};
    for (int i=0;i<5;i++) { struct du_widget *w=control(2+(unsigned)i,DU_RADIO,C_("dialog:paint-flip", labels[i]),20,36+i*23,280,20); w->value=i==0; }
    ui->dialog.accept=accept_controls;
}
static void stretch_dialog(void)
{
    custom_dialog(D_STRETCH,_("Stretch and Skew"),380,220);
    static const char *const names[4]={NC_("dialog:paint-stretch", "Stretch &horizontal, 1-500 %:"),NC_("dialog:paint-stretch", "Stretch &vertical, 1-500 %:"),NC_("dialog:paint-stretch", "Skew h&orizontal, -89 to 89 degrees:"),NC_("dialog:paint-stretch", "Skew v&ertical, -89 to 89 degrees:")};
    static const char *const defaults[4]={"100","100","0","0"};
    for (int i=0;i<4;i++) {
        control(2+(unsigned)i*2,DU_LABEL,C_("dialog:paint-stretch", names[i]),14,36+i*34,250,22);
        control(3+(unsigned)i*2,DU_EDIT,defaults[i],274,34+i*34,70,22);
    }
    ui->dialog.focus=3; ui->dialog.accept=accept_controls;
}
static void colours_dialog(void)
{
    if (du_color_dialog(ui,D_COLOURS,rgb(fg),custom_colors,0))
        error_message(-ENOMEM);
}
static void format_dialog(void)
{
    custom_dialog(D_FORMAT,_("Save As - File Format"),350,280);
    static const char *const labels[]={N_("Original 8-bit bitmap (*.bmp)"),N_("24-bit bitmap (*.bmp)"),N_("PNG image (*.png)"),N_("GIF image (*.gif)"),N_("JPEG image (*.jpg)")};
    for (int i=0;i<5;i++) { struct du_widget *w=control(2+(unsigned)i,DU_RADIO,_(labels[i]),20,38+i*25,310,22); w->value=i==(int)save_format; }
    char quality[8]; snprintf(quality,sizeof(quality),"%d",jpeg_quality);
    control(7,DU_LABEL,_("JPEG &quality (1-100):"),20,180,218,22);
    control(8,DU_EDIT,quality,248,180,60,22);
    ui->dialog.accept=accept_controls;
}
/* View > Zoom > Custom: Windows 98's Custom Zoom box (Current zoom; 100%, 200%, 400%, 600%, 800%). */
static void zoom_dialog(void)
{
    custom_dialog(D_ZOOM,_("Custom Zoom"),240,214);
    char text[48]; snprintf(text,sizeof(text),_("Current zoom: %d%%"),zoom*100);
    control(2,DU_LABEL,text,16,36,208,20);
    for (int i=0;i<5;i++) {
        char label[8]; snprintf(label,sizeof(label),"%d%%",zooms[i]*100);   /* l10n-ignore: zoom percentages */
        control(3+(unsigned)i,DU_RADIO,label,44,60+i*22,120,20)->value=zooms[i]==zoom;
    }
    candidate_zoom=zoom; ui->dialog.accept=accept_controls;
}
static void font_dialog(void)
{
    nfonts=1; snprintf(font_files[0],sizeof(font_files[0]),"CIUKIOS.CFN"); snprintf(font_names[0],sizeof(font_names[0]),"CiukiOS Sans");  /* l10n-ignore: font face name */
    DIR *dir=opendir(font_dir); struct dirent *entry;
    while (dir && (entry=readdir(dir)) && nfonts<32) {
        size_t n=strlen(entry->d_name);
        if (n<4 || strcmp(entry->d_name+n-4,".CFN") || !strcmp(entry->d_name,"CIUKIOS.CFN")) continue;
        snprintf(font_files[nfonts],sizeof(font_files[0]),"%s",entry->d_name);
        char p[DU_TEXT_MAX]; u8 header[64]; snprintf(p,sizeof(p),"%s%s",font_dir,entry->d_name);
        FILE *f=fopen(p,"rb");
        if (!f) continue;
        int valid=fread(header,1,64,f)==64 && !memcmp(header,"CIUKFNT1",8); fclose(f);
        if (!valid) continue;
        memcpy(font_names[nfonts],header+8,32); font_names[nfonts][32]=0; nfonts++;
    }
    if (dir) closedir(dir);
    unsigned active=0;
    for (unsigned i=0;i<nfonts;i++) {
        font_rows[i]=(struct du_item){.text={font_names[i]}};
        if (!strcmp(font_files[i],font_file)) active=i;
    }
    custom_dialog(D_FONT,_("Text Font"),380,268);
    struct du_widget *list=control(2,DU_LISTVIEW,"",14,38,352,122);
    list->items=font_rows; list->count=nfonts; list->active=active; list->view=DU_LIST; list->focus_rect=1;
    du_list_ensure(list,active);
    control(3,DU_LABEL,_("Scale (1-4):"),14,180,94,22);
    char scale[8]; snprintf(scale,sizeof(scale),"%d",text_scale);
    control(4,DU_EDIT,scale,112,180,45,22);
    control(5,DU_CHECKBOX,_("&Bold"),196,180,110,22)->value=text_bold;
    ui->dialog.accept=accept_controls;
}
static void file_dialog(int save) { picture_dialog(save ? D_SAVE : D_OPEN, save); }
static void picture_dialog(int id, int save)
{
    char folder[DU_TEXT_MAX]; snprintf(folder,sizeof(folder),"%s",path[0]?path:"/Documents/");
    char *slash=strrchr(folder,'/'); if (slash==folder) folder[1]=0; else if (slash) *slash=0;
    const char *base=strrchr(path,'/'); base=base?base+1:path;
    char name[DU_TEXT_MAX]; snprintf(name,sizeof(name),"%s",path[0]?base:"untitled");
    if (save) {
        char *dot=strrchr(name,'.'); if (dot) *dot=0;
        size_t len=strlen(name);
        if (len+4>=sizeof(name)) { error_message(-ENAMETOOLONG); return; }
        strcat(name,format_ext(save_format));
    }
    /* The shared dialog supplies the file types, the default extension and the replace prompt. */
    static const struct du_file_filter open_en[]={{N_("Pictures (*.bmp;*.png;*.gif;*.jpg)"),"*.bmp;*.png;*.gif;*.jpg;*.jpeg;*.jpe"},{N_("Bitmap Files (*.bmp)"),"*.bmp"},
        {N_("PNG Images (*.png)"),"*.png"},{N_("GIF Images (*.gif)"),"*.gif"},{N_("JPEG Images (*.jpg)"),"*.jpg;*.jpeg;*.jpe"},{N_("All Files (*.*)"),"*.*"}};
    static const struct du_file_filter save_en[]={{N_("Bitmap Files (*.bmp)"),"*.bmp"},{N_("PNG Images (*.png)"),"*.png"},
        {N_("GIF Images (*.gif)"),"*.gif"},{N_("JPEG Images (*.jpg)"),"*.jpg"},{N_("All Files (*.*)"),"*.*"}};
    /* The dialog keeps the filter list while it is open: translated copies in static storage (the labels live in the catalog). */
    static struct du_file_filter open_types[COUNT_OF(open_en)], save_types[COUNT_OF(save_en)];
    for (unsigned i=0;i<COUNT_OF(open_en);i++) open_types[i]=(struct du_file_filter){_(open_en[i].label),open_en[i].pattern};
    for (unsigned i=0;i<COUNT_OF(save_en);i++) save_types[i]=(struct du_file_filter){_(save_en[i].label),save_en[i].pattern};
    const char *title=id==D_COPYTO ? _("Copy To (BMP, PNG, GIF or JPEG)") : id==D_PASTEFROM ? _("Paste From (BMP, PNG, GIF or JPEG)") :
        save?_("Save As (BMP, PNG, GIF or JPEG)"):_("Open (BMP, PNG, GIF or JPEG)");
    if (id==D_COPYTO) snprintf(name,sizeof(name),"selection%s",format_ext(save_format));
    struct du_file_options o={.flags=save?DU_FILE_SAVE|DU_FILE_OVERWRITE_PROMPT:DU_FILE_FILE_MUST_EXIST,
        .title=title,.folder=folder,.name=save?name:"",
        .filters=save?save_types:open_types,.filter_count=save?5:6,
        .filter_index=save?(save_format==PAINT_PNG?1:save_format==PAINT_GIF?2:save_format==PAINT_JPEG?3:0):0,
        .default_ext=format_ext(save_format)+1};
    if (du_file_open(ui,id,&o)) no_memory();
}
static void run_pending(void)
{
    int action=pending; pending=A_NONE;
    if (action==A_NEW) new_image(cv.w,cv.h);
    else if (action==A_OPEN) file_dialog(0);
    else if (action==A_EXIT) { closing=1; if (quit_cb) quit_cb(callback_host); }
    else if (action==A_DROP) error_message(paint_open(dropped_path));
    else if (action==A_RECENT) {
        int r=paint_open(recent_path);
        if (r && r!=-ENOMEM) mru_remove(recent_path);   /* MFC CWinApp::OnOpenRecentFile: a file that cannot be opened leaves the list */
        error_message(r);
    }
}
static void ask_then(int action)
{
    if (drag) tool_up(lx,ly);
    finish_pending(); drop_selection();
    if (!dirty) { pending=action; run_pending(); return; }
    pending=action;
    const char *buttons[]={_("Yes"),_("No"),_("Cancel")};
    du_message(ui,D_CHANGES,"CiukPaint",_("Save changes to the picture?"),DU_DLG_ICON_QUESTION,buttons,3,0,2);
}
/* G3: the pending command is dropped; an abandoned exit declines the close. */
static void abandon(void)
{
    int action=pending; pending=A_NONE;
    if (action==A_EXIT && decline_cb) decline_cb(callback_host);
}
void paint_decline_callback(void (*declined)(void *)) { decline_cb=declined; }
/* Image > Stretch/Skew: the selection if there is one, else the whole picture. */
static void stretch_skew_apply(void)
{
    struct paint_image n; int r;
    if (sel_on) {
        if (!lift(0)) return;
        r=paint_stretch_skew(&flt,&n,candidate_stretch[0],candidate_stretch[1],candidate_stretch[2],candidate_stretch[3],selection_mask.pixels ? MASKED_PIXEL : bg);
        if (r) { if (r==-ENOMEM) no_memory(); else message(_("The picture would be too large.")); return; }
        sel_damage();
        img_free(&flt); flt=n; selw=flt.w; selh=flt.h;
        sel_damage(); float_render();
        return;
    }
    if (op_open) return;
    r=paint_stretch_skew(&cv,&n,candidate_stretch[0],candidate_stretch[1],candidate_stretch[2],candidate_stretch[3],bg);
    if (r) { if (r==-ENOMEM) no_memory(); else message(_("The picture would be too large.")); return; }
    make_room();
    replace_canvas(&n);
    dmg_all();
}
/* A swatch and drawing color retain all eight bits of each dialog channel. */
static void define_colour(int red, int green, int blue)
{
    swatch[selected_swatch]=(u32)red<<16 | (u32)green<<8 | (u32)blue;
    fg=swatch[selected_swatch];
}
static void set_wallpaper(int mode)
{
    if (!wallpaper_cb || !wallpaper_folder) return;
    finish_pending(); drop_selection();
    char file[PAINT_PATH_MAX];
    int n=snprintf(file,sizeof(file),"%s/CiukPaint.bmp",wallpaper_folder);
    if (n<0 || (size_t)n>=sizeof(file)) { error_message(-ENAMETOOLONG); return; }
    int r=paint_write_image(file,PAINT_BMP24,&cv);
    if (!r) r=wallpaper_cb(wallpaper_host,file,mode);
    if (r) message(r==-EINVAL ? _("This picture cannot be used as the wallpaper.") : ciuki_strerror(-r));
    else message(mode==PAINT_WALL_TILE ? _("The picture is now the wallpaper (tiled).") : _("The picture is now the wallpaper (centered)."));
}
void paint_wallpaper_callback(int (*set)(void *, const char *, int), void *host, const char *folder)
{ wallpaper_cb=set; wallpaper_host=host; wallpaper_folder=folder; }
/* File > Send (Windows 98 Paint: MAPISendDocuments): the unchanged saved picture is sent as it is; otherwise a copy of the
 * picture as it is now is written in the Send folder, named like the picture (Untitled when it has no name), and sent. */
static void send_picture(void)
{
    if (!send_cb) return;
    finish_pending(); drop_selection();
    char copy[PAINT_PATH_MAX]; const char *file=NULL;
    if (path[0] && !dirty && !op_open && strlen(path)<=150) file=path;
    else {
        if (!send_folder) { message(_("The picture cannot be sent from this session.")); return; }
        char name[DU_TEXT_MAX]; const char *base=strrchr(path,'/'); snprintf(name,sizeof(name),"%s",path[0] ? (base ? base+1 : path) : "Untitled");   /* l10n-ignore: file name */
        char *dot=strrchr(name,'.'); if (dot && dot!=name) *dot=0;
        int n=snprintf(copy,sizeof(copy),"%s/%.100s%s",send_folder,name,format_ext(save_format));
        if (n<0 || (size_t)n>=sizeof(copy) || n>150) { error_message(-ENAMETOOLONG); return; }
        int r=paint_write_image_quality(copy,save_format,&cv,jpeg_quality);
        if (r) { error_message(r); return; }
        file=copy;
    }
    int r=send_cb(callback_host,file);
    if (r) { char text[160]; snprintf(text,sizeof(text),_("The picture could not be sent: %s"),ciuki_strerror(-r)); message(text); }
}
void paint_page_callback(int (*page)(void *, struct paint_page *)) { page_cb=page; update_menus(); }
void paint_send_callback(int (*send)(void *, const char *), const char *folder) { send_cb=send; send_folder=folder; update_menus(); }
static void do_save(const char *p)
{
    int r=paint_save(p,save_format);
    if (r) { abandon(); error_message(r); } else if (pending) run_pending();
}
/* Edit > Copy To: the selection, exactly as Copy takes it (unselected pixels of a free-form selection in the background colour). */
static struct paint_image copyto_image;   /* taken when the command starts; Copy To never touches the clipboard */
static void copy_to(const char *file)
{
    enum paint_format format; const char *ext=strrchr(file,'.');
    if (!ext || !format_of(ext,&format)) { message(_("Use the .bmp, .png, .gif or .jpg extension.")); return; }
    if (!copyto_image.pixels) return;
    for (int y=0;y<copyto_image.h;y++) for (int x=0;x<copyto_image.w;x++) if (rowp(&copyto_image,y)[x]==MASKED_PIXEL) rowp(&copyto_image,y)[x]=bg;
    int r=paint_write_image_quality(file,format,&copyto_image,jpeg_quality);
    if (r) error_message(r);
}
/* Edit > Paste From: a picture file becomes the floating selection, as Paste does with the clipboard. */
static void paste_from(const char *file)
{
    struct paint_image image={0}; int r=paint_read_image(file,&image);
    if (r) { error_message(r); return; }
    if (image.w>PAINT_MAX_AXIS || image.h>PAINT_MAX_AXIS || (uint64_t)image.w*(uint64_t)image.h>PAINT_MAX_PIXELS) { img_free(&image); error_message(-EFBIG); return; }
    img_free(&clip); clip=image; paste_clip();
}
static void dialog_result(const struct du_event *e)
{
    if (e->id==D_CHANGES) {
        if (e->index==2) abandon();
        else if (e->index==1) run_pending();
        else if (!path[0]) file_dialog(1); else do_save(path);
    } else if (e->id==D_OPEN) { if (!e->index) error_message(paint_open(e->text)); }
    else if (e->id==D_COPYTO) { if (!e->index) copy_to(e->text); img_free(&copyto_image); }
    else if (e->id==D_PASTEFROM) { if (!e->index) paste_from(e->text); }
    else if (e->id==D_SAVE) {
        if (e->index) { abandon(); return; }
        /* The dialog already added the default extension and asked before replacing a file. */
        const char *ext=strrchr(e->text,'.');
        snprintf(pending_path,sizeof(pending_path),"%s",e->text);
        if (!ext || !format_of(ext,&save_format)) { abandon(); message(_("Use the .bmp, .png, .gif or .jpg extension.")); return; }
        do_save(pending_path);
    }
    else if (e->id==D_FORMAT) { if (!e->index) {
        save_format=candidate_format; jpeg_quality=candidate_quality;
        if (settings_save()) du_message(ui,D_SETTINGS,"CiukPaint",_("Program settings could not be saved.\nYou can still save the picture."),DU_DLG_ICON_INFO,NULL,0,0,0);
        else file_dialog(1);
    } }
    else if (e->id==D_SETTINGS) file_dialog(1);
    else if (e->id==D_ATTR && !e->index) { if (candidate_w!=cv.w || candidate_h!=cv.h) resize_canvas(candidate_w,candidate_h); }
    else if (e->id==D_FLIP && !e->index) transform(candidate_transform);
    else if (e->id==D_ZOOM && !e->index) set_zoom(candidate_zoom,scx+page_w()/2,scy+page_h()/2);
    else if (e->id==D_STRETCH && !e->index) stretch_skew_apply();
    else if (e->id==D_COLOURS) {
        uint32_t color;
        if (!e->index && !du_color_parse(e->text,&color)) define_colour((int)(color>>16)&255,(int)(color>>8)&255,(int)color&255);
        /* Add to Custom Colors updates the shared dialog array even on Cancel. */
        if (settings_save()) message(_("Program settings could not be saved."));
    }
    else if (e->id==D_FONT && !e->index) {
        if (candidate_font<nfonts) snprintf(font_file,sizeof(font_file),"%s",font_files[candidate_font]);
        text_scale=candidate_scale; text_bold=candidate_bold; font_load(); if (text_on) text_render();
    }
    layout();
}
static void send_picture(void);
void paint_command(int id)
{
    /* View Bitmap and Print Preview give way to any other command; Print, Page Setup and Send work from the preview. */
    if (view_bitmap && id!=M_VIEWBMP) view_bitmap=0;
    if (preview_on && id!=M_PREVIEW && id!=M_PRINT && id!=M_PAGESETUP && id!=M_SEND && id!=M_HELP && id!=M_ABOUT) preview_on=0;
    /* Edit accelerators belong to the text field while text is being typed. */
    if (text_on && (id==M_CUT || id==M_COPY || id==M_PASTE || id==M_SELALL || id==M_CLEARSEL)) {
        unsigned code=id==M_CUT?0x2d:id==M_COPY?0x2e:id==M_PASTE?0x2f:id==M_SELALL?0x1e:DU_KEY_DELETE;
        du_ta_key(&text_edit,code,id==M_CLEARSEL?0:DU_CTRL); text_render(); layout(); return;
    }
    switch (id) {
    case M_NEW: ask_then(A_NEW); break;
    case M_OPEN: ask_then(A_OPEN); break;
    case M_SAVE: finish_pending(); drop_selection(); if (!path[0]) file_dialog(1); else do_save(path); break;
    case M_SAVEAS: finish_pending(); drop_selection(); format_dialog(); break;
    case M_PAGESETUP: case M_PRINT:
        finish_pending(); if (printing_cb) printing_cb(callback_host,id==M_PAGESETUP); break;
    case M_PREVIEW: if (printing_cb && page_cb) { finish_pending(); drop_selection(); view_bitmap=0; preview_on=!preview_on; } break;
    case M_SEND: send_picture(); break;
    case M_RECENT1: case M_RECENT2: case M_RECENT3: case M_RECENT4:
        if ((unsigned)(id-M_RECENT1)<mru_count) { snprintf(recent_path,sizeof(recent_path),"%s",mru[id-M_RECENT1]); ask_then(A_RECENT); }
        break;
    case M_EXIT: ask_then(A_EXIT); break;
    case M_UNDO: undo(0); break; case M_REDO: undo(1); break;
    case M_CUT: if (sel_on && copy_selection()) clear_selection(); break;
    case M_COPY: if (sel_on) copy_selection(); break; case M_PASTE: paste(); break;
    case M_COPYTO: if (sel_on && !text_on && selection_image(&copyto_image)) picture_dialog(D_COPYTO,1); break;
    case M_PASTEFROM: if (!text_on) picture_dialog(D_PASTEFROM,0); break;
    case M_CLEARSEL: clear_selection(); break;
    case M_SELALL: finish_pending(); drop_selection(); select_tool(T_SELECT); sel_on=1; selx=sely=0; selw=cv.w; selh=cv.h; break;
    case M_TOOLBOX: show_tools=!show_tools; break; case M_COLORBOX: show_colors=!show_colors; break;
    case M_STATUS: show_status=!show_status; break;
    case M_ZOOMIN: case M_ZOOMOUT: set_zoom(zoom_step(id==M_ZOOMIN?1:-1),scx+page_w()/2,scy+page_h()/2); break;
    case M_Z1: case M_Z2: case M_Z4: case M_Z6: case M_Z8: set_zoom(zooms[id-M_Z1],scx+page_w()/2,scy+page_h()/2); break;
    case M_GRID: if (zoom>=4) show_grid=!show_grid; break;
    case M_ZOOM_CUSTOM: zoom_dialog(); break;
    case M_THUMB: if (zoom>=2) show_thumb=!show_thumb; break;
    case M_VIEWBMP: finish_pending(); drop_selection(); preview_on=0; view_bitmap=!view_bitmap; break;
    case M_FONT: font_dialog(); break; case M_FLIP: finish_pending(); flip_dialog(); break;
    case M_STRETCH: finish_pending(); stretch_dialog(); break;
    case M_COLOURS: finish_pending(); colours_dialog(); break;
    case M_WALL_TILE: set_wallpaper(PAINT_WALL_TILE); break; case M_WALL_CENTER: set_wallpaper(PAINT_WALL_CENTER); break;
    case M_INVERT: finish_pending(); transform(6); break;
    case M_ATTR: finish_pending(); drop_selection(); attributes_dialog(); break;
    case M_CLEARIMG: finish_pending(); drop_selection(); begin_op(0); fill_rect(0,0,cv.w-1,cv.h-1,bg); commit_op(); break;
    case M_OPAQUE: opaque=!opaque; if (floating) float_render(); if (text_on) text_render(); break;
    case M_HELP:
        if (!du_help(ui, NULL)) break;   /* G15: the CiukPaint topic in CiukiOS Help */
        message(_("Choose a tool; its options appear below the tool box.\nLeft: foreground. Right: background. Palette: left/right click.\nSelect: choose Rect or Free, then drag the selection.\nDrag inside to move (Ctrl: copy). Arrows move it.\nRight-click a selection for the edit menu.\nText: click, type, click outside to place. Esc cancels.\nCurve: draw a line, then drag twice to bend it.\nPolygon: drag first side, click corners, double-click to close.\nRight eraser: erase only the foreground colour.\nCtrl+Z Undo, Ctrl+Y Repeat, Ctrl+X/C/V Cut/Copy/Paste.\nCtrl+A Select All, Del Clear, Ctrl+I Invert, Ctrl+R Rotate.\nCtrl+E Attributes, Ctrl+T/L Tool/Colour Box, Ctrl+G Grid.\nCtrl+PgDn/PgUp Zoom. Arrows scroll; PgUp/PgDn page.")); break;
    case M_ABOUT:
        if (!du_about(ui,"CiukPaint",_("Original CiukiOS bitmap editor.\nBMP and PNG import; BMP and PNG save."))) break;
        du_message(ui,999,_("About CiukPaint"),_("CiukPaint\nClassic computing, one woof at a time.\nOriginal CiukiOS bitmap editor, native desktop edition.\nBMP (1/4/8/24/32-bit) and PNG import.\nOriginal 8-bit BMP, 24-bit BMP and PNG save.\nOne undo/redo level. Maximum 2048 x 1200 pixels."),DU_DLG_ICON_INFO,NULL,0,0,0);
        du_dialog_icon(ui,du_icon_argb(DU_ICON_CIUKI,32)); break;
    }
    layout();
}

static int text_drag;
static void option_click(int sx, int sy)
{
    int dx=sx-optx-2, dy=sy-opty-2;
    if (dx<0 || dy<0 || dx>=OPT_W-4 || dy>=OPT_H-4) return;
    switch (tool) {
    case T_LINE: case T_CURVE: if (dy/15<5) line_w=dy/15+1; break;
    case T_RECT: case T_POLY: case T_ELLIPSE: case T_RRECT: if (dy/25<3) fill_style=dy/25; break;
    case T_ERASER: eraser_size=imin(3,dy/19); break;
    case T_ZOOM: if (dy/15<5) set_zoom(zooms[dy/15],scx+page_w()/2,scy+page_h()/2); break;
    case T_BRUSH: if (dy/19<4) { brush_kind=brush_kinds[dy/19]; brush_size=imin(2,dx/16); } break;
    case T_AIR: if (dy/25<3) air_size=dy/25; break;
    case T_SELECT:
        if (dy<36) { drop_selection(); free_select=dy>=18; }
        else { opaque=dy<56; if (floating)float_render(); }
        break;
    case T_TEXT: opaque=dy<38; if (floating) float_render(); if (text_on) text_render(); break;
    default: return;
    }
}
static void nudge(int dx, int dy)
{
    if (!floating && !lift(0)) return;
    selx+=dx; sely+=dy; float_render();
}
static void cancel_pointer(void)
{
    if (drag) {
        /* Capture loss cancels previews; freehand strokes already visible
         * are committed, as a release at the last known point. */
        if (drag_mode==DM_FREE) commit_op();
        else if (drag_mode!=DM_MOVE && drag_mode!=DM_NEWSEL) cancel_op();
        if (drag_mode==DM_CURVE) curve_stage=0;
        if (drag_mode==DM_POLY) npt=0;
        if (drag_mode==DM_NEWSEL) { sel_on=0; lasso_count=0; img_free(&selection_mask); }
        drag=0; drag_mode=DM_NONE; pen_replace=-1;
    }
    text_drag=0; du_timer_stop(ui,T_AIR);
}
static void editor_key(const struct du_event *e)
{
    unsigned key=e->key;
    if (key==DU_KEY_ESC) {
        if (text_on) { text_on=0; cancel_op(); }
        else if (npt) { npt=0; cancel_op(); }
        else if (curve_stage) { curve_stage=0; cancel_op(); }
        else drop_selection();
        cancel_pointer(); layout(); return;
    }
    if (text_on) {
        int handled=0;
        if (!(e->modifiers & DU_CTRL) && (key==DU_KEY_UP || key==DU_KEY_DOWN || key==DU_KEY_HOME || key==DU_KEY_END)) {
            int at=(int)text_edit.cursor,x,y;
            if (key==DU_KEY_HOME) while (at && text[at-1]!='\n') at--;
            else if (key==DU_KEY_END) while (at<text_len && text[at]!='\n') at++;
            else { text_position(at,&x,&y); at=text_at(x,y+(key==DU_KEY_UP?-16:16)*text_scale); }
            du_ta_select(&text_edit,e->modifiers & DU_SHIFT?text_edit.anchor:(size_t)at,(size_t)at); handled=1;
        } else handled=du_ta_key(&text_edit,key,e->modifiers);
        if (!handled && e->ch && !(e->modifiers & DU_CTRL)) handled=du_ta_text(&text_edit,e->ch>=32 && e->ch<=126?e->ch:'?');
        if (handled) { text_render(); layout(); return; }
    }
    if (key==DU_KEY_MENU || (key==DU_KEY_F10 && e->modifiers==DU_SHIFT)) { context_menu(vx+40,vy+40); return; }
    if (drag) return;
    int old_x=scx,old_y=scy;
    int dx=0,dy=0,step=imax(1,32/zoom);
    if (key==DU_KEY_LEFT) dx=-1; else if (key==DU_KEY_RIGHT) dx=1;
    else if (key==DU_KEY_UP) dy=-1; else if (key==DU_KEY_DOWN) dy=1;
    else if (key==DU_KEY_PGUP) scy-=page_h(); else if (key==DU_KEY_PGDN) scy+=page_h();
    else if (key==DU_KEY_HOME) scx=scy=0;
    else if (key==DU_KEY_END) { scx=cv.w; scy=cv.h; }
    if (sel_on && (dx || dy)) nudge(dx,dy); else { scx+=dx*step; scy+=dy*step; scroll_canvas(old_x,old_y); }
    partial_layout=1; layout(); partial_layout=0;
}
static void event(struct du_ui *u, const struct du_event *e, void *arg)
{
    (void)arg;
    if (e->type==DU_EV_DIALOG) { dialog_result(e); return; }
    /* fx-19 WM_DROPFILES, as Windows Paint: open the first dropped picture
     * after the question about unsaved changes. */
    if (e->type==DU_EV_DROPFILES) {
        if (!u->dialog.kind && du_drop_file(0,dropped_path,sizeof(dropped_path))>0 && dropped_path[0]) ask_then(A_DROP);
        return;
    }
    if (e->type==DU_EV_ACTIVATE) { paint_command(e->id); return; }
    /* View Bitmap ends with any key or a click; the Print Preview keys are Esc (close) and Enter (print). */
    if (view_bitmap) {
        int modifier=e->key==DU_KEY_LCTRL || e->key==DU_KEY_RCTRL || e->key==DU_KEY_LSHIFT || e->key==DU_KEY_RSHIFT || e->key==DU_KEY_LALT || e->key==DU_KEY_RALT || e->key==DU_KEY_CAPS;
        if ((e->type==DU_EV_KEY && !modifier) || (e->type==DU_EV_POINTER && e->index==DU_POINTER_DOWN)) { view_bitmap=0; layout(); }
        return;
    }
    if (preview_on) {
        if (e->type==DU_EV_POINTER && e->id>=P_PREVIEW && e->id<P_PREVIEW+3) {   /* the toolbar buttons: Print, Page Setup, Close */
            int i=e->id-P_PREVIEW; struct du_rect b=du_get(u,e->id)->box;
            if (e->index==DU_POINTER_DOWN) { pv_down=i; du_invalidate(u,b); }
            else if (e->index==DU_POINTER_UP || e->index==DU_POINTER_CANCEL) {
                int hit=e->index==DU_POINTER_UP && pv_down==i && du_contains(b,e->x,e->y);
                pv_down=-1; du_invalidate(u,b);
                if (hit) paint_command(i==0 ? M_PRINT : i==1 ? M_PAGESETUP : M_PREVIEW);
            }
        }
        else if (e->type==DU_EV_KEY && e->key==DU_KEY_ESC) paint_command(M_PREVIEW);
        else if (e->type==DU_EV_KEY && e->key==DU_KEY_ENTER && !u->dialog.kind) paint_command(M_PRINT);
        return;
    }
    if (e->type==DU_EV_CHANGE && (e->id==P_HSCROLL || e->id==P_VSCROLL)) {
        int ox=scx,oy=scy;
        if (e->id==P_HSCROLL) scx=e->index; else scy=e->index;
        scroll_canvas(ox,oy);
        partial_layout=1; layout(); partial_layout=0; return;
    }
    if (e->type==DU_EV_KEY) { editor_key(e); return; }
    if (e->type==DU_EV_TICK && e->id==T_AIR && drag && tool==T_AIR && drag_mode==DM_FREE) { spray(lx,ly,c1); flush(); return; }
    if (e->type!=DU_EV_POINTER) return;
    if (e->index==DU_POINTER_CANCEL) { cancel_pointer(); return; }
    int btn=(int)e->key;
    if (e->id>=P_TOOL && e->id<P_TOOL+NTOOLS) {
        int next=du_contains(du_get(u,e->id)->box,e->x,e->y) ? e->id-P_TOOL : -1;
        if (next!=tool_hot) {
            if (tool_hot>=0) du_invalidate_widget(u,P_TOOL+tool_hot);
            tool_hot=next; if (next>=0) du_invalidate_widget(u,P_TOOL+next);
        }
        if (e->index==DU_POINTER_DOWN) { select_tool(e->id-P_TOOL); layout(); }
        return;
    }
    if (tool_hot>=0) { du_invalidate_widget(u,P_TOOL+tool_hot); tool_hot=-1; }
    if (e->index==DU_POINTER_DOWN && e->id>=P_SWATCH && e->id<P_SWATCH+NSWATCH) {
        if (btn==1) { selected_swatch=(unsigned)(e->id-P_SWATCH); fg=swatch[selected_swatch]; }
        else if (btn==2) bg=swatch[e->id-P_SWATCH];
        if (floating && !opaque) float_render(); if (text_on) text_render(); layout(); return;
    }
    if (e->id==P_OPTIONS) { if (e->index==DU_POINTER_DOWN) { option_click(e->x,e->y); layout(); } return; }
    if (e->id!=P_CANVAS) return;
    if (e->index==DU_POINTER_DOWN && !drag && thumbnail_click(e->x,e->y)) { partial_layout=1; layout(); partial_layout=0; return; }
    int old_x=ptr_x,old_y=ptr_y;
    if (e->index==DU_POINTER_MOVE && u->capture<0 && !du_contains(du_get(u,P_CANVAS)->box,e->x,e->y)) {
        /* Erase the departing preview while retaining the last image
         * coordinates in the status panel, as before update regions. */
        if (ptr_x>=0 && (tool==T_BRUSH || tool==T_ERASER || tool==T_AIR)) {
            int radius=(tool==T_AIR ? 6+air_size*4 : 12)*zoom;
            du_invalidate(u,du_intersection((struct du_rect){vx,vy,vw,vh},(struct du_rect){
                vx+4+(ptr_x-scx)*zoom-radius,vy+4+(ptr_y-scy)*zoom-radius,2*radius+zoom,2*radius+zoom}));
        }
        return;
    }
    int x,y; to_img(e->x,e->y,&x,&y);
    /* Capture can extend beyond the client; bounded coordinates keep all
     * drawing arithmetic inside the supported image domain. */
    x=imax(-PAINT_MAX_AXIS,imin(x,2*PAINT_MAX_AXIS)); y=imax(-PAINT_MAX_AXIS,imin(y,2*PAINT_MAX_AXIS));
    ptr_x=x>=0 && x<cv.w && y>=0 && y<cv.h?x:-1; ptr_y=y;
    if (e->index==DU_POINTER_DOWN) {
        if (btn!=1 && btn!=2) return;
        status[0]=0;
        if (text_on && btn==1 && text_contains(x,y)) {
            size_t at=(size_t)text_at(x,y);
            du_select_click(&text_edit.selection,text,at,(u->modifiers&DU_SHIFT)!=0,
                            u->now,e->x,e->y,&text_edit.anchor,&text_edit.cursor);
            text_drag=1; layout(); return;
        }
        if (btn==2 && (tool==T_SELECT || inside_sel(x,y)) && !text_on) { context_menu(e->x,e->y); return; }
        tool_down(x,y,btn);
        if (drag && tool==T_AIR) du_timer_start(u,T_AIR,55000000ull,1);
    } else if (text_drag) {
        du_select_drag(&text_edit.selection,text,(size_t)text_at(x,y),&text_edit.anchor,&text_edit.cursor);
        if (e->index==DU_POINTER_UP) text_drag=0;
    } else if (e->index==DU_POINTER_MOVE) { if (drag) tool_move(x,y); }
    else if (e->index==DU_POINTER_UP && drag==btn) { tool_up(x,y); du_timer_stop(u,T_AIR); }
    /* Freehand strokes already carry exact image damage. Selection/text
     * overlays have their own retained preview bounds. */
    if (tool==T_SELECT || text_drag || text_on) du_invalidate(u,(struct du_rect){vx,vy,vw,vh});
    if (tool==T_BRUSH || tool==T_ERASER || tool==T_AIR) {
        int radius=(tool==T_AIR ? 6+air_size*4 : 12)*zoom;
        if (old_x>=0) du_invalidate(u,(struct du_rect){vx+4+(old_x-scx)*zoom-radius,vy+4+(old_y-scy)*zoom-radius,2*radius+zoom,2*radius+zoom});
        if (ptr_x>=0) du_invalidate(u,(struct du_rect){vx+4+(ptr_x-scx)*zoom-radius,vy+4+(ptr_y-scy)*zoom-radius,2*radius+zoom,2*radius+zoom});
    }
    partial_layout=1; layout(); partial_layout=0;
}
int paint_attach(struct du_ui *u)
{
    if (ui) return -EBUSY;
    if (!u || u->count) return -EINVAL;
    partial_layout=0; dx0=dy0=0; dx1=dy1=-1;
    ui=u; quit_cb=NULL; decline_cb=NULL; title_cb=NULL; callback_host=NULL; selected_swatch=0;
    settings_path[0]=0; jpeg_quality=PAINT_JPEG_DEFAULT_QUALITY;
    for (unsigned i=0;i<16;i++) custom_colors[i]=0xffffff;
    fg=BLACK; bg=WHITE; tool=prev_tool=T_PENCIL; tool_hot=-1; zoom=1;
    line_w=pen_size=1; fill_style=0; brush_kind=PEN_ROUND; brush_size=eraser_size=air_size=1;
    text_scale=1; text_bold=0; opaque=1; font_file[0]=0;
    show_tools=show_colors=show_status=1; show_grid=0; ptr_x=-1;
    show_thumb=view_bitmap=preview_on=0; mru_count=0; page_cb=NULL; send_cb=NULL; send_folder=NULL;
    pending=closing=text_drag=drag=drag_mode=curve_stage=npt=0;
    save_format=PAINT_BMP24; status[0]=0; seed=12345;
    memset(slot_of,0,sizeof(slot_of)); nslots=op_open=undo_kind=undone=dirty=0;
    sel_on=floating=text_on=free_select=lasso_count=0; pen_replace=-1;
    choose_swatches(); font_load();
    if (du_ta_init(&text_edit,TEXT_MAX)) { ui=NULL; return -ENOMEM; }
    text=text_edit.text;
    if (!img_alloc(&cv,DEF_W,DEF_H)) { du_ta_free(&text_edit); ui=NULL; return -ENOMEM; }
    img_fill(&cv,WHITE); path[0]=0; scx=scy=0;
    translate_menus();
    u->menus=menus; u->menu_count=sizeof(menus)/sizeof(menus[0]); u->event=event; u->paint=render; u->text_caret=paint_caret; u->layout=relayout; u->user=NULL;
    if (!du_add(u,DU_CANVAS,P_CANVAS,(struct du_rect){0,0,1,1},"")) goto full;
    du_add(u,DU_SCROLLBAR,P_HSCROLL,(struct du_rect){0,0,1,1},"");
    du_add(u,DU_SCROLLBAR,P_VSCROLL,(struct du_rect){0,0,1,1},"");
    du_add(u,DU_STATUS,P_STATUS,(struct du_rect){0,0,1,1},"");
    for (int i=0;i<NTOOLS;i++) if (!du_add(u,DU_CANVAS,P_TOOL+i,(struct du_rect){0,0,1,1},_(tool_names[i]))) goto full;
    for (int i=0;i<NSWATCH;i++) if (!du_add(u,DU_CANVAS,P_SWATCH+i,(struct du_rect){0,0,1,1},"")) goto full;
    if (!du_add(u,DU_CANVAS,P_OPTIONS,(struct du_rect){0,0,1,1},"")) goto full;
    static const char *const preview_labels[3]={NC_("button:paint-preview", "&Print..."),NC_("button:paint-preview", "Page Set&up..."),NC_("button:paint-preview", "&Close")};
    for (int i=0;i<3;i++) {
        pv_text[i]=C_("button:paint-preview",preview_labels[i]);
        struct du_widget *b=du_add(u,DU_CANVAS,P_PREVIEW+i,(struct du_rect){0,0,1,1},"");
        if (!b) goto full;
        b->hidden=1;
    }
    pv_down=-1;
    layout(); du_focus(u,P_CANVAS); update_title(); return 0;
full:
    paint_detach(); return -ENOSPC;
}
void paint_callbacks(void (*quit)(void *), void (*title)(void *, const char *), void *host)
{ quit_cb=quit; title_cb=title; callback_host=host; update_title(); }
void paint_print_callback(void (*printing)(void *,int)) { printing_cb=printing; update_menus(); }
void paint_detach(void)
{
    if (!ui) return;
    open_finish();
    cancel_pointer(); du_dialog_close(ui); du_menu_close(ui);
    img_free(&cv); img_free(&old); pool_free(); img_free(&flt); img_free(&clip); img_free(&copyto_image); img_free(&selection_mask); du_ta_free(&text_edit);
    ui->event=NULL; ui->paint=NULL; ui->text_caret=NULL; ui->layout=NULL; ui->menus=NULL; ui->menu_count=ui->count=0;
    ui=NULL; quit_cb=NULL; decline_cb=NULL; printing_cb=NULL; title_cb=NULL; callback_host=NULL; text=NULL;
    ui=NULL; quit_cb=NULL; decline_cb=NULL; title_cb=NULL; callback_host=NULL; wallpaper_cb=NULL; wallpaper_folder=NULL; text=NULL;
    page_cb=NULL; send_cb=NULL; send_folder=NULL; view_bitmap=preview_on=0;
}
static int install_image(const char *p, struct paint_image next)
{
    finish_pending(); drop_selection(); drop_undo(); pool_free(); img_free(&cv);
    image_revision++; cv=next; snprintf(path,sizeof(path),"%s",p); dirty=0; scx=scy=0;
    save_format=PAINT_BMP24; format_of(strrchr(p,'.'),&save_format);
    mru_add(path);
    update_title(); layout(); return 0;
}
static struct { struct du_job job; struct paint_image image; char path[PAINT_PATH_MAX]; int error; uint64_t revision; } opening;
static void read_image(void *unused)
{ (void)unused; opening.error=paint_read_image(opening.path,&opening.image); }
int paint_open_begin(const char *p)
{
    if (opening.job.started) return -EBUSY;
    if (strlen(p)>=sizeof(opening.path)) return -ENAMETOOLONG;
    opening.revision=image_revision;
    strcpy(opening.path,p); opening.image=(struct paint_image){0};
    return du_job_start_ui(&opening.job,read_image,NULL,ui);
}
int paint_open_poll(void)
{
    if (!du_job_ready(&opening.job)) return 0;
    du_job_finish(&opening.job);
    if (opening.error) return opening.error;
    if (opening.revision!=image_revision) { img_free(&opening.image); return -EBUSY; }
    struct paint_image image=opening.image; opening.image=(struct paint_image){0};
    install_image(opening.path,image); return 1;
}
int paint_open(const char *p)
{
    if (strlen(p)>=sizeof(path)) return -ENAMETOOLONG;
    struct paint_image next={0}; int r=paint_read_image(p,&next);
    return r ? r : install_image(p,next);
}
static void open_finish(void)
{ du_job_finish(&opening.job); img_free(&opening.image); }
int paint_save(const char *p, enum paint_format format)
{
    if (strlen(p)>=sizeof(path)) return -ENAMETOOLONG;
    char name[DU_TEXT_MAX]; snprintf(name,sizeof(name),"%s",p);
    finish_pending(); drop_selection();
    int r=paint_write_image_quality(name,format,&cv,jpeg_quality);
    if (!r) { snprintf(path,sizeof(path),"%s",name); save_format=format; dirty=0; mru_add(path); update_title(); layout(); }
    return r;
}
int paint_request_close(void)
{ if (closing) return 0; if (dirty || op_open) { ask_then(A_EXIT); return 1; } return 0; }
void paint_snapshot(struct paint_state *s)
{
    *s=(struct paint_state){.width=cv.w,.height=cv.h,.tool=tool,.zoom=zoom,.scroll_x=scx,.scroll_y=scy,.dirty=dirty,
        .can_undo=op_open || (undo_kind && !undone),.can_redo=undo_kind && undone && !op_open,
        .selection=sel_on,.floating=floating,.text=text_on,.operation=op_open,.selection_x=selx,.selection_y=sely,
        .free_select=free_select,.text_cursor=text_edit.cursor,.text_anchor=text_edit.anchor,.text_bytes=text_edit.len,
        .selection_w=selw,.selection_h=selh,.foreground=fg,.background=bg,
        .view={vx,vy,vw,vh},.options={optx,opty,OPT_W,OPT_H},.colors={0,cby,W,CB_H}};
}
uint32_t paint_pixel(int x,int y) { return pixel(x,y); }
uint32_t paint_rgb(uint32_t color) { return color; }
const char *paint_path(void) { return path; }
