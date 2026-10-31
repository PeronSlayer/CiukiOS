/* fx-dosvm-beta1: Duke Nukem 3D (7821e95f, DOS/4GW, Apogee Sound System)
 * left IRQ 7 in service after "[dpmi] fail fn=000b bx=0" and "fn=0001
 * bx=024f cx=8". In DUKE3D.EXE's bound DOS/4GW those calls are its crash
 * path: the register dump reads the descriptor of a null FS/GS (000Bh,
 * BX=0) and a selector sweep frees, eight per bitmap byte, every LDT
 * selector created since its snapshot, ignoring CF (0001h, CX=8); a
 * 0100h DOS-memory selector (audiolib's ISR stack) is refused there. The
 * fault itself was never named. Independent probe, no game bytes: an
 * exception inside a PM IRQ 7 handler before its EOI, then the same calls
 * and the client's exit. The records name the exception, the IRQ it hit,
 * the refused selectors' kinds and the exit inside the handler; no EOI is
 * invented. SPDX-License-Identifier: GPL-2.0-only */
static void test_irqcrash(void)
{
    for (unsigned bits32 = 0; bits32 < 2; bits32++) {
        struct dosvm *v = dpmi_vm(true);
        struct dpmi *d = &v->dpmi;
        v86_start(); enter(v, bits32);
        uint16_t code = r16(cur.tf.cs), data = r16(cur.tf.ds);
        device_pic_reset(v, 1); device_out(v, 0x21, 0x7F); device_out(v, 0xA1, 0xFF);
        v->monitor.pic[0].irr = 0;
        cur.tf.ebx = 0x80; int31(v, 0x0100); dos_roundtrip(v); CHECK(!cf());
        uint16_t stack = r16(cur.tf.edx);
        CHECK(d->kind[stack >> 3] == DPMI_DOS);
        cur.tf.ebx = 6; cur.tf.ecx = code; cur.tf.edx = 0x780; int31(v, 0x0203); CHECK(!cf());
        cur.tf.ebx = 15; cur.tf.ecx = code; cur.tf.edx = 0x700; int31(v, 0x0205); CHECK(!cf());
        v->started = true; v->ticks = g_ticks; v->monitor.vif = true;
        CHECK(dosvm_irq_raise(dosvm_key(v), 7)); step(v, 0x20, 0);
        CHECK(in_pm() && r16(cur.tf.cs) == code && cur.tf.eip == 0x700 && d->depth == 1 && (v->monitor.pic[0].isr & 0x80));
        unsigned exceptions = dpmi_exception_logs, fails = dpmi_fail_logs;
        const uint8_t ud2[] = {0x0F, 0x0B};
        exec(v, ud2, sizeof(ud2), 6, 0);            /* the handler faults before its EOI */
        CHECK(in_pm() && r16(cur.tf.cs) == code && cur.tf.eip == 0x780 && d->depth == 2);
        if (dpmi_exception_logs != exceptions + 1 || !strstr(dpmi_exception_log, "n=06") ||
            !strstr(dpmi_exception_log, "irq=7 isr=0080") || !strstr(dpmi_exception_log, "default=0"))
            fprintf(stderr, "irqcrash bits32=%u exception records=%u: %s\n", bits32, dpmi_exception_logs - exceptions, dpmi_exception_log);
        CHECK(dpmi_exception_logs == exceptions + 1 && strstr(dpmi_exception_log, "n=06") &&
              strstr(dpmi_exception_log, "irq=7 isr=0080") && strstr(dpmi_exception_log, "default=0"));
        cur.tf.ebx = 0; cur.tf.es = data; cur.tf.edi = 0x100; int31(v, 0x000B);
        CHECK(cf() && dpmi_fail_logs == fails + 1 && strstr(last_dpmi_fail_log, "fn=000b bx=00000000") &&
              strstr(last_dpmi_fail_log, "check=selector:null"));
        cur.tf.ebx = stack; cur.tf.ecx = 8; int31(v, 0x0001);
        CHECK(cf() && dpmi_fail_logs == fails + 2 && strstr(last_dpmi_fail_log, "fn=0001") &&
              strstr(last_dpmi_fail_log, "check=selector:dos"));
        unsigned exits = dpmi_exit_logs;
        cur.tf.eax = 0x4C01; pm_int(v, 0x21);
        CHECK(!in_pm() && left && cur.tf.cs == DOS_SEG && !d->clients);
        if (dpmi_exit_logs != exits + 1 || !strstr(dpmi_exit_log, "irq=7"))
            fprintf(stderr, "irqcrash bits32=%u exit records=%u: %s\n", bits32, dpmi_exit_logs - exits, dpmi_exit_log);
        CHECK(dpmi_exit_logs == exits + 1 && strstr(dpmi_exit_log, "client=1 irq=7") && strstr(dpmi_exit_log, "isr=0080"));
        CHECK(v->monitor.pic[0].isr & 0x80);     /* still in service: the guest's, not the host's, EOI */
        dos_service(v);
        destroy(v, true); empty();
    }
    puts("fx-dosvm-beta1 crash in a PM IRQ 7 handler: exception record names n/IRQ/ISR, 000Bh null and 0001h DOS-memory refusals named, exit inside the handler recorded, ISR7 left to the guest PASS");
}
