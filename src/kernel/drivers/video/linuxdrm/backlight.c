/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops round 2, addendum 2: the backlight class of the shared Linux
 * DRM layer (ciuki_linuxdrm_backlight.h), one for every module, and its
 * publication to the kernel's backlight service (linuxdrm.h
 * backlight_publish, linuxdrm_backlight_request).
 *
 * Linux v6.1.100 drivers/video/backlight/backlight.c (git blob
 * b788ff3d0f45ea0c1cd751a01b83762ad53a69d0): the class's device list
 * (backlight_dev_list, 66-67), register 405-462, unregister 520-549,
 * force_update 384-402, set_brightness 230-251, the actual_brightness read
 * 288-305, get_by_type 480-496, get_by_name 509-516 (class_find_device_by_name
 * takes a reference), the notifier chain 68, 574-595. Without sysfs and
 * uevents (backlight_generate_event 160-179 notifies user space; here the
 * user is the kernel's service: the change is reported through
 * backlight_report) and without the fb notifier (CONFIG_FB's
 * backlight_register_fb; CiukiOS has no fbdev clients of the class).
 *
 * Which device is published follows the kernel's one-method service: the
 * first device a binding registers; when it goes, the next one still
 * registered. Requests (brightness_store's role) are applied in the owner's
 * context without a held lock (port.c run_deferred). */
#include "port.h"
#include <ciuki_linuxdrm_backlight.h>

struct ldrm_backlight {
    struct backlight_device bd;
    const struct linuxdrm_device *owner;    /* the binding that registered it */
    char name[48];
};
static LIST_HEAD(backlight_dev_list);
static struct notifier_block *backlight_notifier;

/* The published device and the request slot (single word: tag in the top
 * two bits, brightness below; 0 none). live: 0 nothing published, 1
 * published, 2 its binding was quarantined or lost (requests -EIO). */
static struct {
    struct ldrm_backlight *published;
    volatile uint32_t live;
    volatile uint32_t request;
    unsigned applied, replaced;
} bl;

static struct ldrm_backlight *of(struct backlight_device *bd) { return container_of(bd, struct ldrm_backlight, bd); }
static const struct linuxdrm_device *owner_now(void) { return ldrm.binding ? ldrm.binding : ldrm.bound; }

/* kernel/notifier.c's blocking chain (as acpi.c's): priority order,
 * every call a recorded callback. */
static void notify(unsigned long val, struct backlight_device *bd)
{
    for (struct notifier_block *nb = backlight_notifier, *next; nb; nb = next) {
        next = nb->next;
        struct ldrm_callback cb;
        ldrm_callback_begin(&cb, nb, (uintptr_t)nb->notifier_call);
        int ret = nb->notifier_call(nb, val, bd);
        ldrm_callback_end(&cb);
        if (ret & NOTIFY_STOP_MASK) break;
    }
}
int ldrm_backlight_register_notifier(struct notifier_block *nb)
{
    struct notifier_block **nl = &backlight_notifier;
    while (*nl) {
        if (*nl == nb) { WARN(1, "notifier callback already registered"); return -EEXIST; }
        if (nb->priority > (*nl)->priority) break;
        nl = &(*nl)->next;
    }
    nb->next = *nl;
    *nl = nb;
    return 0;
}
int ldrm_backlight_unregister_notifier(struct notifier_block *nb)
{
    for (struct notifier_block **nl = &backlight_notifier; *nl; nl = &(*nl)->next)
        if (*nl == nb) { *nl = nb->next; return 0; }
    return -ENOENT;
}

/* actual_brightness_show 288-305: get_brightness under ops_lock, else the
 * property; a negative answer is the error. */
static int actual_brightness(struct backlight_device *bd)
{
    int rc = -ENXIO;
    mutex_lock(&bd->ops_lock);
    if (bd->ops && bd->ops->get_brightness) {
        struct ldrm_callback cb;
        ldrm_callback_begin(&cb, bd, (uintptr_t)bd->ops->get_brightness);
        rc = bd->ops->get_brightness(bd);
        ldrm_callback_end(&cb);
    } else if (bd->ops) {
        rc = bd->props.brightness;
    }
    mutex_unlock(&bd->ops_lock);
    return rc;
}

static void publish(struct ldrm_backlight *b)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    if (bl.published || !p || !p->backlight_publish) return;
    int max = b->bd.props.max_brightness, now = b->bd.props.brightness;
    if (max <= 0 || now < 0 || now > max || (uint32_t)max >= LINUXDRM_BACKLIGHT_LIMIT) {
        ldrm_record("[linuxdrm] backlight %s: max %d brightness %d not published", b->name, max, now);
        return;
    }
    int e = p->backlight_publish(p->ctx, (uint32_t)max, (uint32_t)now, (uint32_t)b->bd.props.type);
    ldrm_record("[linuxdrm] backlight %s type=%d max=%d brightness=%d published=%d", b->name, (int)b->bd.props.type,
                max, now, e);
    if (e) return;
    __atomic_store_n(&bl.request, 0, __ATOMIC_RELAXED);
    bl.published = b;
    __atomic_store_n(&bl.live, 1, __ATOMIC_RELEASE);
}

