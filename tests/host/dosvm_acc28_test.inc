/* fx-acc28: an EXEC completes where DOS's IRET restores the caller's stack,
 * also when the child replaced the INT 22h terminate address in its PSP.
 * img27c acc-dos-extenders: GWPROOF and PMWPROOF passed, the batch ended at
 * C:\DPROOF>, but "dosbox: program returned" never came. PMODE/W 1.33
 * (pmodewe.asm) stores pmcode16:_termhandler at PSP:0Ah, so DOS's
 * termination IRET (FreeDOS task.c return_user: CS:IP = ps_isv22 on the
 * parent's saved stack) lands in that handler, which far-jumps to the saved
 * EXEC return after its cleanup. The monitor retired an EXEC record only at
 * an IRET to the recorded CS:IP, so the shell's frame stayed pending
 * (exec_pending=1, no PROGRAM_RETURNED, no SHELL_READY).
 * Included by dosvm_test.c after dosvm_vme_test.inc. SPDX-License-Identifier: GPL-2.0-only */
#define ACC28_TERM_SEG 0x1400u   /* the extender's real-mode termination handler */
#define ACC28_TERM_IP 0x0456u
static void test_acc28_exec_terminate_address(void)
{
    for (unsigned vme = 0; vme < 2; vme++)
        for (unsigned hooked = 0; hooked < 2; hooked++) {
            struct dosvm *v = dpmi_vm(true); v86_start(); perfdos_settled(v); v86_set_vif(&v->monitor, true);
            if (vme) vme_arm(v);
            v->info.dos_ready = true;
            /* The kernel's return frame on the parent's saved stack: the
             * child's PSP:0Ah, the EXEC return unless the child hooked it. */
            uint16_t frame[3] = {hooked ? ACC28_TERM_IP : 0x123, hooked ? ACC28_TERM_SEG : CODE_SEG, V86_IF | 2};
            CHECK(!dosvm_write(v, (STACK_SEG << 4) + 0x7EA, frame, 6));
            v->exec_pending = 1; v->exec_frame[0].cs = CODE_SEG; v->exec_frame[0].ip = 0x123;
            v->exec_frame[0].ss = STACK_SEG; v->exec_frame[0].sp = 0x7F0; v->exec_frame[0].seq = ++v->observed_seq;
            v->launch_armed = true; v->launch_exec = true; v->launch_failed = false; v->launch_returned = false;
            v->launch_cs = CODE_SEG; v->launch_ip = 0x123; v->launch_ss = STACK_SEG; v->launch_sp = 0x7F0;
            enter(v, true);
            cur.tf.eax = 0x4C00; pm_int(v, 0x21); /* PMODE/W's protected-mode exit */
            CHECK(!in_pm() && !v->dpmi.clients && cur.tf.cs == DOS_SEG);
            /* An IRET elsewhere on the parent's segment is not the completion. */
            uint16_t other[3] = {0x200, CODE_SEG, V86_IF | 2};
            CHECK(!dosvm_write(v, (STACK_SEG << 4) + 0x700, other, 6));
            struct v86_frame saved = cur;
            cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = STACK_SEG; cur.tf.user_esp = 0x700; cur.tf.eax = 0;
            step(v, 13, 0);
            CHECK(v->exec_pending == 1 && !v->launch_returned && (uint16_t)cur.tf.user_esp == 0x706);
            cur = saved;
            /* DOS's termination IRET on the parent's stack. */
            cur.tf.cs = IRET_SEG; cur.tf.eip = 0; cur.tf.user_ss = STACK_SEG; cur.tf.user_esp = 0x7EA; cur.tf.eax = 0;
            step(v, 13, 0);
            CHECK(!v->exec_pending && v->launch_returned && !v->launch_failed);
            CHECK(cur.tf.cs == (hooked ? ACC28_TERM_SEG : CODE_SEG) && (uint16_t)cur.tf.user_esp == 0x7F0);
            if (vme) CHECK(!v->observed_count);
            /* The dosbox gate: no EXEC outstanding, no DPMI client. */
            CHECK(!v->exec_overflow && !v->dpmi.active && !v->dpmi.clients);
            destroy(v, true); empty();
        }
    g_cpu_vme = false;
    puts("PASS fx-acc28: EXEC completion at the caller's stack, with the EXEC return or a child's INT 22h handler (PMODE/W), VME on and off");
}
