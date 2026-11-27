/* fx-vme: production transports with an independent Intel instruction
 * oracle. This fixture does not execute a CPU's VME instructions.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../src/kernel/vm/dos_unified.h"
static bool vme_bit(const uint8_t *map, unsigned n) { return (map[n / 8] >> (n % 8)) & 1; }
static void vme_arm(struct dosvm *v)
{
    g_cpu_vme = true; v->vme_allowed = true;
    v->monitor.vflags = 0x3000;
    v->monitor.shadow = false;
    cur.tf.eflags &= ~V86_TF;
    cli(); vme_return(v, &cur); sti();
}
static void test_vme_bitmap_transport(void)
{
    struct dosvm *a = dpmi_vm(true), *b = dpmi_vm(true);
    CHECK(a->vme_allowed && b->vme_allowed); /* CPU-detected default policy */
    v86_start();
    a->monitor.pic[0].base = 0x50; a->monitor.pic[1].base = 0xA0;
    v86_set_vif(&a->monitor, false); vme_arm(a); CHECK(vme_installed);
    uint8_t map_a[32]; memcpy(map_a, vme_installed_map, sizeof(map_a));
    static const uint8_t reserved[] = {1,3,4,0x16,0x1C,0x20,0x21,0x23,0x24,0x27,0x28,0x2F,0x31,0x67,0x7A,0xFC,0xFD,0xFE};
    for (unsigned n = 0; n < 256; n++) {
        bool expected = (n >= 0x50 && n < 0x58) || (n >= 0xA0 && n < 0xA8);
        for (unsigned k = 0; k < ARRAY_SIZE(reserved); k++) if (n == reserved[k]) expected = true;
        CHECK(vme_bit(map_a, n) == expected);
    }
    b->monitor.pic[0].base = 8; b->monitor.pic[1].base = 0x70;
    v86_set_vif(&b->monitor, false); vme_arm(b); CHECK(vme_installed && memcmp(map_a, vme_installed_map, 32));
    cli(); dosvm_task_switch(a->task); sti();
    CHECK(vme_installed && !memcmp(map_a, vme_installed_map, 32));
    cli(); dosvm_task_switch(&caller); sti();
    CHECK(!vme_installed);
    for (unsigned n = 0; n < 32; n++) CHECK(vme_installed_map[n] == 0xFF);
    for (unsigned enabled = 0; enabled < 2; enabled++) for (unsigned pending = 0; pending < 2; pending++) {
        a->monitor.pic[0].imr = 0; a->monitor.pic[0].irr = pending ? 2 : 0;
        v86_set_vif(&a->monitor, enabled != 0); cur.tf.eflags = V86_VM | V86_IF | 2;
        cli(); vme_return(a, &cur); sti();
        /* SDM 23.3.2: VIP only for a deferred request while VIF is clear.
         * VIF set and a request left for a boundary step: TF, software route. */
        CHECK(!!(cur.tf.eflags & V86_VIF) == enabled && !!(cur.tf.eflags & V86_VIP) == (pending && !enabled));
        CHECK(vme_installed == !(enabled && pending) && !!(cur.tf.eflags & V86_TF) == (enabled && pending));
        /* Hardware changes VIF; stale monitor state must lose at entry,
         * including a PF, breakpoint, and the timer's pre-dispatch edge. */
        static const unsigned vectors[] = {14, 3, 0x20};
        for (unsigned n = 0; n < ARRAY_SIZE(vectors); n++) {
            a->vme_live = true; cur.tf.vector = vectors[n];
            cur.tf.eflags ^= V86_VIF;
            g_current = a->task; a->continuation = 1;
            cli(); dosvm_vme_enter(&cur.tf); sti(); g_current = &caller;
            CHECK(v86_vif(&a->monitor) == !!(cur.tf.eflags & V86_VIF) && !a->vme_live);
        }
        /* A suspended context stores flags in one place; the pending bit
         * is refreshed from the current PIC on return, not restored stale. */
        struct v86_frame saved; dosvm_context_save(a, &saved, &cur);
        CHECK(!!(saved.tf.eflags & V86_VIF) == v86_vif(&a->monitor));
        CHECK(!!(saved.tf.eflags & V86_VIP) == pending);
        a->monitor.pic[0].irr = 0;
        v86_flags_import(&a->monitor, &saved); cur = saved; cur.tf.eflags &= ~V86_TF;
        cli(); vme_return(a, &cur); sti(); CHECK(vme_installed && !(cur.tf.eflags & V86_VIP));
    }
    /* Native processes and firmware never inherit a VM bitmap or VIF. */
    cur.tf.eflags = V86_IF | V86_VIF | V86_VIP | 2;
    cli(); vme_return(a, &cur); sti(); CHECK(!vme_installed && !(cur.tf.eflags & (V86_VIF | V86_VIP)));
    cur.tf.eflags |= V86_VM | V86_TF;
    cli(); vme_return(a, &cur); sti(); CHECK(!vme_installed);
    cur.tf.eflags &= ~V86_TF; a->monitor.vflags |= 0x4000;
    cli(); vme_return(a, &cur); sti(); CHECK(!vme_installed && !(cur.tf.eflags & 0x7000));
    a->monitor.vflags = 0x3000; a->network_attached = true;
    cli(); vme_return(a, &cur); sti(); CHECK(!vme_installed); a->network_attached = false;
    g_cpu_vme = false; cur.tf.eflags = V86_VM | V86_IF | V86_VIF | V86_VIP | 2;
    cli(); vme_return(a, &cur); sti(); CHECK(cur.tf.eflags == (V86_VM | V86_IF | 2));
    destroy(a, true); destroy(b, true); empty();
}
static bool vme_native(struct dosvm *v, struct v86_frame *f, uint8_t op, uint8_t vector);
static void test_vme_pending(void)
{
    for (unsigned pop = 0; pop < 2; pop++) {
        struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v);
        uint16_t ivt[2] = {0, IRET_SEG}; CHECK(!dosvm_write(v, 8 * 4, ivt, 4));
        v->monitor.pic[0].imr = 0xFE; v->monitor.pic[0].irr = 1;
        v86_set_vif(&v->monitor, false);
        uint8_t code[] = {pop ? 0x9D : 0xFB, 0x90, 0x90};
        CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
        if (pop) rm_push16(v, 0x3202);
        vme_arm(v); CHECK(cur.tf.eflags & V86_VIP);
        uint64_t delivered = v->monitor.stats.reflected_irqs;
        step(v, 13, 0); /* hardware #GP before STI/POPF changes anything */
        if (!pop) {
            CHECK(v86_vif(&v->monitor) && v->monitor.shadow && (cur.tf.eflags & V86_TF));
            CHECK(v->monitor.stats.reflected_irqs == delivered);
            /* The trapped STI keeps its software shadow: VIF set, VIP clear
             * (never VIF=VIP=1), TF for the boundary, software route. */
            CHECK((cur.tf.eflags & (V86_VIF | V86_VIP)) == V86_VIF && !vme_installed);
            cur.tf.eip++; debug_dr6 = 1u << 14; step(v, 1, 0); /* retire one NOP */
        }
        CHECK(v->monitor.stats.reflected_irqs == delivered + 1 && !v86_vif(&v->monitor));
        /* Delivered: the request is acknowledged, VIP is clear; the live
         * IRQ record keeps the trapped route until the handler's IRET. */
        CHECK(cur.tf.cs == IRET_SEG && !(cur.tf.eflags & (V86_VIF | V86_VIP)) && !vme_installed);
        CHECK(v->perf.control_fast[5] == 1);
        CHECK(v->irq.rm_active == 1); step(v, 13, 0);
        CHECK(!v->irq.rm_active && v86_vif(&v->monitor) && (cur.tf.eflags & V86_VIF) && vme_installed);
        CHECK(v->perf.cause == DOSVM_COST_RM_IRET);
        destroy(v, true); empty();
    }
    g_cpu_vme = false;
}
/* Independent SDM operation model for native CLI/STI/PUSHF/POPF/INT.
 * Returns false for an instruction which must still enter the monitor. */
