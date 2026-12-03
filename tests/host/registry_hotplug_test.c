/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus (docs/design/pccard-cardbus.md 7): the production registry's
 * hot-plug inventory (src/kernel/core/registry.c registry_pci_add /
 * registry_pci_remove / registry_pci_remove_bus) as Device Manager, the
 * network layer and the NDIS host see a CardBus card come and go:
 *   - an added function is in pci_get/pci_count and the inventory copy
 *     (registry_inventory: Device Manager's source) with its BAR sizes, and
 *     the generation moves;
 *   - a subscriber hears the addition after the entry exists and the
 *     removal while the entry still exists (its driver stops first);
 *   - a removed entry that is not the last becomes a tombstone (vendor
 *     0xffff), so the indexes other owners hold (the NDIS host binds by
 *     index) never point at another function; the next card reuses it;
 *   - removing the last entry shrinks the inventory; a renumbered bus drops
 *     every function the boot inventory had there;
 *   - no duplicate; a full inventory refuses and says it is truncated. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define CIUKI_CPU_H
#include <stdint.h>
#include <stdbool.h>
static uint32_t irq_save(void);
static void irq_restore(uint32_t);
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
#include <ciuki/kernel.h>
#include <ciuki/sync.h>

static uint32_t eflags = 0x200;
static uint32_t irq_save(void) { uint32_t f = eflags; eflags = 0; return f; }
static void irq_restore(uint32_t f) { eflags = f; }
static uint32_t read_eflags(void) { return eflags; }
static void outb(uint16_t p, uint8_t v) { (void)p; (void)v; }
static void cpu_outw(uint16_t p, uint16_t v) { (void)p; (void)v; }
static uint16_t cpu_inw(uint16_t p) { (void)p; return 0; }
static uint32_t cf8;
static void outl(uint16_t port, uint32_t v) { if (port == 0xcf8) cf8 = v; }
/* bus 0: a host bridge and a CardBus bridge; nothing else answers */
static uint32_t inl(uint16_t port)
{
    (void)port;
    unsigned bus = (cf8 >> 16) & 255, dev = (cf8 >> 11) & 31, fn = (cf8 >> 8) & 7, off = cf8 & 0xfc;
    if (bus || fn) return 0xffffffffu;
    if (dev == 0) return off == 0 ? 0x71908086u : off == 8 ? 0x06000003u : 0;
    if (dev == 10) return off == 0 ? 0x04761180u : off == 8 ? 0x06070080u : off == 0x0c ? 0x00020000u : 0;
    return 0xffffffffu;
}

struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
static char last_line[160];
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(last_line, sizeof(last_line), fmt, ap); va_end(ap);
}
bool gen_matches(gen_t a, gen_t b) { return a && a == b; }
static gen_t next_gen = 1;
gen_t gen_alloc(void) { return next_gen++; }
void stackprot_init(void) { }
#include "../../src/kernel/core/registry.c"

static int adds, removes;
static bool present_during;
static struct pci_func heard;
static void subscriber(const struct pci_func *f, bool added)
{

    if (added) adds++; else removes++;
    heard = *f;
    present_during = false;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p->bus == f->bus && p->dev == f->dev && p->fn == f->fn && p->vendor == f->vendor) present_during = true;
    }
}
static int find(uint8_t bus, uint8_t dev, uint8_t fn)
{
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p->bus == bus && p->dev == dev && p->fn == fn && p->vendor != 0xffff) return (int)i;
    }
    return -1;
}
static struct pci_func nic(uint8_t bus, uint8_t fn, uint16_t device)
{
    return (struct pci_func){ .bus = bus, .dev = 0, .fn = fn, .vendor = 0x10ec, .device = device, .class_code = 2,
                              .subclass = 0, .header_type = 0, .irq_line = 10, .irq_pin = 1,
                              .bar = { 0x1401, 0x1c000000 } };
}

