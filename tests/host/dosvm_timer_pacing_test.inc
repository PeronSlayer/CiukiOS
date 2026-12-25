/* Amendment 3: independent timing fixtures. Real trap/IRQ/IRET paths,
 * synthetic CPU accounting and scheduler transport; no game payload.
 * SPDX-License-Identifier: GPL-2.0-only */
static void timer_cpu(struct dosvm *v, unsigned us)
{
    perf_boundary(v, 1); fake_tsc += (uint64_t)us * g_tsc_per_ms / 1000u;
    /* Native execution is an independent fixture action. Supply its
     * observed successor as hardware would, rather than leaving a pending
     * IRET frame identical to a zero-instruction immediate interrupt. */
    struct v86_frame executed = cur; executed.tf.eip++;
    perf_guest_arrive(v, &executed);
    perf_boundary(v, 2);
    dosvm_pit_sync(v);
}
static void test_timer_hlt_precise(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000000; sleep_tsc_clock = true;
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dospic_vm(mode);
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x43, 0x34);
        device_out(v, 0x40, 11932 & 255); device_out(v, 0x40, 11932 >> 8);
        fake_tsc -= fake_tsc % g_tsc_per_ms;
        uint64_t start = fake_tsc, wall = g_ticks;
        uint32_t bios = v->bios_ticks;
        perf_switch(v); timer_cpu(v, 11000); g_ticks += 11; host_clock_tick(); step(v, 0x20, 0);
        unsigned services = 0;
        while (fake_tsc - start < 60000000000ull) {
            CHECK(dosvm_irq_held(v, 0));
            /* Nonzero, asymmetric ISR/foreground CPU followed by HLT
             * just before the next millisecond. Retain nanosecond residue. */
            perf_boundary(v, 1); fake_tsc += 137333; perf_boundary(v, 2);
            dosvm_pit_sync(v);
            device_out(v, 0x20, 0x20); dospic_iret(v, mode);
            perf_boundary(v, 1); fake_tsc += 861666; perf_boundary(v, 2);
            dosvm_pit_sync(v);
            unsigned before = v->monitor.stats.delivered[0];
            op1(v, 0xF4); services++;
            CHECK(v->monitor.stats.delivered[0] == before + 1 && !v->pit.halted);
            CHECK(v->pit.us == (fake_tsc - start) / 1000u);
            CHECK(v->pit.cycle_fraction == (fake_tsc - start) % 1000u * 1000u);
            uint64_t expected = (g_ticks - wall) * DOSVM_PIT_HZ / 65536000u;
            CHECK(v->bios_ticks >= bios + expected && v->bios_ticks <= bios + expected + 1);
        }
        CHECK(services >= 5990 && services <= 6001);
        printf("fx-gameport amendment 4 precise HLT mode=%u: %u nonzero ISR/foreground/HLT cycles, wall=%llu ms guest=%llu us, BDA within one tick PASS\n",
               mode, services, (unsigned long long)(g_ticks - wall), (unsigned long long)v->pit.us);
        device_out(v, 0x20, 0x20); dospic_iret(v, mode);
        perf_switch(0); destroy(v, true); empty();
    }
    sleep_tsc_clock = false; g_tsc_per_ms = calibration; fake_tsc = stamp;
}

