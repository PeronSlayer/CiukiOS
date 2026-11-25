/* SPDX-License-Identifier: MIT
 * fx-hwevidence: HWMANIFEST.JSON formatting fixtures (tests/host/test_hwledger.py
 * parses the outputs as JSON and runs them through scripts/hwledger.py). */
#include "../../apps/hwreport/hwmanifest.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int names(void *ctx, unsigned bus, unsigned vendor, unsigned device, unsigned sub_vendor, unsigned sub_device, char *out, size_t n)
{
    (void)ctx; (void)sub_vendor; (void)sub_device;
    if (bus == CIUKI_BUS_PCI && vendor == 0x5333 && device == 0x8c2e) { snprintf(out, n, "SuperSavage/IXC 1014"); return 0; }
    return -ENOENT;
}
static struct ciuki_device_record pci(unsigned id, unsigned class_id, unsigned vendor, unsigned device, unsigned sv, unsigned sd,
                                      unsigned rev, unsigned cls, unsigned sub, unsigned state, const char *driver, const char *reason)
{
    struct ciuki_device_record r = {.id = id, .class_id = class_id, .bus_type = CIUKI_BUS_PCI, .bus = 0, .slot = id, .function = 0,
        .vendor = vendor, .device = device, .sub_vendor = sv, .sub_device = sd, .revision = rev, .pci_class = cls, .subclass = sub,
        .state = state};
    snprintf(r.name, sizeof(r.name), "Fixture device %u", id);
    snprintf(r.driver, sizeof(r.driver), "%s", driver);
    snprintf(r.reason, sizeof(r.reason), "%s", reason);
    return r;
}
static const char build_txt[] =
    "schema=1\nsource_commit=f9b6527e9aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\nsource_dirty=0\n"
    "kernel_elf_sha256=1111111111111111111111111111111111111111111111111111111111111111\n"
    "build_manifest_id=2222222222222222222222222222222222222222222222222222222222222222\n"
    "build_date=2026-11-25T01:00:00Z\n";

