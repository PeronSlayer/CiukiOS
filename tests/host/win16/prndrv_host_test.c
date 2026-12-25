/* fx-pointprint c28: the Win16 printer-driver host (sdk/win16/host/prndrv.c) on the production Win16 host (run.c,
 * tasks.c) with the libx86emu guest CPU of the host tests (x86run.c), driving the authored TESTPRN.DRV
 * (tests/host/win16/apps/testprn.c, built by test_prndrv.py). Cases: GDIINFO and PDEVICE through Enable, QUERYESCSUPPORT,
 * a two-page enhanced-metafile job (text, pen, rectangle, an ellipse the driver asks GDI to simulate, a polyline, a
 * top-down 1-bpp DIB split in bands) whose spooled bytes and page brackets are checked exactly, refusals (Enable fails,
 * a display driver), a driver without a device font, cancellation, a damaged spool file, a spooler that is out of disk,
 * and a driver that faults (the host ends, the job is removed). Spool output is bounded (64 KiB).
 * fx-pointprint c29: GDI's raster fonts for a driver without a device font (TESTPRN "NoFont"), and the banding raster
 * driver TESTBAND.DRV (tests/host/win16/apps/testband.c), which draws its band only through GDI's brute functions: the
 * page bitmap it spools is checked pixel by pixel (rectangles, a hatch, a line, a polygon, an ellipse, GDI raster-font
 * text at the top and at the baseline, a DIB GDI simulates with BitBlt), across bands; RC_BIGFONT, dmStrBlt, BANDINFO
 * text/graphics bands, QueryAbort cancellation, the brute self-test (dmPixel, dmScanLR, dmEnumObj, dmColorInfo,
 * dmRealizeObject), ExtDeviceMode merge and prompt, DeviceCapabilities and GETTECHNOLOGY.
 * Evidence quality: an emulator, not hardware. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../../../sdk/win16/host/prndrv.h"
#include "x86run.h"

#define SPOOL_MAX (1u << 20)   /* c31: an original PostScript driver's job with its procsets */
struct fixture {
    struct w16_mock mock; struct x86run run; uint32_t tid, faults;
    const uint8_t *driver; uint32_t driver_bytes;
    const uint8_t *band; uint32_t band_bytes;
    char spool[SPOOL_MAX]; uint32_t spooled;
    int jobs_opened, committed, removed, pages_started, pages_ended, job_open, refuse_open, cancel_after_writes, writes;
    char output[128], title[128];
    volatile int cancel;
};

static const char *probe_name;   /* the --probe mode's driver path */
static const uint8_t *user_dib; static uint32_t user_dib_bytes;   /* c32: the user's DIBENG.DLL the host's system directory holds */
static void *alloc(uint32_t n) { return calloc(1, n); }
static uint32_t tid(void *p) { return ((struct fixture *)p)->tid; }
static void wait_word(void *p, volatile uint32_t *v, uint32_t e) { (void)p; (void)v; (void)e; }
static void wake_word(void *p, volatile uint32_t *v) { (void)p; (void)v; }
static void pause_cpu(void *p) { (void)p; }
/* fx-pointprint c30: a stand-in for CiukiOS's gdi32 TrueType rasterizer (sdk/win32/gdi32/font.c), reached through the
 * host's resolver as on the system; enabled per case (fake_gdi). Its fonts: cell height |lfHeight| (16 for 0), ascent 3/4
 * of it, italic as asked; glyph c: a 4-pixel-wide black box from the baseline to the ascent, origin x 1, advance 6 + (c & 1)
 * (the space is blank), rows alternating 1111 / 1001 by (c + row) & 1. Native objects are counted. */
#include "../../../sdk/win16/ui/gdi_types.h"
static int fake_gdi, fake_objects;
static struct ui_logfont fake_font;
static int32_t fake_height(void) { return fake_font.height < 0 ? -fake_font.height : fake_font.height ? fake_font.height : 16; }
static uint32_t W32API fake_create_dc(uint32_t dc) { (void)dc; fake_objects++; return 0x1000; }
static uint32_t W32API fake_create_font(const struct ui_logfont *l) { fake_font = *l; fake_objects++; return 0x2000; }
static uint32_t W32API fake_select(uint32_t dc, uint32_t o) { (void)dc; (void)o; return 0x3000; }
static int W32API fake_delete(uint32_t o) { (void)o; fake_objects--; return 1; }
static int W32API fake_metrics(uint32_t dc, struct ui_textmetric *t)
{
    (void)dc; memset(t, 0, sizeof(*t));
    t->height = fake_height(); t->ascent = t->height * 3 / 4; t->descent = t->height - t->ascent; t->average_width = 6; t->maximum_width = 7;
    t->weight = fake_font.weight ? fake_font.weight : 400; t->italic = fake_font.italic; t->first_char = 32; t->last_char = 255; t->pitch = 0x22;
    return 1;
}
static uint32_t W32API fake_outline(uint32_t dc, unsigned c, unsigned format, struct w16_tt_glyphmetrics *gm, uint32_t size, void *buffer,
                                    const struct w16_tt_mat2 *mat)
{
    (void)dc; (void)mat;
    /* c34: GGO_GLYPH_INDEX (81h): the stand-in's glyph g is its character g + 29 (the space is glyph 3, as in Liberation Sans) */
    if (format == 0x81u) { c = c <= 255u - 29u ? c + 29u : 32u + c % 224u; format = 1; }
    if (format != 1 || c > 255) return 0xffffffffu;
    int32_t ascent = fake_height() * 3 / 4;
    memset(gm, 0, sizeof(*gm)); gm->inc_x = (int16_t)(6 + (c & 1));
    if (c == ' ') return 0;
    gm->black_x = 4; gm->black_y = (uint32_t)ascent; gm->origin_x = 1; gm->origin_y = ascent;
    uint32_t need = 4u * gm->black_y;
    if (!buffer) return need;
    if (size < need) return 0xffffffffu;
    uint8_t *b = buffer; memset(b, 0, need);
    for (uint32_t y = 0; y < gm->black_y; y++) b[4 * y] = (c + y) & 1 ? 0xf0 : 0x90;
    return need;
}
/* fx-pointprint c31: the USER32 an original driver reaches in the --original mode (no windows exist in this host). */
static const char *original_dir;
static void W32API fake_post_quit(int code) { printf("USER32 PostQuitMessage(%#x)\n", (unsigned)code); }
static void *W32API fake_find_window_ex(void *parent, void *after, const char *cls, const char *title)
{
    (void)parent; (void)after; printf("USER32 FindWindowExA(%s, %s) -> 0\n", (uintptr_t)cls > 0xffff ? cls : "#atom", title ? title : "NULL"); return NULL;
}
/* c34: UNIDRV.DLL reads a glyph-form TrueType font's file on a screen DC (GetDC(NULL), CreateFontIndirect, SelectObject,
 * GetFontData; segment 16 1550h): the stand-in's screen DC, counted (each GetDC must be released). */
static int fake_screen_dcs;
static void *W32API fake_get_dc(void *w) { printf("USER32 GetDC(%p)\n", w); fake_screen_dcs++; return (void *)(uintptr_t)0x1000; }
static int W32API fake_release_dc(void *w, void *dc) { (void)w; printf("USER32 ReleaseDC(%p)\n", dc); fake_screen_dcs--; return 1; }
/* The kernel32 global atoms (USER/KERNEL atom functions of the drivers reach them): a small table, case-insensitive. */
static char atoms[64][256];
static int atom_same(const char *a, const char *b) { for (; *a && *b; a++, b++) if ((*a | 32) != (*b | 32)) return 0; return *a == *b; }
static unsigned W32API fake_find_atom(const char *s)
{
    if ((uintptr_t)s <= 0xffff) return (unsigned)(uintptr_t)s;
    for (unsigned k = 0; k < 64; k++) if (atoms[k][0] && atom_same(atoms[k], s)) return 0xc000u + k;
    return 0;
}
static unsigned W32API fake_add_atom(const char *s)
{
    unsigned a = fake_find_atom(s); if (a) return a;
    for (unsigned k = 0; k < 64; k++) if (!atoms[k][0]) { snprintf(atoms[k], sizeof(atoms[k]), "%s", s); printf("KERNEL32 GlobalAddAtomA(%s)\n", s); return 0xc000u + k; }
    return 0;
}
static unsigned W32API fake_delete_atom(unsigned a) { if (a >= 0xc000 && a < 0xc000 + 64) atoms[a - 0xc000][0] = 0; return 0; }
static unsigned W32API fake_atom_name(unsigned a, char *out, unsigned n)
{
    if (a < 0xc000 || a >= 0xc000 + 64 || !atoms[a - 0xc000][0] || !n) return 0;
    snprintf(out, n, "%s", atoms[a - 0xc000]); return (unsigned)strlen(out);
}
/* WIN.INI and private profiles of the --original mode: what drivers write is kept for the run and read back; a key never
 * written answers the caller's default (no [windows] device= etc. exist on this host). */
