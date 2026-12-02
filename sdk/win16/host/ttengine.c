/* fx-pointprint c30: GDI's TrueType services to Windows 3.1/9x printer drivers (the "engine" functions) and GDI's printing
 * of TrueType as graphics.
 *
 * Windows 3.1 DDK, Device Driver Adaptation Guide (https://dos-help.soulsphere.org/ddag31qh.hlp/): "printfonts": GDI supports
 * TrueType for drivers that set DT_RASPRINTER and support raster fonts by generating "a raster font from the TrueType
 * outlines"; the engine "fills a FONTINFO structure with information about the font as well as the bitmap data for the
 * individual glyphs". The functions, as the DDAG pages give them:
 *   GDI.300 WORD EngineEnumerateFont(LPSZ lpFaceName, FARPROC lpCallbackFunc, LPVOID lpClientData): called while the
 *           driver processes EnumDFonts; NULL selects one font of each face; the callback (LPLOGFONT, LPTEXTMETRICS, WORD
 *           wFontType, LPVOID) answers nonzero to continue; the last answer comes back (1 when there are no fonts); sizes are
 *           in device units.
 *   GDI.301 BOOL EngineDeleteFont(LPFONTINFO lpFont): deletes a font EngineRealizeFont realized.
 *   GDI.302 EngineRealizeFont(LPLOGFONT, LPTEXTXFORM, LPFONTINFO lpFont): with lpFont NULL the size of the FONTINFO plus extra
 *           data ("If the return value is 0, the driver should not attempt to realize the engine font"); "A driver must call
 *           this function twice". The driver owns the block and may use the high byte of dfType and dfBitsOffset/
 *           dfBitsPointer for its own purposes. The size is returned in DX:AX (Wine 10.0 gdi.exe16.spec 302 has no -ret16):
 *           an engine font at printer resolutions exceeds 64 KiB.
 *   GDI.303 WORD EngineGetCharWidth(LPFONTINFO, WORD wFirstChar, WORD wLastChar, LPINT lpWidths): 1, or 0 on error.
 *   GDI.304 void EngineSetFontContext(LPFONTINFO, WORD wCharRot): rotation in tenths of a degree counterclockwise, before
 *           EngineGetGlyphBmp.
 *   GDI.305 WORD EngineGetGlyphBmp(WORD, LPFONTINFO, WORD ch, WORD wQueryType, LPSTR lpBits, DWORD dwSizeBmp, LPBITMAPMETRICS):
 *           FD_QUERY_CHARIMAGE 1 copies a monochrome bitmap with scanlines on 32-bit boundaries, FD_QUERY_BITMAPMETRICS 4 the
 *           metrics (BITMAPMETRICS { SIZEL sizlExtent; POINTFX pfxOrigin; POINTFX pfxCharInc; }, FIXED 16.16); the bytes
 *           copied, 0 on error or a small buffer. fx-pointprint c31: the Windows 9x form with a leading WORD (22 bytes, Wine
 *           10.0's spec), as every call site of Windows 98 SE's UNIDRV.DLL and PSCRIPT.DRV pushes it; the DDAG's six-argument
 *           form (20 bytes) is Windows 3.1's. The leading WORD is not used.
 * There is no outline query in the engine interface: a driver that downloads outlines (PSCRIPT's Type 1 conversion, the
 * universal driver's outline soft fonts, DEVMODE dmTTOption DMTT_DOWNLOAD_OUTLINE) reads them through GetGlyphOutline and
 * GetFontData, which are application GDI functions.
 *
 * The rasterizer is CiukiOS's own TrueType GDI (sdk/win32/gdi32/font.c, the Liberation faces behind Arial, Times New Roman
 * and Courier New), reached through the host's native resolver like every other GDI call of the Win16 subsystem
 * (sdk/win16/ui/gdi.c): CreateCompatibleDC, CreateFontIndirectA, SelectObject, GetTextMetricsA, GetGlyphOutlineA
 * (GGO_BITMAP: rows on DWORD boundaries, bit 7 leftmost, as FD_QUERY_CHARIMAGE wants), DeleteObject, DeleteDC.
 *
 * The FONTINFO is the Windows 3.x layout of brute.c (82-byte header, 6-byte entries, DFF_FIXED/DFF_PROPORTIONAL, glyphs in
 * 8-pixel columns of dfPixHeight rows, no glyph across a 64 KiB tile), characters 32-255, so GDI's own text functions
 * (dmExtTextOut, dmStrBlt, dmGetCharWidth) draw and measure it like GDI's other raster fonts. A glyph's ink is placed in its
 * cell at its origin (gmptGlyphOrigin) below the ascent; ink left of the origin or right of the advance is outside a raster
 * cell and is clipped, as a raster font has no ABC widths.
 * Freestanding: no libc. SPDX-License-Identifier: MIT */
#include "prndrv.h"
#include "../ui/gdi_types.h"
#include "../ui/records.h"

static uint16_t g16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t g32(const uint8_t *p) { return (uint32_t)g16(p) | (uint32_t)g16(p + 2) << 16; }
static void p16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void p32(uint8_t *p, uint32_t v) { p16(p, v); p16(p + 2, v >> 16); }

#define TT_FIRST 32u
#define TT_LAST 255u
#define TT_COUNT (TT_LAST - TT_FIRST + 1u)
#define TT_HEAD 82u
#define TT_ENTRY 6u
#define TT_GLYPH_MAX 0x40000u               /* one glyph's GGO_BITMAP image (c32: 256 KiB, a 2048-pixel cell at 1024 wide) */
#define TT_ENGINE_INFO 0xd3u                /* c32: the FONTINFO of an engine font, as Windows 98 SE GDI.EXE answers (below) */
#define TT_ENGINE_RANGE 0x0100ff1fu         /* c34: GDI.EXE's character range of an ANSI engine font (first 1Fh, last FFh, default +0, break +1) */
#define TT_ENGINE_DEFAULT 0x1fu             /* c34: its default character */
#define TT_GGO_GLYPH 0x80u                  /* c34: GGO_GLYPH_INDEX (Win32 SDK): the code is a glyph index */
#define TT_TAG(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define TT_FONT_MAX 0x100000u               /* as GDI's raster fonts (prndrv.c gdi_font) */
#define tt_glyphmetrics w16_tt_glyphmetrics
#define tt_mat2 w16_tt_mat2
/* fx-pointprint c31: GDI32 handles as the generated GDI adapters type them (sdk/win16/ui/native_calls.inc, gdi.c: uint32_t,
 * the width of a handle on CiukiOS's i686), so one native function has one prototype in this host. */
typedef uint32_t (W32API *tt_create_dc)(uint32_t);
typedef uint32_t (W32API *tt_create_font)(const struct ui_logfont *);
typedef uint32_t (W32API *tt_select)(uint32_t, uint32_t);
typedef int (W32API *tt_delete)(uint32_t);
typedef int (W32API *tt_metrics)(uint32_t, struct ui_textmetric *);
typedef uint32_t (W32API *tt_outline)(uint32_t, unsigned, unsigned, struct tt_glyphmetrics *, uint32_t, void *, const struct tt_mat2 *);
typedef uint32_t (W32API *tt_font_data)(uint32_t, uint32_t, uint32_t, void *, uint32_t);
struct tt_api { tt_create_dc create_dc; tt_create_font create_font; tt_select select; tt_delete delete_object, delete_dc; tt_metrics metrics; tt_outline outline; };
static int api_of(struct w16_host *h, struct tt_api *a)
{
    if (!h->ops.resolve) return 0;
    a->create_dc = (tt_create_dc)h->ops.resolve(h->cookie, "gdi32.dll", "CreateCompatibleDC");
    a->create_font = (tt_create_font)h->ops.resolve(h->cookie, "gdi32.dll", "CreateFontIndirectA");
    a->select = (tt_select)h->ops.resolve(h->cookie, "gdi32.dll", "SelectObject");
    a->delete_object = (tt_delete)h->ops.resolve(h->cookie, "gdi32.dll", "DeleteObject");
    a->delete_dc = (tt_delete)h->ops.resolve(h->cookie, "gdi32.dll", "DeleteDC");
    a->metrics = (tt_metrics)h->ops.resolve(h->cookie, "gdi32.dll", "GetTextMetricsA");
    a->outline = (tt_outline)h->ops.resolve(h->cookie, "gdi32.dll", "GetGlyphOutlineA");
    return a->create_dc && a->create_font && a->select && a->delete_object && a->delete_dc && a->metrics && a->outline;
}
static const struct tt_mat2 identity = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};
static uint8_t glyph_buffer[TT_GLYPH_MAX];

/* A native DC with the logical font (LOGFONT16, device units) selected, rotated by `rotation` tenths of a degree. */
struct tt_native { uint32_t dc, font, old; struct ui_textmetric tm; };
static uint32_t native_open(struct w16_host *h, const struct tt_api *a, const uint8_t *lf16, int16_t rotation, struct tt_native *n)
{
    struct w16_logfont g; w16_copy(&g, lf16, sizeof(g));
    struct ui_logfont l; w16ui_font32(&g, &l);
    if (rotation) l.escapement = l.orientation = rotation;
    l.out_precision = 7;                                      /* OUT_TT_ONLY_PRECIS: the engine realizes TrueType */
    n->dc = a->create_dc(0);
    if (!n->dc) return 8;
    n->font = a->create_font(&l);
    if (!n->font) { a->delete_dc(n->dc); return 8; }
    n->old = a->select(n->dc, n->font);
    if (!a->metrics(n->dc, &n->tm) || n->tm.height <= 0 || n->tm.height > 2048 || n->tm.ascent < 0 || n->tm.ascent > n->tm.height) {
        a->select(n->dc, n->old); a->delete_object(n->font); a->delete_dc(n->dc); return W16PRN_E_UNSUPPORTED;
    }
    (void)h; return 0;
}
static void native_close(const struct tt_api *a, struct tt_native *n)
{
    if (!n->dc) return;
    a->select(n->dc, n->old); a->delete_object(n->font); a->delete_dc(n->dc); n->dc = 0;
}
static int engine_slot(struct w16_host *h, uint16_t selector)
{
    for (unsigned k = 0; k < W16_PRINT_FONTS; k++) if (h->tt_fonts[k].used && h->tt_fonts[k].selector == selector) return (int)k;
    return -1;
}

/* fx-pointprint c32: dfPoints, dfVertRes, dfHorizRes of the device the font is realized for (its GDIINFO dpLogPixelsX/Y);
 * dfPoints is the em height in points, rounded. No known device: 0. */
