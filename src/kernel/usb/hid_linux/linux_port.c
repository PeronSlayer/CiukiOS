/* SPDX-License-Identifier: GPL-2.0-only
 * fx-usbhid: the services under the unmodified Linux v6.12 HID core
 * (hid-core.c, hid-input.c, hid-generic.c, hid-quirks.c in
 * third_party/linux-hid/drivers/hid) and the CiukiOS seam
 * include/ciuki/hid_linux.h. docs/validation/fx-usbhid.md lists every
 * difference from Linux; the short form is in ciuki_hid_linux.h.
 *
 * Probe path, as Linux runs it for a USB HID interface (usbhid_probe):
 * hid_allocate_device, the transport fields, hid_add_device. hid_add_device
 * calls hid_lookup_quirk, hid_ignore, the transport's parse, hid_scan_report
 * and device_add; this port's device_add binds hid-generic (no special
 * drivers are ported: Linux's hid.ignore_special_drivers=1 behaviour) and
 * runs the HID bus probe, which is hid-generic's probe: hid_parse and
 * hid_hw_start(HID_CONNECT_DEFAULT), i.e. hidinput_connect. Removal is
 * hid_destroy_device: device_del runs the HID bus remove (hid_hw_stop). */
#include <linux/hid.h>
#include <linux/input.h>
#include <ciuki/hid_linux.h>

/* ---- the seam's device ------------------------------------------------- */
struct ciuki_hid {
    struct hid_device *hdev;
    struct ciuki_hid_params p;
    uint8_t *descriptor;
    unsigned classes;
    u8 *buf;            /* one input report, padded to its declared size */
    unsigned buf_len;
    unsigned long held[BITS_TO_LONGS(KEY_CNT)];   /* keys/buttons the sink holds */
    struct input_dev *abs_dirty;   /* an absolute pointer moved since its last EV_SYN */
};
static struct ciuki_hid *seam_of(struct input_dev *dev)
{
    struct hid_device *hid = input_get_drvdata(dev);
    return hid && hid->ll_driver && hid->ll_driver->parse && hid->driver_data ? hid->driver_data : NULL;
}

/* ---- memory ------------------------------------------------------------ */
struct block { size_t size; size_t pad; };   /* keeps 8-byte payload alignment */
void *kmalloc(size_t n, gfp_t g)
{
    (void)g;
    if (n > SIZE_MAX - sizeof(struct block)) return NULL;
    struct block *b = ciuki_hid_platform_alloc(n + sizeof(*b));
    if (!b) return NULL;
    b->size = n;
    return b + 1;
}
void *kzalloc(size_t n, gfp_t g) { return kmalloc(n, g); }   /* platform memory is zeroed */
void *kmalloc_array(size_t n, size_t s, gfp_t g) { return s && n > SIZE_MAX / s ? NULL : kmalloc(n * s, g); }
void *kcalloc(size_t n, size_t s, gfp_t g) { return kmalloc_array(n, s, g); }
void kfree(const void *p) { if (p) ciuki_hid_platform_free((struct block *)p - 1); }
void *krealloc(const void *p, size_t n, gfp_t g)
{
    if (!p) return kmalloc(n, g);
    if (!n) { kfree(p); return NULL; }
    size_t old = ((const struct block *)p - 1)->size;
    if (n <= old) return (void *)p;
    void *q = kmalloc(n, g);
    if (!q) return NULL;
    memcpy(q, p, old);
    kfree(p);
    return q;
}
void *kmemdup(const void *p, size_t n, gfp_t g)
{
    void *q = kmalloc(n, g);
    if (q) memcpy(q, p, n);
    return q;
}

