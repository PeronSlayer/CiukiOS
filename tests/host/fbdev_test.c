/* T0: production framebuffer renderer/probe with heap-backed LFB.
 * Build: scripts/test/host_kernel_tests.sh (ASan/UBSan).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/fbdev.h>
#include <ciuki/registry.h>
#include <ciuki/task.h>

/* _DEFAULT_SOURCE exposes host wait macros; the kernel supplies its own. */
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG

static unsigned failures, cases;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
struct ciuki_boot_info g_boot;
struct task *g_current;
/* Cooperative scheduler boundary shared by isolated framebuffer fixtures. */
#ifndef FBDEV_FIXTURE_EXTERNAL_PREEMPT
void kpreempt_point(void) {}
#endif
static struct resource reservation;
static uint8_t *fake_lfb;
static unsigned map_calls, locks, ends, passes, data_records;
static bool fail_map, fail_activate, fail_alloc;
static char last_end[240];
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
volatile uint64_t g_ticks;
static unsigned drains, stamps, present_logs, last_stamp_drains;
static uint64_t fake_cycles, copy_cycles;
static char last_present[240];
static char inflight_log[160];
/* fx-revokebusy: read by fbdev_revokebusy_test.c, which includes this fixture. */
__attribute__((unused)) static char close_log[200], revoke_log[200];
__attribute__((unused)) static unsigned revoke_logs;
void framebuffer_write_drain(void) { drains++; }
uint64_t framebuffer_cycles(void)
{
    if (stamps & 1u) CHECK(drains == last_stamp_drains + 1); /* drain between timestamps */
    last_stamp_drains = drains;
    stamps++;
    uint64_t result = fake_cycles;
    fake_cycles += copy_cycles;
    return result;
}
#define ACCEL_LOG_CAP 512u
static char step_log[ACCEL_LOG_CAP][96];   /* savage2d_test: verbose register breadcrumbs */
static unsigned step_count;
static char accel_log[ACCEL_LOG_CAP][192];
static unsigned accel_count;
static void (*accel_log_cost)(const char *);
void klog_periodic(const char *fmt, ...) __attribute__((alias("klog")));
void klog(const char *fmt, ...)
{
    /* fx-gq3: fbdev_render3d_notice logs a preformatted "[accel] " line. */
    if (!strcmp(fmt, "%s")) {
        va_list ap; va_start(ap, fmt); const char *line = va_arg(ap, const char *); va_end(ap);
        if (line && !strncmp(line, "[accel] ", 8)) {
            snprintf(accel_log[accel_count++ % ACCEL_LOG_CAP], sizeof(accel_log[0]), "%s", line);
            if (accel_log_cost) accel_log_cost(accel_log[(accel_count-1) % ACCEL_LOG_CAP]);
        }
        return;
    }
    if (!strncmp(fmt, "[accel] ", 8)) {
        va_list ap; va_start(ap, fmt);
        vsnprintf(accel_log[accel_count++ % ACCEL_LOG_CAP], sizeof(accel_log[0]), fmt, ap);
        va_end(ap);
        if (accel_log_cost) accel_log_cost(accel_log[(accel_count-1) % ACCEL_LOG_CAP]);
    }
    if (!strncmp(fmt, "[accel] savage step ", 20)) {
        va_list ap; va_start(ap, fmt);
        vsnprintf(step_log[step_count++ % ACCEL_LOG_CAP], sizeof(step_log[0]), fmt, ap);
        va_end(ap); return;
    }
    if (!strncmp(fmt, "[display] mode_inflight_wait ", 29)) { /* fx-q3stab */
        va_list ap; va_start(ap, fmt); vsnprintf(inflight_log, sizeof(inflight_log), fmt, ap); va_end(ap); return;
    }
    if (!strncmp(fmt, "[display] mode_close_wait ", 26)) { /* fx-revokebusy */
        va_list ap; va_start(ap, fmt); vsnprintf(close_log, sizeof(close_log), fmt, ap); va_end(ap); return;
    }
    if (!strncmp(fmt, "[display] revoke_failed ", 24)) {
        va_list ap; va_start(ap, fmt); vsnprintf(revoke_log, sizeof(revoke_log), fmt, ap); va_end(ap);
        revoke_logs++; return;
    }
    if (strncmp(fmt, "[display] present full ", 23)) return;
    va_list ap; va_start(ap, fmt);
    vsnprintf(last_present, sizeof(last_present), fmt, ap);
    va_end(ap); present_logs++;
}

/* Scheduler and hardware ownership boundaries; all pixels run production
 * code. Transfer deliberately accepts exactly the states in registry.c. */
void kmutex_init(struct kmutex *m) { memset(m, 0, sizeof(*m)); }
/* fx-chromefin part 13 (review r5 finding 2): another task that holds the
 * presenter while this caller waits for it. Asked before each lock; when it
 * returns true it has run, complete, and is disarmed. NULL changes nothing. */
static bool (*presenter_holder)(void);
void kmutex_lock(struct kmutex *m)
{
    (void)m;
    if (presenter_holder && presenter_holder()) presenter_holder = NULL;
    CHECK(locks == 0); locks++;
}
void kmutex_unlock(struct kmutex *m) { (void)m; CHECK(locks == 1); locks--; }
static struct task marker_worker;
/* fx-vesaddx: fbdev_windowed_test.c drives a windowed adapter on this fixture. */
static bool windowed_fixture, fail_window_worker;
static struct task window_worker;
unsigned window_worker_starts;
static bool fail_marker_worker;
unsigned marker_worker_creates, marker_worker_starts;
void kwait_init(struct kwait *q) { memset(q, 0, sizeof(*q)); }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t deadline)
{ (void)q; (void)deadline; return cond(arg); }
void kwait_wake_all(struct kwait *q) { (void)q; }
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks + ms; }
#ifndef FBDEV_FIXTURE_SLEEP
static void (*sleep_hook)(void); /* fx-q3stab: a job in flight ends while a mode change waits */
void task_sleep_ms(uint32_t ms) { CHECK(ms==1); g_ticks+=ms; if (sleep_hook) sleep_hook(); }
#endif
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    if (windowed_fixture && !strcmp(name, "display-window")) { CHECK(fn && !arg && prio == P_NORMAL && !locks); return fail_window_worker ? NULL : &window_worker; }
    /* fx-r300 continuation 19: the shadow scanout's deferred-I/O task (fbdev_native_test.c). */
    if (!strcmp(name, "display-scanout")) { CHECK(fn && !arg && prio == P_NORMAL && !locks); return &window_worker; }
    CHECK(!strcmp(name, "display-marker") && fn && !arg && prio == P_NORMAL && !locks);
    marker_worker_creates++;
    marker_worker.prio = prio;
    return fail_marker_worker ? NULL : &marker_worker;
}
void task_start(struct task *t)
{
    if (t == &window_worker) { CHECK(!locks); window_worker_starts++; return; }
    CHECK(t == &marker_worker && !locks); marker_worker_starts++;
}
#ifndef DISPLAY_REGISTRY_FIXTURE_REAL
static unsigned leak_checks;
unsigned registry_check_leaks(const char *owner) { CHECK(owner != NULL); leak_checks++; return 0; }
unsigned registry_count(void) { return 1; }
const struct resource *registry_get(unsigned i) { return i == 0 ? &reservation : 0; }
int registry_claim_reserved(int h, gen_t gen, const char *owner)
{
    CHECK(h == 0);
    if (gen != reservation.generation ||
        (reservation.state != RS_FIRMWARE && reservation.state != RS_DISCOVERED))
        return -EINVAL;
    reservation.owner = owner;
    reservation.generation++;
    reservation.state = RS_CLAIMED;
    return 0;
}
int registry_activate(int h, gen_t gen)
{
    CHECK(h == 0 && gen == reservation.generation);
    if (fail_activate)
        return -EINVAL;
    CHECK(reservation.state == RS_CLAIMED);
    reservation.state = RS_ACTIVE;
    return 0;
}
int registry_quarantine(int h, gen_t gen)
{
    CHECK(h == 0 && gen == reservation.generation);
    reservation.state = RS_QUARANTINED;
    return 0;
}
bool registry_valid(int h, gen_t gen)
{
    return h == 0 && gen == reservation.generation && reservation.state != RS_QUARANTINED &&
           reservation.state != RS_RELEASED;
}
#endif
void *vmm_map_framebuffer(uint32_t phys, uint32_t size)
{
    CHECK(phys == g_boot.fb_phys && size == g_boot.fb_pitch * g_boot.fb_height);
    CHECK(reservation.state == RS_CLAIMED && !strcmp(reservation.owner, "fbdev"));
    map_calls++;
    return fail_map ? 0 : fake_lfb;
}
void *(kmalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; return fail_alloc ? 0 : malloc(n); }
void kfree(void *p) { free(p); }
uint32_t fnv1a32(const void *data, size_t size, uint32_t seed)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < size; i++)
        seed = (seed ^ p[i]) * 16777619u;
    return seed;
}
void rec_emit(const char *probe, const char *event, const char *fmt, ...)
{
    CHECK(!strcmp(probe, "framebuffer"));
    char extra[240] = "";
    va_list ap;
    va_start(ap, fmt);
    int n = fmt ? vsnprintf(extra, sizeof(extra), fmt, ap) : 0;
    va_end(ap);
    CHECK(n >= 0 && n < 155); /* leave room for the fixed protocol prefix */
    if (!strcmp(event, "END")) {
        ends++;
        passes += strstr(extra, "status=PASS") != 0;
        strcpy(last_end, extra);
    }
    if (!strcmp(event, "DATA"))
        data_records++;
}

