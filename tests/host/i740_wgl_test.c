/* SPDX-License-Identifier: MIT
 * fx-i740win: the production WGL front end (sdk/win32/opengl32: mesa.c, module.c, present.c, context.c, the generated
 * dispatch) with the real Intel740 GL module (ciukigl-i740.dll's host build: the Mesa 6.5.3 i740 renderer, the shared
 * copied device sdk/mesa/device.c and the cm_* boundary, sdk/mesa-historical/i740/build.py build_host_module,
 * packaged as i740_host_cm_* by tests/host/win32/d3d9/module_family.py and handed to module.c's host loader by
 * module_loader.inc) over the kernel of tests/host/i740_wgl_kernel.c (the REAL DRM frontend i740_3d_drm.c, drm.c,
 * render3d.c and the real session core on the 3D chip model). The classic adapter's names are stubs here, as in
 * s3v_wgl_test.c. One scenario per process (module selection is per process), argv[1]:
 *   lease          a 640x480 16-bit full-screen lease: the QUERY names family 19, ciukigl-i740.dll serves it, a cleared
 *                  frame with a triangle, the swap packet into the front plane (the scanout), PRESENT; the screen shows it
 *   capability     WineD3D's read-only context on the 16 bpp desktop: QUERY only, windowed rendering reported
 *                  (opengl32 gl_caps_window: cm_driver.window_present and gl_module_window16(19))
 *   window         after a capability context selected the module, a 320x240 window drawable at 100,50 of the 16 bpp
 *                  desktop (two visible boxes): opengl32 takes the window branch (gl_module_window16), the module's OPEN
 *                  is the windowed session (private planes), two frames whose swaps are PRESENT_WINDOW of the front plane
 *                  (the swap packet copied the back plane there), every screen pixel compared with the private front
 *                  moved by the window's origin; a moved window; glFlush of a double-buffered context is no frame; a
 *                  single-buffered window context presents its front plane on SwapBuffers
 *   window-first   the same for a process whose FIRST context is the window (the QUERY of the window's size names 19)
 *   recovery       fx-chromefin part 15: the lease's client retired by a recovery stop, the same lease reopened, the
 *                  kept texture's frame drawn again pixel for pixel and a new texture shown
 *   pause          fx-chromefin part 16: a paused lease resumed on its own session with a stream pending, three times */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#include "tests/host/win32/gdi32/support.h"
#include "sdk/mesa/ciuki_mesa.h"
#include "sdk/mesa/device.h"
#include <w32/display_lease.h>
#include "tests/host/i740_wgl_kernel.h"

const char *gl_module_name(void);
int gl_module_selected(void);
HGLRC W32API w32_gl_caps_context(HDC);
BOOL W32API w32_gl_caps_window(HDC);

#define SCREEN_W I740_WGL_SCREEN_W
#define SCREEN_H I740_WGL_SCREEN_H
#define WIN_W 320u
#define WIN_H 240u
static struct {
    HDC dc;
    int window;                         /* USER's answers are the window drawable's (0: a full-screen popup) */
    unsigned window_requests, window_swapping, window_releases, refusals, classic_opens, classic_probes;
} t;

