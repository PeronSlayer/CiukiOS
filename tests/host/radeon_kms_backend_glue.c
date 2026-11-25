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
int linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *o)
{
    if (!o || !o->service || !o->layout) return -EINVAL;
    if (registered && registered != o) return -EBUSY;
    registered = o;
    counts.registers++;
    return 0;
}
void linuxdrm_ciuki_unregister(const struct linuxdrm_ciuki_owner *o) { if (registered == o) registered = NULL; }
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

/* ---- radeon2d's engine over the model ----------------------------------------- */
static uint32_t io_read(void *ctx, uint32_t reg) { (void)ctx; return env->read(env->ctx, reg); }
static void io_write(void *ctx, uint32_t reg, uint32_t value) { (void)ctx; env->write(env->ctx, reg, value); }

void rkb_configure(const struct rkb_env *e)
{
    env = e;
    memset(&engine, 0, sizeof(engine));
    memset(&counts, 0, sizeof(counts));
    engine.io = (struct radeon_io){.ctx = NULL, .read = io_read, .write = io_write};
    engine.fb = (struct fb_device){.width = e->width, .height = e->height, .pitch = e->pitch, .bpp = (uint8_t)e->bpp,
                                   .mapped = e->scanout, .present = true, .generation = e->generation};
    engine.active = true;
    engine.cpu_safe = true;
    const struct radeon_kms_backend_host host = {
        .ctx = e->ctx, .engine = &engine, .generation = e->generation, .vendor = 0x1002, .device = e->device,
        .irq = e->irq, .aperture_base = e->aperture_base, .aperture_bytes = e->aperture_bytes,
        .register_base = e->register_base, .aperture_window = e->aperture_window,
        .register_window = e->register_window, .register_bytes = e->register_bytes, .heap_first = e->heap_first,
        .heap_end = e->heap_end, .config = e->config, .rom = e->rom, .rom_release = e->rom_release,
        .write8 = e->write8, .copy_from_user = e->copy_from_user, .copy_to_user = e->copy_to_user,
        .services = e->services};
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
                                            info.depth_bits};
    return r;
}
int rkb_reserve(void) { return radeon_kms_backend()->reserve(service.device); }
void rkb_unreserve(void) { radeon_kms_backend()->unreserve(service.device); }
int rkb_stop(void) { return radeon_kms_backend_stop(); }
void rkb_forget(void) { radeon_kms_backend_forget(); }
void *rkb_registered_device(void) { return registered ? (void *)registered->device : NULL; }
int rkb_registered(void) { return registered != NULL; }
int rkb_present_hook(void) { return registered && registered->present_bo != NULL; }
int rkb_service_lost(void) { return service.quarantined; }
int rkb_engine_quarantined(void) { return engine.quarantined; }
void rkb_engine_invalidate(void) { engine.active = false; }
void rkb_counts(struct rkb_counts *out) { *out = counts; }
void rkb_stats(struct rkb_stats *out)
{
    struct radeon_kms_backend_stats st;
    radeon_kms_backend_get_stats(&st);
    *out = (struct rkb_stats){st.configured, st.selected, st.loaded, st.lost, st.last_error, st.reason, st.loads,
                              st.load_failures, st.unloads, st.layouts, st.presents};
}
void rkb_detach(void) { if (service.backend) radeon_kms_backend()->detach(&service, service.device); }
