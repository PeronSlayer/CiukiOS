/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 2: Linux services the P2 units (requests, contexts, VMAs,
 * GEM objects and their ioctls; ../build.py) call besides those of round 1.
 * Semantics follow Linux v6.1.100; each difference is stated next to the
 * item (execution model: ciuki_i915_linux.h). */
#ifndef CIUKI_I915_EXTRA_H
#define CIUKI_I915_EXTRA_H

/* ---- RCU (one CPU, one port entry at a time: every grace period has
 * elapsed outside every read-side section: ciuki_i915_linux.h) ---------- */
#define get_state_synchronize_rcu() 0UL
#define cond_synchronize_rcu(cookie) ((void)(cookie))
#define init_rcu_head(h) ((void)(h))
#define destroy_rcu_head(h) ((void)(h))
#define might_alloc(gfp) ((void)(gfp))
#define fs_reclaim_acquire(gfp) ((void)(gfp))
#define fs_reclaim_release(gfp) ((void)(gfp))
#define cond_resched_lock(l) 0
#define typeof_member(T, m) typeof(((T *)0)->m)

/* ---- lib/dec_and_lock.c, refcount.h ------------------------------------- */
static inline bool atomic_dec_and_lock_irqsave(atomic_t *a, spinlock_t *l, unsigned long *f)
{ if (atomic_add_unless(a, -1, 1)) return false; spin_lock_irqsave(l, *f); if (atomic_dec_and_test(a)) return true; spin_unlock_irqrestore(l, *f); return false; }
#define atomic_dec_and_lock_irqsave(a, l, f) atomic_dec_and_lock_irqsave(a, l, &(f))
static inline bool refcount_dec_and_lock_irqsave(refcount_t *r, spinlock_t *l, unsigned long *f)
{ return atomic_dec_and_lock_irqsave(&r->refs, l, *f); }

/* ---- lists, bitmaps, strings, math -------------------------------------- */
#define list_for_each_prev(pos, head) for (pos = (head)->prev; pos != (head); pos = pos->prev)
#define for_each_clear_bit(bit, addr, size) \
    for ((bit) = 0; (bit) < (size); (bit)++) if (test_bit((bit), (addr))) continue; else
static inline unsigned long *bitmap_zalloc(unsigned int nbits, gfp_t g) { return kcalloc(BITS_TO_LONGS(nbits), sizeof(unsigned long), g); }
static inline void bitmap_free(const unsigned long *b) { kfree(b); }
char *strrchr(const char *, int);
void *memchr_inv(const void *, int, size_t);
void *krealloc(const void *, size_t, gfp_t);
#define ARCH_KMALLOC_MINALIGN __alignof__(unsigned long long)
static inline u64 div64_u64_rem(u64 dividend, u64 divisor, u64 *rem) { *rem = dividend % divisor; return dividend / divisor; }
static inline u64 nsecs_to_jiffies64(u64 n) { return (n + 999999) / 1000000; }
u64 get_random_u64(void);
/* include/linux/nospec.h: no speculation barrier is needed for the
 * in-order i686 baselines; the index is clamped as upstream's generic mask. */
#define array_index_nospec(index, size) ((index) < (size) ? (index) : 0)
#define hex_dump_to_buffer(buf, len, rs, gs, lb, lbl, ascii) ((void)(lb), (lbl) ? ((lb)[0] = 0, 0) : 0)
#define IOMEM_ERR_PTR(err) ((void __iomem *)ERR_PTR(err))

/* ---- CPU features (arch/x86): the i686 baselines have CLFLUSH from the
 * Pentium 4 on; the port flushes through the owner's callbacks either way
 * (i915_port_io.clflush/wbinvd), and PAT is not programmed by CiukiOS. ---- */
#define X86_FEATURE_CLFLUSH 1
#define static_cpu_has(f) true
#define boot_cpu_has(f) true
#define pat_enabled() false
struct cpuinfo_x86 { unsigned int x86_clflush_size; };
extern struct cpuinfo_x86 boot_cpu_data;
#define stop_machine(fn, data, cpus) (fn)(data)

