/* SPDX-License-Identifier: MIT
 * Execute the existing CiukiOS colour additions, never the original empty
 * DRM skeleton. See gpu-historical-ports.md, Round 12 execution contract. */
#include "trident_submit.h"
#include "dri_owner.h"
#include "trident_xp_dma.h"
#include <ciuki/abi.h>

static int ready(drm_device_t *d)
{
    int e = dri1_dma_live(d);
    if (e) return e;
    uint64_t now = d->platform->now_us(d->platform->ctx);
    if (now < d->start_us || now - d->start_us >= DRI1_DMA_WAIT_US)
        return dri1_dma_fault(d, -EBUSY);
    return 0;
}

static int drain(drm_device_t *d)
{
    int e = dri1_dma_idle(d);
    if (e) {
        d->quarantined = true;
        return dri1_dma_fault(d, e);
    }
    return ready(d);
}

static int write_ready(drm_device_t *d, unsigned device)
{
    /* VT8601A rev.1.82 p.113: command buffer full and PCI write buffer
     * nonempty. Blade-engine bits (the same status register on every chip of
     * the engine), never XP's completion vocabulary. Do not wait for
     * setup-engine idle inside a partial vertex stream. */
    if (!gpuhist_trident_blade_engine(device)) return ready(d);
    for (;;) {
        int e = ready(d);
        if (e) return e;
        uint32_t status = dri1_dma_read(d, (uintptr_t)d->maps[1].handle + 0x2120);
        e = ready(d); /* read/provider may lose authority or use the deadline */
        if (e) return e;
        if (!(status & 0x02800000u)) return 0;
        /* Shared request budget, including when the clock stops. No
         * per-word restart and no hardware wait-mask/reset writes. */
        dri1_dma_delay(d, 1);
        if (d->error) return d->error;
    }
}

static int execute(drm_device_t *d, const struct gpuhist_trident_binding *binding,
                   const struct gpuhist_trident_submission *request)
{
    const struct gpuhist_trident_binding target = *binding;
    const struct gpuhist_trident_submission r = *request;
    if (r.context < 0 || r.index >= d->buffer_count || !r.pairs ||
        r.pairs > GPUHIST_TRIDENT_MAX_PAIRS ||
        r.pairs > d->buffer_bytes / sizeof(struct gpuhist_trident_pair))
        return -EINVAL;
    const unsigned bytes = r.pairs * sizeof(struct gpuhist_trident_pair);
    int e = dri1_dma_prepare(d, r.index, bytes);
    if (e) return e < 0 ? e : -EIO;
    drm_buf_t *b = &d->buffers[r.index];
    const struct gpuhist_trident_pair *copy = b->address;
    e = gpuhist_trident_verify(&target, copy, r.pairs);
    if (e) return e;
    /* Check the WHOLE stream against the actual retained MMIO mapping,
     * including a hostile suffix, before entering the first write. */
    for (unsigned i = 0; i < r.pairs; ++i)
        if (copy[i].reg > d->maps[1].size - 4) return -EINVAL;
    /* Records are the verifier's: the same function that admitted the stream
     * gives every record boundary, so no length is taken from the copy. */
    for (unsigned at = 0; at < r.pairs;) {
        int n = gpuhist_trident_record_pairs(&target, &copy[at], r.pairs - at);
        if (n <= 0) return n ? n : -EINVAL;
        e = drain(d);
        if (e) return e;
        for (int i = 0; i < n; ++i) {
            const struct gpuhist_trident_pair *p = &copy[at + i];
            e = write_ready(d, target.device);
            if (e) return e;
            if (!at && !i) {
                b->used = (int)bytes;
                b->pending = 1;
                d->dma->this_buffer = b;
            }
            dri1_dma_write(d, (uintptr_t)d->maps[1].handle + p->reg, p->value);
            if (d->error) return d->error;
        }
        at += (unsigned)n;
    }
    e = drain(d);
    if (e) return e;
    dri1_dma_complete(d);
    return 0;
}

int gpuhist_trident_dma_submit(drm_device_t *d, unsigned owner,
                              const struct gpuhist_trident_binding *binding,
                              const struct gpuhist_trident_submission *client)
{
    if (!d || !d->platform || !binding || !client || !d->platform->context ||
        d->dev_private) return -EINVAL;
    int e = dri1_dma_begin(d, owner);
    if (e) return e;
    if (d->dma->this_buffer || d->dma->next_buffer || d->task.routine) return -EBUSY;
    /* Kernel pins are not borrowed across a sleeping callback as mutable
     * verification state. This copy authenticates nothing by itself. */
    const struct gpuhist_trident_binding target = *binding;
    if (target.owner != owner || target.generation != d->generation) return -EACCES;
    struct gpuhist_trident_submission r;
    e = d->platform->copy_from(d->platform->ctx, &r, client, sizeof(r));
    if (e) return e < 0 ? e : -EFAULT;
    e = dri1_dma_submission_begin(d, owner, r.context);
    if (e) return e;
    return dri1_dma_submission_end(d, execute(d, &target, &r));
}

