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
#define TT_GLYPH_MAX 65536u                 /* one glyph's GGO_BITMAP image */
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
    p16(head + 2, 0); p16(head + 8, ascent); p16(head + 10, (uint32_t)n->tm.internal_leading); p16(head + 12, (uint32_t)n->tm.external_leading);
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
uint32_t w16_tt_realize(struct w16_host *h, const uint8_t *lf16, uint32_t xform, uint32_t font, int big, uint32_t *answer)
{
    struct tt_api a; struct tt_native n; uint32_t bytes = 0, e;
    *answer = 0;
    if (!lf16 || !api_of(h, &a)) return 0;                        /* no rasterizer: 0, the driver does not realize it */
    if ((e = native_open(h, &a, lf16, 0, &n))) return e == 8 ? 8 : 0;
    if (!font) {
        e = layout(h, &a, &n, lf16, 0, 0, big, &bytes);
        native_close(&a, &n);
        if (!e) *answer = bytes;
        return e == W16PRN_E_UNSUPPORTED ? 0 : e;
    }
    int slot = -1, fslot = -1;
    for (unsigned k = 0; k < W16_PRINT_FONTS; k++) {
        if (slot < 0 && !h->tt_fonts[k].used) slot = (int)k;
        if (fslot < 0 && !h->print_fonts[k].used) fslot = (int)k;
    }
    if (slot < 0 || fslot < 0 || engine_slot(h, (uint16_t)(font >> 16)) >= 0 || (font & 0xffffu)) { native_close(&a, &n); return 0; }
    if ((e = layout(h, &a, &n, lf16, font, 1, big, &bytes))) { native_close(&a, &n); return e == W16PRN_E_UNSUPPORTED || e == 487 ? 0 : e; }
    engine_xform(h, xform, &n, lf16);
    native_close(&a, &n);
    h->tt_fonts[slot].used = 1; h->tt_fonts[slot].selector = (uint16_t)(font >> 16); h->tt_fonts[slot].rotation = 0;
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
static uint32_t glyph_bmp(struct w16_host *h, uint32_t font, uint16_t ch, uint16_t query, uint32_t bits, uint32_t size, uint32_t metrics)
{
    struct tt_api a; struct tt_native n;
    int k = engine_slot(h, (uint16_t)(font >> 16));
    if (k < 0 || !(query & 5u) || (query & ~5u) || !api_of(h, &a)) return 0;
    if (native_open(h, &a, h->tt_fonts[k].logfont, h->tt_fonts[k].rotation, &n)) return 0;
    struct tt_glyphmetrics gm; w16_zero(&gm, sizeof(gm));
    uint32_t need = a.outline(n.dc, ch, 1u, &gm, 0, 0, &identity), answer = 0;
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
                uint32_t got = a.outline(n.dc, ch, 1u, &gm, sizeof(glyph_buffer), glyph_buffer, &identity);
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
    return answer > 0xffffu ? 0 : answer;
}
/* The advance of character c in an engine font (its FONTINFO character table), 0 when it is not an engine font. */
static int advance(struct w16_host *h, uint32_t font, unsigned c, uint16_t *width)
{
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
static uint32_t char_width(struct w16_host *h, uint32_t font, uint16_t first, uint16_t last, uint32_t out)
{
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
uint32_t w16_tt_engine(struct w16_host *h, unsigned task, unsigned ordinal, const uint8_t *raw, unsigned bytes, uint32_t *value)
{
    *value = 0;
    switch (ordinal) {
    case 300: if (bytes != 12) return 87; *value = enumerate(h, task, g32(raw + 8), g32(raw + 4), g32(raw)); return 0;
    case 301: if (bytes != 4) return 87; { uint32_t font = g32(raw); *value = engine_slot(h, (uint16_t)(font >> 16)) >= 0; w16_tt_release(h, (uint16_t)(font >> 16)); } return 0;
    case 302: {
        if (bytes != 12) return 87;
        uint32_t lf = g32(raw + 8), xform = g32(raw + 4), font = g32(raw);
        const uint8_t *l = lf ? w16_host_pointer(h, lf, 50, 0) : 0;
        if (!l) return 0;
        uint8_t copy[50]; w16_copy(copy, l, sizeof(copy));
        return w16_tt_realize(h, copy, xform, font, 1, value);   /* engine fonts are Windows 3.x FONTINFOs */
    }
    case 303: if (bytes != 12) return 87; *value = char_width(h, g32(raw + 8), g16(raw + 6), g16(raw + 4), g32(raw)); return 0;
    case 304: {
        if (bytes != 6) return 87;
        int k = engine_slot(h, (uint16_t)(g32(raw + 2) >> 16));
        if (k >= 0) h->tt_fonts[k].rotation = (int16_t)(g16(raw) % 3600u);
        return 0;
    }
    /* fx-pointprint c31: GDI.315 EngineRealizeFontExt, Windows 9x. Wine 10.0's spec lists four longs (16 bytes); the call
     * sites of Windows 98 SE's PSCRIPT.DRV (7) and UNIDRV.DLL (2) push 16 bytes as a WORD (the same leading word as
     * EngineGetGlyphBmp's), the LOGFONT, the TEXTXFORM and the FONTINFO far pointers, and a trailing WORD; PSCRIPT asks
     * for the size first with a NULL FONTINFO, as with EngineRealizeFont. It is EngineRealizeFont here; the two words are
     * not used. */
    case 315: {
        if (bytes != 16) return 87;
        uint32_t lf = g32(raw + 10), xform = g32(raw + 6), font = g32(raw + 2);
        const uint8_t *l = lf ? w16_host_pointer(h, lf, 50, 0) : 0;
        if (!l) return 0;
        uint8_t copy[50]; w16_copy(copy, l, sizeof(copy));
        return w16_tt_realize(h, copy, xform, font, 1, value);
    }
    /* fx-pointprint c31 (decision 1 of c30): the Windows 9x form, 22 bytes with a leading WORD (Wine 10.0 gdi.exe16.spec
     * "word ptr word word ptr long ptr"). Every call site of Windows 98 SE's UNIDRV.DLL (3) and PSCRIPT.DRV (4) pushes 22
     * bytes; the DDK 3.1 six-argument form (20) is not what the original drivers call. The leading WORD (a word the drivers
     * take from their own device data) is not used by the engine. */
    case 305: if (bytes != 22) return 87; *value = glyph_bmp(h, g32(raw + 16), g16(raw + 14), g16(raw + 12), g32(raw + 8), g32(raw + 4), g32(raw)); return 0;
    /* fx-pointprint c31: GDI.316 (above) and GDI.317 EngineGetGlyphBmpExt, whose call sites in PSCRIPT.DRV (4) and UNIDRV.DLL
     * (2) push the 22 bytes of EngineGetGlyphBmp and read DX:AX: the same query, the byte count in a DWORD. */
    case 311: if (bytes != 18) return 87; *value = font_data(h, g16(raw + 16), g32(raw + 12), g32(raw + 8), g32(raw + 4), g32(raw)); return 0;
    case 316: if (bytes != 14) return 87; *value = char_width_str(h, g32(raw + 10), g32(raw + 6), g16(raw + 4), g32(raw)); return 0;
    case 317: if (bytes != 22) return 87; *value = glyph_bmp(h, g32(raw + 16), g16(raw + 14), g16(raw + 12), g32(raw + 8), g32(raw + 4), g32(raw)); return 0;
    default: return 127;
    }
}
