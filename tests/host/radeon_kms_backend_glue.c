/* fx-r300 round 5: host glue for radeon2d's KMS render3d backend
 * (src/kernel/drivers/video/radeon2d/kms_owner.c). Built with the kernel
 * headers (as tests/host/test_linuxdrm.py builds adapter.c): the kernel
 * names the backend imports are stubbed here, radeon2d's engine is a struct
 * radeon_engine whose register accessors are the test model's, and plain-C
 * wrappers (radeon_kms_backend_glue.h) let radeon_kms_cp_test.c drive the
 * backend against the real handover owner, module and model.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include <ciuki/mm.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "src/kernel/drivers/video/radeon2d/engine.h"
#include "src/kernel/drivers/video/radeon2d/kms_owner.h"
#include "src/kernel/drivers/video/radeon2d/kms_vram.h"
#include "radeon_kms_backend_glue.h"

static const struct rkb_env *env;
static struct radeon_engine engine;
static struct render3d_service service;
static const struct linuxdrm_ciuki_owner *registered;
static struct rkb_counts counts;

/* ---- kernel names the backend imports -------------------------------------- */
void klog(const char *fmt, ...)
{
    if (!env || !env->verbose) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
void *(kmalloc)(size_t size) { return malloc(size); }
void kfree(void *p) { free(p); }

const struct drm_driver linuxdrm_ciuki_driver = {.id = 0};
/* fx-r300 c24 (design 21.41): the real adapter linked beside this glue
 * (radeon_kms_drm_e2e.c; its definitions prefixed e2e_ by
 * test_radeon_kms.py) gets every owner registration too, so drm.c reaches
 * exactly the record kms_owner.c registered. */
int e2e_linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *) __attribute__((weak));
void e2e_linuxdrm_ciuki_unregister(const struct linuxdrm_ciuki_owner *) __attribute__((weak));
int linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *o)
{
    if (!o || !o->service || !o->layout) return -EINVAL;
    if (registered && registered != o) return -EBUSY;
    if (e2e_linuxdrm_ciuki_register) {
        int e = e2e_linuxdrm_ciuki_register(o);
        if (e) return e;
    }
    registered = o;
    counts.registers++;
    return 0;
}
void linuxdrm_ciuki_unregister(const struct linuxdrm_ciuki_owner *o)
{
    if (registered == o) registered = NULL;
    if (e2e_linuxdrm_ciuki_unregister) e2e_linuxdrm_ciuki_unregister(o);
}
int linuxdrm_kernel_init(void) { counts.kernel_inits++; return 0; }

void render3d_init(struct render3d_service *s, const struct render3d_host *host, uint32_t generation,
                   const struct render3d_backend *backend, void *device, struct render3d_extent heap)
{
    (void)host; (void)heap;
    memset(s, 0, sizeof(*s));
    s->backend = backend;
    s->device = device;
    s->generation = generation;
    s->admission = true;
}
void render3d_device_lost(struct render3d_service *s) { s->quarantined = true; s->admission = false; counts.lost++; }
int render3d_close(struct render3d_service *s) { (void)s; counts.closes++; return 0; }
bool render3d_close_retained(const struct render3d_service *s, int error) { (void)s; (void)error; return false; }

int fbdev_render3d_enter(uint32_t generation)
{
    if (generation != engine.fb.generation || env->refuse_section) return -EACCES;
    if (counts.section_open) counts.nested++;
    counts.section_open++;
    counts.sections++;
    return 0;
}
void fbdev_render3d_leave(void) { if (counts.section_open) counts.section_open--; else counts.nested++; }
/* Round 7: the parked claim (drivers/fbdev.c fbdev_render3d_park_screen,
 * fbdev_render3d_park, fbdev_render3d_resume) and fbdev_change_pending. */
