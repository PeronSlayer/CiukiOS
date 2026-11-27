/* fx-usbhid: the Linux v6.12 HID core and HID input mapping, ported whole
 * (third_party/linux-hid, src/kernel/usb/hid_linux). This is the only seam:
 * the USB transport creates one device per HID interface, feeds it the
 * interrupt reports, and receives CiukiOS input events back. Linux types
 * never cross it. docs/validation/fx-usbhid.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_HID_LINUX_H_SEAM
#define CIUKI_HID_LINUX_H_SEAM
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Events delivered by ciuki_hid_report (and by ciuki_hid_set_leds never). */
enum ciuki_hid_event {
    CIUKI_HID_EV_KEY = 1,      /* code: CiukiOS set-1 position (0x100|E0 byte, 0x200 Pause); value 0/1 */
    CIUKI_HID_EV_BUTTON,       /* code: 0 left, 1 right, 2 middle, 3 side (XBUTTON1), 4 extra (XBUTTON2) */
    CIUKI_HID_EV_REL,          /* code: CIUKI_HID_REL_*; value: signed count */
    CIUKI_HID_EV_CONSUMER,     /* code: CIUKI_CONSUMER_* action (abi.h); value 0/1 */
    CIUKI_HID_EV_SYNC,         /* end of one report's events */
    CIUKI_HID_EV_ABS,          /* absolute pointer: code = X, value = Y, both 0..65535 (MOUSEEVENTF_ABSOLUTE) */
};
enum { CIUKI_HID_REL_X, CIUKI_HID_REL_Y, CIUKI_HID_REL_WHEEL, CIUKI_HID_REL_HWHEEL };
/* What the mapping produced at connect time (ciuki_hid_classes). */
#define CIUKI_HID_HAS_KEYS 1u       /* keyboard or keypad keys */
#define CIUKI_HID_HAS_POINTER 2u    /* relative X/Y and pointer buttons */
#define CIUKI_HID_HAS_WHEEL 4u
#define CIUKI_HID_HAS_HWHEEL 8u
#define CIUKI_HID_HAS_CONSUMER 16u  /* media/consumer/system keys */
#define CIUKI_HID_HAS_LEDS 32u
#define CIUKI_HID_HAS_JOYSTICK 64u  /* game controller axes/buttons (fed by the CiukiOS joystick layer) */
#define CIUKI_HID_HAS_ABSOLUTE 128u /* absolute pointer (USB tablet, digitizer, touch screen) */

struct ciuki_hid_params {
    const uint8_t *descriptor;
    unsigned length;
    uint16_t vendor, product, version;
    uint8_t country, interface;
    uint8_t boot_protocol;   /* bInterfaceProtocol: 1 keyboard, 2 mouse, 0 none */
    const char *name;
    void *ctx;
    /* HID 1.11 7.2.1/7.2.2 over the control pipe: reqtype 0x01 GET_REPORT or
     * 0x09 SET_REPORT; rtype 1 input, 2 output, 3 feature; buf holds the
     * report with its ID byte first when reportnum != 0 (Linux usbhid). */
    int (*raw_request)(void *ctx, uint8_t reportnum, uint8_t *buf, size_t len, uint8_t rtype, int reqtype);
    void (*event)(void *ctx, enum ciuki_hid_event type, unsigned code, int32_t value);
};
struct ciuki_hid;
/* 0 or a negative errno (-ENODEV: the HID core found no input listener). */
int ciuki_hid_create(struct ciuki_hid **out, const struct ciuki_hid_params *);
/* One interrupt IN report, exactly as received (report ID first if numbered). */
int ciuki_hid_report(struct ciuki_hid *, const uint8_t *data, unsigned length);
/* Num, Caps, Scroll (bits 0, 1, 2), through Linux's LED worker. */
void ciuki_hid_set_leds(struct ciuki_hid *, unsigned leds);
unsigned ciuki_hid_classes(const struct ciuki_hid *);
/* The longest input report in bytes, report ID included. */
unsigned ciuki_hid_report_bytes(const struct ciuki_hid *);
/* Every pressed key and button released through the sink, then freed. */
void ciuki_hid_destroy(struct ciuki_hid *);

/* Platform services the port needs (src/kernel/usb/hid_platform.c in the
 * kernel, the test harness on the host). Memory is zeroed. */
void *ciuki_hid_platform_alloc(size_t bytes);
/* fx-phantomclick: the HID memory reserved at boot (hid_platform.c). */
#define CIUKI_HID_PARSER_SLOTS 4u       /* parsers at once: one per USB host worker (USB_HOST_MAX, asserted in usb_hid.c) */
#define CIUKI_HID_POOL_INTERFACES 8u    /* interfaces whose persistent objects are reserved */
void ciuki_hid_platform_reserve(void);  /* boot, after pmm_init/kheap_init, before usb_init */
unsigned ciuki_hid_parser_budget(uint32_t usable_pages, uint32_t free_normal_pages);
void ciuki_hid_platform_stats(uint32_t *pages, uint32_t *hits, uint32_t *fallbacks, uint32_t *refused);
unsigned ciuki_hid_platform_peak(void);
void ciuki_hid_platform_free(void *);
void ciuki_hid_platform_log(const char *line);
uint64_t ciuki_hid_platform_ms(void);
#endif
