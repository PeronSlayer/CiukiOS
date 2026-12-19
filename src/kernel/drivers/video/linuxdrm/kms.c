/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4: services the Linux v6.1.100 KMS object core and the
 * drm_kms_helper units call (docs/design/gpu-platform-complete.md 13.2):
 *
 *  - lib/vsprintf.c simple_strtol/simple_strtoul (drm_modes.c parses
 *    video= mode strings with them), lib/kasprintf.c kvasprintf, lib/
 *    string.c strscpy_pad and memchr_inv, mm/util.c memdup_user;
 *  - the i2c core the modules' DDC buses use (drivers/i2c/i2c-core-base.c:
 *    i2c_add_adapter/i2c_add_numbered_adapter/i2c_del_adapter, the bus lock
 *    operations, and __i2c_transfer's retry loop with adapter->timeout and
 *    adapter->retries); explicit clients bind the complete registered
 *    drivers with checked device/managed-resource lifetimes.
 *
 * Below them: the D3 mode policy (bind, ioctl and unbind hooks device.c
 * calls) and the mode provider's seam (linuxdrm.h). */
#include "port.h"
#include <linux/list.h>

/* ---- strings ----------------------------------------------------------------- */
static unsigned int digit(char c)
{
    if (c >= '0' && c <= '9') return (unsigned int)(c - '0');
    if (c >= 'a' && c <= 'z') return (unsigned int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'Z') return (unsigned int)(c - 'A' + 10);
    return 36;
}

/* lib/kstrtox.c _parse_integer_fixup_radix and lib/vsprintf.c
 * simple_strtoull: base 0 detects 0x (16) and 0 (8); base 16 skips 0x. */
unsigned long ldrm_simple_strtoul(const char *cp, char **endp, unsigned int base)
{
    if (!base) {
        base = 10;
        if (cp[0] == '0') {
            base = 8;
            if ((cp[1] == 'x' || cp[1] == 'X') && digit(cp[2]) < 16) { base = 16; cp += 2; }
        }
    } else if (base == 16 && cp[0] == '0' && (cp[1] == 'x' || cp[1] == 'X')) cp += 2;
    unsigned long v = 0;
    while (digit(*cp) < base) { v = v * base + digit(*cp); cp++; }
    if (endp) *endp = (char *)cp;
    return v;
}

long ldrm_simple_strtol(const char *cp, char **endp, unsigned int base)
{
    if (*cp == '-') return -(long)ldrm_simple_strtoul(cp + 1, endp, base);
    return (long)ldrm_simple_strtoul(cp, endp, base);
}

char *ldrm_kvasprintf(gfp_t gfp, const char *fmt, va_list ap)
{
    va_list copy;
    va_copy(copy, ap);
    int n = ldrm_vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    char *p = ldrm_kmalloc((size_t)n + 1, gfp);
    if (!p) return NULL;
    ldrm_vsnprintf(p, (size_t)n + 1, fmt, ap);
    return p;
}

/* lib/string.c strscpy_pad: strscpy, then the rest of dest zeroed. */
ssize_t ldrm_strscpy_pad(char *dest, const char *src, size_t count)
{
    ssize_t written = (ssize_t)ldrm_strscpy(dest, src, count);
    if (written < 0 || (size_t)written == count - 1) return written;
    memset(dest + written + 1, 0, count - (size_t)written - 1);
    return written;
}

/* lib/string.c memchr_inv: the first byte that is not c, or NULL. */
void *ldrm_memchr_inv(const void *start, int c, size_t bytes)
{
    const unsigned char *p = start;
    for (size_t i = 0; i < bytes; i++) if (p[i] != (unsigned char)c) return (void *)(p + i);
    return NULL;
}

/* mm/util.c memdup_user: kmalloc + copy_from_user, -EFAULT/-ENOMEM. */
void *ldrm_memdup_user(const void __user *src, size_t len)
{
    void *p = ldrm_kmalloc(len, GFP_USER | __GFP_NOWARN);
    if (!p) return ERR_PTR(-ENOMEM);
    if (copy_from_user(p, src, len)) { ldrm_kfree(p); return ERR_PTR(-EFAULT); }
    return p;
}

/* ---- i2c core ------------------------------------------------------------------ */
static LIST_HEAD(adapters);
static LIST_HEAD(i2c_drivers);
static int next_nr;

static bool adapter_registered(const struct i2c_adapter *a)
{
    const struct i2c_adapter *at;
    list_for_each_entry(at, &adapters, ldrm_node) if (at == a) return true;
    return false;
}

static bool i2c_driver_registered(const struct i2c_driver *d)
{
    const struct i2c_driver *at;
    list_for_each_entry(at, &i2c_drivers, ldrm_node) if (at == d) return true;
    return false;
}

static const struct i2c_device_id *i2c_id(const struct i2c_driver *d, const struct i2c_client *c)
{
    const struct i2c_device_id *id = d->id_table;
    for (; id && id->name[0]; id++) if (!strcmp(id->name, c->name)) return id;
    return NULL;
}

/* Linux i2c_device_probe: driver identity is visible inside probe. Only
 * probe-created managed resources exist on these explicitly created clients;
 * release the complete group on refusal and on detach. */
