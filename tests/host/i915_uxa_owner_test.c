/* fx-intelops round 4: xf86-video-intel 2.21.15's UXA driver as the
 * production i915 owner's X server (intel2d/i915_uxa.inc in
 * i915_platform.c, its persistent KMS provider and native DDX services) on
 * the Linux v6.1.100 i915 module, on the register, display and GPU models
 * of i915_port_test.c. The driver's BO mappings are the kernel's lazy
 * native aliases (linuxdrm/native_vm_kernel.c, the NULL mapper of
 * intel_i915_ddx_services): a CPU access to one that is not yet present
 * raises SIGSEGV here, which enters linuxdrm_native_kernel_exception
 * exactly as the kernel's #PF vector does (ring 0, IF set, error code P/W
 * only) and returns (IRET) or resumes at the scope's fixup. Only the CPU
 * PTE transport (vmm_alias_*) is the host's: mmap of the model's RAM behind
 * the GTT entry, as i915_native_vm_test.c.
 *
 * The scenario (uxa-gen3: 945GM, uxa-gen2: 855GM), everything through the
 * owner's production entry points:
 * - intel_i915_bind starts the server (PciProbe, PreInit, ScreenInit and
 *   EnterVT, the driver the DRM master with its X-tiled front on the
 *   CRTCs); the owner publishes that front as fbdev's framebuffer (the
 *   planes' DSPADDR/DSPSTRIDE, its fenced aperture view) and hands intel2d's
 *   2D operations to UXA (the engine's delegate).
 * - fbdev's fills and copies (owner_engine.ops, overlapping both ways)
 *   checked pixel by pixel against what the planes scan out (read through
 *   the fenced aperture, i915_gpu_model.h aperture_rw), the rest unchanged;
 *   a rectangle outside the screen and a held reservation fall back to the
 *   CPU (-EOPNOTSUPP, nothing drawn, the CPU allowed).
 * - PRESENT and PRESENT_WINDOW of a render client's object through the
 *   registered owner (present_bo, present_window_bo): the server's DRI2
 *   copy (I830DRI2CopyRegion on a WindowRec clipped to the boxes) by the
 *   object's flink name; refusals before the server.
 * - DPMS through the server (xf86DPMSSet: planes off and on, the front and
 *   its pixels kept, still published).
 * - The console's operations with the server away (query, mode sets at
 *   another size and another depth, the firmware's entry and its abort):
 *   LeaveVT, the console's operation, EnterVT at the console's layout, the
 *   server's front published again.
 * - intel_i915_shutdown: CloseScreen and FreeScreen through the server, the
 *   module's checked shutdown; the server's kernel heap, the aliases and
 *   the model's allocations balanced. SPDX-License-Identifier: GPL-2.0-only */
#define I915_OWNER_UXA 1
#include "i915_owner_test.c"
#include "../../src/kernel/drivers/video/intelddx/uxa_port.h"
static int fill_error, present_error;
int __real_intel_uxa_fill(struct xddx *, int, int, int, int, uint32_t);
int __wrap_intel_uxa_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel)
{
    int e = fill_error; fill_error = 0;
    return e ? e : __real_intel_uxa_fill(p, x, y, w, h, pixel);
}
int __real_intel_uxa_present(struct xddx *, uint32_t, uint32_t, uint32_t, uint32_t, int, int,
                            const struct intel_uxa_box *, unsigned);
int __wrap_intel_uxa_present(struct xddx *p, uint32_t name, uint32_t pitch, uint32_t w, uint32_t h, int x, int y,
                            const struct intel_uxa_box *boxes, unsigned count)
{
    int e = present_error; present_error = 0;
    return e ? e : __real_intel_uxa_present(p, name, pitch, w, h, x, y, boxes, count);
}

