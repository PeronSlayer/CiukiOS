/* fx-dos26: production DPMI transitions; no game payload or CPU emulator.
 * SPDX-License-Identifier: GPL-2.0-only */
static void chain_drain_iret(struct dosvm *v)
{
    for (unsigned i = 0; !in_pm() && i < 3; i++) step(v, 13, 0);
    CHECK(in_pm() && !v->dpmi.depth && !cf());
}
static void test_dpmichain_pm_only(void)
{
    for (unsigned chain = 0; chain < 2; chain++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, true);
        v->monitor.pic[0].imr = 0xfe;
        v->dpmi.vec[8] = (struct dpmi_vec){0x600, (uint16_t)cur.tf.cs};
        unsigned real = v->dpmi.stats.realcalls, reflected = v->dpmi.stats.irqs_reflected;
        struct v86_frame caller_frame = cur;
        v86_irq_raise(&v->monitor, 0);
        CHECK(!dpmi_deliver(v, &cur));
        CHECK(in_pm() && cur.tf.eip == 0x600 && v->dpmi.depth == 1);
        if (chain) {
            rmcs_set(v, 0x12345678, 0, 0x0203, 0, 0xf000, 0x80, 0, 0);
            cur.tf.es = cur.tf.ds; cur.tf.edi = 0x200; cur.tf.ecx = 0;
            int31(v, 0x0302);
            CHECK(in_pm() && v->dpmi.depth == 1 && !(v->monitor.pic[0].isr & 1));
        } else device_out(v, 0x20, 0x20);
        pm_iret(v); at_stub(v, DPMI_PM_IRQRET);
        CHECK(in_pm() && cur.tf.cs == caller_frame.tf.cs && cur.tf.eip == caller_frame.tf.eip);
        CHECK(!v->dpmi.depth && v->dpmi.stats.realcalls == real + chain && v->dpmi.stats.irqs_reflected == reflected);
        destroy(v, true); empty();
    }
}
static void test_dpmichain(void)
{
    test_dpmichain_pm_only();
    for (unsigned config = 0; config < 4; config++) {
        unsigned bits = config & 1u;
        g_cpu_vme = config >= 2;
        struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits != 0);
        uint16_t data = (uint16_t)cur.tf.ds;
        cur.tf.es = data; cur.tf.edi = 0x200; cur.tf.ecx = 0;
        /* A complete host BIOS IRQ 0 chain returns in the initiating exit,
         * with all registers, flags and caller-owned structure fields. */
        rmcs_set(v, 0x12345678, 0xabcdef01, 0x0203, 0, 0xf000, 0x80, 0, 0);
        uint32_t reserved = 0xfeedface;
        CHECK(!dosvm_write(v, rmcs() + 0x0c, &reserved, sizeof(reserved)));
        v->monitor.pic[0].isr = 1;
        struct v86_frame before = cur;
        int31(v, 0x0302);
        CHECK(in_pm() && !v->dpmi.depth && !cf()); /* fails on the old code */
        CHECK(!(v->monitor.pic[0].isr & 1) && v->monitor.vif);
        CHECK(cur.tf.user_ss == before.tf.user_ss && cur.tf.user_esp == before.tf.user_esp);
        CHECK(rmcs32(v, 0x1c) == 0x12345678 && rmcs32(v, 0x0c) == reserved);
        CHECK(rmcs16(v, 0x20) == 0x0203 && rmcs16(v, 0x2a) == 0x80 && rmcs16(v, 0x2c) == 0xf000);
        CHECK(!rmcs16(v, 0x2e) && !rmcs16(v, 0x30));
        uint8_t fast_stack[12];
        CHECK(!dosvm_read(v, (DPMI_RSTACK_SEG << 4) + DPMI_RSTACK_BYTES - 12, fast_stack, sizeof(fast_stack)));
        /* Reference execution: a writable ROM alias declines the shortcut.
         * The ordinary BIOS instructions must leave exactly the same stack. */
        CHECK(!as_map(&v->as, 0xf0000, v->frames[0xf0], PTE_U | PTE_W));
        cur.tf.ecx = 0; int31(v, 0x0302); CHECK(!in_pm());
        step(v, 13, 0); CHECK(cur.tf.eip == 0x82);
        rm_push16(v, (uint16_t)cur.tf.eax); cur.tf.eax = (cur.tf.eax & ~255u) | 0x20; cur.tf.eip = 0x85;
        step(v, 13, 0); CHECK(cur.tf.eip == 0x87);
        dpmi_low(&cur.tf.eax, rm_pop16(v)); cur.tf.eip = 0x88;
        step(v, 13, 0); step(v, 13, 0); step(v, 13, 0); step(v, 13, 0);
        if (!in_pm()) step(v, 13, 0);
        CHECK(in_pm() && !v->dpmi.depth);
        uint8_t slow_stack[12];
        CHECK(!dosvm_read(v, (DPMI_RSTACK_SEG << 4) + DPMI_RSTACK_BYTES - 12, slow_stack, sizeof(slow_stack)));
        CHECK(!memcmp(fast_stack, slow_stack, sizeof(fast_stack)));
        CHECK(!as_map(&v->as, 0xf0000, v->frames[0xf0], PTE_U));
        /* PUSH AX aliases INT 1Ch's segment after the initial vector
         * check. Resume the changed guest target rather than emulating
         * its NOP as though it were the immutable host tick stub. */
        const uint8_t guest_tick[] = {0x90, 0xcf};
        CHECK(!dosvm_write(v, 0x501c0, guest_tick, sizeof(guest_tick)));
        rmcs_set(v, 0x5000, 0, 0x0203, 0, 0xf000, 0x80, 0, 0x7a);
        unsigned bios_chains = v->dpmi.chain.bios;
        cur.tf.ecx = 0; int31(v, 0x0302);
        CHECK(v->info.state == DOSVM_RUNNABLE && !in_pm());
        CHECK(v->dpmi.depth == 1 && cur.tf.cs == 0x5000 && cur.tf.eip == 0x1c0);
        CHECK(cur.tf.user_ss == 0 && cur.tf.user_esp == 0x6e && cur.tf.eax == 0x5000);
        CHECK(v->dpmi.chain.bios == bios_chains);
        cur.tf.eip++; /* Play the guest's native NOP. */
        step(v, 13, 0); /* Guest IRET returns to the BIOS's final IRET. */
        CHECK(!in_pm() && cur.tf.cs == 0xf000 && cur.tf.eip == 0x8a);
        chain_drain_iret(v);
        CHECK(v->info.state == DOSVM_RUNNABLE && rmcs32(v, 0x1c) == 0x5000);
        CHECK(rmcs16(v, 0x20) == 0x0203 && rmcs16(v, 0x2e) == 0x7a && !rmcs16(v, 0x30));
        const uint16_t host_tick[2] = {0x1c0, 0xf000};
        CHECK(!dosvm_write(v, 0x1c * 4, host_tick, sizeof(host_tick)));
        /* A guest INT 1Ch hook must execute, and a PM hook must retain its
         * locked-stack callback. Neither may be replaced by the host tick. */
        uint16_t ivt[2] = {0, IRET_SEG};
        CHECK(!dosvm_write(v, 0x1c * 4, ivt, sizeof(ivt)));
        cur.tf.ecx = 0; int31(v, 0x0302);
        CHECK(!in_pm() && cur.tf.cs == 0xf000 && cur.tf.eip == 0x80);
        dpmi_unwind(v, 0); dpmi_set_pm(v, true); cur = before; v86_set_vif(&v->monitor, true);
        ivt[0] = 0x1c0; ivt[1] = 0xf000;
        CHECK(!dosvm_write(v, 0x1c * 4, ivt, sizeof(ivt)));
        v->dpmi.vec[0x1c] = (struct dpmi_vec){0x600, (uint16_t)cur.tf.cs};
        int31(v, 0x0302);
        CHECK(!in_pm() && cur.tf.cs == 0xf000 && cur.tf.eip == 0x80);
        dpmi_unwind(v, 0); dpmi_set_pm(v, true); cur = before; v86_set_vif(&v->monitor, true);
        v->dpmi.vec[0x1c] = (struct dpmi_vec){0x1c, DPMI_HOST_CS};
        /* TF and a client-provided stack/argument list keep their original
         * frame contract. A valid client stack also supports the fast path. */
        rmcs_set(v, 1, 0, V86_TF | 2, 0, 0xf000, 0x80, 0, 0);
        int31(v, 0x0302); CHECK(!in_pm() && cur.tf.eip == 0x80);
        dpmi_unwind(v, 0); dpmi_set_pm(v, true); cur = before; v86_set_vif(&v->monitor, true);
        rmcs_set(v, 1, 0, 0x0202, 0, 0xf000, 0x80, STACK_SEG, 0x400);
        int31(v, 0x0302); CHECK(in_pm() && !v->dpmi.depth);
        CHECK(rmcs16(v, 0x2e) == 0x400 && rmcs16(v, 0x30) == STACK_SEG);
        cur.tf.ecx = 1; int31(v, 0x0302); CHECK(!in_pm() && cur.tf.eip == 0x80);
        dpmi_unwind(v, 0); dpmi_set_pm(v, true); cur = before; v86_set_vif(&v->monitor, true);
        /* Guest code still executes. Only its final IRET and the host
         * return stub combine; real-mode registers/IF return in the RMCS,
         * while the PM caller's IF and non-result registers survive. */
        rmcs_set(v, 0x55667788, 0, 0x0003, 0, IRET_SEG, 0, 0, 0);
        int31(v, 0x0302); CHECK(!in_pm());
        cur.tf.eax = 0x99887766;
        reserved = 0xbaadf00d;
        CHECK(!dosvm_write(v, rmcs() + 0x0c, &reserved, sizeof(reserved)));
        step(v, 13, 0);
        CHECK(in_pm() && !v->dpmi.depth && !cf()); /* fails on the old code */
        CHECK(rmcs32(v, 0x1c) == 0x99887766 && rmcs16(v, 0x20) == 3 && v->monitor.vif);
        CHECK(rmcs32(v, 0x0c) == reserved);
        /* A newly pending enabled IRQ is delivered before the private
         * return, retaining the suspended REALCALL underneath its PM ISR. */
        for (unsigned owed = 0; owed < 2; owed++) {
            rmcs_set(v, 1, 0, 0x0202, 0, IRET_SEG, 0, 0, 0);
            cur.tf.ecx = 0; v86_set_vif(&v->monitor, false); int31(v, 0x0302); CHECK(!in_pm());
            v->monitor.pic[0].imr = 0xfd;
            v->dpmi.vec[9] = (struct dpmi_vec){0x700, (uint16_t)before.tf.cs};
            if (owed) v->irq.owed |= 2; else v86_irq_raise(&v->monitor, 1);
            step(v, 13, 0);
            CHECK(in_pm() && cur.tf.eip == 0x700 && v->dpmi.depth == 2);
            device_out(v, 0x20, 0x20); pm_iret(v); at_stub(v, DPMI_PM_IRQRET);
            CHECK(!in_pm() && v->dpmi.depth == 1 && cur.tf.eip == DPMI_RM_RETURN);
            step(v, 13, 0); CHECK(in_pm() && !v->dpmi.depth && !v86_vif(&v->monitor));
            v->monitor.pic[0].imr = 0xff; v86_set_vif(&v->monitor, true);
        }
        /* Mouse dispatch precedes the stub too. In particular the PM
         * caller may have IF clear while the RM IRET restores IF set. */
        rmcs_set(v, 1, 0, 0x0202, 0, IRET_SEG, 0, 0, 0);
        cur.tf.ecx = 0; v86_set_vif(&v->monitor, false); int31(v, 0x0302);
        CHECK(!in_pm());
        v->mouse.mask = v->mouse.pending_mask = 1;
        v->mouse.callback_cs = RETF_SEG; v->mouse.callback_ip = 0;
        step(v, 13, 0);
        CHECK(!in_pm() && v->mouse.active && !v->mouse.callback_pm &&
              v->dpmi.depth == 1 && cur.tf.cs == RETF_SEG);
        cur.tf.eip = rm_pop16(v); cur.tf.cs = rm_pop16(v);
        CHECK(cur.tf.cs == 0xf000 && cur.tf.eip == DOSVM_MOUSE_RETURN);
        step(v, 13, 0);
        CHECK(!in_pm() && !v->mouse.active && v->dpmi.depth == 1 && cur.tf.eip == DPMI_RM_RETURN);
        step(v, 13, 0); CHECK(in_pm() && !v->dpmi.depth && !v86_vif(&v->monitor));
        v->mouse.mask = 0; v86_set_vif(&v->monitor, true);
        /* A warmed selector cache cannot survive descriptor relocation or
         * page permission revocation. Never retain a physical RAM pointer. */
        uint32_t old[2]; memcpy(old, v->dpmi.ldt[data >> 3], sizeof(old));
        uint32_t moved = (DATA_SEG << 4) + 0x1000;
        uint8_t s[0x32]; CHECK(!dosvm_read(v, rmcs(), s, sizeof(s)));
        vm_w32(s + 0x1c, 0xaabbccdd);
        CHECK(!dosvm_write(v, moved + 0x200, s, sizeof(s)));
        dpmi_desc_set(v->dpmi.ldt[data >> 3], moved, 0xffff, 0xf2, 0);
        cur.tf.es = data; cur.tf.edi = 0x200; cur.tf.ecx = 0;
        int31(v, 0x0302); CHECK(!in_pm()); chain_drain_iret(v);
        uint32_t returned;
        CHECK(!dosvm_read(v, moved + 0x21c, &returned, sizeof(returned)) && returned == 0xaabbccdd);
        memcpy(v->dpmi.ldt[data >> 3], old, sizeof(old));
        /* A descriptor can also move while suspended in real mode (a
         * nested 0303h callback may run selector services). Recheck at return. */
        cur.tf.ecx = 0; int31(v, 0x0302); CHECK(!in_pm());
        dpmi_desc_set(v->dpmi.ldt[data >> 3], moved, 0xffff, 0xf2, 0);
        cur.tf.eax = 0x31415926; chain_drain_iret(v);
        CHECK(!dosvm_read(v, moved + 0x21c, &returned, sizeof(returned)) && returned == 0x31415926);
        memcpy(v->dpmi.ldt[data >> 3], old, sizeof(old));
        int31(v, 0x0302); CHECK(!in_pm()); chain_drain_iret(v); /* warm the original descriptor */
        uint32_t linear = rmcs(), flags, phys = as_lookup(&v->as, linear, &flags);
        CHECK(phys && !as_map(&v->as, linear & ~4095u, phys & ~4095u, PTE_U));
        int31(v, 0x0302); CHECK(in_pm() && cf() && !v->dpmi.depth);
        CHECK(!as_map(&v->as, linear & ~4095u, phys & ~4095u, flags));
        /* A callback can revoke a warmed mapping after entry as well. */
        int31(v, 0x0302); CHECK(!in_pm());
        CHECK(!as_map(&v->as, linear & ~4095u, phys & ~4095u, PTE_U));
        CHECK(dpmi_v86_return(v, &cur) == -EFAULT && in_pm() && !v->dpmi.depth);
        CHECK(!as_map(&v->as, linear & ~4095u, phys & ~4095u, flags));
        destroy(v, true); empty();
    }
    g_cpu_vme = false; arch_vme_install(0, false);
    puts("fx-dos26 dpmichain: PM-only IRQ, bounded BIOS chain, guest hooks, IRET result/IF and selector/page guards PASS");
}
