/* fx-wackyesc: independent model of the pinned WW.EXE input path. Its IRQ
 * handler saves every raw scan byte (make AND break) in one last-scan byte;
 * the race iteration tests last_scan == 1. See docs/validation/fx-acc18.md
 * for file offsets. No game bytes, addresses or title detection in the VM.
 * The 160/180 ms poll periods below are stress cases, not measured game
 * periods. Production keyboard, PIC and all six IRQ reflection routes.
 * SPDX-License-Identifier: GPL-2.0-only */
static void wackyesc_irq(struct dosvm *v, unsigned mode, uint8_t *last, unsigned *bytes)
{
    if (!dosvm_irq_held(v, 1)) return;
    uint8_t scan = device_in(v, 0x60), ppi = device_in(v, 0x61);
    device_out(v, 0x61, ppi | 0x80); device_out(v, 0x61, ppi);
    device_out(v, 0x20, 0x20);
    *last = scan; (*bytes)++;
    kbdloss_iret(v, mode);
}
static void test_wackyesc(void)
{
    CHECK(DOSVM_KBD_HOLD_US < 250000u); /* no synthetic typematic-sized hold */
    uint64_t calibration = g_tsc_per_ms; g_tsc_per_ms = 0;
    static const unsigned periods[] = {160000, 180000};
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 6; mode++) {
        struct keyhold_guest unused;
        struct dosvm *v = keyhold_vm(mode, &unused);
        for (unsigned p = 0; p < sizeof(periods) / sizeof(periods[0]); p++) {
            unsigned period = periods[p];
            /* Sweep every half-ms phase, including simultaneous break and
             * sample (IRQ delivery happens first). Each press is queued
             * while off CPU; changing only host time must not expire it. */
            for (unsigned phase = 500; phase <= period; phase += 500) {
                uint8_t last = 0x81; unsigned bytes = 0, seen = 0;
                CHECK(dosvm_kbd_event(v, 1, 1) && dosvm_kbd_event(v, 1, 0));
                unsigned next = phase;
                for (unsigned t = 0; t <= 400000; t += 500) {
                    step(v, 0x20, 0);
                    wackyesc_irq(v, mode, &last, &bytes);
                    if (!t) {
                        CHECK(last == 1 && bytes == 1 && v->kbd.hold_until);
                        uint64_t host = g_ticks; g_ticks += 1000;
                        dosvm_kbd_clock(v);
                        CHECK(v->kbd.hold_until && !(device_in(v, 0x64) & 1));
                        g_ticks = host;
                    }
                    if (t == next) { seen += last == 1; next += period; }
                    if (t == 200000) CHECK(bytes == 2 && last == 0x81 && !v->kbd.count);
                    pit_advance_us(v, 500);
                }
                if (!seen) fprintf(stderr, "wackyesc missed Esc: mode=%u period_us=%u phase_us=%u bytes=%u last=%02x\n",
                                   mode, period, phase, bytes, last);
                CHECK(seen && bytes == 2 && last == 0x81 && !v->kbd.count && !v->kbd.hold_until);
                cases++;
            }
        }
        CHECK(v->monitor.stats.delivered[1] == 2 * (160000 + 180000) / 500);
        CHECK(!v->kbd.stats.drops && !v->kbd.stats.repeats);
        destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration;
    printf("fx-wackyesc: last-scan race sampler, %u phases at 160/180 ms across six IRQ routes; ordered make/break, no repeat, off-CPU time excluded PASS\n", cases);
}
