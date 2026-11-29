/* SPDX-License-Identifier: MIT
 * Whole original v3.3 monitoring drivers with the production private
 * I2C/sysfs/hwmon services. Register models, not physical sensor evidence.
 */
#include "port.h"
#include "nouveau_drv.h"
#include "nouveau_pm.h"
extern void *malloc(size_t);
extern void free(void *);
extern int printf(const char *, ...);
extern void abort(void);
extern int fflush(void *);
#define CHECK(c) do { if (!(c)) { printf("FAIL line %u: %s\n", __LINE__, #c); fflush(NULL); abort(); } } while (0)
static struct ciuki_nv_port port;
static struct i2c_adapter adapter;
static u8 registers[128][256], selected[128];
static unsigned live, calls, fail_at, transfers, writes, present, sensor_kind;
static int error, short_xfer;
static u64 now;
static const char *const names[] = {"w83l785ts", "w83781d", "adt7473", "f75375", "lm99"};
static const unsigned addresses[] = {0x2d, 0x2d, 0x2e, 0x2e, 0x4c};
static void *alloc(void *ctx, size_t bytes)
{ (void)ctx; if (++calls == fail_at) return NULL; void *p = malloc(bytes); if (p) live++; return p; }
static void release(void *ctx, void *p)
{ (void)ctx; if (p) { CHECK(live); live--; free(p); } }
static u64 clock_ns(void *ctx) { (void)ctx; return now; }
static void delay(void *ctx, unsigned us) { (void)ctx; now += (u64)us * 1000; }
static struct nv_mesa_environment platform_state;
static unsigned notifications;
static int platform_error;
static int environment(void *ctx, struct nv_mesa_environment *out)
{ (void)ctx; if (platform_error) return platform_error; *out = platform_state; return 0; }
static const struct nv_mesa_io io = {.alloc = alloc, .free = release, .now_ns = clock_ns, .delay_us = delay, .environment = environment};
static u32 functionality(struct i2c_adapter *a) { (void)a; return I2C_FUNC_I2C | I2C_FUNC_SMBUS_EMUL; }
static int xfer(struct i2c_adapter *a, struct i2c_msg *msgs, int count)
{
    CHECK(a == &adapter); transfers++;
    if (error) return error;
    if (short_xfer) return count - 1;
    for (int i = 0; i < count; i++) {
        struct i2c_msg *m = &msgs[i];
        if (m->addr != present && !(sensor_kind == 1 && (m->addr == 0x48 || m->addr == 0x49))) return -ENXIO;
        if (m->flags & I2C_M_RD) {
            CHECK(m->len <= 3);
            for (unsigned j = 0; j < m->len; j++) {
                u8 reg = selected[m->addr] + j;
                m->buf[j] = sensor_kind == 1 && m->addr == present && reg == 0x4f ?
                    ((registers[m->addr][0x4e] & 0x80) ? 0x5c : 0xa3) : registers[m->addr][reg];
            }
        } else if (m->len) {
            CHECK(m->len <= 4); selected[m->addr] = m->buf[0];
            for (unsigned j = 1; j < m->len; j++) { registers[m->addr][m->buf[0] + j - 1] = m->buf[j]; writes++; }
        }
    }
    return count;
}
static const struct i2c_algorithm algo = {.master_xfer = xfer, .functionality = functionality};
static void init(unsigned kind)
{
    CHECK(!live && !port.allocations);
    memset(&port, 0, sizeof(port)); memset(&adapter, 0, sizeof(adapter));
    memset(registers, 0, sizeof(registers)); memset(selected, 0, sizeof(selected));
    sensor_kind = kind; present = addresses[kind]; error = short_xfer = 0; fail_at = 0;
    now = 10000000000ULL; calls = transfers = writes = 0;
    port.io = &io; INIT_LIST_HEAD(&port.works); ciuki_nv_enter(&port);
    CHECK(!ciuki_nv_i2c_init(&port));
    adapter.algo = &algo; CHECK(!i2c_add_adapter(&adapter));
    u8 *r = registers[present];
    if (kind == 0) { r[0x4d] = 0x5c; r[0x4c] = 0xa3; r[0x4e] = 0x70; r[0x27] = 42; r[0x53] = 90; }
    if (kind == 1) { r[0x48] = present; r[0x58] = 0x10; r[0x4a] = 0x10; r[0x27] = 42; }
    if (kind == 2) { r[0x3d] = 0x73; r[0x3e] = 0x41; r[0x3f] = 0x68; r[0x25] = 42 + 64; r[0x26] = 42 + 64; r[0x27] = 42 + 64; }
    if (kind == 3) { r[0x5d] = 0x19; r[0x5e] = 0x34; r[0x5a] = 3; r[0x5b] = 6; r[0x14] = 42; r[0x15] = 51; }
    if (kind == 4) { r[0xfe] = 1; r[0xff] = 0x30; r[0] = 42; r[1] = 35; }
}
static struct i2c_client *make(unsigned kind)
{
    struct i2c_board_info info = {.addr = addresses[kind]};
    strlcpy(info.type, names[kind], sizeof(info.type));
    CHECK(!request_module("i2c:%s", names[kind]));
    return i2c_new_device(&adapter, &info);
}
static uint32_t find(const char *name)
{
    struct nv_mesa_attribute a; uint32_t after = 0;
    while (!ciuki_nv_attribute_next(&port, after, &a)) {
        CHECK(a.id > after); after = a.id;
        if (!strcmp(a.name, name)) return a.id;
    }
    return 0;
}
static void cleanup(void)
{
    fail_at = 0; error = short_xfer = 0;
    ciuki_nv_i2c_fini(&port);
    CHECK(list_empty(&port.attributes) && list_empty(&port.hwmon_devices));
    ciuki_nv_monitor_fini(&port);
    CHECK(!live && !port.allocations);
}
static void sensors(void)
{
    for (unsigned kind = 0; kind < ARRAY_SIZE(names); kind++) {
        init(kind);
        struct i2c_client *c = make(kind); CHECK(c && c->driver && c->dev.driver_data);
        CHECK(!list_empty(&port.hwmon_devices));
        uint32_t id = find("temp1_input"); CHECK(id);
        char out[64] = "unchanged";
        int ret = ciuki_nv_attribute_read(&port, id, out, sizeof(out));
        if (ret < 0 || strcmp(out, "42000\n")) printf("sensor=%s value=%s ret=%d\n", names[kind], out, ret);
        CHECK(ret == 6 && !strcmp(out, "42000\n"));
        if (kind == 4) {
            uint32_t remote = find("temp2_input"); CHECK(remote);
            CHECK(ciuki_nv_attribute_read(&port, remote, out, sizeof(out)) == 6 && !strcmp(out, "51000\n"));
        }
        CHECK(ciuki_nv_attribute_read(&port, id, out, 1) == -ENOSPC);
        CHECK(!i2c_new_dummy(&adapter, present));
        unsigned before = transfers; port.pci_d3 = true;
        CHECK(ciuki_nv_attribute_read(&port, id, out, sizeof(out)) == -EBUSY && transfers == before);
        port.pci_d3 = false; port.lost = 1;
        CHECK(ciuki_nv_attribute_read(&port, id, out, sizeof(out)) == -EIO && transfers == before);
        port.lost = 0;
        now += 100000000000ULL; error = -ENXIO;
        strlcpy(out, "unchanged", sizeof(out));
        ret = ciuki_nv_attribute_read(&port, id, out, sizeof(out));
        if (ret != -EIO || strcmp(out, "unchanged")) printf("error read %s ret=%d value=%s latch=%d now=%llu transfers=%u\n", names[kind], ret, out, port.i2c_error, now, transfers);
        CHECK(ret == -EIO && !strcmp(out, "unchanged"));
        error = 0;
        CHECK(ciuki_nv_attribute_read(&port, id, out, sizeof(out)) == 6 && !strcmp(out, "42000\n"));
        i2c_unregister_device(c);
        CHECK(list_empty(&port.attributes));
        CHECK(ciuki_nv_attribute_read(&port, id, out, sizeof(out)) == -ENOENT);
        c = make(kind); CHECK(c && c->driver && find("temp1_input") > id);
        cleanup();
        printf("monitor %s: original detect/probe, millidegrees, copied attributes, stale IDs, D3/loss/I2C errors and teardown PASS\n", names[kind]);
    }
}
static void refusals(void)
{
    for (unsigned kind = 0; kind < ARRAY_SIZE(names); kind++) {
        unsigned points = 0;
        for (unsigned point = 1; point < 250; point++) {
            init(kind); calls = 0; fail_at = point;
            struct i2c_client *c = make(kind);
            bool injected = calls >= point;
            if (c) { CHECK(!injected || !c->driver); i2c_unregister_device(c); }
            cleanup();
            if (!injected) break;
            points++;
        }
        CHECK(points >= 5 && points < 249);
        printf("monitor %s: %u client/data/subclient/attribute/group/hwmon allocation failures unwind PASS\n", names[kind], points);
        init(kind); memset(registers[present], 0xff, 256);
        struct i2c_client *c = make(kind); CHECK(c && !c->driver && list_empty(&port.attributes));
        i2c_unregister_device(c); cleanup();
        init(kind); error = -EIO;
        c = make(kind); CHECK(c && !c->driver && list_empty(&port.attributes));
        i2c_unregister_device(c); cleanup();
    }
}
static void detected_alias(void)
{
    init(4); registers[present][0xff] = 0x20; /* Original detector identifies LM90. */
    struct i2c_client *c = make(4); /* nouveau requests its LM99 alias. */
    CHECK(c && c->driver && !strcmp(c->name, "lm90"));
    char out[64];
    uint32_t remote = find("temp2_input"); CHECK(remote);
    CHECK(ciuki_nv_attribute_read(&port, remote, out, sizeof(out)) == 6 && !strcmp(out, "35000\n"));
    /* LM99's +16 C correction must not leak into the detected LM90. */
    cleanup();
    printf("monitor: detected same-driver ID replaces requested alias; original LM90 remote units PASS\n");
}
static ssize_t show(struct device *d, struct device_attribute *a, char *out)
{ (void)d; (void)a; return snprintf(out, PAGE_SIZE, "7\n"); }
static DEVICE_ATTR(alpha, 0444, show, NULL);
static DEVICE_ATTR(beta, 0444, show, NULL);
static void groups(void)
{
    init(0); struct device d = {0};
    struct attribute *attrs[] = {&dev_attr_alpha.attr, &dev_attr_beta.attr, NULL};
    const struct attribute_group group = {.attrs = attrs};
    CHECK(!device_create_file(&d, &dev_attr_beta));
    CHECK(sysfs_create_group(&d.kobj, &group) == -EEXIST);
    CHECK(!find("alpha") && find("beta")); /* failed group keeps the existing file */
    device_remove_file(&d, &dev_attr_beta);
    CHECK(!sysfs_create_group(&d.kobj, &group));
    CHECK(sysfs_create_group(&d.kobj, &group) == -EEXIST && find("alpha") && find("beta"));
    CHECK(!sysfs_chmod_file(&d.kobj, &dev_attr_alpha.attr, 0200));
    char out[16]; CHECK(ciuki_nv_attribute_read(&port, find("alpha"), out, sizeof(out)) == -EACCES);
    sysfs_remove_group(&d.kobj, &group); cleanup();
    long s; unsigned long u;
    CHECK(!kstrtol("-42\n", 10, &s) && s == -42);
    CHECK(!kstrtoul("+0x2a\n", 0, &u) && u == 42);
    CHECK(kstrtoul("-1", 10, &u) == -EINVAL && kstrtol("42junk", 10, &s) == -EINVAL);
    CHECK(kstrtoul("999999999999999999999999999", 10, &u) == -ERANGE);
    CHECK(kstrtol("", 10, &s) == -EINVAL && kstrtol("+", 10, &s) == -EINVAL);
    printf("monitor: atomic attribute groups, duplicate preservation, chmod, checked parsers PASS\n");
}
static void smbus(void)
{
    init(0); struct i2c_client c = {.adapter = &adapter, .addr = present};
    registers[present][0x70] = 0x12; registers[present][0x71] = 0x34;
    CHECK(i2c_smbus_read_word_data(&c, 0x70) == 0x3412);
    CHECK(i2c_smbus_read_word_swapped(&c, 0x70) == 0x1234);
    CHECK(!i2c_smbus_write_word_swapped(&c, 0x70, 0x5678));
    CHECK(registers[present][0x70] == 0x56 && registers[present][0x71] == 0x78);
    short_xfer = 1; CHECK(i2c_smbus_read_word_swapped(&c, 0x70) == -EIO);
    short_xfer = 0; error = -ENXIO; CHECK(i2c_smbus_read_byte_data(&c, 0x70) == -ENXIO);
    error = 0; c.flags = I2C_CLIENT_PEC; CHECK(i2c_smbus_read_word_data(&c, 0x70) == -EBADMSG);
    cleanup(); printf("monitor: SMBus byte/word endian, short-transfer/negative errors and PEC mismatch PASS\n");
}
static int notify(struct notifier_block *nb, unsigned long value, void *data)
{
    (void)nb; (void)value;
    struct acpi_bus_event *event = data;
    CHECK(!strcmp(event->device_class, "ac_adapter") && event->data <= 2);
    CHECK(power_supply_is_system_supplied() == (event->data != 0));
    notifications++;
    return NOTIFY_OK;
}
static void platform(void)
{
    init(0); notifications = 0; platform_error = 0;
    platform_state = (struct nv_mesa_environment){.power_provider = 1, .ac = 1,
        .backlight_method = 1, .backlight_current = 3, .backlight_percent = 43};
    ciuki_nv_environment_init(&port);
    struct notifier_block nb = {.notifier_call = notify};
    CHECK(!register_acpi_notifier(&nb) && register_acpi_notifier(&nb) == -EBUSY);
    char out[64] = "unchanged";
    uint32_t ac = find("platform_ac"), bright = find("platform_brightness_percent");
    CHECK(ac && bright && ciuki_nv_attribute_read(&port, ac, out, sizeof(out)) == 2 && !strcmp(out, "1\n"));
    CHECK(ciuki_nv_attribute_read(&port, bright, out, sizeof(out)) == 3 && !strcmp(out, "43\n"));
    platform_state.ac = 0; ciuki_nv_environment_poll(&port); CHECK(notifications == 1);
    ciuki_nv_environment_poll(&port); CHECK(notifications == 1);
    platform_state.ac = UINT32_MAX;
    CHECK(ciuki_nv_attribute_read(&port, ac, out, sizeof(out)) == -ENODATA && notifications == 1);
    platform_state.ac = 1; platform_state.power_error = -EIO;
    CHECK(ciuki_nv_attribute_read(&port, ac, out, sizeof(out)) == -EIO && notifications == 1);
    platform_state.backlight_method = 0;
    CHECK(ciuki_nv_attribute_read(&port, bright, out, sizeof(out)) == -ENODEV);
    platform_error = -ENODEV;
    CHECK(ciuki_nv_attribute_read(&port, ac, out, sizeof(out)) == -ENODEV && !port.environment_valid);
    CHECK(!unregister_acpi_notifier(&nb) && unregister_acpi_notifier(&nb) == -ENOENT);
    ciuki_nv_device_attributes_remove(&port.pdev.dev);
    CHECK(ciuki_nv_attribute_read(&port, ac, out, sizeof(out)) == -ENOENT);
    cleanup(); CHECK(!port.power_notifier);
    printf("monitor: copied platform power/backlight, normalized notifier, unknown/error preservation, removal PASS\n");
}
static int temperature(struct drm_device *dev) { (void)dev; return 42; }
static void pm_publication(void)
{
    for (unsigned hwmon = 0; hwmon < 2; hwmon++) {
        unsigned points = 0;
        for (unsigned point = 1; point < 32; point++) {
            init(0);
            struct drm_nouveau_private priv = {0};
            struct drm_device dev = {.pdev = &port.pdev, .dev_private = &priv};
            port.dev = &dev; priv.dev = &dev; pci_set_drvdata(&port.pdev, &dev);
            CHECK(dev_get_drvdata(&port.pdev.dev) == pci_get_drvdata(&port.pdev));
            struct nouveau_pm_engine *pm = &priv.engine.pm;
            pm->cur = &pm->boot; pm->temp_get = temperature; pm->nr_perflvl = 2;
            strlcpy(pm->perflvl[0].name, "0", sizeof(pm->perflvl[0].name));
            strlcpy(pm->perflvl[1].name, "1", sizeof(pm->perflvl[1].name));
            calls = 0; fail_at = point;
            int ret = hwmon ? nouveau_hwmon_init(&dev) : nouveau_sysfs_init(&dev);
            bool injected = calls >= point;
            fail_at = 0;
            CHECK(pm->cur == &pm->boot && pm->nr_perflvl == 2);
            if (injected) CHECK(ret == -ENOMEM && list_empty(&port.attributes) && list_empty(&port.hwmon_devices));
            else {
                char out[32];
                CHECK(!ret);
                uint32_t id = find(hwmon ? "temp1_input" : "0"); CHECK(id);
                int bytes = ciuki_nv_attribute_read(&port, id, out, sizeof(out));
                CHECK(bytes > 0);
                if (hwmon) CHECK(!strcmp(out, "42000\n"));
                if (pm->hwmon) { hwmon_device_unregister(pm->hwmon); pm->hwmon = NULL; }
                ciuki_nv_device_attributes_remove(&port.pdev.dev);
            }
            cleanup();
            if (!injected) break;
            points++;
        }
        CHECK(points >= 3 && points < 31);
        printf("monitor: original nouveau %s publication, %u allocation-failure unwinds preserve PM and retire all attributes PASS\n", hwmon ? "hwmon" : "performance", points);
    }
}
int main(void) { groups(); smbus(); sensors(); refusals(); detected_alias(); platform(); pm_publication(); return 0; }