static uint32_t device_dpi(struct w16_host *h, uint32_t *dpi_x)
{
    for (unsigned k = 0; k < W16_PRINT_DCS; k++)
        if (h->print_dcs[k].used && h->print_dcs[k].printer) {
            if (dpi_x) *dpi_x = w16prn_gdiinfo(h->print_dcs[k].printer, W16PRN_GI_LOGPIXELSX);
            return w16prn_gdiinfo(h->print_dcs[k].printer, W16PRN_GI_LOGPIXELSY);
        }
    if (dpi_x) *dpi_x = 0;
    return 0;
}
/* c33: an engine font's dfPoints is truncated, 48h * em / dpLogPixelsY, as GDI.EXE's header writer (segment 5, 030Eh-0319h)
 * computes it; GDI's raster realization (c30) keeps the rounded value. */
static void header_resolution(struct w16_host *h, const struct tt_native *n, uint8_t *head, int truncate)
{
    uint32_t dpi_x = 0, dpi_y = device_dpi(h, &dpi_x);
    uint32_t em = n->tm.height > n->tm.internal_leading ? (uint32_t)(n->tm.height - n->tm.internal_leading) : 0;
    p16(head + 2, dpi_y ? (em * 72u + (truncate ? 0u : dpi_y / 2u)) / dpi_y : 0); p16(head + 4, dpi_y); p16(head + 6, dpi_x);
}
/* The FONTINFO of a native font: size only (out NULL) or written into the block at `far` (its first tile holds the header
 * and the table; each glyph lies within one tile, the tiles __AHINCR 8 selectors apart). */
static uint32_t layout(struct w16_host *h, const struct tt_api *a, const struct tt_native *n, const uint8_t *lf16, uint32_t far,
                       int write, int big, uint32_t *bytes)
{
    uint32_t height = (uint32_t)n->tm.height, ascent = (uint32_t)n->tm.ascent;
    uint32_t head_bytes = big ? TT_HEAD : 52u, entry = big ? TT_ENTRY : 4u, limit = big ? TT_FONT_MAX : 0xfff0u;
    uint32_t table = head_bytes + (TT_COUNT + 1u) * entry, name = table, at;
    char face[32]; w16_copy(face, lf16 + 18, 32); face[31] = 0;
    unsigned name_bytes = 0; while (name_bytes < 31 && face[name_bytes]) name_bytes++;
    at = (name + name_bytes + 2u) & ~1u;
    uint32_t bits = at, widest = 0, sum = 0, fixed = 1, first_width = 0;
    uint8_t *head = 0;
    if (write && !(head = w16_host_pointer(h, far, table + name_bytes + 1u, 1))) return 487;
    for (unsigned c = TT_FIRST; c <= TT_LAST + 1u; c++) {
        struct tt_glyphmetrics gm; w16_zero(&gm, sizeof(gm));
        uint32_t w = 0, need = 0;
        if (c <= TT_LAST) {
            need = a->outline(n->dc, c, 1u, &gm, 0, 0, &identity);            /* GGO_BITMAP: the size */
            if (need == 0xffffffffu || need > TT_GLYPH_MAX) return W16PRN_E_UNSUPPORTED;
            w = gm.inc_x > 0 ? (uint32_t)gm.inc_x : 0;
        }
        uint32_t columns = (w + 7u) / 8u, size = columns * height;
        if (big && size && (at & 0xffffu) + size > 0x10000u) at = (at + 0xffffu) & ~0xffffu;
        if (!big && at + size > limit) return W16PRN_E_UNSUPPORTED;      /* a Windows 2.x FONTINFO lives in one segment */
        if (write) {
            uint8_t *e = head + head_bytes + (c - TT_FIRST) * entry;
            p16(e, w);
            if (big) p32(e + 2, at); else p16(e + 2, at);
        }
        if (write && size) {
            /* GGO_BITMAP rows (DWORD-aligned, bit 7 leftmost) into the cell's columns at the glyph's origin. */
            uint32_t got = need ? a->outline(n->dc, c, 1u, &gm, sizeof(glyph_buffer), glyph_buffer, &identity) : 0;
            if (got == 0xffffffffu) return W16PRN_E_UNSUPPORTED;
            uint32_t tile = ((((far >> 16) + (((far & 0xffffu) + at) >> 16) * 8u) & 0xffffu) << 16) | (((far & 0xffffu) + at) & 0xffffu);
            uint8_t *g = w16_host_pointer(h, tile, size, 1);
            if (!g) return 487;
            w16_zero(g, size);
            uint32_t pitch = (gm.black_x + 31u) / 32u * 4u;
            for (uint32_t y = 0; need && y < gm.black_y; y++) {
                int32_t row = (int32_t)ascent - gm.origin_y + (int32_t)y;
                if (row < 0 || row >= (int32_t)height || (y + 1u) * pitch > got) continue;
                for (uint32_t x = 0; x < gm.black_x; x++) {
                    if (!(glyph_buffer[y * pitch + x / 8u] >> (7u - x % 8u) & 1u)) continue;
                    int32_t X = gm.origin_x + (int32_t)x;
                    if (X < 0 || X >= (int32_t)w) continue;               /* outside the raster cell */
                    g[(uint32_t)X / 8u * height + (uint32_t)row] |= (uint8_t)(0x80u >> ((uint32_t)X % 8u));
                }
            }
        }
        if (c <= TT_LAST) {
            at += size; sum += w;
            if (w > widest) widest = w;
            if (c == TT_FIRST) first_width = w;
            else if (w != first_width) fixed = 0;
        }
    }
    uint32_t total = at + 2u;
    *bytes = total;
    if (total > limit) return W16PRN_E_UNSUPPORTED;
    if (!write) return 0;
    /* FONTINFO (DDK; brute.c has the offsets). dfType 0: a raster font, its high byte the driver's. */
    w16_zero(head, head_bytes);
    struct w16_logfont g; w16_copy(&g, lf16, sizeof(g));
    header_resolution(h, n, head, 0);
    p16(head + 8, ascent); p16(head + 10, (uint32_t)n->tm.internal_leading); p16(head + 12, (uint32_t)n->tm.external_leading);
    head[14] = n->tm.italic ? 1 : 0; head[15] = g.underline ? 1 : 0; head[16] = g.strikeout ? 1 : 0;
    p16(head + 17, (uint32_t)n->tm.weight); head[19] = n->tm.charset;
    p16(head + 20, fixed ? first_width : 0); p16(head + 22, height);
    head[24] = (uint8_t)((n->tm.pitch & 0xf0u) | (fixed ? 0u : 1u));
    p16(head + 25, sum / TT_COUNT); p16(head + 27, widest);
    head[29] = (uint8_t)TT_FIRST; head[30] = (uint8_t)TT_LAST; head[31] = (uint8_t)('?' - TT_FIRST); head[32] = ' ' - TT_FIRST;
    p16(head + 33, (sum + 15u) / 16u * 2u);
    p32(head + 39, far + name); p32(head + 43, far); p32(head + 47, bits);
    if (big) p32(head + 52, fixed ? 1u : 2u);                              /* DFF_FIXED, DFF_PROPORTIONAL */
    w16_copy(head + name, face, name_bytes); head[name + name_bytes] = 0;
    return 0;
}
/* The TEXTXFORM GDI gives back for an engine font (DDK, TEXTXFORM; packed, 19 bytes): the realized size and attributes; the
 * italic is in the glyphs, so nothing is left to simulate (txfAccelerator without TC_IA_ABLE), no overhang. */
static void engine_xform(struct w16_host *h, uint32_t far, const struct tt_native *n, const uint8_t *lf16)
{
    uint8_t *x = far ? w16_host_pointer(h, far, 19, 1) : 0;
    if (!x) return;
    struct w16_logfont g; w16_copy(&g, lf16, sizeof(g));
    w16_zero(x, 19);
    p16(x, (uint32_t)n->tm.height); p16(x + 2, (uint32_t)n->tm.average_width); p16(x + 4, (uint32_t)g.escapement);
    p16(x + 6, (uint32_t)g.orientation); p16(x + 8, (uint32_t)n->tm.weight);
    /* An italic request the rasterizer answered with an upright face is left to GDI's simulation (brute.c text), as for GDI's
     * raster faces: TC_IA_ABLE and the sheared overhang. */
    int simulate = g.italic && !n->tm.italic;
    x[10] = g.italic ? 1 : 0; x[11] = g.underline ? 1 : 0; x[12] = g.strikeout ? 1 : 0; x[13] = 7; x[14] = g.clip_precision;
    p16(x + 15, (simulate ? 0x0400u : 0) | (g.underline ? 0x0800u : 0) | (g.strikeout ? 0x1000u : 0));   /* TC_IA/UA/SO_ABLE */
    p16(x + 17, simulate && n->tm.height > 0 ? (uint32_t)(n->tm.height - 1) / 2u : 0);
}
static uint32_t realize(struct w16_host *h, const uint8_t *lf16, uint32_t xform, uint32_t font, int big, int engine, uint32_t *answer);
static unsigned engine_glyphs(struct w16_host *h, uint32_t dc, unsigned *break_glyph);   /* c34: below the outline reader */
/* c34: dpCaps1 of the device the font is realized for (its GDIINFO, 5Eh); no known device: 0. */
static uint32_t device_caps1(struct w16_host *h)
{
    for (unsigned k = 0; k < W16_PRINT_DCS; k++)
        if (h->print_dcs[k].used && h->print_dcs[k].printer) return w16prn_gdiinfo(h->print_dcs[k].printer, W16PRN_GI_CAPS1);
    return 0;
}
uint32_t w16_tt_realize(struct w16_host *h, const uint8_t *lf16, uint32_t xform, uint32_t font, int big, uint32_t *answer)
{ return realize(h, lf16, xform, font, big, 0, answer); }
/* fx-pointprint c32: the engine font a driver realizes (GDI.302 EngineRealizeFont, GDI.315 EngineRealizeFontExt) is what
 * Windows 98 SE's GDI.EXE makes it (segment 5 of GDI.EXE, export 315 at 0C6Bh and 302 at 0E0Ah, decoded with objdump -m
 * i8086): with lpFont NULL the answer is the constant 0D3h, 211 bytes, whatever the size; the FONTINFO it fills has dfType's
 * low byte ORed with 3 and holds no character table and no glyphs. GDI keeps the realized font: the widths come from
 * EngineGetCharWidth/EngineGetCharWidthStr, the glyphs from EngineGetGlyphBmp (bitmap or outline), and GDI's own text
 * functions draw it through the engine. (Windows 98 SE's PSCRIPT.DRV allocates the size from AX alone: the bitmap-carrying
 * FONTINFO of c30 overflowed its block at 400 pixels.) Here the header is the Windows 3.x one (82 bytes) and the face name
 * follows it; the widths stay in the engine's slot. */
