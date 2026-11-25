/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 2-3: the radeon KMS device on CiukiOS (glue only).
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
 * Round 2's drm_ioctl copy, gem.c and fence.c are gone.
 *
 * The CiukiOS differences, all here and listed in design section 11.2:
 *  - the driver record is a copy of kms_driver with .load/.unload replaced
 *    by radeon_driver_load_kms/_unload_kms without the display, ACPI and
 *    runtime-PM parts (decision D4), .open wrapped to learn the client's
 *    drm_file, .lastclose dropped (fbdev is not built), and .fops a copy of
 *    radeon_driver_kms_fops whose unlocked_ioctl wraps radeon_drm_ioctl
 *    with the GEM_USERPTR refusal and the decision D7 reset policy;
 *  - clients open the render minor (DRIVER_RENDER): every ioctl the Mesa
 *    winsys uses is DRM_RENDER_ALLOW, and a second primary client would
 *    not be authenticated (no X server issues drmAuthMagic);
 *  - the CPU mapping of decision D3 (radeon_kms_map). */
#include "radeon_drv.c"
#include "radeon_kms.h"
#include "linuxdrm.h"
#include "adapter.h"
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
} dev;

void ciuki_radeon_kms_platform_heap(u64 *first, u64 *end);
u32 ciuki_radeon_kms_reg_read(u32 reg);
void ciuki_radeon_kms_reg_write(u32 reg, u32 value);
bool ciuki_radeon_kms_irq_claimed(void);
void ciuki_radeon_kms_fault(const char *what, const char *file, int line_no);
int ciuki_radeon_kms_user_read(void *ctx, void *dst, uint32_t address, uint32_t bytes);
int ciuki_radeon_kms_user_write(void *ctx, uint32_t address, const void *src, uint32_t bytes);

