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
#include <drm/drm_auth.h>     /* drm_is_current_master (fx-intelops round 4) */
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
static u32 mode_millihz(const struct drm_display_mode *m)
{
    if (!m->clock || !m->htotal || !m->vtotal) return 0;
    u64 n=(u64)m->clock*1000000u, d=(u64)m->htotal*m->vtotal;
    if (m->flags&DRM_MODE_FLAG_INTERLACE) n*=2;
    if (m->flags&DRM_MODE_FLAG_DBLSCAN) d*=2;
    if (m->vscan>1) d*=m->vscan;
    return (u32)div64_u64(n+d/2,d);
}
static int console_fn(void *arg)
{
    struct i915_port_console *out = arg;
    struct i915_port *p = ciuki_i915_current;
    struct fb_info *info = p->console;
    memset(out, 0, sizeof(*out));
    if (!info || !info->screen_base) return -ENODEV;
    out->pixels = (void *)info->screen_base;
    out->physical = (u32)info->fix.smem_start;
    if (!drm_master_internal_acquire(&p->i915->drm)) out->master = true;
    else drm_master_internal_release(&p->i915->drm);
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
            if (crtc->primary->state->fb != dev->fb_helper->fb) out->master = true;
            if (!out->refresh) out->refresh=mode_millihz(&crtc->state->adjusted_mode);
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
    if (p->fault) return -EIO;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    int e = linuxdrm_call(fn, arg);
    return e == -ETIMEDOUT ? -EIO : e;
}
int i915_port_console(struct i915_port *p, struct i915_port_console *out)
{
    if (!out) return -EINVAL;
    return console_run(p, console_fn, out);
}
static void flush_commit_cleanup(void);
static int console_restore_fn(void *arg)
{
    struct i915_port *p = arg;
    struct drm_device *dev = &p->i915->drm;
    if (!dev->fb_helper || p->display_suspended) return -ENODEV;
    if (!drm_master_internal_acquire(dev)) return -EBUSY;
    drm_master_internal_release(dev);
    int e = drm_fb_helper_restore_fbdev_mode_unlocked(dev->fb_helper);
    flush_commit_cleanup();
    return e;
}
int i915_port_console_restore(struct i915_port *p)
{
    return console_run(p, console_restore_fn, p);
}
/* fx-intelops round 4 (i915_port.h i915_port_scanout): the master's front
 * as the planes scan it out, read under the mode-setting locks as
 * console_fn reads the console's (one layer operation: no commit runs in
 * between, the owner republishes after every operation). */
