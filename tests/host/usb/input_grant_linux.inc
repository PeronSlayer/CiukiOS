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
    return 0;
}
