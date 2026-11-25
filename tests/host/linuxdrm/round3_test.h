/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 3, host tests only: the records shared by the Linux-side
 * test modules (round3_driver.c) and the host harness
 * (tests/host/linuxdrm_round3_test.c), and the uapi of "ciukiirq".
 * Only plain C types: both sides include it. Needs <drm/drm.h>. */
#ifndef CIUKI_ROUND3_TEST_H
#define CIUKI_ROUND3_TEST_H

struct r3_ttm_report {
    unsigned int sys_vmapped, vram_offset, evicted, pooled, delayed_pending, vmap_runs, fault_pages;
    int pinned_refusal, budget_refusal;
    unsigned int coherent_bus;
};
struct r3_agp_report {
    unsigned int bound_start, bound_pages, bus[8], unbinds, direct_ok;
    unsigned int (*gatt_after_unbind)(void *ctx, unsigned int page);   /* the GATT entry at page */
    void *ctx;
    unsigned int rebind_gatt, rebind_bound;
};
struct r3_irq_report {
    unsigned int enables, disables, vblank_count, vblank_enabled;
    unsigned long long vblank_work_count;
};
struct linuxdrm_file;
struct r3_events {
    struct linuxdrm_file *file;
    unsigned int count;
    unsigned long long user_data[4];
    unsigned int sequence[4];
};
struct r3_fw_report { unsigned int size, ok; };
struct r3_mask_report {
    void (*raise)(void *ctx);
    void *ctx;
    unsigned int handled_inside, handled_after;
};

/* The Linux-side tests (run with linuxdrm_call) and modules. */
int ciuki_r3_ttm_basic(void *);
int ciuki_r3_ttm_evict(void *);
int ciuki_r3_ttm_wc(void *);
int ciuki_r3_ttm_execbuf(void *);
int ciuki_r3_ttm_vmap(void *);
int ciuki_r3_ttm_fault(void *);
int ciuki_r3_ttm_limits(void *);
int ciuki_r3_ttm_dma_alloc(void *);
int ciuki_r3_agp(void *);
int ciuki_r3_vblank_work(void *);
int ciuki_r3_vblank_state(void *);
int ciuki_r3_events(void *);
int ciuki_r3_firmware(void *);
int ciuki_r3_irq_mask(void *);
int ciuki_r3_irq_disable(void *);
int ciuki_r3_irq_bug_setup(void *);
void ciuki_r3_ttm_gpu_step(void);
const struct linuxdrm_owner *r3_owner_of_irq(void);

/* ciukiirq's register model (round3_driver.c). */
struct r3_hw { unsigned int status, enable, fence_done, vblanks; unsigned int handled, none, threaded; };
extern struct r3_hw ciuki_r3_hw;
#define R3_HW_VBLANK 1u
#define R3_HW_FENCE 2u
#define R3_HW_THREAD 4u

#define DRM_CIUKIR3_FENCE 0x00
#define DRM_CIUKIR3_WAIT  0x01
#define DRM_CIUKIR3_WAITQ 0x02
struct drm_ciukir3_fence { __u32 seq; __u32 pad; };
struct drm_ciukir3_wait { __u32 seq; __u32 timeout_ms; __s64 result; };
#define DRM_IOCTL_CIUKIR3_FENCE DRM_IOWR(DRM_COMMAND_BASE + DRM_CIUKIR3_FENCE, struct drm_ciukir3_fence)
#define DRM_IOCTL_CIUKIR3_WAIT DRM_IOWR(DRM_COMMAND_BASE + DRM_CIUKIR3_WAIT, struct drm_ciukir3_wait)
#define DRM_IOCTL_CIUKIR3_WAITQ DRM_IOWR(DRM_COMMAND_BASE + DRM_CIUKIR3_WAITQ, struct drm_ciukir3_wait)
#endif
