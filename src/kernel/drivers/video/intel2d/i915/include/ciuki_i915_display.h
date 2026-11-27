/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 11 (port plan P4a; docs/design/f7-family-intel-gen2-gen3.md
 * section 22): the Linux services the display units of the i915 module
 * name and neither the shared layer (ciuki_linuxdrm.h) nor the round 1-10
 * overlay provides. Included at the end of ciuki_i915_overlay.h; the
 * one-line headers of this directory (linux/dmi.h, linux/backlight.h,
 * linux/async.h, acpi/video.h, acpi/button.h, ...) lead here. Semantics are
 * Linux v6.1.100's for the configuration CiukiOS builds (no ACPI, no DMI
 * table, no VGA switcheroo, no backlight class device, no fbcon); each
 * block cites the upstream source it answers for. The implementations are
 * display.c. */
#ifndef CIUKI_I915_DISPLAY_H
#define CIUKI_I915_DISPLAY_H

/* ---- configuration (drivers/gpu/drm/i915/Kconfig, v6.1.100) ----------------
 * CONFIG_ACPI, CONFIG_DEBUG_FS, CONFIG_VGA_SWITCHEROO, CONFIG_PWM, CONFIG_DMI,
 * CONFIG_VGA_ARB and CONFIG_DRM_I915_DEBUGFS stay off: the units' own
 * header stubs answer (display/intel_acpi.h, intel_opregion.h,
 * intel_display_debugfs.h). CONFIG_BACKLIGHT_CLASS_DEVICE is on: the class
 * device display/intel_backlight.c registers is the brightness seam
 * (display.c keeps the registered devices). */
#define CONFIG_BACKLIGHT_CLASS_DEVICE 1
/* Port plan P4b: upstream's fbdev emulation (display/intel_fbdev.c on
 * drivers/gpu/drm/drm_fb_helper.c) with the fbdev core's services from
 * fbdev.c: the console framebuffer, its mapping and the fb_info handed to
 * the CiukiOS fbdev. CONFIG_FB_DEFERRED_IO as DRM_KMS_HELPER selects it
 * (drm_fb_helper.c's generic client names its structures). */
#define CONFIG_DRM_FBDEV_EMULATION 1
#define CONFIG_DRM_FBDEV_OVERALLOC 100
#define CONFIG_FB_DEFERRED_IO 1
#define CONFIG_FB 1

/* ---- linux/dmi.h without CONFIG_DMI (include/linux/dmi.h 137-164; the
 * table types of include/linux/mod_devicetable.h 541-588). No SMBIOS
 * strings reach the module yet, so no quirk table matches. ----------------- */
enum dmi_field {
    DMI_NONE, DMI_BIOS_VENDOR, DMI_BIOS_VERSION, DMI_BIOS_DATE, DMI_BIOS_RELEASE, DMI_EC_FIRMWARE_RELEASE,
    DMI_SYS_VENDOR, DMI_PRODUCT_NAME, DMI_PRODUCT_VERSION, DMI_PRODUCT_SERIAL, DMI_PRODUCT_UUID, DMI_PRODUCT_SKU,
    DMI_PRODUCT_FAMILY, DMI_BOARD_VENDOR, DMI_BOARD_NAME, DMI_BOARD_VERSION, DMI_BOARD_SERIAL, DMI_BOARD_ASSET_TAG,
    DMI_CHASSIS_VENDOR, DMI_CHASSIS_TYPE, DMI_CHASSIS_VERSION, DMI_CHASSIS_SERIAL, DMI_CHASSIS_ASSET_TAG,
    DMI_STRING_MAX, DMI_OEM_STRING,
};
struct dmi_strmatch { unsigned char slot:7; unsigned char exact_match:1; char substr[79]; };
struct dmi_system_id {
    int (*callback)(const struct dmi_system_id *);
    const char *ident;
    struct dmi_strmatch matches[4];
    void *driver_data;
};
#define DMI_MATCH(a, b) { .slot = a, .substr = b }
#define DMI_EXACT_MATCH(a, b) { .slot = a, .substr = b, .exact_match = 1 }
static inline int dmi_check_system(const struct dmi_system_id *list) { (void)list; return 0; }
static inline const char *dmi_get_system_info(int field) { (void)field; return NULL; }
static inline const struct dmi_system_id *dmi_first_match(const struct dmi_system_id *list) { (void)list; return NULL; }
static inline bool dmi_match(enum dmi_field f, const char *str) { (void)f; (void)str; return false; }