static struct dosvm *timer_parking_vm;
static uint64_t timer_park_us;
static bool timer_park_service;
static void timer_parking_release(void)
{
    struct dosvm *v = timer_parking_vm;
    CHECK(v->fullscreen_parked && v->pit.us == timer_park_us);
    fake_tsc += 500000000; g_ticks += 500;
    if (timer_park_service) host_clock_tick();
    CHECK(v->pit.us == timer_park_us);
    v->fullscreen_hold = false;
}
static void test_timer_parking_boundaries(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000000;
    for (unsigned halted = 0; halted < 2; halted++) for (unsigned service = 0; service < 2; service++) {
        struct dosvm *v = dospic_vm(0);
        v->started = true; v->ticks = g_ticks;
        perf_switch(v); fake_tsc += 333333; /* execution not synchronized yet */
        if (halted) {
            perf_boundary(v, 2); v->monitor.state = V86_HALTED; dosvm_pit_halt(v, true);
            fake_tsc += 666667; /* HLT also unsynchronized at park entry */
        }
        timer_parking_vm = v; timer_park_service = service;
        timer_park_us = halted ? 1000 : 333;
        v->fullscreen_hold = true; wait_register_hook = timer_parking_release;
        dosvm_fullscreen_checkpoint(v); wait_register_hook = 0;
        CHECK(!v->fullscreen_parked && v->pit.us == timer_park_us);
        dosvm_pit_sync(v); CHECK(v->pit.us == timer_park_us);
        /* No service while parked may charge those 500 ms at resume. */
        if (!halted) perf_boundary(v, 1);
        fake_tsc += 999;
        dosvm_pit_sync(v);
        CHECK(v->pit.us == (halted ? 1000u : 334u));
        CHECK(v->pit.cycle_fraction == (halted ? 999000u : 332000u));
        perf_boundary(v, 2); dosvm_pit_halt(v, false);
        printf("fx-gameport amendment 4 parking halted=%u worker=%u: unsynchronized entry retained, 500 ms park discarded at resume PASS\n", halted, service);
        perf_switch(0); destroy(v, true); empty();
    }
    timer_parking_vm = 0; g_tsc_per_ms = calibration; fake_tsc = stamp;
}
static uint16_t pit_counter_latch(struct dosvm *v)
{
    device_out(v, 0x43, 0);
    unsigned low = device_in(v, 0x40);
    return low | (uint16_t)device_in(v, 0x40) << 8;
}
static void test_timer_hlt(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000; sleep_tsc_clock = true;
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned rate = 0; rate < 2; rate++) {
        struct dosvm *v = dospic_vm(mode);
        v->started = v->info.dos_ready = true; v->ticks = g_ticks;
        unsigned period = rate ? 1193 : 65536;
        if (rate) {
            device_out(v, 0x43, 0x34);
            device_out(v, 0x40, period); device_out(v, 0x40, period >> 8);
        }
        perf_switch(v); timer_cpu(v, 56000); ms(56); step(v, 0x20, 0);
        CHECK(dosvm_irq_held(v, 0));
        for (unsigned trial = 0; trial < 24; trial++) {
            device_out(v, 0x20, 0x20); dospic_iret(v, mode);
            unsigned before = v->monitor.stats.delivered[0];
            /* Off-CPU time cannot pay the foreground gate. fx-duke-t23: the
             * count follows wall time (8254 CLK), with at most two requests. */
            uint64_t clocks = v->pit.clocks;
            perf_switch(0); g_ticks += 500; fake_tsc += 500000;
            host_clock_tick(); perf_switch(v); step(v, 0x20, 0);
            CHECK(v->pit.clocks >= clocks + 596000u && v->monitor.stats.delivered[0] == before);
            CHECK(v->pit.owed + !!(v->monitor.pic[0].irr & 1) <= DOSVM_PIT_OWED_MAX);
            uint64_t start = g_ticks, guest = v->pit.foreground_cycles;
            op1(v, 0xF4); /* production HLT, wait deadline, timer and delivery */
            CHECK(v->info.state < DOSVM_STOPPING && v->monitor.state == V86_RUNNING && dosvm_irq_held(v, 0));
            CHECK(v->monitor.stats.delivered[0] == before + 1);
            CHECK(g_ticks > start && g_ticks - start <= (rate ? 2u : 55u));
            CHECK(v->pit.foreground_cycles == guest && !v->pit.halted);
            CHECK(!(v->irq.owed & 1) && v->pit.owed + !!(v->monitor.pic[0].irr & 1) <= 2);
        }
        device_out(v, 0x20, 0x20); dospic_iret(v, mode);
        /* Parking an architectural HLT still suspends its devices. */
        v->monitor.state = V86_HALTED; dosvm_pit_halt(v, true);
        v->fullscreen_parked = true; v->fullscreen_park_tick = g_ticks;
        uint64_t clocks = v->pit.clocks;
        ms(500); CHECK(v->pit.clocks == clocks && !dosvm_irq_held(v, 0));
        v->fullscreen_parked = false; v->monitor.state = V86_RUNNING; dosvm_pit_halt(v, false);
        printf("fx-gameport amendment 3 HLT mode=%u divisor=%u: 24 IRET/HLT wakes, off-CPU gate held, parking frozen PASS\n", mode, period);
        perf_switch(0); destroy(v, true); empty();
    }
    sleep_tsc_clock = false; g_tsc_per_ms = calibration; fake_tsc = stamp;
}
static void test_timer_mask_pacing(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000;
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dospic_vm(mode);
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x43, 0x34); device_out(v, 0x40, 0xA9); device_out(v, 0x40, 4);
        perf_switch(v); timer_cpu(v, 1100); ms(2); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == 1);
        device_out(v, 0x21, 0xDF); device_out(v, 0x20, 0x20);
        timer_cpu(v, 20000); /* masked edges while IRQ0's handler is held */
        CHECK(v->pit.owed == 1 && v->pit_coalesced >= 18 && !(v->irq.owed & 1) && !(v->monitor.pic[0].irr & 1));
        dospic_iret(v, mode);
        /* Unmask/clock service/return alone cannot bypass completion. */
        device_out(v, 0x21, 0xDE); dosvm_irq_release(v); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == 1 && !(v->monitor.pic[0].irr & 1));
        perf_switch(0); ms(500); fake_tsc += 500000; perf_switch(v);
        dosvm_irq_release(v); step(v, 0x20, 0); CHECK(v->monitor.stats.delivered[0] == 1);
        timer_cpu(v, 600); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == 2 && !(v->irq.owed & 1));
        device_out(v, 0x20, 0x20); dospic_iret(v, mode);
        printf("fx-gameport amendment 3 masked IRQ0 mode=%u: bounded PIT-only queue, unmask cannot bypass pacing PASS\n", mode);
        perf_switch(0); destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp;
}
static void test_timer_timeline(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000;
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned speed = 1; speed <= 50; speed *= speed == 1 ? 10 : 5) {
        struct dosvm *v = dospic_vm(mode);
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x43, 0x34); device_out(v, 0x40, 0); device_out(v, 0x40, 0);
        dsp_reset(v); dsp(v, 0xE1); CHECK(dsp_read(v) == 4 && dsp_read(v) == 5);
        perf_switch(v);
        uint64_t base = v->pit.clocks, wall = g_ticks, audio = v->audio.clock, last_stamp = 0;
        uint64_t us_base = v->pit.us, tsc_base = fake_tsc;
        unsigned calls = 0;
        for (unsigned n = 1; n <= 4000; n++) {
            if (!(n % 100)) {
                opl_w(v, 0x388, 0, 4, 0x80); opl_w(v, 0x388, 0, 4, 0);
                /* Two prescaler periods leave a full period before the
                 * first possible overflow, including ISA read time. */
                opl_w(v, 0x388, 0, 2, 0xFE); opl_w(v, 0x388, 0, 4, 1);
                CHECK(!(a_in(v, 0x388) & 0xC0));
                uint16_t before = pit_counter_latch(v);
                unsigned sb_irqs = v->monitor.stats.delivered[5];
                /* fx-duke-t23: the 50 ms below now carry IRQ 0 edges; mask
                 * IRQ 0 so this probe sees the DSP's IRQ 5 alone. */
                device_out(v, 0x21, 0xDF);
                dsp(v, 0xF2); /* DSP IRQ detection measured against PIT */
                perf_switch(0); g_ticks += 50; fake_tsc += 50000;
                host_clock_tick(); perf_switch(v);
                /* fx-duke-t23: the PIT counts its CLK off CPU too (59659
                 * clocks in 50 ms, mode 2 wraps at 65536) as the FM chip's
                 * independent oscillator does (fx-wackyopl). */
                uint16_t after = pit_counter_latch(v);
                uint16_t moved = (uint16_t)(before - after);
                /* Less the ISA lead the ten OPL accesses above ran ahead
                 * (10 us, 12 clocks), paid back from these 50 ms. */
                CHECK(moved >= 59646 && moved <= 59661 && (a_in(v, 0x388) & 0xC0) == 0xC0);
                before = pit_counter_latch(v); /* the OPL status read consumed 1 us */
                /* DSP readiness/IRQ acknowledgement do not consume PIT
                 * time. Delivery works in the same six timer IRQ routes. */
                step(v, 0x20, 0);
                CHECK(dosvm_irq_held(v, 5) && v->monitor.stats.delivered[5] == sb_irqs + 1);
                a_in(v, SB + 0xE); device_out(v, 0x20, 0x20); dospic_iret(v, mode);
                CHECK(!v->audio.sb.causes && pit_counter_latch(v) == before);
                device_out(v, 0x21, 0xDE); /* IRQ 0's masked edges coalesce, then follow */
            }
            timer_cpu(v, 200);
            /* fx-duke-t23: the oscillator follows wall time; the ISA cycles
             * a trap retired faster than the bus may run ahead (lead), and
             * are paid back from the following wall time. */
            uint64_t virtual_us = fake_tsc - tsc_base + v->pit.lead;
            CHECK(v->pit.us - us_base == virtual_us && v->pit.lead <= 11u);
            CHECK(v->pit.clocks - base == virtual_us * 1193182u / 1000000u);
            uint16_t count = pit_counter_latch(v);
            CHECK(count == (uint16_t)(65536u - ((v->pit.clocks - base - 1) % 65536u)));
            perf_switch(0); fake_tsc += 100u * (speed - 1);
            g_ticks += (uint64_t)n * speed / 10u - (uint64_t)(n - 1) * speed / 10u;
            if (!(n % 100)) { g_ticks += 500; fake_tsc += 500000; }
            host_clock_tick(); perf_switch(v);
            if (!(n % 100)) CHECK((a_in(v, 0x388) & 0xC0) == 0xC0);
            count = pit_counter_latch(v); /* the count ran on while descheduled */
            uint32_t bda; CHECK(!dosvm_read(v, 0x46C, &bda, 4));
            uint64_t combined = (uint64_t)bda * 65536u + (uint16_t)(0u - count);
            CHECK(combined >= last_stamp); last_stamp = combined;
            step(v, 0x20, 0);
            if (dosvm_irq_held(v, 0)) {
                calls++; device_out(v, 0x20, 0x20); dospic_iret(v, mode);
            }
            /* Every edge is delivered once or coalesced into the next
             * request (at most two pending), never replayed or lost. */
            CHECK(v->monitor.stats.delivered[0] <= v->pit.edges && !v->pit.lost_edges);
            CHECK(v->monitor.stats.delivered[0] + v->pit_coalesced + DOSVM_PIT_OWED_MAX >= v->pit.edges);
        }
        CHECK(calls >= 14 && calls == v->monitor.stats.delivered[0] &&
              v->audio.clock - audio == (g_ticks - wall) * DOSVM_AUDIO_PER_MS);
        printf("fx-gameport amendment 3 mixed timer mode=%u speed=1/%u: INT8/count/BDA monotonic, OPL/SB probes, PCM wall pacing PASS\n", mode, speed);
        perf_switch(0); destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp;
}
static void test_timer_wall_phase(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000;
    for (unsigned speed = 1; speed <= 50; speed *= speed == 1 ? 10 : 5) {
        struct dosvm *v = dospic_vm(0);
        v->started = true; v->ticks = g_ticks;
        device_out(v, 0x21, 0xDF); /* compensation cannot depend on an ISR */
        device_out(v, 0x43, 0x34); device_out(v, 0x40, 0); device_out(v, 0x40, 0);
        uint32_t initial = v->bios_ticks;
        uint64_t combined = (uint64_t)initial * 65536u;
        perf_switch(v);
        for (unsigned n = 1; n <= 7200; n++) {
            timer_cpu(v, 500000u / speed);
            uint16_t count = pit_counter_latch(v);
            uint32_t bda; CHECK(!dosvm_read(v, 0x46C, &bda, 4));
            uint64_t next = (uint64_t)bda * 65536u + (uint16_t)(0u - count);
            CHECK(next >= combined); combined = next;
            perf_switch(0); fake_tsc += 500000u - 500000u / speed;
            g_ticks += 500; host_clock_tick(); perf_switch(v);
            CHECK(!dosvm_read(v, 0x46C, &bda, 4));
            next = (uint64_t)bda * 65536u + (uint16_t)(0u - count);
            CHECK(next >= combined); combined = next;
            if (!(n % 120)) {
                uint64_t wall = (uint64_t)n * 500u * 1193182u / 65536000u;
                CHECK(bda >= initial + wall && bda <= initial + wall + 1);
            }
        }
        CHECK(!v->monitor.stats.delivered[0] && !(v->irq.owed & 1));
        printf("fx-gameport amendment 3 BIOS/PIT phase speed=1/%u: 60 minute checkpoints within one tick, monotonic at wraps/corrections PASS\n", speed);
        perf_switch(0); destroy(v, true); empty();
    }
    /* Retain sub-microsecond CPU fractions and sub-CLK oscillator phase. */
    g_tsc_per_ms = 1000000;
    struct dosvm *v = dospic_vm(0); perf_switch(v);
    for (unsigned n = 1; n <= 6000; n++) {
        perf_boundary(v, 1); fake_tsc += 333; perf_boundary(v, 2); dosvm_pit_sync(v);
        uint64_t us = (uint64_t)n * 333u / 1000u;
        CHECK(v->pit.us == us && v->pit.clocks == us * 1193182u / 1000000u);
    }
    perf_switch(0); destroy(v, true); empty();
    g_tsc_per_ms = calibration; fake_tsc = stamp;
    puts("fx-gameport amendment 3 fractions: 6000 sub-microsecond execution slices retain CPU/oscillator remainders PASS");
}
static void test_timer_fairness(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000;
    struct dosvm *v[2]; struct v86_frame frame[2];
    for (unsigned i = 0; i < 2; i++) {
        v[i] = dospic_vm(0); frame[i] = cur;
        v[i]->started = true; v[i]->ticks = g_ticks;
        device_out(v[i], 0x43, 0x34); device_out(v[i], 0x40, 0xA9); device_out(v[i], 0x40, 4);
    }
    unsigned foreground[2] = {0}, interrupts[2] = {0};
    for (unsigned turn = 0; turn < 2000; turn++) for (unsigned i = 0; i < 2; i++) {
        cur = frame[i]; perf_switch(v[i]); timer_cpu(v[i], 100); foreground[i]++;
        /* fx-duke-t23: the other VM's oscillator follows wall time while
         * it waits for the CPU, with at most two requests pending. */
        uint64_t other = v[1-i]->pit.clocks;
        perf_switch(0); fake_tsc += 5000; ms(5); perf_switch(v[i]);
        dosvm_pit_sync(v[1-i]); /* as the VM clock service does when it runs */
        CHECK(v[1-i]->pit.clocks >= other + 5966u);
        CHECK(v[1-i]->pit.owed + !!(v[1-i]->monitor.pic[0].irr & 1) <= DOSVM_PIT_OWED_MAX);
        step(v[i], 0x20, 0);
        if (dosvm_irq_held(v[i], 0)) {
            interrupts[i]++; device_out(v[i], 0x20, 0x20); dospic_iret(v[i], 0);
            CHECK(!(v[i]->monitor.pic[0].irr & 1));
        }
        frame[i] = cur; perf_switch(0);
    }
    /* One handler per turn each (the foreground gate), the rest of the
     * 1 kHz wall-time edges coalesced: equal service, no replay train. */
    CHECK(interrupts[0] == interrupts[1] && interrupts[0] >= 1990 && interrupts[0] <= 2000 &&
          foreground[0] == foreground[1]);
    CHECK(!v[0]->pit.lost_edges && !v[1]->pit.lost_edges);
    for (unsigned i = 0; i < 2; i++) { destroy(v[i], true); } empty();
    g_tsc_per_ms = calibration; fake_tsc = stamp;
    printf("fx-gameport amendment 3 two timer-heavy VMs: %u IRQ0 and 2000 foreground slices each, wall-time clocks, bounded requests PASS\n", interrupts[0]);
}
