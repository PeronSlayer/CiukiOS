/* SPDX-License-Identifier: MIT
 * fx-intelops round 4 item 3: Mesa i810 over the i810 DRM module (glue). */
#include "mesa_module.h"
#include "mesa_drm.h"
#include "../../../../../sdk/mesa/drivers/i810/glx_wire.h"
#include "drm_owner.h"
#ifdef I810_DRM_OWNER_HOST
#include <errno.h>
#include <string.h>
#else
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#endif
#ifndef __user
#define __user
#endif
#define CIUKI_DRM_PORT 1
#include "../../../../../third_party/linux-dri1-drm/i810/i810_drm.h"
#include "../../../../../sdk/mesa/drivers/i810/wire.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../../../../third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810_3d_reg.h"
#pragma clang diagnostic pop
#include "mesa_state.h"

/* A client waits for the DRM lock as drmGetLock does, bounded. */
#define LOCK_BUDGET_US 1000000u
#define BUFFER_BYTES 4096u                 /* I810_DMA_BUF_SZ of I810DRIScreenInit */

struct i810_mesa_module {
    struct i810_drm_orphan orphan;
    struct i810_drm_owner *owner;
    struct ci810_file *file;
    struct i810_drm_screen screen;
    uint32_t storage;
};
/* fx-intelops round 9 item 14: the X DRI1 master's original AGP texture heap
 * (I810DRIScreenInit's TexMem) is shared by every client, as DRI1 clients
 * share it; the kernel keeps no texel copy. Only the owner's texels are in
 * it. A request of another client that needs the heap claims it under the
 * QUIESCENT lock: the previous owner's batches have retired, the heap is
 * emptied (no texel of one process is sampled by another) and -ESTALE asks
 * the client to write its own texels again (sdk/mesa/device.c replay, the
 * process's RAM image) and retry, as a DRI1 client re-uploads the textures
 * another context kicked out of the shared heap (driAgeTextures). */
static struct i810_mesa_module *texture_owner;
/* fx-intelops round 10 (review r3 finding 5): the heap's 64-KiB granules
 * (sdk/mesa/device.c's replay unit) written since the last claim. Every
 * granule outside the bitmap is zero: the first claim on a module owner's
 * heap (no module client open before it: a new owner) clears the whole
 * heap, every later claim only the written granules, so a claim's cost is
 * the previous owners' uploads, not the heap. The scrub itself is a CiukiOS
 * isolation addition (DRI1 clients share the heap unscrubbed and may sample
 * each other's texels; MI3 is bounded only by the heap here). */
