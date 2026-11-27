/* DMX early-EOI protocol through the production trap/PIT/PIC/DPMI paths.
 * Synthetic CPU boundaries, no game binary or physical audio claim.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct dosvm *dospic_vm(unsigned mode)
{
    /* V86; native PM16/32; PM16/32 reflected to V86; DPMI-active V86. */
    struct dosvm *v = dpmi_vm(mode != 0);
    v86_start();
    if (mode) {
        enter(v, mode != 1 && mode != 3);
        if (mode <= 2) {
            uint16_t code = (uint16_t)cur.tf.cs;
            v->dpmi.vec[8] = (struct dpmi_vec){.sel=code, .off=0x700};
            v->dpmi.vec[15] = (struct dpmi_vec){.sel=code, .off=0x720};
        }
        if (mode == 5) { v86_start(); v->frame_pm = false; }
    }
    uint16_t ivt[2] = {0, IRET_SEG};
    CHECK(!dosvm_write(v, 8 * 4, ivt, sizeof(ivt)));
    CHECK(!dosvm_write(v, 9 * 4, ivt, sizeof(ivt)));
    CHECK(!dosvm_write(v, 15 * 4, ivt, sizeof(ivt)));
    device_pic_reset(v, 1);
    device_out(v, 0x21, 0x7E); device_out(v, 0xA1, 0xFF);
    v->monitor.pic[0].irr = 0;
    v->monitor.vif = true;
    return v;
}

static void dospic_eoi_sti(struct dosvm *v, unsigned irq)
{
    const uint8_t eoi[] = {0xE6, 0x20};
    cur.tf.eax = 0x60 | irq; exec(v, eoi, sizeof(eoi), 13, 0);
    op1(v, 0xFB);
    cur.tf.eip++; step(v, 0x20, 0); /* the STI successor retires */
    CHECK(v->monitor.vif && !(v->monitor.pic[0].isr & (1u << irq)));
}

static void dospic_iret(struct dosvm *v, unsigned mode)
{
    if (mode == 1 || mode == 2) { pm_iret(v); at_stub(v, DPMI_PM_IRQRET); }
    else {
        bool reflected = mode == 3 || mode == 4;
        for (unsigned irq = 0; irq < 16; irq++)
            if (v->irq.rm[irq].active && v->irq.rm[irq].ss == (uint16_t)cur.tf.user_ss &&
                v->irq.rm[irq].sp == (uint16_t)cur.tf.user_esp) reflected = false;
        op1(v, 0xCF);
        if (reflected) {
            if (in_pm() || cur.tf.cs != 0xF000 || cur.tf.eip != DPMI_RM_RETURN)
                fprintf(stderr, "dospic reflection mode=%u pc=%04x:%08x depth=%u hits=%u/%u held=%u/%u state=%u\n",
                        mode, cur.tf.cs, cur.tf.eip, v->dpmi.depth, v->monitor.stats.delivered[0],
                        v->monitor.stats.delivered[7], dosvm_irq_held(v, 0), dosvm_irq_held(v, 7), v->info.state);
            CHECK(!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == DPMI_RM_RETURN);
            step(v, 13, 0);
        }
    }
    CHECK(v->info.state < DOSVM_STOPPING);
}

/* Independently written calibration model: guest memory operations below
 * represent a foreground wrap-to-zero wait, then a CX countdown until the
 * next tick sets bit 0. No game bytes or sound hardware are needed. Only
 * instruction execution is modeled; PIT/PIC, EOI, IRET and reflection use
 * the production monitor. A slow host stretches each ISR beyond a period. */