int main(int argc, char **argv)
{
    assert(argc == 3);
    static struct ciuki_devices_info d;
    static struct ciuki_hardware_info h;
    static struct ciuki_display_info v;
    static struct ciuki_monitor_info m;
    static struct ciuki_power_status w;
    struct ciuki_accel_info e = {.driver = CIUKI_ACCEL_DRIVER_LEGACY_NATIVE, .capabilities = 0x1f, .generation = 3, .operations = 99};
    struct ciuki_net_state n = {.version = CIUKI_NET_VERSION, .size = sizeof(n), .present = 1, .link = 1, .mac = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55}};
    snprintf(n.driver, sizeof(n.driver), "e100");
    d = (struct ciuki_devices_info){.version = CIUKI_DEVICES_VERSION, .size = sizeof(d), .generation = 5, .cpu_family = 6, .cpu_model = 11,
        .cpu_stepping = 1, .cpu_signature = 0x6b1, .driver_count = 1};
    snprintf(d.cpu_vendor, sizeof(d.cpu_vendor), "GenuineIntel");
    snprintf(d.cpu_brand, sizeof(d.cpu_brand), "Intel(R) Pentium(R) III Mobile CPU      1133MHz");
    snprintf(d.boot_options, sizeof(d.boot_options), "secret-boot-option=private");
    d.devices[d.count++] = pci(2, CIUKI_DEVICE_DISPLAY, 0x5333, 0x8c2e, 0x1014, 0x01fc, 0x05, 3, 0, CIUKI_DEVICE_READY, "s3savage", "native");
    d.devices[0].accel_ready = 1; d.devices[0].native_used = 1;
    d.devices[d.count++] = pci(5, CIUKI_DEVICE_SOUND, 0x8086, 0x2485, 0x1014, 0x0222, 0x02, 4, 1, CIUKI_DEVICE_READY, "ac97", "ready");
    d.devices[d.count++] = pci(8, CIUKI_DEVICE_NETWORK, 0x8086, 0x1031, 0x1014, 0x0209, 0x42, 2, 0, CIUKI_DEVICE_QUARANTINED, "e100",
                               "quarantined \"reset\" \\ timeout\x01");
    d.devices[d.count++] = pci(9, CIUKI_DEVICE_DISK, 0x8086, 0x248a, 0x1014, 0x0220, 0x02, 1, 1, CIUKI_DEVICE_READY, "fat",
                               "quarantine C:/Users/alice/Documents/diary.txt");
    d.devices[d.count++] = pci(11, CIUKI_DEVICE_SYSTEM, 0x104c, 0xac55, 0x1014, 0x0512, 0x01, 6, 7, CIUKI_DEVICE_ABSENT, "", "no driver");
    struct ciuki_device_record u = {.id = 20, .class_id = CIUKI_DEVICE_MOUSE, .bus_type = CIUKI_BUS_USB, .bus = 1, .slot = 2, .vendor = 0x046d,
        .device = 0xc52b, .pci_class = 3, .state = CIUKI_DEVICE_READY};
    snprintf(u.driver, sizeof(u.driver), "usbhid"); snprintf(u.name, sizeof(u.name), "USB Receiver");
    d.devices[d.count++] = u;
    snprintf(d.drivers[0].name, sizeof(d.drivers[0].name), "s3savage"); d.drivers[0].bound_devices = 1;
    h = (struct ciuki_hardware_info){.version = CIUKI_HARDWARE_VERSION, .size = sizeof(h), .cpuid_edx = 0x0383f9ff, .smbios_valid = 1,
        .memmap_source = 1, .memmap_count = 6};
    h.memory_bytes[1] = 520093696;
    snprintf(h.vendor, sizeof(h.vendor), "IBM"); snprintf(h.product, sizeof(h.product), "2647LG1");
    snprintf(h.bios_vendor, sizeof(h.bios_vendor), "IBM"); snprintf(h.bios_version, sizeof(h.bios_version), "1AET66WW (1.14 )");
    snprintf(h.bios_date, sizeof(h.bios_date), "06/18/2003"); snprintf(h.build_id, sizeof(h.build_id), "ciukios-f0 fixture");
    v = (struct ciuki_display_info){.version = CIUKI_DISPLAY_VERSION, .size = sizeof(v), .width = 1024, .height = 768, .bpp = 16,
        .vram_bytes = 16u << 20, .vbe_version = 0x300, .pci_vendor = 0x5333, .pci_device = 0x8c2e, .pci_class = 3, .mode_count = 2};
    snprintf(v.oem, sizeof(v.oem), "S3 Incorporated. Twister BIOS"); snprintf(v.product, sizeof(v.product), "SuperSavage");
    m = (struct ciuki_monitor_info){.version = CIUKI_MONITOR_VERSION, .size = sizeof(m), .flags = CIUKI_MONITOR_EDID_VALID | CIUKI_MONITOR_PANEL,
        .product = 0x2010, .serial = 0x7654321u, .manufacture_week = 33, .manufacture_year = 2002, .minimum_hz = 50, .maximum_hz = 75,
        .timing_count = 4, .native_width = 1024, .native_height = 768};
    memcpy(m.manufacturer, "IBM", 4); snprintf(m.name, sizeof(m.name), "ThinkPad LCD");
    for (unsigned i = 0; i < sizeof(m.edid); i++) m.edid[i] = 0xab;
    w = (struct ciuki_power_status){.version = CIUKI_POWER_VERSION, .size = sizeof(w), .provider = CIUKI_POWER_PROVIDER_APM, .battery_count = 1};
    struct hr_source s = {.devices = &d, .hardware = &h, .display = &v, .engine = &e, .network = &n, .power = &w, .monitor = &m,
        .build_txt = build_txt, .build_length = sizeof(build_txt) - 1, .device_name = names};

    static char out[HR_MANIFEST_MAX];
    size_t length = 0;
    assert(hr_manifest_format(&s, out, sizeof(out), &length) == 0 && length == strlen(out));
    /* Exclusions: EDID serial (decimal and hex), raw EDID, boot options, MAC, the FAT quarantine reason. */
    assert(!strstr(out, "124076833") && !strstr(out, "7654321") && !strstr(out, "abab") && !strstr(out, "secret"));
    assert(!strstr(out, "alice") && !strstr(out, "diary") && !strstr(out, "00:11:22") && !strstr(out, "001122"));
    assert(!strstr(out, "\x01") && strstr(out, "\"binding\":\"withheld\"") && strstr(out, "quarantined ?reset? ? timeout?"));
    assert(strstr(out, "\"name\":\"SuperSavage/IXC 1014\"") && strstr(out, "\"subsystem_vendor\":\"1014\",\"subsystem_device\":\"01fc\""));
    FILE *f = fopen(argv[1], "wb"); assert(f && fwrite(out, 1, length, f) == length && !fclose(f));
    /* Exactly fitting buffer, one byte short, tiny buffer. */
    static char exact[HR_MANIFEST_MAX];
    size_t again = 0;
    assert(hr_manifest_format(&s, exact, length + 1, &again) == 0 && again == length && !memcmp(exact, out, length));
    assert(hr_manifest_format(&s, exact, length, &again) == -ENOSPC && !exact[0] && again == 0);
    assert(hr_manifest_format(&s, exact, 64, &again) == -ENOSPC && !exact[0]);
    /* Invalid records are refused, not guessed. */
    d.version = 1; assert(hr_manifest_format(&s, out, sizeof(out), &length) == -EINVAL); d.version = CIUKI_DEVICES_VERSION;
    d.count = CIUKI_DEVICES_MAX + 1; assert(hr_manifest_format(&s, out, sizeof(out), &length) == -EINVAL); d.count = 1;
    h.size = 4; assert(hr_manifest_format(&s, out, sizeof(out), &length) == -EINVAL);
    assert(hr_manifest_format(NULL, out, sizeof(out), &length) == -EINVAL && hr_manifest_format(&s, NULL, 4, &length) == -EINVAL);
    /* Nothing available: every section null, no invented values; a malformed BUILD.TXT is named, not quoted. */
    struct hr_source empty = {.build_txt = "schema=2\n", .build_length = 9};
    assert(hr_manifest_format(&empty, out, sizeof(out), &length) == 0);
    assert(strstr(out, "\"build_txt\":\"malformed\"") && !strstr(out, "schema=2") && strstr(out, "\"cpu\":null"));
    f = fopen(argv[2], "wb"); assert(f && fwrite(out, 1, length, f) == length && !fclose(f));
    struct hr_source missing = {.build_error = -ENOENT};
    assert(hr_manifest_format(&missing, out, sizeof(out), &length) == 0 && strstr(out, "\"build_txt\":\"missing\""));
    puts("hwmanifest: PASS");
    return 0;
}
