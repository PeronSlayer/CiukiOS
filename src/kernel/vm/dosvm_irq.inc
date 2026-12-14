/* VPICD-style completion guard, separate from the 8259A register model.
 * Research and timeout policy: docs/validation/fx-dospic.md.
 * SPDX-License-Identifier: GPL-2.0-only */
bool dosvm_irq_held(const struct dosvm *v, unsigned irq)
{
    if (irq >= 16) return false;
    uint32_t flags = irq_save();
    uint64_t now = v->fullscreen_parked ? v->fullscreen_park_tick : g_ticks;
    /* fx-dukekeys: the keyboard data latch belongs to the active IRQ1
     * handler until its real return, including after early EOI/STI. An
     * accounting timeout is not proof of completion: advancing the byte
     * here lets a second read take the next scan or re-enter the handler.
     * Other devices retain their existing timeout recovery policy. */
    bool held = v->irq.rm[irq].active && (irq == 1 || now - v->irq.rm[irq].tick < DPMI_ISR_WAIT_MS);
    for (unsigned i = 0; !held && i < v->dpmi.depth; i++) {
        const struct dpmi_record *r = &v->dpmi.rec[i];
        held = (r->flags & DPMI_RF_HWINT) && r->isr_irq == irq &&
               (irq == 1 || (r->isr_measured && !r->isr_expired && now - r->isr_tick < DPMI_ISR_WAIT_MS));
    }
    irq_restore(flags);
    return held;
}

/* Called in the same IRQ-disabled transaction as reflection and INTA.
 * Firmware calls keep using v86_irq_deliver directly. */
int dosvm_rm_irq_deliver(struct dosvm *v, struct v86_frame *f)
{
    int irq = dosvm_pic_pending(&v->monitor);
    if (irq >= 0 && v->dpmi.clients) {
        uint8_t vector = v->monitor.pic[irq >> 3].base + (irq & 7);
        uint16_t ivt[2];
        if (dosvm_read(v, (uint32_t)vector * 4, ivt, sizeof(ivt)) ||
            !dpmi_rm_target_live(v, ivt[1], ivt[0])) return -EFAULT;
    }
    int e = v86_irq_deliver(&v->monitor, f);
    if (e > 0 && irq >= 0) {
        v->irq.rm[irq].active = true;
        v->irq.rm_active |= 1u << irq;
        v->irq.rm[irq].tick = g_ticks;
        v->irq.rm[irq].ss = (uint16_t)f->tf.user_ss;
        v->irq.rm[irq].sp = (uint16_t)f->tf.user_esp;
    }
    return e;
}

static void dosvm_rm_irq_return(struct dosvm *v, uint16_t ss, uint16_t sp)
{
    uint32_t flags = irq_save();
    for (unsigned irq = 0; irq < 16; irq++)
        if (v->irq.rm[irq].active && v->irq.rm[irq].ss == ss && v->irq.rm[irq].sp == sp) {
            v->irq.rm[irq].active = false;
            v->irq.rm_active &= ~(1u << irq);
            if (!irq) dosvm_pit_complete(v);
        }
    irq_restore(flags);
}

/* Completion restarts catch-up pacing, rather than immediately chaining
 * another overdue PIT tick into a slow ISR's IRET. Keep timeout accounting
 * separate: expiry alone is not proof of return. See fx-gameport.md. */
void dosvm_irq_complete(struct dosvm *v, const struct dpmi_record *r)
{
    dosvm_isr_end(v, r);
    if (!(r->flags & DPMI_RF_HWINT) || !r->isr_measured || r->isr_irq) return;
    uint32_t flags = irq_save();
    dosvm_pit_complete(v);
    irq_restore(flags);
}

/* fx-duke3dperf round 2: synced: the caller ran dosvm_pit_sync just
 * before, with only the BIOS clock in between (dosvm_clock_turn). The time
 * between the two is taken by the next sync (wall_at did not move), so a
 * second sync only repeated the clock reads and the 64-bit arithmetic on
 * every host tick. */
static void irq_release(struct dosvm *v, bool synced)
{
    uint32_t flags = irq_save();
    /* No guest ISR can complete while suspended. Keep owed IRQ/PIT state
     * intact until the VM resumes, even after the wall-time guard passes. */
    if (v->fullscreen_parked) { irq_restore(flags); return; }
    if (!synced) dosvm_pit_sync(v);
    uint16_t owed = v->irq.owed;
    while (owed) {
        unsigned irq = (unsigned)__builtin_ctz((unsigned)owed);
        owed &= ~(1u << irq);
        if (!dosvm_irq_held(v, irq)) {
            /* fx-dukeirq: a deferred level request is still owed only
             * while its line stays high (dosvm_irq_line withdraws it). */
            bool pulse = v->irq.owed_pulse & (1u << irq);
            v->irq.owed &= ~(1u << irq);
            v->irq.owed_pulse &= ~(1u << irq);
            if (pulse) v86_irq_raise(&v->monitor, irq);
            else v86_irq_request(&v->monitor, irq);
            dosvm_idle_wake(v);
        }
    }
    /* Owed ticks wait half a period after IRQ0 completion. With no elapsed
     * clocks this cannot create a new PIT edge or an immediate ISR chain. */
    if (v->pit.owed && !dosvm_irq_held(v, 0)) dosvm_pit_advance(v, 0);
    irq_restore(flags);
}
void dosvm_irq_release(struct dosvm *v) { irq_release(v, false); }
