/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops final round: the ACPI services a Linux v6.1.100 display module
 * reaches with CONFIG_ACPI (the i915 OpRegion: display/intel_opregion.c),
 * one shared copy for every module of the layer:
 *
 *  - drivers/acpi/event.c 25-50: acpi_notifier_call_chain and
 *    register/unregister_acpi_notifier, on kernel/notifier.c's chain
 *    (notifier_chain_register 22-41, notifier_chain_unregister 43-54,
 *    notifier_call_chain 69-94). Linux calls the chain from acpi_video's
 *    notify handler (drivers/acpi/acpi_video.c 1588, 1629, 1662) on the
 *    kacpi_notify workqueue. Here the kernel's ACPI worker
 *    (src/kernel/acpi/video.c) hands the event over with
 *    linuxdrm_acpi_event; the layer queues it (single producer, the ACPI
 *    worker; single consumer, the owner) and calls the chain in the owner's
 *    context at its next deferred-work point without a held lock (port.c
 *    run_deferred), where a blocking notifier may sleep. The chain's
 *    answer does not reach the producer (acpi_video uses NOTIFY_BAD to
 *    drop a key event; the kernel's ACPI video sends no key events).
 *  - fx-intelops round 2: the Linux ACPI device interface of
 *    ciuki_linuxdrm_acpi.h over the kernel's ACPI device nodes, for
 *    drivers/acpi/video_detect.c (compiled whole from
 *    third_party/linux-acpi-6.1.100: the backlight type with its command
 *    line, DMI quirk table, nvidia-wmi-ec and apple-gmux checks and the
 *    find_video walk) and the modules' ACPI code (i915's intel_acpi.c:
 *    the IGD's companion, its _DSM, its child devices).
 *  - kernel/iomem.c memremap/memunmap (71-160): see ciuki_linuxdrm.h. */
#include "port.h"
#include <ciuki_linuxdrm_acpi.h>

/* ---- the notifier chain ----------------------------------------------------- */
static struct notifier_block *acpi_chain_head;
static unsigned acpi_subscribers;

static int notifier_chain_register(struct notifier_block **nl, struct notifier_block *n)
{
    while (*nl) {
        if (unlikely(*nl == n)) {
            WARN(1, "notifier callback already registered");
            return -EEXIST;
        }
        if (n->priority > (*nl)->priority) break;
        nl = &(*nl)->next;
    }
    n->next = *nl;
    *nl = n;
    return 0;
}

static int notifier_chain_unregister(struct notifier_block **nl, struct notifier_block *n)
{
    while (*nl) {
        if (*nl == n) {
            *nl = n->next;
            return 0;
        }
        nl = &(*nl)->next;
    }
    return -ENOENT;
}

/* Every call of a module function is a recorded callback (port.c): an
 * unwinding BUG names it. */
static int notifier_call_chain(struct notifier_block **nl, unsigned long val, void *v)
{
    int ret = NOTIFY_DONE;
    struct notifier_block *nb = *nl, *next_nb;
    while (nb) {
        next_nb = nb->next;
        struct ldrm_callback cb;
        ldrm_callback_begin(&cb, nb, (uintptr_t)nb->notifier_call);
        ret = nb->notifier_call(nb, val, v);
        ldrm_callback_end(&cb);
        if (ret & NOTIFY_STOP_MASK) break;
        nb = next_nb;
    }
    return ret;
}

int ldrm_register_acpi_notifier(struct notifier_block *nb)
{
    int e = notifier_chain_register(&acpi_chain_head, nb);
    if (!e) __atomic_add_fetch(&acpi_subscribers, 1, __ATOMIC_RELEASE);
    return e;
}

int ldrm_unregister_acpi_notifier(struct notifier_block *nb)
{
    int e = notifier_chain_unregister(&acpi_chain_head, nb);
    if (!e) __atomic_sub_fetch(&acpi_subscribers, 1, __ATOMIC_RELEASE);
    return e;
}

/* ---- the event queue (linuxdrm.h linuxdrm_acpi_event) ------------------------ *
 * head: the producer's next slot; tail: the consumer's. A slot is written
 * before head moves past it (release) and read before tail moves (release),
 * so neither side needs a lock or masked interrupts. */
static struct {
    struct acpi_bus_event event[LINUXDRM_ACPI_EVENTS];
    unsigned head, tail;
    unsigned queued, delivered, dropped, vetoed;
} acpi_queue;

static void copy_name(char *out, size_t size, const char *in)
{
    size_t i = 0;
    for (; in && in[i] && i + 1 < size; i++) out[i] = in[i];
    for (; i < size; i++) out[i] = 0;
}

int linuxdrm_acpi_event(const char *device_class, const char *bus_id, uint32_t type, uint32_t data)
{
    if (!device_class || !device_class[0]) return -EINVAL;
    if (!__atomic_load_n(&acpi_subscribers, __ATOMIC_ACQUIRE)) return -ENODEV;
    unsigned head = __atomic_load_n(&acpi_queue.head, __ATOMIC_RELAXED);
    unsigned tail = __atomic_load_n(&acpi_queue.tail, __ATOMIC_ACQUIRE);
    if (head - tail >= LINUXDRM_ACPI_EVENTS) {
        __atomic_add_fetch(&acpi_queue.dropped, 1, __ATOMIC_RELAXED);
        return -ENOSPC;
    }
    struct acpi_bus_event *e = &acpi_queue.event[head % LINUXDRM_ACPI_EVENTS];
    INIT_LIST_HEAD(&e->node);
    copy_name(e->device_class, sizeof(e->device_class), device_class);
    copy_name(e->bus_id, sizeof(e->bus_id), bus_id);
    e->type = type;
    e->data = data;
    __atomic_add_fetch(&acpi_queue.queued, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&acpi_queue.head, head + 1, __ATOMIC_RELEASE);
    return 0;
}

/* One queued event through the chain (acpi_notifier_call_chain); false when
 * none was queued. The owner's context, no lock held (port.c). */
bool ldrm_acpi_deliver(void)
{
    unsigned tail = __atomic_load_n(&acpi_queue.tail, __ATOMIC_RELAXED);
    if (tail == __atomic_load_n(&acpi_queue.head, __ATOMIC_ACQUIRE)) return false;
    struct acpi_bus_event event = acpi_queue.event[tail % LINUXDRM_ACPI_EVENTS];
    __atomic_store_n(&acpi_queue.tail, tail + 1, __ATOMIC_RELEASE);
    acpi_queue.delivered++;
    if (notifier_call_chain(&acpi_chain_head, 0, &event) == NOTIFY_BAD) {
        acpi_queue.vetoed++;
        ldrm_record("[linuxdrm] acpi event %s %02x vetoed by a notifier", event.device_class, (unsigned)event.type);
    }
    return true;
}

/* ---- drivers/acpi: the enumerated devices -------------------------------------
 * fx-intelops round 2. Linux builds a struct acpi_device for every Device
 * and Processor object (drivers/acpi/scan.c acpi_bus_scan) and binds each
 * PCI device to its ACPI companion (drivers/pci/pci-acpi.c
 * acpi_pci_find_companion through drivers/acpi/glue.c); drivers/acpi/
 * video_detect.c (compiled whole: build.py ACPI_UNITS) and the modules'
 * ACPI code then walk, match and evaluate them. Here the devices are the
 * kernel's ACPI device nodes (linuxdrm.h acpi_nodes, acpi_node), read once
 * the kernel's inventory settled (kernel.c waits for it before the first
 * probe), kept for the boot: an acpi_handle is the node's index + 1. The
 * companions and the video capabilities are computed here, from the
 * nodes' facts, as glue.c, pci-acpi.c and scan.c compute them; evaluation
 * runs in the kernel's ACPI worker (acpi_evaluate). */
#define LDRM_ACPI_NODES 64u
#define LDRM_ACPI_WMI 32u
static struct {
    bool loaded, refused;
    unsigned count, wmi_count;
    struct linuxdrm_acpi_node node[LDRM_ACPI_NODES];
    struct acpi_device dev[LDRM_ACPI_NODES];
    struct linuxdrm_acpi_wmi wmi[LDRM_ACPI_WMI];
    long video_caps[LDRM_ACPI_NODES];             /* acpi_is_video_device's answer per node */
    int pci[LDRM_ACPI_NODES];                     /* the node's PCI function (index + 1), 0: none */
    unsigned pci_count;
    struct linuxdrm_pci_function fn[256];
    struct pci_dev *shell[LDRM_ACPI_NODES];       /* acpi_get_pci_dev's devices, kept for the boot */
} acpi;

static int handle_index(acpi_handle h)
{
    uintptr_t i = (uintptr_t)h;
    if (!h || h == ACPI_ROOT_OBJECT || i > acpi.count) return -1;
    return (int)(i - 1);
}
static acpi_handle index_handle(unsigned i) { return (acpi_handle)(uintptr_t)(i + 1); }

/* scan.c acpi_bus_check_add (v6.1.100): no struct acpi_device for a node
 * whose _STA failed (acpi_add_single_object fails), and AE_CTRL_DEPTH, so
 * none below it either. Parents come first (acpi_load). */
static bool enumerated(unsigned i)
{
    for (unsigned k = i + 1, depth = 0; k && depth <= LDRM_ACPI_NODES; k = acpi.node[k - 1].parent, depth++)
        if (acpi.node[k - 1].flags & LINUXDRM_ACPI_NODE_STA_FAILED) return false;
    return true;
}

/* x86 acpi_has_method: AcpiGetHandle(handle, name). The kernel records
 * the methods these paths ask for (linuxdrm.h LINUXDRM_ACPI_M_*). */
static const char acpi_methods[][5] = {"_DOD", "_DOS", "_ROM", "_VPO", "_GPD", "_SPD", "_BCM", "_BCL", "_DSM", "_WDG"};
bool acpi_has_method(acpi_handle handle, char *name)
{
    int i = handle_index(handle);
    if (i < 0 || !name) return false;
    for (unsigned m = 0; m < ARRAY_SIZE(acpi_methods); m++)
        if (!strcmp(name, acpi_methods[m])) return acpi.node[i].methods & (1u << m);
    if (!strcmp(name, "_STA")) return acpi.node[i].flags & LINUXDRM_ACPI_NODE_HAS_STA;
    if (!strcmp(name, "_ADR")) return acpi.node[i].flags & LINUXDRM_ACPI_NODE_ADR;
    WARN_ONCE(1, "acpi_has_method %s: a method the kernel's ACPI nodes do not record", name);
    return false;
}

static bool is_child(unsigned i, int parent) { return acpi.node[i].parent == (unsigned)(parent + 1); }
/* ACPICA nsxfeval.c AcpiWalkNamespace / nswalk.c AcpiNsWalkNamespace:
 * depth first from start_object (not itself), every recorded node (the
 * walk does not look at _STA), the descending callback before a node's
 * children, the ascending one after them (a leaf too); AE_CTRL_DEPTH
 * skips the children, AE_CTRL_TERMINATE ends the walk with AE_OK, any
 * other failure ends it with that status. Types: the kernel records
 * Device, Processor, ThermalZone and PowerResource objects and tells only
 * devices apart; a walk for any other type, ACPI_TYPE_ANY included (the
 * namespace's names and methods are not recorded), is refused with
 * AE_NOT_IMPLEMENTED rather than answered incompletely. Its one caller,
 * video_detect.c, walks devices. */
#define LDRM_AE_NOT_IMPLEMENTED 0x000Eu
static acpi_status walk(int parent, u32 level, u32 max_depth, acpi_walk_callback descending,
                        acpi_walk_callback ascending, void *context, void **return_value)
{
    for (unsigned i = 0; i < acpi.count; i++) {
        if (!is_child(i, parent)) continue;
        bool match = acpi.node[i].flags & LINUXDRM_ACPI_NODE_DEVICE;
        acpi_status st = AE_OK;
        if (match && descending) {
            st = descending(index_handle(i), level, context, return_value);
            if (st == AE_CTRL_TERMINATE) return AE_CTRL_TERMINATE;
            if (st != AE_OK && st != AE_CTRL_DEPTH) return st;
        }
        if (st != AE_CTRL_DEPTH && level < max_depth) {
            acpi_status c = walk((int)i, level + 1, max_depth, descending, ascending, context, return_value);
            if (c) return c;
        }
        if (match && ascending) {
            st = ascending(index_handle(i), level, context, return_value);
            if (st == AE_CTRL_TERMINATE) return AE_CTRL_TERMINATE;
            if (st != AE_OK && st != AE_CTRL_DEPTH) return st;
        }
    }
    return AE_OK;
}

static bool acpi_load(void);
acpi_status acpi_walk_namespace(acpi_object_type type, acpi_handle start_object, u32 max_depth,
                                acpi_walk_callback descending_callback, acpi_walk_callback ascending_callback,
                                void *context, void **return_value)
{
    if (type > 0x1E || !max_depth || (!descending_callback && !ascending_callback)) return AE_BAD_PARAMETER;
    if (type != ACPI_TYPE_DEVICE) {
        ldrm_record("[linuxdrm] acpi_walk_namespace type %u: not recorded by the kernel's ACPI nodes", (unsigned)type);
        return LDRM_AE_NOT_IMPLEMENTED;
    }
    if (!acpi_load()) return AE_OK;     /* no namespace: nothing to visit */
    int start = start_object == ACPI_ROOT_OBJECT ? -1 : handle_index(start_object);
    if (start_object != ACPI_ROOT_OBJECT && start < 0) return AE_BAD_PARAMETER;
    acpi_status st = walk(start, 1, max_depth, descending_callback, ascending_callback, context, return_value);
    return st == AE_CTRL_TERMINATE ? AE_OK : st;
}

/* scan.c acpi_backlight_cap_match / acpi_is_video_device (v6.1.100). */
static acpi_status acpi_backlight_cap_match(acpi_handle handle, u32 level, void *context, void **return_value)
{
    long *cap = context;
    if (acpi_has_method(handle, "_BCM") && acpi_has_method(handle, "_BCL")) {
        *cap |= ACPI_VIDEO_BACKLIGHT;
        return AE_CTRL_TERMINATE;
    }
    return 0;
}
long acpi_is_video_device(acpi_handle handle)
{
    long video_caps = 0;
    if (acpi_has_method(handle, "_DOD") || acpi_has_method(handle, "_DOS")) video_caps |= ACPI_VIDEO_OUTPUT_SWITCHING;
    if (acpi_has_method(handle, "_ROM")) video_caps |= ACPI_VIDEO_ROM_AVAILABLE;
    if (acpi_has_method(handle, "_VPO") && acpi_has_method(handle, "_GPD") && acpi_has_method(handle, "_SPD"))
        video_caps |= ACPI_VIDEO_DEVICE_POSTING;
    if (video_caps)
        acpi_walk_namespace(ACPI_TYPE_DEVICE, handle, ACPI_UINT32_MAX, acpi_backlight_cap_match, NULL, &video_caps, NULL);
    return video_caps;
}

/* glue.c find_child_checks (v6.1.100): the _STA rules among children of
 * one parent that share an _ADR. */
#define FIND_CHILD_MIN_SCORE 1
#define FIND_CHILD_MID_SCORE 2
#define FIND_CHILD_MAX_SCORE 3
static bool has_children(unsigned i)
{
    for (unsigned j = i + 1; j < acpi.count; j++) if (is_child(j, (int)i) && enumerated(j)) return true;
    return false;
}
static int find_child_checks(unsigned i, bool check_children)
{
    const struct linuxdrm_acpi_node *n = &acpi.node[i];
    if (check_children && !has_children(i)) return -ENODEV;
    if (!(n->flags & LINUXDRM_ACPI_NODE_HAS_STA))
        return acpi.video_caps[i] ? FIND_CHILD_MID_SCORE : FIND_CHILD_MIN_SCORE;   /* pnp.type.backlight */
    if (!(n->flags & LINUXDRM_ACPI_NODE_ENABLED)) return -ENODEV;
    if (n->hid && n->hid[0]) return FIND_CHILD_MIN_SCORE;                          /* pnp.type.platform_id */
    return FIND_CHILD_MAX_SCORE;
}
/* glue.c acpi_find_child over acpi_dev_for_each_child with
 * check_one_child (v6.1.100): index, or -1. acpi_find_child_device passes
 * check_sta true (acpi_find_child_by_adr, false, has no caller here). */
static int find_child(int parent, u64 address, bool check_children, bool check_sta)
{
    int found = -1, score = 0;
    for (unsigned i = 0; i < acpi.count; i++) {
        if (!is_child(i, parent) || !enumerated(i) || !(acpi.node[i].flags & LINUXDRM_ACPI_NODE_ADR) ||
            acpi.node[i].adr != address) continue;
        if (found < 0) {
            found = (int)i;
            if (!(check_sta || check_children)) break;
            continue;
        }
        if (!score) {
            int s = find_child_checks((unsigned)found, check_children);
            if (s == FIND_CHILD_MAX_SCORE) break;
            score = s;
        }
        int s = find_child_checks(i, check_children);
        if (s > score) {
            found = (int)i;
            if (s == FIND_CHILD_MAX_SCORE) break;
            score = s;
        }
    }
    return found;
}

/* pci-acpi.c acpi_pci_find_companion (v6.1.100), for every PCI function,
 * parents first: a function on a root bus is looked for among the root
 * bridge's children, one behind a PCI-PCI bridge among its bridge's
 * companion's children (check_children for a bridge, as pci_is_bridge);
 * a child with a _HID whose _ADR is 0 on a root bus is disregarded. */
static int companion_of(unsigned f, unsigned depth)
{
    const struct linuxdrm_pci_function *fn = &acpi.fn[f];
    int parent = -1;
    bool root = false;
    for (unsigned i = 0; i < acpi.count; i++)
        if ((acpi.node[i].flags & LINUXDRM_ACPI_NODE_ROOT_BRIDGE) && enumerated(i) && acpi.node[i].bbn == fn->bus) {
            parent = (int)i; root = true; break;
        }
    if (parent < 0 && depth < 8)
        for (unsigned b = 0; b < acpi.pci_count; b++)
            if (acpi.fn[b].bridge && acpi.fn[b].secondary && acpi.fn[b].secondary == fn->bus) {
                parent = companion_of(b, depth + 1);
                break;
            }
    if (parent < 0) return -1;
    u64 addr = (u64)(fn->devfn >> 3) << 16 | (fn->devfn & 7u);
    int c = find_child(parent, addr, fn->bridge, true);
    if (c >= 0 && acpi.node[c].hid && acpi.node[c].hid[0] && !addr && root) return -1;
    return c;
}

static void add_id(struct acpi_device *d, const char *id)
{
    if (id && id[0] && d->id_count < LDRM_ACPI_IDS) d->ids[d->id_count++] = id;
}

/* The nodes, read once. false while the kernel has none to give (no ACPI,
 * or the inventory did not settle within the platform's wait). */
static bool acpi_load(void)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    if (acpi.loaded) return true;
    if (acpi.refused) return false;
    unsigned count = 0, wmi = 0;
    int e = p && p->acpi_nodes && p->acpi_node ? p->acpi_nodes(p->ctx, &count, &wmi) : -ENODEV;
    if (e) {
        acpi.refused = true;
        ldrm_record("[linuxdrm] acpi: no device nodes (%d): the modules see an empty namespace", e);
        return false;
    }
    if (count > LDRM_ACPI_NODES) {
        ldrm_record("[linuxdrm] acpi: %u device nodes, the first %u kept", count, LDRM_ACPI_NODES);
        count = LDRM_ACPI_NODES;
    }
    for (unsigned i = 0; i < count; i++) {
        if (p->acpi_node(p->ctx, i, &acpi.node[i])) memset(&acpi.node[i], 0, sizeof(acpi.node[i]));
        if (acpi.node[i].parent > i) acpi.node[i].parent = 0;        /* parents come first */
    }
    acpi.count = count;
    for (unsigned i = 0; i < wmi && i < LDRM_ACPI_WMI && p->acpi_wmi; i++)
        if (!p->acpi_wmi(p->ctx, i, &acpi.wmi[acpi.wmi_count])) acpi.wmi_count++;
    for (unsigned f = 0; p->pci_function && f < ARRAY_SIZE(acpi.fn) && !p->pci_function(p->ctx, f, &acpi.fn[f]); f++)
        acpi.pci_count = f + 1;
    acpi.loaded = true;
    /* scan.c acpi_set_pnp_ids: _HID, the _CIDs, then the synthetic
     * LNXVIDEO of a video device (pnp.type.backlight). */
    for (unsigned i = 0; i < count; i++) {
        struct acpi_device *d = &acpi.dev[i];
        const struct linuxdrm_acpi_node *n = &acpi.node[i];
        d->handle = index_handle(i);
        d->index = i;
        d->fwnode.dev = NULL;
        d->has_bus_address = n->flags & LINUXDRM_ACPI_NODE_ADR;
        d->bus_address = n->adr;
        if (!(n->flags & LINUXDRM_ACPI_NODE_DEVICE)) continue;
        add_id(d, n->hid);
        for (unsigned c = 0; c < n->cid_count && n->cid; c++) add_id(d, n->cid[c]);
        acpi.video_caps[i] = acpi_is_video_device(d->handle);
        if (acpi.video_caps[i]) add_id(d, ACPI_VIDEO_HID);
    }
    unsigned bound = 0;
    for (unsigned f = 0; f < acpi.pci_count; f++) {
        int c = companion_of(f, 0);
        if (c >= 0 && !acpi.pci[c]) { acpi.pci[c] = (int)f + 1; bound++; }
    }
    ldrm_record("[linuxdrm] acpi: %u device nodes, %u wmi blocks, %u pci companions", count, acpi.wmi_count, bound);
    return true;
}