/* ---- fx-tridentxp round 3: the XP command DMA on the DRI1 core ------------------------------------------ */
static int xp_read32(void *ctx, unsigned offset, uint32_t *value)
{
    drm_device_t *d = ctx;
    *value = dri1_dma_read(d, (uintptr_t)d->maps[1].handle + offset);
    return d->error;
}
static int xp_write32(void *ctx, unsigned offset, uint32_t value)
{
    drm_device_t *d = ctx;
    dri1_dma_write(d, (uintptr_t)d->maps[1].handle + offset, value);
    return d->error;
}
static uint64_t xp_now(void *ctx)
{
    drm_device_t *d = ctx;
    return d->platform->now_us(d->platform->ctx);
}
static int xp_publish(void *ctx, const void *cpu, uint32_t bus, unsigned bytes)
{
    drm_device_t *d = ctx;
    return d->platform->publish(d->platform->ctx, cpu, bus, bytes);
}

static int execute_xp(drm_device_t *d, const struct gpuhist_trident_binding *binding,
                      const struct gpuhist_trident_xp_submission *request, unsigned shift, unsigned agp)
{
    const struct gpuhist_trident_binding target = *binding;
    const struct gpuhist_trident_xp_submission r = *request;
    if (r.context < 0 || r.index >= d->buffer_count || !r.words || r.words > GPUHIST_TRIDENT_XP_MAX_WORDS ||
        d->buffer_bytes / 4u < 4u || r.words > d->buffer_bytes / 4u - 4u) return -EINVAL;
    int e = dri1_dma_prepare(d, r.index, r.words * 4u);
    if (e) return e < 0 ? e : -EIO;
    drm_buf_t *b = &d->buffers[r.index];
    uint32_t *copy = b->address;
    /* the kernel's binding, again, on the immutable copy the engine will read */
    e = gpuhist_trident_xp_verify(&target, copy, r.words);
    if (e) return e;
    const struct gpuhist_trident_xp_io io = {.ctx = d, .read32 = xp_read32, .write32 = xp_write32,
        .now_us = xp_now, .publish = xp_publish};
    const struct gpuhist_trident_xp_dma dma = {.cpu = copy, .bus = b->bus_address,
        .capacity_words = d->buffer_bytes / 4u, .length_shift = shift, .agp = agp};
    b->used = (int)(r.words * 4u);
    b->pending = 1;
    d->dma->this_buffer = b;
    e = gpuhist_trident_xp_submit(&io, &dma, &target, copy, r.words, DRI1_DMA_WAIT_US);
    if (e) {
        if (e == -EINVAL || e == -EOPNOTSUPP || e == -ENOSPC) {   /* refused before any register write */
            b->pending = 0;
            d->dma->this_buffer = NULL;
            return e;
        }
        d->quarantined = true;
        return dri1_dma_fault(d, e == -ETIMEDOUT ? -EBUSY : e);
    }
    dri1_dma_complete(d);
    return 0;
}

int gpuhist_trident_xp_dma_submit(drm_device_t *d, unsigned owner, const struct gpuhist_trident_binding *binding,
                                  const struct gpuhist_trident_xp_submission *client, unsigned length_shift,
                                  unsigned agp)
{
    if (!d || !d->platform || !binding || !client || !d->platform->context || d->dev_private ||
        (length_shift != 10 && length_shift != 13) || agp > 1) return -EINVAL;
    int e = dri1_dma_begin(d, owner);
    if (e) return e;
    if (d->dma->this_buffer || d->dma->next_buffer || d->task.routine) return -EBUSY;
    const struct gpuhist_trident_binding target = *binding;
    if (target.owner != owner || target.generation != d->generation) return -EACCES;
    if (!gpuhist_trident_xp_engine(target.device)) return -EOPNOTSUPP;
    struct gpuhist_trident_xp_submission r;
    e = d->platform->copy_from(d->platform->ctx, &r, client, sizeof(r));
    if (e) return e < 0 ? e : -EFAULT;
    e = dri1_dma_submission_begin(d, owner, r.context);
    if (e) return e;
    return dri1_dma_submission_end(d, execute_xp(d, &target, &r, length_shift, agp));
}

static int owner_open(drm_device_t *d, const struct dri1_dma_platform *p,
                      const struct dri1_dma_config *c, const void *init)
{
    /* This family has no original DMA INIT record or second DRM core. */
    return init ? -EINVAL : dri1_dma_open(d, p, c);
}
const struct gpuhist_dri_family gpuhist_trident_owner_family = {
    .open=owner_open, .close=dri1_dma_close, .reclaim=dri1_dma_reclaim,
};
