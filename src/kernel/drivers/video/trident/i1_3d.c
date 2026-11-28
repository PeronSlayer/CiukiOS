/* SPDX-License-Identifier: MIT
 * CiukiOS: retained CyberBlade i1 3D session. See i1_3d.h. Flow control is the
 * executor of historical/trident_submit.c: the command-buffer-full and PCI
 * write-buffer-not-empty bits of the GE status (VT8601A rev.1.82 p.113) are
 * polled before every word, never the setup engine's busy bit inside a
 * vertex stream, and the engine is drained between records. */
#include "i1_3d.h"
#include <ciuki/abi.h>

#define TRI1_STATUS 0x2120u
#define TRI1_STATUS_BLOCKED 0x02800000u

static unsigned tri1_align_up(unsigned v) { return (v + TRI1_ALIGN - 1u) & ~(TRI1_ALIGN - 1u); }

int tri1_plan(unsigned width, unsigned height, unsigned cpp, unsigned pitch_bytes,
              unsigned front_offset, unsigned vram_bytes, struct tri1_layout *out)
{
    if (!out) return -EINVAL;
    if ((cpp != 2 && cpp != 4) || width < 320 || width > 2048 || height < 200 || height > 1536 ||
        pitch_bytes < width * cpp || (pitch_bytes % (8u * cpp)) || pitch_bytes / cpp > 4088 ||
        (front_offset & 7u) || front_offset >= 0x800000u)
        return -EOPNOTSUPP;
    if (vram_bytes <= TRI1_RESERVED_TOP || (vram_bytes & 4095u)) return -EINVAL;
    const uint64_t usable = vram_bytes - TRI1_RESERVED_TOP;
    const uint64_t colour = (uint64_t)pitch_bytes * height;
    const uint64_t back = tri1_align_up((unsigned)((uint64_t)front_offset + colour));
    uint64_t depth = tri1_align_up((unsigned)(back + colour));
    /* 24-bit Z in a 32-bit slot when the heap still fits, else 16-bit. */
    for (unsigned zcpp = 4; zcpp >= 2; zcpp -= 2) {
        const uint64_t zpitch = (uint64_t)(pitch_bytes / cpp) * zcpp, zbytes = zpitch * height;
        uint64_t texture = depth + zbytes;
        texture = (texture + TRI1_ALIGN - 1u) & ~(uint64_t)(TRI1_ALIGN - 1u);
        if (back >= 0x800000u || depth >= 0x800000u || texture + TRI1_MIN_TEXTURE_BYTES > usable) {
            if (zcpp == 2) return back >= 0x800000u || depth >= 0x800000u ? -EOPNOTSUPP : -ENOSPC;
            continue;
        }
        *out = (struct tri1_layout){.width = width, .height = height, .cpp = cpp, .pitch = pitch_bytes,
            .vram_bytes = vram_bytes, .front = front_offset, .back = (unsigned)back, .depth = (unsigned)depth,
            .texture = (unsigned)texture, .depth_cpp = zcpp, .depth_pitch = (unsigned)zpitch,
            .texture_bytes = (unsigned)(usable - texture)};
        return 0;
    }
    return -ENOSPC;
}

static void tri1_clear_session(struct tri1_owner *o)
{
    const unsigned last = o->generation > o->last_generation ? o->generation : o->last_generation;
    unsigned char *p = (unsigned char *)o;
    for (unsigned long i = 0; i < sizeof(*o); ++i) p[i] = 0;
    o->last_generation = last;
}

