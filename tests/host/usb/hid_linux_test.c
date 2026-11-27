/* fx-usbhid: the Linux v6.12 HID core port (usb/hid_linux) on real report
 * descriptors: the trial Logitech Unifying receiver (046d:c52b, both input
 * interfaces), the HID 1.11 boot keyboard/mouse, and the devices of Linux's
 * own HID selftests (generated linux_hid_fixtures.h). Every report goes
 * through hid_input_report -> hid-input -> the seam's events.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/hid_linux.h>
#include <ciuki/input_abi.h>
#include "mouse_descriptor.h"
#include "linux_hid_fixtures.h"

/* ---- platform ------------------------------------------------------------ */
static unsigned live_blocks;
static char last_log[256];
void *ciuki_hid_platform_alloc(size_t n) { void *p = calloc(1, n); if (p) live_blocks++; return p; }
void ciuki_hid_platform_free(void *p) { if (p) { live_blocks--; free(p); } }
void ciuki_hid_platform_log(const char *line) { snprintf(last_log, sizeof(last_log), "%s", line); if (getenv("HID_LINUX_LOG")) puts(line); }
uint64_t ciuki_hid_platform_ms(void) { return 1000; }

/* ---- the sink and the transport ----------------------------------------- */
struct ev { int type; unsigned code; int value; };
static struct ev evs[512];
static unsigned nev;
static void sink(void *ctx, enum ciuki_hid_event type, unsigned code, int32_t value)
{
    (void)ctx;
    if (type == CIUKI_HID_EV_SYNC) return;
    assert(nev < 512);
    evs[nev++] = (struct ev){(int)type, code, value};
}
struct request { uint8_t num, rtype; int req; uint8_t data[64]; size_t len; };
static struct request reqs[32];
static unsigned nreq;
static int transport(void *ctx, uint8_t num, uint8_t *buf, size_t len, uint8_t rtype, int req)
{
    (void)ctx;
    if (nreq < 32) {
        struct request *r = &reqs[nreq++];
        r->num = num; r->rtype = rtype; r->req = req; r->len = len < 64 ? len : 64;
        memcpy(r->data, buf, r->len);
    }
    if (req == 0x01) { memset(buf, 0, len); buf[0] = num; }
    return (int)len;
}
static struct ciuki_hid *make(const uint8_t *d, unsigned n, uint16_t vid, uint16_t pid, uint8_t boot, int expect)
{
    struct ciuki_hid_params p = {.descriptor = d, .length = n, .vendor = vid, .product = pid, .interface = 0,
                                 .boot_protocol = boot, .name = "test", .raw_request = transport, .event = sink};
    struct ciuki_hid *h = NULL;
    int e = ciuki_hid_create(&h, &p);
    if (e != expect) { fprintf(stderr, "create %04x:%04x -> %d (want %d) log=%s\n", vid, pid, e, expect, last_log); abort(); }
    return h;
}
static void report(struct ciuki_hid *h, const uint8_t *b, unsigned n) { nev = 0; ciuki_hid_report(h, b, n); }
#define REPORT(h, ...) do { static const uint8_t r_[] = {__VA_ARGS__}; report(h, r_, sizeof(r_)); } while (0)
static int has(int type, unsigned code, int value)
{
    for (unsigned i = 0; i < nev; i++) if (evs[i].type == type && evs[i].code == code && evs[i].value == value) return 1;
    return 0;
}
static unsigned count(int type) { unsigned c = 0; for (unsigned i = 0; i < nev; i++) c += evs[i].type == type; return c; }

/* HID 1.11 Appendix E.6 (boot keyboard) and E.10 (boot mouse). */
static const uint8_t boot_keyboard[] = {
    0x05,0x01,0x09,0x06,0xa1,0x01,0x05,0x07,0x19,0xe0,0x29,0xe7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,
    0x81,0x02,0x95,0x01,0x75,0x08,0x81,0x01,0x95,0x05,0x75,0x01,0x05,0x08,0x19,0x01,0x29,0x05,0x91,0x02,
    0x95,0x01,0x75,0x03,0x91,0x01,0x95,0x06,0x75,0x08,0x15,0x00,0x25,0x65,0x05,0x07,0x19,0x00,0x29,0x65,
    0x81,0x00,0xc0};
