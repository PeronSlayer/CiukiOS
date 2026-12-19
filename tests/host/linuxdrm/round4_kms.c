/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4, host tests only: "ciukikms", a Linux 6.1 atomic KMS
 * module written as the small upstream drivers are (drm_simple_kms_helper
 * display pipe, a connector whose modes come from drm_add_modes_noedid,
 * dumb buffers as private GEM objects with a kernel vmap,
 * drm_gem_fb_create, drm_atomic_helper_check/commit), compiled against the
 * shared layer's headers exactly as a whole module is. The same module
 * binds with each D3 policy (doc 13.2): PROVIDER, OBJECTS, no policy
 * (OBJECTS by default), and two refused declarations. */
#include <ciuki_linuxdrm.h>
#include <linux/iosys-map.h>
#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_connector.h>
#include <drm/drm_crtc.h>
#include <drm/drm_crtc_helper.h>
#include <drm/drm_encoder.h>
#include <drm/drm_device.h>
#include <drm/drm_drv.h>
#include <drm/drm_edid.h>
#include <drm/drm_file.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_managed.h>
#include <drm/drm_modeset_helper_vtables.h>
#include <drm/drm_modeset_lock.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_simple_kms_helper.h>
#include "linuxdrm.h"
#include "round4_kms.h"
#include "i2c.inc"

struct ciuki_kms_hw ciuki_kms_hw;
struct kms_dev { struct drm_device drm; struct drm_simple_display_pipe pipe; struct drm_connector connector; };
static struct kms_dev *kd;

/* ---- dumb buffers --------------------------------------------------------- */
struct kms_bo { struct drm_gem_object base; void *vaddr; };
static void bo_free(struct drm_gem_object *obj)
{
    struct kms_bo *bo = container_of(obj, struct kms_bo, base);
    drm_gem_object_release(obj);
    kvfree(bo->vaddr);
    kfree(bo);
}
static int bo_vmap(struct drm_gem_object *obj, struct iosys_map *map)
{
    iosys_map_set_vaddr(map, container_of(obj, struct kms_bo, base)->vaddr);
    return 0;
}
static const struct drm_gem_object_funcs bo_funcs = { .free = bo_free, .vmap = bo_vmap };

static int kms_dumb_create(struct drm_file *file, struct drm_device *dev, struct drm_mode_create_dumb *args)
{
    if (args->bpp != 32 || !args->width || !args->height) return -EINVAL;
    args->pitch = args->width * 4;
    args->size = (u64)args->pitch * args->height;
    if (args->size > (32u << 20)) return -ENOMEM;
    struct kms_bo *bo = kzalloc(sizeof(*bo), GFP_KERNEL);
    if (!bo) return -ENOMEM;
    bo->vaddr = kvzalloc(PAGE_ALIGN(args->size), GFP_KERNEL);
    if (!bo->vaddr) { kfree(bo); return -ENOMEM; }
    bo->base.funcs = &bo_funcs;
    drm_gem_private_object_init(dev, &bo->base, PAGE_ALIGN(args->size));
    int ret = drm_gem_handle_create(file, &bo->base, &args->handle);
    drm_gem_object_put(&bo->base);
    return ret;
}

/* ---- the display pipe ----------------------------------------------------- */
static void *scanout_of(struct drm_framebuffer *fb)
{ return fb && fb->obj[0] ? container_of(fb->obj[0], struct kms_bo, base)->vaddr : NULL; }
static int pipe_check(struct drm_simple_display_pipe *pipe, struct drm_plane_state *plane, struct drm_crtc_state *crtc)
{ (void)pipe; (void)plane; crtc->no_vblank = true; return 0; }   /* no vblank interrupt: events at commit */
static void pipe_enable(struct drm_simple_display_pipe *pipe, struct drm_crtc_state *crtc, struct drm_plane_state *plane)
{
    (void)pipe;
    ciuki_kms_hw.enabled = 1;
    ciuki_kms_hw.width = crtc->mode.hdisplay;
    ciuki_kms_hw.height = crtc->mode.vdisplay;
    ciuki_kms_hw.fb_id = plane->fb ? plane->fb->base.id : 0;
    ciuki_kms_hw.scanout = scanout_of(plane->fb);
    ciuki_kms_hw.enables++;
}
static void pipe_disable(struct drm_simple_display_pipe *pipe)
{
    (void)pipe;
    ciuki_kms_hw.enabled = 0;
    ciuki_kms_hw.scanout = NULL;
    ciuki_kms_hw.disables++;
}
static void pipe_update(struct drm_simple_display_pipe *pipe, struct drm_plane_state *old)
{
    (void)old;
    struct drm_framebuffer *fb = pipe->plane.state->fb;
    if (ciuki_kms_hw.enabled && fb) { ciuki_kms_hw.fb_id = fb->base.id; ciuki_kms_hw.scanout = scanout_of(fb); }
    ciuki_kms_hw.updates++;
}
static const struct drm_simple_display_pipe_funcs pipe_funcs = {
    .check = pipe_check, .enable = pipe_enable, .disable = pipe_disable, .update = pipe_update,
};
static const uint32_t formats[] = { DRM_FORMAT_XRGB8888 };