/* ---- the Win32 services the front end asks (as the other WGL host tests) ---- */
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *event, const char *module, const char *detail) { (void)event; (void)module; (void)detail; }
static unsigned lost_records, rebound_records;   /* fx-chromefin part 15: opengl32 mesa.c follow's records */
void test_gl_diagnostic(const char *line)
{
    if (!strncmp(line, "[gl] module refused", 19)) ++t.refusals;
    if (!strncmp(line, "[gl] mesa phase=lost ", 21)) ++lost_records;
    if (!strncmp(line, "[gl] mesa phase=rebound ", 24)) ++rebound_records;
    if (getenv("I740_WGL_VERBOSE")) fputs(line, stderr);
}
BOOL w32_user_gl_target(DWORD dc, DWORD *v)
{
    if (dc != (DWORD)(uintptr_t)t.dc) return 0;
    if (t.window) { v[0] = WIN_W; v[1] = WIN_H; v[2] = 7; v[3] = 0; return 1; }   /* a captioned window: no lease */
    v[0] = SCREEN_W; v[1] = SCREEN_H; v[2] = 7; v[3] = 1;                          /* a full-screen popup */
    return 1;
}
int32_t w32_user_gl_window(DWORD dc, DWORD action, DWORD *out)
{
    assert(t.window && dc == (DWORD)(uintptr_t)t.dc && action <= 2);
    if (action == 1) { ++t.window_requests; out[0] = I740_WGL_WINDOW_TOKEN; out[1] = I740_WGL_GENERATION; out[2] = WIN_W; out[3] = WIN_H; }
    if (action == 2) ++t.window_swapping;
    if (!action) ++t.window_releases;
    return 0;
}
BOOL w32_user_gl_damage(DWORD dc) { return dc == (DWORD)(uintptr_t)t.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0] = SCREEN_W; v[1] = SCREEN_H; v[2] = 16; return 1; }   /* the RGB565 desktop */
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7 && bpp == 16);
    *l = (struct dd_lease){1, I740_WGL_LEASE_TOKEN, I740_WGL_GENERATION, w, h, bpp, w * 2u, 2u};   /* RGB565 */
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p) { (void)p; a->result = 1; return 0; }
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data) { return i740_wgl_exchange(a, data); }
unsigned gl_test_module_env(const char *name, char *value, unsigned bytes) { (void)name; (void)value; (void)bytes; return 0; }
unsigned gl_test_module_option(char *value, unsigned bytes) { (void)value; (void)bytes; return 0; }
unsigned gl_test_module_registry(const char *path, const char *name, char *value, unsigned bytes)
{ (void)path; (void)name; (void)value; (void)bytes; return 0; }

/* ---- the module DLL: the family's host build, cm_* renamed i740_host_cm_* (module_family.py) ---- */
#define D3D_MODULE_DLL "ciukigl-i740.dll"
#define D3D_MODULE_SYMBOL(name) i740_host_##name
#include "tests/host/win32/d3d9/module_loader.inc"

/* ---- the classic adapter's names (opengl32's own units call them; no classic core here) ---- */
void cm_platform_initialize(void) {}
void cm_platform_shutdown(void) {}
struct cm_context *cm_create(const struct cm_display *d, struct cm_context *s) { (void)d; (void)s; return 0; }
void cm_destroy(struct cm_context *c) { (void)c; }
int cm_make_current(struct cm_context *c) { return !c; }
int cm_swap(struct cm_context *c) { (void)c; abort(); }
int cm_finish(struct cm_context *c) { (void)c; abort(); }
int cm_swap_control(struct cm_context *c) { (void)c; return 0; }
int cm_set_swap_interval(struct cm_context *c, int i) { (void)c; (void)i; return -95; }
int cm_wait_swap(struct cm_context *c) { (void)c; return -95; }
int cm_flipped(struct cm_context *c) { (void)c; abort(); }
/* fx-chromefin part 15: module.c's classic table names cm_resize since fx-radeonops round 2 (the retained context's
 * resize, mesa.c resize_drawable); this test's classic stubs predate it, so the binary did not link. No classic context
 * is ever created here (cm_create answers NULL), so it is never called. */
/* fx-vialand: the integration side added the same stub answering -95; the one definition kept aborts, which
 * proves that claim on every run. */
int cm_resize(struct cm_context *c, unsigned w, unsigned h) { (void)c; (void)w; (void)h; abort(); }
int cm_get_texture_stats(struct cm_context *c, struct cm_texture_stats *o) { (void)c; memset(o, 0, sizeof(*o)); return 0; }
void *cm_get_proc(const char *n) { (void)n; return 0; }
int cm_share(struct cm_context *a, struct cm_context *b) { (void)a; (void)b; return 0; }
void cm_error(unsigned e) { (void)e; }
void cm_get_cost(struct cm_context *c, struct cm_cost *o) { (void)c; memset(o, 0, sizeof(*o)); }
struct cm_device *cm_device_open(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a)
{ (void)x; (void)o; (void)a; ++t.classic_opens; return 0; }
struct cm_device *cm_device_probe(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a)
{ (void)x; (void)o; (void)a; ++t.classic_probes; return 0; }
void cm_device_close(struct cm_device *d) { (void)d; }
struct cm_context *cm_device_context(struct cm_device *d, struct cm_context *s, int b, unsigned a, unsigned st)
{ (void)d; (void)s; (void)b; (void)a; (void)st; return 0; }
int cm_device_present(struct cm_device *d) { (void)d; return -5; }
int cm_device_present_plane(struct cm_device *d, unsigned p) { (void)d; (void)p; return -5; }
int cm_device_present_window(struct cm_device *d, unsigned p, unsigned o[4]) { (void)d; (void)p; (void)o; return -5; }
int cm_device_lease_gamma(const struct cm_device *d) { (void)d; return 0; }
int cm_device_window_present(const struct cm_device *d) { (void)d; return 0; }
int cm_device_follow(struct cm_device *d, const struct ciuki_w32_render3d_args *a) { (void)d; (void)a; return -1; }
void cm_device_state(const struct cm_device *d, struct cm_device_status *s) { (void)d; memset(s, 0, sizeof(*s)); }
int cm_device_can_follow(const struct cm_device *d) { (void)d; return 0; }