/* ---- linux/pwm.h without CONFIG_PWM (include/linux/pwm.h 61-67, 102-106,
 * 209-238, 419-430, 475-480): pwm_get answers -ENODEV, so no panel takes the
 * external-PWM backlight path (VLV/CHV CRC PMIC and DSI panels only). ------- */
enum pwm_polarity { PWM_POLARITY_NORMAL, PWM_POLARITY_INVERSED };
struct pwm_state { u64 period; u64 duty_cycle; enum pwm_polarity polarity; bool enabled; bool usage_power; };
struct pwm_device { struct pwm_state state; };
static inline void pwm_get_state(const struct pwm_device *pwm, struct pwm_state *state) { *state = pwm->state; }
static inline unsigned int pwm_get_relative_duty_cycle(const struct pwm_state *state, unsigned int scale)
{
    if (!state->period) return 0;
    return (unsigned int)DIV_ROUND_CLOSEST_ULL((u64)state->duty_cycle * scale, state->period);
}
static inline int pwm_set_relative_duty_cycle(struct pwm_state *state, unsigned int duty_cycle, unsigned int scale)
{
    if (!scale || duty_cycle > scale) return -EINVAL;
    state->duty_cycle = DIV_ROUND_CLOSEST_ULL((u64)duty_cycle * state->period, scale);
    return 0;
}
static inline int pwm_apply_state(struct pwm_device *pwm, const struct pwm_state *state)
{ (void)pwm; (void)state; return -ENOTSUPP; }
static inline struct pwm_device *pwm_get(struct device *dev, const char *consumer)
{ (void)dev; (void)consumer; return ERR_PTR(-ENODEV); }
static inline void pwm_put(struct pwm_device *pwm) { (void)pwm; }
static inline bool pwm_is_enabled(const struct pwm_device *pwm) { return pwm->state.enabled; }
static inline void pwm_apply_args(struct pwm_device *pwm) { (void)pwm; }

/* ---- linux/backlight.h (v6.1.100 26-38, 61-85, 158-205, 216-313): the
 * class device of display/intel_backlight.c, kept by display.c (no sysfs,
 * no notifier chain). ------------------------------------------------------- */
enum backlight_update_reason { BACKLIGHT_UPDATE_HOTKEY, BACKLIGHT_UPDATE_SYSFS };
enum backlight_type { BACKLIGHT_RAW = 1, BACKLIGHT_PLATFORM, BACKLIGHT_FIRMWARE, BACKLIGHT_TYPE_MAX };
enum backlight_scale { BACKLIGHT_SCALE_UNKNOWN = 0, BACKLIGHT_SCALE_LINEAR, BACKLIGHT_SCALE_NON_LINEAR };
struct backlight_device;
struct fb_info;
#ifndef BL_CORE_SUSPENDRESUME
#define BL_CORE_SUSPENDRESUME (1 << 0)
#endif
struct backlight_ops {
    unsigned int options;
    int (*update_status)(struct backlight_device *);
    int (*get_brightness)(struct backlight_device *);
    int (*check_fb)(struct backlight_device *bd, struct fb_info *info);
};
#define BL_CORE_SUSPENDED (1 << 0)
#define BL_CORE_FBBLANK (1 << 1)
struct backlight_properties {
    int brightness;
    int max_brightness;
    int power;
    int fb_blank;
    enum backlight_type type;
    unsigned int state;
    enum backlight_scale scale;
};
struct backlight_device {
    struct backlight_properties props;
    struct mutex update_lock;
    struct mutex ops_lock;
    const struct backlight_ops *ops;
    struct device dev;
    struct list_head entry;
    bool fb_bl_on[32];
    int use_count;
};
struct backlight_device *ciuki_i915_backlight_register(const char *name, struct device *parent, void *devdata,
                                                       const struct backlight_ops *ops,
                                                       const struct backlight_properties *props);
