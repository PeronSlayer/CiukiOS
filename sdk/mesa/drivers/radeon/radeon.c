/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): static DRI1 screen/context personality of the complete
 * Mesa 7.11.2 R100 (radeon) and R200 drivers. GL state, TCL, texture
 * layout, the legacy buffer-object and command-stream managers and every
 * DRM_RADEON_* request remain upstream code; this file supplies the X
 * server's DRI record, private RAM images of the register, status and GART
 * maps, and copies each ioctl record (pointers replaced by inline payload)
 * to the kernel verifier through the shared device adapter.
 *
 * Platform decisions (docs/validation/fx-gap61-gpufam.md):
 *  - GART coherence: Mesa writes vertex, element and buffer objects through
 *    the GART map (radeon_bo_legacy.c bo_dma_alloc). The manager's map and
 *    unmap are wrapped to record which GART ranges were exposed; before
 *    every command buffer the 4 KiB blocks of those ranges that differ from
 *    the copy the kernel holds are written with CM_RADEON_GART_WRITE.
 *  - Span access: a static front/back/depth buffer mapped by the software
 *    rasteriser is read from VRAM on its first map and written back on its
 *    last unmap (raw bytes; Mesa's own tiling code addresses them).
 *  - The GPU blit vtable entry is cleared: in Mesa 7.11.2 r100_blit and
 *    r200_blit emit raw CP type-0 packets that the DRI1 command-buffer
 *    protocol does not carry (the original verifier rejects them), so
 *    CopyTexSubImage/ReadPixels take Mesa's own meta/software paths. */
#include <unistd.h> /* host sysconf enums precede the SDK ABI constants (usleep) */
#include "driver.h"
#include "dri_platform.h"
#include "dri_util.h"
#include "radeon_common_context.h"
#include "radeon_screen.h"
#include "radeon_context.h"
#include "math/m_matrix.h"
#include "radeon_dri.h"
#include "radeon_bocs_wrapper.h"
#include "radeon_bo_int_drm.h"
#include "wire.h"
#include "radeon_wire.h"
#include "../../../../src/kernel/drivers/video/radeon2d/mesa/radeon_mesa.h"
#include "main/context.h"
#include "main/hash.h"
#include "main/renderbuffer.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#if defined(__CIUKIOS__) && !defined(__linux__) && !defined(CIUKI_MESA_PE)
#include <ciuki/runtime.h>
int cm_radeon_yield(void) { (void)CU_CALL(YIELD, 0, 0, 0, 0, 0, 0); return 0; }
#else
#include <sched.h>
int cm_radeon_yield(void) { return sched_yield(); }
#endif

extern const struct __DriverAPIRec cm_radeon_driDriverAPI;
extern const struct __DriverAPIRec cm_r200_driDriverAPI;

#define REGISTER_BYTES 0x4000u
#define STATUS_BYTES 4096u
#define HANDLE_REGISTERS 1u
#define HANDLE_STATUS 2u
#define HANDLE_GART 3u
#define RANGES 64u

/* One per device (framebuffer), as one X screen of DRI1: the Linux SAREA,
 * the register/status images, the client GART heap image and one
 * __DRIscreen whose legacy buffer-object manager every context of the
 * device shares (radeon_bo_legacy handles are per manager, so contexts of
 * one share group must use one manager, as all DRI1 clients of an X screen
 * did). */
struct area {
    unsigned refs;
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    RADEONDRIRec device;
    const struct __DriverAPIRec *api;
    const __DRIconfig **configs;
    int screen_live;
    drmBufMap buffers;
    struct radeon_bo_funcs funcs;
    const struct radeon_bo_funcs *upstream;
    int span_maps[3];
    struct cm_cost cost;
    struct { drm_sarea_t common; drm_radeon_sarea_t driver; } sarea;
    uint32_t registers[REGISTER_BYTES / 4];
    uint32_t status[STATUS_BYTES / 4];
    unsigned char *gart, *mirror;
    struct { uint32_t at, bytes; int maps, dirty; } ranges[RANGES];
    unsigned nranges;
    int everything;
    int flipped; /* fx-legacydrm round 5: the module flipped at least once */
    union { struct cm_radeon_wire wire; unsigned char bytes[sizeof(struct cm_radeon_wire) + CM_RADEON_PAYLOAD_MAX]; } io;
};

struct context {
    struct area *area;
    __DRIcontext context;
    __DRIdrawable drawable;
    drm_clip_rect_t clip;
    unsigned stamp, slot;
    int context_live, drawable_live;
};
static struct context *slots[16];
static struct area *areas[16];

/* The DRI1 loader's system-time extension (as the mga adapter): swap
 * statistics in radeonSwapBuffers read the unadjusted system time. */
static int64_t fallback_clock;
static int get_ust(int64_t *ust)
{
    struct timeval now;
    if (gettimeofday(&now, NULL)) { *ust = ++fallback_clock; return 0; }
    *ust = (int64_t)now.tv_sec * 1000000 + now.tv_usec;
    return 0;
}
static const __DRIsystemTimeExtension system_time = {.base = {__DRI_SYSTEM_TIME, 1}, .getUST = get_ust};

static struct area *by_fd(int fd)
{
    for (unsigned i = 0; i < 16; i++) if (areas[i] && areas[i]->screen.fd == fd) return areas[i];
    return NULL;
}

static struct area *by_bom(const struct radeon_bo_manager *bom)
{
    for (unsigned i = 0; i < 16; i++) if (areas[i] && areas[i]->screen_live) {
        radeonScreenPtr s = areas[i]->screen.private;
        if (s && s->bom == bom) return areas[i];
    }
    return NULL;
}

int cm_radeon_map(int fd, drm_handle_t handle, drmSize size, drmAddressPtr out)
{
    struct area *a = by_fd(fd);
    if (!a || !out) return -EINVAL;
    switch (handle) {
    case HANDLE_REGISTERS: if (size != REGISTER_BYTES) return -EINVAL; *out = a->registers; return 0;
    case HANDLE_STATUS: if (size != STATUS_BYTES) return -EINVAL; *out = a->status; return 0;
    case HANDLE_GART: if (size != RADEON_MESA_HEAP_BYTES) return -EINVAL; *out = a->gart; return 0;
    default: return -EINVAL;
    }
}
drmBufMapPtr cm_radeon_map_buffers(int fd) { struct area *a = by_fd(fd); return a ? &a->buffers : NULL; }
int cm_radeon_unmap_buffers(drmBufMapPtr b) { (void)b; return 0; }

static struct cm_radeon_wire *wire_begin(struct area *c)
{
    memset(&c->io.wire, 0, sizeof(c->io.wire));
    c->io.wire.version = CM_RADEON_WIRE_VERSION;
    return &c->io.wire;
}

static int boxes_from_sarea(struct area *c, struct cm_radeon_wire *w)
{
    const drm_radeon_sarea_t *s = &c->sarea.driver;
    if (s->nbox > CM_RADEON_BOXES) return -EINVAL;
    w->nbox = s->nbox;
    for (unsigned i = 0; i < s->nbox; i++)
        w->boxes[i] = (struct cm_radeon_box){s->boxes[i].x1, s->boxes[i].y1, s->boxes[i].x2, s->boxes[i].y2};
    return 0;
}

/* The device's scratch registers as Mesa reads them: the register map's
 * GUI_SCRATCH_REG0-3 and their writeback page. */
static void scratch(struct area *a, const uint32_t *v)
{
    for (unsigned i = 0; i < 4; i++) {
        a->registers[RADEON_GUI_SCRATCH_REG0 / 4 + i] = v[i];
        a->status[RADEON_SCRATCH_REG_OFFSET / 4 + i] = v[i];
    }
}
/* Linux updates these through the shared SAREA and the scratch registers
 * (and their writeback page). The synchronous kernel returned completed
 * scratch only (SAREA = scratch); fx-legacydrm round 5: with its marker the
 * kernel also returns the module's SAREA counters (what it dispatched),
 * which an asynchronous CP completes later (wire.h). */
static void publish(struct area *c, const struct cm_radeon_wire *w)
{
    struct area *a = c;
    scratch(a, w->argument);
    int sarea = w->argument[9] == CM_RADEON_REPLY_SAREA;
    a->sarea.driver.last_frame = w->argument[sarea ? 5 : 0];
    a->sarea.driver.last_dispatch = w->argument[sarea ? 6 : 1];
    a->sarea.driver.last_clear = w->argument[sarea ? 7 : 2];
}
/* fx-legacydrm round 5 (platform.h): Mesa's usleep in the R100/common
 * units. Every live device's register copy is refreshed from the kernel's
 * CIUKI_DRM_AGES first (a family without ages, or a capability context,
 * keeps the copy the last reply left), then the thread sleeps.
 * `unsigned int`, the type of useconds_t in the SDK libc and glibc: the
 * PE build's compat-pe <unistd.h> declares usleep(unsigned) and defines no
 * useconds_t. */
int cm_radeon_usleep(unsigned int us)
{
    for (unsigned i = 0; i < 16; i++) {
        struct area *a = areas[i];
        if (!a || a->display.read_only || !a->display.ages) continue;
        struct ciuki_drm_ages g = {0};
        if (!a->display.ages(a->display.opaque, &g) && g.count >= 4) scratch(a, g.age);
    }
#undef usleep
    return usleep(us);
}

static int send(struct area *c, unsigned cmd, uint32_t payload)
{
    if (c->cost.error) return c->cost.error;
    struct cm_radeon_wire *w = &c->io.wire;
    w->payload_bytes = payload;
    int e = c->display.ioctl(c->display.opaque, cmd, w, sizeof(*w) + payload);
    if (e) { c->cost.error = e; return e; }
    publish(c, w);
    c->cost.submissions++;
    c->cost.command_bytes += sizeof(*w) + payload;
    return 0;
}

/* GART heap coherence: send the 4 KiB blocks that differ from the kernel's
 * copy, for every range exposed by a map since the last synchronisation. */
static int gart_flush_run(struct area *c, uint32_t at, uint32_t end)
{
    struct area *a = c;
    while (at < end) {
        uint32_t n = end - at > CM_RADEON_PAYLOAD_MAX ? CM_RADEON_PAYLOAD_MAX : end - at;
        struct cm_radeon_wire *w = wire_begin(c);
        w->argument[0] = at;
        memcpy(w + 1, a->gart + at, n);
        int e = send(c, CM_RADEON_GART_WRITE, n);
        if (e) return e;
        memcpy(a->mirror + at, a->gart + at, n);
        c->cost.vertex_bytes += n;
        at += n;
    }
    return 0;
}

static int gart_sync_range(struct area *c, uint32_t at, uint32_t bytes)
{
    struct area *a = c;
    uint32_t end = at + bytes > RADEON_MESA_HEAP_BYTES ? RADEON_MESA_HEAP_BYTES : at + bytes;
    uint32_t run = UINT32_MAX;
    for (uint32_t b = at & ~4095u; b < end; b += 4096u) {
        uint32_t n = end - b < 4096u ? end - b : 4096u;
        if (memcmp(a->gart + b, a->mirror + b, n)) { if (run == UINT32_MAX) run = b; continue; }
        if (run != UINT32_MAX) { int e = gart_flush_run(c, run, b); if (e) return e; run = UINT32_MAX; }
    }
    return run != UINT32_MAX ? gart_flush_run(c, run, end) : 0;
}

static int gart_sync(struct area *c)
{
    struct area *a = c;
    if (a->everything) {
        int e = gart_sync_range(c, 0, RADEON_MESA_HEAP_BYTES);
        if (e) return e;
        a->everything = 0;
    }
    unsigned kept = 0;
    for (unsigned i = 0; i < a->nranges; i++) {
        if (a->ranges[i].dirty || a->ranges[i].maps) {
            int e = gart_sync_range(c, a->ranges[i].at, a->ranges[i].bytes);
            if (e) return e;
            a->ranges[i].dirty = 0;
        }
        if (a->ranges[i].maps) a->ranges[kept++] = a->ranges[i];
    }
    a->nranges = kept;
    return 0;
}

static void gart_expose(struct area *a, uint32_t at, uint32_t bytes, int delta)
{
    for (unsigned i = 0; i < a->nranges; i++) if (a->ranges[i].at == at) {
        a->ranges[i].maps += delta;
        if (a->ranges[i].maps < 0) a->ranges[i].maps = 0;
        if (bytes > a->ranges[i].bytes) a->ranges[i].bytes = bytes;
        a->ranges[i].dirty = 1;
        return;
    }
    if (a->nranges == RANGES) { a->everything = 1; return; }
    a->ranges[a->nranges++] = (typeof(a->ranges[0])){at, bytes, delta > 0 ? delta : 0, 1};
}

/* Software span access to a static colour/depth buffer (raw bytes). */
static int span_plane(struct area *c, const void *ptr)
{
    const struct cm_display *d = &c->display;
    const unsigned char *p = ptr, *fb = d->framebuffer;
    if (p == fb + d->front) return 0;
    if (p == fb + d->back) return 1;
    if (p == fb + d->depth) return 2;
    return -1;
}

static int span_transfer(struct area *c, int plane, int write)
{
    const struct cm_display *d = &c->display;
    uint32_t rows = (d->height + 15u) & ~15u;
    uint32_t base = plane == 0 ? d->front : plane == 1 ? d->back : d->depth;
    uint32_t bytes = (plane == 2 ? d->depth_pitch : d->color_pitch) * rows;
    for (uint32_t at = 0; at < bytes;) {
        uint32_t n = bytes - at > 65536u ? 65536u : bytes - at;
        struct cm_radeon_span s = {(uint32_t)(CIUKI_DRM_FRONT + plane), at, n, d->framebuffer + base + at};
        int e = c->display.ioctl(c->display.opaque, write ? CM_RADEON_SPAN_WRITE : CM_RADEON_SPAN_READ, &s, sizeof(s));
        if (e) { c->cost.error = e; return e; }
        at += n;
    }
    if (!write) c->cost.software_spans++;
    return 0;
}

static int wrapped_map(struct radeon_bo_int *bo, int write)
{
    struct area *c = by_bom(bo->bom);
    if (!c) return -EINVAL;
    int e = c->upstream->bo_map(bo, write);
    if (e || !bo->ptr) return e;
    const unsigned char *p = bo->ptr;
    if (p >= c->gart && p < c->gart + RADEON_MESA_HEAP_BYTES) {
        gart_expose(c, (uint32_t)(p - c->gart), bo->size, 1);
    } else {
        int plane = span_plane(c, p);
        if (plane >= 0 && !c->span_maps[plane]++) e = span_transfer(c, plane, 0);
    }
    return e;
}

static int wrapped_unmap(struct radeon_bo_int *bo)
{
    struct area *c = by_bom(bo->bom);
    if (!c) return -EINVAL;
    const unsigned char *p = bo->ptr;
    if (p && p >= c->gart && p < c->gart + RADEON_MESA_HEAP_BYTES) {
        gart_expose(c, (uint32_t)(p - c->gart), bo->size, -1);
    } else if (p) {
        int plane = span_plane(c, p);
        if (plane >= 0 && c->span_maps[plane] && !--c->span_maps[plane]) (void)span_transfer(c, plane, 1);
    }
    return c->upstream->bo_unmap(bo);
}

/* Linux radeon_cp_dispatch_texture consumes blit_width bytes per row
 * (tex_width for scanlines narrower than 32 bytes): the payload slice. */
static unsigned texel_bytes(int format)
{
    switch (format) {
    case RADEON_TXFORMAT_ARGB8888: case RADEON_TXFORMAT_RGBA8888: return 4;
    case RADEON_TXFORMAT_AI88: case RADEON_TXFORMAT_ARGB1555: case RADEON_TXFORMAT_RGB565:
    case RADEON_TXFORMAT_ARGB4444: case RADEON_TXFORMAT_VYUY422: case RADEON_TXFORMAT_YVYU422: return 2;
    case RADEON_TXFORMAT_I8: case RADEON_TXFORMAT_RGB332: return 1;
    default: return 0;
    }
}

static int texture(struct area *c, drm_radeon_texture_t *t)
{
    drm_radeon_tex_image_t *image = t->image;
    unsigned bpp = texel_bytes(t->format);
    if (!image || !bpp || !image->data || image->height <= 0 || image->width <= 0 || t->width <= 0) return -EINVAL;
    uint32_t row = (uint32_t)image->width * bpp, tex_row = (uint32_t)t->width * bpp;
    if (!row || row > CM_RADEON_PAYLOAD_MAX) return -EINVAL;
    while (image->height > 0) {
        uint32_t rows = CM_RADEON_PAYLOAD_MAX / row;
        if (rows > (uint32_t)image->height) rows = (uint32_t)image->height;
        uint32_t bytes = rows * row;
        if (tex_row < 32 && (uint32_t)t->height * tex_row > bytes) bytes = (uint32_t)t->height * tex_row;
        if (bytes < 4) bytes = 4;
        if (bytes > CM_RADEON_PAYLOAD_MAX) return -EINVAL;
        struct cm_radeon_wire *w = wire_begin(c);
        uint32_t a[9] = {t->offset, (uint32_t)t->pitch, (uint32_t)t->format, (uint32_t)t->width, (uint32_t)t->height,
                         (uint32_t)image->x, (uint32_t)image->y, (uint32_t)image->width, rows};
        memcpy(w->argument, a, sizeof(a));
        memcpy(w + 1, image->data, bytes);
        int e = send(c, DRM_RADEON_TEXTURE, bytes);
        if (e) return e;
        c->cost.upload_bytes += bytes;
        image->y += (int)rows;
        image->height -= (int)rows;
        image->data = (const unsigned char *)image->data + rows * row;
    }
    return 0;
}

static int command(void *opaque, unsigned cmd, void *data, size_t bytes)
{
    struct area *c = opaque;
    if (c->cost.error) return c->cost.error;
    struct cm_radeon_wire *w;
    int e;
    switch (cmd) {
    case DRM_RADEON_GETPARAM: {
        drm_radeon_getparam_t *g = data;
        if (bytes != sizeof(*g) || !g->value) return -EINVAL;
        /* fx-d3d89 round 2: a capability context (cm_display.read_only,
         * device.c cm_device_probe) has no DRM client, so the kernel refuses
         * its GETPARAM (EACCES), and radeonCreateScreen (radeon_screen.c
         * 1289-1310) fails the screen on any error in GART_BUFFER_OFFSET,
         * GART_BASE or IRQ_NR: WineD3D's adapter probe (opengl32
         * w32_gl_caps_context) then had no GL on a Radeon. It renders and
         * waits for nothing (device.c exchange refuses every hardware
         * operation of a probe), so it is answered here as the Matrox and
         * Rage 128 adapters answer theirs (fx-legacydrm round 3): no
         * interrupt, and GART addresses that are never placed in a command. */
        if (c->display.read_only) {
            if (g->param != RADEON_PARAM_IRQ_NR && g->param != RADEON_PARAM_GART_BASE &&
                g->param != RADEON_PARAM_GART_BUFFER_OFFSET) return -EINVAL;
            *(int *)g->value = 0;
            return 0;
        }
        w = wire_begin(c);
        w->argument[0] = (uint32_t)g->param;
        if ((e = send(c, cmd, 0))) return e;
        *(int *)g->value = (int)w->argument[4];
        return 0;
    }
    case DRM_RADEON_SETPARAM: {
        drm_radeon_setparam_t *s = data;
        if (bytes != sizeof(*s)) return -EINVAL;
        /* fx-d3d89 round 2: radeonCreateScreen (radeon_screen.c 1504-1509)
         * sends SETPARAM FB_LOCATION and ignores the result. A capability
         * context has no DRM client whose state it could set; sent, the
         * kernel's refusal became this context's sticky cost.error, so every
         * glGetError answered GL_INVALID_OPERATION and WineD3D's checkGLcall
         * (wined3d_check_gl_call: read until GL_NO_ERROR) never ended. */
        if (c->display.read_only) return 0;
        w = wire_begin(c);
        w->argument[0] = s->param;
        w->argument[1] = (uint32_t)s->value;
        w->argument[2] = (uint32_t)((uint64_t)s->value >> 32);
        return send(c, cmd, 0);
    }
    case DRM_RADEON_CMDBUF: {
        drm_radeon_cmd_buffer_t *k = data;
        if (bytes != sizeof(*k) || k->bufsz < 0 || (unsigned)k->bufsz > CM_RADEON_PAYLOAD_MAX ||
            (k->bufsz && !k->buf) || k->nbox < 0 || k->nbox > 1 || (k->nbox && !k->boxes)) return -EINVAL;
        if ((e = gart_sync(c))) return e;
        w = wire_begin(c);
        w->nbox = (uint32_t)k->nbox;
        if (k->nbox) w->boxes[0] = (struct cm_radeon_box){k->boxes[0].x1, k->boxes[0].y1, k->boxes[0].x2, k->boxes[0].y2};
        memcpy(w + 1, k->buf, (size_t)k->bufsz);
        if ((e = send(c, cmd, (uint32_t)k->bufsz))) return e;
        c->cost.draws++;
        return 0;
    }
    case DRM_RADEON_CLEAR: {
        drm_radeon_clear_t *k = data;
        if (bytes != sizeof(*k) || !k->depth_boxes) return -EINVAL;
        w = wire_begin(c);
        if ((e = boxes_from_sarea(c, w))) return e;
        uint32_t a[5] = {k->flags, k->clear_color, k->clear_depth, k->color_mask, k->depth_mask};
        memcpy(w->argument, a, sizeof(a));
        memcpy(w + 1, k->depth_boxes, w->nbox * sizeof(drm_radeon_clear_rect_t));
        return send(c, cmd, w->nbox * (uint32_t)sizeof(drm_radeon_clear_rect_t));
    }
    case DRM_RADEON_SWAP:
        if (bytes) return -EINVAL;
        w = wire_begin(c);
        if ((e = boxes_from_sarea(c, w))) return e;
        return send(c, cmd, 0);
    case DRM_RADEON_FLIP:
        /* fx-legacydrm round 5 (mesa-drm-port.md L.10): radeonPageFlip's
         * drmCommandNone, on a device the kernel laid out for flipping. The
         * module's radeon_cp_dispatch_flip sets pfCurrentPage = 1 -
         * pfCurrentPage in the SAREA Mesa reads next (radeon_common.c 567). */
        if (bytes || !c->display.page_flip) return -EINVAL;
        w = wire_begin(c);
        if ((e = boxes_from_sarea(c, w))) return e;
        if ((e = send(c, cmd, 0))) return e;
        c->sarea.driver.pfCurrentPage = 1 - c->sarea.driver.pfCurrentPage;
        c->flipped = 1;
        return 0;
    case DRM_RADEON_TEXTURE:
        if (bytes != sizeof(drm_radeon_texture_t)) return -EINVAL;
        return texture(c, data);
    case DRM_RADEON_STIPPLE: {
        drm_radeon_stipple_t *k = data;
        if (bytes != sizeof(*k) || !k->mask) return -EINVAL;
        w = wire_begin(c);
        memcpy(w + 1, k->mask, 32 * sizeof(unsigned int));
        return send(c, cmd, 32 * sizeof(unsigned int));
    }
    case DRM_RADEON_ALLOC: {
        drm_radeon_mem_alloc_t *k = data;
        if (bytes != sizeof(*k) || !k->region_offset) return -EINVAL;
        w = wire_begin(c);
        w->argument[0] = (uint32_t)k->region;
        w->argument[1] = (uint32_t)k->alignment;
        w->argument[2] = (uint32_t)k->size;
        if ((e = send(c, cmd, 0))) return e;
        *k->region_offset = (int)w->argument[4];
        return 0;
    }
    case DRM_RADEON_FREE: {
        drm_radeon_mem_free_t *k = data;
        if (bytes != sizeof(*k)) return -EINVAL;
        w = wire_begin(c);
        w->argument[0] = (uint32_t)k->region;
        w->argument[1] = (uint32_t)k->region_offset;
        return send(c, cmd, 0);
    }
    case DRM_RADEON_IRQ_EMIT: {
        drm_radeon_irq_emit_t *k = data;
        if (bytes != sizeof(*k) || !k->irq_seq) return -EINVAL;
        w = wire_begin(c);
        if ((e = send(c, cmd, 0))) return e;
        *k->irq_seq = (int)w->argument[4];
        return 0;
    }
    case DRM_RADEON_IRQ_WAIT: {
        drm_radeon_irq_wait_t *k = data;
        if (bytes != sizeof(*k)) return -EINVAL;
        w = wire_begin(c);
        w->argument[0] = (uint32_t)k->irq_seq;
        return send(c, cmd, 0);
    }
    case DRM_RADEON_CP_IDLE:
        if (bytes) return -EINVAL;
        wire_begin(c);
        return send(c, cmd, 0);
    default:
        return -EINVAL; /* GEM_* (no kernel memory manager) */
    }
}

static radeonContextPtr rmesa_of(struct context *c) { return c->context.driverPrivate; }

static void destroy(void *opaque);
static int make_current(void *opaque)
{
    struct context *c = opaque;
    if (!c) return _mesa_make_current(NULL, NULL, NULL);
    if (_mesa_get_current_context() == rmesa_of(c)->glCtx) return 1;
    c->context.driDrawablePriv = &c->drawable;
    c->context.driReadablePriv = &c->drawable;
    return c->area->api->MakeCurrent(&c->context, &c->drawable, &c->drawable);
}

/* PCI identity of the R200-class chips (Mesa include/pci_ids/r200_pci_ids.h). */
static int r200_class(uint32_t id)
{
    static const uint16_t ids[] = {
#define CHIPSET(i, n, f) i,
#include "pci_ids/r200_pci_ids.h"
#undef CHIPSET
    };
    for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) if (ids[i] == id) return 1;
    return 0;
}

