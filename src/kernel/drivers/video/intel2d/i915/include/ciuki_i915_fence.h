/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: linux/dma-fence.h, dma-resv.h and the remaining small kernel
 * services (interrupts, tracepoints, perf, stack depot, fault injection,
 * HDMI infoframe types, ctype) for the i915 port (ciuki_i915_linux.h).
 * dma-fence follows drivers/dma-buf/dma-fence.c of Linux v6.1.100 for the
 * signalling and callback rules the ported units rely on (port.c). */
#ifndef CIUKI_I915_FENCE_H
#define CIUKI_I915_FENCE_H

/* ---- dma-fence ------------------------------------------------------------ */
struct dma_fence;
struct dma_fence_cb;
typedef void (*dma_fence_func_t)(struct dma_fence *, struct dma_fence_cb *);
struct dma_fence_cb { struct list_head node; dma_fence_func_t func; };
struct dma_fence_ops {
    bool use_64bit_seqno;
    const char *(*get_driver_name)(struct dma_fence *);
    const char *(*get_timeline_name)(struct dma_fence *);
    bool (*enable_signaling)(struct dma_fence *);
    bool (*signaled)(struct dma_fence *);
    signed long (*wait)(struct dma_fence *, bool, signed long);
    void (*release)(struct dma_fence *);
    void (*fence_value_str)(struct dma_fence *, char *, int);
    void (*timeline_value_str)(struct dma_fence *, char *, int);
    void (*set_deadline)(struct dma_fence *, ktime_t);
};
struct dma_fence {
    spinlock_t *lock;
    const struct dma_fence_ops *ops;
    union { struct list_head cb_list; ktime_t timestamp; struct rcu_head rcu; };
    u64 context;
    u64 seqno;
    unsigned long flags;
    struct kref refcount;
    int error;
};
enum dma_fence_flag_bits {
    DMA_FENCE_FLAG_SIGNALED_BIT,
    DMA_FENCE_FLAG_TIMESTAMP_BIT,
    DMA_FENCE_FLAG_ENABLE_SIGNAL_BIT,
    DMA_FENCE_FLAG_USER_BITS,
};
void dma_fence_init(struct dma_fence *, const struct dma_fence_ops *, spinlock_t *, u64, u64);
void dma_fence_release(struct kref *);
void dma_fence_free(struct dma_fence *);
int dma_fence_signal(struct dma_fence *);
int dma_fence_signal_locked(struct dma_fence *);
int dma_fence_signal_timestamp(struct dma_fence *, ktime_t);
int dma_fence_signal_timestamp_locked(struct dma_fence *, ktime_t);
signed long dma_fence_wait_timeout(struct dma_fence *, bool, signed long);
signed long dma_fence_default_wait(struct dma_fence *, bool, signed long);
int dma_fence_add_callback(struct dma_fence *, struct dma_fence_cb *, dma_fence_func_t);
bool dma_fence_remove_callback(struct dma_fence *, struct dma_fence_cb *);
void dma_fence_enable_sw_signaling(struct dma_fence *);
u64 dma_fence_context_alloc(unsigned);
struct dma_fence *dma_fence_get_stub(void);
struct dma_fence *dma_fence_get(struct dma_fence *f);
void dma_fence_put(struct dma_fence *f);
static inline struct dma_fence *dma_fence_get_rcu(struct dma_fence *f) { return kref_get_unless_zero(&f->refcount) ? f : NULL; }
/* include/linux/dma-fence.h dma_fence_get_rcu_safe: NULL for no fence. */
static inline struct dma_fence *dma_fence_get_rcu_safe(struct dma_fence **fencep)
{
    for (;;) {
        struct dma_fence *f = READ_ONCE(*fencep);
        if (!f) return NULL;
        if (!dma_fence_get_rcu(f)) continue;
        if (f == READ_ONCE(*fencep)) return f;
        dma_fence_put(f);
    }
}
static inline bool dma_fence_is_signaled_locked(struct dma_fence *f)
{ if (test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &f->flags)) return true; if (f->ops->signaled && f->ops->signaled(f)) { dma_fence_signal_locked(f); return true; } return false; }
static inline bool dma_fence_is_signaled(struct dma_fence *f)
{ if (test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &f->flags)) return true; if (f->ops->signaled && f->ops->signaled(f)) { dma_fence_signal(f); return true; } return false; }
static inline long dma_fence_wait(struct dma_fence *f, bool intr) { long r = dma_fence_wait_timeout(f, intr, MAX_SCHEDULE_TIMEOUT); return r < 0 ? r : 0; }
static inline void dma_fence_set_error(struct dma_fence *f, int e) { f->error = e; }
static inline int dma_fence_get_status_locked(struct dma_fence *f) { return dma_fence_is_signaled_locked(f) ? (f->error ? f->error : 1) : 0; }
static inline int dma_fence_get_status(struct dma_fence *f) { return dma_fence_get_status_locked(f); }
static inline bool __dma_fence_is_later(u64 f1, u64 f2, const struct dma_fence_ops *ops) { return ops->use_64bit_seqno ? f1 > f2 : (int)(lower_32_bits(f1) - lower_32_bits(f2)) > 0; }
static inline bool dma_fence_is_later(struct dma_fence *f1, struct dma_fence *f2) { return __dma_fence_is_later(f1->seqno, f2->seqno, f1->ops); }
#define dma_fence_is_array(f) 0
#define dma_fence_is_chain(f) 0
#define dma_fence_is_container(f) 0
#define to_dma_fence_array(f) ((struct dma_fence_array *)NULL)
struct dma_fence_array { struct dma_fence base; unsigned num_fences; struct dma_fence **fences; };
#define dma_fence_describe(f, m) ((void)(f))
#define dma_fence_begin_signalling() true
#define dma_fence_end_signalling(c) ((void)(c))
#define dma_fence_set_deadline(f, d) ((void)(f))
#define dma_fence_unwrap_for_each(f, i, h) for ((void)(i), f = (h); f; f = NULL)
struct dma_fence_unwrap { int unused; };
#define DMA_FENCE_TRACE(f, fmt...) ((void)0)
struct sync_file { struct dma_fence *fence; struct file *file; };
#define sync_file_create(f) ((struct sync_file *)NULL)
#define sync_file_get_fence(fd) ((struct dma_fence *)NULL)

