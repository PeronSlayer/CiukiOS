/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 11 (port plan P4a; contract docs/design/
 * f7-family-intel-gen2-gen3.md section 22): the display of the Linux
 * v6.1.100 i915 module on the owner's display lease (cfg.display).
 *
 * The display units are upstream's, compiled unchanged (build.py DISPLAY).
 * This file is the platform glue around them:
 *
 * 1. The stages of i915_driver_probe (i915_driver.c 873-970) that concern
 *    the display, called by probe.c in upstream's order between its GEM/GT
 *    steps, and their undoing in i915_driver_remove's order (972-1001):
 *      early      i915_driver_early_probe 345-399: the display locks, the
 *                 "i915-dp" workqueue (i915_workqueues_init 120-150),
 *                 intel_power_domains_init, intel_irq_init (intel_pm_setup:
 *                 probe.c, before the wakeref asserts go off),
 *                 intel_init_display_hooks, intel_init_clock_gating_hooks
 *      noirq      intel_modeset_init_noirq (intel_display.c 8668): vblank
 *                 records, VBT, VGA client, power domains, mode config,
 *                 cdclk, quirks, FBC
 *      irq        intel_irq_install (i915_irq.c 4549)
 *      nogem      intel_modeset_init_nogem (8735): watermarks, GMBUS, the
 *                 CRTCs and planes, intel_vga_disable, intel_setup_outputs,
 *                 the hardware state readout and sanitize, the firmware
 *                 plane taken over (intel_crtc_initial_plane_config)
 *      init       intel_modeset_init (8812): the initial commit of the
 *                 inherited state, hotplug
 *      register   i915_driver_register 725-760: intel_display_driver_register
 *                 (output polling), intel_power_domains_enable
 *    Not called, with the reason: intel_detect_pch (no PCH before ILK: the
 *    table of intel_pch.c holds no ICH); intel_setup_mchbar (bridge
 *    configuration writes and a bus allocation when the firmware left
 *    MCHBAR disabled: probe.c); intel_dram_detect and intel_bw_init_hw
 *    (display 9+). i915_ggtt_enable_hw runs at upstream's place (probe.c),
 *    and so does intel_opregion_setup (fx-intelops final round:
 *    i915_driver_hw_probe 674, ciuki_i915_display_opregion below).
 * 2. Interrupts. intel_irq_install registers upstream's handler
 *    (i8xx_irq_handler, i915_irq_handler: IIR, PIPESTAT, hotplug, errors).
 *    The owner gives no routed line yet (contract 21.4 P4.9, decision
 *    open), so the layer runs the registered action polled, at every wait
 *    step, and IER stays clear (the MMIO gate drops its writes, glue.c).
 *    The action is the port's wrapper (probe.c ciuki_i915_irq_handler):
 *    upstream's handler first, then the breadcrumb signalling of rounds
 *    2-10, which needs no IIR.
 * 3. The leases the display units reach outside the register BAR: the
 *    legacy VGA ports (io.port_read/port_write), the video BIOS image for
 *    the VBT (io.rom), and the backlight class device.
 *
 * User pointers and ioctls are not involved here; every function runs
 * inside a layer operation of the bind, the unbind or a later seam call. */
#include "port.h"
#include "display/intel_display.h"
#include "display/intel_display_power.h"
#include "display/intel_display_types.h"
#include "display/intel_hotplug.h"
#include "display/intel_fbdev.h"
#include "display/intel_fb_pin.h"
#include "display/intel_frontbuffer.h"
#include "display/intel_vga.h"
#include "display/intel_pps.h"
#include "display/intel_acpi.h"
#include "display/intel_opregion.h"
#include "gem/i915_gem_pm.h"
#include "gt/intel_gt.h"
#include "gt/intel_ggtt_gmch.h"
#include "i915_irq.h"
#include "i915_suspend.h"
#include "intel_pm.h"
#include <drm/drm_mode_config.h>
#include <linux/fb.h>
#include <drm/intel-gtt.h>
#include <drm/drm_probe_helper.h>
#include "drm_internal.h"   /* drm_master_internal_acquire/release (drm_auth.c) */
#include <drm/drm_crtc.h>
#include <drm/drm_connector.h>
#include <drm/drm_encoder.h>
#include <drm/drm_plane.h>

/* ---- the legacy VGA ports (ciuki_i915_display.h inb/outb) ------------------- */
static bool vga_port(struct i915_port *p, unsigned long port)
{
    return p && !p->abandoned && port >= 0x3c0 && port <= 0x3df;
}
u8 ciuki_i915_inb(unsigned long port)
{
    struct i915_port *p = ciuki_i915_current;
    if (!vga_port(p, port) || !p->io.port_read) {
        if (p) p->stats.vga_port_refused++;
        return 0xff;
    }
    return p->io.port_read(p->io.ctx, (u16)port);
}
void ciuki_i915_outb(u8 value, unsigned long port)
{
    struct i915_port *p = ciuki_i915_current;
    if (!vga_port(p, port) || !p->io.port_write || (p->io.valid && !p->io.valid(p->io.ctx))) {
        if (p) p->stats.vga_port_refused++;
        return;
    }
    p->io.port_write(p->io.ctx, (u16)port, value);
}

