/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 1: the seam of the vmwgfx port (vmw_port.h). The device
 * bring-up and teardown call the unmodified Linux v6.1.100 vmwgfx
 * functions; the steps of vmwgfx_drv.c that are static there (vmw_driver_load,
 * vmw_request_device, vmw_device_init, vmw_device_fini, vmw_write_driver_id,
 * vmw_release_device_*) are reproduced here in their upstream order, each
 * with its vmwgfx_drv.c line, until a later round compiles vmwgfx_drv.c
 * itself. Every difference from those lines is listed in
 * third_party/linux-vmwgfx-6.1.100/PATCHES.md ("glue sequences"). */
#include "port.h"
#include "vmwgfx_devcaps.h"
#include <linux/dma-buf.h>

#define VMW_PORT_FENCES 16
#define PCI_VENDOR_ID_VMWARE 0x15ad   /* include/linux/pci_ids.h */

struct vmw_port {
    struct ciuki_vmw_port p;
    struct vmw_fence_obj *fences[VMW_PORT_FENCES];
    bool tdev, irq, fman, devcaps, device, fifo_up;
};

/* An upstream BUG() inside an entry point unwinds here (port.c). */
#define PORT_ENTER(port, fail) do { \
        ciuki_vmw_enter(&(port)->p); \
        if (__builtin_setjmp((port)->p.bug_frame)) { ciuki_vmw_leave(); return (fail); } \
        (port)->p.bug_armed = 1; \
    } while (0)

/* ---- register access before the port exists (preflight) ------------------
 * Only index selects and value reads: SVGA_INDEX_PORT/SVGA_VALUE_PORT as in
 * vmw_read (vmwgfx_drv.h), no device state changes. */
static uint32_t pre_read(const struct vmw_port_io *io, const struct vmw_port_config *cfg, uint32_t reg)
{
    io->port_write(io->ctx, cfg->io_base + SVGA_INDEX_PORT, reg);
    return io->port_read(io->ctx, cfg->io_base + SVGA_VALUE_PORT);
}

int vmw_port_preflight(const struct vmw_port_io *io, const struct vmw_port_config *cfg, struct vmw_port_caps *c)
{
    if (!io || !cfg || !c || !io->port_read || !io->port_write) return -EINVAL;
    memset(c, 0, sizeof(*c));
    /* vmw_setup_pci_resources (vmwgfx_drv.c:731-775): this port drives the
     * SVGA II I/O-port device only (SVGA3 is MMIO, another PCI ID). */
    if (cfg->pci_device != VMWGFX_PCI_ID_SVGA2 || !cfg->fifo || cfg->fifo_bytes < PAGE_SIZE) {
        c->refusal = "pci_resources";
        return -ENODEV;
    }
    /* vmw_detect_version (:789-806) accepts SVGA_ID_2 after negotiating it;
     * the firmware and the 2D owner already run the device at ID 2. */
    c->svga_id = pre_read(io, cfg, SVGA_REG_ID);
    if (c->svga_id != SVGA_ID_2) { c->refusal = "svga_id"; return -ENOSYS; }
    c->capabilities = pre_read(io, cfg, SVGA_REG_CAPABILITIES);
    if (c->capabilities & SVGA_CAP_CAP2_REGISTER) c->capabilities2 = pre_read(io, cfg, SVGA_REG_CAP2);
    c->extended_fifo = !!(c->capabilities & SVGA_CAP_EXTENDED_FIFO);
    c->irqmask = !!(c->capabilities & SVGA_CAP_IRQMASK);
    c->gbobjects = !!(c->capabilities & SVGA_CAP_GBOBJECTS);
    c->command_buffers = !!(c->capabilities & SVGA_CAP_COMMAND_BUFFERS);
    /* vmw_fifo_create (vmwgfx_cmd.c:110-117): MIN = max(4 or MEM_REGS words, PAGE_SIZE). */
    c->mem_regs = c->extended_fifo ? pre_read(io, cfg, SVGA_REG_MEM_REGS) : 0;
    c->fifo_min = (c->extended_fifo ? c->mem_regs : 4) << 2;
    if (c->fifo_min < PAGE_SIZE) c->fifo_min = PAGE_SIZE;
    /* vmw_fifo_have_pitchlock (vmwgfx_cmd.c:83-95) reads the host-written
     * FIFO capability word whenever the FIFO is extended. */
    if (c->extended_fifo) c->fifo_caps = cfg->fifo[SVGA_FIFO_CAPABILITIES];
    c->pitchlock = (c->capabilities & SVGA_CAP_DISPLAY_TOPOLOGY) || (c->capabilities & SVGA_CAP_PITCHLOCK) ||
                   (c->extended_fifo && (c->fifo_caps & SVGA_FIFO_CAP_PITCHLOCK));
    /* vmw_supports_3d (vmwgfx_cmd.c:35-80), the device part: SVGA_CAP_3D;
     * guest-backed hosts answer SVGA3D_DEVCAP_3D after load; legacy hosts
     * need the extended FIFO, FIFO MIN above SVGA_FIFO_3D_HWVERSION and a
     * hardware version of at least SVGA3D_HWVERSION_WS8_B1. */
    if (c->capabilities & SVGA_CAP_3D) {
        if (c->gbobjects) c->svga3d = true;
        else if (c->extended_fifo && c->fifo_min > SVGA_FIFO_3D_HWVERSION * sizeof(unsigned int) &&
                 cfg->fifo_bytes / 4 > SVGA_FIFO_3D_HWVERSION_REVISED) {
            c->hwversion = cfg->fifo[(c->fifo_caps & SVGA_FIFO_CAP_3D_HWVERSION_REVISED) ?
                                     SVGA_FIFO_3D_HWVERSION_REVISED : SVGA_FIFO_3D_HWVERSION];
            c->svga3d = c->hwversion && c->hwversion >= SVGA3D_HWVERSION_WS8_B1;
        }
    }
    /* vmw_driver_load (:1002-1008): "Hardware has no pitchlock", -ENOSYS. */
    if (!c->pitchlock) { c->refusal = "no_pitchlock"; return -ENOSYS; }
    /* CiukiOS: the owner hands the device to this port for SVGA3D only; a
     * device without it keeps the 2D owner (stock QEMU never gets here). */
    if (!c->svga3d) { c->refusal = "no_svga3d"; return -ENODEV; }
    return 0;
}

