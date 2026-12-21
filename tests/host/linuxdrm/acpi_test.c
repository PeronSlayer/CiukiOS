/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops final round: the layer's ACPI services (linuxdrm/acpi.c) on
 * the test platform (linuxdrm_test.c): memremap of firmware memory through
 * firmware_map (kernel/iomem.c memremap, v6.1.100 71-160), the ACPI
 * notifier chain fed by linuxdrm_acpi_event (drivers/acpi/event.c 25-50 on
 * kernel/notifier.c 22-94: priority order, NOTIFY_STOP_MASK, -ENOENT), its
 * bounded queue. fx-intelops round 2: the Linux ACPI glue over the
 * kernel's device nodes (acpi.c): AcpiWalkNamespace order and controls,
 * the acpi_device identities (scan.c acpi_set_pnp_ids, LNXVIDEO), the PCI
 * companions (pci-acpi.c acpi_pci_find_companion with glue.c's _STA
 * scoring, the root-bus _HID rule, a function behind a PCI-PCI bridge),
 * evaluation with argument and result relocation, _DSM (utils.c
 * acpi_evaluate_dsm / acpi_check_dsm), WMI (wmi.c wmi_evaluate_method),
 * and the vendored video_detect.c __acpi_video_get_backlight_type over
 * them: video, native on Windows 8 firmware, vendor and native with no
 * namespace (mode acpi-none), a DMI quirk of its table (mode acpi-quirk). */
#include "port.h"
#include <ciuki_linuxdrm_acpi.h>
#define CHECK(c) do { if (!(c)) return -__LINE__; } while (0)

#define NVS_BASE 0x3f000000u
static unsigned char nvs[3 * 4096];
static unsigned fw_maps, fw_unmaps;
static void *fw_last;
static size_t fw_last_bytes;
unsigned ciuki_acpi_facts;
void *ciuki_fw_map(void *ctx, linuxdrm_u64 physical, size_t bytes)
{
    (void)ctx;
    if (physical < NVS_BASE || physical + bytes > NVS_BASE + sizeof(nvs)) return NULL;
    fw_maps++;
    return nvs + (physical - NVS_BASE);
}
void ciuki_fw_unmap(void *ctx, void *mapping, size_t bytes)
{
    (void)ctx;
    fw_unmaps++;
    fw_last = mapping;
    fw_last_bytes = bytes;
}
unsigned ciuki_acpi_video(void *ctx) { (void)ctx; return ciuki_acpi_facts; }