/* ---- the video BIOS image (pci_map_rom) ------------------------------------- *
 * display/intel_bios.c oprom_get_vbt (3059-3110) scans the mapping with
 * ioread32/ioread16 and copies the VBT with memcpy_fromio. The mapping is
 * the owner's RAM copy of the shadowed image, so its address is an ordinary
 * kernel address: memcpy_fromio reads it directly, and the port's MMIO read
 * gate (glue.c), which every ioreadN goes through, answers an address
 * inside the image from it (ciuki_i915_rom_read). */
void __iomem *ciuki_i915_map_rom(struct pci_dev *pdev, size_t *size)
{
    struct i915_port *p = ciuki_i915_current;
    u32 bytes = 0;
    if (size) *size = 0;
    if (!p || p->abandoned || pdev != &p->gpu || !p->io.rom) return NULL;
    const void *image = p->io.rom(p->io.ctx, &bytes);
    if (!image || bytes < 8) return NULL;
    p->rom = image;
    p->rom_bytes = bytes;
    p->stats.rom_bytes = bytes;
    if (size) *size = bytes;
    return (void __iomem *)(uintptr_t)image;
}
bool ciuki_i915_rom_read(const volatile void __iomem *address, unsigned bytes, u32 *value)
{
    struct i915_port *p = ciuki_i915_current;
    uintptr_t a = (uintptr_t)address;
    if (!p || !p->rom || a < (uintptr_t)p->rom || a - (uintptr_t)p->rom > p->rom_bytes ||
        bytes > p->rom_bytes - (a - (uintptr_t)p->rom)) return false;
    u32 v = 0;
    memcpy(&v, (const void *)a, bytes);
    *value = v;
    return true;
}

/* ---- the backlight class device (ciuki_i915_display.h) ---------------------- *
 * drivers/video/backlight/backlight.c backlight_device_register (v6.1.100
 * 373-440) without sysfs, the notifier chain and the fb notifier: the
 * device with its ops, properties and driver data, kept on the port's list
 * for the brightness seam (plan P4c). */
static void backlight_release(struct device *dev)
{ kfree(container_of(dev, struct backlight_device, dev)); }
struct backlight_device *ciuki_i915_backlight_register(const char *name, struct device *parent, void *devdata,
                                                       const struct backlight_ops *ops,
                                                       const struct backlight_properties *props)
{
    struct i915_port *p = ciuki_i915_current;
    (void)name;
    if (!p) return ERR_PTR(-ENODEV);
    struct backlight_device *bd = kzalloc(sizeof(*bd), GFP_KERNEL);
    if (!bd) return ERR_PTR(-ENOMEM);
    mutex_init(&bd->update_lock);
    mutex_init(&bd->ops_lock);
    bd->dev.parent = parent;
    bd->dev.release = backlight_release;
    device_initialize(&bd->dev);
    dev_set_drvdata(&bd->dev, devdata);
    /* "Set default properties": the type must be one of the three. */
    if (props) {
        memcpy(&bd->props, props, sizeof(struct backlight_properties));
        if (props->type <= 0 || props->type >= BACKLIGHT_TYPE_MAX) {
            WARN(1, "%s: invalid backlight type", name);
            bd->props.type = BACKLIGHT_RAW;
        }
    } else {
        bd->props.type = BACKLIGHT_RAW;
    }
    bd->ops = ops;
    list_add(&bd->entry, &p->backlights);
    p->stats.backlights++;
    return bd;
}
void ciuki_i915_backlight_unregister(struct backlight_device *bd)
{
    struct i915_port *p = ciuki_i915_current;
    if (!bd) return;
    list_del(&bd->entry);
    mutex_lock(&bd->ops_lock);
    bd->ops = NULL;
    mutex_unlock(&bd->ops_lock);
    if (p && p->stats.backlights) p->stats.backlights--;
    put_device(&bd->dev); /* initialization reference; release frees the container */
}

/* ---- interrupts (header 2) --------------------------------------------------- */
int ciuki_i915_request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name, void *dev)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p) return -ENODEV;
    if (handler != ciuki_i915_irq_handler) {
        p->upstream_irq = handler;
        p->upstream_irq_arg = dev;
    }
    int err = ldrm_request_threaded_irq(irq, ciuki_i915_irq_handler, NULL, flags, name, dev);
    if (err) p->upstream_irq = NULL;
    struct linuxdrm_stats stats;
    linuxdrm_get_stats(p->ldev, &stats);
    p->irq_routed = !err && stats.irq_mode == LINUXDRM_IRQ_INTERRUPT;
    return err;
}

