/* Production merged queue; only privileged port/IRQ operations are replaced.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <assert.h>
#define CIUKI_CPU_H
static uint32_t flags = 0x200;
static uint32_t read_eflags(void) { return flags; }
static uint32_t irq_save(void) { uint32_t f = flags; flags &= ~0x200u; return f; }
static void irq_restore(uint32_t f) { flags = f; }
static uint8_t inb(uint16_t port) { (void)port; return 0xff; }
static void outb(uint16_t port, uint8_t value) { (void)port; (void)value; }
int udelay(uint32_t us) { (void)us; assert(!"unexpected physical i8042 access"); return -EINVAL; }
uint64_t ktime_cycles(void) { assert(!"unexpected physical i8042 clock access"); return 0; }
#include "../../../src/kernel/drivers/i8042.c"
/* fx-isodevices: wire bytes at the existing privileged i8042 boundary.
 * Both decoders and the queue remain production code. No controller
 * commands run here: native initialization is covered by i8042_test.c. */
void isodevices_ps2_active(bool active)
{
    assert(native_storage);
    native_storage->stats.active = active;
    native_storage->stats.firmware = false;
    native_storage->stats.generation = 91;
}
void isodevices_ps2_byte(bool mouse, uint8_t byte, uint64_t tick)
{
    assert(native_storage && native_storage->stats.active && !native_storage->stats.quarantined);
    uint32_t saved = irq_save();
    capture_at(native_storage, OBF | (mouse ? AUX : 0), byte, tick);
    irq_restore(saved);
}
bool kwork_queue(kwork_fn fn, void *arg)
{ (void)fn; (void)arg; assert(!"unexpected native IRQ work in merged-queue fixture"); return false; }
/* fx-w32wake round 3: the PS/2 hand-off is a latch (work.h); as unexpected here. */
void kwork_latch_raise(struct kwork_latch *latch)
{ (void)latch; assert(!"unexpected native IRQ work in merged-queue fixture"); }
/* G12 makes the bounded command path reachable from input_read. This fixture
 * has no native device: keep those hardware/scheduler boundaries explicit. */
void pic_mask(unsigned irq) { (void)irq; assert(!"unexpected native PIC access"); }
void irq_set_handler(unsigned irq, irq_handler_t handler)
{ (void)irq; (void)handler; assert(!"unexpected native IRQ registration"); }
void task_yield(void) { assert(!"unexpected native command wait"); }
