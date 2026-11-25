/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 2: the radeon KMS device on CiukiOS (glue only).
 *
 * radeon_drv.c (Linux v6.1.100) is included unchanged: its module
 * parameters, its ioctl table radeon_ioctls_kms and its struct drm_driver
 * kms_driver are static, and they are the module's identity and dispatch
 * table here exactly as on Linux. Its pci_driver registration is never
 * emitted (module_init does not reference it): the display registry
 * nominates the owner, which loads this device (design section 3.2).
 *
 * radeon_kms_load repeats radeon_driver_load_kms (radeon_kms.c 105-190)
 * without the display path (decision D4: radeon_modeset_init and the ACPI
 * and runtime-PM hooks are not run; the BIOS-table units radeon_device_init
 * reaches are admitted). The ioctl path is the upstream one:
 * radeon_drm_ioctl -> drm_ioctl -> the table; drm_ioctl and the core
 * ioctls it needs are reproduced here from drm_ioctl.c (6.1.100) until
 * fx-gpuplat's shared dispatcher exists (gpu-platform-complete.md 4.2). */
#include "radeon_drv.c"
#include "radeon_kms.h"
#include "adapter.h"
#include "ciuki_radeon_kms.h"

struct radeon_kms_file {
    struct file filp;
    struct drm_file drm;
    void *client;
    struct list_head link;
};

static struct {
    struct radeon_device *rdev;
    struct drm_device ddev;
    struct pci_dev pdev;
    struct pci_bus bus;
    struct drm_minor primary;
    struct inode inode;
    struct address_space mapping;
    struct radeon_kms_params params;
    unsigned int resets_seen, resets;
    const char *quarantined;
    u32 bios_scratch[8];
    bool bios_scratch_saved;
} dev;

void ciuki_radeon_kms_platform_heap(u64 *first, u64 *end);
u32 ciuki_radeon_kms_reg_read(u32 reg);
void ciuki_radeon_kms_reg_write(u32 reg, u32 value);
bool ciuki_radeon_kms_irq_claimed(void);
void ciuki_radeon_kms_quarantine(const char *why);

void radeon_kms_default_params(struct radeon_kms_params *out)
{
    out->gartsize_mib = RADEON_KMS_GARTSIZE_DEFAULT;
    out->lockup_timeout_ms = 10000;
    out->reset_limit = RADEON_KMS_RESET_LIMIT_DEFAULT;
    out->tt_pool_bytes = RADEON_KMS_TT_POOL_DEFAULT;
}

/* drm_ioctl.c drm_invalid_op */
int drm_invalid_op(struct drm_device *d, void *data, struct drm_file *file_priv)
{
    (void)d; (void)data; (void)file_priv;
    return -EINVAL;
}

/* ---- the core ioctls of drm_ioctl.c that the radeon winsys and libdrm use -- */
static int drm_copy_field(char __user *buf, __kernel_size_t *buf_len, const char *value)
{
    size_t len = strlen(value);
    if (len > *buf_len) len = *buf_len;
    *buf_len = strlen(value);
    if (len && buf && copy_to_user(buf, value, len)) return -EFAULT;
    return 0;
}

static int drm_version(struct drm_device *d, void *data, struct drm_file *file_priv)
{
    struct drm_version *version = data;
    int err;
    (void)file_priv;
    version->version_major = d->driver->major;
    version->version_minor = d->driver->minor;
    version->version_patchlevel = d->driver->patchlevel;
    err = drm_copy_field(version->name, &version->name_len, d->driver->name);
    if (!err) err = drm_copy_field(version->date, &version->date_len, d->driver->date);
    if (!err) err = drm_copy_field(version->desc, &version->desc_len, d->driver->desc);
    return err;
}

