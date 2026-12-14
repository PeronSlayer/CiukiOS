/* fx-sbirq5: the DOS VM's Sound Blaster 16 on IRQ 5, the Creative and Windows
 * factory setting (owner decision 2026-11-29). Production SB16 DSP/mixer, 8237A
 * and virtual 8259A through v86_io; the guest side is a protocol model written
 * from Creative's guide (mixer 80h, 2xEh acknowledge) and Apogee's BLASTER.C
 * (BLASTER_Init: DSP reset, DSP 4.xx version, _dos_setvect of the BLASTER IRQ,
 * BLASTER_EnableInterrupt unmasking only that IRQ). No Apogee bytes.
 * Design and sources: docs/design/sb16-irq5.md.
 * SPDX-License-Identifier: GPL-2.0-only */
static const char *sbirq5_only;
static bool sbirq5_case(const char *name)
{
    if (sbirq5_only && *sbirq5_only && strcmp(sbirq5_only, "all") && strcmp(sbirq5_only, name)) return false;
    printf("fx-sbirq5 case %s\n", name); fflush(stdout);
    return true;
}
/* A PIC as a DOS extender leaves it for one game: everything masked, then
 * only the configured line open (BLASTER_EnableInterrupt). */
static void sbirq5_pic(struct dosvm *v, uint8_t master_imr, uint8_t slave_imr)
{
    device_pic_reset(v, 1); device_out(v, 0x21, master_imr); device_out(v, 0xA1, slave_imr);
    v->monitor.pic[0].irr = v->monitor.pic[1].irr = 0;
}
/* One 8-bit auto-init playback as Apogee's BLASTER_BeginBufferedPlayback programs
 * it: DMA 1, speaker on, 41h rate, C6h with 256-byte blocks. */
static void sbirq5_play(struct dosvm *v)
{
    dma8(v, 1, 0x20000, 4095, true);
    dsp(v, 0xD1);
    dsp(v, 0x41); dsp(v, 0x2B); dsp(v, 0x11);   /* 11025 Hz */
    dsp(v, 0xC6); dsp(v, 0x00); dsp(v, 255); dsp(v, 0);
}
/* BLASTER.C: BLASTER_ResetDSP + version check + EnableInterrupt for `irq`, then
 * a playback test (MV_TestPlayback) for `ms_budget` milliseconds. The ISR is
 * modeled at the PIC boundary: INTA through dosvm_pic_ack, mixer 82h test, 2xEh
 * acknowledge, non-specific EOI. Returns the interrupts the "game" took. */
