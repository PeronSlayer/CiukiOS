/* fx-pointprint c32: DIBENG, the device-independent-bitmap engine of Windows 95/98, written for CiukiOS and shipped as a
 * builtin module of the Win16 host (owner decision 2026-11-29, round c32 decision 1: "a CiukiOS-written DIB engine ...
 * shipped as part of the OS so every Unidrv driver works, and loading the user's own copy when they install it from their own
 * Windows media. Never redistribute Microsoft's."). Windows 98's universal printer driver UNIDRV.DLL (and through it every
 * Unidrv minidriver: 90 of the 190 printer drivers on the Windows 98 SE media) loads DIBENG.DLL with LoadLibrary at Enable
 * and draws its bands through the DIB_* entries it gets with GetProcAddress by ordinal (KERNEL.95/50 in UNIDRV.DLL's
 * imports; the ordinals it asks are 1, 2, 4, 5, 8, 9, 11, 14, 15, 21, 27, 28, 29, 30, 300, 400, 401, 402, recorded by the
 * host's GetProcAddress log in the c31 qualification run). DIBENG.DLL is an operating-system file of Windows 9x (SUBASE.INF
 * "dibeng.drv=dibeng.dll", MSBASE.INF Known16DLLs), never part of a printer driver's file set.
 *
 * Interface source: Microsoft Windows 95 DDK, Display Drivers, "DIB Engine" reference (mirror
 * https://techshelps.github.io/MSDN/WIN95DDK/HTML/): CreateDIBPDevice S2850 (ordinal 300; "Returns the size in bytes of
 * the bits buffer"), DIB_Enable S2851 (5; wAction 0x0001/0x8001 fill GDIINFO), DIB_EnumObjExt S2854 (402), DIB_RealizeObject
 * S2856 (10) and DIB_RealizeObjectExt S2857 (400; NULL lpOutObj asks the size; 8001h solid brush on a monochrome PDEVICE,
 * 8002h on a colour one, 8000h otherwise, 0 failure; negative wStyle deletes), DIB_Output S2859 (8; OS_BEGINNSCAN,
 * OS_ENDNSCAN, OS_POLYLINE, OS_SCANLINES; -1 for a style it does not draw), DIB_BitBlt S285B (1), DIB_BitmapBits S285C
 * (30), DIB_DibBlt/DibBltExt S285D/S285E (19/401), DIB_DibToDevice S285F (21), DIB_Pixel S2860 (9), DIB_ScanLR S2861 (12),
 * DIB_SelectBitmap S2862 (29), DIB_StretchBlt S2863 (27), DIB_StretchDIBits S2864 (28), DIB_ExtTextOut S2866 (14),
 * DIB_GetCharWidth S2868 (15), DIB_StrBlt S286B (11), DIB_ColorInfo S286D (2), DIB_CreateDIBitmap S2881 (20, stub 0),
 * DIB_DeviceBitmap S2882 (16, stub 0), DIB_DeviceMode S2883 (13, stub 1), DIB_Disable S2884 (4, stub 1), DIB_EnumDFonts
 * S2885 (6, stub 1: "the DIB Engine has no fonts"), DIB_SetAttribute S2886 (18, stub 0); the structures DIBENGINE S2888
 * (deType TYPE_DIBENG 0x5250 or 0 for a monochrome PBITMAP; deFlags MINIDRIVER 0x0001 ... FIVE6FIVE 0x0040; deVersion
 * 0x0400), DIB_Brush S288A (dpxBrushFlags, Bpp, Style, FgColor, Hatch, BgColor, Mono[BRUSHSIZE*4], Mask[BRUSHSIZE*4],
 * Bits[BRUSHSIZE*bpp]) and DIB_Pen S288B ({dpPenStyle, dpPenFlags, dpPenBpp, dpPenMono, dpPenColor}); "Initialization"
 * S2801 and "Bitmap Support" S2803. Microsoft KB Q141207: "the DIB_Enable function in DIBENGINE.DLL sets the dpTechnology
 * bit in the GDIINFO structure to DT_DISPLAY" when a printer driver calls it. Windows 3.1 DDK, Device Driver Adaptation
 * Guide (https://dos-help.soulsphere.org/ddag31qh.hlp/): BitmapBits (DBB_SET 1, DBB_GET 2, DBB_COPY 4), SetDIBitsToDevice,
 * StretchDIBits, GDIINFO, DRAWMODE, PBITMAP, FONTINFO, RealizeObject, ExtTextOut.
 * Argument widths: each export's RETF n in Windows 98 SE's own DIBENG.DLL (owner's media, read-only; e.g. DIB_Enable RETF
 * 12h, ColorInfo RETF 0Ch, Output RETF 1Ch, CreateDIBPDevice RETF 0Eh) and the DDK prototypes agree. Where the DDK pages
 * leave a behaviour open, what Windows 98 SE's DIBENG.DLL does was observed (its CreateDIBPDevice fills the DIBENGINE as
 * below; DIB_SelectBitmap answers 1 and changes nothing; DIB_Output answers -1 for every style but OS_POLYLINE,
 * OS_SCANLINES and the OS_BEGINNSCAN/OS_ENDNSCAN brackets; a monochrome bitmap's colour threshold); nothing of it is
 * copied: this file is CiukiOS's own code.
 *
 * Surfaces: a DIBENGINE (1, 4, 8, 16 (5-5-5 or FIVE6FIVE 5-6-5), 24 or 32 bits per pixel, deBits a 16:32 pointer, deDeltaScan
 * negative for a bottom-up DIB whose deBits points at its top row) or a monochrome PBITMAP (bmType 0, one plane, one bit;
 * huge bitmaps through bmSegmentIndex/bmScanSegment). A physical colour is the surface's pixel value: a colour-table index
 * at 1-8 bits per pixel, the packed 16-bit value, 0x00RRGGBB at 24/32 bits. Pens are cosmetic (one pixel wide), as the
 * engine's GDIINFO says (no LC_WIDE: GDI draws wide lines). Freestanding: no libc.
 * SPDX-License-Identifier: MIT */
#include "prndrv.h"

static uint16_t g16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t g32(const uint8_t *p) { return (uint32_t)g16(p) | (uint32_t)g16(p + 2) << 16; }
static void p16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void p32(uint8_t *p, uint32_t v) { p16(p, v); p16(p + 2, v >> 16); }

#define DE_TYPE 0x5250u                 /* TYPE_DIBENG */
#define DE_BYTES 48u                    /* the DIBENGINE structure (S2888) */
#define DE_FIVE6FIVE 0x0040u
#define DE_PALETTIZED 0x0002u
#define DE_MONO_TABLE 0x0800u           /* set by Windows 98's CreateDIBPDevice for a 1-bpp table {black, white} */
#define PEN_BYTES 12u                   /* DIB_Pen */
#define BRUSH_HEAD 14u                  /* DIB_Brush up to dpxBrushMono */
#define BRUSHSIZE 8u
#define BR_COLORSOLID 0x01u
#define BR_MONOSOLID 0x02u
#define BR_PATTERNMONO 0x04u
#define BR_MONOVALID 0x08u
#define BR_MASKVALID 0x10u
#define WHITE 0x00ffffffu
#define MAX_WIDTH 32767

/* ------------------------------------------------------------------ Pascal arguments */
static void unpack(const uint8_t *raw, unsigned bytes, const uint8_t *widths, unsigned count, uint32_t *v)
{
    unsigned at = bytes;
    for (unsigned k = 0; k < count; k++) { at -= widths[k]; v[k] = widths[k] == 4 ? g32(raw + at) : g16(raw + at); }
}

/* ------------------------------------------------------------------ surfaces */
struct surf {
    struct w16_host *h;
    uint16_t width, height, sel, wbytes, segindex, scanseg, flags;
    uint8_t bpp, bitmap, f565;
    uint32_t off, rowbytes, bm_bits;
    int32_t delta;
    unsigned colors;
    uint32_t rgb[256];                  /* COLORREF (0x00BBGGRR) of each colour-table index */
};
static uint32_t colorref(uint8_t blue, uint8_t green, uint8_t red) { return (uint32_t)red | (uint32_t)green << 8 | (uint32_t)blue << 16; }
static int bpp_ok(unsigned bpp) { return bpp == 1 || bpp == 4 || bpp == 8 || bpp == 16 || bpp == 24 || bpp == 32; }
static int same_bytes(const void *a, const void *b, uint32_t n)
{ const uint8_t *x = a, *y = b; while (n--) if (*x++ != *y++) return 0; return 1; }
static uint32_t mask_of(unsigned bpp) { return bpp >= 24 ? 0x00ffffffu : (1u << bpp) - 1u; }
/* The colour table of a BITMAPINFO at `far` for `bpp` bits (biClrUsed entries, all when 0); 0 when unreadable. */
static int table_load(struct w16_host *h, uint32_t far, unsigned bpp, uint32_t *rgb, unsigned *colors)
{
    const uint8_t *bi = far ? w16_host_pointer(h, far, 40, 0) : 0;
    if (!bi) return 0;
    uint32_t size = g32(bi), used = g32(bi + 32), n = 1u << bpp;
    if (size < 12 || size > 1024) return 0;
    if (used && used < n) n = used;
    const uint8_t *t = w16_host_pointer(h, far + size, n * 4u, 0);
    if (!t || (far & 0xffffu) + size + n * 4u > 0x10000u) return 0;
    for (unsigned k = 0; k < n; k++) rgb[k] = colorref(t[4 * k], t[4 * k + 1], t[4 * k + 2]);
    *colors = n; return 1;
}
/* The surface's format (type, depth, flags, colour table) and geometry; `format_only` accepts a surface without size (the
 * PDEVICE CreateDIBPDevice made for a 0 x 0 DIB, which UNIDRV passes as lpDisplayDev and to ColorInfo before its bands
 * exist). */
