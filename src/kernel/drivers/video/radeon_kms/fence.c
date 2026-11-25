/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 2: thin adapter for the Linux v6.1.100 dma-fence and
 * dma-resv services the radeon units use (drivers/dma-buf/dma-fence.c,
 * dma-resv.c). Each function follows the upstream function of the same
 * name; the differences are listed in docs/design/f7-family-radeon-r300.md
 * section 10.3: no RCU (the module runs one kernel thread at a time under
 * the render3d reservation, so a fence list is never read concurrently with
 * its replacement), no tracepoints, no lockdep annotations. fx-gpuplat
 * replaces this file with the upstream units compiled once
 * (gpu-platform-complete.md 4.5). */
#include "include/ciuki_radeon_kms_linux.h"
#include "adapter.h"

struct ww_class reservation_ww_class;

/* ---- dma-fence.c ------------------------------------------------------------ */
static atomic64_t fence_context_counter = ATOMIC64_INIT(1);

u64 dma_fence_context_alloc(unsigned num)
{
    WARN_ON(!num);
    return (u64)atomic64_add_return(num, &fence_context_counter) - num;
}

void dma_fence_init(struct dma_fence *fence, const struct dma_fence_ops *ops, spinlock_t *lock, u64 context, u64 seqno)
{
    BUG_ON(!lock);
    BUG_ON(!ops || !ops->get_driver_name || !ops->get_timeline_name);
    kref_init(&fence->refcount);
    fence->ops = ops;
    INIT_LIST_HEAD(&fence->cb_list);
    fence->lock = lock;
    fence->context = context;
    fence->seqno = seqno;
    fence->flags = 0UL;
    fence->error = 0;
}

void dma_fence_free(struct dma_fence *fence) { kfree(fence); }

void dma_fence_release(struct kref *kref)
{
    struct dma_fence *fence = container_of(kref, struct dma_fence, refcount);
    if (WARN(!list_empty(&fence->cb_list) && !test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &fence->flags),
             "Fence %llu released with pending signals!\n", fence->seqno)) {
        /* upstream: signal with -EDEADLK so the callbacks run */
        fence->error = -EDEADLK;
        dma_fence_signal(fence);
    }
    if (fence->ops->release) fence->ops->release(fence);
    else dma_fence_free(fence);
}

int dma_fence_signal_timestamp_locked(struct dma_fence *fence, ktime_t timestamp);
int dma_fence_signal_timestamp_locked(struct dma_fence *fence, ktime_t timestamp)
{
    struct dma_fence_cb *cur, *tmp;
    struct list_head cb_list;
    if (unlikely(test_and_set_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &fence->flags))) return -EINVAL;
    /* Stash the cb_list before replacing it with the timestamp */
    list_replace(&fence->cb_list, &cb_list);
    fence->timestamp = timestamp;
    set_bit(DMA_FENCE_FLAG_TIMESTAMP_BIT, &fence->flags);
    list_for_each_entry_safe(cur, tmp, &cb_list, node) {
        INIT_LIST_HEAD(&cur->node);
        cur->func(fence, cur);
    }
    return 0;
}

int dma_fence_signal_locked(struct dma_fence *fence) { return dma_fence_signal_timestamp_locked(fence, ktime_get()); }

int dma_fence_signal(struct dma_fence *fence)
{
    unsigned long flags;
    int ret;
    if (!fence) return -EINVAL;
    spin_lock_irqsave(fence->lock, flags);
    ret = dma_fence_signal_timestamp_locked(fence, ktime_get());
    spin_unlock_irqrestore(fence->lock, flags);
    return ret;
}

static bool enable_signaling(struct dma_fence *fence)
{
    bool was_set = test_and_set_bit(DMA_FENCE_FLAG_ENABLE_SIGNAL_BIT, &fence->flags);
    if (test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &fence->flags)) return false;
    if (!was_set && fence->ops->enable_signaling) {
        if (!fence->ops->enable_signaling(fence)) {
            dma_fence_signal_locked(fence);
            return false;
        }
    }
    return true;
}

