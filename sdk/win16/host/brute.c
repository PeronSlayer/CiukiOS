/* fx-pointprint c29: GDI's services to Windows 3.1/9x printer drivers. A raster printer driver (the universal driver's
 * minidrivers, dot-matrix and laser drivers) keeps its page or band as a monochrome memory bitmap and draws into it with
 * GDI's "brute" functions, which "take the same parameters and return values as the corresponding driver functions",
 * lpDevice always pointing to a BITMAP whose first word (bmType) is zero; the printer driver "should use the brute
 * functions only for monochrome (not color) bitmaps", and a colour is white when its weighted average is 128 or more,
 * black otherwise (Microsoft Windows 3.1 DDK, Device Driver Adaptation Guide, "Brute Functions" printbrute, "PBITMAP",
 * "ScanLR", "Pixel", "Output (OS_SCANLINES)", "ColorInfo", "RealizeObject", "StrBlt", "ExtTextOut", "FONTINFO"; mirror
 * https://dos-help.soulsphere.org/ddag31qh.hlp/). The GDI ordinals are those of Wine 10.0 dlls/gdi.exe16/gdi.exe16.spec
 * (DMBITBLT 201, DMCOLORINFO 202, dmEnumDFonts 206, DMENUMOBJ 207, DMOUTPUT 208, DMPIXEL 209, dmRealizeObject 210, DMSTRBLT
 * 211, DMSCANLR 212, DMEXTTEXTOUT 214, DMGETCHARWIDTH 215, QueryAbort 155); Wine stubs every brute function, so the
 * behaviour here is written from the DDK. dmTranspose (220), dmStretchBlt/dmStretchDIBits/dmDIBBits/dmSetDIBToDev
 * (216-219) are not provided: the DDK pages read do not define them for GDI's monochrome library.
 *
 * Representation (GDI's own, opaque to drivers): a monochrome bitmap bit 1 is white, 0 black; a physical colour is
 * 0x00FFFFFF (white) or 0 (black); the physical pen and brush dmRealizeObject makes are the records below. Fonts are not
 * realized for a bitmap (dmRealizeObject answers 0 for OBJ_FONT, as display drivers do): GDI realizes its own raster
 * font (w16_gdi_font_build) and the brute text functions draw the FONTINFO GDI made. Freestanding: no libc.
 * SPDX-License-Identifier: MIT */
#include "prndrv.h"

static uint16_t g16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t g32(const uint8_t *p) { return (uint32_t)g16(p) | (uint32_t)g16(p + 2) << 16; }
static void p16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void p32(uint8_t *p, uint32_t v) { p16(p, v); p16(p + 2, v >> 16); }
#define WHITE 0x00ffffffu

/* ------------------------------------------------------------------ Pascal arguments */
/* The values of the arguments in declaration order; widths 2 or 4; the first argument lies at the highest address. */
static void unpack(const uint8_t *raw, unsigned bytes, const uint8_t *widths, unsigned count, uint32_t *v)
{
    unsigned at = bytes;
    for (unsigned k = 0; k < count; k++) { at -= widths[k]; v[k] = widths[k] == 4 ? g32(raw + at) : g16(raw + at); }
}

/* ------------------------------------------------------------------ monochrome bitmaps (DDK, PBITMAP) */
struct bm { struct w16_host *h; uint32_t bits; uint16_t width, height, wbytes, segindex, scanseg; };
static int bm_load(struct w16_host *h, uint32_t far, struct bm *b)
{
    const uint8_t *p = w16_host_pointer(h, far, 32, 0);
    if (!p || g16(p) || p[8] != 1 || p[9] != 1) return 0;   /* bmType 0, one plane, one bit per pixel */
    b->h = h; b->width = g16(p + 2); b->height = g16(p + 4); b->wbytes = g16(p + 6); b->bits = g32(p + 10);
    b->segindex = g16(p + 22); b->scanseg = g16(p + 24);
    if (!b->width || !b->height || b->width > 0x7fffu || b->height > 0x7fffu || b->wbytes < (b->width + 7u) / 8u) return 0;
    if (b->segindex ? !b->scanseg || (uint32_t)b->scanseg * b->wbytes > 0x10000u - (b->bits & 0xffffu)
                    : (uint32_t)b->wbytes * b->height > 0x10000u - (b->bits & 0xffffu)) return 0;
    return 1;
}
/* A raster line: bmScanSegment lines per segment, segment k at the selector of bmBits plus k * bmSegmentIndex. */
static uint8_t *bm_row(const struct bm *b, unsigned y, int write)
{
    uint32_t far = b->bits, row = y;
    if (b->segindex) { uint32_t seg = y / b->scanseg; row = y % b->scanseg; far = (((far >> 16) + seg * b->segindex) & 0xffffu) << 16 | (far & 0xffffu); }
    return w16_host_pointer(b->h, (far & 0xffff0000u) | ((far & 0xffffu) + row * b->wbytes), b->wbytes, write);
}
static int bm_get(const struct bm *b, int x, int y)
{
    const uint8_t *r = bm_row(b, (unsigned)y, 0);
    return r ? r[x >> 3] >> (7 - (x & 7)) & 1 : 1;
}
/* ROP2 (DRAWMODE.Rop2, R2_BLACK 1 ... R2_WHITE 16): bit (2*pen + dest) of Rop2-1 is the result. */
static int rop2(unsigned code, int pen, int dest) { return code >= 1 && code <= 16 ? ((code - 1u) >> (pen * 2 + dest)) & 1 : pen; }
struct clip { int l, t, r, b; };
static void clip_of(const struct bm *b, struct w16_host *h, uint32_t far, struct clip *c)
{
    c->l = 0; c->t = 0; c->r = b->width; c->b = b->height;
    const uint8_t *p = far ? w16_host_pointer(h, far, 8, 0) : 0;
    if (p) {
        int l = (int16_t)g16(p), t = (int16_t)g16(p + 2), r = (int16_t)g16(p + 4), bo = (int16_t)g16(p + 6);
        if (l > c->l) c->l = l;
        if (t > c->t) c->t = t;
        if (r < c->r) c->r = r;
        if (bo < c->b) c->b = bo;
    }
}
/* A span [x0, x1) of line y set from `bit` (a function of x for patterns) under ROP2 and the clip. */
struct paint { unsigned rop; int kind; int bit; uint8_t pattern[8]; int bk, opaque; };   /* kind 0 solid, 1 pattern, 2 hatch mask */
static void span(const struct bm *b, const struct clip *c, int y, int x0, int x1, const struct paint *s)
{
    if (y < c->t || y >= c->b) return;
    if (x0 < c->l) x0 = c->l;
    if (x1 > c->r) x1 = c->r;
    if (x0 >= x1) return;
    uint8_t *r = bm_row(b, (unsigned)y, 1); if (!r) return;
    for (int x = x0; x < x1; x++) {
        int pen;
        if (s->kind == 0) pen = s->bit;
        else {
            int m = s->pattern[y & 7] >> (7 - (x & 7)) & 1;
            if (s->kind == 1) pen = m;
            else if (m) pen = s->bit;
            else if (s->opaque) pen = s->bk;
            else continue;
        }
        int d = r[x >> 3] >> (7 - (x & 7)) & 1, v = rop2(s->rop, pen, d);
        if (v) r[x >> 3] |= (uint8_t)(0x80u >> (x & 7)); else r[x >> 3] &= (uint8_t)~(0x80u >> (x & 7));
    }
}
static int bit_of(uint32_t physical) { return (physical & 1u) != 0; }
static uint32_t luminance_white(uint32_t rgb)
{ return ((rgb & 255u) * 299u + (rgb >> 8 & 255u) * 587u + (rgb >> 16 & 255u) * 114u) / 1000u >= 128u; }

