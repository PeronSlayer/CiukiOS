/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 2-4: the radeon KMS device on CiukiOS (glue only).
 *
 * radeon_drv.c (Linux v6.1.100) is included unchanged: its module
 * parameters, its ioctl table radeon_ioctls_kms, its file operations and
 * its struct drm_driver kms_driver are static, and they are the module's
 * identity and dispatch table here exactly as on Linux. Its pci_driver
 * registration is never emitted (module_init does not reference it).
 *
 * Round 3: the module runs on the shared Linux DRM layer
 * (src/kernel/drivers/video/linuxdrm, gpu-platform-complete.md 4.1-4.5).
 * radeon_kms_load binds it (linuxdrm_bind) with the probe below, which does
 * what radeon_pci_probe does (radeon_drv.c 286-345): the upstream
 * drm_dev_alloc and drm_dev_register of the layer's compiled drm_drv.c,
 * which calls the driver's .load. Clients are the layer's files
 * (linuxdrm_open: drm_open, drm_file_alloc, the driver's .open), every
 * ioctl is the layer's linuxdrm_ioctl (the driver's unlocked_ioctl,
 * radeon_drm_ioctl -> upstream drm_ioctl with the core table of
 * drm_ioctl.c -> radeon_ioctls_kms), GEM handles and fake offsets are the
 * layer's drm_gem.c and drm_vma_manager.c, fences dma-fence.c/dma-resv.c.
 * Round 4 (design section 12): TTM, pages/DMA, AGP, request_irq and
 * request_firmware are the layer's too; this file adds the VRAM heap rule
 * (the range manager covers only the owner's 3D heap), the D3 mappings
 * through the layer's fault collector and the PRESENT request.
 *
 * The CiukiOS differences, all here and listed in design sections 11.2 and
 * 12.2:
 *  - the driver record is a copy of kms_driver with .load/.unload replaced
 *    by platform load/unload (Round 13: real modeset for a display provider,
 *    transitional empty objects otherwise; no Linux ACPI/runtime-PM),
 *    .open wrapped to learn the client's
 *    drm_file, .lastclose dropped (fbdev is not built), and .fops a copy of
 *    radeon_driver_kms_fops whose unlocked_ioctl wraps radeon_drm_ioctl
 *    with the decision D7 reset policy, the D3
 *    revoke at GEM_CLOSE (round 7: no private request: the adapter answers
 *    type 'C'; Round 11 pipelines scanout CS and gates CPU borrowing
 *    on all of the scanout object's reservation fences);
 *  - clients open the render minor (DRIVER_RENDER): every ioctl the Mesa
 *    winsys uses is DRM_RENDER_ALLOW, and a second primary client would
 *    not be authenticated (no X server issues drmAuthMagic);
 *  - the VRAM outside the owner's heap is held by pinned kernel objects
 *    created when radeon_ttm_init creates the VRAM range manager
 *    (ciuki_radeon_kms_range_man_init, build.py UNIT_DEFINES);
 *  - the CPU mapping of decision D3 (radeon_kms_map/_fault/_unmap);
 *  - round 7 (design section 15): BAR0 mapped on demand (the owner's io_map),
 *    the owner's scanout as a pinned GEM object with a name only a granted
 *    file may open (name_open), the CPU PRESENT fallback radeon_kms_present. */
#include "radeon_drv.c"
#include "radeon_kms.h"
#include "radeon_asic.h"   /* round 5: r100_cp_disable, r100_cp_init (the CP between sessions) */
#include <drm/ttm/ttm_range_manager.h>
#include "linuxdrm.h"
#include "ciuki_radeon_kms.h"
#include "front.h"
#include "include/ciuki_radeon_kms_pm.h"   /* final round: the device-file registry */

struct radeon_kms_file {
    struct linuxdrm_file *lf;
    struct drm_file *drm;
    void *client;
    struct list_head link;
};

static struct {
    struct linuxdrm_device *ld;
    struct drm_device *ddev;
    struct radeon_device *rdev;
    struct pci_dev pdev;
    struct pci_bus bus;
    struct radeon_kms_identity id;
    struct radeon_kms_params params;
    unsigned long flags;              /* family | table flags for drm_dev_register */
    struct list_head files;
    struct drm_file *opened;          /* set by the .open wrapper */
    unsigned int resets;
    const char *quarantined;
    bool fault_reported;
    u32 bios_scratch[8];
    bool bios_scratch_saved;
    struct radeon_bo *reserved[2];    /* VRAM below / above the owner's heap */
    /* Round 7 (design 15.5): the owner's scanout at VRAM offset 0 as one
     * pinned GEM object (device type: it can carry a handle and a name),
     * the rest of the VRAM below the heap in reserved[0]. */
    struct radeon_bo *scanout;
    u32 scanout_pitch;
    bool grant_next;                  /* the next opened file may open the scanout's name */
    struct drm_file *granted[8];      /* files whose whole-mode layout named the scanout */
    u64 presents, presents_gpu, scanout_waits, frame_preps;
    bool scanout_pending;             /* an observed batch, counted only after completion */
    bool parked;                      /* round 5: the CP stopped between 3D sessions (r100_cp_disable) */
    bool lost;                        /* round 5: the owner lost the device (radeon_kms_lost) */
    bool frozen;                      /* c22: with the firmware (radeon_kms_freeze) */
    bool irq_off;                     /* c22: the interrupt action disabled while frozen */
    unsigned int freezes, thaws;
    unsigned int freeze_default_clocks; /* round after the final round: freezes at the default state */
    u64 stolen_base, stolen_bytes;      /* RS100/RS200/RS300: the NB_TOM range proved at load */
    struct linuxdrm_module module;
} dev;

void ciuki_radeon_kms_platform_heap(u64 *first, u64 *end);
void *ciuki_radeon_kms_platform_windows(u64 *aperture_base, u64 *aperture_bytes, void **register_window,
                                        u64 *register_base);
int ciuki_radeon_kms_platform_present(void *client, const struct radeon_kms_image *image);
int ciuki_radeon_kms_platform_engine(int begin);
void *ciuki_radeon_kms_platform_io_map(unsigned int offset, unsigned int bytes, int caching);
void ciuki_radeon_kms_platform_io_unmap(void *address, unsigned int bytes);
int ciuki_radeon_kms_platform_io_query(const void *address, unsigned int bytes,
                                      unsigned long long *physical, int *applied);
int ciuki_radeon_kms_platform_has_io(void);
void ciuki_radeon_kms_platform_scanout(unsigned int *width, unsigned int *height, unsigned int *pitch,
                                       unsigned int *cpp);
const struct linuxdrm_platform *ciuki_radeon_kms_services(void);
u32 ciuki_radeon_kms_reg_read(u32 reg);
void ciuki_radeon_kms_reg_write(u32 reg, u32 value);
void ciuki_radeon_kms_fault(const char *what, const char *file, int line_no);
int ciuki_radeon_kms_user_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes);
int ciuki_radeon_kms_user_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes);

void radeon_kms_default_params(struct radeon_kms_params *out)
{
    out->kms_provider = 0;
    out->gartsize_mib = RADEON_KMS_GARTSIZE_DEFAULT;
    out->lockup_timeout_ms = RADEON_KMS_LOCKUP_TIMEOUT_DEFAULT;
    out->reset_limit = RADEON_KMS_RESET_LIMIT_DEFAULT;
    out->tt_pool_bytes = RADEON_KMS_TT_POOL_DEFAULT;
    /* Round 8 (owner decision 2026-11-25 15:32): AGP on by default, the
     * highest mode detected (radeon.agpmode=0), not Linux v6.1.100's -1. */
    out->agpmode = RADEON_KMS_AGPMODE_DEFAULT;
}

static void quarantine(const char *why)
{
    if (dev.quarantined) return;
    dev.quarantined = why;
    pr_err("[3d] radeon-kms quarantined: %s\n", why);
    ciuki_radeon_kms_fault(why, __FILE__, __LINE__);
}

/* A BUG or a hung wait inside the layer quarantined the device: report it
 * to the owner once (it quarantines radeon2d's engine; design section 5). */
static void check_layer(void)
{
    if (dev.ld && linuxdrm_quarantined(dev.ld) && !dev.fault_reported) {
        struct linuxdrm_stats st;
        linuxdrm_get_stats(dev.ld, &st);
        dev.fault_reported = true;
        if (!dev.quarantined) dev.quarantined = "linux layer quarantine";
        ciuki_radeon_kms_fault(st.last_bug[0] ? st.last_bug : "linuxdrm quarantine", __FILE__, __LINE__);
    }
}

/* Decision D7 after an upstream call that may have run radeon_gpu_reset
 * (radeon_cs_handle_lockup, radeon_gem_handle_lockup, the PRESENT wait,
 * radeon_kms_idle): -EAGAIN after a successful reset and ring tests,
 * anything else (or needs_reset still set) a failed one. Every reset counts
 * against the load's limit; a failed reset or one beyond the limit
 * quarantines the family (the owner falls back to VESA). True when the
 * family is quarantined. */
static bool reset_policy(unsigned int before, long r)
{
    struct radeon_device *rdev = dev.rdev;
    unsigned int after;
    if (!rdev) return dev.quarantined != NULL;
    after = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    if (after != before) {
        bool failed = (r != 0 && r != -EAGAIN) || rdev->needs_reset || !rdev->accel_working;
        dev.resets += after - before;
        if (failed) quarantine("gpu reset failed");
        else if (dev.resets > dev.params.reset_limit) quarantine("gpu reset limit reached");
    }
    return dev.quarantined != NULL;
}

/* Round 5 (review finding 3): radeon_gpu_reset of the ioctls' lockup paths
 * (build.py UNIT_DEFINES) and of this file. A device the owner lost is not
 * reset: it reads 0xffffffff, and radeon_ring_backup indexes the ring with
 * the read-back rptr_save_reg before masking it (radeon_ring.c 304-330). */
int ciuki_radeon_kms_gpu_reset(struct radeon_device *rdev);
int ciuki_radeon_kms_gpu_reset(struct radeon_device *rdev)
{
    if (dev.lost) return -ENODEV;
    return radeon_gpu_reset(rdev);
}

/* Suspend retains the DRM graph but relinquishes its scanout/cursor pins.
 * Native final retirement may follow without a thaw. These borrowed BOs
 * identify each CRTC's released pin; a clone's other pin is independent. */
static struct { struct radeon_bo *primary, *cursor, *scanout; } display_pins[RADEON_MAX_CRTCS];
static struct radeon_bo **suspended_pin(struct drm_crtc *crtc, bool cursor)
{
    unsigned int id = (unsigned int)to_radeon_crtc(crtc)->crtc_id;
    if (id >= RADEON_MAX_CRTCS) {
        quarantine("invalid display pin owner");
        return NULL;
    }
    return cursor ? &display_pins[id].cursor : &display_pins[id].primary;
}
int ciuki_radeon_kms_display_pin(struct drm_crtc *crtc, struct radeon_bo *bo, u64 max_offset, u64 *address)
{
    struct radeon_bo **released = suspended_pin(crtc, false);
    if (!released) return -EINVAL;
    unsigned int id = (unsigned int)to_radeon_crtc(crtc)->crtc_id;
    /* Force-mode after reset/EnterVT reprograms the same retained graph.
     * It must reuse this CRTC's existing pin, not acquire a second one. */
    if (display_pins[id].scanout == bo) {
        if (address) *address = radeon_bo_gpu_offset(bo);
        return 0;
    }
    int r = radeon_bo_pin_restricted(bo, RADEON_GEM_DOMAIN_VRAM, max_offset, address);
    if (!r) display_pins[id].scanout = bo;
    return r;
}
void ciuki_radeon_kms_suspend_unpin(struct drm_crtc *crtc, struct radeon_bo *bo, bool cursor)
{
    struct radeon_bo **released = suspended_pin(crtc, cursor);
    if (!released) return;
    if (*released) { quarantine("display pin already suspended"); return; }
    radeon_bo_unpin(bo);
    *released = bo;
    if (!cursor) display_pins[to_radeon_crtc(crtc)->crtc_id].scanout = NULL;
}
void ciuki_radeon_kms_display_unpin(struct drm_crtc *crtc, struct radeon_bo *bo, bool cursor)
{
    struct radeon_bo **released = suspended_pin(crtc, cursor);
    if (!released) return;
    if (*released == bo) *released = NULL; /* suspend already consumed this pin */
    else radeon_bo_unpin(bo);
    if (!cursor && display_pins[to_radeon_crtc(crtc)->crtc_id].scanout == bo)
        display_pins[to_radeon_crtc(crtc)->crtc_id].scanout = NULL;
}
void ciuki_radeon_kms_display_repin(struct drm_crtc *crtc, struct radeon_bo *bo, bool cursor)
{
    struct radeon_bo **released = suspended_pin(crtc, cursor);
    if (released && *released == bo) *released = NULL;
    if (released && !cursor) display_pins[to_radeon_crtc(crtc)->crtc_id].scanout = bo;
}

/* ---- the driver record (copies of radeon_drv.c's, see header) ------------ */
static void write_bios_scratch(void)
{
    for (int i = 0; i < 8; i++) ciuki_radeon_kms_reg_write(0x10 + 4 * (u32)i, dev.bios_scratch[i]);
}
static void restore_bios_scratch(void)
{
    if (!dev.bios_scratch_saved) return;
    write_bios_scratch();
    dev.bios_scratch_saved = false;
}

/* radeon_driver_unload_kms order: display before device/TTM. ACPI/PX
 * registration stays with the platform, not the Radeon Linux port. */
static void ciuki_radeon_driver_unload_kms(struct drm_device *ddev)
{
    struct radeon_device *rdev = ddev->dev_private;
    if (!rdev) return;
    if (dev.params.kms_provider) radeon_modeset_fini(rdev);
    memset(display_pins, 0, sizeof(display_pins));
    if (rdev->rmmio) {
        radeon_device_fini(rdev);
        if (rdev->agp) arch_phys_wc_del(rdev->agp->agp_mtrr);
        kfree(rdev->agp);
        rdev->agp = NULL;
    }
    restore_bios_scratch();
    /* radeon_modeset_fini's last step (radeon_display.c 1656-1663): the mode
     * configuration this glue initialised in load. */
    if (rdev->mode_info.mode_config_initialized) {
        drm_mode_config_cleanup(ddev);
        rdev->mode_info.mode_config_initialized = false;
    }
    /* Upstream keeps the CP microcode for the device's lifetime: r100.c
     * releases rdev->me_fw only for a bogus file (r100.c 1066) and no fini
     * path releases it. The device record is destroyed here, so is it. */
    release_firmware(rdev->me_fw);
    rdev->me_fw = NULL;
    kfree(rdev->agp);   /* the rmmio == NULL path (upstream done_free leaks it) */
    kfree(rdev);
    ddev->dev_private = NULL;
    dev.rdev = NULL;
}

/* radeon_driver_load_kms (radeon_kms.c 105-190): device then modeset for
 * a provider; the transitional render-only owner retains empty objects. */
static int ciuki_radeon_driver_load_kms(struct drm_device *ddev, unsigned long flags)
{
    struct pci_dev *pdev = to_pci_dev(ddev->dev);
    struct radeon_device *rdev;
    int r;
    rdev = kzalloc(sizeof(struct radeon_device), GFP_KERNEL);
    if (rdev == NULL) return -ENOMEM;
    ddev->dev_private = (void *)rdev;
    dev.rdev = rdev;
    /* The transitional UMS owner still needs empty mode lists. A KMS
     * provider follows upstream: radeon_modeset_init after device_init. */
    if (!dev.params.kms_provider) {
        r = drm_mode_config_init(ddev);
        if (r) {
            kfree(rdev);
            ddev->dev_private = NULL;
            dev.rdev = NULL;
            return r;
        }
        rdev->mode_info.mode_config_initialized = true;
    }
    /* The AGP head (upstream lines; round 4: CONFIG_AGP is the layer's, the
     * bridge is the platform's agpgart seam; radeon.agpmode=-1 still moves
     * the board to the PCI GART in radeon_device_init). Round 8: without a
     * seam or a bridge the head is NULL, radeon_agp_init answers -ENODEV
     * and r300_init/r420_init take the PCI GART (radeon_agp_disable). */
    if (pci_find_capability(pdev, PCI_CAP_ID_AGP)) rdev->agp = radeon_agp_head_init(ddev);
    if (rdev->agp)
        rdev->agp->agp_mtrr = arch_phys_wc_add(rdev->agp->agp_info.aper_base,
                                               rdev->agp->agp_info.aper_size * 1024 * 1024);
    /* update BUS flag (upstream lines) */
    if (pci_find_capability(pdev, PCI_CAP_ID_AGP)) flags |= RADEON_IS_AGP;
    else if (pci_is_pcie(pdev)) flags |= RADEON_IS_PCIE;
    else flags |= RADEON_IS_PCI;
    /* The BIOS scratch registers RADEON_BIOS_0..7_SCRATCH (0x10-0x2c) as the
     * VGA BIOS left them (design section 10.5, decision D9). */
    for (int i = 0; i < 8; i++) dev.bios_scratch[i] = ciuki_radeon_kms_reg_read(0x10 + 4 * (u32)i);
    dev.bios_scratch_saved = true;
    r = radeon_device_init(rdev, ddev, pdev, (u32)flags);
    if (!r && dev.params.kms_provider) {
        r = radeon_modeset_init(rdev);
        /* Also verify the complete hardware CRTC set before publication,
         * independently of the allocator's error propagation. */
        if (!r && ddev->mode_config.num_crtc != rdev->num_crtc) r = -ENOMEM;
    }
    if (r) {
        dev_err(ddev->dev, "Fatal error during GPU init\n");
        ciuki_radeon_driver_unload_kms(ddev);
    }
    return r;
}

static int ciuki_radeon_driver_open_kms(struct drm_device *ddev, struct drm_file *file_priv)
{
    int r = radeon_driver_open_kms(ddev, file_priv);
    if (!r) dev.opened = file_priv;
    /* Round 7 (design 15.5): the file of the OPEN whose whole-mode layout
     * named the scanout object may open that name (radeon_kms_name_open). */
    if (!r && dev.grant_next) {
        for (unsigned int i = 0; i < ARRAY_SIZE(dev.granted); i++)
            if (!dev.granted[i]) { dev.granted[i] = file_priv; break; }
    }
    dev.grant_next = false;
    return r;
}

static void ciuki_radeon_driver_postclose_kms(struct drm_device *ddev, struct drm_file *file_priv)
{
    for (unsigned int i = 0; i < ARRAY_SIZE(dev.granted); i++)
        if (dev.granted[i] == file_priv) dev.granted[i] = NULL;
    radeon_driver_postclose_kms(ddev, file_priv);
}

/* Round 7 (linuxdrm_module.name_open, the rule proposed for gpuplat N5):
 * a client opens a global name only for the scanout object, and only from
 * the file its whole-mode layout named it for. */
static int radeon_kms_name_open(struct linuxdrm_file *lf, uint32_t name)
{
    struct drm_file *file_priv = linuxdrm_drm_file(lf);
    if (!dev.scanout || !name || name != (uint32_t)dev.scanout->tbo.base.name || !file_priv) return -EACCES;
    for (unsigned int i = 0; i < ARRAY_SIZE(dev.granted); i++)
        if (dev.granted[i] == file_priv) return 0;
    return -EACCES;
}

/* ---- decision D3: CPU mappings (declared here, used by the ioctl wrapper) -- */
static void revoke(struct drm_gem_object *obj, struct drm_file *file);

/* ---- PRESENT (gpu-platform-complete.md 4.8, 14.1; design 12.6, 15.5) --------
 * Round 7: the GPU path is the client's own blit into the scanout object
 * (radeon_kms_scanout_name, the CS wait below). This is the CPU fallback,
 * reached from the owner's present_bo (the layer's adapter answers
 * CIUKI_DRM_IOCTL_PRESENT itself since fx-gpuplat round 5 and never passes a
 * type-'C' request to the module, so the round-4 ioctl is gone): a client's
 * linear colour buffer object is waited for (its pending GPU writes: the
 * fence of the blit that filled it, bounded), then the display owner copies
 * its rows into the scanout (radeon_kms_platform.present). */
/* Round 5 (review finding 5): the writers' wait outlasts the upstream
 * lockup detection by this margin: radeon_fence_check_lockup (radeon_fence.c,
 * every RADEON_FENCE_JIFFIES_TIMEOUT) sets needs_reset once a ring made no
 * progress for radeon.lockup_timeout (radeon_ring_test_lockup).
 * radeon_fence_default_wait checks needs_reset only when its sleep ends, so
 * upstream acts on it at the next wait (radeon_gem_wait_idle_ioctl answers
 * -EBUSY, the client's next GEM_WAIT_IDLE gets -EDEADLK and the reset).
 * PRESENT does not leave that to a client: its expiry runs the module's
 * lockup path at once, as gpu-platform-complete.md 4.5 prescribes for a
 * family whose lane admitted it (D7): radeon_gpu_reset, counted by
 * reset_policy (the limit or a failed reset quarantines: VESA fallback). */
#define PRESENT_WAIT_MARGIN_MS 1000

/* The writers of an object, bounded beyond the lockup detection; a lockup
 * takes the upstream reset path (radeon_gem_handle_lockup's -EDEADLK ->
 * radeon_gpu_reset -> -EAGAIN), the caller's reset_policy counts it. */
static int writers_wait(struct radeon_bo *rbo)
{
    long t = dma_resv_wait_timeout(rbo->tbo.base.resv, DMA_RESV_USAGE_WRITE, false,
                                   msecs_to_jiffies(max(dev.params.lockup_timeout_ms, 0) + PRESENT_WAIT_MARGIN_MS));
    if (t == 0 || t == -EDEADLK) {
        int r = ciuki_radeon_kms_gpu_reset(dev.rdev);
        return r ? r : -EAGAIN;
    }
    return t < 0 ? (int)t : 0;
}

struct present_src {
    struct radeon_bo *bo;
    u32 offset, pitch, row_bytes;
    u8 *vram;                          /* the object in the aperture (VRAM), else NULL */
};

/* Row y of the object: bytes [offset + y * pitch, + row_bytes), through the
 * object's own pages (TT/system: ttm->pages, which need not be contiguous)
 * or its CPU mapping (VRAM). The object is reserved for the call. */
static int present_row(const struct radeon_kms_image *image, unsigned int y, void *dst)
{
    const struct present_src *src = image->priv;
    struct ttm_tt *tt = src->bo->tbo.ttm;
    u64 at = (u64)src->offset + (u64)y * src->pitch;
    u32 left = src->row_bytes;
    u8 *out = dst;
    if (y >= image->height) return -EINVAL;
    if (src->vram) { memcpy(out, src->vram + at, left); return 0; }
    if (!tt || !ttm_tt_is_populated(tt)) return -EFAULT;
    while (left) {
        u64 page = at >> PAGE_SHIFT;
        u32 in = (u32)(at & (PAGE_SIZE - 1)), n = min_t(u32, left, PAGE_SIZE - in);
        if (page >= tt->num_pages || !tt->pages[page]) return -EFAULT;
        memcpy(out, (u8 *)page_address(tt->pages[page]) + in, n);
        out += n; at += n; left -= n;
    }
    return 0;
}

static void *client_of(struct drm_file *file_priv);

/* fx-gpuhist round 24: rect[i] = {source x, y in the plane, destination x,
 * y on the scanout, width, height}; radeon_kms_present is the one rectangle
 * {0, 0, 0, 0, width, height}. */
struct present_call_args {
    struct drm_file *file_priv; const struct radeon_kms_present *p;
    const unsigned int (*rect)[6]; unsigned int count;
    struct drm_gem_object *held;   /* fx-gpuhist round 25: the held object instead of p->handle */
};
static int present_call(void *arg)
{
    const struct present_call_args *a = arg;
    const struct radeon_kms_present *p = a->p;
    struct drm_gem_object *obj;
    struct radeon_bo *rbo;
    int r;
    if ((p->cpp != 2 && p->cpp != 4) || !p->width || !p->height || p->width > 4096 || p->height > 4096 ||
        p->pitch < p->width * p->cpp || !a->count || a->count > RADEON_KMS_PRESENT_RECTS) return -EINVAL;
    for (unsigned int i = 0; i < a->count; i++) {
        const unsigned int *q = a->rect[i];
        if (!q[4] || !q[5] || q[0] > p->width || q[4] > p->width - q[0] || q[1] > p->height ||
            q[5] > p->height - q[1] || q[2] > 0xffffu || q[3] > 0xffffu) return -EINVAL;
    }
    if (a->held) {
        obj = a->held;
        drm_gem_object_get(obj);   /* the call's reference, as the lookup's */
    } else {
        obj = drm_gem_object_lookup(a->file_priv, p->handle);
    }
    if (!obj) return -ENOENT;
    rbo = gem_to_radeon_bo(obj);
    if ((u64)p->offset + (u64)p->pitch * (p->height - 1) + (u64)p->width * p->cpp > radeon_bo_size(rbo) ||
        (rbo->tiling_flags & (RADEON_TILING_MACRO | RADEON_TILING_MICRO | RADEON_TILING_MICRO_SQUARE)) ||
        rbo == dev.scanout) {
        drm_gem_object_put(obj);
        return -EINVAL;
    }
    r = writers_wait(rbo);
    if (!r) r = radeon_bo_reserve(rbo, false);
    if (!r) {
        u64 aper_base, aper_bytes, reg_base;
        void *reg_window, *kptr = NULL;
        u8 *aperture = ciuki_radeon_kms_platform_windows(&aper_base, &aper_bytes, &reg_window, &reg_base);
        struct present_src src = {rbo, p->offset, p->pitch, p->width * p->cpp, NULL};
        if (rbo->tbo.resource->mem_type == TTM_PL_VRAM) {
            u64 at = (u64)rbo->tbo.resource->start << PAGE_SHIFT;
            if (at + radeon_bo_size(rbo) > rbo->rdev->mc.visible_vram_size) r = -EINVAL;   /* not CPU-visible */
            else if (aperture) src.vram = aperture + at;
            /* Round 7: no whole-aperture window: the object's own mapping
             * (upstream radeon_bo_kmap -> ttm_bo_kmap -> the layer's ioremap
             * of just this object, linuxdrm_owner io_map). */
            else if (!(r = radeon_bo_kmap(rbo, &kptr))) src.vram = kptr;
        }
        /* One platform copy per rectangle: its rows from the rectangle's
         * first pixel, to its destination (radeon_kms_image dst). */
        for (unsigned int i = 0; !r && i < a->count; i++) {
            const unsigned int *q = a->rect[i];
            struct present_src part = src;
            part.offset = p->offset + q[1] * p->pitch + q[0] * p->cpp;
            part.row_bytes = q[4] * p->cpp;
            struct radeon_kms_image image = {q[4], q[5], p->cpp, p->pitch, present_row, &part, q[2], q[3]};
            r = ciuki_radeon_kms_platform_present(client_of(a->file_priv), &image);
        }
        if (!r) dev.presents++;
        if (kptr) radeon_bo_kunmap(rbo);
        radeon_bo_unreserve(rbo);
    }
    drm_gem_object_put(obj);
    return r;
}

static int present_rects(struct linuxdrm_file *lf, struct drm_gem_object *held, const struct radeon_kms_present *request,
                         const unsigned int (*rect)[6], unsigned int count)
{
    struct radeon_device *rdev = dev.rdev;
    if (!dev.ld || !rdev) return -ENODEV;
    if (dev.quarantined) return -ENODEV;
    if (dev.frozen) return -EAGAIN;   /* c22: the firmware has the device */
    if (!lf || !request || !rect) return -EINVAL;
    struct present_call_args a = { linuxdrm_drm_file(lf), request, rect, count, held };
    if (!a.file_priv) return -EINVAL;
    unsigned int before = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    int r = linuxdrm_call(present_call, &a);
    check_layer();
    reset_policy(before, r);
    return r;
}

/* fx-gpuhist round 26 (lead decision 2): the CPU access of a frame the owner converts (kms_owner.c) instead of copying
 * with present_call: the same admission as present_call (rows inside the object, a linear object that is not the
 * scanout, a VRAM object the CPU can see) and the same bounded writers' wait (the upstream rule of a CPU access:
 * radeon_gem_wait_idle_ioctl -> radeon_bo_wait, radeon_gem.c v6.1.100, and radeon_gem_busy for the lockup path:
 * writers_wait), so a lockup takes the upstream reset. The caller then maps the object (drm_gem_ttm_vmap,
 * radeon_gem.c l.287) and reads it. */
struct frame_prep_args {
    struct drm_file *file_priv; const struct radeon_kms_present *p; struct drm_gem_object *held;
};
static int frame_prep_call(void *arg)
{
    const struct frame_prep_args *a = arg;
    const struct radeon_kms_present *p = a->p;
    struct drm_gem_object *obj;
    struct radeon_bo *rbo;
    int r;
    if ((p->cpp != 2 && p->cpp != 4) || !p->width || !p->height || p->width > 4096 || p->height > 4096 ||
        p->pitch < p->width * p->cpp) return -EINVAL;
    if (a->held) {
        obj = a->held;
        drm_gem_object_get(obj);
    } else {
        obj = drm_gem_object_lookup(a->file_priv, p->handle);
    }
    if (!obj) return -ENOENT;
    rbo = gem_to_radeon_bo(obj);
    if ((u64)p->offset + (u64)p->pitch * (p->height - 1) + (u64)p->width * p->cpp > radeon_bo_size(rbo) ||
        (rbo->tiling_flags & (RADEON_TILING_MACRO | RADEON_TILING_MICRO | RADEON_TILING_MICRO_SQUARE)) ||
        rbo == dev.scanout) {
        drm_gem_object_put(obj);
        return -EINVAL;
    }
    r = writers_wait(rbo);
    if (!r && rbo->tbo.resource->mem_type == TTM_PL_VRAM &&
        ((u64)rbo->tbo.resource->start << PAGE_SHIFT) + radeon_bo_size(rbo) > rbo->rdev->mc.visible_vram_size)
        r = -EINVAL;   /* not CPU-visible */
    if (!r) dev.frame_preps++;
    drm_gem_object_put(obj);
    return r;
}

int radeon_kms_frame_prep(struct linuxdrm_file *lf, struct drm_gem_object *frame, const struct radeon_kms_present *plane)
{
    struct radeon_device *rdev = dev.rdev;
    if (!dev.ld || !rdev || dev.quarantined) return -ENODEV;
    if (!lf || !plane) return -EINVAL;
    struct frame_prep_args a = { linuxdrm_drm_file(lf), plane, frame };
    if (!a.file_priv) return -EINVAL;
    unsigned int before = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    int r = linuxdrm_call(frame_prep_call, &a);
    check_layer();
    reset_policy(before, r);
    return r;
}

int radeon_kms_present(struct linuxdrm_file *lf, const struct radeon_kms_present *request)
{
    if (!request) return -EINVAL;
    const unsigned int whole[1][6] = {{0, 0, 0, 0, request->width, request->height}};
    return present_rects(lf, NULL, request, whole, 1);
}

int radeon_kms_present_rects(struct linuxdrm_file *lf, struct drm_gem_object *frame, const struct radeon_kms_present *plane,
                             const unsigned int (*rect)[6], unsigned int count)
{
    if (!frame) return -EINVAL;   /* round 25: the held object only */
    return present_rects(lf, frame, plane, rect, count);
}

void radeon_kms_present_stats(struct radeon_kms_present_stats *out)
{
    out->cpu = dev.presents;
    out->gpu = dev.presents_gpu;
    out->gpu_waits = dev.scanout_waits;
    out->prepared = dev.frame_preps;
}

/* A CPU writer must exclude GPU readers as well as writers. This runs
 * under the existing DRM service serialization, without a completion wait.
 * The upstream fence signaled operation may poll writeback/status.
 * The presenter is held when the owner uses the snapshot to park. */
static int scanout_clear_call(void *arg)
{
    (void)arg;
    struct radeon_bo *bo = dev.scanout;
    bool clear = !bo || dma_resv_test_signaled(bo->tbo.base.resv, DMA_RESV_USAGE_READ);
    if (!clear) dev.scanout_pending = true;
    else if (dev.scanout_pending) {
        dev.scanout_pending = false;
        dev.presents_gpu++;
    }
    return clear;
}

int radeon_kms_scanout_clear(void)
{
    if (!dev.ld || !dev.rdev || dev.quarantined || dev.lost) return 0;
    int r = linuxdrm_call(scanout_clear_call, NULL);
    check_layer();
    return r == 1 && !dev.quarantined && !dev.lost;   /* fail closed after status polling too */
}

/* radeon_drm_ioctl with the CiukiOS refusals, PRESENT and the decision D7
 * policy. */
static long ciuki_radeon_drm_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
    struct radeon_device *rdev = dev.rdev;
    unsigned int before;
    long r;
    if (!rdev) return -ENODEV;
    /* After quarantine only GEM_CLOSE runs, so clients can release. */
    if (dev.quarantined && cmd != DRM_IOCTL_GEM_CLOSE) return -ENODEV;
    /* c22 (design 21.35): while the firmware has the device the request
     * waits for the thaw as a frozen process would: EAGAIN, which libdrm's
     * drmIoctl repeats (xf86drm.c 624-632). GEM_CLOSE needs no hardware:
     * every fence was waited for or forced by the freeze. DROP_MASTER is
     * also a release: ATI CloseScreen calls it after LeaveVT (radeon_kms.c
     * 898). Our copied kms_driver has no master_drop callback, so upstream
     * drm_auth.c changes DRM state only (or returns EINVAL when already
     * dropped). Retain its real permission checks; never let a frozen
     * client take master or program hardware. CloseScreen must receive
     * that EINVAL immediately rather than exhaust the shared libdrm core's
     * retry budget (xddx drm.c, fx-gpumerge round 6) on EAGAIN
     * (fx-hostfail). */
    if (dev.frozen && cmd != DRM_IOCTL_GEM_CLOSE && cmd != DRM_IOCTL_DROP_MASTER) return -EAGAIN;
    /* A request of another type than DRM's own ('d'): -ENOTTY (drm_ioctl
     * would index its table by the number alone). Round 7: the private
     * MAP/UNMAP/PRESENT of abi.h are the adapter's (fx-gpuplat round 5,
     * gpu-platform-complete.md 14.1) and never reach the module. */
    if (_IOC_TYPE(cmd) != DRM_IOCTL_BASE) return -ENOTTY;
    /* D-G4: upstream validation and radeon_mn registration on the shared
     * user-memory hooks. The lazy process-mm record is retained below
     * before Radeon captures usermm, until its notifier takes ownership. */
    /* gpu-platform-complete.md 4.3 (decision D3): a client's CPU mappings
     * of an object end with its handle. Upstream drm_gem_handle_delete keeps
     * an mmap alive (the vma holds the object); CiukiOS closes them first. */
    if (cmd == DRM_IOCTL_GEM_CLOSE) {
        struct drm_gem_close close_args;
        struct drm_file *file_priv = filp->private_data;
        if (!copy_from_user(&close_args, (void __user *)arg, sizeof(close_args))) {
            struct drm_gem_object *obj = drm_gem_object_lookup(file_priv, close_args.handle);
            if (obj) {
                revoke(obj, file_priv);
                drm_gem_object_put(obj);
            }
        }
    }
    /* Round 5 (review finding 1): a CS runs inside the owner's engine
     * section, the only time the CP runs (radeon_kms_platform.engine). The
     * leave drains the fences (its own D7 accounting) after the CS's
     * resets are counted here. */
    if (cmd == DRM_IOCTL_RADEON_CS) {
        int e = ciuki_radeon_kms_platform_engine(1);
        if (e) return e;
        before = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
        r = radeon_drm_ioctl(filp, cmd, arg);
        /* Round 11: scanout work is pipelined too. The owner's park
         * snapshot excludes CPU access while any reservation fence is
         * pending; release_cp still drains before native 2D resumes. */
        reset_policy(before, r);
        e = ciuki_radeon_kms_platform_engine(0);
        if (e && !r) r = e;
        return r;
    }
    before = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    struct mm_struct *usermm = NULL;
    if (cmd == DRM_IOCTL_RADEON_GEM_USERPTR) {
        usermm = ldrm_mm_get();
        if (IS_ERR(usermm)) return PTR_ERR(usermm);
    }
    r = radeon_drm_ioctl(filp, cmd, arg);
    if (usermm) ldrm_mm_put(usermm);
    reset_policy(before, r);
    return r;
}

