/* SPDX-License-Identifier: MIT
 * Platform substitutions for the original DRM SHM/map/buffer ownership and
 * freelist services. See gpu-historical-ports.md, Round 9. */
#include "dri1_dma.h"
#include <ciuki/abi.h>
#include <ciuki/kernel.h>

int dri1_dma_fault(drm_device_t *d, int error)
{
    if (!d->error) d->error = error < 0 ? error : -EIO;
    if (d->touched) d->quarantined = true;
    return d->error;
}

int dri1_dma_live(drm_device_t *d)
{
    if (!d || !d->platform) return -EINVAL;
    if (d->resource_callback) return -EBUSY;
    if (d->error) return d->error;
    if (d->quarantined) return -EIO;
    if (d->closing) return -EACCES;
    if (d->resource_guard) return -EACCES;
    int e = d->platform->live(d->platform->ctx, d->generation);
    if (!e && d->submitting && d->server)
        e = d->context_locked ? d->context_locked(d->server, d->owner, d->submission_context) : -EACCES;
    return e ? dri1_dma_fault(d, e) : 0;
}

static void release(drm_device_t *d)
{
    const struct dri1_dma_platform *p = d->platform;
    for (unsigned i = 0; i <= d->buffer_count; ++i) {
        drm_buf_t *b = &d->buffers[i];
        if (b->address) p->free(p->ctx, b->address, d->buffer_bytes, true);
        if (b->staging) p->free(p->ctx, b->staging, d->buffer_bytes, false);
    }
    if (d->maps[0].handle) p->free(p->ctx, d->maps[0].handle, DRI1_DMA_MAX_SAREA, false);
    memset(d, 0, sizeof(*d));
}

int dri1_dma_open(drm_device_t *d, const struct dri1_dma_platform *p, const struct dri1_dma_config *c)
{
    if (!d || d->platform || !p || !c || !p->live || !p->alloc || !p->free ||
        !p->copy_from || !p->copy_to || !p->now_us || !p->delay_us ||
        !p->read32 || !p->write32 || !p->idle || !p->verify || !p->publish || !p->revoke ||
        (!!p->pin_resources != !!p->unpin_resources) || !c->generation ||
        !c->buffers || c->buffers > DRI1_DMA_MAX_BUFFERS ||
        (c->bytes != 4096 && c->bytes != DRI1_DMA_MAX_BYTES) ||
        c->sarea_offset < sizeof(dri1_hw_lock) || (c->sarea_offset & 3u) ||
        !c->sarea_bytes || c->sarea_offset > DRI1_DMA_MAX_SAREA ||
        c->sarea_bytes > DRI1_DMA_MAX_SAREA - c->sarea_offset ||
        !c->register_token || c->register_bytes < 4 ||
        (uintptr_t)c->register_token > UINTPTR_MAX - c->register_bytes)
        return -EINVAL;
    int e = p->live(p->ctx, c->generation);
    if (e) return e;
    memset(d, 0, sizeof(*d));
    d->platform = p;
    d->generation = c->generation;
    d->buffer_count = c->buffers;
    d->buffer_bytes = c->bytes;
    d->sarea_offset = c->sarea_offset;
    d->sarea_bytes = c->sarea_bytes;
    d->dma = &d->dma_store;
    d->dma->buf_count = (int)c->buffers + 1;
    d->dma->buflist = d->buffer_ptrs;
    uint32_t ignored = 0;
    void *shm = p->alloc(p->ctx, DRI1_DMA_MAX_SAREA, 4096, false, &ignored);
    if (!shm) { release(d); return -ENOMEM; }
    d->maps[0] = (drm_map_t){.size = DRI1_DMA_MAX_SAREA, .type = 2, .flags = 0x20, .handle = shm};
    if ((uintptr_t)shm & 4095u) { release(d); return -EINVAL; }
    memset(shm, 0, DRI1_DMA_MAX_SAREA);
    d->maps[1] = (drm_map_t){.offset = c->register_handle, .size = c->register_bytes,
                            .type = 1, .handle = c->register_token};
    for (unsigned i = 0; i < 3; ++i) {
        d->map_nodes[i].head.next = &d->map_nodes[(i + 1) % 3].head;
        d->map_nodes[i].head.prev = &d->map_nodes[(i + 2) % 3].head;
        if (i) d->map_nodes[i].map = &d->maps[i - 1];
    }
    d->maplist = d->map_nodes;
    for (unsigned i = 0; i <= c->buffers; ++i) {
        drm_buf_t *b = &d->buffers[i];
        d->buffer_ptrs[i] = b;
        b->idx = (int)i;
        b->total = (int)c->bytes;
        b->address = p->alloc(p->ctx, c->bytes, c->bytes, true, &b->bus_address);
        if (!b->address) { release(d); return -ENOMEM; }
        if (((uintptr_t)b->address & (c->bytes - 1u)) ||
            (b->bus_address & (c->bytes - 1u)) ||
            b->bus_address > UINT32_MAX - (c->bytes - 1u)) {
            release(d); return -EINVAL;
        }
        /* Providers must not recycle a still-owned bus extent. */
        for (unsigned j = 0; j < i; ++j)
            if (b->bus_address == d->buffers[j].bus_address) {
                release(d); return -EINVAL;
            }
        memset(b->address, 0, c->bytes);
        if (i == c->buffers) continue; /* address table is kernel-only */
        b->staging = p->alloc(p->ctx, c->bytes, 4, false, &ignored);
        if (!b->staging) { release(d); return -ENOMEM; }
        memset(b->staging, 0, c->bytes);
    }
    e = dri1_dma_live(d);
    if (e) { release(d); return e; }
    return 0;
}

