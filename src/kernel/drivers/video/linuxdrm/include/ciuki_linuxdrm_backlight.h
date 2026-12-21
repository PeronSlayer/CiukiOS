/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops round 2, addendum 2: the backlight class of the shared Linux
 * DRM layer, one copy for every Linux v6.1.100 display module (i915's
 * display/intel_backlight.c now; radeon's and nouveau's backlight code when
 * their lanes link to it). A module includes this header where its units
 * include <linux/backlight.h> and does not define the class itself.
 *
 * Types and inline helpers: include/linux/backlight.h of v6.1.100 (23-461),
 * with the same member order, so a module compiled against the upstream
 * header's layout and the layer agree; fb_bl_on keeps FB_MAX (32, include/
 * uapi/linux/fb.h) elements. The helpers that need the FB_BLANK_* values
 * (backlight_enable, backlight_disable, backlight_is_blank,
 * backlight_get_brightness) are defined when the includer has
 * <linux/fb.h>'s FB_MAX (the uapi header defines both together).
 *
 * Functions: drivers/video/backlight/backlight.c of v6.1.100 (git blob
 * b788ff3d0f45ea0c1cd751a01b83762ad53a69d0), served by linuxdrm/backlight.c
 * under ldrm_ names (the layer's Linux names are namespaced; a module that
 * still defines the Linux names itself keeps linking): register (405-462),
 * unregister (520-549), force_update (384-402), set_brightness (230-251),
 * get_by_type (480-496), get_by_name (509-516), the backlight notifier
 * chain (BACKLIGHT_REGISTERED/UNREGISTERED, 574-595). No sysfs, uevent or
 * fb notifier (CiukiOS has neither); the class's user is the kernel's
 * backlight service, through the platform's backlight_publish (linuxdrm.h)
 * and linuxdrm_backlight_request. */
#ifndef CIUKI_LINUXDRM_BACKLIGHT_H
#define CIUKI_LINUXDRM_BACKLIGHT_H

enum backlight_update_reason {
    BACKLIGHT_UPDATE_HOTKEY,
    BACKLIGHT_UPDATE_SYSFS,
};
enum backlight_type {
    BACKLIGHT_RAW = 1,
    BACKLIGHT_PLATFORM,
    BACKLIGHT_FIRMWARE,
    BACKLIGHT_TYPE_MAX,
};
enum backlight_notification {
    BACKLIGHT_REGISTERED,
    BACKLIGHT_UNREGISTERED,
};
enum backlight_scale {
    BACKLIGHT_SCALE_UNKNOWN = 0,
    BACKLIGHT_SCALE_LINEAR,
    BACKLIGHT_SCALE_NON_LINEAR,
};
struct backlight_device;
struct fb_info;
struct backlight_ops {
    unsigned int options;
#define BL_CORE_SUSPENDRESUME (1 << 0)
    int (*update_status)(struct backlight_device *);
    int (*get_brightness)(struct backlight_device *);
    int (*check_fb)(struct backlight_device *bd, struct fb_info *info);
};
struct backlight_properties {
    int brightness;
    int max_brightness;
    int power;
    int fb_blank;
    enum backlight_type type;
    unsigned int state;
#define BL_CORE_SUSPENDED (1 << 0)
#define BL_CORE_FBBLANK (1 << 1)
    enum backlight_scale scale;
};
#define CIUKI_LDRM_FB_MAX 32
#ifdef FB_MAX
_Static_assert(FB_MAX == CIUKI_LDRM_FB_MAX, "include/uapi/linux/fb.h FB_MAX");
#endif
struct backlight_device {
    struct backlight_properties props;
    struct mutex update_lock;
    struct mutex ops_lock;
    const struct backlight_ops *ops;
    struct notifier_block fb_notif;
    struct list_head entry;
    struct device dev;
    bool fb_bl_on[CIUKI_LDRM_FB_MAX];
    int use_count;
};

static inline int backlight_update_status(struct backlight_device *bd)
{
    int ret = -ENOENT;
    mutex_lock(&bd->update_lock);
    if (bd->ops && bd->ops->update_status) ret = bd->ops->update_status(bd);
    mutex_unlock(&bd->update_lock);
    return ret;
}
#ifdef FB_MAX
static inline int backlight_enable(struct backlight_device *bd)
{
    if (!bd) return 0;
    bd->props.power = FB_BLANK_UNBLANK;
    bd->props.fb_blank = FB_BLANK_UNBLANK;
    bd->props.state &= ~BL_CORE_FBBLANK;
    return backlight_update_status(bd);
}
static inline int backlight_disable(struct backlight_device *bd)
{
    if (!bd) return 0;
    bd->props.power = FB_BLANK_POWERDOWN;
    bd->props.fb_blank = FB_BLANK_POWERDOWN;
    bd->props.state |= BL_CORE_FBBLANK;
    return backlight_update_status(bd);
}
static inline bool backlight_is_blank(const struct backlight_device *bd)
{
    return bd->props.power != FB_BLANK_UNBLANK || bd->props.fb_blank != FB_BLANK_UNBLANK ||
           bd->props.state & (BL_CORE_SUSPENDED | BL_CORE_FBBLANK);
}
static inline int backlight_get_brightness(const struct backlight_device *bd)
{
    return backlight_is_blank(bd) ? 0 : bd->props.brightness;
}
#endif

struct backlight_device *ldrm_backlight_device_register(const char *name, struct device *dev, void *devdata,
                                                        const struct backlight_ops *ops,
                                                        const struct backlight_properties *props);
void ldrm_backlight_device_unregister(struct backlight_device *bd);
void ldrm_backlight_force_update(struct backlight_device *bd, enum backlight_update_reason reason);
int ldrm_backlight_register_notifier(struct notifier_block *nb);
int ldrm_backlight_unregister_notifier(struct notifier_block *nb);
struct backlight_device *ldrm_backlight_device_get_by_name(const char *name);
struct backlight_device *ldrm_backlight_device_get_by_type(enum backlight_type type);
int ldrm_backlight_device_set_brightness(struct backlight_device *bd, unsigned long brightness);
#define backlight_device_register(n, d, data, o, p) ldrm_backlight_device_register((n), (d), (data), (o), (p))
#define backlight_device_unregister(bd) ldrm_backlight_device_unregister(bd)
#define backlight_force_update(bd, r) ldrm_backlight_force_update((bd), (r))
#define backlight_register_notifier(nb) ldrm_backlight_register_notifier(nb)
#define backlight_unregister_notifier(nb) ldrm_backlight_unregister_notifier(nb)
#define backlight_device_get_by_name(n) ldrm_backlight_device_get_by_name(n)
#define backlight_device_get_by_type(t) ldrm_backlight_device_get_by_type(t)
#define backlight_device_set_brightness(bd, b) ldrm_backlight_device_set_brightness((bd), (b))
#define to_backlight_device(obj) container_of(obj, struct backlight_device, dev)
static inline void *bl_get_data(struct backlight_device *bl_dev) { return dev_get_drvdata(&bl_dev->dev); }
/* include/linux/backlight.h 469-477 without CONFIG_OF (no device tree). */
struct device_node;
static inline struct backlight_device *of_find_backlight_by_node(struct device_node *node)
{ (void)node; return NULL; }

/* Glue for the port's own seams (not Linux): the class devices a binding
 * registered (its first, NULL without one; how many). */
struct linuxdrm_device;
struct backlight_device *ldrm_backlight_of(const struct linuxdrm_device *owner);
unsigned ldrm_backlight_count(const struct linuxdrm_device *owner);
#endif
