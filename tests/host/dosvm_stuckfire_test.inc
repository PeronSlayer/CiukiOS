/* fx-stuckfire: a mouse button or key release always reaches the DOS game,
 * in order. Production full-screen hook, window transport, virtual 8042,
 * PIC/IRQ routes and INT 33h; the display transaction is the production
 * firmware-VBE pin (dosvm_fullscreen_vbe_begin/end) or the hold/return flags
 * it and the return set. No game code or payload.
 * SPDX-License-Identifier: GPL-2.0-only */

/* An event as the desktop routes it: the kernel input queue's source,
 * sequence and time (desktop_input_event), or only the desktop's time for
 * an edge its shell held back (desk_route_key). */
static struct ciuki_input_event stuckfire_relayed(uint32_t type, int32_t code, int32_t value, uint32_t source)
{
    static uint32_t sequence = 1000;
    return (struct ciuki_input_event){.type=type, .code=code, .value=value, .source=source,
        .sequence=source ? ++sequence : 0, .monotonic_ns=(uint64_t)g_ticks*1000000u + 1};
}
/* fx-stuckfire r2: the merged queue's physical state (drivers/i8042.c
 * input_physical_snapshot in the kernel). Invalid unless a test sets it, so
 * every other DOS VM test runs without re-synchronisation. */
static struct input_physical stuckfire_physical;
static bool stuckfire_physical_valid;
bool input_physical_snapshot(struct input_physical *out)
{
    if (!stuckfire_physical_valid) return false;
    *out = stuckfire_physical;
    return true;
}
static void stuckfire_physical_key(unsigned code, bool down, uint32_t sequence)
{
    static const uint16_t codes[INPUT_SHIFT_KEYS] = INPUT_SHIFT_CODES;
    if (down) stuckfire_physical.down[code >> 3] |= (uint8_t)(1u << (code & 7));
    else {
        stuckfire_physical.down[code >> 3] &= (uint8_t)~(1u << (code & 7));
        for (unsigned i = 0; i < INPUT_SHIFT_KEYS; i++) if (codes[i] == code) stuckfire_physical.modifier_up[i] = sequence;
    }
    stuckfire_physical.sequence = sequence;
    stuckfire_physical_valid = true;
}
static bool stuckfire_held(const struct dosvm *v, unsigned code)
{ return v->kbd.held[code >> 3] & (1u << (code & 7)); }
/* The bytes queued in the VM's 8042 from position `from` on. */
static unsigned stuckfire_queued(const struct dosvm *v, unsigned from, uint8_t *out, unsigned max)
{
    unsigned n = 0;
    for (unsigned i = from; i < v->kbd.count && n < max; i++) out[n++] = v->kbd.bytes[(v->kbd.head + i) % DOSVM_KBD_BYTES];
    return n;
}
static uint8_t stuckfire_bda(struct dosvm *v)
{ uint8_t b = 0; CHECK(!dosvm_read(v, 0x417, &b, 1)); return b; }
static unsigned stuckfire_status(struct dosvm *v)
{ struct v86_frame f = vf(3, 0, 0, 0); CHECK(!dosvm_mouse_bios(v, &f)); return f.tf.ebx & 7; }
static unsigned stuckfire_count(struct dosvm *v, unsigned fn, unsigned button)
{ struct v86_frame f = vf(fn, button, 0, 0); CHECK(!dosvm_mouse_bios(v, &f)); return (uint16_t)f.tf.ebx; }
static int stuckfire_mickeys(struct dosvm *v)
{ struct v86_frame f = vf(0xB, 0, 0, 0); CHECK(!dosvm_mouse_bios(v, &f)); return (int16_t)f.tf.ecx; }
static bool stuckfire_no_keys(const struct dosvm *v)
{
    for (unsigned i = 0; i < sizeof(v->kbd.held); i++) if (v->kbd.held[i]) return false;
    return true;
}

/* Trial boot 96: Duke Nukem 3D at 800x600 flips through the VBE 2.0 PM
 * display-start entry once per frame, under the firmware pin. A release
 * that arrives inside a pin, a mode set or a return reaches INT 33h. */