static struct { char file[64], section[64], key[64], value[128]; } profile[64];
static unsigned profiles;
static int profile_find(const char *file, const char *section, const char *key)
{
    for (unsigned k = 0; k < profiles; k++)
        if (atom_same(profile[k].file, file ? file : "win.ini") && atom_same(profile[k].section, section) && atom_same(profile[k].key, key)) return (int)k;
    return -1;
}
static unsigned W32API fake_private_string(const char *section, const char *key, const char *def, char *out, unsigned n, const char *file)
{
    int k = section && key ? profile_find(file, section, key) : -1;
    const char *v = k >= 0 ? profile[k].value : def ? def : "";
    printf("PROFILE read [%s] %s (%s) -> \"%s\"\n", section ? section : "*", key ? key : "*", file ? file : "win.ini", v);
    if (!n) return 0;
    if (!section || !key) { out[0] = 0; if (n > 1) out[1] = 0; return 0; }       /* enumerations: nothing */
    snprintf(out, n, "%s", v); return (unsigned)strlen(out);
}
static unsigned W32API fake_profile_string(const char *section, const char *key, const char *def, char *out, unsigned n)
{ return fake_private_string(section, key, def, out, n, NULL); }
static unsigned W32API fake_private_int(const char *section, const char *key, int def, const char *file)
{
    int k = section && key ? profile_find(file, section, key) : -1;
    printf("PROFILE int [%s] %s (%s) -> %s\n", section, key, file ? file : "win.ini", k >= 0 ? profile[k].value : "default");
    return k >= 0 ? (unsigned)atoi(profile[k].value) : (unsigned)def;
}
static unsigned W32API fake_profile_int(const char *section, const char *key, int def) { return fake_private_int(section, key, def, NULL); }
static int W32API fake_write_private(const char *section, const char *key, const char *value, const char *file)
{
    printf("PROFILE write [%s] %s=%s (%s)\n", section ? section : "*", key ? key : "*", value ? value : "(delete)", file ? file : "win.ini");
    if (!section || !key) return 1;
    int k = profile_find(file, section, key);
    if (k < 0 && profiles < 64) k = (int)profiles++;
    if (k < 0) return 0;
    snprintf(profile[k].file, 64, "%s", file ? file : "win.ini"); snprintf(profile[k].section, 64, "%s", section);
    snprintf(profile[k].key, 64, "%s", key); snprintf(profile[k].value, 128, "%s", value ? value : "");
    return 1;
}
static int W32API fake_write_profile(const char *section, const char *key, const char *value) { return fake_write_private(section, key, value, NULL); }
static unsigned W32API fake_windows_dir(char *out, unsigned n) { snprintf(out, n, "C:\\WINDOWS"); return 10; }
static unsigned W32API fake_system_dir(char *out, unsigned n) { snprintf(out, n, "C:\\WINDOWS\\SYSTEM"); return 17; }
static uint32_t W32API fake_error_mode(uint32_t mode) { (void)mode; return 0; }
static int W32API fake_lstrcmp(const char *a, const char *b) { int r = strcmp(a, b); return r < 0 ? -1 : r > 0; }
static int W32API fake_lstrcmpi(const char *a, const char *b) { int r = strcasecmp(a, b); return r < 0 ? -1 : r > 0; }
static uint32_t W32API fake_tick(void) { static uint32_t t = 1000; return t += 16; }
static int W32API fake_key_state(int key) { (void)key; return 0; }
static int W32API fake_message_box(void *w, const char *text, const char *caption, unsigned type)
{ (void)w; printf("USER32 MessageBoxA(%s, %s, %#x) -> IDCANCEL\n", text ? text : "", caption ? caption : "", type); return 2; }
static int W32API fake_lstrlen(const char *a) { return a ? (int)strlen(a) : 0; }
static char *W32API fake_char_upper(char *a)
{
    if ((uintptr_t)a <= 0xffff) { unsigned c = (unsigned)(uintptr_t)a & 255; return (char *)(uintptr_t)(c >= 'a' && c <= 'z' ? c - 32 : c); }
    for (char *c = a; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
    return a;
}
static char *W32API fake_char_lower(char *a)
{
    if ((uintptr_t)a <= 0xffff) { unsigned c = (unsigned)(uintptr_t)a & 255; return (char *)(uintptr_t)(c >= 'A' && c <= 'Z' ? c + 32 : c); }
    for (char *c = a; *c; c++) if (*c >= 'A' && *c <= 'Z') *c = (char)(*c + 32);
    return a;
}
static uint32_t W32API fake_upper_buff(char *a, uint32_t n) { for (uint32_t k = 0; k < n; k++) if (a[k] >= 'a' && a[k] <= 'z') a[k] = (char)(a[k] - 32); return n; }
static uint32_t W32API fake_lower_buff(char *a, uint32_t n) { for (uint32_t k = 0; k < n; k++) if (a[k] >= 'A' && a[k] <= 'Z') a[k] = (char)(a[k] + 32); return n; }
static uint32_t W32API fake_sys_color(int k) { (void)k; return 0xc0c0c0u; }
static int W32API fake_spi(unsigned action, unsigned param, void *out, unsigned ini) { (void)action; (void)param; (void)out; (void)ini; return 0; }
#include <w32/user32.h>
typedef RECT frect_t;
static int W32API fake_set_rect(frect_t *r, int a, int b, int c, int d) { r->left = a; r->top = b; r->right = c; r->bottom = d; return 1; }
static int W32API fake_set_rect_empty(frect_t *r) { memset(r, 0, sizeof(*r)); return 1; }
static int W32API fake_copy_rect(frect_t *d, frect_t *s) { *d = *s; return 1; }
static int W32API fake_is_rect_empty(frect_t *r) { return r->left >= r->right || r->top >= r->bottom; }
static int W32API fake_offset_rect(frect_t *r, int x, int y) { r->left += x; r->right += x; r->top += y; r->bottom += y; return 1; }
static int W32API fake_intersect_rect(frect_t *d, frect_t *a, frect_t *b)
{
    frect_t o = {a->left > b->left ? a->left : b->left, a->top > b->top ? a->top : b->top, a->right < b->right ? a->right : b->right, a->bottom < b->bottom ? a->bottom : b->bottom};
    if (o.left >= o.right || o.top >= o.bottom) { memset(d, 0, sizeof(*d)); return 0; }
    *d = o; return 1;
}
static int W32API fake_equal_rect(frect_t *a, frect_t *b) { return !memcmp(a, b, sizeof(*a)); }
static uint32_t W32API fake_stock(int k) { return 0x4000u + (uint32_t)k; }
static uint32_t W32API fake_color(uint32_t dc, uint32_t c) { (void)dc; (void)c; return 0; }
static int W32API fake_bitblt(uint32_t d, int x, int y, int w, int hh, uint32_t s, int sx, int sy, uint32_t rop)
{ (void)d; (void)x; (void)y; (void)w; (void)hh; (void)s; (void)sx; (void)sy; (void)rop; printf("GDI32 BitBlt\n"); return 1; }
/* Stock objects of the stand-in: 0-5 brushes, 6-8 pens, 10-17 fonts (Win32 GetStockObject indexes); a font is a 16-unit
 * Arial; created fonts (0x2000) report the last LOGFONT. */
static uint32_t W32API fake_object_type(uint32_t o)
{
    if (o == 0x2000) return 6;
    if (o < 0x4000 || o > 0x4011) return 0;
    unsigned k = o - 0x4000; return k <= 5 ? 2 : k <= 8 ? 1 : k >= 10 ? 6 : 0;
}
static int W32API fake_get_object(uint32_t o, int n, void *out)
{
    unsigned type = fake_object_type(o);
    if (type == 6) { struct ui_logfont l; memset(&l, 0, sizeof(l)); if (o == 0x2000) l = fake_font; else { l.height = 16; l.weight = 400; memcpy(l.face, "Arial", 6); }
                     if ((size_t)n < sizeof(l)) return 0; memcpy(out, &l, sizeof(l)); return (int)sizeof(l); }
    if (type == 1) { struct { uint32_t style; int32_t x, y; uint32_t color; } pen = {o == 0x4008 ? 5u : 0u, 0, 0, o == 0x4006 ? 0xffffffu : 0};
                     if ((size_t)n < sizeof(pen)) return 0; memcpy(out, &pen, sizeof(pen)); return (int)sizeof(pen); }
    if (type == 2) { struct { uint32_t style, color; uintptr_t hatch; } brush = {o == 0x4005 ? 1u : 0u, o == 0x4000 ? 0xffffffu : o == 0x4004 ? 0u : 0x808080u, 0};
                     if ((size_t)n < sizeof(brush)) return 0; memcpy(out, &brush, sizeof(brush)); return (int)sizeof(brush); }
    return 0;
}
/* gdi32 GetFontData of the stand-in: the bytes of a real TrueType file (CIUKI_W16_TTF), any font selected. A table tag is
 * the DWORD of its four characters, first in the low byte (Win32). */
static uint8_t *ttf; static uint32_t ttf_size; static unsigned font_data_calls;
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
/* Without CIUKI_W16_TTF: an authored 32-byte font file, one table "head" holding DE AD BE EF. */
static const uint8_t synthetic_ttf[32] = {0, 1, 0, 0, 0, 1, 0, 16, 0, 0, 0, 0, 'h', 'e', 'a', 'd', 0, 0, 0, 0, 0, 0, 0, 28, 0, 0, 0, 4, 0xde, 0xad, 0xbe, 0xef};
static uint32_t W32API fake_font_data(uint32_t dc, uint32_t table, uint32_t offset, void *out, uint32_t n)
{
    (void)dc; font_data_calls++;
    const uint8_t *font = ttf ? ttf : synthetic_ttf; uint32_t font_size = ttf ? ttf_size : sizeof(synthetic_ttf);
    uint32_t start = 0, length = font_size;
    if (table) {
        unsigned count = (unsigned)(font[4] << 8 | font[5]), k;
        for (k = 0; k < count; k++) {
            const uint8_t *e = font + 12 + 16 * k;
            if ((uint32_t)(e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24) == table) { start = be32(e + 8); length = be32(e + 12); break; }
        }
        if (k == count) return 0xffffffffu;
    }
    if (offset > length) return 0xffffffffu;
    uint32_t left = length - offset;
    if (!out || !n) return left;
    if (n > left) n = left;
    memcpy(out, font + start + offset, n); return n;
}
static uintptr_t resolve(void *p, const char *m, const char *n)
{
    (void)p;
    if ((original_dir || fake_gdi) && !strcmp(m, "gdi32.dll") && !strcmp(n, "GetFontData")) return (uintptr_t)fake_font_data;
    if (user_dib && !strcmp(m, "kernel32.dll") && !strcmp(n, "GetSystemDirectoryA")) return (uintptr_t)fake_system_dir;   /* c32 */
    if (original_dir && !strcmp(m, "gdi32.dll")) {
        if (!strcmp(n, "GetObjectType")) return (uintptr_t)fake_object_type;
        if (!strcmp(n, "GetObjectA")) return (uintptr_t)fake_get_object;
        if (!strcmp(n, "GetStockObject")) return (uintptr_t)fake_stock;
        if (!strcmp(n, "SetBkColor") || !strcmp(n, "SetTextColor")) return (uintptr_t)fake_color;
        if (!strcmp(n, "BitBlt")) return (uintptr_t)fake_bitblt;
    }
    if (original_dir && (!strcmp(m, "kernel32.dll") || !strcmp(m, "user32.dll"))) {
        static const struct { const char *name; uintptr_t f; } fakes[] = {
            {"GetProfileStringA", (uintptr_t)fake_profile_string}, {"GetPrivateProfileStringA", (uintptr_t)fake_private_string},
            {"GetProfileIntA", (uintptr_t)fake_profile_int}, {"GetPrivateProfileIntA", (uintptr_t)fake_private_int},
            {"WriteProfileStringA", (uintptr_t)fake_write_profile}, {"WritePrivateProfileStringA", (uintptr_t)fake_write_private},
            {"GetWindowsDirectoryA", (uintptr_t)fake_windows_dir}, {"GetSystemDirectoryA", (uintptr_t)fake_system_dir},
            {"SetErrorMode", (uintptr_t)fake_error_mode}, {"lstrcmpA", (uintptr_t)fake_lstrcmp}, {"lstrcmpiA", (uintptr_t)fake_lstrcmpi},
            {"GetTickCount", (uintptr_t)fake_tick}, {"GetKeyState", (uintptr_t)fake_key_state}, {"MessageBoxA", (uintptr_t)fake_message_box},
            {"lstrlenA", (uintptr_t)fake_lstrlen}, {"CharUpperA", (uintptr_t)fake_char_upper}, {"CharLowerA", (uintptr_t)fake_char_lower},
            {"CharUpperBuffA", (uintptr_t)fake_upper_buff}, {"CharLowerBuffA", (uintptr_t)fake_lower_buff}, {"GetSysColor", (uintptr_t)fake_sys_color},
            {"SystemParametersInfoA", (uintptr_t)fake_spi}, {"SetRect", (uintptr_t)fake_set_rect}, {"SetRectEmpty", (uintptr_t)fake_set_rect_empty},
            {"CopyRect", (uintptr_t)fake_copy_rect}, {"IsRectEmpty", (uintptr_t)fake_is_rect_empty}, {"OffsetRect", (uintptr_t)fake_offset_rect},
            {"IntersectRect", (uintptr_t)fake_intersect_rect}, {"EqualRect", (uintptr_t)fake_equal_rect}};
        for (unsigned k = 0; k < sizeof(fakes) / sizeof(fakes[0]); k++) if (!strcmp(n, fakes[k].name)) return fakes[k].f;
    }
    if (original_dir && !strcmp(m, "kernel32.dll")) {
        if (!strcmp(n, "GlobalAddAtomA")) return (uintptr_t)fake_add_atom;
        if (!strcmp(n, "GlobalFindAtomA")) return (uintptr_t)fake_find_atom;
        if (!strcmp(n, "GlobalDeleteAtom")) return (uintptr_t)fake_delete_atom;
        if (!strcmp(n, "GlobalGetAtomNameA")) return (uintptr_t)fake_atom_name;
    }
    if (original_dir && !strcmp(m, "user32.dll")) {
        printf("RESOLVE %s!%s\n", m, n);
        if (!strcmp(n, "FindWindowExA")) return (uintptr_t)fake_find_window_ex;
        if (!strcmp(n, "PostQuitMessage")) return (uintptr_t)fake_post_quit;   /* c32: a driver's C runtime ends a fatal error so */
        if (!strcmp(n, "GetDC")) return (uintptr_t)fake_get_dc;                   /* c34: UNIDRV's TrueType download */
        if (!strcmp(n, "ReleaseDC")) return (uintptr_t)fake_release_dc;
        return 0;
    }
    if (original_dir) printf("RESOLVE %s!%s\n", m, n);
    if (!fake_gdi || strcmp(m, "gdi32.dll")) return 0;
    if (!strcmp(n, "CreateCompatibleDC")) return (uintptr_t)fake_create_dc;
    if (!strcmp(n, "CreateFontIndirectA")) return (uintptr_t)fake_create_font;
    if (!strcmp(n, "SelectObject")) return (uintptr_t)fake_select;
    if (!strcmp(n, "DeleteObject") || !strcmp(n, "DeleteDC")) return (uintptr_t)fake_delete;
    if (!strcmp(n, "GetTextMetricsA")) return (uintptr_t)fake_metrics;
    if (!strcmp(n, "GetGlyphOutlineA")) return (uintptr_t)fake_outline;
    return 0;
}
/* A fake glyph drawn with its cell's top left at (x, y): the 1111/1001 rows from the cell top (the ascent is the box). */
static int fake_glyph_at(unsigned pg, int x, int y, unsigned c, int32_t height);
static int probe(void *p, uint32_t address, uint32_t bytes, int write)
{
    struct fixture *f = p;
    if (!w16_mock_memory_ops.pointer(&f->mock, address, bytes)) return 0;
    if (write) for (uint32_t n = 0; n < bytes; n++) if (f->mock.committed[(address + n - W16_MOCK_LINEAR_BASE) / W16_PAGE] != 1) return 0;
    return 1;
}
static void fault(void *p, const struct ciuki_w32_win16_args *r, const char *name)
{
    printf("NOTE guest fault %s", name);
    if (r) printf(" vector %u error %#x at %04x:%08x ss:esp %04x:%08x eax %08x ebx %08x ecx %08x edx %08x esi %08x edi %08x ds %04x es %04x fs %04x gs %04x",
                  r->vector, r->error_code, r->cs, r->eip, r->ss, r->esp, r->eax, r->ebx, r->ecx, r->edx, r->esi, r->edi, r->ds, r->es, r->fs, r->gs);
    printf("\n"); ((struct fixture *)p)->faults++;
}
/* fx-pointprint c31: --original serves every module of a directory of original Windows 98 files (the driver and what it
 * imports, e.g. UNIDRV.DLL), read once and kept for the run; names are matched without case as Windows' file system does. */
#define ORIGINAL_MODULES 8
static struct { char name[64]; uint8_t *bytes; uint32_t size; } originals[ORIGINAL_MODULES];
static int original_module(const char *name, const uint8_t **bytes, uint32_t *size, char *path, uint32_t capacity)
{
    const char *base = strrchr(name, '\\'); base = base ? base + 1 : name;
    char lower[64]; size_t n = strlen(base);
    if (!n || n >= sizeof(lower)) return 2;
    for (size_t k = 0; k <= n; k++) lower[k] = (char)(base[k] >= 'A' && base[k] <= 'Z' ? base[k] + 32 : base[k]);
    if (!strchr(lower, '.')) { if (n + 4 >= sizeof(lower)) return 2; strcat(lower, ".dll"); }
    /* fx-pointprint c32: CIUKI_W16_BUILTIN_DIBENG hides the media's DIBENG.DLL, so UNIDRV gets CiukiOS's builtin engine. */
    if (getenv("CIUKI_W16_BUILTIN_DIBENG") && !strcmp(lower, "dibeng.dll")) { printf("MODULE %s: hidden (builtin engine)\n", name); return 2; }
    unsigned k = 0;
    for (; k < ORIGINAL_MODULES && originals[k].bytes; k++) if (!strcmp(originals[k].name, lower)) break;
    if (k == ORIGINAL_MODULES) return 2;
    if (!originals[k].bytes) {
        char file[600]; snprintf(file, sizeof(file), "%s/%s", original_dir, lower);
        FILE *in = fopen(file, "rb"); if (!in) { printf("MODULE %s: not on the media set\n", name); return 2; }
        uint8_t *b = malloc(1u << 20); assert(b);
        size_t got = fread(b, 1, 1u << 20, in); fclose(in);
        if (!got || got == (1u << 20)) { free(b); return 2; }
        snprintf(originals[k].name, sizeof(originals[k].name), "%s", lower); originals[k].bytes = b; originals[k].size = (uint32_t)got;
    }
    printf("MODULE %s -> %s (%u bytes)\n", name, originals[k].name, originals[k].size);
    *bytes = originals[k].bytes; *size = originals[k].size;
    snprintf(path, capacity, "C:\\WINDOWS\\SYSTEM\\%s", base);
    for (char *c = path; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
    return 0;
}
static unsigned long traced;
static void trace(void *p, const char *module, unsigned ordinal, const char *name)
{
    (void)p; if (original_dir && getenv("CIUKI_W16_TRACE") && traced++ < 20000) printf("CALL %s.%u %s\n", module, ordinal, name ? name : "");
}
/* The DOS file service of the --original mode (INT 21h as the host's _lopen/_lread/_llseek/_lclose and the DOS calls of the
 * drivers reach it): read-only, a file is the media set's file of the same name (C:\WINDOWS\SYSTEM\PSCRIPT.INI ->
 * <dir>/pscript.ini); creation and writing are refused (access denied), FindFirst/FindNext enumerate the set. */
static struct w16_host *original_host;
static FILE *dos_files[16];
static char dos_find[16];
static unsigned dos_find_at;
static int dos_name(uint32_t far, char *lower, unsigned cap)
{
    char path[260]; unsigned n = 0;
    for (; n + 1 < sizeof(path); n++) { const uint8_t *c = w16_host_pointer(original_host, far + n, 1, 0); if (!c) return 0; path[n] = (char)*c; if (!*c) break; }
    path[n] = 0;
    const char *base = strrchr(path, '\\'); base = base ? base + 1 : path;
    if (strlen(base) + 1 > cap) return 0;
    for (n = 0; base[n]; n++) lower[n] = (char)(base[n] >= 'A' && base[n] <= 'Z' ? base[n] + 32 : base[n]);
    lower[n] = 0;
    printf("DOS name %s\n", path);
    return 1;
}
static int dos_match(const char *pattern, const char *name)             /* "*.spd" style */
{
    if (*pattern == '*') { const char *dot = strchr(pattern, '.'), *ndot = strrchr(name, '.'); return !dot || (ndot && atom_same(dot, ndot)); }
    return atom_same(pattern, name);
}
#include <dirent.h>
static int dos_next(uint32_t dta)
{
    DIR *d = opendir(original_dir); if (!d) return 0;
    struct dirent *e; unsigned k = 0; int found = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !dos_match(dos_find, e->d_name)) continue;
        if (k++ < dos_find_at) continue;
        char file[600]; snprintf(file, sizeof(file), "%s/%s", original_dir, e->d_name);
        FILE *in = fopen(file, "rb"); long size = 0; if (in) { fseek(in, 0, SEEK_END); size = ftell(in); fclose(in); }
        uint8_t *out = w16_host_pointer(original_host, dta, 43, 1); if (!out) break;
        memset(out, 0, 43); out[21] = 0x20; out[26] = (uint8_t)size; out[27] = (uint8_t)(size >> 8); out[28] = (uint8_t)(size >> 16); out[29] = (uint8_t)(size >> 24);
        for (unsigned j = 0; j < 12 && e->d_name[j]; j++) out[30 + j] = (uint8_t)(e->d_name[j] >= 'a' && e->d_name[j] <= 'z' ? e->d_name[j] - 32 : e->d_name[j]);
        dos_find_at++; found = 1; break;
    }
    closedir(d); return found;
}
static uint32_t dos_dta;
static char work_dir[300];                                               /* writable: <dir>/work (created by the test) */
static long work_written;                                                /* bytes written there, bounded */
#define WORK_LIMIT (8L << 20)
static FILE *dos_open_file(const char *name, const char *mode, int *in_work)
{
    char file[700]; snprintf(file, sizeof(file), "%s/%s", work_dir, name);
    FILE *f = work_dir[0] ? fopen(file, mode) : NULL;
    if (f) { *in_work = 1; return f; }
    *in_work = 0;
    if (mode[0] != 'r' || strchr(mode, '+')) return NULL;
    snprintf(file, sizeof(file), "%s/%s", original_dir, name); return fopen(file, mode);
}
static uint32_t fake_dos(void *p, struct w16_task *t, struct ciuki_w32_win16_args *r)
{
    (void)p; (void)t;
    if (!r) { for (unsigned k = 5; k < 16; k++) if (dos_files[k]) { fclose(dos_files[k]); dos_files[k] = NULL; } return 0; }   /* the task ended */
    unsigned ah = (r->eax >> 8) & 255; r->eflags &= ~1u;
    char name[64];
    switch (ah) {
    case 0x1a: dos_dta = (uint32_t)r->ds << 16 | (r->edx & 0xffff); return 0;
    case 0x2f: r->es = (uint16_t)(dos_dta >> 16); r->ebx = (r->ebx & 0xffff0000u) | (dos_dta & 0xffff); return 0;
    case 0x3d: {
        if (!dos_name((uint32_t)r->ds << 16 | (r->edx & 0xffff), name, sizeof(name))) { r->eax = 2; r->eflags |= 1; return 0; }
        int in_work; FILE *in = dos_open_file(name, (r->eax & 3) ? "r+b" : "rb", &in_work);
        if (!in && (r->eax & 3)) { printf("DOS open %s for writing refused (not in the work directory)\n", name); r->eax = 5; r->eflags |= 1; return 0; }
        unsigned k = 5; while (k < 16 && dos_files[k]) k++;
        if (!in || k == 16) { if (in) fclose(in); printf("DOS open %s: not found\n", name); r->eax = 2; r->eflags |= 1; return 0; }
        dos_files[k] = in; r->eax = k; printf("DOS open %s -> %u\n", name, k); return 0;
    }
    case 0x3c: case 0x5b: {
        if (!dos_name((uint32_t)r->ds << 16 | (r->edx & 0xffff), name, sizeof(name)) || !work_dir[0]) { r->eax = 5; r->eflags |= 1; return 0; }
        char file[700]; snprintf(file, sizeof(file), "%s/%s", work_dir, name);
        FILE *out = fopen(file, "w+b"); unsigned k = 5; while (k < 16 && dos_files[k]) k++;
        if (!out || k == 16) { if (out) fclose(out); r->eax = 4; r->eflags |= 1; return 0; }
        dos_files[k] = out; r->eax = k; printf("DOS create %s -> %u (work)\n", name, k); return 0;
    }
    case 0x41: {
        if (!dos_name((uint32_t)r->ds << 16 | (r->edx & 0xffff), name, sizeof(name))) { r->eax = 2; r->eflags |= 1; return 0; }
        char file[700]; snprintf(file, sizeof(file), "%s/%s", work_dir, name);
        if (!work_dir[0] || remove(file)) { r->eax = 2; r->eflags |= 1; } return 0;
    }
    case 0x43: {                                                         /* get attributes: exists? (set: accepted) */
        if (!dos_name((uint32_t)r->ds << 16 | (r->edx & 0xffff), name, sizeof(name))) { r->eax = 2; r->eflags |= 1; return 0; }
        if (!strcmp(name, "windows") || !strcmp(name, "system")) { if (!(r->eax & 255)) r->ecx = (r->ecx & 0xffff0000u) | 0x10; return 0; }   /* the two directories */
        int in_work; FILE *f = dos_open_file(name, "rb", &in_work);
        if (!f) { r->eax = 2; r->eflags |= 1; return 0; }
        fclose(f); if (!(r->eax & 255)) r->ecx = (r->ecx & 0xffff0000u) | 0x20; return 0;
    }
    case 0x60: {                                                         /* TRUENAME: the name, upper case */
        char path[128]; unsigned n = 0; uint32_t in = (uint32_t)r->ds << 16 | (r->esi & 0xffff), out = (uint32_t)r->es << 16 | (r->edi & 0xffff);
        for (; n + 1 < sizeof(path); n++) { const uint8_t *c = w16_host_pointer(original_host, in + n, 1, 0); if (!c) break; path[n] = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c); if (!*c) break; }
        path[n] = 0; uint8_t *o = w16_host_pointer(original_host, out, n + 1, 1);
        if (!o) { r->eax = 3; r->eflags |= 1; return 0; }
        memcpy(o, path, n + 1); return 0;
    }
    case 0x3e: { unsigned k = r->ebx & 0xffff; if (k < 16 && dos_files[k]) { fclose(dos_files[k]); dos_files[k] = NULL; return 0; } r->eax = 6; r->eflags |= 1; return 0; }
    case 0x3f: {
        unsigned k = r->ebx & 0xffff, n = r->ecx & 0xffff;
        if (k >= 16 || !dos_files[k]) { r->eax = 6; r->eflags |= 1; return 0; }
        uint8_t *out = n ? w16_host_pointer(original_host, (uint32_t)r->ds << 16 | (r->edx & 0xffff), n, 1) : NULL;
        if (n && !out) { r->eax = 5; r->eflags |= 1; return 0; }
        r->eax = n ? (uint32_t)fread(out, 1, n, dos_files[k]) : 0; return 0;
    }
    case 0x40: {
        unsigned k = r->ebx & 0xffff, n = r->ecx & 0xffff;
        if (k >= 16 || !dos_files[k]) { r->eax = 6; r->eflags |= 1; return 0; }
        const uint8_t *in = n ? w16_host_pointer(original_host, (uint32_t)r->ds << 16 | (r->edx & 0xffff), n, 0) : NULL;
        if ((n && !in) || work_written + n > WORK_LIMIT) { r->eax = 5; r->eflags |= 1; return 0; }
        if (!n) { r->eax = 0; return 0; }                                  /* truncation at the position: not needed by these drivers */
        size_t w = fwrite(in, 1, n, dos_files[k]); work_written += (long)w; r->eax = (uint32_t)w; return 0;
    }
    case 0x42: {
        unsigned k = r->ebx & 0xffff; long at = (long)((r->ecx & 0xffff) << 16 | (r->edx & 0xffff));
        if (k >= 16 || !dos_files[k] || fseek(dos_files[k], at, (int)(r->eax & 255)) ) { r->eax = 6; r->eflags |= 1; return 0; }
        long pos = ftell(dos_files[k]); r->eax = (uint32_t)pos & 0xffff; r->edx = (uint32_t)pos >> 16; return 0;
    }
    case 0x4e: {
        if (!dos_name((uint32_t)r->ds << 16 | (r->edx & 0xffff), dos_find, sizeof(dos_find))) { r->eax = 18; r->eflags |= 1; return 0; }
        dos_find_at = 0;
        if (!dos_next(dos_dta)) { r->eax = 18; r->eflags |= 1; } return 0;
    }
    case 0x4f: if (!dos_next(dos_dta)) { r->eax = 18; r->eflags |= 1; } return 0;
    case 0x57: if (!(r->eax & 255)) { r->ecx = 0; r->edx = (r->edx & 0xffff0000u) | 0x2721; } return 0;   /* 1999-09-01 00:00 */
    case 0x71: printf("DOS LFN %#x refused (7100h)\n", r->eax & 0xffff); r->eax = 0x7100; r->eflags |= 1; return 0;
    case 0x19: r->eax = (r->eax & 0xffffff00u) | 2; return 0;            /* C: */
    case 0x2a: r->ecx = (r->ecx & 0xffff0000u) | 1999; r->edx = (r->edx & 0xffff0000u) | 0x0901; r->eax = (r->eax & 0xffffff00u) | 3; return 0;   /* a fixed date: Wednesday 1999-09-01 */
    case 0x2c: r->ecx = (r->ecx & 0xffff0000u) | 0x0c00; r->edx &= 0xffff0000u; return 0;                                                        /* 12:00:00.00 */
    case 0x47: { uint8_t *o = w16_host_pointer(original_host, (uint32_t)r->ds << 16 | (r->esi & 0xffff), 8, 1); if (o) memcpy(o, "WINDOWS", 8); return 0; }
    default: printf("DOS function %#x (AX %#x) not served\n", ah, r->eax & 0xffff); r->eax = 1; r->eflags |= 1; return 0;
    }
}
static void observe(void *p, int set, uint16_t id, const char *profile, uint32_t result)
{
    (void)p; printf("PRINTERDATA %s %s -> %u\n", set ? "set" : "get", id ? (id == 1 ? "#DEFAULT_DEVMODE" : "#DEFAULT_MODEL") : profile, result);
}
static void demand(void *p, const char *module, unsigned ordinal, const char *name, int found)
{
    (void)p; printf("DEMAND %s.%u %s %s\n", module, ordinal, name ? name : "", found ? "found" : "missing");
}
static uint32_t open_module(void *p, const char *name, const uint8_t **bytes, uint32_t *size, char *path, uint32_t capacity)
{
    struct fixture *f = p;
    assert(capacity > 32);
    if (original_dir) return (uint32_t)original_module(name, bytes, size, path, capacity);
    if (user_dib && !strcmp(name, "C:\\WINDOWS\\SYSTEM\\DIBENG.DLL")) { *bytes = user_dib; *size = user_dib_bytes; strcpy(path, name); return 0; }   /* c32 */
    if (f->band && !strcmp(name, "C:\\WINDOWS\\SYSTEM\\TESTBAND.DRV")) { *bytes = f->band; *size = f->band_bytes; strcpy(path, name); return 0; }
    if (strcmp(name, "C:\\WINDOWS\\SYSTEM\\TESTPRN.DRV") && (!probe_name || strcmp(name, probe_name))) return 2;
    *bytes = f->driver; *size = f->driver_bytes; strcpy(path, name); return 0;
}
/* The spooler side of OpenJob...DeleteJob. */
static int32_t sp_open(void *p, const char *output, const char *title, uint16_t dc)
{
    struct fixture *f = p; (void)dc;
    if (f->refuse_open) return W16_SP_OUTOFDISK;
    assert(!f->job_open);
    snprintf(f->output, sizeof(f->output), "%s", output); snprintf(f->title, sizeof(f->title), "%s", title);
    f->job_open = 1; f->jobs_opened++; f->spooled = 0; return 77;
}
static int32_t sp_write(void *p, int32_t job, const uint8_t *data, uint32_t bytes)
{
    struct fixture *f = p; assert(job == 77 && f->job_open);
    if (bytes > SPOOL_MAX - f->spooled) return W16_SP_OUTOFDISK;
    memcpy(f->spool + f->spooled, data, bytes); f->spooled += bytes;
    if (f->cancel_after_writes && ++f->writes == f->cancel_after_writes) f->cancel = 1;
    return (int32_t)bytes;
}
static int32_t sp_page(void *p, int32_t job, int start)
{
    struct fixture *f = p; assert(job == 77 && f->job_open);
    if (start) f->pages_started++; else f->pages_ended++;
    return 1;
}
static int32_t sp_finish(void *p, int32_t job, int remove)
{
    struct fixture *f = p; assert(job == 77 && f->job_open);
    f->job_open = 0; if (remove) f->removed++; else f->committed++;
    return 1;
}
static const struct w16_spool_ops spool_ops = {sp_open, sp_write, sp_page, sp_finish};

/* ------------------------------------------------------------------ an enhanced metafile, built record by record */
struct emf { uint8_t b[16384]; uint32_t n, start, records; };
static void p32(struct emf *e, uint32_t v) { for (int k = 0; k < 4; k++) e->b[e->n++] = (uint8_t)(v >> (8 * k)); }
static void p16(struct emf *e, uint32_t v) { e->b[e->n++] = (uint8_t)v; e->b[e->n++] = (uint8_t)(v >> 8); }
static void w32(uint8_t *at, uint32_t v) { for (int k = 0; k < 4; k++) at[k] = (uint8_t)(v >> (8 * k)); }
static void page_begin(struct emf *e, uint32_t width, uint32_t height)
{
    e->start = e->n; e->records = 1;
    uint8_t h[88] = {0};
    w32(h, 1); w32(h + 4, 88); w32(h + 40, 0x464d4520u); w32(h + 44, 0x10000); w32(h + 72, width); w32(h + 76, height);
    memcpy(e->b + e->n, h, 88); e->n += 88;
}
static void record(struct emf *e, uint32_t type, const uint32_t *v, unsigned count)
{
    p32(e, type); p32(e, 8 + 4 * count); for (unsigned k = 0; k < count; k++) p32(e, v[k]); e->records++;
}
static void page_end(struct emf *e)
{
    uint32_t eof[3] = {0, 0, 20}; record(e, 14, eof, 3);
    w32(e->b + e->start + 48, e->n - e->start); w32(e->b + e->start + 52, e->records);
}
static void text_a(struct emf *e, int32_t x, int32_t y, const char *s)
{
    uint32_t n = (uint32_t)strlen(s), pad = (n + 3) & ~3u, size = 76 + pad;
    p32(e, 83); p32(e, size); for (int k = 0; k < 4; k++) p32(e, 0);   /* rclBounds */
    p32(e, 1); p32(e, 0x3f800000); p32(e, 0x3f800000); p32(e, (uint32_t)x); p32(e, (uint32_t)y); p32(e, n); p32(e, 76);
    p32(e, 0); for (int k = 0; k < 4; k++) p32(e, 0); p32(e, 0);
    memcpy(e->b + e->n, s, n); memset(e->b + e->n + n, 0, pad - n); e->n += pad; e->records++;
}
static void text_w(struct emf *e, int32_t x, int32_t y, const char *s)
{
    uint32_t n = (uint32_t)strlen(s), bytes = 2 * n, pad = (bytes + 3) & ~3u, size = 76 + pad;
    p32(e, 84); p32(e, size); for (int k = 0; k < 4; k++) p32(e, 0);
    p32(e, 1); p32(e, 0x3f800000); p32(e, 0x3f800000); p32(e, (uint32_t)x); p32(e, (uint32_t)y); p32(e, n); p32(e, 76);
    p32(e, 0); for (int k = 0; k < 4; k++) p32(e, 0); p32(e, 0);
    for (uint32_t k = 0; k < n; k++) p16(e, (uint8_t)s[k]);
    while (e->n % 4) e->b[e->n++] = 0;
    e->records++;
}
static void font_ex(struct emf *e, uint32_t index, int32_t height, const char *face, int italic)
{
    p32(e, 82); p32(e, 332); p32(e, index); p32(e, (uint32_t)height); p32(e, 0); p32(e, 0); p32(e, 0); p32(e, 400);
    for (int k = 0; k < 8; k++) e->b[e->n++] = k == 0 && italic ? 1 : 0;   /* lfItalic first */
    for (int k = 0; k < 32; k++) p16(e, k < (int)strlen(face) ? (uint8_t)face[k] : 0);
    for (int k = 0; k < 332 - 104; k++) e->b[e->n++] = 0;
    e->records++;
}
static void font(struct emf *e, uint32_t index, int32_t height, const char *face) { font_ex(e, index, height, face, 0); }
/* EMR_STRETCHDIBITS of a 1-bpp top-down 20x9 DIB, the layout of gdi32/printing.c print_emf_page. */
static void dib(struct emf *e, int32_t x, int32_t y, uint8_t bits[9][4])
{
    uint32_t w = 20, h = 9, stride = 4, data = stride * h, start = e->n;
    p32(e, 81); p32(e, 128 + data); p32(e, 0); p32(e, 0); p32(e, 0); p32(e, 0);
    p32(e, (uint32_t)x); p32(e, (uint32_t)y); p32(e, 0); p32(e, 0); p32(e, w); p32(e, h);
    p32(e, 80); p32(e, 48); p32(e, 128); p32(e, data); p32(e, 0); p32(e, 0x00cc0020u); p32(e, w); p32(e, h);
    p32(e, 40); p32(e, w); p32(e, (uint32_t)-(int32_t)h); p16(e, 1); p16(e, 1); p32(e, 0); p32(e, data);
    p32(e, 0); p32(e, 0); p32(e, 2); p32(e, 0); p32(e, 0); p32(e, 0xffffff);
    assert(e->n - start == 128);
    for (uint32_t r = 0; r < h; r++) { memcpy(e->b + e->n, bits[r], 4); e->n += 4; }
    e->records++;
}
static const char *job_face = "Courier";       /* c31: CIUKI_W16_FACE in the --original mode */
static int32_t job_height = -40;               /* c31: CIUKI_W16_HEIGHT */
static void build_job(struct emf *e, uint8_t bits[9][4])
{
    memset(e, 0, sizeof(*e));
    /* Page 1 at twice the driver's resolution (1200x1600 for 600x800): every coordinate halves. */
    page_begin(e, 1200, 1600);
    font(e, 1, job_height, job_face); record(e, 37, (uint32_t[]){1}, 1);
    record(e, 24, (uint32_t[]){0x000000ff}, 1);
    text_a(e, 100, 200, "Hello, Ciuki");
    record(e, 38, (uint32_t[]){2, 0, 6, 0, 0x00ff00}, 5); record(e, 37, (uint32_t[]){2}, 1);
    record(e, 39, (uint32_t[]){3, 0, 0x0000ff, 0}, 4); record(e, 37, (uint32_t[]){3}, 1);
    record(e, 43, (uint32_t[]){20, 40, 220, 140}, 4);
    record(e, 42, (uint32_t[]){400, 400, 600, 500}, 4);
    record(e, 27, (uint32_t[]){10, 10}, 2); record(e, 54, (uint32_t[]){30, 50}, 2);
    page_end(e);
    /* Page 2 at the driver's own resolution. */
    page_begin(e, 600, 800);
    record(e, 37, (uint32_t[]){0x8000000au}, 1);
    text_w(e, 5, 7, "Woof");
    dib(e, 40, 60, bits);
    page_end(e);
}
/* The checksum testprn.c writes for a band: rows bottom-up, (sum*31+byte) & 0xffff. */
static unsigned band_sum(uint8_t bits[9][4])
{
    unsigned long s = 0;
    for (int r = 8; r >= 0; r--) for (int k = 0; k < 4; k++) s = (s * 31 + bits[r][k]) & 0xffff;
    return (unsigned)s;
}
static struct w16_host *host_new(struct fixture *f, unsigned *task)
{
    uint8_t *space = calloc(1, W16_MOCK_LINEAR_BYTES); assert(space);
    w16_mock_init(&f->mock, space, alloc, free);
    x86run_init(&f->run, &f->mock);
    struct w16_host *h = calloc(1, sizeof(*h)); assert(h);
    static const struct w16_host_ops plain = {.tid = tid, .wait = wait_word, .wake = wake_word, .pause = pause_cpu,
        .resolve = resolve, .probe = probe, .fault = fault},
        original = {.tid = tid, .wait = wait_word, .wake = wake_word, .pause = pause_cpu,
        .resolve = resolve, .probe = probe, .fault = fault, .demand = demand, .trace = trace, .dos = fake_dos};
    const struct w16_host_ops *ops_used = original_dir ? &original : &plain;
    static struct w16_run_ops runs; runs = x86run_ops;
    assert(!w16_host_init(h, ops_used, f, &w16_mock_memory_ops, &f->mock, &w16_ldt_mock_ops, &f->mock, &runs, &f->run, open_module, f));
    h->spool = &spool_ops; h->spool_cookie = f;
    assert(!w16_host_service_task(h, 16384, task));
    assert(h->token == f->tid);
    return h;
}
static void host_free(struct fixture *f, struct w16_host *h, unsigned task)
{
    w16_host_service_end(h, task);
    assert(!h->token);
    w16_host_destroy(h, 1); free(h);
    x86run_done(); free(f->mock.space);
}
static int driver_loaded(struct w16_host *h)
{
    for (unsigned m = 0; m < W16_MODULES_MAX; m++) if (h->loader.modules[m].state && !strcmp(h->loader.modules[m].name, "TESTPRN")) return 1;
    return 0;
}
#define DRV "C:\\WINDOWS\\SYSTEM\\TESTPRN.DRV"
/* --probe <driver> <device>: an original Windows 9x printer driver the owner supplies (never in tracked files): Enable,
 * GDIINFO, Disable. Prints what happened; the exit code is 0 only when the driver enabled as a printer. */
