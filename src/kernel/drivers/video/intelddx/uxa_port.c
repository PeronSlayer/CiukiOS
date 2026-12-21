/* xf86-video-intel 2.21.15's own Probe, PreInit, ScreenInit, VT and
 * CloseScreen callbacks and its UXA acceleration hooks on the one native
 * server, over the Linux i915 module's primary file (fx-intelops round 4;
 * docs/design/intel-ddx-port.md "Round 4"). CiukiOS glue only: the order
 * of the calls is the X server's (xf86Init.c InitOutput, dix/main.c,
 * xf86Events.c VT switch), the drawing is UXA's own driver record
 * (uxa.h uxa_driver_t, filled by intel_uxa.c intel_uxa_init).
 * SPDX-License-Identifier: MIT */
#include "intel.h"
#include "uxa.h"
#include "uxa-priv.h"
#include "xddx_drm.h"
#include "dri2.h"
#include "xddx_dri2.h"
#include "xddx_events.h"
#include "xddx_glx_dri.h"
#include "xddx_legacy.h"
#include "xddx_objects.h"
#include "resource.h"
#include "uxa_port.h"
/* config.h maps open() for the upstream units (the server has no file
 * namespace); the glue opens nothing and reads the screen's `open` flag. */
#undef open

DriverPtr intel_uxa_driver(void);      /* ciuki/uxa/native_module.c */

/* The layouts the KMS driver takes (I830PreInit: depth 15/16/24; the screen
 * is the virtual size its RandR configuration chooses within
 * intel_mode_pre_init's size range, the module's mode_config limits). */
static int valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned ram)
{
    (void)device; (void)ram;
    if (!l || !m || (l->bpp != 16 && l->bpp != 32) ||
        (l->depth != 15 && l->depth != 16 && l->depth != 24) ||
        (l->bpp == 32) != (l->depth == 24) || m->width < 320 || m->height < 200 ||
        m->width > 8192 || m->height > 8192 || l->pitch_pixels < m->width || l->pitch_pixels > 8192)
        return -22;
    return 0; /* the KMS outputs and I830ValidMode choose the timing */
}
static int last_row(ScrnInfoPtr s) { return s->virtualY - 1; }
static bool individual_modes(void) { return true; }
static struct xddx_screen *active(struct xddx *p)
{
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    return s && p->state == XDDX_ACTIVE && s->open && s->scrn && s->scrn->vtSema ? s : NULL;
}
/* A screen may close while it is away from its VT (a new screen generation
 * at the console's new size, EnterVT's xddx_enter): I830CloseScreen leaves
 * the VT only if it holds it (intel_driver.c 1189-1191) and otherwise
 * releases only its own DRM objects (the front's framebuffer with
 * drmModeRmFB, which needs no master, and its BOs), as Xorg's server reset
 * does while switched away. */
static bool release_ready(ScrnInfoPtr scrn)
{
    struct xddx *p = xddx_current;
    if (!p || xddx_dri2_busy(scrn->pScreen)) return false;
    /* A fault latched by the native execution scope keeps the binding
     * quarantined: never free BOs a stopped ring may still name. */
    return !p->fault && !p->engine_timeouts;
}
static int abort_start(ScrnInfoPtr scrn)
{
    /* I830ScreenInit forces vtSema before its EnterVT; a failed start still
     * holding master gives it up as LeaveVT does. */
    if (scrn->vtSema && scrn->LeaveVT) scrn->LeaveVT(scrn->scrnIndex, 0);
    scrn->vtSema = FALSE;
    return xddx_current->fault ? -5 : 0;
}
/* I830FreeScreen releases what PreInit created (the mode records, the
 * primary file, the BO manager). PreInit's own failure path
 * (PreInitCleanup) frees the private without them; the server then calls
 * this with no private left, and the primary file is closed by the
 * server's generation teardown (xddx_drm_fini). */
