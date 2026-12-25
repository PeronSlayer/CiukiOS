/* Real registry backend for fbdev_aperture_test.c. Only CPU/port/PIC
 * boundaries are replaced; section GC drops unrelated IRQ/PCI services.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#define CIUKI_CPU_H
static uint32_t fixture_flags = 0x200;
static uint32_t read_eflags(void) { return fixture_flags; }
static uint32_t irq_save(void) { uint32_t f = fixture_flags; fixture_flags = 0; return f; }
static void irq_restore(uint32_t f) { fixture_flags = f; }
static void outb(uint16_t p, uint8_t v) { (void)p; (void)v; }
static void outl(uint16_t p, uint32_t v) { (void)p; (void)v; }
static uint32_t inl(uint16_t p) { (void)p; return UINT32_MAX; }
static uint16_t cpu_inw(uint16_t p) { (void)p; return UINT16_MAX; }
static void cpu_outw(uint16_t p, uint16_t v) { (void)p; (void)v; }
#include "../../src/kernel/core/registry.c"
static gen_t fixture_next_gen = 1;
gen_t gen_alloc(void) { return fixture_next_gen == UINT32_MAX ? 0 : fixture_next_gen++; }
bool gen_matches(gen_t a, gen_t b) { return a && a == b; }
void pic_mask(unsigned irq) { (void)irq; }
bool kwork_queue(kwork_fn fn, void *arg) { (void)fn; (void)arg; abort(); }
void kwork_latch_raise(struct kwork_latch *latch) { (void)latch; abort(); }   /* fx-irqchain: registry.c's IRQ-chain latches (fx-gpumerge round 3); unreached here */
void fbdev_registry_fixture_flags(uint32_t f) { fixture_flags = f; }
/* Keep backing allocated like kmain; reset only between independent cases. */
void fbdev_registry_fixture_reset(void)
{
    if (registry_buffers_reserve()) abort();
    memset(res, 0, MAX_RES * sizeof(*res));
    memset(mmio_views, 0, MAX_RES * sizeof(*mmio_views));
    memset(mmio_view_pins, 0, sizeof(mmio_view_pins));
    memset(idle_proven, 0, sizeof(idle_proven));
    memset(takeover_owner, 0, sizeof(takeover_owner));
    memset(chains, 0, 16 * sizeof(*chains));
    memset(&counters, 0, sizeof(counters));
    nres = 0; fixture_flags = 0x200;
}