static void i2c_bind(struct i2c_driver *d, struct i2c_client *c)
{
    const struct i2c_device_id *id = i2c_id(d, c);
    if (c->dev.driver || !id) return;
    c->irq = c->init_irq;
    c->dev.driver = &d->driver;
    struct ldrm_callback cb;
    uintptr_t fn = d->probe_new ? (uintptr_t)d->probe_new : (uintptr_t)d->probe;
    ldrm.stats.i2c_probes++;
    ldrm_callback_begin(&cb, c, fn);
    int ret = d->probe_new ? d->probe_new(c) : d->probe ? d->probe(c, id) : -EINVAL;
    ldrm_callback_end(&cb);
    if (ret) {
        ldrm.stats.i2c_probe_failures++;
        ldrm_devres_release_all(&c->dev);
        c->dev.driver = NULL;
        dev_set_drvdata(&c->dev, NULL);
    }
    ldrm_record("[linuxdrm] i2c client %s addr %x on %s: driver %s probe=%d",
                c->name, c->addr, c->adapter->name, c->dev.driver ? d->driver.name : "none", ret);
}

static void i2c_unbind(struct i2c_client *c)
{
    if (!c->dev.driver) return;
    struct i2c_driver *d = to_i2c_driver(c->dev.driver);
    if (d->remove) {
        struct ldrm_callback cb;
        ldrm_callback_begin(&cb, c, (uintptr_t)d->remove);
        d->remove(c);
        ldrm_callback_end(&cb);
    }
    ldrm_devres_release_all(&c->dev);
    c->dev.driver = NULL;
    dev_set_drvdata(&c->dev, NULL);
}

static void i2c_client_release(struct device *d) { kfree(to_i2c_client(d)); }

struct i2c_client *i2c_new_client_device(struct i2c_adapter *a, const struct i2c_board_info *b)
{
    if (!adapter_registered(a)) return ERR_PTR(-ENODEV);
    if (!b || !b->type[0] || strnlen(b->type, I2C_NAME_SIZE) == I2C_NAME_SIZE ||
        ((b->flags & I2C_M_TEN) ? b->addr > 0x3ff : !b->addr || b->addr > 0x7f)) return ERR_PTR(-EINVAL);
    struct i2c_client *c;
    list_for_each_entry(c, &a->ldrm_clients, ldrm_node)
        if (c->addr == b->addr && !((c->flags ^ b->flags) & (I2C_CLIENT_TEN | I2C_CLIENT_SLAVE)))
            return ERR_PTR(-EBUSY);
    c = kzalloc(sizeof(*c), GFP_KERNEL);
    if (!c) return ERR_PTR(-ENOMEM);
    c->adapter = a; c->flags = b->flags; c->addr = b->addr;
    memcpy(c->name, b->type, sizeof(c->name));
    c->init_irq = b->irq;
    c->dev.parent = &a->dev; c->dev.platform_data = b->platform_data;
    c->dev.init_name = c->name;
    device_initialize(&c->dev);
    c->dev.release = i2c_client_release;
    int ret = device_add(&c->dev);
    if (ret) { put_device(&c->dev); return ERR_PTR(ret); }
    list_add_tail(&c->ldrm_node, &a->ldrm_clients);
    ldrm.stats.i2c_clients++;
    struct i2c_driver *d;
    list_for_each_entry(d, &i2c_drivers, ldrm_node) i2c_bind(d, c);
    return c;
}

void i2c_unregister_device(struct i2c_client *c)
{
    if (IS_ERR_OR_NULL(c) || !device_is_registered(&c->dev)) return;
    i2c_unbind(c);
    list_del_init(&c->ldrm_node);
    ldrm.stats.i2c_clients--;
    device_del(&c->dev);
    put_device(&c->dev);
}

int i2c_register_driver(struct module *owner, struct i2c_driver *d)
{
    if (!d || !d->driver.name || !d->driver.name[0] || !d->id_table) return -EINVAL;
    struct i2c_driver *at;
    list_for_each_entry(at, &i2c_drivers, ldrm_node)
        if (at == d || !strcmp(at->driver.name, d->driver.name)) return -EBUSY;
    d->driver.owner = owner;
    list_add_tail(&d->ldrm_node, &i2c_drivers);
    struct i2c_adapter *a;
    list_for_each_entry(a, &adapters, ldrm_node) {
        struct i2c_client *c;
        list_for_each_entry(c, &a->ldrm_clients, ldrm_node) i2c_bind(d, c);
    }
    return 0;
}

void i2c_del_driver(struct i2c_driver *d)
{
    if (!i2c_driver_registered(d)) return;
    list_del_init(&d->ldrm_node);
    struct i2c_adapter *a;
    list_for_each_entry(a, &adapters, ldrm_node) {
        /* Remove may unregister a sibling client (a dual-link encoder).
         * Never carry a next-client pointer across that callback. */
        for (;;) {
            struct i2c_client *c, *bound = NULL;
            list_for_each_entry(c, &a->ldrm_clients, ldrm_node)
                if (c->dev.driver == &d->driver) { bound = c; break; }
            if (!bound) break;
            i2c_unbind(bound);
        }
    }
}

/* No callbacks run during the module-reference scan. Device/devres and
 * active callback storage also participate in the existing core scanners. */