static const uint8_t boot_mouse[] = {
    0x05,0x01,0x09,0x02,0xa1,0x01,0x09,0x01,0xa1,0x00,0x05,0x09,0x19,0x01,0x29,0x03,0x15,0x00,0x25,0x01,
    0x95,0x03,0x75,0x01,0x81,0x02,0x95,0x01,0x75,0x05,0x81,0x01,0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x81,
    0x25,0x7f,0x75,0x08,0x95,0x02,0x81,0x06,0xc0,0xc0};
/* The trial receiver's interface 0 (keyboard), 59 bytes, as logged by
 * `[usb] hid descriptor addr=1 interface=0 vid=046d pid=c52b len=59`. */
static const uint8_t receiver_keyboard[] = {
    0x05,0x01,0x09,0x06,0xa1,0x01,0x05,0x07,0x19,0xe0,0x29,0xe7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,
    0x81,0x02,0x81,0x03,0x95,0x05,0x05,0x08,0x19,0x01,0x29,0x05,0x91,0x02,0x95,0x01,0x75,0x03,0x91,0x01,
    0x95,0x06,0x75,0x08,0x15,0x00,0x26,0xa4,0x00,0x05,0x07,0x19,0x00,0x2a,0xa4,0x00,0x81,0x00,0xc0};

/* QEMU v9.2.0 hw/usb/dev-hid.c qemu_tablet_hid_report_descriptor (the
 * usb-tablet of QEMU; VirtualBox's and VMware's USB tablets have the same
 * shape: buttons, absolute X/Y 0..7FFFh, relative wheel). */
static const uint8_t qemu_tablet[] = {
    0x05,0x01,0x09,0x02,0xa1,0x01,0x09,0x01,0xa1,0x00,0x05,0x09,0x19,0x01,0x29,0x03,0x15,0x00,0x25,0x01,
    0x95,0x03,0x75,0x01,0x81,0x02,0x95,0x01,0x75,0x05,0x81,0x01,0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x00,
    0x26,0xff,0x7f,0x35,0x00,0x46,0xff,0x7f,0x75,0x10,0x95,0x02,0x81,0x02,0x05,0x01,0x09,0x38,0x15,0x81,
    0x25,0x7f,0x35,0x00,0x45,0x00,0x75,0x08,0x95,0x01,0x81,0x06,0xc0,0xc0};
/* A combined interface: keyboard (report 1) and gamepad (report 2), as
 * keyboards with game pads and multi-function receivers declare them. */
static const uint8_t combo_keyboard_gamepad[] = {
    0x05,0x01,0x09,0x06,0xa1,0x01,0x85,0x01,
    0x05,0x07,0x19,0xe0,0x29,0xe7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,
    0x95,0x06,0x75,0x08,0x15,0x00,0x25,0x65,0x19,0x00,0x29,0x65,0x81,0x00,0xc0,
    0x05,0x01,0x09,0x05,0xa1,0x01,0x85,0x02,
    0x05,0x09,0x19,0x01,0x29,0x08,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,
    0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x81,0x25,0x7f,0x75,0x08,0x95,0x02,0x81,0x02,0xc0};

/* The set-1 positions of the bounded CiukiOS table this port replaces
 * (usb_hid.c keycode[] before fx-usbhid): every key must stay where it was. */
static const uint16_t old_keycode[0x66] = {
    [4]=0x1e,[5]=0x30,[6]=0x2e,[7]=0x20,[8]=0x12,[9]=0x21,[10]=0x22,[11]=0x23,[12]=0x17,[13]=0x24,[14]=0x25,
    [15]=0x26,[16]=0x32,[17]=0x31,[18]=0x18,[19]=0x19,[20]=0x10,[21]=0x13,[22]=0x1f,[23]=0x14,[24]=0x16,
    [25]=0x2f,[26]=0x11,[27]=0x2d,[28]=0x15,[29]=0x2c,[30]=2,[31]=3,[32]=4,[33]=5,[34]=6,[35]=7,[36]=8,
    [37]=9,[38]=10,[39]=11,[40]=0x1c,[41]=1,[42]=0x0e,[43]=0x0f,[44]=0x39,[45]=0x0c,[46]=0x0d,[47]=0x1a,
    [48]=0x1b,[49]=0x2b,[50]=0x2b,[51]=0x27,[52]=0x28,[53]=0x29,[54]=0x33,[55]=0x34,[56]=0x35,[57]=0x3a,
    [58]=0x3b,[59]=0x3c,[60]=0x3d,[61]=0x3e,[62]=0x3f,[63]=0x40,[64]=0x41,[65]=0x42,[66]=0x43,[67]=0x44,
    [68]=0x57,[69]=0x58,[70]=0x137,[71]=0x46,[72]=0x200,[73]=0x152,[74]=0x147,[75]=0x149,[76]=0x153,
    [77]=0x14f,[78]=0x151,[79]=0x14d,[80]=0x14b,[81]=0x150,[82]=0x148,[83]=0x45,[84]=0x135,[85]=0x37,
    [86]=0x4a,[87]=0x4e,[88]=0x11c,[89]=0x4f,[90]=0x50,[91]=0x51,[92]=0x4b,[93]=0x4c,[94]=0x4d,[95]=0x47,
    [96]=0x48,[97]=0x49,[98]=0x52,[99]=0x53,[100]=0x56,[101]=0x15d};
