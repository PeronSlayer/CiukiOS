/* fx-stuckfire: PS/2 packets and USB HID transitions reach the DOS
 * full-screen hook (the boundary the VM takes its buttons from) balanced:
 * every press has its release, in order, through motion, sub-poll taps,
 * a lost packet boundary, a USB/PS/2 overlap and a queue overflow.
 * Production decoder and merged queue; the hook is the recorder of
 * i8042_dukekeys_test.inc. SPDX-License-Identifier: GPL-2.0-only */
static void stuckfire_ps2(uint8_t header, uint8_t dx, uint8_t dy, uint64_t tick)
{
    mouse_byte(native_storage, header, tick); mouse_byte(native_storage, dx, tick); mouse_byte(native_storage, dy, tick);
}
static void stuckfire_drain(void) { struct input_event e; while (input_read(&e)) {} }
static void test_stuckfire_sources(void)
{
    dukekeys_native_start();
    native_storage->accepting = true; native_storage->stats.active = true;
    uint64_t t = 1000;
    /* PS/2: press, motion packets with the button held, release. */
    stuckfire_ps2(0x09, 0, 0, t);
    for (unsigned i = 0; i < 3; i++) stuckfire_ps2(0x09, 5, 0, t += 10);
    stuckfire_ps2(0x08, 0, 0, t += 10);
    CHECK(dukekeys_input.presses[0] == 1 && dukekeys_input.releases[0] == 1 && !dukekeys_input.buttons);
    /* Sub-poll taps: press and release packets of all three buttons back to back. */
    for (unsigned b = 0; b < 3; b++) { stuckfire_ps2((uint8_t)(0x08 | 1u << b), 0, 0, t += 5); stuckfire_ps2(0x08, 0, 0, t += 5); }
    CHECK(dukekeys_input.presses[1] == 1 && dukekeys_input.releases[1] == 1 && dukekeys_input.presses[2] == 1 &&
          dukekeys_input.releases[2] == 1 && !dukekeys_input.buttons);
    /* A packet boundary lost while left is held: the hold ends, the next
     * aligned packet presses again, its release follows. */
    stuckfire_ps2(0x09, 0, 0, t += 10);
    mouse_byte(native_storage, 0x15, t += 10);          /* a delta byte where a header belongs (fx-e500in: not button-only) */
    CHECK(!dukekeys_input.buttons && dukekeys_input.releases[0] == 3);
    stuckfire_ps2(0x09, 0, 0, t += 10);
    CHECK(dukekeys_input.buttons == 1);
    stuckfire_ps2(0x08, 0, 0, t += 10);
    CHECK(!dukekeys_input.buttons && dukekeys_input.presses[0] == 4 && dukekeys_input.releases[0] == 4);
    /* USB HID: press, motion, release. */
    input_usb_event(INPUT_BTN, INPUT_LEFT, 1, 91, t += 10);
    input_usb_event(INPUT_REL, INPUT_X, 4, 91, t);
    input_usb_event(INPUT_BTN, INPUT_LEFT, 0, 91, t += 10);
    CHECK(!dukekeys_input.buttons && dukekeys_input.presses[0] == 5 && dukekeys_input.releases[0] == 5);
    /* USB press, PS/2 press of the same button, USB release, PS/2 release:
     * the hook sees release+press for the overlap, then one final release. */
    input_usb_event(INPUT_BTN, INPUT_LEFT, 1, 91, t += 10);
    stuckfire_ps2(0x09, 0, 0, t += 10);
    input_usb_event(INPUT_BTN, INPUT_LEFT, 0, 91, t += 10);
    stuckfire_ps2(0x08, 0, 0, t += 10);
    CHECK(!dukekeys_input.buttons && dukekeys_input.presses[0] == 7 && dukekeys_input.releases[0] == 7);
    /* A queue overflow while right is held: the RESYNC releases it at the
     * hook before the newer events. */
    stuckfire_ps2(0x0A, 0, 0, t += 10);
    CHECK(dukekeys_input.buttons == 2);
    for (unsigned i = 0; i <= INPUT_CAPACITY; i++) stuckfire_ps2(0x0A, 1, 0, t);
    CHECK(dukekeys_input.resyncs >= 1 && !dukekeys_input.buttons && dukekeys_input.releases[1] == 2);
    stuckfire_ps2(0x08, 0, 0, t += 10);
    CHECK(!dukekeys_input.buttons);
    stuckfire_drain();
    CHECK(!native_storage->queue.stats.buttons);
    dukekeys_input_watch = false;
    puts("PASS fx-stuckfire sources: PS/2 packets, sub-poll taps, lost packet boundary, USB HID, USB/PS/2 overlap, queue overflow reach the full-screen hook balanced");
}
/* fx-stuckfire r2: the physical state a DOS VM that regains the input is
 * re-synchronised to (input_physical_snapshot): keys and buttons of the
 * merged PS/2 and USB queue, the global lock state, and where in the
 * relayed stream each modifier went up (the break's own sequence). */