static int probe_driver(const char *path, const char *device)
{
    FILE *file = fopen(path, "rb"); if (!file) { printf("PROBE cannot read %s\n", path); return 2; }
    static uint8_t image[1u << 20]; size_t n = fread(image, 1, sizeof(image), file); fclose(file);
    struct fixture *f = calloc(1, sizeof(*f)); assert(f);
    f->tid = 0x2203; f->driver = image; f->driver_bytes = (uint32_t)n; probe_name = "C:\\WINDOWS\\SYSTEM\\PROBE.DRV";
    unsigned task; struct w16_host *h = host_new(f, &task);
    struct w16prn *p = calloc(1, sizeof(*p)); assert(p);
    uint32_t e = w16prn_open(p, h, task, probe_name, device, "LPT1:");
    printf("PROBE open %s device \"%s\": %#x technology %u resolution %ux%u pdevice %u\n", path, device, e,
           e ? 0 : w16prn_gdiinfo(p, W16PRN_GI_TECHNOLOGY), e ? 0 : w16prn_gdiinfo(p, W16PRN_GI_HORZRES),
           e ? 0 : w16prn_gdiinfo(p, W16PRN_GI_VERTRES), e ? 0 : w16prn_gdiinfo(p, W16PRN_GI_DEVICESIZE));
    if (!e) printf("PROBE close %#x\n", w16prn_close(p));
    if (h->dying) { w16_host_destroy(h, 1); free(h); x86run_done(); free(f->mock.space); }
    else host_free(f, h, task);
    free(p); free(f); return e ? 1 : 0;
}
/* fx-pointprint c31: --original <dir> <driver> <device>: an original Windows 98 printer driver and the modules it imports,
 * from the owner's media (ignored input). Enable, GDIINFO, a one-page job, Disable; prints what happened. */
static int original_driver(const char *dir, const char *driver, const char *device);
static int dibeng_compare(const char *dir);
static void dibeng_unit(int with_user);
static void engine_unit(const char *ttf_path);
static void stock_unit(void);                                  /* c33 */
static const uint8_t *user_dib_image; static uint32_t user_dib_image_bytes;
static uint8_t *slurp(const char *path, uint32_t *size)
{
    FILE *file = fopen(path, "rb"); assert(file);
    uint8_t *bytes = malloc(1u << 20); assert(bytes);
    size_t n = fread(bytes, 1, 1u << 20, file); fclose(file);
    assert(n > 0 && n < (1u << 20)); *size = (uint32_t)n; return bytes;
}
static void band_tests(const uint8_t *driver, uint32_t driver_bytes, const uint8_t *band, uint32_t band_bytes);
/* fx-pointprint c31: the printer data of GDI.281/282 (prndata.c): the Windows 98 names and integer profiles, sizes, buffer
 * and printer refusals, named values (set, replace, delete, bounds) and the record file (round trip, refusals). */
static void printer_data_tests(void)
{
    struct w16_printer_data *d = calloc(1, sizeof(*d)); assert(d);
    uint8_t out[64]; uint32_t type = 0, need = 0;
    w16_pd_init(d, "HP LaserJet 4", "HP LaserJet 4");
    assert(w16_pd_get(d, "Other", W16_PD_DEFAULT_MODEL, 0, &type, out, 64, &need) == 1801);
    assert(w16_pd_get(d, 0, W16_PD_DEFAULT_MODEL, 0, &type, out, 64, &need) == 87 && w16_pd_get(d, "HP LaserJet 4", 0, 0, &type, out, 64, &need) == 87);
    assert(!w16_pd_get(d, "hp laserjet 4", W16_PD_DEFAULT_MODEL, 0, &type, out, 64, &need) && need == 32 && type == 1 && !strcmp((char *)out, "HP LaserJet 4"));
    assert(!w16_pd_get(d, "HP LaserJet 4", 0, "Printer Driver", &type, out, 64, &need) && !strcmp((char *)out, "HP LaserJet 4"));
    assert(w16_pd_get(d, "HP LaserJet 4", W16_PD_DEFAULT_MODEL, 0, &type, out, 31, &need) == 234 && need == 32);
    assert(w16_pd_get(d, "HP LaserJet 4", W16_PD_DEFAULT_DEVMODE, 0, &type, out, 64, &need) == 2);          /* none stored */
    uint8_t dm[40]; for (unsigned k = 0; k < sizeof(dm); k++) dm[k] = (uint8_t)k;
    assert(!w16_pd_set(d, "HP LaserJet 4", W16_PD_DEFAULT_DEVMODE, 0, 3, dm, sizeof(dm)) && d->devmode_changed);
    assert(!w16_pd_get(d, "HP LaserJet 4", 0, "Default DevMode", &type, 0, 0, &need) && need == 40);          /* the size alone */
    assert(w16_pd_get(d, "HP LaserJet 4", W16_PD_DEFAULT_DEVMODE, 0, &type, out, 39, &need) == 234 && need == 40);
    assert(!w16_pd_get(d, "HP LaserJet 4", W16_PD_DEFAULT_DEVMODE, 0, &type, out, 64, &need) && type == 3 && !memcmp(out, dm, 40));
    assert(w16_pd_set(d, "HP LaserJet 4", W16_PD_DEFAULT_MODEL, 0, 1, (const uint8_t *)"x", 2) == 87);        /* the model is read-only */
    assert(w16_pd_get(d, "HP LaserJet 4", 0, "Installed Memory", &type, out, 64, &need) == 2);
    uint32_t mem = 2048; assert(!w16_pd_set(d, "HP LaserJet 4", 0, "Installed Memory", 4, (const uint8_t *)&mem, 4) && d->changed);
    assert(!w16_pd_get(d, "HP LaserJet 4", 0, "installed memory", &type, out, 64, &need) && type == 4 && need == 4 && !memcmp(out, &mem, 4));
    mem = 4096; assert(!w16_pd_set(d, "HP LaserJet 4", 0, "Installed Memory", 4, (const uint8_t *)&mem, 4) && d->pool_used == 4);   /* replaced in place */
    assert(!w16_pd_put(d, "Protocol", 1, (const uint8_t *)"TBCP", 5) && d->pool_used == 9);
    static uint8_t file[W16_PD_FILE_MAX]; uint32_t n = 0;
    assert(!w16_pd_save(d, file, sizeof(file), &n) && n == 12 + (2 + 16 + 8 + 4) + (2 + 8 + 8 + 5));
    assert(!w16_pd_set(d, "HP LaserJet 4", 0, "Installed Memory", 0, 0, 0) && d->pool_used == 5);           /* NULL data deletes */
    assert(w16_pd_set(d, "HP LaserJet 4", 0, "Installed Memory", 0, 0, 0) == 2);
    assert(!w16_pd_load(d, file, n) && !d->changed && !w16_pd_get(d, "HP LaserJet 4", 0, "Installed Memory", &type, out, 64, &need) && !memcmp(out, &mem, 4));
    assert(!w16_pd_get(d, "HP LaserJet 4", 0, "Protocol", &type, out, 64, &need) && !strcmp((char *)out, "TBCP") && type == 1);
    file[8] = 3; assert(w16_pd_load(d, file, n) == 13 && !d->pool_used);                                    /* a wrong count: refused whole */
    file[8] = 2; assert(w16_pd_load(d, file, n - 1) == 13 && w16_pd_load(d, file, n + 0) == 0);
    file[0] = 'X'; assert(w16_pd_load(d, file, n) == 13); file[0] = 'W';
    static uint8_t big[W16_PD_DATA_MAX + 1];
    assert(w16_pd_put(d, "Huge", 3, big, sizeof(big)) == 8 && !w16_pd_put(d, "Huge", 3, big, W16_PD_DATA_MAX));
    char name[W16_PD_NAME + 1]; memset(name, 'n', W16_PD_NAME); name[W16_PD_NAME] = 0;
    assert(w16_pd_put(d, name, 1, (const uint8_t *)"a", 2) == 87 && w16_pd_put(d, "", 1, (const uint8_t *)"a", 2) == 87);
    unsigned added = 0; for (unsigned k = 0; k < W16_PD_VALUES + 2; k++) { char v[16]; snprintf(v, sizeof(v), "V%u", k); if (!w16_pd_put(d, v, 4, (const uint8_t *)&k, 4)) added++; }
    assert(added == W16_PD_VALUES - 1);                                             /* 64 values in all (the refused load left the store empty; "Huge" is one) */
    assert(w16_pd_set_devmode(d, big, W16_PD_DEVMODE_MAX + 1) == 8);
    free(d);
    printf("PASS c31 printer data (GDI.281/282): Default DevMode / Printer Driver / PrinterDriverData as Windows 98's GDI.EXE names them, sizes, ERROR_MORE_DATA, unknown printer, bounds, the record file\n");
}
static struct w16prn_face faces[W16PRN_FACES];
int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IONBF, 0);
    if (argc == 4 && !strcmp(argv[1], "--probe")) return probe_driver(argv[2], argv[3]);
    if (argc == 5 && !strcmp(argv[1], "--original")) return original_driver(argv[2], argv[3], argv[4]);
    if (argc == 4 && !strcmp(argv[1], "--dibcompare")) {
        char path[512]; snprintf(path, sizeof(path), "%s/CIUKIOS.CFN", argv[3]); faces[0].bytes = slurp(path, &faces[0].size);
        return dibeng_compare(argv[2]);
    }
    assert(argc == 4 || argc == 5);
    FILE *file = fopen(argv[1], "rb"); assert(file);
    static uint8_t driver[65536]; size_t n = fread(driver, 1, sizeof(driver), file); fclose(file);
    assert(n > 64 && n < sizeof(driver));
    static const char *const names[W16PRN_FACES] = {"CIUKIOS.CFN", "NOTOSERF.CFN", "INCONSOL.CFN"};
    for (unsigned k = 0; k < W16PRN_FACES; k++) {
        char path[512]; snprintf(path, sizeof(path), "%s/%s", argv[3], names[k]);
        faces[k].bytes = slurp(path, &faces[k].size);
    }
    printer_data_tests();
    uint32_t band_bytes; uint8_t *band = slurp(argv[2], &band_bytes);
    struct fixture *f = calloc(1, sizeof(*f)); assert(f);
    f->tid = 0x2201; f->driver = driver; f->driver_bytes = (uint32_t)n;
    unsigned task; struct w16_host *h = host_new(f, &task);
    static struct emf job; uint8_t bits[9][4]; uint32_t job_error;
    for (int r = 0; r < 9; r++) for (int k = 0; k < 4; k++) bits[r][k] = (uint8_t)(r * 37 + k * 11 + 1);
    build_job(&job, bits);

    /* 1. Enable twice: GDIINFO, then the PDEVICE. */
    struct w16prn *p = calloc(1, sizeof(*p)); assert(p);
    assert(!w16prn_open(p, h, task, DRV, "Test Printer", "LPT1:"));
    assert(w16prn_gdiinfo(p, W16PRN_GI_TECHNOLOGY) == W16PRN_DT_RASPRINTER);
    assert(w16prn_gdiinfo(p, W16PRN_GI_HORZRES) == 600 && w16prn_gdiinfo(p, W16PRN_GI_VERTRES) == 800);
    assert(w16prn_gdiinfo(p, 0) == 0x030a && driver_loaded(h));
    printf("PASS GDIINFO through Enable(GETGDIINFO) and the PDEVICE through Enable(INITPDEVICE)\n");
    int16_t answer;
    assert(!w16prn_query_escape(p, W16PRN_STARTDOC, &answer) && answer == 1);
    assert(!w16prn_query_escape(p, 4099, &answer) && answer == 0);
    printf("PASS QUERYESCSUPPORT through Control\n");

    /* 2. The two-page job. */
    job_error = w16prn_print_emf(p, "Report", job.b, job.n);
    f->spool[f->spooled < SPOOL_MAX ? f->spooled : SPOOL_MAX - 1] = 0;
    if (job_error) printf("job error %#x last escape %d spooled:\n%s\n", job_error, p->last_escape, f->spool);
    assert(!job_error);
    assert(f->jobs_opened == 1 && f->committed == 1 && !f->removed && !f->job_open);
    assert(!strcmp(f->output, "LPT1:") && !strcmp(f->title, "Report"));
    assert(f->pages_started == 2 && f->pages_ended == 2);
    char expected[4096]; int at = 0;
    at += snprintf(expected + at, sizeof(expected) - at, "%%TPCL Report\n");
    at += snprintf(expected + at, sizeof(expected) - at, "T 50 100 -20 Courier 1 \"Hello, Ciuki\"\n");
    at += snprintf(expected + at, sizeof(expected) - at, "O 6 2 10,20 110,70 pen 3 65280 brush 255\n");
    f->spool[f->spooled] = 0;
    printf("SPOOL\n%s", f->spool);
    assert(!strncmp(f->spool, expected, (size_t)at));
    const char *ellipse = strstr(f->spool, "O 18 25 300,225 ");   /* the polyline GDI drew for the declined ellipse */
    assert(ellipse);
    assert(strstr(f->spool, "O 18 2 5,5 15,25 pen 3 65280\nPAGE 1\n"));
    /* c33: page 2 selects the stock OEM_FIXED_FONT, which reaches the driver as Windows 98's LOGFONT (12x8 "Terminal") */
    char tail[256]; snprintf(tail, sizeof(tail), "T 5 7 12 Terminal 0 \"Woof\"\nD 40 60 20 9 20 9 %u\nPAGE 2\nEND\n", band_sum(bits));
    assert(f->spooled >= strlen(tail) && !strcmp(f->spool + f->spooled - strlen(tail), tail));
    printf("PASS a two-page EMF job reaches the driver (ExtTextOut, Output, simulated ellipse, StretchDIBits band) and the spooler\n");

    /* 3. A driver without a device font: without GDI faces the job is removed, nothing committed; with them GDI realizes
     * its raster font and the driver's ExtTextOut receives that FONTINFO (dfType 0, the cell, the face). */
    assert(!w16prn_close(p) && !driver_loaded(h));
    assert(!w16prn_open(p, h, task, DRV, "NoFont", "LPT2:"));
    f->committed = f->removed = 0;
    assert(w16prn_print_emf(p, "No font", job.b, job.n) == W16PRN_E_UNSUPPORTED);
    assert(!f->committed && f->removed == 1 && !f->job_open && !p->document);
    printf("PASS no device font and no GDI faces: ABORTDOC, DeleteJob, nothing printed\n");
    w16prn_set_faces(p, faces);
    f->removed = 0;
    job_error = w16prn_print_emf(p, "GDI font", job.b, job.n);
    f->spool[f->spooled] = 0;
    if (job_error) printf("GDI font job error %#x\n%s\n", job_error, f->spool);
    assert(!job_error && f->committed == 1 && !f->removed);
    /* Page 1: Courier (the fixed face), a 40-pixel character height on the 1200x1600 page halves to 20 on the driver's
     * 600x800: scale (20 + 6) / 13 = 2, the cell 32 rows; page 2's OEM_FIXED_FONT is ten points at 75 dpi: em 10, scale 1. */
    assert(strstr(f->spool, "G 50 100 0 32 Inconsolata \"Hello, Ciuki\"\n") && strstr(f->spool, "G 5 7 0 16 Inconsolata \"Woof\"\n"));
    printf("PASS no device font: GDI realizes its raster font and the driver's ExtTextOut draws it\n");

    /* 4. Cancellation during the first page. */
    f->removed = f->committed = 0; f->cancel = 0; f->writes = 0; f->cancel_after_writes = 2; p->cancel = &f->cancel;
    assert(!w16prn_close(p) && !w16prn_open(p, h, task, DRV, "Test Printer", "LPT1:"));
    p->cancel = &f->cancel;
    assert(w16prn_print_emf(p, "Cancelled", job.b, job.n) == W16PRN_E_CANCELLED);
    assert(f->removed == 1 && !f->committed && !f->job_open);
    f->cancel_after_writes = 0; f->cancel = 0;
    printf("PASS cancellation aborts the document and removes the job\n");

    /* 5. Damaged spool files. */
    static struct emf bad; bad = job; w32(bad.b + 48, bad.n + 4);
    int opened = f->jobs_opened;
    assert(w16prn_print_emf(p, "Truncated", bad.b, bad.n) == W16PRN_E_FORMAT && f->jobs_opened == opened);
    bad = job; w32(bad.b + 88 + 332, 100);   /* the record after the font: an unknown type */
    f->removed = 0;
    assert(w16prn_print_emf(p, "Unknown record", bad.b, bad.n) == W16PRN_E_FORMAT);
    assert(f->removed == 1 && !f->job_open && !f->committed);
    printf("PASS a damaged spool file prints nothing (truncated: no job; unknown record: job removed)\n");

    /* 6. The spooler is out of disk: OpenJob's SP_OUTOFDISK comes back through STARTDOC. */
    f->refuse_open = 1;
    assert(w16prn_print_emf(p, "Full", job.b, job.n) == W16PRN_E_ESCAPE && p->last_escape == W16_SP_OUTOFDISK && !p->document);
    f->refuse_open = 0;
    printf("PASS OpenJob SP_OUTOFDISK fails STARTDOC with the driver's answer\n");

    /* 7. DeleteDC with an open document: ABORTDOC, then Disable. */
    f->removed = 0;
    assert(!w16prn_start_doc(p, "Left open") && f->job_open);
    assert(!w16prn_close(p) && f->removed == 1 && !f->job_open && !driver_loaded(h));
    printf("PASS DeleteDC aborts an open document and releases the driver\n");

    /* 8. Refusals: Enable answers 0; a display driver's GDIINFO. The driver is released each time. */
    assert(w16prn_open(p, h, task, DRV, "Refuse", "LPT1:") == W16PRN_E_ENABLE && !driver_loaded(h));
    assert(w16prn_open(p, h, task, DRV, "Display", "LPT1:") == W16PRN_E_NOT_DRIVER && !driver_loaded(h));
    assert(w16prn_open(p, h, task, "C:\\WINDOWS\\SYSTEM\\NONE.DRV", "Test Printer", "LPT1:") == 2);
    printf("PASS refusals: Enable failure, a display driver, a missing file; nothing stays loaded\n");
    host_free(f, h, task);

    /* 9. A driver that faults: the host ends (as any faulting Win16 task ends it); the spooler job is removed by the
     * caller (the spooler process sees the error). */
    memset(f, 0, sizeof(*f)); f->tid = 0x2202; f->driver = driver; f->driver_bytes = (uint32_t)n;
    h = host_new(f, &task);
    assert(!w16prn_open(p, h, task, DRV, "Crash", "LPT1:"));
    uint32_t e = w16prn_print_emf(p, "Crash", job.b, job.n);
    assert(e && e < W16PRN_E_NOT_DRIVER && h->dying && f->faults == 1 && f->job_open);
    (void)w16prn_close(p);
    printf("PASS a faulting driver ends the host with error %u; the open job is left to the spooler to remove\n", e);
    w16_host_destroy(h, 1); free(h); x86run_done(); free(f->mock.space);
    free(p); free(f);
    band_tests(driver, (uint32_t)n, band, band_bytes);
    stock_unit();                                                       /* c33 */
    engine_unit(getenv("CIUKI_W16_OUTLINE_TTF"));                       /* c32: Windows 98's engine font, FD_QUERY_OUTLINE */
    dibeng_unit(0);                                                     /* c32: the builtin DIB engine */
    if (argc == 5) { user_dib_image = slurp(argv[4], &user_dib_image_bytes); dibeng_unit(1); free((void *)user_dib_image); }
    free(band); for (unsigned k = 0; k < W16PRN_FACES; k++) free((void *)faces[k].bytes);
    return 0;
}