static const uint16_t old_modifier[8] = {0x1d,0x2a,0x38,0x15b,0x11d,0x36,0x138,0x15c};

static void test_boot_devices(void)
{
    struct ciuki_hid *k = make(boot_keyboard, sizeof(boot_keyboard), 0x1234, 0x0001, 1, 0);
    assert((ciuki_hid_classes(k) & (CIUKI_HID_HAS_KEYS | CIUKI_HID_HAS_LEDS)) == (CIUKI_HID_HAS_KEYS | CIUKI_HID_HAS_LEDS));
    assert(ciuki_hid_report_bytes(k) == 8);
    /* Every usage the old table knew lands on the same set-1 position. */
    for (unsigned u = 4; u <= 0x65; u++) {
        uint8_t r[8] = {0, 0, (uint8_t)u};
        report(k, r, 8);
        if (!(nev == 1 && evs[0].type == CIUKI_HID_EV_KEY && evs[0].code == old_keycode[u] && evs[0].value == 1)) {
            fprintf(stderr, "usage %02x -> nev=%u type=%d code=%03x (want %03x)\n", u, nev, nev ? evs[0].type : -1,
                    nev ? evs[0].code : 0, old_keycode[u]);
            abort();
        }
        uint8_t z[8] = {0};
        report(k, z, 8);
        assert(nev == 1 && evs[0].code == old_keycode[u] && evs[0].value == 0);
    }
    for (unsigned m = 0; m < 8; m++) {
        uint8_t r[8] = {(uint8_t)(1u << m)};
        report(k, r, 8); assert(nev == 1 && evs[0].type == CIUKI_HID_EV_KEY && evs[0].code == old_modifier[m] && evs[0].value == 1);
        uint8_t z[8] = {0};
        report(k, z, 8); assert(nev == 1 && evs[0].code == old_modifier[m] && !evs[0].value);
    }
    /* Italian layout positions (the keymap maps them to characters):
     * < > (non-US \, usage 64h), è é [ (2Fh), + * ] (30h), ò ç @ (33h),
     * à ° # (34h), ù § (31h), \ | (35h), AltGr (E6h). */
    REPORT(k, 0x40, 0, 0x64, 0x2f, 0x30, 0x33, 0x34, 0x31);
    assert(nev == 7 && has(1, 0x138, 1) && has(1, 0x56, 1) && has(1, 0x1a, 1) && has(1, 0x1b, 1) &&
           has(1, 0x27, 1) && has(1, 0x28, 1) && has(1, 0x2b, 1));
    REPORT(k, 0, 0, 0, 0, 0, 0, 0, 0);
    assert(nev == 7 && count(CIUKI_HID_EV_KEY) == 7);
    /* ErrorRollOver (01h) keeps the last state (hid-core hid_input_array_field). */
    REPORT(k, 0, 0, 0x04, 0, 0, 0, 0, 0); assert(nev == 1);
    REPORT(k, 0, 0, 1, 1, 1, 1, 1, 1); assert(nev == 0);
    REPORT(k, 0, 0, 0, 0, 0, 0, 0, 0); assert(nev == 1 && !evs[0].value);
    /* LEDs: Num, Caps, Scroll through Linux's LED worker, SET_REPORT output. */
    nreq = 0;
    ciuki_hid_set_leds(k, 2);
    if (getenv("HID_LINUX_DEBUG")) for (unsigned i = 0; i < nreq; i++) fprintf(stderr, "req %u num=%u rtype=%u req=%d len=%zu d0=%02x\n", i, reqs[i].num, reqs[i].rtype, reqs[i].req, reqs[i].len, reqs[i].data[0]);
    assert(nreq == 1 && reqs[0].req == 0x09 && reqs[0].rtype == 2 && reqs[0].num == 0 && reqs[0].len == 1 && reqs[0].data[0] == 2);
    ciuki_hid_set_leds(k, 2); assert(nreq == 1);   /* unchanged: no request (input_get_disposition) */
    ciuki_hid_set_leds(k, 7); assert(nreq == 3 && reqs[2].data[0] == 7);   /* one worker run per changed LED */
    /* Destroying with a key held releases it. */
    REPORT(k, 0, 0, 0x04, 0, 0, 0, 0, 0); assert(nev == 1);
    nev = 0; ciuki_hid_destroy(k);
    assert(nev == 1 && evs[0].type == CIUKI_HID_EV_KEY && evs[0].code == 0x1e && !evs[0].value);

    struct ciuki_hid *m = make(boot_mouse, sizeof(boot_mouse), 0x1234, 0x0002, 2, 0);
    assert((ciuki_hid_classes(m) & CIUKI_HID_HAS_POINTER) && !(ciuki_hid_classes(m) & CIUKI_HID_HAS_WHEEL));
    REPORT(m, 0x02, 5, 0xfd); assert(nev == 3 && has(2, 1, 1) && has(3, CIUKI_HID_REL_X, 5) && has(3, CIUKI_HID_REL_Y, -3));
    REPORT(m, 0x00, 0, 0); assert(nev == 1 && has(2, 1, 0));
    REPORT(m, 0x05, 0, 0); assert(nev == 2 && has(2, 0, 1) && has(2, 2, 1));
    nev = 0; ciuki_hid_destroy(m);
    assert(nev == 2 && has(2, 0, 0) && has(2, 2, 0));
    puts("PASS hid-linux boot keyboard/mouse: old set-1 table kept for every usage, Italian positions, rollover, LEDs, held keys released at removal");
}