/* ---- the connector -------------------------------------------------------- */
static int conn_get_modes(struct drm_connector *c)
{
    int n = drm_add_modes_noedid(c, 1280, 1024);
    drm_set_preferred_mode(c, 1024, 768);
    return n;
}
static const struct drm_connector_helper_funcs conn_helpers = { .get_modes = conn_get_modes };
static enum drm_connector_status conn_detect(struct drm_connector *c, bool force)
{ (void)c; (void)force; return ciuki_kms_hw.connected ? connector_status_connected : connector_status_disconnected; }
static const struct drm_connector_funcs conn_funcs = {
    .detect = conn_detect, .fill_modes = drm_helper_probe_single_connector_modes, .destroy = drm_connector_cleanup,
    .reset = drm_atomic_helper_connector_reset,
    .atomic_duplicate_state = drm_atomic_helper_connector_duplicate_state,
    .atomic_destroy_state = drm_atomic_helper_connector_destroy_state,
};
static const struct drm_mode_config_funcs mode_funcs = {
    .fb_create = drm_gem_fb_create, .atomic_check = drm_atomic_helper_check, .atomic_commit = drm_atomic_helper_commit,
};

DEFINE_DRM_GEM_FOPS(kms_fops);
static const struct drm_driver kms_driver = {
    .driver_features = DRIVER_GEM | DRIVER_MODESET | DRIVER_ATOMIC,
    .dumb_create = kms_dumb_create, .fops = &kms_fops,
    .name = "ciukikms", .desc = "round 4 KMS test", .date = "20261125", .major = 1,
};

/* fx-gpunv A9: the same display with a render node (DRIVER_RENDER), so a
 * render client's WAIT_VBLANK is routed to the display server's file. */
static const struct drm_driver kms_render_driver = {
    .driver_features = DRIVER_GEM | DRIVER_MODESET | DRIVER_ATOMIC | DRIVER_RENDER,
    .dumb_create = kms_dumb_create, .fops = &kms_fops,
    .name = "ciukikms", .desc = "round 4 KMS test", .date = "20261125", .major = 1,
};

static int kms_probe_driver(struct linuxdrm_device *ldev, const struct drm_driver *driver)
{
    struct kms_dev *d = devm_drm_dev_alloc(linuxdrm_parent_device(ldev), driver, struct kms_dev, drm);
    if (IS_ERR(d)) return (int)PTR_ERR(d);
    kd = d;
    int ret = drmm_mode_config_init(&d->drm);
    if (ret) return ret;
    d->drm.mode_config.min_width = 320; d->drm.mode_config.min_height = 200;
    d->drm.mode_config.max_width = 2048; d->drm.mode_config.max_height = 2048;
    d->drm.mode_config.funcs = &mode_funcs;
    drm_connector_helper_add(&d->connector, &conn_helpers);
    ret = drm_connector_init(&d->drm, &d->connector, &conn_funcs, DRM_MODE_CONNECTOR_VGA);
    if (!ret) ret = drm_simple_display_pipe_init(&d->drm, &d->pipe, &pipe_funcs, formats, ARRAY_SIZE(formats), NULL,
                                                 &d->connector);
    if (ret) return ret;
    drm_mode_config_reset(&d->drm);
    return drm_dev_register(&d->drm, 0);
}
static int kms_probe(struct linuxdrm_device *ldev, const struct linuxdrm_owner *owner)
{ (void)owner; return kms_probe_driver(ldev, &kms_driver); }
static int kms_render_probe(struct linuxdrm_device *ldev, const struct linuxdrm_owner *owner)
{ (void)owner; return kms_probe_driver(ldev, &kms_render_driver); }
static void kms_remove(struct linuxdrm_device *ldev)
{
    struct drm_device *dev = linuxdrm_drm_device(ldev);
    drm_dev_unregister(dev);
    if (ciuki_kms_hw.enabled) drm_atomic_helper_shutdown(dev);   /* the display off before unload */
}

