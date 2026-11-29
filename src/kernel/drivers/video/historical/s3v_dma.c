/* SPDX-License-Identifier: MIT
 * Glue only. The generated view includes the complete pinned s3v_dma.c
 * once, never its templated drm_drv.c. See build.py and PATCHES.md. */
#include "s3v_dma.h"
#include "s3v_dma_port.h"
#include "dri_owner.h"

drm_device_t *gpuhist_s3v_active_dma;
static drm_s3v_init_t server_init;

void gpuhist_s3v_printk(const char *format, ...)
{
    drm_device_t *d = gpuhist_s3v_active_dma;
    va_list ap;
    va_start(ap, format);
    d->platform->log(d->platform->ctx, format, ap);
    va_end(ap);
}

int gpuhist_s3v_sem_down(struct semaphore *s)
{
    drm_device_t *d = gpuhist_s3v_active_dma;
    int e = dri1_dma_live(d);
    if (e) return dri1_dma_fault(d, e);
    /* Calls are serialized by the display lease. A held CPU lock cannot
     * make another caller spin indefinitely while holding that lease. */
    if (!s->count) return dri1_dma_fault(d, -EBUSY);
    --s->count;
    s->owner = d->owner;
    return 0;
}

void gpuhist_s3v_sem_up(struct semaphore *s)
{
    s->count = 1;
    s->owner = 0;
}

void *s3v_alloc(size_t bytes, int area)
{
    (void)area;
    drm_device_t *d = gpuhist_s3v_active_dma;
    uint32_t ignored = 0;
    return d->platform->alloc(d->platform->ctx, bytes, 4, false, &ignored);
}

void s3v_free(void *ptr, size_t bytes, int area)
{
    (void)area;
    drm_device_t *d = gpuhist_s3v_active_dma;
    d->platform->free(d->platform->ctx, ptr, bytes, false);
}

uint32_t gpuhist_s3v_bus(const void *ptr)
{
    drm_device_t *d = gpuhist_s3v_active_dma;
    for (unsigned i = 0; i <= d->buffer_count; ++i)
        if (ptr == d->buffers[i].address) return d->buffers[i].bus_address;
    dri1_dma_fault(d, -EINVAL);
    return 0;
}

int s3v_dma_get_buffers(drm_device_t *d, drm_dma_t *r) { return dri1_dma_grant(d, r); }

uint8_t gpuhist_s3v_in8(uint16_t port)
{
    drm_device_t *d = gpuhist_s3v_active_dma;
    uint8_t value = 0;
    if (dri1_dma_live(d)) return 0;
    int e = d->platform->port_read8(d->platform->ctx, port, &value);
    if (e) dri1_dma_fault(d, e);
    return value;
}