static void dispose(ScrnInfoPtr scrn)
{
    xddx_events_release((unsigned long)scrn->scrnIndex + 1);
    struct xddx_screen *s = xddx_screen(scrn);
    if (s) s->drm_master_fd = 0;
    if (scrn->FreeScreen) scrn->FreeScreen(scrn->scrnIndex, 0);
}
static void generation_end(ScrnInfoPtr scrn, bool failed)
{
    xddx_events_release((unsigned long)scrn->scrnIndex + 1);
    if (!failed) return;
    /* A ScreenInit that failed after installing I830CloseScreen closes
     * through it, as the server's CloseScreen would; before that point the
     * driver installed nothing the server did not already release. */
    intel_screen_private *intel = intel_get_screen_private(scrn);
    ScreenPtr screen = scrn->pScreen;
    if (intel && !((uintptr_t)intel & 1) && intel->CloseScreen && screen && screen->CloseScreen &&
        screen->CloseScreen != intel->CloseScreen)
        screen->CloseScreen(scrn->scrnIndex, screen);
}
static bool halt(void) { return true; }
/* One ScrnInfoRec and one DRM device per server, as Xorg (intel_device.c
 * keeps the fd in the entity's private; I830FreeScreen closes it through
 * intel_close_drm_master): a new depth or size is a server restart. */
static bool single_configuration(void) { return true; }
/* UXA is a Render acceleration architecture: I830ScreenInit's
 * fbPictureInit must create the screen's PictureScreenRec (its default
 * formats) before uxa_driver_init wraps Composite, Glyphs and Trapezoids,
 * and CreateScreenResources' uxa_glyphs_init builds the a8 and a8r8g8b8
 * glyph caches on those formats (uxa-glyphs.c uxa_realize_glyph_caches). */
static bool render(void) { return true; }
/* fb's own GC, span and image layer (fbSetupScreen 106-134), linked in
 * this composition with the xorg-server 1.7.7 fb/mi units: the server's
 * fbScreenInit installs it only through this hook, because the kernel
 * may not name module symbols (KM14). */
static const struct xddx_fb_layer fb_layer = {
    .create_gc = fbCreateGC, .get_spans = fbGetSpans, .get_image = fbGetImage,
    .change_window_attributes = fbChangeWindowAttributes
};
static const struct xddx_hooks hooks = {
    .individual_modes = individual_modes, .screen_dispose = dispose,
    .release_ready = release_ready, .driver_halt_on_fault = halt, .single_configuration = single_configuration,
    .driver_timeout_proof = halt, .driver_abort_start = abort_start, .driver_render = render,
    .fb_layer = &fb_layer
};
static struct xddx_driver driver = {
    .mode_valid = valid, .last_row = last_row, .generation_end = generation_end, .hooks = &hooks
};

const char *intel_uxa_fault(const struct xddx *p) { return xddx_fault(p); }

static int open_port(const struct xddx_pci *pci, const struct xddx_services *services, struct xddx **out)
{
    if (!services || !services->drm) return -95;
    if (!driver.driver) driver.driver = intel_uxa_driver();
    /* The Xorg default configuration (no xorg.conf Device section):
     * AccelMethod is the configure default, UXA (intel_module.c
     * get_accel_method); options stay the driver's defaults. */
    return xddx_open(&driver, pci, services, NULL, 0, out);
}

static intel_screen_private *intel_of(struct xddx_screen *s)
{
    intel_screen_private *intel = s ? intel_get_screen_private(s->scrn) : NULL;
    return intel && !((uintptr_t)intel & 1) ? intel : NULL;
}

