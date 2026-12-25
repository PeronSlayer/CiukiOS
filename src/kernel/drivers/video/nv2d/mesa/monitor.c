/* SPDX-License-Identifier: GPL-2.0-only
 * v3.3 device/sysfs/hwmon lifetime services. The original drivers retain
 * their attributes and callbacks. This registry exports bounded read-only
 * copies to the native owner, not Linux objects or a Linux filesystem.
 * All entries, removal and callbacks run under the display reservation.
 */
#include "port.h"

struct nv_attribute {
    struct list_head link;
    struct kobject *object;
    const struct attribute *attr;
    const struct attribute_group *group;
    uint32_t id;
    umode_t mode;
};
struct nv_hwmon { struct list_head link; struct device device; };

void ciuki_nv_monitor_init(struct ciuki_nv_port *p)
{
    if (!p->attributes.next) INIT_LIST_HEAD(&p->attributes);
    if (!p->hwmon_devices.next) INIT_LIST_HEAD(&p->hwmon_devices);
}
static struct nv_attribute *lookup(struct kobject *k, const char *name)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !k || !name) return NULL;
    ciuki_nv_monitor_init(p);
    struct nv_attribute *a;
    list_for_each_entry(a, &p->attributes, link)
        if (a->object == k && !strcmp(a->attr->name, name)) return a;
    return NULL;
}
static int add(struct kobject *k, const struct attribute *attr, const struct attribute_group *g)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !k || !attr || !attr->name || !attr->name[0] || strlen(attr->name) >= 64 ||
        (g && g->name)) return -EINVAL;
    ciuki_nv_monitor_init(p);
    if (p->lost) return -EIO;
    if (lookup(k, attr->name)) return -EEXIST;
    if (p->attribute_serial == UINT32_MAX) return -ENOSPC;
    struct nv_attribute *a = kzalloc(sizeof(*a), GFP_KERNEL);
    if (!a) return -ENOMEM;
    a->object = k; a->attr = attr; a->group = g;
    a->mode = attr->mode; a->id = ++p->attribute_serial;
    list_add_tail(&a->link, &p->attributes);
    return 0;
}
int sysfs_create_file(struct kobject *k, const struct attribute *a) { return add(k, a, NULL); }
void sysfs_remove_file(struct kobject *k, const struct attribute *attr)
{
    struct nv_attribute *a = attr ? lookup(k, attr->name) : NULL;
    if (a && a->attr == attr) { list_del(&a->link); kfree(a); }
}
int sysfs_create_group(struct kobject *k, const struct attribute_group *g)
{
    if (!g || !g->attrs) return -EINVAL;
    unsigned i;
    for (i = 0; g->attrs[i]; i++) {
        int ret = add(k, g->attrs[i], g);
        if (ret) {
            /* Only this call's new entries; a preexisting duplicate group
             * or same-name attribute is never removed by failed creation. */
            while (i) sysfs_remove_file(k, g->attrs[--i]);
            return ret;
        }
    }
    return 0;
}
void sysfs_remove_group(struct kobject *k, const struct attribute_group *g)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !p->attributes.next || !g) return;
    struct nv_attribute *a, *next;
    list_for_each_entry_safe(a, next, &p->attributes, link)
        if (a->object == k && a->group == g) { list_del(&a->link); kfree(a); }
}
int sysfs_chmod_file(struct kobject *k, const struct attribute *attr, umode_t mode)
{
    struct nv_attribute *a = attr ? lookup(k, attr->name) : NULL;
    if (!a || a->attr != attr) return -ENOENT;
    a->mode = mode;
    return 0;
}
int device_create_file(struct device *d, const struct device_attribute *a)
{ return d && a ? sysfs_create_file(&d->kobj, &a->attr) : -EINVAL; }
void device_remove_file(struct device *d, const struct device_attribute *a)
{ if (d && a) sysfs_remove_file(&d->kobj, &a->attr); }
struct device *hwmon_device_register(struct device *parent)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !parent || p->lost) return ERR_PTR(-ENODEV);
    ciuki_nv_monitor_init(p);
    struct nv_hwmon *h = kzalloc(sizeof(*h), GFP_KERNEL);
    if (!h) return ERR_PTR(-ENOMEM);
    h->device.parent = parent;
    h->device.kobj.parent = &parent->kobj;
    h->device.kobj.name = parent->kobj.name;
    list_add_tail(&h->link, &p->hwmon_devices);
    return &h->device;
}
void hwmon_device_unregister(struct device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !p->hwmon_devices.next || !dev || IS_ERR(dev)) return;
    struct nv_hwmon *h;
    list_for_each_entry(h, &p->hwmon_devices, link) if (&h->device == dev) {
        list_del(&h->link); kfree(h); return;
    }
}
/* device_del removes remaining sysfs files even if an original driver
 * created individual optional files outside its attribute groups. Also
 * retire them on failed probe/unbind before driver_data/module text leaves. */
