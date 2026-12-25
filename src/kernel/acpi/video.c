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
#include "accommon.h"
#include <ciuki/acpi_nodes.h>
#include <ciuki/backlight.h>

/* Kernel: core/backlight.c. Weak so read-only inventories link without it. */
int backlight_register(const struct backlight_method *) __attribute__((weak));
int backlight_hotkey(uint32_t) __attribute__((weak));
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
static struct backlight_levels levels;
static uint32_t current = CIUKI_POWER_UNKNOWN;
/* Requests from other tasks: a level index (UNKNOWN none) and a
 * notification value (0 none); the worker consumes both. */
static volatile uint32_t set_request = CIUKI_POWER_UNKNOWN, event_request;
static uint32_t events_seen, events_dropped;

void fw_video_reset(void)
{
    output = adapter = video_bus = NULL; started = has_bqc = use_index = has_dos = false;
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
}

/* What drivers/acpi/video_detect.c __acpi_video_get_backlight_type
 * (v6.1.100 814-874) reads from ACPI besides the namespace (fx-intelops
 * round 2: find_video runs in the display modules' glue over the device
 * nodes below): acpi_osi_is_win8 (drivers/acpi/osi.c: acpi_gbl_osi_data >=
 * ACPI_OSI_WIN_8, which ACPICA's _OSI handler raises when the firmware
 * asks for Windows 2012 or later), as linuxdrm.h LINUXDRM_ACPI_OSI_WIN8.
 * Any context: one read. */
unsigned fw_video_caps(void)
{
    return AcpiGbl_OsiData >= ACPI_OSI_WIN_8 ? 2u : 0u;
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
    /* fx-intelops round 2, lead decision 4a: without an ACPI backlight
     * output (no _BCL/_BCM, so video_detect.c answers native), Linux's
     * acpi_video still reports a bus output's brightness notifications as
     * KEY_BRIGHTNESS* input events (acpi_video_device_notify, v6.1.100
     * 1640-1662), which user space applies to the native backlight
     * (intel_backlight). The kernel applies them: backlight_hotkey steps
     * the registered native method. An output is a child of the video
     * bus device (_DOD or _DOS: acpi_video_bus_match). */
    if (!output && h && value >= BACKLIGHT_NOTIFY_CYCLE && value <= BACKLIGHT_NOTIFY_OFF) {
        ACPI_HANDLE parent;
        if (!AcpiGetParent(h, &parent) && (fw_has(parent, "_DOD") || fw_has(parent, "_DOS"))) {
            chain(h, value);
            int e = backlight_hotkey ? backlight_hotkey(value) : -ENOENT;
            events_seen++;
            VLOG("[backlight] native hotkey notify=%02x result=%d seen=%u", value, e, events_seen);
            return true;
        }
    }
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
    fw_video_reset();
}

/* ---- fx-intelops round 2: the device nodes (ciuki/acpi_nodes.h) ------------
 * Filled by the inventory's walk (fw_nodes_add for each record, with the
 * handle live), read by linuxdrm/kernel.c for the display modules' Linux
 * ACPI glue (linuxdrm/acpi.c, which derives the PCI companions and video
 * capabilities from these facts as drivers/acpi/glue.c, pci-acpi.c and
 * scan.c do); one evaluation request at a time, served by fw_nodes_poll in
 * the worker. Sources: Linux v6.1.100 drivers/acpi/scan.c
 * (acpi_set_pnp_ids, acpi_bus_get_status, acpi_add_single_object),
 * drivers/acpi/pci_root.c (acpi_pci_root_add: _CRS bus range, _BBN),
 * drivers/platform/x86/wmi.c (struct guid_block, parse_wdg). */
static struct acpi_node nodes[FW_MAX];
static ACPI_HANDLE node_handle[FW_MAX];
static unsigned node_count;
static struct acpi_wmi_block wmi_blocks[ACPI_WMI_MAX];
static unsigned wmi_count;
static volatile bool nodes_settled;

static bool node_id(const struct ciuki_firmware_record *r, const char *id)
{
    if (!r) return false;
    if (!strcmp(r->hid, id)) return true;
    for (unsigned i = 0; i < r->cid_count && i < 4; i++) if (!strcmp(r->cid[i], id)) return true;
    return false;
}

