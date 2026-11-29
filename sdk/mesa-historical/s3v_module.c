/* SPDX-License-Identifier: MIT
 * CiukiOS (fx-gpuhist round 20): the cm_* boundary (sdk/mesa/ciuki_mesa.h, device.h) of the ViRGE 3D GL module,
 * ciukigl-s3v.dll: the original Mesa 6.5.3 s3v DRI driver (s3v_gl.c is its X-less DRI loader, s3v_session.c its
 * DRM client library) behind opengl32's module selection, the way the Riva 128's ciukigl-riva128.dll and the
 * Gallium families' modules stand behind it (sdk/win32/opengl32/module.c; Microsoft, "Loading an OpenGL
 * Installable Client Driver"). The module serves the display's DRM family 20 (the kernel's private ViRGE 3D
 * session, src/kernel/drivers/video/s3virge/s3v_3d_drm.c): opengl32's classic adapter refuses that family, the
 * kernel's OPEN reply names family 20, gl_module_dll(20) names this DLL and the OPEN is repeated through
 * cm_device_open below.
 *
 *   device  = one DRM session (a leased full screen, or a window drawable's windowed session) plus the DRI screen
 *             of the original driver. One per process: the client library is a singleton.
 *   context = the original driver's DRI context on that screen (one per device: the two DMA staging buffers of the
 *             kernel file belong to it), RGB 5:5:5 colour, 16 bit depth or none, no alpha, no stencil.
 *   swap    = decision 6 of round 19: Mesa 6.5.3's s3vSwapBuffers is a 2D BitBLT through the DMA stream that
 *             ignores the cliprects (an upstream FIXME), which the kernel's 3D grammar refuses; the swap is the
 *             kernel's own verified BitBLT (CONTROL SWAP on a leased screen; PRESENT_WINDOW, per visible box of
 *             the window, for a windowed session). A CiukiOS addition in the module, not a change to upstream.
 * Capability contexts (cm_device_probe, WineD3D's caps probing) get a context of the same driver on a client
 * library whose transport accepts no stream, as sdk/mesa/device.c does for its probe devices. */
#include <stdlib.h>
#include <string.h>
#ifdef CIUKI_MESA_PE
/* the msvcrt prelude's <fcntl.h> (target_pe.h) and the kernel ABI header both define the O_* flags */
#undef O_ACCMODE
#undef O_APPEND
#undef O_CREAT
#undef O_EXCL
#undef O_RDONLY
#undef O_RDWR
#undef O_TRUNC
#undef O_WRONLY
#endif
#include "device.h"
#include "s3v_wire.h"
#include "s3v_session.h"
#include "s3v_gl.h"

#define E_NOMEM (-12)
#define E_ACCES (-13)
#define E_BUSY (-16)
#define E_NODEV (-19)
#define E_INVAL (-22)
#define E_OPNOTSUPP (-95)

struct cm_device {
    struct cm_device *next;
    struct ciuki_w32_render3d_args request;
    struct gpuhist_s3v_layout layout;
    int probe, begun, windowed, error;
    unsigned rebinds;
    unsigned long long replayed;
    int follow_error;
    unsigned refused_token, refused_generation;
};
struct cm_context {
    struct cm_device *device;
    struct gpuhist_s3v_ctx *driver;
    int read_only, double_buffer;
};
static struct cm_device *devices;

static struct cm_device *known(const struct cm_device *d)
{
    struct cm_device *x;
    for (x = devices; x; x = x->next)
        if (x == d) return x;
    return NULL;
}
static int session_taken(void)
{
    struct cm_device *x;
    for (x = devices; x; x = x->next)
        if (x->begun) return 1;
    return 0;
}
/* The one mode the session supports: 16 bit colour words (the screen is XRGB1555) and a 16 bit depth buffer or
 * none; the drawable is no larger than the 1600x1200 the kernel's planner accepts. */
static int acceptable(const struct ciuki_w32_render3d_args *r)
{
    return r && r->format == 16 && (r->levels == 0 || r->levels == 16) && r->width && r->height &&
           r->width <= 1600 && r->height <= 1200;
}
static void link_device(struct cm_device *d)
{
    d->next = devices;
    devices = d;
}

#ifdef CIUKI_MESA_PE
/* sdk/mesa/pe_runtime.c, compiled by sdk/mesa-historical/target.py with its two platform entries renamed: the
 * Windows 98 CRT adapters (static constructors, atexit) the shared runtime unit provides to every PE module. */
void cm_pe_runtime_initialize(void);
void cm_pe_runtime_shutdown(void);
#endif
void cm_platform_initialize(void)
{
#ifdef CIUKI_MESA_PE
    cm_pe_runtime_initialize();
#endif
}
/* Process shutdown (opengl32's gl_mesa_shutdown): whatever is still open goes back to the kernel. */
void cm_platform_shutdown(void)
{
    while (devices) cm_device_close(devices);
#ifdef CIUKI_MESA_PE
    cm_pe_runtime_shutdown();
#endif
}

