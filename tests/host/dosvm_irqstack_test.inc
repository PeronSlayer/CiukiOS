/* fx-irqstack: Duke Nukem 3D (d2fd39d3), Shadow Warrior (a0cd4f68) and the
 * ROTT install's SNDSETUP (347f1900) faulted in the Apogee Sound System's
 * IRQ 7 path at the prologue stores "mov [ebp-0Ch],edx; mov [ebp-14h],edx"
 * with SS a 0100h DOS-memory selector (DOS/4GW's 0001h sweep names it
 * check=selector:dos) and ESP=f02007xx: the ISR switches to its own 2 KiB
 * DOS stack (16-bit, B=0) with MOV SS/MOV ESP=7FCh, a port read exits to the
 * monitor, and trap_return's IRET to that stack loaded SP only, leaving the
 * worker's kernel-stack high word in ESP; the next EBP frame addressed
 * f02007xx (#PF under QEMU TCG, #SS on a CPU that checks the limit).
 * Independent probe, no game bytes: libx86emu runs the client, the
 * production monitor takes every exit, iret_user_esp models the IRET.
 * Cases: 32- and 16-bit clients, the handler on the host's locked stack or
 * on its own 0100h stack, a nested IRQ 7 inside an IRQ 0 handler that runs
 * on its own stack (Duke's depth 2), architectural limits and TCG.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifdef CIUKI_DOSVM_GUEST_CPU
static void irqstack_put(uint8_t *code, unsigned *at, const uint8_t *bytes, unsigned n)
{ memcpy(code + *at, bytes, n); *at += n; }
static bool irqstack_sensitive(struct dosvm *v)
{
    uint8_t op = 0; uint32_t at = cs_linear(v);
    CHECK(!dosvm_read(v, at, &op, 1));
    return (op >= 0xE4 && op <= 0xE7) || (op >= 0xEC && op <= 0xEF) || op == 0xF4 || op == 0xFA || op == 0xFB || op == 0xCD || op == 0xCF;
}
/* Runs the client until the HLT at code:stop; every exit goes through the
 * production monitor. A client fault is handed to it too (the [dpmi]
 * exception record of the evidence) and ends the run. */
static uint16_t irqstack_isr7_ss;          /* SS:ESP at the IRQ 7 handler's first instruction */
static uint32_t irqstack_isr7_esp;
static bool irqstack_run(struct dosvm *v, uint16_t code, uint32_t stop, const char *name)
{
    for (unsigned exits = 0; exits < 64; exits++) {
        struct gcpu_event ev;
        if (in_pm() && r16(cur.tf.cs) == code && cur.tf.eip == 0x700) {
            irqstack_isr7_ss = r16(cur.tf.user_ss); irqstack_isr7_esp = iret_user_esp(v, &cur);
        }
        int rc = if_cpu_run(v, &ev);
        if (rc == GCPU_BUDGET) continue;
        if (in_pm() && r16(cur.tf.cs) == code && cur.tf.eip == stop && ev.vector == 13) return true;
        bool fault = rc == GCPU_FAULT || ev.vector == 12 || ev.vector == 14 || (ev.vector == 13 && !irqstack_sensitive(v));
        if (fault) {
            uint8_t op[6] = {0}; uint32_t at = cs_linear(v);
            CHECK(!dosvm_read(v, at, op, sizeof(op)));
            fprintf(stderr, "fx-irqstack %s: client fault n=%02x err=%x at %04x:%08x ss=%04x esp=%08x ebp=%08x code=%02x%02x%02x%02x%02x%02x\n",
                    name, ev.vector, ev.err, r16(cur.tf.cs), cur.tf.eip, r16(cur.tf.user_ss), cur.tf.user_esp, cur.tf.ebp,
                    op[0], op[1], op[2], op[3], op[4], op[5]);
            unsigned records = dpmi_exception_logs;
            if (ev.vector == 14) fake_cr2 = ev.cr2;
            step(v, ev.vector, ev.err);
            if (dpmi_exception_logs != records) fprintf(stderr, "fx-irqstack %s: %s\n", name, dpmi_exception_log);
            return false;
        }
        if (ev.vector == 1) debug_dr6 = ev.dr6;
        step(v, ev.vector, ev.err);
    }
    fprintf(stderr, "fx-irqstack %s: no return to code:%x (at %04x:%08x depth %u)\n", name, stop, r16(cur.tf.cs), cur.tf.eip, v->dpmi.depth);
    return false;
}
/* The ISR body: optionally save SS:ESP and switch to a private stack (MOV
 * SS,AX; MOV ESP,EDX=7FCh, as in DUKE3D.EXE and SW.EXE), read a DSP port
 * (exit), call a function that builds a C frame and stores through EBP,
 * restore SS:ESP, EOI (exit) and IRET. In 16-bit code the frame uses
 * 32-bit registers and addressing. */