/* ---- fx-intelops round 2: the kernel's ACPI device nodes ---------------- */
enum { PCI0, HBR0, GFX0, LCD0, CRT0, GFX1, P0P1, VID_, VID2, BAD_, BADC, WMI0, CPU0, NODES };
#define DEV (LINUXDRM_ACPI_NODE_DEVICE)
#define ON (LINUXDRM_ACPI_NODE_PRESENT | LINUXDRM_ACPI_NODE_ENABLED)
#define ADR (LINUXDRM_ACPI_NODE_ADR)
#define STA (LINUXDRM_ACPI_NODE_HAS_STA)
static const char pci0_cid[][32] = {"PNP0A03"};
static const struct linuxdrm_acpi_node nodes[NODES] = {
    [PCI0] = {"\\_SB_.PCI0", "PNP0A08", pci0_cid, 1, 0, DEV | ON | LINUXDRM_ACPI_NODE_ROOT_BRIDGE, 0, 0, 0},
    /* a _HID device with _ADR 0 on the root bus: not 00:00.0's companion */
    [HBR0] = {"\\_SB_.PCI0.HBR0", "PNP0C02", NULL, 0, PCI0 + 1, DEV | ON | ADR, 0, 0, 0},
    [GFX0] = {"\\_SB_.PCI0.GFX0", NULL, NULL, 0, PCI0 + 1, DEV | ON | ADR,
              LINUXDRM_ACPI_M_DOD | LINUXDRM_ACPI_M_DOS | LINUXDRM_ACPI_M_DSM, 0x20000, 0},
    [LCD0] = {"\\_SB_.PCI0.GFX0.LCD0", NULL, NULL, 0, GFX0 + 1, DEV | ON | ADR,
              LINUXDRM_ACPI_M_BCL | LINUXDRM_ACPI_M_BCM, 0x400, 0},
    [CRT0] = {"\\_SB_.PCI0.GFX0.CRT0", NULL, NULL, 0, GFX0 + 1, DEV | ON | ADR, 0, 0x100, 0},
    /* the same _ADR as GFX0, _STA 0: find_child_checks -ENODEV */
    [GFX1] = {"\\_SB_.PCI0.GFX1", NULL, NULL, 0, PCI0 + 1, DEV | ADR | STA, 0, 0x20000, 0},
    [P0P1] = {"\\_SB_.PCI0.P0P1", NULL, NULL, 0, PCI0 + 1, DEV | ON | ADR | STA, 0, 0x1e0000, 0},
    /* behind the bridge, two _ADR 0 candidates: VID_ (no _STA, a video
     * device: FIND_CHILD_MID_SCORE) loses to VID2 (_STA enabled, no _HID:
     * FIND_CHILD_MAX_SCORE) */
    [VID_] = {"\\_SB_.PCI0.P0P1.VID_", NULL, NULL, 0, P0P1 + 1, DEV | ON | ADR, LINUXDRM_ACPI_M_DOS, 0, 0},
    [VID2] = {"\\_SB_.PCI0.P0P1.VID2", NULL, NULL, 0, P0P1 + 1, DEV | ON | ADR | STA, LINUXDRM_ACPI_M_DSM, 0, 0},
    /* _STA failed: no acpi_device for it or its child, still walked */
    [BAD_] = {"\\_SB_.BAD_", "PNP0C09", NULL, 0, 0, DEV | STA | LINUXDRM_ACPI_NODE_STA_FAILED, 0, 0, 0},
    [BADC] = {"\\_SB_.BAD_.BADC", "GOOG0004", NULL, 0, BAD_ + 1, DEV | ON, 0, 0, 0},
    [WMI0] = {"\\_SB_.WMI0", "PNP0C14", NULL, 0, 0, DEV | ON, LINUXDRM_ACPI_M_WDG, 0, 0},
    [CPU0] = {"\\_PR_.CPU0", NULL, NULL, 0, 0, ON, 0, 0, 0},
};
/* A data block (no ACPI_WMI_METHOD) and a method block with two instances. */
#define WMI_DATA_GUID "05901221-D566-11D1-B2F0-00A0C9062910"
#define WMI_METHOD_GUID "ABBC0F6A-8EA1-11D1-00A0-C90629100000"
static const struct linuxdrm_acpi_wmi wmi[] = {
    {WMI0, {0x21, 0x12, 0x90, 0x05, 0x66, 0xd5, 0xd1, 0x11, 0xb2, 0xf0, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0x10}, {'B', 'A'}, 1, 0},
    {WMI0, {0x6a, 0x0f, 0xbc, 0xab, 0xa1, 0x8e, 0xd1, 0x11, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0x10, 0x00, 0x00}, {'A', 'B'}, 2, 2},
};
static const struct linuxdrm_pci_function functions[] = {
    {0x8086, 0x3580, 0, 0x00, 0, 0, 0x060000},     /* host bridge: HBR0 disregarded */
    {0x8086, 0x3582, 0, 0x10, 0, 0, 0x030000},     /* 00:02.0: GFX0 */
    {0x8086, 0x2448, 0, 0xf0, 1, 2, 0x060400},     /* 00:1e.0, secondary bus 2: P0P1 */
    {0x1002, 0x4c59, 2, 0x00, 0, 0, 0x030000},     /* 02:00.0: VID2 */
};
int ciuki_acpi_refuse;                             /* acpi-none: the inventory never settled */
static unsigned node_reads, evaluations;
int ciuki_acpi_nodes(void *ctx, unsigned *count, unsigned *blocks)
{
    (void)ctx;
    if (ciuki_acpi_refuse) return -EAGAIN;
    *count = NODES; *blocks = ARRAY_SIZE(wmi);
    return 0;
}
int ciuki_acpi_node(void *ctx, unsigned index, struct linuxdrm_acpi_node *out)
{
    (void)ctx;
    if (index >= NODES) return -EINVAL;
    node_reads++; *out = nodes[index];
    return 0;
}
int ciuki_acpi_wmi(void *ctx, unsigned index, struct linuxdrm_acpi_wmi *out)
{
    (void)ctx;
    if (index >= ARRAY_SIZE(wmi)) return -EINVAL;
    *out = wmi[index];
    return 0;
}
int ciuki_pci_function(void *ctx, unsigned index, struct linuxdrm_pci_function *out)
{
    (void)ctx;
    if (index >= ARRAY_SIZE(functions)) return -ENOENT;
    *out = functions[index];
    return 0;
}
/* What the last evaluation carried: every pointer checked inside the
 * argument block (the kernel's acpi_node_request rule). */
