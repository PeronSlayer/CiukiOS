/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 2: DRM driver id 15 of the shared dispatcher on the intel2d
 * owner (i915_drm.h). It is the kernel side of the copied wire of
 * sdk/mesa/drivers/i915 (wire.h): every request is a CIUKI_DRM_CONTROL_REF
 * whose resource is the Linux ioctl number and whose argument is libdrm's
 * own record, run through the Linux v6.1.100 i915 port with drm_ioctl
 * semantics (drm_ioctl.c 770-890: i915_port_ioctl, i915_port_ioctl_out);
 * the private INTEL_I915_SWAP presents the client's back buffer.
 * Lifetime: OPEN = owner begin (engine hand-over, lease) + i915_port_create
 * + i915_port_open; CLOSE = i915_port_close + i915_port_destroy + owner end
 * (take-back). Every operation that reaches the engine runs inside one
 * owner section. A refused section touched nothing. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "../render3d.h"
#include "../drm/drm.h"
#include "i915_drm.h"

_Static_assert(sizeof(struct intel_i915_swap) == 24, "sdk/mesa/drivers/i915/wire.h struct cm_i915_swap");

struct client {
    struct render3d_service *service;
    struct intel_i915_owner *owner;
    struct i915_port *port;
    struct i915_port_file *file;
    struct intel_i915_scanout scan;
    uint32_t width, height, cpp;
    bool ended;                                         /* the owner's end ran (a failed close retains the client) */
};

static void quarantine(struct client *c)
{
    c->owner->ready = 0;
    c->service->admission = false;
    c->service->quarantined = true;
    if (c->service->backend && c->service->backend->quarantine) c->service->backend->quarantine(c->service->device);
}
static int section(struct intel_i915_owner *o) { return o->enter ? o->enter(o->ctx) : 0; }
static void unsection(struct intel_i915_owner *o) { if (o->leave) o->leave(o->ctx); }

/* A port that could not be torn down (destroy refused or the lease lost
 * beneath it): software state only. i915_port.h: a live engine keeps
 * everything, a lost lease releases the software state without touching
 * the hardware (abandon). */
static void strand(struct client *c, int destroy_error)
{
    if (destroy_error == -ENODEV && c->port) (void)i915_port_abandon(c->port);
    c->port = NULL;
    quarantine(c);
}

static int open_device(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i,
                       void **out)
{
    struct intel_i915_owner *o = s->device;
    if (!o || !o->ready || o->generation != s->generation || !o->io || !o->begin || !o->end ||
        (a->format != 16 && a->format != 32) || (a->levels != 16 && a->levels != 24) ||
        !a->width || !a->height || a->width > 2048 || a->height > 2048) return -EOPNOTSUPP;
    uint32_t cpp = a->format / 8u, zcpp = a->levels == 16 ? 2u : 4u;
    /* The DRI2 buffers are GEM objects of the client (the SDK creates them
     * with these pitches); the heap is the owner's window. */
    *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = INTEL_I915_DRIVER_ID, .chipset = o->pci_device,
        .generation = s->generation, .width = a->width, .height = a->height, .color_bits = a->format,
        .depth_bits = a->levels, .heap_first = s->heap_first,
        .heap_bytes = s->heap_end > s->heap_first ? s->heap_end - s->heap_first : 0,
        .color_pitch = (a->width * cpp + 63u) & ~63u, .depth_pitch = (a->width * zcpp + 63u) & ~63u,
        .aperture_pitch = a->width * 4u};
    if (a->kind == CIUKI_DRM_QUERY) { *out = NULL; return 0; }
    struct client *c = s->host.alloc(s->host.ctx, sizeof(*c));
    if (!c) return -ENOMEM;
    memset(c, 0, sizeof(*c));
    c->service = s;
    c->owner = o;
    c->width = a->width;
    c->height = a->height;
    c->cpp = cpp;
    int e = section(o);
    if (e) { s->host.free(s->host.ctx, c); return e; }
    struct i915_port_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    e = o->begin(o->ctx, &cfg, &c->scan);
    if (e) { unsection(o); s->host.free(s->host.ctx, c); return e; }
    int lost = 0;
    if (!c->scan.cpu || c->scan.cpp != cpp || c->scan.width < a->width || c->scan.height < a->height ||
        c->scan.pitch < c->scan.width * cpp) e = -EOPNOTSUPP;
    if (!e) e = i915_port_create(o->io, &cfg, &c->port);
    if (!e) {
        e = i915_port_open(c->port, 0, &c->file);
        if (e) {
            int d = i915_port_destroy(c->port);
            if (d == -EBUSY || d == -ENODEV) { strand(c, d); lost = 1; }
            else lost = d != 0;
            c->port = NULL;
        }
    }
    unsection(o);
    if (e) {
        if (o->end(o->ctx, lost) || lost) quarantine(c);
        s->host.free(s->host.ctx, c);
        return e;
    }
    *out = c;
    return 0;
}