static bool vme_native(struct dosvm *v, struct v86_frame *f, uint8_t op, uint8_t vector)
{
    if (!vme_installed) return false;
    /* SDM 23.3.2: this fault precedes even an ordinary NOP. */
    if ((f->tf.eflags & (V86_VIF | V86_VIP)) == (V86_VIF | V86_VIP)) return false;
    uint32_t flags = f->tf.eflags;
    uint16_t sp = (uint16_t)f->tf.user_esp, image;
    if (op == 0xCF) {
        /* 16-bit IRET at IOPL<3 with VME: pops like POPF (VIF from the IF
         * image, IOPL unchanged), #GP for TF=1 or VIP=1 with IF=1 in the
         * image (SDM 23.3.2 "following execution of a POPF or IRET";
         * Bochs iret16_stack_return_from_v86; FreeBSD vm86.c). */
        uint16_t frame[3]; CHECK(!dosvm_read(v, (f->tf.user_ss << 4) + sp, frame, 6));
        if ((frame[2] & V86_TF) || ((flags & V86_VIP) && (frame[2] & V86_IF))) return false;
        f->tf.eip = frame[0]; f->tf.cs = frame[1];
        f->tf.eflags = (flags & ~(0x4CD5u | V86_VIF)) | (frame[2] & 0x4CD5u) |
            ((frame[2] & V86_IF) ? V86_VIF : 0);
        f->tf.user_esp = (f->tf.user_esp & 0xFFFF0000u) | (uint16_t)(sp + 6); return true;
    }
    if (op == 0xFA) f->tf.eflags &= ~V86_VIF;
    else if (op == 0xFB) {
        if (flags & V86_VIP) return false;
        f->tf.eflags |= V86_VIF;
    } else if (op == 0x9C) {
        image = (uint16_t)((flags & ~0x3200u) | 0x3000u | ((flags & V86_VIF) ? V86_IF : 0));
        sp -= 2; CHECK(!dosvm_write(v, (f->tf.user_ss << 4) + sp, &image, 2));
    } else if (op == 0x9D) {
        CHECK(!dosvm_read(v, (f->tf.user_ss << 4) + sp, &image, 2));
        if ((image & V86_TF) || ((flags & V86_VIP) && (image & V86_IF))) return false;
        f->tf.eflags = (flags & ~(0x4CD5u | V86_VIF)) | (image & 0x4CD5u) |
            ((image & V86_IF) ? V86_VIF : 0); sp += 2;
    } else if (op == 0xCD) {
        if (vme_bit(vme_installed_map, vector)) return false;
        uint16_t slot[3] = {(uint16_t)(f->tf.eip + 2), (uint16_t)f->tf.cs,
            (uint16_t)((flags & ~0x3200u) | 0x3000u | ((flags & V86_VIF) ? V86_IF : 0))};
        uint16_t ivt[2]; CHECK(!dosvm_read(v, vector * 4, ivt, 4)); sp -= 6;
        CHECK(!dosvm_write(v, (f->tf.user_ss << 4) + sp, slot, 6));
        f->tf.eip = ivt[0]; f->tf.cs = ivt[1]; f->tf.eflags &= ~(V86_VIF | V86_TF);
        f->tf.user_esp = (f->tf.user_esp & 0xFFFF0000u) | sp; return true;
    } else return false;
    f->tf.user_esp = (f->tf.user_esp & 0xFFFF0000u) | sp; f->tf.eip++; return true;
}
/* Mouse readiness reaches the CPU's VIP only at an exit. CLI runs natively;
 * readiness published before the STI makes it fault (VIP) and use the
 * software shadow; readiness after a native STI is dispatched at the next
 * exit, with no shadow (physical IF was set: no STI delay, Vol. 2B). */