static int surf_read(struct w16_host *h, uint32_t far, struct surf *s, int format_only)
{
    const uint8_t *p = far ? w16_host_pointer(h, far, 32, 0) : 0;
    if (!p) return 0;
    w16_zero(s, sizeof(*s)); s->h = h;
    if (g16(p) == DE_TYPE) {
        if (!(p = w16_host_pointer(h, far, DE_BYTES, 0))) return 0;
        s->width = g16(p + 2); s->height = g16(p + 4); s->bpp = p[9]; s->delta = (int32_t)g32(p + 14);
        s->off = g32(p + 22); s->sel = g16(p + 26); s->flags = g16(p + 28); s->f565 = (s->flags & DE_FIVE6FIVE) != 0;
        if (p[8] != 1 || !bpp_ok(s->bpp)) return 0;
        s->rowbytes = ((uint32_t)s->width * s->bpp + 7u) / 8u;
        if (s->bpp <= 8 && !table_load(h, g32(p + 32), s->bpp, s->rgb, &s->colors)) {
            if (s->bpp != 1) return 0;
            s->rgb[0] = 0; s->rgb[1] = WHITE; s->colors = 2;
        }
        if ((uint32_t)(s->delta < 0 ? -(int64_t)s->delta : s->delta) < s->rowbytes) return 0;
    } else if (!g16(p)) {                                          /* a monochrome PBITMAP (DDK, PBITMAP) */
        if (p[8] != 1 || p[9] != 1) return 0;
        s->bitmap = 1; s->bpp = 1; s->width = g16(p + 2); s->height = g16(p + 4); s->wbytes = g16(p + 6);
        s->bm_bits = g32(p + 10); s->segindex = g16(p + 22); s->scanseg = g16(p + 24);
        s->rowbytes = s->wbytes; s->rgb[0] = 0; s->rgb[1] = WHITE; s->colors = 2;
        if (s->wbytes < (s->width + 7u) / 8u) return 0;
        if (format_only && !s->height) return 1;
        if (s->segindex ? !s->scanseg || (uint32_t)s->scanseg * s->wbytes > 0x10000u - (s->bm_bits & 0xffffu)
                        : (uint32_t)s->wbytes * s->height > 0x10000u - (s->bm_bits & 0xffffu)) return 0;
    } else return 0;
    return format_only || (s->width && s->height && s->width <= MAX_WIDTH && s->height <= MAX_WIDTH);
}
static int surf_load(struct w16_host *h, uint32_t far, struct surf *s) { return surf_read(h, far, s, 0); }
static uint8_t *row_of(const struct surf *s, unsigned y, int write)
{
    if (y >= s->height) return 0;
    if (s->bitmap) {
        uint32_t far = s->bm_bits, row = y;
        if (s->segindex) { uint32_t seg = y / s->scanseg; row = y % s->scanseg; far = (((far >> 16) + seg * s->segindex) & 0xffffu) << 16 | (far & 0xffffu); }
        return w16_host_pointer(s->h, (far & 0xffff0000u) | ((far & 0xffffu) + row * s->wbytes), s->wbytes, write);
    }
    int64_t at = (int64_t)s->off + (int64_t)y * s->delta;
    if (at < 0 || at > 0xffffffffll) return 0;
    return w16_host_pointer32(s->h, s->sel, (uint32_t)at, s->rowbytes, write);
}
static uint32_t px_get(const uint8_t *r, unsigned x, unsigned bpp)
{
    switch (bpp) {
    case 1: return (uint32_t)(r[x >> 3] >> (7 - (x & 7))) & 1u;
    case 4: return (uint32_t)(r[x >> 1] >> ((x & 1) ? 0 : 4)) & 15u;
    case 8: return r[x];
    case 16: return g16(r + 2 * x);
    case 24: return (uint32_t)r[3 * x] | (uint32_t)r[3 * x + 1] << 8 | (uint32_t)r[3 * x + 2] << 16;
    default: return g32(r + 4 * x) & 0x00ffffffu;
    }
}
static void px_put(uint8_t *r, unsigned x, unsigned bpp, uint32_t v)
{
    switch (bpp) {
    case 1: if (v & 1u) r[x >> 3] |= (uint8_t)(0x80u >> (x & 7)); else r[x >> 3] &= (uint8_t)~(0x80u >> (x & 7)); break;
    case 4: r[x >> 1] = (uint8_t)((x & 1) ? (r[x >> 1] & 0xf0u) | (v & 15u) : (r[x >> 1] & 0x0fu) | (v & 15u) << 4); break;
    case 8: r[x] = (uint8_t)v; break;
    case 16: p16(r + 2 * x, v); break;
    case 24: r[3 * x] = (uint8_t)v; r[3 * x + 1] = (uint8_t)(v >> 8); r[3 * x + 2] = (uint8_t)(v >> 16); break;
    default: p32(r + 4 * x, v & 0x00ffffffu); break;
    }
}
/* 16-bit components as Windows 98's engine converts them (compared in tests): 8 -> 5 bits (c - 4) / 8 and 8 -> 6 bits
 * (c - 2) / 4, 0 below; back 0 -> 0, the maximum -> 255, otherwise (v + 1) * 8 or (v + 1) * 4. */
static unsigned reduce(unsigned c, unsigned bits) { unsigned bias = bits == 5 ? 4u : 2u; return c < bias ? 0 : (c - bias) >> (8 - bits); }
static uint8_t expand(unsigned v, unsigned bits) { unsigned top = (1u << bits) - 1u; return (uint8_t)(!v ? 0 : v == top ? 255 : (v + 1u) << (8 - bits)); }
/* Physical colour -> COLORREF. */
static uint32_t rgb_of(const struct surf *s, uint32_t v)
{
    if (s->bpp <= 8) { v &= mask_of(s->bpp); return v < s->colors ? s->rgb[v] : 0; }
    if (s->bpp == 16) {
        unsigned r = s->f565 ? (v >> 11) & 31u : (v >> 10) & 31u, g = s->f565 ? (v >> 5) & 63u : (v >> 5) & 31u, b = v & 31u;
        return colorref(expand(b, 5), expand(g, s->f565 ? 6 : 5), expand(r, 5));
    }
    return colorref((uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16));
}
/* COLORREF -> physical colour: an index form (high byte 0xFF, or 0x01 PALETTEINDEX) is an index into the table; a
 * monochrome bitmap takes white when ((R+B)/2 + G)/2 >= 127 (the rule of Windows 98's DIBENG for bitmaps); a colour
 * table the nearest entry (squared distance, the lowest index on a tie); 16/24/32 bits the packed value. */
static uint32_t phys_of(const struct surf *s, uint32_t c)
{
    unsigned r = c & 255u, g = c >> 8 & 255u, b = c >> 16 & 255u;
    if (s->bpp <= 8 && ((c >> 24) == 0xffu || (c >> 24) == 0x01u)) return c & mask_of(s->bpp);   /* an index: kept, masked */
    if (s->bitmap) return ((r + b) / 2u + g) / 2u >= 127u ? 1u : 0u;
    if (s->bpp <= 8) {
        uint32_t best = 0, distance = 0xffffffffu;
        for (unsigned k = 0; k < s->colors; k++) {
            int dr = (int)(s->rgb[k] & 255u) - (int)r, dg = (int)(s->rgb[k] >> 8 & 255u) - (int)g, db = (int)(s->rgb[k] >> 16 & 255u) - (int)b;
            uint32_t d = (uint32_t)(dr * dr + dg * dg + db * db);
            if (d < distance) { distance = d; best = k; }
        }
        return best;
    }
    if (s->bpp == 16) return s->f565 ? reduce(r, 5) << 11 | reduce(g, 6) << 5 | reduce(b, 5) : reduce(r, 5) << 10 | reduce(g, 5) << 5 | reduce(b, 5);
    return r << 16 | g << 8 | b;
}
/* The colour a monochrome version of an object takes (DIB_Pen dpPenMono, DIB_Brush dpxBrushMono): 1 white, 0 black. */
static uint32_t mono_of(uint32_t c) { unsigned r = c & 255u, g = c >> 8 & 255u, b = c >> 16 & 255u; return ((r + b) / 2u + g) / 2u >= 127u; }

/* ------------------------------------------------------------------ raster operations */
/* ROP2 (DRAWMODE.Rop2, R2_BLACK 1 ... R2_WHITE 16) and the ternary raster operations of the Windows SDK, bitwise over the
 * physical values: result bit for (pen, dest) is bit (2*pen + dest) of Rop2 - 1; for (P, S, D) bit (4P + 2S + D) of the
 * operation's index (the high word's low byte). */
static uint32_t rop2v(unsigned code, uint32_t pen, uint32_t dest, uint32_t m)
{
    if (code < 1 || code > 16) return pen & m;
    unsigned n = code - 1u; uint32_t o = 0;
    if (n & 1u) o |= ~pen & ~dest;
    if (n & 2u) o |= ~pen & dest;
    if (n & 4u) o |= pen & ~dest;
    if (n & 8u) o |= pen & dest;
    return o & m;
}
static uint32_t rop3v(unsigned rop, uint32_t P, uint32_t S, uint32_t D, uint32_t m)
{
    uint32_t o = 0;
    for (unsigned k = 0; k < 8; k++) if (rop >> k & 1u) o |= ((k & 4u) ? P : ~P) & ((k & 2u) ? S : ~S) & ((k & 1u) ? D : ~D);
    return o & m;
}

/* ------------------------------------------------------------------ clipping and paints */
struct clip { int l, t, r, b; };
static void clip_of(const struct surf *s, struct w16_host *h, uint32_t far, struct clip *c)
{
    c->l = 0; c->t = 0; c->r = s->width; c->b = s->height;
    const uint8_t *p = far ? w16_host_pointer(h, far, 8, 0) : 0;
    if (p) {
        int l = (int16_t)g16(p), t = (int16_t)g16(p + 2), r = (int16_t)g16(p + 4), b = (int16_t)g16(p + 6);
        if (l > c->l) c->l = l;
        if (t > c->t) c->t = t;
        if (r < c->r) c->r = r;
        if (b < c->b) c->b = b;
    }
}
/* kind 0 solid (value), 1 an 8x8 pattern of physical values, 2 a hatch: mask bit 1 draws fg, 0 draws bk when opaque. */
struct paint { unsigned rop; int kind, opaque; uint32_t value, fg, bk; uint8_t mask[8]; uint32_t pattern[64]; };
static void span(const struct surf *s, const struct clip *c, int y, int x0, int x1, const struct paint *p)
{
    if (y < c->t || y >= c->b) return;
    if (x0 < c->l) x0 = c->l;
    if (x1 > c->r) x1 = c->r;
    if (x0 >= x1) return;
    uint8_t *r = row_of(s, (unsigned)y, 1); if (!r) return;
    uint32_t m = mask_of(s->bpp);
    for (int x = x0; x < x1; x++) {
        uint32_t pen;
        if (p->kind == 0) pen = p->value;
        else if (p->kind == 1) pen = p->pattern[(y & 7) * 8 + (x & 7)];
        else if (p->mask[y & 7] >> (7 - (x & 7)) & 1u) pen = p->fg;
        else if (p->opaque) pen = p->bk;
        else continue;
        px_put(r, (unsigned)x, s->bpp, p->rop == 13 ? pen & m : rop2v(p->rop, pen, px_get(r, (unsigned)x, s->bpp), m));
    }
}
static unsigned drawmode_rop(const uint8_t *dm) { return dm ? g16(dm) : 13u; }

/* ------------------------------------------------------------------ physical pens and brushes (DIB_Pen, DIB_Brush) */
/* HS_HORIZONTAL 0 ... HS_DIAGCROSS 5, 8x8, 1 = the hatch line (the horizontal and vertical lines on row and column 4, as
 * Windows 98's engine realizes them; compared in tests). */
static const uint8_t hatches[6][8] = {
    {0, 0, 0, 0, 0xff, 0, 0, 0}, {8, 8, 8, 8, 8, 8, 8, 8}, {0x80, 0x40, 0x20, 0x10, 8, 4, 2, 1},
    {1, 2, 4, 8, 0x10, 0x20, 0x40, 0x80}, {8, 8, 8, 8, 0xff, 8, 8, 8}, {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81}};
