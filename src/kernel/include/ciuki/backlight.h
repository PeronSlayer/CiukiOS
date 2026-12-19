/* fx-powerdisp: panel backlight methods and the call-73 BRIGHTNESS record
 * (docs/design/power-display.md). Kernel-only header.
 *
 * Pure model (core/backlight_model.c, host-tested, no kernel state):
 *  - backlight_bcl_parse copies Linux v6.12 drivers/acpi/acpi_video.c
 *    acpi_video_get_levels: integers only, duplicate neighbours skipped
 *    after the first two, the AC/battery pair inserted when the firmware
 *    left it out (_BCL_no_ac_battery_levels), a list starting with its
 *    maximum is sorted ascending (_BCL_reversed);
 *  - backlight_next_level copies acpi_video_get_next_level (notify
 *    0x85 cycle, 0x86 increase, 0x87 decrease, 0x88 zero, 0x89 off);
 *  - backlight_bqc_level copies acpi_video_bqc_value_to_level;
 *  - backlight_thinkpad_level copies thinkpad_acpi.c
 *    tpacpi_brightness_nvram_get (TP_NVRAM_ADDR_BRIGHTNESS 5Eh, level
 *    bits 0-3, masked by bright_maxlvl = 7 without a _BCL).
 *
 * Service (core/backlight.c): one method at a time. The method publishes
 * its levels and the current level; SET requests are handed to the
 * method's own worker through `request` (never firmware in the caller).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_BACKLIGHT_H
#define CIUKI_BACKLIGHT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ckm_export.h"
#include <ciuki/abi.h>

#define BACKLIGHT_MAX 32u           /* supported steps kept (CIUKI_BACKLIGHT levels <= 32) */
#define BACKLIGHT_BCL_MAX 64u       /* raw _BCL elements accepted */
/* ACPI Appendix B.6 output-device notifications (Linux include/acpi/video.h). */
#define BACKLIGHT_NOTIFY_CYCLE 0x85u
#define BACKLIGHT_NOTIFY_INC 0x86u
#define BACKLIGHT_NOTIFY_DEC 0x87u
#define BACKLIGHT_NOTIFY_ZERO 0x88u
#define BACKLIGHT_NOTIFY_OFF 0x89u
/* thinkpad_acpi.c v6.12 */
#define BACKLIGHT_TP_NVRAM 0x5eu      /* /dev/nvram offset (TP_NVRAM_ADDR_BRIGHTNESS) */
/* fx-brightset: the RTC CMOS index, NVRAM_FIRST_BYTE (14) + 5Eh (Linux
 * drivers/char/nvram.c __nvram_read_byte); see ciuki/thinkpad_ec.h. */
#define BACKLIGHT_TP_CMOS (14u + BACKLIGHT_TP_NVRAM)
#define BACKLIGHT_TP_LEVEL_MASK 0x0fu
#define BACKLIGHT_TP_TOGGLE 0x20u     /* TP_NVRAM_MASK_HKT_BRIGHTNESS */
#define BACKLIGHT_TP_MAXLVL 7u        /* 8 levels: no _BCL (tpacpi_detect_brightness_capabilities) */

struct backlight_levels {
    uint32_t count;                 /* supported levels (ascending when !unordered) */
    uint32_t level[BACKLIGHT_MAX];  /* firmware values, the _BCL scale */
    uint32_t ac, battery;           /* _BCL[0], _BCL[1] (firmware values) */
    uint32_t max;                   /* largest value seen */
    bool reversed, no_ac_battery, unordered, truncated;
};
/* values/valid: the raw _BCL elements (valid[i] false for a non-integer
 * element, which Linux skips). 0, or -EINVAL with fewer than the two
 * leading elements or fewer than two usable levels. */
