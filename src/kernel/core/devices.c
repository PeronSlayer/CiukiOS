#include "../../shared/device_text.h"
#include <ciuki/boot_buffers.h>
#include <ciuki/system_settings.h>
/* Read-only inventory. Sources and invariants: docs/design/device-manager.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/cpuid_cache.h>
#include <ciuki/devices.h>
#include <ciuki/kpages.h>
#include <ciuki/registry.h>
#include <ciuki/init.h>
#include <ciuki/ata.h>
#include <ciuki/i8042.h>
#include <ciuki/fbdev.h>
#include <ciuki/display_driver.h>
#include <ciuki/ac97.h>
#include <ciuki/audio_backend.h>
#include <ciuki/net.h>
#include <ciuki/usb.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/com.h>
#include <ciuki/joystick.h>
#pragma weak gameport_inventory
#pragma weak com_snapshot
#pragma weak com_owner_snapshot
#include <ciuki/lpt.h>
#pragma weak lpt_snapshot
#include <ciuki/firmware.h>
#include <ciuki/thinkpad_ec.h>
#pragma weak thinkpad_ec_smbios_snapshot
#include <ciuki/bootlog.h>
#include <ciuki/selftest.h>
#include <ciuki/ledger.h>
#include <ciuki/pager.h>
#include <ciuki/mm.h>
#include <ciuki/display.h>
#include <ciuki/kmod.h>
#include <ciuki/kmod_request.h>
/* fx-kmod K1: the catalogue reads the module manifest and status; a harness
 * that links devices.c without the loader lists the built-in drivers only. */
#pragma weak kmod_manifest
#pragma weak kmod_module_status
#pragma weak kmod_generation
#pragma weak kmod_reason_name
#pragma weak kmod_request_completions
#pragma weak kmod_binding_of
#pragma weak kmod_binding_provider
#pragma weak kmod_binding_state
#pragma weak ledger_snapshot
#pragma weak ledger_commit_headroom
#pragma weak pager_growable_pages
#pragma weak display_fullscreen_active
#pragma weak display_present_active
#pragma weak grants_console_snapshot
#pragma weak bootlog_report_snapshot
#pragma weak firmware_inventory_page
#include "../drivers/floppy.h"
#pragma weak floppy_inventory
#ifndef CIUKI_BUILD_ID
#define CIUKI_BUILD_ID "unknown"
#endif
#ifndef CIUKI_BUILD_NUMBER
#define CIUKI_BUILD_NUMBER 0   /* fx-aboutui: scripts/build_kernel.py passes the commit count of the source */
#endif

/* Like proc_list: UP, non-preemptible kernel, no waits between fill and copy.
 * Keeping these out of the 16 KiB task stack also avoids heap size limits. */
bool selftest_device_state(char *, size_t, uint32_t *) __attribute__((weak));
static struct devices_buffers {
    struct registry_inventory_copy registry;
    struct ciuki_firmware_page firmware;
    struct ciuki_hardware_info hardware;
} *devices_storage;
#define device_inventory (devices_storage->registry)
#define firmware_buffer (devices_storage->firmware)
#define hardware_buffer (devices_storage->hardware)
int devices_buffers_reserve(void)
{
    if (devices_storage) return 0;
    devices_storage=kpages_alloc(sizeof(*devices_storage));
    return devices_storage ? 0 : -ENOMEM;
}
/* fx-bootmap: the device-query snapshot (about 38 KB) is a NORMAL page run
 * taken by the first query (a syscall, task context) and kept; never image
 * storage in the 16 MiB boot map. */
static struct ciuki_devices_info *query_buffer;
static struct ciuki_driver_catalog *catalog_buffer;   /* fx-kmod K1: about 21 KB, taken by the first catalogue query */
/* fx-kmod K2 (directive "Disable/driver override for every bus as Windows 98
 * does"): the Device Manager control request (call 106, kmod_request.c)
 * accepts any device Device Manager lists, on any bus, as Windows 98's
 * "Disable in this hardware profile" applies to every device listed under
 * its hardware type (Resource Kit wrkc24_3.htm, "To enable or disable
 * hardware in a hardware profile"; Windows 95 DDK CM_Disable_DevNode works on
 * any devnode, whatever enumerator created it). 0 and *bus (CIUKI_BUS_*) when
 * the id is listed now; -ENODEV when no listed device has the id. Even
 * boot-critical devices may be disabled, after the UI warning. Task
 * context (a system call): the snapshot is formatted in the query buffer
 * with no wait between the fill and the search, like devices_query. */
static bool profile_governed(const struct ciuki_device_record *entry);
int devices_control_target(uint32_t id, unsigned *bus)
{
    if (!devices_storage) return -ENOMEM;
    if (!query_buffer && !(query_buffer = kpages_alloc(sizeof(*query_buffer)))) return -ENOMEM;
    devices_snapshot(query_buffer);
    for (unsigned i = 0; i < query_buffer->count && i < ARRAY_SIZE(query_buffer->devices); i++) {
        const struct ciuki_device_record *entry = &query_buffer->devices[i];
        if (entry->id != id) continue;
        if (bus) *bus = entry->bus_type;
        return 0;
    }
    return -ENODEV;
}
extern bool storage_readonly_info(unsigned, char *, unsigned) __attribute__((weak));
/* f9-01: Setup mode (core/setup_mode.c); absent in standalone harnesses. */
extern bool setup_mode(void) __attribute__((weak));

static void string(char *out, unsigned size, const char *in)
{
    unsigned i = 0;
    if (in) for (; i + 1 < size && in[i]; i++) out[i] = in[i];
    out[i] = 0;
}
/* fx-sshchk: the boot options as one display line. The loader's copy may
 * end with the option file's line break; the diagnostic record (SYSTEMINFO,
 * ciuki-status boot_options=, the Control Panel) printed it, and the
 * appended " hwprofile=" started a new line. Control bytes become spaces,
 * runs of spaces one, no trailing space. The kernel's options are untouched. */
