/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 11 (port plan P4b; contract docs/design/
 * f7-family-intel-gen2-gen3.md section 22): the fbdev core's services for
 * upstream's fbdev emulation (drivers/gpu/drm/drm_fb_helper.c and
 * display/intel_fbdev.c, compiled unchanged), and the console's seam
 * (i915_port.h i915_port_console*).
 *
 * Linux's fbdev core (drivers/video/fbdev/core) serves /dev/fb and fbcon.
 * CiukiOS has neither: its own fbdev draws into the framebuffer the display
 * owner gives it. So of the core only what the two units call exists here:
 *  - framebuffer_alloc/framebuffer_release (fbsysfs.c 34-90, as upstream);
 *  - register_framebuffer: the fb_info becomes the port's console, and the
 *    registration does what fbcon does when it takes a framebuffer over, the
 *    first fb_set_par (fbcon.c fbcon_init: "if (info->fbops->fb_set_par &&
 *    !ops->initialized) ret = info->fbops->fb_set_par(info)"), which is the
 *    helper's commit of the console configuration;
 *  - fb_set_suspend (fbmem.c 1749-1760: the state, fbcon's notification
 *    being the owner's through the seam's `suspended`);
 *  - the colour map arrays (fbcmap.c fb_alloc_cmap/fb_dealloc_cmap; the
 *    default palette is not loaded: the consoles here are true colour);
 *  - the drawing and file operations a /dev/fb or fbcon client would reach
 *    through fb_ops (sys_/cfb_ fillrect/copyarea/imageblit, fb_sys_read/
 *    write) and deferred I/O (the generic fbdev client's, not i915's): never
 *    called here; the functions exist because the helper's tables name them.
 * Mode changes are not made through this fb_info (drm_fb_helper_check_var
 * refuses them, drm_fb_helper.c 1370-1446): contract 22.2 P4.6a. */
#include "port.h"
#include "display/intel_display_types.h"
#include "display/intel_fbdev.h"
#include <drm/drm_connector.h>
#include <drm/drm_crtc.h>
#include <drm/drm_fb_helper.h>
#include <drm/drm_modeset_lock.h>
#include <linux/fb.h>
#include "drm_internal.h"   /* drm_master_internal_acquire/release (drm_auth.c) */
#include "gem/i915_gem_object.h"
#include "gem/i915_gem_stolen.h"

struct fb_info *framebuffer_alloc(size_t size, struct device *dev)
{
#define BYTES_PER_LONG (BITS_PER_LONG / 8)
#define PADDING (BYTES_PER_LONG - (sizeof(struct fb_info) % BYTES_PER_LONG))
    size_t fb_info_size = sizeof(struct fb_info);
    struct fb_info *info;
    char *p;

    if (size)
        fb_info_size += PADDING;

    p = kzalloc(fb_info_size + size, GFP_KERNEL);
    if (!p)
        return NULL;

    info = (struct fb_info *)p;

    if (size)
        info->par = p + fb_info_size;

    info->device = dev;
    info->fbcon_rotate_hint = -1;

    return info;
#undef PADDING
#undef BYTES_PER_LONG
}
void framebuffer_release(struct fb_info *info)
{
    if (!info)
        return;
    kfree(info->apertures);
    kfree(info);
}

int register_framebuffer(struct fb_info *fb_info)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !fb_info || !fb_info->fbops) return -EINVAL;
    if (p->console) return -EBUSY;                 /* one console framebuffer */
    fb_info->state = FBINFO_STATE_RUNNING;
    p->console = fb_info;
    p->stats.console_registered++;
    /* fbcon's takeover: the first set_par, the console configuration's commit. */
    if (fb_info->fbops->fb_set_par) {
        int ret = fb_info->fbops->fb_set_par(fb_info);
        if (ret) ciuki_i915_log("[i915] console: fb_set_par %d\n", ret);
    }
    return 0;
}
void unregister_framebuffer(struct fb_info *fb_info)
{
    struct i915_port *p = ciuki_i915_current;
    if (p && p->console == fb_info) p->console = NULL;
}
void fb_set_suspend(struct fb_info *info, int state)
{
    info->state = state ? FBINFO_STATE_SUSPENDED : FBINFO_STATE_RUNNING;
}