static void test_stuckfire_fullscreen_mouse(void)
{
    unsigned cases = 0;
    for (unsigned pin = 0; pin < 4; pin++)        /* none, firmware VBE pin, hold flag, return */
    for (unsigned button = 0; button < 3; button++)
    for (unsigned source = 0; source < 2; source++) {   /* press inside or outside the pin */
        struct dosvm *v = create(); struct dosvm_key key = dosvm_key(v);
        CHECK(dosvm_input_focus(key, true));
        fullscreen_owner = v; v->fullscreen = true;
        int pinned = 0;
        if (source) {
            CHECK(dosvm_fullscreen_input(INPUT_BTN, (uint16_t)button, 1));
            CHECK(v->mouse.buttons == 1u << button && stuckfire_status(v) == 1u << button);
        }
        if (pin == 1) { pinned = dosvm_fullscreen_vbe_begin(v); CHECK(pinned == 1 && v->fullscreen_hold); }
        if (pin == 2) v->fullscreen_hold = true;
        if (pin == 3) fullscreen_return = true;
        if (!source) CHECK(dosvm_fullscreen_input(INPUT_BTN, (uint16_t)button, 1));
        CHECK(dosvm_fullscreen_input(INPUT_REL, INPUT_X, 7));
        CHECK(dosvm_fullscreen_input(INPUT_BTN, (uint16_t)button, 0));
        CHECK(!v->mouse.buttons);
        if (pin == 1) dosvm_fullscreen_vbe_end(v, pinned);
        v->fullscreen_hold = false; fullscreen_return = false;
        /* The game's next poll sees the button up, both counters, the motion. */
        CHECK(stuckfire_status(v) == 0);
        CHECK(stuckfire_count(v, 5, button) == 1 && stuckfire_count(v, 6, button) == 1);
        CHECK(stuckfire_mickeys(v) == 7);
        CHECK(v->input_audit.presses[button] == 1 && v->input_audit.releases[button] == 1);
        CHECK(v->input_audit.merged[button] == (source ? 0u : 1u));
        v->fullscreen = false; fullscreen_owner = NULL;
        destroy(v, true); empty(); cases++;
    }
    printf("fx-stuckfire full-screen mouse: %u release-in-pin cases (firmware VBE pin, mode hold, return; 3 buttons) PASS\n", cases);
}

/* Window mode: taps shorter than one 03h poll, a held button across focus
 * loss and return, and a release with the pointer away from the capture. */
static void test_stuckfire_window_mouse(void)
{
    struct dosvm *v = create(); struct dosvm_key key = dosvm_key(v);
    CHECK(dosvm_input_focus(key, true));
    struct ciuki_input_event move = stuckfire_relayed(CIUKI_INPUT_MOTION, 0, 100, INPUT_NATIVE); move.value2 = 100;
    CHECK(dosvm_input_event(key, &move));
    for (unsigned round = 0; round < 4; round++) {
        /* A tap between two polls: 03h sees nothing (as with any driver),
         * 05h/06h count it, the button ends up and the ledger merges it. */
        struct ciuki_input_event b = stuckfire_relayed(CIUKI_INPUT_BUTTON, 1, 1, round & 1 ? 3 : 1);
        CHECK(dosvm_input_event(key, &b) && v->mouse_captured);
        b.value = 0; CHECK(dosvm_input_event(key, &b));
        CHECK(stuckfire_status(v) == 0);
        CHECK(stuckfire_count(v, 5, 0) == 1 && stuckfire_count(v, 6, 0) == 1);
        CHECK(v->input_audit.merged[0] == round + 1);
    }
    /* Polled press: not merged. */
    struct ciuki_input_event right = stuckfire_relayed(CIUKI_INPUT_BUTTON, 2, 1, INPUT_USB);
    CHECK(dosvm_input_event(key, &right) && stuckfire_status(v) == 2);
    right.value = 0; CHECK(dosvm_input_event(key, &right) && stuckfire_status(v) == 0);
    CHECK(v->input_audit.merged[1] == 0 && v->input_audit.presses[1] == 1 && v->input_audit.releases[1] == 1);
    /* Held across focus loss: the loss releases it; the physical release
     * that arrives after the return is not a transition; nothing re-presses. */
    struct ciuki_input_event left = stuckfire_relayed(CIUKI_INPUT_BUTTON, 1, 1, INPUT_NATIVE);
    CHECK(dosvm_input_event(key, &left) && v->mouse.buttons == 1);
    CHECK(dosvm_input_focus(key, false));
    CHECK(!v->mouse.buttons && stuckfire_status(v) == 0);
    CHECK(v->input_audit.forced[0] == 1 && v->input_audit.held_buttons_at[DOSVM_RELEASE_FOCUS] == 1);
    left.value = 0;
    CHECK(!dosvm_input_event(key, &left) && !v->input_audit.refused[0]);   /* unfocused: refused, nothing held */
    CHECK(dosvm_input_focus(key, true));
    CHECK(dosvm_input_event(key, &left) && !v->mouse.buttons && !v->mouse_captured);
    /* A release always reaches a button the VM holds, captured or not. */
    move.value = 120; CHECK(dosvm_input_event(key, &move));
    left.value = 1; CHECK(dosvm_input_event(key, &left) && v->mouse.buttons == 1);
    v->mouse_captured = false;
    left.value = 0; CHECK(dosvm_input_event(key, &left) && !v->mouse.buttons);
    /* A RESYNC through the window releases and counts. */
    left.value = 1; CHECK(dosvm_input_event(key, &left) && v->mouse.buttons == 1);
    struct ciuki_input_event sync = stuckfire_relayed(CIUKI_INPUT_RESYNC, 0, 0, INPUT_NATIVE);
    CHECK(dosvm_input_event(key, &sync) && !v->mouse.buttons && !v->mouse_captured);
    CHECK(v->input_audit.releases_at[DOSVM_RELEASE_RESYNC] == 1 && v->input_audit.held_buttons_at[DOSVM_RELEASE_RESYNC] == 1);
    destroy(v, true); empty();
    puts("fx-stuckfire window mouse: sub-poll taps (PS/2 and USB sources), held button across focus loss/return, uncaptured release, resync PASS");
}