static void test_dospic_calibration(void)
{
    static const unsigned stalls[] = {0, 1, 2, 8};
    static const unsigned counts[] = {1193, 1};
    const uint32_t flag_address = 0x31000;
    for (unsigned c = 0; c < ARRAY_SIZE(counts); c++)
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned s = 0; s < ARRAY_SIZE(stalls); s++) {
        struct dosvm *v = dospic_vm(mode);
        device_out(v, 0x43, 0x36);
        device_out(v, 0x40, counts[c] & 255); device_out(v, 0x40, counts[c] >> 8);
        v->started = true; v->ticks = g_ticks;
        uint64_t start = g_ticks;
        unsigned services = 0;
        for (unsigned trial = 0; trial < 10; trial++) {
            uint16_t flag = 0xFFFF;
            CHECK(!dosvm_write(v, flag_address, &flag, sizeof(flag)));
            cur.tf.ecx = 0xFFFF;
            bool aligned = false, done = false;
            for (unsigned turn = 0; turn < 32 && !done; turn++) {
                CHECK(!dosvm_read(v, flag_address, &flag, sizeof(flag)));
                if (!flag) aligned = true;
                if (aligned && (flag & 1)) { done = true; break; }
                if (aligned) {
                    CHECK((uint16_t)cur.tf.ecx);
                    cur.tf.ecx--; /* bounded foreground work between ticks */
                }
                ms(1); step(v, 0x20, 0);
                if (!dosvm_irq_held(v, 0)) continue;
                CHECK(!dosvm_read(v, flag_address, &flag, sizeof(flag)));
                flag++; /* ISR's only timer state change: FFFF -> 0 -> 1 */
                CHECK(!dosvm_write(v, flag_address, &flag, sizeof(flag)));
                services++;
                device_out(v, 0x20, 0x20); /* EOI does not complete the ISR */
                ms(stalls[s]);
                unsigned before = v->monitor.stats.delivered[0];
                dospic_iret(v, mode);
                /* Foreground must actually observe the zero. A whole ISR
                 * chain at this boundary loses it even without recursion. */
                CHECK(v->monitor.stats.delivered[0] == before && !dosvm_irq_held(v, 0));
            }
            CHECK(aligned && done && (uint16_t)cur.tf.ecx < 0xFFFF);
        }
        CHECK(services == 20 && g_ticks - start <= 200);
        printf("fx-gameport calibration count=%u mode=%u ISR-stall=%u ms: 10 waits, 20 IRQ0, elapsed=%llu ms PASS\n",
               counts[c], mode, stalls[s], (unsigned long long)(g_ticks - start));
        destroy(v, true); empty();
    }
}

/* Amendment 2: execute the independently written sentinel/countdown
 * calibration at 1/10 and 1/50 speed. Fake CPU stamps describe guest,
 * monitor and off-CPU intervals; the production phase/task-switch clocks
 * decide which intervals pay the foreground budget. All six IRQ routes
 * execute their real EOI/IRET paths. No game code or wall-speed benchmark. */
