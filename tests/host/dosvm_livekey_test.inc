/* fx-acc19 round 3: live input must keep its release timing. Independent
 * application model of Duke II's table-triggered dialog and raw last-scan
 * wait (original binary analysis in docs/validation/fx-acc19.md). No game
 * bytes, title detection or measured drawing-time claim. Keyboard, PIC,
 * reflection, port I/O and IRET use production paths in all six routes.
 * SPDX-License-Identifier: GPL-2.0-only */
static void test_livekey(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000;
    static const unsigned presses[] = {50000, 100000, 200000, 300000};
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 6; mode++)
    for (unsigned p = 0; p < ARRAY_SIZE(presses); p++) {
        struct keyhold_guest unused;
        struct dosvm *v = keyhold_vm(mode, &unused);
        v->started = true; v->ticks = g_ticks;
        perf_switch(v);
        uint8_t got[32] = {0}; unsigned at = 0;
        /* The game samples Q down, then draws a dialog while other host
         * work takes 3/4 of the press interval. Guest device time is less
         * than the catch-up floor even for a physical 300 ms press. */
        CHECK(dosvm_kbd_event(v, 0x10, 1));
        step(v, 0x20, 0); at += kbdloss_take(v, mode, 0, got, at);
        CHECK(at == 1 && got[0] == 0x10);
        timer_cpu(v, presses[p] / 4);
        g_ticks += presses[p] / 1000;
        CHECK(dosvm_kbd_event(v, 0x10, 0));
        timer_cpu(v, 1000); /* finish drawing, then enter the raw-scan wait */
        step(v, 0x20, 0); at += kbdloss_take(v, mode, 0, got, at);
        uint8_t last = got[at - 1];
        bool waiting = last & 0x80; /* a make here would dismiss the dialog */
        if (!waiting) fprintf(stderr, "livekey mode=%u host_press_us=%u guest_us=%llu: dialog consumed triggering scan=%02x\n",
                              mode, presses[p], (unsigned long long)v->pit.us, last);
        CHECK(waiting);
        CHECK(at == 2 && got[1] == 0x90 && !v->kbd.count);
        CHECK(dosvm_kbd_event(v, 0x15, 1));
        step(v, 0x20, 0); at += kbdloss_take(v, mode, 0, got, at);
        CHECK(at == 3 && got[at - 1] == 0x15); /* Y confirms naturally */
        timer_cpu(v, 10); /* application consumes Y after IRQ1 returned */
        CHECK(dosvm_kbd_event(v, 0x15, 0));
        step(v, 0x20, 0); at += kbdloss_take(v, mode, 0, got, at);
        CHECK(at == 4 && got[3] == 0x95);
        /* Fast repeated typing and an E0 key: neither the first release
         * nor the following make may be moved behind a synthetic hold. */
        static const unsigned codes[] = {0x1E, 0x1E, 0x148};
        for (unsigned i = 0; i < ARRAY_SIZE(codes); i++) {
            CHECK(dosvm_kbd_event(v, codes[i], 1));
            unsigned makes = codes[i] & 0x100 ? 2 : 1;
            for (unsigned byte = 0; byte < makes; byte++) {
                step(v, 0x20, 0); CHECK(kbdloss_take(v, mode, 0, got, at)); at++;
            }
            timer_cpu(v, 5000); g_ticks += 50;
            CHECK(dosvm_kbd_event(v, codes[i], 0));
            for (unsigned byte = 0; byte < makes; byte++) {
                step(v, 0x20, 0); CHECK(kbdloss_take(v, mode, 0, got, at)); at++;
            }
        }
        static const uint8_t expected[] = {0x10,0x90,0x15,0x95,0x1E,0x9E,0x1E,0x9E,0xE0,0x48,0xE0,0xC8};
        CHECK(at == sizeof(expected) && !memcmp(got, expected, sizeof(expected)));
        CHECK(!v->kbd.count && !v->kbd.stats.drops && !v->kbd.stats.paced);
        perf_switch(0); destroy(v, true); empty(); cases++;
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp;
    printf("fx-acc19 live keyboard: %u dialog/typing cases, 50-300 ms physical presses, slower guest clock, repeated and extended keys PASS\n", cases);
}