static void test_receiver(void)
{
    /* Interface 0: the keyboard (usage maximum A4h). */
    struct ciuki_hid *k = make(receiver_keyboard, sizeof(receiver_keyboard), 0x046d, 0xc52b, 1, 0);
    assert(ciuki_hid_classes(k) & CIUKI_HID_HAS_KEYS);
    REPORT(k, 0, 0, 0x04, 0, 0, 0, 0, 0); assert(nev == 1 && has(1, 0x1e, 1));
    ciuki_hid_destroy(k);
    /* Interface 1: mouse (ID 2), consumer (ID 3), system control (ID 4), vendor (ID 8). */
    struct ciuki_hid *h = make(receiver_mouse_descriptor, sizeof(receiver_mouse_descriptor), 0x046d, 0xc52b, 2, 0);
    unsigned c = ciuki_hid_classes(h);
    assert((c & CIUKI_HID_HAS_POINTER) && (c & CIUKI_HID_HAS_WHEEL) && (c & CIUKI_HID_HAS_HWHEEL) && (c & CIUKI_HID_HAS_CONSUMER));
    assert(!(c & CIUKI_HID_HAS_JOYSTICK) && ciuki_hid_report_bytes(h) == 8);
    /* The trial's lost button: the right button press and release. */
    REPORT(h, 2, 0x02, 0, 0, 0, 0, 0, 0); assert(nev == 1 && has(2, 1, 1));
    REPORT(h, 2, 0x00, 0, 0, 0, 0, 0, 0); assert(nev == 1 && has(2, 1, 0));
    /* 12-bit X=-2 Y=5, wheel -1, AC Pan +1, side and extra (buttons 4, 5). */
    REPORT(h, 2, 0x18, 0, 0xfe, 0x5f, 0x00, 0xff, 0x01);
    assert(nev == 6 && has(2, 3, 1) && has(2, 4, 1) && has(3, CIUKI_HID_REL_X, -2) && has(3, CIUKI_HID_REL_Y, 5) &&
           has(3, CIUKI_HID_REL_WHEEL, -1) && has(3, CIUKI_HID_REL_HWHEEL, 1));
    REPORT(h, 2, 0x00, 0, 0, 0, 0, 0, 0); assert(nev == 2 && has(2, 3, 0) && has(2, 4, 0));
    /* Consumer ID 3: Volume Up (E9h), then Mute (E2h) and Play/Pause (CDh), then nothing. */
    REPORT(h, 3, 0xe9, 0x00, 0x00, 0x00); assert(nev == 1 && has(4, CIUKI_CONSUMER_VOLUME_UP, 1));
    REPORT(h, 3, 0xe2, 0x00, 0xcd, 0x00);
    assert(nev == 3 && has(4, CIUKI_CONSUMER_VOLUME_UP, 0) && has(4, CIUKI_CONSUMER_MUTE, 1) && has(4, CIUKI_CONSUMER_PLAY_PAUSE, 1));
    REPORT(h, 3, 0, 0, 0, 0); assert(nev == 2);
    /* Brightness Up (6Fh) and Calculator (192h: a set-1 key, E0 21). */
    REPORT(h, 3, 0x6f, 0x00, 0x92, 0x01); assert(nev == 2 && has(4, CIUKI_CONSUMER_BRIGHTNESS_UP, 1) && has(1, 0x121, 1));
    REPORT(h, 3, 0, 0, 0, 0);
    /* System Control ID 4: Sleep (82h). */
    REPORT(h, 4, 0x02); assert(nev == 1 && evs[0].type == CIUKI_HID_EV_KEY && evs[0].value == 1);
    REPORT(h, 4, 0x00); assert(nev == 1 && !evs[0].value);
    /* The vendor report (ID 8) and an unknown ID produce nothing. */
    REPORT(h, 8, 0x12); assert(nev == 0);
    REPORT(h, 9, 1, 2, 3); assert(nev == 0);
    /* A short report is zero-padded, as hid_report_raw_event does. */
    REPORT(h, 2, 0x01); assert(nev == 1 && has(2, 0, 1));
    nev = 0; ciuki_hid_destroy(h); assert(nev == 1 && has(2, 0, 0));
    puts("PASS hid-linux 046d:c52b receiver: keyboard interface, right button, 12-bit axes, wheel, AC Pan, buttons 4/5, consumer and system IDs, vendor and unknown IDs ignored");
}