#define KMS_SERVICES (LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_KMS)
const struct linuxdrm_module ciuki_kms_provider = {
    .name = "ciukikms", .family = 0x8005u, .driver = &kms_driver, .services = KMS_SERVICES, .probe = kms_probe,
    .remove = kms_remove, .kms = LINUXDRM_KMS_PROVIDER,
};
const struct linuxdrm_module ciuki_kms_render_provider = {
    .name = "ciukikms-render", .family = 0x8005u, .driver = &kms_render_driver, .services = KMS_SERVICES,
    .probe = kms_render_probe, .remove = kms_remove, .kms = LINUXDRM_KMS_PROVIDER,
};
const struct linuxdrm_module ciuki_kms_objects = {
    .name = "ciukikms-objects", .family = 0x8005u, .driver = &kms_driver, .services = KMS_SERVICES, .probe = kms_probe,
    .remove = kms_remove, .kms = LINUXDRM_KMS_OBJECTS,
};
const struct linuxdrm_module ciuki_kms_nopolicy = {      /* a record without a policy (as before round 4): OBJECTS */
    .name = "ciukikms-nopolicy", .family = 0x8005u, .driver = &kms_driver, .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE,
    .probe = kms_probe, .remove = kms_remove,
};
const struct linuxdrm_module ciuki_kms_badpolicy = {     /* PROVIDER without LINUXDRM_SVC_KMS: refused */
    .name = "ciukikms-bad", .family = 0x8005u, .driver = &kms_driver, .services = LINUXDRM_SVC_GEM,
    .probe = kms_probe, .remove = kms_remove, .kms = LINUXDRM_KMS_PROVIDER,
};
const struct linuxdrm_module ciuki_kms_unknownpolicy = { /* an unknown policy value: refused */
    .name = "ciukikms-unknown", .family = 0x8005u, .driver = &kms_driver, .services = KMS_SERVICES,
    .probe = kms_probe, .remove = kms_remove, .kms = 7u,
};

/* ---- "ciukikms-legacy": the same display as a non-atomic Linux 6.1 KMS
 * driver (radeon's and nouveau nv04's model): drm_crtc_init's primary
 * plane, CRTC/encoder helper vtables run by drm_crtc_helper_set_config,
 * connector DPMS through drm_helper_connector_dpms. -------------------- */