/* A status saved while a button was down and restored after its release
 * must not press it again (INT 33h 16h/17h). */
static void test_stuckfire_restore(bool bits32)
{
    struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits32);
    uint16_t data = cur.tf.ds;
    mouse_int33_pm(v, data, 0, 0, 0, 0, 0);
    dosvm_mouse_event(v, 0, 0, 1);
    mouse_int33_pm(v, data, 0x16, 0, 0, 0x800, DATA_SEG);
    dosvm_mouse_event(v, 0, 0, 0);
    mouse_int33_pm(v, data, 0x17, 0, 0, 0x800, DATA_SEG);
    CHECK(!v->mouse.buttons && v->input_audit.restore_kept == 1);
    mouse_int33_pm(v, data, 3, 0, 0, 0, 0);
    CHECK(!(rmcs16(v, 0x10) & 7));
    /* And the reverse: held now, saved up. */
    mouse_int33_pm(v, data, 0x16, 0, 0, 0x800, DATA_SEG);
    dosvm_mouse_event(v, 0, 0, 2);
    mouse_int33_pm(v, data, 0x17, 0, 0, 0x800, DATA_SEG);
    CHECK(v->mouse.buttons == 2 && v->input_audit.restore_kept == 2);
    v->vbe_mode = 0; destroy(v, true); empty();
}

/* Trial: Ctrl (Fire) and Alt (Strafe) reached a full-screen VM twice, once
 * through the hook and once through the desktop's focused DOS Box. */
static void test_stuckfire_relay(void)
{
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 6; mode++)
    for (unsigned state = 0; state < 3; state++) {      /* active, held, returning */
        struct dosvm *v = dukekeys_vm(mode);
        struct dosvm_key key = v->info.key;
        struct dukekeys_guest g = {0};
        fullscreen_owner = v; v->fullscreen = true;
        v->fullscreen_hold = state == 1; fullscreen_return = state == 2;
        /* Ctrl tap: the desktop's copies come after the real release. */
        CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x1D, 1));
        CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x1D, 0));
        struct ciuki_input_event e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x1D, 1, INPUT_NATIVE);
        CHECK(dosvm_input_event(key, &e));
        e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x1D, 0, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));
        /* Alt tap: the shell held the make back and sends it with the release. */
        CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x38, 1));
        CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x38, 0));
        e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x38, 1, 0); CHECK(dosvm_input_event(key, &e));
        e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x38, 0, INPUT_USB); CHECK(dosvm_input_event(key, &e));
        /* Right Ctrl tap whose release copy never comes. */
        CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x11D, 1));
        CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x11D, 0));
        e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x11D, 1, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));
        CHECK(stuckfire_no_keys(v));
        /* W held while the desktop's copy of an earlier RESYNC arrives. */
        CHECK(dosvm_fullscreen_input(INPUT_KEY, 0x11, 1));
        e = stuckfire_relayed(CIUKI_INPUT_RESYNC, 0, 0, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));
        CHECK(v->kbd.held[0x11 >> 3] & (1u << (0x11 & 7)));
        CHECK(dosvm_fullscreen_input(INPUT_KEY, 0x11, 0));
        /* The DOS Box program's own keys (paste: Alt+keypad) still type. */
        static const struct { unsigned code; int value; } paste[] = {{0x38,1},{0x4F,1},{0x4F,0},{0x38,0}};
        for (unsigned i = 0; i < ARRAY_SIZE(paste); i++) {
            struct ciuki_input_event p = {.type=CIUKI_INPUT_KEY, .code=(int32_t)paste[i].code, .value=paste[i].value};
            CHECK(dosvm_input_event(key, &p));
        }
        CHECK(v->input_audit.relay_ignored == 6);
        v->fullscreen_hold = fullscreen_return = v->fullscreen = false; fullscreen_owner = 0;
        /* Out of full screen the window transport applies again. */
        e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x1D, 1, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));
        e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x1D, 0, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));
        dukekeys_drain(v, mode, 0, &g);
        static const uint8_t expected[] = {0x1D,0x9D, 0x38,0xB8, 0xE0,0x1D,0xE0,0x9D, 0x11,0x91,
                                           0x38,0x4F,0xCF,0xB8, 0x1D,0x9D};
        CHECK(g.count == sizeof(expected) && !memcmp(g.bytes, expected, sizeof(expected)));
        for (unsigned i = 0; i < 256; i++) CHECK(!g.table[i]);
        CHECK(stuckfire_no_keys(v) && v->monitor.stats.delivered[1] == g.count && !v->kbd.stats.drops);
        CHECK(v->input_audit.makes[DOSVM_KEYCLASS_MOD] == 5 && v->input_audit.breaks[DOSVM_KEYCLASS_MOD] == 5);
        dosvm_fullscreen_input(INPUT_RESYNC, 0, 0);
        destroy(v, true); empty(); cases++;
    }
    printf("fx-stuckfire relay: %u cases, Ctrl/Alt desktop copies after the hook's edges, held-back Alt, lost release copy, late RESYNC copy, paste kept, six IRQ routes PASS\n", cases);
}

