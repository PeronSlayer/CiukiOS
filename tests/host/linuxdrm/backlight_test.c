/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops round 2, addendum 2: the layer's backlight class
 * (linuxdrm/backlight.c, ciuki_linuxdrm_backlight.h: Linux v6.1.100
 * drivers/video/backlight/backlight.c) and its publication on the test
 * platform (linuxdrm_test.c: backlight_publish/report/withdraw):
 * register (type check, name, devdata, notifier REGISTERED), get_by_name
 * with its reference, get_by_type, the first device published, requests
 * applied only at the owner's deferred-work point without a held lock (a
 * newer request replaces a queued one; a held binding waits), the
 * set_brightness range answer, force_update's report, unregister with the
 * next device published, a refused publication, a quarantined binding
 * (-EIO), and the release of what a module left registered. */
#include "port.h"
#include <ciuki_linuxdrm_backlight.h>
#define CHECK(c) do { if (!(c)) return -__LINE__; } while (0)

/* The platform's side (linuxdrm_test.c names these in its PLATFORM). */
static struct { unsigned publishes, reports, withdraws; uint32_t max, brightness, type, value, tag; int error, answer; } pub;
int ciuki_bl_publish(void *ctx, uint32_t max, uint32_t brightness, uint32_t type)
{
    (void)ctx;
    pub.publishes++; pub.max = max; pub.brightness = brightness; pub.type = type;
    return pub.answer;
}
void ciuki_bl_report(void *ctx, uint32_t value, uint32_t tag, int error)
{
    (void)ctx;
    pub.reports++; pub.value = value; pub.tag = tag; pub.error = error;
}
void ciuki_bl_withdraw(void *ctx) { (void)ctx; pub.withdraws++; }

/* A panel: update_status writes the "hardware", get_brightness reads it. */
struct panel { int hw, updates, reads; int fail_read; };
static int panel_update(struct backlight_device *bd)
{
    struct panel *p = bl_get_data(bd);
    p->updates++;
    p->hw = bd->props.brightness;
    return 0;
}
static int panel_get(struct backlight_device *bd)
{
    struct panel *p = bl_get_data(bd);
    p->reads++;
    return p->fail_read ? p->fail_read : p->hw;
}
static const struct backlight_ops panel_ops = { .update_status = panel_update, .get_brightness = panel_get };
static const struct backlight_ops plain_ops = { .update_status = panel_update };

static unsigned registered_events, unregistered_events;
static struct backlight_device *last_event;
static int bl_event(struct notifier_block *nb, unsigned long val, void *data)
{
    (void)nb;
    if (val == BACKLIGHT_REGISTERED) registered_events++;
    else if (val == BACKLIGHT_UNREGISTERED) unregistered_events++;
    last_event = data;
    return NOTIFY_OK;
}
static struct backlight_device *left;   /* reachable for LeakSanitizer after the release */