static struct file_operations ciuki_radeon_kms_fops;
static struct drm_driver ciuki_kms_driver;

/* ---- the layer's module: probe and remove (radeon_pci_probe/_remove) ----- */
static void pdev_release(struct device *d) { (void)d; }

static int radeon_kms_probe(struct linuxdrm_device *ld, const struct linuxdrm_owner *o)
{
    struct drm_device *ddev;
    u8 revision = 0;
    int ret;
    (void)ld;
    memset(&dev.pdev, 0, sizeof(dev.pdev));
    memset(&dev.bus, 0, sizeof(dev.bus));
    dev.pdev.vendor = o->vendor;
    dev.pdev.device = o->device;
    dev.pdev.subsystem_vendor = o->subsystem_vendor;
    dev.pdev.subsystem_device = o->subsystem_device;
    dev.pdev.irq = o->irq;
    dev.pdev.bus = &dev.bus;
    dev.bus.number = o->bus;
    dev.pdev.devfn = PCI_DEVFN(o->slot, o->function);
    dev.pdev.class = o->pci_class;
    /* The layer's struct pci_dev (gpuplat round 6, one PCI vocabulary):
     * resource[] as drivers/pci/probe.c decode_bar leaves it for R300/R4xx
     * (BAR0 the prefetchable VRAM aperture, BAR1 the I/O ports, BAR2 the
     * register file). */
    for (int i = 0; i < 3; i++) {
        if (!dev.id.bar_bytes[i]) continue;
        dev.pdev.resource[i].start = dev.id.bar[i];
        dev.pdev.resource[i].end = dev.id.bar[i] + dev.id.bar_bytes[i] - 1;
        dev.pdev.resource[i].flags = i == 1 ? IORESOURCE_IO : i == 0 ? IORESOURCE_MEM | IORESOURCE_PREFETCH
                                                                      : IORESOURCE_MEM;
    }
    if (!pci_read_config_byte(&dev.pdev, 0x08, &revision)) dev.pdev.revision = revision;
    device_initialize(&dev.pdev.dev);
    dev.pdev.dev.init_name = o->name;
    dev.pdev.dev.release = pdev_release;
    /* radeon_pci_probe: drm_aperture_remove_conflicting_pci_framebuffers is
     * not run (the owner holds the framebuffer and stays its owner). */
    ddev = drm_dev_alloc(&ciuki_kms_driver, &dev.pdev.dev);
    if (IS_ERR(ddev)) { put_device(&dev.pdev.dev); return PTR_ERR(ddev); }
    ret = pci_enable_device(&dev.pdev);
    if (ret) goto err_free;
    pci_set_drvdata(&dev.pdev, ddev);
    dev.ddev = ddev;
    ret = drm_dev_register(ddev, dev.flags);
    if (ret) goto err_free;
    return 0;
err_free:
    dev.ddev = NULL;
    drm_dev_put(ddev);
    put_device(&dev.pdev.dev);
    return ret;
}

