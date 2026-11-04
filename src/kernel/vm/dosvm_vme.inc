/* Intel SDM 23.3, methods 3/6. No PVI: PM flags ownership stays in DPMI.
 * Research and the guest IOPL compatibility decision: validation/fx-vme.md.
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
static void vme_return(struct dosvm *v, struct v86_frame *f)
{
    v->monitor.vme = g_cpu_vme && v->vme_allowed;
    if (!v->monitor.vme) {
        v->vme_live = false;
        f->tf.eflags &= ~(V86_VIF | V86_VIP);
        if (g_cpu_vme) arch_vme_install(0, false);
        return;
    }
    bool pending = dosvm_pic_pending(&v->monitor) >= 0 ||
        (!v->mouse.active && v->mouse.mask && v->mouse.pending_mask);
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
    /* PVI is off. PM PUSHFD is native and must not expose transport bits. */
    if (!(f->tf.eflags & V86_VM)) f->tf.eflags &= ~(V86_VIF | V86_VIP);
    vme_bitmap(v);
    v->vme_live = enabled;
    if (enabled) v->perf.control_fast[3]++;
    arch_vme_install(v->int_redirection, enabled);
}
