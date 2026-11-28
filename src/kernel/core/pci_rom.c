/* SPDX-License-Identifier: GPL-2.0-only
 * Linux v3.3 drivers/pci/rom.c semantics over the CiukiOS resource owner.
 * Assign an unassigned ROM in the existing parent memory windows, without
 * relocating/sizing a live BAR. See validation fx-nvvieux, Round 10.
 * Bounded PCIR traversal also rejects zero lengths and out-of-window headers.
 * See docs/validation/fx-nvvieux.md, Rounds 8 and 10, for the difference audit. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/abi.h>
#include <ciuki/pci_rom.h>

static struct {
    bool busy, held, active, restored, failed;
    int handle;
    gen_t generation;
    void *mapping;
    uint32_t mapped_bytes;
    void *shadow_window;
    uint32_t shadow_bytes;
    struct {
        const struct pci_func *func;
        uint16_t command;
        bool changed;
    } bridges[8];
    unsigned nbridges;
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
/* PCI status is W1C: bridge MEMORY forwarding must use a 16-bit command
 * write. A DWORD read/modify/write would acknowledge unrelated errors. */
static bool command_write(const struct pci_func *p, uint16_t value)
{
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000004u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 |
         (uint32_t)p->fn << 8);
    cpu_outw(0xcfc, value);
    bool ok = (inl(0xcfc) & 0xffffu) == value;
    irq_restore(f);
    return ok;
}
static bool parent_windows(const struct pci_func *p, uint32_t *low, uint32_t *high)
{
    rom.nbridges = 0;
    unsigned bus = p->bus;
    while (bus) {
        const struct pci_func *parent = NULL;
        for (unsigned i = 0; i < pci_count(); i++) {
            const struct pci_func *b = pci_get(i);
            if (!b || (b->header_type & 0x7f) != 1 || b->class_code != 6 || b->subclass != 4) continue;
            uint32_t buses = config_read(b, 0x18);
            if (((buses >> 8) & 255u) != bus) continue;
            if (parent || (buses & 255u) != b->bus || ((buses >> 16) & 255u) < bus) return false;
            parent = b;
        }
        if (!parent || rom.nbridges == ARRAY_SIZE(rom.bridges)) return false;
        for (unsigned i = 0; i < rom.nbridges; i++) if (rom.bridges[i].func == parent) return false;
        uint32_t window = config_read(parent, 0x20), cmd = config_read(parent, 4);
        uint32_t start = (window & 0xfff0u) << 16;
        uint32_t end = (window & 0xfff00000u) | 0xfffffu;
        if (window == UINT32_MAX || cmd == UINT32_MAX || start > end || end == UINT32_MAX) return false;
        if (start > *low) *low = start;
        if (end + 1 < *high) *high = end + 1;
        rom.bridges[rom.nbridges].func = parent;
        rom.bridges[rom.nbridges].command = (uint16_t)cmd;
        rom.bridges[rom.nbridges++].changed = false;
        bus = parent->bus;
    }
    return *low < *high;
}
static bool ancestor(const struct pci_func *p)
{
    for (unsigned i = 0; i < rom.nbridges; i++) if (rom.bridges[i].func == p) return true;
    return false;
}
/* Move the candidate down past a conflict. The scan strictly descends and
 * inspects firmware memory, every PCI BAR, other bridges and live claims;
 * a hole in the claim registry alone does not prove unused PCI space. */
