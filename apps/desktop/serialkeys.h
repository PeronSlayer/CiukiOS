/* SPDX-License-Identifier: MIT
 * fx-bc-acc1 AC-6: SerialKeys, the GIDEI receiver (docs/design/accessibility.md, "SerialKeys").
 *
 * Windows 98 Resource Kit, appendix H ("Replacing the Mouse or Keyboard with Other Devices"): a communications
 * aid on a serial port sends coded command strings that are treated as keyboard and mouse input. The protocol is
 * Trace R&D Center's General Input Device Emulating Interface (GIDEI Draft 2.0, 1994), as Microsoft Knowledge Base
 * article 260739 ("SerialKeys Advanced Usage and Troubleshooting") describes it for Windows 95/98/NT/2000.
 *
 * The engine is pure: one received byte (or one tick) in, the keyboard and pointer events, the baud-rate change and
 * the feedback out. The desktop glue (serialkeys_desktop.c) owns the port and delivers the events. */
#ifndef CIUKI_DESKTOP_SERIALKEYS_H
#define CIUKI_DESKTOP_SERIALKEYS_H
#include <stdint.h>

/* SERIALKEYS.dwFlags (winuser.h) and the settings' range. */
#define SK_SERKF_SERIALKEYSON 0x1u
#define SK_SERKF_AVAILABLE 0x2u
#define SK_SERKF_INDICATOR 0x4u
#define SK_PORT_MIN 1u
#define SK_PORT_MAX 4u
#define SK_BAUD_DEFAULT 300u          /* GIDEI: every interface starts (and resets) at 300 baud */
/* The rates the Windows SerialKeys Settings dialog and the GIDEI baudrate command offer. */
static const uint32_t sk_baud_rates[] = {300, 600, 1200, 2400, 4800, 9600, 19200};
#define SK_BAUD_RATES 7u
static inline int sk_baud_valid(uint32_t baud)
{
    for (unsigned i = 0; i < SK_BAUD_RATES; i++) if (sk_baud_rates[i] == baud) return 1;
    return 0;
}

enum sk_event_type {
    SK_EV_KEY = 1,        /* code: set-1 scan code (0x100 = E0 prefix, 0x200 Pause); value 1 down, 0 up */
    SK_EV_MOVE,           /* x, y: relative pixels */
    SK_EV_GOTO,           /* x, y: absolute screen position */
    SK_EV_BUTTON,         /* code: 1 left, 2 right, 3 middle, 4, 5; value 1 down, 0 up */
    SK_EV_BAUD,           /* code: the new rate */
    SK_EV_STATUS,         /* a NUL: the interface answers XON when ready */
    SK_EV_RESET,          /* three NULs: back to 300 baud, everything released */
    SK_EV_ERROR,          /* an unknown command or name: short beep (KB 260739) */
};
struct sk_event { int type, code, value, x, y; };
#define SK_OUT_EVENTS 48
struct sk_out { unsigned count; struct sk_event ev[SK_OUT_EVENTS]; };

#define SK_SEQUENCE_MAX 96
#define SK_KEYS_MAX 5               /* "up to five keys" in combine, hold and lock */
#define SK_ANCHORS 27               /* a..z and the unnamed toggle anchor */
struct serialkeys {
    int escape;                     /* inside an <esc> ... '.' sequence */
    char seq[SK_SEQUENCE_MAX]; unsigned len;
    unsigned nuls;                  /* consecutive NUL bytes */
    int last_cr;                    /* the previous character was CR (an LF after it is not a second Enter) */
    int held[SK_KEYS_MAX]; unsigned held_count;      /* hold: released after the next key */
    int locked[SK_KEYS_MAX * 2]; unsigned locked_count;
    unsigned buttons_locked;        /* moulock bits, 1 << button */
    int anchor_x[SK_ANCHORS], anchor_y[SK_ANCHORS]; uint32_t anchor_set;
    int go_dx, go_dy; unsigned go_speed; uint64_t go_last_ns; int go_rem_x, go_rem_y;
};

void sk_init(struct serialkeys *);
/* One received byte; (px, py) is the pointer position now (anchors). */
void sk_byte(struct serialkeys *, uint8_t byte, int px, int py, uint64_t now_ns, struct sk_out *);
/* Continuous motion (mougo): pointer steps due by now. */
void sk_tick(struct serialkeys *, uint64_t now_ns, struct sk_out *);
/* Absolute time of the next motion step, 0 when idle. */
uint64_t sk_wake_ns(const struct serialkeys *, uint64_t now_ns);
/* Releases every held and locked key and button (port closed, feature switched off). */
void sk_release_all(struct serialkeys *, struct sk_out *);
/* GIDEI key name (lower case, spaces removed) to scan code; -1 when unknown. */
int sk_key_code(const char *name);
/* A character typed in character mode: scan code and whether Shift is needed (US 101-key layout, which SerialKeys
 * emulates); -1 when the byte types nothing. */
int sk_char_code(uint8_t c, int *shift);
#endif
