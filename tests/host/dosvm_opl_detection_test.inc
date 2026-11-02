/* fx-gameport amendment 4: bounded AdLib detection with calibrated TSC.
 * Synthetic IN instructions, production scalar/burst port retirement.
 * SPDX-License-Identifier: GPL-2.0-only */
static void test_calibrated_opl_detection(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000;
    const uint16_t ports[] = {0x388, SB, SB + 8};
    for (unsigned pm = 0; pm < 2; pm++) for (unsigned alias = 0; alias < ARRAY_SIZE(ports); alias++)
    for (unsigned burst = 0; burst < 2; burst++) {
        struct dosvm *v = fx27_vm(pm);
        perf_switch(v); perf_boundary(v, 2);
        /* Production bursts start at a PIT/VGA access and may then retire
         * OPL reads. Two PIT prefixes keep each block within its budget. */
        uint8_t code[105]; memset(code, 0xEC, sizeof(code));
        code[0] = code[65] = 0xE4; code[1] = code[66] = 0x40;
        code[104] = 0x90;
        CHECK(!dosvm_write(v, 0x30000, code, sizeof(code)));
        uint64_t audio = v->audio.clock, dma = v->audio.sb.units;
        uint64_t us = v->pit.us, clocks = v->pit.clocks;
        uint64_t foreground = v->pit.foreground_cycles;
        unsigned batched = v->perf.batched, exits = 0;
        /* Repeat beyond the legacy 999-us offset's saturation point. */
        for (unsigned trial = 0; trial < 12; trial++) {
            uint16_t port = ports[alias];
            opl_w(v, port, 0, 4, 0x60); opl_w(v, port, 0, 4, 0x80);
            CHECK(!(a_in(v, port) & 0xE0));
            opl_w(v, port, 0, 2, 0xFF); opl_w(v, port, 0, 4, 0x21);
            cur.tf.edx = port; cur.tf.eip = fx27_code(pm);
            while (cur.tf.eip != fx27_code(pm) + 104) {
                CHECK(cur.tf.eip < fx27_code(pm) + 104);
                g_need_resched = !burst;
                step(v, 13, 0); exits++;
                CHECK(!left && v->info.state < DOSVM_STOPPING);
            }
            g_need_resched = false;
            CHECK((cur.tf.eax & 0xE0) == 0xC0);
            CHECK((a_in(v, port) & 0xE0) == 0xC0);
        }
        unsigned expected = burst ? 24u : 1224u;
        if (exits != expected)
            fprintf(stderr, "AdLib pm=%u port=%03x burst=%u exits=%u expected=%u batched=%u\n",
                    pm, ports[alias], burst, exits, expected, v->perf.batched - batched);
        CHECK(exits == expected);
        CHECK(v->perf.batched - batched == 1224u - expected);
        /* fx-exitcost: the helpers' accesses outside an exit reach the PIT
         * at its next sync, as every production reader of PIT state does. */
        dosvm_pit_sync(v);
        CHECK(v->pit.us - us == 1320); /* 110 retired accesses per trial */
        CHECK(v->pit.clocks - clocks == 1320u * DOSVM_PIT_HZ / 1000000u);
        CHECK(v->pit.foreground_cycles == foreground);
        CHECK(v->audio.clock == audio && v->audio.sb.units == dma);
        printf("fx-gameport amendment 4 AdLib %s port=%03x %s: 12 detections, %u exits, 1320 us shared device time, PCM frozen PASS\n",
               pm ? "PM32" : "V86", ports[alias], burst ? "burst" : "scalar", exits);
        perf_switch(0); destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp;
}