static int drm_getcap(struct drm_device *d, void *data, struct drm_file *file_priv)
{
    struct drm_get_cap *req = data;
    (void)d; (void)file_priv;
    req->value = 0;
    switch (req->capability) {
    case DRM_CAP_TIMESTAMP_MONOTONIC: req->value = 1; return 0;
    case DRM_CAP_PRIME: return 0;          /* PRIME refused (no cross-process sharing) */
    case DRM_CAP_DUMB_BUFFER: return 0;    /* KMS objects are never committed (decision D4) */
    default: return -EINVAL;
    }
}

static int drm_gem_close_ioctl(struct drm_device *d, void *data, struct drm_file *file_priv)
{
    struct drm_gem_close *args = data;
    if (!drm_core_check_feature(d, DRIVER_GEM)) return -EOPNOTSUPP;
    return drm_gem_handle_delete(file_priv, args->handle);
}

/* CiukiOS refusals: global names and PRIME (gpu-platform-complete.md 4.2),
 * client caps (KMS never committed, decision D4). */
static int drm_refused(struct drm_device *d, void *data, struct drm_file *file_priv)
{
    (void)d; (void)data; (void)file_priv;
    return -EOPNOTSUPP;
}

#define CORE(ioctl, _func, _flags) {.cmd = ioctl, .flags = _flags, .func = _func, .name = #ioctl}
static const struct drm_ioctl_desc core_ioctls[] = {
    CORE(DRM_IOCTL_VERSION, drm_version, DRM_RENDER_ALLOW),
    CORE(DRM_IOCTL_GEM_CLOSE, drm_gem_close_ioctl, DRM_RENDER_ALLOW),
    CORE(DRM_IOCTL_GEM_FLINK, drm_refused, DRM_AUTH),
    CORE(DRM_IOCTL_GEM_OPEN, drm_refused, DRM_AUTH),
    CORE(DRM_IOCTL_GET_CAP, drm_getcap, DRM_RENDER_ALLOW),
    CORE(DRM_IOCTL_SET_CLIENT_CAP, drm_refused, 0),
    CORE(DRM_IOCTL_PRIME_HANDLE_TO_FD, drm_refused, DRM_RENDER_ALLOW),
    CORE(DRM_IOCTL_PRIME_FD_TO_HANDLE, drm_refused, DRM_RENDER_ALLOW),
};

/* drm_ioctl.c drm_ioctl_permit: CiukiOS clients are authenticated primary
 * clients; the lease holder is master; nobody is CAP_SYS_ADMIN. */
static int drm_ioctl_permit(u32 flags, struct drm_file *file_priv)
{
    if (unlikely(flags & DRM_ROOT_ONLY)) return -EACCES;
    if (unlikely((flags & DRM_AUTH) && !drm_is_render_client(file_priv) && !file_priv->authenticated)) return -EACCES;
    if (unlikely((flags & DRM_MASTER) && !file_priv->is_master)) return -EACCES;
    if (unlikely(!(flags & DRM_RENDER_ALLOW) && drm_is_render_client(file_priv))) return -EACCES;
    return 0;
}

/* drm_ioctl.c drm_ioctl (6.1.100): table lookup, _IOC_SIZE handling (the
 * kernel buffer is the larger of the caller's and the table's size, zero
 * extended), one copy in, the handler, the _IOC_OUT bytes copied back also
 * after a handler error. */