void fw_nodes_reset(void)
{
    memset(nodes, 0, sizeof(nodes)); memset(node_handle, 0, sizeof(node_handle));
    memset(wmi_blocks, 0, sizeof(wmi_blocks));
    node_count = wmi_count = 0;
    __atomic_store_n(&nodes_settled, false, __ATOMIC_RELEASE);
}

/* wmi.c parse_wdg: _WDG is a buffer of struct guid_block (16-byte GUID,
 * object id or notify id and reserved, instance count, flags). */
static void wmi_add(unsigned index, ACPI_HANDLE h)
{
    ACPI_BUFFER out = {ACPI_ALLOCATE_BUFFER, NULL};
    fw_budget_stage("_WDG", h);
    ACPI_STATUS s = fw_eval(h, "_WDG", NULL, &out);
    ACPI_OBJECT *o = out.Pointer;
    if (!s && o && o->Type == ACPI_TYPE_BUFFER && o->Buffer.Pointer) {
        unsigned total = o->Buffer.Length / 20u;
        for (unsigned i = 0; i < total && wmi_count < ACPI_WMI_MAX; i++) {
            const uint8_t *g = o->Buffer.Pointer + i * 20u;
            struct acpi_wmi_block *b = &wmi_blocks[wmi_count++];
            b->node = index;
            memcpy(b->guid, g, 16);
            b->object_id[0] = (char)g[16]; b->object_id[1] = (char)g[17];
            b->instance_count = g[18]; b->flags = g[19];
        }
        if (total > ACPI_WMI_MAX) VLOG("[acpi] wmi %s: %u blocks, %u kept", nodes[index].path, total, wmi_count);
    }
    AcpiOsFree(out.Pointer);
}

/* drivers/acpi/pci_root.c acpi_pci_root_add (v6.1.100): the root bus is
 * the start of _CRS's bus-number range (try_get_root_bridge_busnr,
 * get_root_bridge_busnr_callback), else _BBN, else 0 when _BBN is absent;
 * a _BBN that fails to evaluate fails the root (no ROOT_BRIDGE). */
static ACPI_STATUS bus_range(ACPI_RESOURCE *res, void *ctx)
{
    ACPI_RESOURCE_ADDRESS64 a;
    uint32_t *start = ctx;
    if (res->Type != ACPI_RESOURCE_TYPE_ADDRESS16 && res->Type != ACPI_RESOURCE_TYPE_ADDRESS32 &&
        res->Type != ACPI_RESOURCE_TYPE_ADDRESS64 && res->Type != ACPI_RESOURCE_TYPE_EXTENDED_ADDRESS64) return AE_OK;
    if (AcpiResourceToAddress64(res, &a)) return AE_OK;
    if (a.Address.AddressLength > 0 && a.ResourceType == ACPI_BUS_NUMBER_RANGE && a.Address.Minimum <= 255)
        *start = (uint32_t)a.Address.Minimum;
    return AE_OK;
}

static void root_bridge(struct acpi_node *n, ACPI_HANDLE h)
{
    uint32_t start = ~0u, bbn = 0;
    if (fw_has(h, "_CRS")) {
        fw_budget_stage("_CRS", h);
        (void)AcpiWalkResources(h, "_CRS", bus_range, &start);
    }
    if (start == ~0u) {
        if (fw_has(h, "_BBN")) {
            fw_budget_stage("_BBN", h);
            if (fw_integer(h, "_BBN", &bbn) || bbn > 255) return;
        }
        start = bbn;
    }
    n->flags |= ACPI_NODE_ROOT_BRIDGE;
    n->bbn = (uint8_t)start;
}