static void test_dospic_slow_calibration(void)
{
    static const unsigned slowdowns[] = {1, 10, 50};
    static const unsigned gaps[] = {0, 50, 100, 500};
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0);
    g_tsc_per_ms = 1000; /* one synthetic CPU cycle per microsecond */
    for (unsigned mode = 0; mode < 6; mode++)
    for (unsigned s = 0; s < ARRAY_SIZE(slowdowns); s++)
    for (unsigned g = 0; g < ARRAY_SIZE(gaps); g++) {
        struct dosvm *v = dospic_vm(mode);
        device_out(v, 0x43, 0x36);
        device_out(v, 0x40, 1193 & 255); device_out(v, 0x40, 1193 >> 8);
        v->started = true; v->ticks = g_ticks;
        perf_switch(v);
        uint64_t start = g_ticks, audio = v->audio.clock, clocks = v->pit.clocks;
        uint64_t us0 = v->pit.us, tsc0 = fake_tsc;
        unsigned services = 0, foreground = 0;
        for (unsigned trial = 0; trial < 10; trial++) {
            uint16_t flag = 0xFFFF, cx = 0xFFFF;
            bool aligned = false, done = false;
            unsigned work = 0;
            for (unsigned turn = 0; turn < 256 && !done; turn++) {
                /* Native foreground reads the sentinel and counts down. */
                if (!flag) aligned = true;
                if (aligned && (flag & 1)) { done = true; break; }
                if (aligned) { CHECK(cx); cx--; }
                perf_boundary(v, 1);
                fake_tsc += 1000 / slowdowns[s];
                perf_boundary(v, 2);
                work++; foreground++;
                /* Remaining wall time belongs to monitor/other tasks. */
                fake_tsc += 1000 - 1000 / slowdowns[s];
                ms(1); step(v, 0x20, 0);
                if (!dosvm_irq_held(v, 0)) continue;
                CHECK(work); work = 0;
                flag++; services++;
                device_out(v, 0x20, 0x20);
                /* Time executing the ISR cannot pay foreground pacing. */
                perf_boundary(v, 1); fake_tsc += 200; perf_boundary(v, 2);
                ms(slowdowns[s] / 5);
                perf_switch(0);
                g_ticks += gaps[g]; fake_tsc += gaps[g] * 1000u;
                host_clock_tick(); perf_switch(v);
                unsigned before = v->monitor.stats.delivered[0];
                dospic_iret(v, mode);
                CHECK(v->monitor.stats.delivered[0] == before && !dosvm_irq_held(v, 0));
                CHECK(!v->irq.rm_active);
                /* Even a new edge after 500 ms off CPU must wait for
                 * foreground execution. Monitor-only time cannot pay it. */
                perf_boundary(v, 2); perf_switch(0);
                g_ticks += gaps[g]; fake_tsc += gaps[g] * 1000u;
                host_clock_tick(); perf_switch(v); step(v, 0x20, 0);
                CHECK(v->monitor.stats.delivered[0] == before && !dosvm_irq_held(v, 0));
                CHECK(v->pit.owed + !!(v->monitor.pic[0].irr & 1) <= 2);
            }
            CHECK(aligned && done && cx < 0xFFFF);
        }
        CHECK(services == 20 && foreground <= 1000);
        /* ISR execution now advances the same PIT as readback. Its 200 us
         * per callback can coalesce a few additional edges at 1 kHz. */
        CHECK(v->pit.lost_edges <= 4);
        CHECK(v->pit.edges == services + v->pit.owed + !!(v->monitor.pic[0].irr & 1) + v->pit.lost_edges + v->pit_coalesced);
        CHECK(g_ticks - start <= 22000);
        CHECK(v->audio.clock - audio == (g_ticks - start) * DOSVM_AUDIO_PER_MS);
        /* fx-duke-t23: the oscillator follows wall time (fake TSC), less
         * the time not yet synchronized, plus no ISA lead here. */
        dosvm_pit_sync(v);
        CHECK(v->pit.us - us0 == fake_tsc - tsc0 + v->pit.lead && !v->pit.lead);
        uint64_t expected = (v->pit.us - us0) * 1193182u / 1000000u;
        CHECK(v->pit.clocks - clocks + 1 >= expected && v->pit.clocks - clocks <= expected + 1);
        printf("fx-gameport slow calibration mode=%u speed=1/%u gap=%u ms: 10 waits, 20 IRQ0, foreground=%u wall=%llu ms coalesced=%llu PASS\n",
               mode, slowdowns[s], gaps[g], foreground, (unsigned long long)(g_ticks - start),
               (unsigned long long)v->pit.lost_edges);
        perf_switch(0); destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp;
}

