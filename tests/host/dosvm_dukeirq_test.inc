/* fx-dukeirq: lifetime of virtual IRQ requests (SB16 DSP, 8042, 16550,
 * PIT) under real-mode and DOS/4GW-style protected-mode handlers.
 * Independently written protocol models: no Duke Nukem 3D, Apogee Sound
 * System or DOS/4GW bytes. DSP/DMA, mixer, PIC, DPMI reflection, real-mode
 * callbacks and the BIOS are production code; guest instructions are
 * modeled at synthetic CPU boundaries as in dosvm_dpmiconf_test.inc.
 * Research and evidence limits: docs/validation/fx-dukeirq.md.
 * SPDX-License-Identifier: GPL-2.0-only */
static const uint8_t dukeirq_out20[] = {0xE6, 0x20};
static const char *dukeirq_only;
static bool dukeirq_case(const char *name)
{
    if (dukeirq_only && *dukeirq_only && strcmp(dukeirq_only, "all") && strcmp(dukeirq_only, name)) return false;
    printf("fx-dukeirq case %s\n", name); fflush(stdout);
    return true;
}
/* BLASTER.C's SB16 path: 8-bit auto-init DMA 1, 41h rate, C6h blocks
 * (B6h on DMA 5 for 16-bit), as in the owner's record "play_dma=1
 * hz=11000 units=512". */
static void dukeirq_play(struct dosvm *v, bool bits16, unsigned rate, unsigned units)
{
    if (bits16) dma16(v, 5, 0x20000, 4095, true);
    else dma8(v, 1, 0x20000, 4095, true);
    dsp(v, 0xD1);
    dsp(v, 0x41); dsp(v, rate >> 8); dsp(v, rate & 255);
    dsp(v, bits16 ? 0xB6 : 0xC6); dsp(v, bits16 ? 0x10 : 0x00);
    dsp(v, (units - 1) & 255); dsp(v, (units - 1) >> 8);
}
static unsigned dukeirq_hwint(const struct dosvm *v)
{
    unsigned n = 0;
    for (unsigned i = 0; i < v->dpmi.depth; i++) n += !!(v->dpmi.rec[i].flags & DPMI_RF_HWINT);
    return n;
}

/* ---- 1. The owner's report, replayed ----
 * Apogee's BLASTER_ServiceInterrupt reads mixer 82h and chains to the
 * previous vector when neither DMA cause is set (BLASTER.C; Creative guide
 * 2-5 prescribes the chain). DOS/4GW installs a handler hooked with
 * INT 21h/25h inside its auto-passup range for both modes: the real-mode
 * vector resignals the interrupt in protected mode (Open Watcom C/C++
 * Programmer's Guide, DOS/4GW 10.1). Under a DPMI host the passup is a
 * real-mode callback. A chained interrupt therefore comes back to the same
 * handler: each turn adds a reflection and a callback record and one DOS/4GW
 * transfer stack, until error 2002. Modeled with the documented six-byte
 * CALL FAR/IRET passup and the host's default protected-mode handler. */
static uint16_t dukeirq_rm_stack_sel; /* DS of the last callback entry: the real-mode SS:SP selector */
static unsigned dukeirq_passup(struct dosvm *v, uint16_t code, uint16_t old_cs, uint32_t old_ip,
                               uint16_t callback)
{
    unsigned turns = 0;
    while (turns < 11 && !(mixer_r(v, 0x82) & 3)) {
        cur.tf.cs = old_cs; cur.tf.eip = old_ip;          /* _chain_intr(BLASTER_OldInt) */
        step(v, 13, 0);                                    /* host default: INT 0Fh in V86 */
        if (in_pm() || cur.tf.cs != CODE_SEG || cur.tf.eip != 0x900) break;
        rm_push16(v, CODE_SEG); rm_push16(v, 0x905);      /* passup stub: CALL FAR callback */
        cur.tf.cs = 0xF000; cur.tf.eip = callback;
        step(v, 13, 0);
        if (!in_pm() || r16(cur.tf.cs) != code || cur.tf.eip != 0x740) break;
        turns++;
        dukeirq_rm_stack_sel = r16(cur.tf.ds);
        pm_push(v, cur.tf.eflags & 0x0DD5u); pm_push(v, code); pm_push(v, 0x744);
        cur.tf.eip = 0x700;                                /* resignalled to the same handler */
    }
    return turns;
}
/* One SB interrupt in the DOS/4GW-style handler that re-enables interrupts
 * before its EOI: STI, mixer 82h, DSP ACK, then callback work with IF set
 * across several 46.5 ms blocks, CLI, EOI and IRET (DOS/4GW FAQ 4e). */