/* ---- strings and formatting ------------------------------------------- */
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b) return (unsigned char)*a - (unsigned char)*b;
        if (!*a) return 0;
    }
    return 0;
}
char *strchr(const char *s, int c)
{
    for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; }
}
char *strrchr(const char *s, int c)
{
    const char *r = NULL;
    for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; }
}
ssize_t strscpy(char *d, const char *s, size_t n)
{
    if (!n) return -E2BIG;
    size_t i = 0;
    for (; i + 1 < n && s[i]; i++) d[i] = s[i];
    d[i] = 0;
    return s[i] ? -E2BIG : (ssize_t)i;
}
/* Linux vsnprintf subset the four files use: %s %c %d %i %u %x %X %p %%,
 * flags '-' '0', width, 'l'/'ll'/'h'/'hh' and 'z' length modifiers. */
int hidport_vsnprintf(char *buf, size_t size, const char *f, va_list ap)
{
    size_t n = 0;
#define PUT(ch) do { if (n + 1 < size) buf[n] = (ch); n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        bool left = false, zero = false;
        for (;; f++) { if (*f == '-') left = true; else if (*f == '0') zero = true; else break; }
        unsigned width = 0;
        while (*f >= '0' && *f <= '9') width = width * 10 + (unsigned)(*f++ - '0');
        int longs = 0;
        while (*f == 'l' || *f == 'h' || *f == 'z') { if (*f == 'l') longs++; f++; }
        char tmp[24]; const char *s = tmp; size_t len = 0; bool neg = false;
        unsigned long long v = 0;
        switch (*f) {
        case 's': s = va_arg(ap, const char *); if (!s) s = "(null)"; len = strlen(s); break;
        case 'c': tmp[0] = (char)va_arg(ap, int); len = 1; break;
        case 'd': case 'i': {
            long long x = longs >= 2 ? va_arg(ap, long long) : longs ? va_arg(ap, long) : va_arg(ap, int);
            neg = x < 0; v = neg ? 0ull - (unsigned long long)x : (unsigned long long)x;
            goto number;
        }
        case 'u': case 'x': case 'X': case 'p':
            if (*f == 'p') { v = (uintptr_t)va_arg(ap, void *); zero = true; if (!width) width = sizeof(void *) * 2; }
            else v = longs >= 2 ? va_arg(ap, unsigned long long) : longs ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
        number: {
            unsigned base = (*f == 'x' || *f == 'X' || *f == 'p') ? 16 : 10;
            const char *digits = *f == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            char rev[24]; size_t r = 0;
            do { rev[r++] = digits[v % base]; v /= base; } while (v);
            if (neg) tmp[len++] = '-';
            while (r) tmp[len++] = rev[--r];
            s = tmp;
            break;
        }
        case '%': tmp[0] = '%'; len = 1; break;
        default: tmp[0] = '%'; tmp[1] = *f ? *f : 0; len = *f ? 2 : 1; if (!*f) f--; break;
        }
        size_t pad = width > len ? width - len : 0;
        if (!left && zero && neg && pad) { PUT('-'); s++; len--; }
        if (!left) while (pad--) PUT(zero ? '0' : ' ');
        for (size_t i = 0; i < len; i++) PUT(s[i]);
        if (left) while (pad--) PUT(' ');
    }
    if (size) buf[n < size ? n : size - 1] = 0;
    return (int)n;
#undef PUT
}
int snprintf(char *b, size_t n, const char *f, ...)
{ va_list ap; va_start(ap, f); int r = hidport_vsnprintf(b, n, f, ap); va_end(ap); return r; }
int sprintf(char *b, const char *f, ...)
{ va_list ap; va_start(ap, f); int r = hidport_vsnprintf(b, 4096, f, ap); va_end(ap); return r; }
int scnprintf(char *b, size_t n, const char *f, ...)
{
    va_list ap; va_start(ap, f); int r = hidport_vsnprintf(b, n, f, ap); va_end(ap);
    return !n ? 0 : (size_t)r >= n ? (int)n - 1 : r;
}
char *kasprintf(gfp_t g, const char *f, ...)
{
    va_list ap; va_start(ap, f); int n = hidport_vsnprintf(NULL, 0, f, ap); va_end(ap);
    char *s = kmalloc((size_t)n + 1, g);
    if (!s) return NULL;
    va_start(ap, f); hidport_vsnprintf(s, (size_t)n + 1, f, ap); va_end(ap);
    return s;
}
/* Only the dynamic-quirk and new_id parsers call sscanf; neither runs here. */
int sscanf(const char *s, const char *f, ...) { (void)s; (void)f; return 0; }
int hidport_kstrtouint(const char *s, unsigned base, unsigned *r) { (void)s; (void)base; (void)r; return -EINVAL; }

