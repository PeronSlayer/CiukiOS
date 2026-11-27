/* fx-rottirq: independent Apogee Sound System protocol probe. No title
 * bytes. DSP/DMA, FLAGS, IRQ reflection, PIC/DSP acknowledgement and IRET
 * use production code; ordinary guest instructions/waits are modeled.
 * Sources and evidence limits: docs/validation/fx-rottirq.md.
 * SPDX-License-Identifier: GPL-2.0-only */
static void rottirq_start(struct dosvm *v, bool legacy, bool single)
{
    dsp_reset(v);
    /* DMA_SetupTransfer: auto-init, memory-to-device, channel 1. The DSP
     * interrupts every 256 samples inside a larger circular DMA buffer. */
    dma8(v, 1, 0x20000, 4095, !single);
    dsp(v, 0xD1);
    if (legacy) {
        dsp(v, 0x40); dsp(v, 165);
        if (!single) { dsp(v, 0x48); dsp(v, 255); dsp(v, 0); }
        dsp(v, single ? 0x14 : 0x1C);
        if (single) { dsp(v, 255); dsp(v, 0); }
    } else {
        dsp(v, 0x41); dsp(v, 0x2A); dsp(v, 0xF8); /* 11000 Hz */
        dsp(v, single ? 0xC0 : 0xC6); dsp(v, 0);
        dsp(v, 255); dsp(v, 0);
    }
}

static void rottirq_service(struct dosvm *v, unsigned mode, bool specific)
{
    CHECK(dosvm_irq_held(v, 7) && !v->monitor.vif);
    device_out(v, 0x20, 0x0B);
    CHECK(device_in(v, 0x20) & 0x80); /* a real IRQ7, not spurious */
    CHECK(!(v->monitor.pic[1].isr));
    CHECK(mixer_r(v, 0x82) & 1);
    unsigned services = v->audio.sb.services;
    (void)a_in(v, SB + 0xE);
    CHECK(v->audio.sb.services == services + 1 && !(mixer_r(v, 0x82) & 1));
    device_out(v, 0x20, specific ? 0x67 : 0x20);
    CHECK(!(v->monitor.pic[0].isr & 0x80));
    dospic_iret(v, mode);
}