static void test_vme_mouse_pending(void)
{
    for (unsigned late = 0; late < 2; late++) {
        struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v);
        v86_set_vif(&v->monitor, true); vme_arm(v);
        const uint8_t code[] = {0xFA, 0xFB, 0x90, 0x90}, retf = 0xCB;
        CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
        CHECK(!dosvm_write(v, (CODE_SEG << 4) + 0x400, &retf, 1));
        v->mouse.mask = 1; v->mouse.callback_cs = CODE_SEG; v->mouse.callback_ip = 0x400;
        CHECK(vme_installed && (cur.tf.eflags & V86_VIF) && !(cur.tf.eflags & V86_VIP));
        CHECK(vme_native(v, &cur, 0xFA, 0) && !(cur.tf.eflags & V86_VIF)); /* native CLI */
        if (!late) v->mouse.pending_mask = 1;
        step(v, 0x20, 0); /* a host tick: the exit publishes readiness as VIP */
        CHECK(!v86_vif(&v->monitor) && vme_installed && !!(cur.tf.eflags & V86_VIP) == !late);
        if (!late) {
            CHECK(!vme_native(v, &cur, 0xFB, 0));
            step(v, 13, 0); /* STI faults on VIP: software STI with its shadow */
            CHECK(v->monitor.shadow && !v->mouse.active && v86_vif(&v->monitor));
            CHECK(!vme_installed && (cur.tf.eflags & V86_TF));
            CHECK((cur.tf.eflags & (V86_VIF | V86_VIP)) == V86_VIF);
            CHECK(!v->monitor.pic[0].irr && !v->monitor.pic[1].irr);
            cur.tf.eip++; debug_dr6 = 1u << 14; step(v, 1, 0); /* NOP retired */
        } else {
            CHECK(vme_native(v, &cur, 0xFB, 0) && (cur.tf.eflags & V86_VIF)); /* native STI */
            v->mouse.pending_mask = 1;
            step(v, 0x20, 0); /* next exit: VIF set, dispatched in the tail */
        }
        CHECK(v->mouse.active && !v->monitor.shadow && !v86_vif(&v->monitor));
        CHECK(cur.tf.cs == CODE_SEG && cur.tf.eip == 0x400 && vme_installed && !(cur.tf.eflags & V86_VIP));
        CHECK(v->info.state < DOSVM_STOPPING && !left);
        destroy(v, true); empty();
    }
    g_cpu_vme = false;
    puts("VME mouse readiness: native CLI, VIP at the publishing exit, guarded STI shadow, post-STI dispatch PASS");
}
struct vme_irq_pc { uint16_t cs, ip; unsigned delivered; };
static struct vme_irq_pc vme_shadow_trace(bool native, bool tail_cli, unsigned boundary)
{
    g_cpu_vme = native;
    struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v);
    v->vme_allowed = native; v->monitor.vflags = 0x3000;
    uint32_t start = cur.tf.eip;
    const uint8_t code[] = {0xFA, 0xFB, tail_cli ? 0xFA : 0xC3, 0x90};
    CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
    uint16_t ivt[2] = {0, IRET_SEG}; CHECK(!dosvm_write(v, 8 * 4, ivt, 4));
    v->monitor.pic[0].imr = 0xFE;
    rm_push16(v, (uint16_t)(start + 3));
    cli(); vme_return(v, &cur); sti();
    struct vme_irq_pc result = {0};
    for (unsigned i = 0; i <= 3; i++) {
        if (i == boundary) {
            CHECK(dosvm_irq_raise(v->info.key, 0)); step(v, 0x20, 0);
        }
        if (v->monitor.stats.reflected_irqs) break;
        if (i == 3) break;
        uint8_t op = code[i];
        if (i < 2 || tail_cli) {
            if (!native || !vme_native(v, &cur, op, 0)) step(v, 13, 0);
        } else {
            /* CPU RET, followed by its pending monitor boundary trap. */
            cur.tf.eip = rm_pop16(v);
            if (cur.tf.eflags & V86_TF) { debug_dr6 = 1u << 14; step(v, 1, 0); }
        }
        if (v->monitor.stats.reflected_irqs) break;
    }
    result.delivered = (unsigned)v->monitor.stats.reflected_irqs;
    if (result.delivered) {
        uint16_t frame[3]; CHECK(!dosvm_read(v, (cur.tf.user_ss << 4) + (uint16_t)cur.tf.user_esp, frame, 6));
        result.cs = frame[1]; result.ip = frame[0];
    }
    if (boundary == 0) CHECK(result.delivered == 1 && result.ip == start);
    else if (boundary == 2 && native) {
        /* Native STI retired with physical IF set: a request arriving
         * before its successor is delivered there (no STI delay, Vol. 2B),
         * as Windows 9x's VPICD does. The software route defers it. */
        CHECK(result.delivered == 1 && result.ip == start + 2);
    }
    else if (tail_cli) CHECK(!result.delivered && !v86_vif(&v->monitor));
    else CHECK(result.delivered == 1 && result.ip == start + 3);
    CHECK(v->info.state < DOSVM_STOPPING);
    destroy(v, true); empty(); g_cpu_vme = false;
    return result;
}
static void test_vme_shadow_boundaries(void)
{
    for (unsigned tail = 0; tail < 2; tail++) for (unsigned boundary = 0; boundary < 4; boundary++) {
        struct vme_irq_pc software = vme_shadow_trace(false, tail != 0, boundary);
        struct vme_irq_pc native = vme_shadow_trace(true, tail != 0, boundary);
        if (boundary != 2) CHECK(software.cs == native.cs && software.ip == native.ip && software.delivered == native.delivered);
    }
    /* The native oracle must reject VIF+VIP even for an ordinary NOP,
     * without retiring the instruction or touching its stack. */
    struct dosvm *v = dpmi_vm(false); v86_start(); v86_set_vif(&v->monitor, false); vme_arm(v);
    cur.tf.eflags |= V86_VIF | V86_VIP;
    struct v86_frame before = cur;
    CHECK(!vme_native(v, &cur, 0x90, 0) && !memcmp(&cur, &before, sizeof(cur)));
    CHECK(!vme_native(v, &cur, 0xFA, 0) && !memcmp(&cur, &before, sizeof(cur)));
    destroy(v, true); empty(); g_cpu_vme = false;
    puts("VME IRQ at every CLI/STI/RET and CLI/STI/CLI boundary: delivery PCs equal opt-out except the native STI window PASS");
}
static void test_vme_session_policy(void)
{
    window_fixtures();
    struct ciuki_dosvm_command bad=fx4_window("VME",0);
    bad.cpu_flags=2; CHECK(dosvm_call(CIUKI_DOSVM_CREATE,&bad,sizeof(bad))==-EINVAL);
    for (unsigned cpu=0;cpu<2;cpu++) for (unsigned disabled=0;disabled<2;disabled++) {
        g_cpu_vme=cpu!=0; arch_vme_install(0, false);
        struct ciuki_dosvm_command w=fx4_window("VME",0);
        w.cpu_flags=disabled ? CIUKI_DOSVM_CPU_DISABLE_VME : 0;
        CHECK(!dosvm_call(CIUKI_DOSVM_CREATE,&w,sizeof(w)));
        struct dosvm *v=dosvm_lookup((struct dosvm_key){w.id,w.generation}); CHECK(v);
        bool native=cpu && !disabled;
        CHECK(v->vme_allowed==!disabled && v->monitor.vme==native);
        v86_start(); perfdos_settled(v); v86_set_vif(&v->monitor, true);
        cli(); vme_return(v,&cur); sti(); CHECK(vme_installed==native && v->monitor.vme==native);
        /* Both paths retain guest NT, but only the legacy path retains
         * guest-written IOPL. Native POPF ignores all four IOPL inputs. */
        for (unsigned iopl=0;iopl<4;iopl++) for (unsigned nt=0;nt<2;nt++) for (unsigned enabled=0;enabled<2;enabled++) {
            v86_start(); v->monitor.vflags=0; v->monitor.shadow=false;
            uint16_t image=(uint16_t)(2u|(iopl<<12)|(nt<<14)|(enabled ? V86_IF : 0));
            const uint8_t code[]={0x9D,0x9C,0x66,0x9C};
            CHECK(!dosvm_write(v,cs_linear(v),code,sizeof(code))); rm_push16(v,image);
            cli(); vme_return(v,&cur); sti();
            if (native && vme_native(v,&cur,0x9D,0)) vme_import(v,&cur);
            else { vme_import(v,&cur); CHECK(!v86_emulate(&v->monitor,&cur)); }
            CHECK(v86_vif(&v->monitor)==!!enabled);
            uint32_t expected=(native ? 0x3000u : iopl<<12)|(nt<<14);
            CHECK((guest_flags(&v->monitor,&cur)&0x7000u)==expected);
            /* Trapped PUSHF/PUSHFD must agree with the selected contract,
             * including temporary software execution while NT is set. */
            CHECK(!v86_emulate(&v->monitor,&cur));
            uint16_t pushed; CHECK(!dosvm_read(v,(cur.tf.user_ss<<4)+(uint16_t)cur.tf.user_esp,&pushed,2));
            CHECK((pushed&0x7200u)==(expected|(enabled ? V86_IF : 0)));
            CHECK(!v86_emulate(&v->monitor,&cur));
            uint32_t pushed32; CHECK(!dosvm_read(v,(cur.tf.user_ss<<4)+(uint16_t)cur.tf.user_esp,&pushed32,4));
            CHECK((pushed32&0x7200u)==(expected|(enabled ? V86_IF : 0)) && !(pushed32&(V86_VIF|V86_VIP)));
        }
        /* The CREATE-only input cannot change a running session. */
        struct ciuki_dosvm_command c=command_for(w.id,w.generation); c.cpu_flags=CIUKI_DOSVM_CPU_DISABLE_VME;
        CHECK(dosvm_call(CIUKI_DOSVM_STATUS,&c,sizeof(c))==-EINVAL);
        c=command_for(w.id,w.generation); v->info.state=DOSVM_STOPPING;
        CHECK(!dosvm_call(CIUKI_DOSVM_CLOSE,&c,sizeof(c))); empty();
    }
    g_cpu_vme=false;
    puts("VME session policy: default native, per-program software, absent CPU, CREATE bounds, IOPL/NT/IF and trapped PUSHFD PASS");
}
struct vme_trace_row { uint16_t cs, ip, sp, flags, stack[3]; };
static void vme_trace(bool native, struct vme_trace_row *rows)
{
    struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v);
    v->monitor.vflags = 0x3000;
    if (native) vme_arm(v);
    static const uint8_t trace[][2] = {
        {0x9C,0}, {0xFA,0}, {0xFB,0}, {0x9D,0}, {0xCD,0x60}, {0xCF,0},
        {0xFA,0}, {0x9C,0}, {0xFB,0}, {0x9D,0}, {0xCD,0x21}, {0xCF,0}
    };
    for (unsigned repeat = 0, i = 0; repeat < 16; repeat++) for (unsigned n = 0; n < ARRAY_SIZE(trace); n++, i++) {
        uint8_t op = trace[n][0], vector = trace[n][1];
        CHECK(!dosvm_write(v, cs_linear(v), trace[n], op == 0xCD ? 2 : 1));
        if (!native || !vme_native(v, &cur, op, vector)) {
            if (native) vme_import(v, &cur);
            CHECK(!v86_emulate(&v->monitor, &cur));
            /* No pending IRQ in this trace; retire an observed STI shadow. */
            v->monitor.shadow = false;
            if (native) { cli(); vme_return(v, &cur); sti(); }
        }
        bool enabled = native ? !!(cur.tf.eflags & V86_VIF) : v86_vif(&v->monitor);
        rows[i] = (struct vme_trace_row){.cs=(uint16_t)cur.tf.cs,.ip=(uint16_t)cur.tf.eip,.sp=(uint16_t)cur.tf.user_esp,
            .flags=native ? (uint16_t)((cur.tf.eflags & 0xCD5u) | 0x3000u | 2u | (enabled ? V86_IF : 0)) :
                (uint16_t)guest_flags(&v->monitor, &cur)};
        CHECK(!dosvm_read(v, (cur.tf.user_ss << 4) + (uint16_t)cur.tf.user_esp, rows[i].stack, 6));
    }
    destroy(v, true); empty(); g_cpu_vme = false;
}
static void test_vme_dpmi(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); perfdos_settled(v); vme_arm(v); enter(v, bits != 0);
        CHECK(in_pm() && !vme_installed && !(cur.tf.eflags & (V86_VIF | V86_VIP)));
        for (unsigned enabled = 0; enabled < 2; enabled++) {
            int31(v, enabled ? 0x0901 : 0x0900); CHECK(v86_vif(&v->monitor) == !!enabled);
            unsigned depth = v->dpmi.depth;
            CHECK(!dpmi_to_real_int(v, &cur, DPMI_REC_REFLECT, 0x60, 0));
            const struct dpmi_record *r = &v->dpmi.rec[depth];
            CHECK(!!(r->saved.tf.eflags & V86_VIF) == !!enabled && !v86_vif(&v->monitor));
            cli(); vme_return(v, &cur); sti(); CHECK(vme_installed && !(cur.tf.eflags & V86_VIF));
            rm_iret_roundtrip(v);
            CHECK(in_pm() && v86_vif(&v->monitor) == !!enabled && !vme_installed);
        }
        destroy(v, true); empty();
    }
    g_cpu_vme = false;
}
static void test_vme_mouse_flags(void)
{
    struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v); vme_arm(v);
    v->mouse.mask = v->mouse.pending_mask = 1;
    v->mouse.callback_cs = CODE_SEG; v->mouse.callback_ip = 0x400;
    uint8_t retf = 0xCB; CHECK(!dosvm_write(v, (CODE_SEG << 4) + 0x400, &retf, 1));
    CHECK(dosvm_mouse_dispatch(v, &cur) == 1 && v->mouse.active);
    CHECK(v->mouse.saved.tf.eflags & V86_VIF);
    CHECK(!v86_vif(&v->monitor));
    /* A guest RETF reaches the private INT FDh, whose bitmap bit stays set. */
    cur.tf.cs = 0xF000; cur.tf.eip = DOSVM_MOUSE_RETURN + 2;
    cur.tf.user_ss = v->mouse.saved.tf.user_ss; cur.tf.user_esp = v->mouse.saved.tf.user_esp;
    CHECK(!dosvm_mouse_return(v, &cur) && v86_vif(&v->monitor));
    cli(); vme_return(v, &cur); sti(); CHECK(cur.tf.eflags & V86_VIF);
    destroy(v, true); empty(); g_cpu_vme = false;
}
static void test_vme_callbacks_raw(void)
{
    for (unsigned bits = 0; bits < 2; bits++) for (unsigned enabled = 0; enabled < 2; enabled++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); perfdos_settled(v); vme_arm(v); enter(v, bits != 0);
        uint16_t code = (uint16_t)cur.tf.cs, data = (uint16_t)cur.tf.ds, stack = (uint16_t)cur.tf.user_ss;
        cur.tf.ds = code; cur.tf.esi = 0x600; cur.tf.es = data; cur.tf.edi = 0x200;
        int31(v, 0x0303); CHECK(!cf()); unsigned cb = (uint16_t)cur.tf.edx;
        cur.tf.ds = data;
        int31(v, enabled ? 0x0901 : 0x0900);
        cur.tf.eax = DATA_SEG; cur.tf.ecx = DATA_SEG; cur.tf.edx = STACK_SEG;
        cur.tf.ebx = 0x600; cur.tf.esi = CODE_SEG; cur.tf.edi = 0x200;
        CHECK(!dpmi_raw_to_real(v, &cur));
        cli(); vme_return(v, &cur); sti();
        CHECK(!in_pm() && !!(cur.tf.eflags & V86_VIF) == !!enabled);
        rm_push16(v, CODE_SEG); rm_push16(v, 0x205);
        cur.tf.cs = 0xF000; cur.tf.eip = cb; step(v, 13, 0);
        CHECK(in_pm() && v->dpmi.depth == 1 && !v86_vif(&v->monitor));
        CHECK(!!(v->dpmi.rec[0].saved.tf.eflags & V86_VIF) == !!enabled);
        uint8_t state[0x32]; CHECK(!dosvm_read(v, rmcs(), state, sizeof(state)));
        vm_w16(state + 0x2A, 0x205); vm_w16(state + 0x2C, CODE_SEG); vm_w16(state + 0x2E, 0x600);
        CHECK(!dosvm_write(v, rmcs(), state, sizeof(state)));
        pm_iret(v); at_stub(v, DPMI_PM_CBRET);
        CHECK(!in_pm() && v86_vif(&v->monitor) == !!enabled && !!(cur.tf.eflags & V86_VIF) == !!enabled);
        cur.tf.eax = data; cur.tf.ecx = data; cur.tf.edx = stack;
        cur.tf.ebx = 0x700; cur.tf.esi = code; cur.tf.edi = 0x300;
        /* Model a real monitor boundary before the raw switch. */
        vme_import(v, &cur);
        CHECK(!dpmi_raw_to_pm(v, &cur));
        cli(); vme_return(v, &cur); sti();
        CHECK(in_pm() && v86_vif(&v->monitor) == !!enabled && !vme_installed);
        CHECK(!(cur.tf.eflags & (V86_VIF | V86_VIP)));
        destroy(v, true); empty();
    }
    g_cpu_vme = false;
}
static void test_vme_exception_unwind(void)
{
    for (unsigned bits = 0; bits < 2; bits++) for (unsigned enabled = 0; enabled < 2; enabled++) {
        g_cpu_vme = true;
        struct dosvm *v = dpmi_vm(true); v86_start(); perfdos_settled(v); vme_arm(v); enter(v, bits != 0);
        perfdos_code(v, bits != 0, 0xFFFFu, 0x100);
        v->dpmi.exc[13] = (struct dpmi_vec){.sel=(uint16_t)cur.tf.cs, .off=0x760};
        v86_set_vif(&v->monitor, enabled != 0);
        uint32_t original_ip = cur.tf.eip, original_sp = cur.tf.user_esp;
        const uint8_t lgdt[] = {0x0F, 0x01, 0x10};
        for (unsigned depth = 0; depth < 2; depth++) {
            exec(v, lgdt, sizeof(lgdt), 13, 0);
            CHECK(in_pm() && v->dpmi.depth == depth + 1 && cur.tf.eip == 0x760);
            CHECK(!v86_vif(&v->monitor) && !vme_installed && !(cur.tf.eflags & (V86_VIF | V86_VIP)));
            CHECK(!!(v->dpmi.rec[depth].saved.tf.eflags & V86_VIF) == (!depth && enabled));
        }
        for (unsigned remaining = 2; remaining; remaining--) {
            unsigned width = bits ? 4 : 2;
            uint32_t target = (remaining == 2 ? 0x760u : original_ip) + sizeof(lgdt);
            CHECK(!dosvm_write(v, v->dpmi.hstack.base + cur.tf.user_esp + 3 * width, &target, width));
            pm_retf(v); at_stub(v, DPMI_PM_EXCRET);
            CHECK(v->dpmi.depth == remaining - 1 && cur.tf.eip == target);
            CHECK(v86_vif(&v->monitor) == (remaining == 1 && enabled));
            CHECK(!vme_installed && !(cur.tf.eflags & (V86_VIF | V86_VIP)));
        }
        CHECK(cur.tf.user_esp == original_sp && v->dpmi.lock_top == DPMI_HSTACK_BYTES);
        destroy(v, true); empty();
    }
    g_cpu_vme = false;
    puts("VME PM16/CS.D=1 nested exception unwinds restore IF=0/1 without PM transport bits PASS");
}
static void test_vme_iopl_difference(void)
{
    struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v);
    v->monitor.vflags = 0; uint8_t pushf = 0x9C;
    CHECK(!dosvm_write(v, cs_linear(v), &pushf, 1));
    CHECK(!v86_emulate(&v->monitor, &cur));
    uint16_t software, native;
    CHECK(!dosvm_read(v, (cur.tf.user_ss << 4) + (uint16_t)cur.tf.user_esp, &software, 2));
    v86_set_vif(&v->monitor, false); vme_arm(v); CHECK(vme_native(v, &cur, 0x9C, 0));
    CHECK(!dosvm_read(v, (cur.tf.user_ss << 4) + (uint16_t)cur.tf.user_esp, &native, 2));
    CHECK((software & 0x3000) == 0 && (native & 0x3000) == 0x3000);
    puts("VME native flags policy: software IOPL=0, native PUSHF IOPL=3 (approved difference)");
    destroy(v, true); empty(); g_cpu_vme = false;
}
/* fx-claude-vme regression: the img24 policy enabled VME only while the
 * guest's IF was clear and always exported VIP (vme_returns=14709,
 * vme_vip_gp=13932, rm_pushf+rm_popf+rm_cli+rm_sti 29.5k exits per 5 s in
 * Duke Nukem 3D). SDM 23.3.2: VIF is the guest IF, VIP a deferred request
 * while VIF is clear; both set is a #GP before the next instruction. */