/* ---- the CPU PTE transport (i915_native_vm_test.c's, host mmap) ---------- */
struct host_alias { struct host_alias *next; struct vmm_alias *view; };
static struct host_alias *host_aliases;
static unsigned alias_inserts, alias_revokes, alias_releases, faults_resolved;
static uint32_t fault_cr2;
uint32_t ldn_test_cr2(void) { return fault_cr2; }
int vmm_alias_reserve(struct vmm_alias *v, uint32_t pages)
{
    CHECK(v && !v->address && pages);
    struct host_alias *h = calloc(1, sizeof(*h)); CHECK(h);
    /* A guard page follows every reservation, as the kernel's alias space. */
    void *p = mmap(NULL, (size_t)(pages + 1) * 4096u, MODEL_PROT_NONE,
                   MODEL_MAP_PRIVATE | MODEL_MAP_ANONYMOUS | 0x40, -1, 0);
    CHECK(p != (void *)(intptr_t)-1 && (uintptr_t)p <= UINT32_MAX);
    v->address = (uint32_t)(uintptr_t)p; v->pages = pages;
    h->view = v; h->next = host_aliases; host_aliases = h;
    return 0;
}
int vmm_alias_insert(struct vmm_alias *v, uint32_t index, uint32_t frame, int caching, bool ram, bool writable)
{
    CHECK(v && index < v->pages && !(frame & 4095u));
    uint32_t bus = frame;
    if (!ram) {
        CHECK(frame >= GMADR_BUS && frame - GMADR_BUS < APERTURE && caching == LINUXDRM_CACHING_WC);
        uint32_t entry = (frame - GMADR_BUS) / 4096u;
        /* A GTT page inside a tiling fence is not the linear page behind
         * its entry; the driver must never reach one through the CPU here
         * (its tiled front is drawn by the BLT, read by the oracle below). */
        uint32_t n = 0; bool fenced = false, y = false;
        (void)fenced_ptr(frame - GMADR_BUS, 1, &n, &fenced, &y);
        CHECK(!fenced);
        bus = M.gtt[entry] & ~4095u;
    } else CHECK(caching >= LINUXDRM_CACHING_CACHED && caching <= LINUXDRM_CACHING_UC);
    int fd = model_ram_fd;
    off_t offset = bus - WINDOW_BUS;
    if (bus >= SCAN_BUS && bus - SCAN_BUS < SCAN_BYTES) { fd = model_scan_fd; offset = bus - SCAN_BUS; }
    else CHECK(bus >= WINDOW_BUS && bus - WINDOW_BUS < (RAM_PAGES + OWNER_PAGES) * 4096u);
    void *p = (void *)(uintptr_t)(v->address + index * 4096u);
    CHECK(mmap(p, 4096, MODEL_PROT_READ | (writable ? MODEL_PROT_WRITE : 0),
               MODEL_MAP_SHARED | MODEL_MAP_FIXED, fd, offset) == p);
    alias_inserts++;
    return 0;
}
void vmm_alias_revoke(struct vmm_alias *v, uint32_t first, uint32_t pages)
{
    CHECK(v && first < v->pages && pages <= v->pages - first);
    void *p = (void *)(uintptr_t)(v->address + first * 4096u);
    CHECK(mmap(p, (size_t)pages * 4096u, MODEL_PROT_NONE,
               MODEL_MAP_PRIVATE | MODEL_MAP_ANONYMOUS | MODEL_MAP_FIXED, -1, 0) == p);
    alias_revokes++;
}
int vmm_alias_release(struct vmm_alias *v)
{
    struct host_alias **link = &host_aliases;
    while (*link && (*link)->view != v) link = &(*link)->next;
    CHECK(*link);
    CHECK(!munmap((void *)(uintptr_t)v->address, (size_t)(v->pages + 1) * 4096u));
    struct host_alias *h = *link; *link = h->next; free(h); memset(v, 0, sizeof(*v));
    alias_releases++;
    return 0;
}
/* The #PF vector (the host half, SIGSEGV, is i915_uxa_fault_host.c): the
 * kernel's frame of a ring-0 fault with IF set. IRET restores IF from the
 * frame; a fixup continues with the frame's flags. */
int uxa_host_fault_install(void);
int uxa_host_page_fault(uint32_t cr2, uint32_t eip, uint32_t err, uint32_t *resume);
int uxa_host_page_fault(uint32_t cr2, uint32_t eip, uint32_t err, uint32_t *resume)
{
    fault_cr2 = cr2;
    struct trap_frame tf = {.vector = 14, .cs = 8, .eflags = 0x200, .eip = eip, .err = err};
    native_cpu_flags = 0;                      /* interrupt-gate entry */
    if (!linuxdrm_native_kernel_exception(&tf)) { native_cpu_flags = 0x200; return 0; }
    native_cpu_flags = tf.eflags & 0x200u;    /* IRET */
    *resume = tf.eip;
    faults_resolved++;
    return 1;
}

/* An operation's rectangle, for the expected frame. */
struct expect { int sx, sy, x, y, w, h; uint32_t pixel; };