static void test_selftest_devices(void)
{
    struct ciuki_hid *h = make(lx_ButtonMouse, sizeof(lx_ButtonMouse), 1, 2, 2, 0);
    REPORT(h, 0x04, 1, 1); assert(nev == 3 && has(2, 2, 1));
    ciuki_hid_destroy(h);
    h = make(lx_WheelMouse, sizeof(lx_WheelMouse), 1, 3, 2, 0);
    assert(ciuki_hid_classes(h) & CIUKI_HID_HAS_WHEEL);
    REPORT(h, 0, 0, 0, 0x01); assert(nev == 1 && has(3, CIUKI_HID_REL_WHEEL, 1));
    ciuki_hid_destroy(h);
    h = make(lx_TwoWheelMouse, sizeof(lx_TwoWheelMouse), 1, 4, 2, 0);
    assert(ciuki_hid_classes(h) & CIUKI_HID_HAS_HWHEEL);
    REPORT(h, 0x02, 0x00, 0x2c, 0x01, 0xd4, 0xfe, 0x00, 0xff);
    assert(nev == 4 && has(2, 1, 1) && has(3, CIUKI_HID_REL_X, 300) && has(3, CIUKI_HID_REL_Y, -300) && has(3, CIUKI_HID_REL_HWHEEL, -1));
    ciuki_hid_destroy(h);
    h = make(lx_MIDongleMIWirelessMouse, sizeof(lx_MIDongleMIWirelessMouse), 0x2717, 0x003b, 2, 0);
    REPORT(h, 1, 0x02, 0x01, 0x00); assert(nev == 2 && has(2, 1, 1) && has(3, CIUKI_HID_REL_WHEEL, 1));
    REPORT(h, 2, 0x0a, 0x00, 0x00); assert(nev == 1 && has(3, CIUKI_HID_REL_X, 10));
    ciuki_hid_destroy(h);
    /* Resolution multiplier: hid-input sets the multiplier feature report
     * (hid_setup_resolution_multiplier) and accumulates high-resolution
     * wheel values into whole detents. */
    nreq = 0;
    h = make(lx_ResolutionMultiplierHWheelMouse, sizeof(lx_ResolutionMultiplierHWheelMouse), 1, 5, 2, 0);
    unsigned feature = 0;
    for (unsigned i = 0; i < nreq; i++) feature += reqs[i].req == 0x09 && reqs[i].rtype == 3;
    assert(feature >= 1 && (ciuki_hid_classes(h) & CIUKI_HID_HAS_HWHEEL));
    ciuki_hid_destroy(h);
    h = make(lx_PlainKeyboard, sizeof(lx_PlainKeyboard), 1, 6, 0, 0);
    uint8_t plain[21] = {1};
    plain[2] = 0x10;   /* usage 04h is bit 4 of the bitmap after the modifier byte */
    report(h, plain, sizeof(plain)); assert(nev == 1 && has(1, 0x1e, 1));
    ciuki_hid_destroy(h);
    h = make(lx_ArrayKeyboard, sizeof(lx_ArrayKeyboard), 1, 7, 1, 0);
    REPORT(h, 0x02, 0x04, 0x05, 0, 0, 0, 0); assert(nev == 3 && has(1, 0x2a, 1) && has(1, 0x1e, 1) && has(1, 0x30, 1));
    ciuki_hid_destroy(h);
    h = make(lx_LEDKeyboard, sizeof(lx_LEDKeyboard), 1, 8, 1, 0);
    assert(ciuki_hid_classes(h) & CIUKI_HID_HAS_LEDS);
    nreq = 0; ciuki_hid_set_leds(h, 1); assert(nreq == 1 && reqs[0].data[0] == 1);
    ciuki_hid_destroy(h);
    h = make(lx_PrimaxKeyboard, sizeof(lx_PrimaxKeyboard), 1, 9, 1, 0);
    assert(ciuki_hid_classes(h) & CIUKI_HID_HAS_KEYS);
    ciuki_hid_destroy(h);
    h = make(lx_AppleKeyboard, sizeof(lx_AppleKeyboard), 0x05ac, 0x0256, 1, 0);
    assert(ciuki_hid_classes(h) & CIUKI_HID_HAS_KEYS);
    ciuki_hid_destroy(h);
    h = make(lx_SaitekGamepad, sizeof(lx_SaitekGamepad), 0x06a3, 0xff0d, 0, 0);
    assert(ciuki_hid_classes(h) & CIUKI_HID_HAS_JOYSTICK);
    ciuki_hid_destroy(h);
    h = make(lx_AsusGamepad, sizeof(lx_AsusGamepad), 0x0b05, 0x4500, 0, 0);
    assert(ciuki_hid_classes(h) & CIUKI_HID_HAS_JOYSTICK);
    ciuki_hid_destroy(h);
    puts("PASS hid-linux selftest devices: button/wheel/two-wheel/MI dongle/resolution-multiplier mice, plain/array/LED/Primax/Apple keyboards, Saitek/Asus gamepads");
}