void ciuki_i915_backlight_unregister(struct backlight_device *bd);
#define backlight_device_register(n, p, d, o, pr) ciuki_i915_backlight_register((n), (p), (d), (o), (pr))
#define backlight_device_unregister(bd) ciuki_i915_backlight_unregister(bd)
static inline struct backlight_device *backlight_device_get_by_name(const char *name) { (void)name; return NULL; }
static inline void *bl_get_data(struct backlight_device *bl_dev) { return dev_get_drvdata(&bl_dev->dev); }
static inline int backlight_update_status(struct backlight_device *bd)
{
    int ret = -ENOENT;
    mutex_lock(&bd->update_lock);
    if (bd->ops && bd->ops->update_status) ret = bd->ops->update_status(bd);
    mutex_unlock(&bd->update_lock);
    return ret;
}
static inline void backlight_force_update(struct backlight_device *bd, enum backlight_update_reason reason)
{ (void)bd; (void)reason; }
static inline int backlight_device_set_brightness(struct backlight_device *bd, unsigned long brightness)
{
    int rc = -ENXIO;
    mutex_lock(&bd->ops_lock);
    if (bd->ops) {
        if (brightness > (unsigned long)bd->props.max_brightness) rc = -EINVAL;
        else { bd->props.brightness = (int)brightness; rc = backlight_update_status(bd); }
    }
    mutex_unlock(&bd->ops_lock);
    return rc;
}

/* ---- wait-queue entries of a sleeping task (kernel/sched/wait.c 248-306,
 * 404-415; include/linux/wait.h 1178-1188): prepare_to_wait queues the
 * entry, the sleep is the layer's wait step (schedule, schedule_timeout),
 * finish_wait takes it off. Bit wait queues (wait_bit.c bit_waitqueue,
 * wake_up_bit) are the glue's queues by address. ---------------------------- */
static inline int autoremove_wake_function(struct wait_queue_entry *wq_entry, unsigned mode, int sync, void *key)
{ (void)mode; (void)sync; (void)key; list_del_init(&wq_entry->entry); return 1; }
#define DEFINE_WAIT_FUNC(name, function) \
    struct wait_queue_entry name = { .private = NULL, .func = function, .entry = LIST_HEAD_INIT((name).entry) }
#define DEFINE_WAIT(name) DEFINE_WAIT_FUNC(name, autoremove_wake_function)
static inline void init_wait_entry(struct wait_queue_entry *wq_entry, int flags)
{
    wq_entry->flags = (unsigned int)flags;
    wq_entry->private = NULL;
    wq_entry->func = autoremove_wake_function;
    INIT_LIST_HEAD(&wq_entry->entry);
}
static inline void prepare_to_wait(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry, int state)
{
    (void)state;
    wq_entry->flags &= ~WQ_FLAG_EXCLUSIVE;
    if (list_empty(&wq_entry->entry)) __add_wait_queue(wq_head, wq_entry);
}
static inline void finish_wait(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry)
{
    (void)wq_head;
    if (!list_empty(&wq_entry->entry)) list_del_init(&wq_entry->entry);
}
#define bit_waitqueue(word, bit) ciuki_i915_var_waitqueue((void *)(word))
#define wake_up_bit(word, bit) ciuki_i915_wake_up_var((void *)(word))

/* ---- lib/bitmap.c: the three operations the power-domain masks use
 * (__bitmap_or, __bitmap_andnot, __bitmap_subset; v6.1.100 250-262, 285-302,
 * 331-347). ----------------------------------------------------------------- */