/* ---- scenes ---- */
static uint16_t pixels[SCREEN_W * SCREEN_H];
static uint16_t window_pixels[WIN_W * WIN_H];
static HDC make_dc(void *memory, unsigned width, unsigned height, int double_buffer)
{
    struct w32_dib dib = test_dib(memory, width, height, 16, 0, 1);
    HDC dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL |
        (double_buffer ? PFD_DOUBLEBUFFER : 0), .iPixelType = PFD_TYPE_RGBA, .cColorBits = 16, .cDepthBits = 16};
    assert(dc);
    int format = ChoosePixelFormat(dc, &pfd);
    assert(format && SetPixelFormat(dc, format, &pfd));
    t.dc = dc;
    return dc;
}
static void scene(unsigned width, unsigned height, float r, float g, float b)
{
    w32_glViewport(0, 0, width, height);
    w32_glClearColor(r, g, b, 0);
    w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    w32_glEnable(GL_DEPTH_TEST);
    w32_glShadeModel(GL_SMOOTH);
    w32_glMatrixMode(GL_PROJECTION);
    w32_glLoadIdentity();
    w32_glOrtho(0.0, width, 0.0, height, -1.0, 1.0);
    w32_glMatrixMode(GL_MODELVIEW);
    w32_glLoadIdentity();
    w32_glBegin(GL_TRIANGLES);
    w32_glColor3f(1, 0, 0); w32_glVertex3f(width * 0.2f, height * 0.2f, 0);
    w32_glColor3f(0, 1, 0); w32_glVertex3f(width * 0.8f, height * 0.25f, 0);
    w32_glColor3f(0, 0, 1); w32_glVertex3f(width * 0.4f, height * 0.8f, 0);
    w32_glEnd();
}
static void expect_module(void)
{
    module_check_loaded();
    assert(gl_module_selected() && !t.refusals && !t.classic_opens);
}
static void counters(const char *where)
{
    const struct i740_wgl_counters *n = i740_wgl_counters();
    printf("wgl: kernel at %s: queries %u opens %u window_opens %u closes %u controls %u submits %u refused %u transfers %u "
           "presents %u plane_presents %u window_presents %u boxes %u batches %u screen_writes %u\n", where, n->queries,
           n->opens, n->window_opens, n->closes, n->controls, n->submits, n->refused, n->transfers, n->presents,
           n->plane_presents, n->window_presents, n->window_boxes, n->batches, n->screen_writes);
}
static void expect_clean(void)
{
    const struct i740_wgl_counters *n = i740_wgl_counters();
    if (n->refused || n->batch_errors || n->violations || n->quarantines)
        fprintf(stderr, "kernel: refused %u batch_errors %u violations %u quarantines %u\n", n->refused, n->batch_errors,
                n->violations, n->quarantines);
    assert(!n->refused && !n->batch_errors && !n->violations && !n->quarantines);
}
/* Every screen pixel: the client's private front at (x - wx, y - wy) inside a box, the untouched desktop elsewhere. */
static unsigned screen_matches(int32_t wx, int32_t wy, const int32_t (*boxes)[4], unsigned count)
{
    unsigned shown = 0;
    for (unsigned y = 0; y < SCREEN_H; ++y)
        for (unsigned x = 0; x < SCREEN_W; ++x) {
            int in = 0;
            for (unsigned i = 0; i < count; ++i)
                in |= (int32_t)x >= boxes[i][0] && (int32_t)y >= boxes[i][1] && (int32_t)x < boxes[i][2] && (int32_t)y < boxes[i][3];
            uint16_t want = in ? i740_wgl_plane(2, x - (unsigned)wx, y - (unsigned)wy) : 0xa5a5u;
            if (i740_wgl_screen(x, y) != want) {
                fprintf(stderr, "screen %u,%u = %04x, want %04x\n", x, y, i740_wgl_screen(x, y), want);
                abort();
            }
            shown += (unsigned)in;
        }
    return shown;
}