/* ---- glue sequences mirroring static vmwgfx_drv.c functions ---------------- */
/* PRIME export is refused (linux/dma-buf.h): ttm_object_device_init gets an
 * empty operation table instead of vmw_prime_dmabuf_ops (vmwgfx_prime.c). */
static const struct dma_buf_ops ciuki_vmw_prime_ops;

/* vmw_device_init (vmwgfx_drv.c:430-457). Difference: a failure after the
 * ENABLE write restores the saved ENABLE/CONFIG_DONE/TRACES as
 * vmw_device_fini does, so the display owner gets its screen back. */
static int device_init(struct vmw_private *dev_priv)
{
    bool uses_fb_traces = false;

    dev_priv->enable_state = vmw_read(dev_priv, SVGA_REG_ENABLE);
    dev_priv->config_done_state = vmw_read(dev_priv, SVGA_REG_CONFIG_DONE);
    dev_priv->traces_state = vmw_read(dev_priv, SVGA_REG_TRACES);

    vmw_write(dev_priv, SVGA_REG_ENABLE, SVGA_REG_ENABLE_ENABLE | SVGA_REG_ENABLE_HIDE);

    uses_fb_traces = !vmw_cmd_supported(dev_priv) && (dev_priv->capabilities & SVGA_CAP_TRACES) != 0;

    vmw_write(dev_priv, SVGA_REG_TRACES, uses_fb_traces);
    dev_priv->fifo = vmw_fifo_create(dev_priv);
    if (IS_ERR(dev_priv->fifo)) {
        int err = PTR_ERR(dev_priv->fifo);
        dev_priv->fifo = NULL;
        vmw_write(dev_priv, SVGA_REG_CONFIG_DONE, dev_priv->config_done_state);
        vmw_write(dev_priv, SVGA_REG_ENABLE, dev_priv->enable_state);
        vmw_write(dev_priv, SVGA_REG_TRACES, dev_priv->traces_state);
        return err;
    } else if (!dev_priv->fifo) {
        vmw_write(dev_priv, SVGA_REG_CONFIG_DONE, 1);
    }

    dev_priv->last_read_seqno = vmw_fence_read(dev_priv);
    atomic_set(&dev_priv->marker_seq, dev_priv->last_read_seqno);
    return 0;
}

/* vmw_device_fini (vmwgfx_drv.c:459-482). Difference: the legacy sync loop
 * `while (vmw_read(vmw, SVGA_REG_BUSY) != 0);` is bounded by the port's
 * device-lockup limit (wait steps in between); expiry marks the device lost
 * and the restores still happen. */
