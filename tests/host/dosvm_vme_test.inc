/* fx-vme: production transports with an independent Intel instruction
 * oracle. This fixture does not execute a CPU's VME instructions.
 * SPDX-License-Identifier: GPL-2.0-only */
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
        CHECK(!!(cur.tf.eflags & V86_VIF) == enabled && !!(cur.tf.eflags & V86_VIP) == (pending || !enabled));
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
        v86_flags_import(&a->monitor, &saved); cur = saved;
        cli(); vme_return(a, &cur); sti(); CHECK(!!(cur.tf.eflags & V86_VIP) == vme_installed);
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
            CHECK((cur.tf.eflags & (V86_VIF | V86_VIP)) == (V86_VIF | V86_VIP));
            cur.tf.eip++; debug_dr6 = 1u << 14; step(v, 1, 0); /* retire one NOP */
        }
        CHECK(v->monitor.stats.reflected_irqs == delivered + 1 && !v86_vif(&v->monitor));
        CHECK(cur.tf.cs == IRET_SEG && !(cur.tf.eflags & V86_VIF) && (cur.tf.eflags & V86_VIP));
        CHECK(v->perf.control_fast[5] == 1);
        /* IRET still faults with VME. It completes the exact IRQ frame. */
        CHECK(v->irq.rm_active == 1); step(v, 13, 0);
        CHECK(!v->irq.rm_active && v86_vif(&v->monitor) && (cur.tf.eflags & V86_VIF));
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
    if (op == 0xCF) return false;
    uint32_t flags = f->tf.eflags;
    uint16_t sp = (uint16_t)f->tf.user_esp, image;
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
/* A callback alone used to return VIF=VIP=1 with VME live and TF clear.
 * Repeat with readiness published only in the last IRQ-off interval. */
static void test_vme_mouse_pending(void)
{
    for (unsigned late = 0; late < 2; late++) {
        struct dosvm *v = dpmi_vm(false); v86_start(); perfdos_settled(v); vme_arm(v);
        const uint8_t code[] = {0xFA, 0xFB, 0x90, 0x90}, retf = 0xCB;
        CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
        CHECK(!dosvm_write(v, (CODE_SEG << 4) + 0x400, &retf, 1));
        v->mouse.mask = 1; v->mouse.callback_cs = CODE_SEG; v->mouse.callback_ip = 0x400;
        step(v, 13, 0); /* CLI */
        CHECK(!v86_vif(&v->monitor) && vme_installed && (cur.tf.eflags & V86_VIP));
        if (!late) v->mouse.pending_mask = 1;
        CHECK(!vme_native(v, &cur, 0xFB, 0));
        step(v, 13, 0); /* guarded STI */
        if (late) {
            v->mouse.pending_mask = 1;
            cli(); v86_prepare_return(&v->monitor, &cur); vme_return(v, &cur); sti();
        }
        CHECK(v->monitor.shadow && !v->mouse.active && v86_vif(&v->monitor));
        CHECK(!vme_installed && (cur.tf.eflags & V86_TF));
        CHECK((cur.tf.eflags & (V86_VIF | V86_VIP)) == (V86_VIF | V86_VIP));
        CHECK(!v->monitor.pic[0].irr && !v->monitor.pic[1].irr);
        cur.tf.eip++; debug_dr6 = 1u << 14; step(v, 1, 0); /* NOP retired */
        CHECK(v->mouse.active && !v->monitor.shadow && !v86_vif(&v->monitor));
        CHECK(cur.tf.cs == CODE_SEG && cur.tf.eip == 0x400 && vme_installed);
        CHECK(v->info.state < DOSVM_STOPPING && !left);
        destroy(v, true); empty();
    }
    g_cpu_vme = false;
    puts("VME mouse-only CLI/STI/NOP and final-return publication: boundary delivery PASS");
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
        CHECK(software.cs == native.cs && software.ip == native.ip && software.delivered == native.delivered);
    }
    /* The native oracle must reject VIF+VIP even for an ordinary NOP,
     * without retiring the instruction or touching its stack. */
    struct dosvm *v = dpmi_vm(false); v86_start(); v86_set_vif(&v->monitor, false); vme_arm(v);
    cur.tf.eflags |= V86_VIF | V86_VIP;
    struct v86_frame before = cur;
    CHECK(!vme_native(v, &cur, 0x90, 0) && !memcmp(&cur, &before, sizeof(cur)));
    CHECK(!vme_native(v, &cur, 0xFA, 0) && !memcmp(&cur, &before, sizeof(cur)));
    destroy(v, true); empty(); g_cpu_vme = false;
    puts("VME IRQ at every CLI/STI/RET and CLI/STI/CLI boundary: delivery PCs equal opt-out PASS");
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
        cli(); vme_return(v,&cur); sti(); CHECK(!vme_installed && v->monitor.vme==native);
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
static void test_vme(void)
{
    test_vme_exception_unwind(); test_vme_shadow_boundaries(); test_vme_mouse_pending(); test_vme_session_policy(); test_vme_bitmap_transport(); test_vme_pending(); test_vme_dpmi(); test_vme_mouse_flags(); test_vme_callbacks_raw();
    struct vme_trace_row software[192], native[192];
    vme_trace(false, software); vme_trace(true, native);
    CHECK(!memcmp(software, native, sizeof(software)));
    test_vme_iopl_difference();
    arch_vme_install(0, false);
    printf("VME: bitmap isolation, VIF/VIP boundaries, STI shadow, POPF delivery, IRET completion, PM16/PM32, 192 trace rows PASS checks=%u\n", checks);
}
