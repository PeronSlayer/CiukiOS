/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: atomics, locks, kref, completion, wait queues, work items, timers,
 * irq_work, seqlocks and ww_mutex for the i915 port (ciuki_i915_linux.h).
 * One port operation runs at a time (see the execution model there): locks
 * record their holder for the assertions, never block; a wait polls the
 * port's hardware progress (ciuki_i915_wait_step, port.c) until its condition
 * holds or its timeout expires, as Linux's would after a wakeup. */
#ifndef CIUKI_I915_SYNC_H
#define CIUKI_I915_SYNC_H

/* ---- atomics (linux/atomic.h) -------------------------------------------- */
typedef struct { int counter; } atomic_t;
/* arch/x86/include/asm/atomic64_32.h: s64 __aligned(8) (cmpxchg8b). */
typedef struct { s64 __attribute__((aligned(8))) counter; } atomic64_t;
typedef struct { long counter; } atomic_long_t;
#define ATOMIC_INIT(i) { (i) }
#define ATOMIC64_INIT(i) { (i) }
#define ATOMIC_LONG_INIT(i) { (i) }
#define __CIUKI_ATOMIC_OPS(T, P, V) \
static inline V P##_read(const T *v) { return __atomic_load_n(&v->counter, __ATOMIC_RELAXED); } \
static inline void P##_set(T *v, V i) { __atomic_store_n(&v->counter, i, __ATOMIC_RELAXED); } \
static inline void P##_add(V i, T *v) { __atomic_fetch_add(&v->counter, i, __ATOMIC_SEQ_CST); } \
static inline void P##_sub(V i, T *v) { __atomic_fetch_sub(&v->counter, i, __ATOMIC_SEQ_CST); } \
static inline void P##_inc(T *v) { P##_add(1, v); } \
static inline void P##_dec(T *v) { P##_sub(1, v); } \
static inline V P##_add_return(V i, T *v) { return __atomic_add_fetch(&v->counter, i, __ATOMIC_SEQ_CST); } \
static inline V P##_sub_return(V i, T *v) { return __atomic_sub_fetch(&v->counter, i, __ATOMIC_SEQ_CST); } \
static inline V P##_fetch_add(V i, T *v) { return __atomic_fetch_add(&v->counter, i, __ATOMIC_SEQ_CST); } \
static inline V P##_fetch_sub(V i, T *v) { return __atomic_fetch_sub(&v->counter, i, __ATOMIC_SEQ_CST); } \
static inline V P##_fetch_inc(T *v) { return P##_fetch_add(1, v); } \
static inline V P##_fetch_dec(T *v) { return P##_fetch_sub(1, v); } \
static inline V P##_fetch_or(V i, T *v) { return __atomic_fetch_or(&v->counter, i, __ATOMIC_SEQ_CST); } \
static inline V P##_fetch_and(V i, T *v) { return __atomic_fetch_and(&v->counter, i, __ATOMIC_SEQ_CST); } \
static inline void P##_or(V i, T *v) { (void)P##_fetch_or(i, v); } \
static inline void P##_and(V i, T *v) { (void)P##_fetch_and(i, v); } \
static inline void P##_andnot(V i, T *v) { (void)P##_fetch_and(~i, v); } \
static inline V P##_inc_return(T *v) { return P##_add_return(1, v); } \
static inline V P##_dec_return(T *v) { return P##_sub_return(1, v); } \
static inline bool P##_dec_and_test(T *v) { return P##_dec_return(v) == 0; } \
static inline bool P##_inc_and_test(T *v) { return P##_inc_return(v) == 0; } \
static inline bool P##_sub_and_test(V i, T *v) { return P##_sub_return(i, v) == 0; } \
static inline V P##_xchg(T *v, V n) { return __atomic_exchange_n(&v->counter, n, __ATOMIC_SEQ_CST); } \
static inline V P##_cmpxchg(T *v, V o, V n) { __atomic_compare_exchange_n(&v->counter, &o, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return o; } \
static inline bool P##_try_cmpxchg(T *v, V *o, V n) { return __atomic_compare_exchange_n(&v->counter, o, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); } \
static inline bool P##_add_unless(T *v, V a, V u) { V c = P##_read(v); do { if (c == u) return false; } while (!P##_try_cmpxchg(v, &c, c + a)); return true; } \
static inline bool P##_inc_not_zero(T *v) { return P##_add_unless(v, 1, 0); } \
static inline V P##_fetch_add_unless(T *v, V a, V u) { V c = P##_read(v); do { if (c == u) break; } while (!P##_try_cmpxchg(v, &c, c + a)); return c; } \
static inline bool P##_dec_and_lock_ciuki(T *v) { return P##_dec_and_test(v); }
__CIUKI_ATOMIC_OPS(atomic_t, atomic, int)
__CIUKI_ATOMIC_OPS(atomic64_t, atomic64, s64)
__CIUKI_ATOMIC_OPS(atomic_long_t, atomic_long, long)
#define atomic_read_acquire(v) atomic_read(v)
#define atomic_set_release(v, i) atomic_set(v, i)
#define atomic_inc_unless_negative(v) ({ int __c = atomic_read(v); __c >= 0 ? (atomic_inc(v), true) : false; })
#define atomic_dec_if_positive(v) ({ int __c = atomic_read(v) - 1; if (__c >= 0) atomic_set(v, __c); __c; })
#define xchg(ptr, v) __atomic_exchange_n((ptr), (v), __ATOMIC_SEQ_CST)
#define cmpxchg(ptr, o, n) ({ typeof(*(ptr)) __o = (o); __atomic_compare_exchange_n((ptr), &__o, (n), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); __o; })
/* 64-bit compare-and-exchange as plain code: one port entry runs at a time
 * on one CPU (no concurrent writer), and i686 would otherwise need a
 * libatomic call for a u64 that is only 4-byte aligned (i915_active.c
 * cmpxchg64 of it->timeline). */