static inline void bitmap_or(unsigned long *dst, const unsigned long *a, const unsigned long *b, unsigned int nbits)
{ for (unsigned int k = 0; k < BITS_TO_LONGS(nbits); k++) dst[k] = a[k] | b[k]; }
static inline bool bitmap_andnot(unsigned long *dst, const unsigned long *a, const unsigned long *b, unsigned int nbits)
{
    unsigned long result = 0;
    unsigned int lim = nbits / BITS_PER_LONG;
    for (unsigned int k = 0; k < lim; k++) result |= (dst[k] = a[k] & ~b[k]);
    if (nbits % BITS_PER_LONG) result |= (dst[lim] = a[lim] & ~b[lim] & BITMAP_LAST_WORD_MASK(nbits));
    return result != 0;
}
static inline bool bitmap_subset(const unsigned long *a, const unsigned long *b, unsigned int nbits)
{
    unsigned int lim = nbits / BITS_PER_LONG;
    for (unsigned int k = 0; k < lim; k++) if (a[k] & ~b[k]) return false;
    if (nbits % BITS_PER_LONG && (a[lim] & ~b[lim] & BITMAP_LAST_WORD_MASK(nbits))) return false;
    return true;
}

/* ---- legacy VGA ports (arch/x86 inb/outb): display/intel_vga.c reads and
 * writes the sequencer (0x3c4/0x3c5) and the miscellaneous output register
 * around VGACNTRL. Through the owner's port lease (io.port_read/port_write,
 * 0x3c0-0x3df only); without it reads answer 0xff and writes are dropped
 * and counted. The VGA arbiter is absent (include/linux/vgaarb.h without
 * CONFIG_VGA_ARB: vga_client_register answers 0). --------------------------- */
u8 ciuki_i915_inb(unsigned long port);
void ciuki_i915_outb(u8 value, unsigned long port);
#define inb(port) ciuki_i915_inb(port)
#define outb(value, port) ciuki_i915_outb((value), (port))
#define inb_p(port) ciuki_i915_inb(port)
#define outb_p(value, port) ciuki_i915_outb((value), (port))
#define VGA_RSRC_NORMAL_IO 0x04
#define VGA_RSRC_NORMAL_MEM 0x08
#define vga_client_register(pdev, set_decode) ((void)(pdev), (void)(set_decode), 0)
#define vga_client_unregister(pdev) ((void)(pdev))

/* ---- the expansion ROM (drivers/pci/rom.c pci_map_rom/pci_unmap_rom):
 * display/intel_bios.c reads the VBT from it when no ACPI OpRegion gave one
 * (oprom_get_vbt). The owner's copy of the shadowed video BIOS (io.rom);
 * NULL without one, and the VBT defaults apply (init_vbt_defaults). --------- */
void __iomem *ciuki_i915_map_rom(struct pci_dev *pdev, size_t *size);
#define pci_map_rom(pdev, size) ciuki_i915_map_rom((pdev), (size))
#define pci_unmap_rom(pdev, rom) ((void)(pdev), (void)(rom))
#ifndef PCI_DEVICE
#define PCI_DEVICE(vend, dev) .vendor = (vend), .device = (dev), .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID
#endif

/* ---- 64-bit register reads in two halves (lib/iomap.c ioread64_lo_hi):
 * only the DGFX branch of display/intel_plane_initial.c names it. ---------- */
#ifndef ioread64
#define ioread64(a) ((u64)ioread32(a) | ((u64)ioread32((void __iomem *)((char __iomem *)(a) + 4)) << 32))
#endif

/* ---- media/cec-notifier.h without CONFIG_CEC_NOTIFIER: the HDMI units are
 * not compiled; display/intel_display_types.h only names the type. --------- */
struct cec_notifier;

/* ---- acpi/video.h without CONFIG_ACPI_VIDEO (include/acpi/video.h 78-104):
 * the native backlight is the one to register. ------------------------------ */
static inline int acpi_video_register(void) { return -ENODEV; }
static inline void acpi_video_unregister(void) { }
static inline void acpi_video_register_backlight(void) { }
static inline bool acpi_video_backlight_use_native(void) { return true; }
static inline bool acpi_video_handles_brightness_key_presses(void) { return false; }