#ifndef DISPLAY_MAPPING_FIXTURE_CUSTOM
void *vmm_reserve_mmio(uint32_t capacity) { (void)capacity; return 0; }
#endif
#ifndef DISPLAY_REVOKE_FIXTURE_CUSTOM
void vmm_revoke_mmio(void *p, uint32_t bytes) { (void)p; (void)bytes; }
#endif
#ifndef DISPLAY_MAPPING_FIXTURE_CUSTOM
void *vmm_replace_framebuffer(void *p, uint32_t capacity, uint32_t phys, uint32_t bytes)
{ (void)p; (void)capacity; (void)phys; (void)bytes; return 0; }
#endif
#ifndef DISPLAY_REGISTRY_FIXTURE_REAL
int registry_replace_mmio(int h, gen_t g, uint32_t s, uint32_t e, const char *o, gen_t *next)
{ (void)h; (void)g; (void)s; (void)e; (void)o; (void)next; return -EINVAL; }
/* Scoped native fronts use the real registry in fbdev_native_test.c. */
gen_t gen_alloc(void) { return 0; }
int registry_mmio_view_open(int h, gen_t g, uint32_t s, uint32_t e, struct registry_mmio_view *out)
{ (void)h; (void)g; (void)s; (void)e; (void)out; return -EINVAL; }
bool registry_mmio_view_valid(const struct registry_mmio_view *view) { (void)view; return false; }
int registry_mmio_view_close(const struct registry_mmio_view *view, registry_mmio_view_proof_fn fn, void *ctx)
{ (void)view; (void)fn; (void)ctx; return -EINVAL; }
int registry_quiesce(int h, gen_t g, registry_idle_proof_fn proof)
{
    if (!windowed_fixture) return -EINVAL;
    CHECK(h == 0 && g == reservation.generation && reservation.state == RS_ACTIVE);
    reservation.state = RS_QUIESCING;
    return proof(h, g) ? 0 : -EBUSY;
}
int registry_quiesce_cancel(int h, gen_t g)
{
    if (!windowed_fixture || h!=0 || g!=reservation.generation || reservation.state!=RS_QUIESCING) return -EINVAL;
    reservation.state=RS_ACTIVE;return 0;
}
int registry_release(int h, uint32_t g)
{
    if (!windowed_fixture) return -EINVAL;
    CHECK(h == 0 && g == reservation.generation && reservation.state == RS_QUIESCING);
    reservation.state = RS_RELEASED;
    return 0;
}
int registry_claim(enum res_type t, uint32_t s, uint32_t e, const char *o, bool share)
{
    if (!windowed_fixture) return -EINVAL;
    CHECK(t == RES_MMIO && s < e && !strcmp(o, "fbdev") && !share);
    reservation = (struct resource){ t, s, e, o, reservation.generation + 1, RS_CLAIMED, false };
    return 0;
}
#endif

/* Unity build: driver fixtures included after this file (radeon2d, mach64)
 * define their own static eligible(); swdib.c's helper is renamed here only.
 * swdib.c pulls no header that declares an eligible member. */
#define eligible swdib_eligible
#include "../../src/kernel/drivers/video/swdib.c"
#undef eligible
#include "../../src/kernel/drivers/video/batch.c"
#include "../../src/kernel/drivers/fbdev.c"
#ifndef DISPLAY_ATTEMPT_FIXTURE_CUSTOM
/* The registry's keyed attempt status (DM8) and user retry are covered with
 * production attempt.c in display_attempt_test.c; here nothing is retained. */
int display_attempt_prepare(struct vfs *vfs, const struct display_driver *d,
    const struct pci_func *p, bool recovered_2d, bool *retained)
{ (void)recovered_2d; (void)vfs; (void)d; (void)p; *retained = false; return 0; }
#endif
#ifndef DISPLAY_DRIVER_FIXTURE_REAL
#include "display_driver_legacy_fixture.h"
#endif
#include "../../src/kernel/drivers/fbdev_probe.c"

/* The included kernel uses Ciuki's ABI constants. These test-only headers
 * supply the host mmap/sysconf constants after that code is compiled. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <sys/mman.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
#pragma clang diagnostic pop

/* Obvious pixel reference: enumerate every source pixel, test destination
 * membership in 64-bit arithmetic, encode channels independently and write
 * each byte. No production clipping, packing or pointer helpers are reused. */