static unsigned irqstack_isr(uint8_t *c, unsigned at, bool bits32, uint16_t own, uint8_t eoi_port, unsigned *func_call)
{
    const uint8_t o32 = 0x66;
    if (own) {
        uint8_t ax[4] = {0x66, 0xB8, (uint8_t)own, (uint8_t)(own >> 8)};
        if (bits32) irqstack_put(c, &at, ax, 4); else irqstack_put(c, &at, ax + 1, 3);
        if (!bits32) irqstack_put(c, &at, &o32, 1);
        irqstack_put(c, &at, (const uint8_t[]){0xBA, 0xFC, 0x07, 0x00, 0x00}, 5);   /* mov edx,7FCh */
        irqstack_put(c, &at, (const uint8_t[]){0x8C, 0xD6}, 2);                     /* mov si,ss */
        if (!bits32) irqstack_put(c, &at, &o32, 1);
        irqstack_put(c, &at, (const uint8_t[]){0x89, 0xE7}, 2);                     /* mov edi,esp */
        irqstack_put(c, &at, (const uint8_t[]){0x8E, 0xD0}, 2);                     /* mov ss,ax */
        if (!bits32) irqstack_put(c, &at, &o32, 1);
        irqstack_put(c, &at, (const uint8_t[]){0x89, 0xD4}, 2);                     /* mov esp,edx */
    }
    if (!bits32) irqstack_put(c, &at, &o32, 1);
    irqstack_put(c, &at, (const uint8_t[]){0xBA, 0x2E, 0x02, 0x00, 0x00}, 5);       /* mov edx,22Eh */
    irqstack_put(c, &at, (const uint8_t[]){0xEC}, 1);                               /* in al,dx: exit */
    *func_call = at;
    irqstack_put(c, &at, (const uint8_t[]){0xE8, 0, 0, 0, 0}, bits32 ? 5 : 3);      /* call func */
    if (own) {
        irqstack_put(c, &at, (const uint8_t[]){0x8E, 0xD6}, 2);                     /* mov ss,si */
        if (!bits32) irqstack_put(c, &at, &o32, 1);
        irqstack_put(c, &at, (const uint8_t[]){0x89, 0xFC}, 2);                     /* mov esp,edi */
    }
    irqstack_put(c, &at, (const uint8_t[]){0xB0, 0x20, 0xE6, eoi_port}, 4);         /* EOI: exit */
    irqstack_put(c, &at, (const uint8_t[]){0xCF}, 1);                               /* iret(d) */
    return at;
}
static unsigned irqstack_func(uint8_t *c, unsigned at, bool bits32, unsigned call)
{
    unsigned w = bits32 ? 4 : 2;
    int32_t rel = (int32_t)at - (int32_t)(call + 1 + w);
    memcpy(c + call + 1, &rel, w);
    if (bits32) irqstack_put(c, &at, (const uint8_t[]){0x55, 0x89, 0xE5, 0x83, 0xEC, 0x14, 0x89, 0x55, 0xF4, 0x89, 0x55, 0xEC, 0xC9, 0xC3}, 14);
    else irqstack_put(c, &at, (const uint8_t[]){0x66, 0x55, 0x66, 0x89, 0xE5, 0x66, 0x83, 0xEC, 0x14,
                                                 0x67, 0x66, 0x89, 0x55, 0xF4, 0x67, 0x66, 0x89, 0x55, 0xEC, 0x66, 0xC9, 0xC3}, 22);
    return at;
}
static uint16_t irqstack_dos_stack(struct dosvm *v)
{
    cur.tf.ebx = 0x80; int31(v, 0x0100); dos_roundtrip(v); CHECK(!cf());   /* 2 KiB: the evidence's 7FCh top */
    uint16_t sel = r16(cur.tf.edx);
    struct dpmi_seg s; CHECK(dpmi_seg(v, sel, &s) && !s.big && s.limit == 0x7FF && v->dpmi.kind[sel >> 3] == DPMI_DOS);
    return sel;
}
/* A 32-bit client gets 32-bit code and, as DOS/4GW's flat stack, a 32-bit
 * main SS; a 16-bit client keeps both 16-bit. */
