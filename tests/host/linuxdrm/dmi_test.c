/* SPDX-License-Identifier: GPL-2.0-only
 * Synthetic SMBIOS fixtures for the complete original Linux DMI service.
 * No physical-machine identity is stored in this source or its output. */
#include "port.h"
#include <linux/dmi.h>
#include <drm/drm_drv.h>
extern const struct linuxdrm_module ciuki_test_module_devm;
extern unsigned ciuki_dmi_alloc_count, ciuki_dmi_fail_at;
#define CHECK(c) do { if (!(c)) return -__LINE__; } while (0)
static u8 bios[65536], table[8192], table3[8192];
static size_t used;
static bool enabled, refuse_table;
static unsigned callbacks;
static void put16(u8 *p, u16 v) { p[0] = v; p[1] = v >> 8; }
static void put32(u8 *p, u32 v) { put16(p, v); put16(p + 2, v >> 16); }
static void checksum(u8 *p, unsigned bytes, unsigned slot)
{
    unsigned sum = 0; p[slot] = 0;
    for (unsigned i = 0; i < bytes; i++) sum += p[i];
    p[slot] = -sum;
}
static u8 *record(unsigned type, unsigned length, const char *const *strings, unsigned count)
{
    u8 *p = table + used;
    memset(p, 0, length); p[0] = type; p[1] = length; put16(p + 2, type + 0x100);
    used += length;
    for (unsigned i = 0; i < count; i++) {
        size_t n = strlen(strings[i]) + 1;
        memcpy(table + used, strings[i], n); used += n;
    }
    table[used++] = 0;
    if (!count) table[used++] = 0;
    return p;
}
static void entry2(unsigned major, unsigned minor, unsigned count)
{
    u8 *p = bios + 16;
    memset(p, 0, 32); memcpy(p, "_SM_", 4); p[5] = 31; p[6] = major; p[7] = minor;
    memcpy(p + 16, "_DMI_", 5); put16(p + 22, used); put32(p + 24, 0x200000); put16(p + 28, count);
    p[30] = major << 4 | minor;
    checksum(p + 16, 15, 5); checksum(p, 31, 4);
}
static void entry3(void)
{
    u8 *p = bios + 64;
    memset(p, 0, 32); memcpy(p, "_SM3_", 5); p[6] = 24; p[7] = 3; p[10] = 1;
    put32(p + 12, sizeof(table3)); put32(p + 16, 0x300000); checksum(p, 24, 5);
}
int ciuki_dmi_read(void *ctx, linuxdrm_u64 bus, void *out, size_t bytes)
{
    (void)ctx;
    if (!enabled) return -ENODEV;
    if (bus == 0xf0000 && bytes == sizeof(bios)) memcpy(out, bios, bytes);
    else if (!refuse_table && bus == 0x200000 && bytes <= used) memcpy(out, table, bytes);
    else if (!refuse_table && bus == 0x300000 && bytes <= sizeof(table3)) memcpy(out, table3, bytes);
    else return -EFAULT;
    return 0;
}
static int matched(const struct dmi_system_id *id)
{ callbacks++; return id->driver_data != NULL; }
static int opened(struct linuxdrm_device **dev)
{
    return linuxdrm_bind(&ciuki_test_module_devm,
        &(struct linuxdrm_owner){ .size = sizeof(struct linuxdrm_owner), .name = "DMI fixture" }, dev);
}
static void fixture(void)
{
    memset(bios, 0, sizeof(bios)); memset(table, 0, sizeof(table)); used = 0;
    const char *bios_strings[] = {"Fixture BIOS", "release-one", "03/04/05"};
    u8 *p = record(0, 24, bios_strings, 3); p[4] = 1; p[5] = 2; p[8] = 3;
    p[20] = 2; p[21] = 3; p[22] = 4; p[23] = 5;
    const char *system[] = {"Fixture vendor", "Fixture product", "system-version", "system-serial", "sku", "family"};
    p = record(1, 27, system, 6); for (unsigned i = 4; i < 8; i++) p[i] = i - 3;
    for (unsigned i = 0; i < 16; i++) p[8 + i] = i;
    p[25] = 5; p[26] = 6;
    const char *board[] = {"board-vendor", "board-name", "board-version", "board-serial", "board-tag"};
    p = record(2, 9, board, 5); for (unsigned i = 4; i < 9; i++) p[i] = i - 3;
    const char *chassis[] = {"chassis-vendor", "chassis-version", "chassis-serial", "chassis-tag"};
    p = record(3, 9, chassis, 4); p[4] = 1; p[5] = 0x8a; p[6] = 2; p[7] = 3; p[8] = 4;
    const char *oem[] = {"OEM exact", "second OEM"}; p = record(11, 5, oem, 2); p[4] = 2;
    const char *slot[] = {"PCI-slot"}; p = record(9, 17, slot, 1); p[4] = 1;
    put16(p + 9, 7); put16(p + 13, 1); p[15] = 2; p[16] = 3;
    const char *devname[] = {"integrated-video"}; p = record(10, 6, devname, 1); p[4] = 0x83; p[5] = 1;
    p = record(38, 8, NULL, 0);
    p = record(41, 11, devname, 1); p[4] = 1; p[5] = 0x83; p[6] = 4; put16(p + 7, 5); p[9] = 6; p[10] = 7;
    const char *memory[] = {"DIMM fixture", "BANK fixture"};
    p = record(17, 32, memory, 2); p[16] = 1; p[17] = 2; p[18] = 0x18; put16(p + 12, 0x7fff); put32(p + 28, 1024);
    record(127, 4, NULL, 0); entry2(2, 6, 11);
}
/* fx-intelops round 2: the identity of video_detect.c's first DMI table
 * entry (Acer KAV80, video_detect_force_vendor; an upstream quirk string,
 * not a machine of this project) for linuxdrm/acpi_test.c, bound. */