int intel_uxa_surface(struct xddx *p, struct intel_uxa_surface *out)
{
    struct xddx_screen *s = active(p);
    intel_screen_private *intel = intel_of(s);
    if (!out) return -22;
    if (!intel || p->fault) return -5;
    PixmapPtr pixmap = s->screen.GetScreenPixmap(&s->screen);
    drm_intel_bo *bo = pixmap ? intel_get_pixmap_bo(pixmap) : NULL;
    /* The screen pixmap is the front BO (intel_uxa_create_screen_resources);
     * any other backing (a shadow, glamor) is not a scanout description. */
    if (!bo || bo != intel->front_buffer || intel->shadow_present) return -95;
    uint32_t tiling = 0, swizzle = 0;
    if (drm_intel_bo_get_tiling(bo, &tiling, &swizzle)) return -5;
    if (tiling != (uint32_t)intel->front_tiling) return -5;
    *out = (struct intel_uxa_surface){.handle = bo->handle, .width = (uint32_t)pixmap->drawable.width,
        .height = (uint32_t)pixmap->drawable.height, .pitch = (uint32_t)intel->front_pitch,
        .bpp = (uint32_t)pixmap->drawable.bitsPerPixel, .depth = (uint32_t)pixmap->drawable.depth,
        .tiling = tiling, .bytes = bo->size};
    return 0;
}

/* The checks every CiukiOS 2D entry makes before the driver's hooks: the
 * server and its screen are this port's, the VT is held, the rectangle is
 * inside the screen pixmap and UXA has not fallen back for the boot. */
static PixmapPtr target(struct xddx *p, int x, int y, int w, int h, int *error)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) { *error = -16; return NULL; }
    struct xddx_screen *s = active(p);
    intel_screen_private *intel = intel_of(s);
    if (!intel) { *error = -22; return NULL; }
    if (p->fault) { *error = -5; return NULL; }
    uxa_screen_t *uxa = uxa_get_screen(&s->screen);
    if (!intel->uxa_driver || !uxa || uxa->force_fallback || intel->force_fallback) { *error = -95; return NULL; }
    PixmapPtr pixmap = s->screen.GetScreenPixmap(&s->screen);
    if (!pixmap || w <= 0 || h <= 0 || x < 0 || y < 0 || x > pixmap->drawable.width - w ||
        y > pixmap->drawable.height - h) { *error = -22; return NULL; }
    return pixmap;
}
/* UXA's batch is submitted at the end of every CiukiOS primitive, as the
 * server's flush callback (intel_flush_callback) does before a reply. A
 * failed submission latches UXA's fallback (intel_batch_submit 263-281):
 * nothing of this primitive ran, so the caller draws it on the CPU. */
static int submit(ScrnInfoPtr scrn, intel_screen_private *intel)
{
    intel_batch_submit(scrn);
    return intel->force_fallback ? -95 : xddx_current->fault ? -5 : 0;
}
int intel_uxa_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel)
{
    int e = 0;
    PixmapPtr pixmap = target(p, x, y, w, h, &e);
    if (!pixmap) return e;
    ScrnInfoPtr scrn = p->current->scrn;
    intel_screen_private *intel = intel_of(p->current);
    uxa_driver_t *u = intel->uxa_driver;
    if ((u->check_solid && !u->check_solid(&pixmap->drawable, GXcopy, FB_ALLONES)) ||
        !u->prepare_solid(pixmap, GXcopy, FB_ALLONES, pixel))
        return p->fault ? -5 : -95;
    u->solid(pixmap, x, y, x + w, y + h);
    u->done_solid(pixmap);
    return submit(scrn, intel);
}
int intel_uxa_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h)
{
    int e = 0;
    PixmapPtr pixmap = target(p, dx, dy, w, h, &e);
    if (!pixmap || !target(p, sx, sy, w, h, &e)) return e;
    ScrnInfoPtr scrn = p->current->scrn;
    intel_screen_private *intel = intel_of(p->current);
    uxa_driver_t *u = intel->uxa_driver;
    /* uxa-accel.c uxa_copy_n_to_n: the directions of an overlapping copy
     * within one pixmap. */
    int xdir = sx < dx ? -1 : 1, ydir = sy < dy ? -1 : 1;
    if ((u->check_copy && !u->check_copy(pixmap, pixmap, GXcopy, FB_ALLONES)) ||
        !u->prepare_copy(pixmap, pixmap, xdir, ydir, GXcopy, FB_ALLONES))
        return p->fault ? -5 : -95;
    u->copy(pixmap, sx, sy, dx, dy, w, h);
    u->done_copy(pixmap);
    return submit(scrn, intel);
}
int intel_uxa_sync(struct xddx *p)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) return -16;
    struct xddx_screen *s = active(p);
    intel_screen_private *intel = intel_of(s);
    if (!intel) return -22;
    if (p->fault) return -5;
    intel_batch_submit(s->scrn);
    /* libdrm-intel drm_intel_gem_bo_wait_rendering: SET_DOMAIN(GTT, GTT)
     * of the front, the CPU's aperture view the display owner draws
     * through (the same wait upstream's CPU access takes,
     * intel_uxa_prepare_access through drm_intel_gem_bo_map_gtt). */
    if (intel->front_buffer) drm_intel_bo_wait_rendering(intel->front_buffer);
    return p->fault ? -5 : 0;
}