static void one_line(char *out, unsigned size, const char *in)
{
    unsigned w = 0; bool space = true;
    if (in) for (unsigned r = 0; in[r] && w + 1 < size; r++) {
        char c = in[r];
        if ((unsigned char)c < 0x20 || c == 0x7f) c = ' ';
        if (c == ' ') { if (space) continue; space = true; } else space = false;
        out[w++] = c;
    }
    while (w && out[w - 1] == ' ') w--;
    out[w] = 0;
}
static bool equal(const char *a, const char *b)
{ return a && b && !strncmp(a, b, strlen(b) + 1); }
/* f9-01: "Setup mode; writes=<n>" for the zero-write assertion on request. */
static const char *setup_writes(char out[48], uint64_t value)
{
    static const char prefix[] = "Setup mode; writes=";
    char digits[21]; unsigned n = 0;
    do { digits[n++] = (char)('0' + value % 10); value /= 10; } while (value);
    memcpy(out, prefix, sizeof(prefix) - 1);
    unsigned at = sizeof(prefix) - 1;
    while (n) out[at++] = digits[--n];
    out[at] = 0;
    return out;
}
static struct ciuki_device_record *append(struct ciuki_devices_info *out, unsigned id,
                                         unsigned class_id, unsigned bus, const char *name,
                                         const char *driver, unsigned state, const char *reason)
{
    if (out->count == CIUKI_DEVICES_MAX) { out->flags |= CIUKI_DEVICES_TRUNCATED; return 0; }
    struct ciuki_device_record *d = &out->devices[out->count++];
    d->id = id; d->class_id = class_id; d->bus_type = bus; d->state = state;
    string(d->name, sizeof(d->name), name); string(d->driver, sizeof(d->driver), driver);
    string(d->reason, sizeof(d->reason), reason);
    return d;
}
static void resource(struct ciuki_device_record *d, unsigned type, uint64_t start, uint64_t end, unsigned flags)
{
    if (!d) return;
    for (unsigned k = 0; k < d->resource_count; k++) {
        struct ciuki_device_resource *r = &d->resources[k];
        if (r->type == type && r->start == start) {
            if (!(flags & CIUKI_RESOURCE_UNKNOWN_SIZE)) *r = (struct ciuki_device_resource){type, flags, start, end};
            return;
        }
    }
    if (d->resource_count == CIUKI_DEVICE_RESOURCES) { d->flags |= CIUKI_DEVICES_TRUNCATED; return; }
    d->resources[d->resource_count++] = (struct ciuki_device_resource){type, flags, start, end};
}
static void owner_resources(struct ciuki_device_record *d, const char *owner)
{
    if (!d) return;
    for (unsigned k = 0; k < device_inventory.resource_count; k++) {
        const struct resource *r = &device_inventory.resources[k];
        if (r->state == RS_RELEASED || !equal(r->owner, owner)) continue;
        resource(d, r->type, r->start, r->end, 0);
        if (r->generation > d->generation) d->generation = r->generation;
        if (r->state == RS_QUARANTINED) {
            d->state = CIUKI_DEVICE_QUARANTINED;
            string(d->reason, sizeof(d->reason), "Resource lease quarantined; retained until reboot.");
        }
    }
}
static void joystick_devices(struct ciuki_devices_info *out)
{
    if (!gameport_inventory) return;
    for (unsigned i=0;i<4;i++) {
        uint16_t base; const struct pci_func *pci; bool ready; const char *reason;
        if (!gameport_inventory(i,&base,&pci,&ready,&reason)) continue;
        char name[64]; ksnprintf(name,sizeof(name),"Analog game port %04X (joystick)",base);
        struct ciuki_device_record *d=append(out,0x72000+i,CIUKI_DEVICE_PORT,
            pci ? CIUKI_BUS_PCI : CIUKI_BUS_LEGACY,name,"gameport",
            ready ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT,reason);
        resource(d,CIUKI_RESOURCE_IO,base,base+1,0);
        if (d && pci) { d->vendor=pci->vendor; d->device=pci->device;
            d->bus=pci->bus; d->slot=pci->dev; d->function=pci->fn; }
    }
}
static bool com_devices(struct ciuki_devices_info *out)
{
    if (!com_snapshot) return false;
    bool logger=false;
    static const char *const chips[]={"unprobed", "8250", "16450", "16550", "16550A", "16650", "16750"};
    for (unsigned i=0;i<CIUKI_COM_MAX;i++) {
        struct ciuki_com_status s; const char *reason;
        if (!com_snapshot(i,&s,&reason)) continue;
        logger|=!!(s.flags&CIUKI_COM_LOGGER);
        char name[64];
        ksnprintf(name,sizeof(name),"COM%u %s (%u-byte capacity)%s",s.number,
            s.chip<ARRAY_SIZE(chips) ? chips[s.chip] : "unknown",s.fifo_depth,
            s.flags&CIUKI_COM_LOGGER ? " kernel log" : "");
        struct ciuki_device_record *d=append(out,0x70000+i,CIUKI_DEVICE_PORT,
            s.origin==CIUKI_COM_PCI ? CIUKI_BUS_PCI : s.origin==CIUKI_COM_PCCARD ? CIUKI_BUS_PCMCIA : CIUKI_BUS_LEGACY,name,"uart",
            s.flags&CIUKI_COM_QUARANTINED ? CIUKI_DEVICE_QUARANTINED :
            s.flags&(CIUKI_COM_READY|CIUKI_COM_LOGGER) ? CIUKI_DEVICE_READY : CIUKI_DEVICE_FIRMWARE_FIRST,reason);
        resource(d,RES_PORT,s.base,s.base+8,0);
        if (s.irq && s.irq<16) resource(d,RES_IRQ,s.irq,s.irq+1,0);
        if (d) {
            d->generation=s.generation;
            struct ciuki_com_owner owner;
            if (com_owner_snapshot && com_owner_snapshot(i,&owner) && owner.kind) {
                const char *label=owner.kind==CIUKI_COM_OWNER_VM ? "DOS VM" :
                    owner.kind==CIUKI_COM_OWNER_MOUSE ? "Serial mouse" :
                    owner.kind==CIUKI_COM_OWNER_ENUMERATOR ? "Serial PnP enumerator" :
                    owner.kind==CIUKI_COM_OWNER_LOGGER ? "Kernel logger" : "Native application";
                ksnprintf(d->reason,sizeof(d->reason),"Owner: %s id=%u lease=%u%s",label,owner.id,owner.generation,
                    s.flags&CIUKI_COM_QUARANTINED ? "; quarantined" : "");
            } else if (s.flags&CIUKI_COM_OPEN) string(d->reason,sizeof(d->reason),"Exclusive native COM file description owns this port.");
        }
    }
    return logger;
}
static void lpt_devices(struct ciuki_devices_info *out)
{
    if (!lpt_snapshot) return;
    for (unsigned i=0;i<CIUKI_LPT_MAX;i++) {
        struct ciuki_lpt_status s; const char *reason;
        if (!lpt_snapshot(i,&s,&reason)) continue;
        char name[24]; ksnprintf(name,sizeof(name),"LPT%u",i+1);
        struct ciuki_device_record *d=append(out,0x71000+i,CIUKI_DEVICE_PORT,
            s.origin==CIUKI_LPT_PCI ? CIUKI_BUS_PCI : CIUKI_BUS_LEGACY,name,"lpt",
            s.flags&CIUKI_LPT_QUARANTINED ? CIUKI_DEVICE_QUARANTINED :
            s.flags&CIUKI_LPT_READY ? CIUKI_DEVICE_READY : CIUKI_DEVICE_FIRMWARE_FIRST,reason);
        resource(d,RES_PORT,s.base,s.base+3,CIUKI_RESOURCE_UNKNOWN_SIZE);
        if (s.base_hi) resource(d,RES_PORT,s.base_hi,s.base_hi+3,0);
        char owner[8]; ksnprintf(owner,sizeof(owner),"lpt%u",i+1);
        owner_resources(d,owner);
        if (d) {
            d->generation=s.generation;
            if ((s.flags&CIUKI_LPT_OPEN) && !(s.flags&CIUKI_LPT_QUARANTINED)) ksnprintf(d->reason,sizeof(d->reason),
                "Exclusive %s lease; modes=%x owner=%u:%u.",s.flags&CIUKI_LPT_RAW ? "VM raw" :
                s.flags&CIUKI_LPT_VM ? "VM printer" : "native",s.capabilities,s.owner_id,s.owner_generation);
        }
    }
}
static void activation(struct ciuki_device_record *d, const char *name)
{
    if (!d) return;
    for (unsigned i = 0; i < drivers_activation_count(); i++) {
        const struct activation_entry *e = drivers_activation_get(i);
        if (e && e->kind == ACTIVATION_DEVICE && equal(e->device, name)) {
            d->activation_seq = e->seq;
            string(d->reason, sizeof(d->reason), e->reason);
            break;
        }
    }
}
static unsigned pci_class(const struct pci_func *p)
{
    if (p->class_code == 6 && p->subclass == 7) return CIUKI_DEVICE_PCMCIA;   /* fx-cardbus: Windows 98's "PCMCIA socket" */
    if (p->class_code == 3) return CIUKI_DEVICE_DISPLAY;
    if (p->class_code == 2) return CIUKI_DEVICE_NETWORK;
    if (p->class_code == 4) return CIUKI_DEVICE_SOUND;
    if (p->class_code == 7) return CIUKI_DEVICE_PORT;
    return CIUKI_DEVICE_SYSTEM;
}
static void cpu_info(struct ciuki_devices_info *out)
{
    uint32_t a, b, c, d;
    cpuid(0, &a, &b, &c, &d);
    uint32_t max = a;
    memcpy(out->cpu_vendor, &b, 4); memcpy(out->cpu_vendor + 4, &d, 4); memcpy(out->cpu_vendor + 8, &c, 4);
    if (max >= 1) {
        cpuid(1, &a, &b, &c, &d);
        unsigned family = (a >> 8) & 15;
        out->cpu_family = family == 15 ? family + ((a >> 20) & 255) : family;
        out->cpu_model = (a >> 4) & 15;
        if (family == 6 || family == 15) out->cpu_model |= ((a >> 16) & 15) << 4;
        out->cpu_stepping = a & 15;
        out->cpu_signature = a;                 /* fx-aboutui: the raw signature and the brand index (Intel AP-485 5.1) */
        out->cpu_brand_index = b & 255u;
    }
    struct cpu_cache_kb cache = {0, 0, 0, 0};
    unsigned source = CIUKI_CPU_CACHE_NONE;
    bool intel = !memcmp(out->cpu_vendor, "GenuineIntel", 12), amd = !memcmp(out->cpu_vendor, "AuthenticAMD", 12);
    if (intel && max >= 2) {   /* function 2: AL repeats of the descriptor registers, bounded */
        for (unsigned pass = 0, again = 1; pass < again && pass < 4; pass++) {
            uint32_t r[4];
            cpuid(2, &r[0], &r[1], &r[2], &r[3]);
            again = cpu_cache_leaf2(&cache, r, out->cpu_family, out->cpu_model);
            if (!again) break;
        }
        source = CIUKI_CPU_CACHE_LEAF2;
    }
    cpuid(0x80000000u, &a, &b, &c, &d);
    uint32_t ext = a;
    if (ext >= 0x80000000u) out->cpu_extended_max = ext;
    if (amd && ext >= 0x80000005u) {
        cpuid(0x80000005u, &a, &b, &c, &d);
        cpu_cache_amd_l1(&cache, c, d);
        if (ext >= 0x80000006u) { cpuid(0x80000006u, &a, &b, &c, &d); cpu_cache_amd_l2(&cache, c); }
        source = CIUKI_CPU_CACHE_EXT;
    }
    if (source != CIUKI_CPU_CACHE_NONE && (cache.l1d | cache.l1i | cache.l2 | cache.l3)) {
        out->cpu_cache_source = source;
        out->cpu_cache_l1d_kb = cache.l1d; out->cpu_cache_l1i_kb = cache.l1i;
        out->cpu_cache_l2_kb = cache.l2; out->cpu_cache_l3_kb = cache.l3;
    }
    if (ext >= 0x80000004u) for (unsigned k = 0; k < 3; k++) {
        cpuid(0x80000002u + k, &a, &b, &c, &d);
        memcpy(out->cpu_brand + k * 16, &a, 4); memcpy(out->cpu_brand + k * 16 + 4, &b, 4);
        memcpy(out->cpu_brand + k * 16 + 8, &c, 4); memcpy(out->cpu_brand + k * 16 + 12, &d, 4);
    }
    /* Vendor-defined bytes must not inject UI control characters. */
    for (unsigned k = 0; k < 48 && out->cpu_brand[k]; k++)
        if ((unsigned char)out->cpu_brand[k] < 32 || (unsigned char)out->cpu_brand[k] > 126) out->cpu_brand[k] = '?';
}
static const char *driver_for(const char *owner)
{
    if (equal(owner, "timer") || equal(owner, "timer/speaker")) return "pit";
    if (equal(owner, "rtc")) return "rtc";
    if (equal(owner, "pic") || equal(owner, "pic-cascade")) return "pic";
    if (equal(owner, "pci") || equal(owner, "pci-steering")) return "pci-inventory";
    if (equal(owner, "uart")) return "uart";
    if (equal(owner, "fdc")) return "fdc";
    if (equal(owner, "dma") || equal(owner, "dma-page") || equal(owner, "dma-cascade")) return "isa-dma-guard";
    return "loader";
}
static const char *legacy_name(const char *owner)
{
    if (equal(owner, "timer")) return "8254 programmable interval timer";
    if (equal(owner, "rtc")) return "Real-time clock (CMOS calendar)";
    if (equal(owner, "pic")) return "8259 interrupt controllers";
    if (equal(owner, "uart")) return "16550 serial port";
    /* fx-pirq: the lines PCI interrupt steering holds (pci_irq.c). */
    if (equal(owner, "pci-steering")) return "IRQ holder for PCI steering";
    return owner;
}
/* No driver callbacks or hardware access: only pinned boot NIC contexts.
 * IRQ quarantine updates status, so copy the fields under the same IRQ lock. */
