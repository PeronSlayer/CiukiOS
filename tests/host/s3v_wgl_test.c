/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 21 (lead decision 3): the production WGL front end (sdk/win32/opengl32: mesa.c, module.c, present.c,
 * context.c, the generated dispatch) with the real ViRGE GL module (sdk/mesa-historical/s3v_module.c over the original
 * Mesa 6.5.3 s3v client, the X-less loader and the client library) behind it, on the model of the kernel's session
 * (tests/host/s3v_kernel_model.h: the REAL owner, planner, D5 verifier and swap composer; the chip is a VRAM array).
 * As riva_wgl_test.c does for the Riva 128. The module's cm_* symbols are renamed s3v_cm_* (the host binary has the
 * classic module's own cm_* names: here a fake classic adapter that, like sdk/mesa/device.c, opens the DRM device, finds
 * no cm_driver for family 20 and closes it again) and loaded through module.c's host loader hooks. One scenario per
 * process (module selection is per process), argv[1]:
 *   fullscreen     a 16-bit lease on a 5:5:5 mode: the QUERY names family 20 (fx-gpumerge round 4: it selects the module before
 *                  the one OPEN; before, the classic OPEN was refused and closed), the OPEN
 *                  goes through ciukigl-s3v.dll; a clear and a Gouraud triangle (the real verifier accepts the
 *                  stream), the kernel's SWAP (cm_flipped: nothing presented), the screen plane checked
 *   other-family   the same lease with a QUERY that names another family: round 25, the lease is admitted (no 5:5:5 refusal;
 *                  the kernel converts) and that family's own adapter is asked, the software provider draws here
 *   capability     WineD3D's read-only context: QUERY only, no kernel session
 *   window         a 16-bit window drawable of a 15/16-bit desktop (lead decision 1 of round 21), after a capability
 *                  context selected the module: opengl32 takes the window branch (the display's family renders at the desktop
 *                  depth), the module's plain OPEN is refused and repeated as the windowed one, a double-buffered context on the
 *                  drawable's own box, the swap as CIUKI_DRM_PRESENT_WINDOW (no kernel SWAP, no PRESENT), the picture in the
 *                  desktop's boxes only, a moved window, a single-buffered window context kept off the hardware
 *   window-first   round 21 (lead decision 2): the same for a process whose FIRST context is a window
 *   window-other-family  a window whose display family has no 16-bit window (family 22, the Voodoo board): no region is asked of USER, the software provider
 *   window-no-mode USER reports no desktop mode: the software provider
 */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#include "tests/host/win32/gdi32/support.h"
#include "sdk/mesa/ciuki_mesa.h"
#include "sdk/mesa/device.h"
#include <w32/display_lease.h>
#include "src/kernel/drivers/video/historical/s3v_3d_owner.h"
#include "tests/host/s3v_kernel_model.h"

const char *gl_module_name(void);
int gl_module_selected(void);
HGLRC W32API w32_gl_caps_context(HDC);   /* context.c: Wine's private capability context */

#define WIN_W 320u
#define WIN_H 240u
static struct {
    HDC dc;
    int format555, no_flipped;
    unsigned classic_opens, classic_probes, loads, unloads, present_calls, plane_calls, window_calls, refusals;
    int window_bits;                    /* USER's answers are a window drawable's, on a desktop of this depth (0: a lease) */
    int no_mode;                        /* USER reports no desktop mode */
    unsigned window_requests, window_swapping, window_releases;
    unsigned opens_refused_plain;       /* plain OPENs of the window drawable the kernel model refused */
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
    if (t.window_bits) { v[0] = WIN_W; v[1] = WIN_H; v[2] = 7; v[3] = 0; return 1; }   /* a captioned window: no lease */
    v[0] = SCREEN_W; v[1] = SCREEN_H; v[2] = 7; v[3] = 1;                                              /* eligible: a full-screen popup */
    return 1;
}
/* USER's GPU window region (user32 paint.c w32_user_gl_window): 1 asks for the client area (handle, framebuffer generation,
 * width, height), 2 says the first GPU swap happened, 0 gives the region back */