int fb_alloc_cmap(struct fb_cmap *cmap, int len, int transp)
{
    if (len < 0) return -EINVAL;
    memset(cmap, 0, sizeof(*cmap));
    if (!len) return 0;
    cmap->red = kcalloc((size_t)len, sizeof(u16), GFP_KERNEL);
    cmap->green = kcalloc((size_t)len, sizeof(u16), GFP_KERNEL);
    cmap->blue = kcalloc((size_t)len, sizeof(u16), GFP_KERNEL);
    cmap->transp = transp ? kcalloc((size_t)len, sizeof(u16), GFP_KERNEL) : NULL;
    if (!cmap->red || !cmap->green || !cmap->blue || (transp && !cmap->transp)) {
        fb_dealloc_cmap(cmap);
        return -ENOMEM;
    }
    cmap->len = (u32)len;
    return 0;
}
void fb_dealloc_cmap(struct fb_cmap *cmap)
{
    kfree(cmap->red);
    kfree(cmap->green);
    kfree(cmap->blue);
    kfree(cmap->transp);
    cmap->red = cmap->green = cmap->blue = cmap->transp = NULL;
    cmap->len = 0;
}

/* Never called (header): no /dev/fb, no fbcon, no deferred I/O client. */
static void unreached(const char *what)
{
    ciuki_i915_log("[i915] fbdev core function reached without an fbdev client: %s\n", what);
}
void sys_fillrect(struct fb_info *info, const struct fb_fillrect *rect) { (void)info; (void)rect; unreached("sys_fillrect"); }
void sys_copyarea(struct fb_info *info, const struct fb_copyarea *area) { (void)info; (void)area; unreached("sys_copyarea"); }
void sys_imageblit(struct fb_info *info, const struct fb_image *image) { (void)info; (void)image; unreached("sys_imageblit"); }
void cfb_fillrect(struct fb_info *info, const struct fb_fillrect *rect) { (void)info; (void)rect; unreached("cfb_fillrect"); }
void cfb_copyarea(struct fb_info *info, const struct fb_copyarea *area) { (void)info; (void)area; unreached("cfb_copyarea"); }
void cfb_imageblit(struct fb_info *info, const struct fb_image *image) { (void)info; (void)image; unreached("cfb_imageblit"); }
ssize_t fb_sys_read(struct fb_info *info, char __user *buf, size_t count, loff_t *ppos)
{ (void)info; (void)buf; (void)count; (void)ppos; unreached("fb_sys_read"); return -ENODEV; }
ssize_t fb_sys_write(struct fb_info *info, const char __user *buf, size_t count, loff_t *ppos)
{ (void)info; (void)buf; (void)count; (void)ppos; unreached("fb_sys_write"); return -ENODEV; }
int fb_deferred_io_init(struct fb_info *info) { (void)info; unreached("fb_deferred_io_init"); return -ENODEV; }
void fb_deferred_io_cleanup(struct fb_info *info) { (void)info; }
int fb_deferred_io_mmap(struct fb_info *info, struct vm_area_struct *vma)
{ (void)info; (void)vma; unreached("fb_deferred_io_mmap"); return -ENODEV; }