static void device_fini(struct vmw_private *vmw)
{
    unsigned long end;

    vmw_write(vmw, SVGA_REG_SYNC, SVGA_SYNC_GENERIC);
    end = jiffies + (unsigned long)ciuki_vmw_wait_limit();
    while (vmw_read(vmw, SVGA_REG_BUSY) != 0) {
        if (ciuki_vmw_is_lost()) break;
        if (time_after_eq(jiffies, end)) { ciuki_vmw_mark_lost("vmwgfx: device_fini SVGA_REG_BUSY never cleared"); break; }
        ciuki_vmw_wait_step();
    }

    vmw->last_read_seqno = vmw_fence_read(vmw);

    vmw_write(vmw, SVGA_REG_CONFIG_DONE, vmw->config_done_state);
    vmw_write(vmw, SVGA_REG_ENABLE, vmw->enable_state);
    vmw_write(vmw, SVGA_REG_TRACES, vmw->traces_state);

    vmw_fifo_destroy(vmw);
}

/* vmw_request_device_late (vmwgfx_drv.c:490-514); otables need has_mob
 * (false until the TTM/MOB round). */
static int request_device_late(struct vmw_private *dev_priv)
{
    if (dev_priv->cman) {
        int ret = vmw_cmdbuf_set_pool_size(dev_priv->cman, 256 * 4096);
        if (ret) {
            struct vmw_cmdbuf_man *man = dev_priv->cman;
            dev_priv->cman = NULL;
            vmw_cmdbuf_man_destroy(man);
        }
    }
    return 0;
}

/* vmw_request_device (vmwgfx_drv.c:516-566) without vmw_dummy_query_bo_create
 * (a TTM buffer object; no round-1 path emits the dummy query). */
static int request_device(struct vmw_private *dev_priv)
{
    int ret = device_init(dev_priv);
    if (unlikely(ret != 0)) {
        DRM_ERROR("Unable to initialize the device.\n");
        return ret;
    }
    vmw_fence_fifo_up(dev_priv->fman);
    dev_priv->cman = vmw_cmdbuf_man_create(dev_priv);
    if (IS_ERR(dev_priv->cman)) {
        dev_priv->cman = NULL;
        dev_priv->sm_type = VMW_SM_LEGACY;
    }
    ret = request_device_late(dev_priv);
    if (ret) {
        vmw_fence_fifo_down(dev_priv->fman);
        device_fini(dev_priv);
    }
    return ret;
}

/* vmw_release_device_early + vmw_release_device_late (vmwgfx_drv.c:568-614).
 * Addition: vmw_cmdbuf_remove_pool frees the pool after vmw_cmdbuf_idle even
 * when the device did not drain it; the glue asks vmw_cmdbuf_idle first and
 * marks a device that did not drain as lost, so the pool stays allocated
 * (port.c ciuki_vmw_dma_free_coherent). */
static void release_device(struct vmw_private *dev_priv)
{
    if (dev_priv->cman && !ciuki_vmw_is_lost() && vmw_cmdbuf_idle(dev_priv->cman, false, 10 * HZ))
        ciuki_vmw_mark_lost("vmwgfx: command buffers never completed, device lost");
    if (dev_priv->cman) vmw_cmdbuf_remove_pool(dev_priv->cman);
    vmw_fence_fifo_down(dev_priv->fman);
    if (dev_priv->cman) vmw_cmdbuf_man_destroy(dev_priv->cman);
    dev_priv->cman = NULL;
    device_fini(dev_priv);
}

/* __vmw_svga_enable (vmwgfx_drv.c:1318-1331): the VRAM manager is in use
 * (here: by the owner's scanout at VRAM offset 0), so SVGA is enabled with
 * the framebuffer visible, as the Linux legacy display unit/fbdev does right
 * after vmw_request_device. */
static void svga_enable(struct vmw_private *dev_priv)
{
    vmw_write(dev_priv, SVGA_REG_ENABLE, SVGA_REG_ENABLE_ENABLE);
}

/* vmw_write_driver_id (vmwgfx_drv.c:808-827). */
static void write_driver_id(struct vmw_private *dev)
{
    if ((dev->capabilities2 & SVGA_CAP2_DX2) != 0) {
        vmw_write(dev, SVGA_REG_GUEST_DRIVER_ID, SVGA_REG_GUEST_DRIVER_ID_LINUX);
        vmw_write(dev, SVGA_REG_GUEST_DRIVER_VERSION1,
                  LINUX_VERSION_MAJOR << 24 | LINUX_VERSION_PATCHLEVEL << 16 | LINUX_VERSION_SUBLEVEL);
        vmw_write(dev, SVGA_REG_GUEST_DRIVER_VERSION2,
                  VMWGFX_DRIVER_MAJOR << 24 | VMWGFX_DRIVER_MINOR << 16 | VMWGFX_DRIVER_PATCHLEVEL);
        vmw_write(dev, SVGA_REG_GUEST_DRIVER_VERSION3, 0);
        vmw_write(dev, SVGA_REG_GUEST_DRIVER_ID, SVGA_REG_GUEST_DRIVER_ID_SUBMIT);
    }
}