/* The 1-bit parts of a brush (dpxBrushMono, dpxBrushMask, and dpxBrushBits at 1 bpp) hold each 8-pixel row repeated over
 * its 32-bit line, as Windows 98's engine leaves them (a 32-pixel pattern line). */
static void brush_lines(uint8_t *o, int mono_too)
{
    uint8_t *mono = o + BRUSH_HEAD, *mask = mono + 32, *bits = mask + 32;
    for (unsigned y = 0; y < 8; y++) for (unsigned k = 1; k < 4; k++) {
        if (mono_too) mono[4 * y + k] = mono[4 * y];
        mask[4 * y + k] = mask[4 * y];
        if (o[1] == 1) bits[4 * y + k] = bits[4 * y];
    }
}
static uint32_t brush_bits(unsigned bpp) { return bpp == 1 || bpp == 4 ? 32u : BRUSHSIZE * bpp; }
static uint32_t brush_bytes(unsigned bpp) { return BRUSH_HEAD + 2u * BRUSHSIZE * 4u + brush_bits(bpp); }
/* A colour on a 1-bit surface: black and white are solid; any other colour is dithered with the 8x8 Bayer ordered-dither
 * matrix at intensity I = (R + 2G + B + 2) / 4, 2 * (I / 8) white pixels (those whose matrix value is below it), except the
 * quarter and three-quarter levels (I / 8 = 8 and 24), which take the patterns 88/22 and DD/77: what Windows 98's engine
 * realizes for every grey from 0 to 255 in steps of 8 (compared in tests). Row y of the 8x8 pattern, bit 7 leftmost. */
static const uint8_t bayer[8][8] = {
    {0, 32, 8, 40, 2, 34, 10, 42}, {48, 16, 56, 24, 50, 18, 58, 26}, {12, 44, 4, 36, 14, 46, 6, 38}, {60, 28, 52, 20, 62, 30, 54, 22},
    {3, 35, 11, 43, 1, 33, 9, 41}, {51, 19, 59, 27, 49, 17, 57, 25}, {15, 47, 7, 39, 13, 45, 5, 37}, {63, 31, 55, 23, 61, 29, 53, 21}};
static uint8_t dither_row(uint32_t color, unsigned y)
{
    unsigned r = color & 255u, g = color >> 8 & 255u, b = color >> 16 & 255u, step = ((r + 2u * g + b + 2u) / 4u) / 8u;
    if (step == 8) return (y & 1) ? 0x22 : 0x88;
    if (step == 24) return (y & 1) ? 0x77 : 0xdd;
    uint8_t row = 0;
    for (unsigned x = 0; x < 8; x++) if (bayer[y][x] < 2u * step) row |= (uint8_t)(0x80u >> x);
    return row;
}
/* The record of a realized object. Pens: DIB_Pen with the physical colour (and its monochrome form) repeated over all 32
 * bits of dpPenColor/dpPenMono on a 1-bit surface. Brushes on a 1-bit surface as Windows 98's engine fills them (compared
 * byte by byte in tests): dpxBrushFlags 0x80 (set on every brush it realizes for 1 bit; the DDK names no such bit) with
 * COLORSOLID for black or white, the colour (or the dither) in dpxBrushBits, the logical colour in dpxFgColor and in the
 * first DWORD of dpxBrushMono; a hatch with MASKVALID, the hatch in dpxBrushMask, the physical colour in dpxFgColor, the
 * LBRUSH lbBkColor in dpxBgColor and the logical background and foreground in DWORDs 1 and 2 of dpxBrushMono; a pattern from
 * a monochrome bitmap with PATTERNMONO|MONOVALID, its rows in dpxBrushMono, lbColor (the bitmap's pointer), lbHatch and
 * lbBkColor kept. Brushes on a colour surface follow the DDK's DIB_Brush (no dithering: the nearest colour). */
static uint32_t realize(struct w16_host *h, uint32_t device, int16_t style, uint32_t in, uint32_t out, uint32_t xform)
{
    struct surf s;
    if (style < 0) return 1;                                       /* deletion: the engine keeps nothing beside the record */
    if (!surf_read(h, device, &s, 1)) return 0;
    if (style != 1 && style != 2) return 0;                        /* OBJ_FONT, OBJ_PBITMAP: the engine has neither */
    uint32_t bytes = style == 1 ? PEN_BYTES : brush_bytes(s.bpp);
    if (!out) return bytes;
    const uint8_t *lo = w16_host_pointer(h, in, style == 1 ? 10u : 8u, 0);
    uint8_t *o = w16_host_pointer(h, out, bytes, 1);
    if (!lo || !o) return 0;
    w16_zero(o, bytes);
    int mono_surface = s.bpp == 1;
    if (style == 1) {                                              /* LOGPEN16 {style; POINT width; COLORREF} */
        uint32_t color = g32(lo + 6), v = phys_of(&s, color);
        p16(o, g16(lo)); o[2] = 0; o[3] = s.bpp;
        p32(o + 4, mono_of(color & WHITE) ? 0xffffffffu : 0u); p32(o + 8, mono_surface ? (v ? 0xffffffffu : 0u) : v);
        return 0x8000u;
    }
    uint16_t bs = g16(lo), hatch = g16(lo + 6); uint32_t color = g32(lo + 2), stride = brush_bits(s.bpp) / 8u;
    const uint8_t *lbrush = w16_host_pointer(h, in, 12, 0);        /* the DDK's LBRUSH ends with lbBkColor */
    uint32_t back = lbrush ? g32(lbrush + 8) : WHITE;
    uint8_t *mono = o + BRUSH_HEAD, *mask = mono + 32, *bits = mask + 32;
    o[1] = s.bpp; p16(o + 2, bs);
    if (bs == 1) return 0x8000u;                                   /* BS_HOLLOW */
    if (bs == 0) {
        if (mono_surface) {
            uint32_t c = color & WHITE;
            o[0] = (uint8_t)(0x80u | (c == 0 || c == WHITE ? BR_COLORSOLID : 0u)); p32(o + 4, color); p32(mono, color);
            for (unsigned y = 0; y < 8; y++) bits[4 * y] = c == 0 ? 0u : c == WHITE ? 0xffu : dither_row(c, y);
            brush_lines(o, 0); return 0x8001u;
        }
        uint32_t v = phys_of(&s, color);                           /* a colour surface: the nearest colour */
        o[0] = BR_COLORSOLID | BR_MONOSOLID | BR_MONOVALID; p32(o + 4, color);
        for (unsigned y = 0; y < 8; y++) {
            mono[4 * y] = mono_of(color & WHITE) ? 0xffu : 0u;
            for (unsigned x = 0; x < 8; x++) px_put(bits + y * stride, x, s.bpp, v);
        }
        brush_lines(o, 1); return 0x8002u;
    }
    if (bs == 2 && hatch < 6) {                                    /* BS_HATCHED */
        uint32_t v = phys_of(&s, color);
        if (mono_surface) {
            o[0] = 0x80u | BR_MASKVALID; p32(o + 4, v ? 0xffffffffu : 0u); p16(o + 8, hatch); p32(o + 10, back);
            p32(mono + 4, back); p32(mono + 8, color);
            for (unsigned y = 0; y < 8; y++) { mask[4 * y] = hatches[hatch][y]; bits[4 * y] = v ? hatches[hatch][y] : 0u; }
            brush_lines(o, 0); return 0x8000u;
        }
        o[0] = BR_MASKVALID | BR_MONOVALID; p32(o + 4, v); p16(o + 8, hatch); p32(o + 10, phys_of(&s, back));
        for (unsigned y = 0; y < 8; y++) {
            mask[4 * y] = hatches[hatch][y]; mono[4 * y] = mono_of(color & WHITE) ? hatches[hatch][y] : 0u;
            for (unsigned x = 0; x < 8; x++) if (hatches[hatch][y] >> (7 - x) & 1u) px_put(bits + y * stride, x, s.bpp, v);
        }
        brush_lines(o, 1); return 0x8000u;
    }
    if (bs == 3) {                                                 /* BS_PATTERN: lbColor holds the far pointer of the bitmap */
        struct surf pat; uint32_t origin = xform;                  /* lpTextXForm is the brush origin POINT for a brush */
        if (!surf_load(h, g32(lo + 2), &pat)) return 0;
        unsigned ox = origin & 7u, oy = (origin >> 16) & 7u;
        o[0] = (uint8_t)((mono_surface ? 0x80u : 0u) | BR_MONOVALID | (pat.bpp == 1 ? BR_PATTERNMONO : 0u));
        w16_copy(o + 4, lo + 2, 4); w16_copy(o + 8, lo + 6, 2); p32(o + 10, back);
        for (unsigned y = 0; y < 8; y++) {
            const uint8_t *row = row_of(&pat, y % pat.height, 0); if (!row) return 0;
            for (unsigned x = 0; x < 8; x++) {
                uint32_t pv = px_get(row, x % pat.width, pat.bpp), X = (x + ox) & 7u, Y = (y + oy) & 7u;
                uint32_t m = pat.bpp == 1 ? pv : mono_of(rgb_of(&pat, pv));
                if (m) mono[4 * Y] |= (uint8_t)(0x80u >> X);
                if (!mono_surface || pat.bpp != 1)
                    px_put(bits + Y * stride, X, s.bpp, pat.bpp == 1 ? (pv ? phys_of(&s, WHITE) : phys_of(&s, 0)) : phys_of(&s, rgb_of(&pat, pv)));
            }
        }
        brush_lines(o, 1); return 0x8000u;
    }
    return 0;                                                      /* BS_DIBPATTERN...: GDI hands the engine a BS_PATTERN */
}
/* The paint of a physical brush for surface s; 0 for a hollow brush or no brush. A hatch's background is the colour the
 * brush was realized with (LBRUSH lbBkColor), drawn when the DRAWMODE's background mode is OPAQUE; a pattern from a
 * monochrome bitmap takes the DRAWMODE's colours on a colour surface (0 the text, 1 the background). A brush realized at
 * another depth paints from its monochrome part on a 1-bit surface, else from its colour. */