void fw_nodes_add(unsigned index, ACPI_HANDLE h, ACPI_OBJECT_TYPE type, const struct ciuki_firmware_record *r)
{
    if (index >= FW_MAX || !r) return;
    struct acpi_node *n = &nodes[index];
    memset(n, 0, sizeof(*n));
    n->path = r->path; n->hid = r->hid; n->cid = r->cid; n->cid_count = r->cid_count < 4 ? r->cid_count : 4;
    n->parent = r->parent && r->parent <= FW_MAX ? r->parent : 0;
    node_handle[index] = h;
    if (index + 1 > node_count) node_count = index + 1;
    if (type == ACPI_TYPE_DEVICE || type == ACPI_TYPE_PROCESSOR) {
        /* scan.c acpi_add_single_object/acpi_bus_get_status: no _STA is
         * ACPI_STA_DEFAULT (present); a _STA that fails leaves no device. */
        uint32_t sta = 0xF;
        if (fw_has(h, "_STA")) {
            n->flags |= ACPI_NODE_HAS_STA;
            fw_budget_stage("_STA", h);
            if (fw_integer(h, "_STA", &sta)) { n->flags |= ACPI_NODE_STA_FAILED; sta = 0; }
        }
        if (sta & 1u) n->flags |= ACPI_NODE_PRESENT;
        if (sta & 2u) n->flags |= ACPI_NODE_ENABLED;
    }
    if (type != ACPI_TYPE_DEVICE) return;
    n->flags |= ACPI_NODE_DEVICE;
    static char names[ACPI_NODE_METHODS][5] = {"_DOD", "_DOS", "_ROM", "_VPO", "_GPD", "_SPD", "_BCM", "_BCL", "_DSM", "_WDG"};
    for (unsigned i = 0; i < ACPI_NODE_METHODS; i++) if (fw_has(h, names[i])) n->methods |= 1u << i;
    uint32_t adr = 0;
    if (fw_has(h, "_ADR")) {
        fw_budget_stage("_ADR", h);
        if (!fw_integer(h, "_ADR", &adr)) { n->adr = adr; n->flags |= ACPI_NODE_ADR; }
    }
    if ((n->methods & ACPI_NODE_M_WDG) && node_id(r, "PNP0C14")) wmi_add(index, h);
    if (node_id(r, "PNP0A03") || node_id(r, "PNP0A08")) root_bridge(n, h);
}

void fw_nodes_settle(void) { __atomic_store_n(&nodes_settled, true, __ATOMIC_RELEASE); }

int acpi_nodes_count(unsigned *count, unsigned *wmi)
{
    if (!__atomic_load_n(&nodes_settled, __ATOMIC_ACQUIRE)) return -EAGAIN;
    if (count) *count = node_count;
    if (wmi) *wmi = wmi_count;
    return 0;
}
int acpi_node_get(unsigned index, struct acpi_node *out)
{
    if (!__atomic_load_n(&nodes_settled, __ATOMIC_ACQUIRE)) return -EAGAIN;
    if (index >= node_count || !out || !nodes[index].path) return -EINVAL;
    *out = nodes[index];
    return 0;
}
int acpi_wmi_block_get(unsigned index, struct acpi_wmi_block *out)
{
    if (!__atomic_load_n(&nodes_settled, __ATOMIC_ACQUIRE)) return -EAGAIN;
    if (index >= wmi_count || !out) return -EINVAL;
    *out = wmi_blocks[index];
    return 0;
}

/* The request slot. state: IDLE, CLAIMED (the requester fills it), QUEUED,
 * RUNNING (the worker), DONE, ABANDONED (cancelled while running). */
enum { SLOT_IDLE, SLOT_CLAIMED, SLOT_QUEUED, SLOT_RUNNING, SLOT_DONE, SLOT_ABANDONED };
static struct {
    volatile uint32_t state, ticket;
    unsigned index, nargs;
    char method[5];
    uint32_t status;
    size_t used;
    uintptr_t base;                     /* the worker's result buffer address, for relocation */
    union { ACPI_OBJECT align; uint8_t bytes[ACPI_NODE_BLOCK_MAX]; } args;
    union { ACPI_OBJECT align; uint8_t bytes[ACPI_NODE_RESULT_MAX]; } result;
} slot;
static uint32_t slot_tickets;

static bool in_block(uintptr_t base, size_t bytes, const void *p, size_t n)
{
    uintptr_t a = (uintptr_t)p;
    return a >= base && a - base <= bytes && n <= bytes - (a - base);
}
/* Checks one argument object of the caller's block and relocates its
 * pointers to the slot's copy (delta). depth 0: package allowed. */
