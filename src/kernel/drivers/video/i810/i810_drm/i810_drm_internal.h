/* SPDX-License-Identifier: MIT
 * fx-intelops round 3 item 3: state shared by module.c (the upstream
 * module and the registration replacement) and services.c (the Linux
 * services). Not a seam: only ci810_drm.h is. */
#ifndef CIUKI_I810_DRM_INTERNAL_H
#define CIUKI_I810_DRM_INTERNAL_H
#include "ciuki_i810_linux.h"
#include "ci810_drm.h"

#define CI810_MAPS 16
#define CI810_AGP_ZONES 16
#define CI810_VIEWS 32         /* staging views per device (one per buffer a file holds mapped) */
#define CI810_LOG_LINES 64     /* DRM_ERROR/DRM_INFO lines per device before dropping */

/* One vm_mmap view: kernel staging pages standing for a device range. */
struct ci810_view {
    void *pages;
    unsigned long bytes;
    uint32_t bus;               /* the device range io_remap_pfn_range named */
    struct file *owner;         /* the mapping process's file (unmapped when it closes) */
    bool used, remapped;
};

struct ci810_file {
    struct ci810_device *d;
    struct drm_file f;
    struct file filp;
    unsigned context;
};

struct ci810_device {
    struct ci810_platform p;
    struct drm_device dev;
    struct pci_dev pdev;
    struct drm_minor minor;
    struct drm_master master;
    uint16_t pci_device;
    bool loaded, lost, busy;
    int open_count;
    unsigned next_context;
    struct ci810_file *master_file;
    struct drm_local_map map[CI810_MAPS];
    struct drm_map_list maps[CI810_MAPS];
    int nmaps;
    struct drm_agp_mem zone[CI810_AGP_ZONES];
    int nzones;
    void *sarea;
    uint32_t sarea_bytes;
    struct ci810_view view[CI810_VIEWS];
    unsigned log_lines;
    bool lockup;                /* i810_wait_ring reported a lockup in this entry */
    struct ci810_stats stats;
};

/* The device the running entry works on (non-preemptible UP kernel: one
 * entry runs at a time; services reach the platform through it). */
extern struct ci810_device *ciuki_i810_current;
void ciuki_i810_enter(struct ci810_device *);
void ciuki_i810_leave(struct ci810_device *);
/* drm_lock.c (Linux v6.1.100) restated in services.c. */
int ciuki_i810_lock_take(struct drm_lock_data *, unsigned int context);
int ciuki_i810_lock_free(struct drm_lock_data *, unsigned int context);
int ciuki_i810_i_have_hw_lock(struct drm_file *);
/* drm_bufs.c / drm_dma.c / drm_legacy_misc.c / drm_agpsupport.c. */
int ciuki_i810_addmap(struct ci810_device *, struct drm_master *, enum drm_map_type, uint32_t offset,
                      uint32_t bytes, enum drm_map_flags, void *handle, uint32_t *token);
int ciuki_i810_addbufs_agp(struct drm_device *, struct drm_buf_desc *);
int ciuki_i810_dma_setup(struct drm_device *);
void ciuki_i810_dma_takedown(struct drm_device *);
void ciuki_i810_reclaim_buffers(struct drm_device *, struct drm_file *);
void ciuki_i810_agp_clear(struct drm_device *);
void ciuki_i810_rmmaps(struct ci810_device *);
/* The staging view of a buffer mapping (NULL when not a live view). */
struct ci810_view *ciuki_i810_view_of(struct ci810_device *, const void *pages);
/* Unmap every view a closing file still holds (its process's mappings). */
void ciuki_i810_drop_views(struct ci810_device *, const struct file *);
/* The drm_legacy_pci_init registration (NULL before module init). */
const struct drm_driver *ciuki_i810_registered(const struct pci_driver **);
#endif