struct acpi_device *acpi_fetch_acpi_dev(acpi_handle handle)
{
    if (!acpi_load()) return NULL;
    int i = handle_index(handle);
    return i >= 0 && enumerated((unsigned)i) ? &acpi.dev[i] : NULL;
}

/* scan.c acpi_match_device_ids -> __acpi_match_device (v6.1.100): 0 when
 * the present device has one of the ids, -ENOENT otherwise. */
int acpi_match_device_ids(struct acpi_device *device, const struct acpi_device_id *ids)
{
    if (!device || !(acpi.node[device->index].flags & LINUXDRM_ACPI_NODE_PRESENT)) return -ENOENT;
    for (const struct acpi_device_id *id = ids; id && id->id[0]; id++)
        for (unsigned k = 0; k < device->id_count; k++)
            if (!strcmp((const char *)id->id, device->ids[k])) return 0;
    return -ENOENT;
}

/* scan.c acpi_dev_found: a registered device whose bus id (its first pnp
 * id, acpi_device_hid) is `hid`, present or not. */
bool acpi_dev_found(const char *hid)
{
    if (!hid || !acpi_load()) return false;
    for (unsigned i = 0; i < acpi.count; i++)
        if (enumerated(i) && acpi.dev[i].id_count && !strcmp(acpi.dev[i].ids[0], hid)) return true;
    return false;
}