static void reference_pixel(const struct fb_device *d, uint8_t *p, uint32_t rgb)
{
    unsigned sizes[] = { d->red_size, d->green_size, d->blue_size };
    unsigned positions[] = { d->red_pos, d->green_pos, d->blue_pos };
    unsigned components[] = { (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255 };
    uint32_t encoded = 0;
    for (unsigned i = 0; i < 3; i++)
        encoded += (components[i] / (1u << (8 - sizes[i]))) * (1u << positions[i]);
    for (unsigned i = 0; i < d->bpp / 8; i++) {
        p[i] = encoded % 256;
        encoded /= 256;
    }
}

static void fb_reference_present(const struct fb_device *d, uint8_t *out,
                                 const struct fb_surface *s, const struct fb_rect *r)
{
    for (int32_t y = 0; y < r->height; y++) {
        for (int32_t x = 0; x < r->width; x++) {
            int64_t dx = (int64_t)r->x + x, dy = (int64_t)r->y + y;
            if (dx < 0 || dy < 0 || dx >= d->width || dy >= d->height)
                continue;
            const uint8_t *p = (const uint8_t *)s->pixels + (size_t)y * s->pitch + (size_t)x * 4;
            uint32_t rgb = (uint32_t)p[0] + (uint32_t)p[1] * 256 + (uint32_t)p[2] * 65536;
            reference_pixel(d, out + (size_t)dy * d->pitch + (size_t)dx * (d->bpp / 8), rgb);
        }
    }
}

static void reference_fill(const struct fb_device *d, uint8_t *out, const struct fb_rect *r, uint32_t colour)
{
    for (unsigned y = 0; y < d->height; y++)
        for (unsigned x = 0; x < d->width; x++)
            if ((int64_t)x >= r->x && (int64_t)y >= r->y &&
                (int64_t)x < (int64_t)r->x + r->width && (int64_t)y < (int64_t)r->y + r->height)
                reference_pixel(d, out + y * d->pitch + x * (d->bpp / 8), colour);
}

static uint32_t rng = 0xF105;
static uint32_t random_u32(void) { rng = rng * 1664525u + 1013904223u; return rng; }

static void render_tests(unsigned bpp, unsigned padding, unsigned format, unsigned source_padding)
{
    enum { W = 17, H = 13, SRC_W = 25, SRC_H = 21, G = 33 };
    unsigned source_pitch = SRC_W * 4 + source_padding;
    unsigned pitch = W * (bpp / 8) + padding, size = pitch * H;
    uint8_t *raw = malloc(size + 2 * G), *expected = malloc(size + 2 * G);
    uint8_t *source = malloc(source_pitch * SRC_H + 2 * G), *saved = malloc(source_pitch * SRC_H + 2 * G);
    CHECK(raw && expected && source && saved);
    if (!raw || !expected || !source || !saved)
        exit(2);
    memset(raw, 0xA5, size + 2 * G);
    memset(expected, 0xA5, size + 2 * G);
    memset(source, 0x5A, source_pitch * SRC_H + 2 * G);
    for (unsigned y = 0; y < SRC_H; y++)
        for (unsigned x = 0; x < SRC_W; x++) {
            uint32_t rgb = random_u32();
            memcpy(source + G + y * source_pitch + x * 4, &rgb, 4);
        }
    memcpy(saved, source, source_pitch * SRC_H + 2 * G);
    struct fb_surface s = { source + G, SRC_W, SRC_H, source_pitch, source_pitch * SRC_H };
    struct fb_device d = {
        .width = W, .height = H, .pitch = pitch, .size = size, .mapped = raw + G,
        .bpp = bpp, .present = true, .red_size = 8, .red_pos = 16,
        .green_size = 8, .green_pos = 8, .blue_size = 8, .blue_pos = 0,
        .rsvd_size = bpp == 32 ? 8 : 0, .rsvd_pos = 24,
    };
    if (format == 1) { d.red_pos = 0; d.blue_pos = 16; }
    if (format == 2) {
        d.red_size = 5; d.red_pos = 11; d.green_size = 6; d.green_pos = 5;
        d.blue_size = 5; d.rsvd_size = 0;
    }
    for (unsigned i = 0; i < ARRAY_SIZE(rectangles) + 300; i++) {
        struct fb_rect r;
        if (i < ARRAY_SIZE(rectangles))
            r = rectangles[i];
        else
            r = (struct fb_rect){ (int32_t)(random_u32() % 61) - 30,
                                 (int32_t)(random_u32() % 51) - 25,
                                 (int32_t)(random_u32() % 26), (int32_t)(random_u32() % 22) };
        CHECK(fbdev_present_to(&d, &s, &r) == 0);
        fb_reference_present(&d, expected + G, &s, &r);
        CHECK(!memcmp(raw, expected, size + 2 * G));
        uint32_t colour = random_u32();
        CHECK(fbdev_fill_to(&d, &r, colour) == 0);
        reference_fill(&d, expected + G, &r, colour);
        CHECK(!memcmp(raw, expected, size + 2 * G));
        cases += 2;
    }
    const struct fb_rect rejected[] = {
        { INT32_MAX, 0, 1, 1 }, { 0, INT32_MAX, 1, 1 }, { INT32_MAX - 1, 0, 2, 1 },
        { 0, INT32_MAX - 1, 1, 2 }, { 0, 0, -1, 1 }, { 0, 0, 1, INT32_MIN },
        { 0, 0, SRC_W + 1, 1 }, { 0, 0, 1, SRC_H + 1 },
    };
    for (unsigned i = 0; i < ARRAY_SIZE(rejected); i++) {
        CHECK(fbdev_present_to(&d, &s, &rejected[i]) == -EINVAL);
        if (i < 6)
            CHECK(fbdev_fill_to(&d, &rejected[i], 0) == -EINVAL);
        CHECK(!memcmp(raw, expected, size + 2 * G));
    }
    struct fb_rect one = { 0, 0, 1, 1 };
    CHECK(!fbdev_rect_valid(0));
    CHECK(fbdev_present_to(&d, &s, 0) == -EINVAL);
    CHECK(fbdev_fill_to(&d, 0, 0) == -EINVAL);
    CHECK(fbdev_present_to(&d, 0, &one) == -EINVAL);
    for (unsigned i = 0; i < 6; i++) {
        struct fb_surface bad = s;
        switch (i) {
        case 0: bad.pitch = SRC_W * 4 - 1; break;
        case 1: bad.pitch = UINT32_MAX; break;
        case 2: bad.size--; break;
        case 3: bad.pixels = 0; break;
        case 4: bad.width = UINT32_MAX; break;
        case 5: bad.pixels = (void *)(uintptr_t)(UINTPTR_MAX - 1); break;
        }
        CHECK(fbdev_present_to(&d, &bad, &one) == -EINVAL);
        CHECK(!memcmp(raw, expected, size + 2 * G));
    }
    for (unsigned i = 0; i < 9; i++) {
        struct fb_device bad = d;
        switch (i) {
        case 0: bad.pitch = W * (bpp / 8) - 1; break;
        case 1: bad.pitch = UINT32_MAX; break;
        case 2: bad.size--; break;
        case 3: bad.mapped = 0; break;
        case 4: bad.bpp = 15; break;
        case 5: bad.red_size = 9; break;
        case 6: bad.red_pos = 31; break;
        case 7: bad.green_pos = bad.red_pos; break;
        case 8: bad.mapped = (void *)(uintptr_t)(UINTPTR_MAX - 1); break;
        }
        CHECK(fbdev_present_to(&bad, &s, &one) == -EINVAL);
        CHECK(fbdev_fill_to(&bad, &one, 0) == -EINVAL);
        CHECK(!memcmp(raw, expected, size + 2 * G));
    }
    const struct fb_rect far[] = {
        { INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX },
        { INT32_MAX, INT32_MAX, 0, 0 }, { INT32_MIN, 0, 1, 1 },
    };
    for (unsigned i = 0; i < ARRAY_SIZE(far); i++) {
        CHECK(fbdev_fill_to(&d, &far[i], 0) == 0);
        CHECK(!memcmp(raw, expected, size + 2 * G));
    }
    d.present = false;
    CHECK(fbdev_present_to(&d, 0, 0) == -ENODEV);
    CHECK(fbdev_fill_to(&d, 0, 0) == -ENODEV);
    CHECK(fbdev_present_to(0, &s, &one) == -ENODEV);
    CHECK(!memcmp(source, saved, source_pitch * SRC_H + 2 * G));
    for (unsigned i = 0; i < G; i++)
        CHECK(raw[i] == 0xA5 && raw[G + size + i] == 0xA5);
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = W * (bpp / 8); x < pitch; x++)
            CHECK(raw[G + y * pitch + x] == 0xA5);
    free(saved); free(source); free(expected); free(raw);
}

/* Wide rows exercise multiple conversion buffers and their odd tails. An
 * odd-address destination also exercises the production generic path; compare both
 * renderers with the independent byte oracle, including untouched padding. */
static void fast_row_tests(unsigned format, unsigned padding, unsigned source_padding,
                           unsigned source_offset, unsigned destination_offset, bool zero_x)
{
    enum { W = 173, H = 9, SWIDE = 181, SHIGH = 13, G = 32 };
    unsigned bpp = format == 1 ? 16 : format == 2 ? 24 : 32;
    unsigned pitch = W * (bpp / 8) + padding, size = pitch * H;
    unsigned source_pitch = SWIDE * 4 + source_padding, source_size = source_pitch * SHIGH;
    uint8_t *raw = malloc(size + 2 * G + destination_offset);
    uint8_t *generic = malloc(size + 2 * G + 1), *expected = malloc(size);
    uint8_t *source = malloc(source_size + 2 * G + source_offset), *saved = malloc(source_size);
    CHECK(raw && generic && expected && source && saved);
    if (!raw || !generic || !expected || !source || !saved) exit(2);
    uint8_t *pixels = source + G + source_offset;
    memset(source, 0x5a, source_size + 2 * G + source_offset);
    for (unsigned y = 0; y < SHIGH; y++) for (unsigned x = 0; x < SWIDE; x++) {
        uint32_t rgb = random_u32();
        rgb = zero_x ? rgb & 0xffffffu : rgb | 0xff000000u;
        memcpy(pixels + y * source_pitch + x * 4, &rgb, 4);
    }
    memcpy(saved, pixels, source_size);
    struct fb_surface s = { pixels, SWIDE, SHIGH, source_pitch, source_size };
    struct fb_device d = {
        .width = W, .height = H, .pitch = pitch, .size = size, .mapped = raw + G + destination_offset,
        .bpp = bpp, .present = true, .red_size = 8, .red_pos = 16,
        .green_size = 8, .green_pos = 8, .blue_size = 8,
        .rsvd_size = bpp == 32 ? 8 : 0, .rsvd_pos = 24,
    };
    if (format == 1) {
        d.red_size = 5; d.red_pos = 11; d.green_size = 6; d.green_pos = 5; d.blue_size = 5;
    } else if (format == 3) { d.red_pos = 0; d.blue_pos = 16; }
    struct fb_device slow = d; slow.mapped = generic + G + 1;
    const struct fb_rect edges[] = {
        {0,0,W,H}, {-3,-1,SWIDE,SHIGH}, {1,1,1,1}, {3,2,63,3}, {3,2,64,3},
        {3,2,65,3}, {3,2,127,3}, {3,2,128,3}, {3,2,129,3}, {W-3,H-2,11,5},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(edges) + 80; i++) {
        struct fb_rect r = i < ARRAY_SIZE(edges) ? edges[i] : (struct fb_rect){
            (int32_t)(random_u32() % 81) - 40, (int32_t)(random_u32() % 19) - 8,
            (int32_t)(random_u32() % (SWIDE + 1)), (int32_t)(random_u32() % (SHIGH + 1)) };
        memset(raw, 0xa5, size + 2 * G + destination_offset);
        memset(generic, 0xa5, size + 2 * G + 1); memset(expected, 0xa5, size);
        CHECK(!fbdev_present_to(&d, &s, &r) && !fbdev_present_to(&slow, &s, &r));
        fb_reference_present(&d, expected, &s, &r);
        CHECK(!memcmp(d.mapped, expected, size) && !memcmp(d.mapped, slow.mapped, size));
        uint32_t colour = random_u32();
        CHECK(!fbdev_fill_to(&d, &r, colour) && !fbdev_fill_to(&slow, &r, colour));
        reference_fill(&d, expected, &r, colour);
        CHECK(!memcmp(d.mapped, expected, size) && !memcmp(d.mapped, slow.mapped, size));
        for (unsigned g = 0; g < G; g++)
            CHECK(raw[g] == 0xa5 && raw[G + destination_offset + size + g] == 0xa5 &&
                  generic[g] == 0xa5 && generic[G + 1 + size + g] == 0xa5);
        cases += 2;
    }
    CHECK(!memcmp(pixels, saved, source_size));
    free(saved); free(source); free(expected); free(generic); free(raw);
}