static void dukeirq_service_sti(struct dosvm *v, uint16_t code, unsigned work_ms, uint16_t old_cs,
                                uint32_t old_ip, uint16_t callback, const char *label)
{
    CHECK(in_pm() && r16(cur.tf.cs) == code && cur.tf.eip == 0x700);
    CHECK(v->dpmi.depth == 1 && dukeirq_hwint(v) == 1 && (v->monitor.pic[0].isr & 0x20));
    uint8_t status = mixer_r(v, 0x82);
    if (!(status & 3)) {
        unsigned turns = dukeirq_passup(v, code, old_cs, old_ip, callback);
        const struct dpmi_record *top = v->dpmi.depth ? &v->dpmi.rec[v->dpmi.depth - 1] : 0;
        /* The owner's DOS/4GW dump: "SS 1FA7", the callback's real-mode
         * stack selector at depth 23 (DPMI_IDX_TEMP + 22). */
        fprintf(stderr, "fx-dukeirq %s: IRQ5 entered with mixer 82h=%02x irr=%02x isr=%02x; chained "
                "passdown/passup turns=%u dpmi_depth=%u hwint=%u top_kind=%u%s rm_stack_selector=%04x\n",
                label, status, v->monitor.pic[0].irr, v->monitor.pic[0].isr, turns, v->dpmi.depth,
                dukeirq_hwint(v), top ? top->kind : 0, top && top->kind == DPMI_REC_CALLBACK ? "(callback)" : "",
                dukeirq_rm_stack_sel);
    }
    CHECK(status & 1); /* an ISR is only ever entered for a cause the card reports */
    op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);   /* STI; its successor retires */
    CHECK(v->dpmi.depth == 1);
    (void)a_in(v, SB + 0xE);                        /* 8-bit DMA acknowledge */
    CHECK(!(mixer_r(v, 0x82) & 1));
    for (unsigned t = 0; t < work_ms; t++) {        /* MV_ServiceVoc-style mixing, IF set */
        ms(1); step(v, 0x20, 0);
        CHECK(v->dpmi.depth == 1 && in_pm() && r16(cur.tf.cs) == code && dukeirq_hwint(v) == 1);
    }
    op1(v, 0xFA);                                   /* CLI */
    cur.tf.eax = 0x20; exec(v, dukeirq_out20, sizeof(dukeirq_out20), 13, 0);
    CHECK(!(v->monitor.pic[0].isr & 0x20) && v->dpmi.depth == 1);
    pm_iret(v); at_stub(v, DPMI_PM_IRQRET);
}
static void dukeirq_report_replay(bool bits32)
{
    struct dosvm *v = dpmi_vm(true);
    v86_start(); enter(v, bits32);
    uint16_t code = cur.tf.cs, data = cur.tf.ds;
    device_pic_reset(v, 1); device_out(v, 0x21, 0xFF); device_out(v, 0xA1, 0xFF);
    v->monitor.pic[0].irr = 0;
    v->started = true; v->ticks = g_ticks; v->monitor.vif = true;
    /* Attempt 1 (fx-sbirq5 roles: the owner's trial had 5 and 7 the other way round):
     * BlasterInterrupt 7 in the CFG, the card on IRQ 5. Only IRQ 7 is unmasked; MV_TestPlayback waits two seconds for a block. */
    dsp_reset(v);
    device_out(v, 0x21, 0x7F);
    dukeirq_play(v, false, 11000, 512);
    for (unsigned t = 0; t < 8; t++) { ms(50); step(v, 0x20, 0); }
    CHECK(v->audio.sb.causes == 1 && (v->monitor.pic[0].irr & 0x20) && v->audio.sb.irq_merged >= 4);
    CHECK(!v->monitor.stats.delivered[5] && !v->dpmi.depth && in_pm());
    /* BLASTER_Shutdown: mask restore, halt, DSP reset (2x6h, AAh). */
    device_out(v, 0x21, 0xFF);
    dsp(v, 0xD0);
    dsp_reset(v);
    CHECK(!v->audio.sb.causes && !(mixer_r(v, 0x82) & 3));
    /* Attempt 2: the CFG says 5. BLASTER_Init, then _dos_setvect(0Dh)
     * under DOS/4GW: protected-mode handler plus real-mode passup. */
    dsp_reset(v);
    dsp(v, 0xE1); CHECK(dsp_read(v) == 4 && dsp_read(v) == 5);
    cur.tf.ebx = 13; int31(v, 0x0204); CHECK(!cf());
    uint16_t old_cs = cur.tf.ecx; uint32_t old_ip = cur.tf.edx;
    CHECK(old_cs == DPMI_HOST_CS && old_ip == DPMI_PM_INT + 13);
    lock_region_call(v, 0x0600, CODE_SEG * 16 + 0x700, 0x100); CHECK(!cf());
    cur.tf.ds = code; cur.tf.esi = 0x740; cur.tf.es = data; cur.tf.edi = 0x200;
    int31(v, 0x0303); CHECK(!cf());
    uint16_t callback = cur.tf.edx;
    const uint8_t passup[] = {0x9A, (uint8_t)callback, (uint8_t)(callback >> 8), 0, 0xF0, 0xCF};
    CHECK(!dosvm_write(v, (CODE_SEG << 4) + 0x900, passup, sizeof(passup)));
    cur.tf.ds = data;
    cur.tf.ebx = 13; cur.tf.ecx = CODE_SEG; cur.tf.edx = 0x900; int31(v, 0x0201); CHECK(!cf());
    cur.tf.ebx = 13; cur.tf.ecx = code; cur.tf.edx = 0x700; int31(v, 0x0205); CHECK(!cf());
    uint32_t foreground_ip = cur.tf.eip;
    /* BLASTER_BeginBufferedPlayback: DMA and rate, BLASTER_EnableInterrupt
     * (IRQ 5 unmasked, IF set), the next instruction boundary, then the
     * speaker and the DSP command. */
    dma8(v, 1, 0x20000, 4095, true);
    dsp(v, 0x41); dsp(v, 0x2A); dsp(v, 0xF8);
    device_out(v, 0x21, 0xDF);
    step(v, 0x20, 0);
    if (in_pm() && r16(cur.tf.cs) == code && cur.tf.eip == 0x700)
        dukeirq_service_sti(v, code, 0, old_cs, old_ip, callback, bits32 ? "replay32" : "replay16");
    CHECK(!v->dpmi.depth && !v->monitor.stats.delivered[5] && cur.tf.eip == foreground_ip);
    dsp(v, 0xD1); dsp(v, 0xC6); dsp(v, 0x00); dsp(v, 0xFF); dsp(v, 0x01);
    /* Eight blocks: callback work of 0-140 ms with interrupts enabled. */
    static const unsigned work[] = {140, 0, 60, 10, 100, 5, 47, 1};
    unsigned entries = 0, services = v->audio.sb.services, merged = v->audio.sb.irq_merged;
    for (unsigned turn = 0; turn < 2000 && entries < 8; turn++) {
        if (in_pm() && r16(cur.tf.cs) == code && cur.tf.eip == 0x700) {
            dukeirq_service_sti(v, code, work[entries], old_cs, old_ip, callback, bits32 ? "play32" : "play16");
            entries++;
            continue;
        }
        CHECK(!v->dpmi.depth);
        ms(1); step(v, 0x20, 0);
    }
    CHECK(entries == 8 && v->audio.sb.services == services + 8 && v->monitor.stats.delivered[5] == 8);
    CHECK(v->audio.sb.irq_merged > merged && v->perf.isr_max_depth == 1);
    dsp_reset(v); destroy(v, true); empty();
    printf("fx-dukeirq report replay %u-bit: stale IRQ5 from the IRQ-7 attempt never reaches the "
           "passup handler; 8 STI-before-EOI services at 11000 Hz, depth 1, merged blocks PASS\n", bits32 ? 32 : 16);
}

