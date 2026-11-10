/* fx-acc19: a paced break must not freeze a BIOS input wait. The host
 * supplies scheduling and TSC transport; keyboard, PIT, wait predicates,
 * IRQ reflection and acknowledgements are production. No game bytes.
 * SPDX-License-Identifier: GPL-2.0-only */
static void acc19_sleep_switch(void)
{
    wait_register_hook = 0;
    perf_switch(0); /* the scheduler stops CPU accounting at a real wait */
}
static void test_acc19_idle_keyboard(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000; sleep_tsc_clock = true;
    static const unsigned presses[] = {50000, 100000, 200000, 300000};
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 6; mode++) {
        for (unsigned p = 0; p < ARRAY_SIZE(presses); p++) {
            for (unsigned reason = DOSVM_IDLE_2F; reason <= DOSVM_IDLE_16; reason++) {
                struct keyhold_guest unused;
                struct dosvm *v = keyhold_vm(mode, &unused);
                v->started = v->info.dos_ready = true; v->ticks = g_ticks;
                perf_switch(v);
                uint8_t got[8] = {0}; unsigned at = 0;
                CHECK(dosvm_kbd_event(v, 0x01, 1));
                step(v, 0x20, 0); at += kbdloss_take(v, mode, 0, got, at);
                CHECK(at == 1 && got[0] == 0x01);
                timer_cpu(v, presses[p]);
                CHECK(dosvm_kbd_event(v, 0x01, 0));
                /* Fast typing while the guest switches to its BIOS read:
                 * preserve release, Y press/release, and extended Enter. */
                CHECK(dosvm_kbd_event(v, 0x15, 1) && dosvm_kbd_event(v, 0x15, 0));
                CHECK(dosvm_kbd_event(v, 0x11C, 1) && dosvm_kbd_event(v, 0x11C, 0));
                uint64_t start = g_ticks;
                for (unsigned wait = 0; wait < 20 && v->kbd.count; wait++) {
                    step(v, 0x20, 0);
                    while (kbdloss_take(v, mode, 0, got, at)) {
                        at++; CHECK(at <= sizeof(got)); step(v, 0x20, 0);
                    }
                    if (!v->kbd.count) break;
                    uint64_t before = v->pit.us;
                    wait_register_hook = acc19_sleep_switch;
                    idle_wait(v, (enum dosvm_idle_reason)reason);
                    perf_switch(v);
                    CHECK(v->pit.us > before && !v->pit.halted);
                }
                static const uint8_t expected[] = {0x01, 0x81, 0x15, 0x95, 0xE0, 0x1C, 0xE0, 0x9C};
                CHECK(at == sizeof(expected) && !memcmp(got, expected, sizeof(expected)));
                CHECK(!v->kbd.count && !v->kbd.stats.drops && g_ticks - start <= 700);
                /* A runnable VM off CPU still earns no keyboard catch-up
                 * time (fx-duke-t23: its own clock, exec_us); the PIT
                 * oscillator follows wall time with at most two requests. */
                uint64_t before = v->pit.exec_us, wall = v->pit.us;
                perf_switch(0); fake_tsc += 1000000; g_ticks += 1000; host_clock_tick();
                CHECK(v->pit.exec_us == before && v->pit.us >= wall + 999000u);
                CHECK(v->pit.owed + !!(v->monitor.pic[0].irr & 1) <= DOSVM_PIT_OWED_MAX);
                destroy(v, true); empty(); cases++;
            }
        }
    }
    /* More queued presses than pacing slots, including both FIFO and
     * sequence-number wrap: resource bounds must never reorder typing. */
    g_tsc_per_ms = 0;
    for (unsigned mode = 0; mode < 6; mode++) {
        struct keyhold_guest unused;
        struct dosvm *v = keyhold_vm(mode, &unused);
        v->kbd.head = DOSVM_KBD_BYTES - 3; v->kbd.head_seq = UINT32_MAX - 7;
        uint8_t got[128] = {0}, expected[128];
        for (unsigned i = 0; i < 64; i++) {
            unsigned code = 0x10 + i % 32;
            CHECK(dosvm_kbd_event(v, code, 1) && dosvm_kbd_event(v, code, 0));
            expected[2 * i] = (uint8_t)code; expected[2 * i + 1] = (uint8_t)(code | 0x80);
        }
        step(v, 0x20, 0);
        CHECK(kbdloss_drain(v, mode, 0, got, 0) == sizeof(expected));
        CHECK(!memcmp(got, expected, sizeof(expected)) && !v->kbd.count && !v->kbd.stats.drops);
        destroy(v, true); empty();
    }
    sleep_tsc_clock = false; g_tsc_per_ms = calibration; fake_tsc = stamp;
    printf("fx-acc19: %u calibrated idle/keyboard cases, 50-300 ms presses, fast FIFO typing, extended keys and off-CPU freeze PASS\n", cases);
}
static void test_acc19_vga_stop(void);
static void test_acc19_rep_source_stop(void);
static void test_acc19_rep_forms(void);
static void test_acc19_vga(void)
{
    /* fx-t30-dosvga: the "physical transport's shadow" these cases check
     * mid-session is the filtered profile's (a native provider's lease);
     * a direct owner's palette cycles never trap and its model is the
     * adapter's only after the capture (dosvm_t30dosvga_test.inc). */
    window_fixtures(); fs_native = true;
    /* These real-mode and PM loops contain only register arithmetic,
     * resident source reads and sequential DAC writes. The scalar replay
     * is the state oracle, including the physical transport's shadow. */
    for (unsigned pm = 0; pm < 2; pm++) {
        uint8_t expected[256][3] = {{0}};
        for (unsigned scalar = 0; scalar < 2; scalar++) {
            struct dosvm *v = fx27_vm(pm != 0);
            fs_expected_owner = v; v->owner_pid = 10;
            CHECK(dosvm_input_focus(v->info.key, true));
            v->fullscreen_parked = true; CHECK(!dosvm_fullscreen_enter(v->info.key));
            v->fullscreen_parked = false; /* the guest resumes after the lease transaction */
            CHECK(v->fullscreen && !fullscreen_linear && !v->vbe_mode);
            hardware = card_bus; vga_hardware_load(&v->vga, &hardware);
            static const uint8_t rm_code[] = {
                0xBA,0xC8,3,0xB0,0,0xEE,0x42, /* index, then data port */
                0xBE,0,0,0xB9,0,3,             /* SI=0, CX=768 */
                0xAC,0xEE,0xE2,0xFC,0x90      /* LODSB; OUT; LOOP */
            };
            static const uint8_t pm_code[] = {
                0xBA,0xC8,3,0,0,0xB0,0,0xEE,0x42,
                0xBB,0,0,4,0,0xB9,0,3,0,0,
                0xEB,0,0x8A,3,0x43,0xEE,0x49,0x75,0xF7,0x90
            };
            uint8_t data[768]; for (unsigned i = 0; i < sizeof(data); i++) data[i] = (i * 7 + 13) & 63;
            const uint8_t *code = pm ? pm_code : rm_code;
            unsigned size = pm ? sizeof(pm_code) : sizeof(rm_code);
            uint32_t ip = fx27_code(pm != 0);
            CHECK(!dosvm_write(v, 0x30000, code, size) && !dosvm_write(v, 0x40000, data, sizeof(data)));
            if (!pm) cur.ds = 0x4000;
            cur.tf.eip = ip;
            unsigned exits = fx27_run(v, ip + size - 1, 100000, scalar != 0);
            CHECK(!memcmp(v->vga.dac, data, sizeof(data)) && !memcmp(fs_card.dac, data, sizeof(data)));
            CHECK(!v->vga.dac_index && !v->vga.dac_component);
            if (!scalar) {
                printf("fx-acc19 VGA palette PM=%u exits=%u\n", pm, exits);
                CHECK(exits <= 2 && v->perf.dac_batched >= 760);
                memcpy(expected, fs_card.dac, sizeof(expected));
            } else CHECK(exits == 769 && !memcmp(expected, fs_card.dac, sizeof(expected)));
            static const uint8_t poll[] = {0xEC,0xA8,8,0x74,0xFB,0x90};
            CHECK(!dosvm_write(v, 0x30000, poll, sizeof(poll)));
            cur.tf.eip = ip; cur.tf.edx = 0x3DA;
            v->video_blank = 0; v->video_vblank_us = 0;
            fullscreen_status_virtual = true;
            exits = fx27_run(v, ip + sizeof(poll) - 1, 100000, scalar != 0);
            CHECK((cur.tf.eax & 8) && !v->vga.attr_data_phase && !fs_card.attr_data_phase);
            CHECK(scalar ? exits == VGA_BLANK_TOP + 1 : exits == 1);
            CHECK(!dosvm_fullscreen_leave(v->info.key, false));
            destroy(v, true); empty();
        }
    }
    fs_expected_owner = 0;
    puts("fx-acc19 VGA: trapped VGA-owner PM/V86 palettes use <=2 exits, physical/shadow bytes and cursor equal the 769-exit scalar oracle PASS");
    test_acc19_vga_stop();
    test_acc19_rep_source_stop();
    test_acc19_rep_forms();
    fs_native = false;
}