unsigned ldrm_i2c_references(uint32_t lo, uint32_t hi)
{
    unsigned n = 0;
    unsigned long fl = ldrm_irq_save();
    const struct i2c_adapter *a;
    list_for_each_entry(a, &adapters, ldrm_node) {
        n += ldrm_reference(a,lo,hi) + ldrm_reference(a->algo,lo,hi) + ldrm_reference(a->algo_data,lo,hi) +
            ldrm_reference(a->owner,lo,hi) + ldrm_reference(a->lock_ops,lo,hi);
        if (a->algo) n += ldrm_reference((const void *)a->algo->master_xfer,lo,hi) +
            ldrm_reference((const void *)a->algo->master_xfer_atomic,lo,hi) +
            ldrm_reference((const void *)a->algo->smbus_xfer,lo,hi) +
            ldrm_reference((const void *)a->algo->smbus_xfer_atomic,lo,hi) +
            ldrm_reference((const void *)a->algo->functionality,lo,hi);
        if (a->lock_ops) n += ldrm_reference((const void *)a->lock_ops->lock_bus,lo,hi) +
            ldrm_reference((const void *)a->lock_ops->trylock_bus,lo,hi) +
            ldrm_reference((const void *)a->lock_ops->unlock_bus,lo,hi);
        const struct i2c_client *c;
        list_for_each_entry(c, &a->ldrm_clients, ldrm_node)
            n += ldrm_reference(c,lo,hi) + ldrm_reference(c->dev.platform_data,lo,hi);
    }
    const struct i2c_driver *d;
    list_for_each_entry(d, &i2c_drivers, ldrm_node)
        n += ldrm_reference(d,lo,hi) + ldrm_reference(d->driver.name,lo,hi) + ldrm_reference(d->driver.owner,lo,hi) +
            ldrm_reference(d->driver.pm,lo,hi) +
            ldrm_reference(d->id_table,lo,hi) + ldrm_reference((const void *)d->probe,lo,hi) +
            ldrm_reference((const void *)d->probe_new,lo,hi) + ldrm_reference((const void *)d->remove,lo,hi) +
            ldrm_reference((const void *)d->shutdown,lo,hi) + ldrm_reference((const void *)d->detect,lo,hi);
    ldrm_irq_restore(fl);
    return n;
}

bool ldrm_i2c_callbacks_pending(void)
{ return !list_empty(&adapters) || !list_empty(&i2c_drivers); }

static void lock_bus(struct i2c_adapter *a, unsigned int flags) { (void)flags; mutex_lock(&a->bus_lock); }
static int trylock_bus(struct i2c_adapter *a, unsigned int flags) { (void)flags; return mutex_trylock(&a->bus_lock); }
static void unlock_bus(struct i2c_adapter *a, unsigned int flags) { (void)flags; mutex_unlock(&a->bus_lock); }
static const struct i2c_lock_operations default_lock_ops = { lock_bus, trylock_bus, unlock_bus };

void i2c_lock_bus(struct i2c_adapter *a, unsigned int flags) { a->lock_ops->lock_bus(a, flags); }
int i2c_trylock_bus(struct i2c_adapter *a, unsigned int flags) { return a->lock_ops->trylock_bus(a, flags); }
void i2c_unlock_bus(struct i2c_adapter *a, unsigned int flags) { a->lock_ops->unlock_bus(a, flags); }

/* i2c_register_adapter: a name and an algorithm are required; the timeout
 * defaults to HZ, the bus lock operations to the adapter's own mutex. */
static int register_adapter(struct i2c_adapter *a)
{
    if (!a || !a->name[0] || !a->algo) return -EINVAL;
    if (adapter_registered(a)) return -EBUSY;
    if (!a->lock_ops) a->lock_ops = &default_lock_ops;
    mutex_init(&a->bus_lock);
    if (!a->timeout) a->timeout = HZ;
    a->locked_flags = 0;
    INIT_LIST_HEAD(&a->ldrm_node);
    INIT_LIST_HEAD(&a->ldrm_clients);
    list_add_tail(&a->ldrm_node, &adapters);
    return 0;
}

int i2c_add_adapter(struct i2c_adapter *a)
{
    if (!a) return -EINVAL;
    if (adapter_registered(a)) return -EBUSY;
    a->nr = next_nr++;
    return register_adapter(a);
}

int i2c_add_numbered_adapter(struct i2c_adapter *a)
{
    if (!a) return -EINVAL;
    if (a->nr == -1) return i2c_add_adapter(a);
    struct i2c_adapter *o;
    list_for_each_entry(o, &adapters, ldrm_node) if (o->nr == a->nr) return -EBUSY;
    if (a->nr >= next_nr) next_nr = a->nr + 1;
    return register_adapter(a);
}

void i2c_del_adapter(struct i2c_adapter *a)
{
    struct i2c_adapter *o;
    list_for_each_entry(o, &adapters, ldrm_node)
        if (o == a) {
            while (!list_empty(&a->ldrm_clients))
                i2c_unregister_device(list_first_entry(&a->ldrm_clients, struct i2c_client, ldrm_node));
            list_del_init(&a->ldrm_node); return;
        }
}

/* __i2c_transfer + i2c_transfer (i2c-core-base.c 2201-2283): an adapter
 * without master_xfer answers -EOPNOTSUPP; a zero-length message list
 * -EINVAL; -EAGAIN from the algorithm is retried adapter->retries times
 * within adapter->timeout jiffies; the bus is locked around the transfer. */
