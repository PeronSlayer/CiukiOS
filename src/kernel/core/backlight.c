/* fx-powerdisp: the one panel-backlight method and the call-73 BRIGHTNESS
 * record (docs/design/power-display.md). No firmware runs here: the method
 * publishes its state and receives SET requests through its own worker.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/backlight.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/uaddr.h>
#include <ciuki/session_events.h>

static struct backlight_method method;
static bool registered;
static struct ciuki_backlight record = {
    .version = CIUKI_BACKLIGHT_VERSION, .size = sizeof(struct ciuki_backlight),
    .current = CIUKI_POWER_UNKNOWN, .requested = CIUKI_POWER_UNKNOWN,
    .ac_level = CIUKI_POWER_UNKNOWN, .battery_level = CIUKI_POWER_UNKNOWN, .percent = CIUKI_POWER_UNKNOWN,
};

/* fx-idlework2: the /dev/session backlight serial moves when the record
 * changed apart from its own sequence (a firmware key, a SET's result, the
 * method coming or going), so the desktop's brightness OSD follows the Fn
 * keys without its former 200 ms poll. */
static void published(void) { if (session_event_signal) session_event_signal(SESSION_BACKLIGHT); }
static bool record_differs(struct ciuki_backlight before)
{
    before.sequence = record.sequence;
    return memcmp(&before, &record, sizeof(before)) != 0;
}

static const char *name(uint32_t m)
{
    return m == CIUKI_BACKLIGHT_ACPI ? "acpi" : m == CIUKI_BACKLIGHT_THINKPAD ? "thinkpad-nvram" :
           m == CIUKI_BACKLIGHT_NATIVE ? "native" : "none";
}

static uint32_t suggested(const struct backlight_levels *l, uint32_t value)
{
    int i = backlight_index(l, value);
    return i < 0 ? CIUKI_POWER_UNKNOWN : (uint32_t)i;
}

void backlight_reset(void)
{
    uint32_t f = irq_save();
    registered = false; method = (struct backlight_method){0};
    uint32_t changes = record.changes, sequence = record.sequence;
    record = (struct ciuki_backlight){.version = CIUKI_BACKLIGHT_VERSION, .size = sizeof(record),
        .current = CIUKI_POWER_UNKNOWN, .requested = CIUKI_POWER_UNKNOWN, .ac_level = CIUKI_POWER_UNKNOWN,
        .battery_level = CIUKI_POWER_UNKNOWN, .percent = CIUKI_POWER_UNKNOWN,
        .changes = changes, .sequence = sequence + 1};
    irq_restore(f);
    published();
}

static void log_method(const struct backlight_method *m)
{
    klog("[backlight] method=%s levels=%u min=%u max=%u ac=%u battery=%u set=%u hotkeys=%u reversed=%u no_ac_battery=%u unordered=%u truncated=%u",
         name(m->method), m->levels.count, m->levels.level[0], m->levels.level[m->levels.count - 1],
         m->levels.ac, m->levels.battery, !!(m->flags & CIUKI_BACKLIGHT_CAN_SET), !!(m->flags & CIUKI_BACKLIGHT_HOTKEYS),
         m->levels.reversed, m->levels.no_ac_battery, m->levels.unordered, m->levels.truncated);
}

/* fx-intelops round 3, lead decision (brightness precedence): the order of
 * drivers/acpi/video_detect.c __acpi_video_get_backlight_type (v6.1.100
 * 814-874) without a kernel parameter, DMI quirk, nvidia-wmi-ec or Apple gmux
 * (none exists on these machines): ACPI video when the firmware has a
 * brightness output, unless a native device exists and
 * prefer_native_over_acpi_video (acpi_osi_is_win8; no ChromeOS EC here);
 * then native; then the vendor method (thinkpad_acpi registers only for
 * acpi_backlight_vendor, brightness_init). A registration replaces the
 * registered method when video_detect.c would pick it over that one; the
 * method it would not pick is refused. acpi/video.c fw_video_caps (bit 1:
 * Windows 8 or later _OSI); weak for kernels and hosts without ACPI. */