void ciuki_nv_device_attributes_remove(struct device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !dev) return;
    ciuki_nv_monitor_init(p);
    struct nv_attribute *a, *next;
    list_for_each_entry_safe(a, next, &p->attributes, link)
        if (a->object == &dev->kobj) { list_del(&a->link); kfree(a); }
    for (;;) {
        struct nv_hwmon *h, *found = NULL;
        list_for_each_entry(h, &p->hwmon_devices, link)
            if (h->device.parent == dev) { found = h; break; }
        if (!found) break;
        list_del(&found->link);
        ciuki_nv_device_attributes_remove(&found->device);
        kfree(found);
    }
}
void ciuki_nv_monitor_fini(struct ciuki_nv_port *p)
{
    ciuki_nv_monitor_init(p);
    p->power_notifier = NULL; p->environment_valid = false;
    while (!list_empty(&p->attributes)) {
        struct nv_attribute *a = list_first_entry(&p->attributes, struct nv_attribute, link);
        list_del(&a->link); kfree(a);
    }
    while (!list_empty(&p->hwmon_devices)) {
        struct nv_hwmon *h = list_first_entry(&p->hwmon_devices, struct nv_hwmon, link);
        list_del(&h->link); kfree(h);
    }
}
int ciuki_nv_attribute_next(struct ciuki_nv_port *p, uint32_t after, struct nv_mesa_attribute *out)
{
    if (!out) return -EINVAL;
    if (p->lost) return -EIO;
    if (p->pci_d3 || p->pm_sleep) return -EBUSY;
    ciuki_nv_monitor_init(p);
    struct nv_attribute *a;
    list_for_each_entry(a, &p->attributes, link) if (a->id > after) {
        struct nv_mesa_attribute copy = {.id = a->id, .mode = a->mode};
        strlcpy(copy.device, a->object->name ? a->object->name : "nouveau", sizeof(copy.device));
        strlcpy(copy.name, a->attr->name, sizeof(copy.name));
        *out = copy;
        return 0;
    }
    return -ENOENT;
}
int ciuki_nv_attribute_read(struct ciuki_nv_port *p, uint32_t id, char *out, uint32_t bytes)
{
    if (!out || !bytes) return -EINVAL;
    if (p->lost) return -EIO;
    if (p->pci_d3 || p->pm_sleep) return -EBUSY;
    ciuki_nv_monitor_init(p);
    struct nv_attribute *a;
    list_for_each_entry(a, &p->attributes, link) if (a->id == id) {
        if (!(a->mode & 0444)) return -EACCES;
        char *buf = kzalloc(PAGE_SIZE, GFP_KERNEL);
        if (!buf) return -ENOMEM;
        /* The original sensor show callbacks update a kmalloc-owned cache
         * in place, sometimes storing a negative bus error as a register
         * byte or substituting a default. Roll that cache back on failed
         * reads as well as refusing the copied value. Otherwise the next
         * callback could publish poisoned data without issuing any I2C.
         * These five original drivers do not allocate/free cache members
         * in their show callbacks. Their immutable client/hwmon pointers
         * are unchanged. No other device's driver_data is inspected. */
        void *data = NULL, *saved = NULL;
        size_t data_bytes = 0;
        struct i2c_adapter *adapter;
        if (p->i2c_adapters.next) list_for_each_entry(adapter, &p->i2c_adapters, registry_link) {
            struct i2c_client *client;
            list_for_each_entry(client, &adapter->clients, registry_link)
                if (&client->dev.kobj == a->object && client->driver &&
                    (client->driver->class & I2C_CLASS_HWMON)) data = client->dev.driver_data;
        }
        if (data) {
            data_bytes = ciuki_nv_allocation_bytes(data);
            if (!data_bytes) { kfree(buf); return -EIO; }
            saved = kmalloc(data_bytes, GFP_KERNEL);
            if (!saved) { kfree(buf); return -ENOMEM; }
            memcpy(saved, data, data_bytes);
        }
        p->i2c_error = 0;
        ssize_t ret;
        if (a->object->ktype && a->object->ktype->sysfs_ops) {
            const struct sysfs_ops *ops = a->object->ktype->sysfs_ops;
            ret = ops->show ? ops->show(a->object, (struct attribute *)a->attr, buf) : -EACCES;
        } else {
            struct device_attribute *attr = container_of(a->attr, struct device_attribute, attr);
            ret = attr->show ? attr->show(container_of(a->object, struct device, kobj), attr, buf) : -EACCES;
        }
        if (p->lost || p->i2c_error) ret = -EIO;
        if (ret >= 0 && (size_t)ret >= PAGE_SIZE) ret = -EOVERFLOW;
        if (ret < 0 && saved) memcpy(data, saved, data_bytes);
        if (ret >= 0 && (uint32_t)ret >= bytes) ret = -ENOSPC;
        if (ret >= 0) { memcpy(out, buf, ret); out[ret] = 0; }
        kfree(saved);
        kfree(buf);
        return (int)ret;
    }
    return -ENOENT;
}