int __i2c_transfer(struct i2c_adapter *a, struct i2c_msg *msgs, int num)
{
    if (!a || !a->algo || !a->algo->master_xfer) return -EOPNOTSUPP;
    if (!msgs || num < 1) return -EINVAL;
    unsigned long orig = jiffies;
    int ret = -EAGAIN;
    for (int tries = 0; tries <= a->retries; tries++) {
        ret = a->algo->master_xfer(a, msgs, num);
        if (ret != -EAGAIN) break;
        if (time_after(jiffies, orig + (unsigned long)a->timeout)) break;
    }
    return ret;
}

int i2c_transfer(struct i2c_adapter *a, struct i2c_msg *msgs, int num)
{
    if (!a || !a->algo || !a->algo->master_xfer) return -EOPNOTSUPP;
    i2c_lock_bus(a, I2C_LOCK_SEGMENT);
    int ret = __i2c_transfer(a, msgs, num);
    i2c_unlock_bus(a, I2C_LOCK_SEGMENT);
    return ret;
}

/* ---- the D3 mode policy (doc 13.2) ------------------------------------------------ */
#include <drm/drm_atomic.h>
#include <drm/drm_client.h>
#include <drm/drm_connector.h>
#include <drm/drm_crtc.h>
#include <drm/drm_crtc_helper.h>
#include <drm/drm_device.h>
#include <drm/drm_drv.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_mode.h>
#include <drm/drm_mode_config.h>
#include <drm/drm_modeset_helper.h>
#include <drm/drm_plane.h>
#include <drm/drm_print.h>
#include <drm/drm_probe_helper.h>
#include <linux/iosys-map.h>
#include "drm_internal.h"   /* drm_master_internal_acquire/release (drm_auth.c) */

/* OBJECTS: the module's commit entry points answer -EACCES. One copy of
 * the mode config's funcs and of each CRTC's and plane's funcs, made after
 * the probe registered them; the copies live until unbind (the objects'
 * destroy callbacks, kept, run during the module's teardown). */
struct guard_copy { struct guard_copy *next; size_t bytes; char data[]; };
struct kms_guard { struct guard_copy *copies; };

static void refuse(struct drm_device *dev, const char *what)
{
    struct linuxdrm_device *ld = ldrm.bound ? ldrm.bound : ldrm.binding;
    if (ld) ld->kms_refused++;
    drm_dbg_kms(dev, "%s refused: KMS objects of this module are never committed (D3)\n", what);
    ldrm_record("[linuxdrm] %s refused: objects-only KMS policy (D3)", what);
}
/* Round 5: a module without fb_create (vmwgfx's mode configuration without
 * its KMS unit) would make drm_internal_framebuffer_create call NULL;
 * Linux never meets it because every KMS driver sets the hook. */
static struct drm_framebuffer *g_fb_create(struct drm_device *dev, struct drm_file *f,
                                           const struct drm_mode_fb_cmd2 *cmd)
{ (void)f; (void)cmd; refuse(dev, "framebuffer without fb_create"); return ERR_PTR(-EOPNOTSUPP); }
static int g_atomic_commit(struct drm_device *dev, struct drm_atomic_state *state, bool nonblock)
{ (void)state; (void)nonblock; refuse(dev, "atomic commit"); return -EACCES; }
static int g_set_config(struct drm_mode_set *set, struct drm_modeset_acquire_ctx *ctx)
{ (void)ctx; refuse(set->crtc->dev, "set_config"); return -EACCES; }
static int g_page_flip(struct drm_crtc *crtc, struct drm_framebuffer *fb, struct drm_pending_vblank_event *e,
                       uint32_t flags, struct drm_modeset_acquire_ctx *ctx)
{ (void)fb; (void)e; (void)flags; (void)ctx; refuse(crtc->dev, "page_flip"); return -EACCES; }
static int g_page_flip_target(struct drm_crtc *crtc, struct drm_framebuffer *fb, struct drm_pending_vblank_event *e,
                              uint32_t flags, uint32_t target, struct drm_modeset_acquire_ctx *ctx)
{ (void)fb; (void)e; (void)flags; (void)target; (void)ctx; refuse(crtc->dev, "page_flip_target"); return -EACCES; }
static int g_cursor_set(struct drm_crtc *crtc, struct drm_file *f, uint32_t h, uint32_t w, uint32_t hh)
{ (void)f; (void)h; (void)w; (void)hh; refuse(crtc->dev, "cursor_set"); return -EACCES; }
static int g_cursor_set2(struct drm_crtc *crtc, struct drm_file *f, uint32_t h, uint32_t w, uint32_t hh, int32_t x, int32_t y)
{ (void)f; (void)h; (void)w; (void)hh; (void)x; (void)y; refuse(crtc->dev, "cursor_set2"); return -EACCES; }
static int g_cursor_move(struct drm_crtc *crtc, int x, int y)
{ (void)x; (void)y; refuse(crtc->dev, "cursor_move"); return -EACCES; }
static int g_gamma_set(struct drm_crtc *crtc, u16 *r, u16 *g, u16 *b, uint32_t size, struct drm_modeset_acquire_ctx *ctx)
{ (void)r; (void)g; (void)b; (void)size; (void)ctx; refuse(crtc->dev, "gamma_set"); return -EACCES; }
static int g_update_plane(struct drm_plane *plane, struct drm_crtc *crtc, struct drm_framebuffer *fb, int crtc_x,
                          int crtc_y, unsigned int crtc_w, unsigned int crtc_h, uint32_t src_x, uint32_t src_y,
                          uint32_t src_w, uint32_t src_h, struct drm_modeset_acquire_ctx *ctx)
{
    (void)crtc; (void)fb; (void)crtc_x; (void)crtc_y; (void)crtc_w; (void)crtc_h; (void)src_x; (void)src_y;
    (void)src_w; (void)src_h; (void)ctx;
    refuse(plane->dev, "update_plane");
    return -EACCES;
}
static int g_disable_plane(struct drm_plane *plane, struct drm_modeset_acquire_ctx *ctx)
{ (void)ctx; refuse(plane->dev, "disable_plane"); return -EACCES; }