/* gt/intel_reset.c intel_gt_reset's interrupt reset around a gen2/gen3 GPU
 * reset (build.py UNIT_RENAMES): upstream's functions (i915_irq.c 4614-4640)
 * with the display; without it the interrupts stay as the window lease
 * left them, as rounds 1-10. */
void ciuki_i915_reset_irq_disable(struct drm_i915_private *i915);
void ciuki_i915_reset_irq_enable(struct drm_i915_private *i915);
void ciuki_i915_reset_irq_disable(struct drm_i915_private *i915)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && p->display_irq) intel_runtime_pm_disable_interrupts(i915);
}
void ciuki_i915_reset_irq_enable(struct drm_i915_private *i915)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && p->display_irq) intel_runtime_pm_enable_interrupts(i915);
}

/* The works that take the mode-setting and fbdev mutexes after probing
 * outputs: the output poll (drm_probe_helper.c output_poll_execute ->
 * drm_kms_helper_hotplug_event -> intel_fbdev_output_poll_changed ->
 * drm_fb_helper_hotplug_event: fb_helper->lock), the hotplug works
 * (display/intel_hotplug.c i915_hotplug_work_func, i915_hpd_poll_init_work:
 * mode_config.mutex) and the fbdev's delayed resume. A commit holds those
 * mutexes across its waits for vertical blanks; on Linux the workers then
 * block until it ends. Marked for the layer (ldrm_work_after_locks) so
 * they run at the next point where the waiting thread holds no mutex.
 * Called after each (re)initialisation of the works. */
void ciuki_i915_mark_works(struct i915_port *p)
{
    struct drm_i915_private *i915 = p->i915;
    ldrm_work_after_locks(&i915->display.hotplug.hotplug_work.work);
    ldrm_work_after_locks(&i915->display.hotplug.poll_init_work);
    ldrm_work_after_locks(&i915->display.fbdev.suspend_work);
    if (i915->drm.mode_config.poll_enabled) ldrm_work_after_locks(&i915->drm.mode_config.output_poll_work.work);
}

/* ---- the probe's display stages (header 1) ----------------------------------- */
static void count_objects(struct i915_port *p)
{
    struct drm_device *dev = &p->i915->drm;
    struct drm_connector_list_iter it;
    struct drm_connector *connector;
    struct drm_encoder *encoder;
    struct drm_plane *plane;
    struct drm_crtc *crtc;
    p->stats.crtcs = p->stats.planes = p->stats.encoders = p->stats.connectors = 0;
    drm_for_each_crtc(crtc, dev) p->stats.crtcs++;
    drm_for_each_plane(plane, dev) p->stats.planes++;
    drm_for_each_encoder(encoder, dev) p->stats.encoders++;
    drm_connector_list_iter_begin(dev, &it);
    drm_for_each_connector_iter(connector, &it) p->stats.connectors++;
    drm_connector_list_iter_end(&it);
    p->stats.vbt = p->i915->display.vbt.version;
}

void ciuki_i915_display_early(struct i915_port *p)
{
    struct drm_i915_private *i915 = p->i915;
    INIT_LIST_HEAD(&p->backlights);
    mutex_init(&i915->display.backlight.lock);
    mutex_init(&i915->display.audio.mutex);
    mutex_init(&i915->display.wm.wm_mutex);
    mutex_init(&i915->display.pps.mutex);
    mutex_init(&i915->display.hdcp.comp_mutex);
    spin_lock_init(&i915->display.dkl.phy_lock);
}
/* After i915_gem_init_early (i915_driver_early_probe 381-399): software
 * state only, for every device (upstream runs it without display too). */