/* ------------------------------------------------------------------ fx-pointprint c29: the banding driver */
#define BAND_DRV "C:\\WINDOWS\\SYSTEM\\TESTBAND.DRV"
#define PW 256
#define PH 96
static uint8_t pages[2][PH][PW / 8];
static unsigned page_count;
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c - 'a' + 10; }
/* The spooled page bitmaps ("R <y> <hex>" lines; "PAGE n" ends a page). Returns the pages seen. */
static unsigned assemble(const char *spool)
{
    memset(pages, 0xff, sizeof(pages)); page_count = 0;
    for (const char *at = spool; *at;) {
        const char *end = strchr(at, '\n'); if (!end) break;
        if (at[0] == 'R' && at[1] == ' ' && page_count < 2) {
            int y = atoi(at + 2); const char *hex = strchr(at + 2, ' ') + 1;
            assert(y >= 0 && y < PH && end - hex == PW / 4);
            for (int k = 0; k < PW / 8; k++) pages[page_count][y][k] = (uint8_t)(hexv(hex[2 * k]) << 4 | hexv(hex[2 * k + 1]));
        } else if (!strncmp(at, "PAGE ", 5)) page_count++;
        at = end + 1;
    }
    return page_count;
}
static int black(unsigned pg, int x, int y) { return !(pages[pg][y][x / 8] >> (7 - x % 8) & 1); }
/* The page: device units equal the driver's (256 x 96), so no scaling. */
static void build_band_job(struct emf *e, int with_text)
{
    memset(e, 0, sizeof(*e));
    page_begin(e, PW, PH);
    record(e, 39, (uint32_t[]){1, 0, 0, 0}, 4); record(e, 37, (uint32_t[]){1}, 1); record(e, 37, (uint32_t[]){0x80000008u}, 1);
    record(e, 43, (uint32_t[]){10, 20, 40, 50}, 4);                                       /* solid, no outline, across bands */
    record(e, 37, (uint32_t[]){0x80000007u}, 1); record(e, 37, (uint32_t[]){0x80000005u}, 1);
    record(e, 43, (uint32_t[]){60, 20, 90, 50}, 4);                                       /* outline only */
    record(e, 39, (uint32_t[]){2, 2, 0, 0}, 4); record(e, 37, (uint32_t[]){2}, 1); record(e, 37, (uint32_t[]){0x80000008u}, 1);
    record(e, 43, (uint32_t[]){100, 8, 130, 40}, 4);                                      /* HS_HORIZONTAL on an opaque background */
    record(e, 37, (uint32_t[]){0x80000007u}, 1); record(e, 27, (uint32_t[]){140, 5}, 2); record(e, 54, (uint32_t[]){200, 5}, 2);
    record(e, 37, (uint32_t[]){1}, 1); record(e, 37, (uint32_t[]){0x80000008u}, 1);
    /* EMR_POLYGON16: bounds, count, points */
    p32(e, 86); p32(e, 28 + 12); for (int k = 0; k < 4; k++) p32(e, 0); p32(e, 3); p16(e, 210); p16(e, 10); p16(e, 250); p16(e, 10); p16(e, 230); p16(e, 60); e->records++;
    record(e, 42, (uint32_t[]){150, 40, 190, 80}, 4);
    if (with_text) {
        font(e, 3, -13, "Arial"); record(e, 37, (uint32_t[]){3}, 1); record(e, 18, (uint32_t[]){1}, 1);
        text_a(e, 10, 60, "Hi");
        record(e, 22, (uint32_t[]){24}, 1); text_a(e, 60, 90, "Ab");
    }
    /* EMR_STRETCHDIBITS: an 8x4 24-bpp top-down checkerboard stretched to 16x8 at (220, 70). */
    {
        uint32_t data = 24 * 4, start = e->n;
        p32(e, 81); p32(e, 120 + data); for (int k = 0; k < 4; k++) p32(e, 0);
        p32(e, 220); p32(e, 70); p32(e, 0); p32(e, 0); p32(e, 8); p32(e, 4); p32(e, 80); p32(e, 40); p32(e, 120); p32(e, data); p32(e, 0);
        p32(e, 0x00cc0020u); p32(e, 16); p32(e, 8);
        p32(e, 40); p32(e, 8); p32(e, (uint32_t)-4); p16(e, 1); p16(e, 24); p32(e, 0); p32(e, data); p32(e, 0); p32(e, 0); p32(e, 0); p32(e, 0);
        assert(e->n - start == 120);
        for (int y = 0; y < 4; y++) for (int x = 0; x < 8; x++) { uint8_t v = (x + y) % 2 ? 0xff : 0; e->b[e->n++] = v; e->b[e->n++] = v; e->b[e->n++] = v; }
        e->records++;
    }
    page_end(e);
    page_begin(e, PW, PH);
    if (with_text) { font(e, 1, -13, "Arial"); record(e, 37, (uint32_t[]){1}, 1); text_a(e, 0, 0, "Pg2"); }
    else {
        /* fx-pointprint c35: every stock brush/pen GDI's EMF recorder now references (LTGRAY, GRAY, DKGRAY, DC_BRUSH, DC_PEN)
         * is accepted; DC_BRUSH and DC_PEN play as a fresh DC's white brush and black pen, the page's own defaults */
        static const uint32_t stock[] = {0x80000001u, 0x80000002u, 0x80000003u, 0x80000012u, 0x80000013u};
        /* fx-pointprint c36: the records of SetDCBrushColor/SetDCPenColor (Wine 10.0 emfdc.c, bytes of its EMF_DCBRUSH_BITS):
         * a created solid brush and a width-0 pen are selected, the old colour object is deleted while still selected and its
         * index is created again; the stock selections that follow leave the page as before */
        record(e, 37, (uint32_t[]){0x80000012u}, 1); record(e, 37, (uint32_t[]){0x80000013u}, 1);
        record(e, 39, (uint32_t[]){5, 0, 0x808080u, 0}, 4); record(e, 37, (uint32_t[]){5}, 1);
        record(e, 38, (uint32_t[]){6, 0, 0, 0, 0x00ff00u}, 5); record(e, 37, (uint32_t[]){6}, 1);
        record(e, 40, (uint32_t[]){5}, 1); record(e, 39, (uint32_t[]){5, 0, 0x0000ffu, 0}, 4); record(e, 37, (uint32_t[]){5}, 1);
        for (unsigned k = 0; k < 5; k++) record(e, 37, &stock[k], 1);
        record(e, 43, (uint32_t[]){0, 0, 4, 4}, 4);
    }
    page_end(e);
}
/* The CFN glyph of c (regular style) drawn at (x, y) at scale 1: every pixel of the 16-row cell matches. */
static int glyph_matches(unsigned pg, int x, int y, char c, unsigned *advance)
{
    const uint8_t *style = faces[W16PRN_FACE_SANS].bytes + 64, *rows = style + 95;
    unsigned w = style[c - 32]; *advance = w;
    for (unsigned r = 0; r < 16; r++) {
        unsigned v = rows[(c - 32) * 32 + 2 * r] | rows[(c - 32) * 32 + 2 * r + 1] << 8;
        for (unsigned px = 0; px < w; px++) if (black(pg, x + (int)px, y + (int)r) != (int)(v >> (15 - px) & 1)) {
            printf("glyph %c pixel %u,%u\n", c, px, r); return 0;
        }
    }
    return 1;
}
static void check_page(unsigned pg, int text_in_bitmap)
{
    for (int y = 20; y < 50; y++) for (int x = 10; x < 40; x++) assert(black(pg, x, y));
    assert(!black(pg, 9, 20) && !black(pg, 40, 20) && !black(pg, 10, 19) && !black(pg, 10, 50));
    assert(black(pg, 60, 20) && black(pg, 89, 20) && black(pg, 60, 49) && black(pg, 89, 49) && black(pg, 75, 20) && black(pg, 60, 35));
    assert(black(pg, 89, 35) && black(pg, 75, 49) && !black(pg, 90, 35) && !black(pg, 75, 50));
    for (int y = 21; y < 49; y++) for (int x = 61; x < 89; x++) assert(!black(pg, x, y));
    for (int y = 8; y < 40; y++) for (int x = 100; x < 130; x++) assert(black(pg, x, y) == (y % 8 == 3));
    for (int x = 140; x < 200; x++) assert(black(pg, x, 5) && !black(pg, x, 4) && !black(pg, x, 6));
    assert(!black(pg, 139, 5) && !black(pg, 200, 5));
    assert(black(pg, 230, 20) && black(pg, 230, 55) && !black(pg, 215, 40) && !black(pg, 245, 40) && !black(pg, 230, 61));
    assert(black(pg, 170, 60) && black(pg, 170, 40) && !black(pg, 151, 41) && !black(pg, 188, 78) && black(pg, 150, 60));
    for (int y = 0; y < 8; y++) for (int x = 0; x < 16; x++) assert(black(pg, 220 + x, 70 + y) == ((x / 2 + y / 2) % 2 == 0));
    unsigned advance;
    if (text_in_bitmap) {
        assert(glyph_matches(pg, 10, 60, 'H', &advance) && glyph_matches(pg, 10 + (int)advance, 60, 'i', &advance));
        unsigned a; assert(glyph_matches(pg, 60, 78, 'A', &a) && glyph_matches(pg, 60 + (int)a, 78, 'b', &advance));   /* the baseline 90, ascent 12 */
    } else for (int y = 60; y < 94; y++) for (int x = 10; x < 80; x++) assert(!black(pg, x, y));
}
static uint32_t band_run(struct fixture *f, struct w16_host *h, unsigned task, struct w16prn *p, const char *device, const struct emf *job,
                         const uint8_t *devmode, uint32_t devmode_bytes, int set_faces)
{
    uint32_t e = w16prn_open_ex(p, h, task, BAND_DRV, device, "LPT1:", devmode, devmode_bytes);
    if (e) return e;
    if (set_faces) w16prn_set_faces(p, faces);
    p->cancel = &f->cancel;
    f->spooled = 0; f->committed = f->removed = 0;
    e = w16prn_print_emf(p, "Bands", job->b, job->n);
    f->spool[f->spooled < SPOOL_MAX ? f->spooled : SPOOL_MAX - 1] = 0;
    return e;
}
static void band_tests(const uint8_t *driver, uint32_t driver_bytes, const uint8_t *band, uint32_t band_bytes)
{
    struct fixture *f = calloc(1, sizeof(*f)); assert(f);
    f->tid = 0x2204; f->driver = driver; f->driver_bytes = driver_bytes; f->band = band; f->band_bytes = band_bytes;
    unsigned task; struct w16_host *h = host_new(f, &task);
    struct w16prn *p = calloc(1, sizeof(*p)); assert(p);
    static struct emf job, plain; build_band_job(&job, 1); build_band_job(&plain, 0);

    /* 1. The page through NEXTBAND/BANDINFO and the brute functions. */
    uint32_t e = band_run(f, h, task, p, "Test Band", &job, 0, 0, 1);
    if (e) printf("band job %#x escape %d\n%s\n", e, p->last_escape, f->spool);
    assert(!e && f->committed == 1 && !f->removed && f->pages_started == f->pages_ended);
    assert(!strncmp(f->spool, "%TBND Bands o=1 c=1 p=1 d=1 dc=1\n", 33));
    assert(strstr(f->spool, "W 9 type 0 asc 12 pix 16 first 32 last 126 flags -1\n"));
    assert(strstr(f->spool, "I 1 1 10,5,251,81\n") && strstr(f->spool, "I 0 1 0,0,0,0\n"));   /* page 1: graphics bounds; page 2: text */
    assert(assemble(f->spool) == 2 && p->bands == 6 && strstr(f->spool, "PAGE 2\nEND\n"));
    check_page(0, 1);
    unsigned advance; assert(glyph_matches(1, 0, 0, 'P', &advance));
    static uint8_t reference[2][PH][PW / 8]; memcpy(reference, pages, sizeof(pages));
    assert(!w16prn_close(p));
    printf("PASS a banding driver draws the page through NEXTBAND, BANDINFO and GDI's brute functions (dmOutput, dmBitBlt, dmExtTextOut, GDI raster fonts)\n");

    /* 2. The same page with the FONTINFO of Windows 3.x (RC_BIGFONT) and through dmStrBlt: the same pixels. */
    assert(!band_run(f, h, task, p, "Big", &job, 0, 0, 1) && f->committed == 1);
    assert(strstr(f->spool, "W 9 type 0 asc 12 pix 16 first 32 last 126 flags 2\n"));
    assert(assemble(f->spool) == 2 && !memcmp(reference, pages, sizeof(pages)));
    assert(!w16prn_close(p));
    assert(!band_run(f, h, task, p, "StrBlt", &job, 0, 0, 1) && f->committed == 1);
    assert(assemble(f->spool) == 2 && !memcmp(reference, pages, sizeof(pages)));
    assert(!w16prn_close(p));
    printf("PASS RC_BIGFONT (Windows 3.x FONTINFO) and dmStrBlt draw the same page\n");

    /* 3. A whole-page text band, then graphics-only bands (BANDINFO): text never reaches a graphics band. */
    assert(!band_run(f, h, task, p, "TextBand", &job, 0, 0, 1) && f->committed == 1);
    assert(strstr(f->spool, "T 10 60 \"Hi\"\n") && strstr(f->spool, "T 60 78 \"Ab\"\n"));
    assert(assemble(f->spool) == 2);
    check_page(0, 0);
    assert(!w16prn_close(p));
    printf("PASS BANDINFO: a text band and graphics-only bands\n");

    /* 4. The brute self-test (dmColorInfo, dmPixel, dmScanLR, dmEnumObj with callbacks, dmRealizeObject sizes). */
    assert(!band_run(f, h, task, p, "Probe", &plain, 0, 0, 1) && f->committed == 1);
    const char *probe_line = "P ci 16777215 16777215 0 0 px 0 16777215 -2147483648 scan 5 5 6 -1 32768 enum 1 12 1 9 rz 12 16 0\n";
    if (!strstr(f->spool, probe_line)) printf("%s\n", f->spool);
    assert(strstr(f->spool, probe_line));
    assert(!w16prn_close(p));
    printf("PASS the brute self-test: dmColorInfo, dmPixel, dmScanLR, dmEnumObj, dmRealizeObject\n");

    /* 5. QueryAbort: the job is cancelled while a band is printed; the driver's NEXTBAND answers SP_APPABORT. */
    f->cancel = 0; f->writes = 0; f->cancel_after_writes = 40;
    e = band_run(f, h, task, p, "Test Band", &job, 0, 0, 1);
    assert(e == W16PRN_E_CANCELLED && f->removed == 1 && !f->committed && !f->job_open);
    f->cancel_after_writes = 0; f->cancel = 0;
    assert(!w16prn_close(p));
    printf("PASS QueryAbort answers FALSE after cancellation; the driver aborts and the job is removed\n");

    /* 6. Without GDI faces, text cannot be drawn: the job is removed. */
    e = band_run(f, h, task, p, "Test Band", &job, 0, 0, 0);
    assert(e == W16PRN_E_UNSUPPORTED && f->removed == 1 && !f->committed);
    assert(!w16prn_close(p));
    printf("PASS no GDI faces: a GDI font cannot be realized and nothing prints\n");

    /* 7. DEVMODE: the job's public fields merged by ExtDeviceMode(DM_COPY|DM_MODIFY) into the driver's full DEVMODE. */
    uint8_t dm[68] = {0}; memcpy(dm, "Test Band", 9); dm[32] = 0x0a; dm[33] = 3; dm[36] = 68;
    dm[40] = 0x01; dm[41] = 0x01;                      /* DM_ORIENTATION | DM_COPIES */
    dm[44] = 2; dm[54] = 3;                            /* DMORIENT_LANDSCAPE, 3 copies */
    assert(!band_run(f, h, task, p, "Test Band", &plain, dm, sizeof(dm), 1) && f->committed == 1);
    assert(!strncmp(f->spool, "%TBND Bands o=2 c=3 p=1 d=1 dc=1\n", 33));
    int16_t answer; uint8_t out[128]; uint32_t got;
    assert(!w16prn_device_mode(p, 0, 0, 0, 0, 0, 0, &got, &answer) && answer == 72);
    assert(!w16prn_device_mode(p, 0, W16PRN_DM_PROMPT | W16PRN_DM_COPY | W16PRN_DM_MODIFY, dm, sizeof(dm), out, 72, &got, &answer));
    assert(answer == 1 && got == 72 && out[44] == 2 && out[54] == 3 && out[70] == 2 && out[68] == 0x42 && out[38] == 4);
    int32_t caps; uint8_t papers[8];
    assert(!w16prn_device_caps(p, W16PRN_DC_PAPERS, papers, sizeof(papers), &caps) && caps == 2 && papers[0] == 1 && papers[2] == 9);
    assert(!w16prn_device_caps(p, W16PRN_DC_COPIES, 0, 0, &caps) && caps == 99);
    assert(!w16prn_device_caps(p, 5, 0, 0, &caps) && caps == -1);
    assert(!w16prn_is_postscript(p));
    assert(!w16prn_close(p));
    assert(!w16prn_open(p, h, task, BAND_DRV, "Cancel", "LPT1:"));
    assert(!w16prn_device_mode(p, 0, W16PRN_DM_PROMPT | W16PRN_DM_COPY, 0, 0, out, 72, &got, &answer) && answer == 2);
    assert(!w16prn_close(p));
    printf("PASS ExtDeviceMode merge and prompt, DeviceCapabilities\n");

    /* 8. GETTECHNOLOGY: a PostScript driver says so. */
    assert(!w16prn_open(p, h, task, BAND_DRV, "PS Printer", "LPT1:"));
    char technology[32]; assert(!w16prn_technology(p, technology, sizeof(technology)) && !strcmp(technology, "PostScript"));
    assert(w16prn_is_postscript(p));
    assert(!w16prn_close(p));
    printf("PASS GETTECHNOLOGY identifies a PostScript driver\n");

    /* 9. fx-pointprint c30: the printer's Setup: the driver's dialog through ExtDeviceMode(DM_COPY|DM_PROMPT[|DM_MODIFY]) over
     * the stored default DEVMODE, without Enable; the result becomes the DEVMODE of the next job. */
    {
        static uint8_t got_dm[256], stored[72], other[72]; uint32_t got_bytes = 0; int accepted = -1;
        assert(!w16prn_load(p, h, task, BAND_DRV, "Test Band", "LPT1:"));
        assert(!w16prn_setup(p, 0, 0, 0, got_dm, sizeof(got_dm), &got_bytes, &accepted));
        assert(accepted == 1 && got_bytes == 72 && !memcmp(got_dm, "Test Band", 10) && got_dm[44] == 1 && got_dm[70] == 2 && got_dm[38] == 4);
        memcpy(stored, got_dm, 72); stored[44] = 2; stored[70] = 1;          /* stored: landscape; the dialog's choice: density 2 */
        assert(!w16prn_setup(p, 0, stored, 72, got_dm, sizeof(got_dm), &got_bytes, &accepted));
        assert(accepted == 1 && got_dm[44] == 2 && got_dm[70] == 2);
        memcpy(stored, got_dm, 72);
        memcpy(other, stored, 72); memcpy(other, "Other Printer", 14);       /* another device's DEVMODE is not offered */
        assert(!w16prn_setup(p, 0, other, 72, got_dm, sizeof(got_dm), &got_bytes, &accepted) && accepted == 1 && got_dm[44] == 1);
        assert(w16prn_setup(p, 0, 0, 0, got_dm, 40, &got_bytes, &accepted) == 122 && !accepted);
        assert(w16prn_setup(p, 0, stored, 20, got_dm, sizeof(got_dm), &got_bytes, &accepted) == 87);
        w16prn_unload(p);
        for (unsigned m = 0; m < W16_MODULES_MAX; m++) assert(!(h->loader.modules[m].state && !strcmp(h->loader.modules[m].name, "TESTBAND")));
        assert(!w16prn_load(p, h, task, BAND_DRV, "Cancel", "LPT1:"));
        assert(!w16prn_setup(p, 0, stored, 72, got_dm, sizeof(got_dm), &got_bytes, &accepted) && accepted == 0 && got_bytes == 0);
        w16prn_unload(p);
        assert(!band_run(f, h, task, p, "Test Band", &plain, stored, 72, 1) && f->committed == 1);
        assert(!strncmp(f->spool, "%TBND Bands o=2 c=1 p=1 d=2 dc=1\n", 33));
        assert(!w16prn_close(p));
        printf("PASS printer setup: the driver's dialog over the stored DEVMODE, Cancel, another device's DEVMODE refused, the result used by the next job\n");
    }

    /* 10. Italic simulation of GDI's raster fonts: one pixel to the right for every two rows from the bottom of the cell. */
    {
        static struct emf italic; memset(&italic, 0, sizeof(italic));
        page_begin(&italic, PW, PH);
        font_ex(&italic, 3, -13, "Arial", 1); record(&italic, 37, (uint32_t[]){3}, 1); record(&italic, 18, (uint32_t[]){1}, 1);
        text_a(&italic, 10, 60, "H");
        page_end(&italic);
        assert(!band_run(f, h, task, p, "Test Band", &italic, 0, 0, 1) && f->committed == 1 && assemble(f->spool) == 1);
        const uint8_t *style = faces[W16PRN_FACE_SANS].bytes + 64, *rows = style + 95; unsigned w = style['H' - 32], sheared = 0;
        for (unsigned r = 0; r < 16; r++) {
            unsigned v = rows[('H' - 32) * 32 + 2 * r] | rows[('H' - 32) * 32 + 2 * r + 1] << 8, shift = (15 - r) / 2;
            for (unsigned px = 0; px < w; px++) {
                assert(black(0, 10 + (int)(px + shift), 60 + (int)r) == (int)(v >> (15 - px) & 1));
                if (shift && (v >> (15 - px) & 1)) sheared++;
            }
        }
        unsigned advance; assert(sheared && !glyph_matches(0, 10, 60, 'H', &advance));
        const uint8_t *x = w16_global_pointer(&h->globals, p->xform.handle, 0);
        assert(x && x[10] == 1 && (x[15] | x[16] << 8) == 0x0400 && (x[17] | x[18] << 8) == 7);   /* txfItalic, TC_IA_ABLE, overhang 7 */
        assert(!w16prn_close(p));
        printf("PASS italic simulation: GDI shears its raster font (TEXTXFORM txfItalic, TC_IA_ABLE, overhang (height - 1) / 2)\n");
    }

    /* 11. TrueType as graphics: with the TrueType rasterizer present GDI realizes the logical font from it, in the Windows 3.x
     * FONTINFO (RC_BIGFONT) or the Windows 2.x one, and the driver draws it through dmExtTextOut. */
    static struct emf tt; memset(&tt, 0, sizeof(tt));
    page_begin(&tt, PW, PH);
    font(&tt, 3, -13, "Arial"); record(&tt, 37, (uint32_t[]){3}, 1); record(&tt, 18, (uint32_t[]){1}, 1);
    text_a(&tt, 10, 60, "AB");
    page_end(&tt);
    fake_gdi = 1; fake_objects = 0;
    {
        assert(!band_run(f, h, task, p, "Big", &tt, 0, 0, 1) && f->committed == 1 && assemble(f->spool) == 1);
        if (!strstr(f->spool, "W 6 type 0 asc 9 pix 13 first 32 last 255 flags 2\n")) printf("%s\n", f->spool);
        assert(strstr(f->spool, "W 6 type 0 asc 9 pix 13 first 32 last 255 flags 2\n"));
        assert(fake_glyph_at(0, 10, 60, 'A', 13) && fake_glyph_at(0, 17, 60, 'B', 13));
        static uint8_t reference_tt[2][PH][PW / 8]; memcpy(reference_tt, pages, sizeof(pages));
        assert(!w16prn_close(p));
        assert(!band_run(f, h, task, p, "Test Band", &tt, 0, 0, 1) && f->committed == 1 && assemble(f->spool) == 1);
        assert(strstr(f->spool, "W 6 type 0 asc 9 pix 13 first 32 last 255 flags -1\n") && !memcmp(reference_tt, pages, sizeof(pages)));
        assert(!w16prn_close(p) && fake_objects == 0);
        printf("PASS TrueType as graphics: GDI realizes the TrueType face as a raster font (Windows 3.x and 2.x FONTINFO) and the driver draws it\n");
    }

    /* 12. The TrueType engine for a driver that realizes TrueType fonts itself (soft-font download): EngineRealizeFont's two
     * calls, EngineGetCharWidth, EngineSetFontContext, EngineGetGlyphBmp (image and metrics, a short buffer),
     * EngineEnumerateFont (all faces, one face), EngineDeleteFont; the engine font prints through dmExtTextOut. */
    {
        assert(!band_run(f, h, task, p, "Engine", &tt, 0, 0, 1) && f->committed == 1 && assemble(f->spool) == 1);
        /* c32: the engine FONTINFO is Windows 98's 211 bytes, dfType 3 (with the driver's high byte 80h) */
        const char *expected = "E size 211 cw 1 7 6 gb 36 m 4 9 1 -9 7 b f000000090000000 small 0 en 1 3 A 16 one 1 1 C"
                               " fd 12 000100000001 hd 4 deadbeef sz 4 no -1 cs 1 7 6\n";   /* c31: GetFontData, EngineGetCharWidthStr */
        /* c33: the DWORD at 34h of an engine FONTINFO is GDI's private underline pair (Windows 98 SE GDI.EXE), not a raster
         * font's dfFlags: offset 9 (the ascent; the authored font file has no 'post') and thickness 1 */
        /* c34: the character form's range is GDI.EXE's, 1Fh-FFh (was 20h-FFh) */
        const char *w6 = "W 6 type -32765 asc 9 pix 13 first 31 last 255 flags 65545\n";
        if (!strstr(f->spool, expected) || !strstr(f->spool, w6)) printf("%s\n", f->spool);
        assert(strstr(f->spool, expected) && strstr(f->spool, w6));
        assert(fake_glyph_at(0, 10, 60, 'A', 13) && fake_glyph_at(0, 17, 60, 'B', 13));
        assert(!w16prn_close(p) && fake_objects == 0);
        for (unsigned k = 0; k < W16_PRINT_FONTS; k++) assert(!h->tt_fonts[k].used && !h->print_fonts[k].used);
        /* Without the rasterizer the engine realizes nothing (RealizeObject answers 0) and GDI's raster faces serve. */
        fake_gdi = 0;
        assert(!band_run(f, h, task, p, "Engine", &tt, 0, 0, 1) && f->committed == 1 && !strstr(f->spool, "E size"));
        assert(strstr(f->spool, "type 0 asc 12 pix 16 first 32 last 126 flags 2\n"));
        assert(!w16prn_close(p));
        printf("PASS the TrueType engine: EngineRealizeFont, EngineGetCharWidth, EngineSetFontContext, EngineGetGlyphBmp, EngineEnumerateFont, EngineDeleteFont\n");
        printf("PASS c31 outline data for drivers: GetFontData (GDI.311) of the DC's TrueType font (the offset table, a table, its size, an absent table), EngineGetCharWidthStr (GDI.316)\n");
    }
    fake_gdi = 0;
    host_free(f, h, task);
    free(p); free(f);
}
static int fake_glyph_at(unsigned pg, int x, int y, unsigned c, int32_t height)
{
    int32_t ascent = height * 3 / 4;
    for (int32_t r = 0; r < height; r++) for (int px = 0; px < 6 + (int)(c & 1); px++) {
        int ink = r < ascent && px >= 1 && px < 5 && (((c + (unsigned)r) & 1) ? 1 : (px == 1 || px == 4));
        if (black(pg, x + px, y + r) != ink) { printf("fake glyph %c pixel %d,%d\n", c, px, r); return 0; }
    }
    return 1;
}