enum acc19_stop {
    ACC19_ALT_ENTER, ACC19_ALT_TAB, ACC19_SECURE, ACC19_RETURN,
    ACC19_REVOKE, ACC19_POWER, ACC19_IRQ, ACC19_TICK, ACC19_RESCHED,
    ACC19_DEBUG, ACC19_TRACK_RETURN, ACC19_OWNER_LOST, ACC19_WINDOWED, ACC19_STOP_COUNT
};
static struct dosvm *acc19_stop_vm;
static enum acc19_stop acc19_stop_kind;
static unsigned acc19_stop_after, acc19_port_count, acc19_after_stop;
static bool acc19_stopped, acc19_status;
static void acc19_interrupt(void)
{
    if (acc19_stopped || acc19_port_count != acc19_stop_after) return;
    acc19_stopped = true;
    struct dosvm *v = acc19_stop_vm;
    switch (acc19_stop_kind) {
    case ACC19_ALT_ENTER: case ACC19_ALT_TAB: case ACC19_SECURE:
        (void)dosvm_fullscreen_input(INPUT_KEY, 0x38, 1);
        if (acc19_stop_kind == ACC19_SECURE) (void)dosvm_fullscreen_input(INPUT_KEY, 0x1D, 1);
        (void)dosvm_fullscreen_input(INPUT_KEY, acc19_stop_kind == ACC19_ALT_ENTER ? 0x1C :
            acc19_stop_kind == ACC19_ALT_TAB ? 0x0F : 0x153, 1);
        CHECK(fullscreen_return && !v->fullscreen_hold);
        break;
    case ACC19_RETURN: fullscreen_return = true; break;
    case ACC19_REVOKE: fullscreen_revoked = true; break;
    case ACC19_POWER: fullscreen_power = true; break;
    case ACC19_IRQ: v->monitor.pic[0].imr &= ~2u; v86_irq_raise(&v->monitor, 1); break;
    case ACC19_TICK: g_ticks++; break;
    case ACC19_RESCHED: g_need_resched = true; break;
    case ACC19_DEBUG: v->dpmi.dr7 = 1; break;
    case ACC19_TRACK_RETURN: v->dpmi.return_steps = 1; break;
    case ACC19_OWNER_LOST: fullscreen_owner = 0; break;
    case ACC19_WINDOWED: v->fullscreen = false; break;
    case ACC19_STOP_COUNT: CHECK(false); break;
    }
}
static uint8_t acc19_card_in(void *arg, uint16_t port)
{
    if (acc19_stopped) acc19_after_stop++;
    uint8_t value = cvga_read_port(arg, port, 0);
    if (acc19_status && (port == 0x3DA || port == 0x3BA)) {
        acc19_port_count++; acc19_interrupt();
    }
    return value;
}
static void acc19_card_out(void *arg, uint16_t port, uint8_t value)
{
    if (acc19_stopped) acc19_after_stop++;
    cvga_write_port(arg, port, value);
    if (!acc19_status && port == 0x3C9) { acc19_port_count++; acc19_interrupt(); }
}
static uint8_t acc19_raw_in(uint16_t port) { return acc19_card_in(&fs_card, port); }
static void test_acc19_vga_stop(void)
{
    unsigned cases = 0;
    /* PM32's counted loop, PM32/V86 decoder loops, status polling,
     * straight-line MOV/OUT and REP OUTSB. V86 never takes the code32
     * counted shortcut. Each stop is injected after a completed access. */
    for (unsigned path = 0; path < 9; path++) {
        bool pm = path != 2 && path != 4 && path != 6 && path != 8, status = path == 3 || path == 4;
        bool straight = path == 5 || path == 6, repeated = path >= 7;
        static const uint8_t counted[] = {0xEB,0,0x8A,3,0x43,0xEE,0x49,0x75,0xF7,0x90};
        static const uint8_t decoded[] = {0xAC,0xEE,0xE2,0xFC,0x90};
        static const uint8_t poll[] = {0xEC,0xA8,8,0x74,0xFB,0x90};
        static const uint8_t line[] = {0xB0,7,0xEE,0xB0,10,0xEE,0xB0,13,0xEE,0xB0,16,0xEE,0xB0,19,0xEE,0x90};
        static const uint8_t rep[] = {0xF3,0x6E,0x90};
        const uint8_t *code = repeated ? rep : straight ? line : status ? poll : path == 0 ? counted : decoded;
        unsigned size = repeated ? sizeof(rep) : straight ? sizeof(line) : status ? sizeof(poll) : path == 0 ? sizeof(counted) : sizeof(decoded);
        unsigned out_ip = repeated ? 0 : straight ? 2 : status ? 0 : path == 0 ? 5 : 1;
        for (unsigned kind = 0; kind < ACC19_STOP_COUNT; kind++) {
            for (unsigned stop = 1; stop <= 5; stop += 2) {
                /* A tick/window transition before entry defines the new
                 * invocation; only changes during replay stop that call. */
                if ((kind == ACC19_TICK || kind == ACC19_WINDOWED) && stop == 1) continue;
                struct v86_frame expected = {0};
                uint8_t expected_dac[256][3];
                for (unsigned scalar = 0; scalar < 2; scalar++) {
                    struct dosvm *v = fx27_vm(pm);
                    fs_expected_owner = v; v->owner_pid = 10;
                    CHECK(dosvm_input_focus(v->info.key, true));
                    v->fullscreen_parked = true; CHECK(!dosvm_fullscreen_enter(v->info.key));
                    v->fullscreen_parked = false;
                    hardware = card_bus; vga_hardware_load(&v->vga, &hardware);
                    /* Disable status substitution: polling remains in the
                     * loop and every physical read is counted by this bus. */
                    fullscreen_status_virtual = false;
                    uint32_t ip = fx27_code(pm);
                    uint8_t data[12]; for (unsigned i = 0; i < sizeof(data); i++) data[i] = i * 3 + 7;
                    CHECK(!dosvm_write(v, 0x30000, code, size));
                    CHECK(!dosvm_write(v, 0x40000, data, sizeof(data)));
                    if (!pm) cur.ds = 0x4000;
                    cur.tf.eip = ip + out_ip; cur.tf.edx = status ? 0x3DA : 0x3C9;
                    cur.tf.eax = data[0]; cur.tf.ecx = sizeof(data);
                    cur.tf.ebx = 0x40001; cur.tf.esi = (pm ? 0x40000 : 0) + !repeated;
                    v->video_blank = 0; v->video_vblank_us = 0;
                    cvga_write_port(&v->vga, 0x3C8, 0); cvga_write_port(&fs_card, 0x3C8, 0);
                    if (!scalar) {
                        for (unsigned i = 0; i < stop; i++) {
                            unsigned at = out_ip + (straight ? 3 * i : 0);
                            if (repeated) {
                                g_need_resched = true; step(v, 13, 0); g_need_resched = false;
                                CHECK(!left && cur.tf.eip == ip && cur.tf.ecx == sizeof(data) - i - 1);
                            } else {
                                CHECK(fx27_run(v, ip + at + 1, 100, true) == 1);
                                if (i + 1 < stop) CHECK(!fx27_run(v, ip + at + (straight ? 3 : 0), 100, true));
                            }
                        }
                        expected = cur; memcpy(expected_dac, fs_card.dac, sizeof(expected_dac));
                    } else {
                        /* Each independently inhibited owner still has the
                         * same identity. None may enter optional replay. */
                        CHECK(dosvm_vga_ports_batchable(v));
                        bool *inhibited[] = {&fullscreen_return, &fullscreen_revoked, &fullscreen_power,
                            &fullscreen_busy, &v->fullscreen_hold, &v->fullscreen_parked,
                            &v->fullscreen_suspended, &v->fullscreen_model, &fullscreen_linear};
                        for (unsigned i = 0; i < ARRAY_SIZE(inhibited); i++) {
                            *inhibited[i] = true; CHECK(!dosvm_vga_ports_batchable(v)); *inhibited[i] = false;
                        }
                        enum dosvm_state saved_state = v->info.state;
                        v->info.state = DOSVM_STOPPING; CHECK(!dosvm_vga_ports_batchable(v));
                        v->info.state = saved_state;
                        struct dosvm *owner = fullscreen_owner;
                        fullscreen_owner = 0; CHECK(!dosvm_vga_ports_batchable(v)); fullscreen_owner = owner;
                        acc19_stop_vm = v; acc19_stop_kind = kind; acc19_stop_after = stop;
                        acc19_port_count = acc19_after_stop = 0; acc19_stopped = false; acc19_status = status;
                        hardware.in = acc19_card_in; hardware.out = acc19_card_out;
                        struct task *prior = g_current; g_current = v->task;
                        /* Invoke the real replay from just after the first
                         * scalar port instruction, as the monitor does. */
                        uint32_t value = cur.tf.eax;
                        CHECK(!dosvm_vga_port(v, cur.tf.edx, 1, !status, &value, 0));
                        if (status) cur.tf.eax = (cur.tf.eax & ~255u) | (value & 255u);
                        if (repeated) { cur.tf.esi++; cur.tf.ecx--; }
                        else cur.tf.eip++;
                        uint32_t counted_before = v->perf.dac_counted;
                        CHECK(!dosvm_port_bursts(v, &cur));
                        if (!acc19_stopped || acc19_port_count != stop || acc19_after_stop)
                            fprintf(stderr, "acc19 replay path=%u stop_kind=%u after=%u ports=%u extra=%u ip=%x lease=%u\n",
                                path, kind, stop, acc19_port_count, acc19_after_stop, cur.tf.eip,
                                dosvm_vga_ports_batchable(v));
                        CHECK(acc19_stopped && acc19_port_count == stop && !acc19_after_stop);
                        if (cur.tf.eip != expected.tf.eip || cur.tf.eax != expected.tf.eax)
                            fprintf(stderr, "acc19 retirement path=%u stop_kind=%u after=%u ip=%x/%x ax=%x/%x\n",
                                path, kind, stop, cur.tf.eip, expected.tf.eip, cur.tf.eax, expected.tf.eax);
                        CHECK(cur.tf.eip == expected.tf.eip && cur.tf.eax == expected.tf.eax);
                        CHECK(cur.tf.ebx == expected.tf.ebx && cur.tf.ecx == expected.tf.ecx);
                        CHECK(cur.tf.edx == expected.tf.edx && cur.tf.esi == expected.tf.esi);
                        CHECK(cur.tf.eflags == expected.tf.eflags && cur.tf.user_esp == expected.tf.user_esp);
                        CHECK(!memcmp(fs_card.dac, expected_dac, sizeof(expected_dac)));
                        CHECK(!memcmp(v->vga.dac, expected_dac, sizeof(expected_dac)));
                        if (status && (kind <= ACC19_POWER || kind >= ACC19_OWNER_LOST)) {
                            /* Return can interrupt between the primary IN
                             * and its optional virtual-status adjustment. */
                            fullscreen_status_virtual = true; fs_port_in = acc19_raw_in;
                            uint32_t value = 0x12345678;
                            dosvm_fullscreen_status(v, 0x3DA, 1, &value);
                            CHECK(value == 0x12345678 && !acc19_after_stop);
                            fs_port_in = 0; fullscreen_status_virtual = false;
                        }
                        if (path == 0) CHECK(v->perf.dac_counted - counted_before == stop - 1);
                        else CHECK(v->perf.dac_counted == counted_before);
                        /* Re-entering replay while the stop remains pending
                         * must not access hardware or retire even pure code. */
                        if (kind != ACC19_TICK && kind != ACC19_WINDOWED) {
                            struct v86_frame before = cur;
                            CHECK(!dosvm_port_bursts(v, &cur));
                            CHECK(!memcmp(&before, &cur, sizeof(cur)) && acc19_port_count == stop && !acc19_after_stop);
                        }
                        g_current = prior;
                        acc19_stop_vm = 0; acc19_stopped = false; hardware = card_bus;
                        fullscreen_owner = v; v->fullscreen = true;
                        fullscreen_return = fullscreen_revoked = fullscreen_power = false;
                        g_need_resched = false; v->dpmi.dr7 = v->dpmi.return_steps = 0;
                        v->monitor.pic[0].imr = 0xFF;
                        (void)dosvm_fullscreen_input(INPUT_RESYNC, 0, 0);
                        cases++;
                    }
                    CHECK(!dosvm_fullscreen_leave(v->info.key, false));
                    destroy(v, true); empty();
                }
            }
        }
    }
    fs_expected_owner = 0;
    printf("fx-acc19 VGA: %u live-owner replay interruptions match scalar retirement, no subsequent physical access PASS\n", cases);
}

