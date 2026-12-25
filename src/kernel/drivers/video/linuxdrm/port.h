/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: private state of the shared Linux DRM layer, shared
 * by port.c (services) and device.c (seam, registration, refusals). Never
 * exported from the combined object (scripts/linuxdrm_combine.py keeps only
 * linuxdrm_* global and namespaces the rest). */
#ifndef CIUKI_LINUXDRM_PORT_H
#define CIUKI_LINUXDRM_PORT_H
#include <ciuki_linuxdrm.h>
#include "linuxdrm.h"

#define LDRM_LOCK_DEPTH 64u
#define LDRM_RECORDS 512u

/* Firmware snapshot established before probe and retained through remove
 * and every quarantined callback. A failed allocation refuses binding. */
int ldrm_dmi_setup(void);
void ldrm_dmi_release(void);
/* fx-intelops final round (acpi.c): one queued ACPI event through the
 * modules' notifier chain (false: none queued); what a module left at its
 * unbind (firmware mappings, notifiers); the queue's counters. */
bool ldrm_acpi_deliver(void);
void ldrm_acpi_release(void);
void ldrm_acpi_stats(unsigned *queued, unsigned *delivered, unsigned *dropped, unsigned *vetoed);
/* fx-intelops round 2, addendum 2 (backlight.c): the queued brightness
 * request on the published class device (false: none applied; run_deferred,
 * no lock held); a binding quarantined or lost (its published device takes
 * no more requests); what a module left registered at its unbind; the
 * counters. */
bool ldrm_backlight_apply(void);
void ldrm_backlight_lost(const struct linuxdrm_device *);
void ldrm_backlight_release(const struct linuxdrm_device *);
void ldrm_backlight_stats(unsigned *applied, unsigned *replaced);

/* An entry frame (linuxdrm.h header comment). The seam function keeps it
 * on its stack and calls __builtin_setjmp(frame.jmp) right after
 * ldrm_enter; BUG() and a hung untimed wait unwind to the innermost frame,
 * which then returns ldrm_unwound(). */
struct ldrm_callback { struct ldrm_callback *outer; const void *object; uintptr_t function; };
struct ldrm_frame {
    struct ldrm_callback *callbacks;
    struct work_struct *running_work;
    void *jmp[5];
    struct ldrm_frame *outer;
    struct linuxdrm_device *device;
    unsigned locks, rcu_nesting;
    int reason;                         /* -EIO (BUG) or -ETIMEDOUT (hang) after an unwind */
    const struct linuxdrm_user *user;   /* saved call window */
    uintptr_t arg_user;
    void *arg_kernel;
    uint32_t arg_bytes;
    struct linuxdrm_file *implicit_file;
    const struct linuxdrm_file_mapper *file_mapper;
    /* Round 3: an interrupt frame (linuxdrm_irq, a polled handler run):
     * its leave runs only the irq work it queued, never timers, work
     * items or RCU callbacks, and its unwind keeps the thread's state. */
    int irq;
    int saved_running_deferred, saved_running_irq_work;
    void (*operation_end)(void *, int);
    void *operation_ctx;
    /* fx-gpunv A9 (linuxdrm_wait_vblank): 1 or 2 while this frame runs a
     * WGL client's DRM_IOCTL_WAIT_VBLANK whose caller sleeps outside the
     * service reservation (ldrm_wait_restart). 0 for every other frame. */
    int restart;
};

struct linuxdrm_device {
    struct list_head retained_ciuki;    /* includes unpublished, quarantined probes */
    const struct linuxdrm_module *module;
    struct linuxdrm_owner owner;
    struct device parent;               /* the owner's function as Linux's device */
    struct drm_device *drm;             /* registered by the probe (drm_dev_register) */
    unsigned files;
    unsigned views;
    int quarantined;
    /* Round 6 (fx-r300 D20, linuxdrm_quarantine_by_owner): taken out of
     * service by its owner (lost hardware): no dispatch of its interrupt
     * action, client requests refused; the owner's own calls still run. */
    int owner_lost;
    int held;                          /* reversible firmware hand-over; retain client resources */
    /* The bytes of the last ioctl's argument written back into the call
     * window (upstream drm_ioctl's copy_to_user of out_size bytes), for
     * linuxdrm_ioctl_out; valid for reply_cmd until consumed. */
    uint32_t reply_cmd, reply_bytes;
    int reply_valid;
    uint64_t ioctls, opens, closes, polls;
    /* round 4 (kms.c): the OBJECTS policy's wrapped funcs, the owner's client */
    void *kms_guard;
    struct linuxdrm_kms *kms_client;
    uint32_t kms_policy;                /* the effective LINUXDRM_KMS_* (ldrm_kms_policy) */
    uint32_t kms_refused, kms_hotplugs, kms_commits, kms_restores;
    struct linuxdrm_file *display_file; /* trusted DDX master; never a client */
};
/* kms.c (round 4): the D3 policy before the probe (the effective policy or
 * -EINVAL), at bind, ioctl and unbind; hotplug. */
