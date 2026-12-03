/* SPDX-License-Identifier: MIT
 * fx-hwevidence machine-readable hardware manifest (hwmanifest.h).
 * Sources: PCI Local Bus Specification 3.0 section 6.2.1 (vendor, device,
 * revision, class code) and 6.2.4 (subsystem vendor/subsystem ID at 2Ch/2Eh);
 * Microsoft "Identifiers for PCI Devices" (VEN/DEV/SUBSYS/REV, most specific
 * first); VESA E-EDID: bytes 08h-0Bh manufacturer/product, 0Ch-0Fh serial
 * number (never exported; Linux include/drm/drm_edid.h struct edid); DMTF
 * SMBIOS 2.5 type 0/1 identity strings (serials and UUID are not collected
 * by call 76); Intel SDM CPUID leaf 01h EAX/ECX/EDX. */
#include "hwmanifest.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

struct json { char *p; size_t n, cap; int error; };
static void put(struct json *j, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(struct json *j, const char *fmt, ...)
{
    if (j->error) return;
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(j->p + j->n, j->cap - j->n, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= j->cap - j->n) { j->error = -ENOSPC; return; }
    j->n += (size_t)n;
}
/* A bounded C string as a JSON string: printable ASCII only; '"', '\\' and
 * every other byte become '?'. An empty field is null (unknown, not ""). */
static void str(struct json *j, const char *s, size_t cap)
{
    size_t n = 0;
    while (n < cap && s[n]) n++;
    while (n && s[n - 1] == ' ') n--;
    size_t first = 0;
    while (first < n && s[first] == ' ') first++;
    if (first == n) { put(j, "null"); return; }
    put(j, "\"");
    for (size_t i = first; i < n && !j->error; i++) {
        unsigned c = (unsigned char)s[i];
        if (j->n + 2 >= j->cap) { j->error = -ENOSPC; break; }
        j->p[j->n++] = c >= 32 && c < 127 && c != '"' && c != '\\' ? (char)c : '?';
        j->p[j->n] = 0;
    }
    put(j, "\"");
}
static void key_str(struct json *j, const char *key, const char *s, size_t cap)
{ put(j, "\"%s\":", key); str(j, s, cap); }

static const char *const state_names[] = {"ready", "absent", "quarantined", "firmware_first"};
static const char *const class_names[] = {"system", "display", "keyboard", "mouse", "disk", "cdrom", "sound", "network", "port", "pcmcia"};
static const char *const bus_names[] = {"legacy", "pci", "loader", "usb", "pcmcia"};

static void build(struct json *j, const struct hr_source *s)
{
    static const char *const status[] = {"ok", "missing", "oversized", "unreadable", "unavailable", "malformed"};
    struct hr_build b; hr_build_parse(s, &b);
    put(j, "\"build\":{");
    if (s->hardware) key_str(j, "kernel_build", s->hardware->build_id, sizeof(s->hardware->build_id));
    else put(j, "\"kernel_build\":null");
    put(j, ",\"build_txt\":\"%s\"", b.status < 6 ? status[b.status] : "malformed");
    if (b.status == HR_BUILD_OK) {
        put(j, ",\"source_commit\":\"%s\",\"source_dirty\":", b.commit);
        if (b.has_dirty) put(j, "\"%s\"", b.dirty); else put(j, "null");
        put(j, ",\"kernel_elf_sha256\":\"%s\",\"build_manifest_id\":\"%s\",\"build_date\":\"%s\"", b.kernel, b.manifest, b.date);
    }
    put(j, "},\n");
}
static void cpu(struct json *j, const struct ciuki_devices_info *d, const struct ciuki_hardware_info *h)
{
    put(j, "\"cpu\":");
    if (!d) { put(j, "null,\n"); return; }
    put(j, "{"); key_str(j, "vendor", d->cpu_vendor, sizeof(d->cpu_vendor));
    put(j, ","); key_str(j, "brand", d->cpu_brand, sizeof(d->cpu_brand));
    put(j, ",\"family\":%u,\"model\":%u,\"stepping\":%u,\"signature\":\"%08x\",\"brand_index\":%u,\"extended_max\":\"%08x\"",
        d->cpu_family, d->cpu_model, d->cpu_stepping, (unsigned)d->cpu_signature, d->cpu_brand_index, (unsigned)d->cpu_extended_max);
    if (h) put(j, ",\"features_edx\":\"%08x\",\"features_ecx\":\"%08x\"", (unsigned)h->cpuid_edx, (unsigned)h->cpuid_ecx);
    else put(j, ",\"features_edx\":null,\"features_ecx\":null");
    put(j, ",\"cache\":{\"source\":%u,\"l1d_kb\":%u,\"l1i_kb\":%u,\"l2_kb\":%u,\"l3_kb\":%u}},\n",
        d->cpu_cache_source, d->cpu_cache_l1d_kb, d->cpu_cache_l1i_kb, d->cpu_cache_l2_kb, d->cpu_cache_l3_kb);
}
static void memory_smbios(struct json *j, const struct ciuki_hardware_info *h)
{
    if (!h) { put(j, "\"memory\":null,\n\"smbios\":null,\n"); return; }
    put(j, "\"memory\":{\"source\":%u,\"ranges\":%u,\"unknown\":%llu,\"usable\":%llu,\"reserved\":%llu,"
        "\"acpi_reclaim\":%llu,\"acpi_nvs\":%llu,\"bad\":%llu},\n", h->memmap_source, h->memmap_count,
        (unsigned long long)h->memory_bytes[0], (unsigned long long)h->memory_bytes[1], (unsigned long long)h->memory_bytes[2],
        (unsigned long long)h->memory_bytes[3], (unsigned long long)h->memory_bytes[4], (unsigned long long)h->memory_bytes[5]);
    if (!h->smbios_valid) { put(j, "\"smbios\":null,\n"); return; }
    put(j, "\"smbios\":{"); key_str(j, "vendor", h->vendor, sizeof(h->vendor));
    put(j, ","); key_str(j, "product", h->product, sizeof(h->product));
    put(j, ","); key_str(j, "bios_vendor", h->bios_vendor, sizeof(h->bios_vendor));
    put(j, ","); key_str(j, "bios_version", h->bios_version, sizeof(h->bios_version));
    put(j, ","); key_str(j, "bios_date", h->bios_date, sizeof(h->bios_date));
    put(j, "},\n");
}
static void display(struct json *j, const struct hr_source *s)
{
    const struct ciuki_display_info *v = s->display;
    put(j, "\"display\":");
    if (!v) { put(j, "null,\n"); return; }
    put(j, "{\"pci_vendor\":\"%04x\",\"pci_device\":\"%04x\",\"vbe_version\":\"%04x\",\"vram_bytes\":%u,", v->pci_vendor,
        v->pci_device, (unsigned)v->vbe_version & 0xffffu, v->vram_bytes);
    key_str(j, "oem", v->oem, sizeof(v->oem)); put(j, ","); key_str(j, "vendor", v->vendor, sizeof(v->vendor));
    put(j, ","); key_str(j, "product", v->product, sizeof(v->product));
    put(j, ",\"mode\":[%u,%u,%u],\"mode_count\":%u", v->width, v->height, v->bpp,
        v->mode_count <= CIUKI_DISPLAY_MAX_MODES ? v->mode_count : 0);
    const struct ciuki_accel_info *e = s->engine;
    if (e) put(j, ",\"engine\":{\"driver\":%u,\"capabilities\":\"%08x\",\"quarantined\":%u,\"generation\":%u,"
        "\"operations\":%llu,\"fallbacks\":%llu,\"path\":\"%s\"}", e->driver, e->capabilities, e->quarantined, e->generation,
        (unsigned long long)e->operations, (unsigned long long)e->fallbacks,
        e->driver == CIUKI_ACCEL_DRIVER_NONE || e->quarantined || !e->capabilities ? "software" : "hardware");
    else put(j, ",\"engine\":null");
    const struct ciuki_monitor_info *m = s->monitor;
    if (!m || m->version != CIUKI_MONITOR_VERSION || m->size != sizeof(*m)) { put(j, ",\"monitor\":null},\n"); return; }
    /* The EDID serial (bytes 0Ch-0Fh), the raw block and week+year together
     * identify one physical monitor: only the year is kept. */
    put(j, ",\"monitor\":{\"flags\":\"%08x\",\"edid_valid\":%s,\"panel\":%s,", m->flags,
        m->flags & CIUKI_MONITOR_EDID_VALID ? "true" : "false", m->flags & CIUKI_MONITOR_PANEL ? "true" : "false");
    key_str(j, "manufacturer", m->manufacturer, sizeof(m->manufacturer));
    put(j, ",\"product\":\"%04x\",", (unsigned)m->product & 0xffffu);
    key_str(j, "name", m->name, sizeof(m->name));
    put(j, ",\"year\":%u,\"hz\":[%u,%u],\"native\":[%u,%u],\"timings\":%u}},\n", m->manufacture_year, m->minimum_hz, m->maximum_hz,
        m->native_width, m->native_height, m->timing_count <= CIUKI_MONITOR_MAX_TIMINGS ? m->timing_count : 0);
}
static void device(struct json *j, const struct hr_source *s, const struct ciuki_device_record *r)
{
    const char *bus = r->bus_type < 5 ? bus_names[r->bus_type] : "unknown";
    put(j, "{\"id\":%u,\"bus\":\"%s\",\"location\":\"%02x:%02x.%u\",\"vendor\":\"%04x\",\"device\":\"%04x\","
        "\"subsystem_vendor\":\"%04x\",\"subsystem_device\":\"%04x\",\"revision\":\"%02x\",\"class\":\"%02x%02x%02x\",", r->id, bus,
        r->bus & 0xffu, r->slot & 0xffu, r->function & 7u, r->vendor & 0xffffu, r->device & 0xffffu, r->sub_vendor & 0xffffu,
        r->sub_device & 0xffffu, r->revision & 0xffu, r->pci_class & 0xffu, r->subclass & 0xffu, r->prog_if & 0xffu);
    put(j, "\"kind\":\"%s\",\"state\":", r->class_id < CIUKI_DEVICE_CLASSES ? class_names[r->class_id] : "unknown");
    if (r->state < 4) put(j, "\"%s\"", state_names[r->state]); else put(j, "\"state-%u\"", r->state);
    put(j, ",\"flags\":\"%x\",", r->flags);
    char name[128] = {0};
    if (s->device_name && (r->bus_type == CIUKI_BUS_PCI || r->bus_type == CIUKI_BUS_USB) &&
        !s->device_name(s->ctx, r->bus_type, r->vendor, r->device, r->sub_vendor, r->sub_device, name, sizeof(name)))
        key_str(j, "name", name, sizeof(name));
    else key_str(j, "name", r->name, sizeof(r->name));
    put(j, ","); key_str(j, "driver", r->driver, sizeof(r->driver));
    put(j, ","); key_str(j, "driver_name", r->driver_display_name, sizeof(r->driver_display_name));
    /* report.c binding(): a live FAT quarantine reason can embed a user file name. */
    put(j, ",");
    if (r->class_id == CIUKI_DEVICE_DISK && !strncmp(r->driver, "fat", 3)) put(j, "\"binding\":\"withheld\"");
    else key_str(j, "binding", r->reason, sizeof(r->reason));
    put(j, ",\"accel_ready\":%u,\"native_used\":%u,\"cpu_ready\":%u}", r->accel_ready, r->native_used, r->cpu_ready);
}
int hr_manifest_format(const struct hr_source *s, char *out, size_t cap, size_t *length)
{
    if (!s || !out || !cap || !length) return -EINVAL;
    *length = 0; out[0] = 0;
    const struct ciuki_devices_info *d = s->devices;
    const struct ciuki_hardware_info *h = s->hardware;
    if (d && (d->version != CIUKI_DEVICES_VERSION || d->size != sizeof(*d) || d->count > CIUKI_DEVICES_MAX ||
              d->driver_count > CIUKI_DRIVERS_MAX)) return -EINVAL;
    if (h && (h->version != CIUKI_HARDWARE_VERSION || h->size != sizeof(*h))) return -EINVAL;
    struct json j = {out, 0, cap, 0};
    put(&j, "{\"schema\":\"" HR_MANIFEST_SCHEMA "\",\n");
    build(&j, s);
    cpu(&j, d, h);
    memory_smbios(&j, h);
    display(&j, s);
    const struct ciuki_net_state *n = s->network;
    if (n) { put(&j, "\"network\":{\"present\":%u,", n->present); key_str(&j, "driver", n->driver, sizeof(n->driver));
             put(&j, ",\"link\":%u,\"state\":%u},\n", n->link, n->state); }
    else put(&j, "\"network\":null,\n");
    const struct ciuki_power_status *w = s->power;
    if (w && w->version == CIUKI_POWER_VERSION && w->size == sizeof(*w) && w->battery_count <= CIUKI_POWER_BATTERIES)
        put(&j, "\"power\":{\"provider\":\"%s\",\"ownership\":%u,\"error\":%u,\"batteries\":%u},\n",
            w->provider == CIUKI_POWER_PROVIDER_ACPI ? "acpi" : w->provider == CIUKI_POWER_PROVIDER_APM ? "apm" : "none",
            w->ownership, w->error, w->battery_count);
    else put(&j, "\"power\":null,\n");
    if (!d) put(&j, "\"inventory\":null,\n\"devices\":[],\n\"drivers\":[],\n\"failures\":[");
    else {
        put(&j, "\"inventory\":{\"generation\":%u,\"flags\":\"%x\",\"truncated\":%s,\"count\":%u},\n\"devices\":[\n",
            d->generation, d->flags, d->flags & CIUKI_DEVICES_TRUNCATED ? "true" : "false", d->count);
        for (unsigned i = 0; i < d->count; i++) { device(&j, s, &d->devices[i]); put(&j, i + 1 < d->count ? ",\n" : "\n"); }
        put(&j, "],\n\"drivers\":[\n");
        for (unsigned i = 0; i < d->driver_count; i++) {
            const struct ciuki_driver_record *r = &d->drivers[i];
            put(&j, "{"); key_str(&j, "name", r->name, sizeof(r->name));
            put(&j, ","); key_str(&j, "build", r->build, sizeof(r->build));
            put(&j, ",\"bound\":%u,\"state\":%u}%s\n", r->bound_devices, r->state, i + 1 < d->driver_count ? "," : "");
        }
        /* Failures: a device the kernel quarantined or found absent, with its
         * driver and binding reason. A device without a driver is not a
         * failure here; the host ledger reports it as unowned/unknown. */
        put(&j, "],\n\"failures\":[");
        unsigned listed = 0;
        for (unsigned i = 0; i < d->count; i++) {
            const struct ciuki_device_record *r = &d->devices[i];
            if (r->state != CIUKI_DEVICE_QUARANTINED && r->state != CIUKI_DEVICE_ABSENT) continue;
            put(&j, "%s\n{\"id\":%u,\"kind\":\"device\",\"state\":\"%s\",", listed++ ? "," : "", r->id, state_names[r->state]);
            key_str(&j, "driver", r->driver, sizeof(r->driver)); put(&j, ",");
            if (r->class_id == CIUKI_DEVICE_DISK && !strncmp(r->driver, "fat", 3)) put(&j, "\"reason\":\"withheld\"}");
            else { key_str(&j, "reason", r->reason, sizeof(r->reason)); put(&j, "}"); }
        }
        if (s->engine && s->engine->quarantined)
            put(&j, "%s\n{\"id\":null,\"kind\":\"display_engine\",\"state\":\"quarantined\",\"driver\":null,\"reason\":null}",
                listed++ ? "," : "");
        if (listed) put(&j, "\n");
    }
    put(&j, "]}\n");
    if (j.error) { out[0] = 0; return j.error; }
    *length = j.n; return 0;
}
