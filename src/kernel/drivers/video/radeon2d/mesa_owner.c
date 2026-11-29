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
#include "../../../../../sdk/mesa/drivers/radeon/wire.h"
/* third_party/linux-dri1-drm/radeon/radeon_drm.h DRM_RADEON_IRQ_WAIT. */
#define RADEON_MESA_IRQ_WAIT 0x17u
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
/* fx-legacydrm round 5 (L.9): the asynchronous transport of the owner. */
static int queue(void *ctx, const uint32_t *w, unsigned n, const struct radeon_mesa_dma *d, unsigned nd)
{
    struct client *c = ctx;
    int e = live(c);
    if (!e) e = c->owner->transport.queue(c->owner->transport.ctx, w, n, d, nd);
    if (e) quarantine(c);
    return e;
}
static int ages(void *ctx, uint32_t *scratch, unsigned reg, uint32_t target)
{
    struct client *c = ctx;
    int e = live(c);
    if (!e) e = c->owner->transport.ages(c->owner->transport.ctx, scratch, reg, target);
    if (e) quarantine(c);
    return e;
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
/* fx-legacydrm round 5 (L.10): the console's scanout back after a flip
 * client's flip-back; also after a quarantine (generation still current),
 * so a failed client's close still gives the console its scanout. */
static int scanout_home(void *ctx)
{
    struct client *c = ctx;
    struct radeon_mesa_owner *o = c->owner;
    return o->scanout_home && o->generation == c->service->generation ? o->scanout_home(o->transport.ctx) : -EACCES;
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
    /* fx-legacydrm round 5 (L.10): a full-screen lease OPEN (drm.c
     * flip_lease) whose planes the CRTC can scan out flips (QUERY never);
     * flip_layout reads CRTC registers, so inside the section. */
    if (s->flip_lease && o->flip_layout && o->scanout_home && !o->flip_layout(o->transport.ctx, &config)) {
        config.flip = 1;
        c->config = config;
        i->flags = CIUKI_DRM_INFO_PAGE_FLIP;
    }
    e = o->initialize(o->transport.ctx, &config);
    if (e) { unsection(o); s->host.free(s->host.ctx, c); return e; }
    c->transport_live = 1;
    /* fx-legacydrm: GETPARAM IRQ_NR of the verifier is the line installed. */
    c->config.irq = o->irq <= 15 ? o->irq : 0;
    struct radeon_mesa_host h = {.ctx = c, .alloc = allocate, .free = deallocate, .submit = submit, .idle = idle,
                                 .gart_write = gart_write, .memory = memory,
                                 .gart_write_user = o->transport.gart_write_user ? gart_write_user : NULL,
                                 .scanout_home = c->config.flip ? scanout_home : NULL};
    if (o->transport.queue && o->transport.ages) { h.queue = queue; h.ages = ages; }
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
    /* fx-legacydrm round 5 (L.10, F4): the module's flip-back and the
     * console's scanout before the guards, the release and the heap's
     * return; also after a failed idle (the registers at least; the error
     * keeps everything). */
    int was_flipping = radeon_mesa_flipping(c->verifier);
    int flipped = radeon_mesa_flip_cleanup(c->verifier);
    /* fx-legacydrm round 6 (R5-6): scanout_home wrote the console's scanout
     * (also after a failure): captures and the pointer follow row 0 again. */
    if (was_flipping && c->owner->shown) c->owner->shown(c->owner->transport.ctx, 0, 0);
    if (!e) e = flipped;
    if (!e) e = c->owner->guards(c->owner->transport.ctx, &c->config);
    if (!e) e = c->owner->release(c->owner->transport.ctx);
    if (e) quarantine(c); /* the engine quarantine hides the cursor: inside the section */
    unsection(c->owner);
    if (e) return e; /* retain client, heap and transport */
    radeon_mesa_destroy(c->verifier);
    c->service->host.free(c->service->host.ctx, c);
    return 0;
}
/* fx-legacydrm round 5: IRQ_WAIT touches no engine state (the verifier's
 * handler on the scratch snapshot, the transport's sleep on its software
 * interrupt or polled ages): no presenter section, so a parked claim's CP
 * keeps running and the desktop presents meanwhile, as wait_vblank. */
static bool sectioned(unsigned command) { return command != RADEON_MESA_IRQ_WAIT; }
/* The results: the render3d arguments as before, and the module's SAREA
 * counters in the kernel's copy of the record header (wire.h), which
 * control_out copies back. */
static void results(struct ciuki_w32_render3d_args *a, struct cm_radeon_wire *w, const struct radeon_mesa_result *r)
{
    a->sequence_lo = r->scratch[0];
    a->sequence_hi = r->scratch[1];
    a->ordinal_lo = r->scratch[2];
    a->ordinal_hi = r->scratch[3];
    a->pitch = r->value;
    if (!w) return;
    w->argument[5] = r->sarea[0];
    w->argument[6] = r->sarea[1];
    w->argument[7] = r->sarea[2];
    w->argument[9] = CM_RADEON_REPLY_SAREA;
}
/* fx-legacydrm round 6 (R5-6): the plane a flipping client's last request
 * left on screen, told to the owner inside the section. */
static void shown(struct client *c)
{
    uint32_t offset, frame;
    if (c->owner->shown && radeon_mesa_shown(c->verifier, &offset, &frame))
        c->owner->shown(c->owner->transport.ctx, offset, frame);
}
static int control(void *ctx, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    struct client *c = ctx;
    if (a->format) return -EINVAL;
    struct radeon_mesa_result r;
    bool locked = sectioned(a->resource);
    int e = locked ? section(c->owner) : 0;
    if (e) return e;
    e = radeon_mesa_control(c->verifier, a->resource, data, bytes, &r);
    if (locked) shown(c);
    if (locked) unsection(c->owner);
    if (e) return e;
    results(a, bytes >= sizeof(struct cm_radeon_wire) ? data : NULL, &r);
    return 0;
}

/* fx-q3cpu round 5: CONTROL_REF (ciuki_drm_ioctl_ref) in the calling thread. */
static int control_ref(void *ctx, struct ciuki_w32_render3d_args *a, const struct drm_control_ref *ref)
{
    struct client *c = ctx;
    if (a->format || a->bytes != sizeof(ref->ioctl)) return -EINVAL;
    struct radeon_mesa_user user = {ref->user->ctx, ref->user->read};
    struct radeon_mesa_result r;
    bool locked = sectioned(a->resource);
    int e = locked ? section(c->owner) : 0;
    if (e) return e;
    e = radeon_mesa_control_ref(c->verifier, a->resource, ref->argument, ref->argument_bytes,
                                ref->ioctl.data_address, ref->ioctl.data_bytes, &user, &r);
    if (locked) shown(c);
    if (locked) unsection(c->owner);
    if (e) return e;
    results(a, ref->argument_bytes == sizeof(struct cm_radeon_wire) ? ref->argument : NULL, &r);
    return 0;
}
/* Linux drm_ioctl's out_size: the record header (the radeon wire's
 * arguments carry the SAREA counters back, wire.h). */
static uint32_t control_out(uint32_t command, const void *record, uint32_t bytes)
{
    (void)command;
    return record && bytes >= sizeof(struct cm_radeon_wire) ? (uint32_t)sizeof(struct cm_radeon_wire) : 0u;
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
/* fx-gpuhist round 26 (lead decision 2): the conversion inside the copy. The client's colour plane is RGB565; a 16 bpp desktop
 * that is X1R5G5B5 (user32 reports it as 16 bpp, the framebuffer's bpp may read 15) gets the frame converted by the copy, as the
 * X server's pixman composite does before the scanout is written. Linux v4.4 radeon_state.c radeon_cp_dispatch_swap only blits
 * (one format). The X server never lets the CPU read a surface the engine may still write: xorg-server 1.7.7 exa/exa.c
 * ExaDoPrepareAccess -> exaWaitSync (third_party/xorg-server-headers/src/exa.c:338), and xf86-video-ati 6.14.6 src/radeon_exa_funcs.c
 * installs RADEONSync as the EXA WaitMarker (809). The plane is read through the owner's bounded heap accessor (transport.memory,
 * mesa_platform.c memory: it waits for the CP and the engine, wait_idle, before every access and loses the owner on a timeout,
 * the client's memory() quarantines on any error, as a failed swap would), row by row into this staging buffer, and
 * drm_convert_copy converts each staged run to the scanout: each plane pixel read once, the screen never read, no CP packet
 * emitted. The presenter serialises the owner's sections, so one static buffer is enough. -EOPNOTSUPP before any access without
 * a linear scanout mapping. */
#define RADEON_STAGE 1024u
static uint16_t convert_stage[RADEON_STAGE];
static unsigned convert_mode(const struct radeon_mesa_config *k, const struct fb_device *fb)
{
    if (!fb || k->color_bits != 16 || (fb->bpp != 16 && fb->bpp != 15)) return DRM_CONVERT_NONE;
    if (fb->red_size != 5 || fb->green_size != 5 || fb->blue_size != 5 || fb->red_pos != 10 || fb->green_pos != 5 || fb->blue_pos)
        return DRM_CONVERT_NONE;
    return drm_frame_conversion(fb, false);
}
static int convert_rects(struct client *c, const struct fb_device *fb, uint32_t plane, const uint32_t (*rect)[6], unsigned count,
                         unsigned mode)
{
    int e = 0;
    for (unsigned i = 0; !e && i < count; i++) {
        const uint32_t *r = rect[i];
        for (uint32_t y = 0; !e && y < r[5]; y++)
            for (uint32_t x = 0; !e && x < r[4];) {
                uint32_t n = r[4] - x;
                if (n > RADEON_STAGE) n = RADEON_STAGE;
                e = memory(c, plane + (r[1] + y) * c->config.color_pitch + (r[0] + x) * 2u, convert_stage, n * 2u, 0);
                if (!e) {
                    const uint32_t one[1][6] = {{0, 0, r[2] + x, r[3] + y, n, 1}};
                    e = drm_convert_copy(fb, convert_stage, sizeof(convert_stage), sizeof(convert_stage), one, 1, mode);
                }
                x += n;
            }
    }
    return e;
}
static int present(void *ctx, const struct fb_device *fb)
{
    struct client *c = ctx;
    const struct radeon_mesa_config *k = &c->config;
    /* The leased scanout is VRAM offset 0 (the owner refuses a non-zero
     * CRTC_OFFSET); the original swap blits with 64-byte pitch units. */
    unsigned mode = convert_mode(k, fb);
    if (!fb || fb->generation != c->owner->generation || (fb->bpp != k->color_bits && !mode) || fb->width < k->width ||
        fb->height < k->height || (!mode && (fb->pitch & 63u))) return -EACCES;
    /* fx-legacydrm round 5 (L.10): a flipping client presents by flipping. */
    if (radeon_mesa_flipping(c->verifier)) return -EINVAL;
    if (mode && (!fb->mapped || fb->windowed)) return -EOPNOTSUPP;   /* round 26: before any access */
    int e = section(c->owner);
    if (e) return e;
    e = idle(c);
    if (!e) e = c->owner->guards(c->owner->transport.ctx, k);
    if (e) { quarantine(c); unsection(c->owner); return e; }
    /* A refused geometry stays a refusal; submission faults quarantine. */
    if (mode) {
        const uint32_t whole[1][6] = {{0, 0, 0, 0, k->width, k->height}};
        e = convert_rects(c, fb, k->front, whole, 1, mode);   /* round 26: the converting copy, no swap */
    } else
        e = radeon_mesa_present(c->verifier, 0, fb->pitch);
    unsection(c->owner);
    return e;
}
/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (drm.c drm_present_window; boxes placed and clipped by
 * core/display_drawable.c): as present, the leased scanout at VRAM offset 0
 * checked first, then inside one section the engine proven idle and the
 * guards checked, then one original-swap blit per visible box of the named
 * plane (radeon_mesa_present_rects, Linux v4.4 radeon_state.c
 * radeon_cp_dispatch_swap per cliprect). On the asynchronous transport it
 * returns once its frame has written the scanout (R3D_WINDOW_RELEASE: the
 * desktop draws with the CPU next; ASYNC and REPAINT need nothing else,
 * FRONT is intact). No box: the idle proof alone. A refused plane, box set,
 * screen or geometry touched nothing and fails that request alone (round 23
 * decision 4); an idle or guard failure quarantines as in present, and a
 * submission fault quarantines in the transport's own submit/queue. */
_Static_assert(RADEON_MESA_WINDOW_RECTS >= R3D_WINDOW_BOXES, "one blit per box");
static int present_window(void *ctx, const struct fb_device *fb, uint32_t plane, const struct render3d_window *w)
{
    struct client *c = ctx;
    const struct radeon_mesa_config *k = &c->config;
    if (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK) return -EINVAL;
    if (!fb || drm_window_boxes_check(w, fb, k->width, k->height)) return -EINVAL;
    unsigned mode = convert_mode(k, fb);
    if (fb->generation != c->owner->generation || (fb->bpp != k->color_bits && !mode) || (!mode && (fb->pitch & 63u))) return -EACCES;
    if (radeon_mesa_flipping(c->verifier)) return -EINVAL;
    if (mode && (!fb->mapped || fb->windowed)) return -EOPNOTSUPP;   /* round 26: before any access */
    int e = section(c->owner);
    if (e) return e;
    e = idle(c);
    if (!e) e = c->owner->guards(c->owner->transport.ctx, k);
    if (e) { quarantine(c); unsection(c->owner); return e; }
    uint32_t rect[R3D_WINDOW_BOXES][6];
    unsigned count = drm_window_rects(w, rect);
    if (mode)   /* round 26: the converting copy instead of the blits; no box: the idle proof above alone */
        e = count ? convert_rects(c, fb, plane == CIUKI_DRM_BACK ? k->back : k->front, rect, count, mode) : 0;
    else
        e = radeon_mesa_present_rects(c->verifier, 0, fb->pitch, plane == CIUKI_DRM_BACK ? k->back : k->front, rect, count);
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
/* fx-legacydrm round 5 (L.8.1): the display worker's maintenance of a
 * parked claim (drm_reap, under the service reservation). */
static int poll(void *ctx)
{
    struct client *c = ctx;
    return c && c->owner->poll ? c->owner->poll(c->owner->transport.ctx) : 0;
}
/* fx-legacydrm round 5 (lead decision R4-1 (b)): CIUKI_DRM_AGES, the
 * hardware's SCRATCH_REG0-3 as Mesa reads GUI_SCRATCH_REG3 (its BO ages)
 * from the register map in Linux; no section, no wait. A synchronous
 * transport has no ages of its own: the replies carry them. */
static int ages_op(void *ctx, struct ciuki_drm_ages *g)
{
    struct client *c = ctx;
    if (!c || !c->owner->transport.ages) return -EOPNOTSUPP;
    uint32_t scratch[4];
    int e = live(c);
    if (!e) e = c->owner->transport.ages(c->owner->transport.ctx, scratch, RADEON_MESA_NO_WAIT, 0);
    if (e) return e;
    g->count = 4;
    for (unsigned i = 0; i < 4; i++) g->age[i] = scratch[i];
    return 0;
}
const struct drm_driver radeon_mesa_drm_driver = {RADEON_MESA_DRIVER_ID, open_device, close_device, control, transfer,
                                                  present, NULL, poll, present_window /* fx-glwindow; fx-gpuhist round 24 */,
                                                  control_ref, control_out,
                                                  wait_vblank, ages_op};