static void irqstack_prepare(struct dosvm *v, bool bits32, uint16_t *code, uint32_t *base)
{
    if_cpu_vm = v;
    v86_start(); enter(v, bits32);
    *code = r16(cur.tf.cs);
    if (bits32) { v->dpmi.ldt[*code >> 3][1] |= 0x400000u; v->dpmi.ldt[r16(cur.tf.user_ss) >> 3][1] |= 0x400000u; }
    *base = seg_base(v, *code);
    device_pic_reset(v, 1); device_out(v, 0xA1, 0xFF);
    v->monitor.pic[0].irr = 0;
    v->started = true; v->ticks = g_ticks; v->monitor.vif = true;
}
/* The interrupted main context: a HLT the case ends at. */
static void irqstack_main(struct dosvm *v, uint32_t base)
{
    uint8_t hlt = 0xF4; CHECK(!dosvm_write(v, base + 0x300, &hlt, 1));
    cur.tf.eip = 0x300; cur.tf.eflags = V86_IF | 2; v->monitor.vif = true;
}
/* One IRQ 7 to a handler on the host stack (own=false) or on its own 0100h
 * stack. Before the fix only the 32-bit client on the host's 32-bit locked
 * stack survives. */
static bool irqstack_single(bool bits32, bool own, bool tcg)
{
    char name[64]; snprintf(name, sizeof(name), "irq7 bits32=%u own=%u tcg=%u", bits32, own, tcg);
    struct dosvm *v = dpmi_vm(true);
    struct dpmi *d = &v->dpmi;
    uint16_t code; uint32_t base;
    irqstack_prepare(v, bits32, &code, &base);
    uint16_t stack = own ? irqstack_dos_stack(v) : 0;
    cur.tf.ebx = 0x0F; cur.tf.ecx = code; cur.tf.edx = 0x700; int31(v, 0x0205); CHECK(!cf());
    uint8_t c[128] = {0}; unsigned call;
    unsigned end = irqstack_isr(c, 0, bits32, stack, 0x20, &call);
    unsigned func = (end + 15) & ~15u;
    irqstack_func(c, func, bits32, call);
    CHECK(!dosvm_write(v, base + 0x700, c, sizeof(c)));
    irqstack_main(v, base);
    device_out(v, 0x21, 0x7F);
    uint32_t main_esp = cur.tf.user_esp, main_ss = cur.tf.user_ss, exceptions = d->stats.exceptions;
    CHECK(dosvm_irq_raise(dosvm_key(v), 7)); step(v, 0x20, 0);
    CHECK(in_pm() && r16(cur.tf.cs) == code && cur.tf.eip == 0x700 && d->depth == 1 && (v->monitor.pic[0].isr & 0x80));
    struct dpmi_seg host; CHECK(dpmi_seg(v, DPMI_HOST_SS, &host));
    CHECK(r16(cur.tf.user_ss) == DPMI_HOST_SS && host.big == bits32 && host.limit == DPMI_HSTACK_BYTES - 1 &&
          host.base == d->hstack.base && cur.tf.user_esp < DPMI_HSTACK_BYTES);
    uint32_t entry_sp = cur.tf.user_esp, w = bits32 ? 4 : 2;
    bool ok = irqstack_run(v, code, 0x300, name);
    if (ok) {
        CHECK(!d->depth && r16(cur.tf.user_ss) == r16(main_ss) && cur.tf.user_esp == main_esp &&
              !(v->monitor.pic[0].isr & 0x80) && v->monitor.vif && d->stats.exceptions == exceptions);
        /* The two stores landed in the stack the handler chose, 0Ch and 14h
         * below its frame pointer: 7FCh (or the host frame) - return - EBP. */
        uint32_t ebp = (own ? 0x7FCu : entry_sp) - w - 4, linear, x = 0;
        CHECK(dpmi_ptr(v, own ? stack : DPMI_HOST_SS, ebp - 0x14, 12, false, &linear));
        CHECK(!dosvm_read(v, linear + 8, &x, 4) && x == 0x22E && !dosvm_read(v, linear, &x, 4) && x == 0x22E);
    }
    destroy(v, true); empty();
    return ok;
}
/* Duke Nukem 3D's depth 2 (DUKE3D.EXE has three stack-switching ISRs): an
 * IRQ 0 handler switches to its own 0100h stack, sends its EOI and enables
 * interrupts; IRQ 7 nests on that 16-bit stack, switches to the second
 * 0100h stack, returns, and the IRQ 0 handler then builds its C frame on
 * its own stack. */
