/* Intel SDM 23.3, methods 3/6, and 23.4 guarded PM virtual interrupts.
 * Research: validation/fx-vme.md and validation/fx-t20-dospm.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dos_unified.h" /* fx-claude-vme: the DFV2 bind record's SDA PSP field */
static void vme_intercept(struct dosvm *v, unsigned vector)
{
    v->int_redirection[vector >> 3] |= (uint8_t)(1u << (vector & 7));
}
static void vme_bitmap(struct dosvm *v)
{
    /* fx-claude-exitcost: the map depends on the two PIC bases only. Every
     * V86 return rebuilt it (a 32-byte clear and 34 bit sets, about 120
     * instructions on the fast route's return phase); rebuild on change. */
    uint8_t base0 = v->monitor.pic[0].base, base1 = v->monitor.pic[1].base;
    if (v->vme_map_valid && v->vme_map_base[0] == base0 && v->vme_map_base[1] == base1) return;
    v->vme_map_base[0] = base0; v->vme_map_base[1] = base1; v->vme_map_valid = true;
    memset(v->int_redirection, 0, sizeof(v->int_redirection));
    /* Match interrupt_dispatch/dpmi_v86_int, including idle, termination,
     * PM handler hooks and the private ROM/callback entry vectors. */
    static const uint8_t vectors[] = {
        0x01, 0x03, 0x04, 0x16, 0x1C, 0x20, 0x21, 0x23, 0x24,
        0x27, 0x28, 0x2F, 0x31, 0x67, 0x7A, 0xFC, 0xFD, 0xFE
    };
    for (unsigned i = 0; i < ARRAY_SIZE(vectors); i++) vme_intercept(v, vectors[i]);
    /* fx-kfix-r7 (review P2-1): with Protected armed every DOS vector traps,
     * so each DOS entry from application code is seen and its return point
     * recorded (INT 25h/26h return with RETF; dosvm_protect.inc).
     * dosvm_protect_arm invalidates this map once. */
    if (v->wp.armed) for (unsigned vector = 0x20; vector <= 0x2F; vector++) vme_intercept(v, vector);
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
/* Observed real-mode frames (dosvm_internal.h). With CR4.VME=1 a 16-bit
 * IRET at IOPL<3 retires natively (SDM 23.3.2: VIF+VIP "can only occur
 * immediately following execution of a POPF or IRET"; Bochs
 * iret16_stack_return_from_v86), so the returns the monitor must observe
 * keep the software route instead: the frame layout, the returned FLAGS
 * and every observer stay exactly as on the trapped path. */
/* The kernel's current PSP (FreeDOS cu_psp, SDA+10h): canonical unified
 * sessions publish the SDA field through the DFV2 bind record
 * (dos_unified.c current(): the live value the H56/H57 process events are
 * checked against on every EXEC_BEGIN/COMMIT/EXIT); legacy file-API
 * sessions bind the same word as binding.selected_psp. The kernel writes
 * it in load_transfer() before transferring to the child (FreeDOS task.c). */
static bool observe_psp(struct dosvm *v, uint16_t *psp)
{
    struct dos_file_far p = {0, 0};
    if (v->unified && v->unified->bound) p = v->unified->layout.field[DFV2_PSP];
    else if (v->files) p = v->files->binding.selected_psp;
    if (!p.seg && !p.off) return false;
    return !dosvm_read(v, ((uint32_t)p.seg << 4) + p.off, psp, 2);
}
void dosvm_observe_arm(struct dosvm *v, const struct v86_frame *f, bool exec)
{
    /* Callers construct or reflect real-mode frames only (interrupt_service
     * runs for V86 INT emulation; the DPMI and file-API sites build RM
     * frames whose VM bit is not always set yet). */
    if (!v->monitor.vme) return;
    if (v->observed_count == ARRAY_SIZE(v->observed)) { v->observed_overflow = true; return; }
    unsigned n = v->observed_count++;
    v->observed[n].ss = (uint16_t)f->tf.user_ss;
    v->observed[n].sp = (uint16_t)f->tf.user_esp;
    v->observed[n].seq = ++v->observed_seq;
    v->observed[n].dormant = false;
    /* Dormancy needs the kernel's current PSP; without it the record
     * stays live (slower, never unobserved). */
    v->observed[n].exec = exec && observe_psp(v, &v->observed[n].psp);
    if (!v->observed[n].exec) v->observed[n].psp = 0;
}
/* The kernel returns from a termination to the parent's EXEC frame: arm
 * that frame (its own INT 21h/4Bh record is dormant while the child ran). */
void dosvm_observe_termination(struct dosvm *v)
{
    if (!v->monitor.vme || !v->exec_pending) return;
    const uint8_t top = v->exec_pending - 1;
    struct v86_frame parent = {.tf = {.user_ss = v->exec_frame[top].ss,
        .user_esp = v->exec_frame[top].sp, .eflags = V86_VM}};
    dosvm_observe_arm(v, &parent, false);
}
/* An EXEC completed: its own record, the child's and anything armed
 * since are gone; records armed before it (an INT 21h hook running a
 * helper program) stay live. */
static void observe_retire_seq(struct dosvm *v, uint32_t seq)
{
    unsigned n = 0;
    /* Rollover-safe order: a record is older than the EXEC when the signed
     * distance is negative (sequences are never 2^31 apart in one VM). */
    for (unsigned i = 0; i < v->observed_count; i++)
        if ((int32_t)(v->observed[i].seq - seq) < 0) v->observed[n++] = v->observed[i];
    v->observed_count = (uint8_t)n;
    if (!n) v->observed_overflow = false;
}
/* Wrap-aware "SP at or above the frame": a signed 16-bit distance, so a
 * caller at SP=0000 whose frame sits at FFFA stays inside the window. */
static bool observe_unwound(uint16_t ss, uint16_t sp, uint16_t frame_ss, uint16_t frame_sp)
{
    return ss == frame_ss && (int16_t)(uint16_t)(sp - frame_sp) >= 0;
}
static bool observe_active(struct dosvm *v, const struct v86_frame *f)
{
    uint16_t ss = (uint16_t)f->tf.user_ss, sp = (uint16_t)f->tf.user_esp, psp = 0;
    bool psp_known = false, live = false;
    unsigned n = 0;
    for (unsigned i = 0; i < v->observed_count; i++) {
        struct dosvm_observed *r = &v->observed[i];
        if (observe_unwound(ss, sp, r->ss, r->sp)) continue; /* consumed or unwound */
        if (r->exec && !r->dormant) {
            if (!psp_known) psp_known = observe_psp(v, &psp);
            if (psp_known && psp != r->psp) r->dormant = true; /* the child runs */
        }
        if (!r->dormant) live = true;
        v->observed[n++] = v->observed[i];
    }
    v->observed_count = (uint8_t)n;
    if (!n) v->observed_overflow = false;
    /* A reflected IRQ frame popped without its IRET (RETF 2, manual pop):
     * the record completes here, as dosvm_rm_irq_return would. */
    uint16_t active = v->irq.rm_active;
    while (active) {
        unsigned irq = (unsigned)__builtin_ctz((unsigned)active);
        active &= (uint16_t)~(1u << irq);
        if (!observe_unwound(ss, sp, v->irq.rm[irq].ss, (uint16_t)(v->irq.rm[irq].sp + 6))) continue;
        v->irq.rm[irq].active = false;
        v->irq.rm_active &= (uint16_t)~(1u << irq);
        if (!irq) dosvm_pit_complete(v);
    }
    return live || v->observed_overflow || v->irq.rm_active;
}
static void vme_return(struct dosvm *v, struct v86_frame *f)
{
    /* fx-bc-dos3: every guest return (fast, lean, ordinary tail, worker)
     * passes here, after IRQ delivery chose the resume point. */
    dosvm_protect_boundary(v, f);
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
    /* fx-claude-vme, SDM Vol. 3B 23.3.2: VIF is the guest's IF; VIP marks a
     * deferred interrupt while VIF is clear, so the next STI/POPF/IRET that
     * sets VIF faults and the monitor delivers it. With VIF set the tail has
     * already delivered, or planted TF for a boundary it must observe (STI
     * shadow, mouse callback): VIF=VIP=1 is never installed. The img24
     * guarded policy (VME only while VIF=0, VIP always set) made every
     * IF-enable and, with VIF=1, every PUSHF/POPF/CLI/STI/IRET exit:
     * vme_returns=14709 vme_vip_gp=13932, rm_pushf+rm_popf+rm_cli+rm_sti
     * 29.5k exits per 5 s in Duke Nukem 3D. */
    v86_flags_export(&v->monitor, f, pending && !v86_vif(&v->monitor));
    /* Mouse callbacks need the same boundary proof as PIC requests, even
     * if readiness appeared after the ordinary tail's dispatch attempt. */
    if ((f->tf.eflags & V86_VM) && v86_vif(&v->monitor) && pending)
        f->tf.eflags |= V86_TF;
    /* No guest-selected physical IOPL or NT, even after native POPF.
     * Firmware workers and native processes always install VME=0. A
     * single-stepped instruction, attached network upcalls (no exported
     * VIP predicate for upcall readiness), an observed frame and open
     * Protected pages (fx-bc-dos3: the kernel's IRET back to the
     * application must trap and close them) keep the software route. */
    bool enabled = g_cpu_vme && v->vme_allowed && (f->tf.eflags & V86_VM) &&
        !(v->monitor.vflags & 0x4000u) && !(f->tf.eflags & V86_TF) && !v->network_attached &&
        v->wp.state == DOSVM_WP_CLOSED && !observe_active(v, f);
    /* Native STI retires with physical IF already set: Intel's one
     * instruction interrupt delay applies to a physical IF transition only
     * (STI, Vol. 2B). A request arriving in that window is delivered at
     * the next exit, one instruction early; an implementation inference,
     * recorded in validation/fx-claude-vme.md. The software STI shadow
     * still covers the trapped (VIP) STI and MOV SS. */
    f->tf.eflags &= ~0x7000u;
    /* Outside a guarded PM window keep the original native PUSHFD image. */
    if (!(f->tf.eflags & V86_VM)) f->tf.eflags &= ~(V86_VIF | V86_VIP);
    vme_bitmap(v);
    v->vme_live = enabled;
    if (enabled) v->perf.control_fast[3]++;
    arch_vme_install(v->int_redirection, enabled);
}