/* ---- the console's seam (i915_port.h) ---------------------------------------- */
static int console_fn(void *arg)
{
    struct i915_port_console *out = arg;
    struct i915_port *p = ciuki_i915_current;
    struct fb_info *info = p->console;
    memset(out, 0, sizeof(*out));
    if (!info || !info->screen_base) return -ENODEV;
    out->pixels = (void *)info->screen_base;
    out->bytes = (uint32_t)info->screen_size;
    out->pitch = info->fix.line_length;
    out->width = info->var.xres;
    out->height = info->var.yres;
    /* width x height is the area every active output shows, upstream's
     * console size: the fbdev's var is the smallest output's mode
     * (drm_fb_helper_single_fb_probe: fb_width/fb_height are minima, the
     * surface the maxima), and the helper keeps the framebuffer and its var
     * when the modes shrink, so the committed modes bound it too. The
     * surface is the framebuffer (an output with a larger mode shows more
     * of it). */
    struct drm_device *dev = &p->i915->drm;
    struct drm_crtc *crtc;
    out->surface_width = info->var.xres_virtual;
    out->surface_height = info->var.yres_virtual;
    drm_modeset_lock_all(dev);
    drm_for_each_crtc(crtc, dev)
        if (crtc->state && crtc->state->active) {
            out->width = min_t(u32, out->width, crtc->state->mode.hdisplay);
            out->height = min_t(u32, out->height, crtc->state->mode.vdisplay);
        }
    drm_modeset_unlock_all(dev);
    out->bpp = info->var.bits_per_pixel;
    out->red_offset = info->var.red.offset; out->red_length = info->var.red.length;
    out->green_offset = info->var.green.offset; out->green_length = info->var.green.length;
    out->blue_offset = info->var.blue.offset; out->blue_length = info->var.blue.length;
    out->suspended = info->state != FBINFO_STATE_RUNNING;
    return 0;
}
struct blank_args { int blank; };
static int blank_fn(void *arg)
{
    struct blank_args *a = arg;
    struct i915_port *p = ciuki_i915_current;
    struct fb_info *info = p->console;
    if (!info || !info->fbops || !info->fbops->fb_blank) return -ENODEV;
    /* The firmware has the display: no DPMS commit under it (the fbdev is
     * suspended; Linux's fbcon does not blank a suspended fb_info either). */
    if (p->display_suspended) return -ENODEV;
    /* drm_fb_helper_blank answers 0 whatever drm_client_modeset_dpms did
     * (drm_fb_helper.c 303-345: the helper's dpms returns nothing), and
     * that one refuses while a file is the master: the seam reports it. */
    struct drm_device *dev = &p->i915->drm;
    if (!drm_master_internal_acquire(dev)) return -EBUSY;
    drm_master_internal_release(dev);
    return info->fbops->fb_blank(a->blank ? FB_BLANK_POWERDOWN : FB_BLANK_UNBLANK, info);
}
static int console_run(struct i915_port *p, int (*fn)(void *), void *arg)
{
    if (!p || !p->ldev || p->abandoned) return -ENODEV;
    if (!ciuki_i915_has_display(p)) return -ENODEV;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    int e = linuxdrm_call(fn, arg);
    return e == -ETIMEDOUT ? -EIO : e;
}
int i915_port_console(struct i915_port *p, struct i915_port_console *out)
{
    if (!out) return -EINVAL;
    return console_run(p, console_fn, out);
}
int i915_port_console_blank(struct i915_port *p, int blank)
{
    struct blank_args a = { .blank = blank };
    return console_run(p, blank_fn, &a);
}

/* ---- the outputs (i915_port.h i915_port_output; contract 22.9) ---------------- *
 * What drmModeGetConnector's forced probe is to a DRM client
 * (drm_connector.c drm_mode_getconnector: fill_modes for the master's
 * count_modes == 0 call) and what linuxdrm_kms_output is to the layer's own
 * KMS client: the index-th connector probed (the module's detect and
 * get_modes through drm_helper_probe_single_connector_modes), its status
 * and its modes. A status that changed makes upstream schedule the
 * output-poll work at once (drm_probe_helper.c 556-573: delayed_event),
 * whose hotplug event reconfigures the console (intel_fbdev_output_poll_changed).
 * That is how a monitor on a connector upstream does not poll is found:
 * i915 v6.1.100 gives connector->polled to the DRM core only for
 * connectors with a hotplug pin (display/intel_hotplug.c
 * i915_hpd_poll_init_work 623-632), so the VGA connector of the chips
 * without CRT hotplug (every gen2/gen3 chip but the 945 family) and the TV
 * connector are never polled, and a monitor plugged in after the bind
 * shows up at the next forced probe, on Linux a client's (xrandr), here
 * this one. */