void fbdev_render3d_park_screen(bool clear)
{
    counts.park_screen_clear += clear;
    counts.park_screen_blocked += !clear;
    counts.screen_clear = clear;
}
void fbdev_render3d_park(void)
{
    if (counts.section_open) counts.section_open--;
    else counts.nested++;
    counts.parked++;
    counts.parks++;
}
int fbdev_render3d_resume(uint32_t generation)
{
    if (!counts.parked || generation != engine.fb.generation || env->refuse_resume) return -EIO;
    counts.parked--;
    counts.section_open++;
    counts.resumes++;
    return 0;
}
bool fbdev_change_pending(void) { return env && env->change_pending; }

/* radeon2d/engine.c's idle proof as the model reports it (env->idle) and its
 * quarantine (the engine is lost, CPU drawing excluded). */
int radeon_engine_idle(struct radeon_engine *s)
{
    int e = env->idle(env->ctx);
    if (e) radeon_engine_quarantine(s, "engine_wait_failed");
    else s->cpu_safe = true;
    return e;
}
void radeon_engine_quarantine(struct radeon_engine *s, const char *reason)
{
    s->active = false;
    s->quarantined = true;
    s->reason = reason;
    counts.engine_quarantines++;
}

/* ---- round 6: radeon2d's VRAM hold (kms_vram.c) over fake kernel ops ------------ */
static struct radeon_kms_vram_hold hold = {.handle = -1};
static struct { unsigned claims, releases, maps, revokes, live; } vc;
static unsigned v_busy(void *ctx, uint32_t phys, uint32_t vram, struct radeon_kms_vram_busy *out, unsigned max)
{
    (void)ctx; (void)phys; (void)vram;
    unsigned n = env->busy_count < max ? env->busy_count : max;
    for (unsigned i = 0; i < n; i++) out[i] = (struct radeon_kms_vram_busy){env->busy_first[i], env->busy_end[i]};
    return n;
}
static int v_claim(void *ctx, uint32_t start, uint32_t end, int *handle, uint32_t *generation)
{
    (void)ctx;
    if (env->fail_claim || start >= end) return -EINVAL;
    vc.claims++;
    vc.live++;
    *handle = 3;
    *generation = 9;
    return 0;
}
static int v_release(void *ctx, int handle, uint32_t generation)
{
    (void)ctx;
    if (handle != 3 || generation != 9 || !vc.live || hold.held || hold.io.live) return -EIO;   /* never while mapped */
    vc.releases++;
    vc.live--;
    return 0;
}
/* Round 8 (D24): the kernel's freeable ioremap (kms_host.c io_remap over
 * core/vmm.c vmm_ioremap), the test's io_map/io_unmap. */