/* ---- processes, credentials, files (the caller is the CiukiOS client of
 * the DRM file; no Linux credentials: the privileged paths are refused) -- */
#define CAP_SYS_NICE 23
#define CAP_SYS_ADMIN 21
#define capable(cap) false
struct pid { int nr; };
enum pid_type { PIDTYPE_PID, PIDTYPE_TGID };
struct pid *ciuki_i915_task_pid(void);
#define get_task_pid(t, type) ciuki_i915_task_pid()
#define put_pid(p) ((void)(p))
#define pid_nr(p) ((p) ? (p)->nr : 0)
#define O_NONBLOCK 04000
#define fput(f) ((void)(f))

/* ---- power management: no system suspend in the port ------------------- */
typedef int suspend_state_t;
#define PM_SUSPEND_TO_IDLE 1
#define pm_suspend_target_state 0

/* ---- mm --------------------------------------------------------------- */
#define vmap_pfn(pfns, n, prot) NULL
#define dma_unmap_sg(d, sg, n, dir) ((void)(sg))
struct address_space;

/* ---- dma-fence-chain.h, dma-fence-array.h: CiukiOS creates neither
 * (no syncobj timelines, no sync_file: execbuffer refuses the fence
 * arrays, excluded.c); the upstream inline API sees no chain or array. --- */
struct dma_fence_chain { struct dma_fence base; struct dma_fence *prev; u64 prev_seqno; struct dma_fence *fence; };
extern const struct dma_fence_ops dma_fence_chain_ops;
static inline struct dma_fence_chain *to_dma_fence_chain(struct dma_fence *f)
{ return f && f->ops == &dma_fence_chain_ops ? container_of(f, struct dma_fence_chain, base) : NULL; }
struct dma_fence *dma_fence_chain_walk(struct dma_fence *);
#define dma_fence_chain_for_each(iter, head) \
    for (iter = dma_fence_get(head); iter; iter = dma_fence_chain_walk(iter))
int dma_fence_chain_find_seqno(struct dma_fence **, u64);
static inline struct dma_fence_chain *dma_fence_chain_alloc(void) { return NULL; }
static inline void dma_fence_chain_free(struct dma_fence_chain *c) { kfree(c); }
void dma_fence_chain_init(struct dma_fence_chain *, struct dma_fence *, struct dma_fence *, u64);
#define dma_fence_array_for_each(fence, index, head) \
    for (index = 0, fence = (head); index < 1 && fence; ++index)
#define trace_dma_fence_signaled(f) ((void)(f))
struct dma_fence_array *dma_fence_array_create(int, struct dma_fence **, u64, unsigned, bool);
#define get_cpu() 0
#define smp_processor_id() 0
int vscnprintf(char *, size_t, const char *, va_list);
/* kernel/sched/wait_bit.c: bit waits poll the bit (one wait step each). */
#define wait_on_bit(word, bit, mode) ({ while (test_bit((bit), (word))) ciuki_i915_wait_step(); 0; })
#define clear_and_wake_up_bit(bit, word) clear_bit((bit), (word))
#define synchronize_srcu_expedited(s) ((void)(s))
#define INIT_DELAYED_WORK_ONSTACK(w, f) INIT_DELAYED_WORK(w, f)
#define destroy_delayed_work_on_stack(w) ((void)(w))
#define spin_trylock_irq(l) spin_trylock(l)
/* lib/list_sort.c: a stable merge sort (port.c). */
struct list_head;
void list_sort(void *priv, struct list_head *head, int (*cmp)(void *, const struct list_head *, const struct list_head *));
#define put_cpu() ((void)0)
#define io_schedule_timeout(t) schedule_timeout(t)
/* File descriptors: the port has none to give (sync_file out-fences are
 * refused before one would be installed). */
#define O_CLOEXEC 02000000
#define get_unused_fd_flags(f) (-EOPNOTSUPP)
#define fd_install(fd, f) ((void)(fd))
#define put_unused_fd(fd) ((void)(fd))
#endif
