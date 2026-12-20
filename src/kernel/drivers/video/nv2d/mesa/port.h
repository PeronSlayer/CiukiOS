/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: private state behind the Linux services of
 * include/ciuki_nouveau_linux.h, shared by port.c and device.c. Never
 * exported from the combined object. */
#ifndef CIUKI_NV_PORT_H
#define CIUKI_NV_PORT_H
#include "drmP.h"
#include "nv_mesa.h"

#define CIUKI_NV_WINDOWS 8u
#define CIUKI_NV_BAR0_BYTES 0x01000000u
struct ciuki_nv_window { const void *base; uint32_t bytes; int writable; };
struct nouveau_bo;
struct ciuki_nv_scanout;
struct ciuki_nv_pm;

struct ciuki_nv_port {
    const struct nv_mesa_io *io;
    struct nv_mesa_config cfg;
    struct pci_dev pdev;
    /* Cached immutable identities of enumerated peers. Original nForce
     * callers do not put every reference; cache dies with the port. */
    struct pci_dev pci_peers[32];
    unsigned pci_peer_count;
    struct ciuki_nv_pm *pm;
    bool pm_sleep, pm_transition;
    bool pci_d3; /* config accessible; no MMIO, work or IRQ dispatch */
    u64 cancellation_time; /* terminates raw PTIMER waits after I/O revocation */
    struct drm_driver *driver;          /* registered by drm_pci_init (nouveau_drv.c) */
    struct pci_driver *pci_driver;
    struct drm_device *dev;             /* drm_get_pci_dev */
    struct drm_minor primary;
    struct list_head i2c_adapters, i2c_drivers;
    int i2c_error; /* per callback transaction; failed sensors publish no cached/default reading */
    struct list_head attributes, hwmon_devices;
    uint32_t attribute_serial;
    struct notifier_block *power_notifier;
    struct nv_mesa_environment environment;
    bool environment_valid;
    struct list_head works;             /* queued work items */
    struct ciuki_nv_window windows[CIUKI_NV_WINDOWS];
    unsigned nwindows;
    int fault;
    int irq_installed, irq_routed, in_irq, in_step, in_work;
    /* fx-gpunv A9: a WGL client's DRM_IOCTL_WAIT_VBLANK (nv_mesa_wait_vblank)
     * sleeps outside the presenter section: drm_wait_vblank's DRM_WAIT_ON
     * checks once per call (1: answer -EAGAIN until reached; 2: the 3 s bound
     * expired, answer -EBUSY with the reply as upstream). 0: DRM_WAIT_ON. */
    int vblank_poll;
    int lost;
    int in_bios, bios_error;
    void *rom_snapshot;
    uint32_t rom_bytes;
    struct agp_bridge_data agp_bridge;
    struct list_head agp_memory, agp_maps;
    struct ciuki_nv_agp_head agp_head;
    union ciuki_nv_allocation *allocations; /* root backing even during a failed-load unwind */
    uint64_t start_ns;
    /* Owner VRAM outside the heap, pinned when TTM's VRAM manager starts. */
    struct nouveau_bo *reserve_low, *reserve_high;
    int reserve_error;
    struct ciuki_nv_scanout *scanout; /* native mode transaction, owns both BOs until restored */
    struct apertures_struct *apertures; /* fbcon is excluded: freed here on failed load */
    struct nv_mesa_stats stats;
    /* fx-q3cpu round 5: inside nv_mesa_control_ref, the caller's memory
     * ranges an original handler may copy (checked before the kernel
     * windows) and the transport's copies; reloc_* is the CiukiOS index
     * check of GEM_PUSHBUF relocations (device.c pushbuf), made on the
     * single copy u_memcpya takes. */
    const struct nv_mesa_user *user;
    struct ciuki_nv_window user_windows[3];
    unsigned nuser;
    uintptr_t reloc_user;
    uint32_t reloc_bytes, reloc_buffers;
    int reloc_refused;
    /* Only the trusted kernel display transport may copy native nested
     * pointers. Process CONTROL/CONTROL_REF never enable this scope. */
    bool display_copy;
    bool display_paused; /* pinned display leases, no CPU views or DDX entry */
    bool drawable_borrowed;
    bool display_used; /* saved pre-load graph needs checked restore after DDX closes */
    unsigned display_files, display_maps;
    struct list_head display_file_list;
    struct ciuki_nv_vmap *vmaps;
};
struct ciuki_nv_port *ciuki_nv_display_port(struct nv_mesa *);
struct drm_file *ciuki_nv_file_open(struct drm_device *, int);
void ciuki_nv_file_close(struct drm_device *, struct drm_file *);
int ciuki_nv_display_ioctl(struct nv_mesa *, struct drm_file *, uint32_t, void *, uint32_t);
int ciuki_nv_scanout_check(struct ciuki_nv_port *, struct drm_crtc *, uint32_t);
int ciuki_nv_display_target(struct ciuki_nv_port *, struct drm_file *, uint32_t *, struct nv_mesa_scanout *);
void ciuki_nv_display_refresh(struct ciuki_nv_port *);