/* ACPICA nsxfname.c AcpiGetName with ACPI_FULL_PATHNAME (the path the
 * kernel recorded) or ACPI_SINGLE_NAME (its last segment); the buffer is
 * the caller's (Linux callers pass a sized one) or allocated
 * (ACPI_ALLOCATE_BUFFER, ACPI_FREE). */
acpi_status acpi_get_name(acpi_handle handle, u32 name_type, struct acpi_buffer *ret)
{
    int i = acpi_load() ? handle_index(handle) : -1;
    if (i < 0 || !ret || name_type > ACPI_SINGLE_NAME) return AE_BAD_PARAMETER;
    const char *path = acpi.node[i].path ? acpi.node[i].path : "";
    if (name_type == ACPI_SINGLE_NAME) { const char *dot = strrchr(path, '.'); path = dot ? dot + 1 : path; }
    size_t need = strlen(path) + 1;
    if (ret->length == ACPI_ALLOCATE_BUFFER) {
        ret->pointer = kmalloc(need, GFP_KERNEL);
        if (!ret->pointer) return AE_NO_MEMORY;
    } else if (!ret->pointer || ret->length < need) {
        ret->length = need;
        return AE_BUFFER_OVERFLOW;
    }
    memcpy(ret->pointer, path, need);
    ret->length = need;
    return AE_OK;
}

