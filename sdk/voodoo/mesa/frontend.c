/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2, Mesa 6.2.1 since round 3: the cm_* boundary
 * (sdk/mesa/ciuki_mesa.h, device.h) of the 3dfx Voodoo Graphics / Voodoo2
 * module (ciukigl-voodoo1.dll with Glide3x sst1, ciukigl-voodoo2.dll with
 * Glide3x cvg) over Mesa 6.2.1's fxMesa API (include/GL/fxmesa.h,
 * src/mesa/drivers/glide/fxapi.c). It does for opengl32 what upstream's two
 * fxMesa window-system bindings do (third_party/mesa-6.2.1):
 *
 *   - drivers/glide/fxwgl.c:313-377 wglCreateContext (the Win32 fxMesa
 *     opengl32): fxMesaCreateBestContext for the window's client size, the
 *     board full screen; MESA_GLX_FX=w only for a window that is not a
 *     popup;
 *   - drivers/x11/xm_api.c:1808-1877 (XMesaCreateWindowBuffer2 with -DFX:
 *     fxMesaCreateBestContext with the visual's depth/stencil/alpha/double-
 *     buffer attributes) and :2259-2340 FXgetImage after every swap in the
 *     window mode: the front buffer read with grLfbReadRegion (bottom rows
 *     of the Glide screen, the window's height), RGB565 widened to the
 *     window's pixels.
 *
 * The cm_display opengl32 passes (sdk/win32/opengl32/mesa.c voodoo_bind):
 *   driver   GL_MODULE_FAMILY_VOODOO (22); chipset the board's PCI device
 *            (0x0001 or 0x0002, this module's: CIUKI_VOODOO_CHIP_DEVICE);
 *   width, height, depth/alpha/stencil bits, double_buffer: the drawable;
 *   framebuffer, color_pitch, framebuffer_bytes: the XRGB8888 RAM buffer
 *            the window copy writes (present.c shows it);
 *   ioctl, opaque: the board's request channel (CM_VOODOO_* records of
 *            voodoo_wire.h under CIUKI_DRM_VOODOO_TOKEN);
 *   page_flip: nonzero asks for the board full screen (the OPEN takes the
 *            pass-through relay; the kernel may refuse it, and the session
 *            then runs windowed: round 2 point 9);
 *   registry: (fx-voodoo12 round 4, optional) opengl32's HKLM reader,
 *            bound as the glue's io.registry: Glide3x cvg's sst1InitGetenv
 *            (init/parse.c:1100-1145: the environment, then the keys
 *            "Software\3Dfx Interactive\Voodoo2\Glide" and "...\Voodoo2")
 *            then finds the Voodoo2 control panel's settings inside this
 *            module as in a Glide game: SSTV2_REFRESH_<res> (init/video.c:
 *            1082-1190, through init_cvg.c find_timing at the OPEN),
 *            SSTV2_RGAMMA/GGAMMA/BGAMMA/GAMMA (init/gamma.c:90-120, scaling
 *            the 1.3 that grSstWinOpen asks for, glide3/src/gsst.c:1476) and
 *            FX_GLIDE_SWAPINTERVAL (glide3/src/gpci.c:753, read once per
 *            process at grGlideInit; grBufferSwap uses it in place of the
 *            caller's interval when set, gglide.c:988-990). Glide3x sst1's
 *            init path has no registry reader (only cvg/init/parse.c calls
 *            RegQueryValueEx): a Voodoo Graphics module binds it and its
 *            Glide reads the environment only, as upstream. fxMesa's own
 *            settings stay as upstream reads them: getenv (MESA_FX_*,
 *            fxapi.c:368-392, fxdd.c:1765) and Glide's
 *            grGetRegistryOrEnvironmentStringExt (FX_GLIDE_NUM_TMU,
 *            FX_GLIDE_SWAPPENDINGCOUNT, FX_GLIDE_SWAPINTERVAL, fxapi.c:
 *            556-576), which Glide3x cvg/sst1 answer from getenv
 *            (glide3/src/diget.c:729-739; only the Voodoo3/4/5 h5 build
 *            reads the registry there, hwcGetenv).
 * cm_swap/cm_finish answer 1 when the board itself shows the frame (the
 * session holds the relay), 0 when the frame was copied into framebuffer,
 * a negative errno on failure.
 *
 * fxMesa drives one Glide session per process; the module serves one
 * context at a time (fxwgl.c: "if (ctx) return NULL"). The device half of
 * the boundary (cm_device_*) belongs to the DRM families; the board is not
 * a DRM device of the display, so those calls refuse. */
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "drivers/glide/fxdrv.h"   /* main/glheader.h, GL/fxmesa.h, glide.h */
#include "ciuki_mesa.h"
#include "device.h"
#include "glapi/glapi.h"
#include "main/context.h"
#include "main/imports.h"
#include "voodoo_wire.h"
#include "../glide/glue.h"
#include "../glide/glue_internal.h"
#ifdef CIUKI_GALLIUM_PE
typedef unsigned long cmv_dword;
__declspec(dllimport) void *__stdcall VirtualAlloc(void *, unsigned long, cmv_dword, cmv_dword);
__declspec(dllimport) int __stdcall VirtualFree(void *, unsigned long, cmv_dword);
#else
#include <sys/mman.h>
#endif

#ifndef CIUKI_VOODOO_CHIP_DEVICE
#error "CIUKI_VOODOO_CHIP_DEVICE: 0x0001 (sst1) or 0x0002 (cvg), set by sdk/voodoo/mesa/build.py"
#endif
#define CMV_FAMILY 22u   /* GL_MODULE_FAMILY_VOODOO (fx-gpuhist round 25: 15 is the classic i915) */
#define CMV_MAX_WIDTH 1024u     /* the largest Voodoo Graphics / Voodoo2 mode (voodoo_modes.inc) */

struct cm_context {
    struct cm_display display;
    fxMesaContext fx;
    unsigned char *board;        /* the glue's board window (glue.h) */
    int fullscreen;              /* the session holds the relay */
    struct cm_cost cost;
};

static struct cm_context *active;  /* fxMesa serves one context */
static const struct cm_display *channel;

static int call(unsigned command, void *record, uint32_t bytes) {
    if (!channel || !channel->ioctl)
        return -ENODEV;
    return channel->ioctl(channel->opaque, command, record, bytes);
}

/* The glue's board window: CM_VOODOO_GLIDE_WINDOW_BYTES reserved without
 * access, [RAM_FIRST, RAM_END) read/write (glue.h). */
static unsigned char *window_map(void) {
#ifdef CIUKI_GALLIUM_PE
    unsigned char *p = VirtualAlloc(0, CM_VOODOO_GLIDE_WINDOW_BYTES, 0x2000u /* MEM_RESERVE */, 0x01u /* PAGE_NOACCESS */);
    if (!p)
        return 0;
    if (!VirtualAlloc(p + CM_VOODOO_GLIDE_RAM_FIRST, CM_VOODOO_GLIDE_RAM_END - CM_VOODOO_GLIDE_RAM_FIRST,
                      0x1000u /* MEM_COMMIT */, 0x04u /* PAGE_READWRITE */)) {
        VirtualFree(p, 0, 0x8000u /* MEM_RELEASE */);
        return 0;
    }
    return p;
#else
    unsigned char *p = mmap(0, CM_VOODOO_GLIDE_WINDOW_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED)
        return 0;
    if (mprotect(p + CM_VOODOO_GLIDE_RAM_FIRST, CM_VOODOO_GLIDE_RAM_END - CM_VOODOO_GLIDE_RAM_FIRST,
                 PROT_READ | PROT_WRITE)) {
        munmap(p, CM_VOODOO_GLIDE_WINDOW_BYTES);
        return 0;
    }
    return p;
#endif
}

static void window_unmap(unsigned char *p) {
    if (!p)
        return;
#ifdef CIUKI_GALLIUM_PE
    VirtualFree(p, 0, 0x8000u);
#else
    munmap(p, CM_VOODOO_GLIDE_WINDOW_BYTES);
#endif
}

/* Private loader query, obtained through the existing module procedure
 * boundary. Run the actual chip client's configured QUERY before publishing
 * adapter memory. No context or relay is acquired, and an active binding is
 * never rebound or reset by a capability lookup. */
static int configured_query(const struct cm_display *d, struct cm_voodoo_info *out, size_t bytes) {
    if (!d || !out || bytes != sizeof(*out) || d->driver != CMV_FAMILY ||
        d->chipset != CIUKI_VOODOO_CHIP_DEVICE || !d->ioctl) return -EINVAL;
    if (active) {
        const struct cm_voodoo_info *info = cm_voodoo_glide_info();
        if (!info || info->lost) return -EPIPE;
        *out = *info;
        return 0;
    }
    if (channel) return -EBUSY;
    unsigned char *window = window_map();
    if (!window) return -ENOMEM;
    channel = d;
    struct cm_voodoo_glide_io io = {.call = call, .board = window, .registry = d->registry};
    cm_voodoo_glide_bind(&io);
    int e = cm_voodoo_glide_board();
    if (!e && cm_voodoo_glide_info()->device != d->chipset) e = -ENODEV;
    if (!e) *out = *cm_voodoo_glide_info();
    cm_voodoo_glide_bind(NULL);
    channel = NULL;
    window_unmap(window);
    return e;
}

void cm_platform_initialize(void) {}
void cm_platform_shutdown(void) {}

static int display_valid(const struct cm_display *d) {
    if (!d || d->driver != CMV_FAMILY || d->chipset != CIUKI_VOODOO_CHIP_DEVICE || !d->ioctl || d->read_only)
        return 0;
    if (!d->width || !d->height || d->width > CMV_MAX_WIDTH || d->height > 768u || d->color_bits != 32)
        return 0;
    return d->framebuffer && d->color_pitch >= d->width * 4u &&
           (uint64_t)d->color_pitch * (d->height - 1u) + d->width * 4u <= d->framebuffer_bytes;
}

static void session_end(struct cm_context *c) {
    if (c->fx)
        fxMesaDestroyContext(c->fx);   /* grSstWinClose: the kernel's CLOSE gives the monitor back */
    c->fx = 0;
    cm_voodoo_glide_bind(0);
    window_unmap(c->board);
    c->board = 0;
    channel = 0;
}

struct cm_context *cm_create(const struct cm_display *d, struct cm_context *share) {
    if (share || active || !display_valid(d))
        return 0;
    struct cm_context *c = calloc(1, sizeof(*c));
    if (!c)
        return 0;
    c->display = *d;
    channel = &c->display;
    c->board = window_map();
    if (!c->board) {
        free(c);
        channel = 0;
        return 0;
    }
    struct cm_voodoo_glide_io io = {.call = call, .board = c->board,
                                    .open_flags = d->page_flip ? CM_VOODOO_OPEN_FULLSCREEN : 0u,
                                    .registry = d->registry};
    cm_voodoo_glide_bind(&io);
#if CIUKI_VOODOO_CHIP_DEVICE == 1
    /* fx-voodoo12 round 5 (point 4): the Voodoo Graphics page's settings
     * (%WINDIR%\GLIDEENV.BAT, 3DFXPS.DLL's SET lines) enter the environment
     * before fxMesa reads FX_GLIDE_SWAPINTERVAL (fxapi.c:573-577) and Glide
     * sst1 its own variables (grGlideInit, the OPEN's SST_SCREENREFRESH);
     * once per process, the names the process has keep their values. */
    (void)cm_voodoo_glide_glideenv(0);
#endif
    /* xm_api.c:1812-1836's attributes from the visual. The board renders
     * 16-bit colour (fxapi.c:314, 480-497: GR_PIXFMT_RGB_565 by default);
     * FXMESA_COLORDEPTH is not passed, as there. */
    GLint attribs[16];
    unsigned n = 0;
    if (d->depth_bits) { attribs[n++] = FXMESA_DEPTH_SIZE; attribs[n++] = (GLint)d->depth_bits; }
    if (d->double_buffer) attribs[n++] = FXMESA_DOUBLEBUFFER;
    if (d->stencil_bits) { attribs[n++] = FXMESA_STENCIL_SIZE; attribs[n++] = (GLint)d->stencil_bits; }
    if (d->alpha_bits) { attribs[n++] = FXMESA_ALPHA_SIZE; attribs[n++] = (GLint)d->alpha_bits; }
    attribs[n] = FXMESA_NONE;
    c->fx = fxMesaCreateBestContext(0, (GLint)d->width, (GLint)d->height, attribs);
    if (!c->fx || c->fx->width < (GLint)d->width || c->fx->height < (GLint)d->height) {
        session_end(c);
        free(c);
        return 0;
    }
    const struct cm_voodoo_info *info = cm_voodoo_glide_info();
    c->fullscreen = d->page_flip && info && info->fullscreen && !info->lost;
    active = c;
    fxMesaMakeCurrent(c->fx);   /* the classic loader returns its new context current */
    return c;
}

void cm_destroy(struct cm_context *c) {
    if (!c)
        return;
    if (fxMesaGetCurrentContext() == c->fx)
        fxMesaMakeCurrent(0);
    session_end(c);
    if (active == c)
        active = 0;
    free(c);
}

int cm_make_current(struct cm_context *c) {
    if (!c) {
        fxMesaMakeCurrent(0);
        return 1;
    }
    if (c != active || !c->fx)
        return 0;
    if (fxMesaGetCurrentContext() != c->fx)
        fxMesaMakeCurrent(c->fx);
    return fxMesaGetCurrentContext() == c->fx;
}

/* xm_api.c:2259-2340 FXgetImage: the window's rows are the bottom rows of
 * the Glide screen (fxMesa opens with GR_ORIGIN_LOWER_LEFT, fxapi.c:580-588),
 * read with grLfbReadRegion in the LFB's upper-left addressing; RGB565
 * widened as its general case does (r = (p & 0xf800) >> 8, g = (p & 0x07e0)
 * >> 3, b = (p & 0x001f) << 3), opaque. */
static int window_copy(struct cm_context *c, GrBuffer_t buffer) {
    static FxU16 row[CMV_MAX_WIDTH];
    const struct cm_display *d = &c->display;
    for (uint32_t y = 0; y < d->height; y++) {
        if (!grLfbReadRegion(buffer, 0, (FxU32)(c->fx->height - (GLint)d->height + (GLint)y), d->width, 1,
                             d->width * 2u, row))
            return -EIO;
        uint32_t *out = (uint32_t *)(d->framebuffer + (size_t)y * d->color_pitch);
        for (uint32_t x = 0; x < d->width; x++) {
            uint32_t p = row[x];
            out[x] = 0xff000000u | ((p & 0xf800u) >> 8) << 16 | ((p & 0x07e0u) >> 3) << 8 | (p & 0x001fu) << 3;
        }
    }
    return 0;
}

static int shown(struct cm_context *c, GrBuffer_t buffer) {
    int e = cm_voodoo_glide_flush();
    const struct cm_voodoo_info *info = cm_voodoo_glide_info();
    if (!e && info && info->lost)
        e = -EPIPE;
    if (e) {
        c->cost.error = e;
        return e;
    }
    /* A desktop mode change revokes the relay and keeps the session windowed
     * (voodoo_owner_revoke): the frames then reach the window. */
    c->fullscreen = c->display.page_flip && info && info->fullscreen;
    if (c->fullscreen)
        return 1;
    e = window_copy(c, buffer);
    if (e)
        c->cost.error = e;
    return e;
}

int cm_swap(struct cm_context *c) {
    if (!cm_make_current(c))
        return -EINVAL;
    if (!c->display.double_buffer)
        return cm_finish(c);
    fxMesaSwapBuffers();   /* grBufferSwap(swapInterval) after the flush */
    c->cost.submissions++;
    return shown(c, GR_BUFFER_FRONTBUFFER);
}

int cm_finish(struct cm_context *c) {
    if (!cm_make_current(c))
        return -EINVAL;
    void (*finish)(void) = (void (*)(void))_glapi_get_proc_address("glFinish");
    if (finish)
        finish();
    /* glFinish with front-buffer drawing: the front buffer is the frame. */
    return shown(c, GR_BUFFER_FRONTBUFFER);
}

/* Glide's buffer swap waits for the vertical retrace when the swap
 * interval is nonzero (fxapi.c fxMesaSwapBuffers: grBufferSwap(
 * swapInterval), FX_GLIDE_SWAPINTERVAL). Full screen the board paces the
 * swaps; windowed, opengl32 paces the copies (swap_control.c). */
int cm_swap_control(struct cm_context *c) { return c && c == active && c->fullscreen; }

int cm_set_swap_interval(struct cm_context *c, int interval) {
    if (interval < 0)
        return -22;
    if (!c || c != active || !c->fullscreen || !c->fx)
        return -95;
    c->fx->swapInterval = interval;
    return 0;
}

int cm_wait_swap(struct cm_context *c) { (void)c; return -95; }

void *cm_get_proc(const char *name) {
    if (name && !strcmp(name, "glCiukiVoodooQuery")) return (void *)configured_query;
    if (!name || name[0] != 'g' || name[1] != 'l' || strlen(name) > 250)
        return 0;
    return (void *)_glapi_get_proc_address(name);
}

int cm_share(struct cm_context *a, struct cm_context *b) { return a && a == b; }

void cm_error(unsigned error) {
    GET_CURRENT_CONTEXT(ctx);
    if (ctx)
        _mesa_error(ctx, error, "CiukiOS Voodoo session");
}

void cm_get_cost(struct cm_context *c, struct cm_cost *out) {
    if (c && out)
        *out = c->cost;
}

/* ---- the device half: not a DRM device of the display ----------------- */
struct cm_device *cm_device_open(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a) {
    (void)x; (void)o; (void)a;
    return 0;
}
struct cm_device *cm_device_probe(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a) {
    (void)x; (void)o; (void)a;
    return 0;
}
void cm_device_close(struct cm_device *d) { (void)d; }
struct cm_context *cm_device_context(struct cm_device *d, struct cm_context *s, int b, unsigned a, unsigned t) {
    (void)d; (void)s; (void)b; (void)a; (void)t;
    return 0;
}
int cm_device_present(struct cm_device *d) { (void)d; return -95; }
int cm_device_present_plane(struct cm_device *d, unsigned p) { (void)d; (void)p; return -95; }
int cm_device_present_window(struct cm_device *d, unsigned p, unsigned out[4]) { (void)d; (void)p; (void)out; return -95; }
int cm_device_lease_gamma(const struct cm_device *d) { (void)d; return 0; }
int cm_device_window_present(const struct cm_device *d) { (void)d; return 0; }
int cm_device_follow(struct cm_device *d, const struct ciuki_w32_render3d_args *a) { (void)d; (void)a; return -1; }
void cm_device_state(const struct cm_device *d, struct cm_device_status *s) {
    (void)d;
    if (s)
        memset(s, 0, sizeof(*s));
}
int cm_device_can_follow(const struct cm_device *d) { (void)d; return 0; }