static void *v_ioremap(void *ctx, uint32_t phys, uint32_t bytes, bool uncached, bool *wc)
{
    (void)ctx;
    int w = 0;
    if (env->fail_map || !env->io_map) return NULL;
    void *v = env->io_map(phys, bytes, uncached, &w);
    if (v) vc.maps++;
    *wc = w != 0;
    return v;
}
static void v_iounmap(void *ctx, void *mapped, uint32_t bytes)
{
    (void)ctx;
    vc.revokes++;
    if (env->io_unmap) env->io_unmap(mapped, bytes);
}
static const struct radeon_kms_vram_ops vops = {NULL, v_busy, v_claim, v_release, v_ioremap, v_iounmap};
/* Round 7: the module's ioremaps (kms_host.c io_map/io_unmap, the same calls). */
static void *g_io_map(void *ctx, unsigned int offset, unsigned int bytes, int caching)
{
    if (ctx != &hold) abort();
    bool wc = false;
    return radeon_kms_io_map(&hold, &vops, offset, bytes, caching, &wc);
}
static void g_io_unmap(void *ctx, void *address, unsigned int bytes)
{
    if (ctx != &hold) abort();
    radeon_kms_io_unmap(&hold, &vops, address, bytes);
}
static int g_io_query(void *ctx, const void *address, unsigned int bytes,
                       unsigned long long *physical, int *applied)
{
    if (ctx != &hold) abort();
    return radeon_kms_io_query(&hold, address, bytes, physical, applied);
}
static int g_marker(void *ctx, bool clear, bool *previous)
{
    (void)ctx;
    int p = 0, e = env->marker(env->ctx, clear, &p);
    if (previous) *previous = p != 0;
    return e;
}
static int g_agp_marker(void *ctx, bool clear, bool *previous)
{
    (void)ctx;
    int p = 0, e = env->agp_marker(env->ctx, clear, &p);
    if (previous) *previous = p != 0;
    return e;
}
static int vram_hold(void *ctx, struct radeon_kms_vram_grant *out)
{
    (void)ctx;
    const struct radeon_kms_vram_in in = {.vram = env->vram_bytes, .scanout = env->scanout_bytes,
        .cursor = env->cursor_offset, .width = env->width, .height = env->height, .pitch = env->pitch,
        .cpp = env->bpp / 8, .gart_mib = RADEON_KMS_VRAM_GART_MIB};
    int e = radeon_kms_vram_take(&hold, &vops, &in, (uint32_t)env->aperture_base);
    if (e) return e;
    *out = (struct radeon_kms_vram_grant){.aperture_window = NULL, .aperture_bytes = hold.vram,
                                          .heap_first = hold.plan.first, .heap_end = hold.plan.end,
                                          .io_ctx = &hold,
                                          .io_map = g_io_map, .io_unmap = g_io_unmap, .io_query = g_io_query};
    return 0;
}
static void vram_release(void *ctx) { (void)ctx; (void)radeon_kms_vram_give(&hold, &vops); }
void rkb_vram(struct rkb_vram *out)
{
    *out = (struct rkb_vram){hold.held, hold.plan.first, hold.plan.end, vc.claims, vc.releases, vc.maps, vc.revokes,
                             vc.live, hold.io.live, hold.io.total, hold.io.wc, hold.io.refusals, hold.io.peak_pages,
                             hold.reason};
}

/* ---- radeon2d's engine over the model ----------------------------------------- */
static uint32_t io_read(void *ctx, uint32_t reg) { (void)ctx; return env->read(env->ctx, reg); }
static void io_write(void *ctx, uint32_t reg, uint32_t value) { (void)ctx; env->write(env->ctx, reg, value); }
static uint64_t io_now(void *ctx) { (void)ctx; return env->now_us ? env->now_us(env->ctx) : 0; }

static int firmware_restore(void *ctx, const unsigned int scratch[8])
{
    (void)ctx;
    for (unsigned i = 0; i < 8; i++) env->write(env->ctx, 0x10u + 4u * i, scratch[i]);
    return 0;
}
void rkb_configure(const struct rkb_env *e)
{
    env = e;
    memset(&engine, 0, sizeof(engine));
    memset(&counts, 0, sizeof(counts));
    engine.io = (struct radeon_io){.ctx = NULL, .read = io_read, .write = io_write, .now = io_now};
    engine.fb = (struct fb_device){.width = e->width, .height = e->height, .pitch = e->pitch, .bpp = (uint8_t)e->bpp,
                                   .mapped = e->scanout, .present = true, .generation = e->generation};
    engine.active = true;
    engine.cpu_safe = true;
    const struct radeon_kms_backend_host host = {
        .firmware_restore = firmware_restore,
        .ctx = e->ctx, .engine = &engine, .generation = e->generation, .vendor = 0x1002, .device = e->device,
        .irq = e->irq, .aperture_base = e->aperture_base, .aperture_bytes = e->aperture_bytes,
        .register_base = e->register_base, .aperture_window = e->aperture_window,
        .register_window = e->register_window, .register_bytes = e->register_bytes, .heap_first = e->heap_first,
        .heap_end = e->heap_end, .config = e->config, .rom = e->rom, .rom_release = e->rom_release,
        .write8 = e->write8, .copy_from_user = e->copy_from_user, .copy_to_user = e->copy_to_user,
        .services = e->services, .vram_hold = e->vram_hold ? vram_hold : NULL,
        .vram_release = e->vram_hold ? vram_release : NULL, .marker = e->marker ? g_marker : NULL,
        .agp_mode = e->agp_mode, .agp_marker = e->agp_marker ? g_agp_marker : NULL, .agp_fallback = e->agp_fallback};
    if (!hold.held) {   /* a new boot of the test: the window is reserved again */
        hold = (struct radeon_kms_vram_hold){.handle = -1};
        memset(&vc, 0, sizeof(vc));
    }
    radeon_kms_backend_configure(&host);
}

