/* fx-irq0poll: independent 560 Hz ISR/polling probe. The host plays native
 * instructions and time; port decoding, PIT/PIC, reflection, EOI and IRET
 * are production paths. No game code or QEMU. GPL-2.0-only. */
static struct dosvm *irq0poll_vm;
static uint16_t irq0poll_port;
static bool irq0poll_charged;
static uint64_t irq0poll_clock(void)
{
    /* One 45 us monitor interval per polling trap, independent of how many
     * clocks its decoder/handler reads. Native loop work costs 5 us. */
    if (irq0poll_vm->perf.phase == 2 && irq0poll_vm->perf.trap_active &&
        irq0poll_vm->perf.io_valid && irq0poll_vm->perf.io_port == irq0poll_port &&
        !irq0poll_charged) {
        fake_tsc += 45; irq0poll_charged = true;
    }
    return fake_tsc;
}
static void irq0poll_native(unsigned mode)
{
    struct dosvm *v = dospic_vm(mode);
    v->started = v->info.dos_ready = true; v->ticks = g_ticks;
    device_out(v, 0x43, 0x34);
    device_out(v, 0x40, 2131 & 255); device_out(v, 0x40, 2131 >> 8);
    perf_switch(v);
    uint64_t begin = fake_tsc, wall = g_ticks;
    unsigned isr_count = 0;
    while (fake_tsc - begin < 1000000) {
        timer_cpu(v, 100); step(v, 0x20, 0);
        if (dosvm_irq_held(v, 0)) {
            isr_count++; timer_cpu(v, 20);
            device_out(v, 0x20, 0x20); dospic_iret(v, mode);
        }
        uint64_t next = wall + (fake_tsc - begin) / 1000;
        if (next > g_ticks) { g_ticks = next; host_clock_tick(); }
    }
    CHECK(isr_count >= 558 && isr_count <= 562 && !v->pit.lost_edges);
    printf("fx-irq0poll native control mode=%u: ISR=%u model_us=%llu PASS\n",
           mode, isr_count, (unsigned long long)(fake_tsc - begin));
    perf_switch(0); destroy(v, true); empty();
}
static unsigned irq0poll_burst_reads;
static int irq0poll_burst_port(struct dosvm *v, uint16_t port, unsigned width,
                             bool write, uint32_t *value, void *arg)
{
    /* Only time/transport is replaced; preserve the real gameport model. */
    fake_tsc += 45; irq0poll_burst_reads++;
    return dosvm_joystick_port(v, port, width, write, value, arg);
}
static void irq0poll_burst(unsigned mode)
{
    struct dosvm *v = dospic_vm(mode);
    v->started = v->info.dos_ready = true; v->ticks = g_ticks;
    /* Match a running PM client's settled CLI discovery, as fx27_vm does:
     * startup's optional decode single-step intentionally forbids bursts. */
    if (mode) {
        /* A 32-bit DPMI entry still starts with a 16-bit CS. Select an
         * explicit 32-bit code descriptor for the MOV EDX encoding below. */
        client_desc(v, 900, 0, UINT32_MAX, 0xFA, 0x40);
        cur.tf.cs = DPMI_SEL(900); cur.tf.eip = 0x30000;
        v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0;
    }
    device_out(v, 0x43, 0x34);
    device_out(v, 0x40, 2131 & 255); device_out(v, 0x40, 2131 >> 8);
    CHECK(!dosvm_port_unregister(v->info.key, 0x201));
    CHECK(!dosvm_port_register(v->info.key, 0x201, 0x201, irq0poll_burst_port, 0));
    /* A PIT latch starts the production burst, followed by 64 INs. The
     * 560 Hz deadline falls inside it, after about 40 gameport accesses. */
    uint8_t code[72] = {0xE6, 0x43, 0xBA, 0x01, 0x02};
    unsigned at = mode ? 7 : 5;
    for (unsigned i = 0; i < 64; i++) code[at++] = 0xEC;
    code[at++] = 0x90;
    cur.tf.eax = 0; irq0poll_burst_reads = 0; perf_switch(v);
    exec(v, code, at, 13, 0);
    if (irq0poll_burst_reads < 39 || irq0poll_burst_reads > 41)
        fprintf(stderr, "irq0poll burst mode=%u reads=%u delivered=%u batched=%u us=%llu eip=%08x\n",
                mode, irq0poll_burst_reads, v->monitor.stats.delivered[0], v->perf.batched,
                (unsigned long long)v->pit.us, cur.tf.eip);
    CHECK(irq0poll_burst_reads >= 39 && irq0poll_burst_reads <= 41);
    CHECK(v->monitor.stats.delivered[0] == 1 && dosvm_irq_held(v, 0));
    CHECK(!v->pit.lost_edges && v->pit.owed < DOSVM_PIT_OWED_MAX);
    printf("fx-irq0poll burst mode=%u: IRQ0 interrupts 64-cycle burst after %u INs PASS\n",
           mode, irq0poll_burst_reads);
    fflush(stdout);
    device_out(v, 0x20, 0x20); dospic_iret(v, mode);
    perf_switch(0); destroy(v, true); empty();
}
static void test_irq0poll(void)
{
    static const uint16_t ports[] = {0x60, 0x3DA, 0x64, 0x61, 0x201, 0x388, SB + 0xC, SB + 0xE};
    const char *filter = getenv("CIUKI_VM_IRQ0POLL_PORT");
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    uint64_t (*saved_clock)(void) = tsc_clock_hook;
    perf_switch(0); g_tsc_per_ms = 1000;
    for (unsigned mode = 0; mode < 6; mode++) irq0poll_native(mode);
    irq0poll_burst(0); irq0poll_burst(2);
    /* Divisor 2131 gives 559.92 Hz. The ISR increments an independent
     * counter, spends 20 us executing, then issues EOI and returns. */
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned p = 0; p < ARRAY_SIZE(ports); p++) {
        if (filter && ports[p] != strtoul(filter, 0, 0)) continue;
        struct dosvm *v = dospic_vm(mode);
        v->started = v->info.dos_ready = true; v->ticks = g_ticks;
        device_out(v, 0x43, 0x34);
        device_out(v, 0x40, 2131 & 255); device_out(v, 0x40, 2131 >> 8);
        irq0poll_vm = v; irq0poll_port = ports[p]; irq0poll_charged = true;
        perf_switch(v); tsc_clock_hook = irq0poll_clock;
        uint64_t begin = fake_tsc, wall = g_ticks, isa_us = 0;
        unsigned isr_count = 0, polls = 0, max_pending = 0;
        while (fake_tsc - begin + isa_us < 1000000) {
            timer_cpu(v, 5); /* native loop's arithmetic/branch instructions */
            const uint8_t in[] = {0xEC, 0x90}; /* IN AL,DX; loop body */
            cur.tf.edx = ports[p]; irq0poll_charged = false;
            exec(v, in, sizeof(in), 13, 0); polls++;
            if (!irq0poll_charged || v->info.state >= DOSVM_STOPPING)
                fprintf(stderr, "irq0poll mode=%u port=%04x poll=%u charged=%u left=%u state=%u pc=%04x:%08x delivered=%u\n",
                        mode, ports[p], polls, irq0poll_charged, left, v->info.state,
                        cur.tf.cs, cur.tf.eip, v->monitor.stats.delivered[0]);
            /* Reflected PM IRQs legitimately leave/re-enter through the
             * worker when their frame changes to V86. */
            CHECK(irq0poll_charged && v->info.state < DOSVM_STOPPING);
            if (ports[p] == 0x388) isa_us++; /* existing modelled OPL access */
            if (dosvm_irq_held(v, 0)) {
                isr_count++;
                timer_cpu(v, 20);
                device_out(v, 0x20, 0x20); dospic_iret(v, mode);
            }
            unsigned pending = v->pit.owed + !!(v->monitor.pic[0].irr & 1);
            if (pending > max_pending) max_pending = pending;
            CHECK(pending <= DOSVM_PIT_OWED_MAX && !(v->irq.owed & 1));
            uint64_t next = wall + (fake_tsc - begin) / 1000;
            if (next > g_ticks) { g_ticks = next; host_clock_tick(); }
        }
        tsc_clock_hook = saved_clock;
        printf("fx-irq0poll mode=%u port=%04x: ISR=%u polls=%u model_us=%llu PIT_us=%llu lost=%llu pending_max=%u lean=%u\n",
               mode, ports[p], isr_count, polls, (unsigned long long)(fake_tsc - begin + isa_us),
               (unsigned long long)v->pit.us, (unsigned long long)v->pit.lost_edges,
               max_pending, v->perf.lean_exits);
        fflush(stdout);
        CHECK(isr_count >= 558 && isr_count <= 562);
        CHECK(v->monitor.stats.delivered[0] == isr_count && !v->pit.lost_edges);
        CHECK(max_pending < DOSVM_PIT_OWED_MAX);
        perf_switch(0); destroy(v, true); empty();
    }
    irq0poll_vm = 0; g_tsc_per_ms = calibration; fake_tsc = stamp;
}
/* fx-dosvm-beta1: Commander Keen 4's world map polls the mouse through
 * INT 33h (AX=0003h) while id's sound code runs IRQ 0 at 560 Hz. Each call
 * costs three monitor traps: the INT 33h reflection, the ROM stub's INT FEh
 * service and its IRET; 25 us each here, with 12 us of native loop work
 * between calls (the Beta trace: rm_int ~30,500 exits, ~0.76 s per 2 s).
 * Reflection, the mouse service, PIT/PIC, EOI and IRET are production code.
 * Before the fix the PIT saw only the native work: about 80 IRQ 0 per s. */