static int idle_callback(drm_device_t *d)
{
    if (!d || !d->platform) return -EINVAL;
    if (d->resource_callback) return -EBUSY;
    d->resource_callback = true;
    int e = d->platform->idle(d->platform->ctx);
    d->resource_callback = false;
    if (e) { d->quarantined = true; return e < 0 ? e : -EIO; }
    return 0;
}

int dri1_dma_idle(drm_device_t *d)
{
    if (d && d->preparing) return -EBUSY;
    return idle_callback(d);
}

int dri1_dma_revoke(drm_device_t *d, unsigned owner)
{
    if (!d || !d->platform) return -EINVAL;
    if (d->resource_callback || d->preparing) return -EBUSY;
    d->resource_callback = true;
    int e = d->platform->revoke(d->platform->ctx, owner);
    d->resource_callback = false;
    if (e) { d->quarantined = true; return e < 0 ? e : -EIO; }
    return 0;
}

/* Caller has a full idle proof, and (for cleanup) successful alias revoke.
 * Keep every failing token attached to its original allocation/owner. */
static int unpin(drm_device_t *d, drm_buf_t *b)
{
    if (!b->resource_pin) return 0;
    d->resource_callback = true;
    int e = d->platform->unpin_resources(d->platform->ctx, b->resource_pin);
    d->resource_callback = false;
    if (e) { d->quarantined = true; return e < 0 ? e : -EIO; }
    b->resource_pin = NULL;
    return 0;
}
static int unpin_owner(drm_device_t *d, unsigned owner)
{
    for (unsigned i = 0; i < d->buffer_count; ++i) {
        drm_buf_t *b = &d->buffers[i];
        if (owner && b->owner != owner) continue;
        int e = unpin(d, b);
        if (e) return e;
    }
    return 0;
}

/* fx-gpuhist round 22: the resource pins of a request that is over. A dispatched buffer keeps its pin until the slot is reused or
 * reclaimed (the engine may still read what the pin names); a frontend that needs the owner free of pins between requests
 * (the ViRGE session changes its swap mode, clip and origin only with none outstanding) proves FULL idle here first, and then
 * every pin of the owner's buffers is released, a failing token staying attached as in every other unpin. */
int dri1_dma_unpin(drm_device_t *d, unsigned owner)
{
    if (!d || !d->platform || !owner) return -EINVAL;
    if (d->submitting || d->resource_callback || d->preparing) return -EBUSY;
    int e = idle_callback(d);
    if (e) return e;
    return unpin_owner(d, owner);
}

int dri1_dma_quiesce(drm_device_t *d)
{
    if (!d || !d->platform) return -EINVAL;
    if (d->submitting || d->resource_callback || d->preparing) return -EBUSY;
    if (d->server) return -EBUSY;
    d->closing = true;
    if (d->drained) return 0;
    int e = dri1_dma_idle(d);
    if (e) return e;
    e = dri1_dma_revoke(d, 0);
    if (!e) e = unpin_owner(d, 0);
    if (!e) d->drained = true;
    return e;
}

int dri1_dma_close(drm_device_t *d)
{
    if (!d || !d->platform) return -EINVAL;
    if (d->server) return -EBUSY;
    /* A direct core-close cannot destroy a family's private record. */
    if (d->dev_private) return -EBUSY;
    int e = dri1_dma_quiesce(d);
    if (e) return e;
    release(d);
    return 0;
}