/* ---- logging ------------------------------------------------------------ */
static void log_line(const char *prefix, const char *f, va_list ap)
{
    char line[200];
    size_t at = 0;
    if (prefix) at = (size_t)snprintf(line, sizeof(line), "%s", prefix);
    if (at >= sizeof(line)) at = sizeof(line) - 1;
    /* KERN_* levels are one digit (ciuki_hid_linux.h). */
    if (f[0] >= '0' && f[0] <= '7') f++;
    hidport_vsnprintf(line + at, sizeof(line) - at, f, ap);
    size_t n = strlen(line);
    while (n && line[n - 1] == '\n') line[--n] = 0;
    if (n) ciuki_hid_platform_log(line);
}
int printk(const char *f, ...) { va_list ap; va_start(ap, f); log_line("[usb-hid] ", f, ap); va_end(ap); return 0; }
void hidport_dev_printk(const struct device *d, const char *level, const char *f, ...)
{
    char prefix[64];
    snprintf(prefix, sizeof(prefix), "[usb-hid] %s %s: ", dev_name(d), level);
    va_list ap; va_start(ap, f); log_line(prefix, f, ap); va_end(ap);
}
void hidport_bug(const char *what) { printk("BUG_ON(%s)\n", what); }
struct task_struct hidport_current = { "usb-hid" };

/* ---- time ------------------------------------------------------------- */
unsigned long jiffies;
ktime_t ktime_get(void) { return (ktime_t)ciuki_hid_platform_ms() * NSEC_PER_MSEC; }
ktime_t ktime_get_coarse(void) { return ktime_get(); }
void msleep(unsigned int ms) { (void)ms; }   /* never reached: no quirk that sleeps is ported */

/* ---- bit searches (lib/find_bit.c semantics) --------------------------- */
unsigned long find_next_bit(const unsigned long *a, unsigned long size, unsigned long offset)
{
    for (; offset < size; offset++) if (test_bit(offset, a)) return offset;
    return size;
}
unsigned long find_next_zero_bit(const unsigned long *a, unsigned long size, unsigned long offset)
{
    for (; offset < size; offset++) if (!test_bit(offset, a)) return offset;
    return size;
}

