/* SPDX-License-Identifier: MIT
 * Round 17: the production WGL front end (sdk/win32/opengl32: mesa.c, module.c, present.c, context.c,
 * the generated dispatch) with the real Riva 128 GL module (sdk/utah-historical riva_module.c, the
 * whole Utah-GLX closure, riva_wire.c and the client library) behind it, on the model of the kernel's
 * 3D session (tests/host/riva_kernel_model.h). An i686 build, as the other WGL kernel tests
 * (mesa_i915_wgl_kernel_test.c): the 3.3 server records of the module are 32-bit. The module's
 * cm_* symbols are renamed riva_cm_* (the host binary has the classic module's own cm_* names: here
 * a fake classic adapter that, like sdk/mesa/device.c, opens the DRM device, finds no cm_driver for
 * family 16 and closes it again), and loaded through module.c's host loader hooks.
 * One scenario per process (module selection is per process), argv[1]:
 *   fullscreen   a 16-bit lease on a 5:5:5 mode: QUERY names family 16 and opengl32 selects ciukigl-riva128.dll
 *                before its one OPEN (fx-gpumerge round 4: fx-i740 round 6's selection; before, the classic OPEN was
 *                refused and closed and the OPEN repeated through the module); a triangle and a swap
 *                (the original blit, nothing presented: cm_flipped), the front plane checked, a
 *                single-buffer context, a shared second context, destroy and close
 *   other-family the same lease, the kernel naming another family: round 25, no 5:5:5 refusal (the kernel converts),
 *                the family's own adapter is asked (refused here), the software provider serves the context
 *   no-flipped   the module does not export cm_flipped (optional): the swap's present is asked of
 *                the module (cm_device_present), the frame is still correct
 *   capability   WineD3D's read-only context (w32_gl_caps_context): QUERY only, a context of the
 *                module without hardware work, no kernel session opened
 *   window       round 21: a 16-bit window drawable (no lease: USER's region, token 0x21) of a 15/16-bit desktop, in a process
 *                whose module is already selected (a capability context came first): opengl32 takes the window branch
 *                because the display's family renders at the desktop depth (a QUERY at the screen size, kept per
 *                size), the module's plain OPEN is refused for want of the windowed request and repeated as that one, a
 *                double-buffered context on the drawable's own box, the swap as CIUKI_DRM_PRESENT_WINDOW (no blit of
 *                the module, no PRESENT), the desktop's boxes verified by the real owner under the model, the picture in
 *                the boxes only; a single-buffered window context is served (round 22: its front buffer is the window's picture)
 *   window-first round 21 (lead decision 2): the same for a process whose FIRST context is a window: the classic adapter's
 *                OPEN is refused, a metadata QUERY of the display names family 16, the OPEN is repeated through the module
 *   window-other-family  a window on a 16-bit desktop whose family has no 16-bit window (the QUERY names family 22, the Voodoo board): no region is asked
 *                of USER, nothing is opened, the software provider serves the window
 *   window-no-mode  USER reports no desktop mode: the window stays on the software provider
 *   window32     round 20's module-level request (format 32 on a 32-bit USER mode: the module's own windowed OPEN with no refused
 *                plain attempt)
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
#include "tests/host/riva_chip_model.h"
#include "tests/host/riva_kernel_model.h"

const char *gl_module_name(void);
int gl_module_selected(void);
HGLRC W32API w32_gl_caps_context(HDC);   /* context.c: Wine's private capability context */

static struct {
    HDC dc;
    const char *scenario;
    int format555, no_flipped;
    unsigned generation;
    unsigned classic_opens, classic_probes, loads, unloads, present_calls, plane_calls, window_calls;
    unsigned module_initialized;
    char last_record[256];
    unsigned refusals;
    int window_bits;                    /* USER's answers are a window drawable's, on a desktop of this depth (0: a lease) */
    int no_mode;                        /* USER reports no desktop mode */
    unsigned window_requests, window_swapping, window_releases;
} t;
#define WIN_W 320u
#define WIN_H 240u