/* Robustness: mutated descriptors and random reports never crash, leak or
 * report events outside the seam's ranges (ASan/UBSan build). */
static void test_fuzz(void)
{
    const struct { const uint8_t *d; unsigned n; } seeds[] = {
        {receiver_mouse_descriptor, sizeof(receiver_mouse_descriptor)}, {receiver_keyboard, sizeof(receiver_keyboard)},
        {lx_TwoWheelMouse, sizeof(lx_TwoWheelMouse)}, {lx_AsusGamepad, sizeof(lx_AsusGamepad)}, {lx_PlainKeyboard, sizeof(lx_PlainKeyboard)}};
    uint32_t seed = 0x1234567;
    unsigned created = 0;
    for (unsigned round = 0; round < 3000; round++) {
        uint8_t d[512];
        unsigned n = seeds[round % 5].n;
        memcpy(d, seeds[round % 5].d, n);
        for (unsigned k = 0; k < 1 + round % 4; k++) { seed = seed * 1103515245u + 12345u; d[(seed >> 8) % n] ^= (uint8_t)(seed >> 20); }
        struct ciuki_hid_params p = {.descriptor = d, .length = n, .vendor = 1, .product = 1, .name = "fuzz",
                                     .raw_request = transport, .event = sink};
        struct ciuki_hid *h = NULL;
        if (ciuki_hid_create(&h, &p)) { assert(!h); continue; }
        created++;
        for (unsigned r = 0; r < 20; r++) {
            uint8_t b[64];
            for (unsigned i = 0; i < sizeof(b); i++) { seed = seed * 1103515245u + 12345u; b[i] = (uint8_t)(seed >> 16); }
            nev = 0;
            ciuki_hid_report(h, b, 1 + (seed >> 8) % 64);
            for (unsigned i = 0; i < nev; i++) {
                assert((evs[i].type >= CIUKI_HID_EV_KEY && evs[i].type <= CIUKI_HID_EV_CONSUMER) || evs[i].type == CIUKI_HID_EV_ABS);
                if (evs[i].type == CIUKI_HID_EV_ABS) assert(evs[i].code <= 65535 && evs[i].value >= 0 && evs[i].value <= 65535);
                if (evs[i].type == CIUKI_HID_EV_BUTTON) assert(evs[i].code <= 4);
                if (evs[i].type == CIUKI_HID_EV_REL) assert(evs[i].code <= CIUKI_HID_REL_HWHEEL);
                if (evs[i].type == CIUKI_HID_EV_CONSUMER) assert(evs[i].code >= 1 && evs[i].code <= 8);
                if (evs[i].type == CIUKI_HID_EV_KEY) assert(evs[i].code && evs[i].code <= 0x200);
            }
        }
        ciuki_hid_set_leds(h, seed & 7);
        ciuki_hid_destroy(h);
    }
    assert(created > 100);
    printf("PASS hid-linux fuzz: 3000 mutated descriptors (%u connected), random reports, events in range, no leak\n", created);
}