static void test_vme_native_if_policy(void)
{
    struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v);
    v->monitor.pic[0].imr = 0xFE;
    /* IF set, nothing pending: native execution, VIP clear. */
    v86_set_vif(&v->monitor, true); vme_arm(v);
    CHECK(vme_installed && v->vme_live && (cur.tf.eflags & V86_VIF) && !(cur.tf.eflags & (V86_VIP | V86_TF)));
    CHECK(v->perf.control_fast[3] == 1 && !v->observed_count);
    /* IF clear, nothing pending: native execution, VIP clear (an STI
     * retires without an exit). */
    v86_set_vif(&v->monitor, false); vme_arm(v);
    CHECK(vme_installed && !(cur.tf.eflags & (V86_VIF | V86_VIP | V86_TF)));
    CHECK(vme_native(v, &cur, 0xFB, 0) && (cur.tf.eflags & V86_VIF));
    /* IF clear with a request: VIP set, STI faults, nothing else exits. */
    v->monitor.pic[0].irr = 1; v86_set_vif(&v->monitor, false); vme_arm(v);
    CHECK(vme_installed && (cur.tf.eflags & V86_VIP) && !(cur.tf.eflags & V86_VIF));
    CHECK(!vme_native(v, &cur, 0xFB, 0) && vme_native(v, &cur, 0xFA, 0) && vme_native(v, &cur, 0x9C, 0));
    /* IF set with a request the tail could not deliver (STI shadow): a
     * boundary step on the software route, never VIF=VIP=1. */
    v86_set_vif(&v->monitor, true); v->monitor.shadow = true;
    cur.tf.eflags &= ~V86_TF; cli(); v86_prepare_return(&v->monitor, &cur); vme_return(v, &cur); sti();
    CHECK(!vme_installed && (cur.tf.eflags & V86_TF) && (cur.tf.eflags & V86_VIF) && !(cur.tf.eflags & V86_VIP));
    v->monitor.shadow = false; v->monitor.pic[0].irr = 0;
    destroy(v, true); empty(); g_cpu_vme = false;
    puts("VME native IF policy: VIF=1 runs natively, VIP only for a deferred request with VIF=0 PASS");
}
/* Observed returns (review of the first fx-claude-vme change): a reflected
 * INT 21h/2Fh or IRQ frame keeps the plain layout, so a handler reading
 * the caller's arguments above its IRET frame (K2043 INT 2Fh 1213h
 * callerARG1) and a handler returning status in FLAGS (CF in the stacked
 * image, or STC; RETF 2) behave exactly as on the trapped route. The
 * session runs CR4.VME=0 only while such a frame is outstanding; native
 * execution resumes when it unwinds or after DOSVM_OBSERVE_EXITS. */
