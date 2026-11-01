/* fx-raptorkbd: Raptor (DOS/4GW, Beta image ee36794b, calibration a6ac1e89)
 * ignored Enter, arrows and Abort at Choose Difficulty while every make and
 * break reached its IRQ 1 handler (`in60` equals `queued`, int9=0). The
 * GPL source (dosraptor, GFX/KBDAPI.C KBD_ReadScan, GFX/swdapi.c
 * SWD_Dialog) explains why: the protected-mode IRQ 1 handler reads port
 * 60h once, sends its EOI, keeps no BIOS chain and stores the make in
 * `lastscan`; the dialog loop takes it with _disable(); g_key = lastscan;
 * g_ascii = lastascii; lastscan = 0; lastascii = 0; _enable(). An IRQ 1
 * delivered between that read and that clear loses the key. The monitor
 * did deliver there: with IRQ 1 pending at the trapped CLI it single-steps
 * the region (f3-15) and, once two 1 kHz ticks have passed since the wait
 * began (the f3-44 compatibility bound), forces virtual IF; a VM that is
 * descheduled for 2 ms inside those seven instructions reaches that bound
 * mid-region. With the region done, the pending IRQ waited for a physical
 * IRQ to land after STI's shadow, which a tight CLI/STI loop rarely offers.
 * Independent model, no game bytes: the loop and the handler are written
 * from the source in this file's own assembly; libx86emu runs them one
 * instruction per slice and the production monitor, 8042 and PIC take
 * every exit. Cases: the VM loses 2 ms at each boundary of the region, or
 * none (IRQ 1 must still come right after the instruction following STI);
 * a traced region longer than the exemption still meets the f3-44 bound.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifdef CIUKI_DOSVM_GUEST_CPU
#define RKBD_TOP 0x2F0u        /* the dialog loop */
#define RKBD_STI 0x313u        /* its _enable() */
#define RKBD_STOP 0x320u       /* HLT: the loop took Enter */
#define RKBD_ISR 0x700u        /* the IRQ 1 handler */
#define RKBD_DSVAL 0x7F0u      /* the handler's DS selector (Watcom __GETDS) */
#define RKBD_LASTSCAN 0x600u   /* DS offsets */
#define RKBD_GKEY 0x608u
/* top: cli; mov eax,[lastscan]; xor edx,edx; mov [g_key],eax;
 * mov eax,[lastascii]; mov [lastscan],edx; mov [g_ascii],eax;
 * mov [lastascii],edx; sti; cld; cmp dword [g_key],1Ch; je done;
 * jmp top; done: hlt (32-bit, nasm). */
static const uint8_t rkbd_main[] = {
    0xFA, 0xA1, 0x00, 0x06, 0x00, 0x00, 0x31, 0xD2, 0xA3, 0x08, 0x06, 0x00,
    0x00, 0xA1, 0x04, 0x06, 0x00, 0x00, 0x89, 0x15, 0x00, 0x06, 0x00, 0x00,
    0xA3, 0x0C, 0x06, 0x00, 0x00, 0x89, 0x15, 0x04, 0x06, 0x00, 0x00, 0xFB,
    0xFC, 0x83, 0x3D, 0x08, 0x06, 0x00, 0x00, 0x1C, 0x74, 0x02, 0xEB, 0xD0,
    0xF4,
};
/* push ds; push eax; push edx; mov ds,[cs:7F0h]; mov edx,60h; sub eax,eax;
 * in al,dx; mov edx,20h; mov [key],al; mov al,20h; out dx,al (EOI);
 * mov al,[key]; test al,80h; jnz release; cmp al,0E0h; je out;
 * movzx eax,al; mov [lastscan],eax; mov byte [eax+680h],1; jmp out;
 * release: and al,7Fh; movzx eax,al; mov byte [eax+680h],0;
 * out: pop edx; pop eax; pop ds; iretd. No chain to the previous handler. */