int ldrm_kms_policy(const struct linuxdrm_module *);
int ldrm_kms_bind(struct linuxdrm_device *);
int ldrm_kms_ioctl_refused(const struct linuxdrm_device *, uint32_t cmd, const void *argument);
void ldrm_kms_unbind(struct linuxdrm_device *);
void ldrm_kms_hotplug(struct drm_device *, uint32_t connector_id);
/* fx-gpunv A9 (kms.c): drm_wait_vblank_ioctl on the in-kernel display
 * client's file, in one frame with the given restart mode
 * (linuxdrm_wait_vblank); -ENODEV without that client. */
union drm_wait_vblank;
int ldrm_kms_wait_vblank(struct linuxdrm_device *, union drm_wait_vblank *, int restart);

struct linuxdrm_file {
    struct linuxdrm_device *device;
    uint32_t pid;
    struct file file;
    struct inode inode;
    unsigned mappings;                  /* round 4: live linuxdrm_map mappings (each holds the file) */
    /* fx-drmrender: opened with LINUXDRM_OPEN_RENDER_ONLY (linuxdrm.h): a
     * CiukiOS render client, answered by the upstream permission alone. */
    int render_only;
};

struct ldrm_state {
    const struct linuxdrm_platform *platform;
    struct linuxdrm_platform platform_copy;
    struct ldrm_frame *frame;
    struct linuxdrm_device *bound;
    struct task_struct task;
    /* The current ioctl's argument window (doc 4.2) and the caller. */
    const struct linuxdrm_user *user;
    uintptr_t arg_user;
    void *arg_kernel;
    uint32_t arg_bytes;
    struct linuxdrm_file *implicit_file;
    const struct linuxdrm_file_mapper *file_mapper;
    /* Held locks, innermost last (the unwind releases the frame's). */
    struct spinlock *locks[LDRM_LOCK_DEPTH];
    unsigned nlocks;
    /* fx-nv30 round 4 (amendment 13 of gpu-platform-complete.md): which held
     * locks are sleeping locks (mutex, ww_mutex); a wait step under only
     * those runs deferred work, as Linux's workqueue threads would. */
    unsigned char lock_sleeping[LDRM_LOCK_DEPTH];
    uint32_t reply_bytes;               /* extent written into the window */
    struct linuxdrm_device *binding;    /* the bind in progress (drm_dev_register) */
    unsigned rcu_nesting, srcu_nesting;
    struct rcu_head *rcu_first, **rcu_last;
    struct list_head timers, works, irq_works;
    int running_deferred;
    int running_irq_work;               /* inside an irq work (no nesting) */
    struct ldrm_callback *callbacks;
    int initialised;
    int owner_operation;
    struct linuxdrm_stats stats;
    /* Round 3 (irq.c): interrupt context and masking. */
    int in_irq;                         /* inside linuxdrm_irq or a polled handler run */
    unsigned int irq_saved;             /* ldrm_irq_save depth (irqs_disabled) */
    unsigned int irq_disable_depth;     /* spin_lock_irq nesting */
    unsigned long irq_disable_flags;
    struct list_head devices;           /* initialized devices until final put */
    struct list_head native_devices;    /* full owner/module records until release */
    struct list_head kworkers;          /* kthread workers with queued work */
};
extern struct ldrm_state ldrm;

/* Entry/leave of a seam operation (port.c). ldrm_enter fails with -EIO for
 * a quarantined device and -ENODEV before linuxdrm_init. */