int rkb_selected(void) { return radeon_kms_backend_selected(); }
int rkb_attach(void)
{
    static const struct render3d_host host;
    return radeon_kms_backend()->attach(&service, &host, env->generation);
}
int rkb_drm_is_adapter(void) { return radeon_kms_backend()->drm == &linuxdrm_ciuki_driver; }
int rkb_layout(int query, unsigned width, unsigned height, unsigned format, unsigned levels, struct rkb_info *out)
{
    if (!registered) return -ENODEV;
    struct ciuki_w32_render3d_args a;
    memset(&a, 0, sizeof(a));
    a.kind = query ? CIUKI_DRM_QUERY : CIUKI_DRM_OPEN;
    a.width = width;
    a.height = height;
    a.format = format;
    a.levels = levels;
    struct ciuki_drm_info info;
    memset(&info, 0, sizeof(info));
    int r = registered->layout(registered->ctx, &service, &a, &info);
    if (!r && out) *out = (struct rkb_info){info.driver, info.chipset, info.width, info.height, info.color_bits,
                                            info.depth_bits, info.front, info.color_pitch};
    return r;
}
int rkb_reserve(void) { return radeon_kms_backend()->reserve(service.device); }
void rkb_unreserve(void) { radeon_kms_backend()->unreserve(service.device); }
int rkb_stop(void) { return radeon_kms_backend_stop(); }
void rkb_forget(void) { radeon_kms_backend_forget(); }
void *rkb_registered_device(void) { return registered ? (void *)registered->device : NULL; }
int rkb_registered(void) { return registered != NULL; }
int rkb_present_hook(void) { return registered && registered->present_bo != NULL; }
/* Round 7: the adapter's side of the owner's hooks, as adapter.c calls them:
 * ld_poll (the owner's poll), ld_present_bo (shape checked, then
 * present_bo with the client's layer file and lease) and a client's OPEN
 * layout. */
int rkb_attempt_retained(void) { return radeon_kms_backend_attempt_retained(); }
void radeon_kms_backend_reset_for_test(void);
void rkb_reset_boot(void) { radeon_kms_backend_reset_for_test(); }
int rkb_poll(void) { return registered && registered->poll ? registered->poll(registered->ctx) : 0; }
int rkb_present_bo(void *file, unsigned handle, unsigned offset, unsigned pitch, unsigned width, unsigned height,
                   unsigned cpp)
{
    const struct ciuki_drm_present r = {handle, offset, pitch, width, height, cpp};
    const struct ciuki_drm_info lease = {0};
    if (!registered || !registered->present_bo) return -ENOTTY;
    if ((cpp != 2 && cpp != 4) || !width || !height || width > 8192 || height > 8192 ||
        (uint64_t)pitch < (uint64_t)width * cpp) return -EINVAL;
    return registered->present_bo(registered->ctx, file, &r, &lease);
}
int rkb_window_layout(unsigned width, unsigned height, struct rkb_info *out)
{
    service.window_open = true;
    int r = rkb_layout(0, width, height, engine.fb.bpp, 24, out);
    service.window_open = false;
    return r;
}
/* fx-gpuhist round 25 (lead decision 2): the adapter's record holds the
 * object (adapter.c ld_present_bo: linuxdrm_bo_hold) and present_window_bo
 * copies from it; rkb_present_window holds and drops it around the call,
 * rkb_hold/rkb_put/rkb_present_window_frame let a test close the handle in
 * between. */