static const uint8_t rkbd_isr[] = {
    0x1E, 0x50, 0x52, 0x2E, 0x8E, 0x1D, 0xF0, 0x07, 0x00, 0x00, 0xBA, 0x60,
    0x00, 0x00, 0x00, 0x29, 0xC0, 0xEC, 0xBA, 0x20, 0x00, 0x00, 0x00, 0xA2,
    0x10, 0x06, 0x00, 0x00, 0xB0, 0x20, 0xEE, 0xA0, 0x10, 0x06, 0x00, 0x00,
    0xA8, 0x80, 0x75, 0x15, 0x3C, 0xE0, 0x74, 0x1D, 0x0F, 0xB6, 0xC0, 0xA3,
    0x00, 0x06, 0x00, 0x00, 0xC6, 0x80, 0x80, 0x06, 0x00, 0x00, 0x01, 0xEB,
    0x0C, 0x24, 0x7F, 0x0F, 0xB6, 0xC0, 0xC6, 0x80, 0x80, 0x06, 0x00, 0x00,
    0x00, 0x5A, 0x58, 0x1F, 0xCF,
};
/* The boundaries inside the region: the instruction about to run. */
static const uint32_t rkbd_region[] = {0x2F1, 0x2F6, 0x2F8, 0x2FD, 0x302, 0x308, 0x30D, 0x313};
struct rkbd {
    const char *name;
    uint16_t code;
    uint32_t stop, cli, sti;     /* the region: (cli, sti] */
    int lose_at;                 /* region index where the VM loses 2 ms, or -1 */
    bool pressed, lost_time;
    unsigned inside, delivered, steps;
    uint32_t at;                 /* interrupted EIP of the first IRQ 1 */
};
static struct dosvm *rkbd_vm(struct rkbd *t, const uint8_t *main, unsigned main_len)
{
    struct dosvm *v = dpmi_vm(true);
    uint32_t base;
    irqstack_prepare(v, true, &t->code, &base);
    cur.tf.ebx = 0x09; cur.tf.ecx = t->code; cur.tf.edx = RKBD_ISR; int31(v, 0x0205); CHECK(!cf());
    CHECK(!dosvm_write(v, base + RKBD_TOP, main, main_len));
    CHECK(!dosvm_write(v, base + RKBD_ISR, rkbd_isr, sizeof(rkbd_isr)));
    uint16_t ds = (uint16_t)cur.tf.ds;
    CHECK(!dosvm_write(v, base + RKBD_DSVAL, &ds, sizeof(ds)));
    uint8_t zero[0x180] = {0};
    CHECK(!dosvm_write(v, seg_base(v, ds) + RKBD_LASTSCAN, zero, sizeof(zero)));
    cur.tf.eip = RKBD_TOP; cur.tf.eflags = V86_IF | 2; v->monitor.vif = true;
    device_out(v, 0x21, 0xFD);                  /* IRQ 1 only */
    step(v, 0x20, 0);                           /* an observed boundary */
    CHECK(!left && in_pm() && cur.tf.eip == RKBD_TOP && v->monitor.vif && !v->dpmi.depth);
    return v;
}
/* Enter is pressed while the loop is at its CLI, so IRQ 1 is pending when
 * the CLI traps; then the client runs one instruction per slice. */
static bool rkbd_run(struct dosvm *v, struct rkbd *t)
{
    for (unsigned n = 0; n < 4000; n++) {
        if (!in_pm()) { rm_iret_roundtrip_dos(v); CHECK(in_pm()); continue; }
        bool main = r16(cur.tf.cs) == t->code && !v->dpmi.depth;
        if (main && !t->pressed && cur.tf.eip == t->cli) {
            CHECK(dosvm_kbd_event(v, 0x1C, 1));
            t->pressed = true;
        }
        if (main && t->pressed && !t->lost_time && t->lose_at >= 0 && !t->delivered &&
            cur.tf.eip == rkbd_region[t->lose_at] && v->dpmi.if_waiting) {
            g_ticks += DPMI_IF_WAIT_MS;         /* the VM was descheduled at this exit */
            t->lost_time = true;
        }
        struct gcpu_event ev;
        int rc = tfleak_cpu(v, &ev, 1);
        t->steps++;
        if (rc == GCPU_BUDGET) continue;
        if (r16(cur.tf.cs) == t->code && ev.vector == 13 && !ev.err && cur.tf.eip == t->stop) return true;
        if (ev.vector == 1) debug_dr6 = ev.dr6;
        if (ev.vector == 14) fake_cr2 = ev.cr2;
        uint32_t delivered = v->monitor.stats.delivered[1];
        step(v, ev.vector, ev.err);
        if (v->info.state >= DOSVM_STOPPING) {
            fprintf(stderr, "fx-raptorkbd %s: VM stopped at %04x:%08x\n", t->name, r16(cur.tf.cs), cur.tf.eip);
            return false;
        }
        if (v->monitor.stats.delivered[1] != delivered) {
            CHECK(v->dpmi.depth && cur.tf.eip == RKBD_ISR);
            uint32_t at = v->dpmi.rec[v->dpmi.depth - 1].saved.tf.eip;
            if (!t->delivered++) t->at = at;
            if (at > t->cli && at <= t->sti) t->inside++;
        }
    }
    return false;
}
static uint32_t rkbd_gkey(struct dosvm *v)
{
    uint32_t key = 0;
    CHECK(!dosvm_read(v, seg_base(v, (uint16_t)cur.tf.ds) + RKBD_GKEY, &key, sizeof(key)));
    return key;
}
/* The dialog loop with the VM descheduled for 2 ms at region index
 * lose_at (-1: never). Enter must end the loop, delivered after STI. */
