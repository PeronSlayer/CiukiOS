/* SPDX-License-Identifier: MIT
 * fx-legacydrm: the Linux DRM core's legacy interrupt and vblank services
 * for the DRI1 modules (dri1_irq.h). Each function follows the Linux
 * v6.1.100 function named before it (drivers/gpu/drm/drm_irq.c,
 * drivers/gpu/drm/drm_vblank.c; both byte-identical to v6.1); the
 * differences are platform substitutions stated next to them:
 *  - spin_lock_irqsave(&dev->vbl_lock / vblank_time_lock / event_lock):
 *    platform->lock (the UP kernel masks the IRQ callback);
 *  - the vblank disable timer (vblank_disable_fn after drm_vblank_offdelay):
 *    the deadline is kept and acted on by the first vblank interrupt or
 *    drm_vblank_get after it, i.e. at most one refresh later than Linux's
 *    timer (the interrupt that would follow a timer-less Linux disable);
 *  - legacy drivers have no high-precision timestamp: drm_get_last_
 *    vbltimestamp returns false with ktime_get(), as here (now_us);
 *  - vblank events (_DRM_VBLANK_EVENT) need a readable DRM file: none
 *    exists, the request is refused (-EINVAL) like any unsupported type;
 *  - drm_legacy_modeset_ctl_ioctl (X server only) is not offered: a mode
 *    change closes the client first (fbdev change_begin). */
#include "dri1_irq.h"
#include <ciuki/abi.h>

/* dev->irq_enabled: the core's flag and the module's own copy together. */
static void set_irq_enabled(struct dri1_device *d, bool on)
{
    d->irq_enabled = on;
    if (d->driver.irq_enabled) d->driver.irq_enabled(d->driver.ctx, on);
}

static uint32_t lock(struct dri1_device *d) { return d->platform->lock(d->platform->ctx); }
static void unlock(struct dri1_device *d, uint32_t f) { d->platform->unlock(d->platform->ctx, f); }
uint64_t dri1_now_us(struct dri1_device *d) { return d->platform->now_us(d->platform->ctx); }

int dri1_init(struct dri1_device *d, const struct dri1_driver *driver, const struct dri1_platform *platform,
              unsigned slot, unsigned num_crtcs)
{
    if (!d || !driver || !platform || !platform->attach || !platform->detach || !platform->now_us ||
        !platform->lock || !platform->unlock || !platform->wait || !platform->wake || slot >= DRI1_SLOTS ||
        !num_crtcs || num_crtcs > DRI1_CRTCS || !driver->irq_handler || !driver->enable_vblank ||
        !driver->disable_vblank) return -EINVAL;
    /* drm_vblank_init (drm_vblank.c 523-556): zeroed counters, one queue
     * each; drm_dev_has_vblank is true from here on. */
    *d = (struct dri1_device){.driver = *driver, .platform = platform, .slot = slot, .num_crtcs = num_crtcs,
                              .offdelay_ms = DRI1_VBLANK_OFFDELAY_MS, .vblank_initialized = true};
    return 0;
}

/* drm_max_vblank_count (185-190): the legacy device's own maximum. */
static uint32_t max_count(const struct dri1_device *d) { return d->max_vblank_count; }

/* __get_vblank_counter (202-229): the driver's hook, or no hardware
 * counter (drm_vblank_no_hw_counter returns 0). */
static uint32_t hw_counter(struct dri1_device *d, unsigned pipe)
{
    return d->driver.get_vblank_counter ? d->driver.get_vblank_counter(d->driver.ctx, pipe) : 0;
}

/* drm_update_vblank_count (278-368) without high-precision timestamps. The
 * retry loop re-reads the hardware counter until two reads agree (the
 * timestamp query between them is ktime_get for a legacy driver). */
static void update_count(struct dri1_device *d, unsigned pipe, bool in_irq)
{
    struct dri1_vblank *v = &d->vblank[pipe];
    uint32_t cur, diff, max = max_count(d);
    int tries = 3; /* DRM_TIMESTAMP_MAXRETRIES */
    uint64_t t;
    do {
        cur = hw_counter(d, pipe);
        t = dri1_now_us(d);
    } while (cur != hw_counter(d, pipe) && --tries > 0);
    if (max) diff = (cur - v->last) & max;   /* trust the hw counter */
    else diff = in_irq ? 1 : 0;              /* no timestamp: one per interrupt */
    if (!diff) return;
    /* !rc && !in_vblank_irq: the timestamp is marked invalid. */
    if (!in_irq) t = 0;
    /* store_vblank (169-183). */
    v->count += diff;
    v->time_us = t;
    v->last = cur;
}