/* ------------------------------------------------------------------ physical pens and brushes (GDI's own records) */
#define PEN_MAGIC 0x5047u      /* "GP" */
#define BRUSH_MAGIC 0x4247u    /* "GB" */
#define PEN_BYTES 12u
#define BRUSH_BYTES 16u
/* Hatch patterns HS_HORIZONTAL 0 ... HS_DIAGCROSS 5 (Windows 3.1 SDK), 8x8, 1 = the hatch line. */
static const uint8_t hatches[6][8] = {
    {0, 0, 0, 0xff, 0, 0, 0, 0}, {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10}, {0x80, 0x40, 0x20, 0x10, 8, 4, 2, 1},
    {1, 2, 4, 8, 0x10, 0x20, 0x40, 0x80}, {0x10, 0x10, 0x10, 0xff, 0x10, 0x10, 0x10, 0x10}, {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81}};
static uint32_t realize(struct w16_host *h, int16_t style, uint32_t in, uint32_t out)
{
    if (style < 0) return 1;                                       /* deletion: nothing to free */
    if (style == 3) return 0;                                      /* OBJ_FONT: GDI realizes its own font */
    if (style != 1 && style != 2) return 0;
    if (!out) return style == 1 ? PEN_BYTES : BRUSH_BYTES;
    const uint8_t *lo = w16_host_pointer(h, in, style == 1 ? 10 : 8, 0);
    uint8_t *po = w16_host_pointer(h, out, style == 1 ? PEN_BYTES : BRUSH_BYTES, 1);
    if (!lo || !po) return 0;
    if (style == 1) {                                              /* LOGPEN16 {style; POINT16 width; COLORREF} */
        w16_zero(po, PEN_BYTES); p16(po, PEN_MAGIC); p16(po + 2, g16(lo)); p16(po + 4, g16(lo + 2) ? g16(lo + 2) : 1);
        po[6] = (uint8_t)luminance_white(g32(lo + 6) & 0xffffffu); return PEN_BYTES;
    }
    uint16_t bs = g16(lo); uint32_t color = g32(lo + 2); uint16_t hatch = g16(lo + 6);   /* LOGBRUSH16 */
    w16_zero(po, BRUSH_BYTES); p16(po, BRUSH_MAGIC);
    if (bs == 1) { p16(po + 2, 1); return BRUSH_BYTES; }          /* BS_NULL (BS_HOLLOW) */
    if (bs == 0) { uint8_t v = luminance_white(color & 0xffffffu) ? 0xff : 0; p16(po + 2, 0); for (unsigned k = 0; k < 8; k++) po[4 + k] = v; return BRUSH_BYTES; }
    if (bs == 2 && hatch < 6) { p16(po + 2, 2); for (unsigned k = 0; k < 8; k++) po[4 + k] = hatches[hatch][k]; po[12] = (uint8_t)luminance_white(color & 0xffffffu); return BRUSH_BYTES; }
    return 0;                                                      /* BS_PATTERN, BS_DIBPATTERN: no source bitmap here */
}
/* The paint of a physical brush; 0 for a hollow brush or a record that is not GDI's. */
static int brush_paint(struct w16_host *h, uint32_t far, const uint8_t *drawmode, struct paint *s)
{
    const uint8_t *b = far ? w16_host_pointer(h, far, BRUSH_BYTES, 0) : 0;
    if (!b || g16(b) != BRUSH_MAGIC || g16(b + 2) == 1) return 0;
    w16_zero(s, sizeof(*s)); s->rop = drawmode ? g16(drawmode) : 13;
    for (unsigned k = 0; k < 8; k++) s->pattern[k] = b[4 + k];
    if (g16(b + 2) == 0) s->kind = 1;
    else { s->kind = 2; s->bit = b[12]; s->opaque = drawmode && g16(drawmode + 2) == 2; s->bk = drawmode ? bit_of(g32(drawmode + 4)) : 1; }
    return 1;
}
struct pen { int bit, width, style; unsigned rop; };
static int pen_of(struct w16_host *h, uint32_t far, const uint8_t *drawmode, struct pen *p)
{
    const uint8_t *q = far ? w16_host_pointer(h, far, PEN_BYTES, 0) : 0;
    if (!q || g16(q) != PEN_MAGIC || g16(q + 2) == 5) return 0;   /* PS_NULL */
    p->style = g16(q + 2); p->width = g16(q + 4); p->bit = q[6]; p->rop = drawmode ? g16(drawmode) : 13;
    if (p->width > 64) p->width = 64;
    return 1;
}
/* Styled lines (PS_DASH 1, PS_DOT 2, PS_DASHDOT 3, PS_DASHDOTDOT 4) as 24-step on/off masks; CiukiOS's choice of lengths. */
static int styled(int style, unsigned step)
{
    static const uint32_t masks[5] = {0xffffffu, 0xfff000u, 0xccccccu, 0xff8e38u, 0xfe3b6cu};
    return style < 1 || style > 4 ? 1 : (int)(masks[style] >> (23u - step % 24u) & 1u);
}
static void dot(const struct bm *b, const struct clip *c, int x, int y, const struct pen *p)
{
    struct paint s = {p->rop, 0, p->bit, {0}, 0, 0};
    int half = (p->width - 1) / 2;
    for (int k = 0; k < p->width; k++) span(b, c, y - half + k, x - half, x - half + p->width, &s);
}
/* A line from (x0, y0) to (x1, y1), the last point excluded (as LineTo). */
static void line(const struct bm *b, const struct clip *c, int x0, int y0, int x1, int y1, const struct pen *p, unsigned *step)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0, sxs = x0 < x1 ? 1 : -1, sys = y0 < y1 ? 1 : -1, e = dx + dy;
    for (unsigned guard = 0; (x0 != x1 || y0 != y1) && guard < 0x20000u; guard++) {
        if (styled(p->style, (*step)++)) dot(b, c, x0, y0, p);
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sxs; }
        if (e2 <= dx) { e += dx; y0 += sys; }
    }
}
/* 64-bit division without a runtime helper (the host links no C runtime: an i686 MSVC-target division of 64-bit values
 * would call __alldiv), then floor(a / b) and ceil(a / b) for b > 0. */