/* ------------------------------------------------------------------ fx-pointprint c31: original Windows 98 drivers */
static int original_driver(const char *dir, const char *driver, const char *device)
{
    original_dir = dir;
    if (getenv("CIUKI_W16_WORK")) snprintf(work_dir, sizeof(work_dir), "%s", getenv("CIUKI_W16_WORK"));
    fake_gdi = 1;                                                        /* the stand-in of gdi32's TrueType rasterizer */
    if (getenv("CIUKI_W16_FACE")) job_face = getenv("CIUKI_W16_FACE");
    if (getenv("CIUKI_W16_HEIGHT")) job_height = atoi(getenv("CIUKI_W16_HEIGHT"));
    if (getenv("CIUKI_W16_TTF")) { FILE *t = fopen(getenv("CIUKI_W16_TTF"), "rb"); if (t) { ttf = malloc(1u << 21); ttf_size = ttf ? (uint32_t)fread(ttf, 1, 1u << 21, t) : 0; fclose(t); } }
    char path[96] = "C:\\WINDOWS\\SYSTEM\\"; size_t at = strlen(path);
    for (size_t k = 0; driver[k] && at + 1 < sizeof(path); k++) path[at++] = (char)(driver[k] >= 'a' && driver[k] <= 'z' ? driver[k] - 32 : driver[k]);
    path[at] = 0;
    struct fixture *f = calloc(1, sizeof(*f)); assert(f);
    f->tid = 0x2204;
    unsigned task; struct w16_host *h = host_new(f, &task);
    struct w16_printer_data *data = calloc(1, sizeof(*data)); assert(data);
    w16_pd_init(data, device, device); h->printer_data = data; data->observe = observe; original_host = h;
    struct w16prn *p = calloc(1, sizeof(*p)); assert(p);
    /* CIUKI_W16_A4: the job's DEVMODE as the spooler writes it (apps/libprint/w16render.c write_devmode: a Windows 3.1
     * DEVMODE, spec 0x30A, 68 bytes, DM_ORIENTATION | DM_PAPERSIZE, DMPAPER_A4), merged by the driver's ExtDeviceMode */
    uint8_t job_dm[68] = {0};
    for (unsigned k = 0; k < 31 && device[k]; k++) job_dm[k] = (uint8_t)device[k];
    job_dm[32] = 0x0a; job_dm[33] = 3; job_dm[36] = 68; job_dm[40] = 3; job_dm[44] = 1; job_dm[46] = 9;
    uint32_t e = getenv("CIUKI_W16_A4") ? w16prn_open_ex(p, h, task, path, device, "LPT1:", job_dm, sizeof(job_dm))
                                        : w16prn_open(p, h, task, path, device, "LPT1:");
    printf("ORIGINAL open %s device \"%s\": %#x faults %u\n", path, device, e, f->faults);
    int result = 1;
    if (!e) {
        printf("ORIGINAL hDC %u\n", p->dc);
        printf("ORIGINAL technology %u resolution %ux%u pdevice %u\n", w16prn_gdiinfo(p, W16PRN_GI_TECHNOLOGY),
               w16prn_gdiinfo(p, W16PRN_GI_HORZRES), w16prn_gdiinfo(p, W16PRN_GI_VERTRES), w16prn_gdiinfo(p, W16PRN_GI_DEVICESIZE));
        printf("ORIGINAL dpCaps1 %#x\n", w16prn_gdiinfo(p, W16PRN_GI_CAPS1));   /* c34: C1_GLYPH_INDEX 0100h */
        char technology[64]; uint32_t te = w16prn_technology(p, technology, sizeof(technology));
        printf("ORIGINAL GETTECHNOLOGY %#x \"%s\" postscript %d\n", te, te ? "" : technology, w16prn_is_postscript(p));
        /* the production path: the two-page enhanced metafile of the authored tests, played to the driver */
        static struct emf job; uint8_t bits[9][4];
        for (int r = 0; r < 9; r++) for (int k = 0; k < 4; k++) bits[r][k] = (uint8_t)(r & 1 ? 0xaa : 0x55);
        build_job(&job, bits);
        uint32_t job_error = w16prn_print_emf(p, "Ciuki original driver", job.b, job.n);
        printf("ORIGINAL job %#x last escape %d jobs %d committed %d removed %d pages %d/%d spooled %u faults %u\n", job_error, p->last_escape,
               f->jobs_opened, f->committed, f->removed, f->pages_started, f->pages_ended, f->spooled, f->faults);
        /* ExtDeviceMode: the size, then the driver's DEVMODE (DM_COPY), as Printer Setup and the spooler take it (after the job:
         * UNIDRV refuses the next STARTDOC when ExtDeviceMode runs on the open DC) */
        static uint8_t dm[8192]; uint32_t got = 0; int16_t answer = 0;
        uint32_t de = w16prn_device_mode(p, 0, 0, 0, 0, 0, 0, &got, &answer);
        uint32_t dsize = (uint16_t)answer;
        if (!de && dsize && dsize <= sizeof(dm)) de = w16prn_device_mode(p, 0, W16PRN_DM_COPY, 0, 0, dm, dsize, &got, &answer);
        printf("ORIGINAL ExtDeviceMode %#x size %u answer %d device \"%.32s\" spec %#x dmSize %u dmDriverExtra %u\n", de, dsize, answer,
               got >= 32 ? (const char *)dm : "", got >= 34 ? dm[32] | dm[33] << 8 : 0, got >= 38 ? dm[36] | dm[37] << 8 : 0, got >= 40 ? dm[38] | dm[39] << 8 : 0);
        const char *dump = getenv("CIUKI_W16_SPOOL");
        if (dump && f->spooled) { FILE *out = fopen(dump, "wb"); if (out) { fwrite(f->spool, 1, f->spooled, out); fclose(out); } }
        printf("ORIGINAL GetFontData calls %u screen DCs left %d\n", font_data_calls, fake_screen_dcs);
        printf("ORIGINAL close %#x\n", w16prn_close(p));
        result = job_error || !f->committed ? 3 : 0;
    }
    if (h->dying) { w16_host_destroy(h, 1); free(h); x86run_done(); free(f->mock.space); }
    else host_free(f, h, task);
    for (unsigned k = 0; k < ORIGINAL_MODULES; k++) { free(originals[k].bytes); originals[k].bytes = NULL; }
    for (unsigned k = 0; k < W16_PD_VALUES; k++) if (data->values[k].used) printf("ORIGINAL printer data %s type %u bytes %u\n", data->values[k].name, data->values[k].type, data->values[k].bytes);
    free(ttf); ttf = NULL; free(data); free(p); free(f); return result;
}

/* ------------------------------------------------------------------ fx-pointprint c32: the builtin DIB engine */
/* --dibcompare <dir>: Windows 98 SE's DIBENG.DLL from the owner's media (ignored input, loaded with its 32-bit segments) and
 * CiukiOS's builtin engine (sdk/win16/host/dibeng.c) called with the same arguments on surfaces of the same format, each
 * engine with its own physical colours (from its own ColorInfo) and objects (from its own RealizeObjectExt); the pixels
 * are compared. Prints DIBCMP lines; the exit code counts the cases that differ (0: every case matches). */
struct dibcmp { struct w16_host *h; unsigned task; uint32_t real[410], mine[410]; uint16_t sel; uint8_t *mem; };
#define DC_INFO 0x0000u    /* BITMAPINFO of the surface */
#define DC_DEV 0x0500u     /* the PDEVICE (DIBENGINE or PBITMAP), 0x40 apart per engine */
#define DC_MODE 0x0600u    /* DRAWMODE, 0x40 apart */
#define DC_PEN 0x0700u     /* pen, 0x20 apart */
#define DC_BRUSH 0x0800u   /* brush, 0x200 apart */
#define DC_POINTS 0x0c00u
#define DC_LOGICAL 0x0d00u
#define DC_OUT 0x0d40u
#define DC_CLIP 0x0d60u
#define DC_SINFO 0x0e00u   /* a source BITMAPINFO */
#define DC_SDEV 0x1300u    /* a source PDEVICE, 0x40 apart */
#define DC_BITS 0x2000u    /* the destination bits, 0x3000 apart per engine */
#define DC_SBITS 0x8000u   /* the source bits */
#define DC_FONT 0xa000u
static void dc_put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void dc_put32(uint8_t *p, uint32_t v) { dc_put16(p, v); dc_put16(p + 2, v >> 16); }
static uint32_t dc_get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t dc_far(struct dibcmp *c, uint32_t offset) { return (uint32_t)c->sel << 16 | offset; }
/* A Pascal call: widths 2 or 4 in declaration order; the block holds the last argument first. */
static uint32_t dc_call(struct dibcmp *c, int real, unsigned ordinal, const uint8_t *widths, unsigned n, const uint32_t *values)
{
    uint8_t block[96]; unsigned at = 0;
    for (unsigned k = n; k-- > 0;) { if (widths[k] == 4) dc_put32(block + at, values[k]); else dc_put16(block + at, values[k]); at += widths[k]; }
    uint32_t target = real ? c->real[ordinal] : c->mine[ordinal], dx_ax = 0;
    assert(target);
    uint32_t e = w16_host_far_call(c->h, c->task, target, block, at, &dx_ax);
    if (e) { printf("DIBCMP call %s %u failed %u\n", real ? "real" : "mine", ordinal, e); return 0xdeadbeefu; }
    return dx_ax;
}
#define DC_CALL(c, real, ordinal, w, ...) dc_call(c, real, ordinal, w, sizeof(w), (const uint32_t[]){__VA_ARGS__})
static const uint8_t dcw_create[] = {4, 4, 4, 2}, dcw_colorinfo[] = {4, 4, 4}, dcw_realize[] = {4, 2, 4, 4, 4, 4},
    dcw_output[] = {4, 2, 2, 4, 4, 4, 4, 4}, dcw_bitblt[] = {4, 2, 2, 4, 2, 2, 2, 2, 4, 4, 4}, dcw_pixel[] = {4, 2, 2, 4, 4},
    dcw_dibtodev[] = {4, 2, 2, 2, 2, 4, 4, 4, 4, 4}, dcw_stretchdib[] = {4, 2, 2, 2, 2, 2, 2, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4},
    dcw_exttext[] = {4, 2, 2, 4, 4, 2, 4, 4, 4, 4, 4, 2}, dcw_scanlr[] = {4, 2, 2, 4, 2}, dcw_stretchblt[] = {4, 2, 2, 2, 2, 4, 2, 2, 2, 2, 4, 4, 4, 4};
/* A BITMAPINFO for w x h at bpp (bottom-up), the table a grey ramp (1 bit: black, white; 4 bits: the 16 VGA colours). */
static void dc_info(struct dibcmp *c, uint32_t at, int32_t w, int32_t h, unsigned bpp)
{
    static const uint32_t vga[16] = {0, 0x800000, 0x008000, 0x808000, 0x000080, 0x800080, 0x008080, 0xc0c0c0,
        0x808080, 0xff0000, 0x00ff00, 0xffff00, 0x0000ff, 0xff00ff, 0x00ffff, 0xffffff};
    uint8_t *bi = c->mem + at; memset(bi, 0, 40 + 1024);
    dc_put32(bi, 40); dc_put32(bi + 4, (uint32_t)w); dc_put32(bi + 8, (uint32_t)h); dc_put16(bi + 12, 1); dc_put16(bi + 14, bpp);
    unsigned n = bpp <= 8 ? 1u << bpp : 0;
    for (unsigned k = 0; k < n; k++) {
        uint32_t rgb = bpp == 1 ? (k ? 0xffffff : 0) : bpp == 4 ? vga[k] : (k * 0x010101u);   /* 0x00RRGGBB */
        bi[40 + 4 * k] = (uint8_t)rgb; bi[41 + 4 * k] = (uint8_t)(rgb >> 8); bi[42 + 4 * k] = (uint8_t)(rgb >> 16);
    }
}
static uint32_t dc_stride(int32_t w, unsigned bpp) { return ((uint32_t)w * bpp + 31u) / 32u * 4u; }
/* Both engines' destination surfaces: DIBENGINEs at bpp (CreateDIBPDevice), bits filled with `fill`. */
static void dc_surfaces(struct dibcmp *c, int32_t w, int32_t h, unsigned bpp, uint8_t fill)
{
    dc_info(c, DC_INFO, w, h, bpp);
    uint8_t *clip = c->mem + DC_CLIP; dc_put16(clip, 0); dc_put16(clip + 2, 0); dc_put16(clip + 4, (uint32_t)w); dc_put16(clip + 6, (uint32_t)(h < 0 ? -h : h));
    for (int e = 0; e < 2; e++) {
        memset(c->mem + DC_BITS + 0x3000u * e, fill, dc_stride(w, bpp) * (uint32_t)(h < 0 ? -h : h));
        memset(c->mem + DC_DEV + 0x40u * e, 0, 0x40);
        /* deFlags: Windows 98's engine converts colours only for a colour DIBENGINE with some flag set (deFlags 0 is its
         * monochrome-bitmap case); CTCHANGE (0x0400) changes nothing else in the calls compared */
        uint32_t r = DC_CALL(c, !e, 300, dcw_create, dc_far(c, DC_INFO), dc_far(c, DC_DEV + 0x40u * e), dc_far(c, DC_BITS + 0x3000u * e), bpp == 1 ? 0 : 0x0400);
        assert(r == dc_stride(w, bpp) * (uint32_t)(h < 0 ? -h : h));
    }
}
static int dc_failures, dc_cases, dc_known, dc_report_only;
/* Both engines' destinations as monochrome PBITMAPs (bmType 0, the layout of UNIDRV's page bitmap; rows top-down, 16-bit
 * aligned), filled with `fill`; the bytes compared are w16 * h. */