#define cmpxchg64(ptr, o, n) ({ __typeof__(*(ptr)) __c64 = *(ptr), __o64 = (o); if (__c64 == __o64) *(ptr) = (n); __c64; })
#define cmpxchg_relaxed cmpxchg
#define try_cmpxchg(ptr, po, n) __atomic_compare_exchange_n((ptr), (po), (n), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)
#define try_cmpxchg64(ptr, po, n) ({ bool __ok64 = *(ptr) == *(po); if (__ok64) *(ptr) = (n); else *(po) = *(ptr); __ok64; })
#define xchg_relaxed xchg

/* ---- refcount, kref ----------------------------------------------------- */
typedef struct { atomic_t refs; } refcount_t;
#define REFCOUNT_INIT(n) { .refs = ATOMIC_INIT(n) }
static inline void refcount_set(refcount_t *r, int n) { atomic_set(&r->refs, n); }
static inline unsigned int refcount_read(const refcount_t *r) { return (unsigned int)atomic_read(&r->refs); }
static inline void refcount_inc(refcount_t *r) { atomic_inc(&r->refs); }
static inline bool refcount_inc_not_zero(refcount_t *r) { return atomic_inc_not_zero(&r->refs); }
static inline bool refcount_dec_and_test(refcount_t *r) { return atomic_dec_and_test(&r->refs); }
static inline void refcount_dec(refcount_t *r) { atomic_dec(&r->refs); }
static inline void refcount_add(int i, refcount_t *r) { atomic_add(i, &r->refs); }
struct kref { refcount_t refcount; };
#define KREF_INIT(n) { .refcount = REFCOUNT_INIT(n), }
static inline void kref_init(struct kref *k) { refcount_set(&k->refcount, 1); }
static inline unsigned int kref_read(const struct kref *k) { return refcount_read(&k->refcount); }
static inline void kref_get(struct kref *k) { refcount_inc(&k->refcount); }
static inline int kref_put(struct kref *k, void (*release)(struct kref *))
{ if (refcount_dec_and_test(&k->refcount)) { release(k); return 1; } return 0; }
static inline int kref_get_unless_zero(struct kref *k) { return refcount_inc_not_zero(&k->refcount); }
#define kref_put_mutex(k, r, m) kref_put(k, r)
#define kref_put_lock(k, r, l) kref_put(k, r)