static uint64_t udiv64(uint64_t n, uint64_t d)
{
    uint64_t q = 0, r = 0;
    for (int bit = 63; bit >= 0; bit--) { r = r << 1 | (n >> bit & 1u); if (r >= d) { r -= d; q |= (uint64_t)1 << bit; } }
    return q;
}
static int64_t floordiv(int64_t a, int64_t b) { return a >= 0 ? (int64_t)udiv64((uint64_t)a, (uint64_t)b) : -(int64_t)udiv64((uint64_t)(-a + b - 1), (uint64_t)b); }
static int64_t ceildiv(int64_t a, int64_t b) { return floordiv(a + b - 1, b); }
/* Polygon fill by scan lines: even-odd (OS_ALTPOLYGON) or nonzero winding (OS_WINDPOLYGON). A pixel is inside when its
 * centre is: on line y (centre y + 1/2) an edge crossing at x_c starts the pixels whose centre x + 1/2 >= x_c. */
static int16_t crossings[1024]; static int8_t windings[1024];
static void polygon(const struct bm *b, const struct clip *c, const int16_t *pts, unsigned n, int winding, const struct paint *s)
{
    int top = 0x7fff, bottom = -0x8000;
    for (unsigned k = 0; k < n; k++) { int y = pts[2 * k + 1]; if (y < top) top = y; if (y > bottom) bottom = y; }
    if (top < c->t) top = c->t;
    if (bottom > c->b) bottom = c->b;
    for (int y = top; y < bottom; y++) {
        unsigned m = 0;
        for (unsigned k = 0; k < n && m < 1024; k++) {
            int64_t xa = pts[2 * k], ya = pts[2 * k + 1], xb = pts[2 * ((k + 1) % n)], yb = pts[2 * ((k + 1) % n) + 1];
            if (ya == yb) continue;
            int up = ya < yb; int64_t lo = up ? ya : yb, hi = up ? yb : ya;
            if (y < lo || y >= hi) continue;
            /* x_c = xa + (y + 1/2 - ya) (xb - xa) / (yb - ya); first pixel: ceil(x_c - 1/2). */
            int64_t den = 2 * (yb - ya), num = 2 * xa * (yb - ya) + (2 * (int64_t)y + 1 - 2 * ya) * (xb - xa) - (yb - ya);
            if (den < 0) { den = -den; num = -num; }
            int64_t xc = ceildiv(num, den);
            unsigned j = m++;
            while (j && crossings[j - 1] > xc) { crossings[j] = crossings[j - 1]; windings[j] = windings[j - 1]; j--; }
            crossings[j] = (int16_t)(xc < -0x8000 ? -0x8000 : xc > 0x7fff ? 0x7fff : xc); windings[j] = (int8_t)(up ? 1 : -1);
        }
        if (!winding) for (unsigned k = 0; k + 1 < m; k += 2) span(b, c, y, crossings[k], crossings[k + 1], s);
        else { int w = 0; for (unsigned k = 0; k + 1 < m; k++) { w += windings[k]; if (w) span(b, c, y, crossings[k], crossings[k + 1], s); } }
    }
}
static uint64_t isqrt64(uint64_t v) { uint64_t r = 0, bit = (uint64_t)1 << 62; while (bit > v) bit >>= 2; while (bit) { if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; } else r >>= 1; bit >>= 2; } return r; }
/* The pixels [x0, x1) of row y of the ellipse inscribed in the box [l, r) x [t, b): those whose centre (x + 1/2, y + 1/2)
 * satisfies u^2 H^2 + v^2 W^2 <= W^2 H^2 with u = 2x + 1 - (l + r), v = 2y + 1 - (t + b), W = r - l, H = b - t. */
static int ellipse_row(int l, int t, int r, int b, int y, int *x0, int *x1)
{
    int64_t w = r - l, hh = b - t;
    if (w <= 0 || hh <= 0 || w > 32767 || hh > 32767) return 0;
    int64_t v = 2 * (int64_t)y + 1 - (t + b), room = w * w * (hh * hh - v * v);
    if (room < 0) return 0;
    int64_t m = (int64_t)udiv64(isqrt64((uint64_t)room), (uint64_t)hh);           /* the largest |u| inside */
    int64_t a = ceildiv(-m + l + r - 1, 2), z = floordiv(m + l + r - 1, 2);
    if (z < a) return 0;
    *x0 = (int)a; *x1 = (int)z + 1; return 1;
}
/* Output (DDK; OS_ styles of the driver's Output, numbers of the DDK/Wine win16drv.h): 1 done, 0 error, 0xffff "GDI
 * simulates" for a style the brute library does not draw. */