static struct dosvm *irq0int_vm;
static bool irq0int_charged;
static uint64_t irq0int_clock(void)
{
    if (irq0int_vm->perf.phase == 2 && irq0int_vm->perf.trap_active && !irq0int_charged) {
        fake_tsc += 25; irq0int_charged = true;
    }
    return fake_tsc;
}
static unsigned irq0int_service(struct dosvm *v, unsigned mode)
{
    if (!dosvm_irq_held(v, 0)) return 0;
    irq0int_charged = true;   /* the ISR body is modeled below */
    timer_cpu(v, 20);
    device_out(v, 0x20, 0x20); dospic_iret(v, mode);
    return 1;
}
static void irq0int_step(struct dosvm *v) { irq0int_charged = false; step(v, 13, 0); }
static void test_irq0int(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    uint64_t (*saved_clock)(void) = tsc_clock_hook;
    perf_switch(0); g_tsc_per_ms = 1000;
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dospic_vm(mode);
        v->started = v->info.dos_ready = true; v->ticks = g_ticks;
        device_out(v, 0x43, 0x34);
        device_out(v, 0x40, 2131 & 255); device_out(v, 0x40, 2131 >> 8);
        irq0int_vm = v; irq0int_charged = true;
        perf_switch(v); tsc_clock_hook = irq0int_clock;
        uint64_t begin = fake_tsc, wall = g_ticks;
        unsigned isr_count = 0, calls = 0, max_pending = 0;
        unsigned before = v->perf.vector[0][0x33].count;
        while (fake_tsc - begin < 1000000) {
            timer_cpu(v, 12); /* the loop's own instructions */
            cur.tf.eax = (cur.tf.eax & 0xFFFF0000u) | 0x0003;
            bool from_pm = in_pm();
            irq0int_charged = false;
            if (from_pm) pm_int(v, 0x33); else v86_int(v, 0x33);
            /* The monitor's unhooked PM mouse query now returns directly.
             * Service an IRQ exposed at that boundary before deciding
             * whether there is still a real-mode reflection to retire. */
            isr_count += irq0int_service(v, mode);
            if (!from_pm || !in_pm()) {
                CHECK(cur.tf.cs == 0xF000 && cur.tf.eip == 0x330);
                irq0int_step(v);                        /* INT FEh: mouse service */
                isr_count += irq0int_service(v, mode);
                CHECK(cur.tf.cs == 0xF000 && cur.tf.eip == 0x332);
                irq0int_step(v);                        /* the stub's IRET */
                isr_count += irq0int_service(v, mode);
                if (from_pm) {
                    if (in_pm() || cur.tf.cs != 0xF000 || cur.tf.eip != DPMI_RM_RETURN)
                        fprintf(stderr, "irq0int mode=%u pc=%04x:%08x pm=%u depth=%u held=%u\n", mode,
                                cur.tf.cs, cur.tf.eip, in_pm(), v->dpmi.depth, dosvm_irq_held(v, 0));
                    CHECK(!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == DPMI_RM_RETURN);
                    irq0int_step(v);
                    isr_count += irq0int_service(v, mode);
                    CHECK(in_pm());
                }
            }
            CHECK(v->info.state < DOSVM_STOPPING);
            calls++;
            unsigned pending = v->pit.owed + !!(v->monitor.pic[0].irr & 1);
            if (pending > max_pending) max_pending = pending;
            uint64_t next = wall + (fake_tsc - begin) / 1000;
            if (next > g_ticks) { g_ticks = next; host_clock_tick(); }
        }
        tsc_clock_hook = saved_clock;
        printf("fx-dosvm-beta1 INT33 AX=0003h mode=%u: ISR=%u calls=%u model_us=%llu PIT_us=%llu lost=%llu pending_max=%u\n",
               mode, isr_count, calls, (unsigned long long)(fake_tsc - begin), (unsigned long long)v->pit.us,
               (unsigned long long)v->pit.lost_edges, max_pending);
        fflush(stdout);
        CHECK(isr_count >= 558 && isr_count <= 562);
        CHECK(v->monitor.stats.delivered[0] == isr_count && !v->pit.lost_edges && max_pending <= DOSVM_PIT_OWED_MAX);
        CHECK(v->perf.vector[0][0x33].count - before == calls || v->perf.vector[2][0x33].count);
        /* The two-second serial window's perf_cost row names its hottest
         * software interrupt, with the IRQ 0 deliveries of the same window. */
        unsigned hot = perf_hot_records;
        v->perf.serial.tick = g_ticks - DOSVM_SERIAL_INTERVAL; perf_serial_report(v);
        if (perf_hot_records != hot + 1 || !strstr(perf_hot_record, " path=") || !strstr(perf_hot_record, " calls="))
            fprintf(stderr, "irq0int mode=%u hot=%u record=%s\n", mode, perf_hot_records - hot, perf_hot_record);
        CHECK(perf_hot_records == hot + 1 && strstr(perf_hot_record, "[dosvm] perf_cost vm=") && strstr(perf_hot_record, " path="));
        char irq0[32]; snprintf(irq0, sizeof(irq0), " irq0=%u", isr_count);
        CHECK(strstr(perf_hot_record, irq0));
        /* The model charges each trap before the vector's own stamps, so
         * ranking falls to the lowest id: in plain V86 the INT 33h call
         * (DPMI modes also made the 1687h entry call, INT 2Fh). */
        if (!mode) {
            char calls_text[48]; snprintf(calls_text, sizeof(calls_text), "path=int vector=33 ax=0003 calls=%u ", calls);
            CHECK(strstr(perf_hot_record, calls_text)); printf("%s\n", perf_hot_record);
        }
        perf_switch(0); destroy(v, true); empty();
    }
    irq0int_vm = 0; g_tsc_per_ms = calibration; fake_tsc = stamp;
}