/* ---- the driver model --------------------------------------------------- */
void *hidport_module_driver_hid_generic(void);   /* hid-generic.c module_driver */
static struct hid_driver *generic(void)
{
    struct hid_driver *d = hidport_module_driver_hid_generic();
    if (!d->dyn_list.next) {   /* __hid_register_driver */
        INIT_LIST_HEAD(&d->dyn_list);
        spin_lock_init(&d->dyn_lock);
        d->driver.name = d->name;
    }
    return d;
}
void device_initialize(struct device *d) { (void)d; }
int dev_set_name(struct device *d, const char *f, ...)
{ va_list ap; va_start(ap, f); hidport_vsnprintf(d->ciuki_name, sizeof(d->ciuki_name), f, ap); va_end(ap); return 0; }
int device_add(struct device *dev)
{
    struct hid_device *hdev = to_hid_device(dev);
    hdev->quirks &= ~HID_QUIRK_HAVE_SPECIAL_DRIVER;   /* hid.ignore_special_drivers=1 */
    dev->driver = &generic()->driver;
    int e = dev->bus->probe(dev);
    if (e) dev->driver = NULL;
    return e;
}
void device_del(struct device *dev) { if (dev->driver && dev->bus->remove) dev->bus->remove(dev); dev->driver = NULL; }
void put_device(struct device *dev) { if (dev && dev->release) dev->release(dev); }
struct device *get_device(struct device *dev) { return dev; }
int device_create_file(struct device *d, const struct device_attribute *a) { (void)d; (void)a; return 0; }
void device_remove_file(struct device *d, const struct device_attribute *a) { (void)d; (void)a; }
int device_reprobe(struct device *d) { (void)d; return 0; }
void *devres_open_group(struct device *d, void *id, gfp_t g) { (void)d; (void)g; return id ? id : (void *)1; }
void devres_release_group(struct device *d, void *id) { (void)d; (void)id; }
void devres_close_group(struct device *d, void *id) { (void)d; (void)id; }
int add_uevent_var(struct kobj_uevent_env *e, const char *f, ...) { (void)e; (void)f; return 0; }
int bus_register(const struct bus_type *b) { (void)b; return -ENODEV; }
void bus_unregister(const struct bus_type *b) { (void)b; }
int bus_for_each_dev(const struct bus_type *b, struct device *s, void *data, int (*fn)(struct device *, void *))
{ (void)b; (void)s; (void)data; (void)fn; return 0; }
int bus_for_each_drv(const struct bus_type *b, struct device_driver *s, void *data, int (*fn)(struct device_driver *, void *))
{ (void)b; (void)s; (void)data; (void)fn; return 0; }   /* no other HID driver is registered */
int bus_rescan_devices(const struct bus_type *b) { (void)b; return 0; }
int driver_register(struct device_driver *d) { (void)d; return -ENODEV; }
void driver_unregister(struct device_driver *d) { (void)d; }
int driver_attach(struct device_driver *d) { (void)d; return 0; }
int driver_create_file(struct device_driver *d, const struct driver_attribute *a) { (void)d; (void)a; return 0; }
void driver_remove_file(struct device_driver *d, const struct driver_attribute *a) { (void)d; (void)a; }
int request_module(const char *f, ...) { (void)f; return -ENOSYS; }

/* ---- the input core (drivers/input/input.c v6.12, the parts hid-input
 * reaches): device allocation, capabilities, the event disposition of
 * input_get_disposition, and the device callback for LED/FF events. The
 * handlers are replaced by the CiukiOS sink (bridge below). ---------------- */
