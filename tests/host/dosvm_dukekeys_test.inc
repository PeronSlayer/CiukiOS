/* fx-dukekeys: independent INT 9 key table, a single port 60h read as in
 * Build, plus double-read and EOI-first variants. No game code or payload.
 * Production window input, 8042, PIC, V86/PM reflection and return paths.
 * SPDX-License-Identifier: GPL-2.0-only */
struct dukekeys_guest {
    uint8_t bytes[DOSVM_KBD_BYTES], table[256];
    unsigned count, prefix, makes[256], breaks[256];
};
static void dukekeys_event(struct dosvm *v, unsigned code, int value)
{
    struct ciuki_input_event e = {.type=CIUKI_INPUT_KEY, .code=(int32_t)code, .value=value};
    CHECK(dosvm_input_event(v->info.key, &e));
    e.type = CIUKI_INPUT_TEXT; e.code = 'x';
    CHECK(dosvm_input_event(v->info.key, &e)); /* TEXT cannot duplicate KEY */
}
static void dukekeys_take(struct dosvm *v, unsigned mode, unsigned style, struct dukekeys_guest *g)
{
    CHECK(dosvm_irq_held(v, 1) && (device_in(v, 0x64) & 1));
    uint32_t delivered = v->monitor.stats.delivered[1];
    if (style == 2) dospic_eoi_sti(v, 1);
    uint8_t b = device_in(v, 0x60);
    CHECK(!(device_in(v, 0x64) & 1));
    CHECK(!(v->monitor.pic[0].irr & 2) && !(v->irq.owed & 2));
    if (style == 1) CHECK(device_in(v, 0x60) == b);
    /* Re-entering the monitor, enabling the controller again and an
     * early EOI/STI cannot reassert OBF or reflect this consumed byte. */
    device_out(v, 0x64, 0xAE);
    step(v, 0x20, 0);
    CHECK(v->monitor.stats.delivered[1] == delivered && !(device_in(v, 0x64) & 1));
    CHECK(g->count < sizeof(g->bytes));
    g->bytes[g->count++] = b;
    if (b == 0xE0) g->prefix = 0x80;
    else {
        unsigned key = (b & 0x7F) | g->prefix;
        if (b & 0x80) { g->table[key] = 0; g->breaks[key]++; }
        else { g->table[key] = 1; g->makes[key]++; }
        g->prefix = 0;
    }
    if (style != 2) device_out(v, 0x20, 0x20);
    kbdloss_iret(v, mode);
}
static void dukekeys_drain(struct dosvm *v, unsigned mode, unsigned style, struct dukekeys_guest *g)
{
    /* No clock advance: a queued break is eligible as soon as its previous
     * handler returns, even with zero foreground instructions. */
    for (unsigned spin = 0; spin <= DOSVM_KBD_BYTES && (v->kbd.count || dosvm_irq_held(v, 1)); spin++) {
        step(v, 0x20, 0);
        if (dosvm_irq_held(v, 1)) dukekeys_take(v, mode, style, g);
    }
    CHECK(!v->kbd.count && !dosvm_irq_held(v, 1));
    CHECK(!(v->monitor.pic[0].irr & 2) && !(v->irq.owed & 2));
}
static struct dosvm *dukekeys_vm(unsigned mode)
{
    struct keyhold_guest unused;
    struct dosvm *v = keyhold_vm(mode, &unused);
    CHECK(dosvm_input_focus(v->info.key, true));
    return v;
}
static void test_dukekeys(void)
{
    uint64_t calibration = g_tsc_per_ms;
    static const unsigned durations[] = {1000, 50000, 499000, 800000};
    unsigned cases = 0;
    for (unsigned calibrated = 0; calibrated < 2; calibrated++)
    for (unsigned mode = 0; mode < 6; mode++)
    for (unsigned style = 0; style < 3; style++)
    for (unsigned right = 0; right < 2; right++)
    for (unsigned duration = 0; duration < ARRAY_SIZE(durations); duration++) {
        g_tsc_per_ms = calibrated ? 1000 : 0;
        struct dosvm *v = dukekeys_vm(mode);
        struct dukekeys_guest g = {0};
        unsigned code = right ? 0x11D : 0x1D, key = right ? 0x9D : 0x1D;
        dukekeys_event(v, code, 1);
        dukekeys_event(v, code, 1); /* duplicate transition is not typematic */
        dukekeys_drain(v, mode, style, &g);
        unsigned make_bytes = right ? 2 : 1;
        CHECK(g.count == make_bytes && g.makes[key] == 1 && g.table[key]);
        pit_advance_us(v, durations[duration]);
        step(v, 0x20, 0);
        CHECK(g.count == make_bytes && v->monitor.stats.delivered[1] == make_bytes);
        /* Device repeat bytes alone can cause more makes. Even an 800 ms
         * Ctrl hold has no VM-generated repeats. Mix movement and Ctrl. */
        dukekeys_event(v, 0x148, 1); dukekeys_event(v, 0x148, 2);
        dukekeys_event(v, 0x148, 0);
        dukekeys_event(v, code, 0); dukekeys_event(v, code, 0);
        dukekeys_drain(v, mode, style, &g);
        static const uint8_t left[] = {0x1D,0xE0,0x48,0xE0,0x48,0xE0,0xC8,0x9D};
        static const uint8_t right_bytes[] = {0xE0,0x1D,0xE0,0x48,0xE0,0x48,0xE0,0xC8,0xE0,0x9D};
        const uint8_t *expected = right ? right_bytes : left;
        unsigned count = right ? sizeof(right_bytes) : sizeof(left);
        CHECK(g.count == count && !memcmp(g.bytes, expected, count));
        CHECK(g.makes[key] == 1 && g.breaks[key] == 1 && !g.table[key]);
        CHECK(g.makes[0xC8] == 2 && g.breaks[0xC8] == 1 && !g.table[0xC8]);
        CHECK(v->monitor.stats.delivered[1] == count && v->kbd.stats.raised == count);
        CHECK(!v->kbd.stats.drops && !v->kbd.stats.paced && !v->key_count);
        /* Idle port reads retain the last break, without OBF or another IRQ. */
        for (unsigned i = 0; i < 4; i++) {
            CHECK(device_in(v, 0x60) == 0x9D && !(device_in(v, 0x64) & 1));
            pit_advance_us(v, 500000); step(v, 0x20, 0);
        }
        CHECK(v->monitor.stats.delivered[1] == count && !v->kbd.count);
        destroy(v, true); empty(); cases++;
    }
    g_tsc_per_ms = calibration;
    printf("fx-dukekeys: %u Ctrl tap/long-press replays, left/right, six IRQ routes, single/double-read/EOI-first handlers, device repeats only PASS\n", cases);
}
static void test_dukekeys_boundaries(void)
{
    uint64_t calibration = g_tsc_per_ms; g_tsc_per_ms = 0;
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dukekeys_vm(mode);
        struct dukekeys_guest g = {0};
        /* IF-clear backlog, both Ctrl keys, other keys, preserved prefixes. */
        op1(v, 0xFA);
        dukekeys_event(v, 0x1D, 1); dukekeys_event(v, 0x11D, 1);
        dukekeys_event(v, 0x1E, 1); dukekeys_event(v, 0x1D, 0);
        dukekeys_event(v, 0x1E, 0); dukekeys_event(v, 0x11D, 0);
        step(v, 0x20, 0); CHECK(!dosvm_irq_held(v, 1));
        op1(v, 0xFB); cur.tf.eip++;
        dukekeys_drain(v, mode, 0, &g);
        static const uint8_t backlog[] = {0x1D,0xE0,0x1D,0x1E,0x9D,0x9E,0xE0,0x9D};
        CHECK(g.count == sizeof(backlog) && !memcmp(g.bytes, backlog, sizeof(backlog)));
        CHECK(g.makes[0x1D] == 1 && g.breaks[0x1D] == 1 && !g.table[0x1D]);
        CHECK(g.makes[0x9D] == 1 && g.breaks[0x9D] == 1 && !g.table[0x9D]);
        /* While the first IRQ is in service but unread, queue a release
         * and more input. No second request for the already signaled byte. */
        dukekeys_event(v, 0x1D, 1); step(v, 0x20, 0);
        CHECK(dosvm_irq_held(v, 1));
        dospic_eoi_sti(v, 1);
        uint32_t delivered = v->monitor.stats.delivered[1], raised = v->kbd.stats.raised;
        dukekeys_event(v, 0x1D, 0); dukekeys_event(v, 0x30, 1); dukekeys_event(v, 0x30, 0);
        device_out(v, 0x64, 0xAE);
        CHECK(!(v->irq.owed & 2) && !(v->monitor.pic[0].irr & 2));
        CHECK(v->kbd.stats.raised == raised);
        /* Host scheduling can keep the handler off CPU beyond the generic
         * 50 ms ISR accounting limit. This is still the same IRQ1 byte. */
        g_ticks += DPMI_ISR_WAIT_MS + 1;
        step(v, 0x20, 0); CHECK(v->monitor.stats.delivered[1] == delivered);
        CHECK(dosvm_irq_held(v, 1));
        dukekeys_take(v, mode, 2, &g); dukekeys_drain(v, mode, 0, &g);
        CHECK(g.makes[0x1D] == 2 && g.breaks[0x1D] == 2 && !g.table[0x1D]);
        /* Focus loss/resync emits only releases. Refocusing cannot replay
         * makes; repeats from the old focus are rejected until a new press. */
        dukekeys_event(v, 0x11D, 1); dukekeys_drain(v, mode, 0, &g);
        CHECK(dosvm_input_focus(v->info.key, false));
        CHECK(dosvm_input_focus(v->info.key, true));
        struct ciuki_input_event repeat = {.type=CIUKI_INPUT_KEY, .code=0x11D, .value=2};
        CHECK(!dosvm_input_event(v->info.key, &repeat));
        struct ciuki_input_event resync = {.type=CIUKI_INPUT_RESYNC};
        CHECK(dosvm_input_event(v->info.key, &resync));
        CHECK(dosvm_input_event(v->info.key, &resync));
        dukekeys_event(v, 0x11D, 0); dukekeys_drain(v, mode, 0, &g);
        CHECK(g.makes[0x9D] == 2 && g.breaks[0x9D] == 2 && !g.table[0x9D]);
        CHECK(v->monitor.stats.delivered[1] == g.count && v->kbd.stats.raised == g.count);
        CHECK(!v->kbd.stats.drops && !v->kbd.stats.paced);
        destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration;
    puts("fx-dukekeys boundaries: IF-clear backlog, simultaneous Ctrl, pending/unread ISR, EOI/STI, focus/resync, no replayed makes in six IRQ routes PASS");
}
static void test_dukekeys_fullscreen(void)
{
    static const unsigned modifiers[] = {0x1D,0x11D,0x38,0x138};
    for (unsigned mode = 0; mode < 6; mode++)
    for (unsigned state = 0; state < 3; state++) {
        struct dosvm *v = dukekeys_vm(mode);
        struct dukekeys_guest g = {0};
        /* The lease transport is a fixture; the hook and desktop relay
         * are production. Queue while active, mode-switch-held or returning. */
        fullscreen_owner = v; v->fullscreen = true;
        v->fullscreen_hold = state == 1; fullscreen_return = state == 2;
        for (unsigned i = 0; i < ARRAY_SIZE(modifiers); i++) {
            unsigned code = modifiers[i];
            for (unsigned edge = 0; edge < 3; edge++) {
                int value = edge == 0 ? 1 : edge == 1 ? 2 : 0;
                bool consumed = dosvm_fullscreen_input(INPUT_KEY, code, value);
                CHECK(consumed == (value == 2));
                /* The desktop needs modifier edges too, then the focused
                 * DOS Box forwards them. One repeat must take one path. */
                if (!consumed) dukekeys_event(v, code, value);
            }
        }
        v->fullscreen_hold = fullscreen_return = v->fullscreen = false;
        fullscreen_owner = 0;
        dukekeys_drain(v, mode, 0, &g);
        static const uint8_t expected[] = {
            0x1D,0x1D,0x9D,0xE0,0x1D,0xE0,0x1D,0xE0,0x9D,
            0x38,0x38,0xB8,0xE0,0x38,0xE0,0x38,0xE0,0xB8};
        CHECK(g.count == sizeof(expected) && !memcmp(g.bytes, expected, sizeof(expected)));
        for (unsigned i = 0; i < ARRAY_SIZE(modifiers); i++) {
            unsigned key = (modifiers[i] & 0x7F) | (modifiers[i] & 0x100 ? 0x80 : 0);
            CHECK(g.makes[key] == 2 && g.breaks[key] == 1 && !g.table[key]);
        }
        CHECK(v->monitor.stats.delivered[1] == g.count && !v->kbd.stats.drops);
        dosvm_fullscreen_input(INPUT_RESYNC, 0, 0);
        destroy(v, true); empty();
    }
    puts("fx-dukekeys full-screen: left/right Ctrl/Alt, device repeat through hook plus desktop relay, active/held/returning leases, six IRQ routes PASS");
}
static void test_dukekeys_overflow(void)
{
    uint64_t calibration = g_tsc_per_ms; g_tsc_per_ms = 0;
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dukekeys_vm(mode);
        struct dukekeys_guest g = {0};
        dukekeys_event(v, 0x1D, 1); dukekeys_event(v, 0x11D, 1);
        unsigned repeats = 0;
        while (repeats < DOSVM_KBD_BYTES && dosvm_kbd_event(v, 0x11D, 2)) repeats++;
        CHECK(repeats < DOSVM_KBD_BYTES && v->kbd.stats.drops == 2);
        unsigned queued = v->kbd.count;
        /* Commands must not spend release capacity either. */
        for (unsigned n = 0; n < DOSVM_KBD_BYTES; n++) {
            uint32_t reply = 0xEE;
            if (dosvm_kbd_port(v, 0x60, 1, true, &reply, 0)) break;
            queued++;
        }
        dukekeys_event(v, 0x1D, 0); dukekeys_event(v, 0x11D, 0);
        CHECK(v->kbd.count == queued + 3);
        dukekeys_drain(v, mode, 0, &g);
        CHECK(g.makes[0x1D] == 1 && g.breaks[0x1D] == 1 && !g.table[0x1D]);
        CHECK(g.makes[0x9D] == repeats + 1 && g.breaks[0x9D] == 1 && !g.table[0x9D]);
        CHECK(g.bytes[g.count - 3] == 0x9D && g.bytes[g.count - 2] == 0xE0 && g.bytes[g.count - 1] == 0x9D);
        CHECK(v->monitor.stats.delivered[1] == g.count);
        destroy(v, true); empty();
        /* The bound covers every valid simultaneously held key, including
         * complete four-byte Print Screen release and all E0 prefixes. */
        v = dukekeys_vm(mode); memset(&g, 0, sizeof(g));
        for (unsigned ext = 0; ext < 2; ext++)
            for (unsigned scan = 1; scan < 128; scan++) dukekeys_event(v, (ext << 8) | scan, 1);
        while (dosvm_kbd_event(v, 0x1D, 2)) {}
        uint32_t drops = v->kbd.stats.drops;
        CHECK(dosvm_input_focus(v->info.key, false));
        CHECK(v->kbd.stats.drops == drops && !v->kbd.stats.flushed);
        dukekeys_drain(v, mode, 0, &g);
        for (unsigned i = 0; i < sizeof(v->kbd.held); i++) CHECK(!v->kbd.held[i]);
        CHECK(g.breaks[0x1D] == 1 && g.breaks[0x9D] == 1 && !g.table[0x1D] && !g.table[0x9D]);
        CHECK(v->monitor.stats.delivered[1] == g.count);
        destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration;
    puts("fx-dukekeys overflow: repeat/command flood preserves Ctrl releases; every held key released on focus loss without flushing, six IRQ routes PASS");
}
