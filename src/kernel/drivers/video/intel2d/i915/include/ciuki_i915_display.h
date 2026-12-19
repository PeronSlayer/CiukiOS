/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 11 (port plan P4a; docs/design/f7-family-intel-gen2-gen3.md
 * section 22): the Linux services the display units of the i915 module
 * name and neither the shared layer (ciuki_linuxdrm.h) nor the round 1-10
 * overlay provides. Included at the end of ciuki_i915_overlay.h; the
 * one-line headers of this directory (linux/dmi.h, linux/backlight.h,
 * linux/async.h, acpi/video.h, acpi/button.h, ...) lead here. Semantics are
 * Linux v6.1.100's for the configuration CiukiOS builds (ACPI with the
 * OpRegion since fx-intelops' final round, the layer's DMI decoder, no VGA
 * switcheroo, no fbcon); each block cites the upstream source it answers
 * for. The implementations are display.c. */
#ifndef CIUKI_I915_DISPLAY_H
#define CIUKI_I915_DISPLAY_H

/* ---- configuration (drivers/gpu/drm/i915/Kconfig, v6.1.100) ----------------
 * CONFIG_DEBUG_FS, CONFIG_VGA_SWITCHEROO, CONFIG_PWM, CONFIG_DMI,
 * CONFIG_VGA_ARB and CONFIG_DRM_I915_DEBUGFS stay off: the units' own
 * header stubs answer (intel_display_debugfs.h). CONFIG_BACKLIGHT_CLASS_DEVICE
 * is on: the class device display/intel_backlight.c registers is the
 * brightness seam (the shared layer's class since fx-intelops round 2,
 * addendum 2: linuxdrm/backlight.c keeps and publishes the devices).
 * fx-intelops final round: CONFIG_ACPI is on, and with it ACPI_VIDEO
 * (Kconfig 22-29: DRM_I915 selects ACPI_VIDEO, BACKLIGHT_CLASS_DEVICE,
 * INPUT and ACPI_BUTTON if ACPI): display/intel_acpi.h and
 * intel_opregion.h declare the real units (build.py DISPLAY:
 * display/intel_acpi.c, display/intel_opregion.c, i915-$(CONFIG_ACPI) of
 * the Makefile 263-265); the ACPI vocabulary they name is below. */
#define CONFIG_ACPI 1
#define CONFIG_ACPI_VIDEO 1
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

/* The shared layer owns the complete Linux DMI decoder and matcher. */
#include "dmi_records.h"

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

/* ---- linux/backlight.h: the shared layer's backlight class (fx-intelops
 * round 2, addendum 2; ciuki_linuxdrm_backlight.h: include/linux/backlight.h
 * of v6.1.100 and drivers/video/backlight/backlight.c's functions, served
 * by linuxdrm/backlight.c for every module). display/intel_backlight.c
 * registers its class device there unchanged; the layer publishes it to
 * the kernel's backlight service. Included here, before <linux/fb.h>: the
 * header's FB_BLANK helpers (backlight_enable and the like), which no i915
 * unit calls, stay undefined; include/linux/backlight.h's own <linux/fb.h>
 * is this directory's linux/backlight.h. ------------------------------------- */
#include <ciuki_linuxdrm_backlight.h>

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

/* ---- the ACPI vocabulary of display/intel_opregion.c and intel_acpi.c ------
 * fx-intelops round 2 (directive item 5): the layer's Linux ACPI device
 * interface (ciuki_linuxdrm_acpi.h: ACPICA's types and objects, the
 * enumerated devices, acpi_evaluate_dsm/acpi_check_dsm/acpi_get_name of
 * drivers/acpi/utils.c and ACPICA, acpi_find_child_device of
 * drivers/acpi/glue.c, served by linuxdrm/acpi.c over the kernel's ACPI
 * device nodes; AML runs in the kernel's ACPI worker). A PCI device's
 * ACPI companion is drivers/pci/pci-acpi.c acpi_pci_find_companion's,
 * found by its bus and devfn (the GPU's struct device is the layer's
 * struct pci_dev's), so ACPI_HANDLE and ACPI_COMPANION answer as Linux's
 * (include/linux/acpi.h 47-52, 776-781): intel_dsm_pci_probe and
 * intel_dsm_get_bios_data_funcs_supported evaluate the IGD's _DSM,
 * intel_dsm_detect names it, intel_acpi_assign_connector_fwnodes walks
 * its child devices (device_get_next_child_node: drivers/base/property.c
 * over acpi_get_next_subnode). */
#include <ciuki_linuxdrm_acpi.h>
static inline struct acpi_device *ciuki_i915_acpi_companion(const struct device *dev)
{
    const struct pci_dev *pdev = dev ? to_pci_dev((struct device *)dev) : NULL;
    return pdev && pdev->bus ? ldrm_acpi_pci_companion(pdev->bus->number, pdev->devfn) : NULL;
}
#define ACPI_COMPANION(dev) ciuki_i915_acpi_companion(dev)
#define ACPI_HANDLE(dev) acpi_device_handle(ACPI_COMPANION(dev))
static inline struct fwnode_handle *device_get_next_child_node(const struct device *dev, struct fwnode_handle *child)
{ return ldrm_acpi_next_child_node(ACPI_COMPANION(dev), child); }
/* include/linux/pci.h 136-143: the PCI power states upstream's
 * intel_opregion.c maps (power_state_map). */
#define PCI_D1 1
#define PCI_D2 2
#define PCI_D3cold 4
/* ---- acpi/video.h with CONFIG_ACPI_VIDEO (include/acpi/video.h 21-82). The
 * acpi_video module is the kernel's (src/kernel/acpi/video.c, the ACPI
 * worker): it registers its video bus and backlight method itself when the
 * OS owns ACPI, whether or not this module is loaded, rather than waiting
 * for i915 as Linux's acpi_video_init does with an Intel OpRegion
 * (drivers/acpi/acpi_video.c acpi_video_init: intel_opregion_present).
 * So acpi_video_register finds it registered (upstream's register_count
 * path: 0), acpi_video_unregister leaves the kernel's in place and
 * acpi_video_register_backlight has no class device to add (the kernel's
 * method is core/backlight.c's). The backlight type is upstream's
 * __acpi_video_get_backlight_type (drivers/acpi/video_detect.c, compiled
 * whole into the layer: fx-intelops round 2). The kernel's ACPI video
 * sends no brightness key events (it steps the level itself):
 * acpi_video_handles_brightness_key_presses is false. */
#define ACPI_VIDEO_CLASS "video"
enum acpi_backlight_type {
    acpi_backlight_undef = -1,
    acpi_backlight_none = 0,
    acpi_backlight_video,
    acpi_backlight_vendor,
    acpi_backlight_native,
    acpi_backlight_nvidia_wmi_ec,
    acpi_backlight_apple_gmux,
};
static inline int acpi_video_register(void) { return 0; }
static inline void acpi_video_unregister(void) { }
static inline void acpi_video_register_backlight(void) { }
enum acpi_backlight_type __acpi_video_get_backlight_type(bool native, bool *auto_detect);
static inline enum acpi_backlight_type acpi_video_get_backlight_type(void)
{ return __acpi_video_get_backlight_type(false, NULL); }
static inline bool acpi_video_backlight_use_native(void)
{ return __acpi_video_get_backlight_type(true, NULL) == acpi_backlight_native; }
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