extern int ndis_installed_isa_record(unsigned,struct ciuki_device_record *) __attribute__((weak));
extern void ndis_installed_device(const struct pci_func *,struct ciuki_device_record *) __attribute__((weak));
static void network_binding(struct ciuki_device_record *d, const struct pci_func *p)
{
    uint32_t flags = irq_save();
    for (unsigned i = 0; i < net_count() && i < NETIF_MAX; i++) {
        const struct netif *n = net_get(i);
        if (!n || !n->driver || p->bus != n->pci.bus || p->dev != n->pci.dev ||
            p->fn != n->pci.fn || p->vendor != n->pci.vendor || p->device != n->pci.device) continue;
        string(d->driver, sizeof(d->driver), n->driver->name);
        d->state = n->quarantined ? CIUKI_DEVICE_QUARANTINED :
                   n->ready && n->running ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT;
        string(d->reason, sizeof(d->reason), n->reason);
        if (n->owner[0]) owner_resources(d, n->owner);
        if (n->generation) d->generation = n->generation;
        break;
    }
    irq_restore(flags);
    if(ndis_installed_device) ndis_installed_device(p,d);
}
static void usb_binding(struct ciuki_device_record *d, const struct pci_func *p)
{
    for (unsigned i = 0; i < usb_count(); i++) {
        const struct usb_host *h = usb_get(i);
        if (!h || h->pci.bus != p->bus || h->pci.dev != p->dev || h->pci.fn != p->fn ||
            h->pci.vendor != p->vendor || h->pci.device != p->device) continue;
        string(d->driver, sizeof(d->driver), "usb-host");
        d->state = h->quarantined ? CIUKI_DEVICE_QUARANTINED :
            h->ready ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT;
        string(d->reason, sizeof(d->reason), h->reason);
        if (h->inventory.parent_locator) {
            uint32_t parent = h->inventory.parent_locator;
            ksnprintf(d->reason, sizeof(d->reason), "%s; companion of %02x:%02x.%u",
                      h->reason ? h->reason : "discovered", (parent >> 16) & 255,
                      (parent >> 8) & 255, parent & 255);
        }
        if (h->owner[0]) owner_resources(d, h->owner);
        d->generation = h->generation;
    }
}
/* fx-cardbus (docs/design/pccard-cardbus.md 8): the PC Card service's
 * view. Windows 98 lists the controllers under "PCMCIA socket" and each
 * 16-bit card function under its own class (RK wrkc24_2.htm: "PC Card
 * class: PC Card sockets"); CardBus functions are PCI rows already (the
 * registry's hot-plug inventory). Task context: the query takes the
 * sockets' locks; the copy lives in its own pages (frame limit). */
int pccard_kernel_query(struct ciuki_pccard_info *out) __attribute__((weak));
static struct ciuki_pccard_info *pccard_buffer;
static const struct ciuki_pccard_info *pccard_info(void)
{
    if (!pccard_kernel_query) return 0;
    if (!pccard_buffer && !(pccard_buffer = kpages_alloc(sizeof(*pccard_buffer)))) return 0;
    if (pccard_kernel_query(pccard_buffer) || !pccard_buffer->socket_count) return 0;
    return pccard_buffer;
}
static void pccard_bridge_binding(struct ciuki_device_record *d, const struct pci_func *p)
{
    const struct ciuki_pccard_info *info = pccard_info();
    for (unsigned i = 0; info && i < info->socket_count; i++) {
        const struct ciuki_pccard_socket *s = &info->sockets[i];
        if (s->bus != p->bus || s->devfn != ((unsigned)p->dev << 3 | p->fn)) continue;
        string(d->driver, sizeof(d->driver), "yenta_socket");
        d->state = CIUKI_DEVICE_READY;
        const char *card = s->flags & CIUKI_PCCARD_STOPPED ? "card stopped" : !(s->flags & CIUKI_PCCARD_PRESENT) ? "empty" :
                           s->flags & CIUKI_PCCARD_CARDBUS ? "CardBus card" : "16-bit card";
        ksnprintf(d->reason, sizeof(d->reason), "%s socket %u: %s%s", s->controller, s->number, card,
                  s->flags & CIUKI_PCCARD_POLLED ? "; no PCI interrupt, polled" : "");
        if (s->irq) resource(d, RES_IRQ, s->irq, s->irq + 1, 0);
    }
}
static unsigned pccard_class(unsigned func_id)
{
    switch (func_id) {   /* PC Card Standard Metaformat CISTPL_FUNCID (Linux cistpl.h CISTPL_FUNCID_*) */
    case 6: return CIUKI_DEVICE_NETWORK;
    case 2: case 3: return CIUKI_DEVICE_PORT;
    case 1: case 4: return CIUKI_DEVICE_DISK;
    case 5: return CIUKI_DEVICE_DISPLAY;
    default: return CIUKI_DEVICE_SYSTEM;
    }
}
static void pccard_devices(struct ciuki_devices_info *out)
{
    const struct ciuki_pccard_info *info = pccard_info();
    for (unsigned i = 0; info && i < info->socket_count; i++) {
        const struct ciuki_pccard_socket *s = &info->sockets[i];
        for (unsigned k = 0; k < s->function_count && k < CIUKI_PCCARD_FUNCTIONS; k++) {
            const struct ciuki_pccard_function *f = &s->functions[k];
            /* Configured CardBus devices have normal PCI inventory rows.
             * Assignment failures stay visible without driver admission. */
            if (s->flags & CIUKI_PCCARD_CARDBUS) {
                if (!(f->flags & CIUKI_PCCARD_FN_RESOURCE_FAILED)) continue;
                struct pci_func p = { .class_code = (uint8_t)(f->func_id >> 16), .subclass = (uint8_t)(f->func_id >> 8) };
                struct ciuki_device_record *d = append(out, 0x74000u | (s->number & 255) << 4 | k, pci_class(&p),
                    CIUKI_BUS_PCMCIA, f->product, "", CIUKI_DEVICE_ABSENT, "CardBus resource assignment failed; device not configured.");
                if (d) { d->vendor = f->manf_id; d->device = f->card_id; d->generation = info->generation; }
                continue;
            }
            /* The NDIS enumerator supplies the same function's INF name,
             * package key and live control row below; do not duplicate it. */
            if(equal(f->driver,"ciuki-ndis")) continue;
            bool bound = (f->flags & CIUKI_PCCARD_FN_BOUND) != 0, ready = bound && (f->flags & CIUKI_PCCARD_FN_CONFIGURED);
            /* 0x73000 + socket/function: 0x70000-0x70007 are the COM rows (round 2:
             * round 1 shared their range, so socket 0's functions took COM1-8's IDs) */
            struct ciuki_device_record *d = append(out, 0x73000u | (s->number & 255) << 4 | (f->number & 15), pccard_class(f->func_id),
                CIUKI_BUS_PCMCIA, f->product, f->driver, ready ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT,
                ready ? "PC Card configured." : bound ? "PC Card driver loaded; card not configured." :
                "No driver for this PC Card function.");
            if (!d) continue;
            d->bus = s->number; d->function = f->number;
            d->vendor = f->manf_id; d->device = f->card_id; d->generation = info->generation;
            for (unsigned w = 0; w < 2; w++) if (f->io_end[w]) resource(d, RES_PORT, f->io_start[w], (uint64_t)f->io_end[w] + 1, 0);
            for (unsigned w = 0; w < 4; w++) if (f->mem_end[w]) resource(d, RES_MMIO, f->mem_start[w], (uint64_t)f->mem_end[w] + 1, 0);
            if (f->irq) resource(d, RES_IRQ, f->irq, f->irq + 1, 0);
        }
    }
}
static void usb_devices(struct ciuki_devices_info *out)
{
    for (unsigned i = 0; i < usb_count(); i++) {
        const struct usb_host *h = usb_get(i); if (!h) continue;
        for (unsigned k = 0; k < h->device_count; k++) {
            const struct usb_device *u = &h->devices[k];
            unsigned class_id = CIUKI_DEVICE_SYSTEM;
            const char *name = u->class_code == 9 ? "USB hub" : "USB device";
            for (unsigned j = 0; j < USB_HID_MAX; j++) if (u->hid[j].endpoint) {
                if (u->hid[j].protocol == 1) { class_id = CIUKI_DEVICE_KEYBOARD; name = "USB HID keyboard"; break; }
                class_id = CIUKI_DEVICE_MOUSE; name = "USB HID mouse";
            }
            for (unsigned j=0;j<USB_HID_MAX;j++) if (u->hid[j].reports &&
                (u->hid[j].reports->caps.classes&CIUKI_HID_JOYSTICK)) {
                class_id=CIUKI_DEVICE_PORT; name="USB HID game controller"; break;
            }
            if (u->storage.bound) { class_id=CIUKI_DEVICE_DISK; name="USB mass storage"; }
            struct ciuki_device_record *d = append(out, 0x60000 + i * USB_DEVICE_MAX + k,
                class_id, CIUKI_BUS_USB, name, u->storage.bound ? "usb-storage" : "usb-host",
                u->quarantined || h->quarantined ? CIUKI_DEVICE_QUARANTINED :
                u->present && u->configured && !u->storage.ejected ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT, u->reason);
            if (!d) continue;
            if (u->high_speed) ksnprintf(d->reason, sizeof(d->reason), "%s; high speed", u->reason ? u->reason : "discovered");
            d->bus = i; d->slot = u->address; d->function = u->port;
            d->subclass = u->parent; d->prog_if = u->low_speed;
            d->vendor = u->vendor; d->device = u->product; d->generation = u->generation;
        }
    }
}
/* The built-in drivers: the first sixteen are the version-3 rows in their
 * fixed order, the rest are NIC and port rows included when detected.
 * class_id feeds the KM13 catalogue (docs/design/kernel-modules.md). */