/* radeon_pci_remove: drm_put_dev (drm_dev_unregister, drm_dev_put). */
static void radeon_kms_remove(struct linuxdrm_device *ld)
{
    struct drm_device *ddev = dev.ddev;
    (void)ld;
    if (!ddev) return;
    drm_dev_unregister(ddev);
    drm_dev_put(ddev);
    put_device(&dev.pdev.dev);
    dev.ddev = NULL;
}

static const char *const firmware[] = {"radeon/R100_cp.bin", "radeon/R200_cp.bin",
                                     "radeon/R300_cp.bin", "radeon/R420_cp.bin", NULL};

/* ---- the VRAM heap (gpu-platform-complete.md 12.2) -------------------------
 * radeon_ttm_init_vram (radeon_ttm.c 77-81) creates the VRAM range manager
 * over the whole VRAM; the layer's rule is that a module's VRAM manager
 * covers the owner's 3D heap only (the scanout, the 2D cache rows and the
 * cursor page stay outside). Its call reaches this function (build.py
 * UNIT_DEFINES): the upstream manager is created as radeon asks, then the
 * VRAM below and above the heap is held by pinned kernel objects created
 * with the upstream radeon_bo_create before any other VRAM object exists
 * (radeon_ttm_init's stolen_vga_memory comes next). On an empty drm_mm the
 * range manager's DRM_MM_INSERT_BEST placement puts each object at the
 * start of the one hole that fits (ttm_range_manager.c 79-87, drm_mm.c
 * best_hole), so the order below covers exactly [0, first) and [end, size);
 * the result is checked, never assumed. No byte of VRAM is written (a
 * kernel object moves from SYSTEM with ttm_bo_move_null). */