static void rottirq_reflected_loop(void)
{
    uint64_t calibration = g_tsc_per_ms;
    struct dosvm *v = dospic_vm(0);
    v->started = true; v->ticks = g_ticks;
    device_out(v, 0x21, 0x7F);
    rottirq_start(v, false, false);
    op1(v, 0xFA);
    ms(600);
    /* Negative control: a guest which deliberately polls the BIOS with IF
     * clear must retain its IRQ7, not receive an invented IRQ/EOI. This
     * reproduces the observed exit *class*, not SNDSETUP's unknown site. */
    unsigned delivered = v->monitor.stats.delivered[7];
    for (unsigned poll = 0; poll < 200; poll++) {
        cur.tf.eax = 0; rom_int(v, 0x1A);
    }
    CHECK(!v->monitor.vif && v->audio.sb.causes == 1 && !v->audio.sb.services);
    CHECK(v->monitor.stats.delivered[7] == delivered && (v->monitor.pic[0].irr & 0x80));
    CHECK(v->perf.vector[0][0x1A].count == 200 && v->perf.vector[0][0xFE].count == 200 &&
          v->perf.vector[1][0x1A].count == 200);
    struct v86_pic pic[2]; memcpy(pic, v->monitor.pic, sizeof(pic));
    uint64_t tick = g_ticks;
    unsigned rows = rottirq_wait_records, vectors = rottirq_vector_records;
    struct dosvm_perf_sample sample = {.ms=5000};
    for (unsigned path = 0; path < 3; path++) for (unsigned vec = 0; vec < 256; vec++)
        perf_top(sample.top_vector, v->perf.interval[v->perf.active_interval].vectors[path][vec]);
    g_ticks = v->audio.sb.irq_tick + 499;
    perf_sb_wait_live(v, &sample, 1); CHECK(rottirq_wait_records == rows);
    g_ticks++;
    cli(); perf_sb_wait_live(v, &sample, 1); sti(); CHECK(rottirq_wait_records == rows);
    perf_sb_wait_live(v, &sample, 1);
    CHECK(rottirq_wait_records == rows + 1 && rottirq_vector_records == vectors + 3);
    CHECK(strstr(rottirq_wait_record, "ms=500 irq=7 cause=1 vif=0 pm=0 depth=0"));
    CHECK(strstr(rottirq_wait_record, "irr=0080 isr=0000 imr=ff7f owed=0000"));
    bool rm = false, bios = false;
    for (unsigned i = 0; i < 3; i++) {
        CHECK(strstr(rottirq_vector_record[i], "window_ms=5000") &&
              strstr(rottirq_vector_record[i], "calls=200"));
        rm |= strstr(rottirq_vector_record[i], "path=int vector=1a") != 0;
        bios |= strstr(rottirq_vector_record[i], "path=bios vector=1a") != 0;
    }
    CHECK(rm && bios && !memcmp(pic, v->monitor.pic, sizeof(pic)) && !v->monitor.vif);
    g_ticks = tick;
    /* Exercise publication from the actual five-second disk window too. */
    g_tsc_per_ms = 1000;
    v->perf.report_tick = g_ticks;
    g_ticks += DOSVM_PERF_INTERVAL;
    perf_disk_report(v);
    CHECK(rottirq_wait_records == rows + 2 && rottirq_vector_records == vectors + 6);
    CHECK(!v->perf.interval[v->perf.active_interval ^ 1].vectors[0][0x1A].count);
    CHECK(v->perf.vector[0][0x1A].count == 200 && !v->monitor.vif);
    op1(v, 0xFB); cur.tf.eip++; step(v, 0x20, 0);
    CHECK(v->monitor.stats.delivered[7] == delivered + 1);
    rottirq_service(v, 0, true);
    rows = rottirq_wait_records;
    perf_sb_wait_live(v, &sample, 2); CHECK(rottirq_wait_records == rows);
    dsp_reset(v); destroy(v, true); empty();
    g_tsc_per_ms = calibration;
    puts("fx-rottirq reflected-loop negative control: 200 INT1A/FE/BIOS calls, 500ms gate, serial vectors/PIC/PC, IF-clear silence, one IRQ on STI PASS");
}

static void rottirq_keyboard_wait(void)
{
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned fn = 0; fn < 2; fn++) {
        struct dosvm *v = dospic_vm(mode);
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x21, 0x7F);
        rottirq_start(v, false, false);
        op1(v, 0xFA);
        ms(130); /* several merged blocks before the foreground polls */
        unsigned before = v->audio.sb.services, polls = 0;
        while (v->audio.sb.services == before && polls++ < 32) {
            cur.tf.eax = fn ? 0x1100 : 0x0100;
            bool from_pm = in_pm();
            if (from_pm) pm_int(v, 0x16);
            else v86_int(v, 0x16);
            CHECK(cur.tf.cs == 0xF000 && cur.tf.eip == 0x160);
            step(v, 13, 0); /* INT FEh: BIOS's own IRQ-enabled window */
            if (dosvm_irq_held(v, 7)) rottirq_service(v, mode, true);
            CHECK(cur.tf.cs == 0xF000 && cur.tf.eip == 0x162);
            step(v, 13, 0); /* BIOS IRET restores the caller's IF=0 */
            if (from_pm) {
                CHECK(!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == DPMI_RM_RETURN);
                step(v, 13, 0);
                CHECK(in_pm() && !v->dpmi.depth);
            }
            CHECK(!v->monitor.vif && (cur.tf.eflags & V86_ZF));
        }
        if (v->audio.sb.services == before)
            fprintf(stderr, "fx-rottirq BIOS wait timed out after %u INT16 AH=%02x polls: cause=%u irr=%02x isr=%02x imr=%02x vif=%u\n",
                    polls - 1, fn ? 0x11 : 1, v->audio.sb.causes,
                    v->monitor.pic[0].irr, v->monitor.pic[0].isr, v->monitor.pic[0].imr, v->monitor.vif);
        CHECK(polls == 1 && v->audio.sb.services == before + 1);
        CHECK(v->monitor.stats.delivered[7] == 1 && !v->audio.sb.causes);
        dsp_reset(v); destroy(v, true); empty();
    }
    puts("fx-rottirq BIOS INT16 AH=01/11 completion wait: six V86/DPMI paths, one real IRQ7, DSP ACK and specific EOI during BIOS, caller IF=0/ZF preserved PASS");
}