static void area_release(struct area *a)
{
    if (!a || --a->refs) return;
    if (a->screen_live) {
        radeonScreenPtr screen = a->screen.private;
        if (screen && screen->bom && a->upstream) screen->bom->funcs = (struct radeon_bo_funcs *)a->upstream;
        a->api->DestroyScreen(&a->screen);
    }
    if (a->configs) { for (unsigned i = 0; a->configs[i]; i++) free((void *)a->configs[i]); free(a->configs); }
    cm_dri_close(a->screen.fd);
    for (unsigned i = 0; i < 16; i++) if (areas[i] == a) areas[i] = NULL;
    free(a->gart); free(a->mirror); free(a);
}

/* The X server's DRI record and the screen, once per device. */
static struct area *area_open(const struct cm_display *d)
{
    for (unsigned i = 0; i < 16; i++)
        if (areas[i] && areas[i]->display.framebuffer == d->framebuffer) { areas[i]->refs++; return areas[i]; }
    unsigned slot;
    for (slot = 0; slot < 16 && areas[slot]; slot++) {}
    if (slot == 16) return NULL;
    struct area *a = calloc(1, sizeof(*a));
    if (!a) return NULL;
    a->gart = calloc(1, RADEON_MESA_HEAP_BYTES);
    a->mirror = calloc(1, RADEON_MESA_HEAP_BYTES);
    a->refs = 1;
    a->screen.fd = -1;
    a->display = *d;
    areas[slot] = a;
    if (!a->gart || !a->mirror) { area_release(a); return NULL; }
    a->api = r200_class(d->chipset) ? &cm_r200_driDriverAPI : &cm_radeon_driDriverAPI;
    unsigned cpp = d->color_bits / 8, zpp = d->depth_bits == 16 ? 2 : 4;
    a->device = (RADEONDRIRec){.deviceID = (int)d->chipset, .width = (int)d->width, .height = (int)d->height,
        .depth = d->color_bits == 32 ? 24 : 16, .bpp = (int)d->color_bits, .IsPCI = 1, .AGPMode = 0,
        .frontOffset = (int)d->front, .frontPitch = (int)(d->color_pitch / cpp),
        .backOffset = (int)d->back, .backPitch = (int)(d->color_pitch / cpp),
        .depthOffset = (int)d->depth, .depthPitch = (int)(d->depth_pitch / zpp),
        .textureOffset = (int)d->texture, .textureSize = (int)d->texture_bytes, .log2TexGran = 12,
        .registerHandle = HANDLE_REGISTERS, .registerSize = REGISTER_BYTES,
        .statusHandle = HANDLE_STATUS, .statusSize = STATUS_BYTES,
        .gartTexHandle = HANDLE_GART, .gartTexMapSize = RADEON_MESA_HEAP_BYTES, .log2GARTTexGran = 12,
        .gartTexOffset = 0, .sarea_priv_offset = (unsigned)offsetof(struct area, sarea.driver) -
            (unsigned)offsetof(struct area, sarea.common)};
    a->screen.DriverAPI = *a->api;
    a->screen.ddx_version = (__DRIversion){4, 5, 0};
    a->screen.dri_version = (__DRIversion){4, 0, 0};
    a->screen.drm_version = (__DRIversion){1, 34, 0}; /* Linux v4.4 radeon_drv.h DRIVER_MINOR */
    a->platform = (struct cm_dri_device){.display = &a->display, .private = a, .command = command,
        .lock = &a->sarea.common.lock.lock, .major = 1, .minor = 34, .patch = 0};
    a->screen.fd = cm_dri_open(&a->platform);
    if (a->screen.fd < 0) { area_release(a); return NULL; }
    /* fx-legacydrm round 5 (L.10): RADEONEnablePageFlip (xf86-video-ati
     * 6.14.6 radeon_dri.c) sets the SAREA's pfState when the screen flips;
     * Mesa's radeonUpdatePageFlipping (radeon_common.c 878-887) takes it into
     * rfb->pf_active and radeonSwapBuffers then calls radeonPageFlip. */
    if (d->page_flip && d->double_buffer && !d->read_only) a->sarea.driver.pfState = 1;
    a->screen.pSAREA = &a->sarea.common;
    a->screen.pDevPriv = &a->device;
    a->screen.devPrivSize = sizeof(a->device);
    a->screen.pFB = d->framebuffer;
    a->screen.fbSize = d->framebuffer_bytes;
    a->screen.fbWidth = d->width;
    a->screen.fbHeight = d->height;
    a->screen.fbStride = d->color_pitch;
    a->screen.fbBPP = d->color_bits;
    a->screen.systemTime = &system_time;
    a->configs = a->api->InitScreen(&a->screen);
    if (!a->configs) { area_release(a); return NULL; }
    a->screen_live = 1;
    radeonScreenPtr screen = a->screen.private;
    a->upstream = screen->bom->funcs;
    a->funcs = *screen->bom->funcs;
    a->funcs.bo_map = wrapped_map;
    a->funcs.bo_unmap = wrapped_unmap;
    screen->bom->funcs = &a->funcs;
    return a;
}