int rkb_hold(void *file, unsigned handle, void **frame)
{
    struct drm_gem_object *obj = NULL;
    int e = linuxdrm_bo_hold(file, handle, &obj);
    *frame = obj;
    return e;
}
void rkb_put(void *file, void *frame) { linuxdrm_bo_put(file, frame); }
unsigned rkb_holds(void)
{
    struct linuxdrm_stats st;
    linuxdrm_get_stats(NULL, &st);
    return st.bo_holds_ciuki;
}
int rkb_present_window_frame(void *file, void *frame, unsigned handle, unsigned offset, unsigned pitch, unsigned width,
                             unsigned height, unsigned cpp, const unsigned (*rect)[6], unsigned count)
{
    const struct ciuki_drm_present r = {handle, offset, pitch, width, height, cpp};
    const struct ciuki_drm_info lease = {.width = width, .height = height, .color_bits = cpp * 8u};
    if (!registered || !registered->present_window_bo) return -ENOTTY;
    return registered->present_window_bo(registered->ctx, file, frame, &r, &lease, &engine.fb,
                                         (const uint32_t (*)[6])rect, count);
}
int rkb_present_window(void *file, unsigned handle, unsigned offset, unsigned pitch, unsigned width, unsigned height,
                       unsigned cpp, const unsigned (*rect)[6], unsigned count)
{
    void *frame;
    if (!registered || !registered->present_window_bo) return -ENOTTY;
    int e = rkb_hold(file, handle, &frame);
    if (e) return e;
    e = rkb_present_window_frame(file, frame, handle, offset, pitch, width, height, cpp, rect, count);
    rkb_put(file, frame);
    return e;
}
void rkb_set_format(unsigned bpp, unsigned pitch, unsigned green_size)
{
    engine.fb.bpp = (uint8_t)bpp;
    engine.fb.pitch = pitch;
    engine.fb.green_size = (uint8_t)green_size;
    engine.fb.red_size = 5; engine.fb.blue_size = 5; engine.fb.blue_pos = 0; engine.fb.green_pos = 5;
    engine.fb.red_pos = green_size == 6 ? 11 : 10;
}
unsigned rkb_frame_mode(void) { return drm_frame_conversion(&engine.fb, false); }
unsigned rkb_pixel_0565_to_1555(unsigned pixel) { return drm_pixel_0565_to_1555((uint16_t)pixel); }
int rkb_present_window_convert(void *file, void *frame, unsigned handle, unsigned offset, unsigned pitch, unsigned width,
                               unsigned height, unsigned cpp, const unsigned (*rect)[6], unsigned count, unsigned mode)
{
    const struct ciuki_drm_present r = {handle, offset, pitch, width, height, cpp};
    const struct ciuki_drm_info lease = {.width = width, .height = height, .color_bits = cpp * 8u};
    if (!registered || !registered->present_window_convert) return -ENOTTY;
    return registered->present_window_convert(registered->ctx, file, frame, &r, &lease, &engine.fb,
                                              (const uint32_t (*)[6])rect, count, mode);
}
/* fx-gpuhist round 26 (lead decision 2): the adapter's linuxdrm_ciuki_convert_frame (linuxdrm/adapter.c) for this host
 * link, which carries the layer library and the framework (drm.c) but not the adapter (kms_owner.c registers with the
 * glue's own linuxdrm_ciuki_register): the same steps and bounds on the layer's real view of the object, then the
 * real drm_convert_copy. tests/host/linuxdrm_adapter_test.c tests the adapter's own. */