static struct { unsigned node, nargs; char method[5]; u32 types[4]; u64 ints[4]; u8 bytes[4][16]; u32 lengths[4]; } seen;
static bool inside(const void *p, size_t n, const void *base, size_t bytes)
{
    return (uintptr_t)p >= (uintptr_t)base && n <= bytes && (uintptr_t)p - (uintptr_t)base <= bytes - n;
}
static const guid_t dsm_guid = GUID_INIT(0x3e5b41c6, 0xeb1d, 0x4260, 0x9d, 0x15, 0xc7, 0x1f, 0xba, 0xda, 0xe4, 0x14);
int ciuki_acpi_evaluate(void *ctx, unsigned node, const char method[4], const void *args, size_t args_bytes,
                        unsigned nargs, size_t object_size, void *out, size_t out_bytes, size_t *used, uint32_t *status)
{
    (void)ctx;
    if (object_size != sizeof(union acpi_object) || nargs > 4 || node >= NODES || args_bytes < nargs * object_size ||
        (nargs && !args))
        return -EINVAL;
    const union acpi_object *a = args;
    memset(&seen, 0, sizeof(seen));
    evaluations++;
    seen.node = node; seen.nargs = nargs; memcpy(seen.method, method, 4);
    for (unsigned k = 0; k < nargs; k++) {
        seen.types[k] = a[k].type;
        if (a[k].type == ACPI_TYPE_INTEGER) seen.ints[k] = a[k].integer.value;
        else if (a[k].type == ACPI_TYPE_STRING) {
            if (!inside(a[k].string.pointer, a[k].string.length + 1u, args, args_bytes) ||
                a[k].string.pointer[a[k].string.length]) return -EINVAL;
            seen.lengths[k] = a[k].string.length;
            memcpy(seen.bytes[k], a[k].string.pointer, min_t(u32, a[k].string.length + 1u, 16));
        } else if (a[k].type == ACPI_TYPE_BUFFER) {
            if (a[k].buffer.length && !inside(a[k].buffer.pointer, a[k].buffer.length, args, args_bytes)) return -EINVAL;
            seen.lengths[k] = a[k].buffer.length;
            if (a[k].buffer.length) memcpy(seen.bytes[k], a[k].buffer.pointer, min_t(u32, a[k].buffer.length, 16));
        } else if (a[k].type == ACPI_TYPE_PACKAGE) {
            seen.lengths[k] = a[k].package.count;
            if (a[k].package.count &&
                !inside(a[k].package.elements, a[k].package.count * sizeof(union acpi_object), args, args_bytes))
                return -EINVAL;
            for (u32 e = 0; e < a[k].package.count && e < 16; e++) seen.bytes[k][e] = (u8)a[k].package.elements[e].type;
        } else return -EINVAL;
    }
    *status = AE_OK; *used = 0;
    union acpi_object *o = out;
    u8 *data;
    size_t need = 0;
    if (node == GFX0 && !memcmp(method, "_DSM", 4)) {
        bool ours = seen.lengths[0] == 16 && !memcmp(seen.bytes[0], &dsm_guid, 16);
        if (seen.ints[2] == 1 && ours) {                      /* Package () {7, "ok"} */
            need = 3 * sizeof(*o) + 3;
            if (out_bytes < need) { *used = need; return -ENOSPC; }
            data = (u8 *)&o[3];
            o[0].type = ACPI_TYPE_PACKAGE; o[0].package.count = 2; o[0].package.elements = &o[1];
            o[1].type = ACPI_TYPE_INTEGER; o[1].integer.value = 7;
            o[2].type = ACPI_TYPE_STRING; o[2].string.length = 2; o[2].string.pointer = (char *)data;
            memcpy(data, "ok", 3);
        } else {                                              /* function 0: the supported-functions mask */
            need = sizeof(*o) + 1;
            if (out_bytes < need) { *used = need; return -ENOSPC; }
            data = (u8 *)&o[1];
            o[0].type = ACPI_TYPE_BUFFER; o[0].buffer.length = 1; o[0].buffer.pointer = data;
            data[0] = ours ? 0x0b : 0;                       /* functions 0, 1 and 3 */
        }
    } else if (node == VID2 && !memcmp(method, "_DSM", 4)) {
        return -ETIMEDOUT;                                    /* the worker did not answer in the bound */
    } else if (node == WMI0 && !memcmp(method, "WMAB", 4)) {
        need = sizeof(*o) + 4;
        if (out_bytes < need) { *used = need; return -ENOSPC; }
        data = (u8 *)&o[1];
        o[0].type = ACPI_TYPE_BUFFER; o[0].buffer.length = 4; o[0].buffer.pointer = data;
        data[0] = (u8)seen.ints[0]; data[1] = (u8)seen.ints[1]; data[2] = seen.bytes[2][0]; data[3] = 0xaa;
    } else if (node == LCD0 && !memcmp(method, "_BCL", 4)) {
        *status = AE_AML_OPERAND_TYPE;                        /* the AML failed */
    } else {
        *status = AE_NOT_FOUND;
    }
    *used = need;
    return 0;
}
static acpi_handle handle_of(unsigned node) { return (acpi_handle)(uintptr_t)(node + 1); }
static char walked[512];
static unsigned walk_depth_at = NODES, walk_stop_at = NODES, walk_fail_at = NODES;
static acpi_status walk_step(acpi_handle h, u32 level, void *context, void **rv, char dir)
{
    char name[8];
    struct acpi_buffer b = {sizeof(name), name};
    if (acpi_get_name(h, ACPI_SINGLE_NAME, &b)) return AE_ERROR;
    size_t n = strlen(walked);
    snprintf(walked + n, sizeof(walked) - n, "%c%u:%s ", dir, level, name);
    (*(unsigned *)context)++;
    if (dir == 'd' && h == handle_of(walk_depth_at)) return AE_CTRL_DEPTH;
    if (dir == 'd' && h == handle_of(walk_stop_at)) { if (rv) *rv = h; return AE_CTRL_TERMINATE; }
    if (h == handle_of(walk_fail_at)) return AE_NO_MEMORY;
    return AE_OK;
}
static acpi_status walk_down(acpi_handle h, u32 level, void *context, void **rv) { return walk_step(h, level, context, rv, 'd'); }
static acpi_status walk_up(acpi_handle h, u32 level, void *context, void **rv) { return walk_step(h, level, context, rv, 'u'); }
extern int __acpi_video_get_backlight_type(bool native, bool *auto_detect);   /* enum acpi_backlight_type */
enum { BL_VIDEO = 1, BL_VENDOR = 2, BL_NATIVE = 3 };
const char *ciuki_last_log(void);
int ciuki_dmi_quirk_open(struct linuxdrm_device **dev);

struct sub {
    struct notifier_block nb;
    unsigned calls;
    int answer, order;
    char cls[20], bus[8];
    u32 type, data;
};
static int order_seq;
static int sub_call(struct notifier_block *nb, unsigned long val, void *data)
{
    struct sub *s = container_of(nb, struct sub, nb);
    const struct acpi_bus_event *e = data;
    (void)val;
    s->calls++;
    memcpy(s->cls, e->device_class, sizeof(s->cls));
    memcpy(s->bus, e->bus_id, sizeof(s->bus));
    s->type = e->type;
    s->data = e->data;
    s->order = ++order_seq;
    return s->answer;
}

