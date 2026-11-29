/* fx-pointprint c28: the Win16 printer-driver host (sdk/win16/host/prndrv.c) on the production Win16 host (run.c,
 * tasks.c) with the libx86emu guest CPU of the host tests (x86run.c), driving the authored TESTPRN.DRV
 * (tests/host/win16/apps/testprn.c, built by test_prndrv.py). Cases: GDIINFO and PDEVICE through Enable, QUERYESCSUPPORT,
 * a two-page enhanced-metafile job (text, pen, rectangle, an ellipse the driver asks GDI to simulate, a polyline, a
 * top-down 1-bpp DIB split in bands) whose spooled bytes and page brackets are checked exactly, refusals (Enable fails,
 * a display driver), a driver without a device font, cancellation, a damaged spool file, a spooler that is out of disk,
 * and a driver that faults (the host ends, the job is removed). Spool output is bounded (64 KiB).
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
static uintptr_t resolve(void *p, const char *m, const char *n) { (void)p; (void)m; (void)n; return 0; }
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
    if (strcmp(name, "C:\\WINDOWS\\SYSTEM\\TESTPRN.DRV") && (!probe_name || strcmp(name, probe_name))) return 2;
    assert(capacity > 32);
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
static void font(struct emf *e, uint32_t index, int32_t height, const char *face)
{
    p32(e, 82); p32(e, 332); p32(e, index); p32(e, (uint32_t)height); p32(e, 0); p32(e, 0); p32(e, 0); p32(e, 400);
    for (int k = 0; k < 8; k++) e->b[e->n++] = 0;
    for (int k = 0; k < 32; k++) p16(e, k < (int)strlen(face) ? (uint8_t)face[k] : 0);
    for (int k = 0; k < 332 - 104; k++) e->b[e->n++] = 0;
    e->records++;
}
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
int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IONBF, 0);
    if (argc == 4 && !strcmp(argv[1], "--probe")) return probe_driver(argv[2], argv[3]);
    assert(argc == 2);
    FILE *file = fopen(argv[1], "rb"); assert(file);
    static uint8_t driver[65536]; size_t n = fread(driver, 1, sizeof(driver), file); fclose(file);
    assert(n > 64 && n < sizeof(driver));
    struct fixture *f = calloc(1, sizeof(*f)); assert(f);
    f->tid = 0x2201; f->driver = driver; f->driver_bytes = (uint32_t)n;
    unsigned task; struct w16_host *h = host_new(f, &task);
    static struct emf job; uint8_t bits[9][4];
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
    uint32_t job_error = w16prn_print_emf(p, "Report", job.b, job.n);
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

    /* 3. A driver without a device font: the job is removed, nothing committed. */
    assert(!w16prn_close(p) && !driver_loaded(h));
    assert(!w16prn_open(p, h, task, DRV, "NoFont", "LPT2:"));
    f->committed = f->removed = 0;
    assert(w16prn_print_emf(p, "No font", job.b, job.n) == W16PRN_E_UNSUPPORTED);
    assert(!f->committed && f->removed == 1 && !f->job_open && !p->document);
    printf("PASS no device font: ABORTDOC, DeleteJob, nothing printed\n");

    /* 4. Cancellation during the first page. */
    f->removed = 0; f->cancel = 0; f->writes = 0; f->cancel_after_writes = 2; p->cancel = &f->cancel;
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
    return 0;
}