static void bridge(struct input_dev *dev, unsigned type, unsigned code, int value);
struct input_dev *input_allocate_device(void)
{
    struct input_dev *dev = kzalloc(sizeof(*dev), GFP_KERNEL);
    if (!dev) return NULL;
    INIT_LIST_HEAD(&dev->h_list);
    INIT_LIST_HEAD(&dev->node);
    return dev;
}
void input_free_device(struct input_dev *dev) { if (dev) { kfree(dev->absinfo); kfree(dev); } }
int input_register_device(struct input_dev *dev)
{
    __set_bit(EV_SYN, dev->evbit);   /* input_register_device: every device reports EV_SYN */
    __clear_bit(KEY_RESERVED, dev->keybit);
    return seam_of(dev) ? 0 : -ENODEV;
}
void input_unregister_device(struct input_dev *dev)
{
    struct ciuki_hid *h = seam_of(dev);
    /* input_dev_release_keys: every key the device holds is released. */
    if (h) for (unsigned k = 0; k < KEY_CNT; k++) if (test_bit(k, dev->key)) bridge(dev, EV_KEY, k, 0);
    if (h) bridge(dev, EV_SYN, SYN_REPORT, 0);
    if (h && h->abs_dirty == dev) h->abs_dirty = NULL;
    input_free_device(dev);
}
void input_alloc_absinfo(struct input_dev *dev)
{
    if (!dev->absinfo) dev->absinfo = kcalloc(ABS_CNT, sizeof(*dev->absinfo), GFP_KERNEL);
}
void input_set_abs_params(struct input_dev *dev, unsigned axis, int min, int max, int fuzz, int flat)
{
    input_alloc_absinfo(dev);
    if (!dev->absinfo) return;
    struct input_absinfo *a = &dev->absinfo[axis];
    a->minimum = min; a->maximum = max; a->fuzz = fuzz; a->flat = flat;
    __set_bit(EV_ABS, dev->evbit);
    __set_bit(axis, dev->absbit);
}
int input_scancode_to_scalar(const struct input_keymap_entry *ke, unsigned int *scancode)
{
    switch (ke->len) {
    case 1: *scancode = *((u8 *)ke->scancode); break;
    case 2: *scancode = *((u16 *)ke->scancode); break;
    case 4: *scancode = *((u32 *)ke->scancode); break;
    default: return -EINVAL;
    }
    return 0;
}
int input_ff_event(struct input_dev *dev, unsigned int type, unsigned int code, int value)
{ (void)dev; (void)type; (void)code; (void)value; return -ENOSYS; }   /* force feedback: CiukiOS joystick layer */
static int defuzz(int value, int old, int fuzz)
{
    if (fuzz) {
        if (value > old - fuzz / 2 && value < old + fuzz / 2) return old;
        if (value > old - fuzz && value < old + fuzz) return (old * 3 + value) / 4;
        if (value > old - fuzz * 2 && value < old + fuzz * 2) return (old + value) / 2;
    }
    return value;
}
void input_event(struct input_dev *dev, unsigned int type, unsigned int code, int value)
{
    if (!dev || type > EV_MAX || !test_bit(type, dev->evbit)) return;
    bool pass = false, device = false;
    switch (type) {
    case EV_SYN: pass = code == SYN_REPORT; break;
    case EV_KEY:
        if (code <= KEY_MAX && test_bit(code, dev->keybit)) {
            if (value == 2) pass = true;
            else if (!!test_bit(code, dev->key) != !!value) { __assign_bit(code, dev->key, value); pass = true; }
        }
        break;
    case EV_REL: pass = code <= REL_MAX && test_bit(code, dev->relbit) && value; break;
    case EV_ABS:
        if (code <= ABS_MAX && test_bit(code, dev->absbit) && dev->absinfo) {
            struct input_absinfo *a = &dev->absinfo[code];
            value = defuzz(value, a->value, a->fuzz);
            if (a->value != value) { a->value = value; pass = true; }
        }
        break;
    case EV_MSC: pass = code <= MSC_MAX && test_bit(code, dev->mscbit); break;
    case EV_LED:
        if (code <= LED_MAX && test_bit(code, dev->ledbit) && !!test_bit(code, dev->led) != !!value) {
            __assign_bit(code, dev->led, value); device = true;
        }
        break;
    case EV_SND:
        if (code <= SND_MAX && test_bit(code, dev->sndbit)) { __assign_bit(code, dev->snd, value); device = true; }
        break;
    case EV_FF: device = value >= 0; break;
    default: break;
    }
    if (device && dev->event) dev->event(dev, type, code, value);
    if (pass) bridge(dev, type, code, value);
}

/* ---- the bridge: Linux events -> CiukiOS events ------------------------ */
#include "keycode_set1.h"
/* Consumer keys CiukiOS acts on (abi.h CIUKI_CONSUMER_*; 7/8 brightness). */
static unsigned consumer_action(unsigned code)
{
    switch (code) {
    case KEY_VOLUMEUP: return 1;
    case KEY_VOLUMEDOWN: return 2;
    case KEY_MUTE: return 3;
    case KEY_PLAYPAUSE: case KEY_PLAYCD: case KEY_PAUSECD: return 4;
    case KEY_NEXTSONG: return 5;
    case KEY_PREVIOUSSONG: return 6;
    case KEY_BRIGHTNESSUP: return 7;
    case KEY_BRIGHTNESSDOWN: return 8;
    default: return 0;
    }
}
static int pointer_button(unsigned code)
{
    switch (code) {
    case BTN_LEFT: return 0;
    case BTN_RIGHT: return 1;
    case BTN_MIDDLE: return 2;
    case BTN_SIDE: return 3;
    case BTN_EXTRA: return 4;
    /* Digitizers and touch screens (hid-input: Tip Switch BTN_TOUCH, Barrel
     * Switch BTN_STYLUS, Secondary Barrel BTN_STYLUS2): Windows' pen and
     * touch mouse emulation presses left, right, middle. */
    case BTN_TOUCH: return 0;
    case BTN_STYLUS: return 1;
    case BTN_STYLUS2: return 2;
    default: return -1;
    }
}
/* An absolute pointer (USB tablet, digitizer, touch screen): absolute X and
 * Y with pointer buttons or a digitizer tool, as opposed to a game
 * controller's axes. */