/* An IRQ 1 handler that disables the keyboard interface (8042 ADh or the
 * command byte's bit 4) keeps the keys typed meanwhile, in order. */
static void test_stuckfire_inhibit(void)
{
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 6; mode++)
    for (unsigned how = 0; how < 2; how++) {     /* ADh/AEh, or command byte 60h */
        struct dosvm *v = dukekeys_vm(mode);
        struct dukekeys_guest g = {0};
        dukekeys_event(v, 0x1D, 1); dukekeys_drain(v, mode, 0, &g);
        CHECK(g.count == 1 && g.table[0x1D]);
        uint8_t command = v->kbd.command;
        if (how) { device_out(v, 0x64, 0x60); device_out(v, 0x60, command | 0x10); }
        else device_out(v, 0x64, 0xAD);
        CHECK(!v->kbd.enabled);
        dukekeys_event(v, 0x1D, 0);                       /* Fire released while inhibited */
        dukekeys_event(v, 0x1E, 1); dukekeys_event(v, 0x1E, 0);
        dukekeys_event(v, 0x148, 1); dukekeys_event(v, 0x148, 0);
        step(v, 0x20, 0);
        CHECK(!(device_in(v, 0x64) & 1) && !dosvm_irq_held(v, 1) && !v->kbd.count);
        CHECK(v->kbd.ahead_count == 5 && v->input_audit.deferred == 5 && !v->kbd.stats.drops);
        if (how) { device_out(v, 0x64, 0x60); device_out(v, 0x60, command & ~0x10u); }
        else device_out(v, 0x64, 0xAE);
        CHECK(v->kbd.enabled && !v->kbd.ahead_count);
        dukekeys_drain(v, mode, 0, &g);
        static const uint8_t expected[] = {0x1D, 0x9D, 0x1E, 0x9E, 0xE0, 0x48, 0xE0, 0xC8};
        CHECK(g.count == sizeof(expected) && !memcmp(g.bytes, expected, sizeof(expected)));
        CHECK(!g.table[0x1D] && !g.table[0x1E] && !g.table[0xC8] && stuckfire_no_keys(v));
        /* A focus loss while inhibited: the breaks wait behind the kept keys. */
        if (how) { device_out(v, 0x64, 0x60); device_out(v, 0x60, command | 0x10); }
        else device_out(v, 0x64, 0xAD);
        dukekeys_event(v, 0x11, 1);
        CHECK(dosvm_input_focus(v->info.key, false));
        CHECK(v->kbd.ahead_count == 2 && v->input_audit.key_forced[DOSVM_KEYCLASS_STD] == 1);
        CHECK(dosvm_input_focus(v->info.key, true));
        if (how) { device_out(v, 0x64, 0x60); device_out(v, 0x60, command & ~0x10u); }
        else device_out(v, 0x64, 0xAE);
        dukekeys_drain(v, mode, 0, &g);
        CHECK(g.count == sizeof(expected) + 2 && g.bytes[g.count - 2] == 0x11 && g.bytes[g.count - 1] == 0x91);
        CHECK(!g.table[0x11] && v->monitor.stats.delivered[1] == g.count);
        destroy(v, true); empty(); cases++;
    }
    printf("fx-stuckfire inhibit: %u cases, releases typed while the guest disabled the 8042 interface arrive in order, six IRQ routes PASS\n", cases);
}

/* Make/break pairs shorter than one IRQ 1 handler pass: every byte reaches
 * the game in order, the key table ends empty, and the ledger counts them. */
static void test_stuckfire_pacing(void)
{
    static const unsigned codes[] = {0x1D, 0x11, 0x148, 0x39, 0x11D, 0x38, 0x1E, 0x14D};
    for (unsigned mode = 0; mode < 6; mode++) {
        struct dosvm *v = dukekeys_vm(mode);
        struct dukekeys_guest g = {0};
        unsigned bytes = 0;
        for (unsigned round = 0; round < 4; round++)
            for (unsigned i = 0; i < ARRAY_SIZE(codes); i++) {
                dukekeys_event(v, codes[i], 1); dukekeys_event(v, codes[i], 0);
                bytes += codes[i] & 0x100 ? 4 : 2;
            }
        dukekeys_drain(v, mode, 0, &g);
        CHECK(g.count == bytes && v->monitor.stats.delivered[1] == bytes);
        for (unsigned i = 0; i < 256; i++) CHECK(!g.table[i]);
        CHECK(g.makes[0x1D] == 4 && g.breaks[0x1D] == 4 && g.makes[0x9D] == 4 && g.breaks[0x9D] == 4);
        const struct dosvm_input_audit *a = &v->input_audit;
        CHECK(a->makes[DOSVM_KEYCLASS_MOD] == 12 && a->breaks[DOSVM_KEYCLASS_MOD] == 12);
        CHECK(a->makes[DOSVM_KEYCLASS_EXT] == 8 && a->breaks[DOSVM_KEYCLASS_EXT] == 8);
        CHECK(a->makes[DOSVM_KEYCLASS_STD] == 12 && a->breaks[DOSVM_KEYCLASS_STD] == 12);
        CHECK(!a->key_dropped[0] && !a->key_dropped[1] && !a->key_dropped[2] && !a->make_dropped);
        destroy(v, true); empty();
    }
    puts("fx-stuckfire pacing: 32 sub-handler make/break pairs per route, modifiers, E0 and ordinary keys, six IRQ routes PASS");
}

