/* fx-gameport: semantic id-engine detection fixture, no game payload.
 * SPDX-License-Identifier: GPL-2.0-only */
static void test_gameport(void)
{
    test_calibrated_opl_detection();
    for (unsigned pm = 0; pm < 2; pm++) {
        struct dosvm *v = fx27_vm(pm);
        /* IN/OUT + 5000-read countdown, including native arithmetic/Jcc.
         * This independently written fixture counts reads in SI and uses
         * CX for the bound; it is not extracted executable code. */
        const uint8_t code[] = {0xEC, 0xEE, 0xEC, 0x46, 0x84, 0xD8, 0x74, 2, 0xE2, 0xF8, 0x90};
        CHECK(!dosvm_write(v, 0x30000, code, sizeof(code)));
        cur.tf.eip = fx27_code(pm); cur.tf.edx = 0x201;
        cur.tf.ecx = 5000; cur.tf.esi = 0; cur.tf.eax = 0x12340000;
        cur.tf.ebx = 15;
        v->monitor.vif = false; /* the engine measures with virtual CLI */
        unsigned before = v->perf.lean_exits;
        uint64_t ticks = g_ticks, clocks = v->pit.clocks;
        unsigned exits = fx27_run(v, fx27_code(pm) + sizeof(code) - 1, 40000, false);
        CHECK(exits == 5002 && cur.tf.esi == 5000 && !(uint16_t)cur.tf.ecx);
        CHECK(cur.tf.eax == 0x123400FF && !v->monitor.vif);
        CHECK(v->perf.lean_exits == before + exits);
        /* No PIT edge, IRQ delivery or axis transition is needed to finish.
         * Virtual time is independent: reads must not reprogram the PIT. */
        CHECK(g_ticks == ticks && v->pit.clocks == clocks);
        dosvm_pit_advance(v, 20);
        CHECK(device_in(v, 0x201) == 0xFF);
        CHECK(v->pit.clocks == clocks + 20 * 1193182u / 1000u);
        printf("fx-gameport %s: 5000 polls, %u lean exits, virtual PIT independent, absent=FF PASS\n", pm ? "PM32" : "V86", exits);
        /* Registry replacement, width refusal and debug/scheduling gates
         * remain authoritative; no fast path may invent an absent device. */
        CHECK(!dosvm_port_unregister(v->info.key, 0x201));
        CHECK(!dosvm_port_register(v->info.key, 0x201, 0x201, hot_override, 0));
        cur.tf.eip = fx27_code(pm); cur.tf.eax = 0;
        step(v, 13, 0); CHECK((uint8_t)cur.tf.eax == 0x87 && !left);
        unsigned lean = v->perf.lean_exits;
        cur.tf.eip = fx27_code(pm); g_need_resched = true;
        step(v, 13, 0); CHECK(!left && v->perf.lean_exits == lean);
        uint32_t value = 0; int error = 0;
        CHECK(!dosvm_io_hot(v, 0x201, 2, false, &value, &error));
        CHECK(!dosvm_port_unregister(v->info.key, 0x201));
        CHECK(!dosvm_port_register(v->info.key, 0x201, 0x201, dosvm_joystick_port, 0));
        CHECK(dosvm_io(v, 0x201, 2, false, &value) == -V86_EPERM);
        destroy(v, true); empty();
    }
    /* Every PIC command/data byte uses the same model, including OCW3
     * polling's read side effect, ICW reset, rotate and specific EOI. */
    struct dosvm *v = create();
    for (unsigned slave = 0; slave < 2; slave++) {
        for (unsigned data = 0; data < 2; data++) {
            for (unsigned write = 0; write < 2; write++) {
                for (unsigned byte = 0; byte < 256; byte++) {
                    struct v86_pic seed[2];
                    memset(v->monitor.pic, 0, sizeof(v->monitor.pic));
                    v->monitor.pic[0].priority = v->monitor.pic[1].priority = 7;
                    v->monitor.pic[slave].irr = 0xA5;
                    v->monitor.pic[slave].isr = 0x48;
                    v->monitor.pic[slave].poll = byte & 1;
                    memcpy(seed, v->monitor.pic, sizeof(seed));
                    v->pit.owed = 3; v->irq.owed = 0x101;
                    uint16_t port = (slave ? 0xA0 : 0x20) + data;
                    uint32_t a = byte, b = byte; int error;
                    CHECK(!dosvm_io(v, port, 1, write, &a));
                    struct v86_pic expected[2]; memcpy(expected, v->monitor.pic, sizeof(expected));
                    unsigned pit_owed = v->pit.owed, irq_owed = v->irq.owed;
                    memcpy(v->monitor.pic, seed, sizeof(seed));
                    v->pit.owed = 3; v->irq.owed = 0x101;
                    unsigned stats = v->monitor.stats.io[V86_PIC];
                    CHECK(dosvm_io_hot(v, port, 1, write, &b, &error) && !error);
                    CHECK(a == b && !memcmp(expected, v->monitor.pic, sizeof(expected)));
                    CHECK(v->pit.owed == pit_owed && v->irq.owed == irq_owed);
                    CHECK(v->monitor.stats.io[V86_PIC] == stats + 1);
                }
            }
        }
    }
    destroy(v, true); empty();
    puts("fx-gameport PIC: scalar/hot command, data and side effects identical PASS");
}