int intel_uxa_start(const struct xddx_pci *pci, const struct xddx_services *services,
                    const struct xddx_layout *layout, const struct xddx_mode *mode,
                    struct xddx **out, struct intel_uxa_surface *surface)
{
    if (!out || !surface) return -22;
    *out = NULL;
    int e = open_port(pci, services, out);
    if (!e) e = intel_uxa_enter(*out, layout, mode);
    if (!e) e = intel_uxa_surface(*out, surface);
    return e;
}
int intel_uxa_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (!p || p->fault || p->engine_timeouts) return -5;
    int e = xddx_enter(p, l, m);
    if (!e && (!p->current || !intel_of(p->current) || !intel_of(p->current)->uxa_driver)) {
        p->fault = "intel_uxa_unaccelerated_screen";
        return -95;
    }
    return e;
}
/* fx-intelops round 4 (items 1b and 2): a GL client's frame onto the
 * screen as the X server copies a DRI2 window's back buffer on
 * DRI2SwapBuffers: I830DRI2CopyRegion (intel_dri.c 427-545, the scan-line
 * wait of the covering CRTC, then CopyArea through UXA on a scratch GC
 * clipped to the window) with the window a WindowRec at (x, y) whose
 * clipList is the visible boxes (xddx_dri2_window_copy). The BackLeft
 * buffer is the client's object by its flink name (the name DRI2 gives a
 * client for a buffer, here in the other direction): a pixmap on that BO as
 * intel_dri.c builds a back pixmap for a BO (intel_glamor_create_back_pixmap
 * 796-818 without glamor: CreatePixmap 0x0, ModifyPixmapHeader with the
 * pitch, intel_set_pixmap_bo) and the driver's private record of a DRI2
 * buffer. The copy is submitted (CopyRegion ends in intel_batch_submit)
 * and awaited on the front, as intel_uxa_fill and intel_uxa_copy are. */
typedef struct {                /* intel_dri.c 71-74 I830DRI2BufferPrivateRec */
    int refcnt;
    PixmapPtr pixmap;
} uxa_dri2_private;
static int dri2_errno(int error)
{
    return error == Success ? 0 : error == BadValue ? -22 : error == BadAccess ? -16 : error == BadAlloc ? -12 : -5;
}
_Static_assert(sizeof(struct intel_uxa_box) == sizeof(BoxRec) &&
               __builtin_offsetof(struct intel_uxa_box, y2) == __builtin_offsetof(BoxRec, y2), "BoxRec layout");
