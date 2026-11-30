/* SPDX-License-Identifier: MIT
 * CiukiOS: retained Intel740 3D session. See i740_3d_owner.h. */
#include "i740_3d_owner.h"
#include <ciuki/abi.h>

static uint64_t align_up(uint64_t v) { return (v + I740_3D_ALIGN - 1u) & ~(uint64_t)(I740_3D_ALIGN - 1u); }

int i740_3d_plan(unsigned width, unsigned height, unsigned bpp, unsigned pitch_bytes,
                 unsigned front_offset, unsigned reserved_end, unsigned local_bytes, uint32_t texture_bus,
                 uint32_t texture_bytes, struct i740_3d_layout *out)
{
    uint64_t size, back, depth, first;
    if (!out) return -EINVAL;
    if (bpp != 16 || width < 320u || width > 1600u || height < 200u || height > 1200u ||
        pitch_bytes < width * 2u || (pitch_bytes & 7u) || pitch_bytes > 4088u || (front_offset & 7u))
        return -EOPNOTSUPP;
    if ((texture_bytes || texture_bus) &&
        (texture_bytes < I740_3D_MIN_TEXTURE_BYTES || (texture_bus & 4095u) ||
         (uint64_t)texture_bus + texture_bytes > 0x100000000ull))
        return -EINVAL;
    size = (uint64_t)pitch_bytes * height;
    first = (uint64_t)front_offset + size;
    if (reserved_end > first) first = reserved_end;
    back = align_up(first);
    depth = align_up(back + size);
    if (depth + size > local_bytes) return -ENOSPC;
    *out = (struct i740_3d_layout){.width = width, .height = height, .pitch = pitch_bytes,
        .local_bytes = local_bytes, .reserved_end = reserved_end, .front = front_offset,
        .back = (unsigned)back, .depth = (unsigned)depth,
        .texture_bus = texture_bus, .texture_bytes = texture_bytes};
    return 0;
}

uint32_t i740_agp_mode(uint32_t bridge_status, uint32_t device_status, bool force_1x)
{
    uint32_t common = bridge_status & device_status & 3u, rate, rq;
    if (bridge_status & 8u) return 0;                         /* AGP 3.0 mode: rate bits mean 4x/8x */
    if (force_1x) common &= 1u;
    rate = common & 2u ? 2u : common & 1u ? 1u : 0u;
    if (!rate) return 0;
    rq = bridge_status >> 24 < device_status >> 24 ? bridge_status >> 24 : device_status >> 24;
    return rq << 24 | (bridge_status & device_status & 0x200u) | rate;
}
uint32_t i740_agp_texture_budget(uint32_t ram_pages, uint32_t aperture_bytes, uint32_t memory_allowed)
{
    uint64_t mib = ((uint64_t)ram_pages * 4096u + (1u << 20) - 1u) >> 20;
    uint64_t budget = mib << 20 > I740_AGP_RAM_RESERVE ? (mib << 20) - I740_AGP_RAM_RESERVE : 0;
    if (budget > aperture_bytes) budget = aperture_bytes;
    if (budget < I740_AGP_TEXTURE_FLOOR) budget = I740_AGP_TEXTURE_FLOOR;
    if (memory_allowed && budget > memory_allowed) budget = memory_allowed;
    if (budget > aperture_bytes) budget = aperture_bytes;
    if (budget > I740_AGP_TEXTURE_MAX) budget = I740_AGP_TEXTURE_MAX;
    budget &= ~(uint64_t)(I740_AGP_COMMIT_BYTES - 1u);
    return budget < I740_3D_MIN_TEXTURE_BYTES ? 0 : (uint32_t)budget;
}

static const uint16_t prologue_values[I740_3D_REGS] = {
    [0x00] = 0x000f, [0x04] = 2, [0x0a] = 4, [0x0e] = 1, [0x0f] = 1, [0x10] = 1, [0x11] = 1,
    [0x12] = 3, [0x13] = 0x78, [0x15] = 2, [0x16] = 1, [0x17] = 1, [0x18] = 2, [0x1a] = 8,
    [0x1b] = 3, [0x1e] = 2, [0x20] = 1,
};

unsigned i740_3d_prologue(uint32_t *out, unsigned room)
{
    unsigned n = 0;
    if (!out || room < I740_3D_PROLOGUE_DWORDS) return 0;
    out[n++] = I740_3D_FLUSH;
    for (unsigned r = 0; r < I740_3D_REGS; ++r) out[n++] = I740_3D_STATE(r, prologue_values[r]);
    out[n++] = I740_3D_FLUSH;
    return n;
}

static void clear_session(struct i740_3d_owner *o)
{
    unsigned last = o->generation > o->last_generation ? o->generation : o->last_generation;
    uint32_t seq = o->fence_seq;
    unsigned char *p = (unsigned char *)o;
    for (unsigned long i = 0; i < sizeof(*o); ++i) p[i] = 0;
    o->last_generation = last;
    o->fence_seq = seq; /* a late store of an earlier session never matches a new value */
}