static void test_rottirq(void)
{
    for (unsigned mode = 0; mode < 6; mode++)
    for (unsigned protocol = 0; protocol < 4; protocol++)
    for (unsigned specific = 0; specific < 2; specific++) {
        struct dosvm *v = dospic_vm(mode);
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x21, 0x7F); /* IRQ7, with IRQ0 disabled initially */
        bool single = protocol & 1, legacy = protocol & 2;
        rottirq_start(v, legacy, single);
        struct v86_frame foreground = cur;
        unsigned delivered = v->monitor.stats.delivered[7];
        /* MV_GetVoice's save/CLI/restore around a busy voice-list query.
         * A delayed VM may miss several auto-init boundaries in this gap. */
        bool pm = in_pm();
        if (!pm) op1(v, 0x9C);
        op1(v, 0xFA);
        ms(130); step(v, 0x20, 0);
        if (v->monitor.vif || v->audio.sb.causes != 1)
            fprintf(stderr, "rottirq mode=%u protocol=%u vif=%u cause=%u active=%u blocks=%u state=%u\n",
                    mode, protocol, v->monitor.vif, v->audio.sb.causes, v->audio.sb.x.active,
                    v->audio.sb.boundaries, v->info.state);
        CHECK(!v->monitor.vif && v->audio.sb.causes == 1);
        CHECK(v->monitor.pic[0].irr & 0x80);
        CHECK(v->monitor.stats.delivered[7] == delivered && !v->audio.sb.services);
        CHECK(single ? v->audio.sb.boundaries == 1 : v->audio.sb.irq_merged > 0);
        /* Restoring IF cannot bypass either IMR or an in-service higher
         * priority IRQ. Each gate must preserve the single pending edge. */
        device_out(v, 0x21, 0xFF);
        if (!pm) op1(v, 0x9D);
        else {
            op1(v, 0xFB); /* MV_TestPlayback explicitly enables interrupts */
            cur.tf.eip++; step(v, 0x20, 0); /* retire the STI successor */
        }
        CHECK(v->monitor.vif && v->monitor.stats.delivered[7] == delivered);
        v->monitor.pic[0].isr |= 1; /* another IRQ has not sent its EOI */
        device_out(v, 0x21, 0x7F); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[7] == delivered && (v->monitor.pic[0].irr & 0x80));
        device_out(v, 0x20, 0x60); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[7] == delivered + 1);
        rottirq_service(v, mode, specific != 0);
        CHECK(v->monitor.vif && !(v->monitor.pic[0].irr & 0x80));
        CHECK(cur.tf.cs == foreground.tf.cs && cur.tf.user_ss == foreground.tf.user_ss &&
              cur.tf.user_esp == foreground.tf.user_esp && !v->dpmi.depth);
        /* MV_VoicePlaying-style foreground wait: completion is observed
         * only after the actual IRQ path acknowledges a DSP block. */
        for (unsigned turn = 0; turn < 3; turn++) {
            if (single) rottirq_start(v, legacy, true);
            unsigned before = v->audio.sb.services;
            unsigned polls = 0;
            while (v->audio.sb.services == before && polls++ < 80) {
                ms(1); step(v, 0x20, 0);
                if (dosvm_irq_held(v, 7)) rottirq_service(v, mode, specific != 0);
            }
            CHECK(polls <= 80 && v->audio.sb.services == before + 1);
        }
        CHECK(!v->audio.sb.causes && !v->monitor.pic[0].isr && !v->monitor.pic[1].isr);
        printf("fx-rottirq protocol mode=%u %s %s EOI=%02x: merged/delayed request and 3 completion waits PASS\n",
               mode, legacy ? "legacy" : "SB16", single ? "single" : "auto",
               specific ? 0x67 : 0x20);
        dsp_reset(v); destroy(v, true); empty();
    }
    rottirq_reflected_loop();
    rottirq_keyboard_wait();
}