static void conflict(uint32_t base, uint32_t bytes, uint64_t start, uint64_t end, uint64_t *ceiling)
{
    if (start < end && base < end && (uint64_t)base + bytes > start && start < *ceiling) *ceiling = start;
}
static uint32_t allocate_extent(const struct pci_func *p, uint32_t bytes, uint32_t low, uint32_t high)
{
    const struct ciuki_boot_info *boot = bootinfo_get();
    if (!boot || boot->e820_count > CIUKI_E820_MAX || !pci_inventory_complete()) return 0;
    uint64_t top = high;
    while (top >= (uint64_t)low + bytes) {
        uint32_t base = (uint32_t)(top - bytes) & ~(bytes - 1u);
        if (base < low) break;
        uint64_t next = (uint64_t)base + bytes;
        conflict(base, bytes, boot->kernel_start, boot->kernel_end, &next);
        for (unsigned i = 0; i < boot->e820_count; i++) {
            const struct ciuki_e820 *e = &boot->e820[i];
            if (e->length > UINT64_MAX - e->base) return 0;
            conflict(base, bytes, e->base, e->base + e->length, &next);
        }
        for (unsigned i = 0; i < pci_count(); i++) {
            const struct pci_func *f = pci_get(i);
            if (!f) return 0;
            for (unsigned b = 0; b < PCI_BAR_SLOTS; b++) {
                uint32_t size = pci_bar_bytes(f, b), flags = pci_bar_flags(f, b);
                if (!size || !(flags & PCI_RES_MEM) || (f == p && b == PCI_BAR_ROM)) continue;
                unsigned reg = b == PCI_BAR_ROM ? ((f->header_type & 0x7f) == 1 ? 0x38 : 0x30) : 0x10 + b * 4;
                uint32_t raw = config_read(f, reg);
                if (raw == UINT32_MAX) return 0;
                uint64_t start = raw & (b == PCI_BAR_ROM ? ~0x7ffu : ~15u);
                if ((flags & PCI_RES_MEM_64) && b < 5) start |= (uint64_t)config_read(f, reg + 4) << 32;
                if (start) conflict(base, bytes, start, start + size, &next);
            }
            if ((f->header_type & 0x7f) == 1 && !ancestor(f)) {
                uint32_t w = config_read(f, 0x20);
                if (w == UINT32_MAX) return 0;
                conflict(base, bytes, (w & 0xfff0u) << 16, ((uint64_t)(w & 0xfff00000u) | 0xfffffu) + 1, &next);
                /* Prefetchable windows can decode the same CPU address. */
                w = config_read(f, 0x24);
                uint64_t start = (w & 0xfff0u) << 16, end = (w & 0xfff00000u) | 0xfffffu;
                if ((w & 15u) == 1) {
                    start |= (uint64_t)config_read(f, 0x28) << 32;
                    end |= (uint64_t)config_read(f, 0x2c) << 32;
                }
                if (end != UINT64_MAX) conflict(base, bytes, start, end + 1, &next);
            }
        }
        for (unsigned i = 0; i < registry_count(); i++) {
            const struct resource *r = registry_get(i);
            if (r && r->type == RES_MMIO && r->state != RS_RELEASED) conflict(base, bytes, r->start, r->end, &next);
        }
        if (next == (uint64_t)base + bytes) return base;
        top = next;
    }
    return 0;
}
static bool assigned_extent(uint32_t base, uint32_t bytes)
{
    const struct ciuki_boot_info *boot = bootinfo_get();
    uint64_t end = (uint64_t)base + bytes;
    if (!boot || boot->e820_count > CIUKI_E820_MAX || base < 0x100000 || !bytes || (bytes & (bytes - 1)) || (base & (bytes - 1)) ||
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
        rom.restored && !rom.mapping && !rom.shadow_window;
}
static int finish(int result)
{
    if (rom.mapping) {
        if (!rom.shadow_window) vmm_iounmap(rom.mapping, rom.mapped_bytes);
        rom.mapping = NULL;
    }
    if (rom.shadow_window) {
        vmm_release_mmio(rom.shadow_window, rom.shadow_bytes);
        rom.shadow_window = NULL;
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
static int bar_copy(const struct pci_func *requester, void *out, uint32_t capacity)
{
    if (!requester || !out || capacity < 0x30 || capacity > 65536) return -EINVAL;
    if (__atomic_exchange_n(&rom.busy, true, __ATOMIC_ACQ_REL)) return -EBUSY;
    if (rom.held || rom.failed) {
        __atomic_store_n(&rom.busy, false, __ATOMIC_RELEASE);
        return -EIO; /* Never retry a retained ownership transaction implicitly. */
    }
    rom.nbridges = 0;
    const struct pci_func *p = NULL;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *f = pci_get(i);
        if (f && f->bus == requester->bus && f->dev == requester->dev && f->fn == requester->fn &&
            f->vendor == requester->vendor && f->device == requester->device) { p = f; break; }
    }
    if (!p || (p->header_type & 0x7f)) return finish(-ENODEV);
    if (config_read(p, 0) != ((uint32_t)p->device << 16 | p->vendor)) return finish(-ENODEV);
    /* Do not enable memory space, DMA or overwrite W1C PCI status bits. */
    uint32_t command = config_read(p, 4);
    if ((command & 0xffffu) == 0xffffu || !(command & 2u)) return finish(-ENODEV);
    uint32_t old = config_read(p, 0x30), base = old & ~0x7ffu;
    uint32_t bytes = pci_bar_bytes(p, PCI_BAR_ROM), flags = pci_bar_flags(p, PCI_BAR_ROM);
    uint32_t low = 0x100000u, high = 0xfec00000u;
    if (old == UINT32_MAX || !(flags & PCI_RES_MEM) || !bytes || (bytes & (bytes - 1)) ||
        !parent_windows(p, &low, &high)) return finish(-ENODEV);
    if (!base || (flags & PCI_RES_UNSET)) base = allocate_extent(p, bytes, low, high);
    if (!assigned_extent(base, bytes) || base < low || (uint64_t)base + bytes > high) return finish(-ENODEV);
    int h = registry_claim(RES_MMIO, base, base + bytes, "pci-rom", false);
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
    bool enabled = true;
    /* Open forwarding root-first; restore child-first after ROM decode is
     * back at its original value. Attempted writes are restored even if
     * their read-back failed. */
    for (unsigned i = rom.nbridges; i && enabled; i--) {
        unsigned b = i - 1;
        if (!(rom.bridges[b].command & 2u)) {
            rom.bridges[b].changed = true;
            enabled = command_write(rom.bridges[b].func, rom.bridges[b].command | 2u);
        }
    }
    if (enabled) enabled = config_write(p, 0x30, base | (old & 0x7feu) | 1u);
    int n = enabled ? image_bytes(rom.mapping, rom.mapped_bytes, bytes) : -ENODEV;
    if (n > 0) {
        const volatile uint8_t *s = rom.mapping;
        uint8_t *d = out;
        for (int i = 0; i < n; i++) d[i] = s[i];
    }
    /* Even a failed enable/read-back can have changed the actual decoder. */
    rom.restored = config_write(p, 0x30, old);
    for (unsigned i = 0; i < rom.nbridges; i++)
        if (rom.bridges[i].changed && !command_write(rom.bridges[i].func, rom.bridges[i].command)) rom.restored = false;
    return finish(n);
}
/* The boot framebuffer and unique VGA IO decoder bind the shadow to the
 * requester. Parent VGA forwarding is checked independently of memory
 * windows: legacy VGA cycles are not ordinary BAR cycles. PCIR identity is
 * checked again on the bytes before any copy reaches the caller. */
static bool shadow_owner(const struct pci_func *p)
{
    const struct ciuki_boot_info *boot = bootinfo_get();
    if (!boot || !boot->fb_phys || !pci_inventory_complete() || boot->e820_count > CIUKI_E820_MAX ||
        (boot->flags & CBI_F_TEXT_MODE) || p->class_code != 3 || p->subclass) return false;
    for (unsigned i = 0; i < boot->e820_count; i++) {
        const struct ciuki_e820 *e = &boot->e820[i];
        if (e->length > UINT64_MAX - e->base ||
            (e->type == CBI_E820_RAM && e->base < 0xd0000 && e->base + e->length > 0xc0000)) return false;
    }
    unsigned vga = 0;
    bool framebuffer = false, found = false;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *f = pci_get(i);
        if (!f) return false;
        if (f->bus == p->bus && f->dev == p->dev && f->fn == p->fn &&
            f->vendor == p->vendor && f->device == p->device) { p = f; found = true; }
        if (f->class_code == 3 && !f->subclass && (config_read(f, 4) & 1u)) vga++;
    }
    if (!found || vga != 1 || config_read(p, 0) != ((uint32_t)p->device << 16 | p->vendor) ||
        (config_read(p, 4) & 3u) != 3u) return false;
    for (unsigned b = 0; b < 6; b++) {
        uint32_t bytes = pci_bar_bytes(p, b), flags = pci_bar_flags(p, b);
        if (!bytes || !(flags & PCI_RES_MEM) || (flags & (PCI_RES_UNSET | PCI_RES_MEM_64))) continue;
        uint32_t base = config_read(p, 0x10 + b * 4) & ~15u;
        if (base && boot->fb_phys >= base && (uint64_t)boot->fb_phys < (uint64_t)base + bytes) framebuffer = true;
    }
    unsigned bus = p->bus;
    for (unsigned depth = 0; bus; depth++) {
        if (depth == ARRAY_SIZE(rom.bridges)) return false;
        const struct pci_func *parent = NULL;
        for (unsigned i = 0; i < pci_count(); i++) {
            const struct pci_func *b = pci_get(i);
            if ((b->header_type & 0x7f) != 1 || b->class_code != 6 || b->subclass != 4) continue;
            uint32_t buses = config_read(b, 0x18);
            if (((buses >> 8) & 255u) == bus) {
                if (parent || (buses & 255u) != b->bus || ((buses >> 16) & 255u) < bus) return false;
                parent = b;
            }
        }
        if (!parent || parent->bus == bus) return false;
        uint32_t control = config_read(parent, 0x3c);
        if (control == UINT32_MAX || !(control & (8u << 16))) return false;
        bus = parent->bus;
    }
    return framebuffer;
}
static int shadow_copy(const struct pci_func *p, void *out, uint32_t capacity, int previous)
{
    if (__atomic_exchange_n(&rom.busy, true, __ATOMIC_ACQ_REL)) return -EBUSY;
    if (rom.failed || rom.held) {
        __atomic_store_n(&rom.busy, false, __ATOMIC_RELEASE);
        return -EIO;
    }
    if (!shadow_owner(p)) return finish(previous);
    /* vmm_init permanently maps the first MiB; generic ioremap correctly
     * refuses those frames. A temporary UC alias must agree with every
     * existing legacy PTE. Never change the direct map's memory type. */
    for (uint32_t page = 0xc0000; page < 0xc0000 + capacity; page += PAGE_SIZE) {
        uint32_t pte = vmm_kernel_pte(KERNEL_VBASE + page);
        /* Bit 7 is the PAT selector in these 4 KiB leaves. */
        if ((pte & (PTE_P | PTE_PCD | PTE_PWT | 0x80u)) != (PTE_P | PTE_PCD | PTE_PWT) ||
            (pte & 0xfffff000u) != page) return finish(-ENODEV);
    }
    int h = registry_claim(RES_MMIO, 0xc0000, 0xd0000, "pci-rom-shadow", false);
    if (h < 0) return finish(h);
    rom.handle = h;
    rom.generation = registry_get((unsigned)h)->generation;
    rom.held = rom.restored = true;
    rom.active = false;
    rom.mapped_bytes = capacity;
    rom.shadow_bytes = PAGE_ALIGN_UP(capacity);
    rom.shadow_window = vmm_reserve_mmio(rom.shadow_bytes);
    rom.mapping = rom.shadow_window ? vmm_replace_mmio(rom.shadow_window, rom.shadow_bytes, 0xc0000, capacity) : NULL;
    if (!rom.mapping) return finish(-ENOMEM);
    if (registry_activate(h, rom.generation)) { rom.restored = false; return finish(-EIO); }
    rom.active = true;
    int n = image_bytes(rom.mapping, capacity, 65536);
    if (n > 0) {
        const volatile uint8_t *s = rom.mapping;
        unsigned at = 0;
        while (at < (unsigned)n) {
            unsigned pcir = at + read16(s + at + 0x18);
            if (read16(s + pcir + 4) != p->vendor || read16(s + pcir + 6) != p->device) return finish(-ENODEV);
            at += read16(s + pcir + 0x10) * 512u;
        }
        uint8_t *d = out;
        for (int i = 0; i < n; i++) d[i] = s[i];
    }
    return finish(n);
}
int pci_rom_copy(const struct pci_func *p, void *out, uint32_t capacity)
{
    int n = bar_copy(p, out, capacity);
    if (n >= 0 || n == -EIO || n == -EBUSY || !p || !out || capacity < 0x30 || capacity > 65536) return n;
    return shadow_copy(p, out, capacity, n);
}
int pci_rom_idle(void)
{
    return __atomic_load_n(&rom.busy, __ATOMIC_ACQUIRE) || rom.failed || rom.held || rom.mapping || rom.shadow_window ? -EBUSY : 0;
}