static void test_dospic_wall_clock(void)
{
    struct dosvm *v = dospic_vm(0);
    v->started = true; v->ticks = g_ticks;
    device_out(v, 0x21, 0xFF); /* no BIOS ISR is delivered */
    uint32_t start = v->bios_ticks, count;
    uint64_t wall = g_ticks;
    for (unsigned minute = 1; minute <= 60; minute++) {
        /* Irregular 50-500 ms services retain sub-tick fractions. */
        for (unsigned part = 0; part < 120; part++) {
            g_ticks += part & 1 ? 50 : 500; host_clock_tick();
        }
        g_ticks = wall + minute * 60000u; host_clock_tick();
        CHECK(!dosvm_read(v, 0x46C, &count, 4));
        uint32_t expected = start + (uint64_t)minute * 60000u * 1193182u / 65536000u;
        CHECK(count <= expected && expected - count <= 1);
        struct v86_frame f = disk_frame(0);
        CHECK(!dosvm_bios(v, &f, 0x1A));
        CHECK((((uint32_t)(uint16_t)f.tf.ecx << 16) | (uint16_t)f.tf.edx) == count);
        for (unsigned i = 0; i < 20; i++) CHECK(!dosvm_bios(v, &f, 8));
        CHECK(v->bios_ticks == count); /* no double counting chained IRQ0 */
    }
    struct v86_frame f = disk_frame(0x0100);
    f.tf.ecx = 0x18; f.tf.edx = 0xAE; /* two ticks before midnight */
    CHECK(!dosvm_bios(v, &f, 0x1A));
    g_ticks += 220; host_clock_tick();
    CHECK(v->bios_ticks == 2 && v->midnight == 1);
    uint8_t midnight;
    CHECK(!dosvm_read(v, 0x470, &midnight, 1) && midnight == 1);
    f = disk_frame(0); CHECK(!dosvm_bios(v, &f, 0x1A) && (uint8_t)f.tf.eax == 1);
    CHECK(!dosvm_read(v, 0x470, &midnight, 1) && !midnight);
    g_ticks += 3u * 86400000u; host_clock_tick();
    uint64_t expected = 0x1800AEu + (3ull * 86400000u + 220u) * 1193182u / 65536000u;
    CHECK(v->bios_ticks == expected % 0x1800B0u && v->midnight == 3);
    CHECK(v->pit.clocks > UINT32_MAX && v->pit.channel[0].phase == v->pit.clocks % 65536u);
    uint64_t dos_wall = v->clock_ms, audio = v->audio.clock;
    v->fullscreen_parked = true; v->fullscreen_park_tick = g_ticks;
    g_ticks += 1000; host_clock_tick();
    expected = 0x1800AEu + (3ull * 86400000u + 1220u) * 1193182u / 65536000u;
    CHECK(v->clock_ms == dos_wall + 1000 && v->bios_ticks == expected % 0x1800B0u && v->audio.clock == audio);
    v->fullscreen_parked = false;
    CHECK(!v->monitor.stats.delivered[0]);
    destroy(v, true); empty();
    puts("fx-gameport BIOS wall clock: 60 minute checkpoints within one physical PIT tick, masked IRQ0, chained BIOS, set/read and multi-day midnight PASS");
}

static void test_dospic_dmx_stalls(void)
{
    static const unsigned stalls[] = {5, 8, 11, 20};
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned s = 0; s < ARRAY_SIZE(stalls); s++) {
        struct dosvm *v = dospic_vm(mode);
        device_out(v, 0x43, 0x34);
        device_out(v, 0x40, 8523 & 255); device_out(v, 0x40, 8523 >> 8);
        v->started = true; v->ticks = g_ticks;
        uint64_t edges0 = v->pit.edges, resume = 0;
        unsigned started = 0, next_stall = 0, injected = 0;
        bool open = false;
        for (unsigned t = 0; t < 5032; t++) {
            ms(1);
            if (open && g_ticks < resume) continue; /* host off CPU, clock still runs */
            if (open) {
                unsigned before = v->monitor.stats.delivered[0];
                step(v, 0x20, 0); /* first boundary on returning from the host stall */
                CHECK(v->monitor.stats.delivered[0] == before && dosvm_irq_held(v, 0));
                dospic_iret(v, mode); open = false;
            } else step(v, 0x20, 0);
            while (v->monitor.stats.delivered[0] > started) {
                CHECK(v->monitor.stats.delivered[0] == started + 1 && dosvm_irq_held(v, 0));
                started++;
                dospic_eoi_sti(v, 0); /* early EOI, then more guest work before IRET */
                CHECK(v->monitor.stats.delivered[0] == started);
                if (t < 5000 && t >= next_stall) {
                    next_stall += 100; injected++;
                    resume = g_ticks + stalls[s]; open = true;
                    break;
                }
                dospic_iret(v, mode);
            }
            CHECK(v->pit.edges - edges0 == v->monitor.stats.delivered[0] + v->pit.owed +
                  !!(v->monitor.pic[0].irr & 1) + v->pit.lost_edges + v->pit_coalesced);
        }
        uint64_t edges = v->pit.edges - edges0;
        printf("fx-dospic DMX mode=%u stall_ms=%u stalls=%u edges=%llu ticks=%u gametics=%u reinjected=%llu lost=%llu owed_max=%u depth_max=%u\n",
               mode, stalls[s], injected, (unsigned long long)edges, started, started / 4,
               (unsigned long long)v->pit.reinjected, (unsigned long long)v->pit.lost_edges,
               v->pit.owed_max, v->perf.isr_max_depth);
        /* Amendment 2 coalesces overload beyond two pending requests.
         * Still account for every edge and fully drain the bounded queue. */
        CHECK(injected == 50 && started + v->pit.lost_edges + v->pit_coalesced == edges && edges >= 700 && !open && !dosvm_irq_held(v, 0));
        CHECK(!v->pit.owed && v->pit.owed_max <= 2 && !v->perf.isr_expired);
        if (stalls[s] <= 8) CHECK(!v->pit.lost_edges);
        CHECK(v->pit.lost_edges <= injected * 3u);
        CHECK(v->perf.isr_max_depth <= 1);
        destroy(v, true); empty();
    }
    puts("fx-dospic DMX early EOI: 5/8/11/20 ms stalls in six delivery modes, bounded/coalesced overload, no recursive IRQ0 or permanent stall PASS");
}