int main(void)
{
    assert(!registry_buffers_reserve());
    g_boot.pci_bios = 0x101;
    registry_init();
    assert(pci_count() == 2);
    assert(!registry_pci_hotplug_register(subscriber));
    assert(!registry_pci_hotplug_register(subscriber));      /* registered once */
    struct registry_inventory_copy *copy = calloc(1, sizeof(*copy));
    registry_inventory(copy);
    uint32_t gen = copy->generation;

    uint32_t size[PCI_BAR_SLOTS] = { 256, 256 }, flags[PCI_BAR_SLOTS] = { PCI_RES_IO, PCI_RES_MEM | PCI_RES_SIZEALIGN };
    struct pci_func a = nic(5, 0, 0x8139);
    int slot = registry_pci_add(&a, size, flags);
    assert(slot == 2 && pci_count() == 3 && adds == 1 && present_during);
    assert(pci_bar_bytes(pci_get(2), 0) == 256 && pci_bar_bytes(pci_get(2), 1) == 256);
    assert(pci_bar_flags(pci_get(2), 0) == PCI_RES_IO);
    assert(registry_pci_add(&a, size, flags) == -EINVAL && adds == 1);    /* no duplicate */
    registry_inventory(copy);
    assert(copy->generation != gen && copy->function_count == 3 && copy->functions[2].device == 0x8139);
    gen = copy->generation;

    /* a second function of the card, then the first leaves: tombstone */
    struct pci_func b = nic(5, 1, 0x8169);
    assert(registry_pci_add(&b, size, flags) == 3 && pci_count() == 4);
    const struct pci_func *held = pci_get(3);                 /* the NDIS host's view, by index */
    assert(!registry_pci_remove(5, 0, 0));
    assert(removes == 1 && present_during && heard.device == 0x8139);   /* told while the entry existed */
    assert(pci_count() == 4 && pci_get(2)->vendor == 0xffff && pci_bar_bytes(pci_get(2), 0) == 0);
    assert(pci_get(3) == held && held->device == 0x8169);     /* the other index still means its function */
    assert(find(5, 0, 0) < 0 && registry_pci_remove(5, 0, 0) == -ENOENT);
    registry_inventory(copy);
    assert(copy->generation != gen && copy->functions[2].vendor == 0xffff);

    /* the next card reuses the tombstone */
    struct pci_func c = nic(6, 0, 0x2000);
    assert(registry_pci_add(&c, size, flags) == 2 && pci_count() == 4 && find(6, 0, 0) == 2);

    /* removing the last entries shrinks the inventory past tombstones */
    assert(!registry_pci_remove(5, 0, 1) && pci_count() == 3);
    assert(!registry_pci_remove(6, 0, 0) && pci_count() == 2);

    /* a renumbered CardBus bus drops what the boot inventory had there */
    struct pci_func d = nic(7, 0, 0x3000), e = nic(7, 1, 0x3001), f = nic(9, 0, 0x3002);
    assert(registry_pci_add(&d, size, flags) >= 0 && registry_pci_add(&e, size, flags) >= 0 && registry_pci_add(&f, size, flags) >= 0);
    int before = removes;
    registry_pci_remove_bus(7, 8);
    assert(removes == before + 2 && find(7, 0, 0) < 0 && find(7, 0, 1) < 0 && find(9, 0, 0) >= 0);

    /* full: refused, the inventory says it is truncated */
    unsigned added = 0;
    for (unsigned i = 0; i < 40; i++) {
        struct pci_func g = nic((uint8_t)(20 + i), 0, (uint16_t)(0x4000 + i));
        if (registry_pci_add(&g, size, flags) >= 0) added++;
    }
    assert(pci_count() == 32 && !pci_inventory_complete());
    struct pci_func bad = nic(1, 0, 1); bad.vendor = 0xffff;
    assert(registry_pci_add(&bad, size, flags) == -EINVAL);
    (void)added;
    free(copy);
    puts("registry hot-plug inventory: additions after the entry exists, removals before it goes, tombstones keep "
         "held indexes, slot reuse, shrink past tombstones, bus renumbering, duplicates and a full inventory refused PASS");
    return 0;
}
