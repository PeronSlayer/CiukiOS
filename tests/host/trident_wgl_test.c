/* SPDX-License-Identifier: MIT
 * fx-tridentxp round 10: the production WGL front end (sdk/win32/opengl32: mesa.c, module.c, present.c, context.c, the
 * generated dispatch) with the real Trident GL module (sdk/mesa-historical/trident_module.c over the Mesa 6.5.3 trident
 * client, the X-less loader trident_gl.c and the client library) behind it, on the model of the kernel's session
 * (tests/host/trident_kernel_model.h: the REAL owner and Blade/XP verify provider, the chip models executing every
 * verified stream). As s3v_wgl_test.c (fx-gpuhist round 21) and riva_wgl_test.c (round 22) do for their families. The
 * module's cm_* symbols are renamed trident_cm_* (the host binary has the classic module's own cm_* names: here a fake
 * classic adapter that, like sdk/mesa/device.c, opens the DRM device, finds no cm_driver for family 21 and closes it
 * again) and loaded through module.c's host loader hooks. One scenario per process, argv[1]:
 *   window-blade16   a 16-bit window drawable of a 5:6:5 desktop on a CyberBlade i1 (8500)
 *   window-xp15      the same on a 5:5:5 desktop on a CyberBlade XP (8820): the kernel converts the presented boxes
 *   window-xp32      a 32-bit window drawable of a 32 bpp desktop on a Blade XP (9910)
 *   window-blade32   the same on a Blade3D (9880)
 * Round 11: at 32 bpp a double-buffered context of gdi32's format 1 (XRGB8888, Z16) is served by the hardware with
 * the layout's 24-bit depth buffer (GL_DEPTH_BITS 24, the Z test on the engine), and the single-buffered step below
 * (gdi32 offers single buffering with Z16 only) runs at 32 bpp too; before round 11 both went to the software provider.
 * Each: a double-buffered context's frame is PRESENT_WINDOW of the back plane (no kernel SWAP); then
 * glDrawBuffer(GL_FRONT) and glFlush: the front-buffer picture is visible in the window's boxes after the flush, as GL
 * requires (opengl32 presents a front-buffer flush, mesa.c gl_mesa_dispatch); then a single-buffered window context is
 * served by the hardware (no software provider, the region kept): its glFlush and its SwapBuffers show its picture.
 * Nothing outside the boxes changes, and the screen plane is never transferred (the model refuses it with EPERM). */
#undef NDEBUG
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
/* the kernel model and the chip models first: the Win32 headers below define short macros their code uses as names */
#include "sdk/mesa/device.h"
#include "src/kernel/drivers/video/historical/trident_3d_owner.h"
#include "tests/host/gpuhist_trident_i1model.h"
#include "tests/host/gpuhist_trident_xpmodel.h"
#include "tests/host/trident_kernel_model.h"
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#include "tests/host/win32/gdi32/support.h"
#include "sdk/mesa/ciuki_mesa.h"
#include <w32/display_lease.h>

const char *gl_module_name(void);
int gl_module_selected(void);

#define SCREEN_W 320u
#define SCREEN_H 240u
#define WIN_W 160u
#define WIN_H 120u
#define WIN_X 41
#define WIN_Y 30
static struct {
    HDC dc;
    unsigned desktop_bits;
    unsigned classic_opens, classic_probes, loads, unloads, present_calls, plane_calls, window_calls, refusals;
    unsigned window_requests, window_swapping, window_releases;
} t;