struct output_args { u32 index, max; struct linuxdrm_kms_output *out; struct linuxdrm_kms_mode *modes; };
static int output_fn(void *arg)
{
    struct output_args *a = arg;
    struct i915_port *p = ciuki_i915_current;
    struct drm_device *dev = &p->i915->drm;
    if (!p->display_registered || p->display_suspended) return -ENODEV;
    /* The master probes its outputs itself (the DDX's RandR). */
    if (!drm_master_internal_acquire(dev)) return -EBUSY;
    drm_master_internal_release(dev);
    struct drm_connector_list_iter it;
    struct drm_connector *c, *found = NULL;
    u32 i = 0;
    drm_connector_list_iter_begin(dev, &it);
    drm_for_each_connector_iter(c, &it)
        if (i++ == a->index) { drm_connector_get(c); found = c; break; }
    drm_connector_list_iter_end(&it);
    if (!found) return -ENOENT;
    mutex_lock(&dev->mode_config.mutex);
    int count = found->funcs->fill_modes(found, (u32)dev->mode_config.max_width, (u32)dev->mode_config.max_height);
    memset(a->out, 0, sizeof(*a->out));
    a->out->connector_id = found->base.id;
    a->out->connector_type = (u32)found->connector_type;
    a->out->status = (u32)found->status;
    a->out->modes = count > 0 ? (u32)count : 0;
    a->out->width_mm = found->display_info.width_mm;
    a->out->height_mm = found->display_info.height_mm;
    strscpy(a->out->name, found->name ? found->name : "", sizeof(a->out->name));
    struct drm_display_mode *mode;
    u32 n = 0;
    list_for_each_entry(mode, &found->modes, head) {
        if (n >= a->max || !a->modes) break;
        struct linuxdrm_kms_mode *d = &a->modes[n++];
        d->clock = (u32)mode->clock;
        d->hdisplay = mode->hdisplay; d->hsync_start = mode->hsync_start; d->hsync_end = mode->hsync_end;
        d->htotal = mode->htotal; d->vdisplay = mode->vdisplay; d->vsync_start = mode->vsync_start;
        d->vsync_end = mode->vsync_end; d->vtotal = mode->vtotal; d->flags = mode->flags; d->type = mode->type;
        d->vrefresh = (u32)drm_mode_vrefresh(mode);
        strscpy(d->name, mode->name, sizeof(d->name));
    }
    mutex_unlock(&dev->mode_config.mutex);
    drm_connector_put(found);
    p->stats.output_probes++;
    return 0;
}
int i915_port_output(struct i915_port *p, uint32_t index, struct linuxdrm_kms_output *out, struct linuxdrm_kms_mode *modes,
                     uint32_t max)
{
    if (!out) return -EINVAL;
    struct output_args a = { .index = index, .max = max, .out = out, .modes = modes };
    return console_run(p, output_fn, &a);
}

