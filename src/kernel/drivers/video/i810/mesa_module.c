/* SPDX-License-Identifier: MIT
 * fx-intelops round 4 item 3: Mesa i810 over the i810 DRM module (glue). */
#include "mesa_module.h"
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
#define BUFFER_BYTES 4096u                 /* I810_DMA_BUF_SZ of I810DRIScreenInit */

struct i810_mesa_module {
    struct i810_drm_owner *owner;
    struct ci810_file *file;
    struct i810_drm_screen screen;
};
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
    *info = (struct i810_mesa_module_screen){ .chipset = s.device_id, .width = s.width, .height = s.height,
        .pitch = s.pitch, .front = s.front_offset, .back = s.back_offset, .depth = s.depth_offset,
        .texture = s.texture_offset, .texture_bytes = s.texture_bytes };
    *out = c;
    return 0;
}
int i810_mesa_module_close(struct i810_mesa_module *c)
{
    if (!c) return 0;
    int e = ci810_close(c->file);            /* drm_file_free: lock release, buffer reclaim */
    if (e) return e;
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
    e = ci810_lock(c->file, 0, LOCK_BUDGET_US);
    if (e) return e;
    drm_i810_sarea_t *s = shared(c);
    if (!s) { (void)ci810_unlock(c->file); return -ENODEV; }
    copy_in(c, s, &w->state);
    if (command == DRM_I810_VERTEX) {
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
    } else if (command == DRM_I810_CLEAR) {
        drm_i810_clear_t clear = w->clear;
        e = ci810_ioctl(c->file, DRM_I810_CLEAR, &clear);
    } else {
        e = ci810_ioctl(c->file, command, NULL);
    }
    if (e > 0) e = 0;
    w->state = *s;                                    /* what the client reads from the SAREA */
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
    volatile uint8_t *p = i810_drm_owner_aperture(c->owner, offset, bytes);
    if (!p) return -EIO;
    /* The CPU access waits for the engine as the client's i810 span code
     * does under LOCK_HARDWARE + i810RegetLockQuiescent (QUIESCENT). */
    e = ci810_lock(c->file, 0x02 /* _DRM_LOCK_QUIESCENT */, LOCK_BUDGET_US);
    if (e) return e;
    if (write) memcpy((void *)p, data, bytes); else memcpy(data, (const void *)p, bytes);
    return ci810_unlock(c->file);
}
