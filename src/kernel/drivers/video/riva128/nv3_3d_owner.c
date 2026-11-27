/* SPDX-License-Identifier: MIT
 * CiukiOS: retained Riva 128 3D session. See nv3_3d_owner.h. */
#include "nv3_3d_owner.h"
#include <ciuki/abi.h>

static unsigned align_up(unsigned v) { return (v + NV3_3D_ALIGN - 1u) & ~(NV3_3D_ALIGN - 1u); }

int nv3_3d_plan(unsigned width, unsigned height, unsigned bpp, unsigned pitch_bytes,
                unsigned front_offset, unsigned ram_bytes, struct nv3_3d_layout *out)
{
    uint64_t color, back, depth, texture, usable;
    if (!out) return -EINVAL;
    if (bpp != 15 || front_offset || width < 256u || width > 1600u || height < 128u || height > 1200u ||
        (width & 7u) || pitch_bytes < width * 2u || (pitch_bytes & 63u) || pitch_bytes / 2u > 2048u)
        return -EOPNOTSUPP;
    if (ram_bytes <= NV3_3D_RESERVED_TOP || (ram_bytes & 1023u)) return -EINVAL;
    usable = ram_bytes - NV3_3D_RESERVED_TOP;
    color = (uint64_t)pitch_bytes * height;
    back = align_up((unsigned)color);
    depth = back + color;
    depth = (depth + NV3_3D_ALIGN - 1u) & ~(uint64_t)(NV3_3D_ALIGN - 1u);
    texture = depth + color;
    texture = (texture + NV3_3D_ALIGN - 1u) & ~(uint64_t)(NV3_3D_ALIGN - 1u);
    if (texture + NV3_3D_MIN_TEXTURE_BYTES > usable) return -ENOSPC;
    *out = (struct nv3_3d_layout){.width = width, .height = height, .bpp = bpp, .pitch = pitch_bytes,
        .usable_bytes = (unsigned)usable, .front = 0, .back = (unsigned)back, .depth = (unsigned)depth,
        .texture = (unsigned)texture, .cache = (unsigned)texture,
        .texture_bytes = (unsigned)(usable - texture)};
    return 0;
}

void nv3_3d_client_view(const struct nv3_3d_layout *l, struct nv3_3d_client_view *v)
{
    *v = (struct nv3_3d_client_view){.ram_kbytes = l->usable_bytes / 1024u, .bpp = l->bpp,
        .width = l->width, .height = l->height, .pitch_colour = l->pitch, .pitch_depth = l->pitch,
        .buffer_offset = {l->front, l->back, l->depth, l->texture, l->cache},
        .linear_size = l->usable_bytes};
}

static void clear_session(struct nv3_3d_owner *o)
{
    unsigned last = o->generation > o->last_generation ? o->generation : o->last_generation;
    unsigned char *p = (unsigned char *)o;
    for (unsigned long i = 0; i < sizeof(*o); ++i) p[i] = 0;
    o->last_generation = last;
}

int nv3_3d_owner_open(struct nv3_3d_owner *o, const struct nv3_3d_layout *l,
                      const struct nv3_3d_owner_ops *ops, unsigned client, unsigned *generation)
{
    struct nv3_3d_layout check;
    if (!o || !l || !ops || !client || !generation || !ops->io.read16 || !ops->io.write32 ||
        !ops->io.now_us || !ops->io.idle || !ops->copy_from || !ops->reset_graphics ||
        !ops->quarantine) return -EINVAL;
    if (o->state != NV3_3D_CLOSED) return -EBUSY;
    /* Recompute from the display owner's numbers: a layout that is not what the
     * planner produces is not the owner's. */
    if (nv3_3d_plan(l->width, l->height, l->bpp, l->pitch, l->front,
                    l->usable_bytes + NV3_3D_RESERVED_TOP, &check)) return -EINVAL;
    if (check.back != l->back || check.depth != l->depth || check.texture != l->texture ||
        check.cache != l->cache || check.texture_bytes != l->texture_bytes) return -EINVAL;
    if (o->last_generation == 0xffffffffu) return -EOVERFLOW;
    clear_session(o);
    o->layout = *l;
    o->ops = *ops;
    o->client = client;
    o->generation = ++o->last_generation;
    o->budget_us = 1000000u;
    o->binding = (struct nv3_3d_binding){.owner = client, .generation = o->generation, .width = l->width,
        .height = l->height, .bpp = l->bpp, .ram_bytes = l->usable_bytes,
        .front = {l->front, l->pitch}, .back = {l->back, l->pitch}, .depth = {l->depth, l->pitch},
        .texture_offset = l->texture, .texture_bytes = l->texture_bytes};
    o->state = NV3_3D_OPEN;
    *generation = o->generation;
    return 0;
}

static int touch_check(const struct nv3_3d_owner *o, unsigned client, unsigned generation)
{
    if (o->state != NV3_3D_OPEN || generation != o->generation) return -ESTALE;
    if (client != o->client) return -EPERM;
    return 0;
}

static void quarantine(struct nv3_3d_owner *o, const char *why)
{
    o->quarantined = 1;
    o->ops.quarantine(o->ops.ctx, why);
}