static void window_scenario(int first)
{
    static const int32_t boxes[2][4] = {{100, 50, 260, 290}, {260, 50, 420, 170}};
    i740_wgl_window(WIN_W, WIN_H, 100, 50, boxes, 2);
    if (!first) {
        /* WineD3D's capability context selects the module for the process (the QUERY names family 19), then ends */
        HDC dc = make_dc(pixels, SCREEN_W, SCREEN_H, 1);
        HGLRC rc = w32_gl_caps_context(dc);
        assert(rc && wglMakeCurrent(dc, rc) && gl_module_selected() && !t.classic_probes);
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !i740_wgl_session() && DeleteDC(dc));
    }
    t.window = 1;
    HDC dc = make_dc(window_pixels, WIN_W, WIN_H, 1);
    HGLRC rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc));
    struct gl_context *c = gl_current();
    assert(c && c->mesa_private && c->mesa_window && c->doublebuffer && c->sw.rgb565);   /* a hardware window context */
    expect_module();
    const struct i740_wgl_counters *n = i740_wgl_counters();
    assert(i740_wgl_session() == 2 && n->window_opens == 1 && n->family == 19);
    assert(t.window_requests == 1 && !t.window_releases);
    i740_wgl_fill_screen(0xa5a5u);
    scene(WIN_W, WIN_H, 0.2f, 0.4f, 0.6f);
    assert(w32_glGetError() == GL_NO_ERROR);
    assert(w32_gl_swap(dc) && w32_glGetError() == GL_NO_ERROR);
    expect_clean();
    counters("the first window swap");
    /* the swap: the module's stream and swap packet (verified, into the private planes), then PRESENT_WINDOW of FRONT */
    /* one verified stream (the frame and the module's swap packet), the kernel's prologue before it, then the present */
    assert(n->submits == 1 && n->batches == 3 && n->window_presents == 1 && n->window_boxes == 2 && !n->presents &&
           !n->plane_presents);
    assert(t.window_swapping == 1);
    {
        uint16_t clear = i740_wgl_plane(2, 3, 3), corner = i740_wgl_plane(2, WIN_W - 2, 2);
        assert(clear != 0xa5a5u && clear == corner && i740_wgl_plane(2, 3, 3) == i740_wgl_plane(3, 3, 3));
        unsigned shown = screen_matches(100, 50, boxes, 2);
        assert(shown == 160u * 240u + 160u * 120u && n->screen_writes == shown);
        assert(i740_wgl_screen(150, 100) == clear || i740_wgl_screen(150, 100) != 0xa5a5u);
        printf("wgl: i740 window: %u pixels shown in 2 boxes by the kernel's copy, %u streams, clear %04x\n", shown,
               n->submits, clear);
    }
    /* a second frame announces nothing again; the window moves, partly covered: one box at the new place */
    scene(WIN_W, WIN_H, 0.6f, 0.4f, 0.2f);
    assert(w32_gl_swap(dc) && n->window_presents == 2 && t.window_swapping == 1);
    static const int32_t moved[1][4] = {{300, 100, 460, 340}};
    i740_wgl_window(WIN_W, WIN_H, 300, 100, moved, 1);
    i740_wgl_fill_screen(0xa5a5u);
    scene(WIN_W, WIN_H, 0.6f, 0.4f, 0.2f);
    assert(w32_gl_swap(dc) && n->window_presents == 3);
    assert(screen_matches(300, 100, moved, 1) == 160u * 240u);
    expect_clean();
    /* glFlush of a double-buffered window context is no frame */
    {
        unsigned before = n->window_presents;
        w32_glFlush();
        assert(n->window_presents == before);
    }
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !i740_wgl_session() && n->closes >= 1 && DeleteDC(dc));
    /* A single-buffered window context: its front plane is private; glFlush presents it. */
    i740_wgl_window(WIN_W, WIN_H, 100, 50, boxes, 2);
    dc = make_dc(window_pixels, WIN_W, WIN_H, 0);
    rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc));
    c = gl_current();
    assert(c->mesa_private && c->mesa_window && !c->doublebuffer && i740_wgl_session() == 2);
    i740_wgl_fill_screen(0xa5a5u);
    unsigned before = n->window_presents;
    scene(WIN_W, WIN_H, 0.1f, 0.9f, 0.1f);
    w32_glFlush();
    assert(w32_glGetError() == GL_NO_ERROR && n->window_presents == before + 1);
    assert(screen_matches(100, 50, boxes, 2) == 160u * 240u + 160u * 120u);
    expect_clean();
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !i740_wgl_session() && DeleteDC(dc));
    printf("wgl: i740 %s: window branch on the 16 bpp desktop (gl_module_window16), windowed session, PRESENT_WINDOW "
           "of the private front, a moved window, a single-buffered window; no lease present, no refusal\n",
           first ? "window-first" : "window");
}

