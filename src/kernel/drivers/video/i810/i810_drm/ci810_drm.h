/* SPDX-License-Identifier: MIT
 * fx-intelops round 3 item 3: the whole Linux v6.1.100 i810 DRM module
 * (drivers/gpu/drm/i810: DMA buffers, LP ring dispatch, SAREA state
 * verification, page flip, overlay, XvMC batch, lifecycle and its ioctl
 * table) on a CiukiOS owner platform. Contract:
 * docs/design/i810-drm-complete.md. No public ABI; includable from kernel
 * code (no Linux types here). */
#ifndef CIUKI_CI810_DRM_H
#define CIUKI_CI810_DRM_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

struct ci810_device;
struct ci810_file;

/* fx-intelops round 4 item 3: the owner's AGP bridge (agpgart through
 * <ciuki/agp.h>) behind the legacy core's AGP ioctls (drm_agpsupport.c
 * agp_backend_acquire/release, agp_enable, agp_copy_info,
 * agp_allocate_memory, agp_bind_memory, agp_unbind_memory,
 * agp_free_memory). Keys are the bridge's; pages are 4 KiB. */
struct ci810_agp_ops {
    int (*acquire)(void *);
    int (*release)(void *);
    int (*enable)(void *, uint32_t mode);
    /* agp_kern_info: version, mode, max_memory/current_memory (pages) */
    int (*info)(void *, int *major, int *minor, uint32_t *mode, uint32_t *max_pages, uint32_t *used_pages);
    int (*alloc)(void *, uint32_t pages, uint32_t type, uint32_t *key, uint32_t *physical);
    int (*bind)(void *, uint32_t key, uint32_t page);
    int (*unbind)(void *, uint32_t key);
    int (*free)(void *, uint32_t key);
};

/* The owner's services. All callbacks are called with ctx. */
struct ci810_platform {
    void *ctx;
    /* MMIO (BAR1, 512 KiB) mapped for the device's lifetime; the module's
     * I810_READ/I810_WRITE dereference it as upstream does. */
    volatile uint8_t *mmio;
    uint32_t mmio_bus, mmio_bytes;
    /* The graphics aperture (dev->agp->base, agp_info.aper_base/aper_size):
     * the i810 GTT the owner manages (intel-gtt in Linux). */
    uint32_t aperture_bus, aperture_bytes;
    /* Zeroed memory of any size; free accepts NULL. */
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    /* dma_alloc_coherent of one 4 KiB page (the hardware status page):
     * page-aligned kernel virtual, bus address in *bus; NULL when none. */
    void *(*page_alloc)(void *, uint32_t *bus);
    void (*page_free)(void *, void *, uint32_t bus);
    /* drm_legacy_ioremap of an aperture range (ring, DMA buffers): a CPU
     * mapping of the bus range, NULL on failure. */
    void *(*ioremap)(void *, uint32_t bus, uint32_t bytes);
    void (*iounmap)(void *, void *, uint32_t bytes);
    /* drm_legacy_agp_clear of one zone the owner bound for the master
     * (ci810_agp_bind); NULL when the owner keeps its GTT pages itself. */
    void (*agp_free)(void *, uint32_t offset, uint32_t bytes);
    uint64_t (*now_us)(void *);
    /* udelay: wait about us microseconds; the native delay may yield. */
    void (*delay_us)(void *, uint32_t us);
    /* Sleep about us microseconds, yielding (contended DRM lock waits). */
    void (*sleep_us)(void *, uint32_t us);
    int (*set_master)(void *);          /* pci_set_master of the device */
    int (*vformat)(char *, size_t, const char *, va_list);
    void (*log)(void *, const char *line);
    /* fx-intelops round 4 item 3, last members: the AGP bridge of the
     * core's AGP ioctls (NULL: only zones the owner bound, ci810_agp_bind)
     * and the device's PCI address (drm_pci_set_busid, domain 0). */
    const struct ci810_agp_ops *agp;
    uint8_t pci_bus, pci_slot, pci_function;
    /* Optional authority gate, required by the production owner. No DMA
     * entry or cleanup may touch the ring after its lease was revoked. */
    int (*access)(void *);
    /* Successful master/DMA lifecycle changes invalidate published screen metadata. */
    void (*screen_changed)(void *);
};