long drm_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
    struct drm_file *file_priv = filp->private_data;
    struct drm_device *d = file_priv->minor->dev;
    const struct drm_ioctl_desc *ioctl = NULL;
    unsigned int nr = DRM_IOCTL_NR(cmd), in_size, out_size, drv_size, ksize;
    char stack_kdata[128], *kdata = NULL;
    long retcode = -EINVAL;
    if (drm_dev_is_unplugged(d)) return -ENODEV;
    if (DRM_IOCTL_TYPE(cmd) != DRM_IOCTL_BASE) return -ENOTTY;
    if (nr >= DRM_COMMAND_BASE && nr < DRM_COMMAND_END) {
        unsigned int index = nr - DRM_COMMAND_BASE;
        if (index >= (unsigned int)d->driver->num_ioctls) return -EINVAL;
        ioctl = &d->driver->ioctls[index];
    } else {
        for (unsigned i = 0; i < ARRAY_SIZE(core_ioctls); i++)
            if (DRM_IOCTL_NR(core_ioctls[i].cmd) == nr) ioctl = &core_ioctls[i];
        if (!ioctl) return -EINVAL; /* a core ioctl CiukiOS does not provide: upstream's "no function" */
    }
    drv_size = _IOC_SIZE(ioctl->cmd);
    out_size = in_size = _IOC_SIZE(cmd);
    if ((cmd & ioctl->cmd & IOC_IN) == 0) in_size = 0;
    if ((cmd & ioctl->cmd & IOC_OUT) == 0) out_size = 0;
    ksize = max(max(in_size, out_size), drv_size);
    if (unlikely(!ioctl->func)) return -EINVAL;
    if (ksize <= sizeof(stack_kdata)) {
        kdata = stack_kdata;
    } else {
        kdata = kmalloc(ksize, GFP_KERNEL);
        if (!kdata) return -ENOMEM;
    }
    if (copy_from_user(kdata, (void __user *)arg, in_size) != 0) { retcode = -EFAULT; goto out; }
    if (ksize > in_size) memset(kdata + in_size, 0, ksize - in_size);
    retcode = drm_ioctl_permit(ioctl->flags, file_priv);
    if (!retcode) retcode = ioctl->func(d, kdata, file_priv);
    if (copy_to_user((void __user *)arg, kdata, out_size) != 0) retcode = -EFAULT;
out:
    if (kdata != stack_kdata) kfree(kdata);
    return retcode;
}

/* ---- load / unload -------------------------------------------------------------- */
static void restore_bios_scratch(void)
{
    if (!dev.bios_scratch_saved) return;
    for (int i = 0; i < 8; i++) ciuki_radeon_kms_reg_write(0x10 + 4 * (u32)i, dev.bios_scratch[i]);
    dev.bios_scratch_saved = false;
}

static void release_device(void)
{
    restore_bios_scratch();
    /* Upstream keeps the CP microcode for the device's lifetime: r100.c
     * releases rdev->me_fw only for a bogus file (r100.c 1066) and no fini
     * path releases it. The device record is destroyed here, so is it. */
    if (dev.rdev) release_firmware(dev.rdev->me_fw);
    if (dev.rdev) kfree(dev.rdev);
    dev.rdev = NULL;
    dev.ddev.dev_private = NULL;
    ciuki_radeon_kms_vma_manager_destroy(dev.ddev.vma_offset_manager);
    dev.ddev.vma_offset_manager = NULL;
}