static void withdraw(struct ldrm_backlight *b)
{
    if (bl.published != b) return;
    const struct linuxdrm_platform *p = ldrm.platform;
    __atomic_store_n(&bl.live, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&bl.request, 0, __ATOMIC_RELEASE);
    bl.published = NULL;
    if (p && p->backlight_withdraw) p->backlight_withdraw(p->ctx);
}
/* Nothing published: the oldest device still registered with its ops (the
 * list is newest first, as backlight_dev_list's list_add). */
static void publish_next(void)
{
    struct ldrm_backlight *next = NULL, *c;
    if (bl.published) return;
    list_for_each_entry(c, &backlight_dev_list, bd.entry) if (c->bd.ops && c->owner) next = c;
    if (next) publish(next);
}

static void bl_device_release(struct device *dev)
{
    kfree(of(to_backlight_device(dev)));
}

/* backlight_device_register 405-462. */
struct backlight_device *ldrm_backlight_device_register(const char *name, struct device *parent, void *devdata,
                                                        const struct backlight_ops *ops,
                                                        const struct backlight_properties *props)
{
    struct ldrm_backlight *b = kzalloc(sizeof(*b), GFP_KERNEL);
    if (!b) return ERR_PTR(-ENOMEM);
    struct backlight_device *new_bd = &b->bd;
    mutex_init(&new_bd->update_lock);
    mutex_init(&new_bd->ops_lock);
    new_bd->dev.parent = parent;
    new_bd->dev.release = bl_device_release;
    strscpy(b->name, name ? name : "", sizeof(b->name));     /* dev_set_name(&new_bd->dev, "%s", name) */
    new_bd->dev.init_name = b->name;
    device_initialize(&new_bd->dev);                          /* device_register's first reference */
    dev_set_drvdata(&new_bd->dev, devdata);
    if (props) {
        memcpy(&new_bd->props, props, sizeof(struct backlight_properties));
        if (props->type <= 0 || props->type >= BACKLIGHT_TYPE_MAX) {
            WARN(1, "%s: invalid backlight type", name);
            new_bd->props.type = BACKLIGHT_RAW;
        }
    } else {
        new_bd->props.type = BACKLIGHT_RAW;
    }
    new_bd->ops = ops;
    b->owner = owner_now();
    list_add(&new_bd->entry, &backlight_dev_list);
    notify(BACKLIGHT_REGISTERED, new_bd);
    publish(b);
    return new_bd;
}

/* backlight_device_unregister 520-549. */
void ldrm_backlight_device_unregister(struct backlight_device *bd)
{
    if (!bd) return;
    list_del(&bd->entry);
    notify(BACKLIGHT_UNREGISTERED, bd);
    mutex_lock(&bd->ops_lock);
    bd->ops = NULL;
    mutex_unlock(&bd->ops_lock);
    withdraw(of(bd));
    publish_next();
    put_device(&bd->dev);                                     /* device_unregister */
}

/* backlight_device_set_brightness 230-251, then backlight_generate_event
 * (BACKLIGHT_UPDATE_SYSFS): the published device's new value is reported
 * by the caller (the request's own report). */
int ldrm_backlight_device_set_brightness(struct backlight_device *bd, unsigned long brightness)
{
    int rc = -ENXIO;
    mutex_lock(&bd->ops_lock);
    if (bd->ops) {
        if (brightness > (unsigned long)bd->props.max_brightness) {
            rc = -EINVAL;
        } else {
            bd->props.brightness = (int)brightness;
            struct ldrm_callback cb;
            ldrm_callback_begin(&cb, bd, (uintptr_t)bd->ops->update_status);
            rc = backlight_update_status(bd);
            ldrm_callback_end(&cb);
        }
    }
    mutex_unlock(&bd->ops_lock);
    return rc;
}

/* backlight_force_update 384-402: the device read again; the event
 * (backlight_generate_event) is the report of a change not requested
 * through the layer (tag 0). */
void ldrm_backlight_force_update(struct backlight_device *bd, enum backlight_update_reason reason)
{
    (void)reason;
    int brightness = -ENXIO;
    mutex_lock(&bd->ops_lock);
    if (bd->ops && bd->ops->get_brightness) {
        struct ldrm_callback cb;
        ldrm_callback_begin(&cb, bd, (uintptr_t)bd->ops->get_brightness);
        brightness = bd->ops->get_brightness(bd);
        ldrm_callback_end(&cb);
        if (brightness >= 0) bd->props.brightness = brightness;
        else dev_err(&bd->dev, "Could not update brightness from device: %d\n", brightness);
    }
    mutex_unlock(&bd->ops_lock);
    const struct linuxdrm_platform *p = ldrm.platform;
    if (bl.published == of(bd) && p && p->backlight_report && bd->props.brightness >= 0)
        p->backlight_report(p->ctx, (uint32_t)bd->props.brightness, 0, brightness < 0 ? brightness : 0);
}