/* The return to the window: the hook owns the VM through the adapter
 * restore (display_fullscreen_end). A press there must not outlive the
 * owner: after the clear its release goes through the desktop, which never
 * saw the press. Production enter/leave; the restore is the seam's. */
static unsigned stuckfire_return_case;
static void stuckfire_return_input(void)
{
    if (stuckfire_return_case & 1) CHECK(dosvm_fullscreen_input(INPUT_BTN, INPUT_LEFT, 1));
    if (stuckfire_return_case & 2) CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x1D, 1));   /* Fire: Ctrl */
    if (stuckfire_return_case & 4) CHECK(dosvm_fullscreen_input(INPUT_KEY, 0x11, 1));
}
static void test_stuckfire_return(void)
{
    unsigned cases = 0;
    window_fixtures();
    for (stuckfire_return_case = 1; stuckfire_return_case < 8; stuckfire_return_case++) {
        struct ciuki_dosvm_command w; CHECK(!create_window(0, "Stuckfire return", &w));
        struct dosvm_key key = {w.id, w.generation}; struct dosvm *v = dosvm_lookup(key); CHECK(v);
        unsigned buttons = stuckfire_return_case & 1, keys = !!(stuckfire_return_case & 2) + !!(stuckfire_return_case & 4);
        CHECK(dosvm_input_focus(key, true)); v->fullscreen_parked = true;
        int10(v, 3, 0, 0, 0);
        CHECK(!dosvm_fullscreen_enter(key) && dosvm_fullscreen_active(key));
        hardware = card_bus; vga_hardware_load(&v->vga, &hardware);
        unsigned base = v->kbd.count;
        fs_end_hook = stuckfire_return_input;
        CHECK(!dosvm_fullscreen_leave(key, false));
        fs_end_hook = 0;
        CHECK(!dosvm_fullscreen_active(key) && !fullscreen_return);
        /* Nothing the hook applied during the restore is still held. */
        CHECK(!v->mouse.buttons && stuckfire_no_keys(v));
        CHECK(stuckfire_count(v, 5, 0) == buttons && stuckfire_count(v, 6, 0) == buttons);
        const struct dosvm_input_audit *a = &v->input_audit;
        CHECK(a->releases_at[DOSVM_RELEASE_FULLSCREEN] == 2);   /* entry and return */
        CHECK(a->held_buttons_at[DOSVM_RELEASE_FULLSCREEN] == buttons && a->held_keys_at[DOSVM_RELEASE_FULLSCREEN] == keys);
        CHECK(a->forced[0] == buttons);
        /* The physical releases now reach the window path: no transition. */
        struct ciuki_input_event e = stuckfire_relayed(CIUKI_INPUT_BUTTON, 1, 0, INPUT_NATIVE);
        CHECK(dosvm_input_event(key, &e) && !v->mouse.buttons && a->releases[0] == buttons && !a->refused[0]);
        e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x1D, 0, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));
        e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x11, 0, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));
        CHECK(stuckfire_no_keys(v) && a->breaks[DOSVM_KEYCLASS_MOD] == !!(stuckfire_return_case & 2));
        /* The guest's 8042 queue: the makes as typed, then the return's
         * breaks (dosvm_kbd_release walks the codes upwards), nothing else. */
        uint8_t bytes[8], expected[8]; unsigned n = 0, m = 0;
        CHECK(v->kbd.count >= base && v->kbd.count - base <= sizeof(bytes));
        for (unsigned i = base; i < v->kbd.count && n < sizeof(bytes); i++)
            bytes[n++] = v->kbd.bytes[(v->kbd.head + i) % DOSVM_KBD_BYTES];
        if (stuckfire_return_case & 2) expected[m++] = 0x1D;
        if (stuckfire_return_case & 4) expected[m++] = 0x11;
        if (stuckfire_return_case & 4) expected[m++] = 0x91;
        if (stuckfire_return_case & 2) expected[m++] = 0x9D;
        CHECK(n == m && !memcmp(bytes, expected, m));
        CHECK(!dosvm_fullscreen_input(INPUT_RESYNC, 0, 0));   /* the hook's own Ctrl state, for later tests */
        struct ciuki_input_event pending; while (dosvm_fullscreen_desktop_event(&pending)) {}
        w = command_for(key.id, key.generation); CHECK(!finish_test_vm(&w, sizeof(w))); empty(); cases++;
    }
    printf("fx-stuckfire return: %u cases, button and keys pressed during the adapter restore are released with the owner PASS\n", cases);
}