int linuxdrm_ciuki_convert_frame(struct linuxdrm_file *f, struct drm_gem_object *frame, const struct ciuki_drm_present *r,
                                 const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count, unsigned mode)
{
    if (!f || !r || !fb || !rect || !count || count > R3D_WINDOW_BOXES || r->cpp != 2 || !r->width || !r->height) return -EINVAL;
    /* each rectangle lies inside the record's plane (the destination is drm_convert_copy's check) */
    for (unsigned i = 0; i < count; i++)
        if (!rect[i][4] || !rect[i][5] || (uint64_t)rect[i][0] + rect[i][4] > r->width ||
            (uint64_t)rect[i][1] + rect[i][5] > r->height) return -EINVAL;
    struct linuxdrm_bo_view view;
    int e = frame ? linuxdrm_bo_vmap_object(f, frame, &view) : linuxdrm_bo_vmap(f, r->handle, &view);
    if (e) return e;
    uint64_t last = (uint64_t)r->offset + (uint64_t)(r->height - 1) * r->pitch + (uint64_t)r->width * r->cpp;
    e = last > view.bytes ? -EINVAL :
        drm_convert_copy(fb, (const volatile uint8_t *)view.pixels + r->offset, r->pitch, view.bytes - r->offset, rect,
                         count, mode);
    linuxdrm_bo_vunmap(f, &view);
    return e;
}
unsigned rkb_window_presents(void)
{
    struct radeon_kms_backend_stats st;
    radeon_kms_backend_get_stats(&st);
    return st.window_presents;
}
int rkb_service_lost(void) { return service.quarantined; }
int rkb_engine_quarantined(void) { return engine.quarantined; }
void rkb_engine_invalidate(void) { engine.active = false; }
void rkb_counts(struct rkb_counts *out) { *out = counts; }
void rkb_stats(struct rkb_stats *out)
{
    struct radeon_kms_backend_stats st;
    radeon_kms_backend_get_stats(&st);
    *out = (struct rkb_stats){st.configured, st.selected, st.loaded, st.lost, st.last_error, st.reason, st.marker, st.loads,
                              st.load_failures, st.unloads, st.layouts, st.presents, st.scanout_offers,
                              st.present_failures};
}
void rkb_detach(void) { if (service.backend) radeon_kms_backend()->detach(&service, service.device); }
/* fx-r300 c23 (design 21.37): the lease epoch the shared 3D core reads, the
 * guest stops that left the away provider's service alone, and whether the
 * glue's service is still admitted (a close would have ended it). */
void rkb_lease(unsigned *epoch, unsigned *kept_stops, int *admitted);
void rkb_lease(unsigned *epoch, unsigned *kept_stops, int *admitted)
{
    struct radeon_kms_backend_stats st;
    radeon_kms_backend_get_stats(&st);
    const struct render3d_backend *b = radeon_kms_backend();
    *epoch = b->lease_epoch ? b->lease_epoch(service.device) : 0;
    if (*epoch != st.lease_epoch) *epoch = 0xffffffffu;   /* the stats must say the same */
    *kept_stops = st.kept_stops;
    *admitted = service.admission;
}

/* ---- fx-r300 c21: provider mode (design 21.34) ---- */
static struct rkb_env provider_env;
void rkb_provide(const void *provider) { radeon_kms_backend_provide((const struct radeon_kms_backend_provider *)provider); }
int rkb_provider_attach(unsigned generation, unsigned width, unsigned height, unsigned bpp, unsigned device)
{
    provider_env = (struct rkb_env){.generation = generation, .width = width, .height = height, .pitch = width * bpp / 8,
                                    .bpp = bpp, .device = device};
    rkb_configure(&provider_env);   /* the glue's display: fbdev's generation after the attach */
    /* The KMS worker may take over after read-only native qualification
     * refused. No native engine, register mapping or VRAM grant is required
     * once this actual provider owns the graph. */
    const struct radeon_kms_backend_host nominee = {.generation = generation, .vendor = 0x1002, .device = device};
    radeon_kms_backend_configure(&nominee);
    if (!radeon_kms_backend_selected()) return -ENODEV;
    return rkb_attach();
}
int rkb_back_layout(int query, unsigned width, unsigned height, unsigned *back, unsigned *pitch)
{
    if (!registered) return -ENODEV;
    struct ciuki_w32_render3d_args a;
    memset(&a, 0, sizeof(a));
    a.kind = query ? CIUKI_DRM_QUERY : CIUKI_DRM_OPEN;
    a.width = width; a.height = height; a.format = provider_env.bpp; a.levels = 24;
    struct ciuki_drm_info info;
    memset(&info, 0, sizeof(info));
    int r = registered->layout(registered->ctx, &service, &a, &info);
    if (!r) { *back = info.back; *pitch = info.color_pitch; }
    if (!r && info.front) return -EPROTO;   /* a provider layout never names a front */
    return r;
}
/* c24 (design 21.42): CIUKI_DRM_BUFFERS through the owner's layout (the
 * request kind drm.c and the adapter pass), and the service's generation
 * moved as drm.c's carry moves it. */
