/* Ordered kernel input, F1. No user ABI is published here.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_INPUT_H
#define CIUKI_INPUT_H

#include <stdint.h>
#include <stdbool.h>
#include "sync.h"
#include <ciuki/input_abi.h>

#define INPUT_CAPACITY 256u
enum input_type { INPUT_KEY = 1, INPUT_REL, INPUT_BTN, INPUT_TEXT, INPUT_RESYNC, INPUT_ABS };
enum input_hid_type { INPUT_USAGE = 7, INPUT_CONSUMER, INPUT_JOY_AXIS,
    INPUT_JOY_HAT, INPUT_JOY_BUTTON, INPUT_DEVICE };
enum input_axis { INPUT_X, INPUT_Y, INPUT_WHEEL, INPUT_HWHEEL };   /* fx-usbhid: HWHEEL, USB only */
enum input_button { INPUT_LEFT, INPUT_RIGHT, INPUT_MIDDLE, INPUT_SIDE, INPUT_EXTRA };
enum input_source { INPUT_NATIVE = 1, INPUT_FIRMWARE, INPUT_USB };
/* Live producers, independent of the boot-time i8042 activation result.
 * PS/2 and firmware activate a keyboard/mouse pair; USB counts HID interfaces.
 * An input grant remains valid even when every count is zero. */
struct input_devices { unsigned ps2, firmware, usb; };
void input_devices_snapshot(struct input_devices *out);
void input_devices_changed(enum input_source source, bool attached);
bool input_power_resume_ready(void);
int input_power_suspend(void);
int input_power_resume(void);
#define INPUT_F_RESYNC 1u
/* Public set-1 positions: ordinary scan byte, E0 positions = 0x100 |
 * scan byte. Pause = 0x200 (a synthetic down/up, no hardware break code).
 * This encoding is independent of the character layout. */
#define INPUT_REPEAT_DELAY_MS 500u
#define INPUT_REPEAT_INTERVAL_MS 33u
unsigned input_repeat_delay(void);
unsigned input_repeat_interval(void);
unsigned input_lock_leds(void);
struct ciuki_keyboard_settings;
int input_keyboard_settings(const struct ciuki_keyboard_settings *);
/* USB producer: balanced transitions per HID interface, thread context.
 * Merges with native PS/2 held state, even when i8042 activation failed. */
void input_usb_event(uint16_t type, uint16_t code, int32_t value, gen_t generation, uint64_t tick);
/* Balanced serial-mouse transitions merge with the existing pointer state. */
void input_serial_event(uint16_t type, uint16_t code, int32_t value, gen_t generation, uint64_t tick);
void input_hid_event(uint16_t type, uint16_t code, int32_t value, uint32_t device,
                     gen_t generation, uint64_t tick);

/* --- sec-k07 (begin): trusted console input domain ---
 * INPUT_ATTENTION is queued only by the kernel's physical secure attention
 * filter and only while the queue feeds the trusted domain; code is the
 * CIUKI_SECURITY_SECURE_* reason. Grants deliver it to LOGON_UI alone. */
enum { INPUT_ATTENTION = 13 };
/* fx-usbhid: an absolute pointer position (USB tablet, digitizer): value =
 * x | y << 16, each 0..65535 over the screen (Windows MOUSEEVENTF_ABSOLUTE
 * normalized coordinates). USB/serial producers only. */
enum { INPUT_POINTER_ABS = 14 };
bool input_secure_trusted(void);
/* fx-phantomclick: IRQs disabled; the desktop ended the full-screen mouse
 * route with a button transition the lease holder never read (proc/lease_input.c). */
void input_lease_handback(uint16_t code, bool down, uint64_t tick);
/* fx-phantomclick: IRQs disabled; the desktop's queue holds a button
 * transition or resync it has not read (proc/lease_input.c refuses to arm). */
bool input_buttons_pending(void);
void input_secure_domain(bool trusted, uint32_t attention);
void input_secure_stats(uint64_t *discarded, uint64_t *attentions);
/* sec-user-06: the T boot's security.lock_latency only (drivers/i8042.c);
 * -EPERM outside a self-test boot, -ENOENT before the LOGON role. */
int input_selftest_attention(void);
struct input_event;
bool input_read_domain(struct input_event *out, bool trusted);
/* --- sec-k07 (end) --- */

#define INPUT_KEY_A 0x1Eu
#define INPUT_KEY_PAUSE 0x200u

struct input_event {
    uint16_t type, code;
    int32_t value;
    uint64_t tick, sequence;
    gen_t generation;
    uint16_t source, flags;
    uint64_t lost_count; /* RESYNC only; cumulative discarded events */
    uint32_t device; /* HID extension only; stable logical interface locator */
    /* fx-gamekeys: KEY value 2 only; further autorepeats of the same key
     * that arrived while this one was still unread (Windows repeat count
     * minus one, Microsoft "About Keyboard Input", Repeat Count). */
    uint32_t repeats;
};
struct input_stats {
    uint64_t overflow, resync, duplicates, repeats, bytes, errors;
    unsigned pending, keys_down, buttons;
    bool state_lost;
    /* fx-gamekeys: key edges queued (presses, releases), autorepeats folded
     * into an unread repeat, device overrun codes (set 2 00h, FFh), and the
     * keys forgotten after lost keyboard bytes (their break may be gone). */
    uint64_t presses, releases, coalesced, overruns, forgotten;
};
/* fx-gamekeys: the counters of one full-screen lease (proc/lease_input.c),
 * taken under the queue's IRQ exclusion. */
struct input_key_stats {
    uint64_t presses, releases, repeats, coalesced, overruns, resync, overflow, forgotten;
    unsigned keys_down;
};
void input_key_snapshot(struct input_key_stats *out);
/* fx-stuckfire: the physical keyboard and pointer of the merged queue (PS/2,
 * USB HID, firmware), for a DOS VM that regains the input: Windows 98's VKD
 * keeps a VM's shift state in step with the global one
 * (docs/validation/fx-stuckfire.md). down: keys held (bit = position, as
 * INPUT_KEY codes); locks: Caps 4, Num 2, Scroll 1 (input_lock_leds);
 * buttons: bits 0-4; sequence: the last queued event's sequence (low 32
 * bits, as the desktop relays it); modifier_up: the sequence position of
 * each INPUT_SHIFT_CODES key's last release. False without a queue. */
#define INPUT_SHIFT_CODES { 0x2Au, 0x36u, 0x1Du, 0x11Du, 0x38u, 0x138u }
enum { INPUT_SHIFT_KEYS = 6 };
struct input_physical {
    uint8_t down[64];
    uint8_t locks, buttons;
    uint32_t sequence;
    uint32_t modifier_up[INPUT_SHIFT_KEYS];
};
bool input_physical_snapshot(struct input_physical *out);
struct input_digest {
    uint32_t hash, text_hash;
    uint64_t events, characters, key_transitions, button_transitions;
    int64_t x, y;
};

/* One consumer in thread context; never reads the controller. KEY value is
 * 0=up, 1=down, 2=repeat. Overflow discards stale queued events, counts them,
 * and queues one RESYNC before the triggering event and fresh transitions.
 * RESYNC carries lost_count and the current button bitmap in value (bits
 * 0-4); consumers release remembered keys. state_lost is latched telemetry,
 * not a flag on subsequent events. */
bool input_read(struct input_event *out);
void input_snapshot(struct input_stats *out);
char input_unshifted(uint16_t code);
void input_digest_init(struct input_digest *d);
void input_digest_add(struct input_digest *d, const struct input_event *e);

#endif
