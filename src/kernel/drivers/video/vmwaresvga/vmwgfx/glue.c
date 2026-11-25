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

/* ---- dma_pool (mm/dmapool.c of Linux v6.1.100) ----------------------------
 * Blocks of `size` rounded up to `align`, carved from `allocation`-byte
 * chunks of the layer's coherent DMA (dma_alloc_coherent), never crossing
 * `boundary`; a free block keeps the offset of the next free block in its
 * first word. chunk_init is pool_initialise_page (dmapool.c:203-217),
 * including its `>=` test that leaves the block ending exactly on a
 * boundary unused. Busy chunks at destroy stay allocated (the device may
 * still read them), as Linux's dma_pool_destroy leaks a busy page after
 * its warning. */
struct dma_chunk { struct dma_chunk *next; u8 *vaddr; dma_addr_t dma; unsigned in_use, offset; };
struct dma_pool {
    size_t size, allocation, boundary;
    const char *name;
    struct device *dev;
    struct dma_chunk *chunks;
};

struct dma_pool *ciuki_vmw_dma_pool_create(const char *name, struct device *dev, size_t size, size_t align,
                                           size_t boundary)
{
    if (!align) align = 1;
    if (!is_power_of_2(align) || !size) return NULL;
    if (size < 4) size = 4;
    size = ALIGN(size, align);
    size_t allocation = max_t(size_t, size, PAGE_SIZE);
    if (!boundary) boundary = allocation;
    else if (boundary < size || !is_power_of_2(boundary)) return NULL;
    struct dma_pool *pool = kzalloc(sizeof(*pool), GFP_KERNEL);
    if (!pool) return NULL;
    pool->size = size;
    pool->allocation = allocation;
    pool->boundary = boundary;
    pool->name = name;
    pool->dev = dev;
    return pool;
}

static void chunk_init(struct dma_pool *pool, struct dma_chunk *c)
{
    unsigned offset = 0, next_boundary = (unsigned)pool->boundary;
    do {
        unsigned next = offset + (unsigned)pool->size;
        if (next + pool->size >= next_boundary) {
            next = next_boundary;
            next_boundary += (unsigned)pool->boundary;
        }
        *(unsigned *)(c->vaddr + offset) = next;
        offset = next;
    } while (offset < pool->allocation);
}

void *ciuki_vmw_dma_pool_alloc(struct dma_pool *pool, gfp_t flags, dma_addr_t *handle)
{
    struct dma_chunk *c;
    for (c = pool->chunks; c; c = c->next)
        if (c->offset < pool->allocation) break;
    if (!c) {
        c = kzalloc(sizeof(*c), GFP_KERNEL);
        if (!c) return NULL;
        c->vaddr = dma_alloc_coherent(pool->dev, pool->allocation, &c->dma, flags & ~__GFP_ZERO);
        if (!c->vaddr) { kfree(c); return NULL; }
        chunk_init(pool, c);
        c->next = pool->chunks;
        pool->chunks = c;
    }
    unsigned offset = c->offset;
    u8 *block = c->vaddr + offset;
    c->offset = *(unsigned *)block;
    c->in_use++;
    *handle = c->dma + offset;
    if (flags & __GFP_ZERO) memset(block, 0, pool->size);
    if (ciuki_vmw_port) ciuki_vmw_port->pool_blocks++;
    return block;
}

void ciuki_vmw_dma_pool_free(struct dma_pool *pool, void *vaddr, dma_addr_t dma)
{
    for (struct dma_chunk *c = pool->chunks; c; c = c->next) {
        u8 *b = vaddr;
        if (b < c->vaddr || b >= c->vaddr + pool->allocation) continue;
        unsigned offset = (unsigned)(b - c->vaddr);
        if (c->dma + offset != dma || !c->in_use) {
            WARN(1, "dma_pool_free %s, %p (bad dma)\n", pool->name, vaddr);
            return;
        }
        *(unsigned *)b = c->offset;
        c->offset = offset;
        c->in_use--;
        if (ciuki_vmw_port && ciuki_vmw_port->pool_blocks) ciuki_vmw_port->pool_blocks--;
        return;
    }
    WARN(1, "dma_pool_free %s, %p not found\n", pool->name, vaddr);
}

void ciuki_vmw_dma_pool_destroy(struct dma_pool *pool)
{
    if (!pool) return;
    struct dma_chunk *c = pool->chunks;
    while (c) {
        struct dma_chunk *next = c->next;
        if (c->in_use) WARN(1, "%s: dma_pool_destroy, %p busy\n", pool->name, c->vaddr);
        else {
            dma_free_coherent(pool->dev, pool->allocation, c->vaddr, c->dma);
            kfree(c);
        }
        c = next;
    }
    kfree(pool);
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

/* drm_sysfs.c: no sysfs, no uevent listeners. */
void drm_sysfs_hotplug_event(struct drm_device *dev) { (void)dev; }

/* drm_framebuffer.c / drm_mode_object.c / drm_modeset_lock.c with an empty
 * mode-object registry (the KMS units stay uncompiled, D3 (b)):
 * drm_framebuffer_lookup (:1007-1020) finds nothing, so the presentation
 * ioctls answer upstream's "Invalid framebuffer id" -ENOENT; the lock-all
 * pair is bookkeeping, as every lock of the single-operation layer. */
struct drm_framebuffer *drm_framebuffer_lookup(struct drm_device *dev, struct drm_file *file_priv, uint32_t id)
{
    (void)dev; (void)file_priv; (void)id;
    return NULL;
}
void drm_mode_object_put(struct drm_mode_object *obj) { (void)obj; }
void drm_modeset_lock_all(struct drm_device *dev) { (void)dev; }
void drm_modeset_unlock_all(struct drm_device *dev) { (void)dev; }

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