static uint32_t dc_wbytes(int32_t w) { return ((uint32_t)w + 15u) / 16u * 2u; }
static void dc_pbitmaps(struct dibcmp *c, int32_t w, int32_t h, uint8_t fill)
{
    uint8_t *clip = c->mem + DC_CLIP; dc_put16(clip, 0); dc_put16(clip + 2, 0); dc_put16(clip + 4, (uint32_t)w); dc_put16(clip + 6, (uint32_t)h);
    for (int e = 0; e < 2; e++) {
        uint8_t *b = c->mem + DC_DEV + 0x40u * e; memset(b, 0, 0x40);
        dc_put16(b + 2, (uint32_t)w); dc_put16(b + 4, (uint32_t)h); dc_put16(b + 6, dc_wbytes(w)); b[8] = 1; b[9] = 1;
        dc_put32(b + 10, dc_far(c, DC_BITS + 0x3000u * e)); dc_put32(b + 14, dc_wbytes(w) * (uint32_t)h);
        memset(c->mem + DC_BITS + 0x3000u * e, fill, dc_wbytes(w) * (uint32_t)h);
    }
}
static int dc_same_bytes(struct dibcmp *c, const char *what, uint32_t n)
{
    if (dc_report_only) {                                              /* a recorded difference: reported, not failed */
        if (memcmp(c->mem + DC_BITS, c->mem + DC_BITS + 0x3000u, n)) { dc_known++; printf("DIBCMP known difference %s\n", what); }
        return 1;
    }
    dc_cases++;
    if (!memcmp(c->mem + DC_BITS, c->mem + DC_BITS + 0x3000u, n)) return 1;
    uint32_t first = 0, count = 0; while (c->mem[DC_BITS + first] == c->mem[DC_BITS + 0x3000u + first]) first++;
    for (uint32_t k = 0; k < n; k++) count += c->mem[DC_BITS + k] != c->mem[DC_BITS + 0x3000u + k];
    printf("DIBCMP differs %s: %u bytes, first at byte %u: real %02x mine %02x\n", what, count, first, c->mem[DC_BITS + first], c->mem[DC_BITS + 0x3000u + first]);
    const char *dump = getenv("CIUKI_DIBCMP_ROWS");
    if (dump) { unsigned wb = (unsigned)atoi(dump); for (unsigned r = 0; r < 8 && wb; r++) { for (int en = 0; en < 2; en++) { printf("  %s %u:", en ? "mine" : "real", r);
        for (unsigned k = 0; k < wb; k++) printf(" %02x", c->mem[DC_BITS + 0x3000u * en + r * wb + k]); } printf("\n"); } }
    dc_failures++; return 0;
}
static uint32_t dc_phys(struct dibcmp *c, int e, uint32_t rgb)
{
    DC_CALL(c, !e, 2, dcw_colorinfo, dc_far(c, DC_DEV + 0x40u * e), rgb, dc_far(c, DC_OUT + 8u * e));
    return dc_get32(c->mem + DC_OUT + 8u * e);
}
/* DRAWMODE {Rop2, bkMode, bkColor, TextColor, ..., CharacterExtra 22, LbkColor 24, LTextColor 28}. */
static void dc_mode(struct dibcmp *c, unsigned rop2, unsigned bkmode, uint32_t bk, uint32_t text)
{
    for (int e = 0; e < 2; e++) {
        uint8_t *m = c->mem + DC_MODE + 0x40u * e; memset(m, 0, 0x40);
        dc_put16(m, rop2); dc_put16(m + 2, bkmode); dc_put32(m + 4, dc_phys(c, e, bk)); dc_put32(m + 8, dc_phys(c, e, text));
        dc_put32(m + 24, bk); dc_put32(m + 28, text);
    }
}
/* lpDisplayDev of the Ext calls: as UNIDRV makes it, CreateDIBPDevice of a 0 x 0 1-bit DIB {black, white} (DC_DISPLAY). */
#define DC_DISPLAY 0x1400u
static uint32_t dc_display(struct dibcmp *c, int e)
{
    uint8_t *bi = c->mem + DC_DISPLAY + 0x80u; memset(bi, 0, 48);
    dc_put32(bi, 40); dc_put16(bi + 12, 1); dc_put16(bi + 14, 1); dc_put32(bi + 44, 0xffffff);
    DC_CALL(c, !e, 300, dcw_create, dc_far(c, DC_DISPLAY + 0x80u), dc_far(c, DC_DISPLAY + 0x40u * e), 0, 0);
    return dc_far(c, DC_DISPLAY + 0x40u * e);
}
/* Realize a LOGPEN16 (style 1) or LOGBRUSH16 (style 2) on both engines; 0 when either refuses. */
static int dc_object(struct dibcmp *c, unsigned style, const uint8_t *logical, unsigned bytes)
{
    for (int e = 0; e < 2; e++) {
        memcpy(c->mem + DC_LOGICAL, logical, bytes);
        uint32_t dev = dc_far(c, DC_DEV + 0x40u * e), out = style == 1 ? DC_PEN + 0x20u * e : DC_BRUSH + 0x200u * e;
        uint32_t display = dc_display(c, e);
        uint32_t size = DC_CALL(c, !e, 400, dcw_realize, dev, style, dc_far(c, DC_LOGICAL), 0, 0, display) & 0xffffu;
        if (!size || size > (style == 1 ? 0x20u : 0x200u)) { printf("DIBCMP realize %s style %u size %u\n", e ? "mine" : "real", style, size); return 0; }
        memcpy(c->mem + DC_LOGICAL, logical, bytes);
        if (!(DC_CALL(c, !e, 400, dcw_realize, dev, style, dc_far(c, DC_LOGICAL), dc_far(c, out), 0, display) & 0xffffu)) return 0;
    }
    return 1;
}
static int dc_same(struct dibcmp *c, const char *what, int32_t w, int32_t h, unsigned bpp)
{
    uint32_t n = dc_stride(w, bpp) * (uint32_t)(h < 0 ? -h : h);
    dc_cases++;
    if (!memcmp(c->mem + DC_BITS, c->mem + DC_BITS + 0x3000u, n)) return 1;
    uint32_t first = 0; while (c->mem[DC_BITS + first] == c->mem[DC_BITS + 0x3000u + first]) first++;
    uint32_t row = first / dc_stride(w, bpp), count = 0;
    for (uint32_t k = 0; k < n; k++) count += c->mem[DC_BITS + k] != c->mem[DC_BITS + 0x3000u + k];
    printf("DIBCMP differs %s (%dx%d %u bpp): %u bytes, first at byte %u (DIB row %u from the bottom): real %02x mine %02x\n", what, w, h, bpp,
           count, first, row, c->mem[DC_BITS + first], c->mem[DC_BITS + 0x3000u + first]);
    if (getenv("CIUKI_DIBCMP_DUMP") && bpp == 1) for (int32_t y = 0; y < (h < 0 ? -h : h); y++) {
        for (int en = 0; en < 2; en++) {
            printf("%s %2d ", en ? " mine" : "real", y);
            for (int32_t x = 0; x < w; x++) printf("%c", c->mem[DC_BITS + 0x3000u * en + dc_stride(w, 1) * (uint32_t)y + x / 8] >> (7 - x % 8) & 1 ? '.' : '#');
        }
        printf("\n");
    }
    dc_failures++; return 0;
}
static int dibeng_compare(const char *dir)
{
    original_dir = dir;
    struct fixture *f = calloc(1, sizeof(*f)); assert(f);
    f->tid = 0x2205;
    struct dibcmp *c = calloc(1, sizeof(*c)); assert(c);
    c->h = host_new(f, &c->task);
    struct w16_host *h = c->h;
    uint32_t slot, policy = h->load_policy;
    h->load_policy |= W16_LDR_ALLOW_USE32;
    uint32_t e = w16_host_load_library(h, c->task, "C:\\WINDOWS\\SYSTEM\\DIBENG.DLL", &slot);
    h->load_policy = policy;
    if (e) { printf("DIBCMP cannot load the media's DIBENG.DLL: %u\n", e); return 99; }
    int builtin = -1;
    for (unsigned b = 0; b < h->builtin_count; b++) if (!strcmp(h->builtins[b].name, "DIBENG")) builtin = (int)b;
    assert(builtin >= 0);
    static const uint16_t ordinals[] = {1, 2, 4, 5, 8, 9, 11, 12, 14, 15, 21, 27, 28, 29, 30, 300, 400, 401, 402};
    for (unsigned k = 0; k < sizeof(ordinals) / sizeof(ordinals[0]); k++) {
        unsigned o = ordinals[k];
        assert(!w16_ldr_entry(&h->loader, slot, (uint16_t)o, &c->real[o]) && c->real[o]);
        const struct w16_export *x = w16_exports_find(h->builtins[builtin].exports, h->builtins[builtin].count, (uint16_t)o, "", 0);
        assert(x && !w16_stubs_bind(&h->stubs, (uint16_t)builtin, x, &c->mine[o]));
    }
    uint16_t handle; assert(!w16_global_alloc(&h->globals, 0, 0x10000, h->tasks[c->task].handle, &handle));
    c->sel = W16_GLOBAL_SELECTOR_OF(handle); c->mem = w16_global_pointer(&h->globals, handle, 0); assert(c->mem);
    /* DIB_Enable(GETGDIINFO) first, as UNIDRV calls it (Windows 98's engine sets up its globals there); both GDIINFOs */
    static const uint8_t dcw_enable[] = {4, 2, 4, 4, 4};
    for (int en = 0; en < 2; en++) {
        uint32_t r = DC_CALL(c, !en, 5, dcw_enable, dc_far(c, DC_SBITS + 0x100u * en), 1, 0, 0, 0) & 0xffffu;
        printf("DIBCMP Enable %s %u:", en ? "mine" : "real", r);
        for (int k = 0; k < 55; k++) printf(" %d", (int16_t)(c->mem[DC_SBITS + 0x100u * en + 2 * k] | c->mem[DC_SBITS + 0x100u * en + 2 * k + 1] << 8));
        printf("\n");
    }
    /* fx-pointprint c35: the builtin engine's GDIINFO is Windows 98's, word for word */
    printf("DIBCMP Enable GDIINFO %s\n", memcmp(c->mem + DC_SBITS, c->mem + DC_SBITS + 0x100u, 110) ? "differs" : "equal");
    static const unsigned depths[] = {1, 4, 8, 16, 24, 32};
    /* the default sections are those Windows 98's engine runs on this emulated CPU (on colour DIBENGINEs its scan-line,
     * DIB, BitBlt and text paths stop on instructions or descriptors the test CPU does not give it) */
    unsigned sections = getenv("CIUKI_DIBCMP") ? (unsigned)strtoul(getenv("CIUKI_DIBCMP"), 0, 0) : 0x0317u;
    if (sections & 0x8000u) {                                         /* a probe: the styled lines of each engine */
        for (unsigned style = 0; style < 5; style++) for (unsigned opaque = 0; opaque < 2; opaque++) {
            dc_surfaces(c, 64, 2, 1, 0xff); dc_mode(c, 13, opaque ? 2 : 1, 0, 0);
            uint8_t pen[10] = {0}; dc_put16(pen, style); dc_put16(pen + 2, 1);
            if (!dc_object(c, 1, pen, sizeof(pen))) continue;
            for (int en = 0; en < 2; en++) {
                int x0 = getenv("CIUKI_DIBCMP_X") ? atoi(getenv("CIUKI_DIBCMP_X")) : 0, y0 = getenv("CIUKI_DIBCMP_Y") ? atoi(getenv("CIUKI_DIBCMP_Y")) : 1;
                uint8_t *pt = c->mem + DC_POINTS; dc_put16(pt, (uint32_t)x0); dc_put16(pt + 2, (uint32_t)y0); dc_put16(pt + 4, 30); dc_put16(pt + 6, 1); dc_put16(pt + 8, 64); dc_put16(pt + 10, 1);
                DC_CALL(c, !en, 8, dcw_output, dc_far(c, DC_DEV + 0x40u * en), 18, 3, dc_far(c, DC_POINTS), dc_far(c, DC_PEN + 0x20u * en), 0, dc_far(c, DC_MODE + 0x40u * en), 0);
                printf("DIBCMP style %u opaque %u %s ", style, opaque, en ? "mine" : "real");
                for (int x = 0; x < 64; x++) printf("%c", c->mem[DC_BITS + 0x3000u * en + x / 8] >> (7 - x % 8) & 1 ? '.' : '#');
                printf("\n");
            }
        }
    }
    if (sections & 0x4000u) {                                         /* a probe: one styled segment in each direction */
        static const int dirs[12][2] = {{-37, 0}, {-38, 0}, {-39, 0}, {-40, 0}, {-41, 0}, {-44, 0}, {-33, 0}, {-36, 0}, {-20, 0}, {-40, 13}, {13, 40}, {13, -40}};
        for (unsigned style = 1; style < 5; style += 2) for (unsigned d = 0; d < 12; d++) {
            dc_surfaces(c, 96, 96, 1, 0xff); dc_mode(c, 13, 1, 0, 0);
            uint8_t pen[10] = {0}; dc_put16(pen, style); dc_put16(pen + 2, 1);
            if (!dc_object(c, 1, pen, sizeof(pen))) continue;
            for (int en = 0; en < 2; en++) {
                uint8_t *pt = c->mem + DC_POINTS; dc_put16(pt, 48); dc_put16(pt + 2, 48); dc_put16(pt + 4, (uint32_t)(48 + dirs[d][0])); dc_put16(pt + 6, (uint32_t)(48 + dirs[d][1]));
                DC_CALL(c, !en, 8, dcw_output, dc_far(c, DC_DEV + 0x40u * en), 18, 2, dc_far(c, DC_POINTS), dc_far(c, DC_PEN + 0x20u * en), 0, dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_CLIP));
                printf("DIBCMP dir style %u (%d,%d) %s ", style, dirs[d][0], dirs[d][1], en ? "mine" : "real");
                int ax = dirs[d][0] < 0 ? -dirs[d][0] : dirs[d][0], ay = dirs[d][1] < 0 ? -dirs[d][1] : dirs[d][1], n = ax > ay ? ax : ay;
                for (int k = 0; k < n; k++) {
                    int x = 48 + (ax >= ay ? (dirs[d][0] < 0 ? -k : k) : dirs[d][0] * k / n), y = 48 + (ax >= ay ? dirs[d][1] * k / n : (dirs[d][1] < 0 ? -k : k));
                    int any = 0; for (int yy = y - 1; yy <= y + 1; yy++) { if (yy < 0 || yy > 95) continue; unsigned row = 95u - (unsigned)yy;
                        if (!(c->mem[DC_BITS + 0x3000u * en + 12u * row + (unsigned)x / 8] >> (7 - x % 8) & 1)) any = 1; }
                    printf("%c", any ? '#' : '.');
                }
                printf("\n");
            }
        }
    }
    if (sections & 0x2000u) {                                         /* a probe: which styled radial lines differ */
        unsigned style = getenv("CIUKI_DIBCMP_STYLE") ? (unsigned)atoi(getenv("CIUKI_DIBCMP_STYLE")) : 1;
        for (int k = 0; k < 4 * 48; k++) {
            int side = k / 48, t = k % 48 - 24, x = side == 0 ? t : side == 1 ? 24 : side == 2 ? -t : -24, y = side == 0 ? -24 : side == 1 ? t : side == 2 ? 24 : -t;
            dc_surfaces(c, 64, 64, 1, 0xff); dc_mode(c, 13, 1, 0, 0);
            uint8_t pen[10] = {0}; dc_put16(pen, style); dc_put16(pen + 2, 1);
            if (!dc_object(c, 1, pen, sizeof(pen))) continue;
            for (int en = 0; en < 2; en++) {
                uint8_t *q = c->mem + DC_POINTS; dc_put16(q, 32); dc_put16(q + 2, 32); dc_put16(q + 4, (uint32_t)(32 + x)); dc_put16(q + 6, (uint32_t)(32 + y));
                DC_CALL(c, !en, 8, dcw_output, dc_far(c, DC_DEV + 0x40u * en), 18, 2, dc_far(c, DC_POINTS), dc_far(c, DC_PEN + 0x20u * en), 0, dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_CLIP));
            }
            if (memcmp(c->mem + DC_BITS, c->mem + DC_BITS + 0x3000u, 8 * 64)) printf("DIBCMP radial (%d,%d) differs\n", x, y);
        }
    }
    if (sections & 0x1000u) {                                         /* a probe: the solid brushes each engine realizes */
        static uint32_t probe[40]; unsigned np = 0;
        if (!getenv("CIUKI_DIBCMP_HATCH")) { for (unsigned g = 0; g < 256 && np < 40; g += 8) probe[np++] = g * 0x010101u;
        probe[np++] = 0xffffff; probe[np++] = 0x000080; probe[np++] = 0x0000ff; }
        else for (unsigned k = 0; k < 6; k++) probe[np++] = 0x02000000u | k;   /* hatches: style 2, index k */
        for (int kind = 0; kind < 1; kind++) for (unsigned k = 0; k < np; k++) {
            if (kind) dc_surfaces(c, 16, 16, 8, 0); else dc_pbitmaps(c, 16, 16, 0);
            uint8_t brush[12] = {0}; dc_put32(brush + 2, probe[k]);
            if (probe[k] >> 24 == 2) { dc_put16(brush, 2); dc_put32(brush + 2, 0x0000ff); dc_put16(brush + 6, probe[k] & 7u); dc_put32(brush + 8, 0x00ff00); }
            if (!dc_object(c, 2, brush, sizeof(brush))) continue;
            for (int en = 0; en < 2; en++) {
                printf("DIBCMP brush %s %06x %s:", kind ? "8bpp" : "pbitmap", probe[k], en ? "mine" : "real");
                for (int b = 0; b < (kind ? 14 + 64 + 64 : 14 + 96); b++) printf("%s%02x", b == 14 || b == 46 || b == 78 ? " | " : " ", c->mem[DC_BRUSH + 0x200u * en + b]);
                printf("\n");
            }
        }
    }
    if (sections & 0x0800u) {                                         /* a probe: the pens each engine realizes */
        static const uint32_t probe[] = {0, 0xffffff, 0x0000ff, 0x808080, 0xc0c0c0};
        for (unsigned k = 0; k < 5; k++) for (unsigned style = 0; style < 6; style += 5) {
            dc_pbitmaps(c, 16, 16, 0);
            uint8_t pen[10] = {0}; dc_put16(pen, style); dc_put16(pen + 2, 3); dc_put32(pen + 6, probe[k]);
            if (!dc_object(c, 1, pen, sizeof(pen))) continue;
            for (int en = 0; en < 2; en++) { printf("DIBCMP pen %u %06x %s:", style, probe[k], en ? "mine" : "real");
                for (int b = 0; b < 16; b++) printf(" %02x", c->mem[DC_PEN + 0x20u * en + b]); printf("\n"); }
        }
    }
    /* 1. CreateDIBPDevice: the same DIBENGINE (deType ... deFlags, the bits pointer, the bitmap info) at every depth. */
    if (sections & 1u) for (unsigned d = 0; d < 6; d++) for (int topdown = 0; topdown < 2; topdown++) {
        dc_surfaces(c, 37, topdown ? -21 : 21, depths[d], 0);
        dc_cases++;
        if (memcmp(c->mem + DC_DEV, c->mem + DC_DEV + 0x40, 48)) {
            uint8_t a[48], b[48]; memcpy(a, c->mem + DC_DEV, 48); memcpy(b, c->mem + DC_DEV + 0x40, 48);
            dc_put32(b + 22, dc_get32(b + 22) - 0x3000u);                 /* the bits are 0x3000 apart */
            if (memcmp(a, b, 48)) { dc_failures++; printf("DIBCMP differs CreateDIBPDevice %u bpp topdown %d:", depths[d], topdown);
                for (int k = 0; k < 48; k++) printf(" %02x/%02x", a[k], b[k]); printf("\n"); }
        }
    }
    /* 2. ColorInfo there and back: the logical colour each engine answers for a physical one it made. */
    static const uint32_t colors[] = {0, 0xffffff, 0x0000ff, 0x00ff00, 0xff0000, 0x808080, 0x7f7f7f, 0xc0c0c0, 0x123456, 0x80ff40, 0xff000003, 0x01000005};
    if (sections & 2u) for (unsigned d = 0; d < 6; d++) {
        dc_surfaces(c, 8, 8, depths[d], 0);
        for (unsigned k = 0; k < sizeof(colors) / sizeof(colors[0]); k++) {
            uint32_t back[2], forward[2];
            for (int en = 0; en < 2; en++) {
                forward[en] = DC_CALL(c, !en, 2, dcw_colorinfo, dc_far(c, DC_DEV + 0x40u * en), colors[k], dc_far(c, DC_OUT + 8u * en));
                back[en] = DC_CALL(c, !en, 2, dcw_colorinfo, dc_far(c, DC_DEV + 0x40u * en), dc_get32(c->mem + DC_OUT + 8u * en), 0);
            }
            if ((colors[k] >> 24) && depths[d] > 8) continue;           /* an index colour on a device without a table */
            dc_cases++;
            if ((back[0] & 0xffffff) != (back[1] & 0xffffff)) { dc_failures++;
                printf("DIBCMP differs ColorInfo %u bpp %#x: real %#x->%#x mine %#x->%#x\n", depths[d], colors[k], dc_get32(c->mem + DC_OUT), back[0], dc_get32(c->mem + DC_OUT + 8), back[1]); }
            (void)forward;
        }
    }
    /* 3. Cosmetic lines from the centre of a 1-bpp and an 8-bpp surface to every point of a square, each style, R2_COPYPEN and
     * R2_XORPEN, transparent and opaque background. */
    static const unsigned line_depths[] = {1, 8, 24};
    if (sections & 4u) for (unsigned d = 0; d < 3; d++) for (unsigned style = 0; style < 5; style++) for (unsigned mode = 0; mode < 2; mode++) {
        unsigned bpp = line_depths[d]; char what[96];
        dc_surfaces(c, 64, 64, bpp, 0xff);
        dc_mode(c, mode ? 7 : 13, style && mode ? 2 : 1, 0x00ff00, 0x0000ff);
        uint8_t pen[10] = {0}; dc_put16(pen, style); dc_put16(pen + 2, 1); dc_put32(pen + 6, 0x000000);
        if (!dc_object(c, 1, pen, sizeof(pen))) { dc_failures++; continue; }
        for (int k = 0; k < 4 * 48; k++) {
            int side = k / 48, t = k % 48 - 24, x = side == 0 ? t : side == 1 ? 24 : side == 2 ? -t : -24, y = side == 0 ? -24 : side == 1 ? t : side == 2 ? 24 : -t;
            for (int en = 0; en < 2; en++) {
                uint8_t *p = c->mem + DC_POINTS; dc_put16(p, 32); dc_put16(p + 2, 32); dc_put16(p + 4, (uint32_t)(32 + x)); dc_put16(p + 6, (uint32_t)(32 + y));
                DC_CALL(c, !en, 8, dcw_output, dc_far(c, DC_DEV + 0x40u * en), 18, 2, dc_far(c, DC_POINTS), dc_far(c, DC_PEN + 0x20u * en), 0,
                        dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_CLIP));
            }
        }
        snprintf(what, sizeof(what), "lines style %u rop %s", style, mode ? "xor" : "copy");
        dc_same(c, what, 64, 64, bpp);
    }
    /* 3b. Solid lines between pseudo-random points, one per surface, each compared (the tie rules of the line algorithm). */
    if (sections & 0x100u) {
        uint32_t seed = 12345u; int shown = 0;
        for (int k = 0; k < 400; k++) {
            int pt[4]; for (int j = 0; j < 4; j++) { seed = seed * 1103515245u + 12345u; pt[j] = (int)((seed >> 16) % 30u) + 1; }
            dc_surfaces(c, 32, 32, 1, 0xff); dc_mode(c, 13, 1, 0xffffff, 0);
            uint8_t pen[10] = {0}; dc_put16(pen + 2, 1);
            if (!dc_object(c, 1, pen, sizeof(pen))) { dc_failures++; continue; }
            for (int en = 0; en < 2; en++) {
                uint8_t *q = c->mem + DC_POINTS; for (int j = 0; j < 4; j++) dc_put16(q + 2 * j, (uint32_t)pt[j]);
                DC_CALL(c, !en, 8, dcw_output, dc_far(c, DC_DEV + 0x40u * en), 18, 2, dc_far(c, DC_POINTS), dc_far(c, DC_PEN + 0x20u * en), 0, dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_CLIP));
            }
            char what[64]; snprintf(what, sizeof(what), "line (%d,%d)-(%d,%d)", pt[0], pt[1], pt[2], pt[3]);
            if (!dc_same(c, what, 32, 32, 1) && shown++ < 12) {
                for (int en = 0; en < 2; en++) { printf("   %s:", en ? "mine" : "real");
                    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) if (!(c->mem[DC_BITS + 0x3000u * en + 4u * (31u - (unsigned)y) + x / 8] >> (7 - x % 8) & 1)) printf(" %d,%d", x, y);
                    printf("\n"); }
            }
        }
    }
    /* 4. Scan lines with brushes: solid colours, the six hatches (transparent and opaque), at 1, 4, 8, 24 bits. */
    static const unsigned fill_depths[] = {1, 4, 8, 24};
    if (sections & 8u) for (unsigned d = 0; d < 4; d++) for (unsigned b = 0; b < 10; b++) {
        unsigned bpp = fill_depths[d]; char what[96];
        dc_surfaces(c, 40, 24, bpp, 0x5a);
        dc_mode(c, b == 9 ? 7 : 13, b >= 6 ? 2 : 1, 0xffffff, 0);
        uint8_t brush[8] = {0};
        if (b < 3) { dc_put16(brush, 0); dc_put32(brush + 2, b == 0 ? 0 : b == 1 ? 0xffffff : 0x0000ff); }
        else { dc_put16(brush, 2); dc_put32(brush + 2, 0); dc_put16(brush + 6, b - 3 < 6 ? b - 3 : 5); }
        if (!dc_object(c, 2, brush, sizeof(brush))) { dc_failures++; continue; }
        for (int y = 0; y < 24; y++) for (int en = 0; en < 2; en++) {
            uint8_t *p = c->mem + DC_POINTS; dc_put16(p, 0); dc_put16(p + 2, (uint32_t)y);
            dc_put16(p + 4, (uint32_t)(y % 5)); dc_put16(p + 6, (uint32_t)(20 + y % 7)); dc_put16(p + 8, 25); dc_put16(p + 10, 38);
            DC_CALL(c, !en, 8, dcw_output, dc_far(c, DC_DEV + 0x40u * en), 4, 3, dc_far(c, DC_POINTS), 0, dc_far(c, DC_BRUSH + 0x200u * en),
                    dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_CLIP));
        }
        snprintf(what, sizeof(what), "scanlines brush %u", b);
        dc_same(c, what, 40, 24, bpp);
    }
    /* 5. Pixel and ScanLR. */
    if (sections & 16u) for (unsigned d = 0; d < 3; d++) {
        unsigned bpp = line_depths[d]; dc_surfaces(c, 32, 8, bpp, 0);
        dc_mode(c, 13, 1, 0xffffff, 0);
        for (int en = 0; en < 2; en++) {
            uint32_t white = dc_phys(c, en, 0xffffff);
            for (int k = 0; k < 8; k++) DC_CALL(c, !en, 9, dcw_pixel, dc_far(c, DC_DEV + 0x40u * en), (uint32_t)(3 * k + 1), (uint32_t)k, white, dc_far(c, DC_MODE + 0x40u * en));
        }
        dc_same(c, "Pixel", 32, 8, bpp);
        for (int k = 0; k < 8; k++) {
            uint32_t r[2];
            for (int en = 0; en < 2; en++) r[en] = DC_CALL(c, !en, 12, dcw_scanlr, dc_far(c, DC_DEV + 0x40u * en), 0, (uint32_t)k, dc_phys(c, en, 0xffffff), 1) & 0xffff;
            dc_cases++;
            if (r[0] != r[1]) { dc_failures++; printf("DIBCMP differs ScanLR %u bpp row %d: real %u mine %u\n", bpp, k, r[0], r[1]); }
        }
    }
    /* 6. DibToDevice and StretchDIBits of 1/4/8/24-bit DIBs onto 1/8/24-bit surfaces. */
    static const unsigned source_depths[] = {1, 4, 8, 24};
    if (sections & 32u) for (unsigned d = 0; d < 3; d++) for (unsigned s = 0; s < 4; s++) for (int op = 0; op < 3; op++) {
        unsigned bpp = line_depths[d], sbpp = source_depths[s]; char what[96];
        dc_surfaces(c, 48, 40, bpp, 0x33);
        dc_mode(c, 13, 2, 0xffffff, 0);
        dc_info(c, DC_SINFO, 13, 11, sbpp);
        for (uint32_t k = 0; k < dc_stride(13, sbpp) * 11; k++) c->mem[DC_SBITS + k] = (uint8_t)(k * 37u + 11u);
        for (int en = 0; en < 2; en++) {
            uint32_t dev = dc_far(c, DC_DEV + 0x40u * en);
            if (op == 0) DC_CALL(c, !en, 21, dcw_dibtodev, dev, 3, 5, 0, 11, dc_far(c, DC_CLIP), dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_SBITS), dc_far(c, DC_SINFO), 0);
            else DC_CALL(c, !en, 28, dcw_stretchdib, dev, 0, 2, 3, op == 1 ? 13 : 41, op == 1 ? 11 : 33, 0, 0, 13, 11, dc_far(c, DC_SBITS), dc_far(c, DC_SINFO), 0,
                         0x00cc0020, 0, dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_CLIP));
        }
        snprintf(what, sizeof(what), "%s of a %u-bit DIB", op == 0 ? "DibToDevice" : op == 1 ? "StretchDIBits 1:1" : "StretchDIBits x3", sbpp);
        dc_same(c, what, 48, 40, bpp);
    }
    /* 7. BitBlt and StretchBlt between surfaces of the same depth and from a 1-bit surface, several ROP3s. */
    static const uint32_t rops[] = {0x00cc0020, 0x00ee0086, 0x008800c6, 0x00660046, 0x00330008, 0x00f00021, 0x005a0049, 0x00b8074a, 0x00000042, 0x00ff0062};
    if (sections & 64u) for (unsigned d = 0; d < 3; d++) for (int mono = 0; mono < 2; mono++) for (unsigned r = 0; r < sizeof(rops) / sizeof(rops[0]); r++) {
        unsigned bpp = line_depths[d], sbpp = mono ? 1 : bpp; char what[96];
        dc_surfaces(c, 40, 20, bpp, 0x96);
        dc_mode(c, 13, 2, 0xffffff, 0x0000ff);
        uint8_t brush[8] = {0}; dc_put16(brush, 2); dc_put16(brush + 6, 4); dc_put32(brush + 2, 0x00ff00);
        if (!dc_object(c, 2, brush, sizeof(brush))) { dc_failures++; continue; }
        dc_info(c, DC_SINFO, 23, 9, sbpp);
        for (uint32_t k = 0; k < dc_stride(23, sbpp) * 9; k++) c->mem[DC_SBITS + k] = (uint8_t)(k * 53u + 7u);
        for (int en = 0; en < 2; en++) {
            memset(c->mem + DC_SDEV + 0x40u * en, 0, 0x40);
            DC_CALL(c, !en, 300, dcw_create, dc_far(c, DC_SINFO), dc_far(c, DC_SDEV + 0x40u * en), dc_far(c, DC_SBITS), 0);
            uint32_t dev = dc_far(c, DC_DEV + 0x40u * en), src = dc_far(c, DC_SDEV + 0x40u * en);
            DC_CALL(c, !en, 1, dcw_bitblt, dev, 4, 3, src, 2, 1, 19, 7, rops[r], dc_far(c, DC_BRUSH + 0x200u * en), dc_far(c, DC_MODE + 0x40u * en));
            DC_CALL(c, !en, 27, dcw_stretchblt, dev, 22, 6, 17, 13, src, 1, 1, 8, 6, rops[r], dc_far(c, DC_BRUSH + 0x200u * en), dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_CLIP));
        }
        snprintf(what, sizeof(what), "BitBlt/StretchBlt rop %#x from %u bits", rops[r], sbpp);
        dc_same(c, what, 40, 20, bpp);
    }
    /* 8. ExtTextOut with GDI's raster font (Windows 3.x FONTINFO), transparent and opaque, at 1 and 8 bits. */
    if ((sections & 128u) && faces[0].bytes) {
        uint32_t fbytes = 0;
        assert(!w16_gdi_font_build(faces[0].bytes, faces[0].size, 0, 1, 1, 96, 96, 0x20, c->mem + DC_FONT, 0x6000, dc_far(c, DC_FONT), &fbytes) && fbytes <= 0x6000);
        for (unsigned d = 0; d < 2; d++) for (int opaque = 0; opaque < 2; opaque++) {
            unsigned bpp = d ? 8 : 1; char what[96];
            dc_surfaces(c, 96, 24, bpp, 0xff);
            dc_mode(c, 13, opaque ? 2 : 1, 0x00ff00, 0);
            memcpy(c->mem + DC_LOGICAL, "Woof!", 5);
            for (int en = 0; en < 2; en++)
                DC_CALL(c, !en, 14, dcw_exttext, dc_far(c, DC_DEV + 0x40u * en), 3, 2, dc_far(c, DC_CLIP), dc_far(c, DC_LOGICAL), 5, dc_far(c, DC_FONT),
                        dc_far(c, DC_MODE + 0x40u * en), 0, 0, 0, 0);
            snprintf(what, sizeof(what), "ExtTextOut %s", opaque ? "opaque" : "transparent");
            dc_same(c, what, 96, 24, bpp);
        }
    }
    /* 9. On monochrome PBITMAPs (what UNIDRV draws its page into): scan lines with solid, hatched and pattern brushes (the
     * pattern a monochrome PBITMAP, as UNIDRV's halftone brushes), opaque and transparent; lines; BitBlt between PBITMAPs. */
    if (sections & 0x200u) {
        static const uint8_t pattern[8] = {0x00, 0xf0, 0xe0, 0xe0, 0x00, 0x0f, 0x0e, 0x0e};
        static const uint32_t solids[] = {0, 0xffffff, 0x0000ff, 0x404040, 0x808080, 0xc0c0c0, 0x123456, 0xe8e8e8, 0x00ff00, 0x010101};
        for (unsigned b = 0; b < 12 + 6 + 10; b++) for (unsigned rop = 0; rop < 2; rop++) {
            char what[96];
            dc_pbitmaps(c, 40, 24, 0x5a);
            dc_mode(c, rop ? 7 : 13, (b >= 3 && b < 9) ? 2 : 1, 0xffffff, 0);
            uint8_t brush[12] = {0}; dc_put32(brush + 8, 0xffffff);                /* LBRUSH lbBkColor: white */
            if (b < 3) { dc_put16(brush, 0); dc_put32(brush + 2, b == 0 ? 0 : b == 1 ? 0xffffff : 0x0000ff); }
            else if (b < 9) { dc_put16(brush, 2); dc_put16(brush + 6, b - 3); }
            else if (b >= 18) { dc_put16(brush, 0); dc_put32(brush + 2, solids[b - 18]); }
            else if (b >= 12) { dc_put16(brush, 2); dc_put16(brush + 6, b - 12); dc_put32(brush + 2, 0xffffff); dc_put32(brush + 8, 0); }
            else {                                                     /* BS_PATTERN: lbColor the far pointer of an 8x8 PBITMAP */
                uint8_t *pb = c->mem + DC_SDEV; memset(pb, 0, 32);
                dc_put16(pb + 2, 8); dc_put16(pb + 4, 8); dc_put16(pb + 6, 2); pb[8] = 1; pb[9] = 1; dc_put32(pb + 10, dc_far(c, DC_SBITS));
                for (int r = 0; r < 8; r++) { c->mem[DC_SBITS + 2 * r] = (uint8_t)(pattern[r] ^ (b == 10 ? 0xff : 0)); c->mem[DC_SBITS + 2 * r + 1] = 0; }
                dc_put16(brush, 3); dc_put32(brush + 2, dc_far(c, DC_SDEV));
            }
            if (!dc_object(c, 2, brush, sizeof(brush))) { dc_failures++; continue; }
            /* a dithered solid colour (not black or white) drawn as Windows 98's engine draws it is a recorded difference:
             * it draws some such colours solid with R2_COPYPEN and shifts other patterns' rows; UNIDRV gives the engine its
             * own halftone pattern brushes instead */
            uint32_t sc = b == 2 ? 0x0000ff : b >= 18 ? solids[b - 18] : 0;
            dc_report_only = (b == 2 || b >= 18) && sc != 0 && sc != 0xffffff;
            for (int y = 0; y < 24; y++) for (int en = 0; en < 2; en++) {
                uint8_t *q = c->mem + DC_POINTS; dc_put16(q, 0); dc_put16(q + 2, (uint32_t)y);
                dc_put16(q + 4, (uint32_t)(y % 5)); dc_put16(q + 6, (uint32_t)(20 + y % 7)); dc_put16(q + 8, 25); dc_put16(q + 10, 38);
                DC_CALL(c, !en, 8, dcw_output, dc_far(c, DC_DEV + 0x40u * en), 4, 3, dc_far(c, DC_POINTS), 0, dc_far(c, DC_BRUSH + 0x200u * en),
                        dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_CLIP));
            }
            snprintf(what, sizeof(what), "PBITMAP scanlines brush %u rop %u", b, rop);
            dc_same_bytes(c, what, dc_wbytes(40) * 24); dc_report_only = 0;
        }
        uint32_t seed = 777u;
        for (int k = 0; k < 200; k++) {
            int pt[10]; for (int j = 0; j < 10; j++) { seed = seed * 1103515245u + 12345u; pt[j] = (int)((seed >> 16) % 46u) + 1; }
            unsigned style = (unsigned)(k % 5), npts = 2u + (unsigned)(k % 4);
            dc_pbitmaps(c, 48, 48, 0xff); dc_mode(c, k & 8 ? 7 : 13, (k & 16) ? 2 : 1, 0xffffff, 0);
            uint8_t pen[10] = {0}; dc_put16(pen, style); dc_put16(pen + 2, 1);
            if (!dc_object(c, 1, pen, sizeof(pen))) { dc_failures++; continue; }
            for (int en = 0; en < 2; en++) {
                uint8_t *q = c->mem + DC_POINTS; for (unsigned j = 0; j < 2 * npts; j++) dc_put16(q + 2 * j, (uint32_t)pt[j]);
                DC_CALL(c, !en, 8, dcw_output, dc_far(c, DC_DEV + 0x40u * en), 18, npts, dc_far(c, DC_POINTS), dc_far(c, DC_PEN + 0x20u * en), 0, dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_CLIP));
            }
            char what[96]; snprintf(what, sizeof(what), "PBITMAP polyline %u points style %u (%d,%d)-(%d,%d)...", npts, style, pt[0], pt[1], pt[2], pt[3]);
            dc_report_only = style && npts > 2;                            /* the style phase at later joins: recorded */
            dc_same_bytes(c, what, dc_wbytes(48) * 48); dc_report_only = 0;
        }
    }
    if ((sections & 0x400u) && faces[0].bytes) {                         /* 10. ExtTextOut on a PBITMAP */
        uint32_t fbytes = 0;
        assert(!w16_gdi_font_build(faces[0].bytes, faces[0].size, 0, 1, 1, 96, 96, 0x20, c->mem + DC_FONT, 0x6000, dc_far(c, DC_FONT), &fbytes) && fbytes <= 0x6000);
        if (getenv("CIUKI_DIBCMP_DFF")) c->mem[DC_FONT + 52] |= (uint8_t)strtoul(getenv("CIUKI_DIBCMP_DFF"), 0, 0);
        if (getenv("CIUKI_DIBCMP_DFTYPE")) c->mem[DC_FONT] = (uint8_t)strtoul(getenv("CIUKI_DIBCMP_DFTYPE"), 0, 0);
        for (int opaque = 0; opaque < 2; opaque++) {
            dc_pbitmaps(c, 96, 24, 0xff); dc_mode(c, 13, opaque ? 2 : 1, 0xffffff, 0);
            memcpy(c->mem + DC_LOGICAL, "Woof!", 5);
            uint8_t *xf = c->mem + DC_LOGICAL + 0x20; memset(xf, 0, 32); dc_put16(xf, 16); dc_put16(xf + 2, 8); dc_put16(xf + 8, 400);   /* TEXTXFORM */
            uint32_t r[2];
            for (int en = 0; en < 2; en++)
                r[en] = DC_CALL(c, !en, 14, dcw_exttext, dc_far(c, DC_DEV + 0x40u * en), 3, 2, dc_far(c, DC_CLIP), dc_far(c, DC_LOGICAL), 5, dc_far(c, DC_FONT),
                                dc_far(c, DC_MODE + 0x40u * en), dc_far(c, DC_LOGICAL + 0x20), 0, 0, 0);
            printf("DIBCMP ExtTextOut answers real %#x mine %#x\n", r[0], r[1]);
            dc_same_bytes(c, opaque ? "PBITMAP ExtTextOut opaque" : "PBITMAP ExtTextOut transparent", dc_wbytes(96) * 24);
        }
    }
    printf("DIBCMP %d cases, %d differ, %d recorded differences\n", dc_cases, dc_failures, dc_known);
    int result = dc_failures;
    if (h->dying) { w16_host_destroy(h, 1); free(h); x86run_done(); free(f->mock.space); }
    else host_free(f, h, c->task);
    for (unsigned k = 0; k < ORIGINAL_MODULES; k++) { free(originals[k].bytes); originals[k].bytes = NULL; }
    free(c); free(f); return result > 100 ? 100 : result;
}