/* fx-pointprint c33: GDI's private part of the engine FONTINFO (Windows 98 SE GDI.EXE segment 5: the realization body at 0476h
 * and its header writer at 02F4h; decoded with objdump -m i8086 and an NE relocation walker). After the zeroed 0ABh-byte
 * block GDI writes, past the Windows 3.x header fields:
 *   34h  the underline's offset from the cell top: dfAscent - MulDiv(underline position, ppem, em square) (0721h-0774h)
 *   36h  the underline thickness, MulDiv(.., ppem, em square), at least 1
 *   38h  the strikeout's offset from the cell top: dfAscent - MulDiv(strikeout position, ..)
 *   3Ah  the strikeout thickness, at least 1
 *   3Ch  GDI's index of the font file (GDI-private: GDI.315 reads it to append the face names)
 *   3Eh  the em square in font design units (06F1h; the word GDI reads from its font record)
 *   48h  lfEscapement mod 3600, 4Ah lfOrientation mod 3600 (0702h, 0706h)
 *   4Ch  the horizontal scale, 100h for an unscaled width (070Ah; GDI.315 answers bit 1 when it is not 100h)
 *   4Eh  the em height in pixels (070Eh)
 * The em square is what GDI.308 GetOutlineTextMetrics divides by: it scales every font-unit metric of its record as
 * MulDiv(v, FONTINFO[4Eh], FONTINFO[3Eh]) (GDI.EXE segment 13, 09B1h-09BFh and 0ADAh), so 3Eh is the font's unitsPerEm
 * ('head', TrueType reference). Windows 98 SE's PSCRIPT.DRV copies FONTINFO[3Eh] into its download record (segment 6,
 * 15EEh-15F5h) and prints it as the em scale of its Type 1 header ("%d %d %ld %d /%s Type1Hdr", segment 11, 38A1h-38C1h).
 * The record's underline pair is post.underlinePosition/underlineThickness and its strikeout pair OS/2.yStrikeoutSize/
 * yStrikeoutPosition (the order of the record's words and GDI's fallbacks: position twice the thickness below the baseline).
 * dfFace is an offset from the FONTINFO's start, 83h, as GDI writes it (0650h-0656h, and GDI.315 at 0D95h adds it to the
 * block's address), so the block stays valid where the driver copies it; the face is followed by the font's own face name
 * (GDI.315, 0DA4h-0DB9h), each at most 28h bytes, the end of the 0D3h bytes. */
#define TT_ENGINE_FACE 0x83u
static int32_t mul_div(int32_t a, int32_t b, int32_t c)         /* Windows MulDiv: rounded half away from zero */
{
    if (!c) return -1;
    int negative = (a < 0) != (b < 0); if (c < 0) { negative = !negative; c = -c; }
    uint32_t ua = (uint32_t)(a < 0 ? -a : a), ub = (uint32_t)(b < 0 ? -b : b), uc = (uint32_t)c;
    uint32_t q = ua / uc * ub, r = ua % uc * ub;                         /* a*b/c without 64-bit division */
    q += r / uc; r %= uc;
    if (r * 2u >= uc) q++;
    return negative ? -(int32_t)q : (int32_t)q;
}
static void engine_private(struct w16_host *h, const struct tt_native *n, const uint8_t *lf16, uint8_t *head)
{
    tt_font_data data = h->ops.resolve ? (tt_font_data)h->ops.resolve(h->cookie, "gdi32.dll", "GetFontData") : 0;
    uint8_t t[54], post[12], os2[30];
    int32_t ppem = n->tm.height - n->tm.internal_leading, ascent = n->tm.ascent, upem = 0;
    if (data && data(n->dc, TT_TAG('h', 'e', 'a', 'd'), 0, t, 54) == 54) upem = (int32_t)(t[18] << 8 | t[19]);
    if (upem < 16 || upem > 16384) upem = 0;                        /* no TrueType 'head': no em square */
    int32_t ul_pos = 0, ul_size = 0, so_pos = 0, so_size = 0;
    if (upem && ppem > 0) {
        if (data(n->dc, TT_TAG('p', 'o', 's', 't'), 0, post, 12) == 12) {
            ul_pos = mul_div((int16_t)(post[8] << 8 | post[9]), ppem, upem); ul_size = mul_div((int16_t)(post[10] << 8 | post[11]), ppem, upem);
        }
        if (data(n->dc, TT_TAG('O', 'S', '/', '2'), 0, os2, 30) == 30) {
            so_size = mul_div((int16_t)(os2[26] << 8 | os2[27]), ppem, upem); so_pos = mul_div((int16_t)(os2[28] << 8 | os2[29]), ppem, upem);
        }
    }
    p16(head + 0x34, (uint32_t)(ascent - ul_pos)); p16(head + 0x36, (uint32_t)(ul_size ? ul_size : 1));
    p16(head + 0x38, (uint32_t)(ascent - so_pos)); p16(head + 0x3a, (uint32_t)(so_size ? so_size : 1));
    p16(head + 0x3e, (uint32_t)upem);
    struct w16_logfont g; w16_copy(&g, lf16, sizeof(g));
    int32_t e = g.escapement % 3600, o = g.orientation % 3600;
    p16(head + 0x48, (uint32_t)(e < 0 ? e + 3600 : e)); p16(head + 0x4a, (uint32_t)(o < 0 ? o + 3600 : o));
    p16(head + 0x4c, 0x100u); p16(head + 0x4e, (uint32_t)(ppem > 0 ? ppem : 0));
}
/* fx-pointprint c34: Windows 98's glyph-index engine fonts (lead decision c34 1; Windows 98 SE GDI.EXE, decoded with objdump -m
 * i8086: the realization at segment 5 02F4h/0476h, GDI.315 at 0C6Bh, the helpers of segment 1 at 3A33h/3A86h, GDI.303/299 at
 * segment 5 102Eh, GDI.316 at 111Ah, GDI.317 at segment 13 0054h, the text path at segment 5 1C0Dh). GDI realizes every engine
 * font as a glyph-index font: dfType 20h | 3, the word at 1Dh (dfFirstChar/dfLastChar) the font's glyph count (07EDh), the
 * word at 1Fh (dfDefaultChar/dfBreakChar) the glyph of the break character (07E9h: the charset range's first character plus
 * its break offset, looked up in GDI's character-to-glyph table), and the dword at 52h the charset's character range
 * (03CFh: GDI's per-charset RCDATA tables, the default 0100FF1Fh: first 1Fh, last FFh, default +0, break +1, which is the
 * ANSI one; GDI.EXE carries tables for charsets 161, 162, 177, 178, 186, 204 and 238 only). Byte 33h bit 2 says the driver
 * takes glyph indices: GDI sets it when the device's GDIINFO dpCaps1 has C1_GLYPH_INDEX (0100h; Wine 10.0 include/wingdi.h)
 * (04FEh-0505h), unless GDI.315's flags word has bit 0, which clears that capability for the call (0D04h-0D0Eh). Before
 * GDI.315 returns (0DF0h, segment 1 3A33h) a font without bit 2 is turned into its character form for the driver: 20h
 * cleared and the dwords at 1Dh and 52h swapped, so the driver sees dfType 3 and the range 1Fh-FFh; GDI's own engine calls
 * turn it back for their duration (3A86h). So a driver sees either
 *   glyph form (bit 2):  dfType 23h, 1Dh glyph count, 1Fh break glyph, 52h the character range, 33h bit 2;
 *   character form:      dfType 03h, 1Dh first 1Fh, last FFh, default 0, break 1, 52h glyph count, 54h break glyph.
 * In the glyph form GDI.303/299 (one entry point) and GDI.305/317 take glyph indices, GDI.316 a string of glyph WORDs, and
 * GDI's text output gives the driver glyph indices with ETO_GLYPH_INDEX (prndrv.c text_out); in the character form they take
 * character codes, which GDI maps through its table. A font without TrueType glyph tables (no 'maxp') has no glyph count:
 * it stays in the character form. The other bits of byte 33h (GDI's own realizations and packed-glyph devices) are GDI's
 * and stay 0. */