/* radeon_bo_init's TTM entry, before the upstream manager becomes live.
 * Check display ownership here so rejection never leaves a half-created
 * VRAM manager for r100_cp_fini to inspect during failed-load cleanup. */
int ciuki_radeon_kms_ttm_init(struct radeon_device *rdev);
int ciuki_radeon_kms_ttm_init(struct radeon_device *rdev)
{
    u64 first = 0, end = 0;
    ciuki_radeon_kms_platform_heap(&first, &end);
    if (dev.params.kms_provider && (first || end != rdev->mc.real_vram_size)) return -EACCES;
    return radeon_ttm_init(rdev);
}

int ciuki_radeon_kms_range_man_init(struct ttm_device *bdev, unsigned int type, bool use_tt, unsigned long p_size);
void ciuki_radeon_kms_range_man_fini(struct ttm_device *bdev, unsigned int type);

static void release_reserved(void)
{
    for (int i = 0; i < 2; i++) {
        struct radeon_bo *bo = dev.reserved[i];
        if (!bo) continue;
        if (!radeon_bo_reserve(bo, false)) {
            ttm_bo_unpin(&bo->tbo);
            radeon_bo_unreserve(bo);
        }
        radeon_bo_unref(&bo);
        dev.reserved[i] = NULL;
    }
    /* Round 7: the scanout object. Unloaded only with no client open, so
     * no client handle is left; a name created for the last layout without
     * an import is dropped as drm_gem_object_handle_free drops one. */
    if (dev.scanout) {
        struct radeon_bo *bo = dev.scanout;
        struct drm_gem_object *obj = &bo->tbo.base;
        if (!radeon_bo_reserve(bo, false)) {
            ttm_bo_unpin(&bo->tbo);
            radeon_bo_unreserve(bo);
        }
        if (dev.ddev) {
            mutex_lock(&dev.ddev->object_name_lock);
            if (obj->name) {
                idr_remove(&dev.ddev->object_name_idr, obj->name);
                obj->name = 0;
            }
            mutex_unlock(&dev.ddev->object_name_lock);
        }
        dev.scanout = NULL;
        dev.scanout_pitch = 0;
        drm_gem_object_put(obj);
    }
}

/* Round 7 (design 15.5): the scanout object's flink name, created as
 * drm_gem_flink_ioctl creates one (drm_gem.c: idr_alloc in object_name_idr
 * under object_name_lock), for the layout of a whole-mode client; the
 * client opens it with DRM_IOCTL_GEM_OPEN. */
static int scanout_name_call(void *arg)
{
    struct drm_gem_object *obj = &dev.scanout->tbo.base;
    struct drm_device *ddev = dev.ddev;
    int r = 0;
    mutex_lock(&ddev->object_name_lock);
    if (!obj->name) {
        r = idr_alloc(&ddev->object_name_idr, obj, 1, 0, GFP_KERNEL);
        if (r >= 0) { obj->name = r; r = 0; }
    }
    *(u32 *)arg = obj->name;
    mutex_unlock(&ddev->object_name_lock);
    return r;
}

int radeon_kms_scanout_name(unsigned int *name, unsigned int *pitch)
{
    u32 n = 0;
    int r;
    if (!name || !pitch) return -EINVAL;
    *name = *pitch = 0;
    if (!dev.ld || !dev.rdev || !dev.ddev || !dev.scanout) return -ENODEV;
    if (dev.quarantined) return -ENODEV;
    r = linuxdrm_call(scanout_name_call, &n);
    check_layer();
    if (r) return r;
    *name = n;
    *pitch = dev.scanout_pitch;
    dev.grant_next = true;   /* the OPEN this layout is for may open it */
    return 0;
}

void radeon_kms_scanout_withdraw(void) { dev.grant_next = false; }

/* fx-r300 c21 (design 21.34): Linux DRI2 client authentication. The magic
 * of a client's primary file is upstream drm_getmagic's (drm_auth.c 94-110,
 * the DRM_IOCTL_GET_MAGIC handler), which the display server's master then
 * accepts (DRI2Authenticate -> drmAuthMagic -> drm_authmagic). */
int drm_getmagic(struct drm_device *dev, void *data, struct drm_file *file_priv);
struct magic_args { struct drm_file *file; struct drm_auth auth; };
static int file_magic_call(void *arg)
{
    struct magic_args *a = arg;
    return drm_getmagic(dev.ddev, &a->auth, a->file);
}
int radeon_kms_file_magic(struct linuxdrm_file *lf, unsigned int *magic)
{
    struct magic_args a = { .file = lf ? linuxdrm_drm_file(lf) : NULL };
    if (!magic || !a.file) return -EINVAL;
    *magic = 0;
    if (!dev.ld || !dev.ddev || dev.quarantined) return -ENODEV;
    int r = linuxdrm_call(file_magic_call, &a);
    check_layer();
    if (r) return r;
    if (!a.auth.magic) return -EIO;
    *magic = a.auth.magic;
    return 0;
}
/* The global name of the object a client's GEM handle refers to (0: the
 * object has none), for the provider owner's PRESENT of a DRI2 back. */
struct handle_args { struct drm_file *file; u32 handle, name; };
static int handle_name_call(void *arg)
{
    struct handle_args *a = arg;
    struct drm_gem_object *obj = drm_gem_object_lookup(a->file, a->handle);
    if (!obj) return -ENOENT;
    mutex_lock(&dev.ddev->object_name_lock);
    a->name = (u32)obj->name;
    mutex_unlock(&dev.ddev->object_name_lock);
    drm_gem_object_put(obj);
    return 0;
}
int radeon_kms_handle_name(struct linuxdrm_file *lf, unsigned int handle, unsigned int *name)
{
    struct handle_args a = { .file = lf ? linuxdrm_drm_file(lf) : NULL, .handle = handle };
    if (!name || !a.file || !handle) return -EINVAL;
    *name = 0;
    if (!dev.ld || !dev.ddev || dev.quarantined) return -ENODEV;
    int r = linuxdrm_call(handle_name_call, &a);
    check_layer();
    if (!r) *name = a.name;
    return r;
}

/* c24 (design 21.41): the held object's name; the caller's reference keeps
 * it alive, and its file must be this device's. */
struct object_name_args { struct drm_file *file; struct drm_gem_object *obj; u32 name; };
static int object_name_call(void *arg)
{
    struct object_name_args *a = arg;
    if (a->obj->dev != dev.ddev || a->file->minor->dev != dev.ddev) return -EACCES;
    mutex_lock(&dev.ddev->object_name_lock);
    a->name = (u32)a->obj->name;
    mutex_unlock(&dev.ddev->object_name_lock);
    return 0;
}
int radeon_kms_object_name(struct linuxdrm_file *lf, struct drm_gem_object *obj, unsigned int *name)
{
    struct object_name_args a = { .file = lf ? linuxdrm_drm_file(lf) : NULL, .obj = obj };
    if (!name || !a.file || !obj) return -EINVAL;
    *name = 0;
    if (!dev.ld || !dev.ddev || dev.quarantined) return -ENODEV;
    int r = linuxdrm_call(object_name_call, &a);
    check_layer();
    if (!r) *name = a.name;
    return r;
}

struct linuxdrm_file *radeon_kms_file_layer(struct radeon_kms_file *f) { return f ? f->lf : NULL; }

static int reserve_at(struct radeon_device *rdev, u64 start, u64 bytes, bool pin, bool kernel, struct radeon_bo **out)
{
    struct radeon_bo *bo = NULL;
    int r = radeon_bo_create(rdev, bytes, PAGE_SIZE, kernel, RADEON_GEM_DOMAIN_VRAM, 0, NULL, NULL, &bo);
    if (r) return r;
    if (bo->tbo.resource->mem_type != TTM_PL_VRAM || ((u64)bo->tbo.resource->start << PAGE_SHIFT) != start) {
        pr_err("radeon-kms: VRAM reservation at 0x%llx landed elsewhere\n", (unsigned long long)start);
        radeon_bo_unref(&bo);
        return -ENOSPC;
    }
    if (pin) {
        r = radeon_bo_reserve(bo, false);
        if (r) { radeon_bo_unref(&bo); return r; }
        ttm_bo_pin(&bo->tbo);
        radeon_bo_unreserve(bo);
    }
    *out = bo;
    return 0;
}

static int reserve_range(struct radeon_device *rdev, u64 start, u64 bytes, bool pin, struct radeon_bo **out)
{
    return reserve_at(rdev, start, bytes, pin, true, out);
}

/* Round 7: the scanout object, a pinned device-type object at offset 0 (a
 * GEM object a client can import, radeon_gem.c's object functions; its
 * creation reference is the module's, dropped at the range manager's fini). */
static int reserve_device(struct radeon_device *rdev, u64 bytes, struct radeon_bo **out)
{
    int r = reserve_at(rdev, 0, bytes, true, false, out);
    if (r) return r;
    /* As radeon_gem_object_create makes a radeon_bo a GEM object
     * (radeon_gem.c 133-134): its object functions and pid. It is not
     * listed in rdev->gem.objects: radeon_gem_fini's radeon_bo_force_delete
     * (r300_fini) would free it before the range manager's fini does. */
    (*out)->tbo.base.funcs = &radeon_gem_object_funcs;
    (*out)->pid = task_pid_nr(current);
    return 0;
}

int ciuki_radeon_kms_range_man_init(struct ttm_device *bdev, unsigned int type, bool use_tt, unsigned long p_size)
{
    struct radeon_device *rdev = radeon_get_rdev(bdev);
    u64 first = 0, end = 0, size = (u64)p_size << PAGE_SHIFT;
    struct radeon_bo *hole = NULL;
    int r = ttm_range_man_init_nocheck(bdev, type, use_tt, p_size);
    if (r || type != TTM_PL_VRAM) return r;
    ciuki_radeon_kms_platform_heap(&first, &end);
    if (!first && !end) {
#ifdef CIUKI_RADEON_KMS_TEST_WHOLE_VRAM
        return 0;                                  /* the module tier of the host tests: the whole VRAM */
#else
        /* Round 5 (review finding 4): without the owner's 3D heap the
         * manager would cover the live scanout, the cursor and the 2D cache. */
        pr_err("radeon-kms: no 3D heap: the VRAM manager would cover the live framebuffer\n");
        r = -EINVAL;
        goto fail;
#endif
    }
    if ((first | end) & ~PAGE_MASK || first >= end || end > size) {
        pr_err("radeon-kms: 3D heap 0x%llx..0x%llx outside VRAM 0x%llx\n", (unsigned long long)first,
               (unsigned long long)end, (unsigned long long)size);
        r = -EINVAL;
        goto fail;
    }
    /* The TTM entry already validated whole-VRAM ownership. */
    if (dev.params.kms_provider) return 0;
    {
        /* Round 7 (design 15.5): the owner's scanout at offset 0 as its own
         * pinned GEM object (device type), the rest below the heap reserved
         * as before. */
        unsigned int sw = 0, sh = 0, spitch = 0, scpp = 0;
        u64 sbytes;
        ciuki_radeon_kms_platform_scanout(&sw, &sh, &spitch, &scpp);
        sbytes = PAGE_ALIGN((u64)spitch * sh);
        if (spitch && sw && sh && (scpp == 2 || scpp == 4) && spitch >= sw * scpp && sbytes <= first) {
            if ((r = reserve_device(rdev, sbytes, &dev.scanout))) goto fail;
            dev.scanout_pitch = spitch;
            if (sbytes < first && (r = reserve_range(rdev, sbytes, first - sbytes, true, &dev.reserved[0]))) goto fail;
        } else if (first && (r = reserve_range(rdev, 0, first, true, &dev.reserved[0]))) goto fail;
    }
    if (end < size) {
        /* The heap itself, held while the region above it is placed. */
        if ((r = reserve_range(rdev, first, end - first, false, &hole))) goto fail;
        r = reserve_range(rdev, end, size - end, true, &dev.reserved[1]);
        radeon_bo_unref(&hole);
        if (r) goto fail;
    }
    pr_info("radeon-kms: VRAM manager limited to the 3D heap 0x%llx..0x%llx of 0x%llx\n",
            (unsigned long long)first, (unsigned long long)end, (unsigned long long)size);
    return 0;
fail:
    release_reserved();
    ttm_range_man_fini_nocheck(bdev, type);
    return r;
}