uint64_t dri1_vblank_count(struct dri1_device *d, unsigned pipe)
{
    /* drm_vblank_count (370-389). */
    if (!d || pipe >= d->num_crtcs) return 0;
    uint32_t f = lock(d);
    uint64_t n = d->vblank[pipe].count;
    unlock(d, f);
    return n;
}

/* drm_vblank_count_and_time (935-970). */
static uint64_t count_and_time(struct dri1_device *d, unsigned pipe, uint64_t *time_us)
{
    uint32_t f = lock(d);
    uint64_t n = d->vblank[pipe].count;
    *time_us = d->vblank[pipe].time_us;
    unlock(d, f);
    return n;
}

/* drm_vblank_disable_and_save (449-483), lock held. */
static void disable_and_save(struct dri1_device *d, unsigned pipe)
{
    struct dri1_vblank *v = &d->vblank[pipe];
    v->off_at_us = 0;
    if (!v->enabled) return;
    update_count(d, pipe, false);
    d->driver.disable_vblank(d->driver.ctx, pipe);
    v->enabled = false;
    d->stats.offs++;
}

/* vblank_disable_fn (485-498): the timer's body, run by the first vblank
 * interrupt or get after its deadline; lock held. */
static void disable_due(struct dri1_device *d, unsigned pipe)
{
    struct dri1_vblank *v = &d->vblank[pipe];
    if (v->off_at_us && dri1_now_us(d) >= v->off_at_us && !v->refcount && v->enabled)
        disable_and_save(d, pipe);
}

/* drm_vblank_enable (1122-1158), lock held, refcount already taken. */
static int vblank_enable(struct dri1_device *d, unsigned pipe)
{
    struct dri1_vblank *v = &d->vblank[pipe];
    int e = 0;
    v->off_at_us = 0;
    if (!v->enabled) {
        e = d->driver.enable_vblank(d->driver.ctx, pipe);   /* __enable_vblank */
        if (e) v->refcount--;
        else {
            update_count(d, pipe, false);
            v->enabled = true;
        }
    }
    return e;
}

int dri1_vblank_get(struct dri1_device *d, unsigned pipe)
{
    /* drm_vblank_get (1160-1192). */
    if (!d || !d->vblank_initialized || pipe >= d->num_crtcs) return -EINVAL;
    struct dri1_vblank *v = &d->vblank[pipe];
    uint32_t f = lock(d);
    disable_due(d, pipe);
    int e = 0;
    if (++v->refcount == 1) e = vblank_enable(d, pipe);
    else if (!v->enabled) { v->refcount--; e = -EINVAL; }
    unlock(d, f);
    return e;
}

void dri1_vblank_put(struct dri1_device *d, unsigned pipe)
{
    /* drm_vblank_put (1203-1230). */
    if (!d || pipe >= d->num_crtcs) return;
    struct dri1_vblank *v = &d->vblank[pipe];
    uint32_t f = lock(d);
    if (v->refcount && !--v->refcount) {
        /* Last user schedules the interrupt disable. */
        if (d->offdelay_ms < 0) disable_and_save(d, pipe);           /* vblank_disable_fn at once */
        else if (d->offdelay_ms > 0)
            v->off_at_us = dri1_now_us(d) + (uint64_t)d->offdelay_ms * 1000u; /* mod_timer */
    }
    unlock(d, f);
}

bool dri1_handle_vblank(struct dri1_device *d, unsigned pipe)
{
    /* drm_handle_vblank (1933-1985), IRQ context. */
    if (!d || !d->vblank_initialized || pipe >= d->num_crtcs) return false;
    struct dri1_vblank *v = &d->vblank[pipe];
    uint32_t f = lock(d);
    if (!v->enabled) { unlock(d, f); return false; }   /* vblank irq handling disabled */
    update_count(d, pipe, true);
    d->stats.vblanks[pipe]++;
    d->wakes[pipe]++;
    unlock(d, f);
    d->platform->wake(d->platform->ctx, d->slot, pipe);  /* wake_up(&vblank->queue) */
    /* No vblank events or works exist; the deferred disable timer. */
    f = lock(d);
    disable_due(d, pipe);
    unlock(d, f);
    return true;
}

void dri1_set_max_vblank_count(struct dri1_device *d, uint32_t max)
{
    if (d) d->max_vblank_count = max;
}