int dri1_dma_begin(drm_device_t *d, unsigned owner)
{
    if (!owner) return -EINVAL;
    if (d && (d->submitting || d->resource_callback || d->preparing)) return -EBUSY;
    int e = dri1_dma_live(d);
    if (e) return e;
    if (d->server) {
        if (!d->owner_live) return -EACCES;
        e = d->owner_live(d->server, owner);
        if (e) return e;
    }
    d->owner = owner;
    d->start_us = d->platform->now_us(d->platform->ctx);
    d->polls = 0;
    return 0;
}

int dri1_dma_submission_begin(drm_device_t *d, unsigned owner, int context)
{
    if (!d || !d->platform || !d->platform->context || context < 0) return -EINVAL;
    int e = dri1_dma_begin(d, owner);
    if (e) return e;
    /* A missing lock before admission is an ordinary refusal. Do not
     * poison a healthy device because an input names a foreign context. */
    if (d->server) {
        e = d->context_locked ? d->context_locked(d->server, owner, context) : -EACCES;
        if (e) return e < 0 ? e : -EACCES;
    }
    d->submitting = true;
    d->submission_context = context;
    e = d->platform->context(d->platform->ctx, owner, context);
    if (e > 0) e = -EACCES;
    if (!e) e = dri1_dma_live(d);
    if (e) { d->submitting = false; d->submission_context = 0; }
    return e;
}

int dri1_dma_submission_end(drm_device_t *d, int result)
{
    if (!d || !d->platform || !d->submitting) return -EINVAL;
    if (d->resource_callback || d->preparing) return -EBUSY;
    int e = dri1_dma_live(d); /* also observe loss in the final callback */
    d->submitting = false;
    d->submission_context = 0;
    return result ? result : e;
}

static int owner_live(drm_device_t *d)
{
    return !d->server ? 0 : !d->owner_live ? -EACCES : d->owner_live(d->server, d->owner);
}

int dri1_dma_reclaim(drm_device_t *d, unsigned owner)
{
    if (!d || !d->platform || !owner) return -EINVAL;
    if (d->submitting || d->resource_callback || d->preparing) return -EBUSY;
    int e = dri1_dma_idle(d);
    if (e) return e;
    e = dri1_dma_revoke(d, owner);
    if (e) return e;
    e = unpin_owner(d, owner);
    if (e) return e;
    dri1_dma_complete(d);
    d->task.routine = NULL;
    d->task.data = NULL;
    for (unsigned i = 0; i < d->buffer_count; ++i) {
        drm_buf_t *b = &d->buffers[i];
        if (b->owner != owner) continue;
        memset(b->address, 0, d->buffer_bytes);
        memset(b->staging, 0, d->buffer_bytes);
        b->owner = 0;
        b->used = 0;
        b->pending = 0;
    }
    return 0;
}

void *dri1_dma_sarea(drm_device_t *d)
{
    return dri1_dma_live(d) ? NULL : d->maps[0].handle;
}

void *dri1_dma_staging(drm_device_t *d, unsigned owner, unsigned index)
{
    if (dri1_dma_live(d) || !owner || index >= d->buffer_count ||
        d->buffers[index].owner != owner) return NULL;
    if (d->server && (!d->owner_live || d->owner_live(d->server, owner))) return NULL;
    return d->buffers[index].staging;
}

int dri1_dma_grant(drm_device_t *d, drm_dma_t *r)
{
    int e = dri1_dma_live(d);
    if (e) return e;
    if (!r || !d->owner) return -EINVAL;
    e = owner_live(d);
    if (e) return e;
    if (r->request_count < 0 || (unsigned)r->request_count > d->buffer_count ||
        r->request_size != (int)d->buffer_bytes ||
        (r->request_count && (!r->request_indices || !r->request_sizes))) return -EINVAL;
    r->granted_count = 0;
    for (unsigned i = 0; i < d->buffer_count && r->granted_count < r->request_count; ++i) {
        drm_buf_t *b = &d->buffers[i];
        if (b->owner || b->pending) continue;
        b->owner = d->owner;
        r->request_indices[r->granted_count] = b->idx;
        r->request_sizes[r->granted_count++] = b->total;
    }
    return 0;
}

