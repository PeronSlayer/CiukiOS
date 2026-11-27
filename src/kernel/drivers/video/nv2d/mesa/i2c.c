/* SPDX-License-Identifier: GPL-2.0-only
 * Device-scoped Linux v3.3 I2C driver/client binding. The display owner
 * serializes these operations with all original driver callbacks. No v3.3
 * object crosses into the shared layer's incompatible Linux personality.
 * See i2c-core.c v3.3: i2c_device_match, i2c_device_probe, i2c_new_device,
 * i2c_unregister_device and i2c_del_adapter. */
#include "port.h"

struct builtin_i2c { int (*init)(void); void (*exit)(void); };
#define BUILTIN(n) int ciuki_nv_init_##n(void); void ciuki_nv_exit_##n(void);
BUILTIN(ch7006_drv)
BUILTIN(sil164_drv)
BUILTIN(w83l785ts)
BUILTIN(w83781d)
BUILTIN(adt7475)
BUILTIN(f75375s)
BUILTIN(lm90)
#undef BUILTIN
#define BUILTIN(n) {ciuki_nv_init_##n, ciuki_nv_exit_##n}
static const struct builtin_i2c builtins[] = {
    BUILTIN(ch7006_drv), BUILTIN(sil164_drv), BUILTIN(w83l785ts),
    BUILTIN(w83781d), BUILTIN(adt7475), BUILTIN(f75375s), BUILTIN(lm90),
};
#undef BUILTIN

static const struct i2c_device_id *match(struct i2c_driver *d, const char *name)
{
    if (d->id_table)
        for (const struct i2c_device_id *id = d->id_table; id->name[0]; id++)
            if (!strcmp(id->name, name)) return id;
    return NULL;
}

static void bind(struct i2c_driver *d, struct i2c_client *c)
{
    const struct i2c_device_id *id = match(d, c->name);
    if (c->driver || !id || !d->probe) return;
    /* nouveau tries several monitoring IDs at the same address. Unlike
     * explicit board instantiation, those are candidates: the original
     * detector must accept the silicon before probe programs it. */
    if (d->class & I2C_CLASS_HWMON) {
        struct i2c_board_info info = {.addr = c->addr};
        ciuki_nv_current->i2c_error = 0;
        if (!d->detect || d->detect(c, &info) || ciuki_nv_current->i2c_error) return;
        /* As i2c_detect_address does, instantiate the detected ID. The
         * requested alias may name another supported variant of this same
         * driver (e.g. nouveau requests LM99 on an actual LM90). */
        id = match(d, info.type);
        if (!id) return;
        strlcpy(c->name, info.type, sizeof(c->name));
        c->flags = info.flags;
    }
    c->driver = d;
    if (d->probe(c, id)) {
        ciuki_nv_device_attributes_remove(&c->dev);
        c->driver = NULL; c->dev.driver_data = NULL;
    }
}

int i2c_add_adapter(struct i2c_adapter *a)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !a || !a->algo || !a->algo->master_xfer) return -EINVAL;
    if (a->registered) return -EBUSY;
    INIT_LIST_HEAD(&a->clients);
    list_add_tail(&a->registry_link, &p->i2c_adapters);
    a->registered = true;
    return 0;
}

void i2c_unregister_device(struct i2c_client *c)
{
    if (!c) return;
    if (c->driver && c->driver->remove) c->driver->remove(c);
    ciuki_nv_device_attributes_remove(&c->dev);
    c->driver = NULL; c->dev.driver_data = NULL;
    list_del(&c->registry_link);
    kfree(c);
}

void i2c_del_adapter(struct i2c_adapter *a)
{
    if (!a || !a->registered) return;
    while (!list_empty(&a->clients))
        i2c_unregister_device(list_first_entry(&a->clients, struct i2c_client, registry_link));
    list_del(&a->registry_link);
    a->registered = false;
}

struct i2c_client *i2c_new_device(struct i2c_adapter *a, const struct i2c_board_info *b)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !a || !a->registered || !b || !b->addr || b->addr > 0x7f ||
        b->flags || !b->type[0] || b->type[I2C_NAME_SIZE - 1]) return NULL;
    struct i2c_client *c;
    list_for_each_entry(c, &a->clients, registry_link)
        if (c->addr == b->addr) return NULL;
    c = kzalloc(sizeof(*c), GFP_KERNEL);
    if (!c) return NULL;
    c->adapter = a; c->addr = b->addr; c->flags = b->flags;
    memcpy(c->name, b->type, sizeof(c->name));
    c->dev.parent = &a->dev; c->dev.platform_data = b->platform_data;
    c->dev.kobj.parent = &a->dev.kobj; c->dev.kobj.name = c->name;
    list_add_tail(&c->registry_link, &a->clients);
    struct i2c_driver *d;
    list_for_each_entry(d, &p->i2c_drivers, registry_link) bind(d, c);
    return c; /* Linux also retains an unbound device after a failed probe. */
}