/* ---- the Win32 services the front end asks (as the other WGL host tests) -- */
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *event, const char *module, const char *detail) { (void)event; (void)module; (void)detail; }
void test_gl_diagnostic(const char *line)
{
    if (!strncmp(line, "[gl] module refused", 19)) ++t.refusals;
    snprintf(t.last_record, sizeof(t.last_record), "%s", line);
}
BOOL w32_user_gl_target(DWORD dc, DWORD *v)
{
    if (dc != (DWORD)(uintptr_t)t.dc) return 0;
    if (t.window_bits) { v[0] = WIN_W; v[1] = WIN_H; v[2] = 7; v[3] = 0; return 1; }   /* a captioned window: no lease */
    v[0] = WIDTH; v[1] = HEIGHT; v[2] = 7; v[3] = 1;   /* eligible: a full-screen popup */
    return 1;
}
/* USER's GPU window region (user32 paint.c w32_user_gl_window): 1 asks for the client area (handle, framebuffer
 * generation, width, height), 2 says the first GPU swap happened, 0 gives the region back */
int32_t w32_user_gl_window(DWORD dc, DWORD action, DWORD *out)
{
    assert(t.window_bits && dc == (DWORD)(uintptr_t)t.dc && action <= 2);
    if (action == 1) { ++t.window_requests; out[0] = 0x21; out[1] = t.generation; out[2] = WIN_W; out[3] = WIN_H; }
    if (action == 2) ++t.window_swapping;
    if (!action) ++t.window_releases;
    return 0;
}
BOOL w32_user_gl_damage(DWORD dc) { return dc == (DWORD)(uintptr_t)t.dc; }
/* A window context is as deep as the desktop USER reports: a real Riva 128 3D desktop is 15/16 bit (round 21: opengl32's window branch
 * admits it for this family); window32 keeps round 20's artifice, a 32-bit answer for the module's format-32 window request. */
BOOL w32_user_display_mode(DWORD *v)
{
    if (t.no_mode) return 0;
    v[0] = WIDTH; v[1] = HEIGHT; v[2] = t.window_bits ? (unsigned)t.window_bits : 16u;
    return 1;
}
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7 && bpp == 16);
    /* CIUKI_PRESENT_XRGB1555 (3) on the 5:5:5 mode, RGB565 (2) on 5:6:5 */
    *l = (struct dd_lease){1, 0x77, t.generation, w, h, bpp, w * 2u, t.format555 ? 3u : 2u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p) { (void)p; a->result = 1; return 0; }

/* ---- the kernel: every render3d record of the front end ----------------- */
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    assert(a->action == CIUKI_R3D_DRM);
    return kernel_call(0, a, data);
}

/* ---- module.c's host hooks ---------------------------------------------- */
unsigned gl_test_module_env(const char *name, char *value, unsigned bytes) { (void)name; (void)value; (void)bytes; return 0; }
unsigned gl_test_module_option(char *value, unsigned bytes) { (void)value; (void)bytes; return 0; }
unsigned gl_test_module_registry(const char *path, const char *name, char *value, unsigned bytes)
{ (void)path; (void)name; (void)value; (void)bytes; return 0; }