static void *guard_dup(struct kms_guard *g, const void *src, size_t bytes)
{
    struct guard_copy *c = ldrm_kmalloc(sizeof(*c) + bytes, GFP_KERNEL);
    if (!c) return NULL;
    c->bytes = bytes;
    if (src) memcpy(c->data, src, bytes); else memset(c->data, 0, bytes);
    c->next = g->copies;
    g->copies = c;
    return c->data;
}

/* Before the probe (nothing touched yet): the effective D3 policy of a
 * module record (doc 13.2). A DRIVER_MODESET driver that declares none
 * gets OBJECTS, the policy that never commits (so the records of modules
 * bound before round 4 keep binding, now with guarded objects); PROVIDER
 * is an explicit opt-in with LINUXDRM_SVC_KMS; a policy on a driver without
 * DRIVER_MODESET, or an unknown value, is a declaration error (-EINVAL). */
int ldrm_kms_policy(const struct linuxdrm_module *m)
{
    if (m->gem_names && m->kms != LINUXDRM_KMS_PROVIDER) return -EINVAL;
    const char *name = m->name ? m->name : "module";
    /* fx-nv30 amendment request 18 (doc section 21): a module whose own
     * probe allocates and registers its drm_device (amendment 11, 14.11:
     * nouveau's static driver_pci) names no driver here, so its features are
     * known only after the probe; it is treated as DRIVER_MODESET for the
     * declaration check, and ldrm_kms_bind drops the policy of a driver
     * without DRIVER_MODESET to NONE (below). Before this, such a bind
     * dereferenced the NULL driver record. */
    bool modeset = m->driver ? (m->driver->driver_features & DRIVER_MODESET) : true;
    if (m->kms > LINUXDRM_KMS_PROVIDER || (!modeset && m->kms != LINUXDRM_KMS_NONE)) {
        ldrm_record("[linuxdrm] %s: mode policy %u refused (D3: LINUXDRM_KMS_OBJECTS or LINUXDRM_KMS_PROVIDER, "
                    "only for a DRIVER_MODESET driver)", name, m->kms);
        return -EINVAL;
    }
    if (m->kms == LINUXDRM_KMS_PROVIDER && !(m->services & LINUXDRM_SVC_KMS)) {
        ldrm_record("[linuxdrm] %s: a mode provider without LINUXDRM_SVC_KMS refused (D3)", name);
        return -EINVAL;
    }
    if (!modeset) return LINUXDRM_KMS_NONE;
    if (m->kms == LINUXDRM_KMS_NONE) {
        ldrm_record("[linuxdrm] %s: no mode policy declared: OBJECTS (D3 default, never committed)", name);
        return LINUXDRM_KMS_OBJECTS;
    }
    return (int)m->kms;
}

/* After the probe: an OBJECTS device's commit entry points are wrapped. */
int ldrm_kms_bind(struct linuxdrm_device *ld)
{
    struct drm_device *dev = ld->drm;
    /* A driver may clear DRIVER_MODESET per device (drm_device.
     * driver_features): then it has no mode objects to guard. */
    if (!drm_core_check_feature(dev, DRIVER_MODESET)) ld->kms_policy = LINUXDRM_KMS_NONE;
    if (ld->module->gem_names && ld->kms_policy != LINUXDRM_KMS_PROVIDER) return -EINVAL;
    if (ld->kms_policy != LINUXDRM_KMS_OBJECTS) return 0;
    struct kms_guard *g = ldrm_kmalloc(sizeof(*g), GFP_KERNEL | __GFP_ZERO);
    if (!g) return -ENOMEM;
    ld->kms_guard = g;
    struct drm_mode_config_funcs *mc = guard_dup(g, dev->mode_config.funcs, sizeof(*mc));
    if (!mc) return -ENOMEM;
    if (mc->atomic_commit) mc->atomic_commit = g_atomic_commit;
    if (!mc->fb_create) mc->fb_create = g_fb_create;
    dev->mode_config.funcs = mc;
    struct drm_crtc *crtc;
    drm_for_each_crtc(crtc, dev) {
        struct drm_crtc_funcs *f = guard_dup(g, crtc->funcs, sizeof(*f));
        if (!f) return -ENOMEM;
        if (f->set_config) f->set_config = g_set_config;
        if (f->page_flip) f->page_flip = g_page_flip;
        if (f->page_flip_target) f->page_flip_target = g_page_flip_target;
        if (f->cursor_set) f->cursor_set = g_cursor_set;
        if (f->cursor_set2) f->cursor_set2 = g_cursor_set2;
        if (f->cursor_move) f->cursor_move = g_cursor_move;
        if (f->gamma_set) f->gamma_set = g_gamma_set;
        crtc->funcs = f;
    }
    struct drm_plane *plane;
    drm_for_each_plane(plane, dev) {
        struct drm_plane_funcs *f = guard_dup(g, plane->funcs, sizeof(*f));
        if (!f) return -ENOMEM;
        if (f->update_plane) f->update_plane = g_update_plane;
        if (f->disable_plane) f->disable_plane = g_disable_plane;
        plane->funcs = f;
    }
    return 0;
}