int ciuki_acpi_tests(void)
{
    /* memremap(MEMREMAP_WB) outside every owner BAR: the platform's
     * firmware_map; refused ranges and no flags give NULL. */
    void *a = memremap(NVS_BASE + 0x10, 0x2000, MEMREMAP_WB);
    CHECK(a == nvs + 0x10 && fw_maps == 1);
    CHECK(!memremap(0x10000000u, 0x1000, MEMREMAP_WB) && fw_maps == 1);
    CHECK(!memremap(NVS_BASE, 0x1000, 0) && !memremap(NVS_BASE, 0, MEMREMAP_WB));
    memunmap(a);
    CHECK(fw_unmaps == 1 && fw_last == a && fw_last_bytes == 0x2000);
    memunmap(NULL);
    CHECK(fw_unmaps == 1);
    /* Eight live firmware mappings; a ninth is refused, nothing mapped. */
    void *m[8];
    for (unsigned i = 0; i < 8; i++) { m[i] = memremap(NVS_BASE + i * 16, 16, MEMREMAP_WB); CHECK(m[i]); }
    CHECK(!memremap(NVS_BASE + 0x200, 16, MEMREMAP_WB) && fw_maps == 9);
    for (unsigned i = 0; i < 7; i++) memunmap(m[i]);
    CHECK(fw_unmaps == 8);
    /* What a module leaves mapped is given back at its unbind. */
    ldrm_acpi_release();
    CHECK(fw_unmaps == 9 && fw_last == m[7]);

    /* The notifier chain. */
    CHECK(linuxdrm_acpi_event("video", "VID_", 0x80, 0) == -ENODEV);   /* no notifier */
    struct sub hi = { .nb = { .notifier_call = sub_call, .priority = 1 }, .answer = NOTIFY_OK };
    struct sub lo = { .nb = { .notifier_call = sub_call }, .answer = NOTIFY_DONE };
    CHECK(!register_acpi_notifier(&lo.nb) && !register_acpi_notifier(&hi.nb));
    CHECK(linuxdrm_acpi_event(NULL, "x", 1, 0) == -EINVAL && linuxdrm_acpi_event("", "x", 1, 0) == -EINVAL);
    CHECK(!linuxdrm_acpi_event("video", "VID_", 0x80, 7));
    CHECK(!hi.calls && !lo.calls);                                   /* queued until the owner's next point */
    ldrm_run_deferred();
    CHECK(hi.calls == 1 && lo.calls == 1 && hi.order < lo.order);   /* higher priority first */
    CHECK(!strcmp(lo.cls, "video") && !strcmp(lo.bus, "VID_") && lo.type == 0x80 && lo.data == 7);
    hi.answer = NOTIFY_BAD;                                          /* NOTIFY_STOP_MASK ends the walk */
    CHECK(!linuxdrm_acpi_event("video", "LCD0", 0x86, 0));
    ldrm_run_deferred();
    CHECK(hi.calls == 2 && lo.calls == 1 && hi.type == 0x86);
    hi.answer = NOTIFY_OK;
    /* The queue keeps LINUXDRM_ACPI_EVENTS; the next is dropped. Names are
     * cut to the record's fields (acpi_device_class 20, acpi_bus_id 8). */
    for (unsigned i = 0; i < LINUXDRM_ACPI_EVENTS; i++)
        CHECK(!linuxdrm_acpi_event("a-class-name-longer-than-twenty", "LONGBUSID", 0x81 + i, i));
    CHECK(linuxdrm_acpi_event("video", "VID_", 0x80, 0) == -ENOSPC);
    ldrm_run_deferred();
    CHECK(hi.calls == 2 + LINUXDRM_ACPI_EVENTS && lo.calls == 1 + LINUXDRM_ACPI_EVENTS);
    CHECK(!strcmp(lo.cls, "a-class-name-longer") && !strcmp(lo.bus, "LONGBUS") &&
          lo.type == 0x81 + LINUXDRM_ACPI_EVENTS - 1);
    unsigned queued, delivered, dropped, vetoed;
    ldrm_acpi_stats(&queued, &delivered, &dropped, &vetoed);
    CHECK(queued == 2 + LINUXDRM_ACPI_EVENTS && delivered == queued && dropped == 1 && vetoed == 1);
    CHECK(!unregister_acpi_notifier(&hi.nb) && unregister_acpi_notifier(&hi.nb) == -ENOENT);
    CHECK(!linuxdrm_acpi_event("video", "VID_", 0x80, 0));
    ldrm_run_deferred();
    CHECK(hi.calls == 2 + LINUXDRM_ACPI_EVENTS && lo.calls == 2 + LINUXDRM_ACPI_EVENTS);
    /* A notifier the module left registered is removed at its unbind, and
     * an event still queued for it is dropped, not delivered later. */
    CHECK(!linuxdrm_acpi_event("video", "VID_", 0x81, 0));
    ldrm_acpi_release();
    CHECK(linuxdrm_acpi_event("video", "VID_", 0x80, 0) == -ENODEV);
    ldrm_run_deferred();
    CHECK(lo.calls == 2 + LINUXDRM_ACPI_EVENTS);
    ldrm_acpi_stats(&queued, &delivered, &dropped, &vetoed);
    CHECK(queued == 4 + LINUXDRM_ACPI_EVENTS && delivered == queued - 1 && dropped == 2);

    return 0;
}