size_t strlcpy(char *dest, const char *src, size_t size)
{
    size_t bytes = strlen(src);
    if (size) { size_t n = min(bytes, size - 1); memcpy(dest, src, n); dest[n] = 0; }
    return bytes;
}
/* lib/kstrtox.c semantics: checked unsigned accumulation, optional leading
 * plus, base autodetection and a single trailing newline. No whitespace or
 * trailing garbage; negative unsigned input and overflow fail. */
static int parse(const char *s, unsigned base, bool sign, unsigned long *out, bool *negative)
{
    if (!s || !out || (base && (base < 2 || base > 16))) return -EINVAL;
    *negative = *s == '-';
    if (*negative && !sign) return -EINVAL;
    if (*s == '+' || *s == '-') s++;
    if (!base) base = *s == '0' ? ((s[1] == 'x' || s[1] == 'X') ? 16 : 8) : 10;
    if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    unsigned long value = 0; unsigned digits = 0;
    for (;;) {
        unsigned d = *s >= '0' && *s <= '9' ? (unsigned)(*s - '0') :
            *s >= 'a' && *s <= 'f' ? (unsigned)(*s - 'a' + 10) :
            *s >= 'A' && *s <= 'F' ? (unsigned)(*s - 'A' + 10) : 16;
        if (d >= base) break;
        if (value > (~0ul - d) / base) return -ERANGE;
        value = value * base + d; s++; digits++;
    }
    if (*s == '\n') s++;
    if (!digits || *s) return -EINVAL;
    *out = value;
    return 0;
}
int kstrtoul(const char *s, unsigned base, unsigned long *out)
{ bool negative; return parse(s, base, false, out, &negative); }
int kstrtol(const char *s, unsigned base, long *out)
{
    if (!out) return -EINVAL;
    unsigned long value; bool negative;
    int ret = parse(s, base, true, &value, &negative);
    if (ret) return ret;
    if (value > (~0ul >> 1) + (unsigned)negative) return -ERANGE;
    *out = (long)(negative ? 0ul - value : value);
    return 0;
}

