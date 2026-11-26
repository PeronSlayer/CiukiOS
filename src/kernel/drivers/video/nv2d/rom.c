/* SPDX-License-Identifier: GPL-2.0-only
 * Linux v3.3 drivers/pci/rom.c semantics over the CiukiOS resource owner.
 * Unlike pci_assign_resource, this borrower never relocates/sizes a live BAR.
 * Bounded PCIR traversal also rejects zero lengths and out-of-window headers.
 * See docs/validation/fx-nvvieux.md, Round 8, for source/difference audit. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/abi.h>
#include "rom.h"

static struct {
    bool busy, held, active, restored, failed;
    int handle;
    gen_t generation;
    void *mapping;
    uint32_t mapped_bytes;
} rom;

static uint32_t config_read(const struct pci_func *p, unsigned reg)
{
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000000u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 |
         (uint32_t)p->fn << 8 | reg);
    uint32_t value = inl(0xcfc);
    irq_restore(f);
    return value;
}
static bool config_write(const struct pci_func *p, unsigned reg, uint32_t value)
{
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000000u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 |
         (uint32_t)p->fn << 8 | reg);
    outl(0xcfc, value);
    bool ok = inl(0xcfc) == value;
    irq_restore(f);
    return ok;
}
static bool assigned_extent(uint32_t base, uint32_t bytes)
{
    const struct ciuki_boot_info *boot = bootinfo_get();
    uint64_t end = (uint64_t)base + bytes;
    if (!boot || base < 0x100000 || !bytes || (bytes & (bytes - 1)) || (base & (bytes - 1)) ||
        end > UINT32_MAX || (base < boot->kernel_end && end > boot->kernel_start)) return false;
    for (unsigned i = 0; i < boot->e820_count; i++) {
        const struct ciuki_e820 *e = &boot->e820[i];
        uint64_t limit = e->base + e->length;
        if (limit < e->base || (e->type == CBI_E820_RAM && base < limit && end > e->base)) return false;
    }
    return true;
}
static unsigned read16(const volatile uint8_t *p)
{
    return p[0] | (unsigned)p[1] << 8;
}
/* Linux pci_get_rom_size walks PCIR length (+10h) and last-image (+15h).
 * Validate every offset before an MMIO read and require forward progress. */
static int image_bytes(const volatile uint8_t *p, uint32_t mapped, uint32_t window)
{
    uint32_t at = 0;
    for (;;) {
        if (mapped - at < 0x1a) return mapped < window ? -ENOSPC : -EINVAL;
        if (p[at] != 0x55 || p[at + 1] != 0xaa) return -EINVAL;
        uint32_t pcir = read16(p + at + 0x18), left = mapped - at;
        if (pcir < 0x1a || pcir > left || left - pcir < 0x16) return -EINVAL;
        const volatile uint8_t *h = p + at + pcir;
        if (h[0] != 'P' || h[1] != 'C' || h[2] != 'I' || h[3] != 'R') return -EINVAL;
        uint32_t n = read16(h + 0x10) * 512u;
        if (!n || n < pcir + 0x16) return -EINVAL;
        if (n > window - at) return -EINVAL;
        if (n > left) return -ENOSPC;
        at += n;
        if (h[0x15] & 0x80) return (int)at;
    }
}
static bool unused(int h, gen_t generation)
{
    return rom.held && h == rom.handle && generation == rom.generation &&
        rom.restored && !rom.mapping;
}
static int finish(int result)
{
    if (rom.mapping) {
        vmm_iounmap(rom.mapping, rom.mapped_bytes);
        rom.mapping = NULL;
    }
    if (rom.held) {
        int e = rom.restored ? 0 : -EIO;
        if (!e && rom.active) e = registry_quiesce(rom.handle, rom.generation, unused);
        if (!e) e = registry_release(rom.handle, rom.generation);
        if (e) {
            registry_quarantine(rom.handle, rom.generation);
            rom.failed = true;
            result = -EIO; /* The retained claim vetoes reuse and module unload. */
        } else rom.held = rom.active = false;
    }
    __atomic_store_n(&rom.busy, false, __ATOMIC_RELEASE);
    return result;
}
int nv2d_rom_copy(const struct pci_func *requester, void *out, uint32_t capacity)
{
    if (!requester || !out || capacity < 0x30 || capacity > 65536) return -EINVAL;
    if (__atomic_exchange_n(&rom.busy, true, __ATOMIC_ACQ_REL)) return -EBUSY;
    if (rom.held || rom.failed) {
        __atomic_store_n(&rom.busy, false, __ATOMIC_RELEASE);
        return -EIO; /* Never retry a retained ownership transaction implicitly. */
    }
    const struct pci_func *p = NULL;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *f = pci_get(i);
        if (f && f->bus == requester->bus && f->dev == requester->dev && f->fn == requester->fn &&
            f->vendor == requester->vendor && f->device == requester->device) { p = f; break; }
    }
    if (!p || p->vendor != 0x10de || p->class_code != 3 || (p->header_type & 0x7f)) return finish(-ENODEV);
    if (config_read(p, 0) != ((uint32_t)p->device << 16 | p->vendor)) return finish(-ENODEV);
    /* Do not enable memory space, DMA or overwrite W1C PCI status bits. */
    uint32_t command = config_read(p, 4);
    if ((command & 0xffffu) == 0xffffu || !(command & 2u)) return finish(-ENODEV);
    uint32_t old = config_read(p, 0x30), base = old & ~0x7ffu;
    uint32_t bytes = pci_bar_bytes(p, PCI_BAR_ROM), flags = pci_bar_flags(p, PCI_BAR_ROM);
    if (old == UINT32_MAX || !(flags & PCI_RES_MEM) || (flags & (PCI_RES_UNSET | PCI_RES_DISABLED)) ||
        !assigned_extent(base, bytes)) return finish(-ENODEV);
    int h = registry_claim(RES_MMIO, base, base + bytes, "nvidia-rom", false);
    if (h < 0) return finish(h);
    rom.handle = h;
    rom.generation = registry_get((unsigned)h)->generation;
    rom.held = true;
    rom.restored = true; /* No config mutation until both claim and mapping exist. */
    rom.mapped_bytes = capacity < bytes ? capacity : bytes;
    int applied = VMM_CACHE_UC;
    rom.mapping = vmm_ioremap(base, rom.mapped_bytes, VMM_CACHE_UC, &applied);
    if (!rom.mapping) return finish(-ENOMEM);
    if (registry_activate(h, rom.generation)) { rom.restored = false; return finish(-EIO); }
    rom.active = true;
    rom.restored = false;
    bool enabled = config_write(p, 0x30, old | 1u);
    int n = enabled ? image_bytes(rom.mapping, rom.mapped_bytes, bytes) : -ENODEV;
    if (n > 0) {
        const volatile uint8_t *s = rom.mapping;
        uint8_t *d = out;
        for (int i = 0; i < n; i++) d[i] = s[i];
    }
    /* Even a failed enable/read-back can have changed the actual decoder. */
    rom.restored = config_write(p, 0x30, old);
    return finish(n);
}
int nv2d_rom_unload_ready(void)
{
    return __atomic_load_n(&rom.busy, __ATOMIC_ACQUIRE) || rom.failed || rom.held || rom.mapping ? -EBUSY : 0;
}
