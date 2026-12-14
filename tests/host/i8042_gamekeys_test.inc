/* fx-gamekeys: the merged queue under a slow reader, SMI-like stalls and
 * device overruns. Physical IRQ capture of raw set-2 bytes (replay_byte);
 * the reader is input_read, as the session desktop's.
 * SPDX-License-Identifier: GPL-2.0-only */
static void gamekeys_key(uint8_t set2, bool down)
{
    if (!down) replay_byte(false, 0xF0);
    replay_byte(false, set2);
}
static unsigned gamekeys_drain(struct input_event *out, unsigned max)
{
    unsigned n = 0;
    struct input_event e;
    while (input_read(&e)) { if (n < max) out[n] = e; n++; }
    return n;
}
static void test_gamekeys_queue(void)
{
    struct input_event ev[64];
    /* 1. A held key while the reader is stalled: the first make, then one
     * autorepeat carrying the count of the others, then the release. The
     * character of a folded autorepeat is in the count, not queued again. */
    dukekeys_native_start(); dukekeys_input_watch = false;
    struct input_key_stats a, b; input_key_snapshot(&a);
    gamekeys_key(0x1C, true);
    for (unsigned i = 0; i < 40; i++) { hw.now += 33; g_ticks = hw.now; gamekeys_key(0x1C, true); }
    gamekeys_key(0x1C, false);
    unsigned n = gamekeys_drain(ev, ARRAY_SIZE(ev));
    CHECK(n == 5);
    CHECK(ev[0].type == INPUT_KEY && ev[0].code == INPUT_KEY_A && ev[0].value == 1 && !ev[0].repeats);
    CHECK(ev[1].type == INPUT_TEXT && ev[1].code == 'a');
    CHECK(ev[2].type == INPUT_KEY && ev[2].code == INPUT_KEY_A && ev[2].value == 2 && ev[2].repeats == 39);
    CHECK(ev[3].type == INPUT_TEXT && ev[3].code == 'a');
    CHECK(ev[4].type == INPUT_KEY && ev[4].code == INPUT_KEY_A && ev[4].value == 0);
    input_key_snapshot(&b);
    CHECK(b.presses - a.presses == 1 && b.releases - a.releases == 1);
    CHECK(b.repeats - a.repeats == 40 && b.coalesced - a.coalesced == 39 && !b.keys_down);
    CHECK(!native_storage->queue.stats.overflow && b.resync == a.resync);
    /* The 40 autorepeats would have filled the 256-record queue with
     * KEY+TEXT pairs after 128 of them; 300 now stay one record. */
    gamekeys_key(0x1C, true);
    for (unsigned i = 0; i < 300; i++) gamekeys_key(0x1C, true);
    gamekeys_key(0x1C, false);
    n = gamekeys_drain(ev, ARRAY_SIZE(ev));
    CHECK(n == 5 && ev[2].repeats == 299 && ev[4].value == 0 && !native_storage->queue.stats.overflow);
    /* 2. A reader that keeps up sees every autorepeat on its own. */
    gamekeys_key(0x1C, true);
    CHECK(gamekeys_drain(ev, ARRAY_SIZE(ev)) == 2);
    for (unsigned i = 0; i < 5; i++) {
        gamekeys_key(0x1C, true);
        CHECK(gamekeys_drain(ev, ARRAY_SIZE(ev)) == 2 && ev[0].value == 2 && !ev[0].repeats);
    }
    gamekeys_key(0x1C, false);
    CHECK(gamekeys_drain(ev, ARRAY_SIZE(ev)) == 1 && !ev[0].value);
    /* 3. Only the newest unread record folds: another key in between, a
     * press or a release are never folded; Shift's repeat (no TEXT) folds. */
    gamekeys_key(0x1C, true); gamekeys_key(0x1C, true);
    gamekeys_key(0x32, true);                  /* B pressed while A repeats */
    gamekeys_key(0x1C, true);                  /* A no longer the newest */
    gamekeys_key(0x32, false); gamekeys_key(0x1C, false);
    n = gamekeys_drain(ev, ARRAY_SIZE(ev));
    CHECK(n == 10);
    CHECK(ev[2].value == 2 && !ev[2].repeats && ev[6].code == INPUT_KEY_A && ev[6].value == 2 && !ev[6].repeats);
    CHECK(ev[8].code == 0x30 && !ev[8].value && ev[9].code == INPUT_KEY_A && !ev[9].value);
    gamekeys_key(0x12, true);
    for (unsigned i = 0; i < 10; i++) gamekeys_key(0x12, true);
    gamekeys_key(0x12, false);
    n = gamekeys_drain(ev, ARRAY_SIZE(ev));
    CHECK(n == 3 && ev[1].code == 0x2A && ev[1].value == 2 && ev[1].repeats == 9 && !ev[2].value);
    /* 4. SMI-like stalls: the IRQ captures bytes but the worker does not run
     * (2 ms each, a whole E0 F0 prefix split across two stalls). Order and
     * prefixes survive; no software repeat appears in the gaps. */
    uint32_t flags = irq_save();
    replay_byte(false, 0xE0); replay_byte(false, 0x14);         /* right Ctrl down */
    hw.now += 2; g_ticks = hw.now;
    replay_byte(false, 0xE0);
    irq_restore(flags);
    hw.now += 1000; g_ticks = hw.now;                             /* held, no device repeat */
    flags = irq_save();
    replay_byte(false, 0xF0);
    hw.now += 2; g_ticks = hw.now;
    replay_byte(false, 0x14);                                     /* right Ctrl up */
    irq_restore(flags);
    n = gamekeys_drain(ev, ARRAY_SIZE(ev));
    CHECK(n == 2 && ev[0].code == 0x11D && ev[0].value == 1 && ev[1].code == 0x11D && !ev[1].value);
    CHECK(!native_storage->queue.stats.keys_down && !native_storage->queue.extended && !native_storage->queue.breaking);
    puts("PASS fx-gamekeys queue: autorepeats folded for a stalled reader (count, no TEXT burst, no capacity RESYNC), separate for a live one, presses/releases/other keys never folded, SMI-like stalls keep E0/F0 prefixes");
}
static void test_gamekeys_overrun(void)
{
    struct input_event ev[16];
    for (unsigned variant = 0; variant < 2; variant++) {
        uint8_t overrun = variant ? 0xFF : 0x00;
        dukekeys_native_start();
        /* W held; queued text stays; the device reports an overrun. */
        gamekeys_key(0x1D, true);
        replay_byte(false, overrun);
        CHECK(!dukekeys_input.resyncs && dukekeys_input.breaks == 1 && !dukekeys_input.held[0x11]);
        unsigned n = gamekeys_drain(ev, ARRAY_SIZE(ev));
        CHECK(n == 3 && ev[0].type == INPUT_KEY && ev[0].value == 1 && ev[1].type == INPUT_TEXT &&
              ev[2].type == INPUT_KEY && ev[2].code == 0x11 && !ev[2].value);
        CHECK(native_storage->queue.stats.overruns == 1 && native_storage->queue.stats.forgotten == 1 && !native_storage->queue.stats.keys_down);
        /* Still held: the next typematic make is a press again, for every
         * consumer (the DOS VM's keyboard drops a repeat of a released key). */
        gamekeys_key(0x1D, true);
        n = gamekeys_drain(ev, ARRAY_SIZE(ev));
        CHECK(n == 2 && ev[0].code == 0x11 && ev[0].value == 1);
        CHECK(dukekeys_input.makes == 2 && dukekeys_input.held[0x11]);
        gamekeys_key(0x1D, false);
        CHECK(gamekeys_drain(ev, ARRAY_SIZE(ev)) == 1 && !ev[0].value && !dukekeys_input.held[0x11]);
        /* Released during the overrun: its late break is a duplicate. */
        gamekeys_key(0x1D, true); replay_byte(false, overrun);
        gamekeys_drain(ev, ARRAY_SIZE(ev));
        uint64_t dup = native_storage->queue.stats.duplicates;
        gamekeys_key(0x1D, false);
        CHECK(!gamekeys_drain(ev, ARRAY_SIZE(ev)) && native_storage->queue.stats.duplicates == dup + 1);
        /* A key a USB interface holds is not forgotten. */
        input_usb_event(INPUT_KEY, INPUT_KEY_A, 1, 7, g_ticks);
        replay_byte(false, overrun);
        CHECK(native_storage->queue.down[INPUT_KEY_A] && native_storage->queue.stats.keys_down == 1);
        gamekeys_drain(ev, ARRAY_SIZE(ev));
        input_usb_event(INPUT_KEY, INPUT_KEY_A, 0, 7, g_ticks);
        CHECK(gamekeys_drain(ev, ARRAY_SIZE(ev)) == 1 && ev[0].code == INPUT_KEY_A && !ev[0].value);
        CHECK(!native_storage->queue.stats.keys_down);
        dukekeys_input_watch = false;
    }
    /* A corrupt byte (parity) forgets the native keys too. */
    dukekeys_native_start();
    gamekeys_key(0x1D, true);
    fake_push(&hw, false, 0xF0, 0);
    hw.bytes[hw.head].status |= 0x80;
    uint32_t flags = irq_save();
    struct trap_frame frame = {.vector=0x21}; host_handlers[1](&frame);
    irq_restore(flags);
    CHECK(native_storage->queue.stats.forgotten == 1 && !native_storage->queue.stats.keys_down);
    gamekeys_drain(ev, ARRAY_SIZE(ev));
    gamekeys_key(0x1D, true);
    CHECK(gamekeys_drain(ev, ARRAY_SIZE(ev)) == 2 && ev[0].value == 1);
    gamekeys_key(0x1D, false); gamekeys_drain(ev, ARRAY_SIZE(ev));
    dukekeys_input_watch = false;
    puts("PASS fx-gamekeys overrun: set-2 00h/FFh and a corrupt byte release consumers after the queued events, forget PS/2-held keys (fresh press, late break a duplicate), keep USB-held keys");
}

