/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 4: the SVGA II 3D owner on the complete upstream stack;
 * vmwgfx_owner.h has the event map. No register programming lives here:
 * the device is programmed by the vmwgfx module (vmwgfx/, Linux 6.1.100)
 * and the X.Org DDX (ddx.c); this file only sequences who owns it. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "../render3d.h"
#include "../linuxdrm/adapter.h"
#include "../linuxdrm/kernel.h"
#include "../drm/drm.h"   /* round 26: drm_frame_conversion */
#include "vmwgfx_owner.h"

static struct {
    struct vmsvga_gallium_host host;
    struct vmw_port_caps caps;
    int preflight;
    bool configured, selected, lost, live;
    struct render3d_service *service;
    struct vmw_port *port, *retained;   /* retained: a destroy the layer refused (quarantined) */
    struct linuxdrm_ciuki_owner owner;
    bool registered;
    int last_error;
    const char *reason;
    uint32_t attaches, creates, create_failures, destroys, presents, present_failures, layouts;
    uint32_t window_presents;   /* fx-gpuhist round 24 */
} g = { .preflight = -ENODEV, .reason = "unconfigured" };

static const struct render3d_backend *backend(void);

static void lose(const char *why)
{
    if (!g.lost) {
        g.lost = true;
        g.reason = why;
        klog("[vmwaresvga] vmwgfx owner lost reason=%s error=%d live=%u", why, g.last_error, (unsigned)g.live);
    }
    g.selected = false;
    if (g.service && !g.service->quarantined) render3d_device_lost(g.service);
    if (g.host.lost) g.host.lost(g.host.ctx, why);
}

/* ---- the module around the DDX lend/reclaim -------------------------------- */
static int module_begin(void)
{
    int e = linuxdrm_kernel_init();
    if (e) { g.reason = "layer_init"; return e; }
    struct vmw_port_config cfg = g.host.cfg;
    e = g.host.begin ? g.host.begin(g.host.ctx, &cfg) : -ENODEV;
    if (e) { g.reason = "lend_refused"; return e; }
    g.live = true;
    e = vmw_port_create(&g.host.io, &cfg, &g.port);
    if (!e) {
        g.owner.device = vmw_port_device(g.port);
        if (!g.owner.device) e = -EIO;   /* unreachable: a created port is bound */
        else { g.creates++; g.reason = "bound"; return 0; }
    }
    g.create_failures++;
    g.last_error = e;
    g.port = NULL;
    if (e == -EIO) {
        /* A BUG during the module's probe: the layer quarantined and kept
         * the device; the FIFO is in an unknown state. */
        lose("vmwgfx_probe_lost");
        return e;
    }
    /* A bounded refusal: vmw_port_create restored ENABLE, CONFIG_DONE and
     * TRACES, the DDX takes the FIFO back; 3D stays off for this start. */
    g.selected = false;
    g.reason = "create_refused";
    int r = g.host.end ? g.host.end(g.host.ctx) : 0;
    g.live = false;
    if (r) { g.last_error = r; lose("reclaim_failed"); }
    klog("[vmwaresvga] vmwgfx create refused error=%d reclaim=%d", e, r);
    return e;
}

static void module_end(void)
{
    if (!g.port) return;
    struct vmw_port *port = g.port;
    g.owner.device = NULL;
    int e = vmw_port_destroy(port);
    if (e == -EBUSY) {
        /* A file of the module is still open: unreachable after the
         * client's close; the module keeps the device. */
        g.owner.device = vmw_port_device(port);
        g.last_error = e;
        lose("destroy_busy");
        return;
    }
    g.port = NULL;
    if (e) {
        /* Quarantined (doc section 6): everything the module allocated stays
         * with the layer and the device may still be running its commands. */
        g.retained = port;
        g.last_error = e;
        lose("vmwgfx_lost");
        return;
    }
    g.destroys++;
    int r = g.host.end ? g.host.end(g.host.ctx) : 0;
    g.live = false;
    if (r) { g.last_error = r; lose("reclaim_failed"); }
    else g.reason = "unbound";
}

/* ---- the adapter's owner hooks ------------------------------------------------ */
/* The client's ciuki_drm_info for QUERY/OPEN: a buffer-object family
 * (sdk/mesa/device.c bo_device_open): the client's size and bits, no heap,
 * texture, AGP or aperture (the GEM objects live in the module). */