static int brush_paint(const struct surf *s, struct w16_host *h, uint32_t far, const uint8_t *drawmode, struct paint *p)
{
    const uint8_t *b = far ? w16_host_pointer(h, far, BRUSH_HEAD + 64u, 0) : 0;
    if (!b) return 0;
    unsigned bpp = b[1], style = g16(b + 2);
    if (style == 1 || !bpp_ok(bpp)) return 0;
    w16_zero(p, sizeof(*p)); p->rop = drawmode_rop(drawmode);
    const uint8_t *mono = b + BRUSH_HEAD, *mask = mono + 32;
    int mono_record = bpp == 1 && (b[0] & 0x80u);
    if (style == 2) {
        p->kind = 2; p->opaque = drawmode && g16(drawmode + 2) == 2;
        for (unsigned y = 0; y < 8; y++) p->mask[y] = mask[4 * y];
        if (mono_record) { p->fg = g32(b + 4) & 1u; p->bk = phys_of(s, g32(b + 10)); if (s->bpp != 1) { p->fg = phys_of(s, g32(mono + 8)); } return 1; }
        p->bk = bpp == s->bpp ? g32(b + 10) : phys_of(s, WHITE);
        p->fg = bpp == s->bpp ? g32(b + 4) : s->bpp == 1 ? (mono[0] | mono[4] | mono[8] | mono[12] | mono[16] | mono[20] | mono[24] | mono[28]) != 0 : phys_of(s, 0);
        return 1;
    }
    if (bpp != s->bpp && s->bpp != 1) { p->kind = 0; p->value = phys_of(s, style == 0 ? g32(b + 4) : 0); return 1; }
    const uint8_t *bits = w16_host_pointer(h, far, brush_bytes(bpp), 0);
    if (!bits) return 0;
    p->kind = 1;
    uint32_t stride = brush_bits(bpp) / 8u;
    int pattern_mono = (b[0] & BR_PATTERNMONO) != 0, pmono = pattern_mono && s->bpp != 1;
    uint32_t fg = drawmode ? g32(drawmode + 8) : phys_of(s, 0), bk = drawmode ? g32(drawmode + 4) : phys_of(s, WHITE);
    for (unsigned y = 0; y < 8; y++) for (unsigned x = 0; x < 8; x++) {
        uint32_t bit = (uint32_t)(mono[4 * y] >> (7 - x) & 1u);
        p->pattern[y * 8 + x] = pmono ? (bit ? bk : fg) : (pattern_mono && s->bpp == 1) ? bit
                              : bpp == s->bpp ? px_get(bits + BRUSH_HEAD + 64u + y * stride, x, bpp) : bit;
    }
    return 1;
}
struct pen { uint32_t value; int style; unsigned rop; };
static int pen_of(const struct surf *s, struct w16_host *h, uint32_t far, const uint8_t *drawmode, struct pen *p)
{
    const uint8_t *q = far ? w16_host_pointer(h, far, PEN_BYTES, 0) : 0;
    if (!q || g16(q) == 5) return 0;                               /* PS_NULL */
    p->style = g16(q); p->rop = drawmode_rop(drawmode);
    p->value = q[3] == s->bpp ? g32(q + 8) & mask_of(s->bpp) : s->bpp == 1 ? g32(q + 4) & 1u : phys_of(s, g32(q + 4) ? WHITE : 0);
    return 1;
}
/* Cosmetic styles PS_DASH 1 ... PS_DASHDOTDOT 4 as 32-pixel patterns, bit 31 position 0: dash 24 on / 8 off, dot 4 / 4,
 * dash-dot 12 / 8 / 4 / 8, dash-dot-dot 12 / 4 / 4 / 4 / 4 / 4 (eight 4-pixel style bits). */
static int styled(int style, unsigned position)
{
    static const uint32_t masks[5] = {0xffffffffu, 0xffffff00u, 0xf0f0f0f0u, 0xfff00f00u, 0xfff0f0f0u};
    return style < 1 || style > 4 ? 1 : (int)(masks[style] >> (31u - position % 32u) & 1u);
}
/* The style position at the start of a segment of `length` pixels, from the position the previous segment left (8 for an
 * Output call's first segment): the style bit b becomes 4 - b (its 4-pixel phase kept), and a segment drawn to the left
 * (x decreasing, either major axis) starts 8 positions earlier per started 4 pixels after its first. This is what Windows 98's engine draws on
 * one-segment lines in every direction and on a right-going segment after another, compared pixel by pixel in tests; other
 * joins follow the same rule without that evidence. */
static unsigned style_start(unsigned position, int leftward, int length)
{
    unsigned bit = (4u - position / 4u) & 7u, phase = position % 4u;
    position = 4u * bit + phase;
    if (leftward && length > 0) position -= 8u * (unsigned)((length - 1) / 4);
    return position % 32u;
}
/* floor(a / b) and ceil(a / b) for b > 0 (no runtime division helper on i686: 32-bit operands only, |a| < 2^30 here). */
static int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
static int ceil_div(int a, int b) { return -floor_div(-a, b); }
/* A cosmetic line from (x0, y0) to (x1, y1), the last point excluded: one pixel per step of the major axis, the minor
 * coordinate the nearest to the exact line. A tie (the line half-way between two pixels) goes as Windows 98's engine draws
 * it, which the tests compare pixel by pixel: to the smaller y on an x-major line; on a y-major line to the smaller x when
 * x and y change in the same direction, else to the larger x. The gaps of a styled pen take the background colour when
 * the background mode is OPAQUE. */
static void line(const struct surf *s, const struct clip *c, int x0, int y0, int x1, int y1, const struct pen *p,
                 const uint8_t *drawmode, unsigned *step)
{
    struct paint ink; w16_zero(&ink, sizeof(ink)); ink.rop = p->rop; ink.value = p->value;
    struct paint gap = ink; int opaque = drawmode && g16(drawmode + 2) == 2; gap.value = drawmode ? g32(drawmode + 4) : 0;
    int dx = x1 - x0, dy = y1 - y0, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, xmajor = ax >= ay, major = xmajor ? ax : ay;
    if (major > 0x10000) return;
    *step = style_start(*step, dx < 0, major);
    for (int k = 0; k < major; k++) {
        int x, y;
        if (xmajor) { x = x0 + (dx < 0 ? -k : k); y = y0 + ceil_div(2 * dy * k - ax, 2 * ax); }
        else {
            y = y0 + (dy < 0 ? -k : k);
            x = x0 + (((dx > 0) == (dy > 0)) ? ceil_div(2 * dx * k - ay, 2 * ay) : floor_div(2 * dx * k + ay, 2 * ay));
        }
        if (styled(p->style, (*step)++)) span(s, c, y, x, x + 1, &ink);
        else if (opaque) span(s, c, y, x, x + 1, &gap);
    }
}

/* ------------------------------------------------------------------ Output */
static uint32_t output(struct w16_host *h, const uint32_t *v)
{
    uint16_t style = (uint16_t)v[1], n = (uint16_t)v[2];
    if (style == 0x50u || style == 0x51u) return 1;              /* OS_BEGINNSCAN, OS_ENDNSCAN: no state is kept */
    if (style != 18u && style != 4u && style != 5u) return 0xffffu; /* GDI simulates every other style */
    struct surf s; struct clip c;
    if (!surf_load(h, v[0], &s)) return 0;
    const uint8_t *drawmode = v[6] ? w16_host_pointer(h, v[6], 32, 0) : 0;
    clip_of(&s, h, v[7], &c);
    if (!n || n > 8000u) return 0;
    const uint8_t *raw = w16_host_pointer(h, v[3], (uint32_t)n * 4u, 0);
    if (!raw) return 0;
    if (style == 18u) {                                            /* OS_POLYLINE */
        struct pen pen; unsigned step = 0;
        if (n < 2) return 0;
        if (!pen_of(&s, h, v[4], drawmode, &pen)) return 1;
        step = 8;
        for (unsigned k = 0; k + 1 < n; k++)
            line(&s, &c, (int16_t)g16(raw + 4 * k), (int16_t)g16(raw + 4 * k + 2), (int16_t)g16(raw + 4 * k + 4), (int16_t)g16(raw + 4 * k + 6), &pen, drawmode, &step);
        return 1;
    }
    struct paint fill; struct pen pen;                             /* OS_SCANLINES: y, then [x start, x end) pairs */
    if (!brush_paint(&s, h, v[5], drawmode, &fill)) {
        if (!pen_of(&s, h, v[4], drawmode, &pen)) return 1;
        w16_zero(&fill, sizeof(fill)); fill.rop = pen.rop; fill.value = pen.value;
    }
    int y = (int16_t)g16(raw + 2);
    for (unsigned k = 1; k < n; k++) span(&s, &c, y, (int16_t)g16(raw + 4 * k), (int16_t)g16(raw + 4 * k + 2), &fill);
    return 1;
}

/* ------------------------------------------------------------------ device-independent bitmaps */
struct dib { struct w16_host *h; uint16_t sel; uint32_t off, stride, width, height; int topdown; unsigned bpp, colors; uint32_t rgb[256], masks[3]; };
static unsigned shift_of(uint32_t m) { unsigned k = 0; while (m && !(m & 1u)) { m >>= 1; k++; } return k; }
static unsigned width_of(uint32_t m) { unsigned k = 0; m >>= shift_of(m); while (m & 1u) { m >>= 1; k++; } return k; }
/* A BITMAPINFO and its bits (both 16:16; the bits may be a huge block, addressed with 32-bit offsets from their selector).
 * BI_RGB at 1/4/8/16/24/32 bits, BI_BITFIELDS at 16/32; RLE is refused. translate: DIB_PAL_COLORS indexes (ignored by a
 * device without a palette). */
static int dib_load(struct w16_host *h, uint32_t info, uint32_t bits, struct dib *d)
{
    const uint8_t *bi = info ? w16_host_pointer(h, info, 40, 0) : 0;
    if (!bi) return 0;
    w16_zero(d, sizeof(*d)); d->h = h;
    uint32_t size = g32(bi), compression = g32(bi + 16); int32_t height = (int32_t)g32(bi + 8);
    d->width = g32(bi + 4); d->bpp = g16(bi + 14); d->topdown = height < 0; d->height = (uint32_t)(height < 0 ? -height : height);
    if (size < 40 || size > 1024 || g16(bi + 12) != 1 || !bpp_ok(d->bpp) || !d->width || !d->height || d->width > MAX_WIDTH || d->height > MAX_WIDTH) return 0;
    if (compression == 3 && (d->bpp == 16 || d->bpp == 32)) {
        const uint8_t *m = w16_host_pointer(h, info + size, 12, 0); if (!m) return 0;
        d->masks[0] = g32(m); d->masks[1] = g32(m + 4); d->masks[2] = g32(m + 8);
        if (!d->masks[0] || !d->masks[1] || !d->masks[2]) return 0;
    } else if (compression) return 0;
    else if (d->bpp == 16) { d->masks[0] = 0x7c00u; d->masks[1] = 0x03e0u; d->masks[2] = 0x001fu; }
    else if (d->bpp == 32) { d->masks[0] = 0xff0000u; d->masks[1] = 0xff00u; d->masks[2] = 0xffu; }
    if (d->bpp <= 8 && !table_load(h, info, d->bpp, d->rgb, &d->colors)) return 0;
    d->stride = (d->width * d->bpp + 31u) / 32u * 4u;
    if (!(bits >> 16)) return bits == 0;
    d->sel = (uint16_t)(bits >> 16); d->off = bits & 0xffffu;
    return 1;
}
/* Row r of the buffer (r = 0 the buffer's first row). */
static const uint8_t *dib_row(const struct dib *d, uint32_t r) { return w16_host_pointer32(d->h, d->sel, d->off + r * d->stride, d->stride, 0); }
static uint32_t dib_rgb(const struct dib *d, const uint8_t *row, uint32_t x)
{
    if (d->bpp <= 8) { uint32_t i = px_get(row, x, d->bpp); return i < d->colors ? d->rgb[i] : 0; }
    if (d->bpp == 24) return colorref(row[3 * x], row[3 * x + 1], row[3 * x + 2]);
    uint32_t v = d->bpp == 16 ? g16(row + 2 * x) : g32(row + 4 * x), c[3];
    for (unsigned k = 0; k < 3; k++) {
        unsigned w = width_of(d->masks[k]); uint32_t part = (v & d->masks[k]) >> shift_of(d->masks[k]);
        c[k] = w >= 8 ? part >> (w - 8) : w ? (part << (8 - w)) | (part >> (2 * w > 8 ? 2 * w - 8 : 0)) : 0;
        if (c[k] > 255u) c[k] = 255u;
    }
    return colorref((uint8_t)c[2], (uint8_t)c[1], (uint8_t)c[0]);
}
/* The physical value of a DIB pixel on surface s (a palettized device takes the lpTranslate index of an indexed source). */
static uint32_t dib_phys(const struct surf *s, const struct dib *d, const uint8_t *row, uint32_t x, const uint8_t *translate)
{
    if (translate && (s->flags & DE_PALETTIZED) && d->bpp <= 8) return g16(translate + 2u * px_get(row, x, d->bpp)) & mask_of(s->bpp);
    return phys_of(s, dib_rgb(d, row, x));
}
static uint8_t *translate_of(struct w16_host *h, uint32_t far, const struct dib *d)
{ return far && d->bpp <= 8 ? w16_host_pointer(h, far, 2u << d->bpp, 0) : 0; }
/* DIB_DibToDevice(lpDestDev, X, Y, iScan, cScans, lpClipRect, lpDrawMode, lpDIBits, lpBitmapInfo, lpTranslate): the
 * buffer holds cScans lines from scan line iScan (a bottom-up DIB numbers them from its bottom); (X, Y) receives the DIB's
 * top-left corner. Answer: the scan lines copied. */
