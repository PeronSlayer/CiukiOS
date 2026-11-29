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
static void *W32API fake_find_window_ex(void *parent, void *after, const char *cls, const char *title)
{
    (void)parent; (void)after; printf("USER32 FindWindowExA(%s, %s) -> 0\n", (uintptr_t)cls > 0xffff ? cls : "#atom", title ? title : "NULL"); return NULL;
}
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
    (void)r; printf("NOTE guest fault %s\n", name); ((struct fixture *)p)->faults++;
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
    if (original_dir && getenv("CIUKI_W16_USE32")) h->load_policy |= W16_LDR_ALLOW_USE32;   /* c31 experiment: Windows 98's DIBENG.DLL */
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
    assert(argc == 4);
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
    char tail[256]; snprintf(tail, sizeof(tail), "T 5 7 0 Dev 0 \"Woof\"\nD 40 60 20 9 20 9 %u\nPAGE 2\nEND\n", band_sum(bits));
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
    else record(e, 43, (uint32_t[]){0, 0, 4, 4}, 4);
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
        const char *expected = "E size 4352 cw 1 7 6 gb 36 m 4 9 1 -9 7 b f000000090000000 small 0 en 1 3 A 16 one 1 1 C"
                               " fd 12 000100000001 hd 4 deadbeef sz 4 no -1 cs 1 7 6\n";   /* c31: GetFontData, EngineGetCharWidthStr */
        if (!strstr(f->spool, expected)) printf("%s\n", f->spool);
        assert(strstr(f->spool, expected) && strstr(f->spool, "W 6 type -32768 asc 9 pix 13 first 32 last 255 flags 2\n"));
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
        printf("ORIGINAL GetFontData calls %u\n", font_data_calls);
        printf("ORIGINAL close %#x\n", w16prn_close(p));
        result = job_error || !f->committed ? 3 : 0;
    }
    if (h->dying) { w16_host_destroy(h, 1); free(h); x86run_done(); free(f->mock.space); }
    else host_free(f, h, task);
    for (unsigned k = 0; k < ORIGINAL_MODULES; k++) { free(originals[k].bytes); originals[k].bytes = NULL; }
    for (unsigned k = 0; k < W16_PD_VALUES; k++) if (data->values[k].used) printf("ORIGINAL printer data %s type %u bytes %u\n", data->values[k].name, data->values[k].type, data->values[k].bytes);
    free(ttf); ttf = NULL; free(data); free(p); free(f); return result;
}