int ciuki_i915_display_early_late(struct i915_port *p)
{
    struct drm_i915_private *i915 = p->i915;
    i915->display.hotplug.dp_wq = alloc_ordered_workqueue("i915-dp", 0);
    if (!i915->display.hotplug.dp_wq) return -ENOMEM;
    int err = intel_power_domains_init(i915);
    if (err) return err;
    intel_irq_init(i915);
    intel_init_display_hooks(i915);
    intel_init_clock_gating_hooks(i915);
    p->display_early = true;
    return 0;
}
int ciuki_i915_display_noirq(struct i915_port *p)
{
    /* On the 830M intel_power_domains_init_hw (inside
     * intel_modeset_init_noirq, before intel_mode_config_init) enables the
     * "pipes" power well, whose i830_enable_pipe looks its CRTC up in the
     * mode configuration's list: an empty list then, not the device's
     * zeroed memory (the lookup answers NULL; patches/0002 makes the
     * function wait on the pipe without a CRTC). intel_mode_config_init
     * initialises the whole configuration afterwards, this list included. */
    INIT_LIST_HEAD(&p->i915->drm.mode_config.crtc_list);
    int err = intel_modeset_init_noirq(p->i915);
    if (!err) p->display_noirq = true;
    return err;
}
int ciuki_i915_display_irq(struct i915_port *p)
{
    int err = intel_irq_install(p->i915);
    if (!err) p->display_irq = true;
    return err;
}
int ciuki_i915_display_nogem(struct i915_port *p)
{
    /* The VGA plane as the firmware left it, before intel_vga_disable
     * (inside intel_modeset_init_nogem) turns it off: what the DOS
     * hand-over gives back (i915_port_display_suspend). */
    p->fw_vgacntrl = intel_uncore_read(&p->i915->uncore, VGACNTRL);
    outb(0x01, 0x3c4);
    p->fw_sr01 = inb(0x3c5);
    p->vga_saved = true;
    int err = intel_modeset_init_nogem(p->i915);
    if (!err) {
        p->display_nogem = true;
        count_objects(p);
    }
    return err;
}
int ciuki_i915_display_init(struct i915_port *p)
{
    int err = intel_modeset_init(p->i915);
    if (!err) {
        p->display_init = true;
        ciuki_i915_mark_works(p);
    }
    return err;
}
/* ---- the ACPI OpRegion (fx-intelops final round) ------------------------------ *
 * display/intel_opregion.c whole, with CONFIG_ACPI (ciuki_i915_display.h):
 * intel_opregion_setup at i915_driver_hw_probe's place (674: after the GGTT
 * is enabled, before the display's noirq stage reads the VBT the OpRegion
 * may carry), intel_opregion_register/unregister inside
 * intel_display_driver_register/unregister (intel_display.c 9094, 9134),
 * intel_opregion_suspend/resume around the hand-over to the firmware
 * (i915_drm_suspend 1200-1201, i915_drm_resume 1356) and the ASLE requests
 * from the display interrupt (i915_irq.c 1534/1558: the BLC event of
 * PIPESTAT on mobile gen3, i915_enable_asle_pipestat). The OpRegion's
 * memory is the firmware's (ACPI NVS): memremap maps it through the
 * layer's firmware_map (linuxdrm.h). Only with the display lent: the
 * window lease of rounds 1-10 never registers the display. The setup's
 * answer is not read, as upstream does not (an OpRegion is optional). */
#define CIUKI_OPREGION_OVER 0x14u     /* struct opregion_header over: rsvd, revision, minor, major */
#define CIUKI_OPREGION_MBOXES 0x58u   /* struct opregion_header mboxes */
#define CIUKI_OPREGION_VBT 0x400u     /* OPREGION_VBT_OFFSET (mailbox 4) */
void ciuki_i915_display_opregion(struct i915_port *p)
{
    struct intel_opregion *o = &p->i915->display.opregion;
    (void)intel_opregion_setup(p->i915);
    p->stats.opregion_version = p->stats.opregion_mboxes = p->stats.opregion_vbt = 0;
    if (!o->header) return;
    const u8 *h = (const u8 *)o->header;
    p->stats.opregion_version = (u32)h[CIUKI_OPREGION_OVER + 3] << 16 | (u32)h[CIUKI_OPREGION_OVER + 2] << 8 |
                                h[CIUKI_OPREGION_OVER + 1];
    memcpy(&p->stats.opregion_mboxes, h + CIUKI_OPREGION_MBOXES, sizeof(u32));
    p->stats.opregion_vbt = !o->vbt ? 0 : o->vbt == (const void *)(h + CIUKI_OPREGION_VBT) ? 1
                          : o->vbt == o->rvda ? 2 : 3;
    ciuki_i915_log("[i915] opregion version=%x mboxes=%x vbt=%u\n", (unsigned)p->stats.opregion_version,
                   (unsigned)p->stats.opregion_mboxes, (unsigned)p->stats.opregion_vbt);
}
/* The teardown's last resort: an OpRegion mapped by a probe that failed
 * before the display was registered (or one the unregister left; it
 * clears its pointers, so a second call does nothing). Linux v6.1's
 * failed probe keeps the mapping (fixed upstream later with
 * intel_opregion_cleanup); here it is given back through the module's own
 * intel_opregion_unregister, which also puts ARDY/DRDY back to "not ready"
 * for the firmware. */
void ciuki_i915_display_opregion_fini(struct i915_port *p)
{
    if (p->i915 && p->i915->display.opregion.header) intel_opregion_unregister(p->i915);
    p->stats.opregion_live = 0;
}
void ciuki_i915_display_register(struct i915_port *p)
{
    if (!p->display_init) return;
    intel_display_driver_register(p->i915);
    ciuki_i915_mark_works(p);                    /* the output poll work exists now */
    intel_power_domains_enable(p->i915);
    /* i915_driver_register 757 (after intel_runtime_pm_enable, which the
     * port does not count: excluded.c). */
    intel_register_dsm_handler();
    p->display_registered = true;
    p->stats.opregion_live = p->i915->display.opregion.header ? 1 : 0;
    count_objects(p);
}