static bool arg_relocate(ACPI_OBJECT *o, uintptr_t from, size_t bytes, intptr_t delta, unsigned depth)
{
    switch (o->Type) {
    case ACPI_TYPE_INTEGER: return true;
    case ACPI_TYPE_STRING:
        if (!o->String.Pointer || !in_block(from, bytes, o->String.Pointer, (size_t)o->String.Length + 1)) return false;
        if (o->String.Pointer[o->String.Length]) return false;      /* ACPICA strings end in NUL */
        o->String.Pointer = (char *)((uintptr_t)o->String.Pointer + delta);
        return true;
    case ACPI_TYPE_BUFFER:
        if (!o->Buffer.Length) { o->Buffer.Pointer = NULL; return true; }
        if (!o->Buffer.Pointer || !in_block(from, bytes, o->Buffer.Pointer, o->Buffer.Length)) return false;
        o->Buffer.Pointer = (uint8_t *)((uintptr_t)o->Buffer.Pointer + delta);
        return true;
    case ACPI_TYPE_PACKAGE: {
        if (depth) return false;
        if (!o->Package.Count) { o->Package.Elements = NULL; return true; }
        if (o->Package.Count > 64 || !o->Package.Elements ||
            !in_block(from, bytes, o->Package.Elements, (size_t)o->Package.Count * sizeof(ACPI_OBJECT))) return false;
        ACPI_OBJECT *e = (ACPI_OBJECT *)((uintptr_t)o->Package.Elements + delta);
        for (unsigned i = 0; i < o->Package.Count; i++) if (!arg_relocate(&e[i], from, bytes, delta, depth + 1)) return false;
        o->Package.Elements = e;
        return true;
    }
    default: return false;
    }
}