#define TEXTURE_GRANULE 65536u
#define TEXTURE_GRANULES 1024u                     /* 64 MiB: the largest i81x aperture */
static struct i810_drm_owner *texture_heap;        /* NULL: the next claim clears it all */
static unsigned texture_clients;
static uint32_t texture_written[TEXTURE_GRANULES / 32];
static void texture_mark(uint32_t offset, uint32_t bytes)
{
    for (uint32_t g = offset / TEXTURE_GRANULE; g <= (offset + bytes - 1) / TEXTURE_GRANULE && g < TEXTURE_GRANULES; g++)
        texture_written[g / 32] |= 1u << (g % 32);
}
static int texture_claim(struct i810_mesa_module *c)
{
    uint32_t bytes = c->screen.texture_bytes;
    volatile uint8_t *view = i810_drm_owner_aperture(c->owner, c->screen.texture_offset, bytes);
    if (!view) return -EIO;
    if (texture_heap != c->owner || bytes > TEXTURE_GRANULES * TEXTURE_GRANULE) {
        memset((void *)view, 0, bytes);
        texture_heap = bytes <= TEXTURE_GRANULES * TEXTURE_GRANULE ? c->owner : NULL;
    } else {
        for (uint32_t g = 0; g < TEXTURE_GRANULES && g * TEXTURE_GRANULE < bytes; g++) {
            if (!(texture_written[g / 32] & (1u << (g % 32)))) continue;
            uint32_t at = g * TEXTURE_GRANULE, n = bytes - at < TEXTURE_GRANULE ? bytes - at : TEXTURE_GRANULE;
            memset((void *)(view + at), 0, n);
        }
    }
    memset(texture_written, 0, sizeof(texture_written));
    texture_owner = c;
    return -ESTALE;
}
int i810_mesa_module_query(struct i810_mesa_module_screen *info)
{
    if (!info) return -EINVAL;
    struct i810_drm_owner *o = i810_drm_owner_live();
    struct i810_drm_screen s;
    if (!o || !i810_drm_owner_screen(o, &s)) return -ENODEV;
    *info = (struct i810_mesa_module_screen){s.device_id, s.width, s.height, s.pitch,
        s.front_offset, s.back_offset, s.depth_offset, s.texture_offset, s.texture_bytes};
    return 0;
}
static int rollback(struct i810_drm_orphan *orphan)
{
    struct i810_mesa_module *c = (void *)orphan;
    struct ci810_device *d = i810_drm_owner_device(c->owner);
    struct ci810_stats stats;
    ci810_stats_get(d, &stats);
    int e = ci810_retire_ready(d);
    if (e) return e;
    if (c->storage && !stats.lost) {
        e = ci810_lock(c->file, 0x02, LOCK_BUDGET_US);
        if (!e) e = ci810_storage_free(c->file, c->storage);
        (void)ci810_unlock(c->file);
        if (e) return e;
        c->storage = 0;
    }
    e = i810_drm_owner_close_file(c->owner, c->file);
    if (e) return e;
    i810_drm_owner_free(c->owner, c);
    return 0;
}
static void retain_rollback(struct i810_mesa_module *c)
{
    c->orphan.close = rollback;
    if (rollback(&c->orphan)) i810_drm_owner_orphan(c->owner, &c->orphan);
}
/* Every client call needs the module this file belongs to, still live. */
static int alive(struct i810_mesa_module *c)
{
    if (!c || !c->file) return -EINVAL;
    if (i810_drm_owner_live() != c->owner) return -ENODEV;
    int e = i810_drm_owner_access(c->owner);
    if (e) return e;
    return i810_drm_owner_screen(c->owner, NULL) ? 0 : -ENODEV;
}
int i810_mesa_module_open(struct i810_mesa_module **out, struct i810_mesa_module_screen *info)
{
    if (!out || !info) return -EINVAL;
    *out = NULL;
    struct i810_drm_owner *o = i810_drm_owner_live();
    struct i810_drm_screen s;
    if (!o || !i810_drm_owner_screen(o, &s) || i810_drm_owner_access(o)) return -ENODEV;
    struct ci810_device *d = i810_drm_owner_device(o);
    struct i810_mesa_module *c = i810_drm_owner_alloc(o, sizeof(*c));
    if (!c) return -ENOMEM;
    /* drmOpen of an authenticated client (DRI1: the X server authenticates
     * the client's magic, xf86dri DRIAuthConnection). */
    c->file = ci810_open(d);
    if (!c->file) { i810_drm_owner_free(o, c); return -ENOMEM; }
    c->owner = o; c->screen = s;
    /* I810DRIScreenInit rounds tiled surfaces to 16 scanlines. Keep each
     * private plane on that boundary too, including non-tile-height modes.
     * fx-intelops round 10 (review r3 finding 2): Mesa emits the drawing
     * rectangle's maximum one past the last pixel (i810state.c:660-667,
     * x1 + 1 after clamping x1 to width - 1) and the hardware maximum is
     * inclusive (every pinned emitter of the same command programs width - 1
     * and height - 1: uxa/i830_render.c:604-607, uxa/i915_render.c:907); with
     * one cliprect Mesa sends no scissor (i810ioctl.c:401-402). Row `height`
     * of the depth plane, the last plane, then lies past the planes: one
     * guard scanline (rounded to 4 KiB) keeps it in this client's storage. */
    uint64_t plane = ((uint64_t)s.pitch * ((s.height + 15u) & ~15u) + 4095u) & ~4095ull;
    uint64_t bytes = (plane * 3 + s.pitch + 4095u) & ~4095ull;
    int e = bytes > UINT32_MAX - 4095u ? -ENOSPC : ci810_lock(c->file, 0x02, LOCK_BUDGET_US);
    uint32_t base = 0;
    if (!e) {
        e = ci810_storage_alloc(c->file, ((uint32_t)bytes + 4095u) & ~4095u, &c->storage, &base);
        if (!e) {
            volatile void *view = i810_drm_owner_aperture(o, base, (uint32_t)bytes);
            if (!view) e = -EIO;
            else memset((void *)view, 0, (size_t)bytes);
        }
        if (e && c->storage && !ci810_storage_free(c->file, c->storage)) c->storage = 0;
        (void)ci810_unlock(c->file);
    } else (void)ci810_unlock(c->file); /* QUIESCENT can fail after taking the lock */
    if (e) {
        /* A refused rollback remains in the master's AGP ledger. Its final
         * close drains before freeing it; no DMA-visible allocation is lost. */
        retain_rollback(c); return e;
    }
    c->screen.front_offset = base;
    c->screen.back_offset = base + (uint32_t)plane;
    c->screen.depth_offset = base + (uint32_t)plane * 2;
    texture_clients++;
    *info = (struct i810_mesa_module_screen){ .chipset = s.device_id, .width = s.width, .height = s.height,
        .pitch = s.pitch, .front = c->screen.front_offset, .back = c->screen.back_offset, .depth = c->screen.depth_offset,
        .texture = c->screen.texture_offset, .texture_bytes = s.texture_bytes };
    *out = c;
    return 0;
}
int i810_mesa_module_close(struct i810_mesa_module *c)
{
    if (!c) return 0;
    struct ci810_device *d = i810_drm_owner_device(c->owner);
    struct ci810_stats stats;
    ci810_stats_get(d, &stats);
    int e = ci810_retire_ready(d);
    if (e) return e;
    e = stats.lost ? 0 : ci810_lock(c->file, 0x02, LOCK_BUDGET_US);
    if (e) { (void)ci810_unlock(c->file); return e; }
    (void)ci810_unlock(c->file);
    struct cm_i810_glx_wire exit = {.version = CM_I810_GLX_VERSION, .op = CM_GLX_EXIT};
    e = i810_drm_owner_glx(c->owner, c, &exit, sizeof(exit));
    if (e && e != -EOPNOTSUPP) return e;
    if (c->storage && !stats.lost) {
        e = ci810_lock(c->file, 0x02, LOCK_BUDGET_US);
        if (e) { (void)ci810_unlock(c->file); return e; }
        e = ci810_storage_free(c->file, c->storage);
        (void)ci810_unlock(c->file);
        if (e) return e;
        c->storage = 0;
    }
    e = i810_drm_owner_close_file(c->owner, c->file);
    if (e) return e;
    if (texture_owner == c) texture_owner = NULL;
    /* Round 10 (finding 5): no module client is left on this owner; the
     * next claim (on this owner or a new one) clears the whole heap. */
    if (texture_clients && !--texture_clients) texture_heap = NULL;
    i810_drm_owner_free(c->owner, c);
    return 0;
}
/* fx-intelops round 11 (review r4 finding 6): the caller's rollback of an
 * opened client (mesa_drm.c module_open: a format/size the screen cannot
 * serve, or no memory for the render3d record). A close that fails (the
 * QUIESCENT lock's bound, the GLX EXIT, the bounded file close) parks the
 * client on the owner's orphan list instead of losing it: the owner's reap
 * (its end, its destroy) retries the whole close, which frees the client and
 * drops texture_clients when it succeeds, as an open's own refused rollback
 * is retried (retain_rollback). A retried GLX EXIT of a connection already
 * gone answers 0 (xddx/glx_remote.c). */