/* ---- the teardown's display stages (i915_driver_remove) ---------------------- */
void ciuki_i915_display_unregister(struct i915_port *p)
{
    if (!p->display_registered) return;
    intel_unregister_dsm_handler();                  /* i915_driver_unregister 774 */
    intel_power_domains_disable(p->i915);
    intel_display_driver_unregister(p->i915);       /* output polling off, every CRTC off, the OpRegion */
    p->display_registered = false;
    p->stats.opregion_live = 0;
}
/* A probe that failed after intel_modeset_init_nogem read the firmware's
 * state out is unwound without drm_atomic_helper_shutdown: the display was
 * never registered, and the firmware's picture stays on its pipe for the
 * generic driver. The state objects the readout filled then still hold
 * what a disabling commit would have released:
 *  - each active plane state the pin and the reference of its framebuffer's
 *    GGTT vma (display/intel_plane_initial.c intel_find_initial_plane_obj
 *    259: i915_vma_get of the pinned vma), which intel_plane_destroy_state
 *    does not release (it warns of it, display/intel_atomic_plane.c 134),
 *    and its bit in the framebuffer's frontbuffer record
 *    (display/intel_plane_initial.c 283), which the record's release
 *    expects cleared (display/intel_frontbuffer.c frontbuffer_release 231);
 *  - each active connector the reference its state took with its CRTC
 *    (display/intel_modeset_setup.c
 *    intel_modeset_update_connector_atomic_state 112-141:
 *    drm_connector_get at 136), without which drm_mode_config_cleanup
 *    finds the connector still listed ("connector %s leaked!",
 *    drm_mode_config.c 511-516) and its destruction then drops the
 *    reference of a freed object.
 * Upstream's own unwinding of this failure leaves both (i915_driver_probe
 * 944-948, "FIXME clean up the error path"). Here they are released the
 * way the commit paths release them: the pins as a commit's cleanup does
 * for an old plane state (display/intel_fb_pin.c intel_plane_unpin_fb),
 * the frontbuffer bits as intel_atomic_track_fbs does for a plane that
 * loses its framebuffer (display/intel_frontbuffer.c intel_frontbuffer_track),
 * the connector references as a connector state that loses its CRTC does
 * (drm_atomic_uapi.c drm_atomic_set_crtc_for_connector 282-291). No
 * register is written. A removal after drm_atomic_helper_shutdown finds
 * nothing held. */
static void release_inherited_state(struct i915_port *p)
{
    struct drm_device *dev = &p->i915->drm;
    struct drm_connector_list_iter it;
    struct drm_connector *connector;
    struct drm_plane *plane;
    drm_for_each_plane(plane, dev) {
        struct intel_plane_state *state = plane->state ? to_intel_plane_state(plane->state) : NULL;
        if (!state) continue;
        if (state->ggtt_vma) intel_plane_unpin_fb(state);
        /* The plane's bit in its framebuffer's frontbuffer record. */
        struct intel_frontbuffer *front = to_intel_frontbuffer(state->hw.fb);
        u32 bit = to_intel_plane(plane)->frontbuffer_bit;
        if (front && (atomic_read(&front->bits) & bit)) intel_frontbuffer_track(front, NULL, bit);
    }
    drm_connector_list_iter_begin(dev, &it);
    drm_for_each_connector_iter(connector, &it) {
        struct drm_connector_state *state = connector->state;
        if (!state || !state->crtc) continue;
        state->crtc = NULL;
        state->best_encoder = NULL;
        drm_connector_put(connector);
    }
    drm_connector_list_iter_end(&it);
}
void ciuki_i915_display_remove(struct i915_port *p)
{
    if (p->display_nogem) release_inherited_state(p);
    if (p->display_init) intel_modeset_driver_remove(p->i915);
}
void ciuki_i915_display_remove_noirq(struct i915_port *p)
{
    if (p->display_irq) {
        intel_irq_uninstall(p->i915);
        p->display_irq = false;
        p->upstream_irq = NULL;
    }
    /* intel_modeset_driver_remove_noirq undoes intel_modeset_init_nogem
     * and intel_modeset_init (mode config, GMBUS, the workqueues of noirq);
     * after a nogem that never ran, only the queues and FBC of noirq. */
    if (p->display_noirq) intel_modeset_driver_remove_noirq(p->i915);
    p->display_init = p->display_nogem = false;
}
void ciuki_i915_display_remove_nogem(struct i915_port *p)
{
    if (p->display_noirq) {
        intel_modeset_driver_remove_nogem(p->i915);  /* power domains, VGA client, VBT */
        p->display_noirq = false;
    } else if (p->display_early) {
        /* A device without display: of intel_power_domains_driver_remove
         * (intel_display_power.c 1955-1974) only the pending asynchronous
         * put (intel_display_power_flush_work, 746-765: released now, its
         * delayed work cancelled) (the GT's POWER_DOMAIN_GT_IRQ reference, gt/intel_gt_pm.c
         * __gt_park) is there to flush; no init reference was taken
         * (intel_power_domains_init_hw never ran). */
        intel_display_power_flush_work(p->i915);
    }
}
/* i915_driver_late_release 416-430: intel_irq_fini, intel_power_domains_cleanup;
 * i915_workqueues_cleanup's dp_wq. */
