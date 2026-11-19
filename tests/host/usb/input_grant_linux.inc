/* fx-usbhid end to end: the trial receiver's report descriptors through
 * usb_hid_attach (the Linux v6.12 HID core port), interrupt reports through
 * usb_hid_poll, the production merged input queue (i8042.c) and a real user
 * input grant (grants.c), exactly as the desktop reads them.
 * SPDX-License-Identifier: GPL-2.0-only */
/* Included by input_grant_test.c when built with -DCIUKI_HID_LINUX_E2E and
 * run as `input_grant_test --linux`. */
#include <ciuki/hid_linux.h>

void *ciuki_hid_platform_alloc(size_t n) { return calloc(1, n); }
void ciuki_hid_platform_free(void *p) { free(p); }
void ciuki_hid_platform_log(const char *line) { (void)line; }
uint64_t ciuki_hid_platform_ms(void) { return input_tick; }

static const uint8_t receiver_keyboard[] = {
    0x05,0x01,0x09,0x06,0xa1,0x01,0x05,0x07,0x19,0xe0,0x29,0xe7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,
    0x81,0x02,0x81,0x03,0x95,0x05,0x05,0x08,0x19,0x01,0x29,0x05,0x91,0x02,0x95,0x01,0x75,0x03,0x91,0x01,
    0x95,0x06,0x75,0x08,0x15,0x00,0x26,0xa4,0x00,0x05,0x07,0x19,0x00,0x2a,0xa4,0x00,0x81,0x00,0xc0};

