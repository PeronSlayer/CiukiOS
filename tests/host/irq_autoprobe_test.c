/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2 (docs/design/pccard-cardbus.md 4): the production
 * src/kernel/arch/irq_autoprobe.c, Linux v6.12 kernel/irq/autoprobe.c's
 * per-line states on the 8259A pair, driven as linux_core.c's
 * probe_irq_on/probe_irq_mask drive them and as trap.c dispatches an
 * interrupt on a line without handler:
 *   - only lines without a handler are started, never the cascade (2);
 *   - an interrupt on a started line clears WAITING and masks the line
 *     (handle_level_irq without an action), once;
 *   - the phase-1 flush masks a longstanding interrupt, phase 2 opens the
 *     line again (AUTODETECT|WAITING);
 *   - stop clears the states and masks what the probe opened, but never a
 *     line that got a handler meanwhile, and never a line it did not open;
 *   - lines with a handler are not reported unused. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define CIUKI_CPU_H
#include <stdint.h>
#include <stdbool.h>
static uint32_t eflags = 0x200;
static uint32_t irq_save(void) { uint32_t f = eflags; eflags = 0; return f; }
static void irq_restore(uint32_t f) { eflags = f; }
#include <ciuki/kernel.h>
#include <ciuki/arch.h>

static bool handler[16];
static uint16_t imr = 0xffff;
static unsigned imr_writes;
bool irq_handler_present(unsigned irq) { return irq < 16 && handler[irq]; }
void pic_unmask(unsigned irq) { if (irq >= 8) pic_unmask(2); if (imr & (1u << irq)) imr_writes++; imr &= (uint16_t)~(1u << irq); }
void pic_mask(unsigned irq) { if (!(imr & (1u << irq))) imr_writes++; imr |= (uint16_t)(1u << irq); }
#include "../../src/kernel/arch/irq_autoprobe.c"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
/* trap.c handle_irq: a handler, else the autoprobe; true when an unmasked
 * line took it */
static unsigned dispatched[16];
static bool interrupt(unsigned irq)
{
    if (imr & (1u << irq)) return false;
    assert(eflags & 0x200);
    uint32_t f = irq_save();
    if (handler[irq]) dispatched[irq]++;
    else (void)irq_probe_fired(irq);
    irq_restore(f);
    return true;
}

int main(void)
{
    handler[0] = handler[1] = handler[14] = true;   /* timer, keyboard, ATA */
    imr = (uint16_t)~((1u << 0) | (1u << 1) | (1u << 14) | (1u << 2));
    uint16_t unused = irq_probe_unused();
    CHECK(unused == (uint16_t)~((1u << 0) | (1u << 1) | (1u << 2) | (1u << 14)));
    /* phase 1: flush; a longstanding request on 7 masks it */
    irq_probe_start(unused, false);
    CHECK((imr & unused) == 0 && !irq_probe_autodetect() && !irq_probe_waiting());
    CHECK(!(imr & (1u << 2)));                        /* cascade open for the slave lines */
    CHECK(interrupt(7) && (imr & (1u << 7)));
    CHECK(!interrupt(7));                             /* masked: no second delivery */
    /* phase 2: every unused line again, AUTODETECT|WAITING */
    irq_probe_start(irq_probe_unused(), true);
    CHECK(!(imr & (1u << 7)) && irq_probe_autodetect() == unused && irq_probe_waiting() == unused);
    /* a spurious interrupt on 7 within the 100 ms */
    CHECK(interrupt(7) && (imr & (1u << 7)) && !(irq_probe_waiting() & (1u << 7)));
    /* probe_irq_on filters 7 out (shutdown), keeps the rest */
    irq_probe_stop(1u << 7);
    CHECK(!(irq_probe_autodetect() & (1u << 7)) && (imr & (1u << 7)));
    /* the device answers on 5 and 9; a handler-owned line is untouched */
    CHECK(interrupt(5) && interrupt(9));
    CHECK(!(irq_probe_waiting() & ((1u << 5) | (1u << 9))) && (imr & (1u << 5)) && (imr & (1u << 9)));
    unsigned before = dispatched[14];
    CHECK(interrupt(14) && dispatched[14] == before + 1 && !(imr & (1u << 14)));
    /* a driver takes 11 while the probe runs: stop leaves it open */
    handler[11] = true;
    uint16_t fired = irq_probe_autodetect() & (uint16_t)~irq_probe_waiting();
    CHECK(fired == ((1u << 5) | (1u << 9)));
    irq_probe_stop(irq_probe_autodetect());
    CHECK(!irq_probe_autodetect() && !irq_probe_waiting());
    CHECK(!(imr & (1u << 11)));                       /* the new handler's line stays open */
    CHECK((imr & unused & (uint16_t)~(1u << 11)) == (unused & (uint16_t)~(1u << 11)));
    CHECK(!(imr & (1u << 14)) && !(imr & (1u << 0)));  /* owned lines never masked */
    /* a stop on lines it never opened writes nothing */
    unsigned writes = imr_writes;
    irq_probe_stop(1u << 0 | 1u << 14);
    CHECK(imr_writes == writes && !(imr & 1u) && !(imr & (1u << 14)));
    CHECK(!irq_probe_fired(3));                       /* not opened: not the probe's */
    CHECK(eflags & 0x200);
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("irq autoprobe: unused lines, flush, AUTODETECT/WAITING, spurious filter, handler lines untouched PASS");
    return 0;
}