static unsigned sbirq5_apogee(struct dosvm *v, unsigned irq, unsigned ms_budget, unsigned want, unsigned *wrong_status)
{
    sbirq5_pic(v, 0xFF, 0xFF);
    dsp_reset(v);
    dsp(v, 0xE1); CHECK(dsp_read(v) == 4 && dsp_read(v) == 5);
    CHECK(irq < 8);
    device_out(v, 0x21, (uint8_t)~(1u << irq));
    sbirq5_play(v);
    unsigned taken = 0;
    for (unsigned t = 0; t < ms_budget && taken < want; t++) {
        ms(1);
        if (v86_irq_pending(&v->monitor) != (int)irq) continue;
        CHECK(dosvm_pic_ack(&v->monitor) == 0x08 + irq);      /* the vector of BLASTER's IRQ */
        if (!(mixer_r(v, 0x82) & 1)) (*wrong_status)++;        /* an ISR is only entered for a cause */
        (void)a_in(v, SB + 0xE);                               /* 8-bit DMA acknowledge */
        device_out(v, 0x20, 0x20);
        taken++;
    }
    dsp(v, 0xD0);                                              /* BLASTER_Shutdown: halt, reset */
    dsp_reset(v);
    return taken;
}
static void test_sbirq5(const char *only)
{
    sbirq5_only = only;
    /* 1. The factory state: DOSVM_SB_IRQ, the device and mixer 80h agree on IRQ 5. */
    if (sbirq5_case("default")) {
        struct dosvm *v = create(), *w = create(); CHECK(!dosvm_boot(v));
        CHECK(DOSVM_SB_IRQ == 5 && v->audio.sb.irq == 5 && v->audio.sb.dma8 == 1 && v->audio.sb.dma16 == 5 &&
              v->audio.sb.base == 0x220);
        CHECK(mixer_r(v, 0x80) == 0x02 && mixer_r(v, 0x81) == 0x22 && mixer_r(v, 0x82) == 0x20);
        mixer_w(v, 0x00, 0); CHECK(mixer_r(v, 0x80) == 0x02);          /* a mixer reset keeps the jumpers */
        mixer_w(v, 0x80, 0x04); CHECK(v->audio.sb.irq == 7 && w->audio.sb.irq == 5 && mixer_r(w, 0x80) == 0x02);
        destroy(v, true); destroy(w, true); empty();
    }
    /* 2. The DSP interrupt arrives on IRQ 5 and on the IRQ mixer 80h selects. */
    if (sbirq5_case("lines")) {
        static const struct { uint8_t bit; unsigned irq; uint8_t vector; bool slave; } sel[] = {
            {0x02, 5, 0x0D, false}, {0x04, 7, 0x0F, false}, {0x08, 10, 0x72, true}};
        for (unsigned i = 0; i < ARRAY_SIZE(sel); i++) {
            struct dosvm *v = audio_vm_create();
            sbirq5_pic(v, sel[i].slave ? 0xFB : (uint8_t)~(1u << sel[i].irq),   /* only the card's line open: the PIT ticks */
                       sel[i].slave ? (uint8_t)~(1u << (sel[i].irq - 8)) : 0xFF);
            if (sel[i].bit != 0x02) { mixer_w(v, 0x80, sel[i].bit); CHECK(v->audio.sb.irq == sel[i].irq); }
            CHECK(mixer_r(v, 0x80) == sel[i].bit);
            dsp_reset(v);
            dma8(v, 1, 0x20000, 511, false);
            dsp(v, 0x14); dsp(v, 0xFF); dsp(v, 1);
            ms(60);
            CHECK(v->audio.sb.causes & 1);
            CHECK(v86_irq_pending(&v->monitor) == (int)sel[i].irq);
            for (unsigned other = 0; other < 8; other++)               /* no other master line moved */
                if (other != sel[i].irq && !(sel[i].slave && other == 2)) CHECK(!(v->monitor.pic[0].irr & (1u << other)));
            if (!sel[i].slave) CHECK(v->monitor.pic[0].irr & (1u << sel[i].irq));
            else CHECK(v->monitor.pic[1].irr & (1u << (sel[i].irq - 8)));
            CHECK(dosvm_pic_ack(&v->monitor) == sel[i].vector);
            (void)a_in(v, SB + 0xE); CHECK(!(mixer_r(v, 0x82) & 1));
            if (sel[i].slave) device_out(v, 0xA0, 0x20);
            device_out(v, 0x20, 0x20);
            destroy(v, true); empty();
        }
    }
    /* 3. Apogee-style init with BlasterInterrupt 5 succeeds (DSP 4.05, IRQ 5 unmasked
     * and nothing else, four blocks serviced, mixer 82h set at every entry). */
    if (sbirq5_case("apogee5")) {
        struct dosvm *v = audio_vm_create();
        unsigned wrong = 0, taken = sbirq5_apogee(v, 5, 400, 4, &wrong);
        CHECK(taken == 4 && !wrong);
        CHECK(!v->monitor.pic[0].isr && !v->audio.sb.causes && !(v->monitor.pic[0].irr & 0xA0));
        CHECK(ainfo(v).irq_edges >= 4);
        destroy(v, true); empty();
    }
    /* 4. A title configured for 7 (Apogee BlasterInterrupt 7, DOOM snd_sbirq 7, a Miles INI
     * with IRQ 7) gets no interrupt: the card pulls IR5, which the game keeps masked, and
     * IR7 never moves, as on a real SB16 jumpered to 5. The title's own reset drops the
     * request; selecting 7 through mixer 80h (SBCONFIG, a SETUP that programs the card)
     * then works. */
    if (sbirq5_case("title7")) {
        struct dosvm *v = audio_vm_create();
        uint32_t d5 = v->monitor.stats.delivered[5], d7 = v->monitor.stats.delivered[7];
        unsigned wrong = 0;
        sbirq5_pic(v, 0xFF, 0xFF); dsp_reset(v);
        dsp(v, 0xE1); CHECK(dsp_read(v) == 4 && dsp_read(v) == 5);
        device_out(v, 0x21, 0x7F);                                     /* only IRQ 7 open */
        sbirq5_play(v);
        for (unsigned t = 0; t < 300; t++) {
            ms(1);
            CHECK(v86_irq_pending(&v->monitor) < 0);                   /* masked 5, silent 7 */
            CHECK(!(v->monitor.pic[0].irr & 0x80));
        }
        CHECK((v->audio.sb.causes & 1) && (v->monitor.pic[0].irr & 0x20) && !v->monitor.pic[0].isr);
        CHECK(mixer_r(v, 0x82) & 1);                                   /* the cause waits: nobody is told */
        CHECK(v->audio.sb.irq_merged > 0 && v->monitor.stats.delivered[7] == d7 && v->monitor.stats.delivered[5] == d5);
        dsp(v, 0xD0); dsp_reset(v);                                    /* BLASTER_Shutdown: the line falls */
        CHECK(!v->audio.sb.causes && !(v->monitor.pic[0].irr & 0x20));
        mixer_w(v, 0x80, 0x04); CHECK(v->audio.sb.irq == 7);           /* the title's setup moves the jumper */
        unsigned taken = sbirq5_apogee(v, 7, 400, 4, &wrong);
        CHECK(taken == 4 && !wrong && !(v->monitor.pic[0].irr & 0x20));
        destroy(v, true); empty();
    }
    printf("fx-sbirq5: factory IRQ 5, mixer 80h lines 5/7/10, Apogee init on 5, title on 7 silent PASS\n");
}
