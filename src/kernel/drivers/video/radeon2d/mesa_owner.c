/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 (G5): shared DRM dispatcher registration for the existing Radeon
 * owner. Each client gets the original Linux v4.4 radeon verifier over a
 * private layout in the owner's exclusive VRAM heap; the owner's CP
 * transport replays only completed staging. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "radeon3d.h"
#include "mesa_owner.h"
#include "../drm/drm.h"
#include "../drm/dri1_irq.h"
struct client {
    struct render3d_service *service;
    struct radeon_mesa_owner *owner;
    struct radeon_mesa_config config;
    struct radeon_mesa *verifier;
    int transport_live;
};
static void *allocate(void *ctx, size_t n) { struct client *c = ctx; return c->service->host.alloc(c->service->host.ctx, n); }
static void deallocate(void *ctx, void *p) { struct client *c = ctx; c->service->host.free(c->service->host.ctx, p); }
static void quarantine(struct client *c)
{
    c->owner->ready = 0;
    c->service->admission = false;
    c->service->quarantined = true;
    if (c->service->backend->quarantine) c->service->backend->quarantine(c->service->device);
}
static int live(struct client *c)
{
    struct radeon_mesa_owner *o = c->owner;
    return o->ready && o->generation == c->service->generation ? 0 : -EACCES;
}
static int submit(void *ctx, const uint32_t *w, unsigned n, const struct radeon_mesa_dma *d, unsigned nd)
{
    struct client *c = ctx;
    int e = live(c);
    if (!e) e = c->owner->transport.submit(c->owner->transport.ctx, w, n, d, nd);
    if (e) quarantine(c);
    return e;
}
static int idle(void *ctx)
{
    struct client *c = ctx;
    int e = c->owner->transport.idle(c->owner->transport.ctx);
    if (e) quarantine(c);
    return e;
}
static int gart_write(void *ctx, uint32_t at, const void *data, uint32_t bytes)
{
    struct client *c = ctx;
    int e = live(c);
    if (!e) e = c->owner->transport.gart_write(c->owner->transport.ctx, at, data, bytes);
    if (e) quarantine(c);
    return e;
}
/* fx-q3cpu round 6: the one-copy GART write; a caller range that cannot
 * be read is the caller's error (-EFAULT), not a device fault. */
static int gart_write_user(void *ctx, uint32_t at, const struct radeon_mesa_user *user, uint32_t address, uint32_t bytes)
{
    struct client *c = ctx;
    int e = live(c);
    if (!e) e = c->owner->transport.gart_write_user(c->owner->transport.ctx, at, user, address, bytes);
    if (e && e != -EFAULT) quarantine(c);
    return e;
}
static int memory(void *ctx, uint32_t at, void *data, uint32_t bytes, int write)
{
    struct client *c = ctx;
    int e = c->owner->transport.memory(c->owner->transport.ctx, at, data, bytes, write);
    if (e) quarantine(c);
    return e;
}
/* mesalock (docs/validation/mesalock.md): each DRM operation that reaches
 * the engine is one presenter 3D section of the owner. A refused section
 * touched nothing and is returned as is, without quarantine; errors inside
 * it keep their meaning. */
