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
    uint64_t calibration = g_tsc_per_ms; g_tsc_per_ms = 0;
    static const unsigned periods[] = {160000, 180000};
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 6; mode++) {
        struct keyhold_guest unused;
        struct dosvm *v = keyhold_vm(mode, &unused);
        for (unsigned p = 0; p < sizeof(periods) / sizeof(periods[0]); p++) {
            unsigned period = periods[p];
            /* Sweep the former slow-poller phases. Input queued off CPU
             * is released before the sampler, with no policy hold. */
            for (unsigned phase = 500; phase <= period; phase += 500) {
                uint8_t last = 0x81; unsigned bytes = 0, seen = 0;
                CHECK(dosvm_kbd_event(v, 1, 1) && dosvm_kbd_event(v, 1, 0));
                /* fx-dukekeys: service the physical make and break before
                 * sampling. A last-scan poller may miss the tap; the VM
                 * must not stretch it or manufacture another make. */
                for (unsigned spin = 0; spin < 4 && v->kbd.count; spin++) {
                    step(v, 0x20, 0);
                    wackyesc_irq(v, mode, &last, &bytes);
                }
                CHECK(bytes == 2 && last == 0x81 && !v->kbd.count);
                pit_advance_us(v, phase);
                step(v, 0x20, 0);
                seen += last == 1;
                CHECK(!seen && bytes == 2 && last == 0x81 && !v->kbd.count);
                cases++;
            }
        }
        CHECK(v->monitor.stats.delivered[1] == 2 * (160000 + 180000) / 500);
        CHECK(!v->kbd.stats.drops && !v->kbd.stats.repeats);
        destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration;
    printf("fx-wackyesc: last-scan race sampler, %u phases at 160/180 ms across six IRQ routes; ordered make/break, no synthetic hold/repeat for slow pollers PASS\n", cases);
}
