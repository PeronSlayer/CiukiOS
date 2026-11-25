/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 4: the services of the vmwgfx family overlay
 * (include/ciuki_vmwgfx_overlay.h): what the vmwgfx module needs and the
 * shared Linux DRM layer (src/kernel/drivers/video/linuxdrm, fx-gpuplat)
 * does not provide. Everything else (memory, pages and coherent DMA, TTM,
 * the DRM core, waits, interrupts, the entry frames and the quarantine) is
 * the layer's. Listed in third_party/linux-vmwgfx-6.1.100/PATCHES.md,
 * "linuxdrm module overlay". */
#include "vmwgfx_glue.h"
#include <drm/drm_framebuffer.h>
#include <drm/drm_mode_object.h>
#include <drm/drm_prime.h>
#include <linux/dma-buf.h>

struct vmw_port *ciuki_vmw_port;

/* ---- the SVGA II I/O-port BAR --------------------------------------------
 * vmw_read/vmw_write (vmwgfx_drv.h) select an index at
 * io_start + SVGA_INDEX_PORT and access io_start + SVGA_VALUE_PORT; the
 * interrupt handler reads/acknowledges io_start + SVGA_IRQSTATUS_PORT. Only
 * the owner's 16 ports are reachable.
 * SVGA_REG_BUSY: vmw_device_fini spins `while (vmw_read(vmw,
 * SVGA_REG_BUSY) != 0);` without a bound (vmwgfx_drv.c:466-467). Each BUSY
 * read that stays set takes one layer wait step (the device progresses);
 * BUSY set for the layer's untimed-wait bound is a hung device, handled as
 * every hung wait of the layer (ldrm_hang: quarantine, unwind, everything
 * retained; doc section 6). */
u32 ciuki_vmw_inl(unsigned long port)
{
    struct vmw_port *p = ciuki_vmw_port;
    if (!p || port < p->cfg.io_base || port - p->cfg.io_base >= 16) {
        WARN(1, "vmwgfx: port 0x%lx outside the owner's SVGA I/O BAR\n", port);
        return 0;
    }
    u32 v = p->io.port_read(p->io.ctx, (u32)port);
    if (port == p->cfg.io_base + SVGA_VALUE_PORT && p->last_index == SVGA_REG_BUSY) {
        if (!v) { p->busy_seen = false; return 0; }
        unsigned long now = jiffies;
        if (!p->busy_seen) { p->busy_seen = true; p->busy_since = now; }
        else if (time_after_eq(now, p->busy_since + msecs_to_jiffies(LINUXDRM_UNBOUNDED_WAIT_MS))) {
            p->busy_seen = false;
            p->busy_lockups++;
            pr_err("vmwgfx: SVGA_REG_BUSY never cleared, device lost\n");
            ldrm_hang(__FILE__, __LINE__);
        }
        ldrm_wait_step();
    }
    return v;
}

void ciuki_vmw_outl(u32 value, unsigned long port)
{
    struct vmw_port *p = ciuki_vmw_port;
    if (!p || port < p->cfg.io_base || port - p->cfg.io_base >= 16) {
        WARN(1, "vmwgfx: port 0x%lx outside the owner's SVGA I/O BAR\n", port);
        return;
    }
    /* vmw_read selects the index before every value read, so a BUSY spin
     * re-selects SVGA_REG_BUSY each turn: only another index ends it. */
    if (port == p->cfg.io_base + SVGA_INDEX_PORT) {
        if (value != SVGA_REG_BUSY) p->busy_seen = false;
        p->last_index = value;
    }
    p->io.port_write(p->io.ctx, (u32)port, value);
}

/* ---- wait-queue entries (kernel/sched/wait.c) ------------------------------ */
int ciuki_vmw_autoremove_wake_function(struct wait_queue_entry *wq_entry, unsigned mode, int sync, void *key)
{
    (void)sync; (void)key;
    bool woken = ldrm_wake_up_process(wq_entry->private, mode);
    if (woken) list_del_init(&wq_entry->entry);
    return woken;
}

void ciuki_vmw_prepare_to_wait(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry, int state)
{
    unsigned long flags;
    spin_lock_irqsave(&wq_head->lock, flags);
    if (list_empty(&wq_entry->entry)) list_add(&wq_entry->entry, &wq_head->head);
    set_current_state(state);
    spin_unlock_irqrestore(&wq_head->lock, flags);
}