static uint32_t output(struct w16_host *h, const uint32_t *v)
{
    struct bm b; struct clip c;
    if (!bm_load(h, v[0], &b)) return 0;
    uint16_t style = (uint16_t)v[1], n = (uint16_t)v[2];
    const uint8_t *drawmode = v[6] ? w16_host_pointer(h, v[6], 32, 0) : 0;
    clip_of(&b, h, v[7], &c);
    if (!n || n > 8000u) return 0;
    const uint8_t *raw = w16_host_pointer(h, v[3], (uint32_t)n * 4u, 0);
    if (!raw) return 0;
    static int16_t pts[16000];
    for (unsigned k = 0; k < 2u * n; k++) pts[k] = (int16_t)g16(raw + 2 * k);
    struct pen pen; int has_pen = pen_of(h, v[4], drawmode, &pen);
    struct paint fill; int has_fill = brush_paint(h, v[5], drawmode, &fill);
    unsigned step = 0;
    switch (style) {
    case 18:                                                        /* OS_POLYLINE */
        if (has_pen) for (unsigned k = 0; k + 1 < n; k++) line(&b, &c, pts[2 * k], pts[2 * k + 1], pts[2 * k + 2], pts[2 * k + 3], &pen, &step);
        return 1;
    case 4: {                                                       /* OS_SCANLINES: y, then (x start, x end) pairs */
        struct paint s;
        if (has_fill) s = fill;
        else if (has_pen) { w16_zero(&s, sizeof(s)); s.rop = pen.rop; s.bit = pen.bit; }
        else return 1;
        for (unsigned k = 1; k < n; k++) span(&b, &c, pts[1], pts[2 * k], pts[2 * k + 1], &s);
        return 1;
    }
    case 6: case 7: {                                               /* OS_RECTANGLE, OS_ELLIPSE: [l, r) x [t, b) */
        if (n != 2) return 0;
        int l = pts[0], t = pts[1], r = pts[2], bo = pts[3];
        if (l > r) { int s = l; l = r; r = s; }
        if (t > bo) { int s = t; t = bo; bo = s; }
        if (style == 6) {
            if (has_fill) for (int y = t; y < bo; y++) span(&b, &c, y, l, r, &fill);
            if (has_pen && r > l && bo > t) {
                line(&b, &c, l, t, r - 1, t, &pen, &step); line(&b, &c, r - 1, t, r - 1, bo - 1, &pen, &step);
                line(&b, &c, r - 1, bo - 1, l, bo - 1, &pen, &step); line(&b, &c, l, bo - 1, l, t, &pen, &step);
                if (r - l == 1 || bo - t == 1) dot(&b, &c, r - 1, bo - 1, &pen);
            }
            return 1;
        }
        int px0 = 0, px1 = 0, have = 0;
        for (int y = t; y < bo; y++) {
            int x0, x1; if (!ellipse_row(l, t, r, bo, y, &x0, &x1)) continue;
            if (has_fill) span(&b, &c, y, x0, x1, &fill);
            if (has_pen) {
                if (!have || y == t || y == bo - 1) { struct paint s = {pen.rop, 0, pen.bit, {0}, 0, 0}; span(&b, &c, y, x0, x1, &s); }
                if (have) {
                    unsigned st = 0;
                    if (x0 < px0) line(&b, &c, x0, y, px0, y, &pen, &st); else if (px0 < x0) line(&b, &c, px0, y - 1, x0, y - 1, &pen, &st);
                    if (x1 > px1) line(&b, &c, px1, y, x1, y, &pen, &st); else if (px1 > x1) line(&b, &c, x1, y - 1, px1 - 1, y - 1, &pen, &st);
                }
                dot(&b, &c, x0, y, &pen); dot(&b, &c, x1 - 1, y, &pen);
            }
            px0 = x0; px1 = x1; have = 1;
        }
        return 1;
    }
    case 20: case 22:                                               /* OS_WINDPOLYGON, OS_ALTPOLYGON */
        if (has_fill) polygon(&b, &c, pts, n, style == 20, &fill);
        if (has_pen) for (unsigned k = 0; k < n; k++) line(&b, &c, pts[2 * k], pts[2 * k + 1], pts[2 * ((k + 1) % n)], pts[2 * ((k + 1) % n) + 1], &pen, &step);
        return 1;
    default:
        return 0xffffu;
    }
}

/* ------------------------------------------------------------------ BitBlt with a ROP3 (dmBitBlt) */
/* BitBlt(lpDestDev, DestX, DestY, lpSrcDev, SrcX, SrcY, XExt, YExt, Rop3, lpPBrush, lpDrawMode): the raster operation's
 * index is the high word's low byte; result bit (4*P + 2*S + D) of it (the ternary raster operations of the Windows SDK).
 * The source, when the operation uses one, is a monochrome BITMAP too; it is read before the destination is written
 * (rows copied first), so overlapping blocks of one bitmap are right. */