void ldrm_kms_unbind(struct linuxdrm_device *ld)
{
    struct kms_guard *g = ld->kms_guard;
    if (!g) return;
    for (struct guard_copy *c = g->copies, *n; c; c = n) { n = c->next; ldrm_kfree(c); }
    ldrm_kfree(g);
    ld->kms_guard = NULL;
}

/* The commit ioctls of the OBJECTS policy (an ATOMIC with TEST_ONLY changes
 * nothing and stays allowed). */
int ldrm_kms_ioctl_refused(const struct linuxdrm_device *ld, uint32_t cmd, const void *argument)
{
    if (ld->kms_policy != LINUXDRM_KMS_OBJECTS) return 0;
    switch (cmd) {
    case DRM_IOCTL_MODE_SETCRTC: case DRM_IOCTL_MODE_SETPLANE: case DRM_IOCTL_MODE_CURSOR:
    case DRM_IOCTL_MODE_CURSOR2: case DRM_IOCTL_MODE_SETGAMMA: case DRM_IOCTL_MODE_PAGE_FLIP:
    case DRM_IOCTL_MODE_DIRTYFB: case DRM_IOCTL_MODE_SETPROPERTY: case DRM_IOCTL_MODE_OBJ_SETPROPERTY:
    case DRM_IOCTL_MODE_CREATE_LEASE:
        return 1;
    case DRM_IOCTL_MODE_ATOMIC:
        return !argument || !(((const struct drm_mode_atomic *)argument)->flags & DRM_MODE_ATOMIC_TEST_ONLY);
    default:
        return 0;
    }
}

void ldrm_kms_hotplug(struct drm_device *dev, uint32_t connector_id)
{
    (void)dev;
    struct linuxdrm_device *ld = ldrm.bound;
    if (ld) ld->kms_hotplugs++;
    if (ldrm.platform->hotplug) ldrm.platform->hotplug(ldrm.platform->ctx, connector_id);
}

/* ---- the mode provider's seam ------------------------------------------------------- *
 * The CiukiOS owner is an in-kernel DRM client as Linux's fbdev emulation
 * is (drm_fbdev_generic.c's pattern, v6.1.100): drm_client_init +
 * drm_client_register, with funcs: restore (drm_lastclose ->
 * drm_client_dev_restore: when the last file closes, e.g. a KMS DDX that
 * was the DRM master exits, the owner's mode is committed again) and
 * unregister (drm_dev_unregister -> drm_client_dev_unregister; unbind
 * refuses while the client is open, so only a module that unregisters by
 * itself reaches it). A commit while a file is the DRM master answers
 * -EBUSY (drm_client_modeset_commit's drm_master_internal_acquire): the
 * master owns the display until it closes (doc 4.8, one owner). */
struct linuxdrm_kms {
    struct linuxdrm_device *ld;
    struct drm_client_dev client;
    struct drm_client_buffer *buffer;
    struct iosys_map map;
    uint32_t width, height;           /* the size of the committed configuration (with buffer) */
    bool released;                    /* the client was released by drm_client_dev_unregister */
};

/* fx-gpunv A9: the CiukiOS display server's vblank wait for a lease
 * holder whose file is a render client (linuxdrm_wait_vblank): upstream
 * drm_wait_vblank_ioctl (DRM_UNLOCKED) on this client's file, as the X
 * server's DRI2 scheduler waits on its own primary file
 * (xf86-video-nouveau 1.0.1 nouveau_dri2.c nouveau_wait_vblank). The
 * handler is called as drm_ioctl_kernel would (the file is the in-kernel
 * client's, no struct file). */
int ldrm_kms_wait_vblank(struct linuxdrm_device *ld, union drm_wait_vblank *u, int restart)
{
    struct linuxdrm_kms *k = ld ? ld->kms_client : NULL;
    if (!k || k->released || !k->client.file) return -ENODEV;
    struct ldrm_frame f;
    int ret = ldrm_enter(&f, ld);
    if (ret) return ret;
    f.restart = restart;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ret = drm_wait_vblank_ioctl(ld->drm, u, k->client.file);
    ldrm_leave(&f);
    return ret;
}