int radeon_kms_load(const struct radeon_kms_identity *id, const struct radeon_kms_params *params)
{
    unsigned int family, idflags;
    unsigned long flags;
    u64 heap_first = 0, heap_end = 0;
    u8 revision = 0;
    int r;
    if (dev.rdev) return -EBUSY;
    if (!id) return -EINVAL;
    r = radeon_kms_identify(PCI_VENDOR_ID_ATI, id->device, &family, &idflags);
    if (r) return r;
    memset(&dev, 0, sizeof(dev));
    if (params) dev.params = *params;
    else radeon_kms_default_params(&dev.params);
    /* The owner's function: identity and BARs as the owner holds them. */
    dev.pdev.vendor = PCI_VENDOR_ID_ATI;
    dev.pdev.device = (unsigned short)id->device;
    dev.pdev.irq = id->irq;
    dev.pdev.bus = &dev.bus;
    for (int i = 0; i < 3; i++) {
        dev.pdev.resource_start[i] = id->bar[i];
        dev.pdev.resource_len[i] = id->bar_bytes[i];
    }
    if (!pci_read_config_byte(&dev.pdev, 0x08, &revision)) dev.pdev.revision = revision;
    INIT_LIST_HEAD(&dev.ddev.mode_config.connector_list);
    INIT_LIST_HEAD(&dev.ddev.mode_config.crtc_list);
    INIT_LIST_HEAD(&dev.ddev.mode_config.encoder_list);
    INIT_LIST_HEAD(&dev.ddev.mode_config.plane_list);
    INIT_LIST_HEAD(&dev.ddev.mode_config.fb_list);
    INIT_LIST_HEAD(&dev.ddev.filelist);
    dev.ddev.dev = &dev.pdev.dev;
    dev.ddev.pdev = &dev.pdev;
    dev.ddev.driver = &kms_driver;
    dev.inode.i_mapping = &dev.mapping;
    dev.ddev.anon_inode = &dev.inode;
    dev.ddev.primary = &dev.primary;
    dev.primary.dev = &dev.ddev;
    dev.ddev.vma_offset_manager = ciuki_radeon_kms_vma_manager_create();
    if (!dev.ddev.vma_offset_manager) return -ENOMEM;
    /* Module parameters, as radeon.gartsize=/radeon.lockup_timeout= on the
     * Linux boot parameters; radeon_check_arguments (upstream) validates them. */
    radeon_gart_size = dev.params.gartsize_mib;
    radeon_lockup_timeout = dev.params.lockup_timeout_ms;
    ciuki_radeon_kms_platform_heap(&heap_first, &heap_end);
    ciuki_radeon_kms_ttm_limits((unsigned long)(heap_first >> PAGE_SHIFT), (unsigned long)(heap_end >> PAGE_SHIFT),
                                (unsigned long)(dev.params.tt_pool_bytes >> PAGE_SHIFT));
    /* radeon_driver_load_kms */
    dev.rdev = kzalloc(sizeof(struct radeon_device), GFP_KERNEL);
    if (!dev.rdev) { release_device(); return -ENOMEM; }
    dev.ddev.dev_private = dev.rdev;
    flags = family | idflags;
    if (pci_find_capability(&dev.pdev, PCI_CAP_ID_AGP)) flags |= RADEON_IS_AGP;
    else if (pci_is_pcie(&dev.pdev)) flags |= RADEON_IS_PCIE;
    else flags |= RADEON_IS_PCI;
    /* The BIOS scratch registers RADEON_BIOS_0..7_SCRATCH (0x10-0x2c) as the
     * VGA BIOS left them: the admitted BIOS-table init
     * (radeon_combios_initialize_bios_scratch_regs,
     * radeon_atom_initialize_bios_scratch_regs) tells the BIOS a driver is
     * loaded and owns mode changes; unload gives the BIOS its view back for
     * the VBE/DOS owner that follows (design section 10.5). */
    for (int i = 0; i < 8; i++) dev.bios_scratch[i] = ciuki_radeon_kms_reg_read(0x10 + 4 * (u32)i);
    dev.bios_scratch_saved = true;
    r = radeon_device_init(dev.rdev, &dev.ddev, &dev.pdev, (u32)flags);
    if (r) {
        dev_err(dev.ddev.dev, "Fatal error during GPU init (%d)\n", r);
        /* radeon_driver_unload_kms without the display and ACPI parts */
        if (dev.rdev->rmmio) radeon_device_fini(dev.rdev);
        release_device();
        return r;
    }
    dev.resets_seen = (unsigned int)atomic_read(&dev.rdev->gpu_reset_counter);
    return 0;
}

int radeon_kms_unload(void)
{
    if (!dev.rdev) return 0;
    if (!list_empty(&dev.ddev.filelist)) return -EBUSY;
    radeon_device_fini(dev.rdev);
    release_device();
    memset(&dev, 0, sizeof(dev));
    return 0;
}