/* ---- the oracle: what the display planes scan out ------------------------ */
struct scan { uint32_t base, stride; unsigned planes; };
static struct scan scanout(void)
{
    struct scan s = {0};
    for (unsigned plane = 0; plane < 2; plane++) {
        uint32_t control = M.regs[(0x70180u + 0x1000u * plane) / 4];
        if (!(control & (1u << 31))) continue;                 /* DISPLAY_PLANE_ENABLE */
        uint32_t base = M.regs[D_DSPADDR(plane) / 4], stride = M.regs[D_DSPSTRIDE(plane) / 4];
        if (!s.planes) { s.base = base; s.stride = stride; }
        CHECK(base == s.base && stride == s.stride);            /* clone: one front */
        s.planes++;
    }
    return s;
}
static uint8_t *frame_read(const struct scan *s, unsigned width, unsigned height, unsigned bpp)
{
    size_t row = (size_t)width * bpp / 8;
    uint8_t *f = malloc(row * height); CHECK(f);
    for (unsigned y = 0; y < height; y++)
        CHECK(!aperture_rw(s->base + y * s->stride, f + y * row, (uint32_t)row, false));
    return f;
}
static void put(uint8_t *f, unsigned width, unsigned bpp, int x, int y, uint32_t pixel)
{ memcpy(f + ((size_t)y * width + (size_t)x) * (bpp / 8), &pixel, bpp / 8); }
static void expect_fill(uint8_t *f, unsigned width, unsigned bpp, const struct expect *r)
{
    for (int y = r->y; y < r->y + r->h; y++)
        for (int x = r->x; x < r->x + r->w; x++) put(f, width, bpp, x, y, r->pixel);
}
static void expect_copy(uint8_t *f, unsigned width, unsigned bpp, const struct expect *r)
{
    size_t px = bpp / 8, row = (size_t)r->w * px;
    uint8_t *tmp = malloc(row * (size_t)r->h); CHECK(tmp);
    for (int y = 0; y < r->h; y++)
        memcpy(tmp + (size_t)y * row, f + ((size_t)(r->sy + y) * width + (size_t)r->sx) * px, row);
    for (int y = 0; y < r->h; y++)
        memcpy(f + ((size_t)(r->y + y) * width + (size_t)r->x) * px, tmp + (size_t)y * row, row);
    free(tmp);
}
static void compare(const uint8_t *want, const struct scan *s, unsigned width, unsigned height, unsigned bpp,
                    const char *what)
{
    uint8_t *got = frame_read(s, width, height, bpp);
    size_t px = bpp / 8;
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = 0; x < width; x++)
            if (memcmp(got + ((size_t)y * width + x) * px, want + ((size_t)y * width + x) * px, px)) {
                uint32_t g = 0, w = 0;
                memcpy(&g, got + ((size_t)y * width + x) * px, px);
                memcpy(&w, want + ((size_t)y * width + x) * px, px);
                fprintf(stderr, "uxa owner %s: pixel (%u,%u) scanned out %08x, expected %08x\n", what, x, y, g, w);
                CHECK(false);
            }
    free(got);
}

/* The owner's DRM hooks (i915_platform.c attach: present_bo,
 * present_window_bo), as the adapter calls them for a client. */
static const struct linuxdrm_ciuki_owner *registered;
int __real_linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *);
int __wrap_linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *o)
{
    int e = __real_linuxdrm_ciuki_register(o);
    if (!e) registered = o;
    return e;
}