/* scan.c acpi_get_pci_dev: the PCI device bound to the companion (its
 * physical node). A layer device carrying the function's identity, kept
 * for the boot (pci_dev_put drops nothing). */
struct pci_dev *acpi_get_pci_dev(acpi_handle handle)
{
    int i = acpi_load() ? handle_index(handle) : -1;
    if (i < 0 || !enumerated((unsigned)i) || !acpi.pci[i]) return NULL;
    if (!acpi.shell[i]) {
        const struct linuxdrm_pci_function *fn = &acpi.fn[acpi.pci[i] - 1];
        struct { struct pci_dev dev; struct pci_bus bus; } *s = kzalloc(sizeof(*s), GFP_KERNEL);
        if (!s) return NULL;
        s->bus.number = fn->bus;
        s->dev.bus = &s->bus;
        s->dev.devfn = fn->devfn;
        s->dev.vendor = fn->vendor;
        s->dev.device = fn->device;
        s->dev.class = fn->class_code;
        s->dev.hdr_type = fn->bridge ? 1 : 0;
        acpi.shell[i] = &s->dev;
    }
    return acpi.shell[i];
}

/* drivers/pci/search.c pci_get_device (v6.1.100) over the kernel's PCI
 * list, for video_detect.c (its Portege R100 check): the next function
 * after `from` with the ids (PCI_ANY_ID matches any), as a layer device
 * from a small ring (pci_dev_put drops nothing). */
