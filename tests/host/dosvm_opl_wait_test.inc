/* fx-wackyopl: independently written FM probes, no game instructions.
 * Execute synthetic IN/OUT through the production V86/PM trap transport.
 * SPDX-License-Identifier: GPL-2.0-only */
static uint8_t opl_probe_io(struct dosvm *v, bool pm, bool burst,
                            uint16_t port, bool write, uint8_t value)
{
    const uint8_t code[] = {write ? 0xEE : 0xEC, 0x90};
    cur.tf.eip = fx27_code(pm) + 0x200;
    cur.tf.edx = port; cur.tf.eax = value;
    g_need_resched = !burst;
    exec(v, code, sizeof(code), 13, 0);
    g_need_resched = false;
    CHECK(!left && v->info.state < DOSVM_STOPPING);
    CHECK(cur.tf.eip == fx27_code(pm) + 0x201);
    return (uint8_t)cur.tf.eax;
}
static void opl_probe_write(struct dosvm *v, bool pm, bool burst,
                            uint16_t port, uint8_t reg, uint8_t value)
{
    opl_probe_io(v, pm, burst, port, true, reg);
    opl_probe_io(v, pm, burst, port + 1, true, value);
}
static void opl_probe_reads(struct dosvm *v, bool pm, bool burst, uint16_t port)
{
    /* The burst's production entry filter admits PIT first. Each prefix
     * is followed by fewer than 64 OPL cycles, then a harmless sentinel. */
    uint8_t code[105]; memset(code, 0xEC, sizeof(code));
    code[0] = code[62] = 0xE4; code[1] = code[63] = 0x40;
    code[104] = 0x90;
    CHECK(!dosvm_write(v, 0x30100, code, sizeof(code)));
    cur.tf.eip = fx27_code(pm) + 0x100; cur.tf.edx = port;
    unsigned before = v->perf.batched, exits = 0;
    while (cur.tf.eip != fx27_code(pm) + 0x168) {
        CHECK(exits++ < 103);
        g_need_resched = !burst;
        step(v, 13, 0);
        CHECK(!left && v->info.state < DOSVM_STOPPING);
    }
    g_need_resched = false;
    CHECK(burst ? v->perf.batched > before : v->perf.batched == before);
}
static void opl_probe_bios(struct dosvm *v, bool pm, uint8_t vector, uint16_t ax)
{
    /* PM clients use the real DPMI 0300h bridge, including its RM INT,
     * BIOS service and IRET. V86 calls use the ROM stub directly. */
    if (!pm) { cur.tf.eax = ax; rom_int(v, vector); return; }
    if (vector == 0x28) { cur.tf.eax = ax; idle_pm_rom(v, vector); return; }
    const uint32_t frame = 0x28000;
    uint8_t regs[50] = {0};
    regs[0x1C] = ax; regs[0x1D] = ax >> 8;
    regs[0x14] = (uint8_t)cur.tf.edx; regs[0x15] = cur.tf.edx >> 8;
    regs[0x18] = (uint8_t)cur.tf.ecx; regs[0x19] = cur.tf.ecx >> 8;
    regs[0x20] = 2; regs[0x21] = 2; /* FLAGS: IF */
    CHECK(!dosvm_write(v, frame, regs, sizeof(regs)));
    cur.tf.edi = frame; cur.tf.ebx = vector; cur.tf.ecx = 0;
    int31(v, 0x0300);
    CHECK(!in_pm() && left);
    unsigned steps = 0;
    while (!in_pm()) { CHECK(steps++ < 8); step(v, 13, 0); }
    CHECK(!cf() && !v->dpmi.depth);
    CHECK(!dosvm_read(v, frame, regs, sizeof(regs)));
    CHECK(!(regs[0x20] & V86_CF));
}
enum opl_probe_wait {
    OPL_PROBE_READS, OPL_PROBE_PIT, OPL_PROBE_INT8, OPL_PROBE_BIOS_TICK,
    OPL_PROBE_BIOS_WAIT, OPL_PROBE_IDLE, OPL_PROBE_HLT, OPL_PROBE_DESCHEDULE
};
static void opl_probe_irq0(struct dosvm *v, bool pm, bool halted)
{
    uint16_t ivt[2] = {0, IRET_SEG};
    CHECK(!dosvm_write(v, 8 * 4, ivt, sizeof(ivt)));
    if (pm) v->dpmi.vec[8] = (struct dpmi_vec){.sel=(uint16_t)cur.tf.cs, .off=0x30700};
    v->monitor.pic[0].imr &= ~1u;
    unsigned delivered = v->monitor.stats.delivered[0];
    if (halted) op1(v, 0xF4);
    else { timer_cpu(v, 55000); step(v, 0x20, 0); }
    CHECK(dosvm_irq_held(v, 0) && v->monitor.stats.delivered[0] == delivered + 1);
    device_out(v, 0x20, 0x20);
    dospic_iret(v, pm ? 2 : 0);
    v->monitor.pic[0].imr |= 1u;
}
static void opl_probe_wait(struct dosvm *v, bool pm, bool burst, uint16_t port,
                           enum opl_probe_wait wait)
{
    switch (wait) {
    case OPL_PROBE_READS: opl_probe_reads(v, pm, burst, port); break;
    case OPL_PROBE_PIT: {
        uint16_t first = pit_counter_latch(v), next = first;
        unsigned polls = 0;
        while ((uint16_t)(first - next) < 240) { /* mode 3 decrements by two */
            CHECK(polls++ < 40);
            timer_cpu(v, 10); /* independently model native loop execution */
            next = pit_counter_latch(v);
        }
        break;
    }
    case OPL_PROBE_INT8:
        opl_probe_irq0(v, pm, false);
        break;
    case OPL_PROBE_BIOS_TICK: {
        uint32_t ticks = v->bios_ticks;
        timer_cpu(v, 55000);
        opl_probe_bios(v, pm, 0x1A, 0);
        CHECK(v->bios_ticks > ticks);
        break;
    }
    case OPL_PROBE_BIOS_WAIT:
        cur.tf.ecx = 0; cur.tf.edx = 1000;
        opl_probe_bios(v, pm, 0x15, 0x8600);
        break;
    case OPL_PROBE_IDLE:
        v->mouse.pending_mask = 0;
        opl_probe_bios(v, pm, 0x28, 0);
        CHECK(v->idle.count[DOSVM_IDLE_28]);
        break;
    case OPL_PROBE_HLT:
        opl_probe_irq0(v, pm, true);
        CHECK(v->idle.count[DOSVM_IDLE_HLT]);
        break;
    case OPL_PROBE_DESCHEDULE:
        perf_switch(0); fake_tsc += g_tsc_per_ms / 5u; perf_switch(v);
        break;
    }
}
static struct dosvm *opl_probe_park_vm;
static bool opl_probe_park_worker;
static void opl_probe_park_release(void)
{
    struct dosvm *v = opl_probe_park_vm;
    CHECK(v->fullscreen_parked);
    fake_tsc += g_tsc_per_ms * 500u; g_ticks += 500;
    if (opl_probe_park_worker) host_clock_tick();
    CHECK(dosvm_opl_status(v) == 0);
    v->fullscreen_hold = false;
}
static void test_opl_suspend_status(bool pm, bool worker)
{
    struct dosvm *v = fx27_vm(pm);
    v->started = true; v->ticks = g_ticks;
    perf_switch(v); perf_boundary(v, 2);
    opl_probe_write(v, pm, false, 0x388, 2, 0xFE);
    opl_probe_write(v, pm, false, 0x388, 4, 0x21);
    CHECK(opl_probe_io(v, pm, false, 0x388, false, 0) == 0);
    uint64_t pit = v->pit.us, foreground = v->pit.foreground_cycles;
    opl_probe_park_vm = v; opl_probe_park_worker = worker;
    v->fullscreen_hold = true; wait_register_hook = opl_probe_park_release;
    dosvm_fullscreen_checkpoint(v);
    wait_register_hook = 0; opl_probe_park_vm = 0;
    CHECK(!v->fullscreen_parked && dosvm_opl_status(v) == 0);
    CHECK(v->pit.us == pit && v->pit.foreground_cycles == foreground);
    /* Bank-1/data reads must not masquerade as OPL2/another status port.
     * NEW changes synthesis mode, never the chip's identification bits. */
    CHECK(opl_probe_io(v, pm, true, 0x38A, false, 0) == 0xFF);
    CHECK(opl_probe_io(v, pm, true, 0x389, false, 0) == 0xFF);
    opl_probe_write(v, pm, true, 0x388, 4, 0x60);
    opl_probe_write(v, pm, true, 0x388, 4, 0x80);
    opl_probe_write(v, pm, true, 0x38A, 5, 1);
    CHECK(opl_probe_io(v, pm, true, 0x228, false, 0) == 0);
    opl_probe_write(v, pm, false, 0x228, 4, 0x21);
    if (g_tsc_per_ms) fake_tsc += g_tsc_per_ms; else g_ticks++;
    CHECK(opl_probe_io(v, pm, false, 0x388, false, 0) == 0xC0);
    opl_probe_write(v, pm, false, 0x388, 4, 0x60);
    opl_probe_write(v, pm, false, 0x388, 4, 0x80);
    CHECK(opl_probe_io(v, pm, false, 0x228, false, 0) == 0);
    printf("fx-wackyopl %s %s suspend worker=%u: 500 ms discarded, resumed timer, OPL3 identity/bank status/reset PASS\n",
           g_tsc_per_ms ? "TSC" : "no-TSC", pm ? "PM32" : "V86", worker);
    perf_switch(0); destroy(v, true); empty();
}
static void test_opl_waits(void)
{
    const char *names[] = {"port reads", "PIT polling", "INT8", "BIOS 1Ah",
        "BIOS 15h/86h", "INT28 idle", "HLT", "descheduled"};
    const uint16_t ports[] = {0x388, 0x228, 0x220};
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    bool sleep_clock = sleep_tsc_clock;
    unsigned failures = 0;
    perf_switch(0); sleep_tsc_clock = true;
    for (unsigned calibrated = 0; calibrated < 2; calibrated++) {
        g_tsc_per_ms = calibrated ? 1000000 : 0;
        sleep_tsc_clock = calibrated != 0;
        for (unsigned pm = 0; pm < 2; pm++) for (unsigned alias = 0; alias < ARRAY_SIZE(ports); alias++)
        for (unsigned burst = 0; burst < 2; burst++) for (unsigned wait = 0; wait < ARRAY_SIZE(names); wait++) {
            if (!calibrated && wait != OPL_PROBE_READS && wait != OPL_PROBE_BIOS_WAIT &&
                wait != OPL_PROBE_IDLE && wait != OPL_PROBE_HLT) continue;
            struct dosvm *v = fx27_vm(pm);
            v->started = true; v->ticks = g_ticks;
            perf_switch(v); perf_boundary(v, 2);
            uint16_t port = ports[alias];
            unsigned failed = 0;
            /* Twelve probes cross the former 999-us I/O saturation. */
            for (unsigned trial = 0; trial < 12; trial++) {
                opl_probe_write(v, pm, burst, port, 4, 0x60);
                opl_probe_write(v, pm, burst, port, 4, 0x80);
                uint8_t initial = opl_probe_io(v, pm, burst, port, false, 0);
                CHECK(initial == 0); /* OPL3, including bits 2:1 */
                opl_probe_write(v, pm, burst, port, 2, 0xFF);
                opl_probe_write(v, pm, burst, port, 4, 0x21);
                uint64_t pcm = v->audio.clock, pit = v->pit.us, exec = v->pit.exec_us;
                opl_probe_wait(v, pm, burst, port, wait);
                uint8_t final = opl_probe_io(v, pm, burst, port, false, 0);
                if ((final & 0xE0) != 0xC0) failed++;
                if (wait == OPL_PROBE_READS || wait == OPL_PROBE_DESCHEDULE) CHECK(v->audio.clock == pcm);
                /* fx-duke-t23: descheduled time runs the PIT (wall time),
                 * not the VM's own clock (the 1 us status read only). */
                if (wait == OPL_PROBE_DESCHEDULE) CHECK(v->pit.exec_us == exec + 1 && v->pit.us > pit + 1);
            }
            printf("fx-wackyopl %s %s port=%03x %s wait=%s: failed=%u/12 %s\n",
                   calibrated ? "TSC" : "no-TSC", pm ? "PM32" : "V86", port,
                   burst ? "burst" : "scalar", names[wait], failed, failed ? "FAIL" : "PASS");
            fflush(stdout);
            failures += failed;
            perf_switch(0); destroy(v, true); empty();
        }
        for (unsigned pm = 0; pm < 2; pm++) for (unsigned worker = 0; worker < 2; worker++)
            test_opl_suspend_status(pm, worker);
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp; sleep_tsc_clock = sleep_clock;
    printf("fx-wackyopl failed detections=%u\n", failures);
    fflush(stdout);
    CHECK(!failures);
}