static void test_vme_observed_returns(void)
{
    struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v);
    uint16_t ivt[2] = {0, IRET_SEG};
    CHECK(!dosvm_write(v, 8 * 4, ivt, 4) && !dosvm_write(v, 0x21 * 4, ivt, 4) && !dosvm_write(v, 0x2F * 4, ivt, 4));
    v->monitor.pic[0].imr = 0xFE;
    v86_set_vif(&v->monitor, true); vme_arm(v);
    CHECK(vme_installed && !v->observed_count);
    cur.tf.eflags &= ~V86_CF;
    struct v86_frame origin = cur;
    uint16_t sp0 = (uint16_t)cur.tf.user_esp, frame[3], word;
    /* INT 2Fh 1213h: PUSH 'a'; MOV AX,1213h; INT 2Fh. The handler finds
     * 'a' six bytes above its IRET frame, answers AL='A' with CF in the
     * stacked FLAGS, and IRETs; the caller then pops its argument. */
    rm_push16(v, 'a'); cur.tf.eax = 0x1213;
    v86_int(v, 0x2F);
    CHECK(cur.tf.cs == IRET_SEG && !cur.tf.eip && (uint16_t)cur.tf.user_esp == (uint16_t)(sp0 - 8));
    CHECK(!dosvm_read(v, (cur.tf.user_ss << 4) + (uint16_t)cur.tf.user_esp, frame, 6));
    CHECK(frame[0] == (uint16_t)(origin.tf.eip + 2) && frame[1] == (uint16_t)origin.tf.cs && (frame[2] & V86_IF));
    CHECK(!dosvm_read(v, (cur.tf.user_ss << 4) + (uint16_t)(cur.tf.user_esp + 6), &word, 2) && word == 'a');
    CHECK(!vme_installed && v->observed_count == 1 && !v86_vif(&v->monitor)); /* trapped route while observed */
    cur.tf.eax = 0x1241; frame[2] |= V86_CF;
    CHECK(!dosvm_write(v, (cur.tf.user_ss << 4) + (uint16_t)(cur.tf.user_esp + 4), &frame[2], 2));
    CHECK(!vme_native(v, &cur, 0xCF, 0)); step(v, 13, 0); /* IRET traps: observed */
    CHECK(cur.tf.cs == origin.tf.cs && cur.tf.eip == origin.tf.eip + 2 && (uint16_t)cur.tf.user_esp == (uint16_t)(sp0 - 2));
    CHECK((cur.tf.eflags & V86_CF) && (cur.tf.eax & 0xFFFF) == 0x1241 && v86_vif(&v->monitor));
    CHECK(vme_installed && !v->observed_count && v->perf.cause == DOSVM_COST_RM_IRET);
    CHECK(rm_pop16(v) == 'a' && (uint16_t)cur.tf.user_esp == sp0);
    cur = origin; cur.tf.eflags &= ~V86_CF;
    /* STC; RETF 2: the handler's live CF reaches the caller; the frame
     * entry is dropped at the next exit, where SP is back at the caller's. */
    v86_int(v, 0x21);
    CHECK(!vme_installed && v->observed_count == 1 && (uint16_t)cur.tf.user_esp == (uint16_t)(sp0 - 6));
    cur.tf.eflags |= V86_CF; cur.tf.eip = rm_pop16(v); cur.tf.cs = rm_pop16(v); (void)rm_pop16(v);
    CHECK(cur.tf.cs == origin.tf.cs && cur.tf.eip == origin.tf.eip + 2 && (uint16_t)cur.tf.user_esp == sp0);
    step(v, 0x20, 0);
    CHECK((cur.tf.eflags & V86_CF) && vme_installed && !v->observed_count);
    cur = origin;
    /* EXEC failure: INT 21h/4B00h returns CF=1 in the stacked FLAGS; the
     * observed IRET sets launch_failed and closes the EXEC record. */
    v->info.dos_ready = true; v->launch_armed = true; v->launch_exec = true;
    v->launch_cs = (uint16_t)origin.tf.cs; v->launch_ip = origin.tf.eip + 2;
    v->launch_ss = (uint16_t)origin.tf.user_ss; v->launch_sp = sp0;
    cur.tf.eax = 0x4B00; v86_int(v, 0x21);
    CHECK(v->exec_pending == 1 && !vme_installed);
    CHECK(!dosvm_read(v, (cur.tf.user_ss << 4) + (uint16_t)(cur.tf.user_esp + 4), &word, 2));
    word |= V86_CF; cur.tf.eax = 0x0002;
    CHECK(!dosvm_write(v, (cur.tf.user_ss << 4) + (uint16_t)(cur.tf.user_esp + 4), &word, 2));
    step(v, 13, 0);
    CHECK((cur.tf.eflags & V86_CF) && !v->exec_pending && v->launch_failed && v->launch_error == 2 && !v->launch_returned);
    CHECK(vme_installed && !v->observed_count);
    /* EXEC success: the child's INT 21h/4Ch (observed) and the kernel's
     * return to the parent frame without CF: launch_returned, observers cleared. */
    v->launch_failed = false; cur = origin; cur.tf.eax = 0x4B00; v86_int(v, 0x21);
    CHECK(v->exec_pending == 1 && v->observed_count == 1);
    /* The child runs from its own code and stack. */
    cur.tf.cs = CODE_SEG; cur.tf.eip = 0x300;
    cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x400; cur.tf.eax = 0x4C00;
    v86_int(v, 0x21);
    CHECK(v->observed_count == 3 && !vme_installed); /* EXEC call, child's 4Ch, parent frame re-armed */
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0;
    cur.tf.user_ss = origin.tf.user_ss; cur.tf.user_esp = (uint16_t)(sp0 - 6); cur.tf.eax = 0;
    step(v, 13, 0); /* the kernel's IRET to the parent's EXEC frame */
    CHECK(!v->exec_pending && v->launch_returned && !v->launch_failed);
    CHECK(!v->observed_count && vme_installed && cur.tf.eip == origin.tf.eip + 2);
    /* Nested: IRQ 0 inside an observed INT 21h handler. The ISR's IRET
     * completes the IRQ record; the DOS frame keeps the route until its own IRET. */
    v->launch_returned = false; cur = origin; cur.tf.eax = 0x3000; v86_int(v, 0x21);
    CHECK(!vme_installed && !v86_vif(&v->monitor));
    cur.tf.cs = CODE_SEG; cur.tf.eip = 0x600; /* the DOS handler's body */
    CHECK(dosvm_irq_raise(v->info.key, 0)); step(v, 0x20, 0);
    CHECK(!v->monitor.stats.reflected_irqs); /* IF clear in the handler */
    const uint8_t sti_nop[] = {0xFB, 0x90}; CHECK(!dosvm_write(v, cs_linear(v), sti_nop, 2));
    step(v, 13, 0); /* trapped STI (software route): shadow, TF */
    CHECK(v86_vif(&v->monitor) && (cur.tf.eflags & V86_TF) && !vme_installed);
    cur.tf.eip++; debug_dr6 = 1u << 14; step(v, 1, 0);
    CHECK(v->monitor.stats.reflected_irqs == 1 && v->irq.rm_active == 1 && (uint16_t)cur.tf.user_esp == (uint16_t)(sp0 - 12));
    CHECK(cur.tf.cs == IRET_SEG); step(v, 13, 0); /* ISR IRET */
    CHECK(!v->irq.rm_active && (uint16_t)cur.tf.user_esp == (uint16_t)(sp0 - 6) && !vme_installed && v->observed_count == 1);
    CHECK(cur.tf.cs == CODE_SEG && cur.tf.eip == 0x602);
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; step(v, 13, 0); /* DOS IRET */
    CHECK((uint16_t)cur.tf.user_esp == sp0 && cur.tf.eip == origin.tf.eip + 2 && vme_installed && !v->observed_count);
    CHECK(v->info.state < DOSVM_STOPPING && !left);
    destroy(v, true); empty(); g_cpu_vme = false;
    puts("VME observed returns: plain INT 2Fh/21h frames with caller arguments, CF via stacked FLAGS and RETF 2, EXEC failure/return, nested IRQ PASS");
}
/* Lifetimes (second review): a window ends only when its frame is
 * consumed or provably unwound, when its EXEC completes, or with the VM.
 * No time or count expiry; every termination path arms the parent frame;
 * an EXEC record is dormant while its child runs. */