int dri1_irq_install(struct dri1_device *d, unsigned irq)
{
    /* drm_legacy_irq_install (drm_irq.c 69-113). */
    if (!d || !d->platform) return -EINVAL;
    if (!irq) return -EINVAL;
    if (d->irq_enabled || d->irq) return -EBUSY;   /* installed, or a refused detach still holds the line */
    d->sources_masked = false;
    set_irq_enabled(d, true);
    /* Before installing handler. */
    if (d->driver.irq_preinstall) d->driver.irq_preinstall(d->driver.ctx);
    /* PCI devices require shared interrupts (request_irq IRQF_SHARED); the
     * handler runs from the moment the line is attached. */
    d->irq = irq;
    int e = d->platform->attach(d->platform->ctx, d->slot, irq);
    if (e < 0) { d->irq = 0; set_irq_enabled(d, false); return e; }
    /* After installing handler. */
    if (d->driver.irq_postinstall) e = d->driver.irq_postinstall(d->driver.ctx);
    if (e < 0) {
        set_irq_enabled(d, false);
        /* free_irq: the module's interrupts are still masked by its own
         * failed postinstall; a refused detach leaves the slot bound and
         * the caller keeps the module (it owns the slot's callback). */
        if (d->platform->detach(d->platform->ctx, d->slot, irq)) return -EBUSY;
        d->irq = 0;
    }
    return e;
}

int dri1_irq_uninstall(struct dri1_device *d)
{
    /* drm_legacy_irq_uninstall (drm_irq.c 115-160). */
    if (!d || !d->platform) return -EINVAL;
    bool was = d->irq_enabled;
    set_irq_enabled(d, false);
    /* Wake up any waiters so they don't hang. */
    if (d->vblank_initialized) {
        for (unsigned i = 0; i < d->num_crtcs; i++) {
            uint32_t f = lock(d);
            bool enabled = d->vblank[i].enabled;
            if (enabled) { disable_and_save(d, i); d->wakes[i]++; }
            unlock(d, f);
            if (enabled) d->platform->wake(d->platform->ctx, d->slot, i);
        }
    }
    if (!was) return -EINVAL;
    if (d->driver.irq_uninstall) d->driver.irq_uninstall(d->driver.ctx);
    /* The module's sources are masked: the callback stops entering it now,
     * so a refused free_irq below can never reach state the module's own
     * cleanup frees next (UP kernel: no callback is inside the handler
     * while this thread runs; a deferred pass only yields between members). */
    uint32_t f = lock(d);
    d->sources_masked = true;
    unlock(d, f);
    /* The module's queues: every sleeper re-tests its condition. */
    for (unsigned q = 0; q < d->queues; q++) dri1_wake_up(d, q);
    /* free_irq: the chain member goes. */
    return dri1_irq_detach(d);
}

int dri1_irq_detach(struct dri1_device *d)
{
    if (!d || !d->platform) return -EINVAL;
    if (!d->irq) return 0;
    if (!d->sources_masked) return -EBUSY;   /* installed: dri1_irq_uninstall first */
    if (d->platform->detach(d->platform->ctx, d->slot, d->irq)) return -EBUSY;
    d->irq = 0;
    return 0;
}

bool dri1_irq_dispatch(struct dri1_device *d)
{
    /* The chain callback: the module's irq_handler with dev (IRQ_NONE when
     * the shared line was another device's). As in Linux the handler runs
     * while the line is requested, also during drm_legacy_irq_uninstall
     * after dev->irq_enabled was cleared: the module's sources stay enabled
     * until its irq_uninstall masks them, and an asserted level line must
     * still be acknowledged. After that the module is no longer entered
     * (sources_masked): Linux's free_irq follows at once and cannot fail;
     * here a refused detach leaves only this gated member behind. */
    if (!d || !d->irq || d->sources_masked) return false;
    d->stats.interrupts++;
    bool mine = d->driver.irq_handler(d->driver.ctx);
    if (mine) d->stats.handled++;
    else d->stats.unclaimed++;
    return mine;
}

/* drm_wait_vblank_supported (1740-1747): a legacy device needs its IRQ. */
static bool wait_supported(const struct dri1_device *d) { return d->irq_enabled; }

/* widen_32_to_64 (1718-1721). */
static uint64_t widen(uint32_t narrow, uint64_t near) { return near + (uint64_t)(int64_t)(int32_t)(narrow - (uint32_t)near); }

/* drm_wait_vblank_reply (1723-1738). */
static void reply(struct dri1_device *d, unsigned pipe, struct dri1_wait_vblank *w)
{
    uint64_t t;
    w->sequence = (uint32_t)count_and_time(d, pipe, &t);
    w->tval_sec = (uint32_t)(t / 1000000u);
    w->tval_usec = (uint32_t)(t % 1000000u);
}