static int section(struct radeon_mesa_owner *o) { return o->enter ? o->enter(o->transport.ctx) : 0; }
static void unsection(struct radeon_mesa_owner *o) { if (o->leave) o->leave(o->transport.ctx); }
static uint32_t page(uint32_t n) { return (n + 4095u) & ~4095u; }
static int open_device(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i,
                       void **out)
{
    struct radeon3d_device *d = s->device;
    struct radeon_mesa_owner *o = d ? d->mesa_owner : NULL;
    if (!o || !o->ready || o->generation != s->generation || !o->transport.submit || !o->transport.idle ||
        !o->transport.gart_write || !o->transport.memory || !o->initialize || !o->guards || !o->release ||
        (a->format != 16 && a->format != 32) || (a->levels != 16 && a->levels != 24) ||
        !a->width || !a->height || a->width > 2048 || a->height > 2048 ||
        s->heap_first >= s->heap_end || (s->heap_first & 4095u) || (s->heap_end & 4095u) ||
        !d->engine || (d->engine->fb.pitch & 63u)) return -EOPNOTSUPP; /* PRESENT pitch units */
    /* The shared device adapter addresses the first 32 MiB of VRAM. */
    uint32_t end = s->heap_end > RADEON_MESA_VRAM_LIMIT ? RADEON_MESA_VRAM_LIMIT : s->heap_end;
    if (s->heap_first >= end) return -ENOMEM;
    struct radeon_mesa_config config = {.chip = o->chip, .width = a->width, .height = a->height,
        .color_bits = a->format, .depth_bits = a->levels, .heap_first = s->heap_first, .heap_bytes = end - s->heap_first};
    /* Radeon pitch/offset words count 64-byte pitch units and 1 KiB offsets. */
    config.color_pitch = (a->width * (a->format / 8) + 63u) & ~63u;
    config.depth_pitch = (a->width * (a->levels == 16 ? 2u : 4u) + 63u) & ~63u;
    uint32_t rows = (a->height + 15u) & ~15u, color = page(config.color_pitch * rows), depth = page(config.depth_pitch * rows);
    config.front = s->heap_first + 4096;
    config.back = config.front + color + 8192;
    config.depth = config.back + color + 8192;
    config.texture = config.depth + depth + 8192;
    if (config.texture + 4096 >= end) return -ENOMEM;
    config.texture_bytes = (end - config.texture - 4096) & ~4095u;
    if (config.texture_bytes < 1024u * 1024u) return -ENOMEM;
    *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = RADEON_MESA_DRIVER_ID, .chipset = o->chip.pci_id,
        .generation = s->generation, .width = a->width, .height = a->height, .color_bits = a->format,
        .depth_bits = a->levels, .heap_first = config.heap_first, .heap_bytes = config.heap_bytes,
        .front = config.front, .back = config.back, .depth = config.depth, .color_pitch = config.color_pitch,
        .depth_pitch = config.depth_pitch, .texture = config.texture, .texture_bytes = config.texture_bytes,
        .aperture_pitch = a->width * 4u};
    if (a->kind == CIUKI_DRM_QUERY) { *out = NULL; return 0; }
    struct client *c = s->host.alloc(s->host.ctx, sizeof(*c));
    if (!c) return -ENOMEM;
    *c = (struct client){.service = s, .owner = o, .config = config};
    int e = section(o);
    if (e) { s->host.free(s->host.ctx, c); return e; }
    e = o->initialize(o->transport.ctx, &config);
    if (e) { unsection(o); s->host.free(s->host.ctx, c); return e; }
    c->transport_live = 1;
    /* fx-legacydrm: GETPARAM IRQ_NR of the verifier is the line installed. */
    c->config.irq = o->irq <= 15 ? o->irq : 0;
    struct radeon_mesa_host h = {.ctx = c, .alloc = allocate, .free = deallocate, .submit = submit, .idle = idle,
                                 .gart_write = gart_write, .memory = memory,
                                 .gart_write_user = o->transport.gart_write_user ? gart_write_user : NULL};
    c->verifier = radeon_mesa_create(&h, &c->config);
    if (!c->verifier) {
        int lost = o->release(o->transport.ctx);
        if (lost) quarantine(c); /* retains the transport; the cursor hide stays in the section */
        unsection(o);
        if (!lost) s->host.free(s->host.ctx, c);
        return -ENOMEM;
    }
    unsection(o);
    *out = c;
    return 0;
}
static int close_device(void *ctx)
{
    struct client *c = ctx;
    if (!c) return 0;
    if (c->service->busy || c->service->queued) return -EBUSY;
    int e = section(c->owner);
    if (e) return e; /* refused: client, heap and transport untouched */
    e = idle(c);
    if (!e) e = c->owner->guards(c->owner->transport.ctx, &c->config);
    if (!e) e = c->owner->release(c->owner->transport.ctx);
    if (e) quarantine(c); /* the engine quarantine hides the cursor: inside the section */
    unsection(c->owner);
    if (e) return e; /* retain client, heap and transport */
    radeon_mesa_destroy(c->verifier);
    c->service->host.free(c->service->host.ctx, c);
    return 0;
}
static int control(void *ctx, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct client *c = ctx;
    if (a->format) return -EINVAL;
    struct radeon_mesa_result r;
    int e = section(c->owner);
    if (e) return e;
    e = radeon_mesa_control(c->verifier, a->resource, data, bytes, &r);
    unsection(c->owner);
    if (e) return e;
    a->sequence_lo = r.scratch[0];
    a->sequence_hi = r.scratch[1];
    a->ordinal_lo = r.scratch[2];
    a->ordinal_hi = r.scratch[3];
    a->pitch = r.value;
    return 0;
}