/* The session record: counts, what was held at the stop, once per VM. */
static void test_stuckfire_record(void)
{
    struct dosvm *v = create(); struct dosvm_key key = dosvm_key(v);
    CHECK(dosvm_input_focus(key, true));
    fullscreen_owner = v; v->fullscreen = true;
    CHECK(dosvm_fullscreen_input(INPUT_BTN, INPUT_LEFT, 1));
    CHECK(dosvm_fullscreen_input(INPUT_BTN, INPUT_LEFT, 0));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x1D, 1));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x1D, 0));
    struct ciuki_input_event e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x1D, 1, INPUT_NATIVE);
    CHECK(dosvm_input_event(key, &e));
    CHECK(dosvm_fullscreen_input(INPUT_KEY, 0x11, 1));     /* W still down when the VM ends */
    CHECK(dosvm_fullscreen_input(INPUT_BTN, INPUT_RIGHT, 1));
    v->fullscreen = false; fullscreen_owner = NULL;
    unsigned before = input_audit_logs;
    destroy(v, true);
    CHECK(input_audit_logs == before + 4);   /* the retried destroy logs nothing more */
    CHECK(strstr(input_audit_log[0], "part=mouse press=1/1/0 release=1/0/0 forced=0/0/0 merged=1/0/0 refused=0/0/0 held_end=1 restore_kept=0"));
    CHECK(strstr(input_audit_log[1], "part=keys make=1/0/1 break=1/0/0 repeat=0/0/0"));
    CHECK(strstr(input_audit_log[2], "part=keyloss forced=0/0/0 dropped=0/0/0 make_dropped=0 deferred=0 relay_ignored=1 held_end=1 queued_end="));
    CHECK(strstr(input_audit_log[3], "part=release focus="));
    empty();
    /* A VM without input logs nothing. */
    v = create(); before = input_audit_logs; destroy(v, true); CHECK(input_audit_logs == before); empty();
    puts("fx-stuckfire record: per-button and per-class counts, relay copies, held at the stop, one record per session PASS");
}
/* fx-stuckfire r2 (lead decision 3): the window input returns with the
 * physical shift state, as VKD keeps a VM's (Windows 95 DDK
 * VKD_Reflect_Hot_Key, VKD_Set_Shift_State). Held Shift/Ctrl/Alt are
 * pressed, nothing else; the toggles land in the BIOS byte without a key; a
 * synced modifier whose release the desktop kept ends in stream order. */
