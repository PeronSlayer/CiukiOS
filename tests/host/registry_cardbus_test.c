/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ndis round 17 (lead decision: PC Card / CardBus enumeration): the
 * production registry_init/pci_scan (src/kernel/core/registry.c) on a
 * configuration space with two PCI-to-CardBus bridges (header type 2,
 * class 06/07; Linux include/uapi/linux/pci_regs.h PCI_CB_PRIMARY_BUS
 * 0x18, PCI_CB_CARD_BUS 0x19, PCI_CB_SUBORDINATE_BUS 0x1a,
 * PCI_CB_SUBSYSTEM_VENDOR_ID 0x40, PCI_INTERRUPT_LINE 0x3c). The first has
 * a CardBus bus firmware configured, holding a CardBus NIC with two
 * functions; the second socket's bus numbers are unset, so its bus is never
 * scanned. The card's functions become PCI functions of the inventory (the
 * NDIS install and runtime path see them as PCI\VEN_... devices) with the
 * bridge's interrupt line. */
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
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)
static uint32_t eflags = 0x200;
static uint32_t irq_save(void) { uint32_t f = eflags; eflags = 0; return f; }
static void irq_restore(uint32_t f) { eflags = f; }
static uint32_t read_eflags(void) { return eflags; }
static void outb(uint16_t p, uint8_t v) { (void)p; (void)v; }
static uint16_t cpu_inw(uint16_t p) { (void)p; assert(!"unexpected PM read"); return 0; }
struct fn_model { uint8_t bus, dev, fn; uint32_t id, class_rev, header, cfg18, cfg2c, cfg3c, cfg40; };
static const struct fn_model fns[] = {
    { 0, 0, 0, 0x71908086u, 0x06000003u, 0, 0, 0, 0, 0 },                                  /* host bridge */
    /* TI PCI1450 socket A: CardBus bus 2 (primary 0, subordinate 2), INTA# line 11 */
    { 0, 4, 0, 0xac1b104cu, 0x06070000u, 0x82, 0x40020200u, 0, 0x0000010bu, 0x01231014u },
    /* socket B: bus numbers unset by firmware */
    { 0, 4, 1, 0xac1b104cu, 0x06070000u, 0x02, 0, 0, 0x0000020au, 0x01231014u },
    /* bus 2: a two-function CardBus card (Xircom-style NIC + modem), lines unset */
    { 2, 0, 0, 0x00031115u, 0x02000003u, 0x80, 0, 0x01011115u, 0x000001ffu, 0 },
    { 2, 0, 1, 0x00041115u, 0x07800003u, 0, 0, 0x01011115u, 0x000002ffu, 0 },
    /* bus 3: only reachable through socket B's unset numbers, never scanned */
    { 3, 0, 0, 0x813910ecu, 0x02000010u, 0, 0, 0x813910ecu, 0x000001ffu, 0 },
};
#define NFN (sizeof(fns) / sizeof(fns[0]))
static uint32_t cf8; static unsigned bus3_reads, config_writes;
static const struct fn_model *addressed(unsigned *off)
{
    if (!(cf8 & 0x80000000u)) return NULL;
    unsigned bus = (cf8 >> 16) & 0xff, dev = (cf8 >> 11) & 31, fn = (cf8 >> 8) & 7;
    *off = cf8 & 0xfc; if (bus == 3) bus3_reads++;
    for (unsigned i = 0; i < NFN; i++) if (fns[i].bus == bus && fns[i].dev == dev && fns[i].fn == fn) return &fns[i];
    return NULL;
}
static void outl(uint16_t port, uint32_t v) { if (port == 0xcf8) { cf8 = v; return; } (void)v; config_writes++; }
static void cpu_outw(uint16_t port, uint16_t v) { (void)port; (void)v; config_writes++; }
static uint32_t inl(uint16_t port)
{
    assert(port == 0xcfc);
    unsigned off; const struct fn_model *f = addressed(&off);
    if (!f) return 0xFFFFFFFFu;
    switch (off) {
    case 0: return f->id;
    case 0x04: return 0x02100007u;
    case 0x08: return f->class_rev;
    case 0x0c: return f->header << 16;
    case 0x18: return f->cfg18;
    case 0x2c: return f->cfg2c;
    case 0x3c: return f->cfg3c;
    case 0x40: return f->cfg40;
    default: return 0;   /* BARs: unimplemented (sizing reads back zero) */
    }
}
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
void klog(const char *fmt, ...) { va_list ap; va_start(ap, fmt); va_end(ap); (void)fmt; }
bool gen_matches(gen_t a, gen_t b) { return a && a == b; }
static gen_t next_gen = 1;
gen_t gen_alloc(void) { return next_gen++; }
void stackprot_init(void) { }
#include "../../src/kernel/core/registry.c"
int main(void)
{
    g_boot.pci_bios = 0x101;
    CHECK(!registry_buffers_reserve());
    registry_init();
    CHECK(pci_count() == 5 && !bus3_reads);
    const struct pci_func *a = pci_get(1), *b = pci_get(2), *nic = pci_get(3), *modem = pci_get(4);
    CHECK((a->header_type & 0x7f) == 2 && a->class_code == 6 && a->subclass == 7 && a->irq_line == 11 && a->irq_pin == 1);
    CHECK(a->sub_vendor == 0x1014 && a->sub_device == 0x0123 && b->irq_line == 10 && b->irq_pin == 2);
    /* The card's functions: PCI functions on the CardBus bus, hardware IDs
     * from their own configuration space, the bridge's interrupt line. */
    CHECK(nic->bus == 2 && !nic->dev && !nic->fn && nic->vendor == 0x1115 && nic->device == 0x0003);
    CHECK(nic->sub_vendor == 0x1115 && nic->sub_device == 0x0101 && nic->class_code == 2 && nic->revision == 3);
    CHECK(nic->irq_pin == 1 && nic->irq_line == 11);
    CHECK(modem->bus == 2 && modem->fn == 1 && modem->irq_pin == 2 && modem->irq_line == 11);
    /* The inventory copy carries them (Device Manager, the NDIS gate). */
    struct registry_inventory_copy *copy = calloc(1, sizeof(*copy));
    CHECK(copy); registry_inventory(copy);
    CHECK(copy->function_count == 5 && copy->functions[3].bus == 2 && !copy->truncated);
    free(copy);
    CHECK(eflags == 0x200 && config_writes < 1000);
    puts("PASS registry CardBus: firmware-configured CardBus bus scanned, card functions as PCI functions with the bridge's line, unset socket bus never scanned");
    return 0;
}