static void test_dospic_completion(void)
{
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dospic_vm(mode);
        CHECK(dosvm_irq_raise(v->info.key, 7)); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[7] == 1 && dosvm_irq_held(v, 7));
        dospic_eoi_sti(v, 7);
        CHECK(dosvm_irq_raise(v->info.key, 7));
        CHECK(!(v->monitor.pic[0].irr & 0x80) && (v->irq.owed & 0x80));
        /* A different IRQ may nest, even while IRQ7's request is held. */
        CHECK(dosvm_irq_raise(v->info.key, 0)); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == 1 && v->monitor.stats.delivered[7] == 1);
        dospic_eoi_sti(v, 0); dospic_iret(v, mode);
        CHECK(!dosvm_irq_held(v, 0) && dosvm_irq_held(v, 7));
        /* A nested software IRET from another stack slot is not IRQ7's return. */
        if (mode == 0 || mode == 5) {
            v86_int(v, 0x60); CHECK(cur.tf.cs == IRET_SEG);
            op1(v, 0xCF);
            CHECK(dosvm_irq_held(v, 7) && v->monitor.stats.delivered[7] == 1);
        }
        dospic_iret(v, mode);
        CHECK(v->monitor.stats.delivered[7] == 2 && !(v->irq.owed & 0x80));
        dospic_eoi_sti(v, 7); dospic_iret(v, mode);
        CHECK(!dosvm_irq_held(v, 7) && !v->dpmi.depth);
        destroy(v, true); empty();
    }
    puts("fx-dospic IRQ completion: six modes, early EOI held until matching return, nested different IRQ and software IRET, deferred request released once PASS");
}

static void test_dospic_timeout(void)
{
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned eoi = 0; eoi < 2; eoi++) {
        struct dosvm *v = dospic_vm(mode);
        CHECK(dosvm_irq_raise(v->info.key, 0)); step(v, 0x20, 0);
        uint64_t start = g_ticks;
        if (eoi) dospic_eoi_sti(v, 0);
        CHECK(dosvm_irq_raise(v->info.key, 0));
        g_ticks = start + DPMI_ISR_WAIT_MS - 1;
        dosvm_irq_release(v);
        CHECK(dosvm_irq_held(v, 0) && !(v->monitor.pic[0].irr & 1));
        g_ticks++;
        dosvm_irq_release(v);
        CHECK(!dosvm_irq_held(v, 0) && (v->monitor.pic[0].irr & 1) && !(v->irq.owed & 1));
        CHECK(!!(v->monitor.pic[0].isr & 1) == !eoi); /* expiry must never forge EOI */
        CHECK((dosvm_pic_pending(&v->monitor) == 0) == !!eoi);
        /* The expired continuation remains valid for a late real return. */
        if (!eoi) { device_out(v, 0x20, 0x20); v->monitor.vif = true; }
        step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == 2);
        dospic_eoi_sti(v, 0); dospic_iret(v, mode);
        dospic_iret(v, mode);
        CHECK(!v->dpmi.depth && !dosvm_irq_held(v, 0));
        destroy(v, true); empty();

    }
    puts("fx-dospic expiry: 49/50 ms in six modes, EOI/IF/PIC priority preserved, nested tick and late continuation return PASS");
}