/* ---- the Win32 services the front end asks (as the other WGL host tests) -- */
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *event, const char *module, const char *detail) { (void)event; (void)module; (void)detail; }
void test_gl_diagnostic(const char *line)
{
    if (!strncmp(line, "[gl] module refused", 19)) ++t.refusals;
}
BOOL w32_user_gl_target(DWORD dc, DWORD *v)
{
    if (dc != (DWORD)(uintptr_t)t.dc) return 0;
    v[0] = WIN_W; v[1] = WIN_H; v[2] = 7; v[3] = 0;   /* a captioned window: no lease */
    return 1;
}
int32_t w32_user_gl_window(DWORD dc, DWORD action, DWORD *out)
{
    assert(dc == (DWORD)(uintptr_t)t.dc && action <= 2);
    if (action == 1) { ++t.window_requests; out[0] = WINDOW_TOKEN; out[1] = 9; out[2] = WIN_W; out[3] = WIN_H; }
    if (action == 2) ++t.window_swapping;
    if (!action) ++t.window_releases;
    return 0;
}
BOOL w32_user_gl_damage(DWORD dc) { return dc == (DWORD)(uintptr_t)t.dc; }
BOOL w32_user_display_mode(DWORD *v)
{
    v[0] = SCREEN_W; v[1] = SCREEN_H; v[2] = t.desktop_bits;
    return 1;
}
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    (void)window; (void)w; (void)h; (void)bpp; (void)l;
    abort();                                          /* a window never asks for a lease */
}
void w32_user_display_release(uintptr_t window) { (void)window; }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p) { (void)p; a->result = 1; return 0; }

/* ---- the kernel: every render3d record of the front end ----------------- */
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    assert(a->action == CIUKI_R3D_DRM);
    return exchange(0, a, data);
}

/* ---- module.c's host hooks ---------------------------------------------- */
unsigned gl_test_module_env(const char *name, char *value, unsigned bytes) { (void)name; (void)value; (void)bytes; return 0; }
unsigned gl_test_module_option(char *value, unsigned bytes) { (void)value; (void)bytes; return 0; }
unsigned gl_test_module_registry(const char *path, const char *name, char *value, unsigned bytes)
{ (void)path; (void)name; (void)value; (void)bytes; return 0; }

/* The module as the DLL: its cm_* under trident_cm_*; the present entries counted. */
#define TRI(ret, name, args) extern ret trident_cm_##name args
TRI(void, platform_initialize, (void)); TRI(void, platform_shutdown, (void));
TRI(struct cm_context *, create, (const struct cm_display *, struct cm_context *));
TRI(void, destroy, (struct cm_context *)); TRI(int, make_current, (struct cm_context *));
TRI(int, swap, (struct cm_context *)); TRI(int, finish, (struct cm_context *));
TRI(int, swap_control, (struct cm_context *)); TRI(int, set_swap_interval, (struct cm_context *, int));
TRI(int, wait_swap, (struct cm_context *)); TRI(void *, get_proc, (const char *));
TRI(int, share, (struct cm_context *, struct cm_context *)); TRI(void, error, (unsigned));
TRI(void, get_cost, (struct cm_context *, struct cm_cost *));
TRI(struct cm_device *, device_open, (cm_exchange, void *, const struct ciuki_w32_render3d_args *));
TRI(struct cm_device *, device_probe, (cm_exchange, void *, const struct ciuki_w32_render3d_args *));
TRI(void, device_close, (struct cm_device *));
TRI(struct cm_context *, device_context, (struct cm_device *, struct cm_context *, int, unsigned, unsigned));
TRI(int, device_present, (struct cm_device *)); TRI(int, device_present_plane, (struct cm_device *, unsigned));
TRI(int, device_present_window, (struct cm_device *, unsigned, unsigned[4]));
TRI(int, device_lease_gamma, (const struct cm_device *)); TRI(int, device_window_present, (const struct cm_device *));
TRI(int, device_follow, (struct cm_device *, const struct ciuki_w32_render3d_args *));
TRI(void, device_state, (const struct cm_device *, struct cm_device_status *));
TRI(int, device_can_follow, (const struct cm_device *)); TRI(int, flipped, (struct cm_context *));
static int counted_present(struct cm_device *d) { ++t.present_calls; return trident_cm_device_present(d); }
static int counted_present_plane(struct cm_device *d, unsigned p) { ++t.plane_calls; return trident_cm_device_present_plane(d, p); }
static int counted_present_window(struct cm_device *d, unsigned p, unsigned o[4])
{
    ++t.window_calls;
    return trident_cm_device_present_window(d, p, o);
}
static const struct { const char *name; void *function; } exports[] = {
#define E(n) {"cm_" #n, (void *)trident_cm_##n}
    E(platform_initialize), E(platform_shutdown), E(create), E(destroy), E(make_current), E(swap), E(finish),
    E(swap_control), E(set_swap_interval), E(wait_swap), E(get_proc), E(share), E(error), E(get_cost),
    E(device_open), E(device_probe), E(device_close), E(device_context),
    {"cm_device_present", (void *)counted_present}, {"cm_device_present_plane", (void *)counted_present_plane},
    {"cm_device_present_window", (void *)counted_present_window},
    E(device_lease_gamma), E(device_window_present), E(device_follow), E(device_state), E(device_can_follow),
    E(flipped),
#undef E
};
static char module_handle;
void *gl_test_module_load(const char *name)
{
    if (strcmp(name, "ciukigl-trident.dll")) return 0;
    ++t.loads;
    return &module_handle;
}
void *gl_test_module_symbol(void *m, const char *name)
{
    assert(m == &module_handle);
    for (unsigned i = 0; i < sizeof(exports) / sizeof(exports[0]); i++)
        if (!strcmp(name, exports[i].name)) return exports[i].function;
    return 0;
}
void gl_test_module_free(void *m) { assert(m == &module_handle); ++t.unloads; }