static const struct builtin_driver { const char *name, *policy; unsigned class_id; } builtins[] = {
        {"loader", "Firmware reservations retained", CIUKI_DEVICE_SYSTEM}, {"pic", "Core IRQ dispatcher", CIUKI_DEVICE_SYSTEM},
        {"pit", "Core scheduler timer", CIUKI_DEVICE_SYSTEM}, {"rtc", "Native CMOS calendar; IRQ8 remains masked", CIUKI_DEVICE_SYSTEM},
        {"uart", "Serial diagnostics; boot policy", CIUKI_DEVICE_PORT}, {"isa-dma-guard", "Inherited ISA DMA masked", CIUKI_DEVICE_SYSTEM},
        {"pci-inventory", "Boot configuration only; no BAR sizing", CIUKI_DEVICE_SYSTEM},
        {"fbdev", "Loader-selected VBE framebuffer", CIUKI_DEVICE_DISPLAY},
        {"i8042", "Native PS/2 only when selected at boot", CIUKI_DEVICE_KEYBOARD},
        {"firmware-input", "Sole firmware-first PS/2 controller lease", CIUKI_DEVICE_KEYBOARD},
        {"ata-pio", "SFF ATA/ATAPI PIO/UDMA; disabled in safe mode", CIUKI_DEVICE_DISK},
        {"ac97", "Intel ICH, SiS 7012 and nForce AC97; safe mode disables activation", CIUKI_DEVICE_SOUND},
        {"e100", "Retained PCI binding; safe mode disables NIC activation", CIUKI_DEVICE_NETWORK},
        {"rtl8139", "Retained PCI binding; safe mode disables NIC activation", CIUKI_DEVICE_NETWORK},
        {"ne2000", "Retained PCI binding; safe mode disables NIC activation", CIUKI_DEVICE_NETWORK},
        {"usb-host", "UHCI/OHCI/EHCI; HS hubs: split transactions; firmware-first", CIUKI_DEVICE_SYSTEM},
        {"e1000", "Retained PCI binding; safe mode disables NIC activation", CIUKI_DEVICE_NETWORK},
        {"pcnet", "Retained PCI binding; safe mode disables NIC activation", CIUKI_DEVICE_NETWORK},
        {"tulip", "Retained PCI binding; safe mode disables NIC activation", CIUKI_DEVICE_NETWORK},
        {"3c905", "Retained PCI binding; safe mode disables NIC activation", CIUKI_DEVICE_NETWORK},
        {"rhine", "Retained PCI binding; safe mode disables NIC activation", CIUKI_DEVICE_NETWORK},
        {"sis900", "Retained PCI binding; safe mode disables NIC activation", CIUKI_DEVICE_NETWORK},
        {"forcedeth", "nForce/MCP and nForce2 Ethernet; safe mode disables activation", CIUKI_DEVICE_NETWORK},
        {"r8169", "RTL8169/8110 PCI S/SB/SC; safe mode disables NIC activation", CIUKI_DEVICE_NETWORK},
        {"fdc", "82077-compatible floppy; exclusive removable media", CIUKI_DEVICE_DISK},
        {"lpt", "Exclusive polled SPP/PS2/EPP/ECP; assigned resources only", CIUKI_DEVICE_PORT},
        {"gameport", "Claimed analog game port; bounded RC sampling", CIUKI_DEVICE_PORT},
    };
static void drivers(struct ciuki_devices_info *out)
{
    for (unsigned i = 0; i < ARRAY_SIZE(builtins); i++) {
        bool detected = false;
        for (unsigned k = 0; k < out->count; k++)
            if (equal(out->devices[k].driver, builtins[i].name)) detected = true;
        /* Preserve the existing catalogue order. The fixed ABI has sixteen
         * rows; new NIC rows are included when detected, replacing an
         * unbound older NIC row if necessary. At most NETIF_MAX NICs are admitted. */
        if (i >= 16 && !detected) continue;
        unsigned slot = out->driver_count;
        if (slot == CIUKI_DRIVERS_MAX) {
            for (unsigned k = 12; k < out->driver_count; k++)
                if (!out->drivers[k].bound_devices && out->drivers[k].state == CIUKI_DEVICE_ABSENT) { slot = k; break; }
            if (slot == CIUKI_DRIVERS_MAX) { out->flags |= CIUKI_DEVICES_TRUNCATED; continue; }
        } else out->driver_count++;
        struct ciuki_driver_record *r = &out->drivers[slot]; memset(r, 0, sizeof(*r));
        /* The audio slot reports the selected transport (f4-11). */
        bool selected_audio=equal(builtins[i].name,"ac97") && audio.backend_name;
        string(r->name, sizeof(r->name), selected_audio ? audio.backend_name : builtins[i].name);
        string(r->build, sizeof(r->build), CIUKI_BUILD_ID);
        string(r->policy, sizeof(r->policy), selected_audio ? "Selected PCM transport; safe mode disables activation" : builtins[i].policy);
        r->state = CIUKI_DEVICE_ABSENT;
        for (unsigned k = 0; k < out->count; k++) {
            const struct ciuki_device_record *d = &out->devices[k];
            if (!equal(d->driver, r->name) || d->state == CIUKI_DEVICE_ABSENT) continue;
            r->bound_devices++;
            if (r->state != CIUKI_DEVICE_QUARANTINED) r->state = d->state;
        }
    }
}
/* ---- fx-kmod K1 (KM13): the driver catalogue ------------------------------
 * One row per built-in driver, then one per provider of every manifest
 * module (kmod_manifest(), kmod_module_status()); a row's bound_devices
 * counts the inventory's device records that name it. The state mapping of
 * a module row: DEFUNCT, else a last refusal -> SKIPPED (asd_skipped) or
 * FAILED, else LIVE when it has a binding, LOADED when it is loaded without
 * one (or going), AVAILABLE when it is not loaded. */
static unsigned catalog_class(unsigned ckm_class)
{ return ckm_class == CKM_DISPLAY || ckm_class == CKM_ADDIN ? CIUKI_DEVICE_DISPLAY : ckm_class == CKM_AUDIO ? CIUKI_DEVICE_SOUND :
         ckm_class == CKM_NET ? CIUKI_DEVICE_NETWORK : CIUKI_DEVICE_SYSTEM; }