/* fx-gpuhist round 23 (lead decision 4): a REFUSED stream is not a device fault. The platform's pin and verify providers
 * answer a stream that breaks the family's grammar (or names something the client does not own) with a plain refusal; Linux
 * DRM fails that ioctl with -EINVAL and the device stays usable for the next one (drm_ioctl returns the driver's error,
 * the file and the hardware keep their state; v6.1 drivers/gpu/drm/drm_ioctl.c). Only an unknown engine state (a hang, a
 * timeout, a bus or DMA error: -EIO, -ETIMEDOUT, a positive code) quarantines (driver rule 1). The codes below are the
 * refusal class; anything else keeps the earlier fail-closed behaviour. */
static bool refusal(int e)
{
    return e == -EINVAL || e == -EPERM || e == -ERANGE || e == -EOVERFLOW || e == -ENOSPC || e == -EOPNOTSUPP;
}

/* The pins of a stream that was refused before publication: nothing reached the hardware, but the unpin provider's contract
 * is a full idle proof first (as every other unpin here), so the proof is made; a failing proof or unpin is a real fault
 * and quarantines, exactly as unpin() and idle_callback() do. */
static int release_refused(drm_device_t *d, drm_buf_t *b, int refused)
{
    int e = idle_callback(d);
    if (!e) e = dri1_dma_live(d);
    if (!e) e = unpin(d, b);
    return e ? e : refused;
}

static int prepare_owned(drm_device_t *d, unsigned index, unsigned bytes,
                   const void *kernel_sarea)
{
    int e = dri1_dma_live(d);
    if (e) return e;
    if (!d->owner || index >= d->buffer_count || !bytes || (bytes & 3u) || bytes > d->buffer_bytes ||
        d->buffers[index].owner != d->owner || d->buffers[index].pending) return -EINVAL;
    e = owner_live(d);
    if (e) return e;
    const struct dri1_dma_platform *p = d->platform;
    drm_buf_t *b = &d->buffers[index];
    if (b->resource_pin) {
        /* Original command-buffer completion is not full engine idle.
         * Reusing this slot may drop its old pins only after that proof. */
        e = idle_callback(d); /* internal reuse phase of this preparation */
        if (e) return e;
        e = dri1_dma_live(d);
        if (!e) e = owner_live(d);
        if (!e) e = unpin(d, b);
        if (e) return e;
        e = dri1_dma_live(d);
        if (!e) e = owner_live(d);
        if (e) return e;
    }
    uint32_t ignored = 0;
    void *copy = p->alloc(p->ctx, bytes + d->sarea_bytes, 4, false, &ignored);
    if (!copy) return -ENOMEM;
    unsigned char *sarea = (unsigned char *)copy + bytes;
    /* These are OUR retained CPU allocations, not user pointers. The
     * platform copy service must remain a pure bounded copy_from_user;
     * forwarding kernel aliases to it would require a privileged fallback.
     * Client aliases may mutate the source, so verify only this snapshot. */
    memcpy(copy, d->buffers[index].staging, bytes);
    memcpy(sarea, kernel_sarea ? kernel_sarea :
           (unsigned char *)d->maps[0].handle + d->sarea_offset, d->sarea_bytes);
    if (p->pin_resources) {
        d->resource_callback = true;
        e = p->pin_resources(p->ctx, d->owner, d->generation, copy, bytes / 4,
                             sarea, d->sarea_bytes, &b->resource_pin);
        d->resource_callback = false;
        if (e > 0) e = -EIO;
        if (!e && !b->resource_pin) e = -EIO;
        if (e && b->resource_pin) {
            if (refusal(e)) {   /* round 23: the pinned resources of a refused stream are let go; the client gets the refusal */
                int r = release_refused(d, b, e);
                p->free(p->ctx, copy, bytes + d->sarea_bytes, false);
                return r;
            }
            d->quarantined = true;
        }
        if (!e) e = dri1_dma_live(d);
        if (!e) e = owner_live(d);
    }
    if (!e) {
        e = p->verify(p->ctx, d->owner, d->generation, copy, bytes / 4, sarea, d->sarea_bytes);
        if (e && refusal(e) && b->resource_pin) {
            /* the stream never reached the hardware: drop its pins now (a refused request leaves the session as it was) */
            int live = dri1_dma_live(d);
            int r = live ? live : release_refused(d, b, e);
            p->free(p->ctx, copy, bytes + d->sarea_bytes, false);
            return r;
        }
    }
    if (!e) e = dri1_dma_live(d); /* verification may sleep/revoke */
    if (!e) e = owner_live(d);
    if (!e) {
        memcpy(b->address, copy, bytes);
        e = p->publish(p->ctx, b->address, b->bus_address, bytes);
        if (e) { d->quarantined = true; e = dri1_dma_fault(d, e); }
        if (!e) e = dri1_dma_live(d); /* publication may sleep/revoke too */
        if (!e) e = owner_live(d);
    }
    p->free(p->ctx, copy, bytes + d->sarea_bytes, false);
    return e;
}