static uint32_t dib_to_device(struct w16_host *h, const uint32_t *v)
{
    struct surf s; struct dib d; struct clip c;
    if (!surf_load(h, v[0], &s) || !dib_load(h, v[8], v[7], &d) || !d.sel) return 0;
    clip_of(&s, h, v[5], &c);
    uint32_t first = (uint16_t)v[3], count = (uint16_t)v[4];
    if (first >= d.height) return 0;
    if (count > d.height - first) count = d.height - first;
    const uint8_t *translate = translate_of(h, v[9], &d);
    int X = (int16_t)v[1], Y = (int16_t)v[2];
    for (uint32_t k = 0; k < count; k++) {
        uint32_t scan = first + k; int y = Y + (int)(d.topdown ? scan : d.height - 1u - scan);
        if (y < c.t || y >= c.b) continue;
        const uint8_t *src = dib_row(&d, k); uint8_t *dst = row_of(&s, (unsigned)y, 1);
        if (!src || !dst) return 0;
        for (uint32_t x = 0; x < d.width; x++) {
            int X1 = X + (int)x; if (X1 < c.l || X1 >= c.r) continue;
            px_put(dst, (unsigned)X1, s.bpp, dib_phys(&s, &d, src, x, translate));
        }
    }
    return count;
}
/* The per-pixel combination of a source value with the pattern and the destination under a ROP3. */
struct blend { unsigned rop; int pattern; struct paint pat; uint32_t m; };
static void blend_init(struct blend *b, const struct surf *s, struct w16_host *h, uint32_t rop, uint32_t brush, const uint8_t *drawmode)
{
    w16_zero(b, sizeof(*b)); b->rop = (rop >> 16) & 0xffu; b->m = mask_of(s->bpp);
    b->pattern = ((b->rop >> 4) & 0x0fu) != (b->rop & 0x0fu);
    if (b->pattern && !brush_paint(s, h, brush, drawmode, &b->pat)) { b->pat.kind = 0; b->pat.value = phys_of(s, WHITE); }
}
static int uses_source(unsigned rop) { return ((rop >> 2) & 0x33u) != (rop & 0x33u); }
static void blend_put(const struct blend *b, uint8_t *row, int x, int y, unsigned bpp, uint32_t source)
{
    uint32_t P = 0, D = px_get(row, (unsigned)x, bpp);
    if (b->pattern) {
        const struct paint *p = &b->pat;
        if (p->kind == 0) P = p->value;
        else if (p->kind == 1) P = p->pattern[(y & 7) * 8 + (x & 7)];
        else P = (p->mask[y & 7] >> (7 - (x & 7)) & 1u) ? p->fg : p->opaque ? p->bk : D;
    }
    px_put(row, (unsigned)x, bpp, b->rop == 0xccu ? source & b->m : rop3v(b->rop, P, source, D, b->m));
}
/* Stretch ratios are 32-bit: every extent is a 16-bit DDI value, so |index * extent| <= 2^30 (no 64-bit division helper in
 * the freestanding host). */
/* DIB_StretchDIBits(lpDestDev, fGet, DestX, DestY, DestXE, DestYE, SrcX, SrcY, SrcXE, SrcYE, lpBits, lpInfo, lpTranslate,
 * dwRop3, lpPBrush, lpDrawMode, lpClipRect): a source rectangle of the DIB ((SrcX, SrcY) its lower-left corner for a
 * bottom-up DIB, as GDI's StretchDIBits counts) stretched to the destination by nearest samples; a negative destination
 * extent mirrors. fGet (reading the device into a DIB) is not served: 0. */
static uint32_t stretch_dib(struct w16_host *h, const uint32_t *v)
{
    struct surf s; struct dib d; struct clip c; struct blend b;
    if (v[1] || !surf_load(h, v[0], &s) || !dib_load(h, v[11], v[10], &d) || !d.sel) return 0;
    const uint8_t *drawmode = v[15] ? w16_host_pointer(h, v[15], 32, 0) : 0;
    clip_of(&s, h, v[16], &c); blend_init(&b, &s, h, v[13], v[14], drawmode);
    int dx = (int16_t)v[2], dy = (int16_t)v[3], dw = (int16_t)v[4], dh = (int16_t)v[5];
    int sx = (int16_t)v[6], sy = (int16_t)v[7], sw = (int16_t)v[8], sh = (int16_t)v[9];
    if (!dw || !dh || sw <= 0 || sh <= 0 || sx < 0 || sy < 0 || (uint32_t)(sx + sw) > d.width || (uint32_t)(sy + sh) > d.height) return 0;
    int mx = dw < 0, my = dh < 0; if (mx) { dw = -dw; dx -= dw - 1; } if (my) { dh = -dh; dy -= dh - 1; }
    const uint8_t *translate = translate_of(h, v[12], &d);
    for (int j = 0; j < dh; j++) {
        int y = dy + j; if (y < c.t || y >= c.b) continue;
        int jj = my ? dh - 1 - j : j;
        uint32_t from_top = (uint32_t)(sh - 1 - jj * sh / dh);   /* the source row, 0 = the rectangle's bottom */
        uint32_t scan = (uint32_t)sy + from_top;                                  /* counted from the DIB's bottom */
        uint32_t buffer = d.topdown ? d.height - 1u - scan : scan;
        const uint8_t *src = dib_row(&d, buffer); uint8_t *dst = row_of(&s, (unsigned)y, 1);
        if (!src || !dst) return 0;
        for (int i = 0; i < dw; i++) {
            int x = dx + i; if (x < c.l || x >= c.r) continue;
            int ii = mx ? dw - 1 - i : i;
            blend_put(&b, dst, x, y, s.bpp, dib_phys(&s, &d, src, (uint32_t)(sx + ii * sw / dw), translate));
        }
    }
    return (uint32_t)sh;
}
/* DIB_DibBltExt(lpBitmap, fGet, iStart, cScans, lpDIBits, lpBitmapInfo, lpDrawMode, lpTranslate, fPalettized) and DIB_DibBlt
 * (the same without fPalettized): DIB scan lines (0 the bottom one) to the bitmap's rows (fGet 0), or the bitmap's rows into
 * the DIB (fGet 1, in the DIB's format: 1/4/8 bits with the surface's own table when it has the same depth, or 24/32 bits);
 * the narrower width is used; lpDIBits NULL fills biSizeImage. Answer: the scan lines set or retrieved. */
static uint32_t dib_blt(struct w16_host *h, const uint32_t *v)
{
    struct surf s; struct dib d;
    if (!surf_load(h, v[0], &s) || !dib_load(h, v[5], v[4], &d)) return 0;
    uint8_t *bi = w16_host_pointer(h, v[5], 40, 1);
    if (!d.sel) { if (bi) p32(bi + 20, d.stride * d.height); return d.height; }
    uint32_t first = (uint16_t)v[2], count = (uint16_t)v[3];
    if (first >= d.height) return 0;
    if (count > d.height - first) count = d.height - first;
    uint32_t width = d.width < s.width ? d.width : s.width;
    const uint8_t *translate = translate_of(h, v[7], &d);
    if (v[1] && d.bpp <= 8 && d.bpp != s.bpp) return 0;
    for (uint32_t k = 0; k < count; k++) {
        uint32_t scan = first + k; int y = (int)(d.topdown ? scan : (uint32_t)s.height - 1u - scan);
        if (y < 0 || y >= s.height) continue;
        if (!v[1]) {
            const uint8_t *src = dib_row(&d, k); uint8_t *dst = row_of(&s, (unsigned)y, 1);
            if (!src || !dst) return 0;
            for (uint32_t x = 0; x < width; x++) px_put(dst, x, s.bpp, dib_phys(&s, &d, src, x, translate));
        } else {
            const uint8_t *src = row_of(&s, (unsigned)y, 0);
            uint8_t *dst = w16_host_pointer32(h, d.sel, d.off + k * d.stride, d.stride, 1);
            if (!src || !dst) return 0;
            for (uint32_t x = 0; x < width; x++) {
                uint32_t pv = px_get(src, x, s.bpp), rgb = rgb_of(&s, pv);
                if (d.bpp <= 8) px_put(dst, x, d.bpp, pv);
                else if (d.bpp == 24) { dst[3 * x] = (uint8_t)(rgb >> 16); dst[3 * x + 1] = (uint8_t)(rgb >> 8); dst[3 * x + 2] = (uint8_t)rgb; }
                else if (d.bpp == 32) p32(dst + 4 * x, (rgb & 255u) << 16 | (rgb & 0xff00u) | (rgb >> 16 & 255u));
                else p16(dst + 2 * x, ((rgb & 255u) >> 3) << 10 | ((rgb >> 8 & 255u) >> 3) << 5 | (rgb >> 19 & 31u));
            }
        }
    }
    if (v[1] && d.bpp <= 8) {                                       /* GetDIBits fills the table with the device's colours */
        uint8_t *t = bi ? w16_host_pointer(h, v[5] + g32(bi), d.colors * 4u, 1) : 0;
        for (unsigned k = 0; t && k < d.colors; k++) { uint32_t rgb = k < s.colors ? s.rgb[k] : 0; t[4 * k] = (uint8_t)(rgb >> 16); t[4 * k + 1] = (uint8_t)(rgb >> 8); t[4 * k + 2] = (uint8_t)rgb; t[4 * k + 3] = 0; }
    }
    return count;
}