int acpi_node_request(unsigned index, const char method[4], const void *args, size_t bytes, unsigned nargs,
                      size_t object_size, uint32_t *ticket)
{
    if (!ticket || !method || object_size != sizeof(ACPI_OBJECT) || nargs > ACPI_NODE_ARGS_MAX ||
        bytes > ACPI_NODE_BLOCK_MAX || (nargs && (!args || bytes < nargs * sizeof(ACPI_OBJECT)))) return -EINVAL;
    for (unsigned i = 0; i < 4; i++) {
        char c = method[i];
        if (!((c >= 'A' && c <= 'Z') || c == '_' || (c >= '0' && c <= '9'))) return -EINVAL;
    }
    if (!__atomic_load_n(&nodes_settled, __ATOMIC_ACQUIRE)) return -EAGAIN;
    if (index >= node_count || !(nodes[index].flags & ACPI_NODE_DEVICE)) return -EINVAL;
    if (!fw_owned) return -EAGAIN;
    uint32_t idle = SLOT_IDLE;
    if (!__atomic_compare_exchange_n(&slot.state, &idle, SLOT_CLAIMED, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return -EBUSY;
    memcpy(slot.args.bytes, args, bytes);
    intptr_t delta = (intptr_t)((uintptr_t)slot.args.bytes - (uintptr_t)args);
    ACPI_OBJECT *o = (ACPI_OBJECT *)slot.args.bytes;
    for (unsigned i = 0; i < nargs; i++)
        if (!arg_relocate(&o[i], (uintptr_t)args, bytes, delta, 0)) {
            __atomic_store_n(&slot.state, SLOT_IDLE, __ATOMIC_RELEASE);
            return -EINVAL;
        }
    slot.index = index; slot.nargs = nargs;
    memcpy(slot.method, method, 4); slot.method[4] = 0;
    slot.status = AE_OK; slot.used = 0;
    *ticket = ++slot_tickets;
    __atomic_store_n(&slot.ticket, *ticket, __ATOMIC_RELAXED);
    __atomic_store_n(&slot.state, SLOT_QUEUED, __ATOMIC_RELEASE);
    return 0;
}

/* Worker: the queued request, evaluated as every worker call is (fw_eval:
 * its own budget and the region policy; a refusal fails this call only).
 * Without the live namespace the request ends with AE_NOT_EXIST. */
void fw_nodes_poll(void)
{
    uint32_t queued = SLOT_QUEUED;
    if (!__atomic_compare_exchange_n(&slot.state, &queued, SLOT_RUNNING, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return;
    ACPI_STATUS s = AE_NOT_EXIST;
    size_t used = 0;
    ACPI_HANDLE h = slot.index < node_count ? node_handle[slot.index] : NULL;
    if (fw_owned && h) {
        ACPI_OBJECT_LIST list = {slot.nargs, (ACPI_OBJECT *)slot.args.bytes};
        ACPI_BUFFER out = {ACPI_ALLOCATE_BUFFER, NULL};
        fw_budget_stage(slot.method, h);
        s = fw_eval(h, slot.method, slot.nargs ? &list : NULL, &out);
        if (!s && out.Pointer && out.Length) {
            used = out.Length;
            if (used <= sizeof(slot.result.bytes)) memcpy(slot.result.bytes, out.Pointer, used);
            slot.base = (uintptr_t)out.Pointer;
        }
        AcpiOsFree(out.Pointer);
    }
    slot.status = s; slot.used = used;
    uint32_t running = SLOT_RUNNING;
    if (!__atomic_compare_exchange_n(&slot.state, &running, SLOT_DONE, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
        __atomic_store_n(&slot.state, SLOT_IDLE, __ATOMIC_RELEASE);      /* abandoned by its requester */
}

/* Relocates one object of a copied ACPICA result (pointers into the
 * worker's buffer at `from`) to `to`, checking every pointer. */
static bool result_relocate(ACPI_OBJECT *o, uintptr_t from, uintptr_t to, size_t bytes, unsigned depth)
{
    intptr_t delta = (intptr_t)(to - from);
    switch (o->Type) {
    case ACPI_TYPE_STRING:
        if (!o->String.Pointer) return true;
        if (!in_block(from, bytes, o->String.Pointer, (size_t)o->String.Length + 1)) return false;
        o->String.Pointer = (char *)((uintptr_t)o->String.Pointer + delta);
        return true;
    case ACPI_TYPE_BUFFER:
        if (!o->Buffer.Pointer) return true;
        if (!in_block(from, bytes, o->Buffer.Pointer, o->Buffer.Length)) return false;
        o->Buffer.Pointer = (uint8_t *)((uintptr_t)o->Buffer.Pointer + delta);
        return true;
    case ACPI_TYPE_PACKAGE: {
        if (depth > 8) return false;
        if (!o->Package.Elements) return !o->Package.Count;
        if (!in_block(from, bytes, o->Package.Elements, (size_t)o->Package.Count * sizeof(ACPI_OBJECT))) return false;
        ACPI_OBJECT *e = (ACPI_OBJECT *)((uintptr_t)o->Package.Elements + delta);
        for (unsigned i = 0; i < o->Package.Count; i++) if (!result_relocate(&e[i], from, to, bytes, depth + 1)) return false;
        o->Package.Elements = e;
        return true;
    }
    default: return true;   /* integer, reference, processor, power resource: no pointer to follow */
    }
}

int acpi_node_result(uint32_t ticket, uint32_t *status, void *out, size_t bytes, size_t *used)
{
    if (!status || !used || __atomic_load_n(&slot.ticket, __ATOMIC_RELAXED) != ticket) return -EINVAL;
    uint32_t state = __atomic_load_n(&slot.state, __ATOMIC_ACQUIRE);
    if (state == SLOT_QUEUED && !fw_owned) {
        /* ownership ended before the worker took it */
        uint32_t queued = SLOT_QUEUED;
        if (__atomic_compare_exchange_n(&slot.state, &queued, SLOT_IDLE, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            *status = AE_NOT_EXIST; *used = 0; return 0;
        }
        state = __atomic_load_n(&slot.state, __ATOMIC_ACQUIRE);
    }
    if (state != SLOT_DONE) return -EINPROGRESS;
    int e = 0;
    *status = slot.status; *used = slot.used;
    if (slot.used > sizeof(slot.result.bytes)) { *status = AE_BUFFER_OVERFLOW; e = -ENOSPC; }
    else if (slot.used > bytes || !out) e = -ENOSPC;
    else if (slot.used) {
        memcpy(out, slot.result.bytes, slot.used);
        if (slot.used < sizeof(ACPI_OBJECT) ||
            !result_relocate((ACPI_OBJECT *)out, slot.base, (uintptr_t)out, slot.used, 0)) {
            *status = AE_AML_OPERAND_TYPE; *used = 0; e = 0;
        }
    }
    __atomic_store_n(&slot.state, SLOT_IDLE, __ATOMIC_RELEASE);
    return e;
}

void acpi_node_cancel(uint32_t ticket)
{
    if (__atomic_load_n(&slot.ticket, __ATOMIC_RELAXED) != ticket) return;
    uint32_t s = SLOT_QUEUED;
    if (__atomic_compare_exchange_n(&slot.state, &s, SLOT_IDLE, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return;
    s = SLOT_RUNNING;
    if (__atomic_compare_exchange_n(&slot.state, &s, SLOT_ABANDONED, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return;
    s = SLOT_DONE;
    (void)__atomic_compare_exchange_n(&slot.state, &s, SLOT_IDLE, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}