/* ---- Display Properties (i915_port.h i915_port_console_mode; contract 22.9) -- */
#define MODE_CONNECTORS 8
/* Returns how many connectors took the selection. */
static unsigned select_modes(struct drm_device *dev, const struct mode_args *want, struct drm_cmdline_mode *saved,
                             bool restore)
{
    struct drm_connector_list_iter it;
    struct drm_connector *connector;
    unsigned i = 0, took = 0;
    drm_connector_list_iter_begin(dev, &it);
    drm_for_each_connector_iter(connector, &it) {
        if (i >= MODE_CONNECTORS) break;
        if (restore) { connector->cmdline_mode = saved[i++]; continue; }
        saved[i++] = connector->cmdline_mode;
        /* Only an output that can show the size takes the selection: a
         * connected one whose probed modes reach it (a fixed panel scales a
         * smaller mode up, display/intel_lvds.c, but shows nothing larger
         * than itself). The others keep their own mode; the framebuffer is
         * sized for the largest (drm_fb_helper_single_fb_probe). */
        struct drm_display_mode *mode;
        bool reaches = false;
        /* The output's whole mode list (the fbdev's last probe kept only
         * what fits its framebuffer: drm_client_modeset_probe passes the
         * framebuffer's size as the limit), as GETCONNECTOR's forced probe
         * gets it (drm_connector.c drm_mode_getconnector). */
        mutex_lock(&dev->mode_config.mutex);
        (void)connector->funcs->fill_modes(connector, (u32)dev->mode_config.max_width, (u32)dev->mode_config.max_height);
        if (connector->status == connector_status_connected)
            list_for_each_entry(mode, &connector->modes, head)
                if ((u32)mode->hdisplay >= want->width && (u32)mode->vdisplay >= want->height) { reaches = true; break; }
        mutex_unlock(&dev->mode_config.mutex);
        if (!reaches) continue;
        /* What drm_mode_parse_command_line_for_connector leaves for
         * "video=<W>x<H>[@<R>]" (drm_modes.c): the size, optionally the
         * refresh rate, nothing else. */
        connector->cmdline_mode = (struct drm_cmdline_mode){
            .specified = true, .xres = (int)want->width, .yres = (int)want->height,
            .refresh_specified = want->refresh != 0, .refresh = (int)want->refresh,
            .force = connector->cmdline_mode.force,
        };
        took++;
    }
    drm_connector_list_iter_end(&it);
    return took;
}
static bool committed(struct drm_device *dev, u32 width, u32 height)
{
    struct drm_crtc *crtc;
    bool found = false;
    drm_modeset_lock_all(dev);
    drm_for_each_crtc(crtc, dev)
        if (crtc->state && crtc->state->active && crtc->state->mode.hdisplay == width &&
            crtc->state->mode.vdisplay == height) found = true;
    drm_modeset_unlock_all(dev);
    return found;
}
/* A commit's cleanup (the old framebuffers unpinned, the commit marked
 * cleaned up) is a work item on system_highpri_wq (intel_display.c
 * intel_atomic_commit_tail 7665-7666), and a later commit on the same CRTC
 * waits for the cleanup of the commit before its predecessor
 * (drm_atomic_helper.c stall_checks, 10 s). On Linux another worker runs
 * it meanwhile; the layer runs work items at wait steps but not from
 * inside a work item, so commits made back to back by the output-poll work
 * would meet that wait. Every commit the console makes here is therefore
 * followed by that queue's flush. */
static void flush_commit_cleanup(void)
{
    flush_workqueue(system_highpri_wq);
}
/* A fixed panel takes no selection through the mode list: its mode_valid
 * admits the native mode only (display/intel_lvds.c intel_lvds_mode_valid,
 * intel_panel.c intel_panel_mode_valid 86-104), so the probe helper prunes
 * the selected size and the panel's modeset keeps the native mode. Linux
 * shows a smaller mode on a panel when a client hands SETCRTC a user mode:
 * the DDX offers the default modes below the panel's size
 * (xf86-video-intel 2.21.15 src/uxa/intel_display.c intel_output_panel_edid
 * 961-1000) and the encoder's compute_config scales it with the panel
 * fitter (intel_lvds_compute_config 455-465). The same here: for an output
 * that took the selection but whose modeset shows a larger mode, the
 * modeset's mode becomes a CVT mode of the selected size (drm_modes.c
 * drm_cvt_mode: only its active size matters, the panel's own timings stay
 * the adjusted mode). True when a modeset changed (commit again). */