/* The display unit vmw_kms_init (vmwgfx_kms.c:1998-2003) would pick with the
 * port's managers: screen targets need MOBs and SVGA_CAP_GBOBJECTS
 * (vmwgfx_stdu.c:1900-1905), screen objects need GMRs and
 * SVGA_CAP_SCREEN_OBJECT_2 (vmwgfx_scrn.c:930-936), else the legacy unit.
 * KMS itself is not compiled (the display stays with the CiukiOS owner);
 * vmw_supports_3d reads this choice. */
static enum vmw_display_unit_type display_unit(const struct vmw_private *d)
{
    if (d->has_mob && (d->capabilities & SVGA_CAP_GBOBJECTS)) return vmw_du_screen_target;
    if (d->has_gmr && (d->capabilities & SVGA_CAP_SCREEN_OBJECT_2)) return vmw_du_screen_object;
    return vmw_du_legacy;
}

/* The part of vmw_driver_load (vmwgfx_drv.c:845-1159) round 1 covers, in
 * its order; skipped steps are named where they would run. */
static int driver_load(struct vmw_port *port)
{
    struct ciuki_vmw_port *p = &port->p;
    struct vmw_private *dev_priv = p->dev_priv;
    enum vmw_res_type i;
    int ret;

    dev_priv->drm.dev_private = dev_priv;
    hash_init(dev_priv->ctx.res_ht);                    /* vmw_sw_context_init :829-834 */
    mutex_init(&dev_priv->cmdbuf_mutex);
    mutex_init(&dev_priv->binding_mutex);
    spin_lock_init(&dev_priv->resource_lock);
    spin_lock_init(&dev_priv->hw_lock);
    spin_lock_init(&dev_priv->waiter_lock);
    spin_lock_init(&dev_priv->cursor_lock);

    /* vmw_setup_pci_resources (:715-787), SVGA2 branch; the owner holds the
     * regions (pci_request_regions) and the FIFO mapping (devm_memremap). */
    dev_priv->pci_id = VMWGFX_PCI_ID_SVGA2;
    dev_priv->io_start = p->cfg.io_base;
    dev_priv->vram_start = (resource_size_t)p->cfg.vram_base;
    dev_priv->vram_size = (resource_size_t)p->cfg.vram_bytes;
    dev_priv->fifo_mem = (u32 *)p->cfg.fifo;

    /* vmw_detect_version (:789-806) */
    vmw_write(dev_priv, SVGA_REG_ID, SVGA_ID_2);
    if (vmw_read(dev_priv, SVGA_REG_ID) != SVGA_ID_2) {
        drm_err(&dev_priv->drm, "Unsupported SVGA ID on chipset 0x%x\n", dev_priv->pci_id);
        return -ENOSYS;
    }

    for (i = vmw_res_context; i < vmw_res_max; ++i) {
        idr_init_base(&dev_priv->res_idr[i], 1);
        INIT_LIST_HEAD(&dev_priv->res_lru[i]);
    }
    init_waitqueue_head(&dev_priv->fence_queue);
    init_waitqueue_head(&dev_priv->fifo_queue);
    dev_priv->fence_queue_waiters = 0;
    dev_priv->fifo_queue_waiters = 0;
    dev_priv->used_memory_size = 0;
    dev_priv->assume_16bpp = false;

    dev_priv->capabilities = vmw_read(dev_priv, SVGA_REG_CAPABILITIES);
    if (dev_priv->capabilities & SVGA_CAP_CAP2_REGISTER)
        dev_priv->capabilities2 = vmw_read(dev_priv, SVGA_REG_CAP2);

    /* vmw_dma_select_mode (:654-677): no IOMMU, no memory encryption. */
    dev_priv->map_mode = vmw_dma_map_populate;

    dev_priv->vram_size = vmw_read(dev_priv, SVGA_REG_VRAM_SIZE);
    dev_priv->fifo_mem_size = vmw_read(dev_priv, SVGA_REG_MEM_SIZE);
    dev_priv->fb_max_width = vmw_read(dev_priv, SVGA_REG_MAX_WIDTH);
    dev_priv->fb_max_height = vmw_read(dev_priv, SVGA_REG_MAX_HEIGHT);
    /* vmw_get_initial_size: KMS only (the owner keeps its mode). */
    if (dev_priv->fifo_mem_size > p->cfg.fifo_bytes) {
        drm_err(&dev_priv->drm, "FIFO larger than the owner's mapping\n");
        return -ENXIO;
    }

    if (dev_priv->capabilities & SVGA_CAP_GMR2) {
        dev_priv->max_gmr_ids = vmw_read(dev_priv, SVGA_REG_GMR_MAX_IDS);
        dev_priv->max_gmr_pages = vmw_read(dev_priv, SVGA_REG_GMRS_MAX_PAGES);
        dev_priv->memory_size = vmw_read(dev_priv, SVGA_REG_MEMORY_SIZE);
        dev_priv->memory_size -= dev_priv->vram_size;
    } else {
        dev_priv->memory_size = 512 * 1024 * 1024;
    }
    dev_priv->max_mob_pages = 0;
    dev_priv->max_mob_size = 0;
    if (dev_priv->capabilities & SVGA_CAP_GBOBJECTS) {
        uint64_t mem_size;
        if (dev_priv->capabilities2 & SVGA_CAP2_GB_MEMSIZE_2)
            mem_size = vmw_read(dev_priv, SVGA_REG_GBOBJECT_MEM_SIZE_KB);
        else
            mem_size = vmw_read(dev_priv, SVGA_REG_SUGGESTED_GBOBJECT_MEM_SIZE_KB);
        dev_priv->max_mob_pages = mem_size * 1024 / PAGE_SIZE;
        dev_priv->max_primary_mem = vmw_read(dev_priv, SVGA_REG_MAX_PRIMARY_MEM);
        dev_priv->max_mob_size = vmw_read(dev_priv, SVGA_REG_MOB_MAX_SIZE);
        dev_priv->stdu_max_width = vmw_read(dev_priv, SVGA_REG_SCREENTARGET_MAX_WIDTH);
        dev_priv->stdu_max_height = vmw_read(dev_priv, SVGA_REG_SCREENTARGET_MAX_HEIGHT);
        vmw_write(dev_priv, SVGA_REG_DEV_CAP, SVGA3D_DEVCAP_MAX_TEXTURE_WIDTH);
        dev_priv->texture_max_width = vmw_read(dev_priv, SVGA_REG_DEV_CAP);
        vmw_write(dev_priv, SVGA_REG_DEV_CAP, SVGA3D_DEVCAP_MAX_TEXTURE_HEIGHT);
        dev_priv->texture_max_height = vmw_read(dev_priv, SVGA_REG_DEV_CAP);
    } else {
        dev_priv->texture_max_width = 8192;
        dev_priv->texture_max_height = 8192;
        dev_priv->max_primary_mem = dev_priv->vram_size;
    }
    drm_info(&dev_priv->drm, "Legacy memory limits: VRAM = %llu kB, FIFO = %llu kB, surface = %u kB\n",
             (u64)dev_priv->vram_size / 1024, (u64)dev_priv->fifo_mem_size / 1024, dev_priv->memory_size / 1024);

    /* vmw_dma_masks, dma_set_max_seg_size: the owner's DMA memory is below 4 GiB. */
    if (!(dev_priv->capabilities & SVGA_CAP_DISPLAY_TOPOLOGY) &&
        !(dev_priv->capabilities & SVGA_CAP_PITCHLOCK) &&
        !vmw_fifo_have_pitchlock(dev_priv)) {
        DRM_ERROR("Hardware has no pitchlock\n");
        return -ENOSYS;
    }

    dev_priv->tdev = ttm_object_device_init(&ciuki_vmw_prime_ops);
    if (unlikely(dev_priv->tdev == NULL)) {
        drm_err(&dev_priv->drm, "Unable to initialize TTM object management.\n");
        return -ENOMEM;
    }
    port->tdev = true;

    if (dev_priv->capabilities & SVGA_CAP_IRQMASK) {
        ret = vmw_irq_install(dev_priv);
        if (ret != 0) {
            drm_err(&dev_priv->drm, "Failed installing irq: %d\n", ret);
            return ret;
        }
        port->irq = true;
    }

    dev_priv->fman = vmw_fence_manager_init(dev_priv);
    if (unlikely(dev_priv->fman == NULL)) return -ENOMEM;
    port->fman = true;

    /* ttm_device_init and vmw_vram_manager_init: TTM round. */
    ret = vmw_devcaps_create(dev_priv);
    if (unlikely(ret != 0)) {
        drm_err(&dev_priv->drm, "Failed initializing device caps.\n");
        return ret;
    }
    port->devcaps = true;

    /* vmw_gmrid_man_init(VMW_PL_GMR/VMW_PL_MOB), vmw_sys_man_init: TTM round.
     * Until then upstream's own "No GMR memory available" outcome holds. */
    dev_priv->has_gmr = false;
    dev_priv->has_mob = false;
    dev_priv->sm_type = VMW_SM_LEGACY;

    dev_priv->active_display_unit = display_unit(dev_priv);   /* vmw_kms_init, see above */

    ret = request_device(dev_priv);
    if (ret) return ret;
    port->device = true;
    port->fifo_up = true;
    if (p->cfg.scanout_in_vram) svga_enable(dev_priv);
    write_driver_id(dev_priv);
    return 0;
}

