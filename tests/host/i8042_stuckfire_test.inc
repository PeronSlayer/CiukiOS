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
    mouse_byte(native_storage, 0x05, t += 10);          /* a delta byte where a header belongs */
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