int rkb_back_buffers(unsigned width, unsigned height, unsigned *back, unsigned *pitch);
int rkb_back_buffers(unsigned width, unsigned height, unsigned *back, unsigned *pitch)
{
    if (!registered) return -ENODEV;
    struct ciuki_w32_render3d_args a;
    memset(&a, 0, sizeof(a));
    a.kind = CIUKI_DRM_BUFFERS;
    a.width = width; a.height = height; a.format = 32; a.levels = 24;
    struct ciuki_drm_info info;
    memset(&info, 0, sizeof(info));
    int r = registered->layout(registered->ctx, &service, &a, &info);
    if (!r && !info.back) return -ENOENT;
    if (!r) { *back = info.back; *pitch = info.color_pitch; }
    return r;
}
void rkb_service_generation(unsigned generation);
void rkb_service_generation(unsigned generation) { service.generation = generation; }
int rkb_authenticate_hook(void) { return registered && registered->authenticate != NULL; }
/* fx-radeonops final round: the adapter's ld_close after the lease holder's
 * file was released (adapter.h client_closed), and the owner's back state. */
int rkb_client_closed(void)
{
    if (!registered || !registered->client_closed) return -ENOTTY;
    registered->client_closed(registered->ctx);
    return 0;
}
void rkb_backs_held(int *back, int *window)
{
    struct radeon_kms_backend_stats st;
    radeon_kms_backend_get_stats(&st);
    *back = st.back_held; *window = st.window_held;
}
int rkb_authenticate(void *file)
{
    return registered && registered->authenticate ? registered->authenticate(registered->ctx, file) : -ENOTTY;
}
int rkb_present_back(void *file, unsigned handle, unsigned pitch, unsigned width, unsigned height, unsigned cpp,
                     unsigned back)
{
    const struct ciuki_drm_present r = {handle, 0, pitch, width, height, cpp};
    const struct ciuki_drm_info lease = {.back = back, .width = width, .height = height};
    if (!registered || !registered->present_bo) return -ENOTTY;
    return registered->present_bo(registered->ctx, file, &r, &lease);
}
/* fx-r300 c22 (design 21.36), c24 (design 21.41): a window drawable's
 * client as fx-gpuhist round 24/25's drm.c and adapter reach the provider:
 * the owner's layout with the service's window_open set (drm.c sets it for
 * a drawable's OPEN), and the owner's present_window_bo with the object the
 * adapter holds for the client's PRESENT record (linuxdrm_bo_hold, dropped
 * after the call as the adapter drops it at the next record or the close). */
