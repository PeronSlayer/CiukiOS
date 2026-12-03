/* SPDX-License-Identifier: MIT
 * CiukiOS (fx-gpuhist round 17): the cm_* boundary (sdk/mesa/ciuki_mesa.h, device.h) of the Riva 128
 * (NV03) GL module, ciukigl-riva128.dll: the Utah-GLX NV03 driver (Mesa 3.2 core, server GLX layer,
 * the nv driver) behind opengl32's module selection, the way the Gallium families' ciukigl-<family>.dll
 * and the 3dfx board's modules stand behind it (sdk/win32/opengl32/module.c; Microsoft, "Loading an
 * OpenGL Installable Client Driver"). The module serves the display's DRM family 16 (the kernel's
 * private Riva 128 3D session, src/kernel/drivers/video/riva128/nv3_3d_drm.c): opengl32's classic
 * adapter refuses that family (it has no cm_driver for it), the kernel's OPEN reply names family 16,
 * gl_module_dll(16) names this DLL, and the OPEN is repeated through cm_device_open below.
 *
 * What the pieces are:
 *   device  = one DRM session on the full-screen lease (riva_wire.c: OPEN, the client library's RAM
 *             shadow of the leased video memory, CONTROL/UPLOAD/READ/CLOSE) plus the Utah GLX
 *             session (riva_gl.c: the module-private XFree86 3.3 server emulation and the original
 *             GlxExtensionInit selection). One per process, as the glue is a singleton.
 *   context = the nv driver's XSMesaContext, visual and window buffer (riva_gl.c).
 *   swap    = the original RivaSwapBuffers: SetSurfaces2D(front, back) and a screen-to-screen copy
 *             through the window clip, on the card. The kernel presents nothing for this family
 *             (no PRESENT, no windowed swap), so cm_flipped answers 1 and the present entries
 *             have nothing left to do.
 * Capability contexts (cm_device_probe, WineD3D's caps probing) get a context of the same driver on
 * a client library whose transport accepts no stream: no hardware work, as sdk/mesa/device.c does for
 * its probe devices. Only one Utah session can exist, so a capability context and a rendering device
 * exclude each other (the later request is refused).
 * Limits recorded in docs/design/gpu-historical-ports.md (round 17): no alpha buffer (nvInitVisuals),
 * no sharing after creation (Mesa 3.2 shares at create time), no swap interval. Round 18: lease rebinding
 * (cm_device_follow opens the new lease's session, riva_client.c replays the texture heap and riva_gl.c makes
 * the driver reload its 3D state; the planes are the new session's). Round 20, windowed contexts (the kernel's
 * windowed session, riva128/nv3_3d_drm.c): a window drawable's request (format 32: opengl32's window region,
 * present.c gl_mesa_lease) opens the session with CIUKI_RIVA_OPEN_WINDOWED; the module's window is the drawable's own
 * box at the origin of the back plane, every request is verified against the desktop's boxes by the kernel, the
 * swap is cm_device_present_window (CIUKI_DRM_PRESENT_WINDOW: the kernel copies the back plane into the boxes),
 * cm_device_window_present answers 1 and
 * the client library's glue replays the 3D state after every request (riva_glue.c). Round 22: single-buffered window contexts are
 * served as well (the layout's front plane of a window is its picture, riva_wire.c). */
#include <stdlib.h>
#include <string.h>
#ifdef CIUKI_UTAH_PE
#define CIUKI_MESA_PE 1
#endif
#ifdef CIUKI_UTAH_PE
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
#include "riva_drm.h"
#include "riva_gl.h"
#include "riva_wire.h"
#include "riva_bufobj.h"

#define E_NOMEM (-12)
#define E_NODEV (-19)
#define E_ACCES (-13)
#define E_BUSY (-16)
#define E_INVAL (-22)
#define E_OPNOTSUPP (-95)

