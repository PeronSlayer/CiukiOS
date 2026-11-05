/* fx-acc21: reading a make in IRQ1 is not foreground application progress.
 * Independent sampled-state model; production keyboard, PIC, reflection,
 * port I/O, IRET, scheduler accounting and PIT. No game bytes or detection.
 * SPDX-License-Identifier: GPL-2.0-only */
static void test_keycollapse(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000;
    static const unsigned codes[] = {1, 0x10, 0x15, 0x148, 0x150, 0x11C, 0x137};
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 6; mode++)
    for (unsigned style = 0; style < 3; style++)
    for (unsigned schedule = 0; schedule < 3; schedule++)
    for (unsigned released = 0; released < 2; released++)
    for (unsigned key = 0; key < ARRAY_SIZE(codes); key++) {
        struct keyhold_guest g; unsigned down = 0, code = codes[key];
        struct dosvm *v = keyhold_vm(mode, &g);
        v->started = true; v->ticks = g_ticks; perf_switch(v);
        CHECK(dosvm_kbd_event(v, code, 1));
        if (released) CHECK(dosvm_kbd_event(v, code, 0));
        unsigned make_bytes = code == 0x137 ? 4 : code & 0x100 ? 2 : 1;
        for (unsigned byte = 0; byte < make_bytes; byte++) {
            step(v, 0x20, 0); CHECK(dosvm_irq_held(v, 1));
            if (byte + 1 < make_bytes) {
                CHECK(kbdloss_take(v, mode, style, g.got, g.at)); g.at++;
                continue;
            }
            if (style == 2) device_out(v, 0x20, 0x20);
            g.got[g.at++] = device_in(v, 0x60);
            if (!style) CHECK(device_in(v, 0x60) == g.got[g.at - 1]);
            if (style == 1) CHECK(!dosvm_kbd_bios(v));
            /* In the live case the old implementation has already
             * classified the make. In the queued case a long handler can
             * exhaust its hold before returning. Keep the application
             * out of the CPU through release in both orderings. */
            uint64_t foreground = dosvm_foreground_clock(v);
            if (!schedule) timer_cpu(v, 300000); /* time in IRQ1, not the app */
            else {
                if (schedule == 2) {
                    if (style != 2) device_out(v, 0x20, 0x20);
                    kbdloss_iret(v, mode); /* returned, but no app execution */
                    /* Every return tail takes kernel time. Same-mode
                     * IRET may immediately take a physical IRQ before
                     * the first application instruction; reflected returns
                     * still have the worker bridge ahead of them. */
                    fake_tsc += 10;
                    if (mode == 3 || mode == 4) CHECK(left && in_pm());
                    else step(v, 0x27, 0);
                }
                perf_switch(0); fake_tsc += 300000; g_ticks += 300;
            }
            if (dosvm_foreground_clock(v) != foreground)
                fprintf(stderr, "keycollapse mode=%u style=%u schedule=%u code=%03x: kernel return bridge charged as application progress\n",
                        mode, style, schedule, code);
            CHECK(dosvm_foreground_clock(v) == foreground);
            CHECK(dosvm_kbd_event(v, code, 0));
            if (schedule) perf_switch(v);
            if (schedule != 2) {
                if (style != 2) device_out(v, 0x20, 0x20);
                kbdloss_iret(v, mode);
            }
        }
        if (!v->kbd.hold_until)
            fprintf(stderr, "keycollapse mode=%u style=%u schedule=%u code=%03x: break escaped without an application interval\n",
                    mode, style, schedule, code);
        CHECK(v->kbd.hold_until && !(device_in(v, 0x64) & 1));
        for (unsigned i = 0; i < g.at; i++) {
            uint8_t b = g.got[i];
            if (b == 0xE0) { g.extended = 0x80; continue; }
            g.table[(b & 0x7F) | g.extended] = !(b & 0x80); g.extended = 0;
        }
        uint8_t watch = (code & 0x7F) | (code & 0x100 ? 0x80 : 0);
        /* A frame samples the key while it is down; the complete break
         * then arrives once, with no prefix or later byte overtaking it. */
        keyhold_run(v, mode, &g, DOSVM_KBD_HOLD_US - 500, watch, &down);
        CHECK(down && g.table[watch] && g.at == make_bytes);
        keyhold_run(v, mode, &g, 1500, watch, &down);
        CHECK(!g.table[watch] && !v->kbd.count && !v->kbd.hold_until);
        CHECK(g.at == 2 * make_bytes && !v->kbd.stats.drops);
        if (code == 0x137) {
            static const uint8_t expected[] = {0xE0,0x2A,0xE0,0x37,0xE0,0xB7,0xE0,0xAA};
            CHECK(!memcmp(g.got, expected, sizeof(expected)));
        } else if (code & 0x100) {
            CHECK(g.got[0] == 0xE0 && g.got[1] == (code & 0x7F));
            CHECK(g.got[2] == 0xE0 && g.got[3] == ((code & 0x7F) | 0x80));
        } else CHECK(g.got[0] == code && g.got[1] == (code | 0x80));
        CHECK(v->kbd.stats.paced == 1 && v->kbd.stats.partial == !released);
        perf_switch(0); destroy(v, true); empty(); cases++;
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp;
    printf("fx-acc21 keyboard: %u queued/live-make collapses across six IRQ routes, three handler styles, ISR/off-CPU/post-IRET release with moving kernel bridge clock, ordinary/E0/Print Screen keys PASS\n", cases);
}