static bool abs_pointer(const struct input_dev *d)
{
    if (!test_bit(EV_ABS, d->evbit) || !test_bit(ABS_X, d->absbit) || !test_bit(ABS_Y, d->absbit)) return false;
    if (test_bit(BTN_LEFT, d->keybit) || test_bit(BTN_TOUCH, d->keybit)) return true;
    for (unsigned k = BTN_DIGI; k < BTN_WHEEL; k++) if (test_bit(k, d->keybit)) return true;
    return false;
}
/* The axis value on 0..65535 (Windows MOUSEEVENTF_ABSOLUTE normalized
 * coordinates; the desktop scales them to its screen). */
static unsigned normalized(const struct input_absinfo *a)
{
    if (a->maximum <= a->minimum) return 0;
    int64_t v = (int64_t)a->value - a->minimum;
    if (v < 0) v = 0;
    if (v > (int64_t)a->maximum - a->minimum) v = (int64_t)a->maximum - a->minimum;
    return (unsigned)(v * 65535 / ((int64_t)a->maximum - a->minimum));
}
static void bridge(struct input_dev *dev, unsigned type, unsigned code, int value)
{
    struct ciuki_hid *h = seam_of(dev);
    if (!h || !h->p.event) return;
    void *ctx = h->p.ctx;
    switch (type) {
    case EV_SYN:
        if (h->abs_dirty == dev && dev->absinfo) {
            h->abs_dirty = NULL;
            h->p.event(ctx, CIUKI_HID_EV_ABS, normalized(&dev->absinfo[ABS_X]), (int32_t)normalized(&dev->absinfo[ABS_Y]));
        }
        h->p.event(ctx, CIUKI_HID_EV_SYNC, 0, 0); return;
    case EV_ABS:
        /* input_get_disposition already kept the changed value in absinfo;
         * the pair goes out once per report (EV_SYN). */
        if ((code == ABS_X || code == ABS_Y) && abs_pointer(dev)) h->abs_dirty = dev;
        return;
    case EV_KEY: {
        if (value == 2) return;   /* CiukiOS's own typematic runs on the USB side */
        int b = pointer_button(code);
        unsigned action = consumer_action(code);
        if (b >= 0) h->p.event(ctx, CIUKI_HID_EV_BUTTON, (unsigned)b, !!value);
        else if (action) h->p.event(ctx, CIUKI_HID_EV_CONSUMER, action, !!value);
        else if (code < ARRAY_SIZE(ciuki_hid_keycode_set1) && ciuki_hid_keycode_set1[code])
            h->p.event(ctx, CIUKI_HID_EV_KEY, ciuki_hid_keycode_set1[code], !!value);
        else return;   /* joystick, digitizer and unmapped keys */
        __assign_bit(code, h->held, value);
        return;
    }
    case EV_REL:
        if (code == REL_X) h->p.event(ctx, CIUKI_HID_EV_REL, CIUKI_HID_REL_X, value);
        else if (code == REL_Y) h->p.event(ctx, CIUKI_HID_EV_REL, CIUKI_HID_REL_Y, value);
        else if (code == REL_WHEEL) h->p.event(ctx, CIUKI_HID_EV_REL, CIUKI_HID_REL_WHEEL, value);
        else if (code == REL_HWHEEL) h->p.event(ctx, CIUKI_HID_EV_REL, CIUKI_HID_REL_HWHEEL, value);
        return;   /* REL_*_HI_RES: hid-input also reports the detents */
    default: return;
    }
}
static unsigned classify(struct hid_device *hid)
{
    unsigned c = 0;
    struct hid_input *hi;
    list_for_each_entry(hi, &hid->inputs, list) {
        struct input_dev *d = hi->input;
        for (unsigned k = 0; k < KEY_CNT; k++) if (test_bit(k, d->keybit)) {
            if (pointer_button(k) >= 0) c |= CIUKI_HID_HAS_POINTER;
            else if (consumer_action(k)) c |= CIUKI_HID_HAS_CONSUMER;
            else if ((k >= BTN_JOYSTICK && k < BTN_DIGI) || (k >= BTN_TRIGGER_HAPPY && k <= BTN_TRIGGER_HAPPY40)) c |= CIUKI_HID_HAS_JOYSTICK;
            else if (k < ARRAY_SIZE(ciuki_hid_keycode_set1) && ciuki_hid_keycode_set1[k]) c |= k < KEY_MUTE || (k >= KEY_F13 && k <= KEY_F24) ? CIUKI_HID_HAS_KEYS : CIUKI_HID_HAS_CONSUMER;
        }
        if (test_bit(REL_X, d->relbit) && test_bit(REL_Y, d->relbit)) c |= CIUKI_HID_HAS_POINTER;
        if (test_bit(REL_WHEEL, d->relbit)) c |= CIUKI_HID_HAS_WHEEL;
        if (test_bit(REL_HWHEEL, d->relbit)) c |= CIUKI_HID_HAS_HWHEEL;
        if (test_bit(EV_LED, d->evbit)) c |= CIUKI_HID_HAS_LEDS;
        if (abs_pointer(d)) c |= CIUKI_HID_HAS_ABSOLUTE;
        else if (test_bit(EV_ABS, d->evbit) && (test_bit(ABS_X, d->absbit) || test_bit(ABS_HAT0X, d->absbit))) c |= CIUKI_HID_HAS_JOYSTICK;
    }
    return c;
}