static bool irqstack_nested(bool tcg)
{
    char name[64]; snprintf(name, sizeof(name), "irq0+irq7 nested tcg=%u", tcg);
    struct dosvm *v = dpmi_vm(true);
    struct dpmi *d = &v->dpmi;
    uint16_t code; uint32_t base;
    irqstack_prepare(v, true, &code, &base);
    uint16_t timer = irqstack_dos_stack(v), sound = irqstack_dos_stack(v);
    cur.tf.ebx = 0x08; cur.tf.ecx = code; cur.tf.edx = 0x600; int31(v, 0x0205); CHECK(!cf());
    cur.tf.ebx = 0x0F; cur.tf.ecx = code; cur.tf.edx = 0x700; int31(v, 0x0205); CHECK(!cf());
    uint8_t c[0x200] = {0}; unsigned at = 0, call0, call7;
    /* IRQ 0 at 600h: own stack, EOI, STI (IRQ 7 nests here), then its frame. */
    irqstack_put(c, &at, (const uint8_t[]){0x66, 0xB8, (uint8_t)timer, (uint8_t)(timer >> 8), 0xBA, 0xFC, 0x07, 0, 0,
                                            0x8C, 0xD6, 0x89, 0xE7, 0x8E, 0xD0, 0x89, 0xD4}, 17);
    irqstack_put(c, &at, (const uint8_t[]){0xB0, 0x20, 0xE6, 0x20, 0xFB, 0x90}, 6); /* EOI, STI, NOP */
    irqstack_put(c, &at, (const uint8_t[]){0xBA, 0x2E, 0x02, 0, 0, 0xEC}, 6);      /* in al,dx: IRQ 7 nests */
    call0 = at; irqstack_put(c, &at, (const uint8_t[]){0xE8, 0, 0, 0, 0}, 5);
    irqstack_put(c, &at, (const uint8_t[]){0x8E, 0xD6, 0x89, 0xFC, 0xCF}, 5);
    unsigned func0 = (at + 15) & ~15u;
    at = irqstack_func(c, func0, true, call0);
    unsigned isr7 = 0x100;
    unsigned end7 = irqstack_isr(c, isr7, true, sound, 0x20, &call7);
    irqstack_func(c, (end7 + 15) & ~15u, true, call7);
    CHECK(!dosvm_write(v, base + 0x600, c, sizeof(c)));
    irqstack_main(v, base);
    device_out(v, 0x21, 0x7E);
    uint32_t main_esp = cur.tf.user_esp, exceptions = d->stats.exceptions;
    CHECK(dosvm_irq_raise(dosvm_key(v), 0)); step(v, 0x20, 0);
    CHECK(in_pm() && cur.tf.eip == 0x600 && d->depth == 1 && (v->monitor.pic[0].isr & 1));
    CHECK(dosvm_irq_raise(dosvm_key(v), 7));
    bool ok = irqstack_run(v, code, 0x300, name);
    if (ok) {
        /* IRQ 7 nested on the IRQ 0 handler's own 16-bit stack (f3-23: a
         * handler's private stack stays current), below its 7FCh top. */
        CHECK(!d->depth && cur.tf.user_esp == main_esp && !v->monitor.pic[0].isr && d->stats.exceptions == exceptions &&
              v->monitor.stats.delivered[7] == 1 && d->stats.max_depth == 2);
        CHECK(irqstack_isr7_ss == timer && irqstack_isr7_esp == 0x7FC - 12);
        uint32_t linear, x = 0;
        CHECK(dpmi_ptr(v, timer, 0x7FC - 8 - 0x14, 4, false, &linear) && !dosvm_read(v, linear, &x, 4) && x == 0x22E);
        CHECK(dpmi_ptr(v, sound, 0x7FC - 8 - 0x14, 4, false, &linear) && !dosvm_read(v, linear, &x, 4) && x == 0x22E);
    }
    destroy(v, true); empty();
    return ok;
}
/* arch_espfix (arch.h) for every kernel stack slot (vmm.c: F0000000h + n *
 * 9000h, guard page and 32 KiB) and frame depth below its top: the ESPFIX
 * ESP and the ESP after the IRET's five pops both have high word 0 and the
 * base keeps the frame's linear address. Ring-0, V86 and 32-bit SS frames
 * keep the ordinary IRET. */