static int close_device(void *ctx)
{
    struct client *c = ctx;
    if (!c) return 0;
    if (c->service->busy || c->service->queued) return -EBUSY;
    if (!c->ended) {
        int e = section(c->owner);
        if (e) return e;                                /* refused: the port stays open, untouched */
        if (c->file) { (void)i915_port_close(c->file); c->file = NULL; }
        int d = c->port ? i915_port_destroy(c->port) : 0;
        unsection(c->owner);
        if (d == -EBUSY) return -EBUSY;                 /* not proven idle: kept, the next close retries */
        if (d == -ENODEV) strand(c, d);
        c->port = NULL;
        c->ended = true;
        int lost = d != 0;
        /* The client is retained after a failure; a later close frees it
         * without calling the owner again. */
        if (c->owner->end(c->owner->ctx, lost) || lost) { quarantine(c); return -EIO; }
    }
    c->service->host.free(c->service->host.ctx, c);
    return 0;
}

/* The caller's memory: the transport's copy routines (32-bit addresses). */
struct user_bridge { const struct drm_user_copy *user; };
static int bridge_read(void *ctx, void *dst, uint64_t address, uint32_t bytes)
{
    const struct user_bridge *b = ctx;
    if (address > UINT32_MAX || (uint64_t)address + bytes > (uint64_t)UINT32_MAX + 1u) return -EFAULT;
    return b->user->read(b->user->ctx, dst, (uint32_t)address, bytes);
}
static int bridge_write(void *ctx, uint64_t address, const void *src, uint32_t bytes)
{
    const struct user_bridge *b = ctx;
    if (!b->user->write || address > UINT32_MAX || (uint64_t)address + bytes > (uint64_t)UINT32_MAX + 1u) return -EFAULT;
    return b->user->write(b->user->ctx, (uint32_t)address, src, bytes);
}

/* INTEL_I915_SWAP: the port's PREAD (i915_gem_pread_ioctl: it waits for the
 * object's rendering, then copies its pages) writes the back buffer's rows
 * straight into the leased scanout; this "user" accepts only addresses
 * inside the scanout's visible rows. */