/* ---- spinlocks, mutexes, rwsem, seqlock (bookkeeping only) --------------- */
typedef struct { int locked; } raw_spinlock_t;
typedef struct { raw_spinlock_t rlock; } spinlock_t;
typedef struct { int locked; } rwlock_t;
#define __RAW_SPIN_LOCK_UNLOCKED(n) { 0 }
#define __SPIN_LOCK_UNLOCKED(n) { { 0 } }
#define DEFINE_SPINLOCK(x) spinlock_t x = __SPIN_LOCK_UNLOCKED(x)
#define DEFINE_RAW_SPINLOCK(x) raw_spinlock_t x = __RAW_SPIN_LOCK_UNLOCKED(x)
#define spin_lock_init(l) ((l)->rlock.locked = 0)
#define raw_spin_lock_init(l) ((l)->locked = 0)
#define spin_lock(l) ((l)->rlock.locked++)
#define spin_unlock(l) ((l)->rlock.locked--)
#define spin_trylock(l) ((l)->rlock.locked++, 1)
#define spin_lock_irq(l) spin_lock(l)
#define spin_unlock_irq(l) spin_unlock(l)
#define spin_lock_bh(l) spin_lock(l)
#define spin_unlock_bh(l) spin_unlock(l)
#define spin_lock_irqsave(l, f) ((f) = 0, spin_lock(l))
#define spin_unlock_irqrestore(l, f) ((void)(f), spin_unlock(l))
#define spin_lock_nested(l, s) spin_lock(l)
#define spin_lock_irqsave_nested(l, f, s) spin_lock_irqsave(l, f)
#define spin_is_locked(l) ((l)->rlock.locked != 0)
#define assert_spin_locked(l) ((void)(l))
#define raw_spin_lock(l) ((l)->locked++)
#define raw_spin_unlock(l) ((l)->locked--)
#define raw_spin_lock_irqsave(l, f) ((f) = 0, raw_spin_lock(l))
#define raw_spin_unlock_irqrestore(l, f) ((void)(f), raw_spin_unlock(l))
#define raw_spin_lock_irq(l) raw_spin_lock(l)
#define raw_spin_unlock_irq(l) raw_spin_unlock(l)
#define rwlock_init(l) ((l)->locked = 0)
#define read_lock(l) ((void)(l))
#define read_unlock(l) ((void)(l))
#define write_lock(l) ((void)(l))
#define write_unlock(l) ((void)(l))
struct mutex { int locked; const void *owner; struct lockdep_map dep_map; };
#define __MUTEX_INITIALIZER(n) { 0, NULL, { 0 } }
#define __mutex_init(m, n, k) mutex_init(m)
#define DEFINE_MUTEX(m) struct mutex m = __MUTEX_INITIALIZER(m)
#define mutex_init(m) ((m)->locked = 0, (m)->owner = NULL)
#define mutex_destroy(m) ((void)(m))
#define mutex_lock(m) ((m)->locked++)
#define mutex_lock_nested(m, s) mutex_lock(m)
#define mutex_lock_interruptible(m) ((m)->locked++, 0)
#define mutex_lock_interruptible_nested(m, s) mutex_lock_interruptible(m)
#define mutex_lock_killable(m) ((m)->locked++, 0)
#define mutex_trylock(m) ((m)->locked ? 0 : ((m)->locked++, 1))
#define mutex_unlock(m) ((m)->locked--)
#define mutex_is_locked(m) ((m)->locked != 0)
#define mutex_lock_io(m) mutex_lock(m)
struct rw_semaphore { int count; };
#define init_rwsem(s) ((s)->count = 0)
#define down_read(s) ((void)(s))
#define up_read(s) ((void)(s))
#define down_write(s) ((void)(s))
#define up_write(s) ((void)(s))
#define down_read_trylock(s) 1
#define down_write_trylock(s) 1
#define down_write_killable(s) 0
typedef struct { unsigned sequence; } seqcount_t;
typedef struct { seqcount_t seqcount; spinlock_t lock; } seqlock_t;
typedef seqcount_t seqcount_mutex_t;
#define seqcount_init(s) ((s)->sequence = 0)
#define seqprop_sequence(s) READ_ONCE((s)->sequence)
#define seqcount_mutex_init(s, m) seqcount_init(s)
#define seqlock_init(s) (seqcount_init(&(s)->seqcount), spin_lock_init(&(s)->lock))
#define DEFINE_SEQLOCK(x) seqlock_t x = { { 0 }, __SPIN_LOCK_UNLOCKED(x) }
static inline unsigned read_seqbegin(const seqlock_t *s) { return READ_ONCE(s->seqcount.sequence); }
static inline unsigned read_seqretry(const seqlock_t *s, unsigned start) { return READ_ONCE(s->seqcount.sequence) != start; }
static inline void write_seqlock(seqlock_t *s) { s->seqcount.sequence++; }
static inline void write_sequnlock(seqlock_t *s) { s->seqcount.sequence++; }
#define write_seqlock_irqsave(s, f) ((f) = 0, write_seqlock(s))
#define write_sequnlock_irqrestore(s, f) ((void)(f), write_sequnlock(s))
#define write_seqlock_irq(s) write_seqlock(s)
#define write_sequnlock_irq(s) write_sequnlock(s)
#define read_seqcount_begin(s) READ_ONCE((s)->sequence)
#define read_seqcount_retry(s, start) (READ_ONCE((s)->sequence) != (start))
#define raw_read_seqcount_begin(s) read_seqcount_begin(s)
#define write_seqcount_begin(s) ((s)->sequence++)
#define write_seqcount_end(s) ((s)->sequence++)
#define write_seqcount_invalidate(s) ((s)->sequence += 2)
struct ww_class { int unused; };
struct ww_acquire_ctx { int unused; unsigned int acquired; struct ww_class *ww_class; bool interruptible; };
struct ww_mutex { struct mutex base; struct ww_acquire_ctx *ctx; };
#define DEFINE_WW_CLASS(c) struct ww_class c = { 0 }
#define DEFINE_WD_CLASS(c) struct ww_class c = { 0 }
static inline void ww_mutex_init(struct ww_mutex *l, struct ww_class *c) { mutex_init(&l->base); l->ctx = NULL; }
static inline void ww_acquire_init(struct ww_acquire_ctx *ctx, struct ww_class *c) { ctx->acquired = 0; ctx->ww_class = c; }
static inline void ww_acquire_done(struct ww_acquire_ctx *ctx) { }
static inline void ww_acquire_fini(struct ww_acquire_ctx *ctx) { }
static inline int ww_mutex_lock(struct ww_mutex *l, struct ww_acquire_ctx *ctx) { mutex_lock(&l->base); l->ctx = ctx; if (ctx) ctx->acquired++; return 0; }
static inline int ww_mutex_lock_interruptible(struct ww_mutex *l, struct ww_acquire_ctx *ctx) { return ww_mutex_lock(l, ctx); }
static inline void ww_mutex_lock_slow(struct ww_mutex *l, struct ww_acquire_ctx *ctx) { ww_mutex_lock(l, ctx); }
static inline int ww_mutex_lock_slow_interruptible(struct ww_mutex *l, struct ww_acquire_ctx *ctx) { return ww_mutex_lock(l, ctx); }
static inline int ww_mutex_trylock(struct ww_mutex *l, struct ww_acquire_ctx *ctx) { if (mutex_is_locked(&l->base)) return 0; ww_mutex_lock(l, ctx); return 1; }
static inline void ww_mutex_unlock(struct ww_mutex *l) { if (l->ctx) l->ctx->acquired--; l->ctx = NULL; mutex_unlock(&l->base); }
static inline bool ww_mutex_is_locked(struct ww_mutex *l) { return mutex_is_locked(&l->base); }
#define ww_mutex_destroy(l) ((void)(l))