/* ---- 2. A DSP request withdrawn before INTA is never delivered ---- */
static void dukeirq_ack_withdraws(void)
{
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned bits16 = 0; bits16 < 2; bits16++) {
        struct dosvm *v = dospic_vm(mode);
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x21, 0xDF);
        dsp_reset(v);
        op1(v, 0xFA);                       /* the guest polls with interrupts disabled */
        dukeirq_play(v, bits16, 22050, 256);
        ms(20); step(v, 0x20, 0);
        uint8_t cause = bits16 ? 2 : 1;
        CHECK(v->audio.sb.causes == cause && (v->monitor.pic[0].irr & 0x20) && !v->monitor.stats.delivered[5]);
        (void)a_in(v, SB + (bits16 ? 0xF : 0xE)); /* status poll acknowledges the cause */
        CHECK(!v->audio.sb.causes && !(mixer_r(v, 0x82) & 3));
        if (v->monitor.pic[0].irr & 0x20)
            fprintf(stderr, "fx-dukeirq ack mode=%u bits16=%u: IRR5 still set after the DSP line fell\n", mode, bits16);
        CHECK(!(v->monitor.pic[0].irr & 0x20) && !(v->irq.owed & 0x20));
        device_out(v, 0x20, 0x0B); CHECK(!device_in(v, 0x20)); device_out(v, 0x20, 0x0A); /* no ISR bit */
        op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
        CHECK(!v->monitor.stats.delivered[5] && !v->dpmi.depth && v->monitor.vif);
        /* The next block is a new edge: exactly one interrupt, with a cause. */
        unsigned polls = 0;
        while (!dosvm_irq_held(v, 5) && polls++ < 40) { ms(1); step(v, 0x20, 0); }
        CHECK(v->monitor.stats.delivered[5] == 1 && (mixer_r(v, 0x82) & cause));
        (void)a_in(v, SB + (bits16 ? 0xF : 0xE));
        device_out(v, 0x20, 0x65);
        dospic_iret(v, mode);
        CHECK(v->monitor.stats.delivered[5] == 1 && !v->monitor.pic[0].isr);
        dsp_reset(v); destroy(v, true); empty();
    }
    puts("fx-dukeirq DSP 2xEh/2xFh acknowledge before INTA: request withdrawn, no vector/ISR, next block one IRQ5, six paths x 8/16-bit PASS");
}
/* ---- 3. A DSP reset drops the line; a stale request never survives ---- */
static void dukeirq_reset_withdraws(void)
{
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned bits16 = 0; bits16 < 2; bits16++) {
        struct dosvm *v = dospic_vm(mode);
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x21, 0xFF);           /* IRQ 5 masked: the handler is on another IRQ */
        dsp_reset(v);
        dukeirq_play(v, bits16, 22050, 256);
        ms(60); step(v, 0x20, 0);
        CHECK(v->audio.sb.causes && (v->monitor.pic[0].irr & 0x20) && !v->monitor.stats.delivered[5]);
        a_out(v, SB + 6, 1); a_out(v, SB + 6, 0);   /* reset, before any 2xEh read */
        CHECK(!v->audio.sb.causes);
        if (v->monitor.pic[0].irr & 0x20)
            fprintf(stderr, "fx-dukeirq reset mode=%u bits16=%u: IRR5 survives the DSP reset\n", mode, bits16);
        CHECK(!(v->monitor.pic[0].irr & 0x20) && !(v->irq.owed & 0x20));
        CHECK(dsp_read(v) == 0xAA);
        device_out(v, 0x21, 0xDF); step(v, 0x20, 0); ms(30); step(v, 0x20, 0);
        CHECK(!v->monitor.stats.delivered[5] && !v->dpmi.depth);
        destroy(v, true); empty();
    }
    puts("fx-dukeirq DSP reset with a masked pending request: IRR5 withdrawn, unmasking later delivers nothing, six paths x 8/16-bit PASS");
}
/* ---- 4. Mixer 80h moves a high line to the newly selected IRQ ---- */
static void dukeirq_select_moves(void)
{
    struct dosvm *v = dospic_vm(0);
    v->started = true; v->ticks = g_ticks;
    uint16_t ivt[2] = {0, IRET_SEG};
    CHECK(!dosvm_write(v, 15 * 4, ivt, sizeof(ivt)));
    device_out(v, 0x21, 0x5F);               /* IRQ 5 and 7 unmasked */
    dsp_reset(v);
    op1(v, 0xFA);
    dukeirq_play(v, false, 22050, 256);
    ms(20); step(v, 0x20, 0);
    CHECK((v->monitor.pic[0].irr & 0x20) && v->audio.sb.causes == 1);
    mixer_w(v, 0x80, 4);                      /* IRQ 7 */
    CHECK(mixer_r(v, 0x80) == 4 && (mixer_r(v, 0x82) & 1));
    if ((v->monitor.pic[0].irr & 0xA0) != 0x80)
        fprintf(stderr, "fx-dukeirq select: irr=%02x after moving a high line from IRQ5 to IRQ7\n", v->monitor.pic[0].irr);
    CHECK((v->monitor.pic[0].irr & 0xA0) == 0x80);
    op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
    CHECK(v->monitor.stats.delivered[7] == 1 && !v->monitor.stats.delivered[5]);
    (void)a_in(v, SB + 0xE); device_out(v, 0x20, 0x67);
    dospic_iret(v, 0);
    CHECK(!v->monitor.pic[0].isr && !(v->monitor.pic[0].irr & 0xA0));
    dsp_reset(v); destroy(v, true); empty();
    puts("fx-dukeirq mixer 80h with the DSP line high: IRQ5 request withdrawn, IRQ7 requested and delivered once PASS");
}
/* ---- 5. Another device's request on the same IR line survives ----
 * VPICD_Clear_Int_Request resets a shared IRQ only when every device has
 * cleared it; a pulse source (LPT1 ACK, dosvm_irq_raise) is latched until
 * INTA. Guard for the new withdrawal; it cannot fail before the change. */