static uint8_t blt_row[4096];
static uint32_t bitblt(struct w16_host *h, const uint32_t *v)
{
    struct bm d, s; unsigned rop = (v[8] >> 16) & 0xffu;
    if (!bm_load(h, v[0], &d)) return 0;
    int uses_source = ((rop >> 2) & 0x33u) != (rop & 0x33u), uses_pattern = ((rop >> 4) & 0x0fu) != (rop & 0x0fu);
    if (uses_source && !bm_load(h, v[3], &s)) return 0;
    const uint8_t *drawmode = v[10] ? w16_host_pointer(h, v[10], 32, 0) : 0;
    struct paint pat; w16_zero(&pat, sizeof(pat));
    if (uses_pattern && !brush_paint(h, v[9], drawmode, &pat)) { pat.kind = 1; for (unsigned k = 0; k < 8; k++) pat.pattern[k] = 0xff; }
    int dx = (int16_t)v[1], dy = (int16_t)v[2], sx = (int16_t)v[4], sy = (int16_t)v[5], w = (int16_t)v[6], hgt = (int16_t)v[7];
    if (w <= 0 || hgt <= 0 || w > 32767) return 1;
    for (int k = 0; k < hgt; k++) {
        int row = (uses_source && v[0] == v[3] && dy > sy) ? hgt - 1 - k : k;   /* overlapping copies downwards: bottom first */
        int y = dy + row; if (y < 0 || y >= d.height) continue;
        int srow = sy + row;
        if (uses_source && w > (int)sizeof(blt_row) * 8) return 0;
        if (uses_source) for (int x = 0; x < w; x++) {
            int bit = srow >= 0 && srow < s.height && sx + x >= 0 && sx + x < s.width ? bm_get(&s, sx + x, srow) : 1;
            if (bit) blt_row[x >> 3] |= (uint8_t)(0x80u >> (x & 7)); else blt_row[x >> 3] &= (uint8_t)~(0x80u >> (x & 7));
        }
        uint8_t *r = bm_row(&d, (unsigned)y, 1); if (!r) return 0;
        for (int x = 0; x < w; x++) {
            int X = dx + x; if (X < 0 || X >= d.width) continue;
            int S = uses_source ? blt_row[x >> 3] >> (7 - (x & 7)) & 1 : 0;
            int P = 0;
            if (uses_pattern) {
                int m = pat.pattern[y & 7] >> (7 - (X & 7)) & 1;
                P = pat.kind == 1 ? m : m ? pat.bit : pat.opaque ? pat.bk : 1;
            }
            int D = r[X >> 3] >> (7 - (X & 7)) & 1, out = (int)(rop >> (P * 4 + S * 2 + D)) & 1;
            if (out) r[X >> 3] |= (uint8_t)(0x80u >> (X & 7)); else r[X >> 3] &= (uint8_t)~(0x80u >> (X & 7));
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ text with GDI's raster fonts */
/* FONTINFO (DDK): dfType 0, dfPoints 2, dfVertRes 4, dfHorizRes 6, dfAscent 8, dfInternalLeading 10, dfExternalLeading 12,
 * dfItalic 14, dfUnderline 15, dfStrikeOut 16, dfWeight 17, dfCharSet 19, dfPixWidth 20, dfPixHeight 22, dfPitchAndFamily
 * 24, dfAvgWidth 25, dfMaxWidth 27, dfFirstChar 29, dfLastChar 30, dfDefaultChar 31, dfBreakChar 32, dfWidthBytes 33,
 * dfDevice 35, dfFace 39, dfBitsPointer 43, dfBitsOffset 47, dfReserved 51; Windows 3.x adds dfFlags 52, dfAspace 56,
 * dfBspace 58, dfCspace 60, dfColorPointer 62, dfReserved1 66 (82 bytes). The character table follows: Windows 2.x
 * entries {width, offset} of two words, Windows 3.x (DFF_FIXED/DFF_PROPORTIONAL) {width word, offset dword};
 * dfLastChar - dfFirstChar + 2 entries; offsets from the start of the FONTINFO segment. A glyph is stored in 8-pixel
 * columns, each column its dfPixHeight rows top to bottom, bit 7 the leftmost pixel, 1 the character's ink. */
struct font { uint32_t far; const uint8_t *head; int big, engine; uint16_t height, ascent; uint8_t first, last, fallback; uint32_t bytes; };
static int font_of(struct w16_host *h, uint32_t far, struct font *f)
{
    int big = -1;
    for (unsigned k = 0; k < W16_PRINT_FONTS; k++)
        if (h->print_fonts[k].used && h->print_fonts[k].selector == (uint16_t)(far >> 16)) big = h->print_fonts[k].big;
    if (big < 0) return 0;                                        /* only fonts GDI realized: a device font is the driver's */
    f->far = far; f->big = big; f->head = w16_host_pointer(h, far, big ? 82 : 52, 0);
    /* a raster font GDI realized, or (c32) an engine font a driver realized: dfType 3, its widths and glyphs GDI's own */
    /* c34: dfType 23h, the glyph form, is an engine font too; its 1Dh-20h hold the glyph count and break glyph, and its
     * characters are GDI.EXE's range 1Fh-FFh with the default character 1Fh (ttengine.c engine_font) */
    f->engine = f->head && (g16(f->head) & 0xdfu) == 3u && w16_tt_is_engine(h, (uint16_t)(far >> 16));
    if (!f->head || ((g16(f->head) & 0xffu) && !f->engine)) return 0;
    f->height = g16(f->head + 22); f->ascent = g16(f->head + 8); f->first = f->head[29]; f->last = f->head[30];
    f->fallback = f->head[31];
    if (f->engine) { f->first = 0x1f; f->last = 0xff; f->fallback = 0; }
    if (!f->height || f->last < f->first) return 0;
    return 1;
}
/* The width and the 16:16 address of a character's glyph (offsets past 64 KiB step through the huge block's tiles). */
static int glyph(struct w16_host *h, const struct font *f, unsigned c, uint16_t *width, uint32_t *bits)
{
    if (c < f->first || c > f->last) c = (unsigned)f->first + f->fallback;
    if (c < f->first || c > f->last) return 0;
    if (f->engine) { *bits = 0; return w16_tt_width(h, (uint16_t)(f->far >> 16), c, width); }   /* c32 */
    unsigned entry = f->big ? 6u : 4u, base = f->big ? 82u : 52u;
    const uint8_t *e = w16_host_pointer(h, f->far + base + (c - f->first) * entry, entry, 0);
    if (!e) return 0;
    *width = g16(e);
    uint32_t offset = f->big ? g32(e + 2) : g16(e + 2), at = (f->far & 0xffffu) + offset;
    *bits = ((((f->far >> 16) + (at >> 16) * 8u) & 0xffffu) << 16) | (at & 0xffffu);   /* __AHINCR 8: a glyph never spans tiles */
    return 1;
}
/* ExtTextOut on a bitmap (dmStrBlt, dmExtTextOut): (x, y) is the character cell's top left; a negative count measures;
 * DRAWMODE gives the background mode/colour, text colour and CharExtra; lpCharWidths the advances; ETO_OPAQUE 2 fills
 * lpOpaqueRect with the background colour, ETO_CLIPPED 4 clips to it. The extent comes back as height:width;
 * 0x80000000 is an error. */
/* fx-pointprint c34: ETO_GLYPH_INDEX (10h) with an engine font: the string is glyph WORDs, as GDI gives a driver whose font is
 * in the glyph form (ttengine.c w16_tt_text_glyphs) and the driver passes on; other fonts have no glyph indices. */
#define ETO_GLYPHS 0x10u
static int code_glyph(struct w16_host *h, const struct font *f, int glyphs, unsigned code, uint16_t *width, uint32_t *bits)
{
    if (!glyphs) return glyph(h, f, code, width, bits);
    *bits = 0; return w16_tt_glyph_width(h, (uint16_t)(f->far >> 16), code, width);
}
static uint32_t text(struct w16_host *h, const uint32_t *v, int extended)
{
    struct font f; struct bm b; struct clip c;
    int16_t count = (int16_t)v[5];
    if (!font_of(h, v[6], &f)) return 0x80000000u;
    const uint8_t *drawmode = v[7] ? w16_host_pointer(h, v[7], 32, 0) : 0;
    unsigned n = (unsigned)(count < 0 ? -count : count);
    int glyphs = extended && f.engine && ((uint16_t)v[11] & ETO_GLYPHS);                       /* c34 */
    const uint8_t *string = n ? w16_host_pointer(h, v[4], glyphs ? 2u * n : n, 0) : 0;
    if (n && !string) return 0x80000000u;
    const uint8_t *widths = extended && v[9] ? w16_host_pointer(h, v[9], n * 2u ? n * 2u : 1u, 0) : 0;
    int extra = drawmode ? (int16_t)g16(drawmode + 22) : 0;
    uint32_t total = 0;
    for (unsigned k = 0; k < n; k++) {
        uint16_t w; uint32_t bits;
        if (!code_glyph(h, &f, glyphs, glyphs ? g16(string + 2 * k) : string[k], &w, &bits)) return 0x80000000u;
        total += widths ? (uint32_t)(int16_t)g16(widths + 2 * k) : (uint32_t)(w + extra);
    }
    if (count <= 0 && !(extended && count == 0)) return (uint32_t)f.height << 16 | (total & 0xffffu);
    if (!bm_load(h, v[0], &b)) return 0x80000000u;
    clip_of(&b, h, v[3], &c);
    unsigned options = extended ? (uint16_t)v[11] : 0;
    const uint8_t *opaque = extended && v[10] ? w16_host_pointer(h, v[10], 8, 0) : 0;
    int bk = drawmode ? bit_of(g32(drawmode + 4)) : 1, ink = drawmode ? bit_of(g32(drawmode + 8)) : 0;
    struct paint back = {13, 0, bk, {0}, 0, 0}, fore = {13, 0, ink, {0}, 0, 0};
    if (opaque && (options & 4)) {
        struct clip o = {(int16_t)g16(opaque), (int16_t)g16(opaque + 2), (int16_t)g16(opaque + 4), (int16_t)g16(opaque + 6)};
        if (o.l > c.l) c.l = o.l;
        if (o.t > c.t) c.t = o.t;
        if (o.r < c.r) c.r = o.r;
        if (o.b < c.b) c.b = o.b;
    }
    if (opaque && (options & 2)) {
        int l = (int16_t)g16(opaque), t = (int16_t)g16(opaque + 2), r = (int16_t)g16(opaque + 4), bo = (int16_t)g16(opaque + 6);
        for (int y = t; y < bo; y++) span(&b, &c, y, l, r, &back);
    }
    if (count <= 0) return 1;
    int x = (int16_t)v[1], y = (int16_t)v[2], x_start = x;
    /* fx-pointprint c30: GDI's italic simulation for a raster font without an italic face (TEXTXFORM txfItalic set, FONTINFO
     * dfItalic clear; prndrv.c gdi_xform): "the system draws two rows of pixels at the bottom of the character cell, moves the
     * starting point one pixel to the right, draws the next two rows, and so on" (Microsoft, "Drawing Text from Different
     * Fonts on the Same Line"); the advances do not change, the ink passes them by the overhang (TEXTMETRIC tmOverhang). */
    const uint8_t *xf = v[8] ? w16_host_pointer(h, v[8], 19, 0) : 0;
    int italic = xf && (xf[10] & 1) && !f.head[14];
    for (unsigned k = 0; k < n; k++) {
        uint16_t w; uint32_t bits; unsigned code = glyphs ? g16(string + 2 * k) : string[k];
        if (!code_glyph(h, &f, glyphs, code, &w, &bits)) return 0x80000000u;
        int advance = widths ? (int16_t)g16(widths + 2 * k) : w + extra;
        if (drawmode && g16(drawmode + 2) == 2) for (unsigned r = 0; r < f.height; r++) span(&b, &c, y + (int)r, x, x + advance, &back);
        unsigned columns = (w + 7u) / 8u;
        /* fx-pointprint c32: an engine font keeps no glyphs in its FONTINFO: the engine rasterizes them. */
        const uint8_t *cells = 0;
        unsigned ch = code < f.first || code > f.last ? (unsigned)f.first + f.fallback : code;   /* as glyph() */
        if (columns && (glyphs ? w16_tt_glyph_columns(h, (uint16_t)(f.far >> 16), code, w, f.height, f.ascent, &cells)
                               : w16_tt_columns(h, (uint16_t)(f.far >> 16), ch, w, f.height, f.ascent, &cells)) && !cells) return 0x80000000u;
        for (unsigned col = 0; col < columns; col++) {
            const uint8_t *g = cells ? cells + col * f.height : w16_host_pointer(h, bits + col * f.height, f.height, 0);
            if (!g) return 0x80000000u;
            for (unsigned r = 0; r < f.height; r++) for (unsigned px = 0; px < 8 && col * 8 + px < w; px++)
                if (g[r] >> (7 - px) & 1) {
                    int X = x + (int)(col * 8 + px) + (italic ? (int)((f.height - 1u - r) / 2u) : 0);
                    span(&b, &c, y + (int)r, X, X + 1, &fore);
                }
        }
        x += advance;
    }
    /* dfUnderline / dfStrikeOut of the realized font: GDI's raster fonts draw them as rules one sixteenth of the cell thick,
     * below the baseline and at a third of the ascent above it. */
    int thick = f.height >= 16 ? f.height / 16 : 1;
    if (f.head[15]) for (int k = 0; k < thick; k++) span(&b, &c, y + f.ascent + thick + k, x_start, x, &fore);
    if (f.head[16]) for (int k = 0; k < thick; k++) span(&b, &c, y + f.ascent - f.ascent / 3 + k, x_start, x, &fore);
    return (uint32_t)f.height << 16 | (total & 0xffffu);
}
/* GetCharWidth(lpDestDev, lpBuffer, wFirstChar, wLastChar, lpFontInfo, lpDrawMode, lpTextXForm): the advances. */
static uint32_t char_widths(struct w16_host *h, const uint32_t *v)
{
    struct font f; uint16_t first = (uint16_t)v[2], last = (uint16_t)v[3];
    if (!font_of(h, v[4], &f) || last < first || last > 255) return 0;
    uint8_t *out = w16_host_pointer(h, v[1], (uint32_t)(last - first + 1u) * 2u, 1);
    if (!out) return 0;
    for (unsigned c = first; c <= last; c++) { uint16_t w; uint32_t bits; if (!glyph(h, &f, c, &w, &bits)) return 0; p16(out + 2 * (c - first), w); }
    return 1;
}

/* ------------------------------------------------------------------ enumeration */
/* EnumObj(lpDestDev, wStyle, lpCallbackFunc, lpClientData): every pen (OBJ_PEN 1) or brush (OBJ_BRUSH 2) the device has,
 * as LOGPEN16/LOGBRUSH16 passed to the callback (FAR PASCAL int (LPSTR lpLogObj, LPSTR lpData)) until it answers 0;
 * the answer is the callback's last. A monochrome bitmap has black and white solid pens of every style, solid black and
 * white brushes, the six hatches and the hollow brush. */
static uint32_t enum_objects(struct w16_host *h, unsigned task, const uint32_t *v)
{
    uint16_t style = (uint16_t)v[1];
    if ((style != 1 && style != 2) || !v[2]) return 0;
    uint16_t handle; uint32_t e = w16_global_alloc(&h->globals, 0, 16, h->tasks[task].handle, &handle);
    if (e) return 0;
    uint32_t far = (uint32_t)W16_GLOBAL_SELECTOR_OF(handle) << 16, answer = 1;
    unsigned count = style == 1 ? 12 : 9;
    for (unsigned k = 0; k < count && answer; k++) {
        uint8_t *o = w16_global_pointer(&h->globals, handle, 0); if (!o) break;
        w16_zero(o, 16);
        if (style == 1) { p16(o, k % 6 == 5 ? 5 : k % 6); p16(o + 2, 1); p32(o + 6, k < 6 ? 0 : WHITE); }
        else if (k < 2) { p16(o, 0); p32(o + 2, k ? WHITE : 0); }
        else if (k < 8) { p16(o, 2); p16(o + 6, k - 2); }
        else p16(o, 1);
        uint8_t block[8]; p32(block, v[3]); p32(block + 4, far);   /* the last argument first: lpData, then lpLogObj */
        uint32_t dx_ax = 0;
        if (w16_host_far_call(h, task, v[2], block, sizeof(block), &dx_ax)) { answer = 0; break; }
        answer = dx_ax & 0xffffu;
    }
    if (!h->dying) (void)w16_global_free(&h->globals, handle);
    return answer;
}

/* ------------------------------------------------------------------ fx-pointprint c31: GDI.281/282 */
/* A guest string of at most cap - 1 characters; the integer form (a selector of 0) gives *id and an empty string. */
static int guest_text(struct w16_host *h, uint32_t far, char *out, unsigned cap, uint16_t *id)
{
    *id = 0; out[0] = 0;
    if (!far) return 0;
    if (!(far >> 16)) { *id = (uint16_t)far; return 1; }
    for (unsigned k = 0; k < cap; k++) {
        const uint8_t *c = w16_host_pointer(h, far + k, 1, 0);
        if (!c || (far & 0xffffu) + k > 0xffffu) return 0;
        out[k] = (char)*c;
        if (!*c) return 1;
    }
    return 0;                                                       /* too long */
}
/* DrvSetPrinterData(lpPrinter, lpProfile, dwType, lpData, dwSize), DrvGetPrinterData(lpPrinter, lpProfile, lpType, lpData,
 * cbData, lpNeeded): the store is the embedder's (prndata.c). Guest buffers are checked through their selectors. */
static uint32_t printer_data(struct w16_host *h, unsigned ordinal, const uint8_t *raw, unsigned bytes, uint32_t *value)
{
    static const uint8_t w_set[] = {4, 4, 4, 4, 4}, w_get[] = {4, 4, 4, 4, 4, 4};
    uint32_t v[6] = {0};
    if (bytes != (ordinal == 281 ? 20u : 24u)) return 87;
    unpack(raw, bytes, ordinal == 281 ? w_set : w_get, ordinal == 281 ? 5 : 6, v);
    char printer[128], profile[W16_PD_NAME]; uint16_t printer_id, id;
    if (!v[0] || !v[1] || !guest_text(h, v[0], printer, sizeof(printer), &printer_id) || printer_id ||
        !guest_text(h, v[1], profile, sizeof(profile), &id)) { *value = 87; return 0; }
    if (!h->printer_data) { *value = 1801; return 0; }               /* ERROR_INVALID_PRINTER_NAME: no printer is served */
    if (ordinal == 281) {
        const uint8_t *data = 0;
        if (v[3]) { if (v[4] > W16_PD_DATA_MAX + W16_PD_DEVMODE_MAX || !(data = w16_host_pointer(h, v[3], v[4] ? v[4] : 1, 0))) { *value = 87; return 0; } }
        *value = w16_pd_set(h->printer_data, printer, id, id ? 0 : profile, v[2], data, v[4]);
        if (h->printer_data->observe) h->printer_data->observe(h->printer_data->observe_cookie, 1, id, profile, *value);
        return 0;
    }
    uint8_t *type = v[2] ? w16_host_pointer(h, v[2], 4, 1) : 0, *needed = w16_host_pointer(h, v[5], 4, 1), *data = 0;
    if ((v[2] && !type) || !needed || (v[3] && v[4] > 0xffffu)) { *value = 87; return 0; }
    if (v[3] && v[4] && !(data = w16_host_pointer(h, v[3], v[4], 1))) { *value = 87; return 0; }
    uint8_t empty; uint32_t kind = 0, size = 0;
    *value = w16_pd_get(h->printer_data, printer, id, id ? 0 : profile, &kind, v[3] ? (data ? data : &empty) : 0, v[3] ? v[4] : 0, &size);
    p32(needed, size);
    if (type && (!*value || *value == 234u)) p32(type, kind);
    if (h->printer_data->observe) h->printer_data->observe(h->printer_data->observe_cookie, 0, id, profile, *value);
    return 0;
}

/* ------------------------------------------------------------------ the entry */
uint32_t w16_brute(struct w16_host *h, unsigned task, unsigned ordinal, const uint8_t *raw, unsigned bytes, uint32_t *value)
{
    uint32_t v[12] = {0};
    static const uint8_t w_bitblt[] = {4, 2, 2, 4, 2, 2, 2, 2, 4, 4, 4}, w_colorinfo[] = {4, 4, 4}, w_enumdfonts[] = {4, 4, 4, 4},
        w_enumobj[] = {4, 2, 4, 4}, w_output[] = {4, 2, 2, 4, 4, 4, 4, 4}, w_pixel[] = {4, 2, 2, 4, 4}, w_realize[] = {4, 2, 4, 4, 4},
        w_strblt[] = {4, 2, 2, 4, 4, 2, 4, 4, 4}, w_scanlr[] = {4, 2, 2, 4, 2}, w_exttextout[] = {4, 2, 2, 4, 4, 2, 4, 4, 4, 4, 4, 2},
        w_charwidth[] = {4, 4, 2, 2, 4, 4, 4}, w_queryabort[] = {2, 2};
#define ARGS(w) do { unsigned sum = 0; for (unsigned k = 0; k < sizeof(w); k++) sum += w[k]; if (sum != bytes) return 87; unpack(raw, bytes, w, sizeof(w), v); } while (0)
    *value = 0;
    switch (ordinal) {
    case 155: {                                                     /* QueryAbort(hDC, reserved): TRUE goes on */
        ARGS(w_queryabort); *value = 1;
        for (unsigned k = 0; k < W16_PRINT_DCS; k++)
            if (h->print_dcs[k].used && h->print_dcs[k].dc == (uint16_t)v[0] && h->print_dcs[k].cancel && *h->print_dcs[k].cancel) *value = 0;
        return 0;
    }
    case 201: ARGS(w_bitblt); *value = bitblt(h, v); return 0;
    case 202: {                                                     /* ColorInfo(lpDestDev, dwColorin, lpPColor) */
        ARGS(w_colorinfo);
        if ((v[1] >> 24) == 0xffu) { *value = v[1]; return 0; }      /* a colour index passes unchanged */
        if (v[2]) {
            uint8_t *out = w16_host_pointer(h, v[2], 4, 1); if (!out) return 0;
            uint32_t physical = luminance_white(v[1] & 0xffffffu) ? WHITE : 0; p32(out, physical); *value = physical;
        } else *value = bit_of(v[1]) ? WHITE : 0;
        return 0;
    }
    case 206: ARGS(w_enumdfonts); *value = 1; return 0;              /* a bitmap has no device fonts */
    case 207: ARGS(w_enumobj); *value = enum_objects(h, task, v); return 0;
    case 208: ARGS(w_output); *value = output(h, v); return 0;
    case 209: {                                                     /* Pixel(lpDestDev, X, Y, dwPhysColor, lpDrawMode) */
        ARGS(w_pixel); struct bm b; int x = (int16_t)v[1], y = (int16_t)v[2];
        if (!bm_load(h, v[0], &b) || x < 0 || y < 0 || x >= b.width || y >= b.height) { *value = 0x80000000u; return 0; }
        if (!v[4]) { *value = bm_get(&b, x, y) ? WHITE : 0; return 0; }
        const uint8_t *drawmode = w16_host_pointer(h, v[4], 2, 0); struct clip c = {0, 0, b.width, b.height};
        struct paint s = {drawmode ? g16(drawmode) : 13u, 0, bit_of(v[3]), {0}, 0, 0}; span(&b, &c, y, x, x + 1, &s);
        *value = 1; return 0;
    }
    case 210: ARGS(w_realize); *value = realize(h, (int16_t)v[1], v[2], v[3]); return 0;
    case 211: ARGS(w_strblt); *value = text(h, v, 0); return 0;
    case 212: {                                                     /* ScanLR(lpDestDev, X, Y, dwPhysColor, Style) */
        ARGS(w_scanlr); struct bm b; int x = (int16_t)v[1], y = (int16_t)v[2];
        if (!bm_load(h, v[0], &b) || x < 0 || y < 0 || x >= b.width || y >= b.height) { *value = 0x8000u; return 0; }
        int want = bit_of(v[3]), match = (v[4] & 1u) != 0, step = (v[4] & 2u) ? -1 : 1;
        *value = 0xffffu;
        for (; x >= 0 && x < b.width; x += step) if ((bm_get(&b, x, y) == want) == match) { *value = (uint32_t)x; break; }
        return 0;
    }
    case 214: ARGS(w_exttextout); *value = text(h, v, 1); return 0;
    case 215: ARGS(w_charwidth); *value = char_widths(h, v); return 0;
    case 299: case 300: case 301: case 302: case 303: case 304: case 305: case 311: case 315: case 316: case 317:   /* c30, c31; c34: 299 */
        return w16_tt_engine(h, task, ordinal, raw, bytes, value);
    case 281: case 282: return printer_data(h, ordinal, raw, bytes, value);                                                   /* c31 */
    default: return 127;
    }
#undef ARGS
}

/* ------------------------------------------------------------------ GDI's raster fonts */
/* A GDI raster font for a printer driver that does not realize the logical font (its RealizeObject answers 0 for
 * OBJ_FONT; GDI then provides the font, which the driver must draw: DDK, "FONTINFO", "RealizeObject"). The faces are the
 * CiukiOS bitmap fonts (.CFN, assets/fonts/README.md: a 64-byte header, then per style 95 advances and 95 glyphs of 16
 * rows of 16 bits, bit 15 leftmost, characters 32-126, ascent 12, 13-pixel em), scaled by an integer factor as GDI scales
 * a raster font. The FONTINFO is laid out at the start of its block for a driver with RC_BIGFONT in the Windows 3.x
 * format (82-byte header, 6-byte entries, DFF_FIXED or DFF_PROPORTIONAL), otherwise in the Windows 2.x format (52-byte
 * header, 4-byte entries) and then within 64 KiB (the scale is reduced until it fits). far is the block's 16:16 address
 * (dfFace and dfBitsPointer point into it). With out NULL only the size is computed. */
uint32_t w16_gdi_font_build(const uint8_t *cfn, uint32_t cfn_bytes, int bold, unsigned scale, int big, uint16_t vres,
                            uint16_t hres, uint8_t family, uint8_t *out, uint32_t capacity, uint32_t far, uint32_t *bytes)
{
    if (!cfn || cfn_bytes < 64 + 3135 || g32(cfn) != 0x4b554943u || g32(cfn + 4) != 0x31544e46u || !scale || scale > 64 || !bytes) return 87;
    const uint8_t *style = cfn + 64 + (bold && (cfn[44] & 1) && cfn_bytes >= 64 + 2 * 3135 ? 3135u : 0u);
    const uint8_t *advance = style, *rows = style + 95;
    unsigned head = big ? 82u : 52u, entry = big ? 6u : 4u, table = head + 96u * entry;
    char name[33]; unsigned name_bytes = 0;
    while (name_bytes < 32 && cfn[8 + name_bytes] >= 32 && cfn[8 + name_bytes] < 127) { name[name_bytes] = (char)cfn[8 + name_bytes]; name_bytes++; }
    name[name_bytes++] = 0;
    uint32_t height = 16u * scale, widest = 0, sum = 0, fixed = 1;
    uint32_t bits = (table + name_bytes + 1u) & ~1u, at = bits;
    /* Layout: glyphs one after another; in a huge (Windows 3.x) font a glyph that would cross a 64 KiB tile starts at the
     * next tile, so every glyph is addressed through one selector. */
    for (unsigned k = 0; k < 95; k++) {
        uint32_t w = advance[k] * scale, size = (w + 7u) / 8u * height;
        if (big && size && (at & 0xffffu) + size > 0x10000u) at = (at + 0xffffu) & ~0xffffu;
        at += size; sum += w;
        if (w > widest) widest = w;
        if (advance[k] != advance[0]) fixed = 0;
    }
    uint32_t total = at + 2u;
    *bytes = total;
    if (!out) return 0;
    if (total > capacity || (!big && total > 0xfff0u)) return 8;
    w16_zero(out, total);
    uint32_t points = (13u * scale * 72u + vres / 2u) / (vres ? vres : 72u);
    p16(out + 2, points); p16(out + 4, vres); p16(out + 6, hres); p16(out + 8, 12u * scale); p16(out + 10, 3u * scale);
    p16(out + 17, bold ? 700 : 400); out[19] = 0;                    /* ANSI_CHARSET */
    p16(out + 20, fixed ? advance[0] * scale : 0); p16(out + 22, height);
    out[24] = (uint8_t)((family & 0xf0u) | (fixed ? 0u : 1u));        /* bit 0 set: variable pitch */
    p16(out + 25, sum / 95u); p16(out + 27, widest); out[29] = 32; out[30] = 126; out[31] = '?' - 32; out[32] = 0;
    p16(out + 33, (sum + 15u) / 16u * 2u);
    p32(out + 39, far + table); p32(out + 43, far); p32(out + 47, bits);
    if (big) p32(out + 52, fixed ? 1u : 2u);                        /* DFF_FIXED, DFF_PROPORTIONAL */
    w16_copy(out + table, name, name_bytes);
    at = bits;
    for (unsigned k = 0; k <= 95; k++) {
        uint8_t *e = out + head + k * entry;
        uint32_t w = k < 95 ? advance[k] * scale : 0, columns = (w + 7u) / 8u, size = columns * height;
        if (big && size && (at & 0xffffu) + size > 0x10000u) at = (at + 0xffffu) & ~0xffffu;
        p16(e, w);
        if (big) p32(e + 2, at); else p16(e + 2, at);
        if (k == 95) break;
        for (unsigned col = 0; col < columns; col++) for (unsigned r = 0; r < height; r++) {
            uint16_t source = g16(rows + k * 32u + (r / scale) * 2u); uint8_t byte = 0;
            for (unsigned px = 0; px < 8; px++) {
                unsigned x = col * 8u + px;
                if (x < w && (source >> (15u - x / scale) & 1u)) byte |= (uint8_t)(0x80u >> px);
            }
            out[at + col * height + r] = byte;
        }
        at += size;
    }
    return 0;
}