static void test_tablet_and_combo(void)
{
    struct ciuki_hid *t = make(qemu_tablet, sizeof(qemu_tablet), 0x0627, 0x0001, 2, 0);
    unsigned c = ciuki_hid_classes(t);
    assert((c & CIUKI_HID_HAS_ABSOLUTE) && (c & CIUKI_HID_HAS_WHEEL) && !(c & CIUKI_HID_HAS_JOYSTICK));
    /* Left button down at the screen's centre-right edge: X 3FFFh, Y 7FFFh. */
    REPORT(t, 0x01, 0xff, 0x3f, 0xff, 0x7f, 0x00);
    assert(nev == 2 && has(2, 0, 1) && has(CIUKI_HID_EV_ABS, 0x3fffu * 65535u / 0x7fffu, 65535));
    REPORT(t, 0x00, 0xff, 0x3f, 0xff, 0x7f, 0x00); assert(nev == 1 && has(2, 0, 0));   /* same place: no move */
    REPORT(t, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01);
    assert(nev == 2 && has(CIUKI_HID_EV_ABS, 0, 0) && has(3, CIUKI_HID_REL_WHEEL, 1));
    ciuki_hid_destroy(t);
    struct ciuki_hid *k = make(combo_keyboard_gamepad, sizeof(combo_keyboard_gamepad), 0x1234, 0x5678, 0, 0);
    c = ciuki_hid_classes(k);
    assert((c & CIUKI_HID_HAS_KEYS) && (c & CIUKI_HID_HAS_JOYSTICK));
    REPORT(k, 1, 0x00, 0x04, 0, 0, 0, 0, 0); assert(nev == 1 && has(1, 0x1e, 1));
    REPORT(k, 2, 0x03, 0x40, 0xc0); assert(nev == 0);   /* the gamepad part is the joystick layer's */
    REPORT(k, 1, 0, 0, 0, 0, 0, 0, 0); assert(nev == 1 && has(1, 0x1e, 0));
    ciuki_hid_destroy(k);
    puts("PASS hid-linux QEMU usb-tablet (absolute position 0..65535, buttons, wheel) and keyboard+gamepad combination (keys delivered, gamepad left to the joystick layer)");
}
int main(void)
{
    test_tablet_and_combo();
    test_boot_devices();
    test_receiver();
    test_selftest_devices();
    test_fuzz();
    if (live_blocks) { fprintf(stderr, "leaked %u blocks\n", live_blocks); return 1; }
    puts("PASS hid-linux port: no allocation outlives its device");
    return 0;
}
