/* SPDX-License-Identifier: GPL-2.0-only
 * Conventional PCI services for the private v3.3 personality. Ordering is
 * from drivers/pci/pci.c (v3.3), pci_save_state/pci_restore_state and
 * pci_raw_set_power_state. The owner mediates config access; peer handles
 * are read-only. No Linux PCI object escapes this personality.
 */
#include "port.h"

static void config_fault(struct ciuki_nv_port *p, const char *reason)
{
    if (!p || p->lost) return;
    /* Config may have vanished or the device may be in D3. Do not touch
     * MMIO while containing this failure. Retain the complete instance. */
    p->lost = 1;
    int e = p->io->bus_master ? p->io->bus_master(p->io->ctx, 0) : -ENODEV;
    printk(KERN_ERR "nouveau port: quarantine reason=%s dma_disable=%d (resources retained)\n", reason, e);
}

static int known(struct ciuki_nv_port *p, struct pci_dev *d)
{
    if (!p || !d) return 0;
    if (d == &p->pdev) return 1;
    for (unsigned i = 0; i < p->pci_peer_count; i++)
        if (d == &p->pci_peers[i]) return 1;
    return 0;
}

static int read_config(struct pci_dev *d, int offset, unsigned width, u32 *out)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!out) return -EINVAL;
    *out = 0xffffffffu;
    if (offset < 0 || offset + width > 256 || (offset & (width - 1))) return -EINVAL;
    if (!known(p, d) || !p->io->pci_read) return -ENODEV;
    if (p->lost) return -EIO;
    u32 id;
    int e = p->io->pci_read(p->io->ctx, d->bdf, 0, 4, &id);
    if (!e && id != ((u32)d->device << 16 | d->vendor)) e = -ENODEV;
    if (!e) e = p->io->pci_read(p->io->ctx, d->bdf, offset, width, out);
    /* A vanished bound function invalidates every MMIO/DMA authority. A
     * peer's absence is an ordinary detection refusal. */
    if (e && d == &p->pdev) config_fault(p, "pci_config_read");
    return e;
}

static int write_config(struct pci_dev *d, int offset, unsigned width, u32 value)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    u32 old;
    if (!p || d != &p->pdev || !p->io->pci_write) return -EACCES;
    int e = read_config(d, offset, width, &old);
    if (e) return e;
    e = p->io->pci_write(p->io->ctx, d->bdf, offset, width, value);
    if (e) config_fault(p, "pci_config_write");
    return e;
}

int ciuki_nv_pci_read_config_dword(struct pci_dev *d, int o, u32 *v)
{ return read_config(d, o, 4, v); }
int ciuki_nv_pci_write_config_dword(struct pci_dev *d, int o, u32 v)
{ return write_config(d, o, 4, v); }
int pci_read_config_word(struct pci_dev *d, int o, u16 *v)
{
    if (!v) return -EINVAL;
    u32 data; int e = read_config(d, o, 2, &data); *v = (u16)data; return e;
}
int pci_write_config_word(struct pci_dev *d, int o, u16 v)
{ return write_config(d, o, 2, v); }

struct pci_dev *pci_get_bus_and_slot(unsigned bus, unsigned devfn)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->lost || !p->io->pci_read || bus > 255 || devfn > 255) return NULL;
    u16 bdf = bus << 8 | devfn;
    if (bdf == p->pdev.bdf) return &p->pdev;
    for (unsigned i = 0; i < p->pci_peer_count; i++)
        if (p->pci_peers[i].bdf == bdf) return &p->pci_peers[i];
    u32 id, cls;
    if (p->pci_peer_count == ARRAY_SIZE(p->pci_peers) ||
        p->io->pci_read(p->io->ctx, bdf, 0, 4, &id) || (id & 0xffff) == 0xffff ||
        p->io->pci_read(p->io->ctx, bdf, 8, 4, &cls)) return NULL;
    struct pci_dev *d = &p->pci_peers[p->pci_peer_count++];
    *d = (struct pci_dev){.bdf = bdf, .vendor = id, .device = id >> 16, .class = cls >> 8};
    return d;
}
/* Handles are port-owned cached identities, not independently allocated
 * devices. A put cannot invalidate another original caller's reference. */
void pci_dev_put(struct pci_dev *d) { (void)d; }

int pci_find_capability(struct pci_dev *d, int cap)
{
    u32 status, at, head;
    if (read_config(d, 6, 2, &status) || !(status & 0x10) || read_config(d, 0x34, 1, &at)) return 0;
    uint64_t visited = 0;
    while (at) {
        /* v3.3 __pci_find_next_cap_ttl ignores reserved pointer bits and
         * bounds a broken list without rejecting an otherwise usable GPU. */
        if (at < 0x40) return 0;
        at &= ~3u;
        if (visited & (1ULL << (at / 4))) return 0;
        visited |= 1ULL << (at / 4);
        if (read_config(d, at, 2, &head)) return 0;
        if ((head & 0xff) == 0xff) return 0;
        if ((head & 0xff) == (unsigned)cap) return (int)at;
        at = head >> 8;
    }
    return 0;
}

static int save_word(struct pci_dev *d, unsigned offset)
{
    if (offset > 254 || d->saved_cap_count >= ARRAY_SIZE(d->saved_caps)) return -EINVAL;
    unsigned i = d->saved_cap_count;
    int e = pci_read_config_word(d, offset, &d->saved_caps[i].control);
    if (!e) { d->saved_caps[i].offset = offset; d->saved_cap_count++; }
    return e;
}