/* fx-chromefin part 15 (lead decision 1 on the Part 14 report): the same-lease reopen of sdk/mesa/device.c
 * cm_device_follow on the Intel740's own model (the production opengl32 and ciukigl-i740.dll over the real drm.c,
 * render3d.c, i740_3d_drm.c and session core). A live full-screen context draws a textured quad; an accelerator recovery
 * stop closes every DRM client (drm.c drm_close_service -> drm_close_excluded; the frontend's close ends the 3D
 * session) while the program keeps its lease: the same token and generation. The stop wipes the AGP texture memory
 * (0xa5) and the screen. The old client's next request answers EACCES, the device is lost, and the next present opens
 * the same lease again (a new session), writes the touched AGP granules back and tells the family (i740_dri.c rebound:
 * i740_context_lost, every register and buffer record goes again with the next stream). Afterwards the program draws
 * again: the kept texture's frame equals the frame before the stop pixel for pixel, and a texture created now is
 * uploaded to the new session and shown. Without the same-lease reopen no frame is shown again. */
#define TEX 32u
static GLuint recovery_texture(int checker)
{
    static uint8_t texels[TEX * TEX * 4];
    for (unsigned i = 0; i < TEX * TEX; ++i) {
        unsigned odd = ((i % TEX) / 4u + (i / TEX) / 4u) & 1u;
        texels[4 * i] = checker ? (odd ? 255 : 0) : 0;
        texels[4 * i + 1] = checker ? (odd ? 0 : 255) : 0;
        texels[4 * i + 2] = checker ? 0 : 255;
        texels[4 * i + 3] = 255;
    }
    GLuint t = 0;
    w32_glGenTextures(1, &t);
    w32_glBindTexture(GL_TEXTURE_2D, t);
    w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    w32_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, TEX, TEX, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    assert(w32_glGetError() == GL_NO_ERROR);
    return t;
}
static BOOL recovery_frame(HDC dc, GLuint t)
{
    w32_glViewport(0, 0, SCREEN_W, SCREEN_H);
    w32_glClearColor(0.0f, 0.0f, 0.5f, 0);
    w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    w32_glDisable(GL_DEPTH_TEST);
    w32_glMatrixMode(GL_PROJECTION);
    w32_glLoadIdentity();
    w32_glOrtho(0.0, SCREEN_W, 0.0, SCREEN_H, -1.0, 1.0);
    w32_glMatrixMode(GL_MODELVIEW);
    w32_glLoadIdentity();
    w32_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    w32_glEnable(GL_TEXTURE_2D);
    w32_glBindTexture(GL_TEXTURE_2D, t);
    w32_glBegin(GL_QUADS);
    w32_glTexCoord2f(0, 0); w32_glVertex3f(64, 48, 0);
    w32_glTexCoord2f(1, 0); w32_glVertex3f(576, 48, 0);
    w32_glTexCoord2f(1, 1); w32_glVertex3f(576, 432, 0);
    w32_glTexCoord2f(0, 1); w32_glVertex3f(64, 432, 0);
    w32_glEnd();
    w32_glDisable(GL_TEXTURE_2D);
    assert(w32_glGetError() == GL_NO_ERROR);
    return w32_gl_swap(dc);
}
static void recovery_scenario(void)
{
    static uint16_t before[SCREEN_W * SCREEN_H];
    HDC dc = make_dc(pixels, SCREEN_W, SCREEN_H, 1);
    HGLRC rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc) && gl_current()->mesa_private && !gl_current()->mesa_window);
    expect_module();
    const struct i740_wgl_counters *n = i740_wgl_counters();
    assert(i740_wgl_session() == 1 && n->opens == 1);
    GLuint kept = recovery_texture(1);
    for (unsigned f = 0; f < 2; ++f) assert(recovery_frame(dc, kept));
    expect_clean();
    for (unsigned y = 0; y < SCREEN_H; ++y)
        for (unsigned x = 0; x < SCREEN_W; ++x) before[y * SCREEN_W + x] = i740_wgl_screen(x, y);
    /* the texture is on the screen: the quad's checker differs from the clear colour and has two colours */
    uint16_t clear = before[4 * SCREEN_W + 4], a = before[60 * SCREEN_W + 70], b = before[60 * SCREEN_W + 70 + 64];
    assert(a != clear && b != clear && a != b && a != 0xa5a5u && b != 0xa5a5u);
    unsigned opens = n->opens, closes = n->closes, presents = n->presents, lost = lost_records, rebound = rebound_records;
    /* The recovery stop: every client closed, the lease stays. */
    assert(!i740_wgl_recovery_stop() && !i740_wgl_session() && n->closes == closes + 1);
    /* Within two presents the device is lost and reopened on its own lease. */
    for (unsigned f = 0; f < 2 && rebound_records == rebound; ++f) (void)recovery_frame(dc, kept);
    if (rebound_records != rebound + 1 || n->opens != opens + 1)
        fprintf(stderr, "part 15 i740 recovery: lost %u rebound %u opens %u/%u presents %u/%u\n", lost_records - lost,
                rebound_records - rebound, n->opens, opens, n->presents, presents);
    assert(lost_records == lost + 1 && rebound_records == rebound + 1 && n->opens == opens + 1 && i740_wgl_session() == 1);
    /* It draws again: the kept texture's frame equals the frame before the stop, then a new texture. */
    i740_wgl_fill_screen(0xa5a5u);
    unsigned shown = n->presents;
    assert(recovery_frame(dc, kept) && n->presents == shown + 1);
    expect_clean();
    for (unsigned y = 0; y < SCREEN_H; ++y)
        for (unsigned x = 0; x < SCREEN_W; ++x)
            if (i740_wgl_screen(x, y) != before[y * SCREEN_W + x]) {
                fprintf(stderr, "part 15 i740 recovery: screen %u,%u = %04x, before the stop %04x\n", x, y,
                        i740_wgl_screen(x, y), before[y * SCREEN_W + x]);
                abort();
            }
    GLuint fresh = recovery_texture(0);
    i740_wgl_fill_screen(0xa5a5u);
    assert(recovery_frame(dc, fresh) && n->presents == shown + 2);
    expect_clean();
    uint16_t blue = i740_wgl_screen(70, 60);
    assert(blue != a && blue != b && blue != clear && blue != 0xa5a5u && i740_wgl_screen(70 + 64, 60) == blue &&
           i740_wgl_screen(4, 4) == clear);
    w32_glDeleteTextures(1, &kept);
    w32_glDeleteTextures(1, &fresh);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !i740_wgl_session() && n->closes == closes + 2 && DeleteDC(dc));
    counters("the recovery case");
    printf("wgl: i740 recovery stop: same lease reopened (lost %u, rebound %u, opens %u), the kept texture's frame equal "
           "to the frame before the stop, a new texture shown\n", lost_records - lost, rebound_records - rebound,
           n->opens - opens + 1);
}