int i740_3d_owner_open(struct i740_3d_owner *o, const struct i740_3d_layout *l,
                       const struct i740_3d_owner_ops *ops, unsigned client, unsigned *generation)
{
    struct i740_3d_layout check;
    if (!o || !l || !ops || !client || !generation || !ops->io.read8 || !ops->io.write32 ||
        !ops->io.now_us || !ops->io.idle || !ops->io.publish || !ops->io.fence || !ops->copy_from ||
        !ops->reset_graphics || !ops->quarantine || !ops->batch.cpu || !ops->batch.fence_cpu ||
        (ops->batch.bus & 4095u) || (ops->batch.fence_bus & 3u))
        return -EINVAL;
    if (o->state != I740_3D_CLOSED) return -EBUSY;
    /* Recompute from the display owner's numbers: anything else is not the owner's layout. */
    if (i740_3d_plan(l->width, l->height, 16, l->pitch, l->front, l->reserved_end, l->local_bytes,
                     l->texture_bus, l->texture_bytes, &check)) return -EINVAL;
    if (check.back != l->back || check.depth != l->depth) return -EINVAL;
    if (o->last_generation == 0xffffffffu) return -EOVERFLOW;
    clear_session(o);
    o->layout = *l;
    o->ops = *ops;
    o->client = client;
    o->generation = ++o->last_generation;
    o->budget_us = 1000000u;
    o->binding = (struct i740_3d_binding){.owner = client, .generation = o->generation, .width = l->width,
        .height = l->height, .pitch = l->pitch, .front = l->front, .back = l->back, .depth = l->depth,
        .local_bytes = l->local_bytes, .texture_bus = l->texture_bus, .texture_bytes = l->texture_bytes};
    o->state = I740_3D_OPEN;
    *generation = o->generation;
    return 0;
}

static int touch_check(const struct i740_3d_owner *o, unsigned client, unsigned generation)
{
    if (o->state != I740_3D_OPEN || generation != o->generation) return -ESTALE;
    if (client != o->client) return -EPERM;
    if (o->quarantined) return -EIO;
    if (o->busy) return -EBUSY;
    return 0;
}

static int run(struct i740_3d_owner *o, const uint32_t *words, unsigned n)
{
    int e;
    o->engine_touched = 1;
    if (++o->fence_seq == 0) o->fence_seq = 1;
    e = i740_3d_execute(&o->ops.io, &o->ops.batch, words, n, o->fence_seq, o->budget_us);
    if (e == -EINVAL) return e; /* the batch layout refused it before any write: no engine state changed */
    if (e) {
        o->executions_failed++;
        o->quarantined = 1;
        o->ops.quarantine(o->ops.ctx, e == -EBUSY ? "i740 3D batch stalled" : "i740 3D idle proof failed");
        return e == -EBUSY ? -EBUSY : -EIO;
    }
    return 0;
}

int i740_3d_owner_submit(struct i740_3d_owner *o, unsigned client, unsigned generation,
                         const void *client_words, unsigned dwords)
{
    struct i740_3d_state next;
    int e;
    if (!o) return -EINVAL;
    e = touch_check(o, client, generation);
    if (e) return e;
    if (!client_words || !dwords || dwords > I740_3D_MAX_DWORDS) return -EINVAL;
    o->busy = 1;
    if (!o->prologue_done) {
        /* Register contents are unknown at open: program every documented default
         * through the same verifier before the client's first stream. */
        unsigned n = i740_3d_prologue(o->stage, I740_3D_MAX_DWORDS);
        struct i740_3d_state fresh = {0};
        if (!n || i740_3d_verify(&o->binding, &fresh, o->stage, n)) { o->busy = 0; return -EINVAL; }
        e = run(o, o->stage, n);
        if (e) { o->busy = 0; return e; }
        o->vstate = fresh;
        o->prologue_done = 1;
    }
    if (o->ops.copy_from(o->ops.ctx, o->stage, client_words, dwords * 4u)) { o->busy = 0; return -EFAULT; }
    next = o->vstate;
    if (i740_3d_verify(&o->binding, &next, o->stage, dwords)) {
        o->refusals++;
        o->busy = 0;
        return -EINVAL;
    }
    e = run(o, o->stage, dwords);
    if (!e) {
        o->vstate = next;
        o->streams++;
        o->dwords_accepted += dwords;
    }
    o->busy = 0;
    return e;
}

int i740_3d_owner_revoke(struct i740_3d_owner *o)
{
    if (!o || o->busy) return -EBUSY;
    if (o->state == I740_3D_CLOSED || o->state == I740_3D_HANDED_BACK) return o->state == I740_3D_CLOSED ? -EINVAL : 0;
    o->state = I740_3D_REVOKED;
    if (o->engine_touched && o->ops.io.idle(o->ops.io.ctx)) {
        o->quarantined = 1;
        o->ops.quarantine(o->ops.ctx, "i740 3D revoke: idle proof failed");
        return -EIO;
    }
    o->quarantined = 0;
    return 0;
}

int i740_3d_owner_restore2d(struct i740_3d_owner *o)
{
    int e;
    if (!o || o->busy) return -EBUSY;
    if (o->state == I740_3D_HANDED_BACK) return 0;
    if (o->state != I740_3D_REVOKED || o->quarantined) return -EINVAL;
    if (o->engine_touched && o->ops.io.idle(o->ops.io.ctx)) {
        o->quarantined = 1;
        o->ops.quarantine(o->ops.ctx, "i740 3D hand-back: idle proof failed");
        return -EIO;
    }
    e = o->ops.reset_graphics(o->ops.ctx);
    if (e) return e;
    o->state = I740_3D_HANDED_BACK;
    return 0;
}

int i740_3d_owner_close(struct i740_3d_owner *o)
{
    if (!o) return -EINVAL;
    if (o->state == I740_3D_CLOSED) return 0;
    if (o->state != I740_3D_HANDED_BACK) return -EBUSY;
    clear_session(o);
    return 0;
}
