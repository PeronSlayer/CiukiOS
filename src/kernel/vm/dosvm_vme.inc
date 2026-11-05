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
static bool pvi_refuse(struct dosvm *v, enum dosvm_pvi_refusal reason)
{
    v->perf.pm_flags.pvi_refused[reason]++;
    return false;
}
static bool pvi_eligible(struct dosvm *v, const struct v86_frame *f, bool pending)
{
    const struct dpmi *d = &v->dpmi;
    v->perf.pm_flags.pvi_checks++;
    if (!g_cpu_vme || !v->vme_allowed) return pvi_refuse(v, DOSVM_PVI_CONFIG);
    /* The first CLI MUST trap: Windows-style saved-flags repair depends
     * on it. if_traced proves a monitored CLI established IF clear.
     * A plain CLI needs no image owner, but existing images keep all their
     * ownership guards. Pending work and recovery stay monitored.
     * VIP guards STI even if there is no device request: physical IF=1
     * cannot provide the virtual STI shadow. The bounded CLI/STI proof
     * below must also keep POPF's delayed TF trap outside this window. */
    if (!v->frame_pm || !d->active || (f->tf.cs & 3) != 3 ||
        !(f->tf.eflags & V86_IF) || (f->tf.eflags & (V86_VM | 0x7000u)))
        return pvi_refuse(v, DOSVM_PVI_STATE);
    if (v86_vif(&v->monitor)) return pvi_refuse(v, DOSVM_PVI_IF_ON);
    if (pending || v->network_attached) return pvi_refuse(v, DOSVM_PVI_PENDING);
    if (!d->if_traced || (f->tf.eflags & V86_TF) || d->shadow || d->client_tf ||
        d->if_waiting || d->if_step || d->if_restore_step ||
        d->return_steps || d->return_step || d->return_replan || d->dr7)
        return pvi_refuse(v, DOSVM_PVI_RECOVERY);
    bool owned = !d->if_armed;
    for (unsigned i = 0; i < d->if_armed; i++) {
        /* Native CLI hides armed_observe's ESP boundary. An unpopped
         * stack image could be abandoned and look enclosing again after
         * re-expansion. Keep every such boundary in the monitor, even
         * for an enclosing owner at another depth. Unlocated/popped
         * tokens never become enclosing by an ESP comparison. */
        if (d->armed[i].stack && !d->armed[i].popped)
            return pvi_refuse(v, DOSVM_PVI_OWNERSHIP);
        if (d->armed[i].client == d->clients && d->armed[i].depth == d->depth) owned = true;
    }
    if (!owned) return pvi_refuse(v, DOSVM_PVI_OWNERSHIP);
    /* VIP guards STI, not CLI after POPF: POPF's planted TF traps only
     * AFTER its successor (and MOV/POP SS can defer it further). Native
     * CLI there would retire before flags_restored enables virtual IF,
     * reversing their order. Admit only resident unprefixed CLI/NOP runs
     * ending in STI, which must fault before retirement. Nothing in the
     * run loads TF, writes code or changes control flow. Any entry closes
     * PVI and the next return rechecks; all other code stays monitored.
     * Bound work in this IRQ-off path; never resolve a guest page, wrap
     * IP or scan beyond the code segment. */
    struct dpmi_seg cs;
    if (!dpmi_seg(v, (uint16_t)f->tf.cs, &cs) || !cs.code || !cs.present ||
        f->tf.eip > cs.limit || (!cs.big && f->tf.eip > 0xFFFFu))
        return pvi_refuse(v, DOSVM_PVI_STATE);
    uint32_t last = !cs.big && cs.limit > 0xFFFFu ? 0xFFFFu : cs.limit;
    uint32_t left = last - f->tf.eip;
    bool cli_seen = false;
    for (unsigned i = 0; i < 128 && i <= left; i++) {
        uint8_t op;
        if ((uint64_t)cs.base + f->tf.eip + i > UINT32_MAX)
            return pvi_refuse(v, DOSVM_PVI_LENGTH);
        if (!lean_fetch(v, f, &cs, i, &op)) return pvi_refuse(v, DOSVM_PVI_NONRESIDENT);
        if (op == 0xFB) return cli_seen ? true : pvi_refuse(v, DOSVM_PVI_NO_CLI);
        if (op == 0xFA) { cli_seen = true; continue; }
        if (op == 0x90) continue; /* Intel NOP: only EIP changes. */
        if (op == 0x9D || op == 0xCF) return pvi_refuse(v, DOSVM_PVI_RESTORE);
        if (op == 0x17) return pvi_refuse(v, DOSVM_PVI_SS_LOAD);
        if (op == 0x8E || op == 0x0F) {
            uint8_t next;
            if (i + 1 >= 128 || i + 1 > left ||
                (uint64_t)cs.base + f->tf.eip + i + 1 > UINT32_MAX)
                return pvi_refuse(v, DOSVM_PVI_LENGTH);
            if (!lean_fetch(v, f, &cs, i + 1, &next)) return pvi_refuse(v, DOSVM_PVI_NONRESIDENT);
            if ((op == 0x8E && (next & 0x38) == 0x10) || (op == 0x0F && next == 0xB2))
                return pvi_refuse(v, DOSVM_PVI_SS_LOAD);
        }
        if (op == 0x66 || op == 0x67 || op == 0xF0 || op == 0xF2 || op == 0xF3 ||
            op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E || op == 0x64 || op == 0x65)
            return pvi_refuse(v, DOSVM_PVI_PREFIX);
        return pvi_refuse(v, DOSVM_PVI_NO_STI);
    }
    return pvi_refuse(v, DOSVM_PVI_LENGTH);
}
static void vme_return(struct dosvm *v, struct v86_frame *f)
{
    v->monitor.vme = g_cpu_vme && v->vme_allowed;
    v->pvi_live = false;
    bool pending = dosvm_pic_pending(&v->monitor) >= 0 ||
        (!v->mouse.active && v->mouse.mask && v->mouse.pending_mask);
    /* Include disabled CPU/profile configurations in the reason ledger. */
    bool pvi = !(f->tf.eflags & V86_VM) && pvi_eligible(v, f, pending);
    if (!v->monitor.vme) {
        v->vme_live = false;
        f->tf.eflags &= ~(V86_VIF | V86_VIP);
        if (g_cpu_vme) arch_vme_install(0, false);
        return;
    }
    if (pvi) {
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
