/* fx-powerdisp: ACPI video extension backlight (ACPI 3.0b Appendix B:
 * _DOS on the adapter, _BCL/_BCM/_BQC on an output device, notifications
 * 0x85-0x89). The sequence is Linux v6.12 drivers/acpi/acpi_video.c:
 * acpi_video_bus_start_devices (_DOS(0) before Windows 8),
 * acpi_video_init_brightness (_BCL parse, _BQC read, the _BQC index quirk,
 * then _BCM of the current or the maximum level),
 * acpi_video_switch_brightness for the hotkey notifications and
 * acpi_video_bus_stop_devices (_DOS(4)). It runs only while the OS owns
 * ACPI, in the acpi-power worker: AML is never evaluated in a caller.
 * docs/design/power-display.md. SPDX-License-Identifier: GPL-2.0-only */
#include "runtime.h"
#include <ciuki/backlight.h>

/* Kernel: core/backlight.c. Weak so read-only inventories link without it. */
int backlight_register(const struct backlight_method *) __attribute__((weak));
void backlight_unregister(uint32_t) __attribute__((weak));
void backlight_report(uint32_t, uint32_t, bool, int) __attribute__((weak));
/* The kernel log; weak: the host ACPI harnesses link without it. */
void klog(const char *fmt, ...) __attribute__((weak, format(__printf__, 1, 2)));
#define VLOG(...) do { if (klog) klog(__VA_ARGS__); } while (0)

/* fx-intelops final round: the layer's ACPI notifier chain (linuxdrm/acpi.c,
 * drivers/acpi/event.c acpi_notifier_call_chain); weak, the ACPI harnesses
 * and inventories link without the layer. */
int linuxdrm_acpi_event(const char *, const char *, uint32_t, uint32_t) __attribute__((weak));

static ACPI_HANDLE output, adapter, video_bus;
static bool started, has_bqc, use_index, has_dos;
/* fx-intelops final round: video_detect.c find_video's ACPI_VIDEO_BACKLIGHT
 * (an output with _BCL and _BCM), a namespace fact kept across a stop. */
static volatile unsigned backlight_caps;
static struct backlight_levels levels;
static uint32_t current = CIUKI_POWER_UNKNOWN;
/* Requests from other tasks: a level index (UNKNOWN none) and a
 * notification value (0 none); the worker consumes both. */
static volatile uint32_t set_request = CIUKI_POWER_UNKNOWN, event_request;
static uint32_t events_seen, events_dropped;

void fw_video_reset(void)
{
    output = adapter = video_bus = NULL; started = has_bqc = use_index = has_dos = false;
    __atomic_store_n(&backlight_caps, 0, __ATOMIC_RELAXED);
    levels = (struct backlight_levels){0}; current = CIUKI_POWER_UNKNOWN;
    __atomic_store_n(&set_request, CIUKI_POWER_UNKNOWN, __ATOMIC_RELAXED);
    __atomic_store_n(&event_request, 0, __ATOMIC_RELAXED);
}

/* Collection: the first output device with both _BCL and _BCM (Linux
 * acpi_video_backlight_support: brightness needs both). Description only. */
void fw_video_add(ACPI_HANDLE h)
{
    /* fx-intelops final round: the video bus, Linux acpi_is_video_device's
     * ACPI_VIDEO_OUTPUT_SWITCHING (_DOD or _DOS; drivers/acpi/video_detect.c
     * via acpi_video.c's bus), whose notifications reach the layer's chain
     * even without a brightness output. */
    if (!video_bus && (fw_has(h, "_DOS") || fw_has(h, "_DOD"))) video_bus = h;
    if (output || !fw_has(h, "_BCL") || !fw_has(h, "_BCM")) return;
    ACPI_HANDLE parent;
    if (AcpiGetParent(h, &parent)) return;
    output = h; adapter = parent;
    __atomic_store_n(&backlight_caps, 1u, __ATOMIC_RELEASE);
}

/* fx-intelops final round: what drivers/acpi/video_detect.c
 * __acpi_video_get_backlight_type (v6.1.100 814-874) reads from ACPI, for
 * the display modules (linuxdrm.h acpi_video: LINUXDRM_ACPI_VIDEO_BACKLIGHT
 * 1, LINUXDRM_ACPI_OSI_WIN8 2): find_video's ACPI_VIDEO_BACKLIGHT and
 * acpi_osi_is_win8 (drivers/acpi/osi.c: acpi_gbl_osi_data >= ACPI_OSI_WIN_8,
 * which ACPICA's _OSI handler raises when the firmware asks for Windows
 * 2012 or later). Any context: two reads. */