static uint32_t engine_font(struct w16_host *h, const struct tt_api *a, const struct tt_native *n, const uint8_t *lf16, uint32_t far,
                            uint16_t widths[TT_COUNT], int glyph_capable, uint16_t info[4])
{
    uint32_t height = (uint32_t)n->tm.height, ascent = (uint32_t)n->tm.ascent, widest = 0, sum = 0, fixed = 1, first_width = 0;
    for (unsigned c = TT_FIRST; c <= TT_LAST; c++) {
        struct tt_glyphmetrics gm; w16_zero(&gm, sizeof(gm));
        if (a->outline(n->dc, c, 1u, &gm, 0, 0, &identity) == 0xffffffffu) return W16PRN_E_UNSUPPORTED;
        uint32_t w = gm.inc_x > 0 ? (uint32_t)gm.inc_x : 0;
        widths[c - TT_FIRST] = (uint16_t)w; sum += w;
        if (w > widest) widest = w;
        if (c == TT_FIRST) first_width = w; else if (w != first_width) fixed = 0;
    }
    /* c34: the glyph count and the break glyph; the default character's advance; the form */
    unsigned break_glyph = 0, glyphs = engine_glyphs(h, n->dc, &break_glyph);
    struct tt_glyphmetrics dm; w16_zero(&dm, sizeof(dm));
    uint32_t default_width = a->outline(n->dc, TT_ENGINE_DEFAULT, 1u, &dm, 0, 0, &identity) == 0xffffffffu || dm.inc_x < 0 ? 0 : (uint32_t)dm.inc_x;
    int glyph_mode = glyph_capable && glyphs;
    info[0] = (uint16_t)glyph_mode; info[1] = (uint16_t)glyphs; info[2] = (uint16_t)break_glyph; info[3] = (uint16_t)default_width;
    if (!far) return 0;
    uint8_t *head = w16_host_pointer(h, far, TT_ENGINE_INFO, 1);
    if (!head) return 487;
    char face[32]; w16_copy(face, lf16 + 18, 32); face[31] = 0;
    unsigned name_bytes = 0; while (name_bytes < 31 && face[name_bytes]) name_bytes++;
    w16_zero(head, TT_ENGINE_INFO);
    struct w16_logfont g; w16_copy(&g, lf16, sizeof(g));
    head[0] = glyph_mode ? 0x23 : 3;                                      /* dfType |= 3: an engine font; c34: 20h, the glyph form */
    header_resolution(h, n, head, 1);
    p16(head + 8, ascent); p16(head + 10, (uint32_t)n->tm.internal_leading); p16(head + 12, (uint32_t)n->tm.external_leading);
    head[14] = n->tm.italic ? 1 : 0; head[15] = g.underline ? 1 : 0; head[16] = g.strikeout ? 1 : 0;
    p16(head + 17, (uint32_t)n->tm.weight); head[19] = n->tm.charset;
    p16(head + 20, fixed ? first_width : 0); p16(head + 22, height);
    head[24] = (uint8_t)((n->tm.pitch & 0xf0u) | (fixed ? 0u : 1u));
    p16(head + 25, sum / TT_COUNT); p16(head + 27, widest);
    if (glyph_mode) { p16(head + 29, glyphs); p16(head + 31, break_glyph); p32(head + 0x52, TT_ENGINE_RANGE); head[0x33] = 4; }   /* c34 */
    else { p32(head + 29, TT_ENGINE_RANGE); p16(head + 0x52, glyphs); p16(head + 0x54, break_glyph); }
    /* c33: dfFace relative (83h), the face then the realized font's own face name; dfDevice, dfBitsPointer, dfBitsOffset 0;
     * from 34h on GDI's private fields (engine_private), not the Windows 3.x dfFlags/dfAspace... of a raster FONTINFO */
    p32(head + 39, TT_ENGINE_FACE);
    (void)far; (void)fixed;
    w16_copy(head + TT_ENGINE_FACE, face, name_bytes); head[TT_ENGINE_FACE + name_bytes] = 0;
    char real[40]; unsigned real_bytes = 0;
    typedef int (W32API *tt_face)(uint32_t, int, char *);
    tt_face text_face = h->ops.resolve ? (tt_face)h->ops.resolve(h->cookie, "gdi32.dll", "GetTextFaceA") : 0;
    if (text_face && text_face(n->dc, (int)sizeof(real), real) > 0) { real[sizeof(real) - 1] = 0; while (real_bytes < 39 && real[real_bytes]) real_bytes++; }
    if (!real_bytes) { w16_copy(real, face, name_bytes); real_bytes = name_bytes; }
    w16_copy(head + TT_ENGINE_FACE + name_bytes + 1, real, real_bytes); head[TT_ENGINE_FACE + name_bytes + 1 + real_bytes] = 0;
    engine_private(h, n, lf16, head);
    return 0;
}
static uint32_t realize(struct w16_host *h, const uint8_t *lf16, uint32_t xform, uint32_t font, int big, int engine, uint32_t *answer)
{
    struct tt_api a; struct tt_native n; uint32_t bytes = 0, e;
    static uint16_t widths[TT_COUNT];
    uint16_t info[4] = {0};                                         /* c34: form, glyph count, break glyph, default width */
    *answer = 0;
    if (!lf16 || !api_of(h, &a)) return 0;                        /* no rasterizer: 0, the driver does not realize it */
    if ((e = native_open(h, &a, lf16, 0, &n))) return e == 8 ? 8 : 0;
    e = engine ? engine_font(h, &a, &n, lf16, 0, widths, engine == 2, info) : layout(h, &a, &n, lf16, 0, 0, big, &bytes);
    if (e || !font) {
        native_close(&a, &n);
        if (!e) *answer = engine ? TT_ENGINE_INFO : bytes;
        return e == W16PRN_E_UNSUPPORTED ? 0 : e;
    }
    int slot = -1, fslot = -1;
    for (unsigned k = 0; k < W16_PRINT_FONTS; k++) {
        if (slot < 0 && !h->tt_fonts[k].used) slot = (int)k;
        if (fslot < 0 && !h->print_fonts[k].used) fslot = (int)k;
    }
    if (slot < 0 || fslot < 0 || engine_slot(h, (uint16_t)(font >> 16)) >= 0 || (!engine && (font & 0xffffu))) { native_close(&a, &n); return 0; }
    e = engine ? engine_font(h, &a, &n, lf16, font, widths, engine == 2, info) : layout(h, &a, &n, lf16, font, 1, big, &bytes);
    if (e) { native_close(&a, &n); return e == W16PRN_E_UNSUPPORTED || e == 487 ? 0 : e; }
    engine_xform(h, xform, &n, lf16);
    native_close(&a, &n);
    h->tt_fonts[slot].used = 1; h->tt_fonts[slot].selector = (uint16_t)(font >> 16); h->tt_fonts[slot].rotation = 0;
    h->tt_fonts[slot].engine = (uint8_t)(engine != 0); h->tt_fonts[slot].font = font;
    h->tt_fonts[slot].glyph_mode = (uint8_t)info[0]; h->tt_fonts[slot].glyphs = info[1];     /* c34 */
    h->tt_fonts[slot].break_glyph = info[2]; h->tt_fonts[slot].default_width = info[3];
    if (engine) w16_copy(h->tt_fonts[slot].widths, widths, sizeof(widths));
    w16_copy(h->tt_fonts[slot].logfont, lf16, sizeof(h->tt_fonts[slot].logfont));
    h->tt_last = (uint8_t)(slot + 1);
    h->print_fonts[fslot].used = 1; h->print_fonts[fslot].selector = (uint16_t)(font >> 16); h->print_fonts[fslot].big = (uint8_t)(big != 0);
    *answer = 1; return 0;
}
void w16_tt_release(struct w16_host *h, uint16_t selector)
{
    int k = engine_slot(h, selector);
    if (k < 0) return;
    h->tt_fonts[k].used = 0;
    if (h->tt_last == k + 1) h->tt_last = 0;
    for (unsigned j = 0; j < W16_PRINT_FONTS; j++) if (h->print_fonts[j].used && h->print_fonts[j].selector == selector) h->print_fonts[j].used = 0;
}
int w16_tt_is_engine(struct w16_host *h, uint16_t selector) { return engine_slot(h, selector) >= 0; }
/* fx-pointprint c32: the advance of character c (the default character outside 32-255) of an engine font a driver realized:
 * 1 with *width, 0 when the font is not one (a raster FONTINFO keeps its own table). */
int w16_tt_width(struct w16_host *h, uint16_t selector, unsigned c, uint16_t *width)
{
    int k = engine_slot(h, selector);
    if (k < 0 || !h->tt_fonts[k].engine) return 0;
    /* c34: outside 20h-FFh the default character 1Fh, as GDI.EXE's character range gives it */
    *width = c < TT_FIRST || c > TT_LAST ? h->tt_fonts[k].default_width : h->tt_fonts[k].widths[c - TT_FIRST]; return 1;
}
/* fx-pointprint c34: an engine font in the glyph form (FONTINFO byte 33h bit 2): 1 when it is one. */
int w16_tt_glyph_mode(struct w16_host *h, uint16_t selector)
{
    int k = engine_slot(h, selector);
    return k >= 0 && h->tt_fonts[k].engine && h->tt_fonts[k].glyph_mode;
}
/* fx-pointprint c34: the advance of glyph g of an engine font (a glyph past the font's count is glyph 0, as GDI.303 fills
 * the widths past it with glyph 0's); 1 with *width (0 on a rasterizer failure), 0 when it is no engine font. */
int w16_tt_glyph_width(struct w16_host *h, uint16_t selector, unsigned g, uint16_t *width)
{
    int k = engine_slot(h, selector);
    if (k < 0 || !h->tt_fonts[k].engine) return 0;
    struct tt_api a; struct tt_native n; struct tt_glyphmetrics gm; w16_zero(&gm, sizeof(gm));
    *width = 0;
    if (g >= h->tt_fonts[k].glyphs) g = 0;
    if (!api_of(h, &a) || native_open(h, &a, h->tt_fonts[k].logfont, 0, &n)) return 1;
    if (a.outline(n.dc, g, 1u | TT_GGO_GLYPH, &gm, 0, 0, &identity) != 0xffffffffu && gm.inc_x > 0) *width = (uint16_t)gm.inc_x;
    native_close(&a, &n); return 1;
}
/* fx-pointprint c32: the glyph of character c of an engine font a driver realized (no glyphs in its FONTINFO), in the
 * raster font's column layout (8-pixel columns of `height` rows, bit 7 leftmost, the ink at its origin below `ascent`, ink
 * outside the cell clipped), for GDI's own text functions (brute.c, dibeng.c). 1 with *columns set (0 on a failure), 0 when
 * the font keeps its glyphs in the FONTINFO. The buffer is the engine's and lasts until the next call. */
static uint8_t column_buffer[TT_GLYPH_MAX];
static int columns_of(struct w16_host *h, uint16_t selector, unsigned c, unsigned format, uint16_t width, uint16_t height,
                      uint16_t ascent, const uint8_t **columns);
int w16_tt_columns(struct w16_host *h, uint16_t selector, unsigned c, uint16_t width, uint16_t height, uint16_t ascent,
                   const uint8_t **columns)
{ return columns_of(h, selector, c, 1u, width, height, ascent, columns); }
/* fx-pointprint c34: the same for glyph g (GetGlyphOutline GGO_GLYPH_INDEX), a glyph past the font's count being glyph 0. */
int w16_tt_glyph_columns(struct w16_host *h, uint16_t selector, unsigned g, uint16_t width, uint16_t height, uint16_t ascent,
                         const uint8_t **columns)
{
    int k = engine_slot(h, selector);
    if (k >= 0 && g >= h->tt_fonts[k].glyphs) g = 0;
    return columns_of(h, selector, g, 1u | TT_GGO_GLYPH, width, height, ascent, columns);
}
static int columns_of(struct w16_host *h, uint16_t selector, unsigned c, unsigned format, uint16_t width, uint16_t height,
                      uint16_t ascent, const uint8_t **columns)
{
    int k = engine_slot(h, selector);
    if (k < 0 || !h->tt_fonts[k].engine) return 0;
    *columns = 0;
    struct tt_api a; struct tt_native n;
    uint32_t size = (width + 7u) / 8u * height;
    if (size > sizeof(column_buffer) || !api_of(h, &a) || native_open(h, &a, h->tt_fonts[k].logfont, 0, &n)) return 1;
    w16_zero(column_buffer, size ? size : 1u);
    struct tt_glyphmetrics gm; w16_zero(&gm, sizeof(gm));
    uint32_t need = a.outline(n.dc, c, format, &gm, 0, 0, &identity);
    uint32_t got = need && need <= TT_GLYPH_MAX ? a.outline(n.dc, c, format, &gm, sizeof(glyph_buffer), glyph_buffer, &identity) : 0;
    native_close(&a, &n);
    if (need == 0xffffffffu || need > TT_GLYPH_MAX || got == 0xffffffffu) return 1;
    uint32_t pitch = (gm.black_x + 31u) / 32u * 4u;
    for (uint32_t y = 0; got && y < gm.black_y; y++) {
        int32_t row = (int32_t)ascent - gm.origin_y + (int32_t)y;
        if (row < 0 || row >= (int32_t)height || (y + 1u) * pitch > got) continue;
        for (uint32_t x = 0; x < gm.black_x; x++) {
            if (!(glyph_buffer[y * pitch + x / 8u] >> (7u - x % 8u) & 1u)) continue;
            int32_t X = gm.origin_x + (int32_t)x;
            if (X < 0 || X >= (int32_t)width) continue;
            column_buffer[(uint32_t)X / 8u * height + (uint32_t)row] |= (uint8_t)(0x80u >> ((uint32_t)X % 8u));
        }
    }
    *columns = column_buffer; return 1;
}