/* Snapshot only: copy manifest identity, never call optional driver code. */
static void module_binding(struct ciuki_device_record *d, const struct pci_func *p)
{
    if (!kmod_manifest || !kmod_binding_of || !kmod_binding_provider || !kmod_binding_state) return;
    const struct kmod_manifest *m=kmod_manifest();
    const struct kmod_device dev={.kind=KMOD_DEVICE_PCI,.bus=p->bus,.dev=p->dev,.fn=p->fn,
        .vendor=p->vendor,.device=p->device};
    struct kmod_binding b=kmod_binding_of(&dev);
    int provider=kmod_binding_provider(b);
    if (!m || !m->header || provider<0 || (unsigned)provider>=m->header->provider_count) return;
    const struct kmod_manifest_provider *pr=&m->providers[provider];
    enum kmod_binding_state state=kmod_binding_state(b);
    if (state!=KMOD_B_BOUND && state!=KMOD_B_STOPPING && state!=KMOD_B_QUARANTINED) return;
    d->class_id=catalog_class(pr->class_id);
    d->state=state==KMOD_B_QUARANTINED ? CIUKI_DEVICE_QUARANTINED : CIUKI_DEVICE_READY;
    d->generation=b.generation;
    string(d->driver,sizeof(d->driver),pr->id);
    string(d->name,sizeof(d->name),pr->name);
    string(d->reason,sizeof(d->reason),state==KMOD_B_QUARANTINED ? "Driver retained after failed stop." : "Loadable driver bound.");
    owner_resources(d,pr->id);
}
static unsigned catalog_bound(const struct ciuki_devices_info *devices, const char *name)
{
    unsigned n = 0;
    for (unsigned k = 0; k < devices->count; k++)
        if (devices->devices[k].state != CIUKI_DEVICE_ABSENT && equal(devices->devices[k].driver, name)) n++;
    return n;
}
/* "<step>:<reason>" or "<reason>": the reason is the part after the colon. */
static bool reason_is(const char *text, const char *reason)
{
    if (!text || !reason) return false;
    const char *tail = text;
    for (const char *c = text; *c; c++) if (*c == ':') tail = c + 1;
    return equal(tail, reason);
}
static unsigned catalog_module_state(const struct kmod_module_status *st)
{
    if (st->state == KMOD_DEFUNCT) return CIUKI_DRIVER_DEFUNCT;
    if (st->reason[0]) return kmod_reason_name && reason_is(st->reason, kmod_reason_name(KMOD_R_ASD_SKIPPED)) ?
                              CIUKI_DRIVER_SKIPPED : CIUKI_DRIVER_FAILED;
    if (st->state == KMOD_LIVE || st->state == KMOD_GOING || st->state == KMOD_LOADING)
        return st->state == KMOD_LIVE && st->bindings ? CIUKI_DRIVER_LIVE : CIUKI_DRIVER_LOADED;
    return CIUKI_DRIVER_AVAILABLE;
}
static void catalog_build(char out[32], const struct kmod_module_status *st)
{
    static const char hex[] = "0123456789abcdef";
    char id[17]; unsigned n = 0; bool any = false;
    for (unsigned i = 0; i < 8; i++) { id[n++] = hex[st->sha256[i] >> 4]; id[n++] = hex[st->sha256[i] & 15]; any |= st->sha256[i] != 0; }
    id[n] = 0;
    /* 14 characters of the kernel build ID, '+', 16 hex digits: at most 31. */
    unsigned w = 0; const char *b = CIUKI_BUILD_ID;
    while (b[w] && w < (any ? 14u : 31u)) { out[w] = b[w]; w++; }
    if (any) { out[w++] = '+'; for (unsigned i = 0; i < 16; i++) out[w++] = id[i]; }
    out[w] = 0;
}
static struct ciuki_driver_entry *catalog_add(struct ciuki_driver_catalog *out)
{
    if (out->count == CIUKI_DRIVER_CATALOG_MAX) { out->flags |= CIUKI_DRIVER_CATALOG_TRUNCATED; return 0; }
    struct ciuki_driver_entry *e = &out->entries[out->count++];
    memset(e, 0, sizeof(*e));
    return e;
}
void devices_catalog(struct ciuki_driver_catalog *out, const struct ciuki_devices_info *devices)
{
    memset(out, 0, sizeof(*out));
    out->version = CIUKI_DRIVER_CATALOG_VERSION; out->size = sizeof(*out);
    for (unsigned i = 0; i < ARRAY_SIZE(builtins); i++) {
        struct ciuki_driver_entry *e = catalog_add(out); if (!e) break;
        bool selected_audio = equal(builtins[i].name, "ac97") && audio.backend_name;
        string(e->name, sizeof(e->name), selected_audio ? audio.backend_name : builtins[i].name);
        string(e->build, sizeof(e->build), CIUKI_BUILD_ID);
        string(e->policy, sizeof(e->policy), selected_audio ? "Selected PCM transport; safe mode disables activation" : builtins[i].policy);
        e->kind = CIUKI_DRIVER_KIND_BUILTIN; e->class_id = builtins[i].class_id;
        e->state = CIUKI_DRIVER_LIVE; e->bound_devices = catalog_bound(devices, e->name);
    }
    const struct kmod_manifest *m = kmod_manifest ? kmod_manifest() : 0;
    if (m && m->header && kmod_module_status) {
        for (unsigned p = 0; p < m->header->provider_count; p++) {
            const struct kmod_manifest_provider *pr = &m->providers[p];
            struct kmod_module_status st;
            if (pr->module >= m->header->module_count || !kmod_module_status(pr->module, &st)) continue;
            struct ciuki_driver_entry *e = catalog_add(out); if (!e) break;
            string(e->name, sizeof(e->name), pr->id);
            catalog_build(e->build, &st);
            ksnprintf(e->policy, sizeof(e->policy), "Loadable driver: %s", pr->name);
            string(e->file, sizeof(e->file), m->modules[pr->module].name);
            string(e->reason, sizeof(e->reason), st.reason);
            e->kind = CIUKI_DRIVER_KIND_MODULE; e->class_id = catalog_class(pr->class_id);
            e->state = catalog_module_state(&st);
            e->bound_devices = catalog_bound(devices, e->name);
            e->loads = st.loads; e->unloads = st.unloads; e->ro_bytes = st.ro_bytes; e->rw_bytes = st.rw_bytes;
        }
    }
    out->generation = (kmod_generation ? kmod_generation() : 0) + (kmod_request_completions ? kmod_request_completions() : 0);
}
/* Every listed device can be disabled (fx-kmod integration, Windows 98
 * Device Manager). Built-in drivers apply the persisted choice at restart;
 * Safe Mode bypasses the profile. Keep boot admission and the snapshot alike. */