static void test_wormscrash_capacity(void)
{
    struct input_event ev[INPUT_CAPACITY];
    /* A full queue alone is not loss: with no held PS/2 keys, no new record
     * is needed. With two releases, overflow only if they really do not fit. */
    for (unsigned space = 0; space <= 3; space++) {
        dukekeys_native_start();
        if (space < 3) {
            gamekeys_key(0x12, true); gamekeys_key(0x14, true); /* Shift, Ctrl */
            CHECK(gamekeys_drain(ev, ARRAY_SIZE(ev)) == 2);
        }
        replay_byte(true, 0x09); replay_byte(true, 0); replay_byte(true, 0);
        CHECK(gamekeys_drain(ev, ARRAY_SIZE(ev)) == 1);
        unsigned free = space == 3 ? 0 : space;
        for (unsigned k = 0; k < INPUT_CAPACITY - free; k++)
            enqueue(native_storage, INPUT_REL, INPUT_X, 1, g_ticks);
        replay_byte(false, 0x00);
        bool overflow = space < 2;
        CHECK(native_storage->queue.stats.overflow == (overflow ? INPUT_CAPACITY : 0));
        CHECK(native_storage->queue.stats.resync == (overflow ? 2 : 1));
        CHECK(dukekeys_input.resyncs == (unsigned)overflow && dukekeys_input.breaks == (space < 3 ? 2u : 0u));
        CHECK(!native_storage->queue.stats.keys_down && native_storage->queue.stats.buttons == 1);
        unsigned n = gamekeys_drain(ev, ARRAY_SIZE(ev));
        if (overflow) {
            CHECK(n == 3 - space && ev[0].type == INPUT_RESYNC && ev[0].value == 1);
        } else {
            CHECK(n == INPUT_CAPACITY && !dukekeys_input.releases[INPUT_LEFT]);
            for (unsigned k = 0; k < n; k++)
                CHECK(ev[k].type == (space == 2 && k >= INPUT_CAPACITY - 2 ? INPUT_KEY : INPUT_REL));
            if (space == 2)
                CHECK(ev[n-2].code == 0x1D && !ev[n-2].value && ev[n-1].code == 0x2A && !ev[n-1].value);
        }
        dukekeys_input_watch = false;
    }
    puts("PASS fx-wormscrash capacity: full decoded queue preserved without releases; two key-ups use the last slots, actual overflow keeps global recovery");
}