void ciuki_vmw_finish_wait(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry)
{
    unsigned long flags;
    __set_current_state(TASK_RUNNING);
    if (!list_empty(&wq_entry->entry)) {
        spin_lock_irqsave(&wq_head->lock, flags);
        list_del_init(&wq_entry->entry);
        spin_unlock_irqrestore(&wq_head->lock, flags);
    }
}

/* ---- the PCI function ------------------------------------------------------ */
int ciuki_vmw_pci_register_driver(struct pci_driver *drv)
{
    struct vmw_port *p = ciuki_vmw_port;
    if (!p || p->pci_driver) return -EBUSY;
    p->pci_driver = drv;
    return 0;
}

void ciuki_vmw_pci_unregister_driver(struct pci_driver *drv)
{
    struct vmw_port *p = ciuki_vmw_port;
    if (p && p->pci_driver == drv) p->pci_driver = NULL;
}

void ciuki_vmw_pci_set_master(struct pci_dev *pdev)
{
    struct vmw_port *p = ciuki_vmw_port;
    if (p && p->io.bus_master) p->io.bus_master(p->io.ctx);
    pdev->is_busmaster = true;
}

/* One legacy INTx vector (drivers/pci/msi/msi.c pci_alloc_irq_vectors_affinity
 * falls back to it without MSI): the owner's line; line 0 is the layer's
 * polled mode (request_irq still succeeds, the handler runs at wait steps). */
int ciuki_vmw_pci_alloc_irq_vectors(struct pci_dev *dev, unsigned int min_vecs, unsigned int max_vecs,
                                    unsigned int flags)
{
    (void)dev; (void)max_vecs;
    if (!(flags & PCI_IRQ_LEGACY) || min_vecs > 1) return -ENOSPC;
    return 1;
}

/* ---- refusals with a record ------------------------------------------------- */
int ciuki_vmw_sg_refused(void)
{
    return ciuki_vmw_pending("scatter-gather DMA mapping (vmw_dma_map_bind/populate; the port uses coherent pages)");
}

/* drivers/gpu/drm/drm_nomodeset.c: CiukiOS has no `nomodeset`. */
bool drm_firmware_drivers_only(void) { return false; }

/* ---- DRM core files neither the layer nor the module compiles ---------------
 * (the thin part of the round 2-3 drm_adapter.c that the layer's round 3
 * does not cover yet; each goes when fx-gpuplat compiles the upstream file,
 * the combine_module clash check names it then). */

/* drm_aperture.c: no firmware framebuffer driver is registered with an
 * aperture on CiukiOS (the display owner lends the device to the module,
 * vmwaresvga/ddx.c), so upstream finds no conflict and answers 0. */
int drm_aperture_remove_conflicting_pci_framebuffers(struct pci_dev *pdev, const struct drm_driver *req_driver)
{
    (void)pdev; (void)req_driver;
    return 0;
}

/* drm_sysfs_hotplug_event, drm_framebuffer_lookup, drm_mode_object_put and
 * drm_modeset_lock_all/unlock_all are the layer's since fx-gpuplat round 4
 * (the KMS object core and its hotplug hook): their stand-ins are gone. */

/* drm_prime.c and drivers/dma-buf/dma-buf.c: no cross-process buffer
 * sharing in CiukiOS. The layer refuses the PRIME ioctls before dispatch
 * (gpu-platform-complete.md 4.2), so these answers are only reachable from
 * a future caller; they are upstream's failure codes. */
struct sg_table *drm_prime_pages_to_sg(struct drm_device *dev, struct page **pages, unsigned int nr_pages)
{
    (void)dev; (void)pages; (void)nr_pages;
    return ERR_PTR(-EOPNOTSUPP);
}
struct dma_buf *dma_buf_export(const struct dma_buf_export_info *info)
{
    (void)info;
    return ERR_PTR(-EOPNOTSUPP);
}
int dma_buf_fd(struct dma_buf *buf, int flags)
{
    (void)buf; (void)flags;
    return -EOPNOTSUPP;
}
struct dma_buf *dma_buf_get(int fd)
{
    (void)fd;
    return ERR_PTR(-EBADF);
}