struct ldrm_found_pci { struct pci_dev dev; struct pci_bus bus; unsigned next; };
struct pci_dev *ldrm_acpi_pci_get_device(unsigned int vendor, unsigned int device, struct pci_dev *from)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    static struct ldrm_found_pci found[4];
    static unsigned ring;
    unsigned start = 0;
    if (from) {
        struct ldrm_found_pci *f = container_of(from, struct ldrm_found_pci, dev);
        if (f < found || f >= found + ARRAY_SIZE(found)) return NULL;
        start = f->next;
    }
    struct linuxdrm_pci_function fn;
    for (unsigned f = start; p && p->pci_function && !p->pci_function(p->ctx, f, &fn); f++) {
        if ((vendor != ~0u && fn.vendor != vendor) || (device != ~0u && fn.device != device))
            continue;
        struct ldrm_found_pci *s = &found[ring++ % ARRAY_SIZE(found)];
        memset(s, 0, sizeof(*s));
        s->bus.number = fn.bus;
        s->dev.bus = &s->bus;
        s->dev.devfn = fn.devfn;
        s->dev.vendor = fn.vendor;
        s->dev.device = fn.device;
        s->dev.class = fn.class_code;
        s->next = f + 1;
        return &s->dev;
    }
    return NULL;
}

/* PCI companions: the acpi_device of PCI function bus:devfn
 * (ACPI_COMPANION of its struct device), NULL without one. */
struct acpi_device *ldrm_acpi_pci_companion(unsigned bus, unsigned devfn)
{
    if (!acpi_load()) return NULL;
    for (unsigned i = 0; i < acpi.count; i++) {
        if (!acpi.pci[i]) continue;
        const struct linuxdrm_pci_function *fn = &acpi.fn[acpi.pci[i] - 1];
        if (fn->bus == bus && fn->devfn == devfn) return &acpi.dev[i];
    }
    return NULL;
}

struct acpi_device *acpi_find_child_device(struct acpi_device *parent, u64 address, bool check_children)
{
    if (!parent || !acpi_load()) return NULL;
    int c = find_child((int)parent->index, address, check_children, true);
    return c >= 0 ? &acpi.dev[c] : NULL;
}

struct fwnode_handle *acpi_fwnode_handle(struct acpi_device *adev) { return adev ? &adev->fwnode : NULL; }

/* property.c acpi_get_next_subnode (v6.1.100) through
 * device_get_next_child_node: the companion's child devices in namespace
 * order, then its _DSD data subnodes (the kernel's nodes carry no _DSD:
 * none, which is what a firmware of these machines' age has). */
struct fwnode_handle *ldrm_acpi_next_child_node(struct acpi_device *parent, struct fwnode_handle *child)
{
    if (!parent || !acpi_load()) return NULL;
    unsigned from = 0;
    if (child) {
        struct acpi_device *c = container_of(child, struct acpi_device, fwnode);
        if (c < acpi.dev || c >= acpi.dev + acpi.count) return NULL;
        from = c->index + 1;
    }
    for (unsigned i = from; i < acpi.count; i++)
        if (is_child(i, (int)parent->index) && enumerated(i)) return &acpi.dev[i].fwnode;
    return NULL;
}

/* drivers/acpi/osi.c acpi_osi_is_win8 (the kernel's ACPICA _OSI data). */
bool acpi_osi_is_win8(void)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    return p && p->acpi_video && (p->acpi_video(p->ctx) & LINUXDRM_ACPI_OSI_WIN8);
}

/* drivers/acpi/utils.c 983: the acpi_backlight= parameter; CiukiOS has no
 * kernel command line for it (empty: no override). */
char acpi_video_backlight_string[16];

/* ---- evaluation ---------------------------------------------------------------- *
 * ACPICA AcpiEvaluateObject on a device node (pathname: a method of that
 * node, four characters), arguments and result in ACPICA's external
 * object layout. The argument block is copied flat (objects, package
 * elements, string and buffer bytes) for the kernel's worker; the result
 * is the worker's ACPI_ALLOCATE_BUFFER answer, relocated. */