/* mesa.h renames these two for opengl32's own calls (module.h); this unit defines the classic names */
#undef cm_make_current
#undef cm_get_proc
/* ---- the classic adapter: sdk/mesa/device.c's refusal of a family it has no driver for ----------- */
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
int cm_resize(struct cm_context *c, unsigned w, unsigned h) { (void)c; (void)w; (void)h; return -95; }
int cm_get_texture_stats(struct cm_context *c, struct cm_texture_stats *o) { (void)c; memset(o, 0, sizeof(*o)); return 0; }
void *cm_get_proc(const char *n) { (void)n; return 0; }
int cm_share(struct cm_context *a, struct cm_context *b) { (void)a; (void)b; return 0; }
void cm_error(unsigned e) { (void)e; }
void cm_get_cost(struct cm_context *c, struct cm_cost *o) { (void)c; memset(o, 0, sizeof(*o)); }
struct cm_device *cm_device_open(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args r = *a, c;
    ++t.classic_opens;
    r.action = CIUKI_R3D_DRM; r.kind = CIUKI_DRM_OPEN; r.bytes = sizeof(info);
    if (x(o, &r, &info)) return 0;
    c = r; c.kind = CIUKI_DRM_CLOSE; c.bytes = 0;   /* no cm_driver for the family: closed again */
    (void)x(o, &c, 0);
    return 0;
}
struct cm_device *cm_device_probe(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args r = *a;
    ++t.classic_probes;
    r.action = CIUKI_R3D_DRM; r.kind = CIUKI_DRM_QUERY; r.bytes = sizeof(info);
    (void)x(o, &r, &info);
    return 0;
}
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

