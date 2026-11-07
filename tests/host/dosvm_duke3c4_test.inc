/* fx-img25-a: physical indexed word OUTs, compared with the existing
 * lean/ordinary transport on the independent S3 bus.
 * SPDX-License-Identifier: GPL-2.0-only */
static unsigned duke3c4_bytes, duke3c4_interrupt;
static uint16_t duke3c4_ports[2];
static uint8_t duke3c4_data[2];
static void duke3c4_out(void *arg, uint16_t port, uint8_t byte)
{
    CHECK(!(cpu_flags & V86_IF));
    if (duke3c4_bytes < 2) {
        duke3c4_ports[duke3c4_bytes] = port;
        duke3c4_data[duke3c4_bytes] = byte;
    }
    duke3c4_bytes++;
    fs_out(arg, port, byte);
    if (duke3c4_bytes == 2 && duke3c4_interrupt == 1) g_need_resched = true;
    if (duke3c4_bytes == 2 && duke3c4_interrupt == 2)
        CHECK(dosvm_irq_raise(dosvm_key(fullscreen_owner), 1));
}
/* mode: V86, PM16, PM32. Code has a nonzero segment base in every case. */
static struct dosvm *duke3c4_vm(unsigned mode)
{
    window_fixtures();
    struct dosvm *v = fx27_vm(mode != 0);
    if (mode) {
        dpmi_desc_set(v->dpmi.ldt[900], 0x30000, 0xFFFF, 0xFA, mode == 2 ? 0x40 : 0);
        cur.tf.cs = DPMI_SEL(900);
    }
    cur.tf.eip = 0; cur.tf.eflags &= ~V86_TF;
    v->owner_pid = 10; fs_expected_owner = v;
    CHECK(dosvm_input_focus(dosvm_key(v), true));
    /* fx-t30-dosvga: the trapped word route exists only in the filtered
     * profile (a native provider's lease); a direct owner never exits. */
    fs_native = true;
    dosvga_bus_reset(6); v->fullscreen_parked = true;
    CHECK(!dosvm_fullscreen_enter(dosvm_key(v)));
    v->fullscreen_parked = false; /* the guest resumed after the entry worker */
    dosvm_fullscreen_switch(v->task);
    CHECK(dosvm_fullscreen_vga_lease(v));
    dosvga_owner_out(v, 0x3C4, 1, 2); /* learn the validated VGA port hint */
    hardware.out = duke3c4_out; duke3c4_interrupt = duke3c4_bytes = 0;
    const uint8_t code[] = {0xEF, 0x90, 0x66, 0xEF, 0x90, 0xEE, 0x90, 0xF3, 0xEF};
    CHECK(!dosvm_write(v, 0x30000, code, sizeof(code)));
    return v;
}
static void duke3c4_done(struct dosvm *v)
{
    hardware.out = fs_out;
    CHECK(!dosvm_fullscreen_leave(dosvm_key(v), false));
    fs_port_in = 0; fs_port_out = 0; fs_native = false;
    destroy(v, true); empty(); fs_expected_owner = 0;
}
static void duke3c4_word(unsigned mode, uint16_t port, uint32_t value)
{
    cur.tf.eip = mode == 2 ? 2 : 0;
    cur.tf.edx = 0xABCD0000u | port; cur.tf.eax = 0xBEEF0000u | value;
    duke3c4_bytes = 0;
}
static void test_duke3c4_words(void)
{
    static cvga_state before, expected;
    static __typeof__(dosvga_bus) bus_before, bus_expected;
    static uint8_t bitmap_before[sizeof(fs_bitmap)], bitmap_expected[sizeof(fs_bitmap)];
    const uint16_t ports[] = {0x3C4, 0x3CE};
    const uint8_t data[] = {0, 0x5A, 0xFF};
    for (unsigned mode = 0; mode < 3; mode++) {
        struct dosvm *v = duke3c4_vm(mode);
        for (unsigned p = 0; p < ARRAY_SIZE(ports); p++)
        for (unsigned index = 0; index < 256; index++)
        for (unsigned d = 0; d < ARRAY_SIZE(data); d++) {
            bool standard = index < (p ? 9u : 5u);
            /* Start with extension-selected data ports closed. A standard
             * word must reopen the right data port, even with an old
             * shadow index which differs from the adapter's index. */
            dosvga_owner_out(v, ports[p], 1, 0xF2);
            before = v->vga; bus_before = dosvga_bus;
            memcpy(bitmap_before, fs_bitmap, sizeof(fs_bitmap));
            duke3c4_word(mode, ports[p], (data[d] << 8) | index);
            struct v86_frame initial = cur;
            unsigned fast0 = v->perf.fast_exits;
            step(v, 13, 0);
            CHECK(!left && duke3c4_bytes == (standard ? 2u : 0u));
            struct v86_frame frame_expected = cur;
            expected = v->vga; bus_expected = dosvga_bus;
            memcpy(bitmap_expected, fs_bitmap, sizeof(fs_bitmap));
            v->vga = before; dosvga_bus = bus_before;
            memcpy(fs_bitmap, bitmap_before, sizeof(fs_bitmap));
            cur = initial; duke3c4_bytes = 0;
            CHECK(perfdos_fast(v, 0) == standard && !v->fast_retired);
            if (!standard) {
                CHECK(!memcmp(&cur, &initial, sizeof(cur)) && !memcmp(&before, &v->vga, sizeof(before)));
                CHECK(!duke3c4_bytes && !memcmp(&bus_before, &dosvga_bus, sizeof(dosvga_bus)));
                CHECK(!memcmp(bitmap_before, fs_bitmap, sizeof(fs_bitmap)));
                step(v, 13, 0); /* the existing extension filter */
            }
            CHECK(!left && !memcmp(&cur, &frame_expected, sizeof(cur)));
            CHECK(!memcmp(&expected, &v->vga, sizeof(expected)));
            CHECK(!memcmp(&bus_expected, &dosvga_bus, sizeof(dosvga_bus)));
            CHECK(!memcmp(bitmap_expected, fs_bitmap, sizeof(fs_bitmap)));
            CHECK(v->perf.fast_exits == fast0 + standard);
            CHECK(dosvga_denied_port(0x3C4) && dosvga_denied_port(0x3CE));
            CHECK(duke3c4_bytes == (standard ? 2u : 0u));
            if (standard) {
                CHECK(duke3c4_ports[0] == ports[p] && duke3c4_ports[1] == ports[p] + 1);
                CHECK(duke3c4_data[0] == index && duke3c4_data[1] == data[d]);
            }
        }
        duke3c4_done(v);
    }
    puts("PASS fx-img25-a duke3c4: V86/PM16/PM32, both index ports, all 256 indexes and three data patterns equal ordinary frames/shadow/bus/IOPB; standard pairs use trap entry, extensions stay filtered, ordered bytes with IF clear");
}
static void duke3c4_refused(struct dosvm *v)
{
    static cvga_state saved;
    static uint8_t bitmap[sizeof(fs_bitmap)];
    saved = v->vga;
    __typeof__(dosvga_bus) bus = dosvga_bus;
    memcpy(bitmap, fs_bitmap, sizeof(bitmap));
    struct v86_frame frame = cur;
    unsigned fast = v->perf.fast_exits;
    duke3c4_bytes = 0;
    CHECK(!perfdos_fast(v, 0) && !v->fast_retired && !duke3c4_bytes);
    CHECK(!memcmp(&frame, &cur, sizeof(cur)) && !memcmp(&saved, &v->vga, sizeof(saved)));
    CHECK(!memcmp(&bus, &dosvga_bus, sizeof(bus)) && !memcmp(bitmap, fs_bitmap, sizeof(bitmap)));
    CHECK(v->perf.fast_exits == fast);
}
static void test_duke3c4_guards(void)
{
    for (unsigned mode = 0; mode < 3; mode++) {
        struct dosvm *v = duke3c4_vm(mode);
        duke3c4_word(mode, 0x3C4, 0x0802);
        bool *guards[] = {&fullscreen_return, &fullscreen_revoked, &fullscreen_power,
            &fullscreen_busy, &fullscreen_linear, &v->fullscreen_hold, &v->fullscreen_parked,
            &v->fullscreen_suspended, &v->fullscreen_model, &v->network_attached, &v->launch_exec};
        for (unsigned i = 0; i < ARRAY_SIZE(guards); i++) {
            CHECK(!*guards[i]); *guards[i] = true;
            duke3c4_refused(v); *guards[i] = false;
        }
        g_need_resched = true; duke3c4_refused(v); g_need_resched = false;
        cur.tf.eflags |= V86_TF; duke3c4_refused(v); cur.tf.eflags &= ~V86_TF;
        if (mode) {
            v->dpmi.shadow = true; duke3c4_refused(v); v->dpmi.shadow = false;
            v->dpmi.dr7 = 1; duke3c4_refused(v); v->dpmi.dr7 = 0;
        } else {
            v->monitor.shadow = true; duke3c4_refused(v); v->monitor.shadow = false;
        }
        v->vbe_mode = 0x101; duke3c4_refused(v); v->vbe_mode = 0;
        v->idle.depth = 1; duke3c4_refused(v); v->idle.depth = 0;
        v->info.dos_ready = false; duke3c4_refused(v); v->info.dos_ready = true;
        unsigned state = v->info.state;
        v->info.state = DOSVM_STOPPING; duke3c4_refused(v); v->info.state = state;
        fullscreen_owner = 0; duke3c4_refused(v); fullscreen_owner = v;
        /* Another current task must not pass the physical select gate. */
        CHECK(g_current == &caller && !dosvm_vga_select_ok(v, 0x3C4, 2, 0x0802));
        unsigned hint = v->port_hint[2];
        __typeof__(v->ports[hint]) saved = v->ports[hint];
        v->ports[hint].handler = vga_replacement_port;
        duke3c4_refused(v); v->ports[hint] = saved;
        CHECK(!dosvm_port_unregister(v->info.key, 0x3BF));
        duke3c4_refused(v);
        CHECK(!dosvm_port_register(v->info.key, saved.first, saved.last, saved.handler, saved.arg));
        /* Byte writes, OUTD, REP and repeated operand prefixes keep their
         * existing decoder/filter route. */
        cur.tf.eip = 5; duke3c4_refused(v);
        cur.tf.eip = mode == 2 ? 0 : 2; duke3c4_refused(v);
        cur.tf.eip = 7; duke3c4_refused(v);
        const uint8_t repeated[] = {0x66, 0x66, 0xEF};
        CHECK(!dosvm_write(v, 0x30010, repeated, sizeof(repeated)));
        cur.tf.eip = 0x10; duke3c4_refused(v);
        /* A word starting at the DATA port includes an unrelated port. */
        duke3c4_word(mode, 0x3C5, 0x0802); duke3c4_refused(v);
        duke3c4_word(mode, 0x3CF, 0x0804); duke3c4_refused(v);
        duke3c4_done(v);
    }
    puts("PASS fx-img25-a duke3c4 guards: display transitions, power, VBE, ownership, stale/replaced/unregistered port, TF/shadows/debug, scheduling, network, idle/launch/stop and unsupported encodings refuse unchanged");
}
static void test_duke3c4_tails(void)
{
    for (unsigned mode = 0; mode < 3; mode++) for (unsigned kind = 1; kind <= 2; kind++) {
        struct v86_frame expected = {0};
        bool expected_left = false, expected_pm = false;
        for (unsigned entry = 0; entry < 2; entry++) {
            struct dosvm *v = duke3c4_vm(mode);
            duke3c4_word(mode, 0x3C4, 0x0802);
            v->monitor.pic[0].imr = 0xFD;
            unsigned irqs = v->monitor.stats.delivered[1], fast = v->perf.fast_exits;
            duke3c4_interrupt = kind;
            if (entry) {
                CHECK(!perfdos_fast(v, 0) && v->fast_retired && duke3c4_bytes == 2);
                CHECK(cur.tf.eip == (mode == 2 ? 4u : 1u) && dosvga_bus.seq[2] == 8);
                CHECK(v->fast_port == 0x3C4 && v->fast_cause == DOSVM_COST_VGA_IO);
                duke3c4_interrupt = 0;
            }
            step(v, 13, 0); duke3c4_interrupt = 0;
            CHECK(!v->fast_retired && duke3c4_bytes == 2 && v->perf.fast_exits == fast);
            CHECK(v->info.state < DOSVM_STOPPING && v->monitor.stats.delivered[1] == irqs + (kind == 2));
            if (!entry) { expected = cur; expected_left = left; expected_pm = v->frame_pm; }
            else CHECK(!memcmp(&cur, &expected, sizeof(cur)) && left == expected_left && v->frame_pm == expected_pm);
            g_need_resched = false;
            duke3c4_done(v);
        }
    }
    puts("PASS fx-img25-a duke3c4 tails: IRQ/reschedule raised during the word retires exactly two bytes, then runs the ordinary tail once (V86/PM16/PM32)");
}
static void test_duke3c4_capture(void)
{
    for (unsigned mode = 0; mode < 3; mode++) {
        struct dosvm *v = duke3c4_vm(mode);
        struct dosvm_key key = dosvm_key(v);
        duke3c4_word(mode, 0x3C4, 0x0802); CHECK(perfdos_fast(v, 0));
        duke3c4_word(mode, 0x3CE, 0x0204); CHECK(perfdos_fast(v, 0));
        dosvga_bus_out(0x3C5, 0x0D); dosvga_bus_out(0x3CF, 3);
        CHECK(v->vga.seq[2] != 0x0D && v->vga.gc[4] != 3);
        hardware.out = fs_out;
        int10(v, 0x0F00, 0, 0, 0);
        CHECK(v->vga.seq[2] == 0x0D && v->vga.gc[4] == 3 && dosvga_bus.si == 2 && dosvga_bus.gi == 4);
        /* An extension word still closes the data port and cannot unlock
         * the S3 registers or alias SR00/02 or GR04. Retain the full
         * extension index through return and reset/re-entry. */
        dosvga_owner_out(v, 0x3C4, 2, 0x0610);
        dosvga_owner_out(v, 0x3CE, 2, 0x5524);
        CHECK(!dosvga_bus.seq[0x10] && !dosvga_bus.gc[0x24]);
        CHECK(!dosvm_fullscreen_leave(key, false)); dosvga_denied();
        CHECK(v->vga.seq_index == 0x10 && v->vga.gc_index == 0x24);
        dosvga_bus_reset(6); v->fullscreen_parked = true;
        CHECK(!dosvm_fullscreen_enter(key)); v->fullscreen_parked = false;
        dosvm_fullscreen_switch(v->task);
        CHECK(dosvga_denied_port(0x3C5) && dosvga_denied_port(0x3CF));
        CHECK(dosvga_bus.seq[2] == 0x0D && dosvga_bus.gc[4] == 3);
        hardware.out = duke3c4_out;
        duke3c4_word(mode, 0x3C4, 0x0102); CHECK(perfdos_fast(v, 0));
        CHECK(!dosvga_denied_port(0x3C5) && dosvga_denied_port(0x3CF));
        duke3c4_word(mode, 0x3CE, 0x0004); CHECK(perfdos_fast(v, 0));
        CHECK(!dosvga_denied_port(0x3CF) && !dosvga_bus.seq[0x10] && !dosvga_bus.gc[0x24]);
        duke3c4_done(v);
    }
    puts("PASS fx-img25-a duke3c4 capture: word-selected direct data survives BIOS transfer and return/reset/re-entry, extension indexes survive without hardware writes, standard words reopen only their own data port");
}
static void test_duke3c4_successor(void)
{
    for (unsigned mode = 1; mode < 3; mode++) {
        struct dosvm *v = duke3c4_vm(mode);
        uint32_t ip = mode == 2 ? 2 : 0, length = mode == 2 ? 2 : 1;
        dpmi_desc_set(v->dpmi.ldt[900], 0x30000, ip + length - 1, 0xFA, mode == 2 ? 0x40 : 0);
        duke3c4_word(mode, 0x3C4, 0x0402);
        unsigned faults = v->dpmi.stats.faults;
        CHECK(!perfdos_fast(v, 0) && v->fast_retired && duke3c4_bytes == 2);
        CHECK(cur.tf.eip == ip + length && dosvga_bus.seq[2] == 4);
        step(v, 13, 0);
        CHECK(left && !v->fast_retired && duke3c4_bytes == 2);
        CHECK(v->info.state == DOSVM_STOPPING && v->info.reason == DOSVM_FAULT &&
              v->dpmi.stats.faults == faults + 1);
        duke3c4_done(v);
    }
    puts("PASS fx-img25-a duke3c4 limits: invalid PM16/PM32 successor faults in the ordinary tail after one physical word write");
}
static void test_duke3c4(void)
{
    test_duke3c4_words(); test_duke3c4_guards(); test_duke3c4_tails();
    test_duke3c4_capture(); test_duke3c4_successor();
}