/* ------------------------------------------------------------------ device-to-device transfers */
static uint32_t blt_row[MAX_WIDTH + 1];
/* A source pixel as the destination's physical value: the same depth and table copies; monochrome to colour takes the
 * DRAWMODE's text colour for 0 and background colour for 1; colour to monochrome is white where the source equals its
 * background colour (DRAWMODE LbkColor); otherwise through RGB. */
struct convert { int same, mono_in, mono_out; uint32_t fg, bk, src_bk; };
static void convert_init(struct convert *k, const struct surf *d, const struct surf *s, const uint8_t *drawmode)
{
    w16_zero(k, sizeof(*k));
    k->same = d->bpp == s->bpp && (d->bpp > 8 || (d->colors == s->colors && same_bytes(d->rgb, s->rgb, d->colors * 4u)));
    k->mono_in = s->bpp == 1 && d->bpp != 1; k->mono_out = d->bpp == 1 && s->bpp != 1;
    k->fg = drawmode ? g32(drawmode + 8) : phys_of(d, 0); k->bk = drawmode ? g32(drawmode + 4) : phys_of(d, WHITE);
    k->src_bk = phys_of(s, drawmode ? g32(drawmode + 24) & WHITE : WHITE);
}
static uint32_t convert(const struct convert *k, const struct surf *d, const struct surf *s, uint32_t v)
{
    if (k->same) return v;
    if (k->mono_in) return v & 1u ? k->bk : k->fg;
    if (k->mono_out) return v == k->src_bk ? 1u : 0u;
    return phys_of(d, rgb_of(s, v));
}
/* DIB_BitBlt(lpDestDev, DestX, DestY, lpSrcDev, SrcX, SrcY, XExt, YExt, Rop3, lpPBrush, lpDrawMode) and DIB_StretchBlt
 * (lpDestDev, DestX, DestY, DestW, DestH, lpSrcDev, SrcX, SrcY, SrcW, SrcH, Rop3, lpPBrush, lpDrawMode, lpClipRect): the
 * source rows are read before the destination row is written (overlapping blocks of one surface are copied bottom first
 * when moving down). */
static uint32_t blt(struct w16_host *h, uint32_t dfar, int dx, int dy, int dw, int dh, uint32_t sfar, int sx, int sy, int sw,
                    int sh, uint32_t rop, uint32_t brush, uint32_t mode, uint32_t clipfar)
{
    struct surf d, s; struct clip c; struct blend b; struct convert k;
    if (!surf_load(h, dfar, &d)) return 0;
    const uint8_t *drawmode = mode ? w16_host_pointer(h, mode, 32, 0) : 0;
    int source = uses_source((rop >> 16) & 0xffu);
    if (source && !surf_load(h, sfar, &s)) return 0;
    clip_of(&d, h, clipfar, &c); blend_init(&b, &d, h, rop, brush, drawmode);
    if (source) convert_init(&k, &d, &s, drawmode);
    int mx = dw < 0, my = dh < 0; if (mx) { dw = -dw; dx -= dw - 1; } if (my) { dh = -dh; dy -= dh - 1; }
    if (dw <= 0 || dh <= 0 || dw > MAX_WIDTH || (source && (sw <= 0 || sh <= 0))) return 1;
    for (int j = 0; j < dh; j++) {
        int row = (source && dfar == sfar && dy > sy) ? dh - 1 - j : j, y = dy + row;
        if (y < c.t || y >= c.b) continue;
        if (source) {
            int sr = sy + (my ? dh - 1 - row : row) * sh / dh;
            const uint8_t *src = sr >= 0 && sr < s.height ? row_of(&s, (unsigned)sr, 0) : 0;
            for (int i = 0; i < dw; i++) {
                int sc = sx + (mx ? dw - 1 - i : i) * sw / dw;
                blt_row[i] = src && sc >= 0 && sc < s.width ? convert(&k, &d, &s, px_get(src, (unsigned)sc, s.bpp)) : phys_of(&d, WHITE);
            }
        }
        uint8_t *dst = row_of(&d, (unsigned)y, 1); if (!dst) return 0;
        for (int i = 0; i < dw; i++) { int x = dx + i; if (x >= c.l && x < c.r) blend_put(&b, dst, x, y, d.bpp, source ? blt_row[i] : 0); }
    }
    return 1;
}

/* ------------------------------------------------------------------ text with raster FONTINFOs */
/* FONTINFO (DDK): dfAscent 8, dfItalic 14, dfUnderline 15, dfStrikeOut 16, dfPixHeight 22, dfFirstChar 29, dfLastChar 30,
 * dfDefaultChar 31; the Windows 3.x table {width WORD, offset DWORD} after the 82-byte header (RC_BIGFONT, which the engine's
 * GDIINFO sets) or the Windows 2.x {width, offset} WORD pair after 52 bytes for a font GDI realized in that layout. Glyphs in
 * 8-pixel columns of dfPixHeight rows, bit 7 leftmost, 1 the ink; offsets from the FONTINFO's segment, read through its
 * selector with 32-bit offsets. A device font (dfType bit 7) is not the engine's: refused. */
struct font { uint32_t far; const uint8_t *head; int big, engine; uint16_t height, ascent; uint8_t first, last, fallback; };
static int font_of(struct w16_host *h, uint32_t far, struct font *f)
{
    f->far = far; f->big = 1;
    for (unsigned k = 0; k < W16_PRINT_FONTS; k++)
        if (h->print_fonts[k].used && h->print_fonts[k].selector == (uint16_t)(far >> 16)) f->big = h->print_fonts[k].big;
    f->head = far ? w16_host_pointer(h, far, f->big ? 82u : 52u, 0) : 0;
    /* c32: an engine font a driver realized (dfType 3, GDI's widths and glyphs) is drawn through the engine */
    /* c34: dfType 23h (the glyph form) too; its characters are GDI.EXE's range 1Fh-FFh, default 1Fh (brute.c font_of) */
    f->engine = f->head && (f->head[0] & 0xdfu) == 3u && w16_tt_is_engine(h, (uint16_t)(far >> 16));
    if (!f->head || (f->head[0] & 0x80u) || ((f->head[0] & 1u) && !f->engine)) return 0;   /* PF_DEVICE_REALIZED, a vector font */
    f->height = g16(f->head + 22); f->ascent = g16(f->head + 8); f->first = f->head[29]; f->last = f->head[30]; f->fallback = f->head[31];
    if (f->engine) { f->first = 0x1f; f->last = 0xff; f->fallback = 0; }
    return f->height && f->last >= f->first;
}
static const uint8_t *glyph(struct w16_host *h, const struct font *f, unsigned c, uint16_t *width)
{
    if (c < f->first || c > f->last) c = (unsigned)f->first + f->fallback;
    if (c < f->first || c > f->last) return 0;
    if (f->engine) {                                        /* c32: an engine font: GDI's widths, the engine's glyph */
        const uint8_t *cells = 0;
        if (!w16_tt_width(h, (uint16_t)(f->far >> 16), c, width)) return 0;
        static const uint8_t none;
        if (!*width) return &none;
        return w16_tt_columns(h, (uint16_t)(f->far >> 16), c, *width, f->height, f->ascent, &cells) ? cells : 0;
    }
    unsigned entry = f->big ? 6u : 4u, base = f->big ? 82u : 52u;
    const uint8_t *e = w16_host_pointer(h, f->far + base + (c - f->first) * entry, entry, 0);
    if (!e) return 0;
    *width = g16(e);
    uint32_t offset = f->big ? g32(e + 2) : g16(e + 2), columns = (*width + 7u) / 8u;
    if (!columns) { static const uint8_t none; return &none; }
    return w16_host_pointer32(h, (uint16_t)(f->far >> 16), (f->far & 0xffffu) + offset, columns * f->height, 0);
}
/* DIB_StrBlt / DIB_ExtTextOut: (x, y) the cell's top left; a negative count measures (height:width); DRAWMODE the colours,
 * background mode and CharacterExtra; ETO_OPAQUE 2 fills lpOpaqueRect with the background colour, ETO_CLIPPED 4 clips to
 * it; TEXTXFORM txfItalic over an upright face draws GDI's italic simulation (as brute.c); dfUnderline/dfStrikeOut rules.
 * 0x80000000 is an error. */