void radeon_kms_status(struct radeon_kms_status *out)
{
    struct radeon_device *rdev = dev.rdev;
    struct radeon_kms_file *f;
    u64 first = 0, end = 0;
    memset(out, 0, sizeof(*out));
    out->bo_live = ciuki_radeon_kms_adapter.bo_live;
    out->bo_delayed = ciuki_radeon_kms_adapter.bo_delayed;
    out->maps_live = ciuki_radeon_kms_adapter.maps_live;
    out->tt_pool_pages = ciuki_radeon_kms_adapter.tt_pages;
    if (!rdev) return;
    out->loaded = 1;
    out->accel_working = rdev->accel_working && !dev.quarantined;
    out->quarantined = dev.quarantined != NULL;
    out->quarantine_reason = dev.quarantined;
    out->irq_line_claimed = ciuki_radeon_kms_irq_claimed();
    out->is_atom_bios = rdev->is_atom_bios;
    out->have_bios = rdev->bios != NULL;
    out->family = rdev->family;
    out->flags = rdev->flags;
    out->resets = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    list_for_each_entry(f, &dev.ddev.filelist, link) out->clients++;
    out->vram_bytes = rdev->mc.real_vram_size;
    out->gtt_bytes = rdev->mc.gtt_size;
    ciuki_radeon_kms_platform_heap(&first, &end);
    out->heap_first = first;
    out->heap_end = end ? end : rdev->mc.real_vram_size;
    out->sclk_khz10 = rdev->clock.default_sclk;
    out->mclk_khz10 = rdev->clock.default_mclk;
}

/* ---- clients ------------------------------------------------------------------- */
int radeon_kms_open(void *client, struct radeon_kms_file **out)
{
    struct radeon_kms_file *f;
    int r;
    *out = NULL;
    if (!dev.rdev) return -ENODEV;
    if (dev.quarantined) return -ENODEV;
    f = kzalloc(sizeof(*f), GFP_KERNEL);
    if (!f) return -ENOMEM;
    f->client = client;
    f->filp.private_data = &f->drm;
    f->drm.filp = &f->filp;
    f->drm.minor = &dev.primary;
    f->drm.minor_type = DRM_MINOR_PRIMARY;
    f->drm.authenticated = true; /* the render3d lease authenticates the client */
    f->drm.is_master = true;     /* the lease holder (gpu-platform-complete.md 3) */
    if (!ciuki_radeon_kms_handles_init(&f->drm)) { kfree(f); return -ENOMEM; }
    r = dev.ddev.driver->open(&dev.ddev, &f->drm); /* radeon_driver_open_kms */
    if (r) { drm_gem_release(&dev.ddev, &f->drm); kfree(f); return r; }
    list_add_tail(&f->link, &dev.ddev.filelist);
    *out = f;
    return 0;
}

/* drm_file_free order: GEM handles, then the driver's postclose. */
void radeon_kms_close(struct radeon_kms_file *f)
{
    if (!f) return;
    ciuki_radeon_kms_revoke(NULL, &f->drm);
    drm_gem_release(&dev.ddev, &f->drm);
    dev.ddev.driver->postclose(&dev.ddev, &f->drm); /* radeon_driver_postclose_kms */
    list_del(&f->link);
    kfree(f);
}

/* ---- the ioctl entry with the decision D7 reset policy --------------------- */
static void quarantine(const char *why)
{
    if (dev.quarantined) return;
    dev.quarantined = why;
    dev_err(dev.ddev.dev, "[3d] radeon-kms quarantined: %s\n", why);
    ciuki_radeon_kms_quarantine(why);
}

long radeon_kms_ioctl(struct radeon_kms_file *f, unsigned int cmd, unsigned long arg)
{
    struct radeon_device *rdev = dev.rdev;
    unsigned int before, after;
    long r;
    if (!rdev || !f) return -ENODEV;
    /* After quarantine only GEM_CLOSE runs, so clients can release. */
    if (dev.quarantined && cmd != DRM_IOCTL_GEM_CLOSE) return -ENODEV;
    /* GEM_USERPTR needs an MMU notifier (CONFIG_MMU_NOTIFIER is not built):
     * refused here, before upstream would create a half-backed object. */
    if (cmd == DRM_IOCTL_RADEON_GEM_USERPTR) return -EOPNOTSUPP;
    before = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    r = dev.ddev.driver->fops->unlocked_ioctl(&f->filp, cmd, arg); /* radeon_drm_ioctl */
    after = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    if (after != before) {
        /* radeon_gpu_reset ran (radeon_cs_handle_lockup or
         * radeon_gem_handle_lockup): -EAGAIN after a successful reset and
         * ring tests, anything else (or needs_reset still set) a failed one. */
        bool failed = (r != 0 && r != -EAGAIN) || rdev->needs_reset || !rdev->accel_working;
        dev.resets += after - before;
        dev.resets_seen = after;
        if (failed) quarantine("gpu reset failed");
        else if (dev.resets > dev.params.reset_limit) quarantine("gpu reset limit reached");
    }
    return r;
}