static bool profile_governed(const struct ciuki_device_record *entry)
{
    (void)entry;
    return true;
}
void devices_snapshot(struct ciuki_devices_info *out)
{
    memset(out, 0, sizeof(*out));
    out->version = CIUKI_DEVICES_VERSION; out->size = sizeof(*out);
    out->build_number = CIUKI_BUILD_NUMBER;
    if (!devices_storage) { out->flags|=CIUKI_DEVICES_TRUNCATED;return; }
    registry_inventory(&device_inventory);
    out->generation = device_inventory.generation;
    if (device_inventory.truncated) out->flags |= CIUKI_DEVICES_TRUNCATED;
    out->boot_flags = g_boot.flags; out->input_policy = g_boot.input_policy;
    one_line(out->boot_options, sizeof(out->boot_options), g_boot.options);
    if (system_profile_index) {
        size_t n = strlen(out->boot_options);
        /* Diagnostic copy only: never truncate the actual kernel options. */
        if (n > sizeof(out->boot_options) - 14) n = sizeof(out->boot_options) - 14;
        ksnprintf(out->boot_options + n, sizeof(out->boot_options) - n, " hwprofile=%u", system_profile_index());
    }
    uint32_t f = irq_save(); out->uptime_ms = g_ticks; irq_restore(f);
    cpu_info(out);
    /* fx-selftest: first row, so a truncated inventory never drops it. The
     * desktop shows the notice and starts the DOS box from this row only. */
    if (selftest_device_state) {
        char reason[80]; uint32_t generation = 0;
        if (selftest_device_state(reason, sizeof(reason), &generation)) {
            struct ciuki_device_record *d = append(out, SELFTEST_DEVICE_ID, CIUKI_DEVICE_SYSTEM, CIUKI_BUS_LOADER,
                                                  "Self-test", "selftest", CIUKI_DEVICE_READY, reason);
            if (d) d->generation = generation;
        }
    }
    /* Preserve the fixed ABI: read-only volumes use ordinary inventory rows.
     * Reasons come from the live retained cause, not the boot ledger. */
    if (storage_readonly_info) for (unsigned drive=0;drive<26;drive++) {
        char reason[80], name[]="C: read-only volume";
        if (!storage_readonly_info(drive,reason,sizeof(reason))) continue;
        name[0]=(char)('A'+drive);
        append(out,0x41000+drive,CIUKI_DEVICE_DISK,CIUKI_BUS_LOADER,name,"fat",
            CIUKI_DEVICE_QUARANTINED,reason);
    }

    struct drivers_state state; drivers_snapshot(&state);
    struct i8042_stats input; i8042_snapshot(&input);
    for (unsigned k = 0; k < device_inventory.resource_count; k++) {
        const struct resource *r = &device_inventory.resources[k];
        if (r->state == RS_RELEASED) continue;
        struct ciuki_device_lease *l = &out->leases[out->lease_count++];
        string(l->owner, sizeof(l->owner), r->owner);
        l->type = r->type; l->state = r->state; l->generation = r->generation;
        l->start = r->start; l->end = r->end;
    }
    if(ndis_installed_isa_record) for(unsigned i=0;;i++) {
        struct ciuki_device_record row;
        if(!ndis_installed_isa_record(i,&row)) break;
        if(!row.id) continue; /* retired enumerator slot before later PC Cards */
        if(out->count==CIUKI_DEVICES_MAX) { out->flags|=CIUKI_DEVICES_TRUNCATED;break; }
        out->devices[out->count++]=row;
    }
    for (unsigned k = 0; k < device_inventory.function_count; k++) {
        const struct pci_func *p = &device_inventory.functions[k];
        if (p->vendor == 0xffff) continue;   /* fx-cardbus: the slot of a CardBus function that left (registry.c) */
        unsigned id = 0x10000u | ((unsigned)p->bus << 8) | ((unsigned)p->dev << 3) | p->fn;
        const struct pci_func *sound_pci=audio.backend_pci.vendor ? &audio.backend_pci : &ac97.pci;
        const char *sound_driver=audio.backend_name ? audio.backend_name : "ac97";
        bool selected = sound_pci->vendor && p->bus == sound_pci->bus && p->dev == sound_pci->dev && p->fn == sound_pci->fn &&
                        p->vendor == sound_pci->vendor && p->device == sound_pci->device;
        bool bound = selected && (audio.backend_touched || ac97.touched || audio.ready || audio.quarantined || ac97.quarantine);
        struct ciuki_device_record *d = append(out, id, pci_class(p), CIUKI_BUS_PCI,
            "PCI function", selected ? sound_driver : "", selected ? (audio.quarantined ? CIUKI_DEVICE_QUARANTINED :
            audio.ready ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT) : CIUKI_DEVICE_FIRMWARE_FIRST,
            selected && audio.reason ? audio.reason : "No native driver bound; firmware configuration retained.");
        if (!d) continue;
        d->bus = p->bus; d->slot = p->dev; d->function = p->fn;
        d->vendor = p->vendor; d->device = p->device; d->sub_vendor = p->sub_vendor; d->sub_device = p->sub_device;
        d->pci_class = p->class_code; d->subclass = p->subclass; d->prog_if = p->prog_if; d->revision = p->revision;
        for (unsigned bar = 0; bar < 6; bar++) {
            uint32_t v = p->bar[bar];
            if (!v || v == UINT32_MAX) continue;
            unsigned type = (v & 1) ? RES_PORT : RES_MMIO;
            uint64_t base = v & ((v & 1) ? ~3u : ~15u);
            if (!(v & 1) && (v & 6) == 4) {
                if (bar == 5) continue;
                base |= (uint64_t)p->bar[++bar] << 32;
            }
            if (base) resource(d, type, base, base, CIUKI_RESOURCE_UNKNOWN_SIZE);
        }
        if (p->irq_pin && p->irq_line < 16) resource(d, RES_IRQ, p->irq_line, p->irq_line + 1, 0);
        if (p->class_code == 2) network_binding(d, p);
        /* fx-ndis round 27: a WDM bus package's function (any class; the
         * nForce networking functions are 06/80) shows its bus driver. */
        else if (ndis_installed_device) ndis_installed_device(p, d);
        if (p->class_code == 0x0c && p->subclass == 3) usb_binding(d, p);
        if (p->class_code == 6 && p->subclass == 7) pccard_bridge_binding(d, p);
        module_binding(d,p);
        if (bound) {
            owner_resources(d, sound_driver); d->generation = audio.caps.generation ? audio.caps.generation : ac97.generation;
        }
        /* Cached identity only, even for a refused activation. No codec I/O
         * or activation during a Device Manager query, and no ABI changes. */
        if (selected && p->class_code==4) {
            bool ich=equal(sound_driver,"ac97") && audio_dma.ops!=&audioroute_native_ops;
            uint32_t codec_id=ich ? ac97.codec_id : audio_dma.state.codec_id;
            const struct ac97_codec_policy *codec=ich ? &ac97.codec : &audio_dma.codec;
            const char *reason=audio.reason ? audio.reason : "discovered";
            const char *access=ich ? (ac97.failure.access ? ac97.failure.access : ac97.codec_error) : NULL;
            if (!bound) string(d->reason,sizeof(d->reason),reason);
            if (codec_id && (ich || audio_dma.kind==AUDIO_ICH || audio_dma.kind==AUDIO_ES1371 || audio_dma.kind==AUDIO_VIA686 || audio_dma.kind==AUDIO_VIA8233)) {
                const struct ac97_codec_profile *profile=ac97_codec_lookup(codec_id);
                unsigned rate=ich ? ac97.rate : audio_dma.state.rate;
                ksnprintf(d->name,sizeof(d->name),"AC'97 %s (%08x)",profile->name,codec_id);
                ksnprintf(d->reason,sizeof(d->reason),"%s%s%s; %s; %s; mix=%04x/%04x; EAPD=%u%s",reason,
                    access ? "/" : "",access ? access : "",
                    profile->name,!rate ? "unverified" : codec->variable_rate ? "VRA" : "fixed48",
                    profile->master_mask,profile->pcm_mask,codec->eapd ? 1 : 0,
                    profile->quirks & AC97_Q_VENDOR_JACK ? "; vendor jacks" : "");
            }
        }
    }
    joystick_devices(out);
    pccard_devices(out);
    bool com_logger=com_devices(out);
    const struct fdc *fdc=floppy_inventory ? floppy_inventory() : 0;
    if (fdc && (fdc->claim_count || fdc->evidence.cmos || fdc->reason)) {
        struct ciuki_device_record *d=append(out,0x40200,CIUKI_DEVICE_SYSTEM,CIUKI_BUS_LEGACY,
            "Floppy disk controller","fdc",fdc->quarantined ? CIUKI_DEVICE_QUARANTINED :
            fdc->ready ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT,fdc->reason);
        owner_resources(d,"fdc");
        for (unsigned i=0;i<2;i++) if (fdc->drive[i].present) {
            const struct fdc_drive *drive=&fdc->drive[i];
            d=append(out,0x40201+i,CIUKI_DEVICE_DISK,CIUKI_BUS_LEGACY,
                i ? "Floppy drive B:" : "Floppy drive A:","fdc",
                drive->block.quarantined ? CIUKI_DEVICE_QUARANTINED :
                fdc->ready ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT,
                drive->owner==FDC_NATIVE ? "Native media lease." : drive->owner ? "DOS VM media lease." : "No media owner.");
            if (d) { d->slot=i; d->generation=drive->block.media_generation; }
        }
    }
    lpt_devices(out);
    /* Registry owners become legacy logical devices. Special owners below
     * are represented once by their actual backend rather than inferred PCI bindings. */
    for (unsigned k = 0; k < device_inventory.resource_count; k++) {
        const struct resource *r = &device_inventory.resources[k];
        if (r->state == RS_RELEASED || (fdc && equal(r->owner,"fdc")) || (com_logger && equal(r->owner,"uart")) ||
            (com_snapshot && !strncmp(r->owner,"com",3)) || (lpt_snapshot && !strncmp(r->owner,"lpt",3)) || equal(r->owner, "input") || equal(r->owner, "i8042") ||
            equal(r->owner, "firmware-input") || equal(r->owner, "boot-framebuffer") || equal(r->owner, "fbdev") ||
            !strncmp(r->owner, "usb-", 4) || !strncmp(r->owner, "net-", 4) || !strncmp(r->owner, "pccard-", 7) || equal(r->owner, "ata0") || equal(r->owner, "ata1") || equal(r->owner, "ac97") || equal(r->owner, "ac97-dma") || equal(r->owner, "es137x") || equal(r->owner, "via82xx") || equal(r->owner, "ess1978") || equal(r->owner, "emu10k1") || equal(r->owner, "cmipci") || equal(r->owner, "ymfpci") || equal(r->owner, "trident") || equal(r->owner, "ali5451") || equal(r->owner, "maestro3") || equal(r->owner, "audiomore") || equal(r->owner, "isapnp") || equal(r->owner, "solo1") || equal(r->owner, "vortex") || equal(r->owner, "cs4281") || equal(r->owner, "cs46xx") || equal(r->owner, "sb16")) continue;
        bool seen = false;
        for (unsigned j = 0; j < k; j++) if (device_inventory.resources[j].state != RS_RELEASED && equal(device_inventory.resources[j].owner, r->owner)) seen = true;
        if (seen) continue;
        /* A module's PCI row already carries these resources. */
        for (unsigned j=0;j<out->count;j++)
            if (out->devices[j].bus_type==CIUKI_BUS_PCI && equal(out->devices[j].driver,r->owner)) seen=true;
        if (seen) continue;
        const char *driver = driver_for(r->owner);
        bool core = equal(driver, "pit") || equal(driver, "pic") || equal(driver, "rtc") || equal(driver, "isa-dma-guard") ||
                    equal(r->owner, "pci-steering");
        bool uart = equal(driver, "uart") && (g_boot.flags & CBI_F_SERIAL_LOG);
        struct ciuki_device_record *d = append(out, 0x20000u + k, equal(r->owner, "uart") ? CIUKI_DEVICE_PORT : CIUKI_DEVICE_SYSTEM,
            CIUKI_BUS_LEGACY, legacy_name(r->owner), driver,
            core || uart || r->state == RS_ACTIVE ? CIUKI_DEVICE_READY :
            r->state == RS_FIRMWARE ? CIUKI_DEVICE_FIRMWARE_FIRST : CIUKI_DEVICE_ABSENT,
            core || uart ? "Core driver initialized before process startup." :
            r->state == RS_FIRMWARE ? "Boot reservation retained." : "Lease retained; no active driver recorded.");
        owner_resources(d, r->owner);
    }
    bool uart_found = false;
    for (unsigned k = 0; k < device_inventory.resource_count; k++)
        if (device_inventory.resources[k].state != RS_RELEASED && equal(device_inventory.resources[k].owner, "uart")) uart_found = true;
    if (!uart_found) append(out, 0x200ffu, CIUKI_DEVICE_PORT, CIUKI_BUS_LEGACY, "Serial port", "uart",
                            CIUKI_DEVICE_ABSENT, "No UART reservation from the loader.");
    struct ciuki_device_record *d = append(out, 0x30000, CIUKI_DEVICE_DISPLAY, CIUKI_BUS_LOADER,
        "VBE framebuffer", "fbdev", fbdev_get()->present ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT, "No framebuffer.");
    activation(d, "framebuffer"); owner_resources(d, "fbdev"); owner_resources(d, "boot-framebuffer");
    struct ciuki_display_engine_info engine;
    display_driver_info(&engine);
    d = append(out, CIUKI_DEVICE_ACCELERATOR_ID, CIUKI_DEVICE_DISPLAY, CIUKI_BUS_LOADER,
               "2D accelerator", engine.driver_id,
               engine.quarantined ? CIUKI_DEVICE_QUARANTINED : engine.kind==CIUKI_ENGINE_NONE ? CIUKI_DEVICE_ABSENT : CIUKI_DEVICE_READY,
               engine.ready && engine.native_used ? "accelerated" : engine.reason);
    if (d) {
        string(d->driver_display_name,sizeof(d->driver_display_name),engine.display_name);
        d->generation=engine.generation;
        d->accel_ready = engine.ready; d->native_used = engine.native_used;
        d->cpu_ready = engine.cpu_ready; d->vendor = engine.pci_vendor; d->device = engine.pci_device;
    }
    unsigned input_state = input.quarantined ? CIUKI_DEVICE_QUARANTINED :
                           !state.initialized || state.input_error || (!state.firmware && !input.active) ? CIUKI_DEVICE_ABSENT :
                           state.firmware ? CIUKI_DEVICE_FIRMWARE_FIRST : CIUKI_DEVICE_READY;
    for (unsigned k = 0; k < 3; k++) {
        d = append(out, 0x30001 + k, k == 0 ? CIUKI_DEVICE_SYSTEM : k == 1 ? CIUKI_DEVICE_KEYBOARD : CIUKI_DEVICE_MOUSE,
            CIUKI_BUS_LEGACY, k == 0 ? "8042 PS/2 controller" : k == 1 ? "PS/2 keyboard" : "PS/2 mouse",
            state.firmware ? "firmware-input" : "i8042", input_state, "Input backend.");
        activation(d, "input"); owner_resources(d, "i8042"); owner_resources(d, "firmware-input"); owner_resources(d, "input");
    }
    for (unsigned c = 0; c < ATA_CHANNELS; c++) {
        const char *owner = ata_channel_owner(c);
        bool present = false;const struct ata_device *first=NULL;
        for (unsigned unit = 0; unit < ATA_DEVICES; unit++) if (ata_inventory_get(c, unit)) {present = true;first=ata_inventory_get(c,unit);}
        bool sata=first && first->channel->sata;
        d = append(out, 0x40000 + c, CIUKI_DEVICE_SYSTEM, sata ? CIUKI_BUS_PCI : CIUKI_BUS_LEGACY,
            sata ? "Native ATA/SATA channel" : c>=2 ? "Add-in ATA channel" : c ? "Secondary ATA channel" : "Primary ATA channel", sata && !first->channel->sata_sff ? "sata-libata" : "ata-pio",
            present ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT, "No identified units.");
        activation(d, "ata"); owner_resources(d, owner);
        for (unsigned unit = 0; unit < ATA_DEVICES; unit++) {
            const struct ata_device *disk = ata_inventory_get(c, unit);
            if (!disk) continue;
            char writes[48], model[41];
            device_text_display(model, sizeof(model), disk->model, 40);
            bool setup = !disk->atapi && setup_mode && setup_mode();
            if (setup) klog("[setup] writes disk=%u count=%llu", c * 2 + unit, (unsigned long long)disk->write_commands);
            d = append(out, 0x40100 + c * 2 + unit, disk->atapi ? CIUKI_DEVICE_CDROM : CIUKI_DEVICE_DISK,
                sata ? CIUKI_BUS_PCI : CIUKI_BUS_LEGACY, model, sata && !disk->channel->sata_sff ? "sata-libata" : "ata-pio", disk->block.quarantined || disk->channel->quiescing ?
                CIUKI_DEVICE_QUARANTINED : CIUKI_DEVICE_READY, disk->atapi ?
                disk->media==ATAPI_NO_MEDIUM ? "no_medium_or_ejected" : disk->media==ATAPI_READY ? "media_ready" : "media_unavailable" :
                disk->raid_reason ? disk->raid_reason : setup ? setup_writes(writes, disk->write_commands) :
                "Identified ATA/ATAPI unit.");
            if (d) { d->slot = c; d->function = unit; d->generation = disk->generation; }
            activation(d, "ata"); owner_resources(d, owner);
            if (d && d->state == CIUKI_DEVICE_READY && !disk->atapi) {
                static const char *const chips[] = {"firmware", "PIIX/ICH", "VIA", "SiS", "ALi", "NVIDIA", "AMD",
                    "Promise old", "Promise TX", "HPT36x", "HPT37x", "HPTN"};
                unsigned family = disk->channel->chipset.family;
                const char *chip = sata ? disk->channel->chipset.reason : family < ARRAY_SIZE(chips) ? chips[family] : "unknown";
                unsigned revision = disk->channel->pci ? disk->channel->pci->revision : 0;
                if (disk->dma_enabled)
                    ksnprintf(d->reason, sizeof(d->reason), "%s%u; %s rev %02x; %s",
                        disk->mwdma ? "MWDMA" : "UDMA", disk->udma_mode, chip, revision, disk->channel->native_irq ? "PCI native" : "compatibility ports");
                else ksnprintf(d->reason, sizeof(d->reason), "PIO; %s rev %02x: %s", chip, revision,
                    disk->dma_quarantined ? "DMA quarantined" : sata ? "controller PIO" : !disk->channel->dma.ops ? "bus master unavailable" :
                    /* fx-piixmwdma round 2: the unit's own Linux NODMA quirk,
                     * not the channel's last negotiation reason. */
                    disk->quirks & ATA_QUIRK_NODMA ? "nodma_quirk" :
                    disk->channel->chipset.reason ? disk->channel->chipset.reason : "firmware PIO");
                /* f9-01: Setup's zero-write evidence leads the chipset line. */
                if (setup) {
                    char line[sizeof(d->reason)];
                    string(line, sizeof(line), d->reason);
                    ksnprintf(d->reason, sizeof(d->reason), "%s; %s", setup_writes(writes, disk->write_commands), line);
                }
            }
        }
    }
    if (audio.backend_name && equal(audio.backend_name,"sb16") && audio.backend_touched) {
        struct ciuki_device_record *d=append(out,0x50001,CIUKI_DEVICE_SOUND,CIUKI_BUS_LEGACY,
            "Creative Sound Blaster 16","sb16",audio.quarantined ? CIUKI_DEVICE_QUARANTINED :
            audio.ready ? CIUKI_DEVICE_READY : CIUKI_DEVICE_ABSENT,audio.reason);
        if (d) d->generation=audio.caps.generation;
        owner_resources(d,"sb16");
    }
    bool sound = false;
    for (unsigned k = 0; k < out->count; k++) if (out->devices[k].class_id == CIUKI_DEVICE_SOUND) sound = true;
    if (!sound) append(out, 0x50000, CIUKI_DEVICE_SOUND, CIUKI_BUS_LEGACY, "Audio output", audio.backend_name ? audio.backend_name : "ac97",
                       CIUKI_DEVICE_ABSENT, audio.reason ? audio.reason : "No supported audio device.");
    usb_devices(out);
    for (unsigned i = 0; i < out->count; i++) {
        struct ciuki_device_record *entry = &out->devices[i];
        if (profile_governed(entry) && !system_admit(entry->id, entry->driver[0] ? entry->driver : NULL)) {
            entry->state = CIUKI_DEVICE_ABSENT; entry->resource_count = 0;
            string(entry->reason, sizeof(entry->reason), "Disabled or driver excluded by the hardware profile at boot.");
        }
    }
    drivers(out);
}
static void hardware_snapshot(struct ciuki_hardware_info *out)
{
    memset(out, 0, sizeof(*out));
    out->version = CIUKI_HARDWARE_VERSION; out->size = sizeof(*out);
    out->memmap_source = g_boot.memmap_source; out->memmap_count = g_boot.e820_count;
    uint32_t a, b, c, d;
    cpuid(0, &a, &b, &c, &d);
    if (a >= 1) { cpuid(1, &a, &b, &c, &d); out->cpuid_ecx = c; out->cpuid_edx = d; }
    for (unsigned i = 0; i < g_boot.e820_count && i < ARRAY_SIZE(g_boot.e820); i++) {
        unsigned type = g_boot.e820[i].type;
        if (type > 5) type = 0;
        out->memory_bytes[type] += g_boot.e820[i].length;
    }
    struct thinkpad_ec_smbios identity;
    memset(&identity, 0, sizeof(identity));
    if (thinkpad_ec_smbios_snapshot) thinkpad_ec_smbios_snapshot(&identity);
    if (identity.valid) {
        out->smbios_valid = 1;
        string(out->vendor, sizeof(out->vendor), identity.vendor);
        string(out->product, sizeof(out->product), identity.product);
        string(out->bios_vendor, sizeof(out->bios_vendor), identity.bios_vendor);
        string(out->bios_version, sizeof(out->bios_version), identity.bios_version);
        string(out->bios_date, sizeof(out->bios_date), identity.bios_date);
    }
    string(out->build_id, sizeof(out->build_id), CIUKI_BUILD_ID);
    if (bootlog_report_snapshot) {
        size_t n=0;
        out->log_active=bootlog_report_snapshot(&out->log_position,&out->log_dropped,
            out->log_pending,sizeof(out->log_pending),&n);
        out->log_pending_bytes=(uint32_t)n;
        out->log_ring_start=BOOTLOG_PROTECTED;
        out->log_limit=BOOTLOG_LIMIT;
    }
}
/* Call 76 dispatches by buffer size: the catalogue must not collide. */
_Static_assert(sizeof(struct ciuki_driver_catalog) != sizeof(struct ciuki_devices_info) &&
               sizeof(struct ciuki_driver_catalog) != sizeof(struct ciuki_hardware_info) &&
               sizeof(struct ciuki_driver_catalog) != sizeof(struct ciuki_firmware_page) &&
               sizeof(struct ciuki_driver_catalog) != sizeof(struct ciuki_resource_status),
               "call 76 size dispatch");
