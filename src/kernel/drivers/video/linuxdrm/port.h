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

/* An entry frame (linuxdrm.h header comment). The seam function keeps it
 * on its stack and calls __builtin_setjmp(frame.jmp) right after
 * ldrm_enter; BUG() and a hung untimed wait unwind to the innermost frame,
 * which then returns ldrm_unwound(). */
struct ldrm_frame {
    void *jmp[5];
    struct ldrm_frame *outer;
    struct linuxdrm_device *device;
    unsigned locks, rcu_nesting;
    int reason;                         /* -EIO (BUG) or -ETIMEDOUT (hang) after an unwind */
    const struct linuxdrm_user *user;   /* saved call window */
    uintptr_t arg_user;
    void *arg_kernel;
    uint32_t arg_bytes;
};

struct linuxdrm_device {
    const struct linuxdrm_module *module;
    struct linuxdrm_owner owner;
    struct device parent;               /* the owner's function as Linux's device */
    struct drm_device *drm;             /* registered by the probe (drm_dev_register) */
    unsigned files;
    int quarantined;
    /* The bytes of the last ioctl's argument written back into the call
     * window (upstream drm_ioctl's copy_to_user of out_size bytes), for
     * linuxdrm_ioctl_out; valid for reply_cmd until consumed. */
    uint32_t reply_cmd, reply_bytes;
    int reply_valid;
    uint64_t ioctls, opens, closes, polls;
};

struct linuxdrm_file {
    struct linuxdrm_device *device;
    uint32_t pid;
    struct file file;
    struct inode inode;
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
    /* Held locks, innermost last (the unwind releases the frame's). */
    struct spinlock *locks[LDRM_LOCK_DEPTH];
    unsigned nlocks;
    uint32_t reply_bytes;               /* extent written into the window */
    struct linuxdrm_device *binding;    /* the bind in progress (drm_dev_register) */
    unsigned rcu_nesting, srcu_nesting;
    struct rcu_head *rcu_first, **rcu_last;
    struct list_head timers, works, irq_works;
    int running_deferred;
    int running_irq_work;               /* inside an irq work (no nesting) */
    int initialised;
    struct linuxdrm_stats stats;
};
extern struct ldrm_state ldrm;

/* Entry/leave of a seam operation (port.c). ldrm_enter fails with -EIO for
 * a quarantined device and -ENODEV before linuxdrm_init. */
int ldrm_enter(struct ldrm_frame *, struct linuxdrm_device *);
void ldrm_leave(struct ldrm_frame *);
int ldrm_unwound(struct ldrm_frame *);
void ldrm_set_window(const struct linuxdrm_user *, uintptr_t arg_user, void *arg_kernel, uint32_t arg_bytes);
void ldrm_set_pid(uint32_t pid);
/* Deferred work outside any lock: due timers, irq work, work items. */
void ldrm_run_deferred(void);
void ldrm_record(const char *fmt, ...) __printf(1, 2);
#endif