static int layout(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                  struct ciuki_drm_info *info)
{
    (void)ctx;
    if (!g.selected || g.lost || s->generation != g.host.generation) return -ENODEV;
    if (!a->width || !a->height || a->width > g.host.width || a->height > g.host.height ||
        a->width > 2048 || a->height > 2048) return -EINVAL;
    /* The module presents only the mode's pixel size (vmw_port_present). */
    if ((a->format != 32 && a->format != 16) || a->format != g.host.bpp ||
        (a->levels != 0 && a->levels != 16 && a->levels != 24)) return -EOPNOTSUPP;
    *info = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = VMSVGA_GALLIUM_FAMILY,
                                     .chipset = g.host.cfg.pci_device, .generation = s->generation,
                                     .width = a->width, .height = a->height, .color_bits = a->format,
                                     .depth_bits = a->levels };
    g.layouts++;
    return 0;
}

/* fx-gpuhist round 26 (lead decision 2): a frame whose 16-bit layout is not the screen's is converted by the CPU
 * instead of blitted by the device: the object idle for a CPU read (vmw_port_frame_prep), its kernel view read once
 * and the screen written once (linuxdrm_ciuki_convert_frame -> drm_convert_copy, into the screen the kernel names:
 * the screen is never read), then SVGA_CMD_UPDATE for the written rectangles (vmw_port_update). The residual cost is
 * the CPU's pass over the frame (guest memory here: no VRAM read-back). */
static int convert_frame(struct linuxdrm_file *file, struct drm_gem_object *frame, const struct ciuki_drm_present *record,
                         const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count, unsigned mode)
{
    const struct vmw_port_present plane = { .handle = record->handle, .offset = record->offset,
                                            .pitch = record->pitch, .width = record->width,
                                            .height = record->height, .cpp = record->cpp };
    int e = vmw_port_frame_prep(file, frame, &plane);
    if (!e) e = linuxdrm_ciuki_convert_frame(file, frame, record, fb, rect, count, mode);
    if (!e) {
        struct vmw_port_rect r[VMW_PORT_PRESENT_RECTS];
        for (unsigned i = 0; i < count; i++)
            r[i] = (struct vmw_port_rect){ rect[i][0], rect[i][1], (int32_t)rect[i][2], (int32_t)rect[i][3],
                                           rect[i][4], rect[i][5] };
        e = vmw_port_update(g.port, r, count);
    }
    if (e) {
        g.present_failures++;
        if (e == -EIO || e == -ETIMEDOUT) { g.last_error = e; lose("present_lost"); }
    }
    return e;
}

/* CIUKI_DRM_IOCTL_PRESENT: the client's frame on its lease, origin (0,0) of
 * the leased scanout (a full-screen lease; a window drawable's client goes
 * to present_window_bo below). */
static int present_bo(void *ctx, struct linuxdrm_file *file, const struct ciuki_drm_present *record,
                      const struct ciuki_drm_info *lease)
{
    (void)ctx;
    if (!g.port || g.lost) return -ENODEV;
    if (!record->width || !record->height || record->width > lease->width || record->height > lease->height)
        return -EINVAL;
    /* fx-gpuhist round 26: with the 2D owner's screen (host.screen), a frame of the other 16-bit layout is converted
     * into it; without the hook the owner has no screen to write and the device's blit runs as before (report gap). */
    const struct fb_device *scr = g.host.screen ? g.host.screen(g.host.ctx) : NULL;
    unsigned mode = scr && record->cpp == 2 ? drm_frame_conversion(scr, false) : 0;
    if (mode) {
        if (scr->width != g.host.width || scr->height != g.host.height || scr->bpp != g.host.bpp) return -EACCES;
        const uint32_t whole[1][6] = { { 0, 0, 0, 0, record->width, record->height } };
        int ce = convert_frame(file, NULL, record, scr, whole, 1, mode);
        if (!ce) g.presents++;
        return ce;
    }
    const struct vmw_port_present pr = { .handle = record->handle, .offset = record->offset,
                                         .pitch = record->pitch, .width = record->width,
                                         .height = record->height, .cpp = record->cpp, .dst_x = 0, .dst_y = 0 };
    int e = vmw_port_present(file, &pr);
    if (!e) g.presents++;
    else {
        g.present_failures++;
        if (e == -EIO || e == -ETIMEDOUT) { g.last_error = e; lose("present_lost"); }
    }
    return e;
}