static bool scale_panels(struct drm_device *dev, const struct mode_args *a)
{
    struct drm_client_dev *client = &dev->fb_helper->client;
    struct drm_mode_set *ms;
    bool changed = false;
    mutex_lock(&client->modeset_mutex);
    drm_client_for_each_modeset(ms, client) {
        if (!ms->num_connectors || !ms->mode) continue;
        const struct drm_cmdline_mode *sel = &ms->connectors[0]->cmdline_mode;
        if (!sel->specified || (u32)sel->xres != a->width || (u32)sel->yres != a->height) continue;
        if ((u32)ms->mode->hdisplay == a->width && (u32)ms->mode->vdisplay == a->height) continue;
        if ((u32)ms->mode->hdisplay < a->width || (u32)ms->mode->vdisplay < a->height) continue;
        struct drm_display_mode *user = drm_cvt_mode(dev, (int)a->width, (int)a->height, a->refresh ? (int)a->refresh : 60,
                                                     false, false, false);
        if (!user) continue;
        drm_mode_destroy(dev, ms->mode);
        ms->mode = user;
        changed = true;
    }
    mutex_unlock(&client->modeset_mutex);
    return changed;
}
/* Reconfigure the console for the connectors' selections: with the same
 * framebuffer, or (again) a new one; the commit's result. */
static int reconfigure(struct i915_port *p, bool again, const struct mode_args *size)
{
    struct drm_i915_private *i915 = p->i915;
    struct drm_device *dev = &i915->drm;
    if (again || !dev->fb_helper) {
        intel_fbdev_unregister(i915);
        intel_fbdev_fini(i915);                   /* the old framebuffer goes: its planes and CRTCs off */
        int err = intel_fbdev_init(dev);
        if (err) return err;
        ciuki_i915_mark_works(p);                 /* intel_fbdev_init initialised its resume work again */
        /* fb_probe (intelfb_create), register_framebuffer, the commit.
         * Upstream drops this step's result (intel_fbdev_initial_config
         * 557-565 unregisters the fbdev and returns nothing; struct
         * intel_fbdev is private to its unit): when the framebuffer cannot
         * be had (intelfb_alloc, the pin) no console comes up, which is
         * what the request answers below (-ENODEV; the cause is in the
         * log). */
        intel_fbdev_initial_config_async(dev);
        p->stats.console_regrown++;
    } else {
        int err = drm_fb_helper_hotplug_event(dev->fb_helper);   /* probe with the selections, set_par */
        if (err) return err;
    }
    if (!dev->fb_helper || !p->console) return -ENODEV;          /* no console came up (fb_probe failed) */
    flush_commit_cleanup();                                      /* the configuration's own commit (set_par) */
    if (size && size->width) (void)scale_panels(dev, size);
    int err = drm_fb_helper_restore_fbdev_mode_unlocked(dev->fb_helper);
    flush_commit_cleanup();
    return err;
}
/* After a hotplug the fbdev emulation probes again and its modesets take
 * the outputs' own modes (drm_fb_helper_hotplug_event): the connectors keep
 * their selections (the probe honours them), a scaled panel does not. The
 * module's registered client is told of every hotplug after the fbdev
 * (drm_probe_helper.c drm_kms_helper_hotplug_event: output_poll_changed,
 * then drm_client_dev_hotplug) and puts the panel's user mode back. */
int ciuki_i915_console_hotplug(struct i915_port *p)
{
    struct drm_device *dev = &p->i915->drm;
    if (!dev->fb_helper || !p->console || !p->console_mode.width || p->display_suspended) return 0;
    flush_commit_cleanup();                       /* the fbdev's own commit of this event */
    if (!scale_panels(dev, &p->console_mode)) return 0;
    int err = drm_fb_helper_restore_fbdev_mode_unlocked(dev->fb_helper);
    flush_commit_cleanup();
    return err;
}
/* A framebuffer that must grow: the memory first. The DDX allocates the new
 * front buffer and adds its framebuffer before it touches the old one
 * (xf86-video-intel 2.21.15 src/uxa/intel_display.c intel_xf86crtc_resize
 * 1551-1562: intel_allocate_framebuffer, drmModeAddFB; a failure there
 * leaves the screen as it was, 1592-1603). The fbdev emulation's own order
 * is the reverse (intel_fbdev_fini releases the framebuffer, its CRTCs go
 * off, then intelfb_alloc), so the guarantee is taken up front: an object
 * of the new framebuffer's size is created the way intelfb_alloc creates
 * it (display/intel_fbdev.c 134-173: the pitch aligned to 64 bytes, 32 bpp
 * for a framebuffer that is not the firmware's; stolen memory when twice
 * the size fits, else system pages), its pages are taken, and it is put
 * again, while the current framebuffer is still held (both exist for a
 * moment, as in the DDX). Without the memory the request is refused with
 * the console untouched. The aperture is not probed: the whole GGTT is the
 * module's with the display, and the new framebuffer takes the place the
 * old one leaves. */