void dma_fence_enable_sw_signaling(struct dma_fence *fence)
{
    unsigned long flags;
    spin_lock_irqsave(fence->lock, flags);
    enable_signaling(fence);
    spin_unlock_irqrestore(fence->lock, flags);
}

int dma_fence_add_callback(struct dma_fence *fence, struct dma_fence_cb *cb, dma_fence_func_t func)
{
    unsigned long flags;
    int ret = 0;
    if (WARN_ON(!fence || !func)) return -EINVAL;
    if (test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &fence->flags)) {
        INIT_LIST_HEAD(&cb->node);
        return -ENOENT;
    }
    spin_lock_irqsave(fence->lock, flags);
    if (enable_signaling(fence)) {
        cb->func = func;
        list_add_tail(&cb->node, &fence->cb_list);
    } else {
        INIT_LIST_HEAD(&cb->node);
        ret = -ENOENT;
    }
    spin_unlock_irqrestore(fence->lock, flags);
    return ret;
}

bool dma_fence_remove_callback(struct dma_fence *fence, struct dma_fence_cb *cb)
{
    unsigned long flags;
    bool ret;
    spin_lock_irqsave(fence->lock, flags);
    ret = !list_empty(&cb->node);
    if (ret) list_del_init(&cb->node);
    spin_unlock_irqrestore(fence->lock, flags);
    return ret;
}

/* dma_fence_default_wait: the CiukiOS wait re-evaluates the signalled state
 * each scheduler tick (the port's wait_event semantics, design 3.2). */
signed long dma_fence_default_wait(struct dma_fence *fence, bool intr, signed long timeout)
{
    long ret = __ciuki_wait_event_timeout(dma_fence_is_signaled(fence), timeout, intr);
    return ret;
}

signed long dma_fence_wait_timeout(struct dma_fence *fence, bool intr, signed long timeout)
{
    if (WARN_ON(timeout < 0)) return -EINVAL;
    dma_fence_enable_sw_signaling(fence);
    if (fence->ops->wait) return fence->ops->wait(fence, intr, timeout);
    return dma_fence_default_wait(fence, intr, timeout);
}

/* ---- dma-resv.c ------------------------------------------------------------- */
/* The fence table: num live entries out of max slots; each entry keeps its
 * usage (upstream encodes it in the low pointer bits). */
struct dma_resv_list {
    unsigned int num_fences, max_fences;
    struct { struct dma_fence *fence; enum dma_resv_usage usage; } table[];
};

static struct dma_resv_list *list_alloc(unsigned int max)
{
    struct dma_resv_list *l = kzalloc(sizeof(*l) + max * sizeof(l->table[0]), GFP_KERNEL);
    if (l) l->max_fences = max;
    return l;
}

static void list_free(struct dma_resv_list *l)
{
    if (!l) return;
    for (unsigned int i = 0; i < l->num_fences; i++) dma_fence_put(l->table[i].fence);
    kfree(l);
}

void dma_resv_init(struct dma_resv *obj)
{
    mutex_init(&obj->lock.base);
    obj->lock.ctx = NULL;
    obj->fences = NULL;
}

void dma_resv_fini(struct dma_resv *obj)
{
    list_free(obj->fences);
    obj->fences = NULL;
}

int dma_resv_reserve_fences(struct dma_resv *obj, unsigned int num_fences)
{
    struct dma_resv_list *old = obj->fences, *new;
    unsigned int i, j, max;
    dma_resv_assert_held(obj);
    if (WARN_ON(!num_fences)) return -EINVAL;
    if (old && old->max_fences) {
        if (old->num_fences + num_fences <= old->max_fences) return 0;
        max = max(old->num_fences + num_fences, old->max_fences * 2);
    } else {
        max = max(4u, roundup_pow_of_two(num_fences));
    }
    new = list_alloc(max);
    if (!new) return -ENOMEM;
    /* Signalled fences are dropped while copying, as upstream. */
    for (i = 0, j = 0; old && i < old->num_fences; i++) {
        struct dma_fence *f = old->table[i].fence;
        if (dma_fence_is_signaled(f)) { dma_fence_put(f); continue; }
        new->table[j].fence = f;
        new->table[j++].usage = old->table[i].usage;
    }
    new->num_fences = j;
    obj->fences = new;
    kfree(old);
    return 0;
}