/* GDI.300-305: arguments in Pascal order are on the stack last first; raw holds them as brute.c reads them (the first
 * argument at the highest offset). */
static uint32_t enumerate(struct w16_host *h, unsigned task, uint32_t name, uint32_t callback, uint32_t data)
{
    static const char *const faces[] = {"Arial", "Times New Roman", "Courier New"};   /* sdk/win32/gdi32/font.c's TrueType faces */
    struct tt_api a;
    if (!callback || !api_of(h, &a)) return 1;
    char wanted[32]; wanted[0] = 0;
    if (name) {
        const uint8_t *s = w16_host_pointer(h, name, 1, 0); unsigned k = 0;
        while (s && k < 31) { s = w16_host_pointer(h, name + k, 1, 0); if (!s || !*s) break; wanted[k++] = (char)*s; }
        wanted[k] = 0;
    }
    uint16_t handle; uint32_t e = w16_global_alloc(&h->globals, 0, 96, h->tasks[task].handle, &handle);
    if (e) return 0;
    uint32_t far = (uint32_t)W16_GLOBAL_SELECTOR_OF(handle) << 16, answer = 1;
    for (unsigned f = 0; f < 3 && answer; f++) {
        unsigned k = 0;
        if (wanted[0]) { while (faces[f][k] && wanted[k] && (faces[f][k] | 32) == (wanted[k] | 32)) k++; if (faces[f][k] || wanted[k]) continue; }
        uint8_t lf[50]; w16_zero(lf, sizeof(lf)); p16(lf + 8, 400); lf[13] = 0; lf[17] = f == 2 ? 0x31 : f == 1 ? 0x12 : 0x22;
        for (k = 0; faces[f][k]; k++) lf[18 + k] = (uint8_t)faces[f][k];
        struct tt_native n;
        if (native_open(h, &a, lf, 0, &n)) continue;
        struct w16_textmetric tm; w16ui_metric16(&n.tm, &tm);
        native_close(&a, &n);
        p16(lf, (uint32_t)tm.height);
        uint8_t *o = w16_global_pointer(&h->globals, handle, 0); if (!o) break;
        w16_copy(o, lf, 50); w16_copy(o + 50, &tm, sizeof(tm));
        uint8_t block[14]; p32(block, data); p16(block + 4, 1u); p32(block + 6, far + 50); p32(block + 10, far);   /* RASTER_FONTTYPE */
        uint32_t dx_ax = 0;
        if (w16_host_far_call(h, task, callback, block, sizeof(block), &dx_ax)) { answer = 0; break; }
        answer = dx_ax & 0xffffu;
    }
    if (!h->dying) (void)w16_global_free(&h->globals, handle);
    return answer;
}

/* ------------------------------------------------------------------ fx-pointprint c32: FD_QUERY_OUTLINE */
/* EngineGetGlyphBmp/EngineGetGlyphBmpExt wQueryType 2. Windows 98 SE's PSCRIPT.DRV downloads a TrueType face as a Type 1 font
 * above its bitmap threshold by asking each glyph's outline this way (its four GDI.317 call sites: query 2 with a NULL buffer
 * for the size, then into a buffer of that size; the BITMAPMETRICS filled by the same call). The layout is the one its parser
 * reads (segment 11 of PSCRIPT.DRV, decoded with objdump -m i8086): the records of GetGlyphOutline GGO_NATIVE (Win32 SDK,
 * TTPOLYGONHEADER { DWORD cb; DWORD dwType = TT_POLYGON_TYPE 24; POINTFX pfxStart; } followed by TTPOLYCURVE { WORD wType
 * (TT_PRIM_LINE 1, TT_PRIM_QSPLINE 2); WORD cpfx; POINTFX apfx[cpfx]; } up to cb), coordinates FIXED 16.16 in device units,
 * y up, relative to the character origin. PSCRIPT moves to pfxStart - pfxOrigin after "sbw pfxOrigin pfxCharInc", so the
 * outline's metrics are self-consistent with pfxOrigin (0, 0), the character origin; pfxCharInc is GDI's advance (the
 * engine's widths), sizlExtent the outline's box.
 * CiukiOS's gdi32 rasterizes and does not give GGO_NATIVE, so the engine reads the outline as GDI's TrueType engine does,
 * from the font file itself, through gdi32 GetFontData (Apple/Microsoft TrueType reference: 'cmap' format 4 (3,1), or (3,0)
 * at U+F000 + the code for a symbol font; 'head' unitsPerEm and indexToLocFormat; 'loca'; 'glyf' simple and composite
 * glyphs), unhinted, scaled to the realized size (pixels per em: the cell height less the internal leading). The ANSI code
 * is Windows-1252, as gdi32 GetGlyphOutlineA maps it. Every read is bounded; a malformed table answers GDI_ERROR. */
#define TT_POINTS 2048u
#define TT_CONTOURS 256u
#define TT_TABLE_MAX 0x10000u
static uint16_t b16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t b32(const uint8_t *p) { return (uint32_t)b16(p) << 16 | b16(p + 2); }
struct tt_outline_state {
    tt_font_data data; uint32_t dc;
    int32_t x[TT_POINTS], y[TT_POINTS]; uint8_t on[TT_POINTS]; uint16_t ends[TT_CONTOURS];
    unsigned points, contours, upem, long_loca, glyphs;
    uint8_t table[TT_TABLE_MAX];
};
static struct tt_outline_state outline_state;
static int tt_read(struct tt_outline_state *o, uint32_t tag, uint32_t offset, void *out, uint32_t n)
{ return n && o->data(o->dc, tag, offset, out, n) == n; }
/* c34: the character map is loaded once (into o->table) for many lookups: its length (0: none usable) and whether it is a
 * symbol font's. */
static uint32_t cmap_load(struct tt_outline_state *o, int *symbol_font)
{
    uint8_t head[4], rec[8];
    *symbol_font = 0;
    if (!tt_read(o, TT_TAG('c', 'm', 'a', 'p'), 0, head, 4)) return 0;
    unsigned count = b16(head + 2); uint32_t sub = 0, symbol = 0;
    for (unsigned k = 0; k < count && k < 64; k++) {
        if (!tt_read(o, TT_TAG('c', 'm', 'a', 'p'), 4 + 8 * k, rec, 8) || b16(rec) != 3) continue;
        if (b16(rec + 2) == 1) { sub = b32(rec + 4); symbol = 0; break; }
        if (b16(rec + 2) == 0 && !sub) { sub = b32(rec + 4); symbol = 1; }
    }
    if (!sub || !tt_read(o, TT_TAG('c', 'm', 'a', 'p'), sub, rec, 4) || b16(rec) != 4) return 0;
    uint32_t length = b16(rec + 2);
    if (length < 16 || length > TT_TABLE_MAX || !tt_read(o, TT_TAG('c', 'm', 'a', 'p'), sub, o->table, length)) return 0;
    *symbol_font = (int)symbol;
    return length;
}
static unsigned cmap_lookup(const struct tt_outline_state *o, uint32_t length, int symbol, unsigned ansi)
{
    static const uint16_t high[32] = {0x20ac, 0, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017d, 0,
                                      0, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0, 0x017e, 0x0178};
    unsigned code = symbol ? 0xf000u + ansi : ansi >= 0x80 && ansi < 0xa0 ? high[ansi - 0x80] : ansi;
    unsigned segments = b16(o->table + 6) / 2u;
    if (!code || 16u + 8u * segments > length) return 0;
    const uint8_t *end = o->table + 14, *start = end + 2 * segments + 2, *delta = start + 2 * segments, *range = delta + 2 * segments;
    for (unsigned k = 0; k < segments; k++) {
        if (code > b16(end + 2 * k)) continue;
        if (code < b16(start + 2 * k)) return 0;
        unsigned r = b16(range + 2 * k), g;
        if (!r) g = (code + b16(delta + 2 * k)) & 0xffffu;
        else {
            uint32_t at = (uint32_t)(range + 2 * k - o->table) + r + 2u * (code - b16(start + 2 * k));
            if (at + 2 > length) return 0;
            g = b16(o->table + at); if (g) g = (g + b16(delta + 2 * k)) & 0xffffu;
        }
        return g < o->glyphs ? g : 0;
    }
    return 0;
}
static unsigned glyph_index_of(struct tt_outline_state *o, unsigned ansi)
{
    int symbol; uint32_t length = cmap_load(o, &symbol);
    return length ? cmap_lookup(o, length, symbol, ansi) : 0;
}
/* c34: the font's glyph count ('maxp' numGlyphs; 0 without TrueType tables) and the glyph of its break character, the space
 * (GDI.EXE: the charset range's first character 1Fh plus its break offset 1), for the engine FONTINFO. */