static void test_dospic_pacing(void)
{
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dospic_vm(mode);
        device_out(v, 0x43, 0x34);
        device_out(v, 0x40, 8523 & 255); device_out(v, 0x40, 8523 >> 8);
        v->started = true; v->ticks = g_ticks;
        ms(8); step(v, 0x20, 0); dospic_eoi_sti(v, 0);
        ms(15);
        CHECK(v->pit.owed == 1 && !(v->monitor.pic[0].irr & 1) && v->pit_coalesced == 1);
        dospic_iret(v, mode);
        CHECK(!dosvm_irq_held(v, 0) && v->monitor.stats.delivered[0] == 1);
        ms(3); step(v, 0x20, 0); CHECK(v->monitor.stats.delivered[0] == 1);
        ms(3); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == 2 && v->pit.owed == 1);
        dospic_eoi_sti(v, 0); dospic_iret(v, mode);
        ms(3); step(v, 0x20, 0); CHECK(v->monitor.stats.delivered[0] == 2);
        ms(5); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == 3 && v->pit.owed == 1);
        dospic_eoi_sti(v, 0); dospic_iret(v, mode);
        ms(3); step(v, 0x20, 0); CHECK(v->monitor.stats.delivered[0] == 3);
        ms(4); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[0] == 4 && v->pit.owed == 1 && !v->pit.lost_edges);
        dospic_eoi_sti(v, 0); dospic_iret(v, mode);
        destroy(v, true); empty();
    }
    puts("fx-dospic pacing: fresh and owed edges wait after return in six modes, PIT count cadence unchanged PASS");

    struct dosvm *v = dospic_vm(2);
    device_out(v, 0x43, 0x34);
    device_out(v, 0x40, 8523 & 255); device_out(v, 0x40, 8523 >> 8);
    v->started = true; v->ticks = g_ticks;
    ms(8); step(v, 0x20, 0); dospic_eoi_sti(v, 0);
    ms(40);
    CHECK(v->pit.owed == 1 && !v->pit.lost_edges && v->pit_coalesced >= 4);
    dospic_iret(v, 2);
    for (unsigned t = 0; t < 40; t++) {
        if (dosvm_irq_held(v, 0)) { dospic_eoi_sti(v, 0); dospic_iret(v, 2); }
        ms(1); step(v, 0x20, 0);
    }
    if (dosvm_irq_held(v, 0)) { dospic_eoi_sti(v, 0); dospic_iret(v, 2); }
    CHECK(!v->pit.owed && v->pit.edges == v->monitor.stats.delivered[0] + v->pit.lost_edges + v->pit_coalesced);
    destroy(v, true); empty();
    puts("fx-dospic overflow: held ticks coalesced into BIOS time, no lost time or catch-up ISR storm PASS");
}