static void *create(const struct cm_display *d, void *sharing)
{
    struct context *share = sharing;
    if (!d || !d->ioctl || !d->framebuffer || !d->width || !d->height || d->width > 2048 || d->height > 2048 ||
        (d->color_bits != 16 && d->color_bits != 32) || (d->depth_bits != 16 && d->depth_bits != 24) ||
        (d->alpha_bits && (d->alpha_bits != 8 || d->color_bits != 32)) ||
        (d->stencil_bits && (d->stencil_bits != 8 || d->depth_bits != 24)) ||
        d->color_pitch % (d->color_bits / 8) || d->depth_pitch % (d->depth_bits == 16 ? 2 : 4) ||
        d->texture > d->framebuffer_bytes || d->texture_bytes > d->framebuffer_bytes - d->texture) return NULL;
    unsigned slot;
    for (slot = 0; slot < 16 && slots[slot]; slot++) {}
    if (slot == 16) return NULL;
    struct context *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->slot = slot;
    c->area = area_open(d);
    if (!c->area) { free(c); return NULL; }
    if (share && share->area != c->area) share = NULL; /* share groups never span devices */
    slots[slot] = c;
    struct gl_config visual = {.rgbMode = GL_TRUE, .doubleBufferMode = d->double_buffer ? GL_TRUE : GL_FALSE,
        .redBits = d->color_bits == 16 ? 5 : 8, .greenBits = d->color_bits == 16 ? 6 : 8,
        .blueBits = d->color_bits == 16 ? 5 : 8, .alphaBits = (GLint)d->alpha_bits, .rgbBits = (GLint)d->color_bits,
        .depthBits = (GLint)d->depth_bits, .stencilBits = (GLint)d->stencil_bits, .haveDepthBuffer = GL_TRUE,
        .haveStencilBuffer = d->stencil_bits ? GL_TRUE : GL_FALSE};
    c->context.driScreenPriv = &c->area->screen;
    c->context.hHWContext = slot + 1;
    if (!c->area->api->CreateContext(API_OPENGL, &visual, &c->context, share ? share->context.driverPrivate : NULL))
        goto fail;
    c->context_live = 1;
    rmesa_of(c)->vtbl.blit = NULL;
    c->stamp = 1;
    c->clip = (drm_clip_rect_t){0, 0, (unsigned short)d->width, (unsigned short)d->height};
    c->drawable = (__DRIdrawable){.driScreenPriv = &c->area->screen, .driContextPriv = &c->context,
        .w = (int)d->width, .h = (int)d->height, .pStamp = &c->stamp, .lastStamp = 1, .numClipRects = 1,
        .pClipRects = &c->clip, .numBackClipRects = 1, .pBackClipRects = &c->clip, .swap_interval = 0};
    if (!c->area->api->CreateBuffer(&c->area->screen, &c->drawable, &visual, GL_FALSE)) goto fail;
    c->drawable_live = 1;
    if (!make_current(c)) goto fail;
    _mesa_check_init_viewport(rmesa_of(c)->glCtx, d->width, d->height);
    return c;
fail:
    destroy(c);
    return NULL;
}