static void test_keycollapse_live(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000;
    for (unsigned mode = 0; mode < 6; mode++)
    for (unsigned progress = 0; progress < 4; progress++) {
        struct keyhold_guest unused;
        struct dosvm *v = keyhold_vm(mode, &unused);
        v->started = true; v->ticks = g_ticks; perf_switch(v);
        uint8_t got[4] = {0};
        CHECK(dosvm_kbd_event(v, 0x10, 1));
        step(v, 0x20, 0);
        if (progress == 3) {
            CHECK(dosvm_irq_held(v, 1) && !dosvm_kbd_bios(v));
            got[0] = v->kbd.last;
            device_out(v, 0x20, 0x20); kbdloss_iret(v, mode);
        } else CHECK(kbdloss_take(v, mode, 0, got, 0));
        CHECK(got[0] == 0x10);
        if (!progress) {
            /* The physical input IRQ interrupts an open foreground CPU
             * interval; its cycles have not reached foreground_cycles. */
            perf_boundary(v, 1); fake_tsc += 10;
            struct v86_frame executed = cur; executed.tf.eip++;
            perf_guest_arrive(v, &executed); /* physical entry observes the successor */
        } else if (progress == 1) {
            /* A foreground polling instruction can make progress through
             * the monitor too. Use its production open I/O clock. */
            perf_boundary(v, 2); v->perf.trap_active = true;
            perf_io_begin(v, true); v->perf.io_valid = true;
            fake_tsc += 10;
        } else if (progress == 2) g_tsc_per_ms = 0; /* no calibrated evidence: preserve live */
        CHECK(dosvm_kbd_event(v, 0x10, 0));
        CHECK(!v->kbd.hold_until && !v->kbd.stats.partial);
        if (progress == 1) { v->perf.trap_active = false; v->perf.io_timed = false; }
        perf_boundary(v, 2); g_tsc_per_ms = 1000;
        step(v, 0x20, 0); CHECK(kbdloss_take(v, mode, 0, got, 1));
        CHECK(got[1] == 0x90 && !v->kbd.count && !v->kbd.stats.paced);
        perf_switch(0); destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp;
    puts("fx-acc21 live boundary: open foreground CPU/I/O progress, uncalibrated clocks and BIOS-only consumption preserve live release in six IRQ routes PASS");
}

/* Exercise the actual worker's blocking stack prefault, after a reflected
 * IRQ1 has returned but before the application re-entry. Its existing
 * preemption seam supplies kernel CPU and off-CPU time independently. */
static struct dosvm *keycollapse_worker_vm;
static uint64_t keycollapse_worker_foreground;
static void keycollapse_worker_prepare(void)
{
    struct dosvm *v = keycollapse_worker_vm;
    preempt_hook = 0;
    CHECK(g_current == v->task && !perf_guest_isr(v));
    fake_tsc += 10; /* kernel stack preparation, not application execution */
    perf_switch(0);
    if (dosvm_foreground_clock(v) != keycollapse_worker_foreground)
        fprintf(stderr, "keycollapse worker: stack preparation charged as application progress\n");
    CHECK(dosvm_foreground_clock(v) == keycollapse_worker_foreground);
    fake_tsc += 300000; g_ticks += 300;
    CHECK(dosvm_kbd_event(v, 0x15, 0));
    CHECK(v->kbd.hold_until && v->kbd.stats.partial == 1);
    perf_switch(v);
}
static void keycollapse_worker_enter(const struct v86_frame *initial)
{
    struct dosvm *v = keycollapse_worker_vm;
    CHECK(!preempt_hook && !(initial->tf.eflags & V86_VM));
    CHECK(v->perf.phase == 1 && dosvm_foreground_clock(v) == keycollapse_worker_foreground);
    CHECK(v->kbd.hold_until && !(device_in(v, 0x64) & 1));
    timer_cpu(v, 10); /* actual application CPU must still count */
    CHECK(dosvm_foreground_clock(v) == keycollapse_worker_foreground + 10);
    CHECK(!dosvm_stop(v->info.key, DOSVM_EXIT));
}
static void test_keycollapse_worker(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000;
    for (unsigned mode = 3; mode <= 4; mode++) {
        struct keyhold_guest unused;
        struct dosvm *v = keyhold_vm(mode, &unused);
        /* Put the client stack in the paged pool so the worker's real
         * stack_prefault reaches its normal preemption point. */
        client_desc(v, 901, VM_POOL_BASE, 0xFFFF, 0xF2, mode == 4 ? 0x40 : 0);
        cur.tf.user_ss = (901u << 3) | 7; cur.tf.user_esp = 0x800;
        v->started = true; v->ticks = g_ticks; perf_switch(v);
        CHECK(dosvm_kbd_event(v, 0x15, 1));
        step(v, 0x20, 0); CHECK(dosvm_irq_held(v, 1));
        CHECK(device_in(v, 0x60) == 0x15);
        device_out(v, 0x20, 0x20); kbdloss_iret(v, mode);
        CHECK(left && in_pm() && !perf_guest_isr(v));
        v->frame = cur;
        keycollapse_worker_vm = v;
        keycollapse_worker_foreground = dosvm_foreground_clock(v);
        preempt_hook = keycollapse_worker_prepare;
        guest_enter_hook = keycollapse_worker_enter;
        unsigned before = guest_enters;
        run_worker(v);
        CHECK(guest_enters == before + 1 && !preempt_hook);
        guest_enter_hook = 0; keycollapse_worker_vm = 0;
        perf_switch(0); destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration; fake_tsc = stamp;
    puts("fx-acc21 worker bridge: PM16/PM32 reflected IRQ1 return, moving stack-prefault clock, release off CPU, catch-up before application re-entry PASS");
}

/* Every production guest-return route, followed by a physical interrupt
 * at the IRET boundary. The test supplies zero native instructions or an
 * independently modeled PC/REP/stack/flags change, never a timing cutoff. */
static struct dosvm *keycollapse_tail_vm;
static unsigned keycollapse_tail_progress, keycollapse_tail_irq;
static unsigned keycollapse_return_worker_enters;
static void keycollapse_return_probe(struct dosvm *v, unsigned progress, unsigned irq)
{
    uint64_t before = dosvm_foreground_clock(v);
    uint64_t raw = v->pit.foreground_cycles;
    fake_tsc += 10; /* return tail only, or tail plus one observed instruction */
    struct v86_frame hw = cur;
    /* Apply the real return transformation before any modeled instruction.
     * ESPFIX zeroes the high word for SS.B=0, independently of CS.D.
     * V86 and SS.B=1 returns preserve the full outgoing ESP. */
    if (!(cur.tf.eflags & V86_VM)) hw.tf.user_esp = iret_user_esp(v, &cur);
    hw.tf.vector = irq; hw.tf.err = 0;
    hw.tf.esp_dummy ^= 0x12345678; /* kernel PUSHAD scratch is not progress */
    hw.tf.eflags |= 0x10000; /* fault RF metadata is not progress */
    if (progress == 1) hw.tf.eip++;       /* one native instruction */
    if (progress == 2) hw.tf.ecx--;       /* REP iteration, same EIP */
    if (progress == 3) hw.tf.user_esp -= 2;
    if (progress == 4) hw.tf.eflags ^= V86_CF;
    if (progress == 5) hw.tf.user_esp ^= 0x10000; /* guest changes only ESP's high word */
    /* Until the saved hardware state arrives, elapsed return cycles alone
     * are not evidence. Entry must resolve BEFORE physical input dispatch. */
    uint64_t unconfirmed = dosvm_foreground_clock(v);
    struct task *saved = g_current;
    g_current = v->task; cli();
    dosvm_vme_enter(&hw.tf);
    dosvm_perf_enter();
    uint64_t observed = dosvm_foreground_clock(v);
    CHECK(v->pit.foreground_cycles == raw + 10); /* total CPU accounting retained */
    perf_switch(0); fake_tsc += 300000; g_ticks += 300;
    CHECK(dosvm_kbd_event(v, 0x15, 0));
    if (!progress && !v->kbd.hold_until)
        fprintf(stderr, "keycollapse immediate IRQ: kernel return tail suppressed catch-up\n");
    CHECK(!!v->kbd.hold_until == !progress);
    CHECK(v->kbd.stats.partial == !progress);
    CHECK(unconfirmed == before);
    CHECK(observed == before + (progress ? 10 : 0));
    if (!progress) {
        CHECK(v->kbd.hold_until - v->pit.us == DOSVM_KBD_HOLD_US);
        CHECK(!(device_in(v, 0x64) & 1));
    }
    perf_switch(v); g_current = saved; sti();
}
static void keycollapse_return_enter(const struct v86_frame *initial)
{
    cur = *initial;
    keycollapse_return_probe(keycollapse_tail_vm, keycollapse_tail_progress, keycollapse_tail_irq);
    CHECK(!dosvm_stop(keycollapse_tail_vm->info.key, DOSVM_EXIT));
}
static void test_keycollapse_returns(void)
{
    uint64_t calibration = g_tsc_per_ms, stamp = fake_tsc;
    perf_switch(0); g_tsc_per_ms = 1000;
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 6; mode++)
    for (unsigned stack = 0; stack < (mode == 0 || mode == 5 ? 1u : 2u); stack++)
    for (unsigned route = 0; route < 4; route++)
    for (unsigned progress = 0; progress < 6; progress++)
    for (unsigned irq = 0x20; irq <= 0x21; irq++) {
        struct keyhold_guest unused; uint8_t got[4] = {0};
        struct dosvm *v = keyhold_vm(mode, &unused);
        v->started = true; v->ticks = g_ticks; perf_switch(v);
        CHECK(dosvm_kbd_event(v, 0x15, 1)); step(v, 0x20, 0);
        CHECK(kbdloss_take(v, mode, 0, got, 0) && got[0] == 0x15);
        CHECK(!perf_guest_isr(v));
        if (in_pm()) {
            client_desc(v, 901, STACK_SEG << 4, 0xFFFFFFFFu, 0xF2, stack ? 0x40 : 0);
            cur.tf.user_ss = (901u << 3) | 7;
        }
        cur.tf.user_esp = 0x12340800; /* nonzero high word exposes the ESPFIX-only change */
        if (!route) {
            unsigned lean = v->perf.lean_exits, fast = v->perf.fast_exits;
            step(v, 0x27, 0);
            CHECK(v->perf.lean_exits == lean && v->perf.fast_exits == fast);
        } else if (route < 3) {
            v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0;
            if (g_ticks < 5000) g_ticks = 5000;
            cur.tf.edx = 0x21;
            uint8_t in = 0xEC;
            CHECK(!dosvm_write(v, cs_linear(v), &in, 1));
            if (route == 1) step(v, 13, 0);
            else CHECK(step_entry(v));
            if (v->perf.phase_route != (route == 1 ? DOSVM_ROUTE_LEAN : DOSVM_ROUTE_FAST))
                fprintf(stderr, "keycollapse return route mode=%u route=%u actual=%u\n", mode, route, v->perf.phase_route);
            CHECK(v->perf.phase_route == (route == 1 ? DOSVM_ROUTE_LEAN : DOSVM_ROUTE_FAST));
        } else {
            perf_boundary(v, 2); /* worker bridge is monitor execution */
            v->frame = cur;
            keycollapse_tail_vm = v; keycollapse_tail_progress = progress; keycollapse_tail_irq = irq;
            guest_enter_hook = keycollapse_return_enter;
            unsigned enters = guest_enters;
            run_worker(v);
            CHECK(guest_enters == enters + 1);
            keycollapse_return_worker_enters++;
            guest_enter_hook = 0; keycollapse_tail_vm = 0;
        }
        if (route < 3) keycollapse_return_probe(v, progress, irq);
        perf_switch(0); destroy(v, true); empty(); cases++;
    }
    CHECK(cases == 480);
    g_tsc_per_ms = calibration; fake_tsc = stamp;
    printf("fx-acc21 all returns: %u cases, six modes, SS.B=0/1 independent of CS.D, ESPFIX model, ordinary/lean/fast/worker, immediate timer/input IRQ, zero instructions and PC/REP/stack/flags/high-ESP progress PASS\n", cases);
}