static bool rkbd_case_dialog(int lose_at)
{
    char name[64];
    if (lose_at < 0) snprintf(name, sizeof(name), "dialog, no lost time");
    else snprintf(name, sizeof(name), "dialog, 2 ms lost at %03x", rkbd_region[lose_at]);
    struct rkbd t = {.name = name, .stop = RKBD_STOP, .cli = RKBD_TOP, .sti = RKBD_STI, .lose_at = lose_at};
    struct dosvm *v = rkbd_vm(&t, rkbd_main, sizeof(rkbd_main));
    bool ended = rkbd_run(v, &t);
    uint32_t key = rkbd_gkey(v);
    bool ok = ended && key == 0x1C && t.delivered == 1 && !t.inside && t.at == RKBD_STI + 2 &&
              (lose_at < 0 || t.lost_time);
    printf("fx-raptorkbd %s: %s (Enter %s, IRQ 1 delivered %u at %08x, %u inside the CLI region, %u slices)\n",
           name, ok ? "PASS" : "FAIL", ended && key == 0x1C ? "taken" : "lost",
           t.delivered, t.at, t.inside, t.steps);
    destroy(v, true); empty();
    return ok;
}
/* A traced region longer than the exemption (cli; 96 x nop; sti; hlt):
 * the f3-44 bound still applies once the exemption's steps are spent, so
 * a long CLI section cannot hold a pending IRQ for 4096 steps. */
static bool rkbd_case_long(void)
{
    uint8_t c[1 + 96 + 2];
    c[0] = 0xFA; memset(c + 1, 0x90, 96); c[97] = 0xFB; c[98] = 0xF4;
    struct rkbd t = {.name = "long region", .stop = RKBD_TOP + 98, .cli = RKBD_TOP, .sti = RKBD_TOP + 97,
                     .lose_at = -1};
    struct dosvm *v = rkbd_vm(&t, c, sizeof(c));
    bool forced = false;
    for (unsigned n = 0; n < 400 && !t.delivered; n++) {
        bool main = r16(cur.tf.cs) == t.code && !v->dpmi.depth;
        if (main && !t.pressed && cur.tf.eip == t.cli) { CHECK(dosvm_kbd_event(v, 0x1C, 1)); t.pressed = true; }
        if (main && t.pressed && !t.lost_time && cur.tf.eip == t.cli + 2 && v->dpmi.if_waiting) {
            g_ticks += DPMI_IF_WAIT_MS; t.lost_time = true;
        }
        struct gcpu_event ev;
        int rc = tfleak_cpu(v, &ev, 1);
        if (rc == GCPU_BUDGET) continue;
        if (ev.vector == 1) debug_dr6 = ev.dr6;
        uint32_t delivered = v->monitor.stats.delivered[1];
        step(v, ev.vector, ev.err);
        if (v->monitor.stats.delivered[1] != delivered) {
            t.delivered++;
            t.at = v->dpmi.rec[v->dpmi.depth - 1].saved.tf.eip;
            forced = t.at > t.cli && t.at < t.sti;
        }
    }
#ifdef DPMI_IF_TRACE_STEPS
    unsigned bound = DPMI_IF_TRACE_STEPS;
#else
    unsigned bound = 0;                 /* the monitor before fx-raptorkbd */
#endif
    bool ok = forced && t.at >= t.cli + 1 + bound && t.at <= t.cli + 3 + bound;
    printf("fx-raptorkbd long region: %s (IRQ 1 forced at %08x, exemption %u steps)\n",
           ok ? "PASS" : "FAIL", t.at, bound);
    destroy(v, true); empty();
    return ok;
}
static void test_raptorkbd(void)
{
    const struct gcpu_ops ops = {if_cpu_read, if_cpu_write, bios_cpu_descriptor, if_cpu_unexpected, 0};
    gcpu_init(&ops);
    unsigned runs = 0, failed = 0;
    for (int at = -1; at < (int)(sizeof(rkbd_region) / sizeof(rkbd_region[0])); at++) {
        runs++; failed += !rkbd_case_dialog(at);
    }
    runs++; failed += !rkbd_case_long();
    gcpu_done(); if_cpu_vm = 0;
    printf("fx-raptorkbd: %u of %u cases fail\n", failed, runs);
    CHECK(!failed && runs == 10);
    puts("fx-raptorkbd Raptor dialog loop (CLI; read lastscan; clear; STI) with IRQ 1 pending at its CLI and the VM descheduled at every boundary: Enter taken, IRQ 1 after the instruction following STI, never inside the region; long traced region keeps the f3-44 bound PASS");
}
#else
static void test_raptorkbd(void) { puts("fx-raptorkbd CPU probe: SKIP (no libx86emu headers)"); }
#endif
