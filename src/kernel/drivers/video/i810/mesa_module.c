/* SPDX-License-Identifier: MIT
 * fx-intelops round 4 item 3: Mesa i810 over the i810 DRM module (glue). */
#include "mesa_module.h"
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

/* A client waits for the DRM lock as drmGetLock does, bounded. */
#define LOCK_BUDGET_US 1000000u
#define TEXTURE_CHUNK (1u << 20) /* backing granularity, not a texture-heap limit */
#define BUFFER_BYTES 4096u                 /* I810_DMA_BUF_SZ of I810DRIScreenInit */

struct i810_mesa_module {
    struct i810_drm_owner *owner;
    struct ci810_file *file;
    struct i810_drm_screen screen;
    uint32_t storage;
    uint8_t **textures;
    uint32_t texture_chunks;
    uint32_t texture_first, texture_end;
};
static struct i810_mesa_module *texture_owner;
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
static void textures_free(struct i810_mesa_module *c)
{
    if (!c->textures) return;
    for (uint32_t i = 0; i < c->texture_chunks; i++) i810_drm_owner_free(c->owner, c->textures[i]);
    i810_drm_owner_free(c->owner, c->textures); c->textures = NULL;
}
static void texture_copy(struct i810_mesa_module *c, uint32_t at, void *data, uint32_t bytes, bool write)
{
    for (uint32_t n = 0; n < bytes;) {
        uint32_t pos = at + n, offset = pos % TEXTURE_CHUNK;
        uint32_t span = TEXTURE_CHUNK - offset < bytes - n ? TEXTURE_CHUNK - offset : bytes - n;
        uint8_t *p = c->textures[pos / TEXTURE_CHUNK] + offset;
        if (write) memcpy(p, (uint8_t *)data + n, span); else memcpy((uint8_t *)data + n, p, span);
        n += span;
    }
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
     * private plane on that boundary too, including non-tile-height modes. */
    uint64_t plane = ((uint64_t)s.pitch * ((s.height + 15u) & ~15u) + 4095u) & ~4095ull;
    uint64_t bytes = plane * 3;
    c->texture_chunks = s.texture_bytes / TEXTURE_CHUNK + !!(s.texture_bytes % TEXTURE_CHUNK);
    c->textures = i810_drm_owner_alloc(o, (size_t)c->texture_chunks * sizeof(*c->textures));
    if (c->textures) for (uint32_t i = 0; i < c->texture_chunks; i++) {
        uint32_t left = s.texture_bytes - i * TEXTURE_CHUNK;
        c->textures[i] = i810_drm_owner_alloc(o, left < TEXTURE_CHUNK ? left : TEXTURE_CHUNK);
        if (!c->textures[i]) { textures_free(c); break; }
    }
    if (!c->textures) { (void)ci810_close(c->file); i810_drm_owner_free(o, c); return -ENOMEM; }
    c->texture_first = s.texture_bytes;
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
        (void)ci810_close(c->file); textures_free(c); i810_drm_owner_free(o, c); return e;
    }
    c->screen.front_offset = base;
    c->screen.back_offset = base + (uint32_t)plane;
    c->screen.depth_offset = base + (uint32_t)plane * 2;
    *info = (struct i810_mesa_module_screen){ .chipset = s.device_id, .width = s.width, .height = s.height,
        .pitch = s.pitch, .front = c->screen.front_offset, .back = c->screen.back_offset, .depth = c->screen.depth_offset,
        .texture = c->screen.texture_offset, .texture_bytes = s.texture_bytes };
    *out = c;
    return 0;
}
int i810_mesa_module_close(struct i810_mesa_module *c)
{
    if (!c) return 0;
    int e;
    e = ci810_lock(c->file, 0x02, LOCK_BUDGET_US);
    if (e) { (void)ci810_unlock(c->file); return e; }
    (void)ci810_unlock(c->file);
    struct cm_i810_glx_wire exit = {.version = CM_I810_GLX_VERSION, .op = CM_GLX_EXIT};
    e = i810_drm_owner_glx(c->owner, c, &exit, sizeof(exit));
    if (e && e != -EOPNOTSUPP) return e;
    if (c->storage) {
        e = ci810_lock(c->file, 0x02, LOCK_BUDGET_US);
        if (e) { (void)ci810_unlock(c->file); return e; }
        e = ci810_storage_free(c->file, c->storage);
        (void)ci810_unlock(c->file);
        if (e) return e;
        c->storage = 0;
    }
    e = ci810_close(c->file);            /* drm_file_free: lock release, buffer reclaim */
    if (e) return e;
    if (texture_owner == c) texture_owner = NULL;
    textures_free(c);
    i810_drm_owner_free(c->owner, c);
    return 0;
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
    /* The X master's original texture heap retains its full advertised
     * size. Each process owns a RAM image; retire the previous reader before
     * publishing this image into the original AGP heap. No GTT is replaced. */
    uint32_t first = texture_owner == c ? c->texture_first : 0;
    uint32_t end = texture_owner == c ? c->texture_end : c->screen.texture_bytes;
    if (first < end) {
        volatile void *view = i810_drm_owner_aperture(c->owner, c->screen.texture_offset + first, end - first);
        if (!view) { (void)ci810_unlock(c->file); return -EIO; }
        texture_copy(c, first, (void *)view, end - first, false);
    }
    texture_owner = c; c->texture_first = c->screen.texture_bytes; c->texture_end = 0;
    drm_i810_sarea_t saved = *s;
    struct ci810_target target = {c->screen.front_offset, c->screen.back_offset, c->screen.depth_offset,
        c->screen.width, c->screen.height, c->screen.pitch, c->screen.pitch_bits, 0};
    e = ci810_target_exchange(c->file, &target);
    if (e) { (void)ci810_unlock(c->file); return e; }
    copy_in(c, s, &w->state);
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
    int restore = ci810_target_exchange(c->file, &target);
    int u = ci810_unlock(c->file);
    return e ? e : restore ? restore : u;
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
        uint32_t at = offset - s->texture_offset;
        if (write) {
            texture_copy(c, at, data, bytes, true);
            if (at < c->texture_first) c->texture_first = at;
            if (at + bytes > c->texture_end) c->texture_end = at + bytes;
        } else texture_copy(c, at, data, bytes, false);
        return 0;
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