/* ---- completion, wait queues, scheduling -------------------------------- */
struct task_struct { int pid; char comm[16]; };
extern struct task_struct ciuki_i915_task;
#define current (&ciuki_i915_task)
#define TASK_RUNNING 0
#define TASK_INTERRUPTIBLE 1
#define TASK_UNINTERRUPTIBLE 2
#define TASK_KILLABLE 0x102
#define TASK_NORMAL 3
#define set_current_state(s) ((void)(s))
#define __set_current_state(s) ((void)(s))
#define signal_pending(t) 0
#define signal_pending_state(s, t) 0
#define fatal_signal_pending(t) 0
#define need_resched() 0
#define yield() ciuki_i915_wait_step()
/* A function, not a macro: upstream also calls ->schedule(rq, attr) members. */
void schedule(void);
#define io_schedule() ciuki_i915_wait_step()
#define wake_up_process(t) 0
#define task_pid_nr(t) 0
#define get_task_comm(buf, t) strcpy(buf, (t)->comm)
#define TASK_COMM_LEN 16
void ciuki_i915_wait_step(void);
long schedule_timeout(long timeout);
#define schedule_timeout_interruptible schedule_timeout
#define schedule_timeout_uninterruptible schedule_timeout
#define schedule_hrtimeout(e, m) (ciuki_i915_wait_step(), 0)
struct wait_queue_entry;
typedef int (*wait_queue_func_t)(struct wait_queue_entry *, unsigned, int, void *);
struct wait_queue_entry { unsigned int flags; void *private; wait_queue_func_t func; struct list_head entry; };
typedef struct wait_queue_entry wait_queue_entry_t;
struct wait_queue_head { spinlock_t lock; struct list_head head; };
typedef struct wait_queue_head wait_queue_head_t;
#define __WAIT_QUEUE_HEAD_INITIALIZER(name) { __SPIN_LOCK_UNLOCKED(name.lock), { &(name).head, &(name).head } }
#define DECLARE_WAIT_QUEUE_HEAD(name) struct wait_queue_head name = __WAIT_QUEUE_HEAD_INITIALIZER(name)
#define init_waitqueue_head(wq) (spin_lock_init(&(wq)->lock), INIT_LIST_HEAD(&(wq)->head))
#define init_waitqueue_entry(e, t) ((e)->flags = 0, (e)->private = (t), (e)->func = NULL)
#define init_wait(e) init_waitqueue_entry(e, current)
#define DEFINE_WAIT(name) struct wait_queue_entry name = { 0, current, NULL, LIST_HEAD_INIT((name).entry) }
#define __init_waitqueue_head(wq, n, k) init_waitqueue_head(wq)
static inline void __add_wait_queue(struct wait_queue_head *wq, struct wait_queue_entry *e) { list_add(&e->entry, &wq->head); }
static inline void __add_wait_queue_entry_tail(struct wait_queue_head *wq, struct wait_queue_entry *e) { list_add_tail(&e->entry, &wq->head); }
static inline void __remove_wait_queue(struct wait_queue_head *wq, struct wait_queue_entry *e) { list_del(&e->entry); }
#define add_wait_queue(wq, e) __add_wait_queue(wq, e)
#define remove_wait_queue(wq, e) __remove_wait_queue(wq, e)
/* kernel/sched/wait_bit.c: the hashed wait queues of wake_up_var. Entries
 * (i915_active.c barrier_wake) are called by wake_up_var with the bucket's
 * key, as __wake_up does; waiters poll their condition (wait steps). */