int32_t w32_user_gl_window(DWORD dc, DWORD action, DWORD *out)
{
    assert(t.window_bits && dc == (DWORD)(uintptr_t)t.dc && action <= 2);
    if (action == 1) { ++t.window_requests; out[0] = WINDOW_TOKEN; out[1] = 7; out[2] = WIN_W; out[3] = WIN_H; }
    if (action == 2) ++t.window_swapping;
    if (!action) ++t.window_releases;
    return 0;
}
BOOL w32_user_gl_damage(DWORD dc) { return dc == (DWORD)(uintptr_t)t.dc; }
BOOL w32_user_display_mode(DWORD *v)
{
    if (t.no_mode) return 0;
    v[0] = SCREEN_W; v[1] = SCREEN_H; v[2] = 16;
    return 1;
}
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7 && bpp == 16);
    /* CIUKI_PRESENT_XRGB1555 (3) on the 5:5:5 mode, RGB565 (2) on 5:6:5 */
    *l = (struct dd_lease){1, LEASE_TOKEN, 7, w, h, bpp, w * 2u, t.format555 ? 3u : 2u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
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

/* The module as the DLL: its cm_* under s3v_cm_*; the present entries counted. */
#define S3V(ret, name, args) extern ret s3v_cm_##name args
S3V(void, platform_initialize, (void)); S3V(void, platform_shutdown, (void));
S3V(struct cm_context *, create, (const struct cm_display *, struct cm_context *));
S3V(void, destroy, (struct cm_context *)); S3V(int, make_current, (struct cm_context *));
S3V(int, swap, (struct cm_context *)); S3V(int, finish, (struct cm_context *));
S3V(int, swap_control, (struct cm_context *)); S3V(int, set_swap_interval, (struct cm_context *, int));
S3V(int, wait_swap, (struct cm_context *)); S3V(void *, get_proc, (const char *));
S3V(int, share, (struct cm_context *, struct cm_context *)); S3V(void, error, (unsigned));
S3V(void, get_cost, (struct cm_context *, struct cm_cost *));
S3V(struct cm_device *, device_open, (cm_exchange, void *, const struct ciuki_w32_render3d_args *));
S3V(struct cm_device *, device_probe, (cm_exchange, void *, const struct ciuki_w32_render3d_args *));
S3V(void, device_close, (struct cm_device *));
S3V(struct cm_context *, device_context, (struct cm_device *, struct cm_context *, int, unsigned, unsigned));
S3V(int, device_present, (struct cm_device *)); S3V(int, device_present_plane, (struct cm_device *, unsigned));
S3V(int, device_present_window, (struct cm_device *, unsigned, unsigned[4]));
S3V(int, device_lease_gamma, (const struct cm_device *)); S3V(int, device_window_present, (const struct cm_device *));
S3V(int, device_follow, (struct cm_device *, const struct ciuki_w32_render3d_args *));
S3V(void, device_state, (const struct cm_device *, struct cm_device_status *));
S3V(int, device_can_follow, (const struct cm_device *)); S3V(int, flipped, (struct cm_context *));
static int counted_present(struct cm_device *d) { ++t.present_calls; return s3v_cm_device_present(d); }
static int counted_present_plane(struct cm_device *d, unsigned p) { ++t.plane_calls; return s3v_cm_device_present_plane(d, p); }
static int counted_present_window(struct cm_device *d, unsigned p, unsigned o[4]) { ++t.window_calls; return s3v_cm_device_present_window(d, p, o); }
static const struct { const char *name; void *function; } exports[] = {
#define E(n) {"cm_" #n, (void *)s3v_cm_##n}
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
    if (strcmp(name, "ciukigl-s3v.dll")) return 0;
    ++t.loads;
    return &module_handle;
}
void *gl_test_module_symbol(void *m, const char *name)
{
    assert(m == &module_handle);
    if (t.no_flipped && !strcmp(name, "cm_flipped")) return 0;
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
static HDC surface(int double_buffer) { return make_dc(pixels, SCREEN_W, SCREEN_H, double_buffer); }
static HDC window_surface(int double_buffer) { return make_dc(window_pixels, WIN_W, WIN_H, double_buffer); }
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
static void expect_module_session(void)
{
    assert(t.loads == 1 && !strcmp(gl_module_name(), "ciukigl-s3v.dll") && gl_module_selected());
    assert(t.refusals == 0);
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    assert(argc == 2);
    const char *s = argv[1];
    t.format555 = 1;
    t.no_flipped = !strcmp(s, "no-flipped");
    if (!strcmp(s, "fullscreen") || !strcmp(s, "no-flipped")) {
        model_reset(0);
        HDC dc = surface(1);
        HGLRC rc = wglCreateContext(dc);
        assert(rc && wglMakeCurrent(dc, rc));
        assert(gl_current()->mesa_private);                       /* a hardware context, not the software provider */
        expect_module_session();
        /* fx-gpumerge round 4 (fx-i740 round 6's selection): the first device's read-only QUERY names family 20 and
         * ciukigl-s3v.dll is selected before its one OPEN, the open session (no classic OPEN refused and closed any more;
         * round 25: no 5:5:5 admission QUERY) */
        assert(t.classic_opens == 0 && k.open && k.closed_count == 0);
        scene(SCREEN_W, SCREEN_H, 1.0f, 0.0f, 0.0f);
        {
            unsigned error = w32_glGetError();
            if (error) fprintf(stderr, "GL error 0x%x after the scene\n", error);
            assert(!error);
        }
        assert(w32_gl_swap(dc));
        {
            unsigned error = w32_glGetError();
            if (error) fprintf(stderr, "GL error 0x%x after the swap (submits %u refused %u swaps %u)\n", error, k.submits, k.refused, k.swaps);
            assert(!error);
        }
        assert(k.submits >= 1 && k.refused == 0 && k.packets >= 1 && k.bad_index == 0);
        /* round 21: glClear(COLOR|DEPTH) is the hardware's: one Rectangle Fill per plane, verified, executed by the chip model */
        assert(k.fills == 2 && k.fill_pixels == 2u * SCREEN_W * SCREEN_H);
        /* the module's swap is the kernel's SWAP (cm_flipped answered 1: nothing presented), unless the export is absent */
        if (t.no_flipped) assert(t.present_calls >= 1 && !t.plane_calls && !t.window_calls);
        else assert(!t.present_calls && !t.plane_calls && !t.window_calls);
        assert(k.swaps == 1);
        {
            unsigned short clear = pixel(k.owner.layout.back, 5, 5);
            printf("wgl: ViRGE frame: %u streams, %u packets, clear %04x reached the screen plane\n", k.submits, k.packets, clear);
            assert(clear != 0xa5a5 && pixel(0, 5, 5) == clear && pixel(0, SCREEN_W - 1, SCREEN_H - 1) == pixel(k.owner.layout.back, SCREEN_W - 1, SCREEN_H - 1));
            assert(pixel(k.owner.layout.depth, 7, 7) != 0xa5a5);
        }
        {
            const char *version = (const char *)w32_glGetString(GL_VERSION);
            assert(version && version[0]);
            printf("wgl: GL_VERSION \"%s\" GL_RENDERER \"%s\"\n", version, (const char *)w32_glGetString(GL_RENDERER));
        }
        /* glFlush on the front buffer of a double-buffered context is not a frame: nothing swaps */
        {
            unsigned before = k.swaps;
            w32_glFlush();
            assert(k.swaps == before);
        }
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
        assert(!k.open && k.closed_count == 1);                   /* the last context closed the session */
        assert(DeleteDC(dc));
    } else if (!strcmp(s, "other-family")) {
        model_reset(0);
        k.family = 1;                                             /* a classic family answers the QUERY */
        HDC dc = surface(1);
        HGLRC rc = wglCreateContext(dc);
        assert(rc && wglMakeCurrent(dc, rc));
        /* round 25 (lead decision 5): opengl32 no longer refuses the 5:5:5 lease for a 5:6:5 family (the kernel converts
         * the frame's layout after the family's present, drm.c drm_present_convert): the lease is admitted and the family's
         * own adapter is asked (one classic OPEN); this model serves no family 1, so the software provider draws */
        assert(!gl_current()->mesa_private);
        assert(!k.open && !t.loads && t.classic_opens == 1 && !k.submits);
        assert(!gl_mesa_lease_refusal);
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && DeleteDC(dc));
    } else if (!strcmp(s, "window") || !strcmp(s, "window-first") || !strcmp(s, "window-other-family") ||
               !strcmp(s, "window-no-mode")) {
        const int first = !strcmp(s, "window-first");
        const int software = !strcmp(s, "window-other-family") || !strcmp(s, "window-no-mode");
        static const int32_t boxes[2][4] = {{100, 50, 260, 290}, {300, 50, 420, 150}};
        model_reset(1);
        k.win_x = 100; k.win_y = 50;
        k.box_count = 2;
        memcpy(k.boxes, boxes, sizeof(boxes));
        if (!first && !software) {
            /* WineD3D's capability context selects the module for the process (the QUERY names family 20), then ends */
            HDC dc = surface(1);
            HGLRC rc = w32_gl_caps_context(dc);
            /* fx-gpumerge round 4: the selecting QUERY loads the module before any probe of the classic adapter */
            assert(rc && wglMakeCurrent(dc, rc) && t.classic_probes == 0 && t.loads == 1 && gl_module_selected());
            assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !k.open && DeleteDC(dc));
        }
        t.window_bits = 16;
        t.no_mode = !strcmp(s, "window-no-mode");
        if (!strcmp(s, "window-other-family")) k.family = 22; /* round 25: a family that gets no 16-bit window: the Voodoo board (GL_MODULE_FAMILY_VOODOO 22, renumbered from 15; no kernel window present, module.h gl_module_window16); SiS 300 (3) and Unichrome (5) present 16-bit windows since round 25 */
        HDC dc = window_surface(1);
        HGLRC rc = wglCreateContext(dc);
        assert(rc && wglMakeCurrent(dc, rc));
        if (software) {
            assert(!gl_current()->mesa_private && !gl_current()->mesa_window && !t.loads && !k.open && !t.classic_opens);
            assert(!t.window_requests && !t.window_releases && !k.submits);
            assert(gl_mesa_lease_refusal && !strcmp(gl_mesa_lease_refusal, "window"));
            printf("wgl: %s: software provider\n", s);
            assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && DeleteDC(dc));
        } else {
            assert(gl_current()->mesa_private && gl_current()->mesa_window && gl_current()->doublebuffer);
            assert(gl_current()->sw.rgb565);
            expect_module_session();
            /* the module's own OPEN: the drawable's token, windowed from the first stream (the plain OPEN was refused) */
            assert(k.open && k.window_service && k.token == WINDOW_TOKEN && t.classic_opens == (first ? 1u : 0u));
            assert(t.window_requests >= 1 && t.window_releases == 0);
            memset(k.vram, 0xa5, sizeof(k.vram));
            scene(WIN_W, WIN_H, 0.2f, 0.4f, 0.6f);
            assert(w32_glGetError() == GL_NO_ERROR);
            assert(w32_gl_swap(dc));
            assert(w32_glGetError() == GL_NO_ERROR && k.refused == 0 && k.submits >= 1);
            /* the swap is the kernel's PRESENT_WINDOW: no kernel SWAP, no lease present, announced once */
            assert(t.window_calls == 1 && !t.present_calls && !t.plane_calls && k.presents == 1 && k.swaps == 1);
            assert(t.window_swapping == 1);
            /* the window's own planes are cleared by the hardware, the window's size and no more */
            assert(k.fills == 2 && k.fill_pixels == 2u * WIN_W * WIN_H);
            {
                unsigned short clear = pixel(k.owner.layout.back, 3, 3);
                unsigned shown = 0;
                assert(clear != 0xa5a5);
                for (unsigned y = 0; y < SCREEN_H; ++y)
                    for (unsigned x = 0; x < SCREEN_W; ++x) {
                        int in_box = 0;
                        for (unsigned i = 0; i < 2; ++i)
                            in_box |= (int)x >= boxes[i][0] && (int)y >= boxes[i][1] && (int)x < boxes[i][2] && (int)y < boxes[i][3];
                        if (in_box) {
                            assert(pixel(0, x, y) == pixel(k.owner.layout.back, x - 100u, y - 50u));
                            ++shown;
                        } else assert(pixel(0, x, y) == 0xa5a5u);
                    }
                printf("wgl: ViRGE window: %u pixels shown in 2 boxes, %u streams, clear %04x\n", shown, k.submits, clear);
                assert(shown == 160u * 240u + 120u * 100u);
            }
            /* a second frame announces nothing again; the window moves and is covered but for one box: same client, new boxes */
            scene(WIN_W, WIN_H, 0.6f, 0.4f, 0.2f);
            assert(w32_gl_swap(dc) && t.window_calls == 2 && t.window_swapping == 1 && k.refused == 0);
            k.win_x = 300; k.win_y = 100; k.box_count = 1;
            k.boxes[0][0] = 300; k.boxes[0][1] = 100; k.boxes[0][2] = 460; k.boxes[0][3] = 340;
            scene(WIN_W, WIN_H, 0.6f, 0.4f, 0.2f);
            assert(w32_gl_swap(dc) && t.window_calls == 3 && k.refused == 0);
            assert(pixel(0, 300, 100) == pixel(k.owner.layout.back, 0, 0));
            /* glFlush of a double-buffered window context is no frame */
            {
                unsigned calls = t.window_calls;
                w32_glFlush();
                assert(t.window_calls == calls);
            }
            assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !k.open && DeleteDC(dc));
            /* a single-buffered window context: the front plane is the screen, so the module refuses it, the window keeps the
             * software provider and its region goes back */
            dc = window_surface(0);
            rc = wglCreateContext(dc);
            assert(rc && wglMakeCurrent(dc, rc));
            assert(!gl_current()->mesa_private && !k.open && t.window_releases == 1);
            printf("wgl: single-buffered window context kept off the hardware (region released: %u)\n", t.window_releases);
            assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && DeleteDC(dc));
        }
    } else if (!strcmp(s, "capability")) {
        model_reset(0);
        HDC dc = surface(1);
        HGLRC rc = w32_gl_caps_context(dc);
        assert(rc && wglMakeCurrent(dc, rc));
        assert(t.classic_probes == 0 && t.loads == 1 && !k.open);   /* QUERY only (fx-gpumerge round 4: the selecting QUERY, then the module's probe) */
        assert(gl_current()->mesa_private);
        {
            const char *version = (const char *)w32_glGetString(GL_VERSION);
            assert(version && version[0]);
        }
        assert(w32_glGetError() == GL_NO_ERROR);
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !k.open && DeleteDC(dc));
    } else {
        fprintf(stderr, "unknown scenario %s\n", s);
        return 2;
    }
    assert(!failures);
    printf("s3v-wgl %s: PASS\n", s);
    return 0;
}