unsigned long simple_strtoul(const char *s, char **end, unsigned int base)
{
    if (*s == '-') { if (end) *end = (char *)s; return 0; }
    return (unsigned long)simple_strtol(s, end, base);
}

void ciuki_nv_environment_poll(struct ciuki_nv_port *p)
{
    if (!p || !p->io->environment || p->lost || p->pci_d3 || p->pm_sleep) return;
    struct nv_mesa_environment next;
    if (p->io->environment(p->io->ctx, &next)) { p->environment_valid = false; return; }
    bool changed = p->environment_valid &&
        (next.power_provider != p->environment.power_provider || next.ac != p->environment.ac);
    p->environment = next; p->environment_valid = true;
    if (changed && next.power_provider && next.ac <= 2 && !next.power_error && p->power_notifier) {
        struct acpi_bus_event event = {.device_class = "ac_adapter", .data = next.ac};
        p->power_notifier->notifier_call(p->power_notifier, 0, &event);
        p->stats.platform_notifications++;
    }
}
int register_acpi_notifier(struct notifier_block *nb)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !p->io->environment || !nb || !nb->notifier_call) return -ENODEV;
    if (p->power_notifier) return -EBUSY;
    p->power_notifier = nb;
    return 0;
}
int unregister_acpi_notifier(struct notifier_block *nb)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->power_notifier != nb) return -ENOENT;
    p->power_notifier = NULL;
    return 0;
}
int power_supply_is_system_supplied(void)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !p->environment_valid || !p->environment.power_provider || p->environment.ac > 2)
        return 1; /* Linux's no-power-supply fallback; never a copied measurement. */
    return p->environment.ac != 0;
}
static ssize_t platform_show(struct device *d, struct device_attribute *a, char *out);
static DEVICE_ATTR(platform_power_source, 0444, platform_show, NULL);
static DEVICE_ATTR(platform_ac, 0444, platform_show, NULL);
static DEVICE_ATTR(platform_backlight_method, 0444, platform_show, NULL);
static DEVICE_ATTR(platform_brightness_index, 0444, platform_show, NULL);
static DEVICE_ATTR(platform_brightness_percent, 0444, platform_show, NULL);
static struct attribute *platform_attrs[] = {&dev_attr_platform_power_source.attr, &dev_attr_platform_ac.attr,
    &dev_attr_platform_backlight_method.attr, &dev_attr_platform_brightness_index.attr,
    &dev_attr_platform_brightness_percent.attr, NULL};
static const struct attribute_group platform_group = {.attrs = platform_attrs};
static ssize_t platform_show(struct device *d, struct device_attribute *a, char *out)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (d != &p->pdev.dev) return -ENODEV;
    ciuki_nv_environment_poll(p);
    if (!p->environment_valid) return -ENODEV;
    const struct nv_mesa_environment *e = &p->environment;
    u32 value;
    if (a == &dev_attr_platform_power_source) value = e->power_provider;
    else if (a == &dev_attr_platform_ac) {
        if (e->power_error) return e->power_error;
        if (!e->power_provider || e->ac > 2) return -ENODATA;
        value = e->ac;
    } else {
        if (!e->backlight_method) return -ENODEV;
        if (e->backlight_error) return e->backlight_error;
        if (a == &dev_attr_platform_backlight_method) value = e->backlight_method;
        else if (a == &dev_attr_platform_brightness_index) value = e->backlight_current;
        else value = e->backlight_percent;
        if (value == UINT32_MAX) return -ENODATA;
    }
    return snprintf(out, PAGE_SIZE, "%u\n", value);
}
void ciuki_nv_environment_init(struct ciuki_nv_port *p)
{
    if (!p->io->environment) return;
    ciuki_nv_environment_poll(p);
    int ret = sysfs_create_group(&p->pdev.dev.kobj, &platform_group);
    if (ret) printk(KERN_WARNING "nouveau port: platform attribute publication refused (%d)\n", ret);
}
