/* SPDX-License-Identifier: MIT
 * fx-legacydrm: the Linux DRM core's legacy (DRI1/UMS) interrupt and vblank
 * services, which the complete DRI1 modules (radeon_irq.c, r128_irq.c,
 * mga_irq.c, mach64_irq.c, via_dri1.c) call: drm_legacy_irq_install/
 * uninstall (Linux v6.1.100 drivers/gpu/drm/drm_irq.c 69-160), drm_vblank_
 * get/put/count, drm_handle_vblank and drm_wait_vblank_ioctl (drm_vblank.c
 * 169-1990, byte-identical in v6.1 and v6.1.100), DRM_WAIT_ON (Linux v4.4
 * include/drm/drm_os_linux.h) and the module's wait queues.
 *
 * The DRM core is platform, not module code: CiukiOS keeps the Linux
 * function semantics (named next to each entry point) and replaces Linux's
 * spinlocks, wait queues, request_irq and timers with the platform seam
 * below (src/kernel/drivers/video/drm/dri1_irq_kernel.c: the shared PCI IRQ
 * chain, kwait queues, interrupt masking). The design and the per-family
 * obligations are in docs/design/mesa-drm-port.md, section "fx-legacydrm".
 *
 * One device per display owner. Every entry point but dri1_irq_dispatch and
 * dri1_handle_vblank runs in thread context; those two run in the IRQ
 * chain's callback (IF=0, bounded, never sleep). Freestanding. */
#ifndef CIUKI_DRM_DRI1_IRQ_H
#define CIUKI_DRM_DRI1_IRQ_H
#include <stdint.h>
#include "../../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <stdbool.h>

#define DRI1_CRTCS 2u        /* every DRI1 family drives at most two CRTCs */
#define DRI1_QUEUES 4u       /* module wait queues (radeon swi_queue, mga fence_queue, ...) */
#define DRI1_SLOTS 2u        /* static platform slots: one display owner, one spare */
#define DRI1_WAIT_VBLANK_MS 3000u   /* drm_wait_vblank_ioctl: msecs_to_jiffies(3000) */
#define DRI1_WAIT_SLICE_MS 10u      /* DRM_WAIT_ON: schedule_timeout(HZ/100) */
#define DRI1_VBLANK_OFFDELAY_MS 5000 /* drm_vblank.c drm_vblank_offdelay */

/* include/uapi/drm/drm.h enum drm_vblank_seq_type (libdrm drm.h 486-500). */
#define DRI1_VBLANK_ABSOLUTE 0x0u
#define DRI1_VBLANK_RELATIVE 0x1u
#define DRI1_VBLANK_HIGH_CRTC_MASK 0x0000003eu
#define DRI1_VBLANK_HIGH_CRTC_SHIFT 1u
#define DRI1_VBLANK_EVENT 0x4000000u
#define DRI1_VBLANK_FLIP 0x8000000u
#define DRI1_VBLANK_NEXTONMISS 0x10000000u
#define DRI1_VBLANK_SECONDARY 0x20000000u
#define DRI1_VBLANK_SIGNAL 0x40000000u
#define DRI1_VBLANK_TYPES_MASK (DRI1_VBLANK_ABSOLUTE | DRI1_VBLANK_RELATIVE)
#define DRI1_VBLANK_FLAGS_MASK (DRI1_VBLANK_EVENT | DRI1_VBLANK_SIGNAL | DRI1_VBLANK_SECONDARY | \
                                DRI1_VBLANK_NEXTONMISS)

/* The legacy hooks of Linux struct drm_driver (include/drm/drm_drv.h) a
 * DRI1 module registers; ctx is the module's own struct drm_device. The
 * handler returns true for IRQ_HANDLED (the source was the device's).
 * irq_enabled (optional) mirrors dev->irq_enabled into the module's own
 * struct drm_device whenever the core changes it: Linux keeps one field,
 * which the module reads (radeon_irq_set_state writes GEN_INT_CNTL only
 * while it is set). */
struct dri1_driver {
    void *ctx;
    const char *name;
    void (*irq_enabled)(void *ctx, bool enabled);
    void (*irq_preinstall)(void *ctx);
    int (*irq_postinstall)(void *ctx);
    void (*irq_uninstall)(void *ctx);
    bool (*irq_handler)(void *ctx);
    int (*enable_vblank)(void *ctx, unsigned pipe);
    void (*disable_vblank)(void *ctx, unsigned pipe);
    uint32_t (*get_vblank_counter)(void *ctx, unsigned pipe); /* optional: no hardware counter */
};