/* fx-intelops round 2, mode main: the namespace above. */
int ciuki_acpi_node_tests(void)
{
    /* AcpiWalkNamespace: depth first, descending then ascending, every
     * recorded device (BAD_ and its child despite the failed _STA), not
     * the processor; a type the nodes do not tell apart is refused. */
    unsigned visits = 0;
    walked[0] = 0;
    CHECK(!acpi_walk_namespace(ACPI_TYPE_DEVICE, ACPI_ROOT_OBJECT, ACPI_UINT32_MAX, walk_down, walk_up, &visits, NULL));
    CHECK(node_reads == NODES);
    CHECK(!strcmp(walked, "d1:PCI0 d2:HBR0 u2:HBR0 d2:GFX0 d3:LCD0 u3:LCD0 d3:CRT0 u3:CRT0 u2:GFX0 d2:GFX1 u2:GFX1 "
                          "d2:P0P1 d3:VID_ u3:VID_ d3:VID2 u3:VID2 u2:P0P1 u1:PCI0 d1:BAD_ d2:BADC u2:BADC u1:BAD_ "
                          "d1:WMI0 u1:WMI0 "));
    CHECK(visits == 24);
    walked[0] = 0; visits = 0;
    CHECK(!acpi_walk_namespace(ACPI_TYPE_DEVICE, ACPI_ROOT_OBJECT, 1, walk_down, NULL, &visits, NULL));
    CHECK(!strcmp(walked, "d1:PCI0 d1:BAD_ d1:WMI0 "));
    walked[0] = 0; walk_depth_at = GFX0;
    CHECK(!acpi_walk_namespace(ACPI_TYPE_DEVICE, handle_of(PCI0), ACPI_UINT32_MAX, walk_down, NULL, &visits, NULL));
    CHECK(!strcmp(walked, "d1:HBR0 d1:GFX0 d1:GFX1 d1:P0P1 d2:VID_ d2:VID2 "));
    walked[0] = 0; walk_depth_at = NODES; walk_stop_at = LCD0;
    void *rv = NULL;
    CHECK(!acpi_walk_namespace(ACPI_TYPE_DEVICE, handle_of(GFX0), ACPI_UINT32_MAX, walk_down, walk_up, &visits, &rv));
    CHECK(!strcmp(walked, "d1:LCD0 ") && rv == handle_of(LCD0));
    walked[0] = 0; walk_stop_at = NODES; walk_fail_at = CRT0;
    CHECK(acpi_walk_namespace(ACPI_TYPE_DEVICE, ACPI_ROOT_OBJECT, ACPI_UINT32_MAX, walk_down, NULL, &visits, NULL) ==
          AE_NO_MEMORY);
    CHECK(!strcmp(walked, "d1:PCI0 d2:HBR0 d2:GFX0 d3:LCD0 d3:CRT0 "));
    walk_fail_at = NODES;
    CHECK(acpi_walk_namespace(ACPI_TYPE_ANY, ACPI_ROOT_OBJECT, 1, walk_down, NULL, &visits, NULL) == 0x000E);
    CHECK(acpi_walk_namespace(0x0C, ACPI_ROOT_OBJECT, 1, walk_down, NULL, &visits, NULL) == 0x000E);
    CHECK(acpi_walk_namespace(ACPI_TYPE_DEVICE, ACPI_ROOT_OBJECT, 0, walk_down, NULL, &visits, NULL) == AE_BAD_PARAMETER);
    CHECK(acpi_walk_namespace(ACPI_TYPE_DEVICE, ACPI_ROOT_OBJECT, 1, NULL, NULL, &visits, NULL) == AE_BAD_PARAMETER);
    CHECK(acpi_walk_namespace(ACPI_TYPE_DEVICE, handle_of(NODES), 1, walk_down, NULL, &visits, NULL) == AE_BAD_PARAMETER);

    /* Identities: _HID, the _CIDs, LNXVIDEO for a video device; no
     * acpi_device at or below a failed _STA. */
    struct acpi_device *gfx = acpi_fetch_acpi_dev(handle_of(GFX0)), *pci = acpi_fetch_acpi_dev(handle_of(PCI0));
    CHECK(gfx && pci && acpi_device_handle(gfx) == handle_of(GFX0));
    CHECK(!acpi_fetch_acpi_dev(handle_of(BAD_)) && !acpi_fetch_acpi_dev(handle_of(BADC)) &&
          !acpi_fetch_acpi_dev(ACPI_ROOT_OBJECT) && !acpi_fetch_acpi_dev(NULL));
    const struct acpi_device_id video[] = {{"LNXVIDEO", 0}, {"", 0}}, bridge[] = {{"PNP0A03", 0}, {"", 0}};
    CHECK(!acpi_match_device_ids(gfx, video) && acpi_match_device_ids(pci, video) == -ENOENT);
    CHECK(!acpi_match_device_ids(pci, bridge) && acpi_match_device_ids(gfx, bridge) == -ENOENT);
    CHECK(acpi_match_device_ids(acpi_fetch_acpi_dev(handle_of(GFX1)), bridge) == -ENOENT);
    CHECK(acpi_dev_found("PNP0A08") && !acpi_dev_found("PNP0A03") && acpi_dev_found("PNP0C14"));
    CHECK(!acpi_dev_found("GOOG0004") && !acpi_dev_found("PNP0C09"));        /* not enumerated */
    CHECK(acpi_has_method(handle_of(GFX0), "_DSM") && !acpi_has_method(handle_of(GFX0), "_BCL"));
    CHECK(acpi_has_method(handle_of(LCD0), "_BCM") && acpi_has_method(handle_of(P0P1), "_STA") &&
          !acpi_has_method(handle_of(GFX0), "_STA") && acpi_has_method(handle_of(GFX0), "_ADR"));
    CHECK(acpi_is_video_device(handle_of(GFX0)) == (ACPI_VIDEO_OUTPUT_SWITCHING | ACPI_VIDEO_BACKLIGHT));
    CHECK(acpi_is_video_device(handle_of(VID_)) == ACPI_VIDEO_OUTPUT_SWITCHING && !acpi_is_video_device(handle_of(LCD0)));
    char small[8];
    struct acpi_buffer name = {sizeof(small), small};
    CHECK(acpi_get_name(handle_of(LCD0), ACPI_FULL_PATHNAME, &name) == AE_BUFFER_OVERFLOW && name.length == 21);
    name = (struct acpi_buffer){ACPI_ALLOCATE_BUFFER, NULL};
    CHECK(!acpi_get_name(handle_of(LCD0), ACPI_FULL_PATHNAME, &name) && !strcmp(name.pointer, "\\_SB_.PCI0.GFX0.LCD0"));
    ACPI_FREE(name.pointer);
    CHECK(acpi_get_name(handle_of(LCD0), 2, &name) == AE_BAD_PARAMETER);

    /* PCI companions. */
    CHECK(ldrm_acpi_pci_companion(0, 0x10) == gfx && !ldrm_acpi_pci_companion(0, 0x00));
    CHECK(ldrm_acpi_pci_companion(0, 0xf0) == acpi_fetch_acpi_dev(handle_of(P0P1)));
    CHECK(ldrm_acpi_pci_companion(2, 0x00) == acpi_fetch_acpi_dev(handle_of(VID2)));
    CHECK(!ldrm_acpi_pci_companion(0, 0x08) && !ldrm_acpi_pci_companion(1, 0x00));
    struct pci_dev *pdev = acpi_get_pci_dev(handle_of(GFX0));
    CHECK(pdev && pdev->vendor == 0x8086 && pdev->device == 0x3582 && pdev->devfn == 0x10 && pdev->bus->number == 0);
    CHECK(acpi_get_pci_dev(handle_of(GFX0)) == pdev && !acpi_get_pci_dev(handle_of(LCD0)) &&
          !acpi_get_pci_dev(handle_of(VID_)));
    CHECK(acpi_find_child_device(gfx, 0x400, false) == acpi_fetch_acpi_dev(handle_of(LCD0)));
    CHECK(acpi_find_child_device(pci, 0x20000, false) == gfx && !acpi_find_child_device(pci, 0x30000, false));
    CHECK(acpi_find_child_device(pci, 0x20000, true) == gfx);       /* GFX1 has no children: -ENODEV */
    struct fwnode_handle *child = ldrm_acpi_next_child_node(gfx, NULL);
    CHECK(child == acpi_fwnode_handle(acpi_fetch_acpi_dev(handle_of(LCD0))));
    child = ldrm_acpi_next_child_node(gfx, child);
    CHECK(child == acpi_fwnode_handle(acpi_fetch_acpi_dev(handle_of(CRT0))) && !ldrm_acpi_next_child_node(gfx, child));
    struct pci_dev *found = ldrm_acpi_pci_get_device(0x8086, ~0u, NULL);
    CHECK(found && found->devfn == 0x00);
    found = ldrm_acpi_pci_get_device(0x8086, ~0u, found);
    CHECK(found && found->devfn == 0x10);
    found = ldrm_acpi_pci_get_device(0x8086, ~0u, found);
    CHECK(found && found->devfn == 0xf0 && !ldrm_acpi_pci_get_device(0x8086, ~0u, found));
    found = ldrm_acpi_pci_get_device(0x1002, 0x4c59, NULL);
    CHECK(found && found->bus->number == 2 && found->class == 0x030000);

    /* video_detect.c: the find_video walk saw GFX0 (LNXVIDEO with a PCI
     * device, a _BCL/_BCM output): ACPI video, also once a native driver
     * asked, until the firmware is Windows 8 class. */
    bool autodetect = false;
    ciuki_acpi_facts = 0;
    CHECK(__acpi_video_get_backlight_type(false, &autodetect) == BL_VIDEO && autodetect);
    CHECK(__acpi_video_get_backlight_type(true, NULL) == BL_VIDEO && !acpi_osi_is_win8());
    ciuki_acpi_facts = LINUXDRM_ACPI_OSI_WIN8;
    CHECK(__acpi_video_get_backlight_type(false, &autodetect) == BL_NATIVE && autodetect && acpi_osi_is_win8());
    ciuki_acpi_facts = 0;

    /* Evaluation: _DSM function 0 and acpi_check_dsm's mask (0x0b). */
    CHECK(acpi_check_dsm(handle_of(GFX0), &dsm_guid, 1, 1u << 1 | 1u << 3));
    CHECK(seen.node == GFX0 && !strcmp(seen.method, "_DSM") && seen.nargs == 4 && seen.types[0] == ACPI_TYPE_BUFFER &&
          seen.ints[1] == 1 && seen.ints[2] == 0 && seen.types[3] == ACPI_TYPE_PACKAGE && !seen.lengths[3]);
    CHECK(!acpi_check_dsm(handle_of(GFX0), &dsm_guid, 1, 1u << 2) && !acpi_check_dsm(handle_of(GFX0), &dsm_guid, 1, 0));
    guid_t other = dsm_guid;
    other.b[0] ^= 1;
    CHECK(!acpi_check_dsm(handle_of(GFX0), &other, 1, 1u << 1));
    /* Function 1 with a buffer argv4: a package with a string, relocated
     * into the allocated answer. */
    u8 arg[3] = {9, 8, 7};
    union acpi_object argv4 = {.buffer = {ACPI_TYPE_BUFFER, sizeof(arg), arg}};
    union acpi_object *r = acpi_evaluate_dsm(handle_of(GFX0), &dsm_guid, 1, 1, &argv4);
    CHECK(seen.types[3] == ACPI_TYPE_BUFFER && seen.lengths[3] == 3 && seen.bytes[3][2] == 7);
    CHECK(r && r->type == ACPI_TYPE_PACKAGE && r->package.count == 2 && r->package.elements == r + 1);
    CHECK(r->package.elements[0].type == ACPI_TYPE_INTEGER && r->package.elements[0].integer.value == 7);
    CHECK(r->package.elements[1].type == ACPI_TYPE_STRING && r->package.elements[1].string.length == 2 &&
          !strcmp(r->package.elements[1].string.pointer, "ok") && (void *)r->package.elements[1].string.pointer > (void *)r);
    ACPI_FREE(r);
    CHECK(!acpi_evaluate_dsm_typed(handle_of(GFX0), &dsm_guid, 1, 1, NULL, ACPI_TYPE_BUFFER));
    /* A caller buffer: too small answers AE_BUFFER_OVERFLOW and the size. */
    union acpi_object params[4] = {
        {.buffer = {ACPI_TYPE_BUFFER, 16, (u8 *)&dsm_guid}}, {.integer = {ACPI_TYPE_INTEGER, 1}},
        {.integer = {ACPI_TYPE_INTEGER, 1}}, {.package = {ACPI_TYPE_PACKAGE, 0, NULL}}};
    struct acpi_object_list in = {4, params};
    _Alignas(8) u8 room[128];
    struct acpi_buffer buf = {16, room};
    CHECK(acpi_evaluate_object(handle_of(GFX0), "_DSM", &in, &buf) == AE_BUFFER_OVERFLOW &&
          buf.length == 3 * sizeof(union acpi_object) + 3);
    buf.length = sizeof(room);
    CHECK(!acpi_evaluate_object(handle_of(GFX0), "_DSM", &in, &buf) && buf.pointer == room);
    r = (union acpi_object *)room;
    CHECK(r->package.elements == r + 1 && !strcmp(r[2].string.pointer, "ok") &&
          (u8 *)r[2].string.pointer >= room && (u8 *)r[2].string.pointer < room + buf.length);
    /* Arguments: a string carries its NUL; one package level; the block bound. */
    char text[4] = {'a', 'b', 'c', 'X'};
    union acpi_object inner[2] = {{.integer = {ACPI_TYPE_INTEGER, 5}}, {.string = {ACPI_TYPE_STRING, 3, text}}};
    params[3] = (union acpi_object){.package = {ACPI_TYPE_PACKAGE, 2, inner}};
    CHECK(!acpi_evaluate_object(handle_of(GFX0), "_DSM", &in, NULL));
    CHECK(seen.lengths[3] == 2 && seen.bytes[3][0] == ACPI_TYPE_INTEGER && seen.bytes[3][1] == ACPI_TYPE_STRING);
    union acpi_object nested[1] = {{.package = {ACPI_TYPE_PACKAGE, 2, inner}}};
    params[3] = (union acpi_object){.package = {ACPI_TYPE_PACKAGE, 1, nested}};
    unsigned before = evaluations;
    CHECK(acpi_evaluate_object(handle_of(GFX0), "_DSM", &in, NULL) == AE_BAD_PARAMETER && evaluations == before);
    static char big[2048];
    memset(big, 'x', sizeof(big) - 1);
    params[3] = (union acpi_object){.string = {ACPI_TYPE_STRING, sizeof(big) - 1, big}};
    CHECK(acpi_evaluate_object(handle_of(GFX0), "_DSM", &in, NULL) == AE_BAD_PARAMETER && evaluations == before);
    params[3] = (union acpi_object){.string = {ACPI_TYPE_STRING, 3, text}};
    CHECK(!acpi_evaluate_object(handle_of(GFX0), "_DSM", &in, NULL) && seen.types[3] == ACPI_TYPE_STRING &&
          seen.lengths[3] == 3 && !memcmp(seen.bytes[3], "abc", 4));
    /* A method the node lacks: AE_NOT_FOUND without the kernel; the
     * worker's bound: AE_TIME; the AML's own status is passed on. */
    before = evaluations;
    CHECK(!acpi_evaluate_dsm(handle_of(LCD0), &dsm_guid, 1, 0, NULL) && evaluations == before);
    CHECK(!acpi_evaluate_dsm(handle_of(VID2), &dsm_guid, 1, 0, NULL) && evaluations == before + 1);
    CHECK(acpi_evaluate_object(handle_of(VID2), "_DSM", &in, NULL) == 0x0011);
    buf = (struct acpi_buffer){ACPI_ALLOCATE_BUFFER, NULL};
    CHECK(acpi_evaluate_object(handle_of(LCD0), "_BCL", NULL, &buf) == AE_AML_OPERAND_TYPE && !buf.pointer);
    CHECK(acpi_evaluate_object(handle_of(LCD0), "_BC", NULL, NULL) == AE_BAD_PARAMETER);
    CHECK(acpi_evaluate_object(ACPI_ROOT_OBJECT, "_DSM", NULL, NULL) == AE_BAD_PARAMETER);

    /* WMI: the method block's WMAB(instance, method id, buffer). */
    u8 wmi_in[2] = {0x42, 0};
    struct acpi_buffer win = {sizeof(wmi_in), wmi_in}, wout = {ACPI_ALLOCATE_BUFFER, NULL};
    CHECK(!wmi_evaluate_method(WMI_METHOD_GUID, 1, 5, &win, &wout));
    CHECK(seen.node == WMI0 && !strcmp(seen.method, "WMAB") && seen.nargs == 3 && seen.types[2] == ACPI_TYPE_BUFFER);
    r = wout.pointer;
    CHECK(r && r->type == ACPI_TYPE_BUFFER && r->buffer.length == 4 && r->buffer.pointer[0] == 1 &&
          r->buffer.pointer[1] == 5 && r->buffer.pointer[2] == 0x42 && r->buffer.pointer[3] == 0xaa);
    ACPI_FREE(wout.pointer);
    CHECK(!wmi_evaluate_method("abbc0f6a-8ea1-11d1-00a0-c90629100000", 0, 1, NULL, NULL) && seen.nargs == 2);
    CHECK(wmi_evaluate_method(WMI_METHOD_GUID, 2, 1, NULL, NULL) == AE_BAD_PARAMETER);
    CHECK(wmi_evaluate_method(WMI_DATA_GUID, 0, 1, NULL, NULL) == 0x001C);            /* AE_BAD_DATA */
    CHECK(wmi_evaluate_method("ABBC0F6A-8EA1-11D1-00A0-C90629100001", 0, 1, NULL, NULL) == AE_NOT_FOUND);
    CHECK(wmi_evaluate_method("ABBC0F6A-8EA1-11D1-00A0-C9062910000", 0, 1, NULL, NULL) == AE_BAD_PARAMETER);
    CHECK(wmi_evaluate_method("ABBC0F6AX8EA1-11D1-00A0-C90629100000", 0, 1, NULL, NULL) == AE_BAD_PARAMETER);
    return 0;
}