void radeon_kms_default_params(struct radeon_kms_params *out)
{
    out->gartsize_mib = RADEON_KMS_GARTSIZE_DEFAULT;
    out->lockup_timeout_ms = 10000;
    out->reset_limit = RADEON_KMS_RESET_LIMIT_DEFAULT;
    out->tt_pool_bytes = RADEON_KMS_TT_POOL_DEFAULT;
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
    if (rdev->rmmio) radeon_device_fini(rdev);
    restore_bios_scratch();
    /* Upstream keeps the CP microcode for the device's lifetime: r100.c
     * releases rdev->me_fw only for a bogus file (r100.c 1066) and no fini
     * path releases it. The device record is destroyed here, so is it. */
    release_firmware(rdev->me_fw);
    rdev->me_fw = NULL;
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
    /* The mode-config object lists as drm_mode_config_init leaves them
     * before any object exists (drm_mode_config.c; KMS objects are never
     * created, decision D4): radeon_gpu_reset (r100_hpd_fini/_init) and the
     * BIOS units walk them. */
    INIT_LIST_HEAD(&ddev->mode_config.connector_list);
    INIT_LIST_HEAD(&ddev->mode_config.crtc_list);
    INIT_LIST_HEAD(&ddev->mode_config.encoder_list);
    INIT_LIST_HEAD(&ddev->mode_config.plane_list);
    INIT_LIST_HEAD(&ddev->mode_config.fb_list);
    INIT_LIST_HEAD(&ddev->mode_config.property_list);
    INIT_LIST_HEAD(&ddev->mode_config.property_blob_list);
    INIT_LIST_HEAD(&ddev->mode_config.privobj_list);
    rdev = kzalloc(sizeof(struct radeon_device), GFP_KERNEL);
    if (rdev == NULL) return -ENOMEM;
    ddev->dev_private = (void *)rdev;
    dev.rdev = rdev;
    /* update BUS flag (upstream lines; radeon_agp_head_init is the empty
     * CONFIG_AGP=n path: radeon.agpmode=-1 moves AGP boards to the PCI GART) */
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

/* radeon_drm_ioctl with the CiukiOS refusals and the decision D7 policy. */
static long ciuki_radeon_drm_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
    struct radeon_device *rdev = dev.rdev;
    unsigned int before, after;
    long r;
    if (!rdev) return -ENODEV;
    /* After quarantine only GEM_CLOSE runs, so clients can release. */
    if (dev.quarantined && cmd != DRM_IOCTL_GEM_CLOSE) return -ENODEV;
    /* GEM_USERPTR needs an MMU notifier (CONFIG_MMU_NOTIFIER is not built):
     * refused before upstream would create a half-backed object. */
    if (cmd == DRM_IOCTL_RADEON_GEM_USERPTR) return -EOPNOTSUPP;
    /* gpu-platform-complete.md 4.3 (decision D3): a client's CPU mappings
     * of an object end with its handle. Upstream drm_gem_handle_delete keeps
     * an mmap alive (the vma holds the object); CiukiOS revokes it first. */
    if (cmd == DRM_IOCTL_GEM_CLOSE) {
        struct drm_gem_close close_args;
        struct drm_file *file_priv = filp->private_data;
        if (!copy_from_user(&close_args, (void __user *)arg, sizeof(close_args))) {
            struct drm_gem_object *obj = drm_gem_object_lookup(file_priv, close_args.handle);
            if (obj) {
                ciuki_radeon_kms_revoke(obj, file_priv);
                drm_gem_object_put(obj);
            }
        }
    }
    before = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    r = radeon_drm_ioctl(filp, cmd, arg);
    after = (unsigned int)atomic_read(&rdev->gpu_reset_counter);
    if (after != before) {
        /* radeon_gpu_reset ran (radeon_cs_handle_lockup or
         * radeon_gem_handle_lockup): -EAGAIN after a successful reset and
         * ring tests, anything else (or needs_reset still set) a failed one. */
        bool failed = (r != 0 && r != -EAGAIN) || rdev->needs_reset || !rdev->accel_working;
        dev.resets += after - before;
        if (failed) quarantine("gpu reset failed");
        else if (dev.resets > dev.params.reset_limit) quarantine("gpu reset limit reached");
    }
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
    for (int i = 0; i < 3; i++) {
        dev.pdev.resource_start[i] = dev.id.bar[i];
        dev.pdev.resource_len[i] = dev.id.bar_bytes[i];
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
static const struct linuxdrm_module radeon_kms_module = {
    .name = "radeon",
    .family = 11u, /* CG_FAMILY_R300 (sdk/gallium/ciuki_gallium.h) */
    .driver = &ciuki_kms_driver,
    .firmware = firmware,
    /* TTM, IRQ and firmware are still the family's own (ttm.c, port.c) until
     * the layer's round 3 provides them (design 11.1). */
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE,
    .probe = radeon_kms_probe,
    .remove = radeon_kms_remove,
};

/* ---- load / unload ------------------------------------------------------------- */
int radeon_kms_load(const struct radeon_kms_identity *id, const struct radeon_kms_params *params)
{
    unsigned int family, idflags;
    u64 heap_first = 0, heap_end = 0;
    int r;
    if (dev.ld) return -EBUSY;
    if (!id) return -EINVAL;
    r = radeon_kms_identify(PCI_VENDOR_ID_ATI, id->device, &family, &idflags);
    if (r) return r;
    memset(&dev, 0, sizeof(dev));
    INIT_LIST_HEAD(&dev.files);
    dev.id = *id;
    if (params) dev.params = *params;
    else radeon_kms_default_params(&dev.params);
    dev.flags = family | idflags;
    /* The driver record: kms_driver with the CiukiOS replacements. */
    ciuki_radeon_kms_fops = radeon_driver_kms_fops;
    ciuki_radeon_kms_fops.unlocked_ioctl = ciuki_radeon_drm_ioctl;
    ciuki_radeon_kms_fops.mmap = NULL;      /* decision D3: radeon_kms_map, never a Linux vma */
    ciuki_kms_driver = kms_driver;
    ciuki_kms_driver.load = ciuki_radeon_driver_load_kms;
    ciuki_kms_driver.unload = ciuki_radeon_driver_unload_kms;
    ciuki_kms_driver.open = ciuki_radeon_driver_open_kms;
    ciuki_kms_driver.lastclose = NULL;      /* drm_fb_helper_lastclose: fbdev is not built */
    ciuki_kms_driver.fops = &ciuki_radeon_kms_fops;
    /* Module parameters, as radeon.gartsize=/radeon.lockup_timeout= on the
     * Linux kernel parameter list; radeon_check_arguments (upstream) validates them. */
    radeon_gart_size = dev.params.gartsize_mib;
    radeon_lockup_timeout = dev.params.lockup_timeout_ms;
    ciuki_radeon_kms_platform_heap(&heap_first, &heap_end);
    ciuki_radeon_kms_ttm_limits((unsigned long)(heap_first >> PAGE_SHIFT), (unsigned long)(heap_end >> PAGE_SHIFT),
                                (unsigned long)(dev.params.tt_pool_bytes >> PAGE_SHIFT));
    struct linuxdrm_owner o = {
        .size = sizeof(o), .name = "0000:01:00.0", .vendor = PCI_VENDOR_ID_ATI, .device = (u16)id->device,
        .bus = 1, .slot = 0, .function = 0, .pci_class = 0x030000, .irq = id->irq,
        .vram_first = (u32)heap_first, .vram_bytes = (u32)(heap_end - heap_first),
        .ram_budget = (u32)dev.params.tt_pool_bytes,
    };
    for (int i = 0; i < 3; i++) { o.bar[i] = (u32)id->bar[i]; o.bar_bytes[i] = (u32)id->bar_bytes[i]; }
    r = linuxdrm_bind(&radeon_kms_module, &o, &dev.ld);
    if (r) {
        /* The probe failed (radeon_device_init: memory, mapping or memory
         * manager failure); everything of the bind is released. */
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
    if (!dev.ld || !rdev) return;
    check_layer();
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
        if (ciuki_radeon_kms_user_read(NULL, k, (u32)arg, bytes)) { kfree(k); return -EFAULT; }
    }
    r = linuxdrm_ioctl(f->lf, cmd, k, bytes, (u32)arg, &user);
    out = linuxdrm_ioctl_out(dev.ld, cmd, bytes);
    if (out && ciuki_radeon_kms_user_write(NULL, (u32)arg, k, out)) r = -EFAULT;
    kfree(k);
    check_layer();
    return r;
}

/* ---- decision D3: CPU mappings ---------------------------------------------- */
#define MAPS_MAX 1024u /* live mappings for all clients; bounded */
static struct map {
    struct drm_file *file;
    void *client;
    struct ttm_buffer_object *bo;
    u64 offset;
    u32 pages;
} maps[MAPS_MAX];

static void map_drop(struct map *m)
{
    struct ttm_buffer_object *bo = m->bo;
    ciuki_radeon_kms_unmap_client(m->client, m->offset, m->pages);
    memset(m, 0, sizeof(*m));
    ciuki_radeon_kms_adapter.maps_live--;
    ciuki_radeon_kms_adapter.revokes++;
    ttm_bo_put(bo);
}

/* Revoke every client mapping of an object (ttm_bo_unmap_virtual on a move,
 * ttm.c) or of a client (obj NULL). The object reference a mapping holds is
 * dropped last, so a revoke never destroys the object its caller works on. */
void ciuki_radeon_kms_revoke(struct drm_gem_object *obj, struct drm_file *file)
{
    for (unsigned i = 0; i < MAPS_MAX; i++) {
        if (!maps[i].file) continue;
        if (obj && &maps[i].bo->base != obj) continue;
        if (file && maps[i].file != file) continue;
        map_drop(&maps[i]);
    }
}

struct map_call {
    struct radeon_kms_file *f;
    u64 offset, bytes;
    struct radeon_kms_mapping *out;
};

static int revoke_call(void *arg)
{
    ciuki_radeon_kms_revoke(NULL, arg);
    return 0;
}

static void revoke_file(struct radeon_kms_file *f)
{
    (void)linuxdrm_call(revoke_call, f->drm);
}

static int map_call(void *arg)
{
    struct map_call *c = arg;
    struct ttm_operation_ctx ctx = {.interruptible = false, .no_wait_gpu = false};
    struct drm_vma_offset_manager *mgr = dev.ddev->vma_offset_manager;
    struct drm_vma_offset_node *node;
    struct drm_gem_object *obj = NULL;
    struct radeon_bo *rbo;
    u64 pages = (c->bytes + PAGE_SIZE - 1) >> PAGE_SHIFT;
    int r;
    /* drm_gem_mmap_obj's lookup (drm_gem.c 1105-1130): the node that
     * contains the range, a live object, a client allowed to map it. */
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
        unsigned int i;
        for (i = 0; i < MAPS_MAX && maps[i].file; i++) {}
        if (i == MAPS_MAX) {
            r = -ENOSPC;
        } else {
            /* The mapping holds the object, as a Linux vma does (ttm_bo_vm_open). */
            ttm_bo_get(&rbo->tbo);
            maps[i] = (struct map){c->f->drm, c->f->client, &rbo->tbo, c->offset, (u32)pages};
            ciuki_radeon_kms_adapter.maps_live++;
            c->out->kernel = page_address(tt->pages[0]);
            c->out->first_bus = tt->dma_address[0];
            c->out->pages = (unsigned int)pages;
            c->out->writable = !radeon_ttm_tt_is_readonly(dev.rdev, tt);
        }
    }
    radeon_bo_unreserve(rbo);
out_put:
    drm_gem_object_put(obj);
    return r;
}

int radeon_kms_map(struct radeon_kms_file *f, unsigned long long offset, unsigned long long bytes,
                   struct radeon_kms_mapping *out)
{
    struct map_call c = {f, offset, bytes, out};
    int r;
    memset(out, 0, sizeof(*out));
    if (!dev.ld || !f || dev.quarantined) return -ENODEV;
    if (!bytes || (offset & ~PAGE_MASK)) return -EINVAL;
    r = linuxdrm_call(map_call, &c);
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