static void dukeirq_shared_pulse(void)
{
    struct dosvm *v = dospic_vm(0);
    v->started = true; v->ticks = g_ticks;
    device_out(v, 0x21, 0xDF);
    dsp_reset(v);
    op1(v, 0xFA);
    dukeirq_play(v, false, 22050, 256);
    ms(20); step(v, 0x20, 0);
    CHECK(dosvm_irq_raise(dosvm_key(v), 5));  /* a printer ACK on IRQ 5 */
    (void)a_in(v, SB + 0xE);
    CHECK((v->monitor.pic[0].irr & 0x20) && !v->audio.sb.causes);
    op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
    CHECK(v->monitor.stats.delivered[5] == 1 && !(mixer_r(v, 0x82) & 3));
    device_out(v, 0x20, 0x65); dospic_iret(v, 0);
    dsp(v, 0xD0); dsp_reset(v); destroy(v, true); empty();
    puts("fx-dukeirq shared IR5: a pulse request survives the DSP line's fall, one delivery PASS");
}
/* ---- 6. Item 1: in-service gating, EOI forms, AEOI, special mask ---- */
static void dukeirq_in_service(void)
{
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned form = 0; form < 3; form++) {
        /* form 0: specific EOI 67h, 1: non-specific 20h, 2: AEOI (ICW4) */
        struct dosvm *v = dospic_vm(mode);
        if (form == 2) { device_pic_reset(v, 3); device_out(v, 0xA1, 0xFF); v->monitor.pic[0].irr = 0; }
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x21, 0xDF);
        dsp_reset(v);
        dukeirq_play(v, false, 22050, 256);  /* 11.6 ms blocks */
        unsigned polls = 0;
        while (!dosvm_irq_held(v, 5) && polls++ < 40) { ms(1); step(v, 0x20, 0); }
        CHECK(v->monitor.stats.delivered[5] == 1);
        CHECK(form == 2 ? !(v->monitor.pic[0].isr & 0x20) : !!(v->monitor.pic[0].isr & 0x20));
        op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
        (void)a_in(v, SB + 0xE);
        /* Two block ends inside the handler with interrupts enabled: one
         * new edge, merged, never a nested IRQ 5. */
        for (unsigned t = 0; t < 25; t++) { ms(1); step(v, 0x20, 0); CHECK(v->monitor.stats.delivered[5] == 1); }
        /* The edge waits behind the held handler (irq.owed) or in IRR. */
        CHECK(v->audio.sb.causes == 1 && ((v->monitor.pic[0].irr | v->irq.owed) & 0x20));
        if (form < 2) {
            cur.tf.eax = form ? 0x20 : 0x65;
            exec(v, dukeirq_out20, sizeof(dukeirq_out20), 13, 0);
            CHECK(!(v->monitor.pic[0].isr & 0x20));
        }
        /* EOI is not completion: VPICD's IRET wait holds the request. */
        CHECK(v->monitor.stats.delivered[5] == 1 && dosvm_irq_held(v, 5));
        op1(v, 0xFA);
        dospic_iret(v, mode);
        polls = 0;
        while (v->monitor.stats.delivered[5] == 1 && polls++ < 5) step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[5] == 2 && (mixer_r(v, 0x82) & 1));
        (void)a_in(v, SB + 0xE);
        if (form < 2) device_out(v, 0x20, 0x20);
        dospic_iret(v, mode);
        CHECK(!v->monitor.pic[0].isr);
        dsp_reset(v); destroy(v, true); empty();
    }
    /* A higher-priority level in service blocks IRQ 5 until its EOI; in
     * special mask mode a level whose mask bit is set no longer does
     * (8259A data sheet, Special Mask Mode). smm 0: fully nested; 1: SMM,
     * IRQ 3 unmasked; 2: SMM, the IRQ 3 routine masks its own level. */
    for (unsigned smm = 0; smm < 3; smm++) {
        struct dosvm *v = dospic_vm(0);
        v->started = true; v->ticks = g_ticks;
        uint16_t ivt[2] = {0, IRET_SEG};
        CHECK(!dosvm_write(v, 11 * 4, ivt, sizeof(ivt)));
        device_out(v, 0x21, 0xD7);
        dsp_reset(v);
        CHECK(dosvm_irq_raise(dosvm_key(v), 3)); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[3] == 1 && (v->monitor.pic[0].isr & 0x08));
        if (smm) device_out(v, 0x20, 0x68);  /* OCW3: set special mask */
        if (smm == 2) device_out(v, 0x21, 0xDF);
        op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
        dukeirq_play(v, false, 22050, 256);
        for (unsigned t = 0; t < 20; t++) { ms(1); step(v, 0x20, 0); }
        if (smm < 2) {
            CHECK((v->monitor.pic[0].irr & 0x20) && !v->monitor.stats.delivered[5]);
            device_out(v, 0x20, smm ? 0x63 : 0x20);    /* EOI for IRQ 3 */
            step(v, 0x20, 0);
        }
        CHECK(v->monitor.stats.delivered[5] == 1);     /* nested inside the IRQ 3 routine */
        (void)a_in(v, SB + 0xE); device_out(v, 0x20, 0x65); dospic_iret(v, 0);
        if (smm == 2) {
            CHECK(dosvm_irq_raise(dosvm_key(v), 3)); step(v, 0x20, 0);
            CHECK(v->monitor.stats.delivered[3] == 1); /* masked, in service: not delivered */
            device_out(v, 0x20, 0x63);
        }
        if (smm) device_out(v, 0x20, 0x48);            /* OCW3: reset special mask */
        device_out(v, 0x21, 0xD7);
        op1(v, 0xFA); dospic_iret(v, 0);               /* the IRQ 3 routine returns */
        if (smm == 2) {
            unsigned polls = 0;
            while (v->monitor.stats.delivered[3] == 1 && polls++ < 5) step(v, 0x20, 0);
            CHECK(v->monitor.stats.delivered[3] == 2);
            device_out(v, 0x20, 0x63); dospic_iret(v, 0);
        }
        CHECK(!v->monitor.pic[0].isr);
        dsp_reset(v); destroy(v, true); empty();
    }
    puts("fx-dukeirq in-service gating: specific/non-specific EOI and AEOI hold the merged request until IRET, higher level and special mask mode per the data sheet, six paths PASS");
}
/* ---- 6b. Spurious IRQ 7: the default IR7 sets no ISR bit and the BIOS
 * handler sends no EOI for it; a real IRQ 7 gets one. ---- */