struct ci810_stats {
    uint64_t ioctls, refused, vertex_bytes, batches, lockups, log_dropped;
    uint32_t open_files, buffers, mapped_buffers;
    bool lost, dma_ready, flipping;
};

/* module_init (i810_init: drm_legacy_pci_init registration) once, then
 * driver.load (i810_driver_load: AGP head, pci_set_master) for pci_device
 * when it is in the module's i810_PCI_IDS table. NULL otherwise. */
struct ci810_device *ci810_create(const struct ci810_platform *, uint16_t pci_device);
/* -EBUSY while files are open; otherwise frees the device. */
int ci810_destroy(struct ci810_device *);

/* The DRM master file (the owner or in-kernel DDX: authenticated, master,
 * CAP_SYS_ADMIN) and authenticated client files. The first open runs
 * drm_legacy_setup (dma setup); close runs drm_file_free's order (preclose,
 * lock release, buffer reclaim, postclose) and lastclose after the last. */
struct ci810_file *ci810_open_master(struct ci810_device *);
struct ci810_file *ci810_open(struct ci810_device *);
int ci810_close(struct ci810_file *);
/* The file's DRM context handle (drm_legacy_addctx; never 0). */
unsigned ci810_context(const struct ci810_file *);
bool ci810_file_master(const struct ci810_file *);
bool ci810_has_master(const struct ci810_device *);
/* Stop preflight, before entering the X server or emitting work. */
int ci810_stop_ready(const struct ci810_device *);
/* Independent INSTDONE/ring/error proof; a lost device stays submission-disabled. */
int ci810_retire_ready(struct ci810_device *);
bool ci810_sarea_valid(const struct ci810_device *, uint64_t token, uint32_t offset);

/* Master services of the legacy core (drm_bufs.c, drm_agpsupport.c), the
 * kernel half of I810DRIScreenInit. Maps return the user token (drm_map's
 * handle) the master passes in drm_i810_init_t. */
enum ci810_map { CI810_MAP_REGISTERS = 1, CI810_MAP_AGP = 3 };
int ci810_add_map(struct ci810_file *master, enum ci810_map, uint32_t offset, uint32_t bytes, uint32_t *token);
/* The SAREA (_DRM_SHM | _DRM_CONTAINS_LOCK, kernel memory). */
int ci810_add_sarea(struct ci810_file *master, uint32_t bytes, uint32_t *token);
void *ci810_sarea(struct ci810_device *);
/* drmAgpAlloc + drmAgpBind of the master: an aperture zone [offset,
 * offset + bytes) the owner has bound in the GTT (struct drm_agp_mem). */
int ci810_agp_bind(struct ci810_file *master, uint32_t offset, uint32_t bytes);
/* DRM_IOCTL_ADD_BUFS with _DRM_AGP_BUFFER (drm_legacy_addbufs_agp):
 * *count in, granted count out; *size in, buffer size out. */
int ci810_add_bufs(struct ci810_file *master, int *count, int *size, uint32_t agp_start);

/* DRM_IOCTL_LOCK / DRM_IOCTL_UNLOCK (drm_lock.c) for the file's context.
 * flags: _DRM_LOCK_* of uapi drm.h (QUIESCENT 0x02 runs dma_quiescent).
 * A contended lock is waited for within budget_us (-EBUSY after it). */
int ci810_lock(struct ci810_file *, unsigned flags, uint32_t budget_us);
int ci810_unlock(struct ci810_file *);

/* One upstream ioctl: nr is DRM_I810_* (0x00..0x0e), data the native
 * drm_i810_* record in kernel memory. drm_ioctl_permit rules apply. A
 * GETBUF grant's virtual is the caller's kernel staging view of the buffer
 * (vm_mmap, docs/design/i810-drm-complete.md section 4); VERTEX/MC copy it
 * into the DMA buffer after the D5 admission. RSTATUS and FSTATUS return
 * their value as Linux returns it to ioctl(2). */