static void test_dospic_cancellation(void)
{
    struct dosvm *v = dospic_vm(0);
    device_out(v, 0x21, 0xFD); /* IRQ1 */
    CHECK(dosvm_kbd_event(v, 0x1E, 1)); step(v, 0x20, 0);
    CHECK(dosvm_irq_held(v, 1)); dospic_eoi_sti(v, 1);
    CHECK(dosvm_kbd_event(v, 0x30, 1) && !(v->irq.owed & 2));
    /* fx-dosvm-beta1: the 8042 data register keeps 1Eh while its handler
     * runs (a second read is not the next key). fx-dukekeys: appending 30h
     * cannot request the current byte again. The handler's IRET loads 30h,
     * which raises IRQ1 anew. */
    CHECK(device_in(v, 0x60) == 0x1E && device_in(v, 0x60) == 0x1E);
    CHECK(!(v->irq.owed & 2)); dospic_iret(v, 0);
    CHECK(v->monitor.stats.delivered[1] == 2 && dosvm_irq_held(v, 1));
    CHECK(device_in(v, 0x60) == 0x30); dospic_eoi_sti(v, 1); dospic_iret(v, 0);
    CHECK(v->monitor.stats.delivered[1] == 2 && !v->monitor.pic[0].irr && !v->kbd.count);
    destroy(v, true); empty();

    v = dospic_vm(2);
    CHECK(dosvm_irq_raise(v->info.key, 0)); step(v, 0x20, 0); dospic_eoi_sti(v, 0);
    CHECK(dosvm_irq_raise(v->info.key, 0) && (v->irq.owed & 1));
    device_out(v, 0x43, 0x34); CHECK(!(v->irq.owed & 1));
    CHECK(dosvm_irq_raise(v->info.key, 0));
    device_pic_reset(v, 1); CHECK(!v->irq.owed);
    dospic_iret(v, 2);
    CHECK(v->monitor.stats.delivered[0] == 1);
    destroy(v, true); empty();
    puts("fx-dospic cancellation: keyboard drain, PIT reprogram and PIC ICW1 cancel held requests, no stale delivery PASS");
}

static void test_dospic_exact_return(void)
{
    for (unsigned mode = 1; mode <= 2; mode++) {
        struct dosvm *v = dospic_vm(mode);
        CHECK(dosvm_irq_raise(v->info.key, 0)); step(v, 0x20, 0);
        struct v86_frame saved = v->dpmi.rec[0].saved;
        dospic_eoi_sti(v, 0);
        CHECK(dosvm_irq_raise(v->info.key, 0) && !(v->monitor.pic[0].irr & 1));
        cur = saved; step(v, 0x20, 0); /* guest chained to its exact interrupted context */
        CHECK(v->perf.isr_retired == 1 && v->monitor.stats.delivered[0] == 2 && !v->irq.owed);
        dospic_eoi_sti(v, 0); dospic_iret(v, mode);
        CHECK(!v->dpmi.depth && !dosvm_irq_held(v, 0));
        destroy(v, true); empty();
        /* The exact-context path also completes the PIT pacing interval;
         * it must not bypass the grace by omitting the host IRQRET stub. */
        v = dospic_vm(mode);
        device_out(v, 0x43, 0x34);
        device_out(v, 0x40, 8523 & 255); device_out(v, 0x40, 8523 >> 8);
        v->started = true; v->ticks = g_ticks;
        ms(8); step(v, 0x20, 0);
        saved = v->dpmi.rec[0].saved;
        dospic_eoi_sti(v, 0); ms(15);
        CHECK(v->pit.owed == 1 && v->pit_coalesced == 1);
        cur = saved; step(v, 0x20, 0);
        CHECK(v->perf.isr_retired == 1 && !dosvm_irq_held(v, 0) &&
              v->monitor.stats.delivered[0] == 1 && v->pit.owed == 1);
        ms(3); step(v, 0x20, 0); CHECK(v->monitor.stats.delivered[0] == 1);
        ms(1); step(v, 0x20, 0); CHECK(v->monitor.stats.delivered[0] == 2);
        dospic_eoi_sti(v, 0); dospic_iret(v, mode);
        destroy(v, true); empty();
    }
    puts("fx-dospic exact native return: 16/32-bit resynchronization releases held request without host trampoline PASS");
}

#include "dosvm_timer_pacing_test.inc"

static void test_dospic(void)
{
    test_timer_hlt();
    test_timer_hlt_precise();
    test_timer_parking_boundaries();
    test_timer_mask_pacing();
    test_timer_timeline();
    test_timer_wall_phase();
    test_timer_fairness();
    test_dospic_slow_calibration();
    test_dospic_wall_clock();
    test_dospic_calibration();
    test_dospic_dmx_stalls();
    test_dospic_completion();
    test_dospic_timeout();
    test_dospic_pacing();
    test_dospic_cancellation();
    test_dospic_exact_return();
}
