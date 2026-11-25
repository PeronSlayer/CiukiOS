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
 *    by radeon_driver_load_kms/_unload_kms without the display, ACPI and
 *    runtime-PM parts (decision D4), .open wrapped to learn the client's
 *    drm_file, .lastclose dropped (fbdev is not built), and .fops a copy of
 *    radeon_driver_kms_fops whose unlocked_ioctl wraps radeon_drm_ioctl
 *    with the GEM_USERPTR refusal, the decision D7 reset policy, the D3
 *    revoke at GEM_CLOSE and the private PRESENT request;
 *  - clients open the render minor (DRIVER_RENDER): every ioctl the Mesa
 *    winsys uses is DRM_RENDER_ALLOW, and a second primary client would
 *    not be authenticated (no X server issues drmAuthMagic);
 *  - the VRAM outside the owner's heap is held by pinned kernel objects
 *    created when radeon_ttm_init creates the VRAM range manager
 *    (ciuki_radeon_kms_range_man_init, build.py UNIT_DEFINES);
 *  - the CPU mapping of decision D3 (radeon_kms_map/_fault/_unmap). */
#include "radeon_drv.c"
#include "radeon_kms.h"
#include "radeon_asic.h"   /* round 5: r100_cp_disable, r100_cp_init (the CP between sessions) */
#include <drm/ttm/ttm_range_manager.h>
#include "linuxdrm.h"
#include "ciuki_radeon_kms.h"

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
    u64 presents;
    bool parked;                      /* round 5: the CP stopped between 3D sessions (r100_cp_disable) */
    bool lost;                        /* round 5: the owner lost the device (radeon_kms_lost) */
    struct linuxdrm_module module;
} dev;

void ciuki_radeon_kms_platform_heap(u64 *first, u64 *end);
void *ciuki_radeon_kms_platform_windows(u64 *aperture_base, u64 *aperture_bytes, void **register_window,
                                        u64 *register_base);
int ciuki_radeon_kms_platform_present(void *client, const struct radeon_kms_image *image);
int ciuki_radeon_kms_platform_engine(int begin);
const struct linuxdrm_platform *ciuki_radeon_kms_services(void);
u32 ciuki_radeon_kms_reg_read(u32 reg);
void ciuki_radeon_kms_reg_write(u32 reg, u32 value);
void ciuki_radeon_kms_fault(const char *what, const char *file, int line_no);
int ciuki_radeon_kms_user_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes);
int ciuki_radeon_kms_user_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes);

