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
#define CI810_CONTEXTS 64      /* drm_ctx_list entries (DRM_IOCTL_ADD_CTX) per device */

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
    unsigned waiters;          /* native equivalent of the ioctl's retained file reference */
    struct ci810_file *next;    /* the device's open files */
    uint32_t magic;             /* drm_file.magic (drm_getmagic) */
    bool magic_used;            /* drm_authmagic consumed the magic (idr_replace NULL) */
    bool dropped;               /* the master file after DROP_MASTER (not the current master) */
};
/* drm_ctx_list (drm_legacy.h): a context DRM_IOCTL_ADD_CTX created, tagged
 * with its file; sarea is the drm_legacy_setsareactx map. */
struct ci810_ctx { unsigned handle; struct ci810_file *tag; struct drm_local_map *sarea; bool used; };

struct ci810_device {
    struct ci810_platform p;
    struct drm_device dev;
    struct pci_dev pdev;
    struct drm_minor minor;
    struct drm_master master;
    uint16_t pci_device;
    bool loaded, lost, busy, retired;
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
    /* fx-intelops round 4 item 3: the legacy core's device state. */
    struct ci810_ctx ctx[CI810_CONTEXTS];
    char unique[32];            /* drm_master.unique, "pci:%04x:%02x:%02x.%d" */
    uint32_t unique_len;
    int if_version;             /* drm_device.if_version */
    int last_context;           /* drm_device.last_context */
    bool context_flag;          /* drm_device.context_flag bit 0 */
    uint32_t next_magic;
    bool idle_locked;           /* ci810_idle_lock holds the kernel context */
    struct ci810_file *files;
};

/* Services use the current entry's device. Delays may yield on this UP
 * kernel: each entry saves/restores its caller's pointer on its own stack.
 * Same-device DMA work is excluded with busy, including quiescent locks. */
extern struct ci810_device *ciuki_i810_current;
static inline bool ciuki_i810_busy(const struct ci810_device *d)
{
    return d->busy || (ciuki_i810_current && ciuki_i810_current != d && ciuki_i810_current->busy);
}
struct ci810_device *ciuki_i810_enter(struct ci810_device *);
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
/* drm_legacy_rmmap_locked (drm_bufs.c 506-580) of one map. */
int ciuki_i810_rmmap(struct ci810_device *, struct drm_local_map *);
struct drm_map_list *ciuki_i810_maplist_of(struct ci810_device *, const struct drm_local_map *);
void ciuki_i810_free_buffer(struct drm_buf *);
/* The staging view of a buffer mapping (NULL when not a live view). */
struct ci810_view *ciuki_i810_view_of(struct ci810_device *, const void *pages);
/* Unmap every view a closing file still holds (its process's mappings). */
void ciuki_i810_drop_views(struct ci810_device *, const struct file *);
/* The drm_legacy_pci_init registration (NULL before module init). */
const struct drm_driver *ciuki_i810_registered(const struct pci_driver **);
#endif