/* What replaces Linux's request_irq/free_irq, spin_lock_irqsave, wait
 * queues and ktime. attach/detach (thread context) bind the slot's chain
 * member on the PCI line; the platform's chain callback calls
 * dri1_irq_dispatch for the slot. wait sleeps until the queue's wake count
 * (*word, read under lock) differs from `seen` or timeout_ms elapsed (0),
 * or the task is interrupted (-EINTR); wake is IRQ-safe (wake_up). Queue
 * numbers: [0, DRI1_CRTCS) vblank, then DRI1_QUEUES module queues.
 * lock/unlock exclude the IRQ callback (UP kernel: interrupt masking). */
struct dri1_platform {
    void *ctx;
    int (*attach)(void *ctx, unsigned slot, unsigned irq);
    int (*detach)(void *ctx, unsigned slot, unsigned irq);
    uint64_t (*now_us)(void *ctx);
    uint32_t (*lock)(void *ctx);
    void (*unlock)(void *ctx, uint32_t flags);
    int (*wait)(void *ctx, unsigned slot, unsigned queue, const volatile uint32_t *word, uint32_t seen,
                uint32_t timeout_ms);
    void (*wake)(void *ctx, unsigned slot, unsigned queue);
};

/* struct drm_vblank_crtc's legacy fields (include/drm/drm_vblank.h). */
struct dri1_vblank {
    uint64_t count;          /* atomic64 count: the cooked counter */
    uint64_t time_us;        /* the last vblank's timestamp (0: invalid) */
    uint64_t off_at_us;      /* drm_vblank_put's disable timer: deadline, 0 none */
    uint32_t last;           /* hardware counter at the last update */
    uint32_t refcount;
    bool enabled;
};

struct dri1_stats {
    uint64_t interrupts, handled, unclaimed;
    uint64_t vblanks[DRI1_CRTCS];
    uint64_t waits, wait_timeouts, wait_interrupted, offs;
};

struct dri1_device {
    struct dri1_driver driver;
    const struct dri1_platform *platform;
    unsigned slot;
    unsigned num_crtcs;
    uint32_t max_vblank_count;   /* dev->max_vblank_count (0: no hardware counter) */
    int offdelay_ms;             /* drm_vblank_offdelay: 0 never, <0 at once */
    bool irq_enabled;            /* dev->irq_enabled */
    bool vblank_initialized;     /* drm_vblank_init ran */
    /* The module's irq_uninstall ran (its sources are masked): from here
     * until a new install the chain callback no longer enters the module,
     * whose state the module's own cleanup may free right after (Linux
     * r128_do_cleanup_cce kfree(dev_private) after drm_legacy_irq_uninstall
     * whatever it returned; Linux's free_irq cannot fail). */
    bool sources_masked;
    unsigned irq;                /* dev->irq once installed; kept while a refused detach holds the line */
    unsigned queues;             /* module queues handed out (init_waitqueue_head) */
    volatile uint32_t wakes[DRI1_CRTCS + DRI1_QUEUES]; /* wake counts, read by sleepers */
    struct dri1_vblank vblank[DRI1_CRTCS];
    struct dri1_stats stats;
};

/* A wait request/reply (union drm_wait_vblank without the signal word:
 * _DRM_VBLANK_SIGNAL is refused as Linux refuses it). */
struct dri1_wait_vblank {
    uint32_t type;
    uint32_t sequence;
    uint32_t tval_sec, tval_usec;
};

/* drm_vblank_init: num_crtcs counters, every hook from `driver`. */
CKM_EXPORT int dri1_init(struct dri1_device *, const struct dri1_driver *, const struct dri1_platform *, unsigned slot,
              unsigned num_crtcs);
/* drm_legacy_irq_install: -EINVAL for line 0, -EBUSY when installed; the
 * module's preinstall, the shared line, its postinstall (a failing
 * postinstall detaches again). */
CKM_EXPORT_RETAINS(irq_chain, dri1_irq_uninstall) int dri1_irq_install(struct dri1_device *, unsigned irq);
/* drm_legacy_irq_uninstall: every enabled vblank disabled and saved and its
 * waiters woken, the module's uninstall, the line detached. -EINVAL when
 * nothing was installed (waiters are still woken). A refused detach keeps
 * the slot bound (-EBUSY) with the module no longer dispatched (its sources
 * are masked): the module may free its state; the dri1_device and the
 * platform slot stay until dri1_irq_detach succeeds. */