/* fx-chromefin part 16 (review r7 finding 1): a paused lease resumes on the session it kept. The display composes over
 * the lease: the kernel answers EAGAIN to one PRESENT (display_present.c admission), the device pauses
 * (sdk/mesa/device.c exchange) and the desktop reuses the AGP texture memory (0xa5). The next frame clears to another
 * colour and draws the kept texture's quad, both pending in the program's stream, then a texture created now: its
 * upload is the next lease-bound request and resumes the device (AGES, the replay of the touched granules, the
 * family's rebound only: i740_context_lost, registers and buffers sent again). The pending clear and quad still go
 * with the stream: the resumed frame equals the same frame drawn again afterwards pixel for pixel, the kept texture
 * stays resident (nothing uploaded again), the session is the same (no OPEN, no rebound record). With the split
 * reverted (i740_dri.c reopened's i740_session_lost run on a resume) the resume drops the pending stream: the
 * resumed frame shows the previous frame's clear colour. */
static void pause_frame(HDC dc, float level, GLuint left, GLuint right)
{
    w32_glViewport(0, 0, SCREEN_W, SCREEN_H);
    w32_glClearColor(0.5f * level, 0.0f, 0.5f * level, 0);   /* purple: none of the textures' red, green, blue */
    w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    w32_glDisable(GL_DEPTH_TEST);
    w32_glMatrixMode(GL_PROJECTION);
    w32_glLoadIdentity();
    w32_glOrtho(0.0, SCREEN_W, 0.0, SCREEN_H, -1.0, 1.0);
    w32_glMatrixMode(GL_MODELVIEW);
    w32_glLoadIdentity();
    w32_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    w32_glEnable(GL_TEXTURE_2D);
    for (unsigned q = 0; q < 2; ++q) {
        float x0 = q ? 320.0f : 64.0f, x1 = q ? 576.0f : 320.0f;
        w32_glBindTexture(GL_TEXTURE_2D, q ? right : left);
        w32_glBegin(GL_QUADS);
        w32_glTexCoord2f(0, 0); w32_glVertex3f(x0, 48, 0);
        w32_glTexCoord2f(1, 0); w32_glVertex3f(x1, 48, 0);
        w32_glTexCoord2f(1, 1); w32_glVertex3f(x1, 432, 0);
        w32_glTexCoord2f(0, 1); w32_glVertex3f(x0, 432, 0);
        w32_glEnd();
    }
    w32_glDisable(GL_TEXTURE_2D);
    assert(w32_glGetError() == GL_NO_ERROR);
    (void)w32_gl_swap(dc);
}
static void pause_scenario(void)
{
    static uint16_t resumed[SCREEN_W * SCREEN_H];
    HDC dc = make_dc(pixels, SCREEN_W, SCREEN_H, 1);
    HGLRC rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc) && gl_current()->mesa_private && !gl_current()->mesa_window);
    expect_module();
    const struct i740_wgl_counters *n = i740_wgl_counters();
    assert(i740_wgl_session() == 1 && n->opens == 1);
    GLuint kept = recovery_texture(1);
    for (unsigned f = 0; f < 2; ++f) pause_frame(dc, 0.25f, kept, kept);
    expect_clean();
    unsigned opens = n->opens, closes = n->closes, lost = lost_records, rebound = rebound_records;
    for (unsigned cycle = 0; cycle < 3; ++cycle) {
        float before = 0.25f + 0.25f * (float)cycle, after = before + 0.25f;
        pause_frame(dc, before, kept, kept);
        uint16_t old_clear = i740_wgl_screen(4, 4);
        /* The display composes: one PRESENT answered EAGAIN, the covered AGP memory reused. */
        unsigned pauses = n->pauses, ages = n->ages, presents = n->presents;
        i740_wgl_pause(CIUKI_DRM_PRESENT);
        pause_frame(dc, before, kept, kept);
        assert(n->pauses == pauses + 1 && n->presents == presents && n->ages == ages);
        memset(i740_wgl_agp(), 0xa5, i740_wgl_agp_bytes());
        i740_wgl_fill_screen(0xa5a5u);
        /* The clear and the kept quad wait in the stream; the new texture's upload resumes the device. */
        GLuint fresh = recovery_texture(0);
        pause_frame(dc, after, kept, fresh);
        expect_clean();
        assert(n->ages == ages + 1 && n->presents == presents + 1 && n->opens == opens && n->closes == closes);
        for (unsigned y = 0; y < SCREEN_H; ++y)
            for (unsigned x = 0; x < SCREEN_W; ++x) resumed[y * SCREEN_W + x] = i740_wgl_screen(x, y);
        /* The same frame again, nothing composing: equal pixel for pixel, nothing uploaded. */
        unsigned transfers = n->transfers;
        i740_wgl_fill_screen(0xa5a5u);
        pause_frame(dc, after, kept, fresh);
        expect_clean();
        assert(n->presents == presents + 2 && n->transfers == transfers);
        unsigned differ = 0;
        for (unsigned y = 0; y < SCREEN_H; ++y)
            for (unsigned x = 0; x < SCREEN_W; ++x)
                if (i740_wgl_screen(x, y) != resumed[y * SCREEN_W + x] && !differ++)
                    fprintf(stderr, "part 16 i740 pause cycle %u: screen %u,%u = %04x, resumed frame %04x\n", cycle, x, y,
                            i740_wgl_screen(x, y), resumed[y * SCREEN_W + x]);
        assert(!differ);
        uint16_t clear = resumed[4 * SCREEN_W + 4], a = resumed[60 * SCREEN_W + 70], b = resumed[60 * SCREEN_W + 70 + 32];
        uint16_t blue = resumed[60 * SCREEN_W + 400];
        if (clear == old_clear || a == clear || b == clear || a == b || blue == a || blue == b || blue == clear)
            fprintf(stderr, "part 16 i740 pause cycle %u: clear %04x (before the pause %04x) checker %04x/%04x new %04x\n",
                    cycle, clear, old_clear, a, b, blue);
        assert(clear != old_clear && clear != 0xa5a5u && a != clear && b != clear && a != b && blue != a && blue != b &&
               blue != clear && a != 0xa5a5u && b != 0xa5a5u && blue != 0xa5a5u);
        w32_glDeleteTextures(1, &fresh);
    }
    assert(n->opens == opens && n->closes == closes && lost_records == lost && rebound_records == rebound);
    assert(i740_wgl_session() == 1);
    w32_glDeleteTextures(1, &kept);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !i740_wgl_session() && n->closes == closes + 1 && DeleteDC(dc));
    counters("the pause case");
    printf("wgl: i740 pause: resumed three times on the session it kept (no OPEN, no rebound record), the clear and the "
           "kept quad pending in the stream at the resume shown, each resumed frame equal to the same frame drawn again, "
           "nothing uploaded again\n");
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    assert(argc == 2);
    const char *s = argv[1];
    i740_wgl_reset();
    if (!strcmp(s, "lease")) {
        HDC dc = make_dc(pixels, SCREEN_W, SCREEN_H, 1);
        HGLRC rc = wglCreateContext(dc);
        assert(rc && wglMakeCurrent(dc, rc));
        assert(gl_current()->mesa_private && !gl_current()->mesa_window);
        expect_module();
        assert(i740_wgl_session() == 1);
        scene(SCREEN_W, SCREEN_H, 0.0f, 0.0f, 0.5f);
        assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(dc));
        expect_clean();
        counters("the lease swap");
        const struct i740_wgl_counters *n = i740_wgl_counters();
        assert(n->submits == 1 && n->batches == 2 && n->presents == 1 && !n->window_presents && !n->window_opens);
        /* the front plane is the scanout: the swap packet put the frame on the screen */
        assert(i740_wgl_screen(3, 3) != 0xa5a5u && i740_wgl_screen(3, 3) == i740_wgl_plane(3, 3, 3));
        printf("wgl: i740 lease: %u streams, the frame on the scanout, PRESENT (clear %04x)\n", n->submits, i740_wgl_screen(3, 3));
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !i740_wgl_session() && DeleteDC(dc));
    } else if (!strcmp(s, "capability")) {
        HDC dc = make_dc(pixels, SCREEN_W, SCREEN_H, 1);
        HGLRC rc = w32_gl_caps_context(dc);
        assert(rc && wglMakeCurrent(dc, rc) && gl_current()->mesa_private);
        expect_module();
        assert(!i740_wgl_session() && !i740_wgl_counters()->opens);   /* QUERY only */
        /* WineD3D's CANRENDERWINDOWED on the 16 bpp desktop: the module presents windows, family 19 renders them at 16 bits */
        assert(w32_gl_caps_window(dc) == 1);
        printf("wgl: i740 capability context: QUERY only, gl_caps_window 1 on the 16 bpp desktop\n");
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && DeleteDC(dc));
    } else if (!strcmp(s, "window") || !strcmp(s, "window-first")) {
        window_scenario(!strcmp(s, "window-first"));
    } else if (!strcmp(s, "recovery")) {
        recovery_scenario();   /* fx-chromefin part 15 */
    } else if (!strcmp(s, "pause")) {
        pause_scenario();   /* fx-chromefin part 16 */
    } else {
        fprintf(stderr, "unknown scenario %s\n", s);
        return 2;
    }
    printf("i740-wgl %s: PASS\n", s);
    return 0;
}