/* fx-pointprint c32: the builtin DIB engine without the owner's media (the authored and arithmetic expectations below come
 * from the Windows 95 DDK pages and the behaviour Windows 98's DIBENG.DLL showed in --dibcompare: CreateDIBPDevice's
 * DIBENGINE, ColorInfo, the line tie rule, the dash phases, the dither and hatch records), then the module's resolution:
 * GetModuleHandle/LoadLibrary("DIBENG") answer the builtin, or the user's own DIBENG.DLL from the Windows system directory
 * with its 32-bit segments admitted for that module only. */
static int dib_black(struct dibcmp *c, unsigned at, unsigned stride, unsigned height, int x, int y)
{ return !(c->mem[at + stride * (height - 1u - (unsigned)y) + (unsigned)x / 8] >> (7 - x % 8) & 1); }   /* a bottom-up 1-bit DIB */
static void dibeng_unit(int with_user)
{
    struct fixture *f = calloc(1, sizeof(*f)); assert(f);
    f->tid = 0x2206;
    user_dib = with_user ? user_dib_image : 0; user_dib_bytes = with_user ? user_dib_image_bytes : 0;
    struct dibcmp *c = calloc(1, sizeof(*c)); assert(c);
    c->h = host_new(f, &c->task);
    struct w16_host *h = c->h;
    uint16_t handle; assert(!w16_global_alloc(&h->globals, 0, 0x10000, h->tasks[c->task].handle, &handle));
    c->sel = W16_GLOBAL_SELECTOR_OF(handle); c->mem = w16_global_pointer(&h->globals, handle, 0); assert(c->mem);
    int dib = -1, kernel = -1;
    for (unsigned b = 0; b < h->builtin_count; b++) { if (!strcmp(h->builtins[b].name, "DIBENG")) dib = (int)b; if (!strcmp(h->builtins[b].name, "KERNEL")) kernel = (int)b; }
    assert(dib >= 0 && kernel >= 0);
    uint32_t k47 = 0, k50 = 0, k95 = 0;
    assert(!w16_stubs_bind(&h->stubs, (uint16_t)kernel, w16_exports_find(h->builtins[kernel].exports, h->builtins[kernel].count, 47, "", 0), &k47));
    assert(!w16_stubs_bind(&h->stubs, (uint16_t)kernel, w16_exports_find(h->builtins[kernel].exports, h->builtins[kernel].count, 50, "", 0), &k50));
    assert(!w16_stubs_bind(&h->stubs, (uint16_t)kernel, w16_exports_find(h->builtins[kernel].exports, h->builtins[kernel].count, 95, "", 0), &k95));
    static const uint8_t w_far[] = {4}, w_proc[] = {2, 4};
    memcpy(c->mem + 0xf000, "DIBENG", 7); memcpy(c->mem + 0xf010, "DIBENG.DLL", 11);
    c->real[47] = k47; c->real[50] = k50; c->real[95] = k95;
    uint32_t module = DC_CALL(c, 1, 47, w_far, dc_far(c, 0xf000)) & 0xffffu;
    if (with_user) {
        /* the user's DIBENG.DLL (here an authored stand-in): an NE module, its 32-bit segments admitted as every module's
         * (fx-win16beta: the host's default policy is Windows 98's, NE 2000h = USE32) */
        uint32_t slot; assert(!w16_ldr_find_loaded(&h->loader, "DIBENG", &slot) && module == h->loader.modules[slot].handle);
        assert((h->loader.modules[slot].policy & NE_POLICY_USE32) && (h->load_policy & W16_LDR_ALLOW_USE32));
        assert((DC_CALL(c, 1, 95, w_far, dc_far(c, 0xf010)) & 0xffffu) == module);       /* LoadLibrary answers the same module */
        uint32_t proc = DC_CALL(c, 1, 50, w_proc, module, 300);
        assert(proc >> 16);
        c->real[300] = proc;
        assert(DC_CALL(c, 1, 300, dcw_create, 0, 0, 0, 0) == 0x5150u);                    /* the stand-in's CreateDIBPDevice */
        printf("PASS c32 the user's own DIBENG.DLL: GetModuleHandle/LoadLibrary(\"DIBENG\") load it from the system directory, USE32 admitted for that module only, GetProcAddress reaches it\n");
    } else {
        assert(module == 0xff00u + (unsigned)dib);
        assert((DC_CALL(c, 1, 95, w_far, dc_far(c, 0xf010)) & 0xffffu) == module);
        static const uint16_t ordinals[] = {1, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 18, 19, 20, 21, 27, 28, 29, 30, 300, 400, 401, 402};
        for (unsigned k = 0; k < sizeof(ordinals) / sizeof(ordinals[0]); k++) {
            uint32_t proc = DC_CALL(c, 1, 50, w_proc, module, ordinals[k]);
            assert(proc >> 16);
            c->real[ordinals[k]] = c->mine[ordinals[k]] = proc;
        }
        assert(!(DC_CALL(c, 1, 50, w_proc, module, 403)));                                 /* not provided (display-only entries) */
        /* DIB_Enable: GDIINFO (110 bytes; DT_RASDISPLAY as KB Q141207; dpDEVICEsize 48; the engine's capabilities) */
        static const uint8_t w_enable[] = {4, 2, 4, 4, 4};
        assert((DC_CALL(c, 1, 5, w_enable, dc_far(c, 0x9000), 1, 0, 0, 0) & 0xffffu) == 110);
        const uint8_t *gi = c->mem + 0x9000;
        /* fx-pointprint c35: every word as Windows 98 SE's DIBENG.DLL writes it (its "DIBCMP Enable real" line) */
        static const int16_t dibeng_gdiinfo[55] = {1024, 1, 208, 156, 640, 480, 24, 1, -1, 100, 0, 0, 20, 48, 0, 35, 8, 8196, 1,
            -4455, 36, 36, 51, 102, 2080, 1560, 640, -480, 20800, 15600, 640, -480, 325, 325, 254, -254, 1625, 1625, 127, -127,
            2340, 2340, 127, -127, 96, 96, 4, 272};
        for (unsigned k = 0; k < 55; k++) assert((int16_t)(gi[2 * k] | gi[2 * k + 1] << 8) == dibeng_gdiinfo[k]);
        /* CreateDIBPDevice */
        dc_info(c, DC_INFO, 37, 21, 1);
        assert(DC_CALL(c, 1, 300, dcw_create, dc_far(c, DC_INFO), dc_far(c, DC_DEV + 0x40), dc_far(c, DC_BITS + 0x3000), 0) == 168);
        const uint8_t *de = c->mem + DC_DEV + 0x40;
        assert((de[0] | de[1] << 8) == 0x5250 && de[2] == 37 && de[4] == 21 && de[6] == 6 && de[8] == 1 && de[9] == 1 && dc_get32(de + 14) == (uint32_t)-8);
        assert(dc_get32(de + 22) == DC_BITS + 0x3000 + 160 && (de[26] | de[27] << 8) == c->sel && (de[28] | de[29] << 8) == 0x0800 && (de[30] | de[31] << 8) == 0x0400);
        assert(dc_get32(de + 32) == dc_far(c, DC_INFO));
        dc_info(c, DC_INFO, 37, -21, 1);
        assert(DC_CALL(c, 1, 300, dcw_create, dc_far(c, DC_INFO), dc_far(c, DC_DEV + 0x40), dc_far(c, DC_BITS + 0x3000), 0x0004) == 168);
        assert(dc_get32(de + 14) == 8 && dc_get32(de + 22) == DC_BITS + 0x3000 && (de[28] | de[29] << 8) == 0x0804);
        dc_info(c, DC_INFO, 4, 4, 16); dc_put32(c->mem + DC_INFO + 16, 3);
        dc_put32(c->mem + DC_INFO + 40, 0xf800); dc_put32(c->mem + DC_INFO + 44, 0x07e0); dc_put32(c->mem + DC_INFO + 48, 0x1f);
        assert(DC_CALL(c, 1, 300, dcw_create, dc_far(c, DC_INFO), dc_far(c, DC_DEV + 0x40), dc_far(c, DC_BITS + 0x3000), 0) == 32 && (de[28] & 0x40));
        dc_put32(c->mem + DC_INFO + 16, 1);                                                    /* RLE: refused */
        assert(DC_CALL(c, 1, 300, dcw_create, dc_far(c, DC_INFO), dc_far(c, DC_DEV + 0x40), dc_far(c, DC_BITS + 0x3000), 0) == 0);
        printf("PASS c32 DIBENG CreateDIBPDevice and DIB_Enable: the DIBENGINE (16/32-bit line widths, negative deDeltaScan for bottom-up, MONO table flag, FIVE6FIVE), GDIINFO\n");
        /* ColorInfo */
        dc_info(c, DC_INFO, 8, 8, 1); DC_CALL(c, 1, 300, dcw_create, dc_far(c, DC_INFO), dc_far(c, DC_DEV + 0x40), dc_far(c, DC_BITS + 0x3000), 0);
        assert(DC_CALL(c, 1, 2, dcw_colorinfo, dc_far(c, DC_DEV + 0x40), 0x808080, dc_far(c, DC_OUT)) == 0xffffff && dc_get32(c->mem + DC_OUT) == 1);
        assert(DC_CALL(c, 1, 2, dcw_colorinfo, dc_far(c, DC_DEV + 0x40), 0x7f7f7f, dc_far(c, DC_OUT)) == 0 && dc_get32(c->mem + DC_OUT) == 0);
        dc_info(c, DC_INFO, 8, 8, 16); DC_CALL(c, 1, 300, dcw_create, dc_far(c, DC_INFO), dc_far(c, DC_DEV + 0x40), dc_far(c, DC_BITS + 0x3000), 0x0400);
        assert(DC_CALL(c, 1, 2, dcw_colorinfo, dc_far(c, DC_DEV + 0x40), 0x808080, dc_far(c, DC_OUT)) == 0x808080 && dc_get32(c->mem + DC_OUT) == 0x3def);
        dc_info(c, DC_INFO, 8, 8, 24); DC_CALL(c, 1, 300, dcw_create, dc_far(c, DC_INFO), dc_far(c, DC_DEV + 0x40), dc_far(c, DC_BITS + 0x3000), 0x0400);
        assert(DC_CALL(c, 1, 2, dcw_colorinfo, dc_far(c, DC_DEV + 0x40), 0x123456, dc_far(c, DC_OUT)) == 0x123456 && dc_get32(c->mem + DC_OUT) == 0x563412);
        printf("PASS c32 DIBENG ColorInfo: nearest table entry at 1 bit, Windows 98's 5-5-5 rounding, 24-bit 0x00RRGGBB\n");
        /* lines: Windows 98's tie rule and dash phases */
        dc_surfaces(c, 32, 32, 1, 0xff); dc_mode(c, 13, 1, 0xffffff, 0);
        uint8_t pen[10] = {0}; dc_put16(pen + 2, 1); assert(dc_object(c, 1, pen, sizeof(pen)));
        static const int16_t segs[2][4] = {{18, 18, 22, 20}, {22, 12, 23, 4}};
        static const int8_t expect[2][8][2] = {{{18, 18}, {19, 18}, {20, 19}, {21, 19}, {-1, -1}}, {{22, 12}, {22, 11}, {22, 10}, {22, 9}, {23, 8}, {23, 7}, {23, 6}, {23, 5}}};
        for (unsigned k = 0; k < 2; k++) {
            dc_surfaces(c, 32, 32, 1, 0xff);
            uint8_t *q = c->mem + DC_POINTS; for (int j = 0; j < 4; j++) dc_put16(q + 2 * j, (uint32_t)segs[k][j]);
            assert(DC_CALL(c, 1, 8, dcw_output, dc_far(c, DC_DEV + 0x40), 18, 2, dc_far(c, DC_POINTS), dc_far(c, DC_PEN + 0x20), 0, dc_far(c, DC_MODE + 0x40), dc_far(c, DC_CLIP)) == 1);
            unsigned black = 0; for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) black += (unsigned)dib_black(c, DC_BITS + 0x3000, 4, 32, x, y);
            unsigned n = 0; for (; n < 8 && expect[k][n][0] >= 0; n++) assert(dib_black(c, DC_BITS + 0x3000, 4, 32, expect[k][n][0], expect[k][n][1]));
            assert(black == n);
        }
        dc_put16(pen, 1); assert(dc_object(c, 1, pen, sizeof(pen)));
        for (int dir = 0; dir < 2; dir++) {
            dc_surfaces(c, 64, 2, 1, 0xff); dc_mode(c, 13, 1, 0xffffff, 0);
            uint8_t *q = c->mem + DC_POINTS; dc_put16(q, dir ? 48 : 0); dc_put16(q + 2, 1); dc_put16(q + 4, dir ? 8 : 40); dc_put16(q + 6, 1);
            DC_CALL(c, 1, 8, dcw_output, dc_far(c, DC_DEV + 0x40), 18, 2, dc_far(c, DC_POINTS), dc_far(c, DC_PEN + 0x20), 0, dc_far(c, DC_MODE + 0x40), dc_far(c, DC_CLIP));
            char got[41] = {0}; for (int k = 0; k < 40; k++) got[k] = dib_black(c, DC_BITS + 0x3000, 8, 2, dir ? 48 - k : k, 1) ? '#' : '.';
            assert(!strcmp(got, dir ? "########################........########" : "################........################"));
        }
        printf("PASS c32 DIBENG cosmetic lines: ties as Windows 98 draws them, dash phase 8 (right) and the left-going start\n");
        /* brushes on a monochrome PBITMAP: the dither, black and white, a hatch, a pattern */
        static const struct { uint32_t color; uint8_t flags, rows[4]; } solids[] = {
            {0x808080, 0x80, {0xaa, 0x55, 0xaa, 0x55}}, {0x404040, 0x80, {0x88, 0x22, 0x88, 0x22}}, {0x202020, 0x80, {0x88, 0x00, 0x22, 0x00}},
            {0xc0c0c0, 0x80, {0xdd, 0x77, 0xdd, 0x77}}, {0x000000, 0x81, {0, 0, 0, 0}}, {0xffffff, 0x81, {0xff, 0xff, 0xff, 0xff}}, {0x0000ff, 0x80, {0x88, 0x22, 0x88, 0x22}}};
        for (unsigned k = 0; k < sizeof(solids) / sizeof(solids[0]); k++) {
            dc_pbitmaps(c, 16, 4, 0);
            uint8_t brush[12] = {0}; dc_put32(brush + 2, solids[k].color);
            assert(dc_object(c, 2, brush, sizeof(brush)));
            const uint8_t *b = c->mem + DC_BRUSH + 0x200;
            assert(b[0] == solids[k].flags && b[1] == 1 && dc_get32(b + 4) == solids[k].color && dc_get32(b + 14) == solids[k].color);
            for (unsigned r = 0; r < 4; r++) assert(b[78 + 4 * r] == solids[k].rows[r] && b[78 + 4 * r + 3] == solids[k].rows[r]);
            for (int y = 0; y < 4; y++) {
                uint8_t *q = c->mem + DC_POINTS; dc_put16(q, 0); dc_put16(q + 2, (uint32_t)y); dc_put16(q + 4, 0); dc_put16(q + 6, 16);
                assert(DC_CALL(c, 1, 8, dcw_output, dc_far(c, DC_DEV + 0x40), 4, 2, dc_far(c, DC_POINTS), 0, dc_far(c, DC_BRUSH + 0x200), dc_far(c, DC_MODE + 0x40), dc_far(c, DC_CLIP)) == 1);
                assert(c->mem[DC_BITS + 0x3000 + 2 * (unsigned)y] == solids[k].rows[y] && c->mem[DC_BITS + 0x3000 + 2 * (unsigned)y + 1] == solids[k].rows[y]);
            }
        }
        uint8_t hatch[12] = {0}; dc_put16(hatch, 2); dc_put16(hatch + 6, 4); dc_put32(hatch + 8, 0x00ff00);
        dc_pbitmaps(c, 16, 8, 0x55); assert(dc_object(c, 2, hatch, sizeof(hatch)));
        const uint8_t *hb = c->mem + DC_BRUSH + 0x200;
        assert(hb[0] == 0x90 && dc_get32(hb + 10) == 0x00ff00 && hb[46 + 16] == 0xff && hb[46 + 19] == 0xff && hb[46] == 0x08 && hb[46 + 3] == 0x08);
        uint8_t *pb = c->mem + DC_SDEV; memset(pb, 0, 32);
        dc_put16(pb + 2, 8); dc_put16(pb + 4, 8); dc_put16(pb + 6, 2); pb[8] = 1; pb[9] = 1; dc_put32(pb + 10, dc_far(c, DC_SBITS));
        static const uint8_t pattern[8] = {0x00, 0xf0, 0xe0, 0xe0, 0x00, 0x0f, 0x0e, 0x0e};
        for (int r = 0; r < 8; r++) { c->mem[DC_SBITS + 2 * r] = pattern[r]; c->mem[DC_SBITS + 2 * r + 1] = 0; }
        uint8_t pat[12] = {0}; dc_put16(pat, 3); dc_put32(pat + 2, dc_far(c, DC_SDEV));
        dc_pbitmaps(c, 16, 8, 0x55); assert(dc_object(c, 2, pat, sizeof(pat)));
        assert(c->mem[DC_BRUSH + 0x200] == 0x8c && dc_get32(c->mem + DC_BRUSH + 0x200 + 4) == dc_far(c, DC_SDEV));
        for (int y = 0; y < 8; y++) {
            uint8_t *q = c->mem + DC_POINTS; dc_put16(q, 0); dc_put16(q + 2, (uint32_t)y); dc_put16(q + 4, 0); dc_put16(q + 6, 16);
            DC_CALL(c, 1, 8, dcw_output, dc_far(c, DC_DEV + 0x40), 4, 2, dc_far(c, DC_POINTS), 0, dc_far(c, DC_BRUSH + 0x200), dc_far(c, DC_MODE + 0x40), dc_far(c, DC_CLIP));
            assert(c->mem[DC_BITS + 0x3000 + 2 * (unsigned)y] == pattern[y] && c->mem[DC_BITS + 0x3000 + 2 * (unsigned)y + 1] == pattern[y]);
        }
        printf("PASS c32 DIBENG brushes on a monochrome bitmap: the 8x8 Bayer dither with the quarter/three-quarter patterns, solid black/white, a hatch with its lbBkColor, a monochrome pattern\n");
        /* BitBlt monochrome -> 24 bits (text colour for 0, background for 1), StretchBlt x2, PATCOPY with a hatch */
        dc_surfaces(c, 8, 4, 24, 0); dc_mode(c, 13, 2, 0x00ff00, 0x0000ff);
        dc_info(c, DC_SINFO, 4, 2, 1); c->mem[DC_SBITS] = 0xa0; c->mem[DC_SBITS + 4] = 0x50;       /* rows bottom-up: 1010, 0101 */
        DC_CALL(c, 1, 300, dcw_create, dc_far(c, DC_SINFO), dc_far(c, DC_SDEV + 0x40), dc_far(c, DC_SBITS), 0);
        DC_CALL(c, 1, 27, dcw_stretchblt, dc_far(c, DC_DEV + 0x40), 0, 0, 8, 4, dc_far(c, DC_SDEV + 0x40), 0, 0, 4, 2, 0x00cc0020, 0, dc_far(c, DC_MODE + 0x40), dc_far(c, DC_CLIP));
        for (int y = 0; y < 4; y++) for (int x = 0; x < 8; x++) {
            const uint8_t *px = c->mem + DC_BITS + 0x3000 + 24u * (3u - (unsigned)y) + 3u * (unsigned)x;
            int srow = y / 2, scol = x / 2, bit = srow == 0 ? (0x50 >> (7 - scol)) & 1 : (0xa0 >> (7 - scol)) & 1;   /* top row = the DIB's last */
            uint32_t rgb = (uint32_t)px[2] | (uint32_t)px[1] << 8 | (uint32_t)px[0] << 16;
            assert(rgb == (bit ? 0x00ff00u : 0x0000ffu));
        }
        printf("PASS c32 DIBENG StretchBlt x2 of a monochrome surface onto 24 bits: 0 the text colour, 1 the background\n");
        /* DibToDevice of a 4-bit DIB onto 24 bits; StretchDIBits of an 8-bit grey DIB onto 1 bit (the nearest of black/white) */
        dc_surfaces(c, 8, 2, 24, 0); dc_mode(c, 13, 2, 0xffffff, 0);
        dc_info(c, DC_SINFO, 2, 1, 4); c->mem[DC_SBITS] = 0x9c;                                    /* VGA 9 (red) and 12 (blue) */
        assert(DC_CALL(c, 1, 21, dcw_dibtodev, dc_far(c, DC_DEV + 0x40), 3, 1, 0, 1, dc_far(c, DC_CLIP), dc_far(c, DC_MODE + 0x40), dc_far(c, DC_SBITS), dc_far(c, DC_SINFO), 0) == 1);
        const uint8_t *row1 = c->mem + DC_BITS + 0x3000;                                           /* y = 1: the DIB's bottom line */
        assert(row1[9] == 0 && row1[10] == 0 && row1[11] == 0xff && row1[12] == 0xff && row1[13] == 0 && row1[14] == 0);
        dc_surfaces(c, 8, 1, 1, 0);
        dc_info(c, DC_SINFO, 4, 1, 8); c->mem[DC_SBITS] = 0x00; c->mem[DC_SBITS + 1] = 0x7f; c->mem[DC_SBITS + 2] = 0x80; c->mem[DC_SBITS + 3] = 0xff;
        assert(DC_CALL(c, 1, 28, dcw_stretchdib, dc_far(c, DC_DEV + 0x40), 0, 0, 0, 8, 1, 0, 0, 4, 1, dc_far(c, DC_SBITS), dc_far(c, DC_SINFO), 0, 0x00cc0020, 0, dc_far(c, DC_MODE + 0x40), dc_far(c, DC_CLIP)) == 1);
        assert(c->mem[DC_BITS + 0x3000] == 0x0f);
        printf("PASS c32 DIBENG DibToDevice (4-bit table onto 24 bits) and StretchDIBits (8-bit greys onto 1 bit)\n");
        /* Pixel and ScanLR */
        dc_surfaces(c, 32, 2, 1, 0); dc_mode(c, 13, 1, 0xffffff, 0);
        assert(DC_CALL(c, 1, 9, dcw_pixel, dc_far(c, DC_DEV + 0x40), 9, 1, 1, dc_far(c, DC_MODE + 0x40)) == 1);
        assert(DC_CALL(c, 1, 9, dcw_pixel, dc_far(c, DC_DEV + 0x40), 9, 1, 0, 0) == 1 && DC_CALL(c, 1, 9, dcw_pixel, dc_far(c, DC_DEV + 0x40), 8, 1, 0, 0) == 0);
        assert((DC_CALL(c, 1, 12, dcw_scanlr, dc_far(c, DC_DEV + 0x40), 0, 1, 1, 1) & 0xffff) == 9 && (DC_CALL(c, 1, 12, dcw_scanlr, dc_far(c, DC_DEV + 0x40), 31, 1, 1, 3) & 0xffff) == 9);
        printf("PASS c32 DIBENG Pixel and ScanLR\n");
        /* ExtTextOut with GDI's raster font (Windows 3.x FONTINFO) on a 1-bit DIB, and its extent */
        uint32_t fbytes = 0;
        assert(!w16_gdi_font_build(faces[0].bytes, faces[0].size, 0, 1, 1, 96, 96, 0x20, c->mem + DC_FONT, 0x6000, dc_far(c, DC_FONT), &fbytes));
        dc_surfaces(c, 96, 24, 1, 0xff); dc_mode(c, 13, 1, 0xffffff, 0);
        memcpy(c->mem + DC_LOGICAL, "Woof", 4);
        uint32_t extent = DC_CALL(c, 1, 14, dcw_exttext, dc_far(c, DC_DEV + 0x40), 0, 0, 0, dc_far(c, DC_LOGICAL), (uint32_t)(uint16_t)-4, dc_far(c, DC_FONT), dc_far(c, DC_MODE + 0x40), 0, 0, 0, 0);
        assert(extent >> 16 == 16 && (extent & 0xffff) > 16);
        assert(DC_CALL(c, 1, 14, dcw_exttext, dc_far(c, DC_DEV + 0x40), 3, 2, dc_far(c, DC_CLIP), dc_far(c, DC_LOGICAL), 4, dc_far(c, DC_FONT), dc_far(c, DC_MODE + 0x40), 0, 0, 0, 0) == extent);
        unsigned ink = 0; for (int y = 0; y < 24; y++) for (int x = 0; x < 96; x++) ink += (unsigned)dib_black(c, DC_BITS + 0x3000, 12, 24, x, y);
        assert(ink > 20); for (int y = 0; y < 24; y++) assert(!dib_black(c, DC_BITS + 0x3000, 12, 24, (int)(extent & 0xffff) + 4, y));
        printf("PASS c32 DIBENG ExtTextOut with GDI's raster font: %u ink pixels, extent %ux%u\n", ink, extent & 0xffff, extent >> 16);
        /* BitmapBits (get, set) and DibBltExt (get into a 24-bit DIB) */
        static const uint8_t w_bits[] = {4, 4, 4, 4}, w_dibblt[] = {4, 2, 2, 2, 4, 4, 4, 4, 2};
        dc_pbitmaps(c, 16, 2, 0); c->mem[DC_BITS + 0x3000] = 0xc3; c->mem[DC_BITS + 0x3001] = 0x3c;
        assert(DC_CALL(c, 1, 30, w_bits, dc_far(c, DC_DEV + 0x40), 2, 4, dc_far(c, DC_SBITS)) == 4 && c->mem[DC_SBITS] == 0xc3 && c->mem[DC_SBITS + 1] == 0x3c);
        c->mem[DC_SBITS + 2] = 0x81; assert(DC_CALL(c, 1, 30, w_bits, dc_far(c, DC_DEV + 0x40), 1, 4, dc_far(c, DC_SBITS)) == 4 && c->mem[DC_BITS + 0x3002] == 0x81);
        dc_info(c, DC_SINFO, 16, 2, 24);
        assert((DC_CALL(c, 1, 401, w_dibblt, dc_far(c, DC_DEV + 0x40), 1, 0, 2, dc_far(c, DC_SBITS + 0x100), dc_far(c, DC_SINFO), dc_far(c, DC_MODE + 0x40), 0, 0) & 0xffff) == 2);
        const uint8_t *top = c->mem + DC_SBITS + 0x100 + 48;                                       /* DIB row 1 = the bitmap's top row */
        assert(top[0] == 0xff && top[3] == 0xff && top[6] == 0 && top[12] == 0 && top[18] == 0xff && top[21] == 0xff);   /* 0xC3 */
        printf("PASS c32 DIBENG BitmapBits and DibBltExt\n");
    }
    host_free(f, h, c->task);
    free(c); free(f);
}