static void dukeirq_spurious(void)
{
    struct dosvm *v = dospic_vm(0);
    device_out(v, 0x21, 0x7F);
    CHECK(dosvm_pic_pending(&v->monitor) < 0);
    CHECK(dosvm_pic_ack(&v->monitor) == 0x0F && !v->monitor.pic[0].isr); /* INTA with no request */
    v->monitor.pic[0].isr = 0x01;           /* IRQ 0 in service, a default IR7 arrives */
    cur.tf.eax = 0; CHECK(!dosvm_bios(v, &cur, 0x0F));
    CHECK(v->monitor.pic[0].isr == 0x01);   /* no EOI was invented for it */
    v->monitor.pic[0].isr = 0x81;
    CHECK(!dosvm_bios(v, &cur, 0x0F) && v->monitor.pic[0].isr == 0x01); /* specific EOI 67h */
    v->monitor.pic[0].isr = 0;
    destroy(v, true); empty();
    puts("fx-dukeirq spurious IR7: vector 0Fh without ISR7, BIOS handler EOIs only a real IRQ7 PASS");
}
/* ---- 7. Item 3: the other virtual devices ---- */
static void dukeirq_keyboard(void)
{
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dospic_vm(mode);
        if (mode == 1 || mode == 2) v->dpmi.vec[9] = (struct dpmi_vec){.sel=v->dpmi.vec[8].sel, .off=0x740};
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x21, 0x7D);            /* IRQ 1 and 7 */
        op1(v, 0xFA);
        CHECK(dosvm_kbd_event(v, 0x1E, 1));
        CHECK((v->monitor.pic[0].irr & 2) && (device_in(v, 0x64) & 1));
        /* 8042 command byte with INT=0: OBF stays, the IRQ 1 output falls. */
        device_out(v, 0x64, 0x60); device_out(v, 0x60, 0x40);
        if (v->monitor.pic[0].irr & 2) fprintf(stderr, "fx-dukeirq kbd mode=%u: IRR1 survives INT=0\n", mode);
        CHECK(!(v->monitor.pic[0].irr & 2) && (device_in(v, 0x64) & 1));
        op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
        CHECK(!v->monitor.stats.delivered[1]);
        op1(v, 0xFA);
        device_out(v, 0x64, 0x60); device_out(v, 0x60, 0x41); /* INT=1: a new edge */
        CHECK(v->monitor.pic[0].irr & 2);
        /* Polled with IF clear: the port 60h read withdraws it too. */
        CHECK(device_in(v, 0x60) == 0x1E && !(v->monitor.pic[0].irr & 2));
        op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
        CHECK(!v->monitor.stats.delivered[1]);
        /* In service, further keys raise no second IRQ 1 before IRET. */
        CHECK(dosvm_kbd_event(v, 0x1E, 0) && dosvm_kbd_event(v, 0x30, 1));
        step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[1] == 1 && (v->monitor.pic[0].isr & 2));
        CHECK(device_in(v, 0x60) == 0x9E);
        device_out(v, 0x20, 0x20);
        op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[1] == 1);
        kbdloss_iret(v, mode);
        unsigned polls = 0;
        while (v->monitor.stats.delivered[1] == 1 && polls++ < 5) step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[1] == 2 && device_in(v, 0x60) == 0x30);
        device_out(v, 0x20, 0x20); kbdloss_iret(v, mode);
        destroy(v, true); empty();
    }
    puts("fx-dukeirq 8042: INT=0 and a polled 60h read withdraw IRQ1, keys during the handler wait for IRET, six paths PASS");
}
static void dukeirq_uart(void)
{
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dospic_vm(mode);   /* COM1: the null device, IRQ 4 */
        if (mode == 1 || mode == 2) v->dpmi.vec[12] = (struct dpmi_vec){.sel=v->dpmi.vec[8].sel, .off=0x760};
        v->started = true; v->ticks = g_ticks;
        uint16_t ivt[2] = {0, IRET_SEG};
        CHECK(!dosvm_write(v, 12 * 4, ivt, sizeof(ivt)));
        device_out(v, 0x21, 0x6F);            /* IRQ 4 and 7 */
        op1(v, 0xFA);
        device_out(v, 0x3FC, 0x08);           /* OUT2 */
        device_out(v, 0x3F9, 0x02);           /* IER: THRE */
        CHECK(v->monitor.pic[0].irr & 0x10);
        CHECK((device_in(v, 0x3FA) & 0x0F) == 2); /* IIR read clears THRE */
        if (v->monitor.pic[0].irr & 0x10) fprintf(stderr, "fx-dukeirq uart mode=%u: IRR4 survives the IIR read\n", mode);
        CHECK(!(v->monitor.pic[0].irr & 0x10));
        op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
        CHECK(!v->monitor.stats.delivered[4]);
        device_out(v, 0x3F9, 0x00); device_out(v, 0x3F9, 0x02); /* re-enabling THRE: a new edge */
        step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[4] == 1 && (v->monitor.pic[0].isr & 0x10));
        CHECK((device_in(v, 0x3FA) & 0x0F) == 2);
        device_out(v, 0x3F9, 0x00); device_out(v, 0x3F9, 0x02); /* in service: IRR only */
        step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[4] == 1 && ((v->monitor.pic[0].irr | v->irq.owed) & 0x10));
        device_out(v, 0x20, 0x64);
        CHECK(v->monitor.stats.delivered[4] == 1);
        dospic_iret(v, mode);
        unsigned polls = 0;
        while (v->monitor.stats.delivered[4] == 1 && polls++ < 5) step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[4] == 2);
        CHECK((device_in(v, 0x3FA) & 0x0F) == 2);
        device_out(v, 0x3F9, 0); device_out(v, 0x20, 0x64); dospic_iret(v, mode);
        CHECK(!v->monitor.pic[0].isr);
        destroy(v, true); empty();
    }
    puts("fx-dukeirq 16550: a polled IIR read withdraws IRQ4, a cause during the handler waits for EOI and IRET, six paths PASS");
}
static void dukeirq_timer(void)
{
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dospic_vm(mode);
        device_out(v, 0x43, 0x36); device_out(v, 0x40, 1193 & 255); device_out(v, 0x40, 1193 >> 8);
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x21, 0x7E);
        unsigned polls = 0;
        while (!dosvm_irq_held(v, 0) && polls++ < 10) { ms(1); step(v, 0x20, 0); }
        unsigned first = v->monitor.stats.delivered[0];
        CHECK(first >= 1 && (v->monitor.pic[0].isr & 1));
        op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
        for (unsigned t = 0; t < 8; t++) { ms(1); step(v, 0x20, 0); }  /* eight periods in service */
        CHECK(v->monitor.stats.delivered[0] == first && v->pit.owed <= 1);
        device_out(v, 0x20, 0x20); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == first);      /* EOI, IRET still owed */
        op1(v, 0xFA);
        dospic_iret(v, mode);
        polls = 0;
        while (v->monitor.stats.delivered[0] == first && polls++ < 10) { ms(1); step(v, 0x20, 0); }
        CHECK(v->monitor.stats.delivered[0] == first + 1);   /* one coalesced request */
        device_out(v, 0x20, 0x20); dospic_iret(v, mode);
        destroy(v, true); empty();
    }
    puts("fx-dukeirq PIT IRQ0: eight periods in service coalesce into one request after EOI and IRET, six paths PASS");
}
/* ---- Round 2: floppy IRQ 6 is the 82077AA INT pin, a level ----
 * INT rises after a reset (polling), at the end of RECALIBRATE/SEEK and on
 * entering a result phase; SENSE INTERRUPT STATUS, the first result byte
 * and a reset clear it; DMAGATE low tristates it (82077AA data sheet
 * 290166-007, pp. 4, 8, 9, 31, 41; NEC uPD765 data sheet, PDF p. 11).
 * Before round 2 IRQ 6 was a pulse latched until INTA: each of these
 * withdrawals fails on the old code. */