struct cm_device *cm_device_open(cm_exchange call, void *opaque, const struct ciuki_w32_render3d_args *request)
{
    struct cm_device *d;
    if (!call || !acceptable(request) || session_taken()) return NULL;
    d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->request = *request;
    /* windowed 2: a plain OPEN first, repeated as the explicit windowed one when the kernel refuses it (the
     * request does not say whether its token is a lease's or a window drawable's) */
    if (gpuhist_s3v_wire_open(call, opaque, request->token, request->generation, request->width, request->height, 2,
                              &d->layout)) {
        free(d);
        return NULL;
    }
    d->windowed = gpuhist_s3v_wire_windowed();
    if (gpuhist_s3v_gl_begin(request->width, request->height)) {
        (void)gpuhist_s3v_wire_close();
        free(d);
        return NULL;
    }
    d->begun = 1;
    link_device(d);
    return d;
}

struct cm_device *cm_device_probe(cm_exchange call, void *opaque, const struct ciuki_w32_render3d_args *request)
{
    struct cm_device *d;
    int e;
    if (!call || !acceptable(request)) return NULL;
    d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->request = *request;
    d->probe = 1;
    e = gpuhist_s3v_wire_query(call, opaque, request->width, request->height, 0, &d->layout);
    if (e == E_OPNOTSUPP) {                /* a window drawable's QUERY names the windowed session */
        e = gpuhist_s3v_wire_query(call, opaque, request->width, request->height, 1, &d->layout);
        d->windowed = e == 0;
    }
    if (e) {
        free(d);
        return NULL;
    }
    link_device(d);
    return d;
}

void cm_device_close(struct cm_device *d)
{
    struct cm_device **link;
    if (!d || !known(d)) return;
    for (link = &devices; *link != d; link = &(*link)->next) {}
    *link = d->next;
    if (d->begun) {
        gpuhist_s3v_gl_end();
        (void)gpuhist_s3v_wire_close();       /* a probe's session has no kernel client: nothing is sent */
    }
    free(d);
}

static int probe_begin(struct cm_device *d)
{
    if (session_taken()) return E_BUSY;
    if (gpuhist_s3v_wire_probe(&d->layout)) return E_NOMEM;
    if (gpuhist_s3v_gl_begin(d->request.width, d->request.height)) {
        (void)gpuhist_s3v_wire_close();
        return E_NODEV;
    }
    d->begun = 1;
    return 0;
}

static struct cm_context *make_context(struct cm_device *d, struct cm_context *share, int double_buffer,
                                       unsigned depth, unsigned alpha, unsigned stencil)
{
    struct cm_context *c;
    if (!d || !known(d) || (share && share->device != d)) return NULL;
    if (d->probe && !d->begun && probe_begin(d)) return NULL;
    c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->driver = gpuhist_s3v_gl_create(double_buffer != 0, depth, alpha, stencil, share ? share->driver : NULL);
    if (!c->driver) {
        free(c);
        return NULL;
    }
    c->device = d;
    c->read_only = d->probe;
    c->double_buffer = double_buffer != 0;
    return c;
}
struct cm_context *cm_device_context(struct cm_device *d, struct cm_context *share, int double_buffer, unsigned alpha,
                                     unsigned stencil)
{
    return d ? make_context(d, share, double_buffer, d->request.levels, alpha, stencil) : NULL;
}
/* The display opengl32 hands over names the device it came from (display.opaque): the module only creates
 * contexts of its own devices. */
struct cm_context *cm_create(const struct cm_display *display, struct cm_context *share)
{
    struct cm_device *d;
    if (!display || display->driver != GPUHIST_S3V_DRIVER_ID) return NULL;
    d = known(display->opaque);
    if (!d || display->width != d->request.width || display->height != d->request.height) return NULL;
    return make_context(d, share, display->double_buffer, display->depth_bits, display->alpha_bits,
                        display->stencil_bits);
}
void cm_destroy(struct cm_context *c)
{
    if (!c) return;
    gpuhist_s3v_gl_destroy(c->driver);
    free(c);
}
int cm_make_current(struct cm_context *c)
{
    return gpuhist_s3v_gl_make_current(c ? c->driver : NULL);
}
int cm_finish(struct cm_context *c)
{
    int e;
    if (!c) return E_INVAL;
    if (c->read_only) return 0;
    e = gpuhist_s3v_gl_finish(c->driver);
    if (e) c->device->error = e;
    return e;
}
int cm_swap(struct cm_context *c)
{
    int e;
    if (!c) return E_INVAL;
    if (c->read_only) return E_ACCES;
    e = gpuhist_s3v_gl_swap(c->driver);
    if (e) c->device->error = e;
    return e;
}
/* No swap control: the ViRGE's kernel swap is a blit on the card's own queue (no interrupt, no wait). */
int cm_swap_control(struct cm_context *c) { (void)c; return 0; }
int cm_set_swap_interval(struct cm_context *c, int interval) { (void)c; (void)interval; return E_OPNOTSUPP; }
int cm_wait_swap(struct cm_context *c) { (void)c; return E_OPNOTSUPP; }
/* A leased screen's swap showed its frame (the kernel's BitBLT targets the shown plane): no PRESENT follows. A
 * window's frame is shown by PRESENT_WINDOW. */