struct scan_sink { const struct intel_i915_scanout *scan; };
static int sink_read(void *ctx, void *dst, uint64_t address, uint32_t bytes)
{
    (void)ctx; (void)dst; (void)address; (void)bytes;
    return -EFAULT;
}
static int sink_write(void *ctx, uint64_t address, const void *src, uint32_t bytes)
{
    const struct scan_sink *k = ctx;
    uintptr_t first = (uintptr_t)k->scan->cpu, end = first + (uintptr_t)k->scan->pitch * k->scan->height;
    if (address < first || address > end || bytes > end - (uintptr_t)address) return -EFAULT;
    memcpy((void *)(uintptr_t)address, src, bytes);
    return 0;
}
static int swap(struct client *c, const void *argument, uint32_t bytes)
{
    struct intel_i915_swap s;
    if (bytes != sizeof(s)) return -EINVAL;
    memcpy(&s, argument, sizeof(s));
    const struct intel_i915_scanout *k = &c->scan;
    if (!s.width || !s.height || s.width > c->width || s.height > c->height || s.cpp != c->cpp ||
        s.width > k->width || s.height > k->height || (uint64_t)s.width * s.cpp > s.pitch) return -EINVAL;
    struct scan_sink sink = {k};
    const struct i915_port_user user = {&sink, sink_read, sink_write};
    uint32_t row = s.width * s.cpp;
    /* One PREAD when the rows coincide (a full-width drawable), else one
     * per row. */
    bool whole = s.pitch == k->pitch && s.width == k->width;
    for (uint32_t y = 0; y < s.height; y++) {
        uint64_t bytes = whole ? (uint64_t)s.pitch * (s.height - 1u) + row : row;
        int e = i915_port_pread(c->file, s.handle, (uint64_t)y * s.pitch, bytes,
                                (uint64_t)(uintptr_t)(k->cpu + (uintptr_t)y * k->pitch), &user);
        if (e) return e;
        if (whole) break;
    }
    return 0;
}

static int control(void *ctx, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    (void)ctx; (void)a; (void)data; (void)bytes;
    return -EOPNOTSUPP;                                 /* every request is a CONTROL_REF (wire.h) */
}

static int control_ref(void *ctx, struct ciuki_w32_render3d_args *a, const struct drm_control_ref *r)
{
    struct client *c = ctx;
    if (a->format || a->bytes != sizeof(r->ioctl) || !r->argument || !r->user || !c->file) return -EINVAL;
    struct user_bridge b = {r->user};
    const struct i915_port_user user = {&b, bridge_read, bridge_write};
    int e = section(c->owner);
    if (e) return e;
    if (a->resource == INTEL_I915_SWAP) e = swap(c, r->argument, r->argument_bytes);
    else e = i915_port_ioctl(c->file, a->resource, r->argument, r->argument_bytes, &user);
    unsection(c->owner);
    if (e == -EIO) quarantine(c);                       /* the port faulted (i915_port_ioctl) */
    return e;
}

/* Linux drm_ioctl's out_size: the table's _IOC_OUT bytes (none for SWAP). */
static uint32_t control_out(uint32_t command, const void *record, uint32_t bytes)
{
    (void)record;
    return command == INTEL_I915_SWAP ? 0 : i915_port_ioctl_out(command, bytes);
}

static int transfer(void *ctx, uint32_t plane, uint32_t at, void *data, uint32_t bytes, bool write)
{
    (void)ctx; (void)plane; (void)at; (void)data; (void)bytes; (void)write;
    return -EINVAL;                                     /* BO data travels as PWRITE/PREAD */
}

/* The SDK presents through INTEL_I915_SWAP (window_present 0); the
 * dispatcher's PRESENT kinds are not used by this family. */
static int present(void *ctx, const struct fb_device *fb) { (void)ctx; (void)fb; return -EOPNOTSUPP; }
static int present_plane(void *ctx, const struct fb_device *fb, uint32_t plane)
{
    (void)ctx; (void)fb; (void)plane;
    return -EOPNOTSUPP;
}

static int poll(void *ctx)
{
    struct client *c = ctx;
    if (!c->port || section(c->owner)) return 0;        /* a refused poll section is skipped */
    int e = i915_port_poll(c->port);
    unsection(c->owner);
    if (e) quarantine(c);
    return e;
}

const struct drm_driver intel_i915_drm_driver = {INTEL_I915_DRIVER_ID, open_device, close_device, control, transfer,
                                                 present, present_plane, poll, NULL /* present_window */,
                                                 control_ref, control_out};

int intel_i915_drm_stats(const void *client, struct i915_port_stats *out)
{
    const struct client *c = client;
    if (!c || !c->port || !out) return -ENODEV;
    i915_port_stats(c->port, out);
    return 0;
}
