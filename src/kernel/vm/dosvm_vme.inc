/* Intel SDM 23.3, methods 3/6, and 23.4 guarded PM virtual interrupts.
 * Research: validation/fx-vme.md and validation/fx-t20-dospm.md.
 * SPDX-License-Identifier: GPL-2.0-only */
static void vme_intercept(struct dosvm *v, unsigned vector)
{
    v->int_redirection[vector >> 3] |= (uint8_t)(1u << (vector & 7));
}
static void vme_bitmap(struct dosvm *v)
{
    memset(v->int_redirection, 0, sizeof(v->int_redirection));
    /* Match interrupt_dispatch/dpmi_v86_int, including idle, termination,
     * PM handler hooks and the private ROM/callback entry vectors. */
    static const uint8_t vectors[] = {
        0x01, 0x03, 0x04, 0x16, 0x1C, 0x20, 0x21, 0x23, 0x24,
        0x27, 0x28, 0x2F, 0x31, 0x67, 0x7A, 0xFC, 0xFD, 0xFE
    };
    for (unsigned i = 0; i < ARRAY_SIZE(vectors); i++) vme_intercept(v, vectors[i]);
    /* ICW2 is guest programmable: never borrow another VM's PIC vectors. */
    for (unsigned chip = 0; chip < 2; chip++)
        for (unsigned irq = 0; irq < 8; irq++)
            vme_intercept(v, (uint8_t)(v->monitor.pic[chip].base + irq));
}
static void vme_import(struct dosvm *v, const struct v86_frame *f)
{
    perf_guest_arrive(v, f);
    if (v->pvi_live && !(f->tf.eflags & V86_VM) && (f->tf.cs & 3) == 3) {
        v86_flags_import(&v->monitor, f);
        if (f->tf.vector == 13 && !f->tf.err) v->perf.pm_flags.pvi_gp++;
        v->pvi_live = false;
        arch_pvi_install(false); /* host callbacks and firmware see no PM window */
        return;
    }
    if (!v->vme_live || !(f->tf.eflags & V86_VM)) return;
    bool before = v86_vif(&v->monitor);
    v86_flags_import(&v->monitor, f);
    /* This is a lower bound on nontrapping IF instructions, not an exact
     * instruction count: CLI;STI between exits can leave VIF unchanged. */
    if (before != v86_vif(&v->monitor)) v->perf.control_fast[4]++;
    if (f->tf.vector == 13 && !f->tf.err && (f->tf.eflags & V86_VIP))
        v->perf.control_fast[5]++;
    v->monitor.vflags = (uint16_t)((v->monitor.vflags & 0x3000u) | (f->tf.eflags & 0x4000u));
    v->vme_live = false;
}
void dosvm_vme_enter(struct trap_frame *tf)
{
    struct dosvm *v = owner(g_current);
    if (v && v->continuation) vme_import(v, (const struct v86_frame *)tf);
}
static bool pvi_eligible(struct dosvm *v, const struct v86_frame *f, bool pending)
{
    const struct dpmi *d = &v->dpmi;
    /* The first CLI MUST trap: Windows-style saved-flags repair depends
     * on it. Only an already armed IF-clear region has a proven restore.
     * Pending work, recovery and unarmed plain-CLI regions stay monitored.
     * VIP guards STI even if there is no device request: physical IF=1
     * cannot provide the virtual STI shadow. The bounded CLI/STI proof
     * below must also keep POPF's delayed TF trap outside this window. */
    bool eligible = v->frame_pm && d->active && (f->tf.cs & 3) == 3 &&
        (f->tf.eflags & V86_IF) && !(f->tf.eflags & (V86_VM | V86_TF | 0x7000u)) &&
        !v86_vif(&v->monitor) && d->if_armed && d->if_traced &&
        !pending && !v->network_attached && !d->shadow && !d->client_tf &&
        !d->if_waiting && !d->if_step && !d->if_restore_step &&
        !d->return_steps && !d->return_step && !d->return_replan && !d->dr7;
    if (!eligible) return false;
    bool owned = false;
    for (unsigned i = 0; i < d->if_armed; i++) {
        /* Native CLI hides armed_observe's ESP boundary. An unpopped
         * stack image could be abandoned and look enclosing again after
         * re-expansion. Keep every such boundary in the monitor, even
         * for an enclosing owner at another depth. Unlocated/popped
         * tokens never become enclosing by an ESP comparison. */
        if (d->armed[i].stack && !d->armed[i].popped) return false;
        if (d->armed[i].client == d->clients && d->armed[i].depth == d->depth) owned = true;
    }
    if (!owned) return false;
    /* VIP guards STI, not CLI after POPF: POPF's planted TF traps only
     * AFTER its successor (and MOV/POP SS can defer it further). Native
     * CLI there would retire before flags_restored enables virtual IF,
     * reversing their order. Admit only resident unprefixed CLI runs
     * ending in STI, which must fault before retirement. Nothing in the
     * run loads TF, writes code or changes control flow. Any entry closes
     * PVI and the next return rechecks; all other code stays monitored.
     * Bound work in this IRQ-off path; never resolve a guest page, wrap
     * IP or scan beyond the code segment. */
    struct dpmi_seg cs;
    uint8_t op;
    if (!dpmi_seg(v, (uint16_t)f->tf.cs, &cs) || !cs.code || !cs.present ||
        f->tf.eip > cs.limit || (!cs.big && f->tf.eip > 0xFFFFu)) return false;
    uint32_t last = !cs.big && cs.limit > 0xFFFFu ? 0xFFFFu : cs.limit;
    uint32_t left = last - f->tf.eip;
    for (unsigned i = 0; i < 128 && i <= left; i++) {
        if (!lean_fetch(v, f, &cs, i, &op)) return false;
        if (i && op == 0xFB) return true;
        if (op != 0xFA) return false;
    }
    return false;
}
static void vme_return(struct dosvm *v, struct v86_frame *f)
{
    v->monitor.vme = g_cpu_vme && v->vme_allowed;
    v->pvi_live = false;
    if (!v->monitor.vme) {
        v->vme_live = false;
        f->tf.eflags &= ~(V86_VIF | V86_VIP);
        if (g_cpu_vme) arch_vme_install(0, false);
        return;
    }
    bool pending = dosvm_pic_pending(&v->monitor) >= 0 ||
        (!v->mouse.active && v->mouse.mask && v->mouse.pending_mask);
    if (!(f->tf.eflags & V86_VM) && pvi_eligible(v, f, pending)) {
        v86_flags_export(&v->monitor, f, true); /* interrupt-window obligation */
        v->vme_live = false;
        v->pvi_live = true;
        v->perf.pm_flags.pvi_returns++;
        arch_pvi_install(true);
        return;
    }
    v86_flags_export(&v->monitor, f, pending);
    /* Mouse callbacks need the same boundary proof as PIC requests, even
     * if readiness appeared after the ordinary tail's dispatch attempt. */
    if ((f->tf.eflags & V86_VM) && v86_vif(&v->monitor) && pending)
        f->tf.eflags |= V86_TF;
    /* No guest-selected physical IOPL or NT, even after native POPF.
     * Firmware workers and native processes always install VME=0. */
    bool enabled = g_cpu_vme && v->vme_allowed && (f->tf.eflags & V86_VM) &&
        !(v->monitor.vflags & 0x4000u) && !(f->tf.eflags & V86_TF) && !v->network_attached &&
        !v86_vif(&v->monitor);
    /* Physical IF is already set: native STI has no hardware shadow.
     * Keep the interrupt window guarded while VIF=0 so every IF-enable
     * traps BEFORE retirement, even without a pending device request.
     * With VIF=1 use the software route; VIF=VIP=1 must never run natively.
     * VIP here also represents this monitor obligation, not a PIC edge. */
    if (enabled) f->tf.eflags |= V86_VIP;
    f->tf.eflags &= ~0x7000u;
    /* Outside a guarded PM window keep the original native PUSHFD image. */
    if (!(f->tf.eflags & V86_VM)) f->tf.eflags &= ~(V86_VIF | V86_VIP);
    vme_bitmap(v);
    v->vme_live = enabled;
    if (enabled) v->perf.control_fast[3]++;
    arch_vme_install(v->int_redirection, enabled);
}