void ciuki_i915_display_late_release(struct i915_port *p)
{
    struct drm_i915_private *i915 = p->i915;
    if (p->display_early) {
        intel_irq_fini(i915);
        intel_power_domains_cleanup(i915);
        p->display_early = false;
    }
    if (i915->display.hotplug.dp_wq) {
        destroy_workqueue(i915->display.hotplug.dp_wq);
        i915->display.hotplug.dp_wq = NULL;
    }
    p->rom = NULL;
    p->rom_bytes = 0;
}

/* ---- the DOS/firmware hand-over (i915_port.h; contract 22.2 P4.7a) ---------- *
 * Upstream's system suspend and resume (i915_driver.c 1154-1440), in their
 * order, without the PCI power steps (pci_save_state, pci_disable_device,
 * pci_set_power_state: the firmware needs the device powered) and without
 * what does not exist on gen2/gen3 or in CiukiOS (the lmem backup,
 * intel_dp_mst_suspend/resume, intel_dpt_suspend/resume, the DMC, pcode,
 * the PCH reference clock, VLV suspend, GVT, sanitize_gpu: a gen2/gen3
 * reset clobbers the display, i915_pci.c 182/204/244). The OpRegion is
 * suspended and resumed at upstream's places (fx-intelops final round): the
 * firmware then serves its own ASLE requests and hotkeys (ARDY, DRDY clear)
 * while it has the display; the target state is PCI_D1, suspend-to-idle's,
 * since the device stays powered (it only selects the SWSCI adapter power
 * notification, which needs HAS_DDI: not on gen2/gen3).
 * intel_pps_unlock_regs_wa does run (excluded_display.c), and so does
 * i915_ggtt_enable_hw at the return (i915_drm_resume 1312: the firmware
 * may have rewritten PGETBL_CTL or, on gen2, cleared I830_GMCH_ENABLED;
 * glue.c admits that configuration write). Upstream logs a failure of it
 * and goes on; here nothing may run on a GTT that is not enabled, so the
 * return stops there with -EIO, the display still the firmware's, and may
 * be called again (the owner's containment otherwise, contract 22.2
 * P4.8a).
 *
 * Between the two calls the device is the firmware's. Linux reaches the
 * same state with every process frozen (kernel/power/suspend.c
 * suspend_prepare 358-372: suspend_freeze_processes, before
 * dpm_suspend_start at 508 suspends any device), so no request arrives; in CiukiOS the owner's reservation plays
 * that part (it dispatches no request, mapping fault or close for the
 * device in between), and what arrives anyway is refused whole: a new file
 * and every ioctl of an open one with -EBUSY (device.c), PRESENT and the
 * console requests with -EAGAIN/-ENODEV. So no file can become the DRM
 * master again while DOS owns the display. */