static int prepare(drm_device_t *d, unsigned index, unsigned bytes, const void *kernel_sarea)
{
    if (!d || !d->platform) return -EINVAL;
    if (d->preparing || d->resource_callback) return -EBUSY;
    d->preparing = true;
    int e = prepare_owned(d, index, bytes, kernel_sarea);
    d->preparing = false;
    return e;
}

int dri1_dma_prepare(drm_device_t *d, unsigned index, unsigned bytes)
{
    return prepare(d, index, bytes, NULL);
}

int dri1_dma_prepare_sarea(drm_device_t *d, unsigned index, unsigned bytes,
                          const void *kernel_sarea, unsigned sarea_bytes)
{
    if (!d || !d->platform || !kernel_sarea || sarea_bytes != d->sarea_bytes)
        return -EINVAL;
    return prepare(d, index, bytes, kernel_sarea);
}

void dri1_dma_complete(drm_device_t *d)
{
    if (d->resource_callback || d->preparing) return;
    /* An original deferred routine must not turn a read/callback failure
     * into completion. Cleanup after scope end still uses full idle/revoke. */
    if (d->submitting && dri1_dma_live(d)) return;
    if (d->dma->this_buffer) d->dma->this_buffer->pending = 0;
    d->dma->this_buffer = NULL;
    d->dma->next_buffer = NULL;
    /* The original two-buffer client retains its grant until close. */
}

void dri1_dma_delay(drm_device_t *d, unsigned us)
{
    int e = dri1_dma_live(d);
    if (e) { dri1_dma_fault(d, e); return; }
    uint64_t now = d->platform->now_us(d->platform->ctx);
    if (++d->polls > DRI1_DMA_MAX_POLLS || now < d->start_us ||
        now - d->start_us >= DRI1_DMA_WAIT_US) { dri1_dma_fault(d, -EBUSY); return; }
    e = d->platform->delay_us(d->platform->ctx, us);
    if (!e) e = dri1_dma_live(d);
    if (e) dri1_dma_fault(d, e);
}

static int offset(drm_device_t *d, uintptr_t token, unsigned *out)
{
    int e = dri1_dma_live(d);
    if (e) return dri1_dma_fault(d, e);
    uintptr_t base = (uintptr_t)d->maps[1].handle;
    if (token < base || (token - base) & 3u || token - base > d->maps[1].size - 4u)
        return dri1_dma_fault(d, -EINVAL);
    *out = (unsigned)(token - base);
    return 0;
}

uint32_t dri1_dma_read(drm_device_t *d, uintptr_t token)
{
    unsigned off;
    uint32_t value = 0;
    if (offset(d, token, &off)) return 0;
    int e = d->platform->read32(d->platform->ctx, off, &value);
    if (!e) e = dri1_dma_live(d);
    if (e) dri1_dma_fault(d, e);
    return value;
}

void dri1_dma_write(drm_device_t *d, uintptr_t token, uint32_t value)
{
    unsigned off;
    if (offset(d, token, &off)) return;
    d->touched = true; /* a failed write may have reached the device */
    int e = d->platform->write32(d->platform->ctx, off, value);
    if (!e) e = dri1_dma_live(d);
    if (e) dri1_dma_fault(d, e);
}

int dri1_dma_fifo(drm_device_t *d, unsigned status, unsigned needed)
{
    do {
        dri1_dma_delay(d, 1);
        uint32_t value = dri1_dma_read(d, (uintptr_t)d->maps[1].handle + status);
        if (d->error) return d->error;
        if (((value >> 8) & 0x1fu) >= needed) return 0;
    } while (true);
}

void dri1_dma_sleep(drm_device_t *d)
{
    if (d->task.routine && !d->error) {
        void (*run)(void *) = d->task.routine;
        d->task.routine = NULL;
        run(d->task.data); /* one deferred task, never recursive queueing */
    }
    if (!d->error && d->irq) {
        unsigned seen = dri1_queue_seen(d->irq, 0);
        int e = dri1_queue_sleep(d->irq, 0, seen, 1);
        if (e) dri1_dma_fault(d, e);
    }
    dri1_dma_delay(d, 10);
}