/* fx-q3cpu round 5: CONTROL_REF (ciuki_drm_ioctl_ref) in the calling thread. */
static int control_ref(void *ctx, struct ciuki_w32_render3d_args *a, const struct drm_control_ref *ref)
{
    struct client *c = ctx;
    if (a->format || a->bytes != sizeof(ref->ioctl)) return -EINVAL;
    struct radeon_mesa_user user = {ref->user->ctx, ref->user->read};
    struct radeon_mesa_result r;
    int e = section(c->owner);
    if (e) return e;
    e = radeon_mesa_control_ref(c->verifier, a->resource, ref->argument, ref->argument_bytes,
                                ref->ioctl.data_address, ref->ioctl.data_bytes, &user, &r);
    unsection(c->owner);
    if (e) return e;
    a->sequence_lo = r.scratch[0];
    a->sequence_hi = r.scratch[1];
    a->ordinal_lo = r.scratch[2];
    a->ordinal_hi = r.scratch[3];
    a->pitch = r.value;
    return 0;
}
static int transfer(void *ctx, uint32_t plane, uint32_t at, void *data, uint32_t bytes, bool write)
{
    struct client *c = ctx;
    int e = section(c->owner);
    if (e) return e;
    e = radeon_mesa_transfer(c->verifier, plane, at, data, bytes, write);
    unsection(c->owner);
    return e;
}
static int present(void *ctx, const struct fb_device *fb)
{
    struct client *c = ctx;
    const struct radeon_mesa_config *k = &c->config;
    /* The leased scanout is VRAM offset 0 (the owner refuses a non-zero
     * CRTC_OFFSET); the original swap blits with 64-byte pitch units. */
    if (!fb || fb->generation != c->owner->generation || fb->bpp != k->color_bits || fb->width < k->width ||
        fb->height < k->height || (fb->pitch & 63u)) return -EACCES;
    int e = section(c->owner);
    if (e) return e;
    e = idle(c);
    if (!e) e = c->owner->guards(c->owner->transport.ctx, k);
    if (e) { quarantine(c); unsection(c->owner); return e; }
    /* A refused geometry stays a refusal; submission faults quarantine. */
    e = radeon_mesa_present(c->verifier, 0, fb->pitch);
    unsection(c->owner);
    return e;
}
/* fx-legacydrm: DRM_IOCTL_WAIT_VBLANK (drm.h wait_vblank) on the module's
 * installed interrupt, in the calling thread without the service
 * reservation; the client is pinned by the dispatcher's user reference. */
static int wait_vblank(void *ctx, struct ciuki_drm_wait_vblank *w)
{
    struct client *c = ctx;
    if (!c || !c->owner->wait_vblank || !c->config.irq) return -EOPNOTSUPP;
    struct dri1_wait_vblank v = {w->type, w->sequence, 0, 0};
    int e = c->owner->wait_vblank(c->owner->transport.ctx, &v);
    *w = (struct ciuki_drm_wait_vblank){v.type, v.sequence, v.tval_sec, v.tval_usec};
    return e;
}
const struct drm_driver radeon_mesa_drm_driver = {RADEON_MESA_DRIVER_ID, open_device, close_device, control, transfer,
                                                  present, NULL, NULL,NULL /* fx-glwindow present_window */,
                                                  control_ref, NULL /* results travel in the arguments */,
                                                  wait_vblank};