/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (adapter.h present_window_bo; round 25: `frame`, the
 * object the adapter holds, never the record's handle): the object it recorded,
 * copied by the device into the window's visible boxes, one
 * BLIT_GMRFB_TO_SCREEN per box after one DEFINE_GMRFB (vmw_port_present_rects,
 * the clips of upstream vmw_kms_sou_do_bo_dirty), waited for before the
 * return. No box: nothing to copy, the device has nothing of this request
 * in flight (every present waits for its fence). */
static int present_window_bo(void *ctx, struct linuxdrm_file *file, struct drm_gem_object *frame,
                             const struct ciuki_drm_present *record, const struct ciuki_drm_info *lease,
                             const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count)
{
    (void)ctx;
    if (!g.port || g.lost) return -ENODEV;
    if (!fb || record->cpp * 8u != g.host.bpp || fb->bpp != g.host.bpp || fb->width != g.host.width ||
        fb->height != g.host.height) return -EACCES;
    if (!frame || record->width > lease->width || record->height > lease->height || count > VMW_PORT_PRESENT_RECTS)
        return -EINVAL;
    if (!count) return 0;
    struct vmw_port_rect r[VMW_PORT_PRESENT_RECTS];
    for (unsigned i = 0; i < count; i++)
        r[i] = (struct vmw_port_rect){ rect[i][0], rect[i][1], (int32_t)rect[i][2], (int32_t)rect[i][3],
                                       rect[i][4], rect[i][5] };
    const struct vmw_port_present plane = { .handle = record->handle, .offset = record->offset,
                                            .pitch = record->pitch, .width = record->width,
                                            .height = record->height, .cpp = record->cpp };
    int e = vmw_port_present_rects(file, frame, &plane, r, count);
    if (!e) g.window_presents++;
    else {
        g.present_failures++;
        if (e == -EIO || e == -ETIMEDOUT) { g.last_error = e; lose("present_lost"); }
    }
    return e;
}

/* The window's frame (adapter.h present_window_convert): convert_frame into the screen the kernel names. */
static int present_window_convert(void *ctx, struct linuxdrm_file *file, struct drm_gem_object *frame,
                                  const struct ciuki_drm_present *record, const struct ciuki_drm_info *lease,
                                  const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count,
                                  unsigned mode)
{
    (void)ctx;
    if (!g.port || g.lost) return -ENODEV;
    if (!fb || record->cpp * 8u != g.host.bpp || fb->bpp != g.host.bpp || fb->width != g.host.width ||
        fb->height != g.host.height) return -EACCES;
    if (!frame || record->width > lease->width || record->height > lease->height || count > VMW_PORT_PRESENT_RECTS ||
        mode != drm_frame_conversion(fb, false))
        return -EINVAL;
    if (!count) return 0;
    int e = convert_frame(file, frame, record, fb, rect, count, mode);
    if (!e) g.window_presents++;
    return e;
}

/* ---- render3d backend ---------------------------------------------------------- */
static bool qualified(void *dev, uint32_t generation)
{
    (void)dev;
    return g.selected && !g.lost && generation == g.host.generation;
}
static int no_layout(void *dev, struct render3d_resource *r) { (void)dev; (void)r; return -EOPNOTSUPP; }
static int no_validate(void *dev, const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS])
{ (void)dev; (void)q; (void)r; return -EOPNOTSUPP; }
static int unavailable(void *dev) { (void)dev; return -EOPNOTSUPP; }
static void leave(void *dev) { (void)dev; }
static int no_execute(void *dev, const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS])
{ (void)dev; (void)q; (void)r; return -EOPNOTSUPP; }
/* render3d_device_lost: the service is quarantined for the boot. */
static void quarantine(void *dev)
{
    (void)dev;
    g.selected = false;
}
static void caps(void *dev, struct ciuki_r3d_caps *out) { (void)dev; *out = (struct ciuki_r3d_caps){0}; }

/* The service: buffers are the module's GEM objects, so the native render3d
 * contexts are software (no heap); the DRM wire is the adapter's. */