/* Teardown items Mesa 7.11.2 never releases (LeakSanitizer), closed here
 * without changing upstream files: radeon_draw_buffer takes references on
 * the current colour and depth renderbuffers (radeon_common.c:787) that
 * radeonDestroyContext never drops; radeonCreateContext constructs
 * TexGenMatrix[] and tmpmat[] (radeon_context.c:356) that are never
 * destroyed. The R200 counterpart is in r200_glue.c. The context is
 * released before its drawable, so the framebuffer still holds the
 * renderbuffers while DestroyContext runs. */
void cm_r200_release_context(void *);
static void release_context(struct context *c)
{
    radeonContextPtr radeon = c->context.driverPrivate;
    _mesa_reference_renderbuffer(&radeon->state.color.rb, NULL);
    _mesa_reference_renderbuffer(&radeon->state.depth.rb, NULL);
    if (c->area->api == &cm_r200_driDriverAPI) { cm_r200_release_context(c->context.driverPrivate); return; }
    r100ContextPtr rmesa = c->context.driverPrivate;
    for (unsigned i = 0; i < RADEON_MAX_TEXTURE_UNITS; i++) {
        _math_matrix_dtr(&rmesa->TexGenMatrix[i]);
        _math_matrix_dtr(&rmesa->tmpmat[i]);
    }
}