static struct dos_file vme_fake_files;
static void test_vme_observed_lifetimes(void)
{
    struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v);
    uint16_t ivt[2] = {0, IRET_SEG};
    CHECK(!dosvm_write(v, 8 * 4, ivt, 4) && !dosvm_write(v, 0x21 * 4, ivt, 4) && !dosvm_write(v, 0x2F * 4, ivt, 4));
    v->monitor.pic[0].imr = 0xFE; v->info.dos_ready = true;
    v86_set_vif(&v->monitor, true); vme_arm(v); cur.tf.eflags &= ~V86_CF;
    struct v86_frame origin = cur;
    uint16_t sp0 = (uint16_t)cur.tf.user_esp, word;
    /* (2) IRQ record past DPMI_ISR_WAIT_MS: the delivery hold expires, the
     * return stays observed; the late IRET completes the record. */
    CHECK(dosvm_irq_raise(v->info.key, 0)); step(v, 0x20, 0);
    CHECK(v->monitor.stats.reflected_irqs == 1 && v->irq.rm_active == 1 && !vme_installed);
    g_ticks += DPMI_ISR_WAIT_MS + 10; step(v, 0x20, 0);
    CHECK(v->irq.rm_active == 1 && !vme_installed && !dosvm_irq_held(v, 0));
    step(v, 13, 0); /* the late IRET */
    CHECK(!v->irq.rm_active && vme_installed && (uint16_t)cur.tf.user_esp == sp0);
    /* An ISR that pops its frame by hand (POP IP/CS, ADD SP,2): the record
     * completes at the next exit with SP back at the caller's. */
    v->monitor.pic[0].isr = 0; v->pit.irq0_paced = false;
    CHECK(dosvm_irq_raise(v->info.key, 0)); step(v, 0x20, 0);
    CHECK(v->monitor.stats.reflected_irqs == 2 && v->irq.rm_active == 1 && !vme_installed);
    cur.tf.eip = rm_pop16(v); cur.tf.cs = rm_pop16(v); (void)rm_pop16(v);
    step(v, 0x20, 0);
    CHECK(!v->irq.rm_active && v->pit.irq0_paced && vme_installed && (uint16_t)cur.tf.user_esp == sp0);
    v->monitor.pic[0].isr = 0;
    /* (3) A long reflected call: 3000 returns on the kernel's stack keep
     * the window; its IRET with CF is still observed. */
    cur = origin; cur.tf.eax = 0x3000; v86_int(v, 0x21);
    CHECK(!vme_installed && v->observed_count == 1);
    cur.tf.cs = CODE_SEG; cur.tf.eip = 0x500; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x800;
    for (unsigned i = 0; i < 3000; i++) step(v, 0x20, 0);
    CHECK(!vme_installed && v->observed_count == 1);
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = origin.tf.user_ss; cur.tf.user_esp = (uint16_t)(sp0 - 6);
    CHECK(!dosvm_read(v, (cur.tf.user_ss << 4) + (uint16_t)(sp0 - 2), &word, 2));
    word |= V86_CF; CHECK(!dosvm_write(v, (cur.tf.user_ss << 4) + (uint16_t)(sp0 - 2), &word, 2));
    step(v, 13, 0);
    CHECK((cur.tf.eflags & V86_CF) && vme_installed && !v->observed_count && v->perf.cause == DOSVM_COST_RM_IRET);
    /* Deeper nesting than the record table: no eviction; the route stays
     * until every frame is unwound. */
    cur = origin;
    for (unsigned i = 0; i < 17; i++) {
        cur.tf.cs = CODE_SEG; cur.tf.eip = 0x700 + 2 * i; cur.tf.eax = 0x3000; v86_int(v, 0x21);
    }
    CHECK(v->observed_count == 16 && v->observed_overflow && !vme_installed);
    CHECK((uint16_t)cur.tf.user_esp == (uint16_t)(sp0 - 17 * 6));
    cur.tf.user_esp = (uint16_t)(sp0 - 6); step(v, 0x20, 0); /* 15 frames unwound, the outermost left */
    CHECK(v->observed_count == 1 && v->observed_overflow && !vme_installed); /* overflow clears only when drained */
    cur.tf.user_esp = sp0; step(v, 0x20, 0);
    CHECK(!v->observed_count && vme_installed);
    /* (P2) Caller at SP=0000: the frame at FFFA is inside the window. */
    cur = origin; cur.tf.user_esp = 0; cur.tf.eax = 0x1600; v86_int(v, 0x2F);
    CHECK((uint16_t)cur.tf.user_esp == 0xFFFA && !vme_installed && v->observed_count == 1);
    step(v, 13, 0);
    CHECK((uint16_t)cur.tf.user_esp == 0 && vme_installed && !v->observed_count);
    /* (P2) Nested EXEC completion keeps the live ancestor: an INT 21h hook
     * (record A) runs a helper program whose EXEC completes. */
    cur = origin; cur.tf.eax = 0x3000; v86_int(v, 0x21);
    uint32_t seq_a = v->observed[0].seq;
    cur.tf.cs = CODE_SEG; cur.tf.eip = 0x520; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x800;
    cur.tf.eax = 0x4B00; v86_int(v, 0x21);
    CHECK(v->exec_pending == 1 && v->observed_count == 2 && v->exec_frame[0].seq > seq_a);
    cur.tf.cs = CODE_SEG; cur.tf.eip = 0x540; cur.tf.user_ss = STACK_SEG + 0x200; cur.tf.user_esp = 0x400;
    cur.tf.eax = 0x4C00; v86_int(v, 0x21);
    CHECK(v->observed_count == 4 && !vme_installed);
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x7FA; cur.tf.eax = 0;
    step(v, 13, 0); /* the kernel's IRET to the helper's EXEC frame */
    CHECK(!v->exec_pending && v->observed_count == 1 && v->observed[0].seq == seq_a && !vme_installed);
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = origin.tf.user_ss; cur.tf.user_esp = (uint16_t)(sp0 - 6);
    step(v, 13, 0); /* record A's own IRET */
    CHECK(!v->observed_count && vme_installed && (uint16_t)cur.tf.user_esp == sp0);
    /* Dormant EXEC: the record keeps the route while the kernel loads,
     * stops when the kernel's current PSP changes to the child, and the
     * child's termination re-arms the parent frame. */
    memset(&vme_fake_files, 0, sizeof(vme_fake_files));
    /* The kernel's current-PSP word, in a segment no fixture handler uses. */
    vme_fake_files.binding.selected_psp = (struct dos_file_far){.off = 0x10, .seg = 0x0090};
    word = 0x1000; CHECK(!dosvm_write(v, 0x910, &word, 2)); v->files = &vme_fake_files;
    v->launch_armed = true; v->launch_exec = true; v->launch_failed = false; v->launch_returned = false;
    v->launch_cs = (uint16_t)origin.tf.cs; v->launch_ip = origin.tf.eip + 2;
    v->launch_ss = (uint16_t)origin.tf.user_ss; v->launch_sp = sp0;
    cur = origin; cur.tf.eax = 0x4B00; v86_int(v, 0x21);
    CHECK(v->exec_pending == 1 && v->observed_count == 1 && v->observed[0].exec && v->observed[0].psp == 0x1000);
    cur.tf.cs = CODE_SEG; cur.tf.eip = 0x560; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x800;
    step(v, 0x20, 0); CHECK(!vme_installed && !v->observed[0].dormant); /* the loader runs */
    word = 0x2000; CHECK(!dosvm_write(v, 0x910, &word, 2));
    cur.tf.cs = 0x2000; cur.tf.eip = 0x100; cur.tf.user_ss = 0x2000; cur.tf.user_esp = 0xFFFE;
    step(v, 0x20, 0); /* the child runs */
    CHECK(vme_installed && v->observed_count == 1 && v->observed[0].dormant);
    for (unsigned i = 0; i < 4; i++) step(v, 0x20, 0);
    CHECK(vme_installed && v->observed_count == 1);
    cur.tf.eax = 0x4C00; v86_int(v, 0x21); /* the child terminates: parent frame re-armed */
    CHECK(!vme_installed && v->observed_count == 3);
    word = 0x1000; CHECK(!dosvm_write(v, 0x910, &word, 2));
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = origin.tf.user_ss; cur.tf.user_esp = (uint16_t)(sp0 - 6); cur.tf.eax = 0;
    step(v, 13, 0);
    CHECK(!v->exec_pending && v->launch_returned && !v->launch_failed && !v->observed_count && vme_installed);
    v->files = 0;
    CHECK(v->info.state < DOSVM_STOPPING && !left);
    destroy(v, true); empty();
    /* (1) Protected-mode termination arms the parent's EXEC frame. */
    for (unsigned bits = 0; bits < 2; bits++) {
        v = dpmi_vm(true); v86_start(); perfdos_settled(v); v86_set_vif(&v->monitor, true); vme_arm(v);
        v->info.dos_ready = true;
        uint16_t frame[3] = {0x123, CODE_SEG, V86_IF | 2};
        CHECK(!dosvm_write(v, (STACK_SEG << 4) + 0x7EA, frame, 6));
        v->exec_pending = 1; v->exec_frame[0].cs = CODE_SEG; v->exec_frame[0].ip = 0x123;
        v->exec_frame[0].ss = STACK_SEG; v->exec_frame[0].sp = 0x7F0; v->exec_frame[0].seq = ++v->observed_seq;
        v->launch_armed = true; v->launch_exec = true; v->launch_cs = CODE_SEG; v->launch_ip = 0x123;
        v->launch_ss = STACK_SEG; v->launch_sp = 0x7F0;
        enter(v, bits != 0);
        cur.tf.eax = 0x4C00; pm_int(v, 0x21);
        CHECK(!in_pm() && !v->dpmi.clients && cur.tf.cs == DOS_SEG);
        CHECK(v->observed_count == 2 && !vme_installed); /* the constructed frame and the parent frame */
        cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = STACK_SEG; cur.tf.user_esp = 0x7EA; cur.tf.eax = 0;
        step(v, 13, 0); /* the kernel's IRET to the parent */
        CHECK(!v->exec_pending && v->launch_returned && !v->observed_count && vme_installed);
        CHECK(cur.tf.cs == CODE_SEG && cur.tf.eip == 0x123 && (uint16_t)cur.tf.user_esp == 0x7F0);
        destroy(v, true); empty();
    }
    g_cpu_vme = false;
    puts("VME observed lifetimes: late IRQ IRET and manual pop, 3000-return DOS call, 17-deep nesting, SP wrap, nested EXEC ancestor, dormant EXEC with PSP change, PM termination PASS");
}
/* Third review: the canonical unified kernel publishes the SDA PSP field
 * through the DFV2 bind record (no legacy file binding); 4B01h/4B03h never
 * transfer to a child; sequence rollover keeps live ancestors. */