int ldrm_enter(struct ldrm_frame *, struct linuxdrm_device *);
void ldrm_leave(struct ldrm_frame *);
void ldrm_leave_quiet(struct ldrm_frame *);
bool ldrm_callbacks_pending(void);
bool ldrm_memory_callbacks_pending(void);
unsigned ldrm_i2c_references(uint32_t lo, uint32_t hi);
bool ldrm_i2c_callbacks_pending(void);
int ldrm_unwound(struct ldrm_frame *);
void ldrm_set_window(const struct linuxdrm_user *, uintptr_t arg_user, void *arg_kernel, uint32_t arg_bytes);
int ldrm_set_pid(uint32_t pid);
/* fx-i915 round 8 (mem.c): the process record of `pid` (current->mm), or
 * NULL: a record exists only while the process has interval notifiers. */
struct mm_struct *ldrm_mm_of(uint32_t pid);
/* Deferred work outside any lock: due timers, irq work, work items. */
void ldrm_run_deferred(void);
void ldrm_record(const char *fmt, ...) __printf(1, 2);
/* Round 3: an interrupt frame around fn (irq.c): masks interrupts, sets
 * interrupt context, unwinds a BUG to here (the device is quarantined).
 * Returns fn's result, or -EIO after an unwind. */
int ldrm_irq_frame(struct linuxdrm_device *, int (*fn)(void *), void *arg);
/* Run the irq work queued so far (the end of an interrupt frame, as
 * kernel/irq_work.c's self-interrupt after the handler). */
void ldrm_run_irq_work_now(void);
/* irq.c: polled handlers at a wait step; retried detaches; unbind. */
void ldrm_irq_poll(void);
int ldrm_irq_unbind(struct linuxdrm_device *);
int ldrm_irq_busy(void);
/* mem.c: statistics, the unbind check, the client-mapping collector. A
 * mapping request installs a sink; vmf_insert_pfn_prot reports each page
 * (pfn, LINUXDRM_CACHING_*) to it; 0 or -errno. */
struct ldrm_fault_sink { int (*insert)(struct ldrm_fault_sink *, unsigned long addr, unsigned long pfn, int caching); };
void ldrm_set_fault_sink(struct ldrm_fault_sink *);
void ldrm_mem_stats(struct linuxdrm_stats *);
/* Round 4 (map.c): 1 when pfn is a page of the layer's page service, with
 * the caching applied to it (LINUXDRM_CACHING_*: what set_pages_array_*
 * achieved, not what a mapping's pgprot asked); 0 for any other frame (an
 * owner BAR frame: VRAM). */
int ldrm_pfn_caching(unsigned long pfn, int *caching);
/* fx-i915 round 9: as ldrm_pfn_caching, after a WC/UC request changed a
 * write-back run (PAT only; mem.c). */
int ldrm_pfn_request_caching(unsigned long pfn, int caching, int *applied);
uint32_t ldrm_mem_converted(void);
void ldrm_mem_unbind_check(void);
int ldrm_revoke_mappings(struct linuxdrm_device *);
void ldrm_revoke_file_mappings(struct address_space *, u64 offset, u64 bytes);
bool ldrm_file_range_mapped(const struct address_space *, u64 offset, u64 bytes);
int ldrm_agp_aperture(u64 address, size_t bytes);
/* irq.c, firmware.c: statistics. */
void ldrm_irq_stats(const struct linuxdrm_device *, struct linuxdrm_stats *);
void ldrm_firmware_stats(struct linuxdrm_stats *);
/* agp.c: the bridge is released at unbind if the module kept it. */
void ldrm_agp_unbind(void);
/* Round 6 (N7): mem.c, agp.c. Whether a write-combining request was left
 * write-back (no PAT); the cache write-back before a client's request while
 * such pages are AGP-bound, and its count. */
int ldrm_mem_kept_wb(void);
void ldrm_agp_coherence(void);
uint32_t ldrm_agp_coherence_flushes(void);

/* Module lifetime: every queued and executing callback remains visible to
 * the shared layer's unload scan, including nested callbacks. */
void ldrm_callback_begin(struct ldrm_callback *, const void *, uintptr_t);
void ldrm_callback_end(struct ldrm_callback *);
void ldrm_callback_wait(const void *);
unsigned linuxdrm_deferred_references(uint32_t, uint32_t);
unsigned linuxdrm_memory_references(uint32_t, uint32_t);
unsigned linuxdrm_device_references(uint32_t, uint32_t);
unsigned linuxdrm_irq_references(uint32_t, uint32_t);
static inline unsigned ldrm_reference(const void *p, uint32_t lo, uint32_t hi)
{ uint32_t v=(uint32_t)(uintptr_t)p; return p && v>=lo && v<hi; }

#endif