struct scanout_args { struct linuxdrm_file *f; u32 handle; struct i915_port_scanout *out; };
static int scanout_fn(void *arg)
{
    struct scanout_args *a = arg;
    struct i915_port *p = ciuki_i915_current;
    struct drm_device *dev = &p->i915->drm;
    struct i915_port_scanout *out = a->out;
    if (!p->display_registered || p->display_suspended) return -ENODEV;
    struct drm_file *file = linuxdrm_drm_file(a->f);
    struct drm_i915_gem_object *obj = file ? i915_gem_object_lookup(file, a->handle) : NULL;
    if (!obj) return -ENOENT;
    int ret = 0;
    struct drm_crtc *crtc;
    u32 pipes = 0, lines[ARRAY_SIZE(p->server_lines)] = { 0 };
    memset(out, 0, sizeof(*out));
    drm_modeset_lock_all(dev);
    drm_for_each_crtc(crtc, dev) {
        /* Every configured CRTC (drm_crtc_state.enable), powered or not:
         * the master's DPMS off (drm_atomic_connector_commit_dpms) clears
         * only `active`, and the plane keeps its framebuffer and pinned
         * GGTT view (intel_plane_copy_uapi_to_hw_state copies uapi.fb
         * whatever the CRTC's power; intel_prepare_plane_fb pins it), so a
         * blanked screen's front stays the one published. */
        if (!crtc->state || !crtc->state->enable) continue;
        struct drm_plane_state *ps = crtc->primary ? crtc->primary->state : NULL;
        struct drm_framebuffer *fb = ps ? ps->fb : NULL;
        struct i915_vma *vma = ps ? to_intel_plane_state(ps)->ggtt_vma : NULL;
        if (!fb || intel_fb_obj(fb) != obj || !vma) { ret = -EBUSY; break; }
        u32 tiling = i915_gem_object_get_tiling(obj);
        u32 offset = i915_ggtt_offset(vma);
        /* One object, one GGTT view: every plane shares the pinned vma. */
        if (out->crtcs && (out->offset != offset || out->pitch != fb->pitches[0])) { ret = -EINVAL; break; }
        if (fb->offsets[0] || (tiling != I915_TILING_NONE && !vma->fence) ||
            (fb->format->format != DRM_FORMAT_XRGB8888 && fb->format->format != DRM_FORMAT_RGB565)) {
            ret = -EINVAL; break;
        }
        bool x = fb->format->format == DRM_FORMAT_XRGB8888;
        *out = (struct i915_port_scanout){ .offset = offset, .physical = (u32)(p->cfg.aperture_bus + offset),
            .bytes = (u32)obj->base.size, .pitch = fb->pitches[0], .width = fb->width, .height = fb->height,
            .bpp = fb->format->cpp[0] * 8u, .depth = fb->format->depth, .tiling = tiling,
            .crtcs = out->crtcs + 1u,
            .red_offset = x ? 16 : 11, .red_length = x ? 8 : 5, .green_offset = x ? 8 : 5,
            .green_length = x ? 8 : 6, .blue_offset = 0, .blue_length = x ? 8 : 5 };
        /* A powered pipe on this front: the scan-line window the server's
         * DRI2 copy may wait for (intel_covering_crtc takes only CRTCs that
         * are on, intel_dri.c I830DRI2CopyRegion; a wait on a pipe that is
         * off would never end). */
        enum pipe pipe = to_intel_crtc(crtc)->pipe;
        if (crtc->state->active && pipe >= 0 && (unsigned)pipe < ARRAY_SIZE(lines)) {
            pipes |= 1u << pipe;
            lines[pipe] = min_t(u32, fb->height, (u32)crtc->state->mode.vdisplay);
        }
    }
    drm_modeset_unlock_all(dev);
    i915_gem_object_put(obj);
    if (!ret && !out->crtcs) ret = -ENOENT;
    if (ret) memset(out, 0, sizeof(*out));
    /* The published front's file is the owner's X server while it is the
     * master (i915_port.h i915_port_scanout); a failed read admits nothing. */
    p->server_drm_file = !ret && drm_is_current_master(file) ? file : NULL;
    p->server_pipes = p->server_drm_file ? pipes : 0;
    memcpy(p->server_lines, lines, sizeof(lines));
    return ret;
}
static int server_clear_fn(void *arg)
{
    struct i915_port *p = arg;
    p->server_drm_file = NULL;
    p->server_pipes = 0;
    return 0;
}
void i915_port_server_clear(struct i915_port *p)
{
    if (!p) return;
    /* Inside the layer, between the module's operations; a port that no
     * longer runs operations (abandoned, quarantined) is cleared directly. */
    if (p->ldev && !p->abandoned && !linuxdrm_quarantined(p->ldev) && !linuxdrm_call(server_clear_fn, p)) return;
    (void)server_clear_fn(p);
}
int i915_port_scanout(struct i915_port *p, struct linuxdrm_file *f, uint32_t handle, struct i915_port_scanout *out)
{
    if (!f || !out) return -EINVAL;
    struct scanout_args a = { .f = f, .handle = handle, .out = out };
    return console_run(p, scanout_fn, &a);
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
static bool scale_client_panels(struct drm_device *dev, struct drm_client_dev *client, const struct mode_args *a)
{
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
static int select_client_timing(struct drm_device *dev,struct drm_client_dev *client,const struct mode_args *a)
{
    if (!a->millihz) return 0;
    struct drm_mode_set *ms;
    mutex_lock(&client->modeset_mutex);
    drm_client_for_each_modeset(ms,client) {
        if (!ms->mode || !ms->num_connectors || (u32)ms->mode->hdisplay!=a->width ||
            (u32)ms->mode->vdisplay!=a->height) continue;
        struct drm_display_mode *m;
        list_for_each_entry(m,&ms->connectors[0]->modes,head) {
            if ((u32)m->hdisplay!=a->width || (u32)m->vdisplay!=a->height || mode_millihz(m)!=a->millihz) continue;
            struct drm_display_mode *copy=drm_mode_duplicate(dev,m);
            if (!copy) { mutex_unlock(&client->modeset_mutex);return -ENOMEM; }
            drm_mode_destroy(dev,ms->mode);ms->mode=copy;
            break;
        }
    }
    mutex_unlock(&client->modeset_mutex);
    return 0;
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
    bool changed=scale_client_panels(dev, &dev->fb_helper->client, &p->console_mode);
    if (p->console_mode.millihz) {
        int err=select_client_timing(dev,&dev->fb_helper->client,&p->console_mode);
        if (err) return err;
        changed=true;
    }
    if (!changed) return 0;
    int err = drm_fb_helper_restore_fbdev_mode_unlocked(dev->fb_helper);
    flush_commit_cleanup();
    return err;
}
/* The listed fbdev seam calls intelfb_create unchanged, but keeps both
 * allocations alive until the internal client's commit and publication. */
int ciuki_i915_fb_prepare(struct drm_device *, u32, u32, u32, void **);
struct drm_fb_helper *ciuki_i915_fb_helper(void *);
struct fb_info *ciuki_i915_fb_adopt(struct drm_device *, void *);
void ciuki_i915_fb_discard(struct drm_device *, void *);

static int retire_fn(void *arg)
{
    struct i915_port *p = arg;
    if (p->mode_result.rollback_error) return -EIO;
    if (p->retired_console) {
        ciuki_i915_fb_discard(&p->i915->drm, p->retired_console);
        p->retired_console = NULL;
    }
    return 0;
}
int i915_port_console_retire(struct i915_port *p)
{ return console_run(p, retire_fn, p); }
void i915_port_console_mode_result(struct i915_port *p, struct i915_port_mode_result *out)
{
    if (out) *out = p ? p->mode_result : (struct i915_port_mode_result){ .error = -ENODEV };
}
static int mode_fn(void *arg)
{
    const struct mode_args *a = arg;
    struct i915_port *p = ciuki_i915_current;
    struct drm_device *dev = &p->i915->drm;
    struct drm_fb_helper *live = dev->fb_helper;
    struct drm_cmdline_mode saved[MODE_CONNECTORS];
    void *candidate = NULL;
    int err;
    p->mode_result.error = p->mode_result.rollback_error = 0;
    p->mode_result.view_valid = p->console != NULL;
    p->mode_result.view_changed = false;
    if (!p->display_registered || p->display_suspended || !live) return -ENODEV;
    if (p->retired_console) return -EBUSY;
    if (!drm_master_internal_acquire(dev)) return -EBUSY;
    drm_master_internal_release(dev);
    memset(saved, 0, sizeof(saved));
    if (!select_modes(dev, a, saved, false)) {
        (void)select_modes(dev, a, saved, true);
        p->stats.mode_refused++;
        return -EINVAL;
    }
    /* Keep enough surface for every already active clone as well. */
    u32 width = max_t(u32, a->width, live->fb->width);
    u32 height = max_t(u32, a->height, live->fb->height);
    err = ciuki_i915_fb_prepare(dev, width, height, a->bpp, &candidate);
    if (err) goto refused;
    struct drm_fb_helper *next = ciuki_i915_fb_helper(candidate);
    struct drm_client_dev *client = &next->client;
    err = drm_client_modeset_probe(client, width, height);
    if (err) goto discard;
    (void)scale_client_panels(dev, client, a);
    err=select_client_timing(dev,client,a);
    if (err) goto discard;
    struct drm_mode_set *ms;
    bool selected = false;
    drm_client_for_each_modeset(ms, client) {
        if (!ms->mode || !ms->num_connectors) continue;
        ms->fb = next->fb;
        if ((u32)ms->mode->hdisplay == a->width && (u32)ms->mode->vdisplay == a->height) selected = true;
    }
    if (!selected) { err = -EINVAL; goto discard; }
    err = drm_client_modeset_commit(client);
    flush_commit_cleanup();
    if (err || !committed(dev, a->width, a->height)) {
        if (!err) err = -EINVAL;
        p->mode_result.rollback_error = drm_client_modeset_commit(&live->client);
        flush_commit_cleanup();
        p->stats.mode_rollbacks++;
        if (p->mode_result.rollback_error) {
            /* Hardware may still name either allocation. Retain both. */
            p->mode_result.view_valid = false;
            p->retired_console = candidate;
            candidate = NULL;
        }
        goto discard;
    }
    bool replaced = next->fb != live->fb;
    p->console = ciuki_i915_fb_adopt(dev, candidate);
    p->retired_console = candidate;
    p->console_mode = *a;
    p->mode_result.generation++;
    p->mode_result.view_changed = true;
    p->mode_result.view_valid = true;
    p->stats.mode_sets++;
    if (replaced) { p->stats.console_regrown++; p->stats.console_registered++; }
    return 0;
 discard:
    if (candidate) ciuki_i915_fb_discard(dev, candidate);
 refused:
    (void)select_modes(dev, a, saved, true);
    p->stats.mode_refused++;
    return err;
}
int i915_port_console_mode(struct i915_port *p, uint32_t width, uint32_t height, uint32_t refresh)
{ return i915_port_console_mode_format(p, width, height, refresh, 0); }
int i915_port_console_mode_format(struct i915_port *p, uint32_t width, uint32_t height, uint32_t refresh, uint32_t bpp)
{
    if (refresh>240) return -EINVAL;
    return i915_port_console_mode_timing(p,width,height,refresh*1000u,bpp);
}
int i915_port_console_mode_timing(struct i915_port *p, uint32_t width, uint32_t height, uint32_t millihz, uint32_t bpp)
{
    if (p) {
        p->mode_result.error=-EINVAL;
        p->mode_result.rollback_error=0;
        p->mode_result.view_changed=false;
        p->mode_result.view_valid=p->console!=NULL;
    }
    if (!width || !height || width > 8192 || height > 8192 || millihz > 240000 || (bpp && bpp!=16 && bpp!=32)) return -EINVAL;
    struct mode_args a = { .width = width, .height = height, .refresh = (millihz+500u)/1000u, .bpp = bpp, .millihz=millihz };
    int err = console_run(p, mode_fn, &a);
    if (p) p->mode_result.error = err;
    return err;
}