static void test_stuckfire_shift_window(void)
{
    struct dosvm *v = create(); struct dosvm_key key = dosvm_key(v);
    const struct dosvm_input_audit *a = &v->input_audit;
    uint8_t bda = 0x20, bytes[16];   /* the VM had Num Lock on */
    CHECK(!dosvm_write(v, 0x417, &bda, 1)); v->kbd.shift = 0x20;
    memset(&stuckfire_physical, 0, sizeof(stuckfire_physical));
    stuckfire_physical_key(0x2A, true, 500); stuckfire_physical_key(0x11D, true, 500);
    stuckfire_physical_key(0x11, true, 500);   /* W: an ordinary key is not pressed again */
    stuckfire_physical.locks = 4; stuckfire_physical.buttons = 1;   /* Caps Lock; left button held */
    unsigned base = v->kbd.count;
    CHECK(dosvm_input_focus(key, true));
    CHECK(stuckfire_held(v, 0x2A) && stuckfire_held(v, 0x11D) && !stuckfire_held(v, 0x11) && !v->mouse.buttons);
    static const uint8_t pressed[] = {0x2A, 0xE0, 0x1D};
    CHECK(stuckfire_queued(v, base, bytes, sizeof(bytes)) == sizeof(pressed) && !memcmp(bytes, pressed, sizeof(pressed)));
    CHECK((stuckfire_bda(v) & 0x70) == 0x40 && (v->kbd.shift & 0x70) == 0x40);
    CHECK(a->shift_runs == 1 && a->shift_pressed == 2 && a->toggles_set == 1 && v->kbd.synced == ((1u << 0) | (1u << 3)));
    /* A copy of the press queued before the switch is not a second make. */
    struct ciuki_input_event e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x2A, 1, INPUT_NATIVE); e.sequence = 499;
    CHECK(dosvm_input_event(key, &e) && v->kbd.count - base == sizeof(pressed));
    /* Shift's release reaches the window: the ordinary break, in order. */
    stuckfire_physical_key(0x2A, false, 501);
    e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x2A, 0, INPUT_NATIVE); e.sequence = 501;
    CHECK(dosvm_input_event(key, &e) && !stuckfire_held(v, 0x2A));
    /* Right Ctrl's release is kept by the shell (sequence 502). A desktop
     * edge without a queue position settles nothing; the next relayed event
     * (A, 503) follows the break. */
    stuckfire_physical_key(0x11D, false, 502);
    e = (struct ciuki_input_event){.type=CIUKI_INPUT_KEY, .code=0x38, .value=1, .monotonic_ns=1};
    CHECK(dosvm_input_event(key, &e) && stuckfire_held(v, 0x11D));
    e.value = 0; CHECK(dosvm_input_event(key, &e));
    e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x1E, 1, INPUT_USB); e.sequence = 503;
    CHECK(dosvm_input_event(key, &e) && !stuckfire_held(v, 0x11D) && stuckfire_held(v, 0x1E));
    e.value = 0; e.sequence = 504; CHECK(dosvm_input_event(key, &e));
    static const uint8_t order[] = {0x2A, 0xE0, 0x1D, 0xAA, 0x38, 0xB8, 0xE0, 0x9D, 0x1E, 0x9E};
    CHECK(stuckfire_queued(v, base, bytes, sizeof(bytes)) == sizeof(order) && !memcmp(bytes, order, sizeof(order)));
    CHECK(a->shift_late == 1 && !v->kbd.synced && stuckfire_no_keys(v));
    /* Focus loss: the record up to here (decision 2), nothing held. */
    unsigned before = input_audit_logs;
    CHECK(dosvm_input_focus(key, false));
    CHECK(input_audit_logs == before + 4);
    CHECK(strstr(input_audit_log[0], " at=focus part=mouse ") && strstr(input_audit_log[0], " held_end=0 "));
    CHECK(strstr(input_audit_log[1], " at=focus part=keys make=3/0/1 break=3/0/1 "));
    CHECK(strstr(input_audit_log[2], " at=focus part=keyloss ") && strstr(input_audit_log[2], " held_end=0 queued_end="));
    CHECK(strstr(input_audit_log[3], " at=focus part=release ") && strstr(input_audit_log[3], " shift=1/2/1 late=1"));
    /* A focus cycle with no input in between writes no second record; the
     * toggles already agree, nothing is pressed. */
    CHECK(dosvm_input_focus(key, true) && dosvm_input_focus(key, false));
    CHECK(input_audit_logs == before + 4 && a->shift_runs == 2 && a->shift_pressed == 2 && a->toggles_set == 1);
    /* The guest turned Caps Lock off itself: the global state wins on the
     * next switch (VKD), and a VM without the physical state is left alone. */
    bda = 0; CHECK(!dosvm_write(v, 0x417, &bda, 1));
    CHECK(dosvm_input_focus(key, true));
    CHECK((stuckfire_bda(v) & 0x70) == 0x40 && a->toggles_set == 2);
    CHECK(dosvm_input_focus(key, false));
    stuckfire_physical_valid = false; stuckfire_physical_key(0x38, true, 600); stuckfire_physical_valid = false;
    CHECK(dosvm_input_focus(key, true) && !stuckfire_held(v, 0x38) && a->shift_runs == 3);
    /* RESYNC through the window: release everything, then the held Alt. */
    stuckfire_physical_valid = true;
    e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x11, 1, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));
    e = stuckfire_relayed(CIUKI_INPUT_RESYNC, 0, 0, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));
    CHECK(!stuckfire_held(v, 0x11) && stuckfire_held(v, 0x38) && a->shift_runs == 4);
    stuckfire_physical_valid = false;
    destroy(v, true); empty();
    puts("fx-stuckfire shift window: focus gain presses held Shift/Ctrl/Alt only, toggles to the BIOS byte, kept release settles in stream order, focus-loss record PASS");
}

/* The hook path: the entry (Alt+Enter with Alt held), a RESYNC, and the
 * return to a focused window, through the production enter/leave. */