int rkb_provider_window_layout(int query, unsigned width, unsigned height, unsigned *back, unsigned *pitch)
{
    if (!registered) return -ENODEV;
    struct ciuki_w32_render3d_args a;
    memset(&a, 0, sizeof(a));
    a.kind = query ? CIUKI_DRM_QUERY : CIUKI_DRM_OPEN;
    a.width = width; a.height = height; a.format = 32; a.levels = 24;
    struct ciuki_drm_info info;
    memset(&info, 0, sizeof(info));
    service.window_open = true;
    int r = registered->layout(registered->ctx, &service, &a, &info);
    service.window_open = false;
    if (!r) { *back = info.back; *pitch = info.color_pitch; }
    if (!r && info.front) return -EPROTO;   /* a window's layout never names the screen */
    return r;
}
int rkb_provider_present_window(void *file, unsigned handle, unsigned pitch, unsigned width, unsigned height,
                                unsigned back, const unsigned (*rect)[6], unsigned count, int stale_screen)
{
    const struct ciuki_drm_present r = {handle, 0, pitch, width, height, 4};
    const struct ciuki_drm_info lease = {.back = back, .width = width, .height = height};
    struct fb_device screen = engine.fb;
    if (stale_screen) screen.generation++;
    if (!registered || !registered->present_window_bo) return -ENOTTY;
    void *frame = NULL;
    int e = rkb_hold(file, handle, &frame);
    if (e) return e;
    uint32_t q[32][6];
    for (unsigned i = 0; i < count && i < 32; i++) for (unsigned k = 0; k < 6; k++) q[i][k] = rect[i][k];
    e = registered->present_window_bo(registered->ctx, file, frame, &r, &lease, &screen,
                                      (const uint32_t (*)[6])q, count);
    rkb_put(file, frame);
    return e;
}
/* c24: the held-frame case directly (a NULL frame, a frame of another back). */
int rkb_provider_present_window_frame(void *file, void *frame, unsigned handle, unsigned pitch, unsigned width,
                                      unsigned height, unsigned back, const unsigned (*rect)[6], unsigned count)
{
    const struct ciuki_drm_present r = {handle, 0, pitch, width, height, 4};
    const struct ciuki_drm_info lease = {.back = back, .width = width, .height = height};
    uint32_t q[32][6];
    for (unsigned i = 0; i < count && i < 32; i++) for (unsigned k = 0; k < 6; k++) q[i][k] = rect[i][k];
    if (!registered || !registered->present_window_bo) return -ENOTTY;
    return registered->present_window_bo(registered->ctx, file, frame, &r, &lease, &engine.fb,
                                         (const uint32_t (*)[6])q, count);
}
/* c24: the display's frame after a mode set through the server (the
 * attached window of the same front: generation and size). */
void rkb_display_frame(unsigned generation, unsigned width, unsigned height);
void rkb_display_frame(unsigned generation, unsigned width, unsigned height)
{
    engine.fb.generation = generation; engine.fb.width = width; engine.fb.height = height;
}
void rkb_invalidation_stats(unsigned *invalidates, unsigned *stale_refusals);
void rkb_invalidation_stats(unsigned *invalidates, unsigned *stale_refusals)
{
    struct radeon_kms_backend_stats st;
    radeon_kms_backend_get_stats(&st);
    *invalidates = st.invalidates; *stale_refusals = st.stale_refusals;
}
/* c24: the service and the screen for radeon_kms_drm_e2e.c. */
struct render3d_service *rkb_service(void);
struct render3d_service *rkb_service(void) { return &service; }
const struct fb_device *rkb_screen(void);
const struct fb_device *rkb_screen(void) { return &engine.fb; }
void rkb_window_stats(unsigned *offers, unsigned *presents)
{
    struct radeon_kms_backend_stats st;
    radeon_kms_backend_get_stats(&st);
    *offers = st.window_offers; *presents = st.window_presents;
}
/* fx-r300 c22 (design 21.35): the display's frame generation after the
 * worker's resume attached a new front (fbdev_native_attach), and the
 * backend's away counters. */
void rkb_display_generation(unsigned generation) { engine.fb.generation = generation; }
void rkb_provider_away_stats(int *away, unsigned *aways, unsigned *resumes, unsigned *refusals)
{
    struct radeon_kms_backend_stats st;
    radeon_kms_backend_get_stats(&st);
    *away = st.away; *aways = st.aways; *resumes = st.resumes; *refusals = st.away_refusals;
}
void rkb_provider_stats(struct rkb_provider_stats *out)
{
    struct radeon_kms_backend_stats st;
    radeon_kms_backend_get_stats(&st);
    *out = (struct rkb_provider_stats){st.provider, st.back_offers, st.provider_presents, st.authentications,
                                       counts.closes, counts.sections, counts.section_open};
}