/* ---- dma-resv (single owner: shared/exclusive slots kept in a list) ---- */
enum dma_resv_usage { DMA_RESV_USAGE_KERNEL, DMA_RESV_USAGE_WRITE, DMA_RESV_USAGE_READ, DMA_RESV_USAGE_BOOKKEEP };
#define CIUKI_RESV_FENCES 8
struct dma_resv { struct ww_mutex lock; struct dma_fence *fences[CIUKI_RESV_FENCES]; enum dma_resv_usage usage[CIUKI_RESV_FENCES]; unsigned int count; };
struct dma_resv_iter { struct dma_resv *obj; enum dma_resv_usage usage; struct dma_fence *fence; enum dma_resv_usage fence_usage; unsigned int index; bool is_restarted; };
extern struct ww_class reservation_ww_class;
void dma_resv_init(struct dma_resv *);
void dma_resv_fini(struct dma_resv *);
int dma_resv_reserve_fences(struct dma_resv *, unsigned int);
void dma_resv_add_fence(struct dma_resv *, struct dma_fence *, enum dma_resv_usage);
bool dma_resv_test_signaled(struct dma_resv *, enum dma_resv_usage);
long dma_resv_wait_timeout(struct dma_resv *, enum dma_resv_usage, bool, unsigned long);
int dma_resv_get_singleton(struct dma_resv *, enum dma_resv_usage, struct dma_fence **);
int dma_resv_get_fences(struct dma_resv *, enum dma_resv_usage, unsigned int *, struct dma_fence ***);
struct dma_fence *dma_resv_iter_first_unlocked(struct dma_resv_iter *);
struct dma_fence *dma_resv_iter_next_unlocked(struct dma_resv_iter *);
struct dma_fence *dma_resv_iter_first(struct dma_resv_iter *);
struct dma_fence *dma_resv_iter_next(struct dma_resv_iter *);
static inline void dma_resv_iter_begin(struct dma_resv_iter *c, struct dma_resv *obj, enum dma_resv_usage u) { c->obj = obj; c->usage = u; c->fence = NULL; c->index = 0; c->is_restarted = true; }
static inline void dma_resv_iter_end(struct dma_resv_iter *c) { (void)c; }
static inline enum dma_resv_usage dma_resv_iter_usage(struct dma_resv_iter *c) { return c->fence_usage; }
static inline bool dma_resv_iter_is_restarted(struct dma_resv_iter *c) { return c->is_restarted; }
#define dma_resv_for_each_fence_unlocked(cursor, fence) for (fence = dma_resv_iter_first_unlocked(cursor); fence; fence = dma_resv_iter_next_unlocked(cursor))
#define dma_resv_for_each_fence(cursor, obj, usage, fence) for (dma_resv_iter_begin(cursor, obj, usage), fence = dma_resv_iter_first(cursor); fence; fence = dma_resv_iter_next(cursor))
static inline enum dma_resv_usage dma_resv_usage_rw(bool write) { return write ? DMA_RESV_USAGE_READ : DMA_RESV_USAGE_WRITE; }
#define dma_resv_lock(obj, ctx) ww_mutex_lock(&(obj)->lock, (ctx))
#define dma_resv_lock_interruptible(obj, ctx) ww_mutex_lock_interruptible(&(obj)->lock, (ctx))
#define dma_resv_lock_slow(obj, ctx) ww_mutex_lock_slow(&(obj)->lock, (ctx))
#define dma_resv_lock_slow_interruptible(obj, ctx) ww_mutex_lock_slow_interruptible(&(obj)->lock, (ctx))
#define dma_resv_trylock(obj) ww_mutex_trylock(&(obj)->lock, NULL)
#define dma_resv_unlock(obj) ww_mutex_unlock(&(obj)->lock)
#define dma_resv_is_locked(obj) ww_mutex_is_locked(&(obj)->lock)
#define dma_resv_locking_ctx(obj) ((obj)->lock.ctx)
#define dma_resv_assert_held(obj) ((void)(obj))
#define dma_resv_held(obj) 1
#define dma_resv_describe(obj, m) ((void)(obj))
struct dma_buf { struct dma_resv *resv; void *priv; size_t size; const struct dma_buf_ops *ops; struct file *file; };
struct dma_buf_ops { int unused; };
struct dma_buf_attachment { struct dma_buf *dmabuf; void *priv; };
struct dma_buf_export_info { const char *exp_name; const struct dma_buf_ops *ops; size_t size; int flags; struct dma_resv *resv; void *priv; };