/* Mode acpi-none: the inventory never settled (acpi_nodes -EAGAIN): an
 * empty namespace, recorded once; video_detect.c answers vendor, then
 * native once a native driver asked. */
int ciuki_acpi_none_tests(void)
{
    ciuki_acpi_refuse = 1;
    unsigned visits = 0;
    CHECK(!acpi_walk_namespace(ACPI_TYPE_DEVICE, ACPI_ROOT_OBJECT, ACPI_UINT32_MAX, walk_down, walk_up, &visits, NULL));
    CHECK(!visits && strstr(ciuki_last_log(), "acpi: no device nodes (-11)"));
    CHECK(!acpi_fetch_acpi_dev(handle_of(GFX0)) && !acpi_dev_found("PNP0A08") && !ldrm_acpi_pci_companion(0, 0x10));
    CHECK(!acpi_evaluate_dsm(handle_of(GFX0), &dsm_guid, 1, 0, NULL));
    CHECK(wmi_evaluate_method(WMI_METHOD_GUID, 0, 1, NULL, NULL) == AE_NOT_FOUND && !evaluations && !node_reads);
    bool autodetect = false;
    CHECK(__acpi_video_get_backlight_type(false, &autodetect) == BL_VENDOR && autodetect);
    CHECK(__acpi_video_get_backlight_type(true, NULL) == BL_NATIVE);
    ciuki_acpi_refuse = 0;                     /* refused once: the layer does not ask again */
    CHECK(!acpi_fetch_acpi_dev(handle_of(GFX0)) && !node_reads);
    return 0;
}

/* Mode acpi-quirk: a DMI identity of video_detect.c's table (its first
 * entry, Acer KAV80, video_detect_force_vendor) overrides the namespace's
 * ACPI video, native asked or not, Windows 8 or not. */
int ciuki_acpi_quirk_tests(void)
{
    struct linuxdrm_device *dev = NULL;
    CHECK(!ciuki_dmi_quirk_open(&dev));
    bool autodetect = true;
    ciuki_acpi_facts = LINUXDRM_ACPI_OSI_WIN8;
    CHECK(__acpi_video_get_backlight_type(true, &autodetect) == BL_VENDOR && !autodetect);
    ciuki_acpi_facts = 0;
    CHECK(__acpi_video_get_backlight_type(false, &autodetect) == BL_VENDOR && !autodetect);
    CHECK(!linuxdrm_unbind(dev));
    CHECK(__acpi_video_get_backlight_type(false, NULL) == BL_VENDOR);    /* decided once */
    CHECK(acpi_is_video_device(handle_of(GFX0)) & ACPI_VIDEO_BACKLIGHT);
    return 0;
}