/* The unwinding of vmw_driver_load's error labels and of vmw_driver_unload
 * (vmwgfx_drv.c:1161-1201) for what driver_load set up. */
static void driver_unload(struct vmw_port *port)
{
    struct vmw_private *dev_priv = port->p.dev_priv;
    enum vmw_res_type i;

    for (unsigned f = 0; f < VMW_PORT_FENCES; f++) vmw_fence_obj_unreference(&port->fences[f]);
    if (port->device) { release_device(dev_priv); port->device = false; }
    if (port->devcaps) { vmw_devcaps_destroy(dev_priv); port->devcaps = false; }
    if (port->fman) { vmw_fence_manager_takedown(dev_priv->fman); dev_priv->fman = NULL; port->fman = false; }
    if (port->irq) { vmw_irq_uninstall(&dev_priv->drm); port->irq = false; }
    if (port->tdev) { ttm_object_device_release(&dev_priv->tdev); port->tdev = false; }
    for (i = vmw_res_context; i < vmw_res_max; ++i) idr_destroy(&dev_priv->res_idr[i]);
}

int vmw_port_create(const struct vmw_port_io *io, const struct vmw_port_config *cfg, struct vmw_port **out)
{
    struct vmw_port_caps caps;
    if (!out) return -EINVAL;
    *out = NULL;
    int e = vmw_port_preflight(io, cfg, &caps);
    if (e) return e;
    if (!io->alloc || !io->free || !io->now_ns || !io->dma_alloc || !io->dma_free) return -EINVAL;
    struct vmw_port *port = io->alloc(io->ctx, sizeof(*port));
    if (!port) return -ENOMEM;
    memset(port, 0, sizeof(*port));
    port->p.io = *io;
    port->p.cfg = *cfg;
    port->p.pdev.vendor = PCI_VENDOR_ID_VMWARE;
    port->p.pdev.device = cfg->pci_device;
    port->p.pdev.subsystem_vendor = cfg->subsystem_vendor;
    port->p.pdev.subsystem_device = cfg->subsystem_device;
    port->p.pdev.irq = cfg->irq;

    ciuki_vmw_enter(&port->p);
    if (__builtin_setjmp(port->p.bug_frame)) {
        /* An upstream BUG during load: the device is lost. No upstream code
         * runs again (it could BUG once more); only the glue silences the
         * interrupt and gives the owner its screen back. Memory stays
         * retained; the owner keeps the adapter quarantined. */
        struct vmw_private *d = port->p.dev_priv;
        port->p.bug_armed = 0;
        if (d && port->irq) vmw_write(d, SVGA_REG_IRQMASK, 0);
        if (port->p.irq_registered) ciuki_vmw_free_irq(port->p.irq_line, port->p.irq_cookie);
        if (d && port->device) {
            vmw_write(d, SVGA_REG_CONFIG_DONE, d->config_done_state);
            vmw_write(d, SVGA_REG_ENABLE, d->enable_state);
            vmw_write(d, SVGA_REG_TRACES, d->traces_state);
        }
        ciuki_vmw_leave();
        return -EIO;
    }
    port->p.bug_armed = 1;
    port->p.dev_priv = kzalloc(sizeof(*port->p.dev_priv), GFP_KERNEL);
    if (!port->p.dev_priv) e = -ENOMEM;
    else {
        port->p.dev_priv->drm.dev = &port->p.pdev.dev;
        e = driver_load(port);
        if (e) {
            driver_unload(port);
            ciuki_vmw_kfree(port->p.dev_priv);
            port->p.dev_priv = NULL;
        }
    }
    if (!e && port->p.lost) e = -EIO;
    ciuki_vmw_leave();
    if (e) {
        io->free(io->ctx, port);
        return e;
    }
    *out = port;
    return 0;
}