#define LDRM_ACPI_BLOCK 1024u
#define LDRM_ACPI_RESULT 4096u
static void ldrm_acpi_relocate(void *obj, uintptr_t from, size_t bytes);
static size_t flat_copy(u8 *block, size_t used, const union acpi_object *in, union acpi_object *out, unsigned depth,
                        bool *ok)
{
    *out = *in;
    switch (in->type) {
    case ACPI_TYPE_STRING: {
        /* ACPICA utcopy.c AcpiUtCopyEsimpleToIsimple: `length` bytes, then
         * the terminating NUL it adds (the caller's need not have one) */
        size_t n = in->string.length;
        if ((n && !in->string.pointer) || used + n + 1 > LDRM_ACPI_BLOCK) { *ok = false; return used; }
        if (n) memcpy(block + used, in->string.pointer, n);
        block[used + n] = 0;
        out->string.pointer = (char *)(block + used);
        return used + n + 1;
    }
    case ACPI_TYPE_BUFFER: {
        size_t n = in->buffer.length;
        if (!n) { out->buffer.pointer = NULL; return used; }
        if (!in->buffer.pointer || used + n > LDRM_ACPI_BLOCK) { *ok = false; return used; }
        memcpy(block + used, in->buffer.pointer, n);
        out->buffer.pointer = block + used;
        return used + n;
    }
    case ACPI_TYPE_PACKAGE: {
        if (depth || in->package.count > 64) { *ok = false; return used; }
        size_t bytes = (size_t)in->package.count * sizeof(union acpi_object);
        used = (used + 7u) & ~(size_t)7u;
        if (used + bytes > LDRM_ACPI_BLOCK) { *ok = false; return used; }
        union acpi_object *e = (union acpi_object *)(block + used);
        out->package.elements = in->package.count ? e : NULL;
        used += bytes;
        for (u32 k = 0; k < in->package.count && *ok; k++)
            used = flat_copy(block, used, &in->package.elements[k], &e[k], depth + 1, ok);
        return used;
    }
    case ACPI_TYPE_INTEGER: return used;
    default: *ok = false; return used;
    }
}

acpi_status acpi_evaluate_object(acpi_handle handle, acpi_string pathname, struct acpi_object_list *args,
                                 struct acpi_buffer *ret)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    int i = acpi_load() ? handle_index(handle) : -1;
    if (i < 0 || !pathname || strlen(pathname) != 4 || (args && args->count > 4) || (args && args->count && !args->pointer))
        return AE_BAD_PARAMETER;
    for (unsigned m = 0; m < ARRAY_SIZE(acpi_methods); m++)
        if (!strcmp(pathname, acpi_methods[m]) && !(acpi.node[i].methods & (1u << m))) return AE_NOT_FOUND;
    if (!p || !p->acpi_evaluate) return AE_NOT_EXIST;
    _Alignas(8) static u8 block[LDRM_ACPI_BLOCK];
    _Alignas(8) static u8 result[LDRM_ACPI_RESULT];
    static DEFINE_MUTEX(eval_lock);       /* the two buffers; the kernel serves one request at a time */
    mutex_lock(&eval_lock);
    unsigned n = args ? args->count : 0;
    size_t used = (size_t)n * sizeof(union acpi_object);
    bool ok = true;
    for (unsigned k = 0; k < n && ok; k++)
        used = flat_copy(block, used, &args->pointer[k], (union acpi_object *)block + k, 0, &ok);
    acpi_status status = AE_BAD_PARAMETER;
    if (ok) {
        size_t got = 0;
        u32 st = 0;
        int e = p->acpi_evaluate(p->ctx, (unsigned)i, pathname, block, used, n, sizeof(union acpi_object), result,
                                 sizeof(result), &got, &st);
        if (e == -ENOSPC) status = AE_BUFFER_OVERFLOW;
        else if (e == -ETIMEDOUT || e == -EBUSY) status = 0x0011u;   /* AE_TIME */
        else if (e) status = AE_NOT_EXIST;
        else if (st) status = st;
        else if (!ret) status = AE_OK;
        else if (!got) {   /* no return object: ACPICA sets the length to 0 */
            if (ret->length == ACPI_ALLOCATE_BUFFER) ret->pointer = NULL;
            ret->length = 0;
            status = AE_OK;
        }
        else {
            /* the answer is relocated to `result`: move it to the caller's
             * buffer (ACPI_ALLOCATE_BUFFER: allocated, ACPI_FREE) */
            void *dst = ret->length == ACPI_ALLOCATE_BUFFER ? kmalloc(got, GFP_KERNEL) :
                        (ret->pointer && ret->length >= got ? ret->pointer : NULL);
            if (!dst) status = ret->length == ACPI_ALLOCATE_BUFFER ? AE_NO_MEMORY : AE_BUFFER_OVERFLOW;
            else {
                memcpy(dst, result, got);
                ldrm_acpi_relocate(dst, (uintptr_t)result, got);
                ret->pointer = dst;
                status = AE_OK;
            }
            ret->length = got;
        }
        if (e && e != -ENOSPC)
            ldrm_record("[linuxdrm] acpi %s.%s: not evaluated (%d)", acpi.node[i].path ? acpi.node[i].path : "?",
                        pathname, e);
    }
    mutex_unlock(&eval_lock);
    return status;
}
/* An ACPICA external object copied from `from` to `obj` (`bytes` long):
 * every pointer inside it moved by the copy's distance, after checking it
 * stays inside the copy (the kernel checked the same of its answer). */
static bool relocate_object(union acpi_object *o, uintptr_t from, uintptr_t to, size_t bytes, unsigned depth)
{
#define LDRM_INSIDE(ptr, n) ((uintptr_t)(ptr) >= from && (uintptr_t)(ptr) - from <= bytes && (n) <= bytes - ((uintptr_t)(ptr) - from))
    switch (o->type) {
    case ACPI_TYPE_STRING:
        if (!o->string.pointer) return true;
        if (!LDRM_INSIDE(o->string.pointer, (size_t)o->string.length + 1)) return false;
        o->string.pointer = (char *)((uintptr_t)o->string.pointer - from + to);
        return true;
    case ACPI_TYPE_BUFFER:
        if (!o->buffer.pointer) return true;
        if (!LDRM_INSIDE(o->buffer.pointer, o->buffer.length)) return false;
        o->buffer.pointer = (u8 *)((uintptr_t)o->buffer.pointer - from + to);
        return true;
    case ACPI_TYPE_PACKAGE: {
        if (depth > 8) return false;
        if (!o->package.elements) return !o->package.count;
        if (!LDRM_INSIDE(o->package.elements, (size_t)o->package.count * sizeof(union acpi_object))) return false;
        union acpi_object *e = (union acpi_object *)((uintptr_t)o->package.elements - from + to);
        for (u32 k = 0; k < o->package.count; k++) if (!relocate_object(&e[k], from, to, bytes, depth + 1)) return false;
        o->package.elements = e;
        return true;
    }
    default: return true;
    }
#undef LDRM_INSIDE
}
static void ldrm_acpi_relocate(void *obj, uintptr_t from, size_t bytes)
{
    if (!relocate_object(obj, from, (uintptr_t)obj, bytes, 0)) {
        /* the kernel checked its answer: a copy that does not relocate is a layer fault */
        WARN_ONCE(1, "acpi result does not relocate");
        ((union acpi_object *)obj)->type = ACPI_TYPE_ANY;
    }
}