/* backlight_device_get_by_type 480-496 (no reference). */
struct backlight_device *ldrm_backlight_device_get_by_type(enum backlight_type type)
{
    struct backlight_device *bd;
    list_for_each_entry(bd, &backlight_dev_list, entry) if (bd->props.type == type) return bd;
    return NULL;
}

/* backlight_device_get_by_name 509-516: a reference the caller drops with
 * put_device (class_find_device_by_name). */
struct backlight_device *ldrm_backlight_device_get_by_name(const char *name)
{
    struct backlight_device *bd;
    if (!name) return NULL;
    list_for_each_entry(bd, &backlight_dev_list, entry)
        if (!strcmp(of(bd)->name, name)) { get_device(&bd->dev); return bd; }
    return NULL;
}

struct backlight_device *ldrm_backlight_of(const struct linuxdrm_device *owner)
{
    struct ldrm_backlight *b, *first = NULL;
    list_for_each_entry(b, &backlight_dev_list, bd.entry) if (b->owner == owner && b->bd.ops) first = b;
    return first ? &first->bd : NULL;
}
unsigned ldrm_backlight_count(const struct linuxdrm_device *owner)
{
    unsigned n = 0;
    struct ldrm_backlight *b;
    list_for_each_entry(b, &backlight_dev_list, bd.entry) if (b->owner == owner) n++;
    return n;
}

/* ---- the kernel's requests (linuxdrm.h) ------------------------------------ */
int linuxdrm_backlight_request(uint32_t brightness, uint32_t tag)
{
    if (!tag || tag > LINUXDRM_BACKLIGHT_TAG_MAX || brightness >= LINUXDRM_BACKLIGHT_LIMIT) return -EINVAL;
    uint32_t live = __atomic_load_n(&bl.live, __ATOMIC_ACQUIRE);
    if (!live) return -ENODEV;
    if (live != 1) return -EIO;
    if (__atomic_exchange_n(&bl.request, tag << 30 | brightness, __ATOMIC_ACQ_REL))
        __atomic_add_fetch(&bl.replaced, 1, __ATOMIC_RELAXED);
    return 0;
}

/* port.c run_deferred, no lock held: the queued request on the published
 * device, when its binding is the bound one and not held for the firmware
 * (a request then waits for the release). false: nothing applied. */
bool ldrm_backlight_apply(void)
{
    struct ldrm_backlight *b = bl.published;
    if (!b || ldrm.nlocks || __atomic_load_n(&bl.live, __ATOMIC_ACQUIRE) != 1 || !ldrm.bound ||
        b->owner != ldrm.bound || ldrm.bound->held || ldrm.bound->quarantined || ldrm.bound->owner_lost)
        return false;
    uint32_t r = __atomic_exchange_n(&bl.request, 0, __ATOMIC_ACQ_REL);
    if (!r) return false;
    uint32_t tag = r >> 30, brightness = r & (LINUXDRM_BACKLIGHT_LIMIT - 1u);
    int e = ldrm_backlight_device_set_brightness(&b->bd, brightness);
    int now = actual_brightness(&b->bd);
    bl.applied++;
    const struct linuxdrm_platform *p = ldrm.platform;
    if (bl.published == b && p && p->backlight_report)
        p->backlight_report(p->ctx, now >= 0 ? (uint32_t)now : brightness, tag, e ? e : now < 0 ? now : 0);
    if (e || now < 0) ldrm_record("[linuxdrm] backlight %s: brightness %u tag %u error %d actual %d", b->name,
                                  brightness, tag, e, now);
    return true;
}

/* The binding is quarantined or its owner lost (device.c, port.c): its
 * published device takes no more requests. Any context. */
void ldrm_backlight_lost(const struct linuxdrm_device *dev)
{
    struct ldrm_backlight *b = bl.published;
    if (b && b->owner == dev) __atomic_store_n(&bl.live, 2, __ATOMIC_RELEASE);
}

/* The unbind (or a failed probe's teardown): a class device the module left
 * registered is unlinked with a record (its ops cleared, never called
 * again; the memory stays, the module may still name it), and its
 * publication withdrawn. */
void ldrm_backlight_release(const struct linuxdrm_device *dev)
{
    struct ldrm_backlight *b, *n;
    list_for_each_entry_safe(b, n, &backlight_dev_list, bd.entry) {
        if (b->owner != dev) continue;
        ldrm_record("[linuxdrm] backlight %s left registered by the module: unlinked", b->name);
        list_del_init(&b->bd.entry);
        b->bd.ops = NULL;
        b->owner = NULL;
        withdraw(b);
    }
    publish_next();
}

void ldrm_backlight_stats(unsigned *applied, unsigned *replaced)
{
    *applied = bl.applied;
    *replaced = __atomic_load_n(&bl.replaced, __ATOMIC_RELAXED);
}