/* fx-pointprint c34: an ETO_GLYPH_INDEX (10h) string with an engine font is glyph WORDs (brute.c text). */
static const uint8_t *code_glyph(struct w16_host *h, const struct font *f, int glyphs, unsigned code, uint16_t *width)
{
    if (!glyphs) return glyph(h, f, code, width);
    const uint8_t *cells = 0; static const uint8_t none;
    if (!w16_tt_glyph_width(h, (uint16_t)(f->far >> 16), code, width)) return 0;
    if (!*width) return &none;
    return w16_tt_glyph_columns(h, (uint16_t)(f->far >> 16), code, *width, f->height, f->ascent, &cells) ? cells : 0;
}
static uint32_t text(struct w16_host *h, const uint32_t *v, int extended)
{
    struct font f; struct surf s; struct clip c;
    int16_t count = (int16_t)v[5];
    if (!font_of(h, v[6], &f)) return 0x80000000u;
    const uint8_t *drawmode = v[7] ? w16_host_pointer(h, v[7], 32, 0) : 0;
    unsigned n = (unsigned)(count < 0 ? -count : count);
    int glyphs = extended && f.engine && ((uint16_t)v[11] & 0x10u);                            /* c34 */
    const uint8_t *string = n ? w16_host_pointer(h, v[4], glyphs ? 2u * n : n, 0) : 0;
    if (n && !string) return 0x80000000u;
    const uint8_t *widths = extended && v[9] && n ? w16_host_pointer(h, v[9], n * 2u, 0) : 0;
    int extra = drawmode ? (int16_t)g16(drawmode + 22) : 0;
    uint32_t total = 0;
    for (unsigned k = 0; k < n; k++) {
        uint16_t w; if (!code_glyph(h, &f, glyphs, glyphs ? g16(string + 2 * k) : string[k], &w)) return 0x80000000u;
        total += widths ? (uint32_t)(int16_t)g16(widths + 2 * k) : (uint32_t)(w + extra);
    }
    if (count < 0 || (!extended && !count)) return (uint32_t)f.height << 16 | (total & 0xffffu);
    if (!surf_load(h, v[0], &s)) return 0x80000000u;
    clip_of(&s, h, v[3], &c);
    unsigned options = extended ? (uint16_t)v[11] : 0;
    const uint8_t *opaque = extended && v[10] ? w16_host_pointer(h, v[10], 8, 0) : 0;
    struct paint back, fore; w16_zero(&back, sizeof(back)); w16_zero(&fore, sizeof(fore));
    back.rop = fore.rop = 13; back.value = drawmode ? g32(drawmode + 4) : phys_of(&s, WHITE); fore.value = drawmode ? g32(drawmode + 8) : phys_of(&s, 0);
    if (opaque && (options & 4u)) {
        int l = (int16_t)g16(opaque), t = (int16_t)g16(opaque + 2), r = (int16_t)g16(opaque + 4), b = (int16_t)g16(opaque + 6);
        if (l > c.l) c.l = l;
        if (t > c.t) c.t = t;
        if (r < c.r) c.r = r;
        if (b < c.b) c.b = b;
    }
    if (opaque && (options & 2u)) {
        int l = (int16_t)g16(opaque), t = (int16_t)g16(opaque + 2), r = (int16_t)g16(opaque + 4), b = (int16_t)g16(opaque + 6);
        for (int y = t; y < b; y++) span(&s, &c, y, l, r, &back);
    }
    if (!count) return 1;
    int x = (int16_t)v[1], y = (int16_t)v[2], x_start = x;
    const uint8_t *xf = v[8] ? w16_host_pointer(h, v[8], 19, 0) : 0;
    int italic = xf && (xf[10] & 1u) && !f.head[14];
    for (unsigned k = 0; k < n; k++) {
        uint16_t w; const uint8_t *g = code_glyph(h, &f, glyphs, glyphs ? g16(string + 2 * k) : string[k], &w);
        if (!g) return 0x80000000u;
        int advance = widths ? (int16_t)g16(widths + 2 * k) : w + extra;
        if (drawmode && g16(drawmode + 2) == 2) for (unsigned r = 0; r < f.height; r++) span(&s, &c, y + (int)r, x, x + advance, &back);
        for (unsigned col = 0; col < (w + 7u) / 8u; col++)
            for (unsigned r = 0; r < f.height; r++) for (unsigned px = 0; px < 8 && col * 8 + px < w; px++)
                if (g[col * f.height + r] >> (7 - px) & 1u) {
                    int X = x + (int)(col * 8 + px) + (italic ? (int)((f.height - 1u - r) / 2u) : 0);
                    span(&s, &c, y + (int)r, X, X + 1, &fore);
                }
        x += advance;
    }
    int thick = f.height >= 16 ? f.height / 16 : 1;
    if (f.head[15]) for (int k = 0; k < thick; k++) span(&s, &c, y + f.ascent + thick + k, x_start, x, &fore);
    if (f.head[16]) for (int k = 0; k < thick; k++) span(&s, &c, y + f.ascent - f.ascent / 3 + k, x_start, x, &fore);
    return (uint32_t)f.height << 16 | (total & 0xffffu);
}
static uint32_t char_widths(struct w16_host *h, const uint32_t *v)
{
    struct font f; uint16_t first = (uint16_t)v[2], last = (uint16_t)v[3];
    if (!font_of(h, v[4], &f) || last < first || last > 255) return 0;
    uint8_t *out = w16_host_pointer(h, v[1], (uint32_t)(last - first + 1u) * 2u, 1);
    if (!out) return 0;
    for (unsigned c = first; c <= last; c++) { uint16_t w; if (!glyph(h, &f, c, &w)) return 0; p16(out + 2 * (c - first), w); }
    return 1;
}

/* ------------------------------------------------------------------ CreateDIBPDevice, DIB_Enable, enumeration, bits */
/* CreateDIBPDevice(lpInfo, lpDevice, lpBits, wFlags): the DIBENGINE for a BI_RGB DIB (or BI_BITFIELDS 5-5-5 / 5-6-5 at 16
 * bits and 8-8-8 at 32 bits) of 1, 4, 8, 16, 24 or 32 bits, one plane, as Windows 98's engine fills it: deWidthBytes the
 * 16-bit-aligned line, deDeltaScan the 32-bit-aligned line, negative for a bottom-up DIB whose deBits then points at its top
 * line (positive, deBits its first line, for a top-down DIB or when wFlags has MINIDRIVER); deFlags = wFlags, plus FIVE6FIVE
 * for 5-6-5 and 0x0800 for a 1-bit table {black, white}; deVersion 0x0400; the bitmap-info pointer kept; the rest zero.
 * The answer is the bits' size (|deDeltaScan| x height), 0 for a format the engine does not take. */
static uint32_t create_pdevice(struct w16_host *h, const uint32_t *v)
{
    const uint8_t *bi = v[0] ? w16_host_pointer(h, v[0], 40, 0) : 0;
    uint8_t *de = v[1] ? w16_host_pointer(h, v[1], DE_BYTES, 1) : 0;
    if (!bi || !de) return 0;
    uint32_t size = g32(bi), compression = g32(bi + 16), width = g32(bi + 4); int32_t height = (int32_t)g32(bi + 8);
    unsigned bpp = g16(bi + 14); uint16_t flags = (uint16_t)v[3];
    if (size < 40 || size > 1024 || g16(bi + 12) != 1 || !bpp_ok(bpp) || width > MAX_WIDTH || height < -MAX_WIDTH || height > MAX_WIDTH) return 0;
    if (compression == 3) {
        const uint8_t *m = w16_host_pointer(h, v[0] + size, 12, 0); if (!m) return 0;
        if (bpp == 16 && g32(m) == 0xf800u && g32(m + 4) == 0x07e0u && g32(m + 8) == 0x1fu) flags |= DE_FIVE6FIVE;
        else if (!(bpp == 16 && g32(m) == 0x7c00u && g32(m + 4) == 0x03e0u && g32(m + 8) == 0x1fu) &&
                 !(bpp == 32 && g32(m) == 0xff0000u && g32(m + 4) == 0xff00u && g32(m + 8) == 0xffu)) return 0;
    } else if (compression) return 0;
    if (bpp == 1) {
        const uint8_t *t = w16_host_pointer(h, v[0] + size, 8, 0);
        if (t && !(g32(t) & WHITE) && (g32(t + 4) & WHITE) == WHITE) flags |= DE_MONO_TABLE;
    }
    uint32_t rows = (uint32_t)(height < 0 ? -height : height), line16 = (width * bpp + 15u) / 16u * 2u, line32 = (width * bpp + 31u) / 32u * 4u;
    w16_zero(de, DE_BYTES);
    p16(de, DE_TYPE); p16(de + 2, width); p16(de + 4, rows); p16(de + 6, line16); de[8] = 1; de[9] = (uint8_t)bpp;
    uint32_t offset = v[2] & 0xffffu;
    if (height < 0 || (flags & 1u)) p32(de + 14, line32);
    else { p32(de + 14, (uint32_t)-(int32_t)line32); if (rows) offset += (rows - 1u) * line32; }
    p32(de + 22, offset); p16(de + 26, v[2] >> 16); p16(de + 28, flags); p16(de + 30, 0x0400); p32(de + 32, v[0]);
    return line32 * rows;
}
/* DIB_Enable(lpDevInfo, wAction, lpDestDevType, lpOutputFile, lpData): wAction 0x0001/0x8001 fills GDIINFO for the engine's
 * nominal surface (640x480, 24 bits, 96 dpi), dpTechnology DT_RASDISPLAY (KB Q141207) and dpDEVICEsize 48; the answer is the
 * GDIINFO size, 110. Any other action initializes the PDEVICE at lpDevInfo as an empty surface (answer 1).
 * fx-pointprint c35: every GDIINFO word is the one Windows 98 SE's DIBENG.DLL writes here (observed side by side by
 * `prndrv_host_test --dibcompare`, the "DIBCMP Enable real" line; member names and flag values from the Windows 95 DDK GDIINFO
 * reference, https://techshelps.github.io/MSDN/WIN95DDK/HTML/S267B.HTM): dpHorzSize/dpVertSize 208 x 156 mm (0.325 mm per
 * pixel); dpCurves 0; dpLines 23h LC_POLYSCANLINE|LC_POLYLINE|LC_STYLED; dpPolygonals PC_SCANLINE; dpText 2004h
 * TC_CP_STROKE|TC_RA_ABLE; dpClip CP_RECTANGLE; dpRaster EE99h RC_BITBLT|RC_BITMAP64|RC_GDI20_OUTPUT|RC_DI_BITMAP|RC_DIBTODEV|
 * RC_BIGFONT|RC_STRETCHBLT|RC_STRETCHDIB|RC_OP_DX_OUTPUT|RC_DEVBITS (the engine exports BitmapBits and SelectBitmap); aspect
 * 36/36/51, dpStyleLen 102; the five mapping modes' window/viewport extents for the 208 x 156 mm surface, Windows 98's reduced
 * ratios with a y-up viewport (MM_LOMETRIC 2080x1560 : 640x-480, MM_HIMETRIC 20800x15600 : 640x-480, MM_LOENGLISH 325x325 :
 * 254x-254, MM_HIENGLISH 1625x1625 : 127x-127, MM_TWIPS 2340x2340 : 127x-127); 96 dpi; dpDCManage DC_IGNOREDFNP (4: one
 * PDEVICE whatever the device/file pair); dpCaps1 C1_GLYPH_INDEX|C1_DIBENGINE (0110h, c34); the rest 0. Until c34 the size was
 * 169 x 127 mm with extents computed from it, dpLines 22h, dpRaster 6E99h and dpDCManage 0. */
static uint32_t enable(struct w16_host *h, const uint32_t *v)
{
    if (!(v[1] & 1u)) { uint8_t *de = w16_host_pointer(h, v[0], DE_BYTES, 1); if (!de) return 0; w16_zero(de, DE_BYTES); p16(de + 30, 0x0400); return 1; }
    uint8_t *gi = w16_host_pointer(h, v[0], W16PRN_GDIINFO_BYTES, 1);
    if (!gi) return 0;
    static const int16_t words[] = {
        0x0400, 1, 208, 156, 640, 480, 24, 1, -1, 100, 0, 0, 20, DE_BYTES,
        0, 0x0023, 0x0008, 0x2004, 1, (int16_t)0xee99, 36, 36, 51, 102,
        2080, 1560, 640, -480, 20800, 15600, 640, -480, 325, 325, 254, -254, 1625, 1625, 127, -127, 2340, 2340, 127, -127,
        96, 96, 4, 0x0110};
    w16_zero(gi, W16PRN_GDIINFO_BYTES);
    for (unsigned k = 0; k < sizeof(words) / sizeof(words[0]); k++) p16(gi + 2 * k, (uint16_t)words[k]);
    return W16PRN_GDIINFO_BYTES;
}
/* DIB_EnumObjExt(lpDestDev, wStyle, lpCallbackFunc, lpClientData, lpDisplayDev) and DIB_EnumObj: the pens (OBJ_PEN 1: solid
 * pens of each colour, then the styled black pens and the null pen) or brushes (OBJ_BRUSH 2: solid brushes of each colour,
 * the six black hatches, the hollow brush) of the surface, as LOGPEN16 / LOGBRUSH16 passed to the callback (FAR PASCAL
 * int (LPSTR lpLogObj, LPSTR lpData)) until it answers 0. The colours: the table at 1-4 bits, otherwise the 16 colours of
 * the standard VGA palette. Answer: the callback's last, or 1 when nothing was enumerated. */