int nv3_3d_owner_submit(struct nv3_3d_owner *o, unsigned client, unsigned generation,
                        const void *client_pairs, unsigned pairs)
{
    int e;
    if (!o) return -EINVAL;
    e = touch_check(o, client, generation);
    if (e) return e;
    if (o->quarantined) return -EIO;
    if (o->busy) return -EBUSY;
    if (!client_pairs || !pairs || pairs > NV3_3D_MAX_PAIRS) return -EINVAL;
    o->busy = 1;
    /* One copy into kernel storage; the verified bytes ARE the executed bytes. */
    e = o->ops.copy_from(o->ops.ctx, o->stage, client_pairs, pairs * (unsigned)sizeof(o->stage[0]));
    if (e) { o->busy = 0; ++o->refusals; return e < 0 ? e : -EFAULT; }
    e = nv3_3d_verify(&o->binding, &o->vstate, o->stage, pairs);
    if (e) { o->busy = 0; ++o->refusals; return e < 0 ? e : -EINVAL; }
    o->engine_touched = 1;
    e = nv3_3d_execute(&o->ops.io, o->stage, pairs, o->budget_us);
    o->busy = 0;
    if (e) {
        ++o->executions_failed;
        quarantine(o, e == -EBUSY ? "engine_timeout" : "idle_failed");
        return e == -EBUSY ? -EBUSY : -EIO;
    }
    ++o->streams;
    o->pairs_accepted += pairs;
    return 0;
}

int nv3_3d_owner_revoke(struct nv3_3d_owner *o)
{
    int e;
    if (!o) return -EINVAL;
    if (o->state == NV3_3D_REVOKED || o->state == NV3_3D_HANDED_BACK) return 0;
    if (o->state != NV3_3D_OPEN) return -ESTALE;
    if (o->busy) return -EBUSY;
    /* Admission stops before the proof: a later submit sees REVOKED. The
     * session stays OPEN-but-closing only for this call. */
    o->busy = 1;
    e = o->engine_touched ? o->ops.io.idle(o->ops.io.ctx) : 0;
    o->busy = 0;
    if (e) { quarantine(o, "revoke_idle_failed"); return e < 0 ? e : -EIO; }
    o->state = NV3_3D_REVOKED;
    o->generation = 0;
    return 0;
}

/* The 2D objects after a 3D client: ROP copy, the full clip, both 2D surfaces
 * on the front buffer, as nv3SetSurfaces2D(0, 0) leaves them at mode setup. */
static unsigned handback_stream(const struct nv3_3d_layout *l, struct nv3_3d_pair *p)
{
    unsigned n = 0;
    p[n++] = (struct nv3_3d_pair){NV3_3D_ROP3, 0xccu};
    p[n++] = (struct nv3_3d_pair){NV3_3D_CLIP_TOPLEFT, 0u};
    p[n++] = (struct nv3_3d_pair){NV3_3D_CLIP_WIDTHHEIGHT, (l->height << 16) | l->width};
    p[n++] = (struct nv3_3d_pair){NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF2D_DST};
    p[n++] = (struct nv3_3d_pair){NV3_3D_SURFACE_OFFSET, l->front};
    p[n++] = (struct nv3_3d_pair){NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF2D_SRC};
    p[n++] = (struct nv3_3d_pair){NV3_3D_SURFACE_OFFSET, l->front};
    p[n++] = (struct nv3_3d_pair){NV3_3D_SET_OBJECT, NV3_3D_OBJ_TRIANGLE};
    return n;
}

int nv3_3d_owner_restore2d(struct nv3_3d_owner *o)
{
    struct nv3_3d_state fresh = {0};
    unsigned n;
    int e;
    if (!o) return -EINVAL;
    if (o->state == NV3_3D_HANDED_BACK) return 0;
    if (o->state != NV3_3D_REVOKED) return -EBUSY;
    if (o->busy) return -EBUSY;
    if (!o->engine_touched) { /* no stream ever reached the chip: nothing to hand back */
        o->state = NV3_3D_HANDED_BACK;
        return 0;
    }
    o->busy = 1;
    n = handback_stream(&o->layout, o->stage);
    /* The same grammar a client stream goes through: a defect in this canned
     * stream would be refused, never executed. */
    e = nv3_3d_verify(&o->binding, &fresh, o->stage, n);
    if (!e) e = nv3_3d_execute(&o->ops.io, o->stage, n, o->budget_us);
    if (!e) e = o->ops.reset_graphics(o->ops.ctx);
    o->busy = 0;
    if (e) { quarantine(o, "handback_failed"); return e < 0 ? e : -EIO; }
    o->quarantined = 0;
    o->state = NV3_3D_HANDED_BACK;
    return 0;
}

int nv3_3d_owner_close(struct nv3_3d_owner *o)
{
    if (!o) return -EINVAL;
    if (o->state == NV3_3D_CLOSED) return 0;
    if (o->state != NV3_3D_HANDED_BACK || o->busy) return -EBUSY;
    clear_session(o);
    return 0;
}