unsigned fw_video_caps(void)
{
    unsigned caps = __atomic_load_n(&backlight_caps, __ATOMIC_ACQUIRE) ? 1u : 0u;
    if (AcpiGbl_OsiData >= ACPI_OSI_WIN_8) caps |= 2u;
    return caps;
}

/* acpi_video_bus_notify (1588) and acpi_video_device_notify (1629, 1662)
 * call acpi_notifier_call_chain for every notification of the bus and of
 * an output, with the device's class (ACPI_VIDEO_CLASS "video") and bus id
 * (its ACPI name). Worker context. */
static void chain(ACPI_HANDLE h, UINT32 value)
{
    if (!linuxdrm_acpi_event) return;
    char name[8] = {0};
    ACPI_BUFFER b = {sizeof(name), name};
    if (AcpiGetName(h, ACPI_SINGLE_NAME, &b)) name[0] = 0;
    name[4] = 0;
    int e = linuxdrm_acpi_event("video", name, value, 0);
    if (e && e != -19) VLOG("[backlight] acpi video notify=%02x %s not delivered error=%d", value, name, e);
}

static ACPI_STATUS bcm(uint32_t value)
{
    ACPI_OBJECT arg = {.Integer = {.Type = ACPI_TYPE_INTEGER, .Value = value}};
    ACPI_OBJECT_LIST args = {1, &arg};
    fw_budget_stage("_BCM", output);
    return fw_eval(output, "_BCM", &args, NULL);
}
static ACPI_STATUS bqc(uint64_t *raw)
{
    uint32_t v = 0;
    fw_budget_stage("_BQC", output);
    ACPI_STATUS s = fw_integer(output, "_BQC", &v);
    if (!s) *raw = v;
    return s;
}
static ACPI_STATUS dos(uint32_t value)
{
    if (!has_dos) return AE_OK;
    ACPI_OBJECT arg = {.Integer = {.Type = ACPI_TYPE_INTEGER, .Value = value}};
    ACPI_OBJECT_LIST args = {1, &arg};
    fw_budget_stage("_DOS", adapter);
    return fw_eval(adapter, "_DOS", &args, NULL);
}
/* acpi_video_device_lcd_get_level_current: _BQC through the index quirk;
 * an invalid answer stops its use, the cached level stays the truth. */
static uint32_t level_now(void)
{
    uint64_t raw;
    if (!has_bqc || bqc(&raw)) return current;
    uint32_t value = backlight_bqc_level(&levels, raw, use_index);
    if (backlight_index(&levels, value) < 0) { has_bqc = false; VLOG("[backlight] acpi _BQC invalid value=%u disabled", (unsigned)raw); return current; }
    return value;
}
static int request(void *ctx, uint32_t index)
{
    (void)ctx;
    if (index >= levels.count) return -ERANGE;
    __atomic_store_n(&set_request, index, __ATOMIC_RELEASE);
    return 0;
}

void fw_video_start(void)
{
    if (!output || !fw_owned || started) return;
    ACPI_BUFFER out = {ACPI_ALLOCATE_BUFFER, NULL};
    fw_budget_stage("_BCL", output);
    ACPI_STATUS s = fw_eval(output, "_BCL", NULL, &out);
    ACPI_OBJECT *o = out.Pointer;
    int parsed = -1;
    if (!s && o && o->Type == ACPI_TYPE_PACKAGE) {
        uint64_t values[BACKLIGHT_BCL_MAX]; bool valid[BACKLIGHT_BCL_MAX];
        unsigned n = o->Package.Count < BACKLIGHT_BCL_MAX ? o->Package.Count : BACKLIGHT_BCL_MAX;
        for (unsigned i = 0; i < n; i++) {
            ACPI_OBJECT *e = &o->Package.Elements[i];
            valid[i] = e->Type == ACPI_TYPE_INTEGER && e->Integer.Value <= UINT32_MAX;
            values[i] = valid[i] ? e->Integer.Value : 0;
        }
        parsed = backlight_bcl_parse(values, valid, n, &levels);
    }
    AcpiOsFree(out.Pointer);
    if (parsed) { VLOG("[backlight] acpi _BCL unusable status=%u", s); output = NULL; return; }
    has_dos = fw_has(adapter, "_DOS");
    has_bqc = fw_has(output, "_BQC");
    /* acpi_video_bus_start_devices: _DOS(0), bit 2 clear (pre-Windows 8:
     * the firmware may adjust the panel on AC/battery changes itself). */
    if (dos(0)) VLOG("[backlight] acpi _DOS(0) failed");
    /* acpi_video_init_brightness. */
    uint32_t level = levels.max;
    uint64_t old = 0;
    if (has_bqc && bqc(&old)) has_bqc = false;
    if (has_bqc) {
        /* acpi_video_bqc_quirk: test with anything but the first level
         * (the levels are ascending here, as after Linux's sort). */
        uint32_t test = (uint32_t)old == levels.max ? levels.level[1] : levels.max;
        uint64_t got = 0;
        if (bcm(test) || bqc(&got)) has_bqc = false;
        else if ((uint32_t)got != test) {
            uint64_t idx = got;
            if (idx < levels.count) {
                if (levels.reversed) idx = levels.count - 1 - idx;
                if (levels.level[idx] == test) use_index = true;
            }
            if (!use_index) has_bqc = false;
        }
        if (has_bqc) {
            level = backlight_bqc_level(&levels, old, use_index);
            if (backlight_index(&levels, level) < 0 || !level) level = levels.max;
        }
    }
    s = bcm(level);
    if (s) { VLOG("[backlight] acpi _BCM(%u) failed status=%u", level, s); output = NULL; return; }
    current = level; started = true;
    struct backlight_method m = {.method = CIUKI_BACKLIGHT_ACPI,
        .flags = CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS, .levels = levels, .request = request};
    VLOG("[backlight] acpi output found dos=%u bqc=%u bqc_index=%u level=%u", has_dos, has_bqc, use_index, level);
    if (backlight_register && !backlight_register(&m) && backlight_report)
        backlight_report(CIUKI_BACKLIGHT_ACPI, current, false, 0);
}

