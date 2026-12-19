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
 *  - drivers/acpi/video_detect.c 814-874 __acpi_video_get_backlight_type:
 *    the kernel parameter (CiukiOS has no acpi_backlight= option), the DMI
 *    quirk table (video_detect_dmi_table: not ported in the kernel's ACPI
 *    video), nvidia-wmi-ec and apple-gmux (no such drivers) are absent, so
 *    the answer is upstream's autodetection: ACPI video when the firmware
 *    has a backlight-capable video output and native is not preferred
 *    (Windows 8 firmware with a native driver), native once a native
 *    driver asked (native_available), vendor otherwise.
 *  - kernel/iomem.c memremap/memunmap (71-160): see ciuki_linuxdrm.h. */
#include "port.h"

/* include/acpi/video.h 45-53 (the values ldrm_acpi_video_get_backlight_type
 * answers; the modules have the enum from their acpi/video.h). */
enum { LDRM_BACKLIGHT_VIDEO = 1, LDRM_BACKLIGHT_VENDOR = 2, LDRM_BACKLIGHT_NATIVE = 3 };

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

/* ---- include/acpi/video.h: the backlight type -------------------------------- */
static bool native_available;
int ldrm_acpi_video_get_backlight_type(bool native, bool *auto_detect)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    unsigned facts = p && p->acpi_video ? p->acpi_video(p->ctx) : 0;
    if (native) native_available = true;
    /* No kernel parameter, no DMI quirk entry (header): autodetection. */
    if (auto_detect) *auto_detect = true;
    /* prefer_native_over_acpi_video (805-808): acpi_osi_is_win8() (no
     * ChromeOS EC on these machines). */
    if ((facts & LINUXDRM_ACPI_VIDEO_BACKLIGHT) && !(native_available && (facts & LINUXDRM_ACPI_OSI_WIN8)))
        return LDRM_BACKLIGHT_VIDEO;
    if (native_available) return LDRM_BACKLIGHT_NATIVE;
    return LDRM_BACKLIGHT_VENDOR;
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
 * went to 0 may stay, for the next binding's notifiers or none).
 * native_available stays, as video_detect.c's static does. */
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