static void dukeirq_fdc_sense(struct dosvm *v, uint8_t st0_mask, uint8_t st0)
{
    device_out(v, 0x3F5, 0x08);
    CHECK((device_in(v, 0x3F4) & 0xC0) == 0xC0);
    CHECK((device_in(v, 0x3F5) & st0_mask) == st0);
    (void)device_in(v, 0x3F5);
    CHECK(device_in(v, 0x3F4) == 0x80);
}
static void dukeirq_floppy(void)
{
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dospic_vm(mode);   /* FDC without media: drive 0 absent */
        if (mode == 1 || mode == 2) v->dpmi.vec[14] = (struct dpmi_vec){.sel=v->dpmi.vec[8].sel, .off=0x780};
        v->started = true; v->ticks = g_ticks;
        uint16_t ivt[2] = {0, IRET_SEG};
        CHECK(!dosvm_write(v, 14 * 4, ivt, sizeof(ivt)));
        device_out(v, 0x21, 0x3F);            /* IRQ 6 and 7 */
        op1(v, 0xFA);
        /* Reset: the polling interrupt, cleared by the first SENSE. */
        device_out(v, 0x3F2, 0x08); CHECK(!(v->monitor.pic[0].irr & 0x40));
        device_out(v, 0x3F2, 0x0C);
        CHECK(v->monitor.pic[0].irr & 0x40);
        dukeirq_fdc_sense(v, 0xFF, 0xC0);
        if (v->monitor.pic[0].irr & 0x40) fprintf(stderr, "fx-dukeirq fdc mode=%u: IRR6 survives SENSE INTERRUPT STATUS\n", mode);
        CHECK(!(v->monitor.pic[0].irr & 0x40));
        for (unsigned i = 1; i < 4; i++) dukeirq_fdc_sense(v, 0xFF, 0xC0 | i);
        CHECK(!(v->monitor.pic[0].irr & 0x40));
        /* RECALIBRATE end, then DMAGATE low tristates INT: withdrawn; high again: a new edge. */
        device_out(v, 0x3F5, 0x07); device_out(v, 0x3F5, 0x00);
        CHECK(v->monitor.pic[0].irr & 0x40);
        device_out(v, 0x3F2, 0x04);
        if (v->monitor.pic[0].irr & 0x40) fprintf(stderr, "fx-dukeirq fdc mode=%u: IRR6 survives DMAGATE=0\n", mode);
        CHECK(!(v->monitor.pic[0].irr & 0x40));
        device_out(v, 0x3F2, 0x0C);
        CHECK(v->monitor.pic[0].irr & 0x40);
        /* A reset while it is pending withdraws it; leaving reset polls again. */
        device_out(v, 0x3F2, 0x08);
        if (v->monitor.pic[0].irr & 0x40) fprintf(stderr, "fx-dukeirq fdc mode=%u: IRR6 survives the DOR reset\n", mode);
        CHECK(!(v->monitor.pic[0].irr & 0x40));
        device_out(v, 0x3F2, 0x0C); CHECK(v->monitor.pic[0].irr & 0x40);
        for (unsigned i = 0; i < 4; i++) dukeirq_fdc_sense(v, 0xFF, 0xC0 | i);
        /* READ ID: the result phase raises INT, the first result byte clears it. */
        device_out(v, 0x3F5, 0x4A); device_out(v, 0x3F5, 0x00);
        CHECK(v->monitor.pic[0].irr & 0x40);
        CHECK((device_in(v, 0x3F5) & 0xC0) == 0x40);
        if (v->monitor.pic[0].irr & 0x40) fprintf(stderr, "fx-dukeirq fdc mode=%u: IRR6 survives the first result byte\n", mode);
        CHECK(!(v->monitor.pic[0].irr & 0x40));
        for (unsigned i = 1; i < 7; i++) (void)device_in(v, 0x3F5);
        CHECK(device_in(v, 0x3F4) == 0x80);
        op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
        CHECK(!v->monitor.stats.delivered[6]); /* every request above was polled away */
        /* Interrupt-driven: a SEEK end is delivered once; while it is in
         * service the next command's INT waits for EOI and IRET. */
        device_out(v, 0x3F5, 0x0F); device_out(v, 0x3F5, 0x00); device_out(v, 0x3F5, 0x05);
        step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[6] == 1 && (v->monitor.pic[0].isr & 0x40));
        dukeirq_fdc_sense(v, 0xE0, 0x60);     /* abnormal: no drive; INT falls */
        device_out(v, 0x3F5, 0x07); device_out(v, 0x3F5, 0x00);
        step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[6] == 1 && ((v->monitor.pic[0].irr | v->irq.owed) & 0x40));
        device_out(v, 0x20, 0x66);
        CHECK(v->monitor.stats.delivered[6] == 1);
        dospic_iret(v, mode);
        unsigned polls = 0;
        while (v->monitor.stats.delivered[6] == 1 && polls++ < 5) step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[6] == 2);
        dukeirq_fdc_sense(v, 0xE0, 0x60);
        device_out(v, 0x20, 0x66); dospic_iret(v, mode);
        step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[6] == 2 && !v->monitor.pic[0].isr && !(v->monitor.pic[0].irr & 0x40));
        destroy(v, true); empty();
    }
    puts("fx-dukeirq 82077AA INT: SENSE INTERRUPT STATUS, the first result byte, DMAGATE=0 and a reset withdraw IRQ6, a command ending in service waits for EOI and IRET, six paths PASS");
}
/* ---- Round 2: PIT OUT0 in mode 0 is a level until the next count ----
 * "OUT then goes high and remains high until a new count or a new Mode 0
 * Control Word is written" (82C54 data sheet 231244, MODE 0); a control
 * word sets OUT to its initial state (Programming). Through the 8259A's
 * transparent latch a terminal count not yet acknowledged is withdrawn by
 * either write; a mode 2 control word leaves OUT high and the request
 * stands (guard). The withdrawals fail on the pre-round-2 code. */