void ciuki_radeon_kms_range_man_fini(struct ttm_device *bdev, unsigned int type)
{
    if (type == TTM_PL_VRAM) release_reserved();
    ttm_range_man_fini_nocheck(bdev, type);
}

/* Round 7: the layer's on-demand io mappings (linuxdrm_owner io_map) of
 * BAR0 only; BAR2 is the lent register window (bar_map[2]). */
static void *radeon_kms_io_map_bar(void *ctx, uint32_t bar, uint32_t offset, uint32_t bytes, int caching)
{
    (void)ctx;
    return bar == 0 ? ciuki_radeon_kms_platform_io_map(offset, bytes, caching) : NULL;
}
static void radeon_kms_io_unmap_bar(void *ctx, void *address, uint32_t bytes)
{
    (void)ctx;
    ciuki_radeon_kms_platform_io_unmap(address, bytes);
}

static int radeon_kms_io_query_bar(void *ctx, const void *address, uint32_t bytes,
                                   linuxdrm_u64 *physical, int *applied)
{
    (void)ctx;
    return ciuki_radeon_kms_platform_io_query(address, bytes, physical, applied);
}

/* ---- load / unload ------------------------------------------------------------- */
/* Round 8: the GART radeon_device_init left the board on (radeon_family.h
 * bus flags; radeon_agp_disable turns RADEON_IS_AGP into _PCI or _PCIE). */
static unsigned int gart_kind(const struct radeon_device *rdev)
{
    if (!rdev) return RADEON_KMS_GART_NONE;
    if (rdev->flags & RADEON_IS_AGP) return RADEON_KMS_GART_AGP;
    if (rdev->flags & RADEON_IS_PCIE) return RADEON_KMS_GART_PCIE;
    if (rdev->flags & RADEON_IS_PCI) return RADEON_KMS_GART_PCI;
    return RADEON_KMS_GART_NONE;
}

/* ---- RS100/RS200/RS300 stolen memory (fx-radeonops round after the final
 * round, lead decision 2026-12-19, row 4) ---------------------------------
 * Linux radeon takes an IGP's VRAM from NB_TOM (0x15c: start in the low,
 * top in the high 16 bits, 64 KiB units): real_vram_size is
 * ((top - start) + 1) << 16 (r100.c 2791-2797 r100_vram_init_sizes) and
 * vram_start the system address start << 16 (r100.c 2841-2843
 * r100_mc_init). It trusts the value. CiukiOS first reads the same
 * register and lets the layer's platform prove that the range is never
 * lent to anything else (linuxdrm_stolen_memory: E820-reserved or above
 * the top of memory, the memory manager's own answer, no cached alias);
 * any other answer refuses the bind with a record.
 *
 * The same offset is R_00015C_AGP_BASE_2 on the discrete chips, and
 * r100_mc_program (r100.c 3840-3853) writes it for family > CHIP_RV200,
 * which includes RS200 and RS300; no public document says whether NB_TOM
 * takes the write. A later load in the same boot therefore must read the
 * value the first proved load read (the hardware check is in the report);
 * a changed value refuses that load. Review r2 finding 4: the first
 * successful load of the boot reads NB_TOM once more right after the bind
 * (after r100_mc_program) and records both values, so the first hardware
 * boot answers the question without a reload. */
static struct { unsigned int device; u32 nb_tom; bool after_load_read; } igp_proved;   /* per boot, kept across loads */
static int igp_stolen_memory(unsigned int device, u64 *base, u64 *bytes)
{
    u32 tom = ciuki_radeon_kms_reg_read(RADEON_NB_TOM);
    u32 start = tom & 0xffffu, top = tom >> 16;
    const char *reason = NULL;
    if (tom == 0xffffffffu || top < start) reason = "nb_tom_invalid";
    else if (igp_proved.device == device && igp_proved.nb_tom != tom) reason = "nb_tom_changed";
    if (reason) {
        pr_err("[3d] radeon-kms igp refused device=%04x nb_tom=0x%08x proved=0x%08x reason=%s\n", device, tom,
               igp_proved.device == device ? igp_proved.nb_tom : 0u, reason);
        return -ENODEV;
    }
    *base = (u64)start << 16;
    *bytes = ((u64)(top - start) + 1u) << 16;
    int e = linuxdrm_stolen_memory("radeon", *base, *bytes);
    if (e) {
        pr_err("[3d] radeon-kms igp refused device=%04x nb_tom=0x%08x base=0x%llx bytes=%llu reason=stolen_memory "
               "error=%d\n", device, tom, *base, *bytes, e);
        return e;
    }
    igp_proved.device = device;
    igp_proved.nb_tom = tom;
    pr_info("[3d] radeon-kms igp stolen memory device=%04x nb_tom=0x%08x base=0x%llx bytes=%llu\n", device, tom,
            *base, *bytes);
    return 0;
}

int radeon_kms_load(const struct radeon_kms_identity *id, const struct radeon_kms_params *params)
{
    const struct linuxdrm_platform *services = ciuki_radeon_kms_services();
    unsigned int family, idflags;
    u64 heap_first = 0, heap_end = 0, aper_base = 0, aper_bytes = 0, reg_base = 0;
    void *aperture, *reg_window = NULL;
    int r;
    if (dev.ld) return -EBUSY;
    if (!id) return -EINVAL;
    if (!services) return -ENODEV;    /* radeon_kms_bind first */
    r = radeon_kms_identify(PCI_VENDOR_ID_ATI, id->device, &family, &idflags);
    if (r) return r;
    /* Round 7 (owner decision 2026-11-25 14:35): radeon.agpmode as Linux.
     * The round-5 refusal of every value but -1 (decision D15) is gone: the
     * layer re-binds the agp_memory of an object that returns to TT
     * (fx-gpuplat N8, linuxdrm/patches/0001-ttm-agp-rebind-after-unbind.patch).
     * -1 moves an AGP board to the PCI GART (radeon_device.c 1342-1344); 0,
     * 1, 2, 4 and 8 run the AGP GART through the bridge seam, and
     * radeon_check_arguments (radeon_device.c 1139-1152) turns any other
     * value into 0 with its warning, as on Linux. Round 8 (owner decision
     * 2026-11-25 15:32): the CiukiOS default is 0 (radeon_kms_default_params),
     * not upstream's -1 (radeon_drv.c 150). */
    /* Round 5 (design 13.5): radeon_ring_test_lockup must flag a hang inside
     * the layer's bound on an unbounded wait (radeon_fence_wait_empty: the
     * session's drain, radeon_fence_driver_fini), else the layer's hung-wait
     * quarantine pre-empts the D7 reset. The check runs every
     * RADEON_FENCE_JIFFIES_TIMEOUT (HZ/2): two periods of margin. 0 (no
     * lockup detection upstream) is refused for the same reason. */
    if (params && (params->lockup_timeout_ms <= 0 ||
                   params->lockup_timeout_ms > (int)LINUXDRM_UNBOUNDED_WAIT_MS - 2000)) return -EINVAL;
    ciuki_radeon_kms_platform_heap(&heap_first, &heap_end);
    if (params && params->kms_provider && (heap_first || !heap_end)) return -EACCES;
#ifndef CIUKI_RADEON_KMS_TEST_WHOLE_VRAM
    /* Round 5 (review finding 4): no 3D heap, no 3D owner. */
    if (!heap_first && !heap_end) return -EINVAL;
#endif
    memset(&dev, 0, sizeof(dev));
    ciuki_radeon_kms_device_files_reset();   /* final round: no file of an earlier load */
    INIT_LIST_HEAD(&dev.files);
    dev.id = *id;
    if (params) dev.params = *params;
    else radeon_kms_default_params(&dev.params);
    dev.flags = family | idflags;
    if (idflags & RADEON_IS_IGP) {
        u64 base = 0, bytes = 0;
        r = igp_stolen_memory(id->device, &base, &bytes);
        /* The provider's heap is the whole VRAM (ciuki_radeon_kms_ttm_init):
         * for an IGP that is the NB_TOM range, the size the firmware's VBE
         * mode information also reports. */
        if (!r && dev.params.kms_provider && heap_end != bytes) {
            pr_err("[3d] radeon-kms igp refused device=%04x heap=%llu nb_tom_bytes=%llu reason=vram_size\n",
                   id->device, heap_end, bytes);
            r = -EACCES;
        }
        if (r) {
            memset(&dev, 0, sizeof(dev));
            return r;
        }
        dev.stolen_base = base;
        dev.stolen_bytes = bytes;
    }
    /* The driver record: kms_driver with the CiukiOS replacements. */
    ciuki_radeon_kms_fops = radeon_driver_kms_fops;
    ciuki_radeon_kms_fops.unlocked_ioctl = ciuki_radeon_drm_ioctl;
    ciuki_radeon_kms_fops.mmap = NULL;      /* decision D3: radeon_kms_map, never a Linux vma of a process */
    ciuki_kms_driver = kms_driver;
    ciuki_kms_driver.load = ciuki_radeon_driver_load_kms;
    ciuki_kms_driver.unload = ciuki_radeon_driver_unload_kms;
    ciuki_kms_driver.open = ciuki_radeon_driver_open_kms;
    ciuki_kms_driver.postclose = ciuki_radeon_driver_postclose_kms;   /* round 7: the scanout name grants */
    ciuki_kms_driver.lastclose = NULL;      /* drm_fb_helper_lastclose: fbdev is not built */
    ciuki_kms_driver.fops = &ciuki_radeon_kms_fops;
    /* Module parameters, as radeon.gartsize=/radeon.lockup_timeout=/
     * radeon.agpmode= on the Linux kernel parameter list;
     * radeon_check_arguments (upstream) validates them. */
    radeon_gart_size = dev.params.gartsize_mib;
    radeon_lockup_timeout = dev.params.lockup_timeout_ms;
    radeon_agpmode = dev.params.agpmode;
    radeon_testing = dev.params.testing;
    radeon_benchmarking = dev.params.benchmarking;
    /* The layer's services this module needs (gpu-platform-complete.md 12):
     * AGP only when the platform has a bridge seam (an AGP board then
     * reaches radeon_agp_head_init; without one the head is NULL and the
     * board uses the PCI GART). */
    dev.module = (struct linuxdrm_module){
        .name = "radeon", .family = family < CHIP_R300 ? RADEON_KMS_CLASSIC_FAMILY : RADEON_KMS_R300_FAMILY,
        .driver = &ciuki_kms_driver, .firmware = firmware,
        .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_TTM | LINUXDRM_SVC_IRQ |
                    LINUXDRM_SVC_VBLANK | LINUXDRM_SVC_FIRMWARE |
                    (dev.params.kms_provider ? LINUXDRM_SVC_KMS : 0) | (services->agp ? LINUXDRM_SVC_AGP : 0),
        .probe = radeon_kms_probe, .remove = radeon_kms_remove,
        .kms = dev.params.kms_provider ? LINUXDRM_KMS_PROVIDER : LINUXDRM_KMS_OBJECTS,
        .name_open = radeon_kms_name_open,   /* round 7: the scanout object's name only (design 15.5) */
        .gem_names = !!dev.params.kms_provider,
    };
    aperture = ciuki_radeon_kms_platform_windows(&aper_base, &aper_bytes, &reg_window, &reg_base);
    struct linuxdrm_owner o = {
        .size = sizeof(o), .name = "0000:01:00.0", .vendor = PCI_VENDOR_ID_ATI, .device = (u16)id->device,
        .bus = 1, .slot = 0, .function = 0, .pci_class = 0x030000, .irq = id->irq,
        /* round 8: the AGP-mode quirk list matches these (radeon_agp.c 275-286) */
        .subsystem_vendor = (u16)id->subsystem_vendor, .subsystem_device = (u16)id->subsystem_device,
        .vram_first = (u32)heap_first, .vram_bytes = (u32)(heap_end - heap_first),
        .ram_budget = (u32)dev.params.tt_pool_bytes,
        .step = services->step, .step_ctx = services->ctx,
    };
    for (int i = 0; i < 3; i++) { o.bar[i] = (u32)id->bar[i]; o.bar_bytes[i] = (u32)id->bar_bytes[i]; }
    /* The owner's CPU mappings (the layer's ioremap returns them): the VRAM
     * aperture (BAR0) and the lent register window (BAR2). Round 7 (design
     * 15.3): without a whole-aperture window the owner maps BAR0 ranges on
     * demand (linuxdrm_owner io_map), only what the module's ioremap asks
     * for: TTM's ioremap of a VRAM object (ttm_bo_util.c), the PCIE GART
     * table's kmap (radeon_gart_table_vram_pin). */
    if (aperture && aper_base == id->bar[0] && aper_bytes <= id->bar_bytes[0]) o.bar_map[0] = aperture;
    else if (!aperture && ciuki_radeon_kms_platform_has_io()) {
        o.io_map = radeon_kms_io_map_bar;
        o.io_unmap = radeon_kms_io_unmap_bar;
    }
    if (reg_window && reg_base == id->bar[2]) o.bar_map[2] = reg_window;
    o.io_query = radeon_kms_io_query_bar;
    r = linuxdrm_bind(&dev.module, &o, &dev.ld);
    if (r) {
        /* The probe failed (radeon_device_init: memory, mapping or memory
         * manager failure) or a service is missing; everything of the bind
         * is released. */
        dev.ld = NULL;
        check_layer();
        return r;
    }
    if ((dev.flags & RADEON_IS_IGP) && !igp_proved.after_load_read) {
        u32 after = ciuki_radeon_kms_reg_read(RADEON_NB_TOM);
        igp_proved.after_load_read = true;
        pr_info("[3d] radeon-kms igp nb_tom after load=0x%08x proved=0x%08x changed=%d\n", after, igp_proved.nb_tom,
                after != igp_proved.nb_tom ? 1 : 0);
    }
    /* Round 8: which GART the load ended on, for tester logs (AGP is the
     * default since the owner's decision of 2026-11-25 15:32; a failed AGP
     * leaves upstream's own "Forcing AGP to PCI mode" line before this). */
    if (dev.rdev) {
        struct radeon_device *rdev = dev.rdev;
        unsigned int g = gart_kind(rdev);
        bool agp = g == RADEON_KMS_GART_AGP && rdev->agp;
        pr_info("[3d] radeon-kms gart=%s agpmode=%d rate=%dx bridge_mode=0x%08x accel=%d\n",
                g == RADEON_KMS_GART_AGP ? "agp" : g == RADEON_KMS_GART_PCIE ? "pcie" : "pci", dev.params.agpmode,
                agp ? radeon_agpmode : 0, agp ? (unsigned int)rdev->agp->mode : 0u, rdev->accel_working ? 1 : 0);
    }
    return 0;
}