/* ---- debugfs attributes (CONFIG_DEBUG_FS off: the files are never created,
 * the units' show/get/set functions stay unreferenced). --------------------- */
#ifndef DEFINE_DEBUGFS_ATTRIBUTE
#define DEFINE_DEBUGFS_ATTRIBUTE(name, get, set, fmt) static const int name __attribute__((unused)) = 0
#endif
#ifndef DEFINE_SIMPLE_ATTRIBUTE
#define DEFINE_SIMPLE_ATTRIBUTE(name, get, set, fmt) static const int name __attribute__((unused)) = 0
#endif

/* ---- request_irq: the registered action is the port's wrapper around the
 * module's handler (display.c header 2: upstream's handler, then the
 * breadcrumb signalling), on the layer's one line per device. ----------- */
int ciuki_i915_request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name, void *dev);
#undef request_irq
#define request_irq(irq, h, f, n, d) ciuki_i915_request_irq((irq), (h), (f), (n), (d))

/* ---- linux/async.h: display/intel_fbdev.c's asynchronous initial
 * configuration runs at once in the caller, kernel/async.c's own fallback
 * ("If we're out of memory or if there's too much pending work, just fall
 * back to synchronous", async_schedule_node_domain 165-180); nothing is
 * ever pending, so the synchronisation points have nothing to wait for. ---- */
typedef u64 async_cookie_t;
typedef void (*async_func_t)(void *data, async_cookie_t cookie);
static inline async_cookie_t async_schedule(async_func_t func, void *data) { func(data, 1); return 1; }
static inline void async_synchronize_cookie(async_cookie_t cookie) { (void)cookie; }
static inline bool current_is_async(void) { return false; }

/* ---- linux/console.h: no printk console and no fbcon share the fbdev, so
 * the console lock has nothing to exclude (always acquired). --------------- */
static inline void console_lock(void) { }
static inline int console_trylock(void) { return 1; }
static inline void console_unlock(void) { }

/* ---- a commit's cleanup, queued by a work item ------------------------------
 * display/intel_display.c intel_atomic_commit_tail hands the old state's
 * cleanup (the old framebuffers unpinned, the commit marked cleaned up) to
 * system_highpri_wq only "to not impede the current task" (7655-7666), and
 * the next commit but one on the same CRTC waits for it
 * (drm_atomic_helper.c stall_checks: 10 s, then "cleanup_done timed out").
 * A work item that commits several times in a row does exactly that: a
 * hotplug or poll work whose fbdev reconfiguration probes the TV connector
 * (a load detection: a mode set and its undoing on a free pipe,
 * display/intel_tv.c) and then commits the console. On Linux another worker
 * runs the cleanup meanwhile (a blocked worker lets the pool start the next
 * item); the layer runs one work item at a time and a work item's wait
 * steps run no other item, so from inside a work item the cleanup runs
 * where it is queued. It takes none of the committer's locks (on Linux it
 * runs while the committer may still hold them). Outside a work item
 * nothing changes: the layer runs it at the next wait step or at the
 * operation's end. --------------------------------------------------------- */
static inline bool ciuki_i915_queue_work(struct workqueue_struct *wq, struct work_struct *work)
{
    if (wq == system_highpri_wq && ldrm_current_work()) {
        work->func(work);
        return true;
    }
    return ldrm_queue_work(wq, work);
}
#undef queue_work
#define queue_work(wq, w) ciuki_i915_queue_work((wq), (w))

/* ---- linux/sysrq.h without CONFIG_MAGIC_SYSRQ (v6.1.100 30-36, 83-96). --- */
struct sysrq_key_op {
    void (* const handler)(int);
    const char * const help_msg;
    const char * const action_msg;
    const int enable_mask;
};
static inline int register_sysrq_key(int key, const struct sysrq_key_op *op) { (void)key; (void)op; return -EINVAL; }
static inline int unregister_sysrq_key(int key, const struct sysrq_key_op *op) { (void)key; (void)op; return -EINVAL; }

#endif