/* ---- interrupts, tracepoints, perf, misc -------------------------------- */
typedef enum irqreturn { IRQ_NONE = 0, IRQ_HANDLED = 1, IRQ_WAKE_THREAD = 2 } irqreturn_t;
typedef irqreturn_t (*irq_handler_t)(int, void *);
#define synchronize_irq(i) ((void)(i))
#define synchronize_hardirq(i) true
#define disable_irq(i) ((void)(i))
#define enable_irq(i) ((void)(i))
/* linux/tracepoint.h without CONFIG_TRACEPOINTS (Linux v6.1.100): every
 * event is an empty static inline function. */
#define PARAMS(args...) args
#define TP_PROTO(args...) args
#define TP_ARGS(args...) args
#define TP_CONDITION(args...) args
#define DECLARE_TRACE(name, proto, args) \
    static inline void trace_##name(proto) { } \
    static inline bool trace_##name##_enabled(void) { return false; }
#define DECLARE_TRACE_CONDITION(name, proto, args, cond) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define TRACE_EVENT(name, proto, args, struct, assign, print) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define TRACE_EVENT_CONDITION(name, proto, args, cond, struct, assign, print) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define DECLARE_EVENT_CLASS(name, proto, args, tstruct, assign, print)
#define DEFINE_EVENT(template, name, proto, args) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define DEFINE_EVENT_CONDITION(template, name, proto, args, cond) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define DEFINE_EVENT_PRINT(template, name, proto, args, print) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define TRACE_DEFINE_ENUM(x)
#define trace_printk(fmt...) ((void)0)
#define tracing_off() ((void)0)
#define POISON_INUSE 0x5a
#define POISON_FREE 0x6b
#define ftrace_dump(m) ((void)0)
#define trace_i915_ciuki(...) ((void)0)
struct pmu { int unused; };
struct perf_event { int unused; };
struct hlist_ciuki_unused { int unused; };
typedef u32 depot_stack_handle_t;
#define stack_depot_save(e, n, g) 0
#define stack_depot_print(h) ((void)(h))
#define stack_depot_snprint(h, b, s, sp) 0
#define stack_trace_save(e, n, s) 0
#define stack_depot_init() ((void)0)
struct fault_attr { int unused; };
#define DECLARE_FAULT_ATTR(name) struct fault_attr name = { 0 }
#define should_fail(a, s) false
struct rchan { int unused; };
#define get_random_u32_below(c) 0U
#define prandom_u32_state(s) 0U
struct rnd_state { u32 s1, s2, s3, s4; };
#define prandom_seed_state(s, seed) ((void)(s))
#define xen_domain() 0
#define xen_pv_domain() 0
#define hypervisor_is_type(t) 0
#define X86_HYPER_NATIVE 0
#define kgdb_breakpoint() ((void)0)
#define in_dbg_master() 0
#define _U 0x01
static inline int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static inline int isdigit(int c) { return c >= '0' && c <= '9'; }
static inline int isprint(int c) { return c >= 32 && c < 127; }
static inline int isalnum(int c) { return isdigit(c) || ((c | 32) >= 'a' && (c | 32) <= 'z'); }
static inline int tolower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static inline int toupper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
#define string_get_size(s, b, u, buf, len) ((void)(buf))
#define STRING_UNITS_2 1
#define poll_wait(f, q, p) ((void)(q))
typedef struct poll_table_struct { int unused; } poll_table;
#define EPOLLIN 0x1
#define EPOLLRDNORM 0x40
struct srcu_struct { int unused; };
#define cleanup_srcu_struct(s) ((void)(s))
#define init_srcu_struct(s) 0
#define srcu_read_lock(s) 0
#define srcu_read_unlock(s, i) ((void)(i))
#define synchronize_srcu(s) ((void)(s))
/* linux/hdmi.h: drm_connector.h embeds these by value; the port has no
 * HDMI output (gen2/gen3 have none), so only their storage is declared. */