int i2c_register_driver(struct module *owner, struct i2c_driver *d)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !d || !d->driver.name || !d->id_table || !d->probe) return -EINVAL;
    if (d->registered) return -EBUSY;
    struct i2c_driver *at;
    list_for_each_entry(at, &p->i2c_drivers, registry_link)
        if (!strcmp(at->driver.name, d->driver.name)) return -EBUSY;
    d->driver.owner = owner;
    list_add_tail(&d->registry_link, &p->i2c_drivers);
    d->registered = true;
    struct i2c_adapter *a;
    list_for_each_entry(a, &p->i2c_adapters, registry_link) {
        struct i2c_client *c;
        list_for_each_entry(c, &a->clients, registry_link) bind(d, c);
    }
    return 0;
}

void i2c_del_driver(struct i2c_driver *d)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !d || !d->registered) return;
    struct i2c_adapter *a;
    list_for_each_entry(a, &p->i2c_adapters, registry_link) {
        struct i2c_client *c;
        list_for_each_entry(c, &a->clients, registry_link) {
            if (c->driver != d) continue;
            if (d->remove) d->remove(c);
            ciuki_nv_device_attributes_remove(&c->dev);
            c->driver = NULL; c->dev.driver_data = NULL;
        }
    }
    list_del(&d->registry_link);
    d->registered = false;
}

int request_module(const char *fmt, ...)
{
    char name[64]; va_list args;
    va_start(args, fmt); int n = ciuki_nv_vsnprintf(name, sizeof(name), fmt, args); va_end(args);
    if (n < 4 || n >= (int)sizeof(name) || strncmp(name, "i2c:", 4)) return -ENODEV;
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !p->i2c_drivers.next) return -ENODEV;
    struct i2c_driver *d;
    list_for_each_entry(d, &p->i2c_drivers, registry_link) {
        if (!strcmp(name + 4, d->driver.name)) return 0;
        for (const struct i2c_device_id *id = d->id_table; id && id->name[0]; id++)
            if (!strcmp(name + 4, id->name)) return 0;
    }
    return -ENODEV;
}

static int master(const struct i2c_client *c, char *data, int bytes, bool read)
{
    if (!c || !c->adapter || !c->adapter->registered || bytes < 0 || bytes > 65535 ||
        (!data && bytes)) return -EINVAL;
    struct i2c_msg msg = {.addr = c->addr, .flags = read ? I2C_M_RD : 0, .len = bytes, .buf = (u8 *)data};
    int ret = i2c_transfer(c->adapter, &msg, 1);
    return ret == 1 ? bytes : ret;
}
int i2c_master_send(const struct i2c_client *c, const char *data, int bytes)
{ return master(c, (char *)data, bytes, false); }
int i2c_master_recv(const struct i2c_client *c, char *data, int bytes)
{ return master(c, data, bytes, true); }

struct i2c_client *i2c_new_dummy(struct i2c_adapter *adapter, u16 address)
{
    struct i2c_board_info info = {.type = "dummy", .addr = address};
    return i2c_new_device(adapter, &info);
}

int ciuki_nv_i2c_init(struct ciuki_nv_port *p)
{
    ciuki_nv_monitor_init(p);
    INIT_LIST_HEAD(&p->i2c_adapters); INIT_LIST_HEAD(&p->i2c_drivers);
    for (unsigned i = 0; i < ARRAY_SIZE(builtins); i++) {
        int ret = builtins[i].init();
        if (!ret) continue;
        while (i) builtins[--i].exit();
        return ret;
    }
    return 0;
}
void ciuki_nv_i2c_fini(struct ciuki_nv_port *p)
{
    while (!list_empty(&p->i2c_adapters))
        i2c_del_adapter(list_first_entry(&p->i2c_adapters, struct i2c_adapter, registry_link));
    for (unsigned i = ARRAY_SIZE(builtins); i; ) builtins[--i].exit();
}