int cm_flipped(struct cm_context *c) { return c && !c->read_only && !c->device->windowed; }
void *cm_get_proc(const char *name) { return gpuhist_s3v_gl_proc(name); }
/* Mesa 6.5.3 shares display lists and texture objects only when the context is created. */
int cm_share(struct cm_context *dst, struct cm_context *src) { (void)dst; (void)src; return 0; }
void cm_error(unsigned error) { gpuhist_s3v_gl_error(error); }
void cm_get_cost(struct cm_context *c, struct cm_cost *out)
{
    struct gpuhist_s3v_cost cost;
    gpuhist_s3v_gl_cost(c ? c->driver : NULL, &cost);
    memset(out, 0, sizeof(*out));
    out->submissions = cost.submissions;
    out->command_bytes = cost.command_bytes;
    out->draws = cost.draws;
    out->upload_bytes = cost.upload_bytes;
    out->software_spans = cost.software_spans;
    out->error = gpuhist_s3v_wire_error() != 0 || (c && gpuhist_s3v_gl_failed(c->driver) != 0);
}

/* A leased screen shows its frame in the swap (cm_flipped). */
int cm_device_present(struct cm_device *d)
{
    if (!d || !known(d)) return E_INVAL;
    return d->probe ? E_ACCES : d->windowed ? E_OPNOTSUPP : 0;
}
/* fx-gpuhist round 26: DirectDraw's Flip of a leased screen (WineD3D D3D7): the kernel's PRESENT_PLANE, BACK through the
 * kernel's own swap, FRONT the scanout itself (the request is sent for both, the kernel copies nothing for FRONT). */
int cm_device_present_plane(struct cm_device *d, unsigned plane)
{
    if (!d || !known(d) || (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK)) return E_INVAL;
    if (d->probe) return E_ACCES;
    if (d->windowed) return E_OPNOTSUPP;
    return gpuhist_s3v_wire_present_plane(plane);
}
/* The windowed swap: the kernel composes the back plane into the window's visible boxes (a BitBLT per box,
 * the boxes being the desktop's, never the client's). */
int cm_device_present_window(struct cm_device *d, unsigned plane, unsigned out[4])
{
    if (!d || !known(d) || (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK)) return E_INVAL;
    if (d->probe) return E_ACCES;
    if (!d->windowed) return E_OPNOTSUPP;
    return gpuhist_s3v_wire_present_window(plane, out);
}
int cm_device_lease_gamma(const struct cm_device *d) { (void)d; return 0; }
int cm_device_window_present(const struct cm_device *d) { return d && known(d) && d->windowed; }
/* The classic device's follow (sdk/mesa/device.c cm_device_follow): 1 the lease the device is on, 0 it is lost
 * and the new one is not there yet, 2 moved to a new lease of the same layout, -1 refused. A revoke ends the
 * kernel session; the next grant of the same mode opens a new one, the client library replays the texture heap
 * and the driver restates its hardware state, so the HGLRC survives a deactivation as a Windows ICD's context
 * does. The planes are the new session's (the program redraws). */
int cm_device_follow(struct cm_device *d, const struct ciuki_w32_render3d_args *a)
{
    unsigned long long replayed = 0;
    int e;
    if (!d || !a || !known(d) || d->probe) return -1;
    if (d->request.width != a->width || d->request.height != a->height || d->request.format != a->format ||
        d->request.levels != a->levels)
        return -1;
    if (d->request.token == a->token && d->request.generation == a->generation)
        return gpuhist_s3v_wire_lost() ? 0 : 1;
    if (d->refused_token == a->token && d->refused_generation == a->generation) return -1;
    e = gpuhist_s3v_wire_rebind(a->token, a->generation, &replayed);
    d->follow_error = e;
    if (e == E_NODEV) {                /* another layout: this lease is not for this device */
        d->refused_token = a->token;
        d->refused_generation = a->generation;
        return -1;
    }
    if (e) return gpuhist_s3v_wire_lost() ? 0 : 1;   /* still activating, or already gone: ask again */
    d->request.token = a->token;
    d->request.generation = a->generation;
    d->replayed += replayed;
    ++d->rebinds;
    gpuhist_s3v_gl_rebound();
    return 2;
}
void cm_device_state(const struct cm_device *d, struct cm_device_status *out)
{
    memset(out, 0, sizeof(*out));
    if (!d || !known(d)) return;
    out->error = d->follow_error ? d->follow_error : d->error;
    out->token = d->request.token;
    out->generation = d->request.generation;
    out->lost = d->probe ? 0 : gpuhist_s3v_wire_lost();
    out->rebinds = d->rebinds;
    out->replayed_bytes = d->replayed;
}
int cm_device_can_follow(const struct cm_device *d) { return d && known(d) && !d->probe; }

#ifdef CIUKI_MESA_PE
/* The link's entry (sdk/gallium/profiles.py link_pe: /entry:CgDllMain@12): nothing to do per process or
 * thread; the module's state is created by the first cm_device_open. */
int __stdcall CgDllMain(void *module, unsigned long reason, void *reserved)
{
    (void)module; (void)reason; (void)reserved;
    return 1;
}
#endif