int vmw_port_destroy(struct vmw_port *port)
{
    if (!port) return 0;
    const struct vmw_port_io io = port->p.io;
    PORT_ENTER(port, -EIO);
    driver_unload(port);
    ciuki_vmw_kfree(port->p.dev_priv);
    port->p.dev_priv = NULL;
    bool lost = port->p.lost;
    bool retained = port->p.heap_bytes || port->p.dma_bytes;
    ciuki_vmw_leave();
    /* A lost device keeps its DMA memory (and the records naming it): the
     * port record stays with the owner's quarantined adapter. */
    if (retained) return -EIO;
    io.free(io.ctx, port);
    return lost ? -EIO : 0;
}

int vmw_port_interrupt(struct vmw_port *port)
{
    struct ciuki_vmw_port *prev = ciuki_vmw_current;
    if (!port || !port->p.irq_registered || !port->p.irq_handler) return 0;
    ciuki_vmw_current = &port->p;
    irqreturn_t r = port->p.irq_handler((int)port->p.irq_line, port->p.irq_cookie);
    if (r == IRQ_WAKE_THREAD) __atomic_store_n(&port->p.irq_raised, 1, __ATOMIC_SEQ_CST);
    if (r != IRQ_NONE) port->p.irqs++;
    ciuki_vmw_current = prev;
    return r != IRQ_NONE;
}