enum hdmi_infoframe_type { HDMI_INFOFRAME_TYPE_VENDOR = 0x81, HDMI_INFOFRAME_TYPE_AVI = 0x82, HDMI_INFOFRAME_TYPE_SPD = 0x83, HDMI_INFOFRAME_TYPE_AUDIO = 0x84, HDMI_INFOFRAME_TYPE_DRM = 0x87 };
enum hdmi_picture_aspect { HDMI_PICTURE_ASPECT_NONE, HDMI_PICTURE_ASPECT_4_3, HDMI_PICTURE_ASPECT_16_9, HDMI_PICTURE_ASPECT_64_27, HDMI_PICTURE_ASPECT_256_135, HDMI_PICTURE_ASPECT_RESERVED };
enum hdmi_colorspace { HDMI_COLORSPACE_RGB };
enum hdmi_quantization_range { HDMI_QUANTIZATION_RANGE_DEFAULT };
enum hdmi_content_type { HDMI_CONTENT_TYPE_GRAPHICS };
enum hdmi_eotf { HDMI_EOTF_TRADITIONAL_GAMMA_SDR };
enum hdmi_metadata_type { HDMI_STATIC_METADATA_TYPE1 = 0 };
struct hdmi_any_infoframe { enum hdmi_infoframe_type type; unsigned char version, length; };
struct hdmi_avi_infoframe { enum hdmi_infoframe_type type; unsigned char version, length; u8 raw[32]; };
struct hdmi_spd_infoframe { enum hdmi_infoframe_type type; unsigned char version, length; char vendor[8], product[16]; };
struct hdmi_audio_infoframe { enum hdmi_infoframe_type type; unsigned char version, length; u8 raw[16]; };
struct hdmi_vendor_infoframe { enum hdmi_infoframe_type type; unsigned char version, length; u8 raw[16]; };
struct hdmi_drm_infoframe { enum hdmi_infoframe_type type; unsigned char version, length; u8 raw[32]; };
union hdmi_vendor_any_infoframe { struct { enum hdmi_infoframe_type type; unsigned char version, length; unsigned int oui; } any; struct hdmi_vendor_infoframe hdmi; };
union hdmi_infoframe { struct hdmi_any_infoframe any; struct hdmi_avi_infoframe avi; struct hdmi_spd_infoframe spd; union hdmi_vendor_any_infoframe vendor; struct hdmi_audio_infoframe audio; struct hdmi_drm_infoframe drm; };
struct hdr_static_metadata { u8 eotf, metadata_type; u16 max_cll, max_fall; };
struct hdr_sink_metadata { u32 metadata_type; union { struct hdr_static_metadata hdmi_type1; }; };
#endif