/* Notify handler (worker context, ACPICA's notify queue). */
bool fw_video_notify(ACPI_HANDLE h, UINT32 value)
{
    bool bus = h && (h == adapter || h == video_bus);
    if (bus && (value == 0x80 || value == 0x81)) {
        /* B.6: output switch / bus re-enumeration. Outputs are left to the
         * firmware (_DOS bits 0-1 = 0 only saves the state); recorded. */
        VLOG("[backlight] acpi adapter notify=%02x (output switching left to firmware)", value);
        chain(h, value);
        return true;
    }
    if (bus) { chain(h, value); return false; }
    if (!output || h != output) return false;
    chain(h, value);
    if (value < BACKLIGHT_NOTIFY_CYCLE || value > BACKLIGHT_NOTIFY_OFF) return false;
    events_seen++;
    if (__atomic_exchange_n(&event_request, value, __ATOMIC_ACQ_REL)) events_dropped++;
    return true;
}

void fw_video_poll(void)
{
    if (!started) return;
    uint32_t event = __atomic_exchange_n(&event_request, 0, __ATOMIC_ACQ_REL);
    if (event) {
        /* acpi_video_switch_brightness: current, next, _BCM. */
        uint32_t now = level_now();
        uint32_t next = backlight_next_level(&levels, now == CIUKI_POWER_UNKNOWN ? levels.max : now, event);
        if (backlight_index(&levels, next) < 0) next = levels.level[backlight_nearest(&levels, next)];
        ACPI_STATUS s = bcm(next);
        VLOG("[backlight] acpi hotkey notify=%02x from=%u to=%u status=%u seen=%u dropped=%u", event, now, next, s,
             events_seen, events_dropped);
        if (!s) { current = next; if (backlight_report) backlight_report(CIUKI_BACKLIGHT_ACPI, current, false, 0); }
    }
    uint32_t index = __atomic_exchange_n(&set_request, CIUKI_POWER_UNKNOWN, __ATOMIC_ACQ_REL);
    if (index != CIUKI_POWER_UNKNOWN && index < levels.count) {
        uint32_t value = levels.level[index];
        ACPI_STATUS s = bcm(value);
        if (!s) current = has_bqc ? level_now() : value;
        if (backlight_report) backlight_report(CIUKI_BACKLIGHT_ACPI, current, true, s ? -EIO : 0);
    }
}

/* Linux acpi_video_resume: after a sleep state the panel gets the level it
 * had (_BCM of brightness->curr), through the worker's SET path. */
void fw_video_resume(void)
{
    int i = started ? backlight_index(&levels, current) : -1;
    if (i >= 0) __atomic_store_n(&set_request, (uint32_t)i, __ATOMIC_RELEASE);
}
void fw_video_stop(void)
{
    /* Linux's acpi_video_bus_stop_devices evaluates _DOS(4) on an orderly
     * unbind; this stop runs on ownership failures (EC fault, budget, SCI
     * route) where no further AML is admitted, so the method is only
     * withdrawn. The firmware keeps the last level. */
    if (started && backlight_unregister) backlight_unregister(CIUKI_BACKLIGHT_ACPI);
    unsigned caps = __atomic_load_n(&backlight_caps, __ATOMIC_RELAXED);
    fw_video_reset();
    /* The namespace still has its backlight output (find_video's fact). */
    __atomic_store_n(&backlight_caps, caps, __ATOMIC_RELEASE);
}