struct wait_queue_head *__var_waitqueue(void *p);
void wake_up_var(void *var);
#define ___wait_var_event(var, cond, state, excl, ret, cmd) ({ while (!(cond)) ciuki_i915_wait_step(); 0; })
#define prepare_to_wait(wq, e, s) ((void)(wq), (void)(e))
#define prepare_to_wait_exclusive(wq, e, s) ((void)(wq), (void)(e))
#define finish_wait(wq, e) ((void)(wq), (void)(e))
#define wake_up(wq) ((void)(wq))
#define wake_up_all(wq) ((void)(wq))
#define wake_up_interruptible(wq) ((void)(wq))
#define wake_up_interruptible_all(wq) ((void)(wq))
#define waitqueue_active(wq) (!list_empty(&(wq)->head))
#define wq_has_sleeper(wq) waitqueue_active(wq)
#define wait_var_event(var, cond) do { while (!(cond)) ciuki_i915_wait_step(); } while (0)
#define wait_var_event_killable(var, cond) ({ while (!(cond)) ciuki_i915_wait_step(); 0; })
long ciuki_i915_wait_deadline(long timeout); /* jiffies left, 0 when expired */
#define wait_event(wq, cond) do { while (!(cond)) ciuki_i915_wait_step(); } while (0)
#define wait_event_interruptible(wq, cond) ({ while (!(cond)) ciuki_i915_wait_step(); 0; })
#define wait_event_killable(wq, cond) wait_event_interruptible(wq, cond)
#define wait_event_timeout(wq, cond, t) ({ long __t = (t); while (!(cond) && (__t = ciuki_i915_wait_deadline(__t)) > 0) ; (cond) ? (__t ? __t : 1) : 0; })
#define wait_event_interruptible_timeout(wq, cond, t) wait_event_timeout(wq, cond, t)
#define wait_event_lock_irq(wq, cond, lock) wait_event(wq, cond)
struct completion { unsigned int done; wait_queue_head_t wait; };
#define COMPLETION_INITIALIZER(work) { 0, __WAIT_QUEUE_HEAD_INITIALIZER((work).wait) }
#define DECLARE_COMPLETION(work) struct completion work = COMPLETION_INITIALIZER(work)
static inline void init_completion(struct completion *x) { x->done = 0; init_waitqueue_head(&x->wait); }
static inline void reinit_completion(struct completion *x) { x->done = 0; }
static inline void complete(struct completion *x) { x->done++; }
static inline void complete_all(struct completion *x) { x->done = UINT_MAX / 2; }
static inline bool completion_done(struct completion *x) { return x->done != 0; }
static inline bool try_wait_for_completion(struct completion *x) { if (!x->done) return false; if (x->done != UINT_MAX / 2) x->done--; return true; }
void wait_for_completion(struct completion *);
unsigned long wait_for_completion_timeout(struct completion *, unsigned long);
static inline int wait_for_completion_interruptible(struct completion *x) { wait_for_completion(x); return 0; }