static void dukeirq_pit_mode0(void)
{
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dospic_vm(mode);
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x21, 0x7E);
        op1(v, 0xFA);
        unsigned polls;
        /* Guard: mode 2, ~1 ms; a mode 2 control word leaves OUT high and the
         * request stands. */
        device_out(v, 0x43, 0x34); device_out(v, 0x40, 0xA9); device_out(v, 0x40, 0x04);
        polls = 0; while (!(v->monitor.pic[0].irr & 1) && polls++ < 10) { ms(1); step(v, 0x20, 0); }
        CHECK(v->monitor.pic[0].irr & 1);
        device_out(v, 0x43, 0x34);
        CHECK(v->monitor.pic[0].irr & 1);
        device_out(v, 0x43, 0x30);             /* mode 0 control word: OUT low */
        if (v->monitor.pic[0].irr & 1) fprintf(stderr, "fx-dukeirq pit mode=%u: IRR0 survives a mode 0 control word\n", mode);
        CHECK(!(v->monitor.pic[0].irr & 1));
        /* Mode 0, 100 clocks: terminal count with IF clear sets IRR0. */
        device_out(v, 0x40, 100); device_out(v, 0x40, 0);
        polls = 0; while (!(v->monitor.pic[0].irr & 1) && polls++ < 10) { ms(1); step(v, 0x20, 0); }
        CHECK(v->monitor.pic[0].irr & 1);
        device_out(v, 0x40, 200);              /* first byte of a new count: OUT low */
        if (v->monitor.pic[0].irr & 1) fprintf(stderr, "fx-dukeirq pit mode=%u: IRR0 survives a mode 0 count write\n", mode);
        CHECK(!(v->monitor.pic[0].irr & 1));
        device_out(v, 0x40, 0);
        polls = 0; while (!(v->monitor.pic[0].irr & 1) && polls++ < 10) { ms(1); step(v, 0x20, 0); }
        /* The new count's terminal count is a new edge: delivered once at STI. */
        CHECK(v->monitor.pic[0].irr & 1 && !v->monitor.stats.delivered[0]);
        op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == 1 && (v->monitor.pic[0].isr & 1));
        device_out(v, 0x20, 0x20); op1(v, 0xFA); dospic_iret(v, mode);
        ms(2); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == 1 && !(v->monitor.pic[0].irr & 1)); /* one-shot */
        destroy(v, true); empty();
    }
    puts("fx-dukeirq PIT OUT0: a mode 0 control word or a new mode 0 count withdraws an unacknowledged IRQ0, a mode 2 control word keeps it, the next terminal count is delivered once, six paths PASS");
}
/* MPU-401 interrupts share the SB16 line through mixer 82h bit 2 (Creative
 * guide 2-5). The virtual MPU has no input path, so it never raises one. */