/* ---- scenes ------------------------------------------------------------- */
static uint32_t window_pixels[WIN_W * WIN_H];
static HDC window_surface_z(int double_buffer, unsigned bits, unsigned depth)
{
    struct w32_dib dib = test_dib(window_pixels, WIN_W, WIN_H, (int)bits, 0, 1);
    HDC dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL |
        (double_buffer ? PFD_DOUBLEBUFFER : 0), .iPixelType = PFD_TYPE_RGBA, .cColorBits = (unsigned char)bits,
        .cDepthBits = (unsigned char)depth};
    assert(dc);
    int format = ChoosePixelFormat(dc, &pfd);
    assert(format && SetPixelFormat(dc, format, &pfd));
    t.dc = dc;
    return dc;
}
static HDC window_surface(int double_buffer, unsigned bits) { return window_surface_z(double_buffer, bits, bits == 32 ? 24 : 16); }
/* The pixel format's own depth (DescribePixelFormat of the DC's format) and the context's GL_DEPTH_BITS. */
static unsigned format_depth(HDC dc)
{
    PIXELFORMATDESCRIPTOR pfd;
    assert(DescribePixelFormat(dc, GetPixelFormat(dc), sizeof pfd, &pfd));
    return pfd.cDepthBits;
}
static int gl_depth_bits(void)
{
    int depth = 0;
    w32_glGetIntegerv(GL_DEPTH_BITS, &depth);
    return depth;
}
/* A clear and a solid triangle over the window's centre, in window coordinates. */
static void scene(float cr, float cg, float cb, float tr, float tg, float tb)
{
    w32_glViewport(0, 0, WIN_W, WIN_H);
    w32_glClearColor(cr, cg, cb, 0);
    w32_glClear(GL_COLOR_BUFFER_BIT);
    w32_glMatrixMode(GL_PROJECTION);
    w32_glLoadIdentity();
    w32_glOrtho(0.0, WIN_W, 0.0, WIN_H, -1.0, 1.0);
    w32_glMatrixMode(GL_MODELVIEW);
    w32_glLoadIdentity();
    w32_glBegin(GL_TRIANGLES);
    w32_glColor3f(tr, tg, tb);
    w32_glVertex3f(WIN_W * 0.1f, WIN_H * 0.1f, 0);
    w32_glVertex3f(WIN_W * 0.9f, WIN_H * 0.1f, 0);
    w32_glVertex3f(WIN_W * 0.5f, WIN_H * 0.9f, 0);
    w32_glEnd();
}
/* Two overlapping triangles under GL_LESS, the farther (red, z 0.5) drawn last: the nearer green one stays. */
static void depth_scene(void)
{
    w32_glViewport(0, 0, WIN_W, WIN_H);
    w32_glClearColor(0, 0, 1, 0);
    w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    w32_glMatrixMode(GL_PROJECTION);
    w32_glLoadIdentity();
    w32_glOrtho(0.0, WIN_W, 0.0, WIN_H, -1.0, 1.0);
    w32_glMatrixMode(GL_MODELVIEW);
    w32_glLoadIdentity();
    w32_glEnable(GL_DEPTH_TEST);
    w32_glDepthFunc(GL_LESS);
    w32_glBegin(GL_TRIANGLES);
    w32_glColor3f(0, 1, 0);
    w32_glVertex3f(WIN_W * 0.1f, WIN_H * 0.1f, 0.5f);
    w32_glVertex3f(WIN_W * 0.9f, WIN_H * 0.1f, 0.5f);
    w32_glVertex3f(WIN_W * 0.5f, WIN_H * 0.9f, 0.5f);
    w32_glColor3f(1, 0, 0);
    w32_glVertex3f(WIN_W * 0.1f, WIN_H * 0.1f, -0.5f);
    w32_glVertex3f(WIN_W * 0.9f, WIN_H * 0.1f, -0.5f);
    w32_glVertex3f(WIN_W * 0.5f, WIN_H * 0.9f, -0.5f);
    w32_glEnd();
    w32_glDisable(GL_DEPTH_TEST);
}
static uint32_t screen_pixel(unsigned x, unsigned y)
{
    uint32_t v = 0;
    memcpy(&v, k.vram + y * k.owner.layout.pitch + x * k.owner.layout.cpp, k.owner.layout.cpp);
    return v;
}
/* Each channel fully on or off, at the desktop's depth (5:5:5, 5:6:5 or XRGB8888). */
static int screen_is(unsigned x, unsigned y, int r, int g, int b)
{
    const uint32_t v = screen_pixel(x, y);
    unsigned R, G, B;
    if (k.bpp == 32) { R = (v >> 16) & 255; G = (v >> 8) & 255; B = v & 255; }
    else if (k.x555) { if (v & 0x8000u) return 0; R = ((v >> 10) & 31) << 3; G = ((v >> 5) & 31) << 3; B = (v & 31) << 3; }
    else { R = ((v >> 11) & 31) << 3; G = ((v >> 5) & 63) << 2; B = (v & 31) << 3; }
    return (r ? R > 200 : R < 40) && (g ? G > 200 : G < 40) && (b ? B > 200 : B < 40);
}
#define CENTRE_X (WIN_X + (int)WIN_W / 2)
#define CENTRE_Y (WIN_Y + (int)WIN_H / 2)
#define EDGE_X (WIN_X + 2)
#define EDGE_Y (WIN_Y + 2)
static int outside_untouched(void)
{
    static const unsigned spots[][2] = {{2, 2}, {WIN_X - 1, CENTRE_Y}, {WIN_X + WIN_W, CENTRE_Y}, {CENTRE_X, WIN_Y + WIN_H}};
    uint32_t marker = 0;
    memset(&marker, 0xa5, k.owner.layout.cpp);
    for (unsigned i = 0; i < sizeof spots / sizeof spots[0]; ++i)
        if (screen_pixel(spots[i][0], spots[i][1]) != marker) return 0;
    return 1;
}