static void drop_buffer(struct linuxdrm_kms *k);
static void release_client(struct linuxdrm_kms *k)
{
    /* drm_client_release frees the modesets; the framebuffer goes first. */
    for (struct drm_mode_set *ms = k->client.modesets; ms && ms->crtc; ms++) ms->fb = NULL;
    drop_buffer(k);
    drm_client_release(&k->client);
    k->released = true;
}
static void kms_client_unregister(struct drm_client_dev *client)
{
    struct linuxdrm_kms *k = container_of(client, struct linuxdrm_kms, client);
    release_client(k);                /* already unlinked by drm_client_dev_unregister */
    ldrm_record("[linuxdrm] the owner's KMS client released by drm_dev_unregister");
}
static int kms_client_restore(struct drm_client_dev *client)
{
    struct linuxdrm_kms *k = container_of(client, struct linuxdrm_kms, client);
    if (!k->buffer) return -ENODEV;   /* no mode set yet: nothing to restore */
    int ret = drm_client_modeset_commit(client);
    if (!ret) k->ld->kms_restores++;
    return ret;
}
static const struct drm_client_funcs kms_client_funcs = {
    .owner = THIS_MODULE, .unregister = kms_client_unregister, .restore = kms_client_restore,
};

int linuxdrm_kms_open(struct linuxdrm_device *ld, struct linuxdrm_kms **out)
{
    struct ldrm_frame f;
    *out = NULL;
    if (!ld || !ld->drm) return -EINVAL;
    if (ld->kms_policy != LINUXDRM_KMS_PROVIDER) return -EACCES;
    if (ld->kms_client) return -EBUSY;                        /* one display owner */
    int ret = ldrm_enter(&f, ld);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    struct linuxdrm_kms *k = ldrm_kmalloc(sizeof(*k), GFP_KERNEL | __GFP_ZERO);
    if (!k) { ldrm_leave(&f); return -ENOMEM; }
    k->ld = ld;
    ret = drm_client_init(ld->drm, &k->client, "ciukios", &kms_client_funcs);
    if (ret) { ldrm_kfree(k); ldrm_leave(&f); return ret; }
    drm_client_register(&k->client);
    ld->kms_client = k;
    *out = k;
    ldrm_leave(&f);
    return 0;
}

static void drop_buffer(struct linuxdrm_kms *k)
{
    if (!k->buffer) return;
    drm_client_buffer_vunmap(k->buffer);
    drm_client_framebuffer_delete(k->buffer);
    k->buffer = NULL;
}

void linuxdrm_kms_close(struct linuxdrm_kms *k)
{
    struct ldrm_frame f;
    if (!k) return;
    struct linuxdrm_device *ld = k->ld;
    if (ldrm_enter(&f, ld)) { ld->kms_client = NULL; return; }   /* quarantined: retained with the module */
    if (__builtin_setjmp(f.jmp)) { (void)ldrm_unwound(&f); ld->kms_client = NULL; return; }
    if (!k->released) {
        /* drm_client_dev_unregister's unlink (the device keeps no
         * reference to a released client), then the release. */
        struct drm_device *dev = k->client.dev;
        mutex_lock(&dev->clientlist_mutex);
        list_del(&k->client.list);
        mutex_unlock(&dev->clientlist_mutex);
        release_client(k);
    }
    ld->kms_client = NULL;
    ldrm_kfree(k);
    ldrm_leave(&f);
}

int linuxdrm_kms_output(struct linuxdrm_kms *k, uint32_t index, struct linuxdrm_kms_output *o,
                        struct linuxdrm_kms_mode *modes, uint32_t max)
{
    struct ldrm_frame f;
    if (!k || !o) return -EINVAL;
    if (k->released) return -ENODEV;
    struct drm_device *dev = k->ld->drm;
    int ret = ldrm_enter(&f, k->ld);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    struct drm_connector_list_iter it;
    struct drm_connector *c, *found = NULL;
    uint32_t i = 0;
    drm_connector_list_iter_begin(dev, &it);
    drm_client_for_each_connector_iter(c, &it) {
        if (i++ == index) { drm_connector_get(c); found = c; break; }
    }
    drm_connector_list_iter_end(&it);
    if (!found) { ldrm_leave(&f); return -ENOENT; }
    mutex_lock(&dev->mode_config.mutex);
    int count = found->funcs->fill_modes(found, dev->mode_config.max_width, dev->mode_config.max_height);
    memset(o, 0, sizeof(*o));
    o->connector_id = found->base.id;
    o->connector_type = (uint32_t)found->connector_type;
    o->status = (uint32_t)found->status;
    o->modes = count > 0 ? (uint32_t)count : 0;
    o->width_mm = found->display_info.width_mm;
    o->height_mm = found->display_info.height_mm;
    strscpy(o->name, found->name ? found->name : "", sizeof(o->name));
    struct drm_display_mode *mode;
    uint32_t n = 0;
    list_for_each_entry(mode, &found->modes, head) {
        if (n >= max || !modes) break;
        struct linuxdrm_kms_mode *d = &modes[n++];
        d->clock = (uint32_t)mode->clock;
        d->hdisplay = mode->hdisplay; d->hsync_start = mode->hsync_start; d->hsync_end = mode->hsync_end;
        d->htotal = mode->htotal; d->vdisplay = mode->vdisplay; d->vsync_start = mode->vsync_start;
        d->vsync_end = mode->vsync_end; d->vtotal = mode->vtotal; d->flags = mode->flags; d->type = mode->type;
        d->vrefresh = (uint32_t)drm_mode_vrefresh(mode);
        strscpy(d->name, mode->name, sizeof(d->name));
    }
    mutex_unlock(&dev->mode_config.mutex);
    drm_connector_put(found);
    ldrm_leave(&f);
    return 0;
}