static unsigned active_crtcs(struct drm_device *dev)
{
    struct drm_crtc *crtc;
    unsigned mask = 0;
    drm_modeset_lock_all(dev);
    drm_for_each_crtc(crtc, dev) if (crtc->state && crtc->state->active) mask |= drm_crtc_mask(crtc);
    drm_modeset_unlock_all(dev);
    return mask;
}
static int suspend_fn(void *arg)
{
    struct i915_port *p = arg;
    struct drm_i915_private *i915 = p->i915;
    struct drm_device *dev = &i915->drm;
    struct intel_gt *gt = to_gt(i915);
    struct intel_encoder *encoder;
    if (!p->display_registered) return -ENODEV;
    if (p->display_suspended) return -EBUSY;
    /* A master owns the display (the DDX): it must leave first (LeaveVT). */
    if (!drm_master_internal_acquire(dev)) return -EBUSY;
    drm_master_internal_release(dev);
    p->suspended_crtcs = active_crtcs(dev);
    /* i915_drm_prepare */
    i915_gem_suspend(i915);
    /* i915_drm_suspend */
    intel_power_domains_disable(i915);
    drm_kms_helper_poll_disable(dev);
    int err = intel_display_suspend(dev);
    if (err) {
        /* Nothing was turned off (drm_atomic_helper_suspend failed before
         * or at its commit): back to running, the display untouched. */
        drm_kms_helper_poll_enable(dev);
        intel_power_domains_enable(i915);
        i915_gem_resume(i915);
        return err;
    }
    intel_runtime_pm_disable_interrupts(i915);
    intel_hpd_cancel_work(i915);
    drm_modeset_lock_all(dev);                       /* intel_suspend_encoders 1074-1087 */
    for_each_intel_encoder(dev, encoder)
        if (encoder->suspend) encoder->suspend(encoder);
    drm_modeset_unlock_all(dev);
    intel_suspend_hw(i915);
    i915_ggtt_suspend(gt->ggtt);
    i915_save_display(i915);
    intel_opregion_suspend(i915, PCI_D1);          /* i915_drm_suspend 1200-1201 */
    p->stats.opregion_live = 0;
    intel_fbdev_set_suspend(dev, FBINFO_STATE_SUSPENDED, true);
    i915->suspend_count++;
    i915_gem_drain_freed_objects(i915);
    /* i915_drm_suspend_late */
    i915_gem_suspend_late(i915);
    intel_uncore_suspend(gt->uncore);
    intel_power_domains_suspend(i915, I915_DRM_SUSPEND_MEM);
    /* CiukiOS: what the firmware expects to find. Its GTT entries (the 1:1
     * map of stolen memory a VBE mode's linear framebuffer is reached
     * through; i915_ggtt_suspend left every entry on the scratch page) and
     * the VGA plane state of the bind. */
    if (p->saved_pte && !p->abandoned) {
        for (u32 i = 0; i < p->cfg.gtt_count; i++)
            if (p->saved_pte[i] & 1u) p->io.pte_write(p->io.ctx, p->cfg.gtt_first + i, p->saved_pte[i]);
        intel_gmch_gtt_flush();
    }
    if (p->vga_saved) {
        outb(0x01, 0x3c4);
        outb(p->fw_sr01, 0x3c5);
        intel_uncore_write(&i915->uncore, VGACNTRL, p->fw_vgacntrl);
        intel_uncore_posting_read(&i915->uncore, VGACNTRL);
    }
    p->display_suspended = true;
    p->firmware_turn = true;
    p->stats.display_suspends++;
    p->stats.display_suspended = 1;
    return 0;
}
static int resume_fn(void *arg)
{
    struct i915_port *p = arg;
    struct drm_i915_private *i915 = p->i915;
    struct drm_device *dev = &i915->drm;
    struct intel_gt *gt = to_gt(i915);
    if (!p->display_suspended) return -EINVAL;
    /* i915_drm_resume_early (once per hand-over: a return that stopped at
     * the GTT enable below is called again) */
    if (!p->resume_early) {
        intel_uncore_resume_early(gt->uncore);
        intel_gt_check_and_clear_faults(gt);
        intel_power_domains_resume(i915);
        p->resume_early = true;
    }
    /* i915_drm_resume: i915_pcode_init (no pcode), sanitize_gpu (nothing
     * on gen2/gen3), then the GTT enabled again before any entry is
     * rewritten. */
    if (i915_ggtt_enable_hw(i915)) {
        drm_err(&i915->drm, "failed to re-enable GGTT\n");
        p->stats.display_resume_failures++;
        return -EIO;
    }
    p->resume_early = false;
    p->firmware_turn = false;                     /* the module runs the device again from here */
    i915_ggtt_resume(gt->ggtt);
    if (p->fault || !p->io.valid(p->io.ctx)) goto lost;
    i915_restore_display(i915);
    if (p->fault || !p->io.valid(p->io.ctx)) goto lost;
    intel_pps_unlock_regs_wa(i915);
    /* "Interrupts have to be enabled before any batches are run ...
     * Modeset enabling in intel_modeset_init_hw() also needs working
     * interrupts." (1325-1335) */
    intel_runtime_pm_enable_interrupts(i915);
    drm_mode_config_reset(dev);
    i915_gem_resume(i915);
    if (p->fault || !p->io.valid(p->io.ctx)) goto lost;
    intel_modeset_init_hw(i915);
    if (p->fault || !p->io.valid(p->io.ctx)) goto lost;
    intel_init_clock_gating(i915);
    intel_hpd_init(i915);
    if (p->fault || !p->io.valid(p->io.ctx)) goto lost;
    intel_display_resume(dev);
    if (p->fault || !p->io.valid(p->io.ctx)) goto lost;
    intel_hpd_poll_disable(i915);
    drm_kms_helper_poll_enable(dev);
    intel_opregion_resume(i915);                    /* i915_drm_resume 1356 */
    p->stats.opregion_live = i915->display.opregion.header ? 1 : 0;
    intel_fbdev_set_suspend(dev, FBINFO_STATE_RUNNING, false);
    intel_power_domains_enable(i915);
    p->display_suspended = false;
    p->stats.display_suspended = 0;
    /* The transaction completes only with the saved configuration back:
     * intel_display_resume reports a failed restore in the log alone. */
    if (i915->modeset_restore_state || active_crtcs(dev) != p->suspended_crtcs || p->fault) {
        p->stats.display_resume_failures++;
        ciuki_i915_log("[i915] display resume: the saved state was not restored (CRTCs %x, saved %x)\n",
                       active_crtcs(dev), p->suspended_crtcs);
        return -EIO;
    }
    p->stats.display_resumes++;
    return linuxdrm_device_release(p->ldev);
lost:
    /* Authority was lost after GGTT enable: do not read display state or
     * retry firmware. Suppress deferred work before leaving the frame. */
    (void)linuxdrm_quarantine_by_owner(p->ldev,"display-resume-authority");
    p->display_suspended=false;
    p->stats.display_suspended=0;
    p->stats.display_resume_failures++;
    return -EIO;
}
static int display_run(struct i915_port *p, int (*fn)(void *))
{
    if (!p || !p->ldev || p->abandoned) return -ENODEV;
    if (!ciuki_i915_has_display(p)) return -ENODEV;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    int e = linuxdrm_call(fn, p);
    return e == -ETIMEDOUT ? -EIO : e;
}
int i915_port_display_suspend(struct i915_port *p)
{
    if (!p || !p->ldev) return -ENODEV;
    int e = linuxdrm_device_hold(p->ldev);
    if (e) return e;
    e = display_run(p, suspend_fn);
    if (e && !p->display_suspended) (void)linuxdrm_device_release(p->ldev);
    return e;
}
int i915_port_display_resume(struct i915_port *p) { return display_run(p, resume_fn); }
int i915_port_display_firmware_owned(struct i915_port *p)
{ return p && p->firmware_turn; }