int dri1_wait_vblank(struct dri1_device *d, struct dri1_wait_vblank *w)
{
    /* drm_wait_vblank_ioctl (1749-1889) for DRIVER_LEGACY. */
    if (!d || !w) return -EINVAL;
    if (!wait_supported(d)) return -EOPNOTSUPP;
    if (w->type & DRI1_VBLANK_SIGNAL) return -EINVAL;
    if (w->type & ~(DRI1_VBLANK_TYPES_MASK | DRI1_VBLANK_FLAGS_MASK | DRI1_VBLANK_HIGH_CRTC_MASK)) return -EINVAL;
    uint32_t flags = w->type & DRI1_VBLANK_FLAGS_MASK, high = w->type & DRI1_VBLANK_HIGH_CRTC_MASK;
    unsigned pipe = high ? high >> DRI1_VBLANK_HIGH_CRTC_SHIFT : (flags & DRI1_VBLANK_SECONDARY ? 1u : 0u);
    if (pipe >= d->num_crtcs) return -EINVAL;
    /* vblank_disable_immediate is false for every DRI1 module: no query
     * shortcut. */
    int e = dri1_vblank_get(d, pipe);
    if (e) return e;
    uint64_t seq = dri1_vblank_count(d, pipe), req;
    switch (w->type & DRI1_VBLANK_TYPES_MASK) {
    case DRI1_VBLANK_RELATIVE:
        req = seq + w->sequence;
        w->sequence = (uint32_t)req;
        w->type &= ~DRI1_VBLANK_RELATIVE;
        break;
    case DRI1_VBLANK_ABSOLUTE:
        req = widen(w->sequence, seq);
        break;
    default:
        e = -EINVAL;
        goto done;
    }
    if ((flags & DRI1_VBLANK_NEXTONMISS) && dri1_vblank_passed(seq, req)) {
        req = seq + 1;
        w->type &= ~DRI1_VBLANK_NEXTONMISS;
        w->sequence = (uint32_t)req;
    }
    if (flags & DRI1_VBLANK_EVENT) {   /* drm_queue_vblank_event: no DRM file to read */
        e = -EINVAL;
        goto done;
    }
    if (req != seq) {
        /* wait_event_interruptible_timeout(vblank->queue, passed ||
         * !enabled, msecs_to_jiffies(3000)). */
        d->stats.waits++;
        uint64_t end = dri1_now_us(d) + (uint64_t)DRI1_WAIT_VBLANK_MS * 1000u;
        for (;;) {
            uint32_t f = lock(d);
            uint32_t seen = d->wakes[pipe];
            bool done = dri1_vblank_passed(d->vblank[pipe].count, req) || !d->vblank[pipe].enabled;
            unlock(d, f);
            if (done) break;
            uint64_t now = dri1_now_us(d);
            if (now >= end) { e = -EBUSY; d->stats.wait_timeouts++; break; }
            uint64_t left = (end - now + 999u) / 1000u;
            int s = d->platform->wait(d->platform->ctx, d->slot, pipe, &d->wakes[pipe], seen,
                                      left > DRI1_WAIT_VBLANK_MS ? DRI1_WAIT_VBLANK_MS : (uint32_t)left);
            if (s < 0) { e = -EINTR; d->stats.wait_interrupted++; break; }
        }
    }
    if (e != -EINTR) reply(d, pipe, w);
done:
    dri1_vblank_put(d, pipe);
    return e;
}

int dri1_queue_init(struct dri1_device *d)
{
    if (!d || d->queues >= DRI1_QUEUES) return -ENOSPC;
    return (int)d->queues++;
}

/* Wake words: [0, DRI1_CRTCS) the vblank queues, then the module queues. */
static unsigned queue_index(unsigned q) { return DRI1_CRTCS + q; }

void dri1_wake_up(struct dri1_device *d, unsigned q)
{
    if (!d || q >= d->queues) return;
    uint32_t f = lock(d);
    d->wakes[queue_index(q)]++;
    unlock(d, f);
    d->platform->wake(d->platform->ctx, d->slot, queue_index(q));
}

uint32_t dri1_queue_seen(struct dri1_device *d, unsigned q)
{
    if (!d || q >= d->queues) return 0;
    uint32_t f = lock(d);
    uint32_t n = d->wakes[queue_index(q)];
    unlock(d, f);
    return n;
}

int dri1_queue_sleep(struct dri1_device *d, unsigned q, uint32_t seen, uint32_t timeout_ms)
{
    if (!d || q >= d->queues) return -EINVAL;
    int s = d->platform->wait(d->platform->ctx, d->slot, queue_index(q), &d->wakes[queue_index(q)], seen, timeout_ms);
    return s < 0 ? -EINTR : 0;
}