/* The client's modesets for width x height (drm_client_modeset_probe) with
 * fb as their framebuffer; -ENOENT when no connected output takes it. */
static int configure(struct linuxdrm_kms *k, uint32_t width, uint32_t height, struct drm_framebuffer *fb)
{
    int ret = drm_client_modeset_probe(&k->client, width, height);
    if (ret) return ret;
    bool any = false;
    struct drm_mode_set *ms;
    mutex_lock(&k->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &k->client) {
        any |= ms->mode != NULL;
        ms->fb = ms->mode ? fb : NULL;
    }
    mutex_unlock(&k->client.modeset_mutex);
    return any ? 0 : -ENOENT;
}

int linuxdrm_kms_set(struct linuxdrm_kms *k, uint32_t width, uint32_t height, void **pixels, uint32_t *pitch)
{
    struct ldrm_frame f;
    if (!k || !width || !height || width > 8192 || height > 8192) return -EINVAL;
    if (k->released) return -ENODEV;
    int ret = ldrm_enter(&f, k->ld);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    struct drm_device *dev = k->ld->drm;
    /* A file is the DRM master (a KMS DDX): it owns the display until it
     * closes (drm_client_modeset_commit would answer the same). */
    if (!drm_master_internal_acquire(dev)) { ldrm_leave(&f); return -EBUSY; }
    drm_master_internal_release(dev);
    struct drm_client_buffer *buffer = drm_client_framebuffer_create(&k->client, width, height, DRM_FORMAT_XRGB8888);
    if (IS_ERR(buffer)) { ldrm_leave(&f); return (int)PTR_ERR(buffer); }
    struct iosys_map map;
    ret = drm_client_buffer_vmap(buffer, &map);
    if (!ret) ret = configure(k, width, height, buffer->fb);
    if (!ret) ret = drm_client_modeset_commit(&k->client);
    if (ret) {
        /* The probe replaced the client's modesets: the committed
         * configuration (or none) again, so a later restore commits it. */
        if (k->buffer) (void)configure(k, k->width, k->height, k->buffer->fb);
        else (void)configure(k, width, height, NULL);
        drm_client_buffer_vunmap(buffer);
        drm_client_framebuffer_delete(buffer);
        ldrm_leave(&f);
        return ret;
    }
    drop_buffer(k);                                           /* the previous scanout, now unused */
    k->buffer = buffer;
    k->map = map;
    k->width = width;
    k->height = height;
    k->ld->kms_commits++;
    if (pixels) *pixels = map.is_iomem ? (void *)map.vaddr_iomem : map.vaddr;
    if (pitch) *pitch = buffer->fb->pitches[0];
    ldrm_leave(&f);
    return 0;
}

int linuxdrm_kms_off(struct linuxdrm_kms *k)
{
    struct ldrm_frame f;
    if (!k) return -EINVAL;
    if (k->released) return -ENODEV;
    int ret = ldrm_enter(&f, k->ld);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ret = drm_client_modeset_dpms(&k->client, DRM_MODE_DPMS_OFF);
    ldrm_leave(&f);
    return ret;
}

/* Suspend/resume of the whole display around a DOS session's VGA
 * ownership. An atomic module: drm_mode_config_helper_suspend/resume
 * (drm_modeset_helper.c, the state saved and committed again). A legacy
 * (non-atomic) module, as radeon_suspend_kms/radeon_resume_kms
 * (radeon_device.c v6.1.100, 1562-1569 and 1733-1741) and nouveau's nv04
 * display do it: output polling off, every connector's DPMS off under the
 * mode locks; at resume drm_helper_resume_force_mode programs every
 * enabled CRTC's mode again (the DOS session reprogrammed the hardware),
 * the connectors on, polling on. The module's own power-management entry
 * points (register save, GART, firmware) are not called: the device stays
 * powered. */
static int helper_state(struct linuxdrm_device *ld, bool suspend)
{
    struct ldrm_frame f;
    if (!ld || !ld->drm) return -EINVAL;
    if (ld->kms_policy != LINUXDRM_KMS_PROVIDER) return -EACCES;
    int ret = ldrm_enter(&f, ld);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    struct drm_device *dev = ld->drm;
    if (drm_drv_uses_atomic_modeset(dev)) {
        ret = suspend ? drm_mode_config_helper_suspend(dev) : drm_mode_config_helper_resume(dev);
    } else {
        struct drm_connector *connector;
        /* Output polling only where the module initialised it (the
         * helpers warn otherwise, drm_probe_helper.c 825-842). */
        bool poll = dev->mode_config.poll_enabled;
        if (suspend && poll) drm_kms_helper_poll_disable(dev);
        else if (!suspend) drm_helper_resume_force_mode(dev);
        drm_modeset_lock_all(dev);
        list_for_each_entry(connector, &dev->mode_config.connector_list, head)
            drm_helper_connector_dpms(connector, suspend ? DRM_MODE_DPMS_OFF : DRM_MODE_DPMS_ON);
        drm_modeset_unlock_all(dev);
        if (!suspend && poll) drm_kms_helper_poll_enable(dev);
        ret = 0;
    }
    ldrm_leave(&f);
    return ret;
}
int linuxdrm_kms_suspend(struct linuxdrm_device *ld) { return helper_state(ld, true); }
int linuxdrm_kms_resume(struct linuxdrm_device *ld) { return helper_state(ld, false); }