/* ---- the transport (hid_ll_driver) ------------------------------------- */
static int ll_start(struct hid_device *hid) { (void)hid; return 0; }
static void ll_stop(struct hid_device *hid) { (void)hid; }
static int ll_open(struct hid_device *hid) { (void)hid; return 0; }    /* the USB worker already polls */
static void ll_close(struct hid_device *hid) { (void)hid; }
static int ll_parse(struct hid_device *hid)
{
    struct ciuki_hid *h = hid->driver_data;
    return hid_parse_report(hid, h->descriptor, h->p.length);
}
static int ll_raw_request(struct hid_device *hid, unsigned char reportnum, __u8 *buf, size_t len,
                          unsigned char rtype, int reqtype)
{
    struct ciuki_hid *h = hid->driver_data;
    /* usbhid_set/get_raw_report: the wire report type is the enum + 1
     * (HID 1.11 7.2.1: 1 input, 2 output, 3 feature). */
    return h->p.raw_request ? h->p.raw_request(h->p.ctx, reportnum, buf, len, (uint8_t)(rtype + 1), reqtype) : -ENOSYS;
}
static int ll_output_report(struct hid_device *hid, __u8 *buf, size_t len)
{ (void)hid; (void)buf; (void)len; return -ENOSYS; }   /* no interrupt OUT: SET_REPORT (Linux fallback) */
static const struct hid_ll_driver ll_driver = {
    .start = ll_start, .stop = ll_stop, .open = ll_open, .close = ll_close, .parse = ll_parse,
    .raw_request = ll_raw_request, .output_report = ll_output_report, .max_buffer_size = HID_MAX_BUFFER_SIZE,
};
bool hid_is_usb(const struct hid_device *hdev) { return hdev->ll_driver == &ll_driver; }