static unsigned engine_glyphs(struct w16_host *h, uint32_t dc, unsigned *break_glyph)
{
    struct tt_outline_state *o = &outline_state; uint8_t maxp[6];
    *break_glyph = 0;
    o->data = h->ops.resolve ? (tt_font_data)h->ops.resolve(h->cookie, "gdi32.dll", "GetFontData") : 0;
    if (!o->data) return 0;
    o->dc = dc;
    if (!tt_read(o, TT_TAG('m', 'a', 'x', 'p'), 0, maxp, 6)) return 0;
    o->glyphs = b16(maxp + 4);
    if (o->glyphs) *break_glyph = glyph_index_of(o, (TT_ENGINE_RANGE & 0xffu) + (TT_ENGINE_RANGE >> 24));
    return o->glyphs;
}
/* Glyph g's points, appended (composites: their components moved and scaled, 2.14 factors, depth bounded). */
static int glyph_points(struct tt_outline_state *o, unsigned g, int depth, const int32_t m[6])
{
    uint8_t loca[8]; uint32_t from, to;
    if (depth > 4 || g >= o->glyphs) return 0;
    if (o->long_loca) { if (!tt_read(o, TT_TAG('l', 'o', 'c', 'a'), 4 * g, loca, 8)) return 0; from = b32(loca); to = b32(loca + 4); }
    else { if (!tt_read(o, TT_TAG('l', 'o', 'c', 'a'), 2 * g, loca, 4)) return 0; from = 2u * b16(loca); to = 2u * b16(loca + 2); }
    if (to < from || to - from > TT_TABLE_MAX) return 0;
    if (to == from) return 1;                                         /* an empty glyph (the space) */
    uint32_t size = to - from;
    if (size < 10 || !tt_read(o, TT_TAG('g', 'l', 'y', 'f'), from, o->table, size)) return 0;
    int16_t contours = (int16_t)b16(o->table);
    if (contours >= 0) {
        unsigned n = (unsigned)contours, at = 10;
        if (o->contours + n > TT_CONTOURS || at + 2 * n + 2 > size) return 0;
        unsigned points = n ? b16(o->table + at + 2 * (n - 1)) + 1u : 0, base = o->points;
        for (unsigned k = 0; k < n; k++) {
            unsigned e = b16(o->table + at + 2 * k);
            if (e >= points || (k && e <= b16(o->table + at + 2 * (k - 1)))) return 0;
            o->ends[o->contours + k] = (uint16_t)(base + e);
        }
        at += 2 * n; at += 2u + b16(o->table + at);                  /* the instructions */
        if (base + points > TT_POINTS || at > size) return 0;
        uint8_t *flags = o->on + base;
        for (unsigned k = 0; k < points;) {
            if (at >= size) return 0;
            uint8_t f = o->table[at++]; unsigned repeat = 0;
            if (f & 8) { if (at >= size) return 0; repeat = o->table[at++]; }
            for (unsigned r = 0; r <= repeat; r++) { if (k >= points) return 0; flags[k++] = f; }
        }
        int32_t v = 0;
        for (unsigned k = 0; k < points; k++) {                         /* x: short (bit 1, sign bit 4) or same (bit 4) */
            uint8_t f = flags[k];
            if (f & 2) { if (at >= size) return 0; v += f & 16 ? o->table[at] : -(int32_t)o->table[at]; at++; }
            else if (!(f & 16)) { if (at + 2 > size) return 0; v += (int16_t)b16(o->table + at); at += 2; }
            o->x[base + k] = v;
        }
        v = 0;
        for (unsigned k = 0; k < points; k++) {                         /* y: bits 2 and 5 */
            uint8_t f = flags[k];
            if (f & 4) { if (at >= size) return 0; v += f & 32 ? o->table[at] : -(int32_t)o->table[at]; at++; }
            else if (!(f & 32)) { if (at + 2 > size) return 0; v += (int16_t)b16(o->table + at); at += 2; }
            o->y[base + k] = v;
        }
        for (unsigned k = 0; k < points; k++) {
            int32_t X = o->x[base + k], Y = o->y[base + k];
            o->x[base + k] = (int32_t)(((int64_t)X * m[0] + (int64_t)Y * m[2]) >> 14) + m[4];
            o->y[base + k] = (int32_t)(((int64_t)X * m[1] + (int64_t)Y * m[3]) >> 14) + m[5];
            if (o->x[base + k] > 0x40000 || o->x[base + k] < -0x40000 || o->y[base + k] > 0x40000 || o->y[base + k] < -0x40000) return 0;
            o->on[base + k] = flags[k] & 1;
        }
        o->points += points; o->contours += n;
        return 1;
    }
    /* a composite: the components follow the header; the table buffer is reused by the recursion, so each is copied first */
    uint8_t parts[512]; uint32_t length = size - 10 < sizeof(parts) ? size - 10 : sizeof(parts);
    w16_copy(parts, o->table + 10, length);
    for (uint32_t at = 0;;) {
        if (at + 4 > length) return 0;
        unsigned f = b16(parts + at), child = b16(parts + at + 2); at += 4;
        int32_t dx, dy;
        if (f & 1) { if (at + 4 > length) return 0; dx = (int16_t)b16(parts + at); dy = (int16_t)b16(parts + at + 2); at += 4; }
        else { if (at + 2 > length) return 0; dx = (int8_t)parts[at]; dy = (int8_t)parts[at + 1]; at += 2; }
        if (!(f & 2)) return 0;                                         /* point matching: not supported */
        int32_t a = 0x4000, b = 0, c = 0, d = 0x4000;
        if (f & 8) { if (at + 2 > length) return 0; a = d = (int16_t)b16(parts + at); at += 2; }
        else if (f & 0x40) { if (at + 4 > length) return 0; a = (int16_t)b16(parts + at); d = (int16_t)b16(parts + at + 2); at += 4; }
        else if (f & 0x80) { if (at + 8 > length) return 0; a = (int16_t)b16(parts + at); b = (int16_t)b16(parts + at + 2);
                             c = (int16_t)b16(parts + at + 4); d = (int16_t)b16(parts + at + 6); at += 8; }
        /* the component's matrix after the parent's: [a b; c d] then the offset, both through m */
        int32_t k[6] = {(int32_t)(((int64_t)a * m[0] + (int64_t)b * m[2]) >> 14), (int32_t)(((int64_t)a * m[1] + (int64_t)b * m[3]) >> 14),
                        (int32_t)(((int64_t)c * m[0] + (int64_t)d * m[2]) >> 14), (int32_t)(((int64_t)c * m[1] + (int64_t)d * m[3]) >> 14),
                        (int32_t)(((int64_t)dx * m[0] + (int64_t)dy * m[2]) >> 14) + m[4], (int32_t)(((int64_t)dx * m[1] + (int64_t)dy * m[3]) >> 14) + m[5]};
        if (!glyph_points(o, child, depth + 1, k)) return 0;
        if (!(f & 0x20)) return 1;                                      /* MORE_COMPONENTS */
    }
}
/* Font units to device FIXED 16.16 at ppem pixels per em (no 64-bit division). */
static uint32_t to_fixed(int32_t v, unsigned ppem, unsigned upem)
{
    int negative = v < 0; uint32_t n = (uint32_t)(negative ? -v : v) * ppem, q = n / upem, r = n % upem;
    uint32_t f = (q << 16) + ((r << 16) + upem / 2u) / upem;
    return negative ? (uint32_t)-(int32_t)f : f;
}
struct tt_sink { uint8_t *out; uint32_t at, cap; int over; };
static void put_point(struct tt_sink *s, uint32_t x, uint32_t y) { if (s->at + 8 > s->cap) { s->over = 1; s->at += 8; return; } p32(s->out + s->at, x); p32(s->out + s->at + 4, y); s->at += 8; }
/* The GGO_NATIVE records of the outline's contours into out (cap bytes); the bytes, or 0xffffffff. */
static uint32_t native_records(struct tt_outline_state *o, unsigned ppem, uint8_t *out, uint32_t cap)
{
    struct tt_sink s = {out, 0, cap, 0};
    unsigned first = 0;
#define FX(k) to_fixed(o->x[k], ppem, o->upem), to_fixed(o->y[k], ppem, o->upem)
    for (unsigned c = 0; c < o->contours; c++) {
        unsigned last = o->ends[c], n = last - first + 1u;
        if (last < first || last >= o->points) return 0xffffffffu;
        if (n < 2) { first = last + 1; continue; }
        uint32_t header = s.at; s.at += 16;
        unsigned start = first; while (start <= last && !o->on[start]) start++;
        uint32_t sx, sy;
        if (start > last) { start = first;                              /* no on-curve point: the midpoint of the first two */
            sx = to_fixed((o->x[first] + o->x[first + 1]) / 2, ppem, o->upem); sy = to_fixed((o->y[first] + o->y[first + 1]) / 2, ppem, o->upem); }
        else { sx = to_fixed(o->x[start], ppem, o->upem); sy = to_fixed(o->y[start], ppem, o->upem); }
        int implied = !o->on[start];
        if (header + 16 <= cap) { p32(out + header + 4, 24); p32(out + header + 8, sx); p32(out + header + 12, sy); }
        uint32_t prim = 0; unsigned kind = 0, count = 0, previous_on = 1;
        /* the points after the start, around the contour, then back to the start */
        for (unsigned step = 1; step <= n; step++) {
            unsigned k = first + (start - first + step) % n;
            int on = o->on[k], closing = step == n;
            if (closing && implied) on = 0;                           /* the start is a control point: the curve ends at the midpoint */
            if (on && previous_on) {
                if (kind != 1) { prim = s.at; s.at += 4; kind = 1; count = 0; }
                if (closing) put_point(&s, sx, sy); else put_point(&s, FX(k));
                count++;
            } else {
                if (kind != 2) { prim = s.at; s.at += 4; kind = 2; count = 0; }
                if (closing && implied) { put_point(&s, FX(k)); put_point(&s, sx, sy); count += 2; }
                else if (closing) { put_point(&s, sx, sy); count++; }
                else { put_point(&s, FX(k)); count++; }
            }
            if (prim + 4 <= cap) { p16(out + prim, kind); p16(out + prim + 2, count); }
            if (on && !previous_on) kind = 0;                         /* a spline ends on its on-curve point */
            previous_on = (unsigned)on;
        }
        if (header + 4 <= cap) p32(out + header, s.at - header);
        first = last + 1;
    }
#undef FX
    if (s.at > cap && out) return 0xffffffffu;
    return s.at;
}
#define outline_buffer glyph_buffer                 /* the outline query never uses the glyph buffer: shared */
/* The outline query for an engine font: the size (bits NULL or size 0) or the records copied; GDI_ERROR on failure. */
static uint32_t glyph_outline(struct w16_host *h, const struct tt_api *a, const struct tt_native *n, unsigned ch, uint32_t bits,
                              uint32_t size, uint8_t *metrics, int glyph)
{
    struct tt_outline_state *o = &outline_state;
    o->data = h->ops.resolve ? (tt_font_data)h->ops.resolve(h->cookie, "gdi32.dll", "GetFontData") : 0;
    if (!o->data || (!glyph && ch > 255)) return 0xffffffffu;
    o->dc = n->dc; o->points = o->contours = 0;
    uint8_t head[54], maxp[6];
    if (!tt_read(o, TT_TAG('h', 'e', 'a', 'd'), 0, head, 54) || !tt_read(o, TT_TAG('m', 'a', 'x', 'p'), 0, maxp, 6)) return 0xffffffffu;
    o->upem = b16(head + 18); o->long_loca = b16(head + 50) != 0; o->glyphs = b16(maxp + 4);
    int32_t ppem = n->tm.height - n->tm.internal_leading;
    if (o->upem < 16 || o->upem > 16384 || ppem <= 0) return 0xffffffffu;
    static const int32_t unit[6] = {0x4000, 0, 0, 0x4000, 0, 0};
    unsigned g = glyph ? (ch < o->glyphs ? ch : 0u) : glyph_index_of(o, ch);   /* c34: the glyph form names glyphs */
    if (!glyph_points(o, g, 0, unit)) return 0xffffffffu;
    uint32_t need = native_records(o, (unsigned)ppem, outline_buffer, sizeof(outline_buffer));
    if (need == 0xffffffffu) return need;
    if (metrics) {
        int32_t l = 0, r = 0, b = 0, t = 0;
        for (unsigned k = 0; k < o->points; k++) {
            if (!k || o->x[k] < l) l = o->x[k];
            if (!k || o->x[k] > r) r = o->x[k];
            if (!k || o->y[k] < b) b = o->y[k];
            if (!k || o->y[k] > t) t = o->y[k];
        }
        /* the advance GDI gives for the character (EngineGetCharWidth's, the same rasterizer: hinted) */
        struct tt_glyphmetrics gm; w16_zero(&gm, sizeof(gm));
        uint32_t advance = a->outline(n->dc, glyph ? g : ch, glyph ? 1u | TT_GGO_GLYPH : 1u, &gm, 0, 0, &identity) == 0xffffffffu ? 0 :
                           (uint32_t)(int32_t)gm.inc_x << 16;
        p32(metrics, (to_fixed(r - l, (unsigned)ppem, o->upem) + 0xffffu) >> 16); p32(metrics + 4, (to_fixed(t - b, (unsigned)ppem, o->upem) + 0xffffu) >> 16);
        p32(metrics + 8, 0); p32(metrics + 12, 0);
        p32(metrics + 16, advance); p32(metrics + 20, 0);
    }
    if (!bits || !size) return need;
    if (size < need) return 0xffffffffu;
    for (uint32_t done = 0; done < need;) {                           /* lpBits may cross 64 KiB tiles */
        uint32_t at = (bits & 0xffffu) + done, tile = ((((bits >> 16) + (at >> 16) * 8u) & 0xffffu) << 16) | (at & 0xffffu);
        uint32_t chunk = 0x10000u - (at & 0xffffu); if (chunk > need - done) chunk = need - done;
        uint8_t *out = w16_host_pointer(h, tile, chunk, 1);
        if (!out) return 0xffffffffu;
        w16_copy(out, outline_buffer + done, chunk); done += chunk;
    }
    return need;
}
static uint32_t glyph_bmp(struct w16_host *h, uint32_t font, uint16_t ch, uint16_t query, uint32_t bits, uint32_t size, uint32_t metrics,
                          int wide)
{
    struct tt_api a; struct tt_native n;
    int k = engine_slot(h, (uint16_t)(font >> 16));
    if (k < 0 || !api_of(h, &a)) return 0;
    if (query == 2) {                                                  /* c32: FD_QUERY_OUTLINE (above), unrotated */
        uint8_t *m = metrics ? w16_host_pointer(h, metrics, 24, 1) : 0;
        if (metrics && !m) return 0xffffffffu;
        if (native_open(h, &a, h->tt_fonts[k].logfont, 0, &n)) return 0xffffffffu;
        uint32_t answer = glyph_outline(h, &a, &n, ch, bits, size, m, h->tt_fonts[k].glyph_mode);
        native_close(&a, &n);
        return answer > 0xffffu && !wide && answer != 0xffffffffu ? 0xffffffffu : answer;
    }
    if (!(query & 5u) || (query & ~5u)) return 0;
    if (native_open(h, &a, h->tt_fonts[k].logfont, h->tt_fonts[k].rotation, &n)) return 0;
    struct tt_glyphmetrics gm; w16_zero(&gm, sizeof(gm));
    /* c34: the glyph form names a glyph (GDI.317 at segment 13 0084h: no table lookup when byte 33h bit 2 is set) */
    unsigned format = h->tt_fonts[k].glyph_mode ? 1u | TT_GGO_GLYPH : 1u, code = ch;
    if (h->tt_fonts[k].glyph_mode && code >= h->tt_fonts[k].glyphs) code = 0;
    uint32_t need = a.outline(n.dc, code, format, &gm, 0, 0, &identity), answer = 0;
    if (need != 0xffffffffu && need <= TT_GLYPH_MAX) {
        answer = need ? need : 1u;
        if (query & 4u) {
            /* BITMAPMETRICS: the black box, its upper-left corner from the character origin in device coordinates (y grows
             * downwards, as the bitmap's rows), the advance. */
            uint8_t *m = metrics ? w16_host_pointer(h, metrics, 24, 1) : 0;
            if (!m) answer = 0;
            else { p32(m, gm.black_x); p32(m + 4, gm.black_y); p32(m + 8, (uint32_t)gm.origin_x << 16); p32(m + 12, (uint32_t)(-gm.origin_y) << 16);
                   p32(m + 16, (uint32_t)(int32_t)gm.inc_x << 16); p32(m + 20, (uint32_t)(-(int32_t)gm.inc_y) << 16); }
        }
        if (answer && (query & 1u)) {
            if (size < need || !bits) answer = 0;
            else if (need) {
                uint32_t got = a.outline(n.dc, code, format, &gm, sizeof(glyph_buffer), glyph_buffer, &identity);
                if (got == 0xffffffffu || got > need) answer = 0;
                else for (uint32_t done = 0; done < got && answer;) {
                    /* lpBits may cross 64 KiB tiles (DDAG): copy up to each tile's end. */
                    uint32_t at = (bits & 0xffffu) + done, tile = ((((bits >> 16) + (at >> 16) * 8u) & 0xffffu) << 16) | (at & 0xffffu);
                    uint32_t chunk = 0x10000u - (at & 0xffffu); if (chunk > got - done) chunk = got - done;
                    uint8_t *out = w16_host_pointer(h, tile, chunk, 1);
                    if (!out) answer = 0; else { w16_copy(out, glyph_buffer + done, chunk); done += chunk; }
                }
            }
        }
    }
    native_close(&a, &n);
    return answer > 0xffffu && !wide ? 0 : answer;              /* c32: EngineGetGlyphBmpExt answers DX:AX */
}
/* The advance of character c in an engine font (its FONTINFO character table), 0 when it is not an engine font. */
static int advance(struct w16_host *h, uint32_t font, unsigned c, uint16_t *width)
{
    if (c > 255) return 0;
    if (w16_tt_width(h, (uint16_t)(font >> 16), c, width)) return 1;       /* c32: an engine font: GDI's widths */
    const uint8_t *head = w16_host_pointer(h, font, TT_HEAD, 0);
    if (!head || c > 255 || (g16(head) & 0xffu)) return 0;
    int big = 0;
    for (unsigned k = 0; k < W16_PRINT_FONTS; k++) if (h->print_fonts[k].used && h->print_fonts[k].selector == (uint16_t)(font >> 16)) big = h->print_fonts[k].big + 1;
    if (!big) return 0;
    unsigned entry = big == 2 ? 6u : 4u, base = big == 2 ? 82u : 52u, f = head[29], l = head[30];
    unsigned index = c >= f && c <= l ? c - f : head[31];
    const uint8_t *e = w16_host_pointer(h, font + base + index * entry, 2, 0);
    if (!e) return 0;
    *width = g16(e); return 1;
}
/* fx-pointprint c34: the advances of glyphs first..last of an engine font in the glyph form (GDI.303/299 at segment 5 106Eh-
 * 1103h: the glyphs below the font's count, then glyph 0's advance for the rest), 1, or 0 on error. */