int pci_save_state(struct pci_dev *d)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || d != &p->pdev) return -ENODEV;
    d->state_saved = false; d->saved_cap_count = 0;
    for (unsigned i = 0; i < 16; i++) {
        int e = pci_read_config_dword(d, i * 4, &d->saved_config[i]); if (e) return e;
    }
    if ((d->saved_config[3] >> 16) & 0x7f) return -EINVAL; /* normal header */
    int cap = pci_find_capability(d, 0x10); /* PCIe controls, before the header */
    if (cap) {
        u16 flags;
        if (pci_read_config_word(d, cap + 2, &flags)) return -EIO;
        unsigned type = (flags >> 4) & 15, version = flags & 15;
        if (save_word(d, cap + 8)) return -EIO;
        if ((version > 1 || type == 4 || type == 0 || type == 1) && save_word(d, cap + 16)) return -EIO;
        if ((version > 1 || type == 4 || (type == 6 && (flags & 0x100))) && save_word(d, cap + 24)) return -EIO;
        if ((version > 1 || type == 4 || type == 10) && save_word(d, cap + 28)) return -EIO;
        if ((flags & 15) > 1)
            for (unsigned i = 40; i <= 56; i += 8) if (save_word(d, cap + i)) return -EIO;
    }
    cap = pci_find_capability(d, 7); /* PCI-X command */
    if (cap && save_word(d, cap + 2)) return -EIO;
    /* AGP enable/restore belongs to requester-bound agpgart, after D0,
     * never to an uncoordinated config-space replay. */
    if (p->lost) return -EIO;
    d->state_saved = true;
    return 0;
}

static int restore(struct pci_dev *d, unsigned offset, unsigned width, u32 value)
{
    u32 got;
    int e = read_config(d, offset, width, &got);
    if (!e && got != value) e = write_config(d, offset, width, value);
    if (!e) e = read_config(d, offset, width, &got);
    if (!e && got != value) { config_fault(ciuki_nv_current, "pci_restore_readback"); e = -EIO; }
    return e;
}

void pci_restore_state(struct pci_dev *d)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || d != &p->pdev || !d->state_saved || p->lost || p->pci_d3) return;
    u16 command;
    if (pci_read_config_word(d, 4, &command) || restore(d, 4, 2, command & ~7u)) return;
    for (unsigned i = 0; i < d->saved_cap_count; i++)
        if (restore(d, d->saved_caps[i].offset, 2, d->saved_caps[i].control)) return;
    /* Header type 0 only. BARs/ROM before decode/master. Never replay
     * status W1C, identity, class, subsystem ID or capability pointer. */
    if (restore(d, 0x30, 4, d->saved_config[12])) return;
    for (int i = 9; i >= 4; i--) if (restore(d, i * 4, 4, d->saved_config[i])) return;
    if (restore(d, 0x0c, 2, d->saved_config[3] & 0xffff) ||
        restore(d, 0x3c, 1, d->saved_config[15] & 0xff) ||
        restore(d, 4, 2, d->saved_config[1] & 0xffff)) return;
    d->state_saved = false;
}

void pci_disable_device(struct pci_dev *d)
{
    u16 command;
    if (pci_read_config_word(d, 4, &command)) return;
    (void)restore(d, 4, 2, command & ~7u);
}
int pci_enable_device(struct pci_dev *d)
{
    if (ciuki_nv_current && ciuki_nv_current->pci_d3) return -EBUSY;
    u16 command;
    int e = pci_read_config_word(d, 4, &command);
    if (e) return e;
    /* MMIO required; preserve inherited VGA I/O decode, DMA explicit. */
    return restore(d, 4, 2, command | 2u);
}

int pci_set_power_state(struct pci_dev *d, int state)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || d != &p->pdev || (state != PCI_D0 && state != PCI_D3hot)) return -EINVAL;
    int cap = pci_find_capability(d, 1);
    if (!cap || cap > 248 || !p->io->delay_us) return p->lost ? -EIO : -ENODEV;
    u16 csr, command;
    if (pci_read_config_word(d, cap + 4, &csr)) return -EIO;
    unsigned old = csr & 3;
    if (old == (unsigned)state) { p->pci_d3 = state == PCI_D3hot; return 0; }
    if (state == PCI_D3hot) {
        if (p->irq_routed) return -EBUSY; /* synchronous detach first */
        if (pci_read_config_word(d, 4, &command)) return -EIO;
        if ((command & 7) || !d->state_saved) return -EBUSY;
    }
    /* Clear PME status in the value, so W1C status is preserved. From D3
     * Linux clears PME enable as well on the transition to D0. */
    u16 next = old == PCI_D3hot ? 0 : (csr & ~0x8003u) | state;
    int e = pci_write_config_word(d, cap + 4, next);
    if (e) return e;
    /* Treat the transition as inaccessible even before readback/delay. */
    p->pci_d3 = true;
    if (old == PCI_D3hot || state == PCI_D3hot) p->io->delay_us(p->io->ctx, 10000);
    else if (old == 2) p->io->delay_us(p->io->ctx, 200);
    if (pci_read_config_word(d, cap + 4, &csr)) return -EIO;
    if ((csr & 3) != (unsigned)state) { config_fault(p, "pci_power_readback"); return -EIO; }
    p->pci_d3 = state == PCI_D3hot;
    return 0;
}