unsigned fw_video_caps(void) __attribute__((weak));
static bool prefers(uint32_t candidate, uint32_t owner)
{
    bool win8 = fw_video_caps && (fw_video_caps() & 2u);
    if (candidate == owner) return false;
    if (owner == CIUKI_BACKLIGHT_THINKPAD) return true;                 /* vendor ranks last */
    if (candidate == CIUKI_BACKLIGHT_THINKPAD) return false;
    return candidate == CIUKI_BACKLIGHT_NATIVE ? win8 : !win8;          /* native vs video */
}

int backlight_register(const struct backlight_method *m)
{
    if (!m || (m->method != CIUKI_BACKLIGHT_ACPI && m->method != CIUKI_BACKLIGHT_THINKPAD &&
               m->method != CIUKI_BACKLIGHT_NATIVE) ||
        m->levels.count < 2 || m->levels.count > BACKLIGHT_MAX ||
        ((m->flags & CIUKI_BACKLIGHT_CAN_SET) && !m->request) ||
        (m->flags & ~(uint32_t)(CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS))) return -EINVAL;
    uint32_t f = irq_save();
    uint32_t replaced = registered ? method.method : CIUKI_BACKLIGHT_NONE;
    bool replaces = registered && prefers(m->method, method.method);
    int e = registered && !replaces ? -EBUSY : 0;
    if (!e) {
        method = *m; registered = true;
        record.method = m->method; record.flags = m->flags; record.levels = m->levels.count;
        record.current = record.percent = record.requested = CIUKI_POWER_UNKNOWN;
        record.ac_level = m->levels.no_ac_battery ? CIUKI_POWER_UNKNOWN : suggested(&m->levels, m->levels.ac);
        record.battery_level = m->levels.no_ac_battery ? CIUKI_POWER_UNKNOWN : suggested(&m->levels, m->levels.battery);
        record.error = 0; record.sequence++;
    }
    irq_restore(f);
    if (e) { klog("[backlight] method=%s refused reason=busy owner=%s", name(m->method), name(method.method)); return e; }
    if (replaces) klog("[backlight] method=%s replaces %s", name(m->method), name(replaced));
    published();
    log_method(m);
    return 0;
}

int backlight_enable_set(uint32_t which, int (*request)(void *, uint32_t), void *ctx)
{
    if (!request) return -EINVAL;
    uint32_t f = irq_save();
    int e = !registered || method.method != which ? -ENOENT : 0;
    struct backlight_method now = method;
    if (!e && !(method.flags & CIUKI_BACKLIGHT_CAN_SET)) {
        method.request = request; method.ctx = ctx; method.flags |= CIUKI_BACKLIGHT_CAN_SET;
        record.flags |= CIUKI_BACKLIGHT_CAN_SET; record.sequence++;
        now = method;
    } else if (!e) e = -EALREADY;
    irq_restore(f);
    if (!e) { published(); log_method(&now); }
    return e;
}

int backlight_hotkey(uint32_t event)
{
    if (event < BACKLIGHT_NOTIFY_CYCLE || event > BACKLIGHT_NOTIFY_OFF) return -EINVAL;
    uint32_t f = irq_save();
    struct backlight_method m = method;
    bool ok = registered && m.hotkey;
    uint32_t current = record.current;
    irq_restore(f);
    if (!ok) return -ENOENT;
    /* acpi_video_get_next_level's step (cycle, increase, decrease, zero,
     * off) over the method's ascending, distinct steps by index: a native
     * device's scale runs past the 0..255 that function assumes for _BCL
     * values. From the current step (the top when unknown). */
    uint32_t top = m.levels.count - 1, now = current <= top ? current : top, index;
    switch (event) {
    case BACKLIGHT_NOTIFY_CYCLE: index = now < top ? now + 1 : 0; break;
    case BACKLIGHT_NOTIFY_INC: index = now < top ? now + 1 : top; break;
    case BACKLIGHT_NOTIFY_DEC: index = now ? now - 1 : 0; break;
    default: index = 0; break;   /* ZERO, OFF */
    }
    int e = m.hotkey(m.ctx, index);
    if (e) klog("[backlight] method=%s hotkey=%02x refused error=%d", name(m.method), event, e);
    return e;
}