/* ---- the seam ------------------------------------------------------------ */
int ciuki_hid_create(struct ciuki_hid **out, const struct ciuki_hid_params *p)
{
    *out = NULL;
    if (!p || !p->descriptor || !p->length || p->length > HID_MAX_DESCRIPTOR_SIZE) return -EINVAL;
    struct ciuki_hid *h = kzalloc(sizeof(*h), GFP_KERNEL);
    if (!h) return -ENOMEM;
    h->p = *p;
    h->descriptor = kmemdup(p->descriptor, p->length, GFP_KERNEL);
    struct hid_device *hid = h->descriptor ? hid_allocate_device() : ERR_PTR(-ENOMEM);
    if (IS_ERR(hid)) { kfree(h->descriptor); kfree(h); return (int)PTR_ERR(hid); }
    h->hdev = hid;
    /* usbhid_probe: the transport's fields. */
    hid->ll_driver = &ll_driver;
    hid->driver_data = h;   /* usbhid_probe keeps its transport state there too */
    hid->bus = BUS_USB;
    hid->vendor = p->vendor;
    hid->product = p->product;
    hid->version = p->version;
    hid->country = p->country;
    /* usbhid_probe: interface protocol 2 is a boot mouse, 0 none. */
    hid->type = p->boot_protocol == 2 ? HID_TYPE_USBMOUSE : p->boot_protocol == 0 ? HID_TYPE_USBNONE : HID_TYPE_OTHER;
    snprintf(hid->name, sizeof(hid->name), "%s", p->name ? p->name : "USB HID");
    snprintf(hid->phys, sizeof(hid->phys), "usb/input%u", p->interface);
    int e = hid_add_device(hid);
    if (e) { hid_destroy_device(hid); kfree(h->descriptor); kfree(h); return e; }
    h->classes = classify(hid);
    /* hid_report_raw_event zero-pads a short report up to its declared
     * size in the caller's buffer (usbhid's inbuf is HID_MAX_BUFFER_SIZE). */
    unsigned longest = 0;
    struct hid_report *r;
    list_for_each_entry(r, &hid->report_enum[HID_INPUT_REPORT].report_list, list)
        if (hid_report_len(r) > longest) longest = hid_report_len(r);
    h->buf_len = longest + 64;
    h->buf = kzalloc(h->buf_len, GFP_KERNEL);
    if (!h->buf) { ciuki_hid_destroy(h); return -ENOMEM; }
    *out = h;
    return 0;
}
int ciuki_hid_report(struct ciuki_hid *h, const uint8_t *data, unsigned length)
{
    if (!h || !data || !length) return -EINVAL;
    if (length > h->buf_len - 64) length = h->buf_len - 64;   /* usbhid: excess bytes are not part of a report */
    memset(h->buf, 0, h->buf_len);
    memcpy(h->buf, data, length);
    return hid_input_report(h->hdev, HID_INPUT_REPORT, h->buf, length, 1);
}
void ciuki_hid_set_leds(struct ciuki_hid *h, unsigned leds)
{
    if (!h) return;
    static const unsigned code[3] = {LED_NUML, LED_CAPSL, LED_SCROLLL};
    struct hid_input *hi;
    list_for_each_entry(hi, &h->hdev->inputs, list) {
        if (!test_bit(EV_LED, hi->input->evbit)) continue;
        for (unsigned i = 0; i < 3; i++) input_event(hi->input, EV_LED, code[i], !!(leds & (1u << i)));
    }
}
unsigned ciuki_hid_classes(const struct ciuki_hid *h) { return h ? h->classes : 0; }
unsigned ciuki_hid_report_bytes(const struct ciuki_hid *h) { return h ? h->buf_len - 64 : 0; }
void ciuki_hid_destroy(struct ciuki_hid *h)
{
    if (!h) return;
    hid_destroy_device(h->hdev);   /* hid_hw_stop -> hidinput_disconnect releases held keys */
    /* Anything the sink still holds (a device removed mid-report). */
    for (unsigned k = 0; k < KEY_CNT; k++) if (test_bit(k, h->held)) {
        int b = pointer_button(k);
        unsigned action = consumer_action(k);
        if (b >= 0) h->p.event(h->p.ctx, CIUKI_HID_EV_BUTTON, (unsigned)b, 0);
        else if (action) h->p.event(h->p.ctx, CIUKI_HID_EV_CONSUMER, action, 0);
        else h->p.event(h->p.ctx, CIUKI_HID_EV_KEY, ciuki_hid_keycode_set1[k], 0);
    }
    kfree(h->buf);
    kfree(h->descriptor);
    kfree(h);
}