static void destroy(void *opaque)
{
    struct context *c = opaque;
    if (!c) return;
    if (c->context_live) {
        if (_mesa_get_current_context() == rmesa_of(c)->glCtx) _mesa_make_current(NULL, NULL, NULL);
        release_context(c);
        c->area->api->DestroyContext(&c->context);
    }
    if (c->drawable_live) c->area->api->DestroyBuffer(&c->drawable);
    slots[c->slot] = NULL;
    area_release(c->area);
    free(c);
}

static int finish(void *opaque)
{
    struct context *c = opaque;
    if (!c || !make_current(c)) return -EINVAL;
    _mesa_Finish();
    return c->area->cost.error;
}

static int wait_swap(void *opaque) {
    struct context *c=opaque;
    return cm_dri_wait_swap(&c->area->platform,&c->drawable);
}
static int swap_interval(void *opaque,int interval) {
    struct context *c=opaque;
    /* fx-legacydrm round 5: radeon_common_context.c 842 keys vblank waits
     * on the screen's IRQ_NR (the kernel's RADEON_PARAM_IRQ_NR answer). */
    if(!c) return -EINVAL;
    return cm_dri_swap_interval(&c->area->platform,&c->drawable,((radeonScreenPtr)c->area->screen.private)->irq,interval);
}
static int swap(void *opaque)
{
    struct context *c = opaque;
    if (!c || !make_current(c)) return -EINVAL;
    c->area->platform.vblank_error=0;
    c->area->api->SwapBuffers(&c->drawable);
    return c->area->platform.vblank_error?c->area->platform.vblank_error:c->area->cost.error;
}