struct kms_legacy { struct drm_device drm; struct drm_crtc crtc; struct drm_encoder encoder; struct drm_connector connector; };
static struct kms_legacy *kl;
static void lc_dpms(struct drm_crtc *crtc, int mode)
{
    (void)crtc;
    if (mode == DRM_MODE_DPMS_ON) { if (!ciuki_kms_hw.enabled) ciuki_kms_hw.enables++; ciuki_kms_hw.enabled = 1; }
    else { if (ciuki_kms_hw.enabled) ciuki_kms_hw.disables++; ciuki_kms_hw.enabled = 0; }
}
static void lc_prepare(struct drm_crtc *crtc) { lc_dpms(crtc, DRM_MODE_DPMS_OFF); }
static void lc_commit(struct drm_crtc *crtc) { lc_dpms(crtc, DRM_MODE_DPMS_ON); }
static int lc_mode_set(struct drm_crtc *crtc, struct drm_display_mode *mode, struct drm_display_mode *adjusted, int x,
                       int y, struct drm_framebuffer *old_fb)
{
    (void)adjusted; (void)x; (void)y; (void)old_fb;
    ciuki_kms_hw.width = mode->hdisplay;
    ciuki_kms_hw.height = mode->vdisplay;
    ciuki_kms_hw.fb_id = crtc->primary->fb ? crtc->primary->fb->base.id : 0;
    ciuki_kms_hw.scanout = scanout_of(crtc->primary->fb);
    ciuki_kms_hw.mode_sets++;
    return 0;
}
static void lc_disable(struct drm_crtc *crtc) { lc_dpms(crtc, DRM_MODE_DPMS_OFF); ciuki_kms_hw.scanout = NULL; }
static const struct drm_crtc_helper_funcs lc_helpers = {
    .dpms = lc_dpms, .prepare = lc_prepare, .commit = lc_commit, .mode_set = lc_mode_set, .disable = lc_disable,
};
static const struct drm_crtc_funcs lc_funcs = { .set_config = drm_crtc_helper_set_config, .destroy = drm_crtc_cleanup };
static void le_noop(struct drm_encoder *e) { (void)e; }
static void le_dpms(struct drm_encoder *e, int mode) { (void)e; (void)mode; }
static void le_mode_set(struct drm_encoder *e, struct drm_display_mode *m, struct drm_display_mode *a)
{ (void)e; (void)m; (void)a; }
static const struct drm_encoder_helper_funcs le_helpers = {
    .dpms = le_dpms, .prepare = le_noop, .commit = le_noop, .mode_set = le_mode_set,
};
static const struct drm_encoder_funcs le_funcs = { .destroy = drm_encoder_cleanup };
static const struct drm_connector_funcs lconn_funcs = {
    .dpms = drm_helper_connector_dpms, .detect = conn_detect, .fill_modes = drm_helper_probe_single_connector_modes,
    .destroy = drm_connector_cleanup,
};
static const struct drm_mode_config_funcs legacy_mode_funcs = { .fb_create = drm_gem_fb_create };
static const struct drm_driver kms_legacy_driver = {
    .driver_features = DRIVER_GEM | DRIVER_MODESET,
    .dumb_create = kms_dumb_create, .fops = &kms_fops,
    .name = "ciukikms-legacy", .desc = "round 4 legacy KMS test", .date = "20261125", .major = 1,
};
static int kms_legacy_probe(struct linuxdrm_device *ldev, const struct linuxdrm_owner *owner)
{
    (void)owner;
    struct kms_legacy *d = devm_drm_dev_alloc(linuxdrm_parent_device(ldev), &kms_legacy_driver, struct kms_legacy, drm);
    if (IS_ERR(d)) return (int)PTR_ERR(d);
    kl = d;
    int ret = drmm_mode_config_init(&d->drm);
    if (ret) return ret;
    d->drm.mode_config.min_width = 320; d->drm.mode_config.min_height = 200;
    d->drm.mode_config.max_width = 2048; d->drm.mode_config.max_height = 2048;
    d->drm.mode_config.funcs = &legacy_mode_funcs;
    ret = drm_crtc_init(&d->drm, &d->crtc, &lc_funcs);
    if (ret) return ret;
    drm_crtc_helper_add(&d->crtc, &lc_helpers);
    ret = drm_encoder_init(&d->drm, &d->encoder, &le_funcs, DRM_MODE_ENCODER_DAC, NULL);
    if (ret) return ret;
    d->encoder.possible_crtcs = drm_crtc_mask(&d->crtc);
    drm_encoder_helper_add(&d->encoder, &le_helpers);
    drm_connector_helper_add(&d->connector, &conn_helpers);
    ret = drm_connector_init(&d->drm, &d->connector, &lconn_funcs, DRM_MODE_CONNECTOR_VGA);
    if (!ret) ret = drm_connector_attach_encoder(&d->connector, &d->encoder);
    if (ret) return ret;
    return drm_dev_register(&d->drm, 0);
}
static void kms_legacy_remove(struct linuxdrm_device *ldev)
{
    struct drm_device *dev = linuxdrm_drm_device(ldev);
    drm_dev_unregister(dev);
    if (ciuki_kms_hw.enabled) drm_helper_force_disable_all(dev);   /* the display off before unload */
}
const struct linuxdrm_module ciuki_kms_legacy_provider = {
    .name = "ciukikms-legacy", .family = 0x8005u, .driver = &kms_legacy_driver, .services = KMS_SERVICES,
    .probe = kms_legacy_probe, .remove = kms_legacy_remove, .kms = LINUXDRM_KMS_PROVIDER,
};
const struct linuxdrm_module ciuki_kms_legacy_objects = {
    .name = "ciukikms-legacy-objects", .family = 0x8005u, .driver = &kms_legacy_driver, .services = KMS_SERVICES,
    .probe = kms_legacy_probe, .remove = kms_legacy_remove, .kms = LINUXDRM_KMS_OBJECTS,
};

/* A legacy module path that commits by itself: the CRTC's set_config. */
int ciuki_kms_legacy_misbehave(void *arg)
{
    struct drm_device *drm = &kl->drm;
    struct drm_mode_set set = { .crtc = &kl->crtc };
    drm_modeset_lock_all(drm);
    *(int *)arg = drm_mode_set_config_internal(&set);
    drm_modeset_unlock_all(drm);
    return 0;
}

int ciuki_kms_hotplug(void *arg)
{
    (void)arg;
    drm_kms_helper_hotplug_event(&kd->drm);
    return 0;
}

/* A module path that commits by itself (an UMS-policy module must not):
 * the CRTC's set_config as the atomic legacy entry calls it (drm_crtc.c
 * drm_mode_setcrtc: under every modeset lock, with the acquire context;
 * drm_atomic_helper_set_config) and an atomic disable of everything. */
int ciuki_kms_misbehave(void *arg)
{
    int *answers = arg;
    struct drm_device *drm = &kd->drm;     /* the upstream lock macros take a plain pointer name */
    struct drm_mode_set set = { .crtc = &kd->pipe.crtc };
    struct drm_modeset_acquire_ctx ctx;
    int ret;
    DRM_MODESET_LOCK_ALL_BEGIN(drm, ctx, 0, ret);
    answers[0] = kd->pipe.crtc.funcs->set_config(&set, &ctx);
    answers[1] = drm_atomic_helper_disable_all(drm, &ctx);
    DRM_MODESET_LOCK_ALL_END(drm, ctx, ret);
    return ret;
}