/* fbdev's framebuffer is the server's front, as the planes scan it out. */
static struct scan published(unsigned *width, unsigned *height, unsigned *bpp, const char *what)
{
    struct scan s = scanout();
    struct i915_port_console view;
    if (!(s.planes >= 1 && owner_fb.present && owner_fb.phys == GMADR_BUS + s.base && owner_fb.pitch == s.stride &&
          owner_fb.mapped && can_draw && !guard && owner_engine.handed && owner_engine.delegate &&
          bound_port && !i915_port_console(bound_port, &view) && view.master))
        fprintf(stderr, "uxa owner %s: planes %u base %x stride %u fb phys %x pitch %u present %d draw %d guard %d "
                "delegate %p log %s\n", what, s.planes, s.base, s.stride, owner_fb.phys, owner_fb.pitch,
                owner_fb.present, can_draw, guard, (const void *)owner_engine.delegate, klog_last_uxa);
    CHECK(s.planes >= 1 && owner_fb.present && owner_fb.phys == GMADR_BUS + s.base && owner_fb.pitch == s.stride);
    CHECK(owner_fb.mapped && can_draw && !guard && owner_engine.handed && owner_engine.delegate);
    CHECK(bound_port && !i915_port_console(bound_port, &view) && view.master);
    *width = owner_fb.width; *height = owner_fb.height; *bpp = owner_fb.bpp;
    CHECK(owner_fb.size >= owner_fb.pitch * *height && owner_fb.pitch >= *width * *bpp / 8);
    return s;
}
static uint32_t colour(unsigned bpp, unsigned i)
{
    static const uint32_t c16[4] = {0xf81fu, 0x07e0u, 0x001fu, 0x5aa5u};
    static const uint32_t c32[4] = {0x00ff00ffu, 0x0000ff00u, 0x000000ffu, 0x00345678u};
    return bpp == 16 ? c16[i & 3u] : c32[i & 3u];
}
static void fill(uint8_t *want, unsigned width, unsigned bpp, int x, int y, int w, int h, uint32_t pixel)
{
    const struct accel_ops *ops = &owner_engine.ops;
    struct fb_rect r = {x, y, w, h};
    int e = ops->fill_rect(ops->ctx, &r, pixel);
    if (e) fprintf(stderr, "uxa owner fill (%d,%d %dx%d): %d %s\n", x, y, w, h, e, klog_last_uxa);
    CHECK(!e && ops->cpu_ready(ops->ctx));
    struct expect run = {.x = x, .y = y, .w = w, .h = h, .pixel = pixel};
    expect_fill(want, width, bpp, &run);
}
static uint32_t client_pixel(unsigned bpp, unsigned x, unsigned y, unsigned seed)
{
    uint32_t v = x * 0x9e3u + y * 0x1f1u + seed * 0x3779u;
    return bpp == 16 ? v & 0xffffu : v & 0x00ffffffu;
}
/* A render client's linear colour buffer, written through PWRITE. */
static uint32_t client_frame(struct linuxdrm_file *f, unsigned w, unsigned h, unsigned bpp, unsigned seed,
                             uint32_t *pitch)
{
    unsigned cpp = bpp / 8;
    *pitch = (w * cpp + 63u) & ~63u;
    uint32_t handle = bo_create(f, (uint64_t)*pitch * h);
    uint8_t *img = calloc(1, (size_t)*pitch * h); CHECK(img);
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) {
            uint32_t v = client_pixel(bpp, x, y, seed);
            memcpy(img + (size_t)y * *pitch + (size_t)x * cpp, &v, cpp);
        }
    CHECK(!bo_pwrite(f, handle, 0, img, (uint64_t)*pitch * h));
    free(img);
    return handle;
}
static void expect_present(uint8_t *want, unsigned width, unsigned bpp, unsigned seed,
                           int sx, int sy, int dx, int dy, int w, int h)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) put(want, width, bpp, dx + x, dy + y, client_pixel(bpp, (unsigned)(sx + x),
                                                                                    (unsigned)(sy + y), seed));
}

