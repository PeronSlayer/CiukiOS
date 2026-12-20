/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops round 4 (item 2): the Win32 process half of the Mesa/WGL
 * composition on the i915 owner's X server (the seam:
 * tests/host/mesa_i915_uxa_wgl.h; the kernel half:
 * tests/host/mesa_i915_uxa_wgl_owner.c). As
 * tests/host/mesa_i915_wgl_kernel_test.c, the production WGL stdcall front
 * end (sdk/win32/opengl32) -> the shared device adapter (sdk/mesa/device.c)
 * -> the complete Mesa 7.11.2 classic i915 driver and libdrm 2.4.33 through
 * the i915 wire (sdk/mesa/drivers/i915, i686) -> the production transport's
 * copies (tests/host/drm_transport_model.h) -> drm.c -> the layer's CiukiOS
 * adapter -> intel2d/i915_platform.c, here with the persistent KMS
 * provider bound and xf86-video-intel 2.21.15 UXA its DRM master: every
 * PRESENT and PRESENT_WINDOW of the client is the server's DRI2 copy
 * (i915_uxa.inc uxa_present_frame -> intel_uxa_present ->
 * I830DRI2CopyRegion), checked on what the display planes scan out. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "sdk/mesa/ciuki_mesa.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "tests/host/drm_transport_model.h"
#include "mesa_window_refusal.h"
#include "i915_aperture_host_api.h"
#include "mesa_i915_uxa_wgl.h"

static struct wgl_uxa_env *env;
static HDC client_dc;
static unsigned presents_seen;

/* ---- the Win32 USER/GDI services the front end asks (as
 * tests/host/mesa_i915_wgl_kernel_test.c) ---------------------------------- */
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *event, const char *module, const char *detail) { (void)event; (void)module; (void)detail; }
BOOL w32_user_gl_target(DWORD dc, DWORD *v)
{
    if (dc != client_dc) return 0;
    /* The windowed case's client area is the 640x480 region its USER model
     * hands out (mesa_window_refusal.h); the full-screen lease is the
     * lease's extent at the front's origin. */
    v[0] = window_model.on ? 640u : env->lease_width; v[1] = window_model.on ? 480u : env->lease_height;
    v[2] = 7; v[3] = !window_model.on;
    return 1;
}
BOOL w32_user_gl_damage(DWORD dc) { if (window_model.on && dc == client_dc) window_model.damage++; return dc == client_dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0] = env->lease_width; v[1] = env->lease_height; v[2] = env->bpp; return 1; }
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7);
    *l = (struct dd_lease){1, env->token, env->generation, w, h, bpp, w * (bpp / 8), bpp == 32 ? 1u : bpp == 16 ? 2u : 4u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p) { (void)p; a->result = 1; return 0; }

/* The kernel side of the client's DRM requests: the production transport's
 * copies into drm.c, the leased scanout being fbdev's framebuffer (the
 * server's front). */
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    aph_sync();                   /* the client's stores through its GTT maps reach the aperture first */
    struct fb_device *fb = (struct fb_device *)env->fb;
    int window_result = 0;
    if (window_model_request(a, fb, &window_result)) return window_result;
    if (window_model_lease(a) && a->kind == CIUKI_DRM_OPEN)
        return drm_dispatch(env->service, 10, a, data, a->bytes, fb, true);
    int lease = (a->token == env->token && a->generation == env->generation) || window_model_lease(a);
    if (a->kind == CIUKI_DRM_CONTROL_REF && a->resource == CIUKI_DRM_IOCTL_PRESENT) presents_seen++;
    int e = drm_model_dispatch(env->service, 10, a, data, fb, lease);
    if (e && getenv("I915_PORT_VERBOSE"))
        fprintf(stderr, "DRM kind=%u command=%08x bytes=%u error=%d\n", a->kind, a->resource, a->bytes, e);
    return e;
}

static void triangle(void)
{
    w32_glBegin(GL_TRIANGLES); w32_glColor4f(1, .5f, .25f, 1);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0); w32_glVertex3f(-.5f, -.5f, 0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0); w32_glVertex3f(.5f, -.5f, 0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1); w32_glVertex3f(-.5f, .5f, 0);
    w32_glEnd();
}
static uint32_t rgb(unsigned x, unsigned y) { return env->front_pixel(x, y) & 0xffffffu; }

