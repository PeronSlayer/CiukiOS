/* fx-cardbus round 2: Linux v6.12 kernel/irq/autoprobe.c on the 8259A
 * pair (docs/design/pccard-cardbus.md 4). Linux keeps two per-descriptor
 * states for a line without an action that a probe started: IRQS_AUTODETECT
 * (the probe watches it) and IRQS_WAITING (no interrupt arrived since the
 * probe armed it). An interrupt on a line without an action clears WAITING
 * and leaves the line masked (kernel/irq/chip.c handle_level_irq/
 * handle_edge_irq: "desc->istate &= ~(IRQS_REPLAY | IRQS_WAITING)", then
 * mask_ack_irq and no unmask because no action runs). probe_irq_on and
 * probe_irq_mask (the algorithm, with its 20 ms and 100 ms waits) live in
 * the PC Card port's linux_core.c; this file holds the states and the
 * dispatcher's part:
 *   irq_probe_start    irq_activate_and_startup for each line without a
 *                      handler (with autodetect: AUTODETECT|WAITING first);
 *   irq_probe_fired    trap.c, for an interrupt on a line without handler;
 *   irq_probe_stop     irq_shutdown_and_deactivate: AUTODETECT cleared and
 *                      the line masked again.
 * The lines a probe opens are lines nobody owns (no handler; the caller
 * also leaves out registry claims): the dispatcher's EOI is unchanged, and
 * a line a device keeps asserting is masked by its first interrupt, as on
 * Linux. These IMR writes are the explicit hardware check pic_pit.c allows.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/arch.h>
#include <ciuki/cpu.h>

static volatile uint16_t probe_open, probe_autodetect, probe_waiting;

void irq_probe_start(uint16_t lines, bool autodetect)
{
    uint32_t f = irq_save();
    for (unsigned irq = 0; irq < 16; irq++) {
        uint16_t bit = (uint16_t)(1u << irq);
        if (!(lines & bit) || irq == 2 || irq_handler_present(irq)) continue;
        if (autodetect) { probe_autodetect |= bit; probe_waiting |= bit; }
        probe_open |= bit;
        pic_unmask(irq);
    }
    irq_restore(f);
}

uint16_t irq_probe_autodetect(void) { return probe_autodetect; }
uint16_t irq_probe_waiting(void) { return probe_waiting; }

/* Interrupts off (trap.c, before the EOI). true: the probe took it. */
bool irq_probe_fired(unsigned irq)
{
    uint16_t bit = (uint16_t)(1u << irq);
    if (irq >= 16 || !(probe_open & bit)) return false;
    probe_waiting &= (uint16_t)~bit;
    probe_open &= (uint16_t)~bit;
    pic_mask(irq);
    return true;
}

void irq_probe_stop(uint16_t lines)
{
    uint32_t f = irq_save();
    for (unsigned irq = 0; irq < 16; irq++) {
        uint16_t bit = (uint16_t)(1u << irq);
        if (!(lines & bit)) continue;
        bool opened = (probe_open | probe_autodetect) & bit;
        probe_autodetect &= (uint16_t)~bit;
        probe_waiting &= (uint16_t)~bit;
        probe_open &= (uint16_t)~bit;
        if (opened && !irq_handler_present(irq)) pic_mask(irq);
    }
    irq_restore(f);
}

/* Lines a probe may start: below 16, not the cascade, without a handler
 * (Linux: !desc->action; x86 legacy descriptors carry no IRQ_NOPROBE). */
uint16_t irq_probe_unused(void)
{
    uint16_t lines = 0;
    for (unsigned irq = 0; irq < 16; irq++)
        if (irq != 2 && !irq_handler_present(irq)) lines |= (uint16_t)(1u << irq);
    return lines;
}