CKM_EXPORT int dri1_irq_uninstall(struct dri1_device *);
/* The retry of a free_irq refused during dri1_irq_uninstall (thread
 * context): 0 once nothing is attached, -EBUSY while the platform still
 * refuses or the module was never uninstalled. fx-recland: exported, as the
 * UniChrome module (UNICHROM.CKM, via_platform.c irq_detached, fx-chromerec
 * Part 1) retries its own refused release before lending the device to
 * firmware; it completes dri1_irq_install's paired release and stores no
 * caller pointer. */
CKM_EXPORT int dri1_irq_detach(struct dri1_device *);
/* The chain callback (IRQ context): the module's irq_handler, until the
 * module's irq_uninstall ran. */
bool dri1_irq_dispatch(struct dri1_device *);
/* drm_handle_vblank (IRQ context, from the module's handler). */
CKM_EXPORT bool dri1_handle_vblank(struct dri1_device *, unsigned pipe);
int dri1_vblank_get(struct dri1_device *, unsigned pipe);
void dri1_vblank_put(struct dri1_device *, unsigned pipe);
CKM_EXPORT uint64_t dri1_vblank_count(struct dri1_device *, unsigned pipe);
/* drm_wait_vblank_ioctl for a DRIVER_LEGACY device. 0, -EOPNOTSUPP (no IRQ
 * installed), -EINVAL, -EBUSY (3 s without the vblank), -EINTR. On every
 * result but -EINTR the reply (sequence, time) is filled. */
CKM_EXPORT int dri1_wait_vblank(struct dri1_device *, struct dri1_wait_vblank *);
/* The module's dev->max_vblank_count (set by its irq_postinstall). */
CKM_EXPORT void dri1_set_max_vblank_count(struct dri1_device *, uint32_t);
/* init_waitqueue_head for a module queue: its index, or -ENOSPC. */
CKM_EXPORT int dri1_queue_init(struct dri1_device *);
/* wake_up on a module queue (IRQ-safe). */
CKM_EXPORT void dri1_wake_up(struct dri1_device *, unsigned queue);
/* One slice of DRM_WAIT_ON: the wake count to pass to dri1_queue_sleep. */
CKM_EXPORT uint32_t dri1_queue_seen(struct dri1_device *, unsigned queue);
/* schedule_timeout of DRM_WAIT_ON: sleep until woken after `seen` or
 * timeout_ms; 0 or -EINTR. */
CKM_EXPORT int dri1_queue_sleep(struct dri1_device *, unsigned queue, uint32_t seen, uint32_t timeout_ms);
CKM_EXPORT uint64_t dri1_now_us(struct dri1_device *);

/* DRM_WAIT_ON(ret, queue, timeout_ms, condition), Linux v4.4
 * include/drm/drm_os_linux.h: the condition is tested, then the task sleeps
 * a HZ/100 slice or until a wake_up of the queue, until the condition holds
 * (ret unchanged), the timeout passes (-EBUSY) or the task is interrupted
 * (-EINTR). DEV is the dri1_device, QUEUE a dri1_queue_init index. The
 * parameters end in '_' so that no member name of a caller's expression is
 * taken for one. */
#define DRI1_WAIT_ON(ret_, dev_, queue_, timeout_ms_, condition_)                              \
    do {                                                                                     \
        uint64_t dri1_end_ = dri1_now_us(dev_) + (uint64_t)(timeout_ms_) * 1000u;            \
        for (;;) {                                                                           \
            uint32_t dri1_seen_ = dri1_queue_seen((dev_), (queue_));                        \
            if (condition_) break;                                                           \
            if (dri1_now_us(dev_) >= dri1_end_) { (ret_) = -16; break; }  /* -EBUSY */      \
            if (dri1_queue_sleep((dev_), (queue_), dri1_seen_, DRI1_WAIT_SLICE_MS)) {       \
                (ret_) = -4; break;                                       /* -EINTR */      \
            }                                                                                \
        }                                                                                    \
    } while (0)

/* include/drm/drm_vblank.h drm_vblank_passed (v6.1 drm_internal.h 89-92). */
static inline bool dri1_vblank_passed(uint64_t seq, uint64_t ref) { return (seq - ref) <= (1u << 23); }
#endif