/* Authored cross-layer evidence, never bytes from a private payload. The
 * desktop and USER/DirectInput replays consume these exact decoded records.
 * KEY/TEXT/BUTTON/RESYNC are adapted to the public numbering, as grants.c
 * desktop_input_event does; the adapter makes no input-policy decisions. */
static void test_wormscrash_wire(void)
{
    const char *path = getenv("CIUKI_WORMSCRASH_WIRE");
    FILE *wire = path ? fopen(path, "wb") : NULL;
    CHECK(!path || wire);
    if (path && !wire) return;
    for (unsigned variant = 0; variant < 4; variant++) {
        dukekeys_native_start();
        /* Caps Lock makes input_read program the LEDs. Deliver the fake
         * device's command ACKs through the live IRQ path, as on hardware. */
        hw.irq_reply = true;
        /* USB A and both devices' Ctrl stay held; PS/2 W is released.
         * A pointer button and Caps Lock must also survive the error. */
        gamekeys_key(0x58, true); gamekeys_key(0x58, false); /* Caps */
        input_usb_event(INPUT_KEY, INPUT_KEY_A, 1, 7, g_ticks);
        input_usb_event(INPUT_KEY, 0x1D, 1, 7, g_ticks);
        gamekeys_key(0x14, true); gamekeys_key(0x1D, true); /* Ctrl, W */
        replay_byte(true, 0x0C); replay_byte(true, 0); replay_byte(true, 0); /* native middle */
        input_usb_event(INPUT_BTN, INPUT_LEFT, 1, 7, g_ticks);
        if (variant < 2) replay_byte(false, variant ? 0xFF : 0x00);
        else {
            fake_push(&hw, false, 0xF0, 0);
            hw.bytes[hw.head].status |= variant == 2 ? 0x40 : 0x80;
            uint32_t flags = irq_save();
            struct trap_frame frame = {.vector=0x21}; host_handlers[1](&frame);
            irq_restore(flags);
        }
        CHECK(!dukekeys_input.resyncs && !dukekeys_input.held[0x11] &&
              dukekeys_input.held[INPUT_KEY_A] && dukekeys_input.held[0x1D]);
        CHECK(dukekeys_input.buttons == 5 && !dukekeys_input.releases[0] && !dukekeys_input.releases[2]);
        CHECK(native_storage->queue.stats.buttons == 5 && native_storage->queue.native_buttons == 4);
        CHECK(native_storage->queue.stats.keys_down == 2 && input_lock_leds() == 4);
        struct input_event ev[32];
        unsigned n = gamekeys_drain(ev, ARRAY_SIZE(ev)), ups = 0;
        CHECK(n <= ARRAY_SIZE(ev));
        if (wire) fprintf(wire, "%u %u\n", variant, n);
        for (unsigned k = 0; k < n && k < ARRAY_SIZE(ev); k++) {
            unsigned type = ev[k].type == INPUT_KEY ? CIUKI_INPUT_KEY :
                            ev[k].type == INPUT_TEXT ? CIUKI_INPUT_TEXT :
                            ev[k].type == INPUT_BTN ? CIUKI_INPUT_BUTTON : CIUKI_INPUT_RESYNC;
            unsigned code = ev[k].code + (ev[k].type == INPUT_BTN);
            CHECK(ev[k].type != INPUT_RESYNC);
            if (ev[k].type == INPUT_KEY && !ev[k].value && ev[k].code == 0x11) ups++;
            if (wire) fprintf(wire, "%u %u %d\n", type, code, ev[k].value);
        }
        CHECK(ups == 1);
        gamekeys_key(0x1D, false); /* late break: no second release */
        CHECK(!gamekeys_drain(ev, ARRAY_SIZE(ev)));
        gamekeys_key(0x1D, true); /* still held: the next make is fresh */
        CHECK(gamekeys_drain(ev, ARRAY_SIZE(ev)) == 2 && ev[0].value == 1);
        dukekeys_input_watch = false;
    }
    if (wire) CHECK(!fclose(wire));
    puts("PASS fx-wormscrash raw IRQ: 00/FF/parity/timeout release only PS/2 keys, preserve USB/shared keys, buttons and toggles; exact records exported");
}