int radeon_kms_unload(void)
{
    int r;
    if (!dev.ld) return 0;
    if (!list_empty(&dev.files) || radeon_kms_front_live()) return -EBUSY;
    r = linuxdrm_unbind(dev.ld);
    if (r) return r;
    memset(&dev, 0, sizeof(dev));
    ciuki_radeon_kms_device_files_reset();
    return 0;
}

static unsigned int maps_live(void);

static int count_delayed(void *arg)
{
    struct radeon_device *rdev = arg;
    struct ttm_buffer_object *bo;
    int n = 0;
    spin_lock(&rdev->mman.bdev.lru_lock);
    list_for_each_entry(bo, &rdev->mman.bdev.ddestroy, ddestroy) n++;
    spin_unlock(&rdev->mman.bdev.lru_lock);
    return n;
}

void radeon_kms_status(struct radeon_kms_status *out)
{
    struct radeon_device *rdev = dev.rdev;
    struct radeon_kms_file *f;
    struct linuxdrm_stats st;
    u64 first = 0, end = 0;
    memset(out, 0, sizeof(*out));
    linuxdrm_get_stats(dev.ld, &st);
    out->bo_live = (u64)atomic_read(&ttm_glob.bo_count);
    out->tt_pool_pages = st.pages_live;
    out->maps_live = maps_live();
    out->presents = dev.presents;
    out->interrupts = st.interrupts;
    out->interrupts_handled = st.interrupts_handled;
    out->interrupts_polled = st.interrupts_polled;
    out->irq_mode = st.irq_mode;
    if (!dev.ld || !rdev) return;
    check_layer();
    out->bo_delayed = (u64)linuxdrm_call(count_delayed, rdev);
    out->loaded = 1;
    out->accel_working = rdev->accel_working && !dev.quarantined;
    out->quarantined = dev.quarantined != NULL;
    out->quarantine_reason = dev.quarantined;
    out->irq_line_claimed = st.irq_mode == LINUXDRM_IRQ_INTERRUPT;
    out->is_atom_bios = rdev->is_atom_bios;
    out->have_bios = rdev->bios != NULL;
    out->agp = (rdev->flags & RADEON_IS_AGP) != 0;
    out->family = rdev->family;
    out->flags = rdev->flags;
    out->resets = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    list_for_each_entry(f, &dev.files, link) out->clients++;
    out->vram_bytes = rdev->mc.real_vram_size;
    out->gtt_bytes = rdev->mc.gtt_size;
    ciuki_radeon_kms_platform_heap(&first, &end);
    out->heap_first = first;
    out->heap_end = end ? end : rdev->mc.real_vram_size;
    out->sclk_khz10 = rdev->clock.default_sclk;
    out->mclk_khz10 = rdev->clock.default_mclk;
    out->gart = gart_kind(rdev);
    out->frozen = dev.frozen;
    out->freezes = dev.freezes;
    out->thaws = dev.thaws;
    if (out->gart == RADEON_KMS_GART_AGP && rdev->agp) {
        out->agp_rate = (unsigned int)radeon_agpmode;
        out->agp_command = (unsigned int)rdev->agp->mode;
    }
    /* fx-radeonops final round: radeon_pm.c's state (word reads, as the
     * other counters here). */
    out->pm_method = rdev->pm.pm_method;
    out->pm_profile = rdev->pm.profile;
    out->pm_profile_index = rdev->pm.profile_index;
    out->power_states = rdev->pm.num_power_states;
    out->current_sclk = rdev->pm.current_sclk;
    out->current_mclk = rdev->pm.current_mclk;
    out->freeze_default_clocks = dev.freeze_default_clocks;
    out->stolen_base = dev.stolen_base;
    out->stolen_bytes = dev.stolen_bytes;
}

/* ---- device files (fx-radeonops final round) --------------------------------
 * The files a unit created for the PCI device (port.c's registry; radeon_pm.c
 * power_profile/power_method), read and written as kernfs does for a sysfs
 * attribute: fs/kernfs/file.c kernfs_fop_write_iter copies the text into a
 * NUL-terminated buffer, fs/sysfs/file.c sysfs_kf_write gives a non-empty
 * one to the store callback with its length; a read gives the show
 * callback a zeroed PAGE_SIZE page (sysfs_kf_seq_show) and keeps at most
 * PAGE_SIZE - 1 bytes of it. The caller serializes the entry with the
 * module's other requests (ciuki_radeon_kms.h); the callbacks take
 * radeon_pm.c's own locks (pm.mutex, mclk_lock, ring_lock) inside
 * linuxdrm_call, as an ioctl's handler does. */
struct device_file_args { const char *name; const char *store; size_t store_bytes; char *out; size_t out_bytes; };
static int device_file_call(void *arg)
{
    struct device_file_args *a = arg;
    struct device_attribute *attr =
        (struct device_attribute *)ciuki_radeon_kms_device_file_find(&dev.pdev.dev, a->name);
    ssize_t n;
    if (!attr) return -ENOENT;
    if (a->store) {
        if (!(attr->attr.mode & 0222) || !attr->store) return -EACCES;
        char *buf = kmalloc(a->store_bytes + 1, GFP_KERNEL);
        if (!buf) return -ENOMEM;
        memcpy(buf, a->store, a->store_bytes);
        buf[a->store_bytes] = '\0';
        n = a->store_bytes ? attr->store(&dev.pdev.dev, attr, buf, a->store_bytes) : 0;
        kfree(buf);
        return n < 0 ? (int)n : 0;
    }
    if (!(attr->attr.mode & 0444) || !attr->show) return -EACCES;
    char *page = (char *)get_zeroed_page(GFP_KERNEL);
    if (!page) return -ENOMEM;
    n = attr->show(&dev.pdev.dev, attr, page);
    /* fs/sysfs/file.c sysfs_kf_seq_show: a count of a page or more is
     * reported and cut to PAGE_SIZE - 1 ("try to struggle along"). */
    if (n >= (ssize_t)PAGE_SIZE) {
        pr_warn("fill_read_buffer: %s returned bad count\n", attr->attr.name);
        n = PAGE_SIZE - 1;
    }
    if (n >= 0 && (size_t)n >= a->out_bytes) n = -ENOSPC;
    if (n >= 0) { memcpy(a->out, page, (size_t)n); a->out[n] = '\0'; }
    free_page((unsigned long)page);
    return (int)n;
}
int radeon_kms_device_file(const char *name, const char *store, char *out, size_t out_bytes)
{
    struct device_file_args a = { .name = name, .store = store, .out = out, .out_bytes = out_bytes };
    if (!name || (!store && (!out || !out_bytes))) return -EINVAL;
    if (store) {
        a.store_bytes = strnlen(store, PAGE_SIZE);
        if (a.store_bytes >= PAGE_SIZE) return -E2BIG;
    }
    if (!dev.ld || !dev.rdev || dev.quarantined || dev.lost) return -ENODEV;
    if (dev.frozen) return -EAGAIN;
    int r = linuxdrm_call(device_file_call, &a);
    check_layer();
    return dev.quarantined ? -ENODEV : r;
}

void radeon_kms_poll(void)
{
    if (!dev.ld || dev.frozen) return;   /* c22: interrupts are off and the firmware has the device */
    (void)linuxdrm_poll(dev.ld);
    check_layer();
}

struct linuxdrm_device *radeon_kms_layer_device(void) { return dev.ld; }

/* radeon_fence_wait_empty; a lockup takes radeon_gem_handle_lockup's path
 * (radeon_gem.c: -EDEADLK -> radeon_gpu_reset -> -EAGAIN). */
static int idle_call(void *arg)
{
    struct radeon_device *rdev = arg;
    int r = radeon_fence_wait_empty(rdev, RADEON_RING_TYPE_GFX_INDEX);
    if (r == -EDEADLK) {
        r = ciuki_radeon_kms_gpu_reset(rdev);
        if (!r) r = -EAGAIN;
    }
    return r;
}

int radeon_kms_idle(void)
{
    int r = -EIO;
    if (!dev.ld || !dev.rdev) return 0;
    if (dev.quarantined) return -ENODEV;
    if (dev.frozen) return 0;   /* c22: the freeze waited for (or forced) every fence */
    /* After a successful reset the restored ring runs again: wait again.
     * Every pass with a reset counts against the limit, so the loop ends. */
    for (unsigned int pass = 0; pass <= dev.params.reset_limit + 1; pass++) {
        unsigned int before = (unsigned int)atomic_read(&dev.rdev->gpu_reset_counter);
        r = linuxdrm_call(idle_call, dev.rdev);
        check_layer();
        if (reset_policy(before, r)) return -ENODEV;
        if (r != -EAGAIN) return r;
        if ((unsigned int)atomic_read(&dev.rdev->gpu_reset_counter) == before) return -EIO;
    }
    return r;
}

/* Round 5 (review finding 1): the upstream CP stop and restart of r300's
 * suspend/resume (r300.c r300_suspend -> r100_cp_disable; r300_resume ->
 * r300_startup -> r100_cp_init(rdev, 1024 * 1024)).
 * Round 6 (directive item 3): on the families radeon_asic_init binds to
 * r420_asic (CHIP_R420, CHIP_R423, CHIP_RV410; radeon_asic.c 2356-2365) the
 * upstream pair is r420's: r420_suspend runs r420_cp_errata_fini (the
 * DSTCACHE finish that catches the RESYNC, the resync scratch register
 * freed) before r100_cp_disable (r420.c 339-343), and r420_startup queues
 * the RESYNC with r420_cp_errata_init right after r100_cp_init (r420.c
 * 287-292). Without them every restart after the load ran without the
 * errata RESYNC the R420/RV410 CP needs while the 2D engine is busy.
 * Round 6 (found by the R4xx session tests): the pair also carries the
 * write-back page. Suspend disables it (radeon_wb_disable: r300.c 1473,
 * r420.c 344) and resume re-initialises it before the CP (radeon_wb_init,
 * which clears the page: radeon_device.c 494; r300.c 1402, r420.c 267),
 * then restores the fence location (radeon_fence_driver_start_ring rewrites
 * last_seq and re-takes its scratch register: radeon_fence.c 816-853;
 * r300.c 1406, r420.c 273). Without the clear, the CP's write-back copy of
 * the ring's read pointer keeps the previous session's value after
 * r100_cp_init forces the hardware pointer to 0 (r100.c 1188-1192; the CP
 * refreshes the copy per fetched block, 1151-1153), radeon_ring_free_size
 * reads it (r100_gfx_get_rptr, r100.c 1072-1083) and the third restart of
 * an RV350 could not lock the ring. GART and the interrupt handler stay up
 * between sessions (upstream's suspend also disables them: the device
 * sleeps there, not here). */
void ciuki_radeon_kms_r420_cp_errata_init(struct radeon_device *rdev);
void ciuki_radeon_kms_r420_cp_errata_fini(struct radeon_device *rdev);

static bool r420_family(const struct radeon_device *rdev)
{
    return rdev->family == CHIP_R420 || rdev->family == CHIP_R423 || rdev->family == CHIP_RV410;
}

static int park_call(void *arg)
{
    struct radeon_device *rdev = arg;
    if (r420_family(rdev)) ciuki_radeon_kms_r420_cp_errata_fini(rdev);
    r100_cp_disable(rdev);
    radeon_wb_disable(rdev);
    return 0;
}