int ciuki_dmi_quirk_open(struct linuxdrm_device **dev);
int ciuki_dmi_quirk_open(struct linuxdrm_device **dev)
{
    memset(bios, 0, sizeof(bios)); memset(table, 0, sizeof(table)); used = 0;
    const char *system[] = {"Acer", "KAV80"};
    u8 *p = record(1, 8, system, 2); p[4] = 1; p[5] = 2;
    record(127, 4, NULL, 0); entry2(2, 6, 2);
    enabled = true;
    int e = opened(dev);
    return e ? e : (dmi_match(DMI_SYS_VENDOR, "Acer") && dmi_match(DMI_PRODUCT_NAME, "KAV80")) ? 0 : -EINVAL;
}
int ciuki_dmi_tests(void)
{
    struct linuxdrm_device *dev = NULL;
    /* Warm the core's retained PID/IDA metadata before measuring the
     * firmware snapshot, just as the existing generic-device gate does. */
    CHECK(!opened(&dev)); CHECK(!linuxdrm_unbind(dev));
    fixture(); enabled = true;
    u64 baseline = ldrm.stats.allocations_live;
    CHECK(!opened(&dev) && dmi_available);
    const char *expected[DMI_STRING_MAX] = {
        NULL, "Fixture BIOS", "release-one", "03/04/05", "2.3", "4.5", "Fixture vendor", "Fixture product",
        "system-version", "system-serial", "03020100-0504-0706-0809-0a0b0c0d0e0f", "sku", "family",
        "board-vendor", "board-name", "board-version", "board-serial", "board-tag", "chassis-vendor", "10",
        "chassis-version", "chassis-serial", "chassis-tag"
    };
    for (int i = 1; i < DMI_STRING_MAX; i++) CHECK(dmi_match(i, expected[i]));
    CHECK(!dmi_get_system_info(-1) && !dmi_get_system_info(DMI_STRING_MAX));
    CHECK(dmi_match(DMI_NONE, NULL) && !dmi_match(DMI_BIOS_VENDOR, NULL));
    CHECK(dmi_name_in_vendors("board-vendor") && dmi_name_in_serial("serial") && !dmi_name_in_serial("SERIAL"));
    const struct dmi_system_id matches[] = {
        {.callback = matched, .matches = {DMI_MATCH(DMI_SYS_VENDOR, "Fixture"), DMI_EXACT_MATCH(DMI_BOARD_NAME, "board-name")}},
        {.callback = matched, .matches = {DMI_MATCH(DMI_OEM_STRING, "OEM")}}, /* must be exact */
        {.callback = matched, .matches = {DMI_MATCH(DMI_OEM_STRING, "OEM exact")}, .driver_data = (void *)1},
        {.callback = matched, .matches = {DMI_MATCH(DMI_BIOS_VENDOR, "Fixture")}}, {0}
    };
    CHECK(dmi_first_match(matches) == &matches[0] && dmi_check_system(matches) == 2 && callbacks == 2);
    CHECK(!dmi_first_match(&(struct dmi_system_id){0}));
    int year, month, day;
    CHECK(dmi_get_date(DMI_BIOS_DATE, &year, &month, &day) && year == 2005 && month == 3 && day == 4);
    CHECK(dmi_get_bios_year() == 2005);
    const struct dmi_device *slot = dmi_find_device(DMI_DEV_TYPE_DEV_SLOT, "PCI-slot", NULL);
    CHECK(slot && ((const struct dmi_dev_onboard *)slot)->segment == 1);
    CHECK(dmi_find_device(DMI_DEV_TYPE_DEV_ONBOARD, "integrated-video", NULL));
    CHECK(dmi_find_device(DMI_DEV_TYPE_IPMI, NULL, NULL));
    CHECK(dmi_memdev_handle(0) == 0x111 && dmi_memdev_type(0x111) == 0x18 && dmi_memdev_size(0x111) == (1ull << 30));
    const char *bank = NULL, *memory = NULL; dmi_memdev_name(0x111, &bank, &memory);
    CHECK(bank && memory && !strcmp(bank, "BANK fixture") && !strcmp(memory, "DIMM fixture"));
    CHECK(!linuxdrm_unbind(dev) && !dmi_available && !dmi_get_system_info(DMI_SYS_VENDOR));
    CHECK(ldrm.stats.allocations_live <= baseline);
    /* SMBIOS3 wins; its end marker stops the walk despite trailing records. */
    fixture(); entry3(); memcpy(table3, table, used);
    memcpy(table3 + 24, "SMBIOS3 BIOS", 13);
    CHECK(!opened(&dev) && dmi_available && dmi_memdev_handle(0) == 0x111 && dmi_match(DMI_BIOS_VENDOR, "SMBIOS3 BIOS"));
    CHECK(!linuxdrm_unbind(dev));
    /* Invalid high address/entry checksum falls back to the original 2.x path. */
    bios[64 + 20] = 1; checksum(bios + 64, 24, 5);
    CHECK(!opened(&dev) && dmi_match(DMI_SYS_VENDOR, "Fixture vendor")); CHECK(!linuxdrm_unbind(dev));
    fixture(); used = 8; table[1] = 255; entry2(2, 6, 1);
    CHECK(!opened(&dev) && !dmi_get_system_info(DMI_SYS_VENDOR)); CHECK(!linuxdrm_unbind(dev));
    /* No double-NUL terminator, short formatted entry, old UUID byte order,
     * and BIOS release boundary all run the actual original decoder. */
    fixture(); memset(table + used - 2, 'x', 2); entry2(2, 6, 0xffff);
    CHECK(!opened(&dev)); CHECK(!linuxdrm_unbind(dev));
    fixture(); table[1] = 3; CHECK(!opened(&dev) && !dmi_get_system_info(DMI_BIOS_VENDOR)); CHECK(!linuxdrm_unbind(dev));
    fixture(); entry2(2, 5, 11);
    CHECK(!opened(&dev) && dmi_match(DMI_PRODUCT_UUID, "00010203-0405-0607-0809-0a0b0c0d0e0f")); CHECK(!linuxdrm_unbind(dev));
    fixture(); used = 0;
    u8 *short_bios = record(0, 21, NULL, 0); short_bios[20] = 2; entry2(2, 6, 1);
    CHECK(!opened(&dev) && !dmi_get_system_info(DMI_BIOS_RELEASE)); CHECK(!linuxdrm_unbind(dev));
    fixture(); bios[16 + 4]++; /* bad SMBIOS checksum: legacy DMI header still works */
    CHECK(!opened(&dev) && dmi_match(DMI_SYS_VENDOR, "Fixture vendor")); CHECK(!linuxdrm_unbind(dev));
    fixture(); bios[16 + 21]++; /* bad inner DMI checksum: no identity published */
    CHECK(!opened(&dev) && !dmi_available); CHECK(!linuxdrm_unbind(dev));
    fixture(); refuse_table = true;
    CHECK(!opened(&dev) && !dmi_available && !dmi_first_match(matches)); CHECK(!linuxdrm_unbind(dev)); refuse_table = false;
    /* Fail every allocator call made during bind. The snapshot is released
     * before retry; no partial set of identity strings reaches the driver. */
    fixture(); ciuki_dmi_alloc_count = 0;
    CHECK(!opened(&dev)); unsigned allocations = ciuki_dmi_alloc_count; CHECK(!linuxdrm_unbind(dev));
    for (unsigned n = 1; n <= allocations; n++) {
        ciuki_dmi_alloc_count = 0; ciuki_dmi_fail_at = n;
        int e = opened(&dev); ciuki_dmi_fail_at = 0;
        if (!e) CHECK(!linuxdrm_unbind(dev));
        else CHECK(!dev && !dmi_get_system_info(DMI_SYS_VENDOR));
        if (ldrm.stats.allocations_live > baseline)
            pr_err("DMI bind allocation %u failed accounting: %llu vs %llu (result %d)\n", n,
                   (unsigned long long)ldrm.stats.allocations_live, (unsigned long long)baseline, e);
        CHECK(ldrm.stats.allocations_live <= baseline);
        CHECK(!opened(&dev) && dmi_available); CHECK(!linuxdrm_unbind(dev));
    }
    enabled = false;
    CHECK(ldrm.stats.allocations_live <= baseline);
    pr_info("DMI: all identity fields, original OEM/exact/substring callbacks, devices/DIMMs, BIOS2/3 and allocation retry PASS\n");
    return 0;
}