static void irqstack_espfix_values(void)
{
    const uint32_t data16 = 0x0000F200u, data32 = 0x0040F200u;
    for (uint32_t slot = 0; slot < 1360; slot++) for (uint32_t below = 20; below < 0x8000u; below += 0x7F4u) {
        uint32_t frame = 0xF0000000u + (slot + 1) * 0x9000u - below, esp = frame;
        CHECK(arch_espfix(0x0087, 0x202, data16, &esp) && esp >= 0x1000u && esp + 20 < 0x10000u);
        uint32_t base = frame - esp;
        CHECK(!(base & 0xFFFu) && base + esp == frame);
    }
    uint32_t esp = 0xF0200FECu;
    CHECK(!arch_espfix(0x0008, 0x202, data16, &esp) && !arch_espfix(0x0087, 0x20202, data16, &esp) &&
          !arch_espfix(0x0087, 0x202, data32, &esp) && esp == 0xF0200FECu);
}
static void test_irqstack(void)
{
    irqstack_espfix_values();
    const struct gcpu_ops ops = {if_cpu_read, if_cpu_write, bios_cpu_descriptor, if_cpu_unexpected, 0};
    gcpu_init(&ops);
    unsigned failed = 0, runs = 0;
    for (unsigned tcg = 0; tcg < 2; tcg++) {
        gcpu_set_tcg(tcg);
        for (unsigned bits = 0; bits < 2; bits++) for (unsigned own = 0; own < 2; own++) {
            runs++; failed += !irqstack_single(bits, own, tcg);
        }
        runs++; failed += !irqstack_nested(tcg);
    }
    gcpu_set_tcg(getenv("GUEST_TCG") != 0);
    gcpu_done(); if_cpu_vm = 0;
#ifdef FX_IRQSTACK_BASELINE
    printf("fx-irqstack baseline (trap_return before ESPFIX): %u of %u cases fault\n", failed, runs);
    CHECK(failed == runs - 2);   /* only the 32-bit client on the host's 32-bit stack survives */
#else
    CHECK(!failed && runs == 10);
    puts("fx-irqstack 32/16-bit DPMI IRQ handlers on the host stack, their own 0100h stack and nested at depth 2 (limits and TCG): C frames after an exit stay in the stack segment PASS");
#endif
}
#else
static void test_irqstack(void) { puts("fx-irqstack CPU probe: SKIP (no libx86emu headers)"); }
#endif