static int unpark_call(void *arg)
{
    struct radeon_device *rdev = arg;
    int r = radeon_wb_init(rdev);
    if (!r) r = radeon_fence_driver_start_ring(rdev, RADEON_RING_TYPE_GFX_INDEX);
    if (!r) r = r100_cp_init(rdev, 1024 * 1024);
    if (!r && r420_family(rdev)) ciuki_radeon_kms_r420_cp_errata_init(rdev);
    return r;
}

/* The LOST teardown's stop: r100_cp_disable alone (no ring traffic on a
 * device that may be unreachable; the module is unloaded next). */
static int halt_call(void *arg)
{
    r100_cp_disable(arg);
    return 0;
}

int radeon_kms_cp_park(void)
{
    struct radeon_device *rdev = dev.rdev;
    int r;
    if (!dev.ld || !rdev || dev.parked || !rdev->accel_working) return 0;
    if (dev.quarantined) return -ENODEV;
    r = radeon_kms_idle();
    if (r) return r;
    r = linuxdrm_call(park_call, rdev);
    check_layer();
    if (dev.quarantined) return -ENODEV;
    if (r) return r;
    dev.parked = true;
    return 0;
}

int radeon_kms_cp_unpark(void)
{
    struct radeon_device *rdev = dev.rdev;
    int r;
    if (!dev.ld || !rdev || !dev.parked) return 0;
    if (dev.quarantined) return -ENODEV;
    /* CP_CSQ_CNTL is written before the ring test: from here the CP may
     * run, whatever the answer. */
    dev.parked = false;
    r = linuxdrm_call(unpark_call, rdev);
    check_layer();
    if (dev.quarantined) return -ENODEV;
    return r;
}

int radeon_kms_cp_parked(void) { return dev.parked; }

/* Round 5 (review finding 3): the LOST teardown's CP stop, r100_cp_disable
 * whatever the module's state (no idle wait first: the owner proves the
 * stop by reading CP_CSQ_CNTL back). */
void radeon_kms_cp_halt(void)
{
    if (!dev.ld || !dev.rdev) return;
    (void)linuxdrm_call(halt_call, dev.rdev);
    dev.parked = true;
}

/* Round 5 (review finding 3): once bus mastering is proved off the CP can
 * reach no memory, so its outstanding fences are complete in effect: the
 * upstream radeon_fence_driver_force_completion (what radeon_gpu_reset and
 * radeon_fence_driver_fini do when a ring cannot finish), then
 * radeon_fence_process signals their dma-fences, while the write-back page
 * still holds the fence values (r300_fini frees it before
 * radeon_fence_driver_fini). Objects a client released with a pending fence
 * are then freed by the unload. With the fences in scratch registers (AGP
 * boards: radeon_wb_init disables write-back) and the mapping lost, the
 * write cannot reach the device: those objects stay (design 13.4). */
static int force_call(void *arg)
{
    struct radeon_device *rdev = arg;
    radeon_fence_driver_force_completion(rdev, RADEON_RING_TYPE_GFX_INDEX);
    radeon_fence_process(rdev, RADEON_RING_TYPE_GFX_INDEX);
    return 0;
}

void radeon_kms_fences_complete(void)
{
    if (!dev.ld || !dev.rdev) return;
    (void)linuxdrm_call(force_call, dev.rdev);
}

/* ---- fx-r300 c22: the firmware hand-back with the module kept loaded ------
 * (ciuki_radeon_kms.h; design 21.35). The upstream PM pair of a device that
 * stays powered (radeon_drv.c 404-414, radeon_device.c 1543-1765): the
 * freeze ends with the CP, write-back, interrupts and GART off and VRAM
 * empty except pinned kernel objects; the thaw re-posts the chip from its
 * BIOS tables and restarts it, then forces every CRTC's mode again. */
/* fx-radeonops round after the final round, lead decision 2 (2026-12-19):
 * the chip goes back to the firmware at the default power state, a known
 * VBE state, whatever profile or method the user chose. Upstream's freeze
 * would hand it over at the display-off state of the choice: its DPMS OFF
 * runs radeon_pm_compute_clocks, which takes the profile's dpms_off state
 * (index 0, the battery state of a COMBIOS PowerPlay board,
 * r100_pm_init_profile) or DYNPM_STATE_MINIMUM. Before the upstream freeze
 * the glue selects the default profile with the upstream entry points, as
 * radeon_pm_fini_old does at unload (radeon_pm.c 1639-1653): profile
 * DEFAULT, then radeon_pm_compute_clocks (update_profile + set_clocks); a
 * dynpm board first goes through radeon_set_pm_method("profile"), the
 * upstream store that disables dynpm and cancels its work. The freeze's
 * DPMS OFF then keeps the default state (DEFAULT_IDX's dpms_off state is
 * the default one). Afterwards the user's choice is written back without
 * touching the chip: radeon_pm_resume_old (thaw) restarts from the default
 * state and radeon_pm_compute_clocks applies the choice again; a dynpm
 * board that was ACTIVE is left SUSPENDED, as radeon_pm_suspend_old would
 * have left it, so the thaw re-arms its idle work, and one in MINIMUM (no
 * CRTC on) keeps the default clocks until a CRTC turns on, as after
 * Linux's own freeze. Single-state boards: nothing to do
 * (radeon_pm_compute_clocks_old returns at once). */
struct freeze_pm { bool saved; int method, profile, dynpm_state; };
static void freeze_pm_default(struct radeon_device *rdev, struct freeze_pm *s)
{
    s->saved = false;
    if (rdev->pm.num_power_states < 2 || rdev->pm.pm_method == PM_METHOD_DPM) return;
    mutex_lock(&rdev->pm.mutex);
    s->method = rdev->pm.pm_method;
    s->profile = rdev->pm.profile;
    s->dynpm_state = rdev->pm.dynpm_state;
    rdev->pm.profile = PM_PROFILE_DEFAULT;
    mutex_unlock(&rdev->pm.mutex);
    s->saved = true;
    if (s->method == PM_METHOD_DYNPM) {
        struct device_attribute *attr =
            (struct device_attribute *)ciuki_radeon_kms_device_file_find(&dev.pdev.dev, "power_method");
        if (attr && attr->store) { (void)attr->store(&dev.pdev.dev, attr, "profile", 7); return; }
    }
    radeon_pm_compute_clocks(rdev);
}
static void freeze_pm_restore(struct radeon_device *rdev, const struct freeze_pm *s)
{
    if (!s->saved) return;
    mutex_lock(&rdev->pm.mutex);
    rdev->pm.profile = s->profile;
    if (s->method == PM_METHOD_DYNPM) {
        rdev->pm.pm_method = PM_METHOD_DYNPM;
        rdev->pm.dynpm_state = s->dynpm_state == DYNPM_STATE_ACTIVE ? DYNPM_STATE_SUSPENDED : s->dynpm_state;
        rdev->pm.dynpm_planned_action = DYNPM_ACTION_NONE;
    }
    mutex_unlock(&rdev->pm.mutex);
}
static int freeze_call(void *arg)
{
    struct radeon_device *rdev = arg;
    struct freeze_pm s;
    freeze_pm_default(rdev, &s);
    int r = radeon_pmops_freeze(&dev.pdev.dev);
    freeze_pm_restore(rdev, &s);
    if (s.saved && !r) dev.freeze_default_clocks++;
    return r;
}
static int thaw_call(void *arg) { (void)arg; return radeon_pmops_thaw(&dev.pdev.dev); }

int radeon_kms_freeze(void)
{
    struct radeon_device *rdev = dev.rdev;
    int r;
    if (!dev.ld || !rdev || !dev.params.kms_provider) return -ENODEV;
    if (dev.frozen) return 0;
    if (dev.quarantined) return -ENODEV;
    if (radeon_kms_front_live()) return -EBUSY;
    /* Requests are serialized with this call by the owner; the gate holds
     * from here, so none starts against a half-suspended device. */
    dev.frozen = true;
    r = linuxdrm_call(freeze_call, rdev);
    check_layer();
    if (dev.quarantined) return -ENODEV;
    if (r) {
        /* radeon_suspend_kms has no failing step for a powered device; an
         * error from the layer leaves the state unknown: thaw it again. */
        (void)linuxdrm_call(thaw_call, rdev);
        check_layer();
        dev.frozen = false;
        return dev.quarantined ? -ENODEV : r;
    }
    /* D9: the VGA BIOS's scratch words for the firmware; the module's own
     * were saved by radeon_save_bios_scratch_regs for the thaw. */
    if (dev.bios_scratch_saved) write_bios_scratch();
    /* While frozen the register window goes back to the firmware mode's 2D
     * owner (the worker releases BAR2 at the restore, as c19 did): the
     * interrupt action is disabled so a shared line never runs the handler
     * against registers the module no longer holds. A listed CiukiOS
     * difference: Linux's freeze keeps the handler, whose registers stay
     * the driver's (r100_irq_disable already masked the chip's sources). */
    if (rdev->irq.installed && !dev.irq_off) { disable_irq(rdev->pdev->irq); dev.irq_off = true; }
    dev.freezes++;
    return 0;
}

int radeon_kms_thaw(void)
{
    struct radeon_device *rdev = dev.rdev;
    int r;
    if (!dev.ld || !rdev) return -ENODEV;
    if (!dev.frozen) return 0;
    if (dev.quarantined) return -ENODEV;
    if (dev.irq_off) { enable_irq(rdev->pdev->irq); dev.irq_off = false; }
    r = linuxdrm_call(thaw_call, rdev);
    check_layer();
    dev.frozen = false;
    if (dev.quarantined) return -ENODEV;
    if (r) { quarantine("thaw failed"); return -EIO; }
    /* radeon_ib_ring_tests clears accel_working when the re-posted CP
     * fails its tests (radeon_ib.c); ATI's EXA needs the CS. */
    if (!rdev->accel_working || !rdev->ring[RADEON_RING_TYPE_GFX_INDEX].ready) {
        quarantine("thaw without acceleration");
        return -EIO;
    }
    dev.thaws++;
    return 0;
}

int radeon_kms_frozen(void) { return dev.frozen; }

void radeon_kms_lost(void)
{
    struct radeon_device *rdev = dev.rdev;
    if (dev.lost) return;
    dev.lost = true;
    /* kernel/irq/manage.c disable_irq_nosync, legal inside the handler: the
     * layer's action is no longer dispatchable (irq.c dispatchable()). */
    if (rdev && rdev->irq.installed) disable_irq_nosync(rdev->pdev->irq);
    /* Every later request is refused (GEM_CLOSE still releases); the owner
     * already knows, so no fault report. */
    if (!dev.quarantined) dev.quarantined = "device lost";
    if (dev.ld) (void)linuxdrm_quarantine_by_owner(dev.ld, dev.quarantined);
}

/* ---- clients ------------------------------------------------------------------- */
static int open_minor(void *client, int render, struct radeon_kms_file **out);
int radeon_kms_open(void *client, struct radeon_kms_file **out) { return open_minor(client, 1, out); }
/* Round 7: a client of the primary minor, as the layer's adapter opens the
 * CiukiOS clients (linuxdrm_open with render 0): the first is the DRM
 * master and authenticated (drm_master_open), so it may DRM_IOCTL_GEM_OPEN
 * the scanout object's name. */
int radeon_kms_open_primary(void *client, struct radeon_kms_file **out) { return open_minor(client, 0, out); }

static int open_minor(void *client, int render, struct radeon_kms_file **out)
{
    struct radeon_kms_file *f;
    int r;
    *out = NULL;
    if (!dev.ld || !dev.rdev) return -ENODEV;
    if (dev.quarantined) return -ENODEV;
    f = kzalloc(sizeof(*f), GFP_KERNEL);
    if (!f) return -ENOMEM;
    f->client = client;
    dev.opened = NULL;
    r = linuxdrm_open(dev.ld, 0, render, &f->lf);
    check_layer();
    if (r || !dev.opened) {
        if (!r) linuxdrm_close(f->lf);
        kfree(f);
        return r ? r : -EIO;
    }
    f->drm = dev.opened;
    list_add_tail(&f->link, &dev.files);
    *out = f;
    return 0;
}

static void *client_of(struct drm_file *file_priv)
{
    struct radeon_kms_file *f;
    list_for_each_entry(f, &dev.files, link) if (f->drm == file_priv) return f->client;
    return NULL;   /* a client of the CiukiOS adapter: the owner's current lease */
}

static void revoke_file(struct radeon_kms_file *f);

/* drm_release: postclose, GEM handles (the layer's drm_file_free). */
void radeon_kms_close(struct radeon_kms_file *f)
{
    if (!f) return;
    revoke_file(f);
    if (linuxdrm_close(f->lf)) {
        /* An unwound release keeps the file (linuxdrm.h); the device is
         * quarantined and keeps its resources. */
        check_layer();
    }
    list_del(&f->link);
    kfree(f);
}

/* One ioctl of a client: the argument at the caller's address arg is
 * copied once (as the CiukiOS transport does, render3d_transport.c
 * direct_control), the layer runs it (linuxdrm_ioctl: the driver's
 * unlocked_ioctl), and the bytes upstream drm_ioctl copied back go back to
 * the caller. Every other user pointer is read by the module's own
 * copy_from_user through the platform's copies. */
