/* fx-powerdisp: pure backlight decisions (docs/design/power-display.md).
 * Sequences copied from Linux v6.12:
 *  drivers/acpi/acpi_video.c acpi_video_get_levels, acpi_video_get_next_level,
 *  acpi_video_bqc_value_to_level;
 *  drivers/platform/x86/thinkpad_acpi.c tpacpi_brightness_nvram_get.
 * No kernel state, no I/O: host tests link it alone.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/backlight.h>


static void sort_ascending(uint32_t *v, unsigned n)
{
    for (unsigned i = 1; i < n; i++) {
        uint32_t x = v[i]; unsigned j = i;
        while (j && v[j - 1] > x) { v[j] = v[j - 1]; j--; }
        v[j] = x;
    }
}

int backlight_bcl_parse(const uint64_t *values, const bool *valid, unsigned n, struct backlight_levels *out)
{
    /* Linux reserves two extra slots for firmware that omits the AC and
     * battery entries; raw[0..1] are those entries, raw[2..] the levels. */
    uint32_t raw[BACKLIGHT_BCL_MAX + 2];
    unsigned count = 0;
    uint32_t max = 0;
    if (!values || !out) return -EINVAL;
    *out = (struct backlight_levels){0};
    if (n < 2) return -EINVAL;                              /* package.count < ACPI_VIDEO_FIRST_LEVEL */
    if (n > BACKLIGHT_BCL_MAX) { n = BACKLIGHT_BCL_MAX; out->truncated = true; }
    for (unsigned i = 0; i < n; i++) {
        if (valid && !valid[i]) continue;                   /* "Invalid data": skipped */
        uint32_t value = (uint32_t)values[i];
        if (count > 2 && raw[count - 1] == value) continue; /* duplicate neighbours */
        raw[count] = value;
        if (value > max) max = value;
        count++;
    }
    if (count < 2) return -EINVAL;
    unsigned matches = 0;
    for (unsigned i = 2; i < count; i++) {
        if (raw[i] == raw[0]) matches++;
        if (raw[i] == raw[1]) matches++;
    }
    if (matches < 2) {
        /* _BCL_no_ac_battery_levels: the first entries are levels too. */
        unsigned shift = 2 - matches;
        for (unsigned i = count - 1 + shift; i >= 2; i--) raw[i] = raw[i - shift];
        count += shift;
        out->no_ac_battery = true;
    }
    if (count > 2 && max == raw[2]) {                       /* _BCL_reversed */
        out->reversed = true;
        sort_ascending(raw + 2, count - 2);
    } else if (count > 2 && max != raw[count - 1]) out->unordered = true;
    unsigned levels = count - 2;
    if (levels > BACKLIGHT_MAX) { levels = BACKLIGHT_MAX; out->truncated = true; }
    if (levels < 2) return -EINVAL;                         /* nothing to choose between */
    out->count = levels; out->ac = raw[0]; out->battery = raw[1]; out->max = max;
    for (unsigned i = 0; i < levels; i++) out->level[i] = raw[i + 2];
    return 0;
}

int backlight_index(const struct backlight_levels *l, uint32_t value)
{
    for (unsigned i = 0; l && i < l->count; i++) if (l->level[i] == value) return (int)i;
    return -1;
}

unsigned backlight_nearest(const struct backlight_levels *l, uint32_t value)
{
    unsigned best = 0; uint32_t distance = UINT32_MAX;
    for (unsigned i = 0; l && i < l->count; i++) {
        uint32_t d = l->level[i] > value ? l->level[i] - value : value - l->level[i];
        if (d < distance || (d == distance && l->level[i] < l->level[best])) { distance = d; best = i; }
    }
    return best;
}

/* acpi_video_get_next_level: the nearest level first, then the step. Linux
 * starts min/min_above at 255 and max/max_below at 0 (the _BCL scale is
 * 0..100 by the specification); kept as is. */
uint32_t backlight_next_level(const struct backlight_levels *l, uint32_t current, uint32_t event)
{
    int min = 255, max = 0, min_above = 255, max_below = 0, delta = 255;
    int cur = (int)(current > 255 ? 255 : current);
    for (unsigned i = 0; i < l->count; i++) {
        int v = (int)l->level[i];
        int d = v - cur;
        if ((d < 0 ? -d : d) < (delta < 0 ? -delta : delta)) {
            delta = d;
            if (!delta) break;
        }
    }
    cur += delta;
    for (unsigned i = 0; i < l->count; i++) {
        int v = (int)l->level[i];
        if (v < min) min = v;
        if (v > max) max = v;
        if (v < min_above && v > cur) min_above = v;
        if (v > max_below && v < cur) max_below = v;
    }
    switch (event) {
    case BACKLIGHT_NOTIFY_CYCLE: return (uint32_t)(cur < max ? min_above : min);
    case BACKLIGHT_NOTIFY_INC: return (uint32_t)(cur < max ? min_above : max);
    case BACKLIGHT_NOTIFY_DEC: return (uint32_t)(cur > min ? max_below : min);
    case BACKLIGHT_NOTIFY_ZERO: case BACKLIGHT_NOTIFY_OFF: return 0;
    default: return (uint32_t)cur;
    }
}

uint32_t backlight_bqc_level(const struct backlight_levels *l, uint64_t bqc, bool use_index)
{
    if (!use_index) return (uint32_t)bqc;
    if (l->reversed) bqc = bqc < l->count ? l->count - 1 - bqc : bqc;
    return bqc < l->count ? l->level[bqc] : CIUKI_POWER_UNKNOWN;
}

uint32_t backlight_percent(const struct backlight_levels *l, uint32_t value)
{
    if (!l || value == CIUKI_POWER_UNKNOWN || !l->max) return CIUKI_POWER_UNKNOWN;
    if (value >= l->max) return 100;
    return (uint32_t)(((uint64_t)value * 100u + l->max / 2) / l->max);
}