static uint32_t enum_objects(struct w16_host *h, unsigned task, const uint32_t *v)
{
    static const uint32_t vga[16] = {0, 0x000080, 0x008000, 0x008080, 0x800000, 0x800080, 0x808000, 0xc0c0c0,
        0x808080, 0x0000ff, 0x00ff00, 0x00ffff, 0xff0000, 0xff00ff, 0xffff00, 0xffffff};
    struct surf s; uint16_t style = (uint16_t)v[1];
    if (!surf_load(h, v[0], &s) || (style != 1 && style != 2) || !v[2]) return 1;
    unsigned colors = s.bpp <= 4 ? s.colors : 16u, count = colors + (style == 1 ? 5u : 7u);
    uint16_t handle; if (w16_global_alloc(&h->globals, 0, 16, h->tasks[task].handle, &handle)) return 0;
    uint32_t far = (uint32_t)W16_GLOBAL_SELECTOR_OF(handle) << 16, answer = 1;
    for (unsigned k = 0; k < count && answer; k++) {
        uint8_t *o = w16_global_pointer(&h->globals, handle, 0); if (!o) break;
        w16_zero(o, 16);
        uint32_t color = k < colors ? (s.bpp <= 4 ? s.rgb[k] : vga[k]) : 0;
        if (style == 1) { p16(o, k < colors ? 0 : k - colors + 1u); p16(o + 2, 1); p32(o + 6, color); }
        else if (k < colors) { p16(o, 0); p32(o + 2, color); }
        else if (k < colors + 6u) { p16(o, 2); p16(o + 6, k - colors); }
        else p16(o, 1);
        uint8_t block[8]; p32(block, v[3]); p32(block + 4, far);
        uint32_t dx_ax = 0;
        if (w16_host_far_call(h, task, v[2], block, sizeof(block), &dx_ax)) { answer = 0; break; }
        answer = dx_ax & 0xffffu;
    }
    if (!h->dying) (void)w16_global_free(&h->globals, handle);
    return answer;
}
/* DIB_BitmapBits(lpDevice, fFlags, dwCount, lpBits) (Windows 3.1 DDK, BitmapBits: DBB_SET 1, DBB_GET 2, DBB_COPY 4): the
 * bitmap's lines in their memory order (top line first, each its own width in bytes) to or from the buffer, or from another
 * bitmap of the same format; the answer is the bytes copied. */
static uint32_t bitmap_bits(struct w16_host *h, const uint32_t *v)
{
    struct surf s, o; uint32_t done = 0, flags = v[1], count = v[2];
    if (!surf_load(h, v[0], &s) || !(flags & 7u)) return 0;
    if ((flags & 4u) && (!surf_load(h, v[3], &o) || o.bpp != s.bpp || o.width != s.width)) return 0;
    for (unsigned y = 0; y < s.height && done < count; y++) {
        uint32_t n = count - done < s.rowbytes ? count - done : s.rowbytes;
        uint8_t *row = row_of(&s, y, !(flags & 2u));
        if (!row) return done;
        if (flags & 4u) { const uint8_t *src = y < o.height ? row_of(&o, y, 0) : 0; if (!src) return done; w16_copy(row, src, n); }
        else {
            uint32_t at = (v[3] & 0xffffu) + done;
            uint8_t *buffer = w16_host_pointer32(h, (uint16_t)(v[3] >> 16), at, n, (flags & 2u) != 0);
            if (!buffer) return done;
            if (flags & 2u) w16_copy(buffer, row, n); else w16_copy(row, buffer, n);
        }
        done += n;
    }
    return done;
}

/* ------------------------------------------------------------------ the entry */
uint32_t w16_dibeng(struct w16_host *h, unsigned task, unsigned ordinal, const uint8_t *raw, unsigned bytes, uint32_t *value)
{
    uint32_t v[17] = {0};
    static const uint8_t w_bitblt[] = {4, 2, 2, 4, 2, 2, 2, 2, 4, 4, 4}, w_colorinfo[] = {4, 4, 4}, w_disable[] = {4},
        w_enable[] = {4, 2, 4, 4, 4}, w_enumdfonts[] = {4, 4, 4, 4}, w_enumobj[] = {4, 2, 4, 4}, w_enumobjext[] = {4, 2, 4, 4, 4},
        w_output[] = {4, 2, 2, 4, 4, 4, 4, 4}, w_pixel[] = {4, 2, 2, 4, 4}, w_realize[] = {4, 2, 4, 4, 4}, w_realizeext[] = {4, 2, 4, 4, 4, 4},
        w_strblt[] = {4, 2, 2, 4, 4, 2, 4, 4, 4}, w_scanlr[] = {4, 2, 2, 4, 2}, w_devicemode[] = {2, 2, 4, 4},
        w_exttextout[] = {4, 2, 2, 4, 4, 2, 4, 4, 4, 4, 4, 2}, w_charwidth[] = {4, 4, 2, 2, 4, 4, 4}, w_devicebitmap[] = {4, 2, 4, 4},
        w_setattribute[] = {4, 2, 2, 4}, w_dibblt[] = {4, 2, 2, 2, 4, 4, 4, 4}, w_dibbltext[] = {4, 2, 2, 2, 4, 4, 4, 4, 2},
        w_dibtodevice[] = {4, 2, 2, 2, 2, 4, 4, 4, 4, 4}, w_stretchblt[] = {4, 2, 2, 2, 2, 4, 2, 2, 2, 2, 4, 4, 4, 4},
        w_stretchdib[] = {4, 2, 2, 2, 2, 2, 2, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4}, w_select[] = {4, 4, 4, 4}, w_bits[] = {4, 4, 4, 4},
        w_create[] = {4, 4, 4, 2};
#define ARGS(w) do { unsigned sum = 0; for (unsigned k = 0; k < sizeof(w); k++) sum += w[k]; if (sum != bytes) return 87; unpack(raw, bytes, w, sizeof(w), v); } while (0)
    *value = 0;
    switch (ordinal) {
    case 1: ARGS(w_bitblt); *value = blt(h, v[0], (int16_t)v[1], (int16_t)v[2], (int16_t)v[6], (int16_t)v[7], v[3], (int16_t)v[4], (int16_t)v[5], (int16_t)v[6], (int16_t)v[7], v[8], v[9], v[10], 0); return 0;
    case 2: {                                                       /* ColorInfo(lpDestDev, dwColorin, lpPColor) */
        ARGS(w_colorinfo); struct surf s;
        if (!surf_read(h, v[0], &s, 1)) return 0;
        if (v[2]) {
            uint8_t *out = w16_host_pointer(h, v[2], 4, 1); if (!out) return 0;
            uint32_t physical = phys_of(&s, v[1]); p32(out, physical); *value = rgb_of(&s, physical);
        } else *value = rgb_of(&s, v[1]);
        return 0;
    }
    case 4: ARGS(w_disable); *value = 1; return 0;
    case 5: ARGS(w_enable); *value = enable(h, v); return 0;
    case 6: ARGS(w_enumdfonts); *value = 1; return 0;                /* "the DIB Engine has no fonts to enumerate" */
    case 7: ARGS(w_enumobj); *value = enum_objects(h, task, v); return 0;
    case 8: ARGS(w_output); *value = output(h, v); return 0;
    case 9: {                                                       /* Pixel(lpDestDev, X, Y, dwPhysColor, lpDrawMode) */
        ARGS(w_pixel); struct surf s; int x = (int16_t)v[1], y = (int16_t)v[2];
        if (!surf_load(h, v[0], &s) || x < 0 || y < 0 || x >= s.width || y >= s.height) { *value = 0x80000000u; return 0; }
        uint8_t *r = row_of(&s, (unsigned)y, v[4] != 0); if (!r) { *value = 0x80000000u; return 0; }
        if (!v[4]) { *value = px_get(r, (unsigned)x, s.bpp); return 0; }
        const uint8_t *drawmode = w16_host_pointer(h, v[4], 2, 0);
        px_put(r, (unsigned)x, s.bpp, rop2v(drawmode_rop(drawmode), v[3], px_get(r, (unsigned)x, s.bpp), mask_of(s.bpp)));
        *value = 1; return 0;
    }
    case 10: ARGS(w_realize); *value = realize(h, v[0], (int16_t)v[1], v[2], v[3], v[4]); return 0;
    case 11: ARGS(w_strblt); *value = text(h, v, 0); return 0;
    case 12: {                                                      /* ScanLR(lpDestDev, X, Y, dwPhysColor, Style) */
        ARGS(w_scanlr); struct surf s; int x = (int16_t)v[1], y = (int16_t)v[2];
        if (!surf_load(h, v[0], &s) || x < 0 || y < 0 || x >= s.width || y >= s.height) { *value = 0x8000u; return 0; }
        const uint8_t *r = row_of(&s, (unsigned)y, 0); if (!r) { *value = 0x8000u; return 0; }
        uint32_t want = v[3] & mask_of(s.bpp); int match = (v[4] & 1u) != 0, step = (v[4] & 2u) ? -1 : 1;
        *value = 0xffffu;
        for (; x >= 0 && x < s.width; x += step) if ((px_get(r, (unsigned)x, s.bpp) == want) == match) { *value = (uint32_t)x; break; }
        return 0;
    }
    case 13: ARGS(w_devicemode); *value = 1; return 0;
    case 14: ARGS(w_exttextout); *value = text(h, v, 1); return 0;
    case 15: ARGS(w_charwidth); *value = char_widths(h, v); return 0;
    case 16: ARGS(w_devicebitmap); *value = 0; return 0;
    case 18: ARGS(w_setattribute); *value = 0; return 0;
    case 19: ARGS(w_dibblt); *value = dib_blt(h, v); return 0;
    case 20: if (bytes) return 87; *value = 0; return 0;
    case 21: ARGS(w_dibtodevice); *value = dib_to_device(h, v); return 0;
    case 27: ARGS(w_stretchblt); *value = blt(h, v[0], (int16_t)v[1], (int16_t)v[2], (int16_t)v[3], (int16_t)v[4], v[5], (int16_t)v[6], (int16_t)v[7], (int16_t)v[8], (int16_t)v[9], v[10], v[11], v[12], v[13]); return 0;
    case 28: ARGS(w_stretchdib); *value = stretch_dib(h, v); return 0;
    case 29: ARGS(w_select); *value = 1; return 0;                   /* as Windows 98's engine: 1, nothing changes */
    case 30: ARGS(w_bits); *value = bitmap_bits(h, v); return 0;
    case 300: ARGS(w_create); *value = create_pdevice(h, v); return 0;
    case 400: ARGS(w_realizeext); *value = realize(h, v[0], (int16_t)v[1], v[2], v[3], v[4]); return 0;
    case 401: ARGS(w_dibbltext); *value = dib_blt(h, v); return 0;
    case 402: ARGS(w_enumobjext); *value = enum_objects(h, task, v); return 0;
    default: return 127;
    }
#undef ARGS
}