long radeon_kms_ioctl(struct radeon_kms_file *f, unsigned int cmd, unsigned long arg)
{
    static const struct linuxdrm_user user = {NULL, ciuki_radeon_kms_user_read, ciuki_radeon_kms_user_write};
    u32 bytes = _IOC_SIZE(cmd), out;
    void *k = NULL;
    long r;
    if (!dev.ld || !f) return -ENODEV;
    if (bytes > 4096) return -EINVAL;   /* CIUKI_DRM_IOCTL_ARGUMENT_MAX */
    if (bytes) {
        k = kzalloc(bytes, GFP_KERNEL);
        if (!k) return -ENOMEM;
        if (ciuki_radeon_kms_user_read(NULL, k, (linuxdrm_u64)arg, bytes)) { kfree(k); return -EFAULT; }
    }
    r = linuxdrm_ioctl(f->lf, cmd, k, bytes, (linuxdrm_u64)arg, &user);
    out = linuxdrm_ioctl_out(dev.ld, cmd, bytes);
    if (out && ciuki_radeon_kms_user_write(NULL, (linuxdrm_u64)arg, k, out)) r = -EFAULT;
    kfree(k);
    check_layer();
    return r;
}

/* ---- decision D3: CPU mappings ---------------------------------------------
 * A mapping is a Linux vma the glue keeps for the client (the process's
 * vma on Linux): the object's own mmap path set it up and holds the object
 * (ttm_bo_mmap_obj's reference, dropped by vm_ops->close). Its page frames
 * come from the object's fault handler through the layer's collector
 * (linuxdrm port.h ldrm_set_fault_sink, gpu-platform-complete.md 12.7). */
struct ldrm_fault_sink { int (*insert)(struct ldrm_fault_sink *, unsigned long addr, unsigned long pfn, int caching); };
void ldrm_set_fault_sink(struct ldrm_fault_sink *);

#define MAPS_MAX 256u /* live mappings for all clients; bounded */
#define MAP_BASE 0x40000000UL /* the vma's addresses: a page index space, not a process address */
static struct map {
    struct drm_file *file;
    void *client;
    struct drm_gem_object *obj;
    u64 offset;
    u32 pages;
    struct vm_area_struct vma;
} maps[MAPS_MAX];

static unsigned int maps_live(void)
{
    unsigned int n = 0;
    for (unsigned i = 0; i < MAPS_MAX; i++) n += maps[i].file != NULL;
    return n;
}

static void map_drop(struct map *m)
{
    struct vm_area_struct vma = m->vma;
    memset(m, 0, sizeof(*m));
    if (vma.vm_ops && vma.vm_ops->close) vma.vm_ops->close(&vma);   /* ttm_bo_vm_close: ttm_bo_put */
}

/* Close every mapping of an object (GEM_CLOSE) or of a client (obj NULL):
 * the client's frames are revoked first through the layer
 * (drm_vma_node_unmap -> unmap_mapping_range -> the platform's unmap), as
 * Linux zaps the PTEs of a range, then the vma goes. Objects are never
 * shared between clients (no flink, no PRIME), so the object's range is
 * this client's alone. */
static void revoke(struct drm_gem_object *obj, struct drm_file *file)
{
    for (unsigned i = 0; i < MAPS_MAX; i++) {
        if (!maps[i].file) continue;
        if (obj && maps[i].obj != obj) continue;
        if (file && maps[i].file != file) continue;
        drm_vma_node_unmap(&maps[i].obj->vma_node, dev.ddev->anon_inode->i_mapping);
        map_drop(&maps[i]);
    }
}

static int revoke_call(void *arg)
{
    revoke(NULL, arg);
    return 0;
}

static void revoke_file(struct radeon_kms_file *f)
{
    (void)linuxdrm_call(revoke_call, f->drm);
}

struct sink {
    struct ldrm_fault_sink base;
    unsigned long *pfn;
    u32 pages;
    int caching, refused;
};

/* The collector: one frame per page of the mapping. Decision D3 (gpuplat
 * D2): only frames of system/TT pages are mapped into a client, never a
 * BAR frame (aperture or registers). */
static int sink_insert(struct ldrm_fault_sink *base, unsigned long addr, unsigned long pfn, int caching)
{
    struct sink *k = container_of(base, struct sink, base);
    u64 aper_base, aper_bytes, reg_base, phys = (u64)pfn << PAGE_SHIFT;
    void *reg_window;
    unsigned long page = (addr - MAP_BASE) >> PAGE_SHIFT;
    (void)ciuki_radeon_kms_platform_windows(&aper_base, &aper_bytes, &reg_window, &reg_base);
    if ((aper_bytes && phys >= aper_base && phys - aper_base < aper_bytes) ||
        (phys >= reg_base && phys - reg_base < 0x10000)) { k->refused++; return -EFAULT; }
    if (page >= k->pages) return -EFAULT;
    k->pfn[page] = pfn;
    k->caching = caching;
    return 0;
}

/* Decision D3: a VRAM object moves to GTT before its pages are handed out
 * (the placement radeon_bo_fault_reserve_notify falls back to when
 * CPU-visible VRAM cannot take it); a pinned one (scanout class) is refused. */
static int to_gtt(struct radeon_bo *rbo)
{
    struct ttm_operation_ctx ctx = {.interruptible = false, .no_wait_gpu = false};
    int r;
    if (rbo->tbo.resource->mem_type != TTM_PL_VRAM) return 0;
    r = radeon_bo_reserve(rbo, true);
    if (r) return r;
    if (rbo->tbo.resource->mem_type == TTM_PL_VRAM) {
        if (rbo->tbo.pin_count) r = -EBUSY;
        else {
            radeon_ttm_placement_from_domain(rbo, RADEON_GEM_DOMAIN_GTT);
            r = ttm_bo_validate(&rbo->tbo, &rbo->placement, &ctx);
        }
    }
    radeon_bo_unreserve(rbo);
    return r;
}

/* Fault pages [from, to) of a mapping through vm_ops->fault (radeon_gem_fault,
 * which prefaults up to TTM_BO_VM_NUM_PREFAULT pages per call). */
static int fault_pages(struct map *m, struct sink *k, u32 from, u32 to)
{
    for (u32 p = from; p < to; p++) {
        if (k->pfn[p] != ~0UL) continue;            /* prefaulted */
        struct vm_fault vmf = {.vma = &m->vma, .address = MAP_BASE + ((unsigned long)p << PAGE_SHIFT),
                               .flags = FAULT_FLAG_WRITE};
        ldrm_set_fault_sink(&k->base);
        vm_fault_t f = m->vma.vm_ops->fault(&vmf);
        ldrm_set_fault_sink(NULL);
        if (f != VM_FAULT_NOPAGE || k->pfn[p] == ~0UL) return k->refused ? -EFAULT : -EIO;
    }
    return 0;
}

struct map_call {
    struct radeon_kms_file *f;
    u64 offset, bytes;
    unsigned long *pfn;
    u32 capacity, page;
    struct radeon_kms_mapping *out;
};

static int map_call(void *arg)
{
    struct map_call *c = arg;
    struct drm_vma_offset_manager *mgr = dev.ddev->vma_offset_manager;
    struct drm_vma_offset_node *node;
    struct drm_gem_object *obj = NULL;
    struct radeon_bo *rbo;
    u64 pages = (c->bytes + PAGE_SIZE - 1) >> PAGE_SHIFT;
    unsigned int i;
    int r;
    if (pages > c->capacity) return -ENOSPC;
    /* drm_gem_mmap's lookup (drm_gem.c 1105-1130): the node that contains
     * the range, a live object, a client allowed to map it. */
    drm_vma_offset_lock_lookup(mgr);
    node = drm_vma_offset_exact_lookup_locked(mgr, c->offset >> PAGE_SHIFT, (unsigned long)pages);
    if (node) {
        obj = container_of(node, struct drm_gem_object, vma_node);
        if (!kref_get_unless_zero(&obj->refcount)) obj = NULL;
    }
    drm_vma_offset_unlock_lookup(mgr);
    if (!obj) return -EINVAL;
    if (!drm_vma_node_is_allowed(node, c->f->drm)) { drm_gem_object_put(obj); return -EACCES; }
    rbo = gem_to_radeon_bo(obj);
    for (i = 0; i < MAPS_MAX && maps[i].file; i++) {}
    r = i == MAPS_MAX ? -ENOSPC : to_gtt(rbo);
    if (!r) {
        struct map *m = &maps[i];
        struct sink k = {.base = {sink_insert}, .pfn = c->pfn, .pages = (u32)pages};
        m->vma = (struct vm_area_struct){
            .vm_start = MAP_BASE, .vm_end = MAP_BASE + ((unsigned long)pages << PAGE_SHIFT),
            .vm_flags = VM_READ | VM_WRITE | VM_SHARED | VM_MAYREAD | VM_MAYWRITE | VM_MAYSHARE,
            .vm_pgoff = (unsigned long)(c->offset >> PAGE_SHIFT)};
        m->vma.vm_page_prot = vm_get_page_prot(m->vma.vm_flags);
        /* drm_gem_mmap -> drm_gem_mmap_obj (vm_ops, the object's mmap:
         * radeon_gem_object_mmap -> drm_gem_ttm_mmap -> ttm_bo_mmap_obj). */
        r = drm_gem_mmap_obj(obj, obj->size, &m->vma);
        if (!r) {
            m->file = c->f->drm;
            m->client = c->f->client;
            m->obj = obj;
            m->offset = c->offset;
            m->pages = (u32)pages;
            for (u32 p = 0; p < pages; p++) c->pfn[p] = ~0UL;
            r = fault_pages(m, &k, 0, (u32)pages);
            if (r) map_drop(m);
            else {
                c->out->pages = (unsigned int)pages;
                c->out->caching = k.caching;
                c->out->writable = !radeon_ttm_tt_is_readonly(dev.rdev, rbo->tbo.ttm);
            }
        } else {
            memset(m, 0, sizeof(*m));
        }
    }
    drm_gem_object_put(obj);
    return r;
}

int radeon_kms_map(struct radeon_kms_file *f, unsigned long long offset, unsigned long long bytes,
                   unsigned long *pfn, unsigned int capacity, struct radeon_kms_mapping *out)
{
    struct map_call c = {f, offset, bytes, pfn, capacity, 0, out};
    int r;
    memset(out, 0, sizeof(*out));
    if (!dev.ld || !f || dev.quarantined) return -ENODEV;
    if (!bytes || (offset & ~PAGE_MASK) || !pfn) return -EINVAL;
    r = linuxdrm_call(map_call, &c);
    check_layer();
    return r;
}

/* After a revoke (the layer's unmap of the object's range: a TTM move or
 * eviction), the client's access faults again: this page's frame. */
static int fault_call(void *arg)
{
    struct map_call *c = arg;
    for (unsigned i = 0; i < MAPS_MAX; i++) {
        struct map *m = &maps[i];
        if (m->file != c->f->drm || m->offset != c->offset) continue;
        if (c->page >= m->pages) return -EINVAL;
        int r = to_gtt(gem_to_radeon_bo(m->obj));
        if (r) return r;
        /* The sink indexes by page; the fault handler may prefault
         * neighbours, which land in their own slots. */
        unsigned long *all = kmalloc_array(m->pages, sizeof(*all), GFP_KERNEL);
        if (!all) return -ENOMEM;
        for (u32 p = 0; p < m->pages; p++) all[p] = p == c->page ? ~0UL : 0;
        struct sink k = {.base = {sink_insert}, .pfn = all, .pages = m->pages};
        r = fault_pages(m, &k, c->page, c->page + 1);
        if (!r) *c->pfn = all[c->page];
        kfree(all);
        return r;
    }
    return -EINVAL;
}

int radeon_kms_fault(struct radeon_kms_file *f, unsigned long long offset, unsigned int page, unsigned long *pfn)
{
    struct radeon_kms_mapping unused;
    struct map_call c = {f, offset, 0, pfn, 1, page, &unused};
    int r;
    if (!dev.ld || !f || dev.quarantined) return -ENODEV;
    r = linuxdrm_call(fault_call, &c);
    check_layer();
    return r;
}

struct unmap_call { struct drm_file *file; u64 offset; };
static int unmap_call(void *arg)
{
    struct unmap_call *c = arg;
    for (unsigned i = 0; i < MAPS_MAX; i++)
        if (maps[i].file == c->file && maps[i].offset == c->offset) { map_drop(&maps[i]); return 0; }
    return -EINVAL;
}

int radeon_kms_unmap(struct radeon_kms_file *f, unsigned long long offset)
{
    struct unmap_call c;
    if (!f) return -EINVAL;
    c.file = f->drm;
    c.offset = offset;
    return linuxdrm_call(unmap_call, &c);
}

/* For the host harness: a client's drm_file and the device record. */
struct drm_file *ciuki_radeon_kms_file_drm(struct radeon_kms_file *f);
struct drm_file *ciuki_radeon_kms_file_drm(struct radeon_kms_file *f) { return f->drm; }
struct radeon_device *ciuki_radeon_kms_rdev(void);
struct radeon_device *ciuki_radeon_kms_rdev(void) { return dev.rdev; }
