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
#include "../../../sdk/win16/host/prndrv.h"
#include "x86run.h"

#define SPOOL_MAX 65536u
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
static uintptr_t W32API fake_create_dc(uintptr_t dc) { (void)dc; fake_objects++; return 0x1000; }
static uintptr_t W32API fake_create_font(const struct ui_logfont *l) { fake_font = *l; fake_objects++; return 0x2000; }
static uintptr_t W32API fake_select(uintptr_t dc, uintptr_t o) { (void)dc; (void)o; return 0x3000; }
static int W32API fake_delete(uintptr_t o) { (void)o; fake_objects--; return 1; }
static int W32API fake_metrics(uintptr_t dc, struct ui_textmetric *t)
{
    (void)dc; memset(t, 0, sizeof(*t));
    t->height = fake_height(); t->ascent = t->height * 3 / 4; t->descent = t->height - t->ascent; t->average_width = 6; t->maximum_width = 7;
    t->weight = fake_font.weight ? fake_font.weight : 400; t->italic = fake_font.italic; t->first_char = 32; t->last_char = 255; t->pitch = 0x22;
    return 1;
}
static uint32_t W32API fake_outline(uintptr_t dc, unsigned c, unsigned format, struct w16_tt_glyphmetrics *gm, uint32_t size, void *buffer,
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
static uintptr_t resolve(void *p, const char *m, const char *n)
{
    (void)p;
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
static uint32_t open_module(void *p, const char *name, const uint8_t **bytes, uint32_t *size, char *path, uint32_t capacity)
{
    struct fixture *f = p;
    assert(capacity > 32);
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
static void build_job(struct emf *e, uint8_t bits[9][4])
{
    memset(e, 0, sizeof(*e));
    /* Page 1 at twice the driver's resolution (1200x1600 for 600x800): every coordinate halves. */
    page_begin(e, 1200, 1600);
    font(e, 1, -40, "Courier"); record(e, 37, (uint32_t[]){1}, 1);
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
    static const struct w16_host_ops ops = {.tid = tid, .wait = wait_word, .wake = wake_word, .pause = pause_cpu,
        .resolve = resolve, .probe = probe, .fault = fault};
    static struct w16_run_ops runs; runs = x86run_ops;
    assert(!w16_host_init(h, &ops, f, &w16_mock_memory_ops, &f->mock, &w16_ldt_mock_ops, &f->mock, &runs, &f->run, open_module, f));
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
static uint8_t *slurp(const char *path, uint32_t *size)
{
    FILE *file = fopen(path, "rb"); assert(file);
    uint8_t *bytes = malloc(1u << 20); assert(bytes);
    size_t n = fread(bytes, 1, 1u << 20, file); fclose(file);
    assert(n > 0 && n < (1u << 20)); *size = (uint32_t)n; return bytes;
}
static void band_tests(const uint8_t *driver, uint32_t driver_bytes, const uint8_t *band, uint32_t band_bytes);
static struct w16prn_face faces[W16PRN_FACES];
int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IONBF, 0);
    if (argc == 4 && !strcmp(argv[1], "--probe")) return probe_driver(argv[2], argv[3]);
    assert(argc == 4);
    FILE *file = fopen(argv[1], "rb"); assert(file);
    static uint8_t driver[65536]; size_t n = fread(driver, 1, sizeof(driver), file); fclose(file);
    assert(n > 64 && n < sizeof(driver));
    static const char *const names[W16PRN_FACES] = {"CIUKIOS.CFN", "NOTOSERF.CFN", "INCONSOL.CFN"};
    for (unsigned k = 0; k < W16PRN_FACES; k++) {
        char path[512]; snprintf(path, sizeof(path), "%s/%s", argv[3], names[k]);
        faces[k].bytes = slurp(path, &faces[k].size);
    }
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
        const char *expected = "E size 4352 cw 1 7 6 gb 36 m 4 9 1 -9 7 b f000000090000000 small 0 en 1 3 A 16 one 1 1 C\n";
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