void radeon_kms_default_params(struct radeon_kms_params *out)
{
    out->gartsize_mib = RADEON_KMS_GARTSIZE_DEFAULT;
    out->lockup_timeout_ms = RADEON_KMS_LOCKUP_TIMEOUT_DEFAULT;
    out->reset_limit = RADEON_KMS_RESET_LIMIT_DEFAULT;
    out->tt_pool_bytes = RADEON_KMS_TT_POOL_DEFAULT;
    out->agpmode = -1;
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

/* ---- the driver record (copies of radeon_drv.c's, see header) ------------ */
static void restore_bios_scratch(void)
{
    if (!dev.bios_scratch_saved) return;
    for (int i = 0; i < 8; i++) ciuki_radeon_kms_reg_write(0x10 + 4 * (u32)i, dev.bios_scratch[i]);
    dev.bios_scratch_saved = false;
}

/* radeon_driver_unload_kms (radeon_kms.c 62-90) without radeon_acpi_fini,
 * radeon_modeset_fini and the PX hooks (decision D4). */
static void ciuki_radeon_driver_unload_kms(struct drm_device *ddev)
{
    struct radeon_device *rdev = ddev->dev_private;
    if (!rdev) return;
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

/* radeon_driver_load_kms (radeon_kms.c 105-190) without radeon_modeset_init,
 * radeon_acpi_init and the PX/runtime-PM part (decision D4). */
static int ciuki_radeon_driver_load_kms(struct drm_device *ddev, unsigned long flags)
{
    struct pci_dev *pdev = to_pci_dev(ddev->dev);
    struct radeon_device *rdev;
    int r;
    rdev = kzalloc(sizeof(struct radeon_device), GFP_KERNEL);
    if (rdev == NULL) return -ENOMEM;
    ddev->dev_private = (void *)rdev;
    dev.rdev = rdev;
    /* The mode configuration as radeon_modeset_init begins it
     * (radeon_display.c 1582-1583: drm_mode_config_init,
     * mode_config_initialized),
     * with no mode object (decision D4): radeon_gpu_reset (r100_hpd_fini/
     * _init) and the BIOS units walk its lists, and the layer's KMS object
     * core (drm_dev_register's drm_modeset_register_all, the mode locks of
     * drm_modeset_lock_all) runs on it (gpuplat round 6 merge; the round-5
     * list initialisation is replaced by the upstream call). */
    r = drm_mode_config_init(ddev);
    if (r) {
        kfree(rdev);
        ddev->dev_private = NULL;
        dev.rdev = NULL;
        return r;
    }
    rdev->mode_info.mode_config_initialized = true;
    /* The AGP head (upstream lines; round 4: CONFIG_AGP is the layer's, the
     * bridge is the platform's agpgart seam; radeon.agpmode=-1 still moves
     * the board to the PCI GART in radeon_device_init). */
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
    return r;
}

/* ---- decision D3: CPU mappings (declared here, used by the ioctl wrapper) -- */
static void revoke(struct drm_gem_object *obj, struct drm_file *file);

/* ---- PRESENT (gpu-platform-complete.md 4.8; sdk/gallium/cg_drm.h) ---------
 * The private request of the Gallium personality: _IOW('C', 3, struct
 * cg_drm_present), the same record and number, restated here (the kernel
 * glue includes no SDK header; the records move into abi.h with their
 * kernel transport, gpuplat N3). A client's linear colour buffer object is
 * shown on the display: its pending GPU writes are waited for (the fence of
 * the blit that filled it, bounded), then the display owner copies its rows
 * into the scanout (radeon_kms_platform.present). */
struct ciuki_radeon_present { u32 handle, offset, pitch, width, height, cpp; };
#define CIUKI_RADEON_IOCTL_PRESENT _IOW('C', 0x03, struct ciuki_radeon_present)
/* Round 5: fx-svga round 4 put the record in abi.h (struct ciuki_drm_present,
 * CIUKI_DRM_IOCTL_PRESENT 0x40184303u, six u32), which the layer's adapter
 * routes here when the owner has no present_bo hook (radeon2d/kms_owner.c). */
_Static_assert(CIUKI_RADEON_IOCTL_PRESENT == 0x40184303u && sizeof(struct ciuki_radeon_present) == 24,
               "the PRESENT request of abi.h (CIUKI_DRM_IOCTL_PRESENT)");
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

struct present_src {
    struct radeon_bo *bo;
    u32 offset, pitch, row_bytes;
    u8 *vram;                          /* the object in the aperture (VRAM), else NULL */
};

/* Row y of the object: bytes [offset + y * pitch, + row_bytes), through the
 * object's own pages (TT/system: ttm->pages, which need not be contiguous)
 * or its aperture window (VRAM). The object is reserved for the call. */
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

static long present_ioctl(struct drm_file *file_priv, unsigned long arg)
{
    struct radeon_device *rdev = dev.rdev;
    struct ciuki_radeon_present p;
    struct drm_gem_object *obj;
    struct radeon_bo *rbo;
    long t;
    int r;
    if (copy_from_user(&p, (void __user *)arg, sizeof(p))) return -EFAULT;
    if ((p.cpp != 2 && p.cpp != 4) || !p.width || !p.height || p.width > 4096 || p.height > 4096 ||
        p.pitch < p.width * p.cpp) return -EINVAL;
    obj = drm_gem_object_lookup(file_priv, p.handle);
    if (!obj) return -ENOENT;
    rbo = gem_to_radeon_bo(obj);
    if ((u64)p.offset + (u64)p.pitch * (p.height - 1) + (u64)p.width * p.cpp > radeon_bo_size(rbo) ||
        (rbo->tiling_flags & (RADEON_TILING_MACRO | RADEON_TILING_MICRO | RADEON_TILING_MICRO_SQUARE))) {
        drm_gem_object_put(obj);
        return -EINVAL;
    }
    /* radeon_gem_wait_idle_ioctl's wait (radeon_gem.c 559-575) on the
     * writers only, bounded beyond the lockup detection (round 5); a lockup
     * takes the upstream reset path (radeon_gem_handle_lockup's -EDEADLK ->
     * radeon_gpu_reset -> -EAGAIN), the caller's reset_policy counts it. */
    t = dma_resv_wait_timeout(rbo->tbo.base.resv, DMA_RESV_USAGE_WRITE, false,
                              msecs_to_jiffies(max(dev.params.lockup_timeout_ms, 0) + PRESENT_WAIT_MARGIN_MS));
    if (t == 0 || t == -EDEADLK) { r = ciuki_radeon_kms_gpu_reset(rdev); if (!r) r = -EAGAIN; }
    else r = t < 0 ? (int)t : 0;
    if (!r) r = radeon_bo_reserve(rbo, false);
    if (!r) {
        u64 aper_base, aper_bytes, reg_base;
        void *reg_window;
        u8 *aperture = ciuki_radeon_kms_platform_windows(&aper_base, &aper_bytes, &reg_window, &reg_base);
        struct present_src src = {rbo, p.offset, p.pitch, p.width * p.cpp, NULL};
        struct radeon_kms_image image = {p.width, p.height, p.cpp, p.pitch, present_row, &src};
        if (rbo->tbo.resource->mem_type == TTM_PL_VRAM) {
            u64 at = (u64)rbo->tbo.resource->start << PAGE_SHIFT;
            if (!aperture || at + radeon_bo_size(rbo) > aper_bytes) r = -EINVAL;   /* not CPU-visible */
            else src.vram = aperture + at;
        }
        if (!r) r = ciuki_radeon_kms_platform_present(client_of(file_priv), &image);
        if (!r) dev.presents++;
        radeon_bo_unreserve(rbo);
    }
    drm_gem_object_put(obj);
    return r;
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
    /* A request of another type than DRM's own ('d'): the private PRESENT,
     * else -ENOTTY (drm_ioctl would index its table by the number alone;
     * the personality's MAP/UNMAP are the kernel transport's, cg_drm.h). */
    if (_IOC_TYPE(cmd) != DRM_IOCTL_BASE) {
        if (cmd != CIUKI_RADEON_IOCTL_PRESENT) return -ENOTTY;
        before = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
        r = present_ioctl(filp->private_data, arg);
        reset_policy(before, r);
        return r;
    }
    /* GEM_USERPTR needs an MMU notifier (CONFIG_MMU_NOTIFIER is not built):
     * refused before upstream would create a half-backed object. */
    if (cmd == DRM_IOCTL_RADEON_GEM_USERPTR) return -EOPNOTSUPP;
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
        reset_policy(before, r);
        e = ciuki_radeon_kms_platform_engine(0);
        if (e && !r) r = e;
        return r;
    }
    before = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    r = radeon_drm_ioctl(filp, cmd, arg);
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

static const char *const firmware[] = {"radeon/R300_cp.bin", "radeon/R420_cp.bin", NULL};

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
}

static int reserve_range(struct radeon_device *rdev, u64 start, u64 bytes, bool pin, struct radeon_bo **out)
{
    struct radeon_bo *bo = NULL;
    int r = radeon_bo_create(rdev, bytes, PAGE_SIZE, true, RADEON_GEM_DOMAIN_VRAM, 0, NULL, NULL, &bo);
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
    if (first && (r = reserve_range(rdev, 0, first, true, &dev.reserved[0]))) goto fail;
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

/* ---- load / unload ------------------------------------------------------------- */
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
    /* Round 5, decision D15 (review finding 6): radeon.agpmode other than
     * -1 (the 6.1 default: AGP boards on the PCI GART, radeon_device.c 1342)
     * runs the AGP GART, whose TTM backend keeps the agp_memory of an
     * unbound object and skips the re-bind (ttm_agp_backend.c 58, 91-94;
     * fx-gpuplat N8): refused until the layer fixes it. */
    if (params && params->agpmode != -1) return -EINVAL;
    /* Round 5 (design 13.5): radeon_ring_test_lockup must flag a hang inside
     * the layer's bound on an unbounded wait (radeon_fence_wait_empty: the
     * session's drain, radeon_fence_driver_fini), else the layer's hung-wait
     * quarantine pre-empts the D7 reset. The check runs every
     * RADEON_FENCE_JIFFIES_TIMEOUT (HZ/2): two periods of margin. 0 (no
     * lockup detection upstream) is refused for the same reason. */
    if (params && (params->lockup_timeout_ms <= 0 ||
                   params->lockup_timeout_ms > (int)LINUXDRM_UNBOUNDED_WAIT_MS - 2000)) return -EINVAL;
    ciuki_radeon_kms_platform_heap(&heap_first, &heap_end);
#ifndef CIUKI_RADEON_KMS_TEST_WHOLE_VRAM
    /* Round 5 (review finding 4): no 3D heap, no 3D owner. */
    if (!heap_first && !heap_end) return -EINVAL;
#endif
    memset(&dev, 0, sizeof(dev));
    INIT_LIST_HEAD(&dev.files);
    dev.id = *id;
    if (params) dev.params = *params;
    else radeon_kms_default_params(&dev.params);
    dev.flags = family | idflags;
    /* The driver record: kms_driver with the CiukiOS replacements. */
    ciuki_radeon_kms_fops = radeon_driver_kms_fops;
    ciuki_radeon_kms_fops.unlocked_ioctl = ciuki_radeon_drm_ioctl;
    ciuki_radeon_kms_fops.mmap = NULL;      /* decision D3: radeon_kms_map, never a Linux vma of a process */
    ciuki_kms_driver = kms_driver;
    ciuki_kms_driver.load = ciuki_radeon_driver_load_kms;
    ciuki_kms_driver.unload = ciuki_radeon_driver_unload_kms;
    ciuki_kms_driver.open = ciuki_radeon_driver_open_kms;
    ciuki_kms_driver.lastclose = NULL;      /* drm_fb_helper_lastclose: fbdev is not built */
    ciuki_kms_driver.fops = &ciuki_radeon_kms_fops;
    /* Module parameters, as radeon.gartsize=/radeon.lockup_timeout=/
     * radeon.agpmode= on the Linux kernel parameter list;
     * radeon_check_arguments (upstream) validates them. */
    radeon_gart_size = dev.params.gartsize_mib;
    radeon_lockup_timeout = dev.params.lockup_timeout_ms;
    radeon_agpmode = dev.params.agpmode;
    /* The layer's services this module needs (gpu-platform-complete.md 12):
     * AGP only when the platform has a bridge seam (an AGP board then
     * reaches radeon_agp_head_init; without one the head is NULL and the
     * board uses the PCI GART). */
    dev.module = (struct linuxdrm_module){
        .name = "radeon", .family = 11u /* CG_FAMILY_R300 (sdk/gallium/ciuki_gallium.h) */,
        .driver = &ciuki_kms_driver, .firmware = firmware,
        .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_TTM | LINUXDRM_SVC_IRQ |
                    LINUXDRM_SVC_VBLANK | LINUXDRM_SVC_FIRMWARE | (services->agp ? LINUXDRM_SVC_AGP : 0),
        .probe = radeon_kms_probe, .remove = radeon_kms_remove,
    };
    aperture = ciuki_radeon_kms_platform_windows(&aper_base, &aper_bytes, &reg_window, &reg_base);
    struct linuxdrm_owner o = {
        .size = sizeof(o), .name = "0000:01:00.0", .vendor = PCI_VENDOR_ID_ATI, .device = (u16)id->device,
        .bus = 1, .slot = 0, .function = 0, .pci_class = 0x030000, .irq = id->irq,
        .vram_first = (u32)heap_first, .vram_bytes = (u32)(heap_end - heap_first),
        .ram_budget = (u32)dev.params.tt_pool_bytes,
    };
    for (int i = 0; i < 3; i++) { o.bar[i] = (u32)id->bar[i]; o.bar_bytes[i] = (u32)id->bar_bytes[i]; }
    /* The owner's CPU mappings (the layer's ioremap returns them): the VRAM
     * aperture (BAR0) and the lent register window (BAR2). */
    if (aperture && aper_base == id->bar[0] && aper_bytes <= id->bar_bytes[0]) o.bar_map[0] = aperture;
    if (reg_window && reg_base == id->bar[2]) o.bar_map[2] = reg_window;
    r = linuxdrm_bind(&dev.module, &o, &dev.ld);
    if (r) {
        /* The probe failed (radeon_device_init: memory, mapping or memory
         * manager failure) or a service is missing; everything of the bind
         * is released. */
        dev.ld = NULL;
        check_layer();
        return r;
    }
    return 0;
}

int radeon_kms_unload(void)
{
    int r;
    if (!dev.ld) return 0;
    if (!list_empty(&dev.files)) return -EBUSY;
    r = linuxdrm_unbind(dev.ld);
    if (r) return r;
    memset(&dev, 0, sizeof(dev));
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
}

void radeon_kms_poll(void)
{
    if (!dev.ld) return;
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
}

/* ---- clients ------------------------------------------------------------------- */
int radeon_kms_open(void *client, struct radeon_kms_file **out)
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
    r = linuxdrm_open(dev.ld, 0, 1 /* render minor */, &f->lf);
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