static int flipped(void *opaque) { struct context *c = opaque; return c && c->area->flipped; }

static void cost(void *opaque, struct cm_cost *out)
{
    struct context *c = opaque;
    *out = c->area->cost;
    out->fallback_mask = rmesa_of(c)->Fallback; /* rasterisation fallbacks; TclFallback is software T&L */
}

static int share(void *a, void *b)
{
    struct context *d = a, *s = b;
    if (d->area != s->area) return 0;
    struct gl_context *dst = rmesa_of(d)->glCtx, *src = rmesa_of(s)->glCtx;
    if (dst->Shared == src->Shared) return 1;
    if (dst->Shared->RefCount != 1 || _mesa_HashFirstEntry(dst->Shared->TexObjects) ||
        _mesa_HashFirstEntry(dst->Shared->DisplayList)) return 0;
    return _mesa_share_state(dst, src);
}

const struct cm_driver cm_radeon_driver = {CM_RADEON_DRIVER_ID, create, destroy, make_current, swap, finish, cost,
                                           cm_radeon_wire_control, share, 262144, .swap_interval=swap_interval, .wait_swap=wait_swap,
                                           .flipped=flipped,
                                           .window_present=1 /* fx-gpuhist round 24: the kernel's radeon2d/mesa_owner.c present_window */};