int tri1_open(struct tri1_owner *o, const struct tri1_layout *l, const struct tri1_ops *ops,
              unsigned client, unsigned *generation)
{
    struct tri1_layout check;
    if (!o || !l || !ops || !client || !generation || !ops->io.read32 || !ops->io.write32 ||
        !ops->io.now_us || !ops->io.idle || !ops->copy_from || !ops->vram || !ops->restore2d ||
        !ops->quarantine) return -EINVAL;
    if (o->state != TRI1_CLOSED) return -EBUSY;
    if (!gpuhist_trident_blade_engine(l->device)) return -EINVAL;
    /* A layout that is not what the planner produces is not the owner's. */
    if (tri1_plan(l->width, l->height, l->cpp, l->pitch, l->front, l->vram_bytes, &check) ||
        check.back != l->back || check.depth != l->depth || check.texture != l->texture ||
        check.depth_cpp != l->depth_cpp || check.depth_pitch != l->depth_pitch ||
        check.texture_bytes != l->texture_bytes) return -EINVAL;
    if (o->last_generation == 0xffffffffu) return -EOVERFLOW;
    tri1_clear_session(o);
    o->layout = *l;
    o->ops = *ops;
    o->client = client;
    o->generation = ++o->last_generation;
    o->budget_us = 1000000u;
    o->binding = (struct gpuhist_trident_binding){.owner = client, .generation = o->generation,
        .device = l->device, .width = l->width, .height = l->height, .framebuffer_bytes = l->vram_bytes,
        .x2 = l->width, .y2 = l->height,
        .colour = {.owner = client, .generation = o->generation, .offset = l->front,
                   .bytes = l->pitch * l->height, .pitch = l->pitch, .cpp = l->cpp},
        .back = {.owner = client, .generation = o->generation, .offset = l->back,
                 .bytes = l->pitch * l->height, .pitch = l->pitch, .cpp = l->cpp},
        .depth = {.owner = client, .generation = o->generation, .offset = l->depth,
                  .bytes = l->depth_pitch * l->height, .pitch = l->depth_pitch, .cpp = l->depth_cpp},
        .texture = {.owner = client, .generation = o->generation, .offset = l->texture,
                    .bytes = l->texture_bytes}};
    o->state = TRI1_OPEN;
    *generation = o->generation;
    return 0;
}

static int tri1_touch_check(const struct tri1_owner *o, unsigned client, unsigned generation)
{
    if (o->state != TRI1_OPEN || generation != o->generation) return -ESTALE;
    if (client != o->client) return -EPERM;
    return 0;
}
static void tri1_quarantine(struct tri1_owner *o, const char *why)
{
    o->quarantined = 1;
    o->ops.quarantine(o->ops.ctx, why);
}
static int tri1_past(const struct tri1_io *io, uint64_t start, uint64_t budget)
{
    const uint64_t now = io->now_us(io->ctx);
    return now < start || now - start >= budget;
}
/* Ordered execution of a stream the verifier accepted. */
static int tri1_execute(struct tri1_owner *o, unsigned pairs)
{
    const struct tri1_io *io = &o->ops.io;
    const uint64_t start = io->now_us(io->ctx);
    for (unsigned at = 0; at < pairs;) {
        const int n = gpuhist_trident_record_pairs(&o->binding, &o->stage[at], pairs - at);
        if (n <= 0) return -EINVAL; /* cannot happen after verify; never guess a boundary */
        int e = io->idle(io->ctx);
        if (e) return e < 0 ? e : -EIO;
        for (int i = 0; i < n; ++i) {
            for (;;) {
                uint32_t status;
                e = io->read32(io->ctx, TRI1_STATUS, &status);
                if (e) return e < 0 ? e : -EIO;
                if (!(status & TRI1_STATUS_BLOCKED)) break;
                if (tri1_past(io, start, o->budget_us)) return -EBUSY;
            }
            e = io->write32(io->ctx, o->stage[at + i].reg, o->stage[at + i].value);
            if (e) return e < 0 ? e : -EIO;
            o->engine_touched = 1;
        }
        at += (unsigned)n;
    }
    return io->idle(io->ctx);
}

int tri1_submit(struct tri1_owner *o, unsigned client, unsigned generation,
                const void *client_pairs, unsigned pairs)
{
    int e;
    if (!o) return -EINVAL;
    e = tri1_touch_check(o, client, generation);
    if (e) return e;
    if (o->quarantined) return -EIO;
    if (o->busy) return -EBUSY;
    if (!client_pairs || !pairs || pairs > GPUHIST_TRIDENT_MAX_PAIRS) return -EINVAL;
    o->busy = 1;
    /* One copy into kernel storage: the verified bytes ARE the executed bytes. */
    e = o->ops.copy_from(o->ops.ctx, o->stage, client_pairs, pairs * (unsigned)sizeof(o->stage[0]));
    if (e) { o->busy = 0; ++o->refusals; return e < 0 ? e : -EFAULT; }
    e = gpuhist_trident_verify(&o->binding, o->stage, pairs);
    if (e) { o->busy = 0; ++o->refusals; return e < 0 ? e : -EINVAL; }
    e = tri1_execute(o, pairs);
    o->busy = 0;
    if (e) {
        ++o->executions_failed;
        tri1_quarantine(o, e == -EBUSY ? "engine_timeout" : "idle_failed");
        return e == -EBUSY ? -EBUSY : -EIO;
    }
    ++o->streams;
    o->pairs_accepted += pairs;
    return 0;
}