/* ------------------------------------------------------------------ fx-pointprint c32: the engine font, FD_QUERY_OUTLINE */
/* GDI.302/315 as Windows 98 SE's GDI.EXE answers them (the 211-byte FONTINFO, dfType 3, a zero height made 12 points and
 * written back, a LOGFONT without face or height refused), GDI's widths of an engine font, and GDI.317 query 2: the
 * GGO_NATIVE records of characters of the TrueType file given (the fixture's GetFontData), printed as
 *   OUTLINE <char> <bytes> [P <x> <y> | L <n> <x> <y>... | Q <n> <x> <y>...]...
 * with the FIXED values in hex, for test_prndrv.py's independent reading of the same file. */
static uint32_t engine_call(struct w16_host *h, unsigned task, unsigned ordinal, const uint8_t *raw, unsigned bytes)
{
    uint32_t value = 0; assert(!w16_tt_engine(h, task, ordinal, raw, bytes, &value)); return value;
}
static void realize_args(uint8_t raw[16], uint16_t lead, uint32_t lf, uint32_t xform, uint32_t font, uint16_t flags)
{
    raw[0] = (uint8_t)flags; raw[1] = (uint8_t)(flags >> 8);
    memcpy(raw + 2, &font, 4); memcpy(raw + 6, &xform, 4); memcpy(raw + 10, &lf, 4); raw[14] = (uint8_t)lead; raw[15] = (uint8_t)(lead >> 8);
}
static void glyph_args(uint8_t raw[22], uint32_t font, uint16_t ch, uint16_t query, uint32_t bits, uint32_t size, uint32_t metrics)
{
    memcpy(raw, &metrics, 4); memcpy(raw + 4, &size, 4); memcpy(raw + 8, &bits, 4); raw[12] = (uint8_t)query; raw[13] = 0;
    raw[14] = (uint8_t)ch; raw[15] = (uint8_t)(ch >> 8); memcpy(raw + 16, &font, 4); raw[20] = 0x37; raw[21] = 2;
}
/* fx-pointprint c33: the stock fonts' LOGFONTs as Windows 98 SE's GDI.EXE creates them (prndrv.c stock_fonts: segment 11 of
 * GDI.EXE, the system font files VGASYS.FON/VGAFIX.FON, the strings 200-204). */
static void stock_unit(void)
{
    static const struct { unsigned index; int height, width, weight, charset, out, clip, quality, pitch; const char *face; } want[] = {
        {10, 12, 8, 0, 255, 0, 2, 2, 0x01, "Terminal"}, {11, 12, 9, 0, 0, 0, 2, 2, 0x01, "Courier"},
        {12, 12, 9, 0, 0, 0, 2, 2, 0x02, "MS Sans Serif"}, {13, 16, 7, 700, 0, 1, 2, 2, 0x22, "System"},
        {14, 0, 0, 0, 0, 0, 0, 0, 0x01, "Courier New"}, {16, 15, 8, 400, 0, 1, 2, 2, 0x31, "Fixedsys"},
        {17, -11, 0, 400, 0, 0, 0, 0, 0x00, "MS Sans Serif"}};
    for (unsigned k = 0; k < sizeof(want) / sizeof(want[0]); k++) {
        struct w16prn_font f; memset(&f, 0x55, sizeof(f));
        assert(w16prn_stock_font(want[k].index, &f));
        assert(f.height == want[k].height && f.width == want[k].width && f.weight == want[k].weight && f.charset == want[k].charset);
        assert(f.out_precision == want[k].out && f.clip_precision == want[k].clip && f.quality == want[k].quality && f.pitch == want[k].pitch);
        assert(!strcmp(f.face, want[k].face) && !f.italic && !f.underline && !f.strikeout);
    }
    struct w16prn_font f; assert(!w16prn_stock_font(15, &f) && !w16prn_stock_font(9, &f) && !w16prn_stock_font(18, &f));
    printf("PASS c33 stock fonts: Windows 98 SE's LOGFONTs (Terminal, Courier, MS Sans Serif, System, Courier New, Fixedsys, the GUI font)\n");
}
/* fx-pointprint c34: Windows 98's glyph-index engine fonts (ttengine.c engine_font). A printer whose GDIINFO dpCaps1 has
 * C1_GLYPH_INDEX gets the glyph form (dfType 23h, the glyph count at 1Dh, the break glyph at 1Fh, the character range at 52h,
 * byte 33h bit 2) unless GDI.315's flags word has bit 0 (the character form, count and break glyph at 52h/54h); GDI.299 and
 * GDI.303 take glyph indices (glyph 0's advance past the count), GDI.316 glyph WORDs, GDI.317 a glyph (bitmap and outline);
 * GDI's text conversion gives the font file's glyphs. Printed for test_prndrv.py's reading of the same file:
 *   GLYPHFORM glyphs <n> break <g>, GOUTLINE <glyph> ..., TEXTGLYPHS <H> <e acute> <space> <0x80>. */
static void glyph_form_unit(struct w16_host *h, unsigned task, uint8_t *mem, uint32_t LF, uint32_t XF, uint32_t M, uint32_t BITS)
{
    struct w16prn *gp = calloc(1, sizeof(*gp)); assert(gp);
    gp->gdiinfo[W16PRN_GI_CAPS1 + 1] = 0x01;                                          /* C1_GLYPH_INDEX 0100h */
    h->print_dcs[0].used = 1; h->print_dcs[0].dc = 0x2a6; h->print_dcs[0].printer = gp; h->print_dcs[0].cancel = 0;
    /* each engine font in its own block (GDI keys them by selector) */
    uint16_t blocks[3]; uint8_t *bm[3]; uint32_t bf[3];
    for (unsigned k = 0; k < 3; k++) {
        assert(!w16_global_alloc(&h->globals, 0, 0x100, h->tasks[task].handle, &blocks[k]));
        bm[k] = w16_global_pointer(&h->globals, blocks[k], 0); assert(bm[k]); memset(bm[k], 0xee, 0x100);
        bf[k] = (uint32_t)W16_GLOBAL_SELECTOR_OF(blocks[k]) << 16;
    }
    const uint32_t GFONT = bf[0], CFONT = bf[1], OUT = LF | 0x700, STR = LF | 0x780;
    uint8_t raw[22];
    realize_args(raw, 0x2a6, LF, XF, GFONT, 0); assert(engine_call(h, task, 315, raw, 16) == 1);
    const uint8_t *gi = bm[0], *ci = bm[1];
    unsigned glyphs = gi[0x1d] | gi[0x1e] << 8, brk = gi[0x1f] | gi[0x20] << 8;
    assert(gi[0] == 0x23 && gi[0x33] == 4 && !memcmp(gi + 0x52, "\x1f\xff\0\x01", 4) && glyphs > 255 && brk && brk < glyphs);
    printf("GLYPHFORM glyphs %u break %u\n", glyphs, brk);
    /* GDI.315's flags bit 0: the character form */
    realize_args(raw, 0x2a6, LF, XF, CFONT, 1); assert(engine_call(h, task, 315, raw, 16) == 1);
    assert(ci[0] == 3 && ci[0x33] == 0 && !memcmp(ci + 0x1d, "\x1f\xff\0\x01", 4));
    assert((unsigned)(ci[0x52] | ci[0x53] << 8) == glyphs && (unsigned)(ci[0x54] | ci[0x55] << 8) == brk);
    /* GDI.302 (flags 0) on the same printer: the glyph form */
    uint8_t r302[12]; memcpy(r302, &bf[2], 4); memcpy(r302 + 4, &XF, 4); memcpy(r302 + 8, &LF, 4);
    assert(engine_call(h, task, 302, r302, 12) == 0xd3 && bm[2][0] == 0x23 && bm[2][0x33] == 4);
    /* GDI.299 / GDI.303: glyph indices; past the count glyph 0's advance (the stand-in: glyph g is character g + 29) */
    for (unsigned ordinal = 299; ordinal <= 303; ordinal += 4) {
        uint8_t cw[12]; memcpy(cw, &OUT, 4); memcpy(cw + 8, &GFONT, 4);
        cw[6] = 3; cw[7] = 0; cw[4] = 4; cw[5] = 0;                                    /* first 3 (the space), last 4 */
        memset(mem + 0x700, 0xee, 8);
        assert(engine_call(h, task, ordinal, cw, 12) == 1 && mem[0x700] == 6 && mem[0x702] == 7 && mem[0x704] == 0xee);
        unsigned first = glyphs - 1, last = glyphs + 1, c = 32u + first % 224u;
        cw[6] = (uint8_t)first; cw[7] = (uint8_t)(first >> 8); cw[4] = (uint8_t)last; cw[5] = (uint8_t)(last >> 8);
        assert(engine_call(h, task, ordinal, cw, 12) == 1);
        assert(mem[0x700] == 6 + (c & 1) && mem[0x702] == 7 && mem[0x704] == 7);     /* glyph 0 = character 29: 7 */
    }
    /* the character form keeps character codes */
    { uint8_t cw[12]; memcpy(cw, &OUT, 4); memcpy(cw + 8, &CFONT, 4); cw[6] = 'A'; cw[7] = 0; cw[4] = 'B'; cw[5] = 0;
      assert(engine_call(h, task, 303, cw, 12) == 1 && mem[0x700] == 7 && mem[0x702] == 6); }
    /* GDI.316: glyph WORDs */
    { static const uint8_t words[6] = {3, 0, 4, 0, 'H' - 29, 0}; memcpy(mem + 0x780, words, 6);
      uint8_t cs[14]; memcpy(cs, &OUT, 4); cs[4] = 3; cs[5] = 0; memcpy(cs + 6, &STR, 4); memcpy(cs + 10, &GFONT, 4);
      assert(engine_call(h, task, 316, cs, 14) == 1 && mem[0x700] == 6 && mem[0x702] == 7 && mem[0x704] == 6); }
    /* GDI.317: a glyph's bitmap metrics (glyph 'H' - 29 is the stand-in's 'H': advance 6) and outline (by glyph index) */
    glyph_args(raw, GFONT, 'H' - 29, 4, 0, 0, M); assert(engine_call(h, task, 317, raw, 22) != 0);
    { uint32_t m[6]; memcpy(m, mem + (M & 0xffffu), 24); assert(m[4] == 6u << 16 && m[0] == 4); }
    static const unsigned outline_glyphs[] = {43, 300, 0};
    for (unsigned k = 0; k < 3; k++) {
        unsigned g = k == 2 ? brk : outline_glyphs[k];
        glyph_args(raw, GFONT, (uint16_t)g, 2, 0, 0, M);
        uint32_t need = engine_call(h, task, 317, raw, 22);
        assert(need != 0xffffffffu && need < 0x8000);
        glyph_args(raw, GFONT, (uint16_t)g, 2, BITS, need, M); assert(engine_call(h, task, 317, raw, 22) == need);
        printf("GOUTLINE %u %u", g, need);
        const uint8_t *o = mem + (BITS & 0xffffu);
        for (uint32_t at = 0; at < need;) {
            uint32_t cb, x, y; memcpy(&cb, o + at, 4); memcpy(&x, o + at + 8, 4); memcpy(&y, o + at + 12, 4);
            assert(cb >= 16 && at + cb <= need);
            printf(" P %x %x", x, y);
            for (uint32_t c = at + 16; c < at + cb;) {
                uint16_t kind = (uint16_t)(o[c] | o[c + 1] << 8), count = (uint16_t)(o[c + 2] | o[c + 3] << 8);
                assert((kind == 1 || kind == 2) && count && c + 4 + 8u * count <= at + cb);
                printf(" %c %u", kind == 1 ? 'L' : 'Q', count);
                for (unsigned j = 0; j < count; j++) { memcpy(&x, o + c + 4 + 8 * j, 4); memcpy(&y, o + c + 8 + 8 * j, 4); printf(" %x %x", x, y); }
                c += 4 + 8u * count;
            }
            at += cb;
        }
        printf("\n");
    }
    /* GDI's text conversion for a glyph-form driver: the font file's glyphs of the ANSI codes (Windows-1252) */
    { static const uint8_t text[4] = {'H', 0xe9, ' ', 0x80}; uint8_t words[8];
      assert(!w16_tt_text_glyphs(h, mem, text, 4, words));
      printf("TEXTGLYPHS %u %u %u %u\n", words[0] | words[1] << 8, words[2] | words[3] << 8, words[4] | words[5] << 8, words[6] | words[7] << 8);
      assert((unsigned)(words[4] | words[5] << 8) == brk); }
    for (unsigned k = 0; k < 3; k++) {
        uint8_t d301[4]; memcpy(d301, &bf[k], 4); assert(engine_call(h, task, 301, d301, 4) == 1);
        assert(!w16_global_free(&h->globals, blocks[k]));
    }
    h->print_dcs[0].used = 0; h->print_dcs[0].printer = 0; free(gp);
    printf("PASS c34 glyph-index engine fonts: the glyph form on a C1_GLYPH_INDEX printer (dfType 23h, count, break glyph, range, "
           "33h bit 2), the character form with GDI.315 flags bit 0, GDI.299/303/316/317 by glyph index, GDI's text conversion\n");
}
static void engine_unit(const char *ttf_path)
{
    struct fixture *f = calloc(1, sizeof(*f)); assert(f);
    f->tid = 0x2207;
    unsigned task; struct w16_host *h = host_new(f, &task);
    uint16_t handle; assert(!w16_global_alloc(&h->globals, 0, 0x10000, h->tasks[task].handle, &handle));
    uint32_t sel = W16_GLOBAL_SELECTOR_OF(handle); uint8_t *mem = w16_global_pointer(&h->globals, handle, 0); assert(mem);
    const uint32_t LF = sel << 16, XF = LF | 0x40, FONT = LF | 0x100, M = LF | 0x200, BITS = LF | 0x1000;
    fake_gdi = 1; fake_objects = 0;
    uint8_t raw[22];
    /* 1. a LOGFONT with neither a face nor a height is refused; a zero height becomes 12 points (no printer: 96 dpi) */
    memset(mem, 0, 0x300);
    realize_args(raw, 0x237, LF, 0, 0, 0); assert(engine_call(h, task, 315, raw, 16) == 0);
    memcpy(mem + 18, "Arial", 6);
    assert(engine_call(h, task, 315, raw, 16) == 0xd3 && mem[0] == 16 && mem[1] == 0);
    /* 2. the size answer is 211 for every height; the FONTINFO: dfType 3, no table, the face after the header */
    mem[0] = 0x20; mem[1] = 0x03;                                                     /* 800 pixels */
    assert(engine_call(h, task, 315, raw, 16) == 0xd3);
    memset(mem + 0x100, 0xee, 0x100);
    realize_args(raw, 0x237, LF, XF, FONT, 1); assert(engine_call(h, task, 315, raw, 16) == 1);
    const uint8_t *fi = mem + 0x100;
    /* c33: dfFace is the relative offset 83h (GDI.EXE), the face then the realized face's name; GDI's private fields */
    /* c34: no printer, no C1_GLYPH_INDEX: the character form, GDI.EXE's range 1Fh-FFh (default +0, break +1); the authored font
     * file has no 'maxp': no glyph count at 52h */
    assert(fi[0] == 3 && (fi[22] | fi[23] << 8) == 800 && fi[29] == 0x1f && fi[30] == 0xff && fi[31] == 0 && fi[32] == 1);
    assert(!memcmp(fi + 0x83, "Arial", 6) && fi[0x33] == 0 && !memcmp(fi + 0x52, "\0\0\0\0", 4));
    assert(!memcmp(fi + 39, "\x83\0\0\0", 4) && !memcmp(fi + 0x89, "Arial", 6));
    assert((fi[0x4c] | fi[0x4d] << 8) == 0x100 && (fi[0x4e] | fi[0x4f] << 8) == 800 && (fi[0x3e] | fi[0x3f] << 8) == 0);   /* no 'head' */
    assert(!memcmp(fi + 43, "\0\0\0\0\0\0\0\0", 8) && fi[210] == 0 && fi[211] == 0xee);   /* no bits; 211 bytes written */
    uint8_t cw[] = {0, 0, 0, 0, 'B', 0, 'A', 0, 0, 0, 0, 0}; uint32_t widths = LF | 0x80;
    memcpy(cw, &widths, 4); memcpy(cw + 8, &(uint32_t){FONT}, 4);
    assert(engine_call(h, task, 303, cw, 12) == 1 && mem[0x80] == 7 && mem[0x82] == 6);  /* the stand-in's advances */
    /* 3. EngineRealizeFont answers 211 for the size and for the realization */
    uint8_t r302[12]; memcpy(r302, &(uint32_t){LF | 0x300}, 4); memcpy(r302 + 4, &(uint32_t){0}, 4); memcpy(r302 + 8, &(uint32_t){LF}, 4);
    uint32_t zero = 0; memcpy(r302, &zero, 4); assert(engine_call(h, task, 302, r302, 12) == 0xd3);
    uint8_t d301[4]; memcpy(d301, &(uint32_t){FONT}, 4); assert(engine_call(h, task, 301, d301, 4) == 1);
    printf("PASS c32 engine font: EngineRealizeFont(Ext) as Windows 98 SE GDI.EXE answers (211 bytes, dfType 3, no table or glyphs, 12 points for a zero height written back, empty LOGFONT refused), GDI's widths\n");
    if (ttf_path) {
        FILE *t = fopen(ttf_path, "rb"); assert(t);
        ttf = malloc(1u << 21); assert(ttf); ttf_size = (uint32_t)fread(ttf, 1, 1u << 21, t); fclose(t); assert(ttf_size > 1000);
        memset(mem, 0, 0x300); memcpy(mem + 18, "Liberation Sans", 16); mem[0] = 100;  /* 100 pixels per em (the stand-in has no leading) */
        realize_args(raw, 0x237, LF, 0, 0, 0); assert(engine_call(h, task, 315, raw, 16) == 0xd3);
        realize_args(raw, 0x237, LF, XF, FONT, 0); assert(engine_call(h, task, 315, raw, 16) == 1);
        /* c33: GDI's private fields from the font file: 34h-3Ah underline and strikeout, 3Eh the em square, 4Eh the em height */
#define W16(o) (fi[o] | fi[(o) + 1] << 8)
        printf("ENGINEINFO ascent %d ppem %d ul %d %d so %d %d em %d scale %d\n", (int16_t)W16(8), W16(0x4e), (int16_t)W16(0x34), W16(0x36),
               (int16_t)W16(0x38), W16(0x3a), W16(0x3e), W16(0x4c));
#undef W16
        static const uint8_t chars[] = {'H', 'o', 'e', 0xc4, 0xe9, '%', ' ', 0x80};
        for (unsigned k = 0; k < sizeof(chars); k++) {
            glyph_args(raw, FONT, chars[k], 2, 0, 0, M);
            uint32_t need = engine_call(h, task, 317, raw, 22);
            assert(need != 0xffffffffu && need < 0x8000);
            if (need) { glyph_args(raw, FONT, chars[k], 2, BITS, need - 1, M); assert(engine_call(h, task, 317, raw, 22) == 0xffffffffu); }
            memset(mem + 0x1000, 0, need + 16);
            glyph_args(raw, FONT, chars[k], 2, BITS, need, M); assert(engine_call(h, task, 317, raw, 22) == need);
            uint32_t m[6]; memcpy(m, mem + 0x200, 24);
            assert(m[2] == 0 && m[3] == 0 && m[4] == (uint32_t)(6 + (chars[k] & 1)) << 16 && m[5] == 0);   /* origin (0,0), GDI's advance */
            printf("OUTLINE %u %u", chars[k], need);
            const uint8_t *o = mem + 0x1000;
            for (uint32_t at = 0; at < need;) {
                uint32_t cb, type, x, y; memcpy(&cb, o + at, 4); memcpy(&type, o + at + 4, 4); memcpy(&x, o + at + 8, 4); memcpy(&y, o + at + 12, 4);
                assert(type == 24 && cb >= 16 && at + cb <= need);
                printf(" P %x %x", x, y);
                for (uint32_t c = at + 16; c < at + cb;) {
                    uint16_t kind = (uint16_t)(o[c] | o[c + 1] << 8), count = (uint16_t)(o[c + 2] | o[c + 3] << 8);
                    assert((kind == 1 || kind == 2) && count && c + 4 + 8u * count <= at + cb);
                    printf(" %c %u", kind == 1 ? 'L' : 'Q', count);
                    for (unsigned j = 0; j < count; j++) { memcpy(&x, o + c + 4 + 8 * j, 4); memcpy(&y, o + c + 8 + 8 * j, 4); printf(" %x %x", x, y); }
                    c += 4 + 8u * count;
                }
                at += cb;
            }
            printf("\n");
        }
        /* the bitmap queries are unchanged; another query, or an outline past the buffer, is refused */
        glyph_args(raw, FONT, 'H', 8, BITS, 0x8000, M); assert(engine_call(h, task, 317, raw, 22) == 0);
        glyph_form_unit(h, task, mem, LF, XF, M, BITS);
        free(ttf); ttf = 0; ttf_size = 0;
        printf("PASS c32 FD_QUERY_OUTLINE: GGO_NATIVE records of the font file's glyphs (simple, composite, the space), the size, a short buffer refused\n");
    }
    fake_gdi = 0;
    host_free(f, h, task); free(f);
}