#ifdef I915_OWNER_WGL
/* tests/host/mesa_i915_uxa_wgl_owner.c: a Win32 GL client of the server. */
static int wgl_scenario(const char *scenario, struct linuxdrm_device *dev);
#endif
static int uxa_scenario(const char *scenario, struct linuxdrm_device *dev, const struct pci_func *pci)
{
    (void)pci;
#ifdef I915_OWNER_WGL
    if (!strncmp(scenario, "uxa-wgl", 7)) return wgl_scenario(scenario, dev);
#endif
    CHECK(provider && linuxdrm_bound() == dev);
    if (klog_x_errors || !strstr(klog_last_uxa, "[display] i915 uxa start ") || !strstr(klog_last_uxa, "published=1"))
        fprintf(stderr, "uxa owner bind: %s (X errors %u)\n", klog_last_uxa, klog_x_errors);
    CHECK(!klog_x_errors && strstr(klog_last_uxa, "[display] i915 uxa start ") && strstr(klog_last_uxa, "published=1"));
    CHECK(strstr(klog_last_uxa, " tiling=1 "));            /* I915_TILING_X, INTEL_TILING_FB */
    unsigned width, height, bpp;
    struct scan s = published(&width, &height, &bpp, "start");
    unsigned first_width = width, first_height = height, first_bpp = bpp, fills = 0, copies = 0, presents = 0;
    const struct accel_ops *ops = &owner_engine.ops;
    CHECK(ops->capabilities(ops->ctx) & 1u);
    uint8_t *want = frame_read(&s, width, height, bpp);

    /* fbdev's solid fills (UXA's solid hooks: XY_COLOR_BLT). */
    const int rects[3][4] = {{16, 8, 100, 40}, {130, 60, 33, 77}, {0, 0, 7, 3}};
    for (unsigned i = 0; i < 3; i++, fills++)
        fill(want, width, bpp, rects[i][0], rects[i][1], rects[i][2], rects[i][3], colour(bpp, i));
    compare(want, &s, width, height, bpp, "fill");
    /* Copies: disjoint, then overlapping down-right and up-left (UXA's
     * copy directions, uxa_copy_n_to_n). */
    const int moves[3][6] = {{16, 8, 300, 200, 160, 120}, {300, 200, 310, 207, 150, 110}, {310, 207, 301, 199, 150, 110}};
    for (unsigned i = 0; i < 3; i++, copies++) {
        struct fb_rect r = {moves[i][0], moves[i][1], moves[i][4], moves[i][5]};
        CHECK(!ops->copy_rect(ops->ctx, &r, moves[i][2], moves[i][3]) && ops->cpu_ready(ops->ctx));
        struct expect run = {.sx = moves[i][0], .sy = moves[i][1], .x = moves[i][2], .y = moves[i][3],
                              .w = moves[i][4], .h = moves[i][5]};
        expect_copy(want, width, bpp, &run);
    }
    compare(want, &s, width, height, bpp, "copy");
    /* Refused before the driver: fbdev draws it on the CPU. */
    struct fb_rect outside = {(int)width - 4, 0, 8, 1};
    CHECK(ops->fill_rect(ops->ctx, &outside, 0) == -EOPNOTSUPP && ops->cpu_ready(ops->ctx));
    /* Another task holds the reservation (a display operation waiting for
     * the presenter fbdev holds): nothing runs, the CPU draws. */
    service_busy = true;
    struct fb_rect busy = {1, 1, 2, 2};
    CHECK(ops->fill_rect(ops->ctx, &busy, colour(bpp, 3)) == -EOPNOTSUPP);
    CHECK(ops->copy_rect(ops->ctx, &busy, 5, 5) == -EOPNOTSUPP);
    service_busy = false;
    CHECK(ops->sync(ops->ctx) == 0 && ops->cpu_ready(ops->ctx));
    compare(want, &s, width, height, bpp, "fallback");
    const int transient[] = {-ENOMEM, -EAGAIN, -EACCES};
    for (unsigned i = 0; i < ARRAY_SIZE(transient); i++) {
        const struct accel_ops *delegate = owner_engine.delegate;
        fill_error = transient[i];
        CHECK(ops->fill_rect(ops->ctx, &busy, 0) == transient[i] && !fill_error);
        CHECK(owner_engine.delegate == delegate && ops->cpu_ready(ops->ctx) && can_draw);
        compare(want, &s, width, height, bpp, "transient fill leaves the X front intact");
        fill(want, width, bpp, 8, 8, 8, 8, colour(bpp, i));
    }

    /* Genuine errno faults quarantine this X generation. A foreign file
     * first refuses retirement; after it closes the module's idle proof
     * precedes original CloseScreen and fbdev console publication. */
    if (!strncmp(scenario, "uxa-fault-", 10)) {
        struct linuxdrm_file *blocker = NULL;
        CHECK(!linuxdrm_open(i915_port_device(bound_port), 991, 0, &blocker));
        fill_error = strstr(scenario, "efault") ? -EFAULT : -EIO;
        CHECK(ops->fill_rect(ops->ctx, &busy, 0) == -EIO && !fill_error);
        CHECK(owner_engine.delegate && !ops->cpu_ready(ops->ctx));
        CHECK(!M.lost && !revocations && !can_draw && !guard && !firmware_ready && !ports_free);
        const unsigned retained_heap = kheap_live;
        changing = true;
        provider->poll();
        CHECK(!M.lost && !revocations && !can_draw && !guard && kheap_live == retained_heap);
        CHECK(intel_i915_shutdown() == -EBUSY);
        CHECK(provider->firmware_begin() == -EBUSY);
        CHECK(provider->blank(true) == -EBUSY);
        struct ciuki_display_info pending_info={0};
        CHECK(provider->query(&pending_info) == -EBUSY);
        changing = false;
        if (strstr(scenario,"contain")) {
            /* An unrelated lease/native fault must contain rather than
             * inherit the UXA-only retained-retirement permission. */
            M.lost=true;
            provider->poll();
            CHECK(revocations && !can_draw && !guard && !firmware_ready && !ops->cpu_ready(ops->ctx));
            free(want);
            puts("PASS R9 UXA pending plus native authority loss remains contained without CPU/firmware grant");
            return 0;
        }
        provider->poll();
        CHECK(!M.lost && !revocations && can_draw && !guard && !firmware_ready && !ports_free);
        CHECK(owner_engine.delegate && ops->cpu_ready(ops->ctx) && !ops->capabilities(ops->ctx));
        /* A foreign read-only file does not prevent display retirement. */
        CHECK(!linuxdrm_close(blocker));
        struct i915_port_console console;
        CHECK(!i915_port_console(bound_port, &console) && !console.master && console.pixels == owner_fb.mapped);
        const unsigned tails = M.tail_writes;
        CHECK(ops->fill_rect(ops->ctx, &busy, 0) == -EOPNOTSUPP);
        CHECK(ops->copy_rect(ops->ctx, &busy, 4, 4) == -EOPNOTSUPP);
        CHECK(!ops->sync(ops->ctx) && M.tail_writes == tails);
        memset(owner_fb.mapped, 0x5a, owner_fb.pitch);
        CHECK(((uint8_t *)owner_fb.mapped)[0] == 0x5a && can_draw);
        free(want);
        changing = true;
        CHECK(!intel_i915_shutdown() && !owner_engine.delegate);
        changing = false;
        /* The module's checked shutdown, as the ordinary stop below proves
         * it (bound_port records only the create wrap and is never reset). */
        CHECK(!provider && !lent && !linuxdrm_bound());
        CHECK(!host_aliases && !kheap_live && !klog_x_errors);
        const unsigned dvo_leak = M.gen3 ? 0u : 1u;   /* PATCHES.md "Upstream defects met" 1 */
        CHECK(!M.error && !M.runs_live && M.allocs == M.frees + dvo_leak);
        model_memory_free();
        printf("PASS %s: fault quarantines X with a refusing delegate, an fbdev change defers retirement (stop, "
               "firmware, blank and query refused meanwhile), a foreign read-only file does not; original "
               "idle/CloseScreen/fbdev retires storage and publishes a drawable CPU console; no later UXA GPU work, "
               "clean shutdown inside fbdev's change\n", scenario);
        return 0;
    }

    /* A render client (the module's DRM file of a GL process) presents
     * through the owner it registered with. */
    const struct render3d_backend *backend = render3d_intel_i915_backend();
    struct render3d_service *service = calloc(1, sizeof(*service)); CHECK(service);
    struct render3d_host host = {.alloc = owner_alloc, .free = owner_free};
    CHECK(!backend->attach(service, &host, owner_fb.generation));
    CHECK(registered && registered->present_bo && registered->present_window_bo);
    struct linuxdrm_file *client = NULL;
    CHECK(!file_open(bound_port, 41, &client) && client);
    /* R7 finding 1: a refusal must leave the live X front and server
     * intact. An unrelated render file is not ours to tear down. R9 item
     * 7: fbdev's stop paths (recovery, power stop, change admission) call
     * it with their change open, where fbdev_kms_begin refuses. */
    changing = true;
    CHECK(intel_i915_shutdown() == -EBUSY);
    changing = false;
    struct scan retained = published(&width, &height, &bpp, "refused stop with client");
    CHECK(retained.base == s.base && retained.stride == s.stride);
    fill(want, width, bpp, 8, 8, 8, 8, colour(bpp, 3));
    compare(want, &retained, width, height, bpp, "drawing after refused stop");
    unsigned cpp = bpp / 8, cw = 200, ch = 120;
    uint32_t pitch = 0, frame_handle = client_frame(client, cw, ch, bpp, 1, &pitch);
    struct ciuki_drm_info lease = {.width = cw, .height = ch};
    struct ciuki_drm_present record = {.handle = frame_handle, .offset = 0, .pitch = pitch, .width = cw, .height = ch,
                                       .cpp = cpp};
    for (unsigned i = 0; i < ARRAY_SIZE(transient); i++) {
        const struct accel_ops *delegate = owner_engine.delegate;
        present_error = transient[i];
        CHECK(registered->present_bo(registered->ctx, client, &record, &lease) == transient[i] && !present_error);
        CHECK(owner_engine.delegate == delegate && can_draw);
        compare(want, &s, width, height, bpp, "transient present leaves the X front intact");
    }
    int e = registered->present_bo(registered->ctx, client, &record, &lease);
    if (e) fprintf(stderr, "uxa owner present: %d %s\n", e, klog_last_uxa);
    CHECK(!e && !klog_x_errors);
    presents++;
    expect_present(want, width, bpp, 1, 0, 0, 0, 0, (int)cw, (int)ch);
    compare(want, &s, width, height, bpp, "present");
    /* No offset in a DRI2 buffer; the screen's depth only. */
    record.offset = 64;
    CHECK(registered->present_bo(registered->ctx, client, &record, &lease) == -EINVAL);
    record.offset = 0; record.cpp = cpp == 2 ? 4 : 2;
    CHECK(registered->present_bo(registered->ctx, client, &record, &lease) == -EINVAL);
    record.cpp = cpp; record.handle = 0x7777;
    CHECK(registered->present_bo(registered->ctx, client, &record, &lease) == -ENOENT);
    record.handle = frame_handle;
    /* A window's present: the object the adapter holds (its handle
     * closed), the window at (100, 50) with its lower right part covered. */
    uint32_t wpitch = 0, window_handle = client_frame(client, 128, 48, bpp, 2, &wpitch);
    struct drm_gem_object *held = NULL;
    CHECK(!linuxdrm_bo_hold(client, window_handle, &held) && held);
    bo_close(client, window_handle);
    struct ciuki_drm_present wrecord = {.handle = window_handle, .offset = 0, .pitch = wpitch, .width = 128,
                                        .height = 48, .cpp = cpp};
    struct ciuki_drm_info wlease = {.width = 128, .height = 48};
    const uint32_t boxes[2][6] = {{0, 0, 100, 50, 80, 48}, {80, 0, 180, 50, 48, 24}};
    e = registered->present_window_bo(registered->ctx, client, held, &wrecord, &wlease, &owner_fb, boxes, 2);
    if (e) fprintf(stderr, "uxa owner window present: %d %s\n", e, klog_last_uxa);
    CHECK(!e && !klog_x_errors);
    presents++;
    expect_present(want, width, bpp, 2, 0, 0, 100, 50, 80, 48);
    expect_present(want, width, bpp, 2, 80, 0, 180, 50, 48, 24);
    compare(want, &s, width, height, bpp, "window present");
    /* Boxes of one window share its origin. */
    const uint32_t torn[2][6] = {{0, 0, 100, 50, 80, 48}, {80, 0, 181, 50, 48, 24}};
    CHECK(registered->present_window_bo(registered->ctx, client, held, &wrecord, &wlease, &owner_fb, torn, 2) == -EINVAL);
    linuxdrm_bo_put(client, held);
    bo_close(client, frame_handle);
    CHECK(!linuxdrm_close(client));
    backend->detach(service, service->device);
    free(service);
    compare(want, &s, width, height, bpp, "after the client");

    /* DPMS through the server (xf86DPMSSet): the planes go off and come
     * back on the same front, still published. */
    CHECK(!provider->blank(true));
    CHECK(!scanout().planes && can_draw && owner_fb.present && !klog_x_errors);
    CHECK(!provider->blank(false));
    struct scan lit = published(&width, &height, &bpp, "dpms");
    CHECK(lit.base == s.base && lit.stride == s.stride);
    compare(want, &lit, width, height, bpp, "dpms");

    /* The console's inventory with the server away (LeaveVT, EnterVT). */
    struct ciuki_display_info info = {0};
    CHECK(!provider->query(&info) && info.mode_count);
    CHECK(strstr(klog_last_uxa, "[display] i915 uxa back ") && strstr(klog_last_uxa, "published=1"));
    struct scan back = published(&width, &height, &bpp, "query");
    CHECK(back.base == s.base && back.stride == s.stride);
    compare(want, &back, width, height, bpp, "query");
    free(want);
    /* Mode sets: another size at the same depth, then another depth (a
     * new screen generation at EnterVT, xddx_enter). */
    uint16_t smaller = 0, deeper = 0;
    for (unsigned i = 0; i < info.mode_count; i++) {
        const struct ciuki_display_mode *m = &info.modes[i];
        if (m->bpp == bpp && m->width == 800 && m->height == 600) smaller = m->id;
        if (m->bpp != bpp && (m->bpp == 32 || m->bpp == 16) && m->width == 1024 && m->height == 768) deeper = m->id;
    }
    CHECK(smaller && deeper);
    unsigned aways = 0;
    for (unsigned step = 0; step < 2; step++) {
        unsigned before_bpp = bpp;
        e = provider->set(step ? deeper : smaller, 0);
        if (e) fprintf(stderr, "uxa owner mode set %u: %d %s\n", step, e, klog_last_uxa);
        CHECK(!e && !klog_x_errors && strstr(klog_last_uxa, "[display] i915 uxa back "));
        aways++;
        struct scan m = published(&width, &height, &bpp, step ? "deeper" : "smaller");
        CHECK(step ? bpp != before_bpp && width == 1024 : width == 800 && height == 600 && bpp == before_bpp);
        uint8_t *now = frame_read(&m, width, height, bpp);
        fill(now, width, bpp, 10, 20, 64, 32, colour(bpp, step));
        fills++;
        struct fb_rect r = {10, 20, 64, 32};
        CHECK(!ops->copy_rect(ops->ctx, &r, 200, 100));
        copies++;
        struct expect run = {.sx = 10, .sy = 20, .x = 200, .y = 100, .w = 64, .h = 32};
        expect_copy(now, width, bpp, &run);
        compare(now, &m, width, height, bpp, step ? "deeper" : "smaller");
        free(now);
    }
    /* The firmware's display: the server leaves first; the broker's entry
     * abort gives the display back and the server returns. */
    CHECK(!provider->firmware_begin() && ports_free && firmware_ready && !can_draw);
    struct i915_port_console view;
    CHECK(!i915_port_console(bound_port, &view) && !view.master);
    CHECK(!provider->firmware_end(true));
    aways++;
    struct scan fw = published(&width, &height, &bpp, "firmware");
    want = frame_read(&fw, width, height, bpp);
    fill(want, width, bpp, 3, 3, 30, 30, colour(bpp, 2));
    fills++;
    compare(want, &fw, width, height, bpp, "after the firmware");
    free(want);
    /* Every drawing above was the BLT's (UXA hooks, the DRI2 copy) or the
     * CPU's through the owner's aperture view: the driver's own BO
     * mappings are faulted in only by a UXA CPU fallback, which none of
     * these operations takes (the count is reported; the lazy alias fault
     * path itself is test_i915_native_vm.py's). */
    CHECK(!klog_x_errors);

    /* Stop: CloseScreen and FreeScreen through the server, the module's
     * checked shutdown. */
    changing = true;            /* inside fbdev's change, as accel_stop runs it */
    CHECK(!intel_i915_shutdown() && !provider && !lent && !linuxdrm_bound());
    changing = false;
    CHECK(strstr(klog_last_uxa, "[display] i915 uxa stop") && !owner_engine.delegate);
    CHECK(!host_aliases && !kheap_live && !klog_x_errors);
    /* Pinned upstream leak, accounted by count as tests/host/i915_port_test.c
     * does (third_party/linux-i915-6.1.100/PATCHES.md "Upstream defects
     * met" 1): intel_dvo_init frees the connector without the state
     * intel_connector_alloc gave it when no DVO transmitter answers, one
     * block per bind of a gen2 chip. */
    unsigned known_dvo_leak = M.gen3 ? 0u : 1u;
    if (M.error || M.runs_live || M.allocs != M.frees + known_dvo_leak) {
        fprintf(stderr, "uxa owner cleanup: error=%s runs=%u allocs=%u frees=%u\n", M.error ? M.error : "-",
                M.runs_live, M.allocs, M.frees);
        model_dump_live();
    }
    CHECK(!M.error && !M.runs_live && M.allocs == M.frees + known_dvo_leak);
    model_memory_free();
    printf("PASS %s %04x: xf86-video-intel 2.21.15 UXA as the production i915 owner's X server (%ux%u, %u bpp, "
           "X-tiled front on %u plane(s), started by the bind and published as fbdev's framebuffer): %u fbdev fills "
           "and %u copies through the engine's UXA delegate scanned out exactly, CPU fallback outside the screen and "
           "with the reservation held, %u client presents through the server's DRI2 copy (whole frame and a "
           "window's boxes) with refusals, DPMS through the server, the console's query, two mode sets (size, depth) "
           "and the firmware's entry with the server away (%u LeaveVT/EnterVT), shutdown through CloseScreen, "
           "%u lazy alias faults resolved by the kernel handler (%u PTEs inserted, %u revoked, %u aliases released), "
           "kernel heap and allocations balanced\n",
           scenario, M.device, first_width, first_height, first_bpp, s.planes, fills, copies, presents, aways + 1,
           faults_resolved, alias_inserts, alias_revokes, alias_releases);
    return 0;
}