static void dukeirq_mpu(void)
{
    struct dosvm *v = dospic_vm(0);
    v->started = true; v->ticks = g_ticks;
    device_out(v, 0x21, 0xDF);
    a_out(v, 0x331, 0x3F);                    /* UART mode */
    for (unsigned i = 0; i < 16; i++) { a_out(v, 0x330, 0x90); (void)a_in(v, 0x331); (void)a_in(v, 0x330); }
    ms(20); step(v, 0x20, 0);
    CHECK(!(mixer_r(v, 0x82) & 4) && !(v->monitor.pic[0].irr & 0x20) && !v->monitor.stats.delivered[5]);
    a_out(v, 0x331, 0xFF);
    destroy(v, true); empty();
    puts("fx-dukeirq MPU-401 UART: no virtual IRQ source, mixer 82h bit 2 clear PASS");
}
static void test_dukeirq(const char *only)
{
    dukeirq_only = only;
    if (dukeirq_case("replay")) { dukeirq_report_replay(true); dukeirq_report_replay(false); }
    if (dukeirq_case("ack")) dukeirq_ack_withdraws();
    if (dukeirq_case("reset")) dukeirq_reset_withdraws();
    if (dukeirq_case("select")) dukeirq_select_moves();
    if (dukeirq_case("shared")) dukeirq_shared_pulse();
    if (dukeirq_case("service")) dukeirq_in_service();
    if (dukeirq_case("spurious")) dukeirq_spurious();
    if (dukeirq_case("keyboard")) dukeirq_keyboard();
    if (dukeirq_case("uart")) dukeirq_uart();
    if (dukeirq_case("timer")) dukeirq_timer();
    if (dukeirq_case("mpu")) dukeirq_mpu();
    if (dukeirq_case("floppy")) dukeirq_floppy();
    if (dukeirq_case("pit0")) dukeirq_pit_mode0();
}
