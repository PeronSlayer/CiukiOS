/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nvvieux: v3.3 PCI ROM and VBIOS memory-test services. All device
 * ownership/mapping is the platform's (nv_mesa_io); no PCI BAR probing or
 * unowned framebuffer mapping occurs inside the Linux personality. */
#include "port.h"
#include "nouveau_drv.h"

int pci_enable_rom(struct pci_dev *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || dev != &p->pdev || !p->in_bios || p->lost || !p->io->rom_copy) return -ENODEV;
    if (p->rom_snapshot) return -EBUSY;
    void *snapshot = kmalloc(NV_PROM_SIZE, GFP_KERNEL);
    if (!snapshot) return -ENOMEM;
    int n = p->io->rom_copy(p->io->ctx, snapshot, NV_PROM_SIZE);
    if (n <= 0 || n > NV_PROM_SIZE) {
        kfree(snapshot);
        if (n == -EIO) {
            p->bios_error = n;
            ciuki_nv_fail(p, "rom_owner");
        }
        return n < 0 ? n : -EINVAL;
    }
    p->rom_snapshot = snapshot;
    p->rom_bytes = (u32)n;
    return 0;
}

void *pci_map_rom(struct pci_dev *dev, size_t *bytes)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!bytes) return NULL;
    *bytes = 0;
    if (!p || dev != &p->pdev || !p->in_bios || p->lost || !p->rom_snapshot) return NULL;
    *bytes = p->rom_bytes;
    return p->rom_snapshot;
}

void pci_unmap_rom(struct pci_dev *dev, void *mapping)
{
    /* The bounded snapshot lives from enable until disable, like a PCI
     * ROM shadow. The platform already restored hardware decoding. */
    (void)dev; (void)mapping;
}

void pci_disable_rom(struct pci_dev *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || dev != &p->pdev) return;
    kfree(p->rom_snapshot);
    p->rom_snapshot = NULL;
    p->rom_bytes = 0;
}

struct io_mapping *io_mapping_create_wc(resource_size_t base, unsigned long bytes)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p) return NULL;
    if (!p->in_bios || p->lost || base != p->cfg.bar1 || bytes != p->cfg.bar1_bytes ||
        !bytes || (bytes & (PAGE_SIZE - 1)) || !p->io->bios_fb_map || !p->io->bios_fb_unmap) {
        p->bios_error = -ENODEV;
        return NULL;
    }
    struct io_mapping *m = kmalloc(sizeof(*m), GFP_KERNEL);
    if (!m) { p->bios_error = -ENOMEM; return NULL; }
    m->base = base;
    m->size = bytes;
    m->mapping = p->io->bios_fb_map(p->io->ctx, (u32)bytes);
    if (!m->mapping) {
        kfree(m); p->bios_error = -ENOMEM;
        if (p->io->bios_fb_status && p->io->bios_fb_status(p->io->ctx)) {
            p->bios_error = -EIO;
            ciuki_nv_fail(p, "bios_aperture");
        }
        return NULL;
    }
    return m;
}

void io_mapping_free(struct io_mapping *m)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!m || !p) return;
    p->io->bios_fb_unmap(p->io->ctx, m->mapping, (u32)m->size);
    if (p->io->bios_fb_status && p->io->bios_fb_status(p->io->ctx)) {
        p->bios_error = -EIO;
        ciuki_nv_fail(p, "bios_aperture");
    }
    kfree(m);
}

void *io_mapping_map_atomic_wc(struct io_mapping *m, unsigned long offset)
{
    if (!m || (offset & (PAGE_SIZE - 1)) || offset >= m->size) return NULL;
    return (char *)m->mapping + offset;
}

void io_mapping_unmap_atomic(void *p) { (void)p; }