/* ---- time (linux/jiffies.h, ktime.h, delay.h) --------------------------- */
extern volatile unsigned long jiffies;
u64 ciuki_i915_now_ns(void);
#define jiffies_64 ((u64)jiffies)
#define get_jiffies_64() ((u64)jiffies)
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define time_before_eq(a, b) time_after_eq(b, a)
#define time_is_before_jiffies(a) time_after(jiffies, a)
#define time_is_after_jiffies(a) time_before(jiffies, a)
static inline unsigned long msecs_to_jiffies(unsigned int m) { return m; }
static inline unsigned long usecs_to_jiffies(unsigned int u) { return (u + 999) / 1000; }
static inline unsigned long nsecs_to_jiffies(u64 n) { return (unsigned long)((n + 999999) / 1000000); }
static inline unsigned int jiffies_to_msecs(unsigned long j) { return (unsigned int)j; }
static inline unsigned int jiffies_to_usecs(unsigned long j) { return (unsigned int)j * 1000; }
static inline u64 jiffies_to_nsecs(unsigned long j) { return (u64)j * 1000000; }
#define round_jiffies_up(j) (j)
#define round_jiffies_up_relative(j) (j)
#define round_jiffies_relative(j) (j)
static inline ktime_t ktime_get(void) { return (ktime_t)ciuki_i915_now_ns(); }
#define ktime_get_raw ktime_get
#define ktime_get_real ktime_get
#define ktime_get_boottime ktime_get
static inline u64 ktime_get_ns(void) { return ciuki_i915_now_ns(); }
#define ktime_get_raw_ns ktime_get_ns
#define ktime_get_mono_fast_ns ktime_get_ns
#define ktime_get_raw_fast_ns ktime_get_ns
#define local_clock ktime_get_ns
#define sched_clock ktime_get_ns
static inline time64_t ktime_get_real_seconds(void) { return (time64_t)(ciuki_i915_now_ns() / NSEC_PER_SEC); }
#define ktime_set(s, ns) ((ktime_t)(s) * NSEC_PER_SEC + (ns))
#define ktime_add(a, b) ((a) + (b))
#define ktime_add_ns(a, n) ((a) + (n))
#define ktime_add_us(a, u) ((a) + (ktime_t)(u) * NSEC_PER_USEC)
#define ktime_add_ms(a, m) ((a) + (ktime_t)(m) * NSEC_PER_MSEC)
#define ktime_sub(a, b) ((a) - (b))
#define ktime_compare(a, b) ((a) < (b) ? -1 : (a) > (b) ? 1 : 0)
#define ktime_after(a, b) ((a) > (b))
#define ktime_before(a, b) ((a) < (b))
#define ktime_to_ns(k) ((s64)(k))
#define ktime_to_us(k) ((s64)(k) / NSEC_PER_USEC)
#define ktime_to_ms(k) ((s64)(k) / NSEC_PER_MSEC)
#define ns_to_ktime(n) ((ktime_t)(n))
#define ms_to_ktime(m) ((ktime_t)(m) * NSEC_PER_MSEC)
#define us_to_ktime(u) ((ktime_t)(u) * NSEC_PER_USEC)
#define ktime_us_delta(a, b) ktime_to_us(ktime_sub(a, b))
#define ktime_ms_delta(a, b) ktime_to_ms(ktime_sub(a, b))
#define ktime_sub_ns(a, n) ((a) - (n))
#define ktime_to_timespec64(k) ((struct timespec64){ (k) / NSEC_PER_SEC, (k) % NSEC_PER_SEC })
struct timespec64 { time64_t tv_sec; long tv_nsec; };
void ciuki_i915_udelay(unsigned long us);
#define udelay(u) ciuki_i915_udelay(u)
#define ndelay(n) ciuki_i915_udelay(((n) + 999) / 1000)
#define mdelay(m) ciuki_i915_udelay((unsigned long)(m) * 1000)
#define msleep(m) ciuki_i915_udelay((unsigned long)(m) * 1000)
#define msleep_interruptible(m) (ciuki_i915_udelay((unsigned long)(m) * 1000), 0)
#define usleep_range(a, b) ciuki_i915_udelay(a)
#define usleep_range_state(a, b, s) ciuki_i915_udelay(a)
#define fsleep(u) ciuki_i915_udelay(u)
#define ssleep(s) ciuki_i915_udelay((unsigned long)(s) * 1000000)