static unsigned copy_caps, copy_calls, copy_syncs;
static int copy_result, copy_sync_result;
static unsigned copy_capabilities(void *ctx) { (void)ctx; return copy_caps; }
static int copy_sync(void *ctx) { (void)ctx; copy_syncs++; return copy_sync_result; }
static int copy_hardware(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{
    (void)ctx; CHECK(r->x == 1 && r->y == 1 && r->width == 8 && r->height == 6 && x == 2 && y == 2);
    copy_calls++; return copy_result;
}

static bool copy_cpu_ready(void *ctx) { (void)ctx; return true; }

static void copy_fallback_tests(void)
{
    long page = sysconf(_SC_PAGESIZE); CHECK(page > 0);
    uint8_t *unreadable = mmap(0, (size_t)page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(unreadable != MAP_FAILED);
    if (unreadable == MAP_FAILED) exit(2);
    struct fb_device d = {
        .width = 17, .height = 13, .pitch = 17 * 4, .size = 13 * 17 * 4, .mapped = unreadable,
        .bpp = 32, .present = true, .red_size = 8, .red_pos = 16,
        .green_size = 8, .green_pos = 8, .blue_size = 8, .rsvd_size = 8, .rsvd_pos = 24,
    };
    struct fb_rect r = {1,1,8,6};
    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++)
        CHECK(fbdev_copy_to(&d, &r, r.x + dx, r.y + dy) == 0);
    CHECK(fbdev_copy_to(&d, 0, 0, 0) == -EINVAL);
    CHECK(fbdev_copy_to(&d, &r, -1, 0) == -EINVAL);
    CHECK(fbdev_copy_to(&d, &r, 16, 0) == -EINVAL);
    struct fb_rect empty = {0,0,0,13}; CHECK(!fbdev_copy_to(&d, &empty, 0, 0));
    d.present = false; CHECK(fbdev_copy_to(&d, &r, 0, 0) == -ENODEV);
    d.present = true; device = d; device.handle = 0; device.generation = 7; initialized = true;
    reservation = (struct resource){.state = RS_ACTIVE, .generation = 7};
    struct ciuki_accel_request q = {
        .size = sizeof(q), .operation = CIUKI_ACCEL_COPY, .generation = 7,
        .rect = {1,1,2,2,8,6},
    };
    CHECK(fbdev_accel_request(&q) == 0 && !locks);
    struct accel_ops ops = {.sync = copy_sync, .copy_rect = copy_hardware, .capabilities = copy_capabilities, .cpu_ready = copy_cpu_ready};
    acceleration = &ops;
    for (copy_caps = 0; copy_caps <= 3; copy_caps++) {
        copy_calls = copy_syncs = 0;
        CHECK(fbdev_accel_request(&q) == 0);
        CHECK(copy_calls == ((copy_caps & 1u) ? 1u : 0u) && copy_syncs == ((copy_caps & 1u) ? 0u : 1u));
        CHECK(!locks && !drawing);
    }
    copy_caps = 1; copy_result = -EIO;
    CHECK(fbdev_accel_request(&q) == -EAGAIN && !drawing);
    copy_caps = 0; copy_sync_result = -EIO;
    CHECK(fbdev_accel_request(&q) == -EIO && !drawing);
    copy_sync_result = copy_result = 0;
    console_rows = 13; drawing = CONSOLE_BUSY;
    CHECK(fbdev_accel_request(&q) == -EBUSY && drawing == CONSOLE_BUSY && !locks);
    drawing = console_rows = 0; acceleration = 0; initialized = false;
    memset(&device, 0, sizeof(device)); memset(&reservation, 0, sizeof(reservation));
    CHECK(!munmap(unreadable, (size_t)page));
}

/* fx-t34-reboot: the terminal display stop of a restart and the attempt
 * settle of call 73 (fbdev_power_stop, fbdev_attempts_shutdown/busy). */
static unsigned power_stops, power_cancels;
static int power_stop_result;
static bool power_cancel_ends;
static int power_stop_op(void *ctx)
{
    (void)ctx; CHECK(locks == 1 && changing && mode_stop_task==g_current);
    CHECK(fbdev_stop_task()==(g_current!=NULL));
    power_stops++; return power_stop_result;
}
static void power_cancel(void) { power_cancels++; if (power_cancel_ends) render3d_preparing = false; }
static void power_stop_tests(void)
{
    struct task stop_task={0},foreign_task={0};struct task *saved_task=g_current;
    g_current=&stop_task;
    CHECK(!fbdev_stop_task());
    mode_stop_task=g_current;mode_stop=false;
    CHECK(fbdev_stop_task() && !fbdev_change_stopping());
    g_current=&foreign_task;CHECK(!fbdev_stop_task() && !fbdev_change_stopping());
    g_current=&stop_task;mode_stop_task=NULL;
    initialized = false;
    CHECK(fbdev_power_stop(2000) == 0 && !fbdev_attempts_busy());
    fbdev_attempts_shutdown(true); CHECK(!render3d_shutdown);
    struct fb_device d = {.present = true, .width = 16, .height = 12, .pitch = 64, .bpp = 32};
    device = d; device.handle = 0; device.generation = 7; initialized = true;
    reservation = (struct resource){.state = RS_ACTIVE, .generation = 7};
    struct accel_ops ops = {.stop = power_stop_op, .cpu_ready = copy_cpu_ready};
    /* The bound accelerator is stopped under the presenter; nothing re-arms it. */
    acceleration = &ops; changing = power_stopped = false;
    CHECK(!fbdev_power_stop(2000) && power_stops == 1 && !acceleration && changing && render3d_shutdown && !locks);
    CHECK(!fbdev_stop_task() && !fbdev_change_stopping() && !mode_stop_task);
    /* A 3D preparation pin is cancelled first and its end awaited. */
    changing = power_stopped = render3d_shutdown = false; acceleration = &ops; render3d_preparing = true;
    render3d_cancel_prepare = power_cancel; power_cancel_ends = true;
    CHECK(!fbdev_power_stop(2000) && power_cancels == 1 && power_stops == 2 && !acceleration);
    /* A pin that never ends is bounded: the stop is refused, not waited for. */
    changing = power_stopped = false; acceleration = &ops; render3d_preparing = true; render3d_cancel_prepare = 0; g_ticks = 0;
    CHECK(fbdev_power_stop(50) == -EBUSY && g_ticks == 50 && power_stops == 2 && acceleration == &ops && !locks);
    /* A failed stop is returned and the accelerator kept (the caller records it). */
    render3d_preparing = false; changing = power_stopped = false; power_stop_result = -EIO;
    CHECK(fbdev_power_stop(10) == -EIO && acceleration == &ops && power_stops == 3);
    CHECK(!fbdev_stop_task() && !fbdev_change_stopping() && !mode_stop_task);
    power_stop_result = 0;
    /* The settle: no new pin, the pin in progress cancelled; a refusal reopens. */
    changing = power_stopped = render3d_shutdown = false; render3d_preparing = true; render3d_cancel_prepare = power_cancel;
    power_cancel_ends = false; power_cancels = 0;
    fbdev_attempts_shutdown(true);
    CHECK(power_cancels == 1 && fbdev_render3d_interrupted() && fbdev_attempts_busy() && !locks);
    fbdev_render3d_prepared(); CHECK(!fbdev_attempts_busy());
    CHECK(fbdev_render3d_prepare(7) == -EBUSY);
    fbdev_attempts_shutdown(false); CHECK(!fbdev_render3d_interrupted() && power_cancels == 1);
    CHECK(!fbdev_render3d_prepare(7) && fbdev_attempts_busy()); fbdev_render3d_prepared();
    accel_queued = true; CHECK(fbdev_attempts_busy()); accel_queued = false;
    CHECK(!fbdev_attempts_busy() && !locks);
    /* fx-q3lease3: a mode whose 2D activation was refused (retained attempt)
     * is reported as such, so a 3D owner stops its mode wait at once; a
     * queued/initializing activation, an accelerator or another generation
     * is not refused. */
    acceleration = 0; accel_blocked = true; accel_initializing = false;
    CHECK(fbdev_render3d_prepare(7) == -EBUSY && fbdev_render3d_mode_refused(7) && !fbdev_render3d_mode_refused(8));
    accel_queued = true; CHECK(!fbdev_render3d_mode_refused(7)); accel_queued = false;
    accel_initializing = true; CHECK(!fbdev_render3d_mode_refused(7)); accel_initializing = false;
    acceleration = &ops; CHECK(!fbdev_render3d_mode_refused(7)); acceleration = 0;
    accel_blocked = false; CHECK(!fbdev_render3d_mode_refused(7) && !locks);
    acceleration = 0; initialized = changing = power_stopped = render3d_shutdown = false;
    memset(&device, 0, sizeof(device)); memset(&reservation, 0, sizeof(reservation));
    g_current=saved_task;
}

static unsigned recovery_stops, recovery_calls;
static int recovery_stop_result;
static unsigned recovery_caps(void *ctx) { (void)ctx; return 0; }
static bool recovery_allowed(const char *trigger, const char **why)
{ CHECK(!strcmp(trigger,"chromefin_test")); *why=NULL; return true; }
static int recovery_stop_op(void *ctx)
{
    (void)ctx;
    CHECK(locks==1 && changing && !mode_stop && fbdev_stop_task());
    CHECK(fbdev_render3d_enter(device.generation)==-EBUSY && locks==1);
    recovery_stops++; return recovery_stop_result;
}
static int recovery_reinitialize(const char **why)
{
    CHECK(locks==1 && !changing && !mode_stop_task && !fbdev_stop_task());
    recovery_calls++; *why="fixture_reinitialize_refused"; return -EIO;
}
static void quarantine_recovery_tests(void)
{
    struct task stop_task={0}; struct task *saved_task=g_current;
    const struct display_driver *saved_adapter=adapter;
    struct vfs *saved_vfs=accel_vfs;
    struct display_driver driver={.id="recovery-fixture",.recoverable=recovery_allowed,.recover=recovery_reinitialize};
    struct accel_ops ops={.stop=recovery_stop_op,.capabilities=recovery_caps};
    device=(struct fb_device){.present=true,.handle=0,.generation=7};
    reservation=(struct resource){.state=RS_ACTIVE,.generation=7};
    /* No storage operation runs: recovery refuses before scheduling activation. */
    initialized=true; changing=false; adapter=&driver; accel_vfs=(struct vfs *)&reservation; g_current=&stop_task;
    for (unsigned fail=0;fail<2;fail++) {
        acceleration=&ops; recovery_stop_result=fail ? -EBUSY : 0;
        unsigned previous=recovery_calls;
        CHECK(fbdev_accel_recover("chromefin_test")== (fail ? -EBUSY : -EIO));
        CHECK(recovery_stops==fail+1 && recovery_calls==previous+!fail);
        CHECK(acceleration==(fail ? &ops : NULL));
        CHECK(!changing && !locks && !mode_stop_task && !fbdev_stop_task() && !fbdev_change_stopping());
    }
    acceleration=NULL; adapter=saved_adapter; accel_vfs=saved_vfs; g_current=saved_task; initialized=false;
    memset(&device,0,sizeof(device)); memset(&reservation,0,sizeof(reservation));
    puts("quarantine recovery: stop-task authority without re-locking the presenter; cleared after stop success/refusal PASS");
}

static void boot_fixture(bool vbe3)
{
    memset(&g_boot, 0, sizeof(g_boot));
    memset(&device, 0, sizeof(device));
    initialized = false; accel_blocked = false;
    fail_map = fail_activate = fail_alloc = false;
    map_calls = ends = passes = data_records = 0;
    g_cpu_tsc = false; g_tsc_per_ms = 0;
    g_ticks = fake_cycles = copy_cycles = 0;
    drains = stamps = present_logs = 0;
    full_count = full_bytes = full_total_us = full_last_us = full_max_us = full_log_tick = 0;
    g_boot.flags = CBI_F_VBE_CTRL_VALID;
    g_boot.vbe_ctrl[5] = vbe3 ? 3 : 2;
    g_boot.fb_phys = 0xE0000000;
    g_boot.fb_width = 17; g_boot.fb_height = 13; g_boot.fb_bpp = 32;
    g_boot.fb_pitch = 17 * 4 + 7; g_boot.vbe_mode = 0x118;
    g_boot.fb_red_size = g_boot.fb_green_size = g_boot.fb_blue_size = g_boot.fb_rsvd_size = 8;
    g_boot.fb_red_pos = 16; g_boot.fb_green_pos = 8;
    unsigned p = vbe3 ? 50 : 16, f = vbe3 ? 54 : 31;
    uint8_t *m = g_boot.vbe_mode_info;
    m[0] = 0x91; m[27] = 6;
    m[18] = g_boot.fb_width; m[19] = g_boot.fb_width >> 8;
    m[20] = g_boot.fb_height; m[21] = g_boot.fb_height >> 8;
    m[25] = g_boot.fb_bpp;
    for (unsigned i = 0; i < 4; i++)
        m[40 + i] = (uint8_t)(g_boot.fb_phys >> (i * 8));
    m[p] = g_boot.fb_pitch; m[p + 1] = g_boot.fb_pitch >> 8;
    m[f] = m[f + 2] = m[f + 4] = m[f + 6] = 8;
    m[f + 1] = 16; m[f + 3] = 8; m[f + 7] = 24;
    /* Ordinary fields deliberately differ for VBE 3.0. */
    if (vbe3) { m[16] = 1; m[31] = 0; }
    reservation = (struct resource){ RES_MMIO, g_boot.fb_phys,
        g_boot.fb_phys + g_boot.fb_pitch * g_boot.fb_height,
        "boot-framebuffer", 7, RS_FIRMWARE, false };
    memset(fake_lfb, 0xA5, 13 * (17 * 4 + 7));
}

static void boot_tests(void)
{
    fake_lfb = malloc(13 * (17 * 4 + 7));
    CHECK(fake_lfb != 0);
    boot_fixture(true);
    reservation.state = RS_CLAIMED; /* current registry_init contract gap */
    CHECK(fbdev_init() == -EINVAL && !map_calls && !fbdev_get()->present);
    CHECK(reservation.state == RS_CLAIMED && reservation.generation == 7);
    boot_fixture(true);
    reservation.owner = "other-device";
    CHECK(fbdev_init() == -ENODEV && !map_calls);
    boot_fixture(true);
    fail_map = true;
    CHECK(fbdev_init() == -ENOMEM && reservation.state == RS_QUARANTINED);
    boot_fixture(true);
    fail_activate = true;
    CHECK(fbdev_init() == -EINVAL && reservation.state == RS_QUARANTINED);
    boot_fixture(true);
    g_boot.fb_red_pos = 8;
    CHECK(fbdev_init() == -EINVAL && !map_calls && reservation.generation == 7);
    boot_fixture(true);
    g_boot.fb_phys = UINT32_MAX - 10;
    CHECK(fbdev_init() == -EINVAL && !map_calls);
    for (unsigned v = 0; v < 2; v++) {
        boot_fixture(v != 0);
        CHECK(fbdev_init() == 0 && fbdev_get()->present && map_calls == 1);
        CHECK(reservation.state == RS_ACTIVE && reservation.generation == 8);
        CHECK(!strcmp(reservation.owner, "fbdev"));
        struct fb_rect one = { 0, 0, 1, 1 };
        uint32_t rgb = 0xAA123456;
        struct fb_surface s = { &rgb, 1, 1, 4, 4 };
        CHECK(fbdev_present(&s, &one) == 0 && !locks);
        CHECK(fake_lfb[0] == 0x56 && fake_lfb[1] == 0x34 && fake_lfb[2] == 0x12 && fake_lfb[3] == 0);
        g_boot.vbe_mode = 0x117;
        CHECK(fbdev_init() == 0 && fbdev_get()->mode_id == 0x118 && map_calls == 1);
        uint8_t saved[4]; memcpy(saved, fake_lfb, 4);
        reservation.generation++;
        CHECK(fbdev_fill(&one, 0) == -ENODEV && !memcmp(saved, fake_lfb, 4));
        CHECK(fbdev_present(&s, &one) == -ENODEV && !locks);
        reservation.generation--;
        reservation.state = RS_QUIESCING;
        CHECK(fbdev_fill(&one, 0) == -ENODEV && !memcmp(saved, fake_lfb, 4));
    }
    for (unsigned flag = 0; flag < 2; flag++) {
        boot_fixture(true);
        if (flag) g_boot.flags |= CBI_F_TEXT_MODE;
        else g_boot.fb_phys = 0;
        CHECK(fbdev_init() == 0 && !fbdev_get()->present && !map_calls);
        CHECK(fbdev_present(0, 0) == -ENODEV && fbdev_fill(0, 0) == -ENODEV);
    }
    /* Live VBE 3.0 24-bit conversion and reserved-position validation. */
    boot_fixture(true);
    g_boot.fb_bpp = 24; g_boot.fb_pitch = 17 * 3 + 7; g_boot.fb_rsvd_size = 0;
    g_boot.vbe_mode_info[25] = 24; g_boot.vbe_mode_info[50] = g_boot.fb_pitch;
    g_boot.vbe_mode_info[60] = 0;
    reservation.end = reservation.start + g_boot.fb_pitch * g_boot.fb_height;
    CHECK(fbdev_init() == 0 && fbdev_get()->bpp == 24);
    struct fb_rect one = { 0, 0, 1, 1 };
    uint32_t rgb = 0xEE123456;
    struct fb_surface s = { &rgb, 1, 1, 4, 4 };
    CHECK(fbdev_present(&s, &one) == 0);
    CHECK(fake_lfb[0] == 0x56 && fake_lfb[1] == 0x34 && fake_lfb[2] == 0x12 && fake_lfb[3] == 0xA5);
    boot_fixture(true);
    g_boot.vbe_mode_info[61] = 16; /* reserved mask overlaps red */
    CHECK(fbdev_init() == -EINVAL && !map_calls && reservation.generation == 7);
    boot_fixture(true);
    g_boot.vbe_mode_info[18]++;
    CHECK(fbdev_init() == -EINVAL && !map_calls);
    boot_fixture(true);
    CHECK(probe_framebuffer() == 0 && ends == 1 && passes == 1 && data_records == 7);
    /* Evidence refresh must leave the photographed one-pixel frame. */
    for (unsigned x = 0; x < 17; x++)
        CHECK(fake_lfb[x * 4] == 255 && fake_lfb[12 * (17 * 4 + 7) + x * 4] == 255);
    for (unsigned y = 0; y < 13; y++)
        for (unsigned x = 17 * 4; x < 17 * 4 + 7; x++)
            CHECK(fake_lfb[y * (17 * 4 + 7) + x] == 0xA5);
    boot_fixture(true);
    g_boot.flags |= CBI_F_TEXT_MODE;
    CHECK(probe_framebuffer() == 0 && ends == 1 && passes == 1 && !map_calls);
    boot_fixture(true);
    reservation.state = RS_CLAIMED;
    CHECK(probe_framebuffer() != 0 && ends == 1 && !passes && !map_calls);
    boot_fixture(true);
    fail_alloc = true;
    CHECK(probe_framebuffer() == 0 && ends == 1 && passes == 1 && map_calls == 1);
    free(fake_lfb);
}

static void timing_tests(void)
{
    enum { SIZE = 13 * (17 * 4 + 7) };
    fake_lfb = malloc(SIZE); CHECK(fake_lfb != 0);
    boot_fixture(true); CHECK(fbdev_init() == 0);
    uint32_t pixels[17 * 13] = {0x112233};
    struct fb_surface s = { pixels, 17, 13, 17 * 4, sizeof(pixels) };
    struct fb_rect all = {0, 0, 17, 13}, part = {0, 0, 1, 1};
    g_boot.flags |= CBI_F_VERBOSE;
    CHECK(fbdev_present(&s, &all) == 0 && !stamps && !full_count);
    g_cpu_tsc = true;
    CHECK(fbdev_present(&s, &all) == 0 && !stamps && !full_count); /* no calibration */
    g_tsc_per_ms = 900123; copy_cycles = 1800246;
    CHECK(fbdev_present(&s, &all) == 0 && stamps == 2 && full_count == 1);
    CHECK(full_total_us == 2000 && full_max_us == 2000 && present_logs == 1);
    CHECK(strstr(last_present, "count=1 total_us=2000 last_us=2000 max_us=2000 tsc_khz=900123"));
    CHECK(full_bytes == 17 * 13 * 4 && strstr(last_present, "lfb_mb_s=0"));
    copy_cycles = 450062;
    CHECK(fbdev_present(&s, &all) == 0 && full_last_us == 500 && present_logs == 1);
    g_ticks = 1000;
    CHECK(fbdev_present(&s, &all) == 0 && full_count == 3 && full_total_us == 3000 && present_logs == 2);
    CHECK(fbdev_present(&s, &part) == 0 && full_count == 3 && stamps == 6);
    CHECK(fbdev_fill(&all, 0) == 0 && full_count == 3 && stamps == 6);
    struct fb_device fixture = device;
    CHECK(fbdev_present_to(&fixture, &s, &all) == 0 && full_count == 3);
    CHECK(full_bytes == 3 * 17 * 13 * 4); /* no partial/fill/fixture traffic */
    console_rows = 13; drawing = CONSOLE_BUSY;
    CHECK(fbdev_present(&s, &all) == -EBUSY && full_count == 3 && stamps == 6);
    drawing = 0;
    reservation.state = RS_QUIESCING;
    CHECK(fbdev_present(&s, &all) == -ENODEV && full_count == 3);
    reservation.state = RS_ACTIVE;
    g_boot.flags &= ~CBI_F_VERBOSE; g_ticks = 2000;
    CHECK(fbdev_present(&s, &all) == 0 && full_count == 4 && present_logs == 2);
    /* Decimal MB/s counts pixel bytes, not padded pitch, across modes. */
    g_boot.flags |= CBI_F_VERBOSE; g_ticks = 3000; copy_cycles = 900123;
    full_count = full_bytes = full_total_us = full_last_us = full_max_us = 0;
    CHECK(!fbdev_present(&s, &all) && full_bytes == 884 && full_total_us == 1000);
    device.height = 1; struct fb_rect row = {0,0,17,1};
    CHECK(!fbdev_present(&s, &row) && full_bytes == 952 && full_total_us == 2000);
    device.height = 13;
    full_count = full_bytes = full_total_us = full_last_us = full_max_us = 0;
    copy_cycles = 9001;
    CHECK(!fbdev_present(&s, &all) && full_last_us == 9 && strstr(last_present, "lfb_mb_s=98"));
    full_count = full_bytes = full_total_us = full_last_us = full_max_us = 0;
    copy_cycles = 1;
    CHECK(!fbdev_present(&s, &all) && !full_total_us && strstr(last_present, "lfb_mb_s=0"));
    free(fake_lfb);
}

#ifndef DISPLAY_REGISTRY_FIXTURE_REAL
static const struct accel_ops *finished_start(const struct fb_device *d, struct vfs *v)
{ (void)d; (void)v; return NULL; }
static void finished_owner_tests(void)
{
    /* Claim-owner prefixes/aliases come from the driver descriptor (as
     * register.c and sis/register.c declare them). */
    static const struct { const char *id, *owner; bool checked; const char *prefix, *alias; } cases[] = {
        {"s3savage","savage-vga",true,"savage","savage2d"}, {"s3savage","savage2d",true,"savage","savage2d"},
        {"sis300","sis-registers",true,"sis",NULL}, {"unichrome","unichrome-upload",true,NULL,NULL},
        {"nv2d","nv2d-registers",true,NULL,NULL}, {"matrox","matrox-registers",true,NULL,NULL},
        {"s3savage","usb-1",false,"savage","savage2d"}, {"sis300","sis315other",false,"sis",NULL}
    };
    struct fb_device saved=device;
    struct resource saved_reservation=reservation;
    const struct display_driver *saved_adapter=adapter;
    const struct accel_ops *saved_acceleration=acceleration;
    device.present=true; changing=false; acceleration=NULL;
    for (unsigned i=0;i<ARRAY_SIZE(cases);i++) {
        struct display_driver failed={.id=cases[i].id,.start=finished_start,.claim_prefix=cases[i].prefix,.claim_alias=cases[i].alias};
        adapter=&failed; reservation.owner=cases[i].owner; leak_checks=0;
        accel_initialize();
        CHECK(leak_checks==(unsigned)cases[i].checked);
    }
    device=saved; reservation=saved_reservation; adapter=saved_adapter; acceleration=saved_acceleration;
}
#endif

/* fx-q3stab (trial d44cde08): the lease revoke's mode change met the
 * rendering game's entered 3D job and was refused with -EBUSY, retried until
 * a gap. Now it waits for the job in flight (bounded), refusing new 3D jobs
 * and preparation pins and interrupting Mesa waits meanwhile. */
#ifndef FBDEV_FIXTURE_SLEEP
static unsigned drain_sleeps, drain_end_at, drain_refused, drain_interrupted, drain_pin_refused;
static void drain_hook(void)
{
    drain_sleeps++;
    if (drain_sleeps==10) {
        drain_refused+=fbdev_render3d_enter(7)==-EBUSY;     /* the program's next frame */
        drain_pin_refused+=fbdev_render3d_prepare(7)==-EBUSY;
        drain_interrupted+=fbdev_render3d_interrupted();
        CHECK(!locks);
    }
    if (drain_end_at && drain_sleeps==drain_end_at) { accel_inflight=false; inflight_owner=0; drawing=0; } /* fbdev_render3d_leave */
}
static void render3d_drain_tests(void)
{
    struct fb_device d = {.present = true, .width = 16, .height = 12, .pitch = 64, .bpp = 32};
    device = d; device.handle = 0; device.generation = 7; initialized = true;
    reservation = (struct resource){.state = RS_ACTIVE, .generation = 7};
    struct accel_ops ops = {.stop = power_stop_op, .sync = copy_sync, .cpu_ready = copy_cpu_ready};
    acceleration = &ops; changing = false; power_stop_result = 0;
    /* 1. Another task's job in flight ends 30 ms into the wait: the change is admitted. */
    accel_inflight = true; inflight_owner = &marker_worker; drawing = PRESENT_BUSY; drain_sleeps = 0; drain_end_at = 30;
    drain_refused = drain_interrupted = drain_pin_refused = 0; inflight_log[0] = 0;
    sleep_hook = drain_hook; uint64_t start = g_ticks;
    int e = fbdev_change_begin();
    sleep_hook = 0;
    CHECK(e != -EBUSY && g_ticks - start == 30 && !render3d_draining && !locks);
    CHECK(drain_refused == 1 && drain_pin_refused == 1 && drain_interrupted == 1);
    CHECK(strstr(inflight_log, "waited_ms=30 ") && strstr(inflight_log, "result=drained"));
    CHECK(!fbdev_render3d_interrupted());
    if (!e) CHECK(changing);
    changing = false; device = d; device.handle = 0; device.generation = 7; device.present = true;
    reservation = (struct resource){.state = RS_ACTIVE, .generation = 7};
    acceleration = &ops; drawing = 0;
    /* 2. A job that never ends: bounded, refused, nothing left latched. */
    accel_inflight = true; inflight_owner = &marker_worker; drawing = PRESENT_BUSY; drain_sleeps = 0; drain_end_at = 0; inflight_log[0] = 0;
    sleep_hook = drain_hook; start = g_ticks;
    e = fbdev_change_begin();
    sleep_hook = 0;
    CHECK(e == -EBUSY && g_ticks - start == FBDEV_INFLIGHT_BOUND_MS && !render3d_draining && !changing && !locks);
    CHECK(strstr(inflight_log, "result=timeout"));
    accel_inflight = false; inflight_owner = 0; drawing = 0;
    CHECK(!fbdev_render3d_enter(7)); fbdev_render3d_leave();      /* the job may run again */
    CHECK(!inflight_owner);
    /* 2b. The claim's own task asks (from inside its yield): refused at once. */
    accel_inflight = true; inflight_owner = g_current; drawing = PRESENT_BUSY; inflight_log[0] = 0; start = g_ticks;
    CHECK(fbdev_change_begin() == -EBUSY && g_ticks == start && !inflight_log[0] && !render3d_draining && !locks);
    accel_inflight = false; inflight_owner = 0; drawing = 0;
    CHECK(!locks && !accel_inflight && !drawing);
    /* 3. Nothing in flight: no wait, no record. */
    inflight_log[0] = 0; start = g_ticks;
    e = fbdev_change_begin();
    CHECK(g_ticks == start && !inflight_log[0] && !render3d_draining && !locks);
    acceleration = 0; initialized = changing = false; drawing = 0;
    memset(&device, 0, sizeof(device)); memset(&reservation, 0, sizeof(reservation));
    printf("fx-q3stab: a mode change waits for the 3D job in flight (new jobs and pins refused), bounded %u ms: %s\n",
           FBDEV_INFLIGHT_BOUND_MS, failures ? "FAIL" : "PASS");
}
/* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 6): another
 * process's 3D claim parked between its requests (presenter released,
 * drawing and accel_inflight its own) no longer refuses the desktop's CPU
 * presents when its owner proved at the park that nothing queued writes the
 * scanout: the rows are written, the engine is not synchronised (the
 * client's) and the claim stays the client's. Queued scanout work, an entered
 * (not parked) claim and engine requests are refused as before; resume and
 * leave forget the proof. */
static void parked_present_tests(void)
{
    static uint8_t lfb[16*12*4];
    memset(lfb, 0, sizeof(lfb));
    struct fb_device d = {.present = true, .width = 16, .height = 12, .pitch = 64, .bpp = 32, .size = sizeof(lfb), .mapped = lfb,
        .red_size = 8, .red_pos = 16, .green_size = 8, .green_pos = 8, .blue_size = 8, .rsvd_size = 8, .rsvd_pos = 24};
    device = d; device.handle = 0; device.generation = 7; initialized = true;
    reservation = (struct resource){.state = RS_ACTIVE, .generation = 7};
    copy_caps = 1;
    struct accel_ops ops = {.sync = copy_sync, .cpu_ready = copy_cpu_ready, .capabilities = copy_capabilities};
    acceleration = &ops; changing = false;
    uint32_t px[4*2];
    for (unsigned i = 0; i < 8; i++) px[i] = 0x00102030u + i;
    /* The parked claim: entered by the client, then parked by its owner. */
    CHECK(!fbdev_render3d_enter(7) && accel_inflight && drawing == PRESENT_BUSY);
    fbdev_render3d_park_screen(true); fbdev_render3d_park();
    CHECK(render3d_parked && render3d_park_screen && !locks);
    unsigned syncs = copy_syncs;
    CHECK(!fbdev_present_native_rows(7, 2, 3, 4, 2, px, 16));
    CHECK(copy_syncs == syncs && drawing == PRESENT_BUSY && accel_inflight && render3d_parked && !locks);
    for (unsigned y = 0; y < 2; y++) for (unsigned x = 0; x < 4; x++) {
        uint32_t v; memcpy(&v, lfb + (3 + y) * 64 + (2 + x) * 4, 4);
        CHECK((v & 0xffffffu) == px[y * 4 + x]);
    }
    /* Queued scanout work (a presentation's copy in flight): refused, nothing written. */
    fbdev_render3d_park_screen(false);
    memset(lfb, 0, sizeof(lfb));
    CHECK(fbdev_present_native_rows(7, 2, 3, 4, 2, px, 16) == -EBUSY && drawing == PRESENT_BUSY && !lfb[3 * 64 + 8]);
    /* Engine requests stay refused through a parked claim. */
    fbdev_render3d_park_screen(true);
    struct ciuki_accel_request q = {.size = sizeof(q), .operation = CIUKI_ACCEL_FILL, .generation = 7,
        .rect = {0, 0, 0, 0, 4, 4}, .colour = 0};
    CHECK(fbdev_accel_request(&q) == -EBUSY && !locks);
    /* Resumed (the client works again): the proof is forgotten, presents refused. */
    CHECK(!fbdev_render3d_resume(7) && !render3d_parked && !render3d_park_screen && locks == 1);
    presenter_unlock();
    CHECK(fbdev_present_native_rows(7, 2, 3, 4, 2, px, 16) == -EBUSY);
    kmutex_lock(&presenter);
    fbdev_render3d_leave();
    CHECK(!accel_inflight && !drawing && !render3d_park_screen && !locks);
    /* Nothing parked: the ordinary present (the engine synchronised first). */
    syncs = copy_syncs;
    CHECK(!fbdev_present_native_rows(7, 2, 3, 4, 2, px, 16) && copy_syncs == syncs + 1 && !drawing);
    acceleration = 0; initialized = changing = false; drawing = 0; copy_caps = 0;
    memset(&device, 0, sizeof(device)); memset(&reservation, 0, sizeof(reservation));
    printf("fx-anim3d round 4: CPU presents through a parked 3D claim whose queued work writes no scanout pixel; refused otherwise: %s\n",
           failures ? "FAIL" : "PASS");
}
/* fx-gldemo2 (T23 upd12q boot 70): Graphics Demo's windowed cube kept its
 * Mesa claim parked between its requests for as long as it ran. The desktop
 * (no lease) now moves its hardware pointer, reads the cache epoch and
 * presents its CPU rows through the parked claim (fbdev_present, the path of
 * grants.c grant_present), without synchronising the client's engine; engine
 * requests, an unproven park and a running job are refused as before. */
static unsigned gd_moves, gd_shows, gd_sets;
static int gd_cursor_move(void *ctx, int32_t x, int32_t y) { (void)ctx; (void)x; (void)y; gd_moves++; return 0; }
static int gd_cursor_show(void *ctx, bool show) { (void)ctx; (void)show; gd_shows++; return 0; }
static int gd_cursor_set(void *ctx, const struct accel_cursor *c) { (void)ctx; (void)c; gd_sets++; return 0; }
static void gldemo_desktop_tests(void)
{
    unsigned before = failures;
    static uint8_t lfb[16*12*4];
    memset(lfb, 0, sizeof(lfb));
    struct fb_device d = {.present = true, .width = 16, .height = 12, .pitch = 64, .bpp = 32, .size = sizeof(lfb), .mapped = lfb,
        .red_size = 8, .red_pos = 16, .green_size = 8, .green_pos = 8, .blue_size = 8, .rsvd_size = 8, .rsvd_pos = 24};
    device = d; device.handle = 0; device.generation = 7; initialized = true;
    reservation = (struct resource){.state = RS_ACTIVE, .generation = 7};
    copy_caps = 3; gd_moves = gd_shows = gd_sets = 0;
    struct accel_ops ops = {.sync = copy_sync, .cpu_ready = copy_cpu_ready, .capabilities = copy_capabilities,
        .cursor_move = gd_cursor_move, .cursor_show = gd_cursor_show, .cursor_set = gd_cursor_set};
    acceleration = &ops; changing = false;
    uint32_t epoch = video_cache_epoch;
    uint32_t px[4*2];
    for (unsigned i = 0; i < 8; i++) px[i] = 0x00405060u + i;
    struct fb_surface src = {px, 4, 2, 16, 32};
    struct fb_rect at = {2, 3, 4, 2};
    CHECK(!fbdev_render3d_claimed());
    CHECK(!fbdev_render3d_enter(7) && fbdev_render3d_claimed());
    fbdev_render3d_park_screen(true); fbdev_render3d_park();
    CHECK(render3d_parked && fbdev_render3d_claimed() && !locks);
    /* The desktop's pointer (no lease): registers and the cursor's image area. */
    struct ciuki_accel_request q = {.size = sizeof(q), .operation = CIUKI_ACCEL_CURSOR_MOVE, .generation = 7, .rect = {0, 0, 3, 4, 0, 0}};
    CHECK(!lsc_lease(7));
    CHECK(!fbdev_accel_request(&q) && gd_moves == 1 && !locks);
    q.operation = CIUKI_ACCEL_CURSOR_SHOW; q.colour = 1;
    CHECK(!fbdev_accel_request(&q) && gd_shows == 1);
    q.operation = CIUKI_ACCEL_CURSOR_SET; q.colour = 0xffffff; q.background = 0;
    CHECK(!fbdev_accel_request(&q) && gd_sets == 1);
    CHECK(!fbdev_cursor_track(7, 5, 6) && gd_moves == 2 && !locks);
    CHECK(drawing == PRESENT_BUSY && accel_inflight && render3d_parked);   /* still the client's claim */
    /* The cache epoch is a counter: read through any claim. */
    q.operation = CIUKI_ACCEL_CACHE_EPOCH;
    CHECK(fbdev_accel_request(&q) == (int)epoch);
    /* Engine requests stay refused: OFFSCREEN (the desktop's per-frame probe) and a fill. */
    q.operation = CIUKI_ACCEL_OFFSCREEN;
    CHECK(fbdev_accel_request(&q) == -EBUSY);
    q.operation = CIUKI_ACCEL_FILL; q.rect = (struct ciuki_rect){0, 0, 0, 0, 4, 4};
    CHECK(fbdev_accel_request(&q) == -EBUSY);
    /* The CPU present of grant_present through the parked claim, the engine not synchronised. */
    unsigned syncs = copy_syncs;
    CHECK(!fbdev_present(&src, &at) && copy_syncs == syncs && drawing == PRESENT_BUSY && accel_inflight && render3d_parked && !locks);
    for (unsigned y = 0; y < 2; y++) for (unsigned x = 0; x < 4; x++) {
        uint32_t v; memcpy(&v, lfb + (3 + y) * 64 + (2 + x) * 4, 4);
        CHECK((v & 0xffffffu) == px[y * 4 + x]);
    }
    /* Not proven (a swap's copy queued): refused, nothing written. */
    fbdev_render3d_park_screen(false);
    memset(lfb, 0, sizeof(lfb));
    CHECK(fbdev_present(&src, &at) == -EBUSY && !lfb[3 * 64 + 8]);
    /* The client's job runs (resumed, between its yields): pointer and present refused, the claim still held. */
    fbdev_render3d_park_screen(true);
    CHECK(!fbdev_render3d_resume(7) && locks == 1);
    presenter_unlock();
    q.operation = CIUKI_ACCEL_CURSOR_MOVE;
    CHECK(fbdev_accel_request(&q) == -EBUSY && gd_moves == 2);
    CHECK(fbdev_cursor_track(7, 1, 1) == -EBUSY && gd_moves == 2);
    CHECK(fbdev_present(&src, &at) == -EBUSY && fbdev_render3d_claimed());
    kmutex_lock(&presenter);
    fbdev_render3d_leave();
    CHECK(!fbdev_render3d_claimed() && !accel_inflight && !drawing && !locks);
    /* No claim: the ordinary present, the engine synchronised first. */
    syncs = copy_syncs;
    CHECK(!fbdev_present(&src, &at) && copy_syncs == syncs + 1 && !drawing);
    acceleration = 0; initialized = changing = false; drawing = 0; copy_caps = 0;
    memset(&device, 0, sizeof(device)); memset(&reservation, 0, sizeof(reservation));
    printf("fx-gldemo2: the desktop's pointer, cache epoch and CPU present pass a parked 3D claim; engine requests, an unproven park and a running job are refused: %s\n",
           failures == before ? "PASS" : "FAIL");
}
#endif
static unsigned reset_acks;
static int reset_ack_result;
static unsigned reset_stops;
static int reset_ack(void *ctx) { (void)ctx; reset_acks++; return reset_ack_result; }
static int reset_stop(void *ctx) { (void)ctx; reset_stops++; return 0; }
static void batch_reset_tests(void)
{
    struct accel_ops ops = {.sync = copy_sync, .cpu_ready = copy_cpu_ready,
        .capabilities = copy_capabilities, .recover_engine = reset_ack, .stop = reset_stop};
    struct display_batch b = {0};
    b.reply.flags = CIUKI_FENCE_PARTIAL_DIRTY;
    acceleration = &ops; copy_caps = 1; accel_blocked = false;
    uint32_t epoch = video_cache_epoch;
    CHECK(batch_recovery(&b));
    CHECK(reset_acks == 1 && !accel_blocked && acceleration == &ops);
    CHECK(video_cache_epoch == epoch + 1);
    CHECK(b.reply.flags == CIUKI_FENCE_PARTIAL_DIRTY); /* never replay/erase damage */
    CHECK(!batch_recovery_active && !batch_recovery_task);
    reset_ack_result = -EIO;
    CHECK(batch_recovery(&b) && reset_acks == 2 && reset_stops == 1 && accel_blocked && !acceleration);
    CHECK(b.reply.flags == CIUKI_FENCE_PARTIAL_DIRTY);
    reset_ack_result = 0; accel_blocked = false;
    acceleration = &ops; b.reply.flags = 0;
    CHECK(batch_recovery(&b) && reset_acks == 2 && !accel_blocked && acceleration == &ops);
    b.reply.flags = CIUKI_FENCE_PARTIAL_DIRTY;
    acceleration = 0; copy_caps = 0;
    CHECK(batch_recovery(&b) && accel_blocked); /* absent callback: old fallback */
    accel_blocked = false;
}
int main(void)
{
    if (fbdev_buffers_reserve()) return 1;
    for (unsigned bpp = 24; bpp <= 32; bpp += 8)
        for (unsigned pad = 0; pad <= 7; pad += 7)
            for (unsigned format = 0; format < 3; format++)
                for (unsigned source_pad = 0; source_pad <= 7; source_pad += 7)
                    render_tests(bpp, pad, format, source_pad);
    for (unsigned pad = 0; pad <= 7; pad += 7)
        for (unsigned source_pad = 0; source_pad <= 7; source_pad += 7)
            render_tests(16, pad, 2, source_pad);
    const unsigned pads[] = {0,4,7};
    for (unsigned format = 0; format < 4; format++)
        for (unsigned p = 0; p < ARRAY_SIZE(pads); p++)
            for (unsigned sp = 0; sp < ARRAY_SIZE(pads); sp++)
                for (unsigned offset = 0; offset < 4; offset++)
                    for (unsigned zero_x = 0; zero_x < 2; zero_x++)
                        fast_row_tests(format, pads[p], pads[sp], offset, format == 1 ? 2 : 0, zero_x != 0);
    copy_fallback_tests();
    batch_reset_tests();
    power_stop_tests();
    quarantine_recovery_tests();
#ifndef FBDEV_FIXTURE_SLEEP
    render3d_drain_tests();
    parked_present_tests();
    gldemo_desktop_tests();
#endif
    boot_tests();
    timing_tests();
#ifndef DISPLAY_REGISTRY_FIXTURE_REAL
    finished_owner_tests();
#endif
    printf("framebuffer host tests: %s (%u reference comparisons, %u failures)\n",
           failures ? "FAIL" : "PASS", cases, failures);
    return failures ? 1 : 0;
}