static uint32_t stuckfire_break_sequence(unsigned code)
{
    struct input_event e; uint32_t found = 0;
    while (input_read(&e)) if (e.type == INPUT_KEY && e.code == code && !e.value) found = (uint32_t)e.sequence;
    return found;
}
static void stuckfire_ctrl(bool right, bool down, uint64_t tick)
{
    if (right) keyboard_byte(native_storage, 0xE0, tick);
    if (!down) keyboard_byte(native_storage, 0xF0, tick);
    keyboard_byte(native_storage, 0x14, tick);
}
static void test_stuckfire_physical(void)
{
    struct input_physical p;
    dukekeys_native_start();
    dukekeys_input_watch = false;   /* the queue, not the hook, takes the events */
    native_storage->accepting = true; native_storage->stats.active = true;
    unsigned locks = lock_leds;
    uint64_t t = 5000;
    CHECK(input_physical_snapshot(&p) && !p.down[0x1D >> 3] && !p.buttons);
    stuckfire_ctrl(false, true, t);                           /* PS/2 left Ctrl */
    input_usb_event(INPUT_KEY, 0x2A, 1, 92, t);               /* USB left Shift */
    input_usb_event(INPUT_BTN, INPUT_LEFT, 1, 92, t);
    input_usb_event(INPUT_KEY, 0x3A, 1, 92, t); input_usb_event(INPUT_KEY, 0x3A, 0, 92, t);   /* Caps Lock */
    CHECK(input_physical_snapshot(&p));
    CHECK((p.down[0x1D >> 3] & (1u << (0x1D & 7))) && (p.down[0x2A >> 3] & (1u << (0x2A & 7))));
    CHECK(!(p.down[0x3A >> 3] & (1u << (0x3A & 7))) && p.buttons == 1 && (p.locks & 4) == ((locks ^ 4) & 4));
    CHECK(p.sequence == (uint32_t)native_storage->queue.sequence);
    stuckfire_drain();
    stuckfire_ctrl(false, false, t += 10);
    uint32_t ctrl_up = stuckfire_break_sequence(0x1D);
    input_usb_event(INPUT_KEY, 0x2A, 0, 92, t += 10);
    uint32_t shift_up = stuckfire_break_sequence(0x2A);
    input_usb_event(INPUT_BTN, INPUT_LEFT, 0, 92, t);
    CHECK(input_physical_snapshot(&p) && ctrl_up && shift_up > ctrl_up);
    CHECK(p.modifier_up[2] == ctrl_up && p.modifier_up[0] == shift_up && !p.buttons);
    CHECK(!(p.down[0x1D >> 3] & (1u << (0x1D & 7))) && !(p.down[0x2A >> 3] & (1u << (0x2A & 7))));
    /* A USB key also held on PS/2 is still down after the USB release. */
    stuckfire_ctrl(true, true, t += 10);
    input_usb_event(INPUT_KEY, 0x11D, 1, 92, t += 10); input_usb_event(INPUT_KEY, 0x11D, 0, 92, t += 10);
    CHECK(input_physical_snapshot(&p) && (p.down[0x11D >> 3] & (1u << (0x11D & 7))));
    stuckfire_ctrl(true, false, t += 10);
    CHECK(input_physical_snapshot(&p) && !(p.down[0x11D >> 3] & (1u << (0x11D & 7))) && p.modifier_up[3]);
    input_usb_event(INPUT_KEY, 0x3A, 1, 92, t); input_usb_event(INPUT_KEY, 0x3A, 0, 92, t);   /* Caps Lock back */
    stuckfire_drain();
    CHECK(lock_leds == locks);
    puts("PASS fx-stuckfire physical: PS/2 and USB keys, buttons, lock state and modifier release positions for the VM shift re-synchronisation");
}