int tri1_idle(struct tri1_owner *o, unsigned client, unsigned generation)
{
    int e;
    if (!o) return -EINVAL;
    e = tri1_touch_check(o, client, generation);
    if (e) return e;
    if (o->quarantined) return -EIO;
    if (o->busy) return -EBUSY;
    o->busy = 1;
    e = o->engine_touched ? o->ops.io.idle(o->ops.io.ctx) : 0;
    o->busy = 0;
    if (e) { tri1_quarantine(o, "client_idle_failed"); return e < 0 ? e : -EIO; }
    return 0;
}

int tri1_transfer(struct tri1_owner *o, unsigned client, unsigned generation, unsigned region,
                  unsigned offset, void *buffer, unsigned bytes, bool write)
{
    unsigned base, size;
    int e = o ? tri1_touch_check(o, client, generation) : -EINVAL;
    if (e) return e;
    if (o->quarantined) return -EIO;
    if (o->busy) return -EBUSY;
    if (!buffer || !bytes || bytes > TRI1_MAX_TRANSFER) return -EINVAL;
    switch (region) {
    case TRI1_TEXTURE: base = o->layout.texture; size = o->layout.texture_bytes; break;
    case TRI1_FRONT: base = o->layout.front; size = o->layout.pitch * o->layout.height; break;
    case TRI1_BACK: base = o->layout.back; size = o->layout.pitch * o->layout.height; break;
    case TRI1_DEPTH: base = o->layout.depth; size = o->layout.depth_pitch * o->layout.height; break;
    default: return -EINVAL;
    }
    if (offset > size || bytes > size - offset) return -EINVAL;
    /* A CPU access never overlaps queued engine work. */
    o->busy = 1;
    e = o->engine_touched ? o->ops.io.idle(o->ops.io.ctx) : 0;
    if (!e) e = o->ops.vram(o->ops.ctx, base + offset, buffer, bytes, write);
    o->busy = 0;
    if (e) { tri1_quarantine(o, "transfer_failed"); return e < 0 ? e : -EIO; }
    return 0;
}

int tri1_revoke(struct tri1_owner *o)
{
    int e;
    if (!o) return -EINVAL;
    if (o->state == TRI1_REVOKED || o->state == TRI1_HANDED_BACK) return 0;
    if (o->state != TRI1_OPEN) return -ESTALE;
    if (o->busy) return -EBUSY;
    o->busy = 1;
    e = o->engine_touched ? o->ops.io.idle(o->ops.io.ctx) : 0;
    o->busy = 0;
    if (e) { tri1_quarantine(o, "revoke_idle_failed"); return e < 0 ? e : -EIO; }
    o->state = TRI1_REVOKED;
    o->generation = 0;
    return 0;
}

int tri1_restore2d(struct tri1_owner *o)
{
    int e;
    if (!o) return -EINVAL;
    if (o->state == TRI1_HANDED_BACK) return 0;
    if (o->state != TRI1_REVOKED || o->busy) return -EBUSY;
    if (!o->engine_touched) { o->state = TRI1_HANDED_BACK; return 0; }
    o->busy = 1;
    e = o->ops.io.idle(o->ops.io.ctx);
    if (!e) e = o->ops.restore2d(o->ops.ctx);
    if (!e) e = o->ops.io.idle(o->ops.io.ctx);
    o->busy = 0;
    if (e) { tri1_quarantine(o, "handback_failed"); return e < 0 ? e : -EIO; }
    o->quarantined = 0;
    o->state = TRI1_HANDED_BACK;
    return 0;
}

int tri1_close(struct tri1_owner *o)
{
    if (!o) return -EINVAL;
    if (o->state == TRI1_CLOSED) return 0;
    if (o->state != TRI1_HANDED_BACK || o->busy) return -EBUSY;
    tri1_clear_session(o);
    return 0;
}
