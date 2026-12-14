/* Physical IRQ byte capture and set-2 decoding, with an independent
 * consumer key table at the full-screen hook boundary. No guest payload.
 * SPDX-License-Identifier: GPL-2.0-only */
static bool dukekeys_input_watch;
static struct {
    uint8_t held[512];
    unsigned makes, breaks, resyncs;
    /* fx-stuckfire: pointer buttons at the same boundary (INPUT_LEFT..MIDDLE). */
    uint8_t buttons;
    unsigned presses[3], releases[3], stale;
} dukekeys_input;
bool dosvm_fullscreen_input(uint16_t type, uint16_t code, int32_t value)
{
    if (!dukekeys_input_watch) return false;
    if (type == INPUT_RESYNC) {
        dukekeys_input.resyncs++;
        for (unsigned i = 0; i < ARRAY_SIZE(dukekeys_input.held); i++) {
            if (dukekeys_input.held[i]) dukekeys_input.breaks++;
            dukekeys_input.held[i] = 0;
        }
        for (unsigned i = 0; i < 3; i++) if (dukekeys_input.buttons & (1u << i)) dukekeys_input.releases[i]++;
        dukekeys_input.buttons = 0;
    } else if (type == INPUT_BTN && code <= INPUT_MIDDLE) {
        unsigned bit = 1u << code;
        if (value && !(dukekeys_input.buttons & bit)) { dukekeys_input.buttons |= (uint8_t)bit; dukekeys_input.presses[code]++; }
        else if (!value && (dukekeys_input.buttons & bit)) { dukekeys_input.buttons &= (uint8_t)~bit; dukekeys_input.releases[code]++; }
        else dukekeys_input.stale++;
    } else if (type == INPUT_KEY && code < ARRAY_SIZE(dukekeys_input.held)) {
        uint8_t *held = &dukekeys_input.held[code];
        if (value == 1 && !*held) { *held = 1; dukekeys_input.makes++; }
        else if (value == 2 && *held) dukekeys_input.makes++;
        else if (!value && *held) { *held = 0; dukekeys_input.breaks++; }
    }
    return false; /* desktop receives the same RESYNC/edges */
}
static void dukekeys_native_start(void)
{
    dukekeys_input_watch = false;
    reset_native(); native_policy_override = true;
    CHECK(!i8042_init() && native_storage->stats.active && !native_storage->stats.firmware);
    struct input_event event;
    while (input_read(&event)) {}
    memset(&dukekeys_input, 0, sizeof(dukekeys_input));
    dukekeys_input_watch = true;
}
static void dukekeys_native_ctrl(bool right, bool down)
{
    if (right) replay_byte(false, 0xE0);
    if (!down) replay_byte(false, 0xF0);
    replay_byte(false, 0x14);
}
static void test_dukekeys_physical(void)
{
    /* Ordinary taps and long physical holds generate no timer repeat.
     * Another raw make is a single device repeat; IRQ with OBF=0 is inert. */
    for (unsigned right = 0; right < 2; right++) {
        dukekeys_native_start();
        dukekeys_native_ctrl(right, true);
        CHECK(dukekeys_input.makes == 1 && !dukekeys_input.breaks);
        hw.now += 800; g_ticks = hw.now;
        struct trap_frame frame = {.vector=0x21};
        for (unsigned i = 0; i < 4; i++) host_handlers[1](&frame);
        CHECK(dukekeys_input.makes == 1 && !dukekeys_input.resyncs);
        dukekeys_native_ctrl(right, true);
        CHECK(dukekeys_input.makes == 2);
        dukekeys_native_ctrl(right, false);
        CHECK(dukekeys_input.breaks == 1 && !dukekeys_input.held[right ? 0x11D : 0x1D]);
        dukekeys_input_watch = false;
    }
    for (unsigned right = 0; right < 2; right++)
    for (unsigned bad = 0x40; bad <= 0x80; bad += 0x40) {
        dukekeys_native_start();
        dukekeys_native_ctrl(right, true);
        /* The break prefix is corrupted: real IRQ capture, not direct
         * decoder injection. Consumers must release even without 0x9D. */
        fake_push(&hw, false, 0xF0, 0);
        hw.bytes[hw.head].status |= (uint8_t)bad;
        uint32_t flags = irq_save();
        struct trap_frame frame = {.vector=0x21}; host_handlers[1](&frame);
        irq_restore(flags);
        CHECK(!dukekeys_input.resyncs && dukekeys_input.makes == 1 && dukekeys_input.breaks == 1);
        CHECK(!dukekeys_input.held[right ? 0x11D : 0x1D]);
        struct input_event event;
        CHECK(input_read(&event) && event.type == INPUT_KEY && event.value == 1);
        CHECK(input_read(&event) && event.type == INPUT_KEY && !event.value &&
              event.code == (right ? 0x11D : 0x1D) && !input_read(&event));
        CHECK(!native_storage->queue.extended && !native_storage->queue.breaking && !native_storage->queue.pause_pos);
        dukekeys_native_ctrl(right, false);
        dukekeys_native_ctrl(right, true); dukekeys_native_ctrl(right, false);
        CHECK(dukekeys_input.makes == 2 && dukekeys_input.breaks == 2);
        dukekeys_input_watch = false;
    }
    dukekeys_native_start();
    dukekeys_native_ctrl(true, true);
    replay_byte(false, 0xE0); replay_byte(false, 0xF0); /* incomplete prefix */
    uint32_t flags = irq_save();
    /* Stall the production worker, filling its permanent 64-byte raw FIFO.
     * The following break bytes are lost; pending makes must not replay. */
    for (unsigned i = 0; i < ARRAY_SIZE(raw_input); i++) replay_byte(false, 0x1C);
    replay_byte(false, 0xF0); replay_byte(false, 0x14);
    CHECK(raw_count == ARRAY_SIZE(raw_input) && raw_lost == 2);
    irq_restore(flags);
    CHECK(!raw_count && !raw_lost && dukekeys_input.resyncs == 1);
    CHECK(dukekeys_input.makes == 1 && dukekeys_input.breaks == 1 && !dukekeys_input.held[0x11D]);
    CHECK(!native_storage->queue.extended && !native_storage->queue.breaking && !native_storage->queue.pause_pos);
    CHECK(native_storage->queue.stats.overflow >= ARRAY_SIZE(raw_input) + 2);
    struct input_event event;
    CHECK(input_read(&event) && event.type == INPUT_RESYNC && !input_read(&event));
    dukekeys_native_ctrl(true, false);
    replay_byte(false, 0x1C); replay_byte(false, 0xF0); replay_byte(false, 0x1C);
    CHECK(dukekeys_input.makes == 2 && dukekeys_input.breaks == 2);
    CHECK(!native_storage->queue.stats.keys_down);
    dukekeys_input_watch = false;
    puts("PASS fx-dukekeys physical IRQ: left/right Ctrl, device repeats only, spurious IRQ, parity/timeout and raw FIFO loss release consumers without stale makes");
}