static int attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    if (!qualified(NULL, generation)) return -ENODEV;
    if (g.service) return -EBUSY;
    render3d_init(s, host, generation, backend(), &g, (struct render3d_extent){0, 0});
    g.owner = (struct linuxdrm_ciuki_owner){ .service = s, .device = NULL, .ctx = &g, .layout = layout,
                                             .present_bo = present_bo, .present_window_bo = present_window_bo,
                                             .present_window_convert = present_window_convert };
    /* fx-gpuplat round 5: the clients' MAP/UNMAP of the module's buffer
     * objects (vmw_screen_ioctl.c os_mmap on the DRM descriptor) as device
     * areas of the calling process (kernel.c, lead decision D2). */
    linuxdrm_kernel_owner_hooks(&g.owner);
    int e = linuxdrm_ciuki_register(&g.owner);
    if (e) { s->backend = NULL; s->admission = false; return e; }
    g.registered = true;
    g.service = s;
    g.attaches++;
    return 0;
}

static void detach(struct render3d_service *s, void *dev)
{
    (void)dev;
    if (g.service != s || g.port) return;
    if (g.registered) linuxdrm_ciuki_unregister(&g.owner);
    g.registered = false;
    g.service = NULL;
}

/* drm.c: before the first client's open, and after its close. */
static int reserve(void *dev)
{
    (void)dev;
    if (!g.selected || g.lost) return -ENODEV;
    if (g.port) return -EBUSY;
    return module_begin();
}
static void unreserve(void *dev)
{
    (void)dev;
    module_end();
}

static const struct render3d_backend gallium_backend = {
    .drm = &linuxdrm_ciuki_driver, .features = 0, .qualified = qualified, .layout = no_layout,
    .validate = no_validate, .enter = unavailable, .leave = leave, .execute = no_execute, .idle = unavailable,
    .quarantine = quarantine, .attach = attach, .detach = detach, .query_caps = caps,
    .reserve = reserve, .unreserve = unreserve,
};
static const struct render3d_backend *backend(void) { return &gallium_backend; }
const struct render3d_backend *vmsvga_gallium_backend(void) { return backend(); }

/* ---- the 2D owner's side ------------------------------------------------------- */
void vmsvga_gallium_configure(const struct vmsvga_gallium_host *host, int preflight, const struct vmw_port_caps *c)
{
    if (!host) return;
    if (g.live || g.service) return;   /* a start without the previous stop: keep the running record */
    g.host = *host;
    g.preflight = preflight;
    g.caps = c ? *c : (struct vmw_port_caps){0};
    g.configured = true;
    g.selected = !g.lost && !preflight && g.caps.svga3d && host->generation && host->begin && host->end &&
                 host->io.port_read && host->io.port_write;
    g.reason = g.lost ? g.reason : g.selected ? "selected" : g.caps.refusal ? g.caps.refusal : "not_selected";
}

void vmsvga_gallium_forget(void)
{
    if (g.live || g.service) return;
    g.configured = false;
    g.selected = false;
}

bool vmsvga_gallium_selected(void) { return g.configured && g.selected && !g.lost; }
bool vmsvga_gallium_live(void) { return g.live; }

int vmsvga_gallium_stop(void)
{
    if (g.service) {
        int e = render3d_close(g.service);
        if (e && !render3d_close_retained(g.service, e)) return e;
        if (e) g.service->admission = false;
        if (!g.port) {
            /* Closed (or a quarantined service kept with nothing in flight):
             * the adapter forgets the owner. */
            if (g.registered) linuxdrm_ciuki_unregister(&g.owner);
            g.registered = false;
            g.service = NULL;
        }
    }
    return g.live ? -EIO : 0;
}

void vmsvga_gallium_get_stats(struct vmsvga_gallium_stats *out)
{
    *out = (struct vmsvga_gallium_stats){
        .configured = g.configured, .selected = vmsvga_gallium_selected(), .live = g.live, .lost = g.lost,
        .preflight = g.preflight, .last_error = g.last_error, .reason = g.reason, .refusal = g.caps.refusal,
        .attaches = g.attaches, .creates = g.creates, .create_failures = g.create_failures,
        .destroys = g.destroys, .presents = g.presents, .present_failures = g.present_failures,
        .layouts = g.layouts, .window_presents = g.window_presents };
}