void gpuhist_s3v_out8(uint8_t value, uint16_t port)
{
    drm_device_t *d = gpuhist_s3v_active_dma;
    if (dri1_dma_live(d)) return;
    d->touched = true;
    int e = d->platform->port_write8(d->platform->ctx, port, value);
    if (e) dri1_dma_fault(d, e);
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#pragma clang diagnostic error "-Wframe-larger-than"
#include "s3v_dma.c.inc"
#pragma clang diagnostic pop

static int init_valid(drm_device_t *d, const drm_s3v_init_t *i)
{
    /* Caller supplies an already copied, display-owner-validated screen
     * record. Check every range used by the original kernel module here;
     * framebuffer allocation/format identity belongs to the family verifier. */
    if (!i || i->func != S3V_INIT_DMA || i->pcimode != 1 ||
        i->sarea_priv_offset != d->sarea_offset ||
        i->mmio_offset != d->maps[1].offset ||
        d->maps[1].size < 0x85a0 ||
        !i->front_width || !i->front_height || !i->front_pitch ||
        !i->back_width || !i->back_height || !i->back_pitch ||
        !i->depth_width || !i->depth_height || !i->depth_pitch)
        return -EINVAL;
    return 0;
}

int gpuhist_s3v_dma_open(drm_device_t *d, const struct dri1_dma_platform *p,
                         const struct dri1_dma_config *c, const drm_s3v_init_t *init)
{
    if (gpuhist_s3v_active_dma) return -EBUSY; /* upstream module globals */
    if (!c || !p || !p->port_read8 || !p->port_write8 || !p->log || !p->context ||
        c->buffers != S3V_DMA_BUF_NR || c->bytes != S3V_DMA_BUF_SZ ||
        c->sarea_bytes != sizeof(drm_s3v_sarea_t)) return -EINVAL;
    int e = dri1_dma_open(d, p, c);
    if (e) return e;
    /* Even rejected INIT may retain allocations if the cleanup provider
     * fails. Keep the same family close authority available for retry. */
    gpuhist_s3v_active_dma = d;
    e = init_valid(d, init);
    if (!e) {
        e = dri1_dma_begin(d, 1); /* initialization is the display owner's */
        if (!e) {
            drm_file_t priv = {.dev = d};
            struct file f = {.private_data = &priv};
            drm_s3v_init_t copy = *init;
            e = s3v_dma_init(NULL, &f, 0, (unsigned long)&copy);
        }
    }
    if (!e && !d->error) { server_init = *init; return 0; }
    if (!e) e = d->error;
    if (d->dev_private) s3v_do_cleanup_dma(d);
    /* INIT performs no hardware writes: no DMA allocation can be live. */
    int close_error = dri1_dma_close(d);
    if (!close_error) gpuhist_s3v_active_dma = NULL;
    return e;
}
int gpuhist_s3v_dma_server_command(drm_device_t *d, unsigned op, const void *record, size_t bytes)
{
    if (!d || d != gpuhist_s3v_active_dma || !d->dev_private || !d->platform ||
        op || !record || bytes != sizeof(drm_s3v_init_t)) return -EINVAL;
    drm_s3v_init_t copy;
    memcpy(&copy, record, sizeof(copy));
    if (copy.func == S3V_INIT_DMA) {
        int e = dri1_dma_live(d);
        return e ? e : memcmp(&copy, &server_init, sizeof(copy)) ? -EINVAL : 0;
    }
    drm_s3v_init_t cleanup = {.func = S3V_CLEANUP_DMA};
    if (memcmp(&copy, &cleanup, sizeof(copy))) return -EINVAL;
    /* Original state remains pinned by the shared server. Its owner closes
     * the original module only after DDX/server unbind. */
    int e = dri1_dma_idle(d);
    if (e) d->quarantined = true;
    return e > 0 ? -EIO : e;
}

static int dma_command(drm_device_t *d, struct file *f, void *client)
{
    const struct dri1_dma_platform *p = d->platform;
    drm_dma_t r;
    int e = p->copy_from(p->ctx, &r, client, sizeof(r));
    if (e) return e;
    if (r.send_count < 0 || r.send_count > 1 || r.request_count < 0 ||
        r.request_count > S3V_DMA_BUF_NR || (r.flags & ~0x11) ||
        r.context < 0 ||
        (r.send_count && r.request_count) ||
        (r.request_count && r.request_size != S3V_DMA_BUF_SZ)) return -EINVAL;
    /* The original-layout path remains for the historical module fixture.
     * A bound native server maps the INCOMPATIBLE client/DDX SAREA: only
     * the copied/converting submissions may send on that binding. */
    if (r.send_count && d->server) return -EACCES;
    e = p->context(p->ctx, d->owner, r.context);
    if (e) return e;
    drm_dma_t original = r;
    int index = -1, size = 0;
    int indices[S3V_DMA_BUF_NR], sizes[S3V_DMA_BUF_NR];
    if (r.send_count) {
        e = p->copy_from(p->ctx, &index, r.send_indices, sizeof(index));
        if (!e) e = p->copy_from(p->ctx, &size, r.send_sizes, sizeof(size));
        if (!e) e = dri1_dma_prepare(d, (unsigned)index, (unsigned)size);
        if (e) return e;
        r.send_indices = &index;
        r.send_sizes = &size;
    }
    r.request_indices = indices;
    r.request_sizes = sizes;
    e = s3v_dma(NULL, f, 0, (unsigned long)&r);
    if (d->error) e = d->error;
    if (e) return e;
    if (r.granted_count) {
        e = p->copy_to(p->ctx, original.request_indices, indices, (unsigned)r.granted_count * sizeof(int));
        if (!e) e = p->copy_to(p->ctx, original.request_sizes, sizes, (unsigned)r.granted_count * sizeof(int));
    }
    original.granted_count = r.granted_count;
    if (!e) e = p->copy_to(p->ctx, client, &original, sizeof(original));
    if (e) {
        /* Output failure cannot strand a grant the caller cannot use. No
         * send+grant combinations enter this path. A partially returned ID
         * may already be associated with a client staging alias. Revoke
         * before recycling; on failure retain EVERY grant for cleanup. */
        if (r.granted_count) {
            int revoke_error = dri1_dma_revoke(d, d->owner);
            if (revoke_error) return revoke_error;
        }
        for (int i = 0; i < r.granted_count; ++i) d->buffers[indices[i]].owner = 0;
    }
    return e;
}

static int submit_copy(drm_device_t *d, const struct gpuhist_s3v_submission *copy)
{
    const struct gpuhist_s3v_submission r = *copy;
    if (r.context < 0 || r.index >= d->buffer_count || !r.bytes ||
        (r.bytes & 3u) || r.bytes > d->buffer_bytes) return -EINVAL;

    /* All common fields, with zero module/region padding. ctxOwner, LRU,
     * clips and client dirty/primitive stay UNTRUSTED. They authenticate
     * neither a file nor a target resource. The full verifier decides. */
    drm_s3v_sarea_t s;
    memset(&s, 0, sizeof(s));
    s.dirty = r.dirty;
    s.vertex_prim = r.vertex_prim;
    s.nbox = r.sarea.nbox;
    for (unsigned i = 0; i < S3V_NR_SAREA_CLIPRECTS; ++i) s.boxes[i] = r.sarea.boxes[i];
    for (unsigned i = 0; i <= S3V_NR_TEX_REGIONS; ++i) {
        s.texList[i].next = r.sarea.texList[i].next;
        s.texList[i].prev = r.sarea.texList[i].prev;
        s.texList[i].in_use = r.sarea.texList[i].in_use;
        s.texList[i].age = r.sarea.texList[i].age;
    }
    s.texAge = r.sarea.texAge;
    s.last_enqueue = r.sarea.last_enqueue;
    s.last_dispatch = r.sarea.last_dispatch;
    s.last_quiescent = r.sarea.last_quiescent;
    s.ctxOwner = r.sarea.ctxOwner;
    int e = dri1_dma_prepare_sarea(d, r.index, r.bytes, &s, sizeof(s));
    if (e) return e;

    /* Only copied scalar values and the verified kernel DMA allocation
     * reach the whole original module; no fallible client output follows
     * successful dispatch and no shared SAREA replacement is required. */
    int index = (int)r.index, bytes = (int)r.bytes;
    drm_dma_t request = {.context = r.context, .send_count = 1,
        .send_indices = &index, .send_sizes = &bytes};
    drm_file_t priv = {.dev = d};
    struct file f = {.private_data = &priv};
    e = s3v_dma(NULL, &f, 0, (unsigned long)&request);
    return d->error ? d->error : e;
}

int gpuhist_s3v_dma_submit(drm_device_t *d, unsigned owner,
                          const struct gpuhist_s3v_submission *client)
{
    if (!d || d != gpuhist_s3v_active_dma || !d->dev_private) return -EINVAL;
    int e = dri1_dma_begin(d, owner);
    if (e) return e;
    struct gpuhist_s3v_submission r;
    e = d->platform->copy_from(d->platform->ctx, &r, client, sizeof(r));
    if (e) return e < 0 ? e : -EFAULT;
    e = dri1_dma_submission_begin(d, owner, r.context);
    if (e) return e;
    return dri1_dma_submission_end(d, submit_copy(d, &r));
}

int gpuhist_s3v_dma_submit_shared(drm_device_t *d, unsigned owner,
                                 const struct gpuhist_s3v_shared_submission *client)
{
    if (!d || d != gpuhist_s3v_active_dma || !d->dev_private || !d->server ||
        d->sarea_bytes != sizeof(drm_s3v_sarea_t)) return -EINVAL;
    int e = dri1_dma_begin(d, owner);
    if (e) return e;
    struct gpuhist_s3v_shared_submission r;
    e = d->platform->copy_from(d->platform->ctx, &r, client, sizeof(r));
    if (e) return e < 0 ? e : -EFAULT;
    e = dri1_dma_submission_begin(d, owner, r.context);
    if (e) return e;
    struct gpuhist_s3v_submission copy = {.context=r.context, .index=r.index,
        .bytes=r.bytes, .dirty=r.dirty, .vertex_prim=r.vertex_prim};
    /* Native DRI maps this retained kernel SHM in its ORIGINAL 608-byte
     * layout. A hostile writer can still change it while holding/forging
     * a user lock: only this copy, never a live alias, reaches verification.
     * The core rechecks the kernel lock after all fallible callbacks. */
    memcpy(&copy.sarea, (unsigned char *)d->maps[0].handle + d->sarea_offset, sizeof(copy.sarea));
    return dri1_dma_submission_end(d, submit_copy(d, &copy));
}

int gpuhist_s3v_dma_command(drm_device_t *d, unsigned owner, unsigned op, void *client)
{
    if (d != gpuhist_s3v_active_dma || !d || !d->dev_private) return -EINVAL;
    int e = dri1_dma_begin(d, owner);
    if (e) return e;
    drm_file_t priv = {.dev = d};
    struct file f = {.private_data = &priv};
    if (op == 0x10001) return dma_command(d, &f, client);
    if (client) return -EINVAL;
    if (op == 12 && s3v_buf_sem.owner != owner) return -EACCES;
    switch (op) {
    case 1: /* Never reset a still-running engine on a client's request. */
        if (!s3v_buf_sem.count) return -EBUSY;
        e = dri1_dma_idle(d);
        if (e) { d->quarantined = true; return dri1_dma_fault(d, e); }
        d->task.routine = NULL;
        dri1_dma_complete(d);
        gpuhist_s3v_sem_up(&s3v_gfx_sem);
        _check = 0;
        e = s3v_reset(NULL, &f, 0, 0);
        break;
    case 2: e = s3v_status(NULL, &f, 0, 0); break;
    case 10: e = s3v_simple_lock(NULL, &f, 0, 0); break;
    case 11: e = s3v_simple_flush_lock(NULL, &f, 0, 0); break;
    case 12: e = s3v_simple_unlock(NULL, &f, 0, 0); break;
    default: return -EINVAL;
    }
    return d->error ? d->error : e;
}

int gpuhist_s3v_dma_close(drm_device_t *d)
{
    if (!d || d != gpuhist_s3v_active_dma || !d->platform) return -EINVAL;
    if (d->server) return -EBUSY; /* retain original module state with its live server */
    int e = dri1_dma_quiesce(d);
    if (e) return e;
    /* Cancel the original deferred task before destroying its context. */
    d->task.routine = NULL;
    dri1_dma_complete(d);
    s3v_do_cleanup_dma(d);
    e = dri1_dma_close(d);
    if (!e) { gpuhist_s3v_active_dma = NULL; memset(&server_init, 0, sizeof(server_init)); }
    return e;
}

/* fx-gpuhist round 22 (found by tests/host/s3v_retained_test.c): the engine's completion, as the original module's own
 * deferred task decides it. s3v_dma.c leaves a sent buffer `pending` and `this_buffer` set until its timer task
 * (s3v_dma_check, queue_task(..., &tq_timer)) sees the read pointer reach the write pointer; Linux ran that task on the
 * next tick. Here the platform has no timer queue (dri1_dma_sleep runs the task only inside a send that has to wait),
 * so after a dispatch into an idle engine the buffer stayed `pending` for good and its UPLOAD or next SUBMIT was refused
 * -EINVAL. The caller proves FULL idle (the platform's idle sample: both FIFOs, the engine and the DMA pointers, this
 * function repeats it), and then does exactly what s3v_dma_check does when wp == rp for every buffer in flight: clears
 * pending and this/next_buffer, resets _check and releases the gfx semaphore; the queued task, if any, is dropped as
 * dri1_dma_reclaim drops it. 0, or the idle error (nothing changes). */
int gpuhist_s3v_dma_settle(drm_device_t *d)
{
    if (!d || d != gpuhist_s3v_active_dma || !d->dev_private) return -EINVAL;
    int e = dri1_dma_idle(d);
    if (e) return e;
    d->task.routine = NULL;
    d->task.data = NULL;
    dri1_dma_complete(d);
    d->dma->this_buffer = NULL;
    d->dma->next_buffer = NULL;
    for (unsigned i = 0; i < d->buffer_count; ++i) d->buffers[i].pending = 0;
    gpuhist_s3v_sem_up(&s3v_gfx_sem);
    _check = 0;
    return 0;
}

int gpuhist_s3v_dma_reclaim(drm_device_t *d, unsigned owner)
{
    if (!d || d != gpuhist_s3v_active_dma) return -EINVAL;
    int e = dri1_dma_reclaim(d, owner);
    if (e) return e;
    if (s3v_buf_sem.owner == owner) gpuhist_s3v_sem_up(&s3v_buf_sem);
    gpuhist_s3v_sem_up(&s3v_gfx_sem);
    _check = 0;
    return 0;
}

static int owner_open(drm_device_t *d, const struct dri1_dma_platform *p,
                      const struct dri1_dma_config *c, const void *init)
{ return gpuhist_s3v_dma_open(d, p, c, init); }
/* The owning S3 module supplies these original family operations. The
 * shared owner transaction never imports a family module's symbols. */
const struct gpuhist_dri_family gpuhist_s3v_owner_family = {
    .open=owner_open, .close=gpuhist_s3v_dma_close,
    .reclaim=gpuhist_s3v_dma_reclaim, .command=gpuhist_s3v_dma_server_command,
};