/* ---- workqueues, timers, hrtimers, irq_work, tasklets -------------------- */
struct work_struct;
typedef void (*work_func_t)(struct work_struct *);
/* due: jiffies at which a delayed item may run (0: at the next run). */
struct work_struct { atomic_long_t data; struct list_head entry; work_func_t func; unsigned long due; struct lockdep_map lockdep_map; };
struct timer_list { struct hlist_node entry; unsigned long expires; void (*function)(struct timer_list *); u32 flags; };
struct delayed_work { struct work_struct work; struct timer_list timer; struct workqueue_struct *wq; int cpu; };
struct rcu_work { struct work_struct work; struct workqueue_struct *wq; };
struct workqueue_struct { int unused; };
struct rcu_head { struct rcu_head *next; void (*func)(struct rcu_head *); };
#define callback_head rcu_head
extern struct workqueue_struct *system_wq, *system_highpri_wq, *system_long_wq, *system_unbound_wq, *system_freezable_wq;
void ciuki_i915_queue_work(struct work_struct *);
bool ciuki_i915_cancel_work(struct work_struct *);
void ciuki_i915_flush_work(struct work_struct *);
#define WORK_STRUCT_PENDING_BIT 0
#define INIT_WORK(w, f) do { atomic_long_set(&(w)->data, 0); INIT_LIST_HEAD(&(w)->entry); (w)->func = (f); (w)->due = 0; } while (0)
#define INIT_WORK_ONSTACK INIT_WORK
#define __INIT_WORK(w, f, s) INIT_WORK(w, f)
#define INIT_DELAYED_WORK(w, f) do { INIT_WORK(&(w)->work, f); (w)->timer.expires = 0; } while (0)
#define INIT_RCU_WORK(w, f) INIT_WORK(&(w)->work, f)
#define DECLARE_WORK(n, f) struct work_struct n = { ATOMIC_LONG_INIT(0), LIST_HEAD_INIT((n).entry), (f), 0, { 0 } }
void ciuki_i915_queue_delayed(struct work_struct *, unsigned long delay, bool modify);
#define destroy_work_on_stack(w) ((void)(w))
#define work_pending(w) (atomic_long_read(&(w)->data) != 0)
#define delayed_work_pending(w) work_pending(&(w)->work)
#define to_delayed_work(w) container_of(w, struct delayed_work, work)
#define queue_work(wq, w) (ciuki_i915_queue_work(w), true)
#define queue_rcu_work(wq, w) (ciuki_i915_queue_work(&(w)->work), true)
#define schedule_work(w) (ciuki_i915_queue_work(w), true)
#define queue_delayed_work(wq, w, d) (ciuki_i915_queue_delayed(&(w)->work, (d), false), true)
#define mod_delayed_work(wq, w, d) (ciuki_i915_queue_delayed(&(w)->work, (d), true), true)
#define schedule_delayed_work(w, d) (ciuki_i915_queue_delayed(&(w)->work, (d), false), true)
#define cancel_work(w) ciuki_i915_cancel_work(w)
#define cancel_work_sync(w) ciuki_i915_cancel_work(w)
#define cancel_delayed_work(w) ciuki_i915_cancel_work(&(w)->work)
#define cancel_delayed_work_sync(w) ciuki_i915_cancel_work(&(w)->work)
#define flush_work(w) (ciuki_i915_flush_work(w), true)
#define flush_delayed_work(w) (ciuki_i915_flush_work(&(w)->work), true)
#define flush_workqueue(wq) ciuki_i915_flush_work(NULL)
#define drain_workqueue(wq) ciuki_i915_flush_work(NULL)
#define flush_scheduled_work() ciuki_i915_flush_work(NULL)
#define alloc_workqueue(fmt, f, m, ...) system_wq
#define alloc_ordered_workqueue(fmt, f, ...) system_wq
#define destroy_workqueue(wq) ((void)(wq))
#define WQ_HIGHPRI 0x10
#define WQ_UNBOUND 0x2
#define WQ_MEM_RECLAIM 0x8
#define WQ_FREEZABLE 0x4
/* kernel/time/timer.c: timers run from the port's wait steps and at the
 * end of every port entry once due (port.c ciuki_i915_run_due). */
#define TIMER_IRQSAFE 0x00200000
#define timer_setup(t, f, fl) ((t)->function = (f), (t)->flags = (fl), (t)->expires = 0, (t)->entry.pprev = NULL, (t)->entry.next = NULL)
#define from_timer(var, callback_timer, timer_fieldname) container_of(callback_timer, typeof(*var), timer_fieldname)
int mod_timer(struct timer_list *, unsigned long expires);
int del_timer(struct timer_list *);
#define add_timer(t) ((void)mod_timer((t), (t)->expires))
#define del_timer_sync(t) del_timer(t)
#define timer_pending(t) (!hlist_unhashed(&(t)->entry))
#define destroy_timer_on_stack(t) ((void)(t))
#define timer_shutdown_sync(t) del_timer(t)
enum hrtimer_restart { HRTIMER_NORESTART, HRTIMER_RESTART };
enum hrtimer_mode { HRTIMER_MODE_ABS = 0, HRTIMER_MODE_REL = 1, HRTIMER_MODE_PINNED = 2, HRTIMER_MODE_SOFT = 4 };
#define HRTIMER_MODE_REL_PINNED HRTIMER_MODE_REL
#define HRTIMER_MODE_ABS_PINNED HRTIMER_MODE_ABS
#define CLOCK_MONOTONIC 1
#define CLOCK_REALTIME 0
/* kernel/time/hrtimer.c: armed timers fire from the port's wait steps and
 * entry exits once due (port.c); cancel reports whether the timer was
 * still armed, as upstream (i915_request.c __rq_cancel_watchdog drops the
 * watchdog's request reference only then). */