/* ---- decision D3: CPU mappings ---------------------------------------------- */
int radeon_kms_map(struct radeon_kms_file *f, unsigned long long offset, unsigned long long bytes,
                   struct radeon_kms_mapping *out)
{
    struct ttm_operation_ctx ctx = {.interruptible = false, .no_wait_gpu = false};
    struct drm_vma_offset_node *node;
    struct drm_gem_object *obj;
    struct radeon_bo *rbo;
    u64 pages;
    int r;
    memset(out, 0, sizeof(*out));
    if (!dev.rdev || !f || dev.quarantined) return -ENODEV;
    if (!bytes || (offset & ~PAGE_MASK)) return -EINVAL;
    pages = (bytes + PAGE_SIZE - 1) >> PAGE_SHIFT;
    node = ciuki_radeon_kms_vma_lookup(dev.ddev.vma_offset_manager, offset >> PAGE_SHIFT, pages);
    if (!node || node->start != offset >> PAGE_SHIFT) return -EINVAL;
    if (!drm_vma_node_is_allowed(node, &f->drm)) return -EACCES;
    obj = container_of(node, struct drm_gem_object, vma_node);
    rbo = gem_to_radeon_bo(obj);
    drm_gem_object_get(obj);
    r = radeon_bo_reserve(rbo, true);
    if (r) goto out_put;
    if (rbo->tbo.resource->mem_type != TTM_PL_TT) {
        if (rbo->tbo.pin_count) {
            r = -EBUSY; /* a pinned VRAM object (scanout-class) is never client-mapped */
        } else {
            /* Decision D3: no aperture mapping for clients; the object moves
             * to GTT (the placement radeon_bo_fault_reserve_notify falls
             * back to when CPU-visible VRAM cannot take it). */
            radeon_ttm_placement_from_domain(rbo, RADEON_GEM_DOMAIN_GTT);
            r = ttm_bo_validate(&rbo->tbo, &rbo->placement, &ctx);
        }
    }
    if (!r) r = ttm_tt_populate(rbo->tbo.bdev, rbo->tbo.ttm, &ctx);
    if (!r) {
        struct ttm_tt *tt = rbo->tbo.ttm;
        out->kernel = page_address(tt->pages[0]);
        out->bus = (const unsigned long long *)tt->dma_address;
        out->pages = (unsigned int)pages;
        out->writable = !radeon_ttm_tt_is_readonly(dev.rdev, tt);
        r = ciuki_radeon_kms_map_add(&f->drm, f->client, &rbo->tbo, offset, (u32)pages);
        if (r) memset(out, 0, sizeof(*out));
    }
    radeon_bo_unreserve(rbo);
out_put:
    drm_gem_object_put(obj);
    return r;
}

int radeon_kms_unmap(struct radeon_kms_file *f, unsigned long long offset)
{
    if (!f) return -EINVAL;
    return ciuki_radeon_kms_map_remove(&f->drm, offset);
}

/* For the host harness: a client's drm_file. */
struct drm_file *ciuki_radeon_kms_file_drm(struct radeon_kms_file *f);
struct drm_file *ciuki_radeon_kms_file_drm(struct radeon_kms_file *f) { return &f->drm; }

/* For the host harness: the device record (Linux types). */
struct radeon_device *ciuki_radeon_kms_rdev(void);
struct radeon_device *ciuki_radeon_kms_rdev(void) { return dev.rdev; }