/* ---- the request gate of the hand-over (device.c; header above) -------------- */
bool ciuki_i915_handover_refuses(struct i915_port *p)
{
    if (!p || !p->display_suspended) return false;
    p->stats.handover_refused++;
    return true;
}

/* ---- the panel backlight (i915_port.h; contract 22.9) ------------------------ *
 * What Linux's backlight class does for a write of `brightness` and a read
 * of `actual_brightness` (drivers/video/backlight/backlight.c
 * brightness_store 253-267 -> backlight_device_set_brightness 230-251,
 * actual_brightness_show 288-305), on the class device
 * display/intel_backlight.c registered for the panel's connector
 * (intel_backlight_device_register 941-1021: type RAW, max_brightness the
 * PWM's maximum; its update_status, 881-911, takes the mode-setting
 * connection mutex and programs BLC_PWM_CTL through the chip's hooks).
 * One LVDS panel exists on these chips: the list's one device. */
struct backlight_args { u32 level, max; bool set; };
static int backlight_fn(void *arg)
{
    struct backlight_args *a = arg;
    struct i915_port *p = ciuki_i915_current;
    if (!p->display_registered || p->display_suspended) return -ENODEV;
    if (list_empty(&p->backlights)) return -ENODEV;
    struct backlight_device *bd = list_last_entry(&p->backlights, struct backlight_device, entry);
    if (a->set) {
        int rc = backlight_device_set_brightness(bd, a->level);
        if (rc) return rc == -ENXIO ? -ENODEV : rc;
        p->stats.backlight_sets++;
    }
    int now = -ENXIO;
    mutex_lock(&bd->ops_lock);
    if (bd->ops && bd->ops->get_brightness) now = bd->ops->get_brightness(bd);
    else if (bd->ops) now = bd->props.brightness;
    mutex_unlock(&bd->ops_lock);
    if (now < 0) return now == -ENXIO ? -ENODEV : now;
    a->level = (u32)now;
    a->max = (u32)bd->props.max_brightness;
    return 0;
}
int i915_port_backlight(struct i915_port *p, uint32_t *level, uint32_t *max)
{
    struct backlight_args a = { 0 };
    if (!level || !max) return -EINVAL;
    if (!p || !p->ldev || p->abandoned || !ciuki_i915_has_display(p)) return -ENODEV;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    int e = linuxdrm_call(backlight_fn, &a);
    if (!e) { *level = a.level; *max = a.max; }
    return e == -ETIMEDOUT ? -EIO : e;
}
int i915_port_backlight_set(struct i915_port *p, uint32_t level)
{
    struct backlight_args a = { .level = level, .set = true };
    if (!p || !p->ldev || p->abandoned || !ciuki_i915_has_display(p)) return -ENODEV;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    int e = linuxdrm_call(backlight_fn, &a);
    return e == -ETIMEDOUT ? -EIO : e;
}