static uint32_t glyph_widths(struct w16_host *h, int k, const uint8_t *glyphs, unsigned first, unsigned count, uint8_t *out)
{
    struct tt_api a; struct tt_native n;
    if (!api_of(h, &a) || native_open(h, &a, h->tt_fonts[k].logfont, 0, &n)) return 0;
    uint32_t ok = 1; int32_t zero = -1;
    for (unsigned i = 0; i < count && ok; i++) {
        unsigned g = glyphs ? g16(glyphs + 2 * i) : first + i;
        struct tt_glyphmetrics gm; w16_zero(&gm, sizeof(gm));
        if (g >= h->tt_fonts[k].glyphs) {
            if (zero < 0) zero = a.outline(n.dc, 0, 1u | TT_GGO_GLYPH, &gm, 0, 0, &identity) == 0xffffffffu ? -2 : gm.inc_x > 0 ? gm.inc_x : 0;
            if (zero == -2) ok = 0; else p16(out + 2 * i, (uint32_t)zero);
            continue;
        }
        if (a.outline(n.dc, g, 1u | TT_GGO_GLYPH, &gm, 0, 0, &identity) == 0xffffffffu) ok = 0;
        else p16(out + 2 * i, gm.inc_x > 0 ? (uint32_t)gm.inc_x : 0);
    }
    native_close(&a, &n); return ok;
}
static uint32_t char_width(struct w16_host *h, uint32_t font, uint16_t first, uint16_t last, uint32_t out)
{
    int k = engine_slot(h, (uint16_t)(font >> 16));
    if (k >= 0 && h->tt_fonts[k].engine && h->tt_fonts[k].glyph_mode) {         /* c34: glyph indices */
        uint8_t *w = last >= first && out ? w16_host_pointer(h, out, (uint32_t)(last - first + 1u) * 2u, 1) : 0;
        return w ? glyph_widths(h, k, 0, first, (unsigned)(last - first + 1u), w) : 0;
    }
    if (last < first || last > 255 || !out) return 0;
    uint8_t *widths = w16_host_pointer(h, out, (uint32_t)(last - first + 1u) * 2u, 1);
    if (!widths) return 0;
    for (unsigned c = first; c <= last; c++) {
        uint16_t w; if (!advance(h, font, c, &w)) return 0;
        p16(widths + 2 * (c - first), w);
    }
    return 1;
}
/* fx-pointprint c31: GDI.316 EngineGetCharWidthStr(LPFONTINFO, LPSTR, WORD count, LPINT widths): the advance of each
 * character of the string, in order (the call sites of Windows 98 SE's PSCRIPT.DRV and UNIDRV.DLL push 14 bytes in this
 * order; Wine 10.0 only stubs the ordinal). 1, or 0 on error. */
static uint32_t char_width_str(struct w16_host *h, uint32_t font, uint32_t string, uint16_t count, uint32_t out)
{
    if (!count) return 1;
    int k = engine_slot(h, (uint16_t)(font >> 16));
    if (k >= 0 && h->tt_fonts[k].engine && h->tt_fonts[k].glyph_mode) {
        /* c34: the glyph form's string is glyph WORDs (GDI.316 at segment 5 1182h-11CFh reads WORDs; only the character form
         * is mapped through GDI's table first) */
        const uint8_t *g = (uint32_t)count * 2u <= 0xffffu ? w16_host_pointer(h, string, (uint32_t)count * 2u, 0) : 0;
        uint8_t *w = out ? w16_host_pointer(h, out, (uint32_t)count * 2u, 1) : 0;
        return g && w ? glyph_widths(h, k, g, 0, count, w) : 0;
    }
    const uint8_t *s = w16_host_pointer(h, string, count, 0);
    uint8_t *widths = out ? w16_host_pointer(h, out, (uint32_t)count * 2u, 1) : 0;
    if (!s || !widths) return 0;
    for (unsigned k = 0; k < count; k++) { uint16_t w; if (!advance(h, font, s[k], &w)) return 0; p16(widths + 2 * k, w); }
    return 1;
}
/* fx-pointprint c31: GDI.311 GetFontData(HDC, DWORD dwTable, DWORD dwOffset, LPVOID lpvBuffer, DWORD cbData), the TrueType
 * data GDI gives printer drivers that download outlines. Windows 98 SE's PSCRIPT.DRV and UNIDRV.DLL import no GetGlyphOutline:
 * they read the font's tables through GetFontData (PSCRIPT first reads the 12-byte offset table of the DC's font, then the
 * tables it converts) and build the printer's outline font themselves (Type 1/42, PCL TrueType). The arguments are those of
 * Wine 10.0 gdi.exe16.spec 311 ("word long long ptr long", 18 bytes, as every call site of both drivers pushes). The DC is the
 * printer DC whose current logical font GDI realizes through gdi32 (sdk/win32/gdi32/font.c GetFontData answers); a DC GDI
 * does not know reads the engine font realized last. The answer is gdi32's: the bytes copied (or the size, with a NULL
 * buffer or a zero count), GDI_ERROR (0xFFFFFFFF) otherwise. A buffer past one segment is a huge pointer (__AHINCR tiles). */