int vmw_port_poll(struct vmw_port *port)
{
    if (!port) return -EINVAL;
    PORT_ENTER(port, -EIO);
    if (!port->p.lost) {
        (void)ciuki_vmw_deliver_irq();
        ciuki_vmw_run_works();
    }
    int e = port->p.lost ? -EIO : 0;
    ciuki_vmw_leave();
    return e;
}

int vmw_port_submit(struct vmw_port *port, const void *cmds, uint32_t bytes, uint32_t ctx_id, bool flush)
{
    if (!port || !cmds || !bytes || (bytes & 3)) return -EINVAL;
    PORT_ENTER(port, -EIO);
    int e = 0;
    if (port->p.lost) e = -EIO;
    else {
        struct vmw_private *dev_priv = port->p.dev_priv;
        void *dst = vmw_cmd_ctx_reserve(dev_priv, bytes, (int)ctx_id);
        if (!dst) e = port->p.lost ? -EIO : -ENOMEM;
        else {
            memcpy(dst, cmds, bytes);
            if (flush) vmw_cmd_commit_flush(dev_priv, bytes);
            else vmw_cmd_commit(dev_priv, bytes);
            (void)ciuki_vmw_deliver_irq();
            ciuki_vmw_run_works();
            if (port->p.lost) e = -EIO;
        }
    }
    ciuki_vmw_leave();
    return e;
}

int vmw_port_fence(struct vmw_port *port, uint32_t *seqno)
{
    if (!port || !seqno) return -EINVAL;
    PORT_ENTER(port, -EIO);
    int e = port->p.lost ? -EIO : 0;
    unsigned slot = VMW_PORT_FENCES;
    for (unsigned f = 0; f < VMW_PORT_FENCES && !e; f++) if (!port->fences[f]) { slot = f; break; }
    if (!e && slot == VMW_PORT_FENCES) e = -ENOSPC;
    if (!e) {
        struct vmw_private *dev_priv = port->p.dev_priv;
        /* vmw_execbuf_fence_commands (vmwgfx_execbuf.c): send, then create. */
        e = vmw_cmd_send_fence(dev_priv, seqno);
        if (!e) e = vmw_fence_create(dev_priv->fman, *seqno, &port->fences[slot]);
        if (!e && port->p.lost) e = -EIO;
    }
    ciuki_vmw_leave();
    return e;
}

int vmw_port_wait(struct vmw_port *port, uint32_t seqno, unsigned timeout_ms)
{
    if (!port) return -EINVAL;
    PORT_ENTER(port, -EIO);
    int e = port->p.lost ? -EIO : -ENOENT;
    for (unsigned f = 0; f < VMW_PORT_FENCES && e == -ENOENT; f++) {
        struct vmw_fence_obj *fence = port->fences[f];
        if (!fence || (uint32_t)fence->base.seqno != seqno) continue;
        e = vmw_fence_obj_wait(fence, false, false, msecs_to_jiffies(timeout_ms));
        if (!e) vmw_fence_obj_unreference(&port->fences[f]);
    }
    if (port->p.lost) e = -EIO;
    ciuki_vmw_leave();
    return e;
}

