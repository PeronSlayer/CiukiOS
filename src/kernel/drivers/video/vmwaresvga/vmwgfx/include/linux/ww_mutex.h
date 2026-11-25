/* SPDX-License-Identifier: GPL-2.0-only
 * Wound/wait mutexes (Linux v6.1.100 include/linux/ww_mutex.h semantics) in
 * the port's single-operation model: no other task can hold a lock, so a
 * lock is either free (acquired at once) or already held through the same
 * acquire context (-EALREADY, as __ww_mutex_lock reports it). A lock held
 * without that context is an upstream invariant break: BUG. */
#ifndef CIUKI_VMW_WW_MUTEX_H
#define CIUKI_VMW_WW_MUTEX_H
#include <ciuki_vmwgfx_linux.h>
struct ww_class { const char *name; };
struct ww_acquire_ctx { struct ww_class *ww_class; unsigned acquired; bool done; };
struct ww_mutex { struct mutex base; struct ww_acquire_ctx *ctx; struct ww_class *ww_class; };
#define DEFINE_WW_CLASS(classname) struct ww_class classname = { #classname }
#define DEFINE_WD_CLASS(classname) struct ww_class classname = { #classname }
static inline void ww_mutex_init(struct ww_mutex *l, struct ww_class *c) { mutex_init(&l->base); l->ctx = NULL; l->ww_class = c; }
static inline void ww_acquire_init(struct ww_acquire_ctx *ctx, struct ww_class *c) { ctx->ww_class = c; ctx->acquired = 0; ctx->done = false; }
static inline void ww_acquire_done(struct ww_acquire_ctx *ctx) { ctx->done = true; }
static inline void ww_acquire_fini(struct ww_acquire_ctx *ctx) { (void)ctx; }
static inline int ww_mutex_lock(struct ww_mutex *l, struct ww_acquire_ctx *ctx)
{
    if (l->base.locked) {
        if (ctx && l->ctx == ctx) return -EALREADY;
        BUG();
    }
    l->base.locked = 1; l->ctx = ctx;
    if (ctx) ctx->acquired++;
    return 0;
}
#define ww_mutex_lock_interruptible(l, c) ww_mutex_lock((l), (c))
#define ww_mutex_lock_slow(l, c) ((void)ww_mutex_lock((l), (c)))
#define ww_mutex_lock_slow_interruptible(l, c) ww_mutex_lock((l), (c))
static inline int ww_mutex_trylock(struct ww_mutex *l, struct ww_acquire_ctx *ctx)
{ if (l->base.locked) return 0; l->base.locked = 1; l->ctx = ctx; if (ctx) ctx->acquired++; return 1; }
static inline void ww_mutex_unlock(struct ww_mutex *l)
{ if (l->ctx) l->ctx->acquired--; l->ctx = NULL; l->base.locked = 0; }
static inline bool ww_mutex_is_locked(struct ww_mutex *l) { return l->base.locked != 0; }
static inline void ww_mutex_destroy(struct ww_mutex *l) { (void)l; }
#endif