/* fx-ndis round 27: the bus children query (installed.c), weak in harnesses. */
extern int ndis_installed_children(struct ciuki_device_children *) __attribute__((weak));
extern int ndis_installed_children_page(struct ciuki_device_children_page *) __attribute__((weak));
static struct ciuki_device_children_page *children_page;
_Static_assert(sizeof(struct ciuki_device_children_page) != sizeof(struct ciuki_devices_info) &&
               sizeof(struct ciuki_device_children_page) != sizeof(struct ciuki_hardware_info) &&
               sizeof(struct ciuki_device_children_page) != sizeof(struct ciuki_firmware_page) &&
               sizeof(struct ciuki_device_children_page) != sizeof(struct ciuki_resource_status) &&
               sizeof(struct ciuki_device_children_page) != sizeof(struct ciuki_driver_catalog) &&
               sizeof(struct ciuki_device_children_page) != sizeof(struct ciuki_device_children),
               "call 76 size dispatch (bus children page, fx-ndis round 30)");
static struct ciuki_device_children *children_buffer;
_Static_assert(sizeof(struct ciuki_device_children) != sizeof(struct ciuki_devices_info) &&
               sizeof(struct ciuki_device_children) != sizeof(struct ciuki_hardware_info) &&
               sizeof(struct ciuki_device_children) != sizeof(struct ciuki_firmware_page) &&
               sizeof(struct ciuki_device_children) != sizeof(struct ciuki_resource_status) &&
               sizeof(struct ciuki_device_children) != sizeof(struct ciuki_driver_catalog),
               "call 76 size dispatch (bus children)");