static void acc19_source_preempt(void)
{
    /* This is the production pool resolver's preemption point, before it
     * lends the source frame, even when that frame is already resident. */
    CHECK(cpu_flags & V86_IF);
    CHECK(dosvm_fullscreen_vga_lease(acc19_stop_vm));
    preempt_hook = 0;
    acc19_interrupt();
}
static void test_acc19_rep_source_stop(void)
{
    unsigned cases = 0;
    for (unsigned pm = 0; pm < 2; pm++) {
        for (unsigned kind = 0; kind < ACC19_STOP_COUNT; kind++) {
            /* The resolver services a reschedule request immediately;
             * it is no longer pending when the source read resumes. */
            if (kind == ACC19_RESCHED) continue;
            for (unsigned prefix = 1; prefix <= 5; prefix += 2) {
                struct dosvm *v = fx27_vm(pm);
                fs_expected_owner = v; v->owner_pid = 10;
                CHECK(dosvm_input_focus(v->info.key, true));
                v->fullscreen_parked = true; CHECK(!dosvm_fullscreen_enter(v->info.key));
                v->fullscreen_parked = false;
                hardware = card_bus; vga_hardware_load(&v->vga, &hardware);
                fullscreen_status_virtual = false;
                struct vm_block source = {0};
                CHECK(dosvm_pool_alloc(v, &source, PAGE_SIZE));
                uint8_t data[12]; for (unsigned i = 0; i < sizeof(data); i++) data[i] = 7 + 3 * i;
                CHECK(!dosvm_write(v, source.base, data, sizeof(data)));
                uint32_t linear = v->memory.pool.window_base;
                dosvm_pool_window(v, 0, source.base);
                const uint8_t code[] = {0xF3, 0x6E, 0x90};
                CHECK(!dosvm_write(v, 0x30000, code, sizeof(code)));
                cur.tf.eip = fx27_code(pm); cur.tf.edx = 0x3C9;
                cur.tf.esi = pm ? linear : 0; cur.tf.ecx = sizeof(data);
                if (!pm) cur.ds = linear >> 4;
                cvga_write_port(&v->vga, 0x3C8, 0); cvga_write_port(&fs_card, 0x3C8, 0);
                struct task *prior = g_current; g_current = v->task;
                for (unsigned i = 0; i < prefix; i++) {
                    CHECK(!(pm ? dpmi_io_repeat(v, &cur) : v86_emulate(&v->monitor, &cur)));
                    CHECK(cur.tf.eip == fx27_code(pm) && cur.tf.ecx == sizeof(data) - i - 1);
                }
                struct v86_frame before = cur;
                uint8_t dac[256][3]; memcpy(dac, fs_card.dac, sizeof(dac));
                uint8_t pending[3]; memcpy(pending, fs_card.dac_pending, sizeof(pending));
                uint8_t index = fs_card.dac_index, component = fs_card.dac_component;
                CHECK(dosvm_pool_page_state(v, source.base) == VM_PAGE_RESIDENT);
                /* Retain the real resident backing but force the next
                 * source read through its yield-capable pool resolver. */
                pte_set(v, linear, 0);
                acc19_stop_vm = v; acc19_stop_kind = kind; acc19_stop_after = prefix;
                acc19_port_count = prefix; acc19_after_stop = 0; acc19_stopped = false; acc19_status = false;
                hardware.in = acc19_card_in; hardware.out = acc19_card_out;
                preempt_hook = acc19_source_preempt;
                uint32_t batched = v->perf.batched;
                CHECK(!dosvm_port_bursts(v, &cur));
                CHECK(!preempt_hook && acc19_stopped);
                if (acc19_port_count != prefix || acc19_after_stop)
                    fprintf(stderr, "acc19 source stop pm=%u kind=%u prefix=%u ports=%u extra=%u\n",
                        pm, kind, prefix, acc19_port_count, acc19_after_stop);
                CHECK(acc19_port_count == prefix && !acc19_after_stop);
                CHECK(!memcmp(&before, &cur, sizeof(cur)) && v->perf.batched == batched);
                CHECK(!memcmp(dac, fs_card.dac, sizeof(dac)) && !memcmp(dac, v->vga.dac, sizeof(dac)));
                CHECK(fs_card.dac_index == index && fs_card.dac_component == component);
                CHECK(v->vga.dac_index == index && v->vga.dac_component == component);
                CHECK(!memcmp(pending, fs_card.dac_pending, sizeof(pending)));
                CHECK(!memcmp(pending, v->vga.dac_pending, sizeof(pending)));
                CHECK(cpu_flags & V86_IF);
                g_current = prior; hardware = card_bus;
                acc19_stop_vm = 0; acc19_stopped = false;
                fullscreen_owner = v; v->fullscreen = true;
                fullscreen_return = fullscreen_revoked = fullscreen_power = false;
                g_need_resched = false; v->dpmi.dr7 = v->dpmi.return_steps = 0;
                v->monitor.pic[0].imr = 0xFF;
                (void)dosvm_fullscreen_input(INPUT_RESYNC, 0, 0);
                dosvm_pool_window(v, 0, 0); dosvm_pool_free(v, &source);
                CHECK(!dosvm_fullscreen_leave(v->info.key, false));
                destroy(v, true); empty(); cases++;
            }
        }
    }
    fs_expected_owner = 0;
    printf("fx-acc19 REP OUTS: %u source-read preemptions preserve frame, count and hardware/shadow DAC cursors PASS\n", cases);
}

