/* SPDX-License-Identifier: MIT
 * fx-viadrm: glue records shared by module.c (upstream via_dri1.c and its
 * registration replacement) and services.c (Linux services). Private. */
#ifndef CIUKI_VIA_DRM_INTERNAL_H
#define CIUKI_VIA_DRM_INTERNAL_H
#include "include/ciuki_via_linux.h"
#include "uc_via_drm.h"

#define UC_VIA_MAPS 8u
#define UC_VIA_RING_BUDGET_US 500000u     /* shared engine budget (xddx, gpuplat) */
#define UC_VIA_WAIT_BUDGET_US 3500000u    /* covers upstream's 3 * HZ waits */
#define UC_VIA_LOG_LINES 64u
#define UC_VIA_PAYLOAD_BYTES 60000u       /* VIA_PCI_BUF_SIZE */

/* The running entry's wait context (docs/design/via-drm-complete.md 5). */
struct uc_via_request {
    uint64_t start_us, budget_us, slept_us;
    uint32_t steps, max_steps, reads;
    struct uc_via_file *file;
    bool active, expired;
};
/* A kernel staging buffer of client DMA blits: freed when the glue and the
 * last pinned page let go (never while the engine may still use it). */
struct uc_via_staging {
    struct uc_via_staging *next;
    uint8_t *base;          /* page aligned */
    uint32_t pages;
    int refs;
    void *raw;              /* the owner allocation holding the pages */
};
struct uc_via_ctx { struct list_head head; int handle; struct uc_via_file *file; };
struct uc_via_device {
    struct uc_via_platform p;
    struct drm_device dev;
    struct pci_dev pdev;
    struct drm_agp_head agp;
    struct drm_master master;
    struct drm_hw_lock kernel_lock;      /* until the SAREA lock exists */
    struct drm_map_list maps[UC_VIA_MAPS];
    struct drm_local_map map[UC_VIA_MAPS];
    unsigned nmaps;
    void *sarea;
    uint32_t sarea_bytes;
    struct uc_via_file *master_file;
    unsigned open_files;
    unsigned client_entries;
    int next_context;
    struct uc_via_request req;
    int lock_depth;
    uint32_t saved_hw_lock;
    bool lost, irq_line, loaded;
    bool clients_paused, parked, session_irq, session_line, session_returning, session_captured;
    bool recovering, recovery_pending, recovery_ring, ring_configured;
    unsigned recovery_stage;
    uint32_t recovery_offset, recovery_bytes, recovery_pause;
    int session_irq_number;
    struct timer_list *timers;
    struct work_struct *works;
    struct uc_via_staging *staging;
    unsigned log_lines;
    struct uc_via_stats stats;
    uint32_t *payload;                   /* prologue + client words */
    uint16_t pci_device;
    int chipset;
    struct uc_via_device *prev_current;
};
struct uc_via_file {
    struct uc_via_device *d;
    struct drm_file f;
    struct uc_mesa_drm *pio;
    struct uc_via_ctx ctx;
    bool closed;
    unsigned waiters;
};

/* services.c */
extern struct uc_via_device *ciuki_via_current;
void ciuki_via_enter(struct uc_via_device *);
void ciuki_via_leave(struct uc_via_device *);
void ciuki_via_request_begin(struct uc_via_device *, struct uc_via_file *, uint64_t budget_us);
void ciuki_via_request_end(struct uc_via_device *);
void ciuki_via_run_deferred(struct uc_via_device *, bool timers_and_work);
struct uc_via_staging *ciuki_via_staging_alloc(struct uc_via_device *, uint32_t bytes);
void ciuki_via_staging_put(struct uc_via_device *, struct uc_via_staging *);
/* drm_vblank.c / drm_irq.c legacy subset (Linux v6.1.100 line numbers in services.c). */
int ciuki_via_vblank_get(struct drm_device *, unsigned int);
void ciuki_via_vblank_put(struct drm_device *, unsigned int);
u64 ciuki_via_vblank_count(struct drm_device *, unsigned int);
int ciuki_via_wait_vblank_ioctl(struct drm_device *, union drm_wait_vblank *);
int ciuki_via_irq_install(struct drm_device *, int);
void ciuki_via_vblank_cleanup(struct drm_device *);
/* module.c: the polled/real interrupt entry. */
irqreturn_t ciuki_via_irq_entry(struct uc_via_device *);
#endif
