/* fx-duke-t23: T23 Duke3D slow spots (boot 48, identity 982b2c54). The host
 * plays native instructions and time with the T23's measured CPU shares;
 * the PIT/PIC, IRQ 0 delivery, EOI, IRET, OPL ports and the VM clock
 * service are production paths. No game code or QEMU. GPL-2.0-only.
 *
 * Shares per 1 ms of wall time, from the trial's vm_perf_cpu, vm_perf_share
 * and vm_perf_cost rows (docs/validation/fx-duke-t23.md):
 *   typical (n=8)   guest 722 us, monitor 131 us (20 us I/O), off CPU 147 us
 *   spot    (n=60)  guest 662 us, monitor 160 us (51 us I/O), off CPU 178 us
 *   stress          guest 450 us, monitor 300 us, off CPU 250 us
 * The guest's handler runs 30 us of its share (Apogee TS dispatcher plus
 * the MIDI service); each slice also writes one OPL register pair at 388h
 * (ISA cycle credit through dosvm_opl_io). The timer rate is 280 Hz
 * (divisor 4261): about 200 deliveries a second at the trial's 73 % clock,
 * as the trial's perf_cost irq0= rows show (380-417 per 2 s). */
struct duke_share { const char *name; unsigned guest, monitor, io, off; };
static unsigned duke_slice_isr;
static unsigned duke_replay(unsigned mode, const struct duke_share *s, unsigned seconds, uint64_t *pit_us)
{
    struct dosvm *v = dospic_vm(mode);
    v->started = v->info.dos_ready = true; v->ticks = g_ticks;
    device_out(v, 0x43, 0x34);
    device_out(v, 0x40, 4261 & 255); device_out(v, 0x40, 4261 >> 8);
    perf_switch(v);
    uint64_t begin = fake_tsc, wall = g_ticks, pit_begin = v->pit.us;
    unsigned isr = 0, max_owed = 0;
    while (fake_tsc - begin < (uint64_t)seconds * 1000000u) {
        /* Native foreground execution; a held IRQ 0 runs its handler first. */
        unsigned guest = s->guest;
        if (dosvm_irq_held(v, 0)) {
            isr++; timer_cpu(v, duke_slice_isr);
            device_out(v, 0x20, 0x20); dospic_iret(v, mode);
            guest = guest > duke_slice_isr ? guest - duke_slice_isr : 0;
        }
        timer_cpu(v, guest);
        /* One OPL register write (index, data): trapped I/O, 1 us ISA
         * credit each, the rest of the I/O share in the monitor. */
        opl_w(v, 0x388, 0, 0xB0, 0x20);
        perf_boundary(v, 2); fake_tsc += s->io;
        /* Monitor work of the other exits: host timer IRQ, PM INT/flag
         * exits, mode switches. Not I/O, not guest execution. */
        fake_tsc += s->monitor - s->io;
        step(v, 0x20, 0); /* a host timer exit: the IRQ injection tail */
        /* Other tasks run: audio refill, desktop, services. The VM clock
         * service samples the VM while it is off CPU. */
        perf_switch(0); fake_tsc += s->off;
        uint64_t next = wall + (fake_tsc - begin) / 1000;
        if (next > g_ticks) { g_ticks = next; host_clock_tick(); }
        perf_switch(v); step(v, 0x20, 0);
        unsigned owed = v->pit.owed + !!(v->monitor.pic[0].irr & 1);
        if (owed > max_owed) max_owed = owed;
        CHECK(v->info.state < DOSVM_STOPPING);
    }
    CHECK(max_owed <= DOSVM_PIT_OWED_MAX && !v->pit.lost_edges);
    *pit_us = v->pit.us - pit_begin;
    if (dosvm_irq_held(v, 0)) { device_out(v, 0x20, 0x20); dospic_iret(v, mode); }
    perf_switch(0); destroy(v, true); empty();
    return isr;
}
static void test_duke_t23(void)
{
    static const struct duke_share shares[] = {
        {"typical", 722, 131, 20, 147},
        {"spot", 662, 160, 51, 178},
        {"stress", 450, 300, 60, 250},
    };
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000; duke_slice_isr = 30;
    /* 280.02 Hz for 5 s: 1400 programmed edges. */
    const unsigned seconds = 5, programmed = (unsigned)((uint64_t)DOSVM_PIT_HZ * seconds / 4261u);
    for (unsigned mode = 0; mode < 6; mode += 2) for (unsigned i = 0; i < ARRAY_SIZE(shares); i++) {
        uint64_t pit_us = 0;
        unsigned isr = duke_replay(mode, &shares[i], seconds, &pit_us);
        unsigned permille = (unsigned)(isr * 1000ull / programmed);
        unsigned clock = (unsigned)(pit_us * 1000ull / (seconds * 1000000ull));
        printf("fx-duke-t23 replay mode=%u share=%s guest=%u monitor=%u off=%u: IRQ0=%u of %u (%u permille) oscillator=%u permille of wall\n",
               mode, shares[i].name, shares[i].guest, shares[i].monitor, shares[i].off,
               isr, programmed, permille, clock);
        fflush(stdout);
        /* The guest clock follows wall time while the VM gets CPU: no more
         * than one period behind, never ahead by more than the ISA credit. */
        if (getenv("CIUKI_VM_DUKET23_MEASURE")) continue; /* print only (old-code comparison) */
        CHECK(clock >= 998 && clock <= 1002);
        CHECK(isr + 2 >= programmed && isr <= programmed + 1);
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp;
}