int devices_query(uint32_t address, uint32_t bytes)
{
    if (bytes == sizeof(struct ciuki_resource_status)) {
        struct process *p = proc_current();
        if (!p || address > UINT32_MAX - bytes || !ua_range(p->memory, address, bytes, PROT_READ | PROT_WRITE)) return -EFAULT;
        uint32_t header[2];
        int error = copy_from_user(header, address, sizeof(header));
        if (error) return error;
        if (header[0] != CIUKI_RESOURCE_STATUS_VERSION || header[1] != bytes) return -EINVAL;
        if (!ledger_snapshot || !ledger_commit_headroom || !grants_console_snapshot) return -ENOSYS;
        struct mm_ledger memory;
        struct grants_console_state console;
        uint32_t flags=irq_save();
        ledger_snapshot(&memory);
        grants_console_snapshot(&console);
        /* fx-commitwait: commit still available includes the swap file the
         * disk can still hold. Windows 98's swap file grows on demand, so an
         * allocation within it waits for the growth and succeeds; "Out of
         * memory" belongs to the state where the swap file cannot grow. */
        int64_t growable=pager_growable_pages ? (int64_t)pager_growable_pages() : 0;
        struct ciuki_resource_status out = {
            .version=CIUKI_RESOURCE_STATUS_VERSION, .size=sizeof(out),
            .commit_available_pages=ledger_commit_headroom()+growable,
            .free_pages=memory.zone[ZONE_NORMAL].free, .low_pages=memory.low, .high_pages=memory.high,
            .pressure=memory.pressure, .reclaim_episodes=memory.reclaim_episodes,
            .reclaim_stalls=memory.reclaim_stalls,
            .fullscreen=(display_fullscreen_active && display_fullscreen_active()) ||
                        (display_present_active && display_present_active()),
            .interactive=console.user_owner==p->pid && console.active_session==console.user_session &&
                         !console.trusted && !console.neutral_pending && !console.draining
        };
        irq_restore(flags);
        return copy_to_user(address, &out, sizeof(out));
    }
    if (!devices_storage) return -ENOMEM;
    if (bytes == sizeof(hardware_buffer)) {
        struct process *p = proc_current();
        if (!p || address > UINT32_MAX - bytes || !ua_range(p->memory, address, bytes, PROT_READ | PROT_WRITE)) return -EFAULT;
        uint32_t header[2];
        int error = copy_from_user(header, address, sizeof(header));
        if (error) return error;
        if (header[0] != CIUKI_HARDWARE_VERSION || header[1] != bytes) return -EINVAL;
        hardware_snapshot(&hardware_buffer);
        return copy_to_user(address, &hardware_buffer, sizeof(hardware_buffer));
    }
    if (bytes == sizeof(firmware_buffer)) {
        struct process *p = proc_current();
        if (!p || address > UINT32_MAX - bytes || !ua_range(p->memory, address, bytes, PROT_READ | PROT_WRITE)) return -EFAULT;
        if (!firmware_inventory_page) return -ENOSYS;
        int error = copy_from_user(&firmware_buffer, address, 5 * sizeof(uint32_t));
        if (!error) error = firmware_inventory_page(&firmware_buffer);
        return error ? error : copy_to_user(address, &firmware_buffer, sizeof(firmware_buffer));
    }
    if (bytes == sizeof(struct ciuki_device_children)) {   /* fx-ndis round 27: a bus driver's children */
        struct process *p = proc_current();
        if (!p || address > UINT32_MAX - bytes || !ua_range(p->memory, address, bytes, PROT_READ | PROT_WRITE)) return -EFAULT;
        uint32_t header[5];
        int error = copy_from_user(header, address, sizeof(header));
        if (error) return error;
        if (header[0] != CIUKI_DEVICE_CHILDREN_VERSION || header[1] != bytes || header[2] > 255 || header[3] > 31 || header[4] > 7)
            return -EINVAL;
        if (!children_buffer && !(children_buffer = kpages_alloc(sizeof(*children_buffer)))) return -ENOMEM;
        memset(children_buffer, 0, sizeof(*children_buffer));
        children_buffer->version = CIUKI_DEVICE_CHILDREN_VERSION; children_buffer->size = bytes;
        children_buffer->bus = header[2]; children_buffer->slot = header[3]; children_buffer->function = header[4];
        if (ndis_installed_children && (error = ndis_installed_children(children_buffer))) return error;
        return copy_to_user(address, children_buffer, sizeof(*children_buffer));
    }
    if (bytes == sizeof(struct ciuki_device_children_page)) {   /* fx-ndis round 30: a page of a bus's devnodes */
        struct process *p = proc_current();
        if (!p || address > UINT32_MAX - bytes || !ua_range(p->memory, address, bytes, PROT_READ | PROT_WRITE)) return -EFAULT;
        uint32_t header[6];
        int error = copy_from_user(header, address, sizeof(header));
        if (error) return error;
        if (header[0] != CIUKI_DEVICE_CHILDREN_PAGE_VERSION || header[1] != bytes || header[2] > 255 || header[3] > 31 ||
            header[4] > 7) return -EINVAL;
        if (!children_page && !(children_page = kpages_alloc(sizeof(*children_page)))) return -ENOMEM;
        memset(children_page, 0, sizeof(*children_page));
        children_page->version = CIUKI_DEVICE_CHILDREN_PAGE_VERSION; children_page->size = bytes;
        children_page->bus = header[2]; children_page->slot = header[3]; children_page->function = header[4];
        children_page->first = header[5];
        if (ndis_installed_children_page && (error = ndis_installed_children_page(children_page))) return error;
        return copy_to_user(address, children_page, sizeof(*children_page));
    }
    if (bytes == sizeof(*catalog_buffer)) {   /* fx-kmod K1: the driver catalogue (KM13) */
        struct process *p = proc_current();
        if (!p || address > UINT32_MAX - bytes || !ua_range(p->memory, address, bytes, PROT_READ | PROT_WRITE)) return -EFAULT;
        uint32_t header[2];
        int error = copy_from_user(header, address, sizeof(header));
        if (error) return error;
        if (header[0] != CIUKI_DRIVER_CATALOG_VERSION || header[1] != bytes) return -EINVAL;
        if (!query_buffer && !(query_buffer = kpages_alloc(sizeof(*query_buffer)))) return -ENOMEM;
        if (!catalog_buffer && !(catalog_buffer = kpages_alloc(sizeof(*catalog_buffer)))) return -ENOMEM;
        devices_snapshot(query_buffer);
        devices_catalog(catalog_buffer, query_buffer);
        return copy_to_user(address, catalog_buffer, sizeof(*catalog_buffer));
    }
    if (bytes != sizeof(*query_buffer)) return -EINVAL;
    struct process *p = proc_current();
    if (!p || address > UINT32_MAX - bytes || !ua_range(p->memory, address, bytes, PROT_READ | PROT_WRITE)) return -EFAULT;
    uint32_t header[2];
    int err = copy_from_user(header, address, sizeof(header));
    if (err) return err;
    if (header[0] != CIUKI_DEVICES_VERSION || header[1] != sizeof(*query_buffer)) return -EINVAL;
    if (!query_buffer && !(query_buffer = kpages_alloc(sizeof(*query_buffer)))) return -ENOMEM;
    devices_snapshot(query_buffer);
    /* An interrupt may quarantine a resource while formatting. Retry once
     * from retained state, then refuse an incoherent snapshot before copy. */
    if (registry_generation() != query_buffer->generation) devices_snapshot(query_buffer);
    if (registry_generation() != query_buffer->generation) return -EAGAIN;
    return copy_to_user(address, query_buffer, sizeof(*query_buffer));
}