static struct dos_unified vme_fake_unified;
static void test_vme_observed_unified(void)
{
    struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v);
    uint16_t ivt[2] = {0, IRET_SEG}, word;
    CHECK(!dosvm_write(v, 0x21 * 4, ivt, 4));
    v->info.dos_ready = true; v86_set_vif(&v->monitor, true); vme_arm(v); cur.tf.eflags &= ~V86_CF;
    struct v86_frame origin = cur;
    uint16_t sp0 = (uint16_t)cur.tf.user_esp;
    /* Canonical unified session: v->files is never bound; the SDA PSP
     * field comes from the DFV2 layout (dos_unified.c current()). */
    CHECK(!v->files);
    memset(&vme_fake_unified, 0, sizeof(vme_fake_unified));
    vme_fake_unified.bound = true;
    vme_fake_unified.layout.field[DFV2_PSP] = (struct dos_file_far){.off = 0x10, .seg = 0x00A0};
    word = 0x1000; CHECK(!dosvm_write(v, 0xA10, &word, 2)); v->unified = &vme_fake_unified;
    v->launch_armed = true; v->launch_exec = true; v->launch_failed = false; v->launch_returned = false;
    v->launch_cs = (uint16_t)origin.tf.cs; v->launch_ip = origin.tf.eip + 2;
    v->launch_ss = (uint16_t)origin.tf.user_ss; v->launch_sp = sp0;
    cur.tf.eax = 0x4B00; v86_int(v, 0x21);
    CHECK(v->exec_pending == 1 && v->observed_count == 1 && v->observed[0].exec && v->observed[0].psp == 0x1000);
    cur.tf.cs = CODE_SEG; cur.tf.eip = 0x560; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x800;
    step(v, 0x20, 0); CHECK(!vme_installed && !v->observed[0].dormant); /* the loader runs */
    word = 0x2000; CHECK(!dosvm_write(v, 0xA10, &word, 2));
    cur.tf.cs = 0x2000; cur.tf.eip = 0x100; cur.tf.user_ss = 0x2000; cur.tf.user_esp = 0xFFFE;
    step(v, 0x20, 0); /* the child runs: CR4.VME on */
    CHECK(vme_installed && v->vme_live && v->observed_count == 1 && v->observed[0].dormant);
    cur.tf.eax = 0x4C00; v86_int(v, 0x21);
    CHECK(!vme_installed && v->observed_count == 3);
    word = 0x1000; CHECK(!dosvm_write(v, 0xA10, &word, 2));
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = origin.tf.user_ss; cur.tf.user_esp = (uint16_t)(sp0 - 6); cur.tf.eax = 0;
    step(v, 13, 0);
    CHECK(!v->exec_pending && v->launch_returned && !v->observed_count && vme_installed);
    /* An unbound DFV2 record gives no PSP: the record stays live (slow, observed). */
    vme_fake_unified.bound = false; v->launch_returned = false;
    cur = origin; cur.tf.eax = 0x4B00; v86_int(v, 0x21);
    CHECK(v->observed_count == 1 && !v->observed[0].exec);
    cur.tf.cs = 0x2000; cur.tf.eip = 0x100; cur.tf.user_ss = 0x2000; cur.tf.user_esp = 0xFFFE;
    word = 0x2000; CHECK(!dosvm_write(v, 0xA10, &word, 2)); step(v, 0x20, 0);
    CHECK(!vme_installed && v->observed_count == 1);
    cur.tf.eax = 0x4C00; v86_int(v, 0x21); word = 0x1000; CHECK(!dosvm_write(v, 0xA10, &word, 2));
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = origin.tf.user_ss; cur.tf.user_esp = (uint16_t)(sp0 - 6); cur.tf.eax = 0;
    step(v, 13, 0); CHECK(!v->exec_pending && !v->observed_count && vme_installed);
    vme_fake_unified.bound = true;
    /* 4B01h (load, do not execute): the kernel makes the loaded PSP current
     * and returns to the caller; the record must not go dormant, so the
     * return is observed (dosvm_file_return, exec frame). */
    cur = origin; cur.tf.eax = 0x4B01; v86_int(v, 0x21);
    CHECK(v->observed_count == 1 && !v->observed[0].exec && !v->exec_pending);
    cur.tf.cs = CODE_SEG; cur.tf.eip = 0x560; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x800;
    word = 0x3000; CHECK(!dosvm_write(v, 0xA10, &word, 2)); step(v, 0x20, 0);
    CHECK(!vme_installed && v->observed_count == 1 && !v->observed[0].dormant);
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = origin.tf.user_ss; cur.tf.user_esp = (uint16_t)(sp0 - 6);
    step(v, 13, 0);
    CHECK(vme_installed && !v->observed_count && v->perf.cause == DOSVM_COST_RM_IRET);
    word = 0x1000; CHECK(!dosvm_write(v, 0xA10, &word, 2));
    /* 4B03h (overlay): no PSP, never dormant. */
    cur = origin; cur.tf.eax = 0x4B03; v86_int(v, 0x21);
    CHECK(v->observed_count == 1 && !v->observed[0].exec);
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; step(v, 13, 0); CHECK(vme_installed && !v->observed_count);
    /* Sequence rollover: an ancestor at FFFFFFFE, an EXEC at 1. */
    cur = origin; cur.tf.eax = 0x3000; v->observed_seq = 0xFFFFFFFDu; v86_int(v, 0x21);
    CHECK(v->observed_count == 1 && v->observed[0].seq == 0xFFFFFFFEu);
    v->observed_seq = 0;
    cur.tf.cs = CODE_SEG; cur.tf.eip = 0x520; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x800;
    cur.tf.eax = 0x4B00; v86_int(v, 0x21);
    CHECK(v->exec_pending == 1 && v->exec_frame[0].seq == 1 && v->observed_count == 2);
    cur.tf.cs = CODE_SEG; cur.tf.eip = 0x540; cur.tf.user_ss = STACK_SEG + 0x200; cur.tf.user_esp = 0x400;
    cur.tf.eax = 0x4C00; v86_int(v, 0x21);
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = STACK_SEG + 0x100; cur.tf.user_esp = 0x7FA; cur.tf.eax = 0;
    step(v, 13, 0);
    CHECK(!v->exec_pending && v->observed_count == 1 && v->observed[0].seq == 0xFFFFFFFEu && !vme_installed);
    cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = origin.tf.user_ss; cur.tf.user_esp = (uint16_t)(sp0 - 6);
    step(v, 13, 0); CHECK(!v->observed_count && vme_installed);
    v->unified = 0;
    CHECK(v->info.state < DOSVM_STOPPING && !left);
    destroy(v, true); empty(); g_cpu_vme = false;
    puts("VME observed unified: DFV2 SDA PSP field drives EXEC dormancy (child runs with CR4.VME on), unbound stays live, 4B01h/4B03h never dormant, sequence rollover keeps the ancestor PASS");
}
/* Exit model of the img24 Duke Nukem 3D gameplay window (gen 86412 n=4:
 * rm_cli 4371, rm_sti 4669, rm_pushf 4076, rm_popf 2766, rm_iret 3044
 * exits in 5 s) as a synthetic real-mode instruction stream with that mix,
 * replayed through the SDM oracle for the current policy and through the
 * img24 policy (VME only while VIF=0, VIP always set). It is not Duke's
 * captured instruction order. */