int intel_uxa_present(struct xddx *p, uint32_t name, uint32_t pitch, uint32_t width, uint32_t height,
                      int x, int y, const struct intel_uxa_box *rects, unsigned count)
{
    const BoxRec *boxes = (const BoxRec *)rects;
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) return -16;
    struct xddx_screen *s = active(p);
    intel_screen_private *intel = intel_of(s);
    if (!intel) return -22;
    if (p->fault) return -5;
    ScreenPtr screen = &s->screen;
    PixmapPtr front = screen->GetScreenPixmap(screen);
    unsigned cpp = front ? (unsigned)front->drawable.bitsPerPixel / 8u : 0;
    if (!name || !cpp || !width || !height || width > 32767 || height > 32767 || pitch > 0x7fff ||
        (uint64_t)width * cpp > pitch || !boxes || !count) return -22;
    drm_intel_bo *bo = drm_intel_bo_gem_create_from_name(intel->bufmgr, "ciuki dri2 back", name);
    if (!bo) return p->fault ? -5 : -2;
    if (bo->size < (uint64_t)pitch * (height - 1u) + (uint64_t)width * cpp) {
        drm_intel_bo_unreference(bo);
        return -22;
    }
    PixmapPtr pixmap = screen->CreatePixmap(screen, 0, 0, front->drawable.depth, 0);
    if (!pixmap) {
        drm_intel_bo_unreference(bo);
        return p->fault ? -5 : -12;
    }
    screen->ModifyPixmapHeader(pixmap, (int)width, (int)height, 0, 0, (int)pitch, NULL);
    intel_set_pixmap_bo(pixmap, bo);
    uxa_dri2_private private = {.refcnt = 1, .pixmap = pixmap};
    DRI2BufferRec back = {.attachment = DRI2BufferBackLeft, .name = name, .pitch = pitch, .cpp = cpp,
                          .driverPrivate = &private};
    int e = dri2_errno(xddx_dri2_window_copy(screen, &back, x, y, width, height, boxes, count));
    screen->DestroyPixmap(pixmap);
    drm_intel_bo_unreference(bo);
    if (!e && intel->front_buffer) drm_intel_bo_wait_rendering(intel->front_buffer);
    return p->fault ? -5 : e;
}
int intel_uxa_leave(struct xddx *p) { return xddx_leave(p); }
/* The provider's file of the driver's primary DRM fd (intel->drmSubFD,
 * opened by intel_open_drm_master through the server's drmOpen): the
 * display owner names the front BO by its handle on that file. */
void *intel_uxa_drm_file(struct xddx *p)
{
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    intel_screen_private *intel = intel_of(s);
    return intel && intel->drmSubFD >= 0 ? xddx_drm_file_of(intel->drmSubFD) : NULL;
}
int intel_uxa_destroy(struct xddx *p) { return xddx_destroy(p); }
int intel_uxa_destroy_ready(struct xddx *p)
{
    if (!p) return 0;
    if (p != xddx_current) return -22;
    if (p->framebuffer_owner || p->scanout_owner || p->mapping_callbacks || p->event_dispatch ||
        xddx_resources_busy() || xddx_legacy_busy() || xddx_extensions_busy()) return -16;
    struct xddx_screen *s = p->current;
    if (s && (xddx_glx_screen_busy(&s->screen) || xddx_dri2_busy(&s->screen) ||
        xddx_exa_access_active(&s->screen) || !release_ready(s->scrn))) return -16;
    return 0;
}

int intel_uxa_retire(struct xddx *p)
{
    if (!p || p != xddx_current || p->event_dispatch) return -16;
    if (p->current && xddx_dri2_busy(&p->current->screen)) return -16;
    /* The owner has retired the last accepted tail with the original DRM
     * module. CloseScreen's intel_batch_teardown drops the unpublished CPU
     * batch; an AWAY generation skips server.c's pre-close quiesce/submit.
     * vtSema remains set so original I830CloseScreen drops DRM master.
     * fx-intelops round 10 (review r3 finding 8): a retry of the
     * post-CloseScreen cleanup (no current screen) runs under the same
     * retirement proof, so the latched fault is cleared around it too (else
     * xddx_close's result() answers -EIO and the retry abandons). */
    const char *fault = p->fault;
    unsigned timeouts = p->engine_timeouts;
    enum xddx_state previous = p->state;
    p->fault = NULL; p->engine_timeouts = 0;
    if (p->current) p->state = XDDX_AWAY;
    int e = xddx_destroy(p);
    if (e) {
        p->state = previous;
        if (!p->fault) p->fault = fault;
        p->engine_timeouts += timeouts;
    }
    return e;
}