static int discard_retry(struct i810_drm_orphan *orphan)
{ return i810_mesa_module_close((struct i810_mesa_module *)(void *)orphan); }
void i810_mesa_module_discard(struct i810_mesa_module *c)
{
    if (!c || !i810_mesa_module_close(c)) return;
    c->orphan.close = discard_retry;
    i810_drm_owner_orphan(c->owner, &c->orphan);
}
static drm_i810_sarea_t *shared(struct i810_mesa_module *c)
{
    uint8_t *sarea = ci810_sarea(i810_drm_owner_device(c->owner));
    return sarea ? (drm_i810_sarea_t *)(sarea + c->screen.sarea_priv_offset) : NULL;
}
/* The client's SAREA image into the shared SAREA. The kernel-written fields
 * (last_*, pf_active/pf_current_page) and the X server's pf_enabled stay
 * the shared ones. A context that is not the last owner uploads all of its
 * state, as Mesa 7.11.2 i810context.c i810GetLock 526-533 does when it finds
 * ctxOwner changed (the client cannot see the shared SAREA itself). */
static void copy_in(struct i810_mesa_module *c, drm_i810_sarea_t *s, const drm_i810_sarea_t *w)
{
    drm_i810_sarea_t keep = *s;
    *s = *w;
    s->last_enqueue = keep.last_enqueue; s->last_dispatch = keep.last_dispatch;
    s->last_quiescent = keep.last_quiescent; s->pf_enabled = keep.pf_enabled;
    s->pf_active = keep.pf_active; s->pf_current_page = keep.pf_current_page;
    s->pf_enabled = s->pf_active = s->pf_current_page = 0;
    s->ctxOwner = keep.ctxOwner;
    int me = (int)ci810_context(c->file);
    if (s->ctxOwner != me) {
        s->dirty |= I810_UPLOAD_CTX | I810_UPLOAD_BUFFERS;
        /* "if (imesa->CurrentTexObj[n]) dirty |= I810_UPLOAD_TEXn": the
         * enabled texel units of the context's MT register name them. */
        unsigned enabled = s->ContextState[I810_CTXREG_MT];
        for (unsigned i = 0; i < 2; i++)
            if (enabled & (i ? MT_TEXEL1_ENABLE : MT_TEXEL0_ENABLE))
                s->dirty |= I810_UPLOAD_TEX0 << ((enabled >> (i ? 8 : 0)) & 1u);
        s->ctxOwner = me;
    }
}
int i810_mesa_module_control(struct i810_mesa_module *c, unsigned command, void *data, uint32_t bytes)
{
    int e = alive(c);
    if (e) return e;
    if (command == CM_I810_GLX_COMMAND) {
        if (!data || bytes < sizeof(struct cm_i810_glx_wire)) return -EINVAL;
        struct cm_i810_glx_wire *request = data;
        /* Retire before releasing DRI records, including process exit. */
        if (request->op == CM_GLX_CONTEXT_DESTROY || request->op == CM_GLX_DRAWABLE_DESTROY || request->op == CM_GLX_EXIT) {
            e = ci810_lock(c->file, 0x02, LOCK_BUDGET_US);
            if (e) { (void)ci810_unlock(c->file); return e; }
            (void)ci810_unlock(c->file);
        }
        return i810_drm_owner_glx(c->owner, c, data, bytes);
    }
    if (!data || bytes < sizeof(struct cm_i810_wire)) return -EINVAL;
    struct cm_i810_wire *w = data;
    if (w->vertex_bytes > BUFFER_BYTES || bytes != sizeof(*w) + w->vertex_bytes) return -EINVAL;
    if (command == DRM_I810_VERTEX) {
        if (w->vertex.used < 0 || (unsigned)w->vertex.used != w->vertex_bytes) return -EINVAL;
    } else if (w->vertex_bytes) {
        return -EINVAL;
    } else if (command != DRM_I810_CLEAR && command != DRM_I810_SWAP && command != DRM_I810_FLIP &&
               command != DRM_I810_GETAGE && command != DRM_I810_FLUSH) {
        return -EINVAL;
    }
    e = ci810_lock(c->file, 0x02, LOCK_BUDGET_US);
    if (e) { (void)ci810_unlock(c->file); return e; }
    drm_i810_sarea_t *s = shared(c);
    if (!s) { (void)ci810_unlock(c->file); return -ENODEV; }
    drm_i810_sarea_t saved = *s;
    struct ci810_target target = {c->screen.front_offset, c->screen.back_offset, c->screen.depth_offset,
        c->screen.width, c->screen.height, c->screen.pitch, c->screen.pitch_bits, 0};
    e = ci810_target_exchange(c->file, &target);
    if (e) { (void)ci810_unlock(c->file); return e; }
    copy_in(c, s, &w->state);
    struct i810_mesa_config config = {.width=c->screen.width, .height=c->screen.height,
        .pitch=c->screen.pitch, .front=c->screen.front_offset, .back=c->screen.back_offset,
        .texture=c->screen.texture_offset, .texture_bytes=c->screen.texture_bytes};
    if (!i810_mesa_clips_valid(&config, s) ||
        (command == DRM_I810_VERTEX && !i810_mesa_state_valid(&config, s))) e = -EINVAL;
    /* Texels are sampled only by a VERTEX with an enabled texel unit: the
     * heap must hold this client's (QUIESCENT lock held: the previous
     * owner's batches retired before the claim empties it). */
    if (!e && command == DRM_I810_VERTEX && w->vertex_bytes && texture_owner != c &&
        (s->ContextState[I810_CTXREG_MT] & (MT_TEXEL0_ENABLE | MT_TEXEL1_ENABLE))) e = texture_claim(c);
    /* Native WGL drawables use offscreen planes. Never emit a display-base
     * flip from a process request. The DRI1 server advertises no page flip
     * for these drawables; a forged FLIP is refused before submission. */
    if (command == DRM_I810_FLIP) e = -EINVAL;
    if (!e && command == DRM_I810_VERTEX) {
        if (w->vertex_bytes) {
            /* drmI810GetBuf, the vertices into the granted buffer (the
             * kernel staging view, design section 4), I810_VERTEX with
             * discard as Mesa's i810FlushPrimsLocked. */
            drm_i810_dma_t grant = { .request_size = BUFFER_BYTES };
            e = ci810_ioctl(c->file, DRM_I810_GETBUF, &grant);
            if (!e && (!grant.granted || !grant.virtual || grant.request_idx < 0)) e = -ENOMEM;
            if (!e) {
                memcpy(grant.virtual, w + 1, w->vertex_bytes);
                drm_i810_vertex_t v = { .idx = grant.request_idx, .used = (int)w->vertex_bytes, .discard = 1 };
                e = ci810_ioctl(c->file, DRM_I810_VERTEX, &v);
            }
        }
    } else if (!e && command == DRM_I810_CLEAR) {
        drm_i810_clear_t clear = w->clear;
        e = ci810_ioctl(c->file, DRM_I810_CLEAR, &clear);
    } else if (!e) {
        e = ci810_ioctl(c->file, command, NULL);
    }
    if (e > 0) e = 0;
    w->state = *s;                                    /* what the client reads from the SAREA */
    /* The next X/master or client context must upload its destination state.
     * Counters are device-wide, while page state belongs to the X master. */
    saved.last_enqueue = s->last_enqueue; saved.last_dispatch = s->last_dispatch;
    saved.last_quiescent = s->last_quiescent; saved.ctxOwner = -1;
    *s = saved;
    ci810_target_restore(c->file, &target);
    int u = ci810_unlock(c->file);
    return e ? e : u;
}
int i810_mesa_module_access(struct i810_mesa_module *c, uint32_t offset, void *data, uint32_t bytes, bool write)
{
    int e = alive(c);
    if (e) return e;
    if (!data || !bytes) return -EINVAL;
    const struct i810_drm_screen *s = &c->screen;
    uint64_t plane = (uint64_t)s->pitch * s->height, end = (uint64_t)offset + bytes;
    bool inside = (offset >= s->texture_offset && end <= (uint64_t)s->texture_offset + s->texture_bytes) ||
                  (offset >= s->front_offset && end <= s->front_offset + plane) ||
                  (offset >= s->back_offset && end <= s->back_offset + plane) ||
                  (offset >= s->depth_offset && end <= s->depth_offset + plane);
    if (!inside) return -EINVAL;
    if (offset >= s->texture_offset && end <= (uint64_t)s->texture_offset + s->texture_bytes) {
        /* The owner writes or reads the shared heap in place under the DRM
         * lock (Mesa i810UploadTexImagesLocked writes the heap's map under
         * LOCK_HARDWARE after i810WaitAgeLocked). Any other client claims
         * it first, after the engine is quiescent. */
        e = ci810_lock(c->file, 0x00, LOCK_BUDGET_US);
        if (!e && texture_owner != c) {
            e = ci810_quiescent(i810_drm_owner_device(c->owner));
            if (!e) e = texture_claim(c);
        } else if (!e) {
            volatile uint8_t *t = i810_drm_owner_aperture(c->owner, offset, bytes);
            if (!t) e = -EIO;
            else if (write) { memcpy((void *)t, data, bytes); texture_mark(offset - s->texture_offset, bytes); }
            else memcpy(data, (const void *)t, bytes);
        }
        int u = ci810_unlock(c->file);
        return e ? e : u;
    }
    volatile uint8_t *p = i810_drm_owner_aperture(c->owner, offset, bytes);
    if (!p) return -EIO;
    /* The CPU access waits for the engine as the client's i810 span code
     * does under LOCK_HARDWARE + i810RegetLockQuiescent (QUIESCENT). */
    e = ci810_lock(c->file, 0x02 /* _DRM_LOCK_QUIESCENT */, LOCK_BUDGET_US);
    if (e) { (void)ci810_unlock(c->file); return e; }
    if (write) memcpy((void *)p, data, bytes); else memcpy(data, (const void *)p, bytes);
    return ci810_unlock(c->file);
}