int backlight_bcl_parse(const uint64_t *values, const bool *valid, unsigned n, struct backlight_levels *out);
/* Exact index of `value` in the levels, or -1. */
int backlight_index(const struct backlight_levels *, uint32_t value);
/* Index of the level nearest to `value` (ties: the lower). */
unsigned backlight_nearest(const struct backlight_levels *, uint32_t value);
uint32_t backlight_next_level(const struct backlight_levels *, uint32_t current, uint32_t event);
uint32_t backlight_bqc_level(const struct backlight_levels *, uint64_t bqc, bool use_index);
/* 0..100 of the firmware's own maximum; UNKNOWN for an unknown value. */
uint32_t backlight_percent(const struct backlight_levels *, uint32_t value);
/* thinkpad_acpi.c tpacpi_brightness_nvram_get; inline so drivers need no model object. */
static inline unsigned backlight_thinkpad_level(uint8_t nvram)
{ return (nvram & BACKLIGHT_TP_LEVEL_MASK) & BACKLIGHT_TP_MAXLVL; }

/* ---- service ---- */
struct backlight_method {
    uint32_t method;                /* CIUKI_BACKLIGHT_ACPI / _THINKPAD / _NATIVE */
    uint32_t flags;                 /* CIUKI_BACKLIGHT_CAN_SET / _HOTKEYS */
    struct backlight_levels levels;
    /* Hands a level index to the method's worker; never blocks, never
     * calls firmware. NULL for a read-only method. */
    int (*request)(void *ctx, uint32_t index);
    void *ctx;
    /* fx-intelops round 2: a brightness key for a method the firmware does
     * not step itself (NATIVE): the level index backlight_hotkey chose,
     * handed to the method's worker like a request but reported as a
     * firmware change (`changes`). NULL: keys are not applied. */
    int (*hotkey)(void *ctx, uint32_t index);
};
/* One method at a time, in Linux v6.1 acpi_video_get_backlight_type's
 * order (fx-intelops round 3 lead decision, core/backlight.c prefers):
 * ACPI video, then NATIVE (before ACPI video on Windows 8+ firmware), then
 * the ThinkPad NVRAM level. A registration the order prefers replaces the
 * registered method (whose hooks are then never called again); any other
 * is -EBUSY. -EINVAL for a bad record. */
int backlight_register(const struct backlight_method *);
/* fx-brightset: a registered read-only method proved it can set the level
 * (ThinkPad \CMOS read-back, ciuki/thinkpad_cmos.h): CAN_SET and the
 * request hook are added and the method line is logged again with set=1.
 * 0, -ENOENT when `method` is not the registered one, -EALREADY. */
int backlight_enable_set(uint32_t method, int (*request)(void *ctx, uint32_t index), void *ctx);
/* fx-intelops round 2, lead decision 4a: an ACPI video-bus brightness
 * notification (BACKLIGHT_NOTIFY_*) while no ACPI backlight output exists:
 * Linux's acpi_video reports it as a KEY_BRIGHTNESS* input event that user
 * space applies to the native backlight; here the registered method's
 * hotkey hook gets the next step by index from the current one (cycle,
 * increase, decrease, zero/off: acpi_video_get_next_level's choices over
 * the method's ascending steps). 0, -ENOENT without such a method,
 * -EINVAL. Any context that may not block (the ACPI worker's notify
 * handler). */
int backlight_hotkey(uint32_t event);
/* A method withdrawn (ACPI ownership stopped): the record becomes NONE. */
void backlight_unregister(uint32_t method);
/* The method's current firmware value. `requested` true when it answers a
 * SET request (clears PENDING, error is the result), false when the
 * firmware or its keys changed the level (counted in `changes`). */
void backlight_report(uint32_t method, uint32_t value, bool requested, int error);
CKM_EXPORT void backlight_snapshot(struct ciuki_backlight *out);
/* Call 73 BRIGHTNESS / BRIGHTNESS_SET. */
int32_t backlight_record_call(uint32_t action, uint32_t address, uint32_t bytes);
/* Host seam: the SET path without a user copy. */
int backlight_set_index(uint32_t index);
void backlight_reset(void);           /* host harnesses */
#endif