int ci810_ioctl(struct ci810_file *, unsigned nr, void *data);
/* Linux drm_ioctl out_size of nr (bytes of the record written back). */
uint32_t ci810_reply_bytes(unsigned nr);
/* _IOC_SIZE of nr's DRM_IOCTL_I810_* (0: no record or no such ioctl). */
uint32_t ci810_record_bytes(unsigned nr);

/* fx-intelops round 4 item 3: the DRM core ioctls below DRM_COMMAND_BASE
 * (Linux v6.1.100 drm_ioctl.c drm_ioctls[] 570-640 for a DRIVER_LEGACY,
 * DRIVER_USE_AGP, DRIVER_HAVE_DMA device: version/unique/magic/auth,
 * interface version, maps, buffers, contexts, drawables, the DRM lock,
 * AGP through the owner's bridge, IRQ control without DRIVER_HAVE_IRQ),
 * with drm_ioctl_permit. data is the uapi record (include/uapi/drm/drm.h
 * layout; pointers in it are kernel addresses), bytes its size, which
 * must be the table's. -EINVAL for a number outside the table, as Linux;
 * -EOPNOTSUPP for the GEM/KMS/PRIME entries a legacy device refuses. */
int ci810_core_ioctl(struct ci810_file *, unsigned nr, void *data, uint32_t bytes);
/* drm_mmap of a map token (drm_vm.c drm_mmap_locked): the kernel address
 * of a _DRM_SHM map (the SAREA) when bytes fit it; NULL for any other map
 * type (D5: register, frame-buffer and AGP ranges are never handed out
 * through the DRM file; the owner maps its own). */
void *ci810_map_address(struct ci810_file *, uint64_t token, uint32_t bytes);
/* drm_legacy_agp_unbind of a zone the owner bound with ci810_agp_bind. */
int ci810_agp_unbind(struct ci810_file *master, uint32_t offset);

/* The i8103d low-ring borrow (docs/design/i810-drm-complete.md section 8):
 * the hardware lock for DRM_KERNEL_CONTEXT (drm_lock.c
 * drm_legacy_idlelock_take/release 290-326) within budget_us, then
 * dma_quiescent. 0 with the lock held (or no SAREA: no lock to take);
 * -EBUSY when a client kept the lock past the budget; -EIO when the ring
 * did not drain (device lost; the lock is released). Until the unlock,
 * ci810_ioctl and ci810_close return -EBUSY (they touch the ring). */
int ci810_idle_lock(struct ci810_device *, uint32_t budget_us);
void ci810_idle_unlock(struct ci810_device *);

/* Engine handover: dma_quiescent (bounded i810_wait_ring); -EIO when the
 * ring did not drain (device lost). */
int ci810_quiescent(struct ci810_device *);
bool ci810_dma_ready(const struct ci810_device *);
/* The display owner's stop proof (intelddx/owner.c stopped_engine): -EBUSY
 * while a client context holds the DRM lock or a dispatched DMA buffer is
 * not retired; -EIO when the device is lost; 0 otherwise. */
int ci810_engine_idle(const struct ci810_device *);
void ci810_stats_get(const struct ci810_device *, struct ci810_stats *);
/* Private offscreen storage of the bound X master's allocator. Calls require
 * this file's hardware lock. Tokens survive failed unbind/free for retry. */
int ci810_storage_alloc(struct ci810_file *, uint32_t bytes, uint32_t *token, uint32_t *offset);
int ci810_storage_free(struct ci810_file *, uint32_t token);
struct ci810_target {
    uint32_t front, back, depth, width, height, pitch, pitch_bits, page;
};
/* Exchange only the native drawable addresses; the unchanged upstream DMA
 * dispatch/verification emits the actual commands. Requires the DRM lock. */
int ci810_target_exchange(struct ci810_file *, struct ci810_target *);
/* Kernel rollback of a successful exchange: cannot fail after a yield. */
void ci810_target_restore(struct ci810_file *, const struct ci810_target *);
#endif