static unsigned vme_model_exits(bool img24_policy, unsigned *vip_faults, unsigned *instructions)
{
    /* Classes and counts of the window; interleaved by smooth weighted
     * round robin (the class furthest behind its share goes next), so
     * CLI regions contain the save/restore and STI traffic as DOS code
     * does. One request pending before every 64th IF-enable: RM IRQs are
     * rare in a DPMI game whose handlers run in protected mode. */
    struct { uint8_t op; unsigned total, done; bool image_if; } mix[] = {
        {0x9C, 4076, 0, false}, {0xFA, 4371, 0, false}, {0x9D, 2766, 0, true},
        {0xFB, 4669, 0, false}, {0xCF, 3044, 0, true}
    };
    bool vif = true, pending = false;
    unsigned exits = 0, enables = 0, faults = 0, total = 0;
    for (;;) {
        int pick = -1; uint64_t best = 0;
        for (unsigned m = 0; m < ARRAY_SIZE(mix); m++) {
            if (mix[m].done == mix[m].total) continue;
            /* deficit = (total - done) / total, compared cross-multiplied */
            uint64_t deficit = (uint64_t)(mix[m].total - mix[m].done) * 1000000u / mix[m].total;
            if (pick < 0 || deficit > best) { pick = (int)m; best = deficit; }
        }
        if (pick < 0) break;
        uint8_t op = mix[pick].op; bool image_if = mix[pick].image_if;
        mix[pick].done++; total++;
        bool sets_if = op == 0xFB || ((op == 0x9D || op == 0xCF) && image_if);
        if (sets_if && !vif && ++enables % 64 == 0) pending = true;
        bool vme_on = !img24_policy || !vif;
        bool vip = img24_policy ? vme_on : (pending && !vif);
        bool exit;
        if (!vme_on) exit = true;
        else if (op == 0xFA || op == 0x9C) exit = false;
        else exit = sets_if && vip;
        if (exit) { exits++; if (vip && sets_if) faults++; pending = false; }
        if (op == 0xFA) vif = false;
        else if (sets_if) vif = true;
        else if (op == 0x9D || op == 0xCF) vif = image_if;
    }
    *vip_faults = faults; *instructions = total;
    return exits;
}
static void test_vme_duke_model(void)
{
    unsigned faults_img24, faults_now, n1, n2;
    unsigned img24 = vme_model_exits(true, &faults_img24, &n1), current = vme_model_exits(false, &faults_now, &n2);
    CHECK(n1 == n2 && n1 == 4076 + 4371 + 2766 + 4669 + 3044);
    /* img24: every instruction under IF=1 exits and every IF-enable under
     * IF=0 faults on the obligation VIP; current: only an enable with a
     * deferred request faults. */
    CHECK(img24 >= n1 / 2 && current == faults_now && current * 20 < img24);
    printf("VME Duke model (img24 n=4 mix, %u instructions): flag exits img24=%u (vip faults %u) current=%u (vip faults %u) PASS\n",
           n1, img24, faults_img24, current, faults_now);
}
static void test_vme(void)
{
    test_vme_native_if_policy(); test_vme_observed_returns(); test_vme_observed_lifetimes(); test_vme_observed_unified(); test_vme_duke_model();
    test_vme_exception_unwind(); test_vme_shadow_boundaries(); test_vme_mouse_pending(); test_vme_session_policy(); test_vme_bitmap_transport(); test_vme_pending(); test_vme_dpmi(); test_vme_mouse_flags(); test_vme_callbacks_raw();
    struct vme_trace_row software[192], native[192];
    vme_trace(false, software); vme_trace(true, native);
    CHECK(!memcmp(software, native, sizeof(software)));
    test_vme_iopl_difference();
    arch_vme_install(0, false);
    printf("VME: bitmap isolation, VIF/VIP boundaries, STI shadow, POPF delivery, IRET completion, PM16/PM32, 192 trace rows PASS checks=%u\n", checks);
}