static unsigned stuckfire_shift_return;
static void stuckfire_shift_restore(void)
{
    /* During the adapter restore: Right Ctrl goes down and stays down. */
    if (stuckfire_shift_return) { stuckfire_physical_key(0x11D, true, 720); CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x11D, 1)); }
}
static void test_stuckfire_shift_fullscreen(void)
{
    window_fixtures();
    for (stuckfire_shift_return = 0; stuckfire_shift_return < 2; stuckfire_shift_return++) {
        struct ciuki_dosvm_command w; CHECK(!create_window(0, "Stuckfire shift", &w));
        struct dosvm_key key = {w.id, w.generation}; struct dosvm *v = dosvm_lookup(key); CHECK(v);
        const struct dosvm_input_audit *a = &v->input_audit;
        CHECK(dosvm_input_focus(key, true)); v->fullscreen_parked = true;
        int10(v, 3, 0, 0, 0);
        memset(&stuckfire_physical, 0, sizeof(stuckfire_physical));
        stuckfire_physical_key(0x38, true, 700); stuckfire_physical.locks = 2;   /* Alt+Enter, Num Lock */
        CHECK(!dosvm_fullscreen_enter(key) && dosvm_fullscreen_active(key));
        CHECK(stuckfire_held(v, 0x38) && (stuckfire_bda(v) & 0x70) == 0x20 && a->shift_pressed == 1);
        /* The hook gives the VM Alt's physical release. */
        stuckfire_physical_key(0x38, false, 701);
        CHECK(!dosvm_fullscreen_input(INPUT_KEY, 0x38, 0) && !stuckfire_held(v, 0x38));
        /* A cut stream: everything ends, the Shift still held comes back. */
        CHECK(dosvm_fullscreen_input(INPUT_KEY, 0x11, 1));
        stuckfire_physical_key(0x2A, true, 702);
        CHECK(!dosvm_fullscreen_input(INPUT_RESYNC, 0, 0));
        CHECK(!stuckfire_held(v, 0x11) && stuckfire_held(v, 0x2A) && a->shift_pressed == 2);
        stuckfire_physical_key(0x2A, false, 703);
        CHECK(dosvm_fullscreen_input(INPUT_KEY, 0x2A, 0) && !stuckfire_held(v, 0x2A));
        hardware = card_bus; vga_hardware_load(&v->vga, &hardware);
        unsigned before = input_audit_logs;
        fs_end_hook = stuckfire_shift_restore;
        CHECK(!dosvm_fullscreen_leave(key, false));
        fs_end_hook = 0;
        /* The return released what the hook applied and gave the window the
         * Right Ctrl still held; the record up to this return follows. */
        CHECK(!dosvm_fullscreen_active(key) && stuckfire_held(v, 0x11D) == (stuckfire_shift_return != 0));
        CHECK(input_audit_logs == before + 4 && strstr(input_audit_log[0], " at=fullscreen part=mouse "));
        CHECK(strstr(input_audit_log[2], " held_end=0 ") && strstr(input_audit_log[3], " shift="));
        if (stuckfire_shift_return) {
            stuckfire_physical_key(0x11D, false, 730);
            struct ciuki_input_event e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x11D, 0, INPUT_NATIVE); e.sequence = 730;
            CHECK(dosvm_input_event(key, &e) && !stuckfire_held(v, 0x11D));
        }
        CHECK(stuckfire_no_keys(v));
        stuckfire_physical_valid = false;
        CHECK(!dosvm_fullscreen_input(INPUT_RESYNC, 0, 0));   /* the hook's own Ctrl/Alt state, for later tests */
        struct ciuki_input_event pending; while (dosvm_fullscreen_desktop_event(&pending)) {}
        w = command_for(key.id, key.generation); CHECK(!finish_test_vm(&w, sizeof(w))); empty();
    }
    puts("fx-stuckfire shift full screen: entry with Alt held, RESYNC re-press of Shift only, return to a focused window with Ctrl held, return record PASS");
}

/* The stop record counts only what the VM holds and the device does not: a
 * key or button the user still holds while the program ends is not a lost
 * release. The record lines stay within klog's 256 bytes. */
static void test_stuckfire_end_physical(void)
{
    struct dosvm *v = create(); struct dosvm_key key = dosvm_key(v);
    CHECK(dosvm_input_focus(key, true));
    memset(&stuckfire_physical, 0, sizeof(stuckfire_physical));
    stuckfire_physical_key(0x11, true, 800); stuckfire_physical.buttons = 1;
    struct ciuki_input_event e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x11, 1, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));
    e = stuckfire_relayed(CIUKI_INPUT_KEY, 0x20, 1, INPUT_NATIVE); CHECK(dosvm_input_event(key, &e));   /* D: its release lost */
    dosvm_mouse_event(v, 0, 0, 3);   /* left (held on the device) and right (not) */
    unsigned before = input_audit_logs;
    destroy(v, true);
    CHECK(input_audit_logs == before + 4);
    CHECK(strstr(input_audit_log[0], " at=end part=mouse ") && strstr(input_audit_log[0], " held_end=1 "));
    CHECK(strstr(input_audit_log[2], " at=end part=keyloss ") && strstr(input_audit_log[2], " held_end=1 "));
    stuckfire_physical_valid = false;
    empty();
    /* Worst case the suites read: six-digit counters, ten-digit id and generation. */
    v = create(); key = dosvm_key(v);
    struct dosvm_input_audit *a = &v->input_audit;
    uint32_t *words = (uint32_t *)a;
    for (unsigned i = 0; i < offsetof(struct dosvm_input_audit, logged_sum) / sizeof(uint32_t); i++) words[i] = 999999;
    unsigned digits = 0;
    for (uint32_t n = v->info.key.id; n; n /= 10) digits++;
    for (uint32_t n = v->info.key.generation; n; n /= 10) digits++;
    before = input_audit_logs;
    dosvm_input_audit_checkpoint(v, DOSVM_RELEASE_FULLSCREEN);
    CHECK(input_audit_logs == before + 4);
    for (unsigned i = 0; i < 4; i++) CHECK(strlen(input_audit_log[i]) + (20 - digits) < 256);
    memset(a, 0, sizeof(*a));
    destroy(v, true); empty();
    puts("fx-stuckfire end record: held at the stop counts lost releases only (device state), lines within 256 bytes PASS");
}
static void test_stuckfire(void)
{
    test_stuckfire_fullscreen_mouse();
    test_stuckfire_window_mouse();
    test_stuckfire_restore(false); test_stuckfire_restore(true);
    test_stuckfire_relay();
    test_stuckfire_inhibit();
    test_stuckfire_pacing();
    test_stuckfire_return();
    test_stuckfire_record();
    test_stuckfire_shift_window();
    test_stuckfire_shift_fullscreen();
    test_stuckfire_end_physical();
    puts("PASS fx-stuckfire: releases reach the DOS game in order (full-screen pins and return, desktop relay, 8042 inhibit, INT 33h restore, window paths)");
}