struct hrtimer { ktime_t expires; enum hrtimer_restart (*function)(struct hrtimer *); struct hrtimer *next; bool armed; };
#define hrtimer_init(t, c, m) ((t)->expires = 0, (t)->function = NULL, (t)->next = NULL, (t)->armed = false)
void ciuki_i915_hrtimer_start(struct hrtimer *, ktime_t, int mode);
int hrtimer_try_to_cancel(struct hrtimer *);
#define hrtimer_start(t, e, m) ciuki_i915_hrtimer_start((t), (e), (m))
#define hrtimer_start_range_ns(t, e, d, m) ciuki_i915_hrtimer_start((t), (e), (m))
#define hrtimer_cancel(t) hrtimer_try_to_cancel(t)
#define hrtimer_active(t) ((t)->armed)
#define hrtimer_forward_now(t, i) ((t)->expires = ktime_get() + (i), 1)
#define hrtimer_set_expires(t, e) ((t)->expires = (e))
#define hrtimer_get_expires(t) ((t)->expires)
#define hrtimer_init_sleeper_on_stack(...) ((void)0)
/* include/linux/smp_types.h __call_single_node, irq_work.h struct irq_work. */
struct __call_single_node { struct llist_node llist; unsigned int u_flags; u16 src, dst; };
struct irq_work { struct __call_single_node node; void (*func)(struct irq_work *); unsigned int flags; };
#define init_irq_work(w, f) ((w)->func = (f), (w)->flags = 0)
#define IRQ_WORK_INIT(f) ((struct irq_work){ .func = (f) })
#define IRQ_WORK_INIT_HARD(f) IRQ_WORK_INIT(f)
static inline bool irq_work_queue(struct irq_work *w) { w->func(w); return true; }
#define irq_work_sync(w) ((void)(w))
#define irq_work_is_busy(w) 0
struct tasklet_struct { void (*callback)(struct tasklet_struct *); unsigned long data; atomic_t count; unsigned long state; void (*func)(unsigned long); bool use_callback; };
#define tasklet_setup(t, cb) ((t)->callback = (cb), (t)->use_callback = true)
#define tasklet_init(t, f, d) ((t)->func = (f), (t)->data = (d), (t)->use_callback = false)
#define tasklet_hi_schedule(t) ((t)->use_callback ? (t)->callback(t) : (t)->func((t)->data))
#define tasklet_schedule(t) tasklet_hi_schedule(t)
#define tasklet_kill(t) ((void)(t))
#define tasklet_disable(t) ((void)(t))
#define tasklet_disable_nosync(t) ((void)(t))
#define tasklet_enable(t) ((void)(t))
#define tasklet_unlock(t) clear_bit(TASKLET_STATE_RUN, &(t)->state)
#define tasklet_trylock(t) !test_and_set_bit(TASKLET_STATE_RUN, &(t)->state)
#define tasklet_unlock_spin_wait(t) ((void)(t))
enum { TASKLET_STATE_SCHED, TASKLET_STATE_RUN };
#define tasklet_unlock_wait(t) ((void)(t))
#define from_tasklet(var, callback_tasklet, tasklet_fieldname) container_of(callback_tasklet, typeof(*var), tasklet_fieldname)
#define call_rcu(h, f) ciuki_i915_call_rcu((h), (f))
#define DECLARE_EWMA(name, _precision, _weight_rcp) \
    struct ewma_##name { unsigned long internal; }; \
    static inline void ewma_##name##_init(struct ewma_##name *e) { e->internal = 0; } \
    static inline unsigned long ewma_##name##_read(struct ewma_##name *e) { return e->internal >> (_precision); } \
    static inline void ewma_##name##_add(struct ewma_##name *e, unsigned long val) \
    { unsigned long internal = READ_ONCE(e->internal); unsigned long weight_rcp = ilog2(_weight_rcp); \
      WRITE_ONCE(e->internal, internal ? (((internal << weight_rcp) - internal) + (val << (_precision))) >> weight_rcp : (val << (_precision))); }

/* ---- notifier, pm_qos ----------------------------------------------------- */
struct notifier_block { int (*notifier_call)(struct notifier_block *, unsigned long, void *); struct notifier_block *next; int priority; };
struct blocking_notifier_head { struct rw_semaphore rwsem; struct notifier_block *head; };
struct atomic_notifier_head { spinlock_t lock; struct notifier_block *head; };
#define NOTIFY_DONE 0
#define NOTIFY_OK 1
#define NOTIFY_BAD 0x8002
#define BLOCKING_NOTIFIER_INIT(name) { .head = NULL }
#define BLOCKING_INIT_NOTIFIER_HEAD(name) ((name)->head = NULL)
#define ATOMIC_INIT_NOTIFIER_HEAD(name) ((name)->head = NULL)
struct pm_qos_request { int value; };
struct dev_pm_qos_request { int value; };
#define cpu_latency_qos_add_request(r, v) ((r)->value = (v))
#define cpu_latency_qos_update_request(r, v) ((r)->value = (v))
#define cpu_latency_qos_remove_request(r) ((void)(r))
#define PM_QOS_DEFAULT_VALUE (-1)
#endif