/* The module as the DLL: its cm_* under riva_cm_*; the present entries counted. */
#define RIVA(ret, name, args) extern ret riva_cm_##name args
RIVA(void, platform_initialize, (void)); RIVA(void, platform_shutdown, (void));
RIVA(struct cm_context *, create, (const struct cm_display *, struct cm_context *));
RIVA(void, destroy, (struct cm_context *)); RIVA(int, make_current, (struct cm_context *));
RIVA(int, swap, (struct cm_context *)); RIVA(int, finish, (struct cm_context *));
RIVA(int, swap_control, (struct cm_context *)); RIVA(int, set_swap_interval, (struct cm_context *, int));
RIVA(int, wait_swap, (struct cm_context *)); RIVA(void *, get_proc, (const char *));
RIVA(int, share, (struct cm_context *, struct cm_context *)); RIVA(void, error, (unsigned));
RIVA(void, get_cost, (struct cm_context *, struct cm_cost *));
RIVA(struct cm_device *, device_open, (cm_exchange, void *, const struct ciuki_w32_render3d_args *));
RIVA(struct cm_device *, device_probe, (cm_exchange, void *, const struct ciuki_w32_render3d_args *));
RIVA(void, device_close, (struct cm_device *));
RIVA(struct cm_context *, device_context, (struct cm_device *, struct cm_context *, int, unsigned, unsigned));
RIVA(int, device_present, (struct cm_device *)); RIVA(int, device_present_plane, (struct cm_device *, unsigned));
RIVA(int, device_present_window, (struct cm_device *, unsigned, unsigned[4]));
RIVA(int, device_lease_gamma, (const struct cm_device *)); RIVA(int, device_window_present, (const struct cm_device *));
RIVA(int, device_follow, (struct cm_device *, const struct ciuki_w32_render3d_args *));
RIVA(void, device_state, (const struct cm_device *, struct cm_device_status *));
RIVA(int, device_can_follow, (const struct cm_device *)); RIVA(int, flipped, (struct cm_context *));
static int counted_present(struct cm_device *d) { ++t.present_calls; return riva_cm_device_present(d); }
static int counted_present_plane(struct cm_device *d, unsigned p) { ++t.plane_calls; return riva_cm_device_present_plane(d, p); }
static int counted_present_window(struct cm_device *d, unsigned p, unsigned o[4]) { ++t.window_calls; return riva_cm_device_present_window(d, p, o); }
static const struct { const char *name; void *function; } exports[] = {
#define E(n) {"cm_" #n, (void *)riva_cm_##n}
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
    if (strcmp(name, "ciukigl-riva128.dll")) return 0;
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
static uint16_t pixels[WIDTH * HEIGHT];
static HDC surface(int double_buffer)
{
    struct w32_dib dib = test_dib(pixels, WIDTH, HEIGHT, 16, 0, 1);
    HDC dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL |
        (double_buffer ? PFD_DOUBLEBUFFER : 0), .iPixelType = PFD_TYPE_RGBA, .cColorBits = 16, .cDepthBits = 16};
    assert(dc);
    int format = ChoosePixelFormat(dc, &pfd);
    assert(format && SetPixelFormat(dc, format, &pfd));
    t.dc = dc;
    return dc;
}
static uint32_t pixels32[WIN_W * WIN_H];
static uint16_t window_pixels16[WIN_W * WIN_H];
static HDC window_surface(int double_buffer)
{
    const int bits = t.window_bits;
    struct w32_dib dib = bits == 16 ? test_dib(window_pixels16, WIN_W, WIN_H, 16, 0, 1) : test_dib(pixels32, WIN_W, WIN_H, 32, 0, 1);
    HDC dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL |
        (double_buffer ? PFD_DOUBLEBUFFER : 0), .iPixelType = PFD_TYPE_RGBA, .cColorBits = bits, .cDepthBits = 16};
    assert(dc);
    int format = ChoosePixelFormat(dc, &pfd);
    assert(format && SetPixelFormat(dc, format, &pfd));
    t.dc = dc;
    return dc;
}
/* a picture larger than the window, in the window's own coordinates */
static void window_picture(void)
{
    w32_glViewport(0, 0, WIN_W, WIN_H);
    w32_glClearColor(0.2f, 0.4f, 0.6f, 0);
    w32_glClear(GL_COLOR_BUFFER_BIT);
    w32_glDisable(GL_DEPTH_TEST);
    w32_glShadeModel(GL_SMOOTH);
    w32_glMatrixMode(GL_PROJECTION);
    w32_glLoadIdentity();
    w32_glOrtho(0.0, WIN_W, 0.0, WIN_H, -1.0, 1.0);
    w32_glMatrixMode(GL_MODELVIEW);
    w32_glLoadIdentity();
    w32_glBegin(GL_TRIANGLES);
    w32_glColor3f(1, 0, 0); w32_glVertex3f(-40, 20, 0);
    w32_glColor3f(0, 1, 0); w32_glVertex3f(360, 60, 0);
    w32_glColor3f(1, 1, 0); w32_glVertex3f(120, 330, 0);
    w32_glEnd();
}
static void triangle(void)
{
    w32_glViewport(0, 0, WIDTH, HEIGHT);
    w32_glClearColor(0, 0, 0, 0);
    w32_glClear(GL_COLOR_BUFFER_BIT);
    w32_glDisable(GL_DEPTH_TEST);
    w32_glShadeModel(GL_SMOOTH);
    w32_glMatrixMode(GL_PROJECTION);
    w32_glLoadIdentity();
    w32_glOrtho(0.0, WIDTH, 0.0, HEIGHT, -1.0, 1.0);
    w32_glMatrixMode(GL_MODELVIEW);
    w32_glLoadIdentity();
    w32_glBegin(GL_TRIANGLES);
    w32_glColor3f(1, 0, 0); w32_glVertex3f(100, 100, 0);
    w32_glColor3f(0, 1, 0); w32_glVertex3f(400, 120, 0);
    w32_glColor3f(0, 0, 1); w32_glVertex3f(200, 380, 0);
    w32_glEnd();
}
static unsigned coverage_of(unsigned base)
{
    unsigned n = 0;
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 0; x < WIDTH; ++x) n += ((unsigned short *)(vram + base + (size_t)y * layout.pitch))[x] != 0;
    return n;
}
static void expect_module_session(void)
{
    assert(t.loads == 1 && !strcmp(gl_module_name(), "ciukigl-riva128.dll") && gl_module_selected());
    assert(t.refusals == 0);
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    assert(argc == 2);
    t.scenario = argv[1];
    const char *s = t.scenario;
    t.generation = 22;
    t.format555 = 1;
    t.no_flipped = !strcmp(s, "no-flipped");
    CHECK(nv3_3d_plan(WIDTH, HEIGHT, 15, WIDTH * 2, 0, VRAM, &layout) == 0);
    vram = calloc(1, VRAM);
    binding = (struct nv3_3d_binding){.owner = 1, .generation = 1, .width = WIDTH, .height = HEIGHT, .bpp = 15,
        .ram_bytes = USABLE, .front = {FRONT, WIDTH * 2}, .back = {BACK, WIDTH * 2}, .depth = {DEPTH, WIDTH * 2},
        .texture_offset = TEXTURE, .texture_bytes = layout.texture_bytes};
    if (!strcmp(s, "fullscreen") || !strcmp(s, "no-flipped")) {
        HDC dc = surface(1);
        HGLRC rc = wglCreateContext(dc);
        assert(rc && wglMakeCurrent(dc, rc));
        assert(gl_current()->mesa_private);                       /* a hardware context, not the software provider */
        expect_module_session();
        /* fx-gpumerge round 4 (fx-i740 round 6's selection, lead decision option (a)): the process's first device asks the
         * kernel with one read-only QUERY, which names family 16, and opens through ciukigl-riva128.dll: no classic OPEN
         * refused and closed any more. Round 25: no QUERY of the 5:5:5 admission (the kernel converts layouts). */
        assert(kernel.queries == 1 && t.classic_opens == 0 && kernel.opens == 1 && kernel.closes == 0 && kernel.open);
        assert(kernel.token == 0x77 && kernel.generation == 22);
        triangle();
        assert(w32_glGetError() == GL_NO_ERROR);
        assert(w32_gl_swap(dc));
        {
            unsigned e = w32_glGetError();
            if (e || rejected_streams || accepted_streams < 1)
                fprintf(stderr, "after swap: GL error 0x%x, streams %u rejected %u capture error %d\n", e, accepted_streams,
                        rejected_streams, -9999);
            assert(!e && rejected_streams == 0 && accepted_streams >= 1);
        }
        {
            unsigned covered = coverage_of(FRONT);
            printf("wgl: front plane coverage %u (analytic 41000), %u streams, %u blits\n", covered, accepted_streams, blits);
            assert(covered > 41000u - 800u && covered < 41000u + 800u);
            assert(!memcmp(vram + FRONT, vram + BACK, (size_t)WIDTH * HEIGHT * 2u) && blits >= 1);
        }
        /* cm_flipped answered 1: no present was asked; without it the module's present is the answer */
        if (t.no_flipped) assert(t.present_calls >= 1 && !t.plane_calls && !t.window_calls);
        else assert(!t.present_calls && !t.plane_calls && !t.window_calls);
        {
            GLint viewport[4] = {0};
            w32_glGetIntegerv(GL_VIEWPORT, viewport);
            assert(viewport[2] == (GLint)WIDTH && viewport[3] == (GLint)HEIGHT);
            const char *version = (const char *)w32_glGetString(GL_VERSION);
            assert(version && version[0]);
            printf("wgl: GL_VERSION \"%s\" GL_RENDERER \"%s\"\n", version, (const char *)w32_glGetString(GL_RENDERER));
        }
        /* a shared second context on the same device */
        {
            HGLRC peer = wglCreateContext(dc);
            assert(peer && wglShareLists(rc, peer));       /* the peer is created sharing (Mesa 3.2 shares at creation) */
            assert(wglMakeCurrent(dc, peer) && gl_current()->mesa_private);
            triangle();
            assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(dc));
            assert(wglMakeCurrent(dc, rc) && wglDeleteContext(peer));
        }
        /* glFlush on the front buffer of a double-buffered context is not a frame: nothing blits */
        {
            unsigned before = blits;
            w32_glFlush();
            assert(blits == before);
        }
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
        assert(!kernel.open && kernel.closes == 1);               /* the last context closed the session */
        assert(DeleteDC(dc));
        /* a single-buffered context on a new session */
        dc = surface(0);
        rc = wglCreateContext(dc);
        assert(rc && wglMakeCurrent(dc, rc) && gl_current()->mesa_private && kernel.open);
        {
            GLboolean double_buffer = 1;
            w32_glGetBooleanv(GL_DOUBLEBUFFER, &double_buffer);
            assert(!double_buffer);
        }
        memset(vram + FRONT, 0, (size_t)layout.pitch * HEIGHT);
        triangle();
        w32_glFlush();
        assert(w32_glGetError() == GL_NO_ERROR && rejected_streams == 0);
        {
            unsigned covered = coverage_of(FRONT);
            printf("wgl: single buffer front coverage %u\n", covered);
            assert(covered > 41000u - 800u && covered < 41000u + 800u);
        }
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !kernel.open && kernel.closes == 2 && kernel.opens == 2);   /* the selected module opens directly now */
        assert(DeleteDC(dc));
    } else if (!strcmp(s, "other-family")) {
        kernel.family = 1;                                         /* a classic family answers the QUERY */
        HDC dc = surface(1);
        HGLRC rc = wglCreateContext(dc);
        assert(rc && wglMakeCurrent(dc, rc));
        /* round 25 (lead decision 5): opengl32 no longer refuses the 5:5:5 lease for a 5:6:5 family (the kernel converts
         * the frame's layout after the family's present, drm.c drm_present_convert): the lease is admitted, the family's own
         * adapter asks the kernel (one classic OPEN, which this model refuses for family 1), the software provider draws */
        assert(!gl_current()->mesa_private);
        /* fx-gpumerge round 4: the first QUERY names family 1, which selects the classic module (no DLL loaded) */
        assert(kernel.queries == 1 && kernel.opens == 1 && !t.loads && t.classic_opens == 1);
        assert(!gl_mesa_lease_refusal);
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && DeleteDC(dc));
    } else if (!strcmp(s, "window") || !strcmp(s, "window-first") || !strcmp(s, "window32") || !strcmp(s, "window-other-family") ||
               !strcmp(s, "window-no-mode")) {
        const int first = !strcmp(s, "window-first");
        const int software = !strcmp(s, "window-other-family") || !strcmp(s, "window-no-mode");
        static const int32_t boxes[2][4] = {{100, 50, 260, 290}, {300, 50, 420, 150}};
        kernel.window_token = 0x21;
        kernel.win.x = 100; kernel.win.y = 50; kernel.win.width = WIN_W; kernel.win.height = WIN_H;
        kernel.win.count = 2; kernel.win.stamp = 3;
        memcpy(kernel.win.box, boxes, sizeof(boxes));
        for (unsigned y = 0; y < HEIGHT; ++y)
            for (unsigned x = 0; x < WIDTH; ++x) *(unsigned short *)(vram + FRONT + (size_t)y * layout.pitch + x * 2u) = 0x2d6bu;
        if (!first && !software) {
            /* WineD3D's capability context selects the module for the process (the QUERY names family 16), then ends */
            HDC dc = surface(1);
            HGLRC rc = w32_gl_caps_context(dc);
            /* fx-gpumerge round 4: the selecting QUERY loads the module before any probe of the classic adapter */
            assert(rc && wglMakeCurrent(dc, rc) && t.classic_probes == 0 && t.loads == 1 && gl_module_selected());
            assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !kernel.opens && DeleteDC(dc));
        }
        t.window_bits = !strcmp(s, "window32") ? 32 : 16;
        t.no_mode = !strcmp(s, "window-no-mode");
        if (!strcmp(s, "window-other-family")) kernel.family = 22; /* round 25: a family that gets no 16-bit window: the Voodoo board (GL_MODULE_FAMILY_VOODOO 22, renumbered from 15; no kernel window present, module.h gl_module_window16); SiS 300 (3) and Unichrome (5) present 16-bit windows since round 25 */
        HDC dc = window_surface(1);
        HGLRC rc = wglCreateContext(dc);
        assert(rc && wglMakeCurrent(dc, rc));
        if (software) {
            /* the window stays on the software provider: no region was asked of USER, nothing opened, no module */
            assert(!gl_current()->mesa_private && !gl_current()->mesa_window && !t.loads && !kernel.opens && !t.classic_opens);
            assert(!t.window_requests && !t.window_releases && !kernel.window_refusals);
            assert(gl_mesa_lease_refusal && !strcmp(gl_mesa_lease_refusal, "window"));
            assert(kernel.queries == (t.no_mode ? 0u : 1u));
            printf("wgl: %s: software provider, %u QUERY\n", s, kernel.queries);
            assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && DeleteDC(dc));
        } else {
            memset(vram + layout.back, 0, layout.texture - layout.back);
            if (!gl_current()->mesa_private || !gl_current()->mesa_window || !gl_current()->doublebuffer)
                fprintf(stderr, "window context: rgb565 %d size %ux%u private %p window %d double %d refusal %s error %d requests %u releases %u classic %u loads %u kernel opens %u refusals %u\n",
                        gl_current()->sw.rgb565, gl_current()->sw.width, gl_current()->sw.height,
                        (void *)gl_current()->mesa_private, gl_current()->mesa_window, gl_current()->doublebuffer,
                        gl_mesa_lease_refusal ? gl_mesa_lease_refusal : "none", gl_mesa_lease_error, t.window_requests, t.window_releases,
                        t.classic_opens, t.loads, kernel.opens, kernel.window_refusals);
            assert(gl_current()->mesa_private && gl_current()->mesa_window && gl_current()->doublebuffer);
            expect_module_session();
            /* the module's own OPEN: the drawable's token, a window of the drawable's size, the request. A 16-bit request is
             * first a plain OPEN, which the kernel refuses (a window drawable asks for the windowed session); a window-first
             * process had the classic adapter's plain OPEN refused before it */
            assert(kernel.open && kernel.windowed && kernel.opens == 1 && kernel.token == 0x21 && kernel.generation == 22);
            assert(t.window_requests >= 1 && t.window_releases == 0);
            assert(kernel.window_refusals == (t.window_bits == 16 ? 1u : 0u) + (first ? 1u : 0u));
            assert(t.classic_opens == (first ? 1u : 0u) && t.loads == 1);
            assert(gl_current()->sw.rgb565 == (t.window_bits == 16));
            /* [the capability context's selecting QUERY and its probe,] the desktop-depth test, [window-first: the first device's
             * selecting QUERY (refused: a plain QUERY of a window-sized request, fx-gpumerge round 4), then the family] */
            assert(kernel.queries == (first ? 3u : t.window_bits == 16 ? 3u : 2u));
            window_picture();
            assert(w32_glGetError() == GL_NO_ERROR);
            assert(w32_gl_swap(dc));
            assert(w32_glGetError() == GL_NO_ERROR && rejected_streams == 0);
            /* the swap is the kernel's PRESENT_WINDOW: no blit of the module, no lease present, announced once */
            assert(t.window_calls == 1 && !t.present_calls && !t.plane_calls && kernel.present_windows == 1 && blits == 2);
            assert(t.window_swapping == 1);
            {
                unsigned shown = 0, inside = 0, outside = 0;
                for (unsigned y = 0; y < HEIGHT; ++y)
                    for (unsigned x = 0; x < WIDTH; ++x) {
                        unsigned short f = *(unsigned short *)(vram + FRONT + (size_t)y * layout.pitch + x * 2u);
                        unsigned short b = *(unsigned short *)(vram + BACK + (size_t)y * layout.pitch + x * 2u);
                        int in_box = 0;
                        for (unsigned i = 0; i < 2; ++i)
                            in_box |= (int)x >= boxes[i][0] && (int)y >= boxes[i][1] && (int)x < boxes[i][2] && (int)y < boxes[i][3];
                        if (b) { if (x < WIN_W && y < WIN_H) ++inside; else ++outside; }
                        if (in_box) { assert(f == *(unsigned short *)(vram + BACK + (size_t)(y - 50u) * layout.pitch + (x - 100u) * 2u)); ++shown; }
                        else assert(f == 0x2d6bu);
                    }
                printf("wgl: window picture %u pixels in the back plane (%u outside the window), %u shown in 2 boxes\n", inside, outside, shown);
                assert(inside >= WIN_W * WIN_H - 64u && !outside && shown == 160u * 240u + 120u * 100u);
            }
            /* the second frame, and the swap announced once */
            window_picture();
            assert(w32_gl_swap(dc) && t.window_calls == 2 && t.window_swapping == 1 && rejected_streams == 0);
            /* the desktop moved the window and covered most of it: the same client, new boxes */
            kernel.win.x = 300; kernel.win.y = 100; kernel.win.count = 1; kernel.win.box[0][0] = 300; kernel.win.box[0][1] = 100;
            kernel.win.box[0][2] = 460; kernel.win.box[0][3] = 340; ++kernel.win.stamp;
            window_picture();
            assert(w32_gl_swap(dc) && t.window_calls == 3 && rejected_streams == 0);
            assert(*(unsigned short *)(vram + FRONT + (size_t)100 * layout.pitch + 300 * 2u) ==
                   *(unsigned short *)(vram + BACK + 0 * layout.pitch + 0));
            /* glFlush of a double-buffered window context is no frame */
            {
                unsigned calls = t.window_calls;
                w32_glFlush();
                assert(t.window_calls == calls);
            }
            assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !kernel.open && kernel.closes == 1 && DeleteDC(dc));
            /* round 22: a single-buffered window context is served by the module: its front buffer is the window's picture (the
             * layout the module's session holds names the back plane for it), drawn and read there, and the flush that shows a
             * front-buffer frame is the same PRESENT_WINDOW the swap is; the desktop's pixels around are never written */
            {
                unsigned releases = t.window_releases, calls = t.window_calls;
                dc = window_surface(0);
                rc = wglCreateContext(dc);
                assert(rc && wglMakeCurrent(dc, rc));
                assert(gl_current()->mesa_private && gl_current()->mesa_window && !gl_current()->doublebuffer);
                assert(kernel.open && kernel.windowed && kernel.opens == 2 && t.window_releases == releases);
                memset(vram + layout.back, 0, layout.texture - layout.back);
                for (unsigned y = 0; y < HEIGHT; ++y)
                    for (unsigned x = 0; x < WIDTH; ++x) *(unsigned short *)(vram + FRONT + (size_t)y * layout.pitch + x * 2u) = 0x2d6bu;
                window_picture();
                assert(w32_glGetError() == GL_NO_ERROR);
                assert(t.window_calls == calls);                            /* a draw alone shows nothing */
                w32_glFlush();                                              /* the front-buffer frame */
                assert(w32_glGetError() == GL_NO_ERROR && rejected_streams == 0);
                assert(t.window_calls == calls + 1 && t.window_swapping >= 1);
                {
                    /* the boxes and the origin of the moment: the desktop moved the window above (one box, at 300,100) */
                    unsigned shown = 0, inside = 0, expected = 0;
                    for (unsigned i = 0; i < kernel.win.count; ++i)
                        expected += (unsigned)(kernel.win.box[i][2] - kernel.win.box[i][0]) * (unsigned)(kernel.win.box[i][3] - kernel.win.box[i][1]);
                    for (unsigned y = 0; y < HEIGHT; ++y)
                        for (unsigned x = 0; x < WIDTH; ++x) {
                            unsigned short f = *(unsigned short *)(vram + FRONT + (size_t)y * layout.pitch + x * 2u);
                            int in_box = 0;
                            for (unsigned i = 0; i < kernel.win.count; ++i)
                                in_box |= (int)x >= kernel.win.box[i][0] && (int)y >= kernel.win.box[i][1] &&
                                          (int)x < kernel.win.box[i][2] && (int)y < kernel.win.box[i][3];
                            if (*(unsigned short *)(vram + BACK + (size_t)y * layout.pitch + x * 2u) && x < WIN_W && y < WIN_H) ++inside;
                            if (in_box) {
                                assert(f == *(unsigned short *)(vram + BACK + (size_t)(y - (unsigned)kernel.win.y) * layout.pitch +
                                                                (x - (unsigned)kernel.win.x) * 2u));
                                ++shown;
                            } else assert(f == 0x2d6bu);
                        }
                    printf("wgl: single-buffered window context: front-buffer picture %u pixels, %u shown in %u box(es) by the flush\n",
                           inside, shown, kernel.win.count);
                    assert(inside >= WIN_W * WIN_H - 64u && shown == expected && shown);
                }
                assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !kernel.open && kernel.closes == 2 && DeleteDC(dc));
            }
        }
    } else if (!strcmp(s, "capability")) {
        HDC dc = surface(1);
        HGLRC rc = w32_gl_caps_context(dc);
        assert(rc && wglMakeCurrent(dc, rc));
        assert(t.classic_probes == 0 && t.loads == 1 && !kernel.opens && !kernel.open);   /* QUERY only (fx-gpumerge round 4: the selecting QUERY, then the module's probe) */
        assert(gl_current()->mesa_private);
        {
            const char *version = (const char *)w32_glGetString(GL_VERSION);
            assert(version && version[0]);
        }
        assert(w32_glGetError() == GL_NO_ERROR);
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !kernel.opens && DeleteDC(dc));
    } else {
        fprintf(stderr, "unknown scenario %s\n", s);
        return 2;
    }
    assert(!failures);
    printf("riva-wgl %s: PASS\n", s);
    return 0;
}
