/* SPDX-License-Identifier: GPL-2.0-only
 * Private owner-bound conventional PCI backend. No Linux object crosses
 * this boundary. The caller holds the display owner's reservation;
 * CF8/CFC is additionally serialized against interrupt users.
 */
#ifndef CIUKI_NV_MESA_PCI_H
#define CIUKI_NV_MESA_PCI_H
#include <ciuki/registry.h>
#include <ciuki/display_driver.h>
#include <ciuki/cpu.h>
static inline int nv2d_pci_master_command(int enabled)
{
    const struct pci_func *p = display_driver_owner();
    if (!p) return -ENODEV;
    uint32_t f = irq_save();
    uint32_t address = inl(0xcf8);
    outl(0xcf8, 0x80000000u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8);
    bool bound = inl(0xcfc) == ((uint32_t)p->device << 16 | p->vendor);
    outl(0xcf8, 0x80000004u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8);
    uint16_t old = cpu_inw(0xcfc), next = enabled ? (old | 4u) : (old & ~4u);
    int e = !bound ? -ENODEV : old == 0xffffu || (enabled && !(old & 2u)) ? -EIO : 0;
    if (!e) { cpu_outw(0xcfc, next); if (cpu_inw(0xcfc) != next) e = -EIO; }
    outl(0xcf8,address);
    irq_restore(f);
    return e;
}
/* fx-gpunv review r1 finding 3 (2026-12-20): fault containment of the
 * bound owner after a failed power transition (a resume that did not
 * complete, a suspend that faulted after the owner's proof). One Command
 * write turns bus mastering off (bit 2, Linux pci_clear_master) and sets
 * Interrupt Disable (bit 10, PCI_COMMAND_INTX_DISABLE 0x400 of Linux
 * include/uapi/linux/pci_regs.h, as pci_intx(dev, 0) writes it; PCI Local
 * Bus 2.3 and later), so a half-initialised function neither masters the
 * bus nor asserts INTx on a line it may share once its handler stops
 * running. Configuration space still answers in D3hot (PCI Bus Power
 * Management Interface 1.2, 5.4.1), so this works in every state the
 * failure can leave. Linux leaves the function to the PM core; this is a
 * CiukiOS containment requirement. 0 when bus mastering reads back off;
 * *command is the read-back (bit 10 reads 0 on a function before PCI 2.3,
 * which hardwires it: the caller records it). */
static inline int nv2d_pci_contain(uint16_t *command)
{
    *command = 0xffffu;
    const struct pci_func *p = display_driver_owner();
    if (!p) return -ENODEV;
    uint32_t f = irq_save();
    uint32_t address = inl(0xcf8);
    outl(0xcf8, 0x80000000u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8);
    bool bound = inl(0xcfc) == ((uint32_t)p->device << 16 | p->vendor);
    outl(0xcf8, 0x80000004u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8);
    uint16_t old = bound ? cpu_inw(0xcfc) : 0xffffu;
    int e = !bound ? -ENODEV : old == 0xffffu ? -EIO : 0;
    if (!e) {
        cpu_outw(0xcfc, (uint16_t)((old & ~4u) | 0x400u));
        *command = cpu_inw(0xcfc);
        if (*command == 0xffffu || (*command & 4u)) e = -EIO;
    }
    outl(0xcf8, address);
    irq_restore(f);
    return e;
}
/* PCI configuration mechanism #1, with the global CF8/CFC pair protected
 * against interrupt users. The registry supplies identities, not writable
 * address authority for arbitrary functions. Original nForce detection may
 * read enumerated peers; every write is limited to the bound owner. */
static inline const struct pci_func *nv2d_pci_function(bool lost, uint16_t bdf)
{
    const struct pci_func *owner=display_driver_owner();
    if (!owner || lost) return NULL;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (p && bdf==((unsigned)p->bus<<8 | (unsigned)p->dev<<3 | p->fn)) return p;
    }
    return NULL;
}
static inline int nv2d_pci_read(bool lost, uint16_t bdf, unsigned offset, unsigned width, uint32_t *value)
{
    if (!value || (width!=1 && width!=2 && width!=4) || offset>256-width || (offset&(width-1))) return -EINVAL;
    *value=UINT32_MAX;
    const struct pci_func *p=nv2d_pci_function(lost,bdf);
    if (!p) return -ENODEV;
    uint32_t flags=irq_save(), saved=inl(0xcf8);
    uint32_t address=0x80000000u | (uint32_t)bdf<<8;
    outl(0xcf8,address);
    int e=inl(0xcfc)!=((uint32_t)p->device<<16 | p->vendor) ? -ENODEV : 0;
    if (!e) {
        outl(0xcf8,address | (offset&~3u));
        uint32_t v=inl(0xcfc) >> ((offset&3u)*8);
        *value=width==4 ? v : v & ((1u<<(width*8))-1u);
    }
    outl(0xcf8,saved);irq_restore(flags);
    return e;
}
static inline int nv2d_pci_write(bool lost, uint16_t bdf, unsigned offset, unsigned width, uint32_t value)
{
    if ((width!=1 && width!=2 && width!=4) || offset>256-width || (offset&(width-1))) return -EINVAL;
    const struct pci_func *p=nv2d_pci_function(lost,bdf), *owner=display_driver_owner();
    if (!p || !owner || p->bus!=owner->bus || p->dev!=owner->dev || p->fn!=owner->fn ||
        p->vendor!=owner->vendor || p->device!=owner->device) return -EACCES;
    uint32_t flags=irq_save(), saved=inl(0xcf8);
    uint32_t address=0x80000000u | (uint32_t)bdf<<8;
    outl(0xcf8,address);
    int e=inl(0xcfc)!=((uint32_t)p->device<<16 | p->vendor) ? -ENODEV : 0;
    if (!e) {
        outl(0xcf8,address | (offset&~3u));
        /* Subword writes MUST NOT read/modify/write adjacent W1C status. */
        if (width==1) outb(0xcfc+(offset&3u),(uint8_t)value);
        else if (width==2) cpu_outw(0xcfc+(offset&2u),(uint16_t)value);
        else outl(0xcfc,value);
    }
    outl(0xcf8,saved);irq_restore(flags);
    return e;
}
#endif