static int grow_preflight(struct drm_i915_private *i915, const struct mode_args *a)
{
    struct drm_device *dev = &i915->drm;
    struct drm_framebuffer *cur = dev->fb_helper ? dev->fb_helper->fb : NULL;
    u32 width = max_t(u32, a->width, cur ? cur->width : 0), height = max_t(u32, a->height, cur ? cur->height : 0);
    u64 size = PAGE_ALIGN((u64)ALIGN(width * 4u, 64) * height);
    struct drm_i915_gem_object *obj = ERR_PTR(-ENODEV);
    if (size > INT_MAX) return -ENOMEM;
    if (size * 2 < i915->stolen_usable_size) obj = i915_gem_object_create_stolen(i915, (resource_size_t)size);
    if (IS_ERR(obj)) obj = i915_gem_object_create_shmem(i915, (resource_size_t)size);
    if (IS_ERR(obj)) return -ENOMEM;
    int err = i915_gem_object_pin_pages_unlocked(obj);
    if (!err) i915_gem_object_unpin_pages(obj);
    i915_gem_object_put(obj);
    i915_gem_drain_freed_objects(i915);           /* its pages are back before the reconfiguration */
    return err ? -ENOMEM : 0;
}
static int mode_fn(void *arg)
{
    const struct mode_args *a = arg;
    struct i915_port *p = ciuki_i915_current;
    struct drm_device *dev = &p->i915->drm;
    struct drm_cmdline_mode saved[MODE_CONNECTORS];
    if (!p->display_registered || p->display_suspended) return -ENODEV;
    /* The master owns the modes (the DDX): nothing is touched. */
    if (!drm_master_internal_acquire(dev)) return -EBUSY;
    drm_master_internal_release(dev);
    struct drm_fb_helper *helper = dev->fb_helper;
    bool grow = !helper || !helper->fb || a->width > helper->fb->width || a->height > helper->fb->height;
    memset(saved, 0, sizeof(saved));
    if (!select_modes(dev, a, saved, false)) {
        /* No connected output reaches the size: refused before anything
         * is reconfigured (nothing to roll back). */
        (void)select_modes(dev, a, saved, true);
        p->stats.mode_refused++;
        return -EINVAL;
    }
    if (grow && helper && helper->fb && grow_preflight(p->i915, a)) {
        /* No memory for the larger framebuffer: refused before anything
         * is reconfigured. */
        (void)select_modes(dev, a, saved, true);
        p->stats.mode_refused++;
        return -ENOMEM;
    }
    int err = reconfigure(p, grow, a);
    if (!err && !committed(dev, a->width, a->height)) err = -EINVAL;   /* no output took the size */
    if (!err) {
        p->console_mode = *a;                     /* what a rollback of a later change puts back */
        p->stats.mode_sets++;
        return 0;
    }
    /* Rollback: the previous selections, configured and committed the same
     * way (again with a framebuffer of their own when this attempt had
     * replaced or lost the console's). */
    ciuki_i915_log("[i915] console mode %ux%u: %d, the previous mode is put back\n", a->width, a->height, err);
    (void)select_modes(dev, a, saved, true);
    int back = reconfigure(p, grow || !dev->fb_helper || !p->console, &p->console_mode);
    if (back) ciuki_i915_log("[i915] console mode rollback: %d\n", back);
    p->stats.mode_rollbacks++;
    return err;
}
int i915_port_console_mode(struct i915_port *p, uint32_t width, uint32_t height, uint32_t refresh)
{
    if (!width || !height || width > 8192 || height > 8192 || refresh > 240) return -EINVAL;
    struct mode_args a = { .width = width, .height = height, .refresh = refresh };
    return console_run(p, mode_fn, &a);
}