static unsigned drain(struct process *p, int fd, struct ciuki_input_event *e, unsigned cap)
{
    int n = grant_input_read(p, fd, BUFFER, cap);
    if (n == -EAGAIN) return 0;
    CHECK(n > 0 && n <= (int)cap);
    CHECK(!ua_read(p->memory, e, BUFFER, (unsigned)n * sizeof(*e)));
    return (unsigned)n;
}
static int linux_main(void)
{
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
    controller.state = T_RUNNING; g_current = &controller; proc_init();
    struct process *p; struct proc_thread *t = make_process(proc_supervisor(), &p);
    desktop_select(t);
    int32_t grants[2]; CHECK(!grants_install(p, grants));
    CHECK(!desktop_fcntl(p, grants[1], F_SETFL, O_NONBLOCK));
    struct usb_host host = { .io = { .now = input_now }, .ops = &input_ops };
    g_boot.flags = CBI_F_TEST_REQUEST;
    struct ciuki_input_event e[16];

    /* Interface 1 of 046d:c52b: report protocol through the Linux core. */
    struct usb_device mouse = { .host = &host, .address = 1, .generation = 72, .vendor = 0x046d, .product = 0xc52b,
        .hid = {{ .protocol = 2, .endpoint = 1, .packet = 8, .interval = 1, .boot_capable = true }} };
    hid_fixture = receiver_mouse_descriptor; hid_fixture_length = sizeof(receiver_mouse_descriptor);
    protocol_writes = 0;
    CHECK(!usb_hid_attach(&mouse, &mouse.hid[0], sizeof(receiver_mouse_descriptor)));
    CHECK(mouse.hid[0].linux_hid && mouse.hid[0].report_protocol && mouse.hid[0].active && protocol_writes == 2);
    /* The right button the trial lost: down, then up. */
    static const uint8_t right[8] = {2, 0x02}, none[8] = {2};
    poll_report(&mouse, right, 8);
    CHECK(drain(p, grants[1], e, 16) == 1 && e[0].type == CIUKI_INPUT_BUTTON && e[0].code == CIUKI_BUTTON_RIGHT &&
          e[0].value == 1 && e[0].source == INPUT_USB && e[0].generation == 72);
    poll_report(&mouse, none, 8);
    CHECK(drain(p, grants[1], e, 16) == 1 && e[0].type == CIUKI_INPUT_BUTTON && e[0].code == CIUKI_BUTTON_RIGHT && !e[0].value);
    /* Motion, wheel, horizontal wheel (AC Pan) in one report. */
    static const uint8_t move[8] = {2, 0, 0, 0x03, 0xf0, 0xff, 0x01, 0xff};
    poll_report(&mouse, move, 8);
    unsigned n = drain(p, grants[1], e, 16);
    unsigned motion = 0, wheel = 0, hwheel = 0;
    for (unsigned i = 0; i < n; i++) {
        if (e[i].type == CIUKI_INPUT_MOTION) motion++;
        if (e[i].type == CIUKI_INPUT_WHEEL) { wheel++; CHECK(e[i].value == 1); }
        if (e[i].type == CIUKI_INPUT_HWHEEL) { hwheel++; CHECK(e[i].value == -1 && !e[i].code && !e[i].value2); }
    }
    CHECK(motion == 2 && wheel == 1 && hwheel == 1);
    /* Consumer Volume Up (report 3) reaches the grant as the HID extension's
     * consumer event, the desktop's volume key. */
    static const uint8_t volume[5] = {3, 0xe9, 0, 0, 0}, nothing[5] = {3};
    poll_report(&mouse, volume, 5);
    CHECK(drain(p, grants[1], e, 16) == 1 && e[0].type == CIUKI_INPUT_CONSUMER && e[0].code == CIUKI_CONSUMER_VOLUME_UP &&
          e[0].value == 1 && e[0].value2 >= 1 && e[0].lost_count == CIUKI_HID_VERSION);
    poll_report(&mouse, nothing, 5);
    CHECK(drain(p, grants[1], e, 16) == 1 && e[0].type == CIUKI_INPUT_CONSUMER && !e[0].value);
    /* Removal with the side button held releases it. */
    static const uint8_t side[8] = {2, 0x08};
    poll_report(&mouse, side, 8);
    CHECK(drain(p, grants[1], e, 16) == 1 && e[0].type == CIUKI_INPUT_BUTTON && e[0].code == 4 && e[0].value == 1);
    usb_hid_release(&mouse, &mouse.hid[0]);
    CHECK(!mouse.hid[0].linux_hid && drain(p, grants[1], e, 16) == 1 && e[0].type == CIUKI_INPUT_BUTTON && e[0].code == 4 && !e[0].value);
    puts("PASS fx-usbhid e2e 046d:c52b interface 1: right button, motion, wheel, horizontal wheel, consumer volume, release at removal, through the production queue and grant");

    /* Interface 0: the keyboard, set-1 keys and text, Caps Lock LED. */
    struct usb_device keyboard = { .host = &host, .address = 2, .generation = 73, .vendor = 0x046d, .product = 0xc52b,
        .hid = {{ .protocol = 1, .endpoint = 1, .packet = 8, .interval = 1, .boot_capable = true }} };
    hid_fixture = receiver_keyboard; hid_fixture_length = sizeof(receiver_keyboard);
    output_writes = 0;
    CHECK(!usb_hid_attach(&keyboard, &keyboard.hid[0], sizeof(receiver_keyboard)));
    CHECK(keyboard.hid[0].linux_hid && keyboard.hid[0].active);
    static const uint8_t a[8] = {0, 0, 0x04}, up[8] = {0};
    poll_report(&keyboard, a, 8);
    n = drain(p, grants[1], e, 16);
    CHECK(n == 2 && e[0].type == CIUKI_INPUT_KEY && e[0].code == 0x1e && e[0].value == 1 &&
          e[1].type == CIUKI_INPUT_TEXT && e[1].code == 'a');
    poll_report(&keyboard, up, 8);
    CHECK(drain(p, grants[1], e, 16) == 1 && e[0].type == CIUKI_INPUT_KEY && e[0].code == 0x1e && !e[0].value);
    static const uint8_t caps[8] = {0, 0, 0x39};
    unsigned before = output_writes;
    poll_report(&keyboard, caps, 8);
    (void)drain(p, grants[1], e, 16);
    usb_hid_outputs(&keyboard);
    CHECK(output_writes == before + 1 && output_length == 1 && (output_bytes[0] & 2));
    poll_report(&keyboard, up, 8);
    (void)drain(p, grants[1], e, 16);
    usb_hid_release(&keyboard, &keyboard.hid[0]);
    puts("PASS fx-usbhid e2e 046d:c52b interface 0: key and text through the grant, Caps Lock LED by SET_REPORT through Linux's LED worker");

    /* QEMU usb-tablet (hw/usb/dev-hid.c v9.2.0): absolute positions reach
     * the grant as CIUKI_INPUT_ABSOLUTE on 0..65535. */
    static const uint8_t tablet[] = {
        0x05,0x01,0x09,0x02,0xa1,0x01,0x09,0x01,0xa1,0x00,0x05,0x09,0x19,0x01,0x29,0x03,0x15,0x00,0x25,0x01,
        0x95,0x03,0x75,0x01,0x81,0x02,0x95,0x01,0x75,0x05,0x81,0x01,0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x00,
        0x26,0xff,0x7f,0x35,0x00,0x46,0xff,0x7f,0x75,0x10,0x95,0x02,0x81,0x02,0x05,0x01,0x09,0x38,0x15,0x81,
        0x25,0x7f,0x35,0x00,0x45,0x00,0x75,0x08,0x95,0x01,0x81,0x06,0xc0,0xc0};
    struct usb_device pad = { .host = &host, .address = 3, .generation = 74, .vendor = 0x0627, .product = 0x0001,
        .hid = {{ .protocol = 2, .endpoint = 1, .packet = 8, .interval = 1, .boot_capable = false }} };
    hid_fixture = tablet; hid_fixture_length = sizeof(tablet);
    CHECK(!usb_hid_attach(&pad, &pad.hid[0], sizeof(tablet)) && pad.hid[0].linux_hid && !pad.hid[0].assembly);
    static const uint8_t centre[6] = {0x01, 0xff, 0x3f, 0xff, 0x3f, 0};
    poll_report(&pad, centre, 6);
    n = drain(p, grants[1], e, 16);
    unsigned absolute = 0, pressed = 0;
    for (unsigned i = 0; i < n; i++) {
        if (e[i].type == CIUKI_INPUT_ABSOLUTE) { absolute++; CHECK(e[i].value == 0x3fff * 65535 / 0x7fff && e[i].value2 == 0x3fff * 65535 / 0x7fff && !e[i].code); }
        if (e[i].type == CIUKI_INPUT_BUTTON) { pressed++; CHECK(e[i].code == CIUKI_BUTTON_LEFT && e[i].value == 1); }
    }
    CHECK(absolute == 1 && pressed == 1);
    usb_hid_release(&pad, &pad.hid[0]);
    (void)drain(p, grants[1], e, 16);
    puts("PASS fx-usbhid e2e QEMU usb-tablet: absolute position and button through the production queue and grant");

    /* A combined keyboard + gamepad interface: Linux delivers the keys, the
     * joystick layer the gamepad (HID extension events), nothing twice. */
    static const uint8_t combo[] = {
        0x05,0x01,0x09,0x06,0xa1,0x01,0x85,0x01,
        0x05,0x07,0x19,0xe0,0x29,0xe7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,
        0x95,0x06,0x75,0x08,0x15,0x00,0x25,0x65,0x19,0x00,0x29,0x65,0x81,0x00,0xc0,
        0x05,0x01,0x09,0x05,0xa1,0x01,0x85,0x02,
        0x05,0x09,0x19,0x01,0x29,0x08,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,
        0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x81,0x25,0x7f,0x75,0x08,0x95,0x02,0x81,0x02,0xc0};
    struct usb_device both = { .host = &host, .address = 4, .generation = 75, .vendor = 0x1234, .product = 0x5678,
        .hid = {{ .protocol = 0, .endpoint = 1, .packet = 8, .interval = 1 }} };
    hid_fixture = combo; hid_fixture_length = sizeof(combo);
    CHECK(!usb_hid_attach(&both, &both.hid[0], sizeof(combo)) && both.hid[0].linux_hid && both.hid[0].reports &&
          (both.hid[0].reports->caps.classes & CIUKI_HID_JOYSTICK));
    (void)drain(p, grants[1], e, 16);   /* the HID extension's device attach */
    static const uint8_t key_a[8] = {1, 0, 0x04}, keys_up[8] = {1}, buttons[4] = {2, 0x01, 0x10, 0x00};
    poll_report(&both, key_a, 8);
    n = drain(p, grants[1], e, 16);
    CHECK(n == 2 && e[0].type == CIUKI_INPUT_KEY && e[0].code == 0x1e && e[0].value == 1 && e[1].type == CIUKI_INPUT_TEXT);
    poll_report(&both, keys_up, 8);
    n = drain(p, grants[1], e, 16);
    CHECK(n == 1 && e[0].type == CIUKI_INPUT_KEY && !e[0].value);   /* no CIUKI_INPUT_USAGE copy from the joystick layer */
    poll_report(&both, buttons, 4);
    n = drain(p, grants[1], e, 16);
    unsigned joy_buttons = 0, joy_axes = 0, keys = 0;
    for (unsigned i = 0; i < n; i++) {
        if (e[i].type == CIUKI_INPUT_JOY_BUTTON) { joy_buttons++; CHECK(e[i].code == 1 && e[i].value == 1); }
        if (e[i].type == CIUKI_INPUT_JOY_AXIS) joy_axes++;
        if (e[i].type == CIUKI_INPUT_KEY || e[i].type == CIUKI_INPUT_BUTTON) keys++;
    }
    CHECK(joy_buttons == 1 && joy_axes >= 1 && !keys);
    usb_hid_release(&both, &both.hid[0]);
    CHECK(!both.hid[0].linux_hid && !both.hid[0].active);   /* the joystick record is retained, as for any HID device */
    (void)drain(p, grants[1], e, 16);
    puts("PASS fx-usbhid e2e keyboard+gamepad interface: keys from Linux, gamepad from the joystick layer, no duplicates");

    /* A report longer than the 8-byte packet (report 1: 16 buttons, 16-bit
     * X/Y/wheel/pan, 11 bytes): assembled from a full packet and the short
     * packet that ends the transfer, as usbhid's interrupt URB does. */
    static const uint8_t wide[] = {
        0x05,0x01,0x09,0x02,0xa1,0x01,0x85,0x01,0x09,0x01,0xa1,0x00,
        0x05,0x09,0x19,0x01,0x29,0x10,0x15,0x00,0x25,0x01,0x95,0x10,0x75,0x01,0x81,0x02,
        0x05,0x01,0x16,0x01,0x80,0x26,0xff,0x7f,0x75,0x10,0x95,0x03,0x09,0x30,0x09,0x31,0x09,0x38,0x81,0x06,
        0x05,0x0c,0x0a,0x38,0x02,0x95,0x01,0x81,0x06,0xc0,0xc0};
    struct usb_device big = { .host = &host, .address = 5, .generation = 76, .vendor = 0x1234, .product = 0x9999,
        .hid = {{ .protocol = 2, .endpoint = 1, .packet = 8, .interval = 1, .boot_capable = true }} };
    hid_fixture = wide; hid_fixture_length = sizeof(wide);
    CHECK(!usb_hid_attach(&big, &big.hid[0], sizeof(wide)) && big.hid[0].linux_hid && big.hid[0].assembly &&
          big.hid[0].assembly_cap == 11);
    static const uint8_t first[8] = {1, 0x02, 0x00, 0x05, 0x00, 0xfd, 0xff, 0x01}, second[3] = {0x00, 0xff, 0xff};
    poll_report(&big, first, 8);
    CHECK(grant_input_read(p, grants[1], BUFFER, 16) == -EAGAIN && big.hid[0].assembled == 8);   /* the transfer continues */
    poll_report(&big, second, 3);
    n = drain(p, grants[1], e, 16);
    unsigned rights = 0, mx = 0, my = 0, wh = 0, hw = 0;
    for (unsigned i = 0; i < n; i++) {
        if (e[i].type == CIUKI_INPUT_BUTTON && e[i].code == CIUKI_BUTTON_RIGHT && e[i].value == 1) rights++;
        if (e[i].type == CIUKI_INPUT_MOTION && e[i].value == 5) mx++;
        if (e[i].type == CIUKI_INPUT_MOTION && e[i].value2 == -3) my++;
        if (e[i].type == CIUKI_INPUT_WHEEL && e[i].value == 1) wh++;
        if (e[i].type == CIUKI_INPUT_HWHEEL && e[i].value == -1) hw++;
    }
    CHECK(rights == 1 && mx == 1 && my == 1 && wh == 1 && hw == 1 && !big.hid[0].assembled);
    /* A zero-length packet ends a transfer whose report filled whole packets. */
    static const uint8_t eight[8] = {1, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00};
    poll_report(&big, eight, 8);
    CHECK(grant_input_read(p, grants[1], BUFFER, 16) == -EAGAIN);
    poll_report(&big, eight, 0);
    n = drain(p, grants[1], e, 16);
    CHECK(n >= 2 && e[0].type == CIUKI_INPUT_BUTTON && !e[0].value);
    usb_hid_release(&big, &big.hid[0]);
    CHECK(!big.hid[0].assembly);
    (void)drain(p, grants[1], e, 16);
    puts("PASS fx-usbhid e2e 11-byte reports over 8-byte packets: assembled at the short packet and at a zero-length packet");

    /* fx-phantomclick: the interrupt transfer that failed halfway is not the
     * start of the next report (usbhid resubmits its URB with a fresh
     * buffer): the fragment of a report with a button held, then a STALL and
     * its recovery, must not join the next packet into a report. */
    struct usb_device wide2 = { .host = &host, .address = 6, .generation = 77, .vendor = 0x1234, .product = 0x9999,
        .hid = {{ .protocol = 2, .endpoint = 1, .packet = 8, .interval = 1, .boot_capable = true }} };
    CHECK(!usb_hid_attach(&wide2, &wide2.hid[0], sizeof(wide)) && wide2.hid[0].assembly);
    host.ready = true;
    poll_report(&wide2, first, 8);
    CHECK(wide2.hid[0].assembled == 8 && grant_input_read(p, grants[1], BUFFER, 16) == -EAGAIN);
    packet_error = -USB_EPIPE; input_tick += 20;
    usb_hid_poll(&wide2, &wide2.hid[0]);
    packet_error = 0;
    CHECK(wide2.hid[0].recovery_pending && !wide2.hid[0].assembled && !wide2.quarantined);
    wide2.hid[0].port_retry = true;                  /* the recovery that needs no control transfer */
    usb_hid_recover(&wide2);
    CHECK(!wide2.hid[0].recovery_pending);
    poll_report(&wide2, second, 3);                  /* the old tail: a short report, never the old head */
    CHECK(grant_input_read(p, grants[1], BUFFER, 16) == -EAGAIN);
    /* The same held report, delivered again and again (a retried poll, a
     * duplicate), is one press and one release. */
    for (unsigned again = 0; again < 3; again++) {
        poll_report(&wide2, first, 8); poll_report(&wide2, second, 3);
    }
    n = drain(p, grants[1], e, 16);
    rights = 0;
    for (unsigned i = 0; i < n; i++)
        if (e[i].type == CIUKI_INPUT_BUTTON && e[i].code == CIUKI_BUTTON_RIGHT) { CHECK(e[i].value == 1); rights++; }
    CHECK(rights == 1);
    static const uint8_t released[8] = {1, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    poll_report(&wide2, released, 8); poll_report(&wide2, released, 0);
    n = drain(p, grants[1], e, 16);
    unsigned ups = 0;
    for (unsigned i = 0; i < n; i++)
        if (e[i].type == CIUKI_INPUT_BUTTON && e[i].code == CIUKI_BUTTON_RIGHT) { CHECK(!e[i].value); ups++; }
    CHECK(ups == 1);
    host.ready = false;
    usb_hid_release(&wide2, &wide2.hid[0]);
    (void)drain(p, grants[1], e, 16);
    puts("PASS fx-phantomclick e2e: a failed transfer drops its fragment, a duplicate held report is one press");
    return 0;
}