static unsigned acc19_atomic_ports;
static void acc19_atomic_out(void *arg, uint16_t port, uint8_t value)
{
    CHECK(!(cpu_flags & V86_IF));
    acc19_atomic_ports++;
    cvga_write_port(arg, port, value);
}
static void test_acc19_rep_forms(void)
{
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 3; mode++) {
        bool pm = mode != 0, big = mode == 2;
        struct dosvm *v = fx27_vm(pm);
        if (pm) {
            dpmi_desc_set(v->dpmi.ldt[900], big ? 0 : 0x30000, big ? UINT32_MAX : 0xFFFF, 0xFA, big ? 0x40 : 0);
            dpmi_desc_set(v->dpmi.ldt[901], 0x40000, 0xFFFF, 0xF2, 0x40);
            client_desc(v, 902, 0x50000, 0xFFFF, 0xF2, 0x40);
            cur.tf.es = DPMI_SEL(902);
        } else { cur.ds = 0x4000; cur.es = 0x5000; }
        fs_expected_owner = v; v->owner_pid = 10;
        CHECK(dosvm_input_focus(v->info.key, true));
        v->fullscreen_parked = true; CHECK(!dosvm_fullscreen_enter(v->info.key));
        v->fullscreen_parked = false;
        hardware = card_bus; fullscreen_status_virtual = false;
        cvga_state *initial = malloc(sizeof(*initial)); CHECK(initial);
        memcpy(initial, &v->vga, sizeof(*initial));
        struct v86_frame initial_frame = cur;
        uint8_t data[64];
        for (unsigned seg = 0; seg < 2; seg++) {
            for (unsigned i = 0; i < sizeof(data); i++) data[i] = (7 + 3 * i + 17 * seg) & 63;
            CHECK(!dosvm_write(v, 0x40030 + 0x10000 * seg, data, sizeof(data)));
        }
        struct task *prior = g_current; g_current = v->task;
        for (unsigned bytes = 1; bytes <= 4; bytes *= 2)
            for (unsigned address = 0; address < 2; address++)
                for (unsigned backwards = 0; backwards < 2; backwards++)
                    for (unsigned segment = 0; segment < 2; segment++) {
                        bool a32 = big != (address != 0);
                        uint8_t code[8]; unsigned len = 0;
                        if (segment) code[len++] = 0x26;
                        if (address) code[len++] = 0x67;
                        if (bytes != 1 && bytes != (big ? 4u : 2u)) code[len++] = 0x66;
                        code[len++] = address ? 0xF2 : 0xF3;
                        code[len++] = bytes == 1 ? 0x6E : 0x6F; code[len] = 0x90;
                        CHECK(!dosvm_write(v, 0x30000, code, len + 1));
                        struct v86_frame expected = {0};
                        uint8_t dac[256][3], pending[3], index = 0, component = 0;
                        for (unsigned replay = 0; replay < 2; replay++) {
                            memcpy(&v->vga, initial, sizeof(*initial));
                            hardware = card_bus; vga_hardware_load(&v->vga, &hardware);
                            cur = initial_frame; cur.tf.eip = big ? 0x30000 : 0;
                            cur.tf.edx = 0x3C9;
                            cur.tf.ecx = 4 | (a32 ? 0 : 0xBEEF0000u);
                            cur.tf.esi = (backwards ? 0x30 + 3 * bytes : 0x30) | (a32 ? 0 : 0xFACE0000u);
                            cur.tf.eflags = (cur.tf.eflags & ~0x400u) | (backwards ? 0x400u : 0);
                            for (unsigned i = 0; i < (replay ? 1u : 4u); i++)
                                CHECK(!(pm ? dpmi_io_repeat(v, &cur) : v86_emulate(&v->monitor, &cur)));
                            if (!replay) {
                                expected = cur; memcpy(dac, fs_card.dac, sizeof(dac));
                                memcpy(pending, fs_card.dac_pending, sizeof(pending));
                                index = fs_card.dac_index; component = fs_card.dac_component;
                            } else {
                                acc19_atomic_ports = 0; hardware.out = acc19_atomic_out;
                                CHECK(!dosvm_io_burst(v, &cur) && acc19_atomic_ports);
                                CHECK(!memcmp(&expected, &cur, sizeof(cur)));
                                CHECK(!memcmp(dac, fs_card.dac, sizeof(dac)) && !memcmp(dac, v->vga.dac, sizeof(dac)));
                                CHECK(!memcmp(pending, fs_card.dac_pending, sizeof(pending)));
                                CHECK(!memcmp(pending, v->vga.dac_pending, sizeof(pending)));
                                CHECK(fs_card.dac_index == index && fs_card.dac_component == component);
                                CHECK(v->vga.dac_index == index && v->vga.dac_component == component);
                                CHECK(cpu_flags & V86_IF); cases++;
                            }
                        }
                    }
        g_current = prior; hardware = card_bus; free(initial);
        CHECK(!dosvm_fullscreen_leave(v->info.key, false)); destroy(v, true); empty();
    }
    fs_expected_owner = 0;
    printf("fx-acc19 REP OUTS: %u V86/PM16/PM32 byte/word/dword, address/segment override and DF cases match scalar, IRQ-excluded ports PASS\n", cases);
}