/* drivers/acpi/utils.c acpi_evaluate_dsm (v6.1.100 689-722). */
union acpi_object *acpi_evaluate_dsm(acpi_handle handle, const guid_t *guid, u64 rev, u64 func, union acpi_object *argv4)
{
    acpi_status ret;
    struct acpi_buffer buf = {ACPI_ALLOCATE_BUFFER, NULL};
    union acpi_object params[4];
    struct acpi_object_list input = { .count = 4, .pointer = params };

    params[0].type = ACPI_TYPE_BUFFER;
    params[0].buffer.length = 16;
    params[0].buffer.pointer = (u8 *)guid;
    params[1].type = ACPI_TYPE_INTEGER;
    params[1].integer.value = rev;
    params[2].type = ACPI_TYPE_INTEGER;
    params[2].integer.value = func;
    if (argv4) {
        params[3] = *argv4;
    } else {
        params[3].type = ACPI_TYPE_PACKAGE;
        params[3].package.count = 0;
        params[3].package.elements = NULL;
    }

    ret = acpi_evaluate_object(handle, "_DSM", &input, &buf);
    if (ACPI_SUCCESS(ret))
        return (union acpi_object *)buf.pointer;

    if (ret != AE_NOT_FOUND) {
        int i = handle_index(handle);
        ldrm_record("[linuxdrm] acpi %s: failed to evaluate _DSM %02x%02x%02x%02x (0x%x)",
                    i >= 0 && acpi.node[i].path ? acpi.node[i].path : "?", guid->b[3], guid->b[2], guid->b[1],
                    guid->b[0], (unsigned)ret);
    }
    return NULL;
}

/* drivers/acpi/utils.c acpi_check_dsm (v6.1.100 742-768). */
bool acpi_check_dsm(acpi_handle handle, const guid_t *guid, u64 rev, u64 funcs)
{
    int i;
    u64 mask = 0;
    union acpi_object *obj;

    if (funcs == 0)
        return false;

    obj = acpi_evaluate_dsm(handle, guid, rev, 0, NULL);
    if (!obj)
        return false;

    /* For compatibility, old BIOSes may return an integer */
    if (obj->type == ACPI_TYPE_INTEGER)
        mask = obj->integer.value;
    else if (obj->type == ACPI_TYPE_BUFFER)
        for (i = 0; i < (int)obj->buffer.length && i < 8; i++)
            mask |= (((u64)obj->buffer.pointer[i]) << (i * 8));
    ACPI_FREE(obj);

    /* Bit 0 indicates whether there's support for any functions other than
     * function 0 for the specified GUID and revision. */
    if ((mask & 0x1) && (mask & funcs) == funcs)
        return true;

    return false;
}

/* lib/uuid.c guid_parse (uuid_is_valid, __uuid_parse with guid_index). */
static int ldrm_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)(c | 0x20);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}
static int ldrm_guid_parse(const char *uuid, u8 b[16])
{
    static const u8 si[16] = {0, 2, 4, 6, 9, 11, 14, 16, 19, 21, 24, 26, 28, 30, 32, 34};
    static const u8 gi[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    for (unsigned i = 0; i < 36; i++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (uuid[i] != '-') return -EINVAL; }
        else if (ldrm_hex(uuid[i]) < 0) return -EINVAL;
    }
    for (unsigned i = 0; i < 16; i++) b[gi[i]] = (u8)(ldrm_hex(uuid[si[i]]) << 4 | ldrm_hex(uuid[si[i] + 1]));
    return 0;
}

/* drivers/platform/x86/wmi.c (v6.1.100) wmi_evaluate_method: find_guid
 * over the WMI blocks of the present PNP0C14 devices (the kernel parsed
 * their _WDG: parse_wdg), then wmidev_evaluate_method: method WM<object
 * id> of that device with the instance, the method id and the input as
 * a buffer (a string when the block says ACPI_WMI_STRING). */
#define LDRM_WMI_METHOD 0x2u   /* ACPI_WMI_METHOD */
#define LDRM_WMI_STRING 0x4u   /* ACPI_WMI_STRING */
acpi_status wmi_evaluate_method(const char *guid_string, u8 instance, u32 method_id, const struct acpi_buffer *in,
                                struct acpi_buffer *out)
{
    u8 guid[16];
    if (!guid_string || ldrm_guid_parse(guid_string, guid)) return AE_BAD_PARAMETER;   /* find_guid */
    if (!acpi_load()) return AE_NOT_FOUND;
    const struct linuxdrm_acpi_wmi *block = NULL;
    for (unsigned k = 0; k < acpi.wmi_count; k++) {
        const struct linuxdrm_acpi_wmi *b = &acpi.wmi[k];
        if (b->node >= acpi.count || !enumerated(b->node) || !(acpi.node[b->node].flags & LINUXDRM_ACPI_NODE_PRESENT))
            continue;
        if (!memcmp(b->guid, guid, 16)) { block = b; break; }
    }
    if (!block) return AE_NOT_FOUND;
    if (!(block->flags & LDRM_WMI_METHOD)) return 0x001Cu;   /* AE_BAD_DATA */
    if (block->instance_count <= instance) return AE_BAD_PARAMETER;
    union acpi_object params[3];
    struct acpi_object_list input = { .count = 2, .pointer = params };
    params[0].type = ACPI_TYPE_INTEGER;
    params[0].integer.value = instance;
    params[1].type = ACPI_TYPE_INTEGER;
    params[1].integer.value = method_id;
    if (in) {
        input.count = 3;
        params[2].type = (block->flags & LDRM_WMI_STRING) ? ACPI_TYPE_STRING : ACPI_TYPE_BUFFER;
        params[2].buffer.length = in->length;
        params[2].buffer.pointer = in->pointer;
    }
    char method[5] = {'W', 'M', block->object_id[0], block->object_id[1], 0};
    return acpi_evaluate_object(index_handle(block->node), method, &input, out);
}

