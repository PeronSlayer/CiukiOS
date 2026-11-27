/* fx-dossched: real PIT/BIOS, DSP boundary, VM scheduling hints and IRQ entry.
 * No title binary or physical-latency claim. */
static void test_dossched_pit(void)
{
    uint64_t calibration = g_tsc_per_ms;
    perf_switch(0); g_tsc_per_ms = 0;
    struct dosvm *v = dospic_vm(0);
    v->started = true; v->ticks = g_ticks;
    device_out(v, 0x21, 0x7E);
    /* A slow handler with early EOI must not accumulate replay work. */
    dosvm_pit_advance(v, 55); step(v, 0x20, 0);
    CHECK(v->monitor.stats.delivered[0] == 1 && dosvm_irq_held(v, 0));
    device_out(v, 0x20, 0x20);
    dosvm_pit_advance(v, 550);
    CHECK(v->pit.owed == 1 && !(v->monitor.pic[0].irr & 1));
    CHECK(v->pit_coalesced >= 9 && !v->pit.lost_edges);
    dospic_iret(v, 0); step(v, 0x20, 0);
    CHECK(v->monitor.stats.delivered[0] == 1); /* no catch-up handler storm */
    destroy(v, true); empty();

    v = dospic_vm(0); v->started = true;
    uint64_t start = g_ticks, elapsed = 0;
    const uint64_t duration = 86460000; /* one day and one minute, milliseconds */
    const unsigned chunks[] = {1, 17, 1000, 71};
    for (unsigned i = 0; elapsed < duration; i++) {
        uint64_t n = chunks[i % ARRAY_SIZE(chunks)];
        if (n > duration - elapsed) n = duration - elapsed;
        elapsed += n; g_ticks += n;
        dosvm_pit_advance(v, n);
        CHECK(v->pit.owed + !!(v->monitor.pic[0].irr & 1) <= DOSVM_PIT_OWED_MAX);
        CHECK(!v->pit.lost_edges && !(v->irq.owed & 1));
    }
    uint64_t clocks = duration * DOSVM_PIT_HZ / 1000u;
    uint64_t ticks = clocks / 65536u;
    uint32_t bda; CHECK(!dosvm_read(v, 0x46C, &bda, sizeof(bda)));
    CHECK(g_ticks - start == duration && v->pit.clocks == clocks);
    CHECK(v->bios_elapsed_ticks == ticks && bda == ticks % 0x1800B0u);
    CHECK(v->midnight == ticks / 0x1800B0u && v->pit_coalesced == v->pit.edges - 2);
    printf("fx-dossched PIT long run: ms=%llu clocks=%llu BDA=%u midnight=%u coalesced=%llu lost=0 drift=0 PASS\n",
           (unsigned long long)duration, (unsigned long long)clocks, bda, v->midnight,
           (unsigned long long)v->pit_coalesced);
    destroy(v, true); empty(); g_tsc_per_ms = calibration;
}

static void test_dossched_sb(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    g_tsc_per_ms = 1000;
    struct dosvm *v = audio_vm_create();
    v->started = true; v->task->state = T_READY;
    v->audio.diag.next_cadence = g_ticks + 100000;
    const unsigned delays[] = {0, 250, 750, 1500, 3000, 7500, 25000};
    uint32_t histogram[4] = {0}, maximum = 0;
    for (unsigned i = 0; i < 140; i++) {
        /* A real silent DMA block completes after 44 sample periods. */
        dsp(v, 0x80); dsp(v, 43); dsp(v, 0);
        ms(2);
        CHECK(v->audio.sb.irq_entry_pending && g_need_resched);
        /* A higher-priority timer request must not hide the DSP wake;
         * the guest's PIC still decides which handler runs first. */
        v->monitor.pic[0].irr |= 1; v->monitor.pic[0].imr = 0x7E;
        CHECK(dosvm_task_audio_irq() == v->task);
        CHECK(!dosvm_task_audio_irq()); /* one boost, including guest CLI */
        v->monitor.pic[0].irr &= ~1u; v->monitor.pic[0].imr = 0x7F;
        uint64_t backlog = v->audio.sb.irq_backlog_us;
        unsigned delay = delays[i % ARRAY_SIZE(delays)]; fake_tsc += delay;
        unsigned expected = delay + (unsigned)backlog;
        dosvm_audio_irq_enter(v, v->audio.sb.irq);
        unsigned bin = expected < 1000 ? 0 : expected < 5000 ? 1 : expected < 20000 ? 2 : 3;
        histogram[bin]++; if (expected > maximum) maximum = expected;
        CHECK(!v->audio.sb.irq_entry_pending && !v->sb_irq_dispatch_pending);
        (void)a_in(v, SB + 0xE);
        v->monitor.pic[0].irr = 0;
    }
    CHECK(v->audio.sb.cadence.irq_entries == 140);
    CHECK(v->audio.sb.cadence.irq_latency_max_us == maximum);
    CHECK(!memcmp(histogram, v->irq_delivery.hist, sizeof(histogram)));
    CHECK(v->irq_delivery.over_2ms == 60);
    printf("fx-dossched SB boundary-to-entry distribution: n=140 hist=%u/%u/%u/%u max_us=%u over_2ms=60 (injected host delays) PASS\n",
           histogram[0], histogram[1], histogram[2], histogram[3], maximum);
    destroy(v, true); empty(); g_tsc_per_ms = calibration; fake_tsc = stamp;
}
