/* Linux v3.3 io_mapping_create_wc for destructive pre-TTM BIOS scripts,
 * with the shared registry as whole-aperture owner. No scanout takeover.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/mm.h>
#include <ciuki/pci_aperture.h>

static struct {
    const struct pci_func *function;
    int claim, error;
    gen_t generation;
    void *mapping;
    uint32_t bytes;
    bool held, active, busy;
} aperture;

static bool requester(const struct pci_func *p)
{
    const struct pci_func *f = aperture.function;
    return p && f && p->bus == f->bus && p->dev == f->dev && p->fn == f->fn &&
        p->vendor == f->vendor && p->device == f->device;
}
static bool aperture_idle(int h, gen_t generation)
{
    return aperture.held && aperture.claim == h && aperture.generation == generation && !aperture.mapping;
}
static int release(void)
{
    if (aperture.mapping) {
        vmm_iounmap(aperture.mapping, aperture.bytes);
        aperture.mapping = NULL;
    }
    int e = aperture.active ? registry_quiesce(aperture.claim, aperture.generation, aperture_idle) : 0;
    if (!e) e = registry_release(aperture.claim, aperture.generation);
    if (e) {
        (void)registry_quarantine(aperture.claim, aperture.generation);
        aperture.error = -EIO;
        return -EIO;
    }
    aperture.held = aperture.active = false;
    aperture.function = NULL;
    aperture.bytes = 0;
    return 0;
}
void *pci_bios_aperture_map(const struct pci_func *p, unsigned bar, uint32_t bytes)
{
    if (!p || bar >= 6 || !bytes || (bytes & (PAGE_SIZE - 1))) return NULL;
    if (__atomic_exchange_n(&aperture.busy, true, __ATOMIC_ACQ_REL)) return NULL;
    void *result = NULL;
    if (aperture.held || aperture.error) goto done;
    const struct pci_func *f = NULL;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *c = pci_get(i);
        if (c && c->bus == p->bus && c->dev == p->dev && c->fn == p->fn &&
            c->vendor == p->vendor && c->device == p->device) { f = c; break; }
    }
    if (!f || (f->header_type & 0x7f) || bytes != pci_bar_bytes(f, bar)) goto done;
    uint32_t flags = pci_bar_flags(f, bar), base = f->bar[bar] & ~15u;
    if (!(flags & PCI_RES_MEM) || (flags & (PCI_RES_MEM_64 | PCI_RES_UNSET | PCI_RES_DISABLED)) ||
        base < 0x100000 || (base & (PAGE_SIZE - 1)) || (uint64_t)base + bytes > UINT32_MAX) goto done;
    const struct ciuki_boot_info *boot = bootinfo_get();
    if (!boot || boot->e820_count > CIUKI_E820_MAX ||
        (base < boot->kernel_end && (uint64_t)base + bytes > boot->kernel_start)) goto done;
    for (unsigned i = 0; i < boot->e820_count; i++) {
        const struct ciuki_e820 *e = &boot->e820[i];
        if (e->length > UINT64_MAX - e->base || (e->type == CBI_E820_RAM && base < e->base + e->length &&
            (uint64_t)base + bytes > e->base)) goto done;
    }
    int h = registry_claim(RES_MMIO, base, base + bytes, "pci-bios-aperture", false);
    if (h < 0) goto done;
    aperture.claim = h;
    aperture.generation = registry_get((unsigned)h)->generation;
    aperture.held = true;
    aperture.function = f;
    aperture.bytes = bytes;
    int applied = VMM_CACHE_UC;
    aperture.mapping = vmm_ioremap(base, bytes, VMM_CACHE_WC, &applied);
    if (!aperture.mapping) { (void)release(); goto done; }
    if (registry_activate(h, aperture.generation)) {
        /* Activation uncertainty is not authority to release a mapping. */
        vmm_iounmap(aperture.mapping, bytes);
        aperture.mapping = NULL;
        (void)registry_quarantine(h, aperture.generation);
        aperture.error = -EIO;
        goto done;
    }
    aperture.active = true;
    result = aperture.mapping;
done:
    __atomic_store_n(&aperture.busy, false, __ATOMIC_RELEASE);
    return result;
}
int pci_bios_aperture_unmap(const struct pci_func *p, void *mapping, uint32_t bytes)
{
    if (__atomic_exchange_n(&aperture.busy, true, __ATOMIC_ACQ_REL)) return -EBUSY;
    int e = -EINVAL;
    if (aperture.error) e = aperture.error;
    else if (aperture.held && requester(p) && mapping && mapping == aperture.mapping && bytes == aperture.bytes)
        e = release();
    __atomic_store_n(&aperture.busy, false, __ATOMIC_RELEASE);
    return e;
}
int pci_bios_aperture_status(const struct pci_func *p)
{
    return aperture.function && !requester(p) ? -ENODEV : aperture.error;
}
int pci_bios_aperture_idle(void)
{
    return __atomic_load_n(&aperture.busy, __ATOMIC_ACQUIRE) || aperture.held || aperture.error ? -EBUSY : 0;
}