/* ---- memremap ------------------------------------------------------------------ */
#define LDRM_FIRMWARE_MAPS 8u
static struct { void *addr; size_t bytes; } firmware_maps[LDRM_FIRMWARE_MAPS];

/* Inside one of the owner's BARs or the aperture: ldrm_ioremap's ranges,
 * of ldrm_ioremap's device (mem.c owner_device: the one being bound, else
 * the bound one). */
static bool owner_range(resource_size_t addr, size_t size)
{
    const struct linuxdrm_device *d = ldrm.binding ? ldrm.binding : ldrm.bound;
    if (!d) return false;
    if (ldrm_agp_aperture(addr, size)) return true;
    for (unsigned b = 0; b < 6; b++)
        if (d->owner.bar_bytes[b] && addr >= d->owner.bar[b] &&
            (u64)addr + size <= (u64)d->owner.bar[b] + d->owner.bar_bytes[b]) return true;
    return false;
}

static void *firmware_remap(resource_size_t addr, size_t size)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    if (!p || !p->firmware_map || !p->firmware_unmap) return NULL;
    unsigned slot = LDRM_FIRMWARE_MAPS;
    for (unsigned i = 0; i < LDRM_FIRMWARE_MAPS; i++) if (!firmware_maps[i].addr) { slot = i; break; }
    if (slot == LDRM_FIRMWARE_MAPS) {
        ldrm_record("[linuxdrm] memremap 0x%llx+0x%lx refused: every firmware mapping is in use",
                    (unsigned long long)addr, (unsigned long)size);
        return NULL;
    }
    void *v = p->firmware_map(p->ctx, addr, size);
    if (!v) {
        ldrm_record("[linuxdrm] memremap 0x%llx+0x%lx refused: not firmware memory", (unsigned long long)addr,
                    (unsigned long)size);
        return NULL;
    }
    firmware_maps[slot].addr = v;
    firmware_maps[slot].bytes = size;
    return v;
}

/* Upstream's order (iomem.c 108-139): WB, then WT, then WC, the first
 * that maps. WB outside the owner's ranges is the firmware's memory. WB
 * of device memory: the platform never maps it write-back (linuxdrm.h
 * ioremap: a cached request is refused), so a cached attempt is made only
 * when WB is the one type asked for (an owner that maps the BAR whole
 * answers with its view, as before this file); with other types also
 * asked for (TTM's ttm_cached I/O: WB | WT | WC) they follow directly,
 * which is where upstream's chain ends when arch_memremap_wb cannot map. */
void *ldrm_memremap(resource_size_t addr, size_t size, unsigned long flags)
{
    void *v = NULL;
    if (!flags || !size || (u64)addr + size < (u64)addr) return NULL;
    if (flags & MEMREMAP_WB) {
        if (!owner_range(addr, size)) v = firmware_remap(addr, size);
        else if (flags == MEMREMAP_WB) v = (void *)ldrm_ioremap(addr, size, LINUXDRM_CACHING_CACHED);
    }
    if (!v && (flags & MEMREMAP_WT)) v = (void *)ldrm_ioremap(addr, size, LINUXDRM_CACHING_UC);
    if (!v && (flags & MEMREMAP_WC)) v = (void *)ldrm_ioremap(addr, size, LINUXDRM_CACHING_WC);
    return v;
}

void ldrm_memunmap(void *addr)
{
    if (!addr) return;
    for (unsigned i = 0; i < LDRM_FIRMWARE_MAPS; i++) {
        if (firmware_maps[i].addr != addr) continue;
        const struct linuxdrm_platform *p = ldrm.platform;
        if (p && p->firmware_unmap) p->firmware_unmap(p->ctx, addr, firmware_maps[i].bytes);
        firmware_maps[i].addr = NULL;
        firmware_maps[i].bytes = 0;
        return;
    }
    ldrm_iounmap(addr);
}

/* A module's firmware mappings and notifiers outlive no binding: the
 * unbind (and a failed probe) gives back what the module left, with a
 * record, and drops the events no notifier will take (the consumer's side
 * of the queue; an event the ACPI worker was queueing as the subscribers
 * went to 0 may stay, for the next binding's notifiers or none). The ACPI
 * devices stay for the boot, as Linux's, and so does video_detect.c's
 * cached decision. */
void ldrm_acpi_release(void)
{
    for (unsigned i = 0; i < LDRM_FIRMWARE_MAPS; i++)
        if (firmware_maps[i].addr) {
            ldrm_record("[linuxdrm] memremap 0x%lx bytes left mapped by the module: given back",
                        (unsigned long)firmware_maps[i].bytes);
            ldrm_memunmap(firmware_maps[i].addr);
        }
    if (acpi_chain_head) ldrm_record("[linuxdrm] acpi notifier left registered by the module: removed");
    acpi_chain_head = NULL;
    __atomic_store_n(&acpi_subscribers, 0, __ATOMIC_RELEASE);
    unsigned head = __atomic_load_n(&acpi_queue.head, __ATOMIC_ACQUIRE);
    unsigned tail = __atomic_load_n(&acpi_queue.tail, __ATOMIC_RELAXED);
    if (head != tail) {
        __atomic_add_fetch(&acpi_queue.dropped, head - tail, __ATOMIC_RELAXED);
        __atomic_store_n(&acpi_queue.tail, head, __ATOMIC_RELEASE);
    }
}

void ldrm_acpi_stats(unsigned *queued, unsigned *delivered, unsigned *dropped, unsigned *vetoed)
{
    *queued = __atomic_load_n(&acpi_queue.queued, __ATOMIC_RELAXED);
    *delivered = acpi_queue.delivered;
    *dropped = __atomic_load_n(&acpi_queue.dropped, __ATOMIC_RELAXED);
    *vetoed = acpi_queue.vetoed;
}