void dma_resv_add_fence(struct dma_resv *obj, struct dma_fence *fence, enum dma_resv_usage usage)
{
    struct dma_resv_list *fobj = obj->fences;
    unsigned int i;
    dma_fence_get(fence);
    dma_resv_assert_held(obj);
    if (WARN_ON(!fobj)) { dma_fence_put(fence); return; }
    for (i = 0; i < fobj->num_fences; i++) {
        struct dma_fence *old = fobj->table[i].fence;
        if ((old->context == fence->context && fobj->table[i].usage >= usage && dma_fence_is_later(fence, old)) ||
            dma_fence_is_signaled(old)) {
            fobj->table[i].fence = fence;
            fobj->table[i].usage = usage;
            dma_fence_put(old);
            return;
        }
    }
    if (WARN_ON(fobj->num_fences >= fobj->max_fences)) { dma_fence_put(fence); return; }
    fobj->table[i].fence = fence;
    fobj->table[i].usage = usage;
    fobj->num_fences++;
}

static struct dma_fence *iter_walk(struct dma_resv_iter *cursor)
{
    struct dma_resv_list *l = cursor->fences;
    while (l && cursor->index < cursor->num_fences) {
        unsigned int i = cursor->index++;
        if (l->table[i].usage > cursor->usage) continue;
        cursor->fence = l->table[i].fence;
        cursor->fence_usage = l->table[i].usage;
        return cursor->fence;
    }
    cursor->fence = NULL;
    return NULL;
}

struct dma_fence *dma_resv_iter_first(struct dma_resv_iter *cursor)
{
    cursor->index = 0;
    cursor->fences = cursor->obj->fences;
    cursor->num_fences = cursor->fences ? cursor->fences->num_fences : 0;
    cursor->is_restarted = true;
    return iter_walk(cursor);
}

struct dma_fence *dma_resv_iter_next(struct dma_resv_iter *cursor)
{
    cursor->is_restarted = false;
    return iter_walk(cursor);
}

long dma_resv_wait_timeout(struct dma_resv *obj, enum dma_resv_usage usage, bool intr, unsigned long timeout)
{
    long ret = timeout ? (long)timeout : 1;
    struct dma_resv_iter cursor;
    struct dma_fence *fence;
    /* Upstream iterates with the unlocked iterator, holding a reference on
     * each fence while it waits; the table can change during a wait (a
     * signalled fence replaced), so restart after every wait. */
    for (;;) {
        bool waited = false;
        dma_resv_for_each_fence(&cursor, obj, usage, fence) {
            if (dma_fence_is_signaled(fence)) continue;
            dma_fence_get(fence);
            ret = dma_fence_wait_timeout(fence, intr, ret);
            dma_fence_put(fence);
            if (ret <= 0) return ret;
            waited = true;
            break;
        }
        if (!waited) return ret;
    }
}

bool dma_resv_test_signaled(struct dma_resv *obj, enum dma_resv_usage usage)
{
    struct dma_resv_iter cursor;
    struct dma_fence *fence;
    dma_resv_for_each_fence(&cursor, obj, usage, fence)
        if (!dma_fence_is_signaled(fence)) return false;
    return true;
}

int dma_resv_get_singleton(struct dma_resv *obj, enum dma_resv_usage usage, struct dma_fence **fence)
{
    struct dma_resv_iter cursor;
    struct dma_fence *f, *found = NULL;
    /* Upstream builds a dma_fence_array of several fences; the adapter
     * answers only when at most one unsignalled fence matches. */
    dma_resv_for_each_fence(&cursor, obj, usage, f) {
        if (dma_fence_is_signaled(f)) continue;
        if (found) return -EOPNOTSUPP;
        found = f;
    }
    *fence = dma_fence_get(found);
    return 0;
}