int i810_mesa_module_present(struct i810_mesa_module *c, bool back,
    const struct i810_mesa_surface *fb, const uint32_t (*r)[6], unsigned count)
{
    int e = alive(c);
    if (e) return e;
    if (!fb || !fb->pixels || !fb->width || !fb->height || (fb->bpp != 16 && fb->bpp != 32) ||
        (uint64_t)fb->width * (fb->bpp / 8) > fb->pitch ||
        (uint64_t)fb->pitch * fb->height > fb->bytes || (count && !r)) return -EINVAL;
    for (unsigned i = 0; i < count; i++) {
        if (!r[i][4] || !r[i][5] || r[i][0] > c->screen.width || r[i][4] > c->screen.width - r[i][0] ||
            r[i][1] > c->screen.height || r[i][5] > c->screen.height - r[i][1] ||
            r[i][2] > fb->width || r[i][4] > fb->width - r[i][2] ||
            r[i][3] > fb->height || r[i][5] > fb->height - r[i][3]) return -EINVAL;
    }
    uint32_t base = back ? c->screen.back_offset : c->screen.front_offset;
    const volatile uint8_t *src = i810_drm_owner_aperture(c->owner, base, c->screen.pitch * c->screen.height);
    if (!src) return -EIO;
    e = ci810_lock(c->file, 0x02, LOCK_BUDGET_US);
    if (e) { (void)ci810_unlock(c->file); return e; }
    for (unsigned i = 0; i < count; i++) for (uint32_t y = 0; y < r[i][5]; y++) {
        const volatile uint8_t *in = src + (r[i][1] + y) * c->screen.pitch + r[i][0] * 2;
        uint8_t *out = (uint8_t *)fb->pixels + (r[i][3] + y) * fb->pitch + r[i][2] * (fb->bpp / 8);
        if (fb->bpp == 16) memcpy(out, (const void *)in, r[i][4] * 2);
        else for (uint32_t x = 0; x < r[i][4]; x++) {
            uint16_t p; memcpy(&p, (const void *)(in + x * 2), 2);
            uint32_t red = p >> 11, green = (p >> 5) & 63, blue = p & 31;
            uint32_t pixel = ((red << 3 | red >> 2) << 16) | ((green << 2 | green >> 4) << 8) | (blue << 3 | blue >> 2);
            memcpy(out + x * 4, &pixel, 4);
        }
    }
    return ci810_unlock(c->file);
}