int ciuki_backlight_tests(void)
{
    static struct linuxdrm_device owner, other;
    struct linuxdrm_device *saved_bound = ldrm.bound, *saved_binding = ldrm.binding;
    struct notifier_block nb = { .notifier_call = bl_event };
    CHECK(!backlight_register_notifier(&nb) && backlight_register_notifier(&nb) == -EEXIST);
    CHECK(linuxdrm_backlight_request(10, 1) == -ENODEV);             /* nothing published */

    /* Registration during the probe (the binding in progress), Linux's
     * register: props copied, an invalid type made RAW with a warning. */
    ldrm.binding = &owner; ldrm.bound = NULL;
    struct panel a = { .hw = 40 }, b = { .hw = 5 };
    struct backlight_properties props = { .type = BACKLIGHT_RAW, .max_brightness = 100, .brightness = 40 };
    struct backlight_device *bd = backlight_device_register("intel_backlight", NULL, &a, &panel_ops, &props);
    CHECK(!IS_ERR(bd) && bl_get_data(bd) == &a && bd->props.max_brightness == 100 && bd->ops == &panel_ops);
    CHECK(registered_events == 1 && last_event == bd);
    CHECK(pub.publishes == 1 && pub.max == 100 && pub.brightness == 40 && pub.type == BACKLIGHT_RAW);
    struct backlight_properties bad = { .type = 7, .max_brightness = 15, .brightness = 3 };
    struct backlight_device *second = backlight_device_register("card0-LVDS-1-backlight", NULL, &b, &plain_ops, &bad);
    CHECK(!IS_ERR(second) && second->props.type == BACKLIGHT_RAW && pub.publishes == 1);   /* one published */
    CHECK(ldrm_backlight_of(&owner) == bd && ldrm_backlight_count(&owner) == 2 && !ldrm_backlight_of(&other));
    /* get_by_name takes a reference (intel_backlight.c 984-986 puts it). */
    struct backlight_device *found = backlight_device_get_by_name("intel_backlight");
    CHECK(found == bd && bd->dev.refs_ciuki == 2);
    put_device(&found->dev);
    CHECK(bd->dev.refs_ciuki == 1 && !backlight_device_get_by_name("acpi_video0"));
    CHECK(backlight_device_get_by_type(BACKLIGHT_RAW) && !backlight_device_get_by_type(BACKLIGHT_FIRMWARE));
    ldrm.binding = NULL; ldrm.bound = &owner;                            /* the bind completed */

    /* Requests: checked, queued, applied at the next deferred-work point
     * without a held lock, reported with their tag and actual value. */
    CHECK(linuxdrm_backlight_request(10, 0) == -EINVAL && linuxdrm_backlight_request(10, 4) == -EINVAL);
    CHECK(linuxdrm_backlight_request(LINUXDRM_BACKLIGHT_LIMIT, 1) == -EINVAL);
    CHECK(!linuxdrm_backlight_request(70, 1) && a.hw == 40 && !pub.reports);
    ldrm_run_deferred();
    CHECK(a.hw == 70 && bd->props.brightness == 70 && pub.reports == 1 && pub.value == 70 && pub.tag == 1 && !pub.error);
    CHECK(!linuxdrm_backlight_request(20, 1) && !linuxdrm_backlight_request(25, 2));   /* the newer replaces */
    ldrm_run_deferred();
    unsigned applied = 0, replaced = 0;
    ldrm_backlight_stats(&applied, &replaced);
    CHECK(a.hw == 25 && pub.reports == 2 && pub.tag == 2 && applied == 2 && replaced == 1);
    ldrm_run_deferred();
    CHECK(pub.reports == 2);                                             /* nothing queued */
    /* Out of range: set_brightness's -EINVAL, the actual value reported. */
    CHECK(!linuxdrm_backlight_request(101, 1));
    ldrm_run_deferred();
    CHECK(a.hw == 25 && pub.reports == 3 && pub.value == 25 && pub.error == -EINVAL);
    /* A failing read reports the requested value with the read's error. */
    a.fail_read = -EIO;
    CHECK(!linuxdrm_backlight_request(30, 1));
    ldrm_run_deferred();
    CHECK(a.hw == 30 && pub.reports == 4 && pub.value == 30 && pub.error == -EIO);
    a.fail_read = 0;
    /* A held binding (firmware hand-over) keeps the request until release. */
    owner.held = 1;
    CHECK(!linuxdrm_backlight_request(55, 1));
    ldrm_run_deferred();
    CHECK(a.hw == 30 && pub.reports == 4);
    owner.held = 0;
    ldrm_run_deferred();
    CHECK(a.hw == 55 && pub.reports == 5);
    /* A request is never applied under a held lock. */
    struct mutex m; mutex_init(&m);
    CHECK(!linuxdrm_backlight_request(60, 1));
    mutex_lock(&m);
    CHECK(!ldrm_backlight_apply());
    mutex_unlock(&m);
    CHECK(ldrm_backlight_apply() && a.hw == 60);
    /* force_update: the module's own change (a hotkey), read and reported
     * with tag 0. */
    a.hw = 33;
    backlight_force_update(bd, BACKLIGHT_UPDATE_HOTKEY);
    CHECK(bd->props.brightness == 33 && pub.reports == 7 && pub.value == 33 && pub.tag == 0 && !pub.error);

    /* Unregister: ops cleared, publication withdrawn, the next device
     * still registered published, UNREGISTERED notified. */
    backlight_device_unregister(bd);
    CHECK(unregistered_events == 1 && pub.withdraws == 1 && pub.publishes == 2 && pub.max == 15 && pub.brightness == 3);
    CHECK(ldrm_backlight_of(&owner) == second && ldrm_backlight_count(&owner) == 1);
    CHECK(!linuxdrm_backlight_request(9, 1));
    ldrm_run_deferred();
    CHECK(b.hw == 9 && pub.reports == 8 && pub.value == 9);              /* no get_brightness: the property */
    /* A quarantined binding: its device takes no more requests. */
    ldrm_backlight_lost(&other);
    CHECK(!linuxdrm_backlight_request(8, 1));
    ldrm_backlight_lost(&owner);
    CHECK(linuxdrm_backlight_request(7, 1) == -EIO);
    /* What the module left registered is unlinked and withdrawn at its
     * release; nothing is published any more. */
    left = second;
    ldrm_backlight_release(&owner);
    CHECK(pub.withdraws == 2 && ldrm_backlight_count(&owner) == 0 && !second->ops);
    CHECK(linuxdrm_backlight_request(7, 1) == -ENODEV);
    put_device(&left->dev);                                              /* the module's own put */
    left = NULL;

    /* The kernel keeps another method: the device stays registered,
     * unpublished, and a later unregister withdraws nothing. */
    pub.answer = -EBUSY;
    struct backlight_device *third = backlight_device_register("intel_backlight", NULL, &a, &panel_ops, &props);
    CHECK(!IS_ERR(third) && pub.publishes == 3 && linuxdrm_backlight_request(7, 1) == -ENODEV);
    backlight_device_unregister(third);
    CHECK(pub.withdraws == 2 && unregistered_events == 2);
    pub.answer = 0;
    CHECK(!backlight_unregister_notifier(&nb) && backlight_unregister_notifier(&nb) == -ENOENT);
    ldrm.bound = saved_bound; ldrm.binding = saved_binding;
    return 0;
}