void backlight_unregister(uint32_t which)
{
    uint32_t f = irq_save();
    bool mine = registered && method.method == which;
    irq_restore(f);
    if (!mine) return;
    backlight_reset();
    klog("[backlight] method=%s withdrawn", name(which));
}

void backlight_report(uint32_t which, uint32_t value, bool requested, int error)
{
    uint32_t f = irq_save();
    if (!registered || method.method != which) { irq_restore(f); return; }
    struct ciuki_backlight previous = record;
    uint32_t before = record.current;
    int i = value == CIUKI_POWER_UNKNOWN ? -1 : backlight_index(&method.levels, value);
    /* A value outside the levels (a buggy _BQC) is shown as the nearest. */
    uint32_t index = i >= 0 ? (uint32_t)i : value == CIUKI_POWER_UNKNOWN ? CIUKI_POWER_UNKNOWN :
                     backlight_nearest(&method.levels, value);
    record.current = index;
    record.percent = backlight_percent(&method.levels, value);
    if (requested) { record.flags &= ~CIUKI_BACKLIGHT_PENDING; record.error = error; }
    else if (before != CIUKI_POWER_UNKNOWN && index != before) record.changes++;
    record.sequence++;
    uint32_t changes = record.changes;
    bool differs = record_differs(previous);
    irq_restore(f);
    if (differs) published();
    if (index != before || error)
        klog("[backlight] level=%u value=%u percent=%u source=%s error=%d changes=%u", index, value,
             record.percent, requested ? "set" : before == CIUKI_POWER_UNKNOWN ? "initial" : "firmware", error, changes);
}

void backlight_snapshot(struct ciuki_backlight *out)
{
    if (!out) return;
    uint32_t f = irq_save(); *out = record; irq_restore(f);
}

int backlight_set_index(uint32_t index)
{
    uint32_t f = irq_save();
    struct backlight_method m = method;
    int e = !registered || !(m.flags & CIUKI_BACKLIGHT_CAN_SET) || !m.request ? -ENOTSUP :
            index >= m.levels.count ? -ERANGE : 0;
    if (!e) { record.flags |= CIUKI_BACKLIGHT_PENDING; record.requested = index; record.sequence++; }
    irq_restore(f);
    if (e) return e;
    published();
    e = m.request(m.ctx, index);
    if (e) {
        f = irq_save(); record.flags &= ~CIUKI_BACKLIGHT_PENDING; record.error = e; irq_restore(f);
        published();
        klog("[backlight] set level=%u refused error=%d", index, e);
    }
    return e;
}

#ifndef BACKLIGHT_HOST
int32_t backlight_record_call(uint32_t action, uint32_t address, uint32_t bytes)
{
    struct ciuki_backlight in;
    if (bytes != sizeof(in)) return -EINVAL;
    int e = copy_from_user(&in, address, sizeof(in));
    if (e) return e;
    if (in.version != CIUKI_BACKLIGHT_VERSION || in.size != sizeof(in) || in.reserved) return -EINVAL;
    if (action == CIUKI_POWER_BRIGHTNESS_SET) {
        e = backlight_set_index(in.requested);
        if (e) return e;
    } else if (action != CIUKI_POWER_BRIGHTNESS) return -EINVAL;
    backlight_snapshot(&in);
    return copy_to_user(address, &in, sizeof(in));
}
#endif