void ciuki_nv_agp_init(struct ciuki_nv_port *, struct drm_device *);
void ciuki_nv_agp_fini(struct drm_device *);
void *ciuki_nv_agp_map(resource_size_t, unsigned long);
void ciuki_nv_agp_unmap(void *);

/* The single port instance (one display owner, one operation at a time). */
extern struct ciuki_nv_port *ciuki_nv_current;
void ciuki_nv_fail(struct ciuki_nv_port *, const char *reason);
void ciuki_nv_enter(struct ciuki_nv_port *);
void ciuki_nv_leave(void);
int ciuki_nv_irq_detach(struct ciuki_nv_port *);
int ciuki_nv_irq_reattach(struct ciuki_nv_port *);
int ciuki_nv_pm_stage(struct ciuki_nv_port *);
int ciuki_nv_pm_quiet(struct drm_device *);
int ciuki_nv_pm_snapshot(struct drm_device *);
int ciuki_nv_pm_release(struct drm_device *);
int ciuki_nv_pm_resume_begin(struct drm_device *);
int ciuki_nv_pm_restore_backing(struct drm_device *);
int ciuki_nv_pm_finish(struct ciuki_nv_port *);
void ciuki_nv_pm_discard(struct ciuki_nv_port *);
int ciuki_nv_pm_run_vbios_init(struct drm_device *);
int ciuki_nv_pm_irq_postinstall(struct drm_device *);
int ciuki_nv_scanout_pm_detach(struct ciuki_nv_port *);
int ciuki_nv_scanout_pm_finish(struct ciuki_nv_port *, struct nv_mesa_scanout *);
/* Copy windows: the copied wire payload and the glue's result records are
 * the only "user" memory an original handler may read or write. */
void ciuki_nv_window(const void *, uint32_t, int);
void ciuki_nv_windows_clear(void);
/* fx-q3cpu round 5: a range of the calling process's memory (by its user
 * address) for the current CONTROL_REF; cleared with the windows. */
void ciuki_nv_user_window(uint64_t, uint32_t, int);
/* Runs every due work item once (ttm delayed destroy and friends). */
void ciuki_nv_run_work(int force);
int ciuki_nv_i2c_init(struct ciuki_nv_port *);
void ciuki_nv_i2c_fini(struct ciuki_nv_port *);
void ciuki_nv_monitor_init(struct ciuki_nv_port *);
void ciuki_nv_monitor_fini(struct ciuki_nv_port *);
void ciuki_nv_environment_init(struct ciuki_nv_port *);
void ciuki_nv_environment_poll(struct ciuki_nv_port *);
/* Original publication helpers retain private visibility after combine;
 * exposed here for their focused whole-production allocation fixtures. */
int nouveau_sysfs_init(struct drm_device *);
int nouveau_hwmon_init(struct drm_device *);
void ciuki_nv_device_attributes_remove(struct device *);
size_t ciuki_nv_allocation_bytes(const void *);
int ciuki_nv_attribute_next(struct ciuki_nv_port *, uint32_t, struct nv_mesa_attribute *);
int ciuki_nv_attribute_read(struct ciuki_nv_port *, uint32_t, char *, uint32_t);
void ciuki_nv_events_release(struct drm_file *);
void ciuki_nv_event_destroy(struct drm_pending_event *);
int ciuki_nv_kms_output(struct drm_device *, uint32_t, struct linuxdrm_kms_output *,
                       struct linuxdrm_kms_mode *, uint32_t);
int ciuki_nv_scanout_set(struct ciuki_nv_port *, uint32_t, uint32_t, uint32_t, uint32_t,
                         struct nv_mesa_scanout *);
int ciuki_nv_scanout_flip(struct ciuki_nv_port *, unsigned, struct nv_mesa_scanout *);
int ciuki_nv_scanout_restore(struct ciuki_nv_port *);
int ciuki_nv_scanout_cpu(struct ciuki_nv_port *, bool acquire, struct nv_mesa_scanout *);
int ciuki_nv_scanout_drain(struct ciuki_nv_port *);
int ciuki_nv_scanout_target(struct ciuki_nv_port *, struct drm_file *, uint32_t *,
                            struct nv_mesa_scanout *);
#endif