#define FAIL(...) do { fprintf(stderr, __VA_ARGS__); return __LINE__; } while (0)

int wgl_uxa_client(struct wgl_uxa_env *e)
{
    env = e;
    const unsigned SW = env->lease_width, SH = env->lease_height;
    const uint32_t desktop = rgb(900u, 700u);           /* the kernel half filled the desktop */
    static uint32_t pixels[640 * 480];                  /* the window's DIB (the windowed case renders 640x480) */
    struct w32_dib dib = test_dib(pixels, 640, 480, 32, 0, 1);
    client_dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(client_dc);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = 32, .cDepthBits = 24, .cStencilBits = 8};
    int format = ChoosePixelFormat(client_dc, &pfd);
    assert(format && SetPixelFormat(client_dc, format, &pfd));
    HGLRC rc = wglCreateContext(client_dc);
    assert(rc && wglMakeCurrent(client_dc, rc));
    if (!gl_current()->mesa_private) FAIL("%s: no hardware context\n", env->family);
    GLint viewport[4] = {0};
    w32_glGetIntegerv(GL_VIEWPORT, viewport);
    assert(viewport[2] == (GLint)SW && viewport[3] == (GLint)SH);
    printf("%s: Mesa vendor=%s renderer=%s\n", env->family, w32_glGetString(GL_VENDOR), w32_glGetString(GL_RENDERER));
    w32_glEnable(GL_DEPTH_TEST); w32_glDepthFunc(GL_LEQUAL);
    GLuint textures[2];
    w32_glGenTextures(2, textures);
    for (unsigned unit = 0; unit < 2; unit++) {
        unsigned side = unit ? 8 : 32;
        uint32_t *data = malloc(side * side * 4);
        assert(data);
        for (unsigned i = 0; i < side * side; i++) data[i] = 0xffffffffu;
        w32_glActiveTextureARB(GL_TEXTURE0_ARB + unit); w32_glBindTexture(GL_TEXTURE_2D, textures[unit]);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        w32_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        w32_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        w32_glEnable(GL_TEXTURE_2D);
        free(data);
    }
    w32_glActiveTextureARB(GL_TEXTURE0_ARB);
    for (unsigned frame = 0; frame < 6; frame++) {
        w32_glClearColor(0, 0, 1, 1);
        w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        triangle();
        GLenum error = w32_glGetError();
        if (error) FAIL("%s: GL error=0x%x before swap %u\n", env->family, error, frame);
        assert(w32_gl_swap(client_dc));
        struct cm_cost cost;
        cm_get_cost(gl_mesa_context(gl_current()), &cost);
        if (cost.error || cost.fallback_mask) FAIL("%s: frame %u: error %d fallback %u\n", env->family, frame, cost.error,
                                                   cost.fallback_mask);
    }
    /* Every swap is one PRESENT, the server's DRI2 copy of the client's
     * back buffer into its front at the lease's origin: the triangle's
     * lower-left half (window coordinates; the front's row 0 is the top)
     * is the modulated colour, the corner the clear colour, and the
     * desktop beside the lease keeps its pixels. */
    uint32_t inside = rgb(SW / 2u - 16u, SH / 2u + 16u), corner = rgb(SW - 4u, 4u), beside = rgb(SW + 8u, 4u);
    if (presents_seen != 6 || corner != 0x0000ffu || inside == 0x0000ffu || inside == desktop || beside != desktop)
        FAIL("%s frames: presents %u corner %06x inside %06x beside %06x desktop %06x\n", env->family, presents_seen,
             corner, inside, beside, desktop);
    uint32_t readback = 0;
    w32_glReadPixels(4, SH - 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &readback);
    assert(w32_glGetError() == GL_NO_ERROR && (readback & 0xffffff) == 0xff0000u);   /* RGBA bytes: blue in byte 2 */
    printf("%s: 6 full-screen swaps presented through the X server's DRI2 copy, corner %06x inside %06x, the desktop "
           "beside the lease kept PASS\n", env->family, corner, inside);
    /* Share group: a second context on the same lease and device. */
    HGLRC peer = wglCreateContext(client_dc);
    assert(peer && wglShareLists(rc, peer));
    assert(wglMakeCurrent(client_dc, peer) && w32_glIsTexture(textures[0]));
    w32_glViewport(0, 0, SW, SH); w32_glBindTexture(GL_TEXTURE_2D, textures[0]); w32_glEnable(GL_TEXTURE_2D);
    w32_glClearColor(0, 1, 0, 1); w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    triangle();
    assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(client_dc));
    if (presents_seen != 7 || rgb(SW - 4u, 4u) != 0x00ff00u) FAIL("%s share group: presents %u corner %06x\n",
                                                                   env->family, presents_seen, rgb(SW - 4u, 4u));
    assert(wglMakeCurrent(client_dc, rc) && wglDeleteContext(peer));
    w32_glDeleteTextures(2, textures);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    if (env->service->drm) FAIL("%s: the client's DRM file outlived its last context\n", env->family);
    env->presents = presents_seen;
    /* The windowed context: its swaps are PRESENT_WINDOW of the front
     * plane through the real kernel table, the server's copy through the
     * window's clip (a WindowRec at (100, 50) clipped to the two boxes). */
    assert(!drm_window_open_refused(env->service));
    window_model_case(env->family, client_dc, env->service, NULL, 0);
    {
        uint32_t top_right = rgb(100u + 600u, 50u + 20u), bottom_left = rgb(100u + 10u, 50u + 470u);
        uint32_t covered = rgb(100u + 600u, 50u + 400u), outside = rgb(900u, 700u);
        uint32_t left_edge = rgb(99u, 300u), inside_edge = rgb(100u, 300u);
        if (top_right != 0x0000ffu || bottom_left != 0xff0000u || covered != desktop || outside != desktop ||
            left_edge != desktop || inside_edge != 0xff0000u)
            FAIL("%s window frame: top right %06x bottom left %06x covered %06x outside %06x edge %06x/%06x desktop %06x\n",
                 env->family, top_right, bottom_left, covered, outside, left_edge, inside_edge, desktop);
        env->window_frames = window_model.presents;
        printf("%s: the window's frame in its two boxes of the scanned-out front through the server's clipped copy, "
               "the covered part and the desktop untouched PASS\n", env->family);
    }
    /* Single buffer: glFlush presents the front buffer. */
    assert(DeleteDC(client_dc));
    client_dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(client_dc);
    pfd = (PIXELFORMATDESCRIPTOR){.nSize = 40, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = 32, .cDepthBits = 24};
    format = ChoosePixelFormat(client_dc, &pfd);
    assert(format && SetPixelFormat(client_dc, format, &pfd));
    rc = wglCreateContext(client_dc);
    assert(rc && wglMakeCurrent(client_dc, rc) && gl_current()->mesa_private);
    GLboolean double_buffer = 1;
    w32_glGetBooleanv(GL_DOUBLEBUFFER, &double_buffer);
    assert(!double_buffer);
    unsigned presents = presents_seen;
    w32_glViewport(0, 0, SW, SH); w32_glClearColor(1, 1, 0, 1); w32_glClear(GL_COLOR_BUFFER_BIT); w32_glFlush();
    assert(w32_glGetError() == GL_NO_ERROR);
    if (presents_seen < presents + 1 || rgb(SW - 4u, 4u) != 0xffff00u || rgb(SW + 8u, 4u) != desktop)
        FAIL("%s single buffer: presents %u -> %u, corner %06x beside %06x\n", env->family, presents, presents_seen,
             rgb(SW - 4u, 4u), rgb(SW + 8u, 4u));
    env->single_presents = presents_seen - presents;
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !env->service->drm);
    printf("%s: single buffer, glFlush presents the front buffer through the server PASS\n", env->family);
    /* The client's GTT maps (libdrm's map_gtt of tiled objects), every one ended. */
    const struct aph_stats *maps = aph_stats();
    if (!maps->maps || maps->maps != maps->unmaps || maps->live || maps->failure)
        FAIL("%s GTT maps: %u made, %u ended, %u live, failure %s\n", env->family, maps->maps, maps->unmaps, maps->live,
             maps->failure ? maps->failure : "-");
    env->maps = maps->maps; env->unmaps = maps->unmaps; env->aperture_pages = maps->aperture_pages;
    assert(sizeof(void *) == 4 && drm_model.refs && drm_model.ioctl_refs && drm_model.replies && !drm_model.controls);
    assert(DeleteDC(client_dc));
    test_reset();
    return 0;
}