static uint32_t font_data(struct w16_host *h, uint16_t hdc, uint32_t table, uint32_t offset, uint32_t buffer, uint32_t count)
{
    struct tt_api a; tt_font_data data = h->ops.resolve ? (tt_font_data)h->ops.resolve(h->cookie, "gdi32.dll", "GetFontData") : 0;
    if (!data || !api_of(h, &a)) return 0xffffffffu;
    uint8_t lf[50]; int known = 0;
    for (unsigned k = 0; k < W16_PRINT_DCS && !known; k++)
        if (h->print_dcs[k].used && h->print_dcs[k].dc == hdc && h->print_dcs[k].printer) { w16prn_logfont16(h->print_dcs[k].printer, lf); known = 1; }
    if (!known && h->tt_last && h->tt_fonts[h->tt_last - 1].used) { w16_copy(lf, h->tt_fonts[h->tt_last - 1].logfont, sizeof(lf)); known = 1; }
    if (!known) return 0xffffffffu;
    struct tt_native n;
    if (native_open(h, &a, lf, 0, &n)) return 0xffffffffu;
    uint32_t answer;
    if (!buffer || !count) answer = data(n.dc, table, offset, 0, 0);
    else {
        answer = 0;
        uint16_t selector = (uint16_t)(buffer >> 16); uint32_t at = buffer & 0xffffu;
        while (answer < count) {
            uint32_t chunk = count - answer; if (chunk > 0x10000u - at) chunk = 0x10000u - at;
            uint8_t *out = w16_host_pointer(h, (uint32_t)selector << 16 | at, chunk, 1);
            if (!out) { answer = 0xffffffffu; break; }
            uint32_t got = data(n.dc, table, offset + answer, out, chunk);
            if (got == 0xffffffffu) { answer = answer ? answer : got; break; }
            answer += got;
            if (got < chunk) break;                              /* the end of the table or file */
            at = 0; selector = (uint16_t)(selector + W16_HUGE_INCREMENT);
        }
    }
    native_close(&a, &n);
    return answer;
}
/* fx-pointprint c32: GDI.315's checks before it realizes (Windows 98 SE GDI.EXE, 0C6Bh): a LOGFONT with neither a face name
 * nor a height is refused (0); a height of 0 becomes 12 points at the DC's vertical resolution, MulDiv(12,
 * dpLogPixelsY, 72), written back into the caller's LOGFONT, as GDI.EXE writes it (PSCRIPT.DRV reads that height back to
 * scale the Type 1 font it downloads). The device is the printer this host serves; none known: 96 dpi, the display's. */
static uint32_t engine_realize(struct w16_host *h, uint32_t lf, uint32_t xform, uint32_t font, uint16_t flags, uint32_t *value)
{
    const uint8_t *l = lf ? w16_host_pointer(h, lf, 50, 0) : 0;
    if (!l) return 0;
    if (!l[18] && !g16(l)) return 0;
    if (!g16(l)) {
        uint32_t dpi = device_dpi(h, 0); if (!dpi) dpi = 96;
        uint8_t *w = w16_host_pointer(h, lf, 2, 1);
        if (w) p16(w, (12u * dpi + 36u) / 72u);
    }
    uint8_t copy[50]; w16_copy(copy, w16_host_pointer(h, lf, 50, 0), sizeof(copy));
    if (!g16(copy)) return 0;                                    /* a read-only LOGFONT cannot take the default */
    /* c34: the glyph form when the device takes glyph indices and the caller did not clear that for the call (GDI.315's
     * flags bit 0; GDI.302 passes 0) */
    int glyphs = (device_caps1(h) & W16PRN_C1_GLYPH_INDEX) && !(flags & 1u);
    return realize(h, copy, xform, font, 1, glyphs ? 2 : 1, value);
}
/* fx-pointprint c34: GDI's text output to a driver whose font is in the glyph form (Windows 98 SE GDI.EXE segment 5 1C0Dh-1CB4h:
 * on a C1_GLYPH_INDEX device, for an engine font (the realized font's flag 40h, segment 1 35B1h) with dfType 20h and byte 33h
 * bit 2, the string goes through the TrueType engine's character-to-glyph table and the driver receives glyph indices with
 * ETO_GLYPH_INDEX, 10h): the glyph WORDs (little endian) of n character codes of the logical font lf16, through the font
 * file's character map as the outline query reads it (GDI.EXE: its charset table; ANSI codes through Windows-1252, a symbol
 * font at U+F000 + the code); a code the map lacks is glyph 0. 0, or an error. */
uint32_t w16_tt_text_glyphs(struct w16_host *h, const uint8_t lf16[50], const uint8_t *chars, unsigned n, uint8_t *words)
{
    struct tt_api a; struct tt_native n16; uint32_t e;
    if (!api_of(h, &a)) return W16PRN_E_UNSUPPORTED;
    if ((e = native_open(h, &a, lf16, 0, &n16))) return e;
    unsigned break_glyph; int symbol = 0;
    struct tt_outline_state *o = &outline_state;
    uint32_t length = engine_glyphs(h, n16.dc, &break_glyph) ? cmap_load(o, &symbol) : 0;
    for (unsigned k = 0; k < n; k++) p16(words + 2 * k, length ? cmap_lookup(o, length, symbol, chars[k]) : 0);
    native_close(&a, &n16);
    return length ? 0 : W16PRN_E_UNSUPPORTED;
}
uint32_t w16_tt_engine(struct w16_host *h, unsigned task, unsigned ordinal, const uint8_t *raw, unsigned bytes, uint32_t *value)
{
    *value = 0;
    switch (ordinal) {
    case 300: if (bytes != 12) return 87; *value = enumerate(h, task, g32(raw + 8), g32(raw + 4), g32(raw)); return 0;
    case 301: if (bytes != 4) return 87; { uint32_t font = g32(raw); *value = engine_slot(h, (uint16_t)(font >> 16)) >= 0; w16_tt_release(h, (uint16_t)(font >> 16)); } return 0;
    /* fx-pointprint c32: EngineRealizeFont is EngineRealizeFontExt's body with GDI's own DC and the flags 0, answering 0D3h
     * whenever that succeeds (Windows 98 SE GDI.EXE 302 at 0E0Ah). */
    case 302: {
        if (bytes != 12) return 87;
        uint32_t e = engine_realize(h, g32(raw + 8), g32(raw + 4), g32(raw), 0, value);
        if (!e && *value) *value = TT_ENGINE_INFO;
        return e;
    }
    /* c34: GDI.299 EngineGetCharWidthEx is GDI.303's entry point (Windows 98 SE GDI.EXE exports both at segment 5 102Eh);
     * Windows 98 SE's PSCRIPT.DRV calls 299 for a font in the glyph form (segment 6 03BBh-03CFh), 303 otherwise. */
    case 299: case 303: if (bytes != 12) return 87; *value = char_width(h, g32(raw + 8), g16(raw + 6), g16(raw + 4), g32(raw)); return 0;
    case 304: {
        if (bytes != 6) return 87;
        int k = engine_slot(h, (uint16_t)(g32(raw + 2) >> 16));
        if (k >= 0) h->tt_fonts[k].rotation = (int16_t)(g16(raw) % 3600u);
        return 0;
    }
    /* fx-pointprint c31: GDI.315 EngineRealizeFontExt, Windows 9x. Wine 10.0's spec lists four longs (16 bytes); the call
     * sites of Windows 98 SE's PSCRIPT.DRV (7) and UNIDRV.DLL (2) push 16 bytes as a WORD (the same leading word as
     * EngineGetGlyphBmp's), the LOGFONT, the TEXTXFORM and the FONTINFO far pointers, and a trailing WORD; PSCRIPT asks
     * for the size first with a NULL FONTINFO, as with EngineRealizeFont. fx-pointprint c32: Windows 98 SE's GDI.EXE takes
     * the leading WORD as the hDC and the trailing WORD as flags (bit 0 clears a font-mapping flag of that DC for the call);
     * the host has one printer DC and its own mapper, so neither changes the realization here (engine_realize above). The
     * size answer is 0D3h; a realization answers 1 (GDI.EXE: bit 0 always, bits 1 and 7 from its private font data). */
    case 315: if (bytes != 16) return 87; return engine_realize(h, g32(raw + 10), g32(raw + 6), g32(raw + 2), g16(raw), value);
    /* fx-pointprint c31 (decision 1 of c30): the Windows 9x form, 22 bytes with a leading WORD (Wine 10.0 gdi.exe16.spec
     * "word ptr word word ptr long ptr"). Every call site of Windows 98 SE's UNIDRV.DLL (3) and PSCRIPT.DRV (4) pushes 22
     * bytes; the DDK 3.1 six-argument form (20) is not what the original drivers call. The leading WORD (a word the drivers
     * take from their own device data) is not used by the engine. */
    case 305: if (bytes != 22) return 87; *value = glyph_bmp(h, g32(raw + 16), g16(raw + 14), g16(raw + 12), g32(raw + 8), g32(raw + 4), g32(raw), 0); return 0;
    /* fx-pointprint c31: GDI.316 (above) and GDI.317 EngineGetGlyphBmpExt, whose call sites in PSCRIPT.DRV (4) and UNIDRV.DLL
     * (2) push the 22 bytes of EngineGetGlyphBmp and read DX:AX: the same query, the byte count in a DWORD. */
    case 311: if (bytes != 18) return 87; *value = font_data(h, g16(raw + 16), g32(raw + 12), g32(raw + 8), g32(raw + 4), g32(raw)); return 0;
    case 316: if (bytes != 14) return 87; *value = char_width_str(h, g32(raw + 10), g32(raw + 6), g16(raw + 4), g32(raw)); return 0;
    case 317: if (bytes != 22) return 87;
 *value = glyph_bmp(h, g32(raw + 16), g16(raw + 14), g16(raw + 12), g32(raw + 8), g32(raw + 4), g32(raw), 1); return 0;
    default: return 127;
    }
}