struct cm_device {
    struct cm_device *next;
    struct ciuki_w32_render3d_args request;
    struct ciuki_riva_layout layout;   /* probe devices: the kernel's QUERY answer */
    struct ciuki_riva_config config;   /* the client library's config for the glue */
    int probe;
    int windowed;                      /* round 20: opened through a window drawable */
    unsigned win_width, win_height;    /* the drawable's size (a lease: the mode's) */
    int begun;                         /* the client library and the Utah session exist */
    int error;                         /* the last transport error of a swap or finish */
    /* round 18 (lease rebinding), the fields of sdk/mesa/device.c's device */
    unsigned rebinds;
    unsigned long long replayed;
    int follow_error;                  /* the last OPEN of a follow */
    unsigned refused_token, refused_generation;
    struct cm_context *current;        /* round 27: the context last made current on this device (PRESENT_PLANE) */
};
struct cm_context {
    struct cm_device *device;
    void *utah;
    int read_only, double_buffer, window;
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
/* The one mode the session supports: 15-bit colour in 16 bit words and the 16 bit depth buffer of
 * the NV03 partition (the request's format and levels are those two sizes). */
static int acceptable(const struct ciuki_w32_render3d_args *r)
{
    return r && r->format == 16 && r->levels == 16 && r->width && r->height && r->width <= 1600 && r->height <= 1200;
}
/* A window drawable's request (opengl32 present.c gl_mesa_lease: format 32, the context's depth bits): the 16 bit
 * depth buffer of the NV03 partition, a size that fits the largest mode. Never a capability context's. */
static int acceptable_window(const struct ciuki_w32_render3d_args *r)
{
    return r && r->format == 32 && r->levels == 16 && r->width && r->height && r->width <= 1600 && r->height <= 1200;
}
static void link_device(struct cm_device *d)
{
    d->next = devices;
    devices = d;
}

void cm_platform_initialize(void) {}
/* Process shutdown (opengl32's gl_mesa_shutdown): whatever is still open goes back to the kernel. */
void cm_platform_shutdown(void)
{
    while (devices) cm_device_close(devices);
}

struct cm_device *cm_device_open(cm_exchange call, void *opaque, const struct ciuki_w32_render3d_args *request)
{
    struct cm_device *d;
    int window, e;
    if (!call || !request || session_taken()) return NULL;
    window = acceptable_window(request);
    if (!window && !acceptable(request)) return NULL;
    d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->request = *request;
    d->windowed = window;
    d->win_width = request->width;
    d->win_height = request->height;
    e = (window ? ciuki_riva_drm_open_window : ciuki_riva_drm_open)(call, opaque, request->token, request->generation,
                                                                   request->width, request->height, &d->config);
    /* Round 21: a 16-bit request is a lease's or a window drawable's (a 15/16-bit desktop, present.c gl_mesa_lease:
     * the request does not say which). The kernel refuses a plain OPEN of a window drawable for want of the windowed
     * request: repeat it as that one. */
    if (e == E_OPNOTSUPP && !window) {
        e = ciuki_riva_drm_open_window(call, opaque, request->token, request->generation, request->width,
                                       request->height, &d->config);
        d->windowed = e == 0;
    }
    if (e) {
        free(d);
        return NULL;
    }
    if (ciuki_utah_session_begin(&d->config)) {
        (void)ciuki_riva_drm_close();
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
    if (!call || !acceptable(request)) return NULL;
    d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->request = *request;
    d->probe = 1;
    d->win_width = request->width;
    d->win_height = request->height;
    if (ciuki_riva_drm_query(call, opaque, request->width, request->height, &d->layout)) {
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
        ciuki_utah_session_end();
        if (d->probe) ciuki_riva_client_destroy();
        else (void)ciuki_riva_drm_close();
    }
    free(d);
}

/* The client library of a capability context: the card's memory reads as zeros and nothing is
 * accepted for the card (a stream, an upload), the engine is always "idle". */
static int probe_submit(void *ctx, const void *pairs, unsigned bytes) { (void)ctx; (void)pairs; (void)bytes; return E_ACCES; }
static int probe_idle(void *ctx) { (void)ctx; return 0; }
static int probe_upload(void *ctx, unsigned region, unsigned offset, const void *data, unsigned bytes)
{ (void)ctx; (void)region; (void)offset; (void)data; (void)bytes; return E_ACCES; }
static int probe_read(void *ctx, unsigned region, unsigned offset, void *data, unsigned bytes)
{ (void)ctx; (void)region; (void)offset; memset(data, 0, bytes); return 0; }

static int probe_begin(struct cm_device *d)
{
    static const struct ciuki_riva_device probe = {0, probe_submit, probe_idle, probe_upload, probe_read};
    int e;
    if (session_taken()) return E_BUSY;
    e = ciuki_riva_client_create(&probe, &d->layout, &d->config);
    if (e) return e;
    e = ciuki_utah_session_begin(&d->config);
    if (e) {
        ciuki_riva_client_destroy();
        return e;
    }
    d->begun = 1;
    return 0;
}

static struct cm_context *make_context(struct cm_device *d, struct cm_context *share, int double_buffer,
                                       unsigned alpha, unsigned stencil)
{
    struct ciuki_utah_target t;
    struct cm_context *c;
    if (!d || !known(d) || (share && share->device != d)) return NULL;
    if (d->probe && !d->begun && probe_begin(d)) return NULL;
    /* Round 22: a window's single-buffered context is served too. Its front plane is not the screen (which the client may
     * neither draw on nor read) but the window's picture, the back plane the kernel copies into the desktop's boxes
     * (riva_wire.c layout_of): opengl32 presents a front-buffer flush through the same PRESENT_WINDOW. */
    t.width = d->windowed ? d->win_width : d->config.width;
    t.height = d->windowed ? d->win_height : d->config.height;
    t.double_buffer = double_buffer != 0;
    t.alpha_bits = alpha;
    t.stencil_bits = stencil;
    t.window = d->windowed;
    c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->utah = ciuki_utah_context_create(&t, share ? share->utah : NULL);
    if (!c->utah) {
        free(c);
        return NULL;
    }
    c->device = d;
    c->read_only = d->probe;
    c->double_buffer = t.double_buffer;
    c->window = d->windowed;
    return c;
}
struct cm_context *cm_device_context(struct cm_device *d, struct cm_context *share, int double_buffer, unsigned alpha,
                                     unsigned stencil)
{
    return make_context(d, share, double_buffer, alpha, stencil);
}
/* The display opengl32 hands over names the device it came from (display.opaque): the module only
 * creates contexts of its own devices. */
struct cm_context *cm_create(const struct cm_display *display, struct cm_context *share)
{
    struct cm_device *d;
    if (!display || display->driver != CIUKI_RIVA_DRIVER_ID) return NULL;
    d = known(display->opaque);
    if (!d || display->width != (d->windowed ? d->win_width : d->config.width) ||
        display->height != (d->windowed ? d->win_height : d->config.height)) return NULL;
    return make_context(d, share, display->double_buffer, display->alpha_bits, display->stencil_bits);
}
void cm_destroy(struct cm_context *c)
{
    if (!c) return;
    if (known(c->device) && c->device->current == c) c->device->current = NULL;
    ciuki_utah_context_destroy(c->utah);
    free(c);
}
int cm_make_current(struct cm_context *c)
{
    if (!c) return ciuki_utah_make_current(NULL);
    if (!ciuki_utah_make_current(c->utah)) return 0;
    c->device->current = c;
    return 1;
}
int cm_finish(struct cm_context *c)
{
    int e;
    if (!c) return E_INVAL;
    if (c->read_only) return 0;
    if (!ciuki_utah_make_current(c->utah)) return E_INVAL;
    e = ciuki_utah_finish();
    if (e) c->device->error = e;
    return e;
}
int cm_swap(struct cm_context *c)
{
    int e;
    if (!c) return E_INVAL;
    if (c->read_only) return E_ACCES;
    if (!c->double_buffer) return cm_finish(c);
    e = ciuki_utah_swap(c->utah);
    if (e) c->device->error = e;
    return e;
}
/* No swap control: the swap is a blit on the card's own queue (RivaSwapBuffers has no vertical
 * synchronization and the kernel offers no wait for this family). */
int cm_swap_control(struct cm_context *c) { (void)c; return 0; }
int cm_set_swap_interval(struct cm_context *c, int interval) { (void)c; (void)interval; return E_OPNOTSUPP; }
int cm_wait_swap(struct cm_context *c) { (void)c; return E_OPNOTSUPP; }
/* The swap showed its frame (the blit target is the shown front plane): no PRESENT follows. A window context's swap
 * shows nothing: the kernel's PRESENT_WINDOW (cm_device_present_window) does. */
int cm_flipped(struct cm_context *c) { return c && !c->read_only && !c->window; }
void *cm_get_proc(const char *name)
{
    void *entry;
    if (!name || name[0] != 'g' || name[1] != 'l') return NULL;
    /* round 27: the buffer-object layer's entries first (riva_bufobj.c: the extension's functions, and the core's array,
     * draw and query entries that resolve offsets into buffer objects), then the core's own table */
    entry = ciuki_bufobj_proc(name);
    return entry ? entry : ciuki_utah_proc(name);
}
/* Mesa 3.2 shares display lists and texture objects only when the context is created. */
int cm_share(struct cm_context *dst, struct cm_context *src) { (void)dst; (void)src; return 0; }
void cm_error(unsigned error) { ciuki_utah_error(error); }
void cm_get_cost(struct cm_context *c, struct cm_cost *out)
{
    struct ciuki_riva_client_stats client;
    struct ciuki_riva_glue_stats glue;
    (void)c;
    ciuki_riva_client_stats(&client);
    ciuki_riva_glue_stats(&glue);
    memset(out, 0, sizeof(*out));
    out->submissions = client.streams;
    out->command_bytes = glue.pairs * 8u;      /* one (offset, value) word pair on the wire */
    out->draws = glue.draws;
    out->upload_bytes = client.upload_bytes;
    out->software_spans = glue.cpu_pixels;     /* CPU pixel accesses of the software fallbacks */
    out->error = ciuki_riva_capture_error() != 0;
}

/* The kernel presents nothing for this family: the swap's blit is the present. */
int cm_device_present(struct cm_device *d)
{
    if (!d || !known(d)) return E_INVAL;
    if (d->windowed) return E_OPNOTSUPP;     /* a window is presented by PRESENT_WINDOW, never PRESENT */
    return d->probe ? E_ACCES : 0;
}
/* A present with a source plane (opengl32 gl_mesa_present: DirectDraw's Flip of a leased screen, WineD3D D3D7, after
 * cm_finish): FRONT is the shown plane itself; BACK puts the back plane on the screen, which for this family is only the
 * original swap, RivaSwapBuffers' blit through the window clip on the card (the kernel has no PRESENT for family 16), so
 * round 27 runs that swap for the device's current double-buffered context, as its SwapBuffers would. */
int cm_device_present_plane(struct cm_device *d, unsigned plane)
{
    struct cm_context *c;
    int e;
    if (!d || !known(d) || (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK)) return E_INVAL;
    if (d->probe) return E_ACCES;
    if (d->windowed) return E_OPNOTSUPP;
    if (plane == CIUKI_DRM_FRONT) return 0;
    c = d->current;
    if (!c || c->read_only || !c->double_buffer || c->window) return E_OPNOTSUPP;
    if (!ciuki_utah_make_current(c->utah)) return E_INVAL;
    e = ciuki_utah_swap(c->utah);
    if (e) d->error = e;
    return e;
}
/* The windowed swap (fx-glwindow, CIUKI_DRM_PRESENT_WINDOW): the kernel copies the back plane through the desktop's
 * boxes of the window (the request names FRONT or BACK, the family has one picture: the back plane, which keeps the
 * last swapped frame). out (optional): boxes copied, the drawable stamp, the drawable's size now. A lease device
 * has no windows to present. */
int cm_device_present_window(struct cm_device *d, unsigned plane, unsigned out[4])
{
    if (out) out[0] = out[1] = out[2] = out[3] = 0;
    if (!d || !known(d) || (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK)) return E_INVAL;
    if (d->probe) return E_ACCES;
    if (!d->windowed) return E_OPNOTSUPP;
    return ciuki_riva_drm_present_window(plane, out);
}
int cm_device_lease_gamma(const struct cm_device *d) { (void)d; return 0; }
/* The family's kernel driver presents windowed clients (nv3_3d_drm.c present_window): answered for every
 * rendering device, not for a capability context (WineD3D's windowed capability also needs a 24 bit desktop, which
 * this family's 15 bit 3D mode never is). */
int cm_device_window_present(const struct cm_device *d) { return d && known(d) && !d->probe; }
/* The classic device's follow (sdk/mesa/device.c cm_device_follow): 1 the lease the device is on, 0 it
 * is lost and the new one is not there yet, 2 moved to a new lease of the same layout, -1 refused. A
 * revoke ends the kernel session; the next grant of the same mode opens a new one, the client library
 * replays the texture heap and the Utah driver reloads its 3D state, so the HGLRC survives a
 * deactivation as a Windows ICD's context does. The planes are the new session's (the program redraws). */
int cm_device_follow(struct cm_device *d, const struct ciuki_w32_render3d_args *a)
{
    unsigned long long replayed = 0;
    int e;
    if (!d || !a || !known(d) || d->probe) return -1;
    if (d->request.width != a->width || d->request.height != a->height || d->request.format != a->format ||
        d->request.levels != a->levels)
        return -1;
    if (d->request.token == a->token && d->request.generation == a->generation) return ciuki_riva_drm_lost() ? 0 : 1;
    if (d->refused_token == a->token && d->refused_generation == a->generation) return -1;
    e = ciuki_riva_drm_rebind(a->token, a->generation, &replayed);
    d->follow_error = e;
    if (e == E_NODEV) {                /* another layout: this lease is not for this device */
        d->refused_token = a->token;
        d->refused_generation = a->generation;
        return -1;
    }
    if (e) return ciuki_riva_drm_lost() ? 0 : 1;   /* still activating, or already gone: ask again */
    d->request.token = a->token;
    d->request.generation = a->generation;
    d->replayed += replayed;
    ++d->rebinds;
    (void)ciuki_utah_session_rebind();
    return 2;
}
void cm_device_state(const struct cm_device *d, struct cm_device_status *out)
{
    memset(out, 0, sizeof(*out));
    if (!d || !known(d)) return;
    out->error = d->follow_error ? d->follow_error : d->error;
    out->token = d->request.token;
    out->generation = d->request.generation;
    out->lost = d->probe ? 0 : ciuki_riva_drm_lost();
    out->rebinds = d->rebinds;
    out->replayed_bytes = d->replayed;
}
int cm_device_can_follow(const struct cm_device *d) { return d && known(d) && !d->probe; }

#ifdef CIUKI_UTAH_PE
/* The link's entry (sdk/gallium/profiles.py link_pe: /entry:CgDllMain@12): nothing to do per
 * process or thread; the module's state is created by the first cm_device_open. */
int __stdcall CgDllMain(void *module, unsigned long reason, void *reserved)
{
    (void)module; (void)reason; (void)reserved;
    return 1;
}
#endif