bool vmw_port_seqno_passed(struct vmw_port *port, uint32_t seqno)
{
    if (!port) return false;
    PORT_ENTER(port, false);
    bool passed = !port->p.lost && vmw_seqno_passed(port->p.dev_priv, seqno);
    ciuki_vmw_leave();
    return passed;
}

int vmw_port_idle(struct vmw_port *port, unsigned timeout_ms)
{
    if (!port) return -EINVAL;
    PORT_ENTER(port, -EIO);
    int e = port->p.lost ? -EIO : 0;
    if (!e) {
        struct vmw_private *dev_priv = port->p.dev_priv;
        e = vmw_cmd_flush(dev_priv, false);
        if (!e) e = vmw_fallback_wait(dev_priv, false, true, 0, false, msecs_to_jiffies(timeout_ms));
        if (!e && vmw_read(dev_priv, SVGA_REG_BUSY)) e = -EBUSY;
        if (port->p.lost) e = -EIO;
    }
    ciuki_vmw_leave();
    return e;
}

uint32_t vmw_port_devcap(struct vmw_port *port, uint32_t index)
{
    if (!port || index >= SVGA3D_DEVCAP_MAX) return 0;
    PORT_ENTER(port, 0);
    uint32_t v = vmw_devcap_get(port->p.dev_priv, index);
    ciuki_vmw_leave();
    return v;
}

int vmw_port_devcaps(struct vmw_port *port, bool gb_aware, void *dst, uint32_t bytes, uint32_t *size)
{
    if (!port) return -EINVAL;
    PORT_ENTER(port, -EIO);
    struct vmw_private *dev_priv = port->p.dev_priv;
    uint32_t need = vmw_devcaps_size(dev_priv, gb_aware);
    int e = 0;
    if (size) *size = need;
    if (dst) e = bytes < need ? -ENOSPC : vmw_devcaps_copy(dev_priv, gb_aware, dst, need);
    ciuki_vmw_leave();
    return e;
}

bool vmw_port_supports_3d(struct vmw_port *port)
{
    if (!port) return false;
    PORT_ENTER(port, false);
    bool v = !port->p.lost && vmw_supports_3d(port->p.dev_priv);
    ciuki_vmw_leave();
    return v;
}

#ifdef CIUKI_VMW_HOST_TEST
/* Host tests only (never in the kernel recipe): an upstream BUG() raised
 * inside an entry point, to exercise the containment path. */
int vmw_port_test_bug(struct vmw_port *port)
{
    PORT_ENTER(port, -EIO);
    BUG_ON(port != NULL);
    ciuki_vmw_leave();
    return 0;
}
#endif

void vmw_port_get_stats(const struct vmw_port *port, struct vmw_port_stats *s)
{
    memset(s, 0, sizeof(*s));
    if (!port) return;
    const struct ciuki_vmw_port *p = &port->p;
    const struct vmw_private *d = p->dev_priv;
    if (d) {
        s->capabilities = d->capabilities;
        s->capabilities2 = d->capabilities2;
        s->fifo_caps = d->fifo ? d->fifo->capabilities : 0;
        s->fifo_min = d->fifo_mem ? d->fifo_mem[SVGA_FIFO_MIN] : 0;
        s->fifo_max = d->fifo_mem ? d->fifo_mem[SVGA_FIFO_MAX] : 0;
        s->irq_mask = d->irq_mask;
        s->cmdbuf = d->cman != NULL;
        s->last_seqno = d->last_read_seqno;
        s->marker_seqno = (uint32_t)d->marker_seq.counter;
        s->has_fences = d->fifo_mem && ((d->capabilities & (SVGA_CAP_COMMAND_BUFFERS | SVGA_CAP_CMD_BUFFERS_2)) ||
                                        (d->fifo && (d->fifo->capabilities & SVGA_FIFO_CAP_FENCE)));
    }
    s->irq_installed = port->irq;
    s->irqs = p->irqs; s->irq_threads = p->irq_threads; s->works = p->work_runs;
    s->wait_steps = p->wait_steps; s->warnings = p->warnings; s->pending_calls = p->pending_calls;
    s->heap_bytes = p->heap_bytes; s->dma_bytes = p->dma_bytes; s->dma_retained = p->dma_retained;
    s->lost = p->lost; s->fault = p->fault;
}