static void scenario_window(unsigned chip, unsigned bits, int x555)
{
    setup(chip, bits, SCREEN_W, SCREEN_H);
    k.x555 = x555;
    k.window_service = 1; k.token = WINDOW_TOKEN;
    k.boxes[0][0] = WIN_X; k.boxes[0][1] = WIN_Y; k.boxes[0][2] = WIN_X + (int)WIN_W; k.boxes[0][3] = WIN_Y + (int)WIN_H;
    k.box_count = 1; k.win_x = WIN_X; k.win_y = WIN_Y;
    t.desktop_bits = bits;
    memset(k.vram, 0xa5, SCREEN_W * SCREEN_H * 4u);   /* the desktop's pixels: an "other" content on the screen plane */

    /* a double-buffered window context: hardware, the window branch */
    HDC dc = window_surface(1, bits);
    HGLRC rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc));
    assert(gl_current()->mesa_private && gl_current()->mesa_window && gl_current()->doublebuffer);
    assert(t.loads == 1 && !strcmp(gl_module_name(), "ciukigl-trident.dll") && gl_module_selected() && !t.refusals);
    assert(k.open && k.token == WINDOW_TOKEN);
    scene(0, 0, 1, 1, 0, 0);
    assert(w32_glGetError() == GL_NO_ERROR);
    assert(w32_gl_swap(dc));
    assert(w32_glGetError() == GL_NO_ERROR && !k.refused && k.submits >= 1);
    /* the swap is the kernel's PRESENT_WINDOW (opengl32 names plane FRONT for it, the kernel copies the window's back
     * plane): no kernel SWAP, no lease present, announced once */
    assert(t.window_calls == 1 && !t.present_calls && !t.plane_calls);
    assert(k.presents == 1 && !k.swaps && t.window_swapping == 1);
    assert(screen_is(CENTRE_X, CENTRE_Y, 1, 0, 0) && screen_is(EDGE_X, EDGE_Y, 0, 0, 1) && outside_untouched());

    /* the front buffer of the double-buffered context: invisible until glFlush, then in the window's box */
    w32_glDrawBuffer(GL_FRONT);
    w32_glBegin(GL_TRIANGLES);
    w32_glColor3f(0, 1, 0);
    w32_glVertex3f(WIN_W * 0.3f, WIN_H * 0.3f, 0);
    w32_glVertex3f(WIN_W * 0.7f, WIN_H * 0.3f, 0);
    w32_glVertex3f(WIN_W * 0.5f, WIN_H * 0.7f, 0);
    w32_glEnd();
    assert(screen_is(CENTRE_X, CENTRE_Y, 1, 0, 0));
    w32_glFlush();
    assert(w32_glGetError() == GL_NO_ERROR && !k.refused);
    assert(t.window_calls == 2 && k.presents == 2 && !k.swaps);
    assert(screen_is(CENTRE_X, CENTRE_Y, 0, 1, 0) && screen_is(EDGE_X, EDGE_Y, 0, 0, 1) && outside_untouched());
    {   /* and glReadPixels of the front buffer reads that picture */
        unsigned char rgb[4] = {0};
        w32_glReadBuffer(GL_FRONT);
        w32_glReadPixels(WIN_W / 2, WIN_H / 2, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, rgb);
        assert(rgb[0] < 40 && rgb[1] > 200 && rgb[2] < 40);
    }
    w32_glDrawBuffer(GL_BACK);
    w32_glReadBuffer(GL_BACK);
    printf("wgl: %04x/%u%s window: front-buffer flush shown (%u presents, %u streams)\n", chip, bits,
           x555 ? " 5:5:5" : "", k.presents, k.submits);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !k.open && DeleteDC(dc));

    if (bits == 32) {
        /* round 11: gdi32's format 1, XRGB8888 with Z16, double buffered: the hardware with the 24-bit buffer */
        const unsigned calls = t.window_calls, refusals = t.refusals;
        dc = window_surface_z(1, 32, 16);
        assert(format_depth(dc) == 16);
        rc = wglCreateContext(dc);
        assert(rc && wglMakeCurrent(dc, rc));
        assert(gl_current()->mesa_private && gl_current()->mesa_window && gl_current()->doublebuffer);
        assert(gl_depth_bits() == 24 && t.refusals == refusals && k.open);
        const unsigned submits = k.submits;
        depth_scene();
        assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(dc));
        assert(!k.refused && k.submits > submits && t.window_calls == calls + 1 && !k.swaps);
        assert(screen_is(CENTRE_X, CENTRE_Y, 0, 1, 0) && screen_is(EDGE_X, EDGE_Y, 0, 0, 1) && outside_untouched());
        printf("wgl: %04x/32 Z16 double-buffered window context on the hardware, GL_DEPTH_BITS 24\n", chip);
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !k.open && DeleteDC(dc));
    }

    /* a single-buffered window context: served by the hardware (round 9 and earlier: the software provider). Since
     * fx-intelops round 6 (lead decision R5-2) gdi32's system formats offer single buffering with a 24-bit Z too
     * (pixelformat.c formats 11-16, as stw_pixelformat.c lists both buffer modes for every depth), so the 32 bpp
     * request for a 24-bit Z takes a 24-bit format, which the Trident module serves with the layout's 24-bit buffer
     * (round 11); at 16 bpp the request is for a 16-bit Z, as before */
    const unsigned releases = t.window_releases, calls = t.window_calls;
    dc = window_surface(0, bits);
    assert(format_depth(dc) == (bits == 32 ? 24u : 16u));
    rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc));
    assert(gl_current()->mesa_private && gl_current()->mesa_window && !gl_current()->doublebuffer);
    assert(t.window_releases == releases && k.open);
    assert(gl_depth_bits() == (bits == 32 ? 24 : 16));
    scene(1, 1, 0, 1, 0, 1);
    assert(screen_is(CENTRE_X, CENTRE_Y, 0, 1, 0));                 /* nothing shown before the flush */
    w32_glFlush();
    assert(w32_glGetError() == GL_NO_ERROR && !k.refused);
    assert(t.window_calls == calls + 1 && !k.swaps);
    assert(screen_is(CENTRE_X, CENTRE_Y, 1, 0, 1) && screen_is(EDGE_X, EDGE_Y, 1, 1, 0) && outside_untouched());
    scene(0, 1, 1, 1, 1, 1);
    assert(w32_gl_swap(dc));                                         /* a single-buffered SwapBuffers shows it too */
    assert(w32_glGetError() == GL_NO_ERROR && !k.refused && t.window_calls == calls + 2 && !k.swaps);
    assert(screen_is(CENTRE_X, CENTRE_Y, 1, 1, 1) && screen_is(EDGE_X, EDGE_Y, 0, 1, 1) && outside_untouched());
    {   /* the Z test of the single-buffered context, on its front buffer */
        const unsigned submits = k.submits;
        depth_scene();
        w32_glFlush();
        assert(w32_glGetError() == GL_NO_ERROR && !k.refused && k.submits > submits);
        assert(screen_is(CENTRE_X, CENTRE_Y, 0, 1, 0) && screen_is(EDGE_X, EDGE_Y, 0, 0, 1) && outside_untouched());
    }
    printf("wgl: %04x/%u%s single-buffered window context on the hardware: %u presents, %u streams, %u refused\n",
           chip, bits, x555 ? " 5:5:5" : "", k.presents, k.submits, k.refused);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !k.open && DeleteDC(dc));
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    assert(argc == 2);
    const char *s = argv[1];
    if (!strcmp(s, "window-blade16")) scenario_window(0x8500, 16, 0);
    else if (!strcmp(s, "window-xp15")) scenario_window(0x8820, 16, 1);
    else if (!strcmp(s, "window-xp32")) scenario_window(0x9910, 32, 0);
    else if (!strcmp(s, "window-blade32")) scenario_window(0x9880, 32, 0);
    else {
        fprintf(stderr, "unknown scenario %s\n", s);
        return 2;
    }
    assert(!failures);
    printf("trident-wgl %s: PASS\n", s);
    return 0;
}
