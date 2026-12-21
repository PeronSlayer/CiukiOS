/* SPDX-License-Identifier: MIT
 * fx-i740 round 6 (lead decision 1, option (a); amends fx-gpuplat D1):
 * opengl32's first device of a process, in the host model, with the
 * production opengl32 (every unit of sdk/win32/opengl32: mesa.c, module.c,
 * context.c, ...) and fake GL modules. Windows 98's opengl32 reads the ICD the display
 * driver registered (the OpenGLDrivers value; Intel's i740 gfx.inf line 348)
 * before its one DrvCreateContext. CiukiOS's equivalent is one read-only DRM
 * QUERY whose reply names the family (ciuki_drm_info.driver); opengl32
 * selects that family's module and then sends its one OPEN.
 *
 * The DRM wire below records every QUERY ('Q'), OPEN ('O') and CLOSE ('C').
 * The classic module's device functions behave as sdk/mesa/device.c does for
 * a family it has no cm_driver for: OPEN (or QUERY for a probe), then CLOSE
 * and NULL. The module DLL ("ciukigl-i740.dll", loaded through module.c's
 * W32_HOST_MODEL hooks) opens family 19. One scenario per process (module
 * selection is per process), argv[1]:
 *   module         first context on a lease: "QO", the module's open only
 *   module-caps    first context a capability context: "QQ" (the QUERY, then
 *                  the module's probe), no OPEN
 *   classic        the reply names a classic family (Savage, 1): "QO" on the
 *                  classic module, no DLL loaded
 *   query-refused  the QUERY is refused (EBUSY): the D1 attempt still
 *                  applies, "QOCO" (classic OPEN refused and closed, then the
 *                  module's OPEN)
 * A later context of the same process adds no QUERY. */
/* This unit defines the classic module's real cm_* names (module.c links
 * them into its classic table): no module renames here. */
#define GL_MODULE_IMPLEMENTATION 1
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#include "sdk/win32/opengl32/module.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#include <ciuki/fbdev.h>
#include <w32/display_lease.h>
#include "tests/host/win32/gdi32/support.h"

#define TOKEN 11u
#define GENERATION 12u
static struct {
    HDC dc;
    uint32_t family;
    int query_busy;
    int dll_missing, dll_refuses;
    char wire[32];
    unsigned n, classic_opens, classic_probes, module_opens, module_probes, loads, contexts;
} t;

static void note(char kind) { if (t.n < sizeof t.wire - 1) t.wire[t.n++] = kind; }

/* ---- the kernel's DRM wire (opengl32's exchange, W32_HOST_MODEL) ---- */
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    if (a->kind == CIUKI_DRM_QUERY || a->kind == CIUKI_DRM_OPEN) {
        note(a->kind == CIUKI_DRM_QUERY ? 'Q' : 'O');
        if (a->kind == CIUKI_DRM_QUERY && t.query_busy) { t.query_busy--; return -16; }
        /* drm.c: a QUERY carries no context and asks the read-only layout */
        assert(a->action == CIUKI_R3D_DRM && a->bytes == sizeof(struct ciuki_drm_info) && data);
        assert(a->kind != CIUKI_DRM_QUERY || !a->context);
        assert(a->width == 640 && a->height == 480);
        struct ciuki_drm_info *i = data;
        memset(i, 0, sizeof(*i));
        *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = t.family, .chipset = 0x7800,
                                     .generation = GENERATION, .width = 640, .height = 480, .color_bits = 16,
                                     .depth_bits = 16};
        if (a->kind == CIUKI_DRM_OPEN) a->context = 5;
        return 0;
    }
    if (a->kind == CIUKI_DRM_CLOSE) { note('C'); return 0; }
    return 0;
}

/* ---- a device record both fake modules hand out ---- */
struct cm_device { int module, probe; };
static struct cm_device module_device = {1, 0}, module_probe_device = {1, 1};
static int fake_context;

static int wire(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *r, unsigned kind,
                struct ciuki_drm_info *info)
{
    struct ciuki_w32_render3d_args a = *r;
    a.header = (struct ciuki_w32_header){1, sizeof(a), W32_RENDER3D, 0};
    a.action = CIUKI_R3D_DRM; a.kind = kind; a.bytes = sizeof(*info);
    return x(o, &a, info);
}

/* ---- the classic module (module.c's static table): no cm_driver for 19 ---- */
static struct cm_device *classic_attempt(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *r, int probe)
{
    struct ciuki_drm_info info;
    if (wire(x, o, r, probe ? CIUKI_DRM_QUERY : CIUKI_DRM_OPEN, &info)) return NULL;
    if (info.driver == 1) return probe ? &module_probe_device : &module_device;   /* a classic family */
    if (!probe) {   /* sdk/mesa/device.c cm_device_close of a refused OPEN */
        struct ciuki_w32_render3d_args c = *r;
        c.kind = CIUKI_DRM_CLOSE; c.bytes = 0;
        (void)x(o, &c, NULL);
    }
    return NULL;
}
void cm_platform_initialize(void) {}
void cm_platform_shutdown(void) {}
struct cm_context *cm_create(const struct cm_display *d, struct cm_context *s) { (void)d; (void)s; return 0; }
void cm_destroy(struct cm_context *c) { (void)c; }
int cm_make_current(struct cm_context *c) { (void)c; return 1; }
int cm_swap(struct cm_context *c) { (void)c; return 0; }
int cm_finish(struct cm_context *c) { (void)c; return 0; }
int cm_swap_control(struct cm_context *c) { (void)c; return 0; }
int cm_set_swap_interval(struct cm_context *c, int i) { (void)c; (void)i; return -95; }
int cm_wait_swap(struct cm_context *c) { (void)c; return -95; }
int cm_flipped(struct cm_context *c) { (void)c; return 0; }
int cm_resize(struct cm_context *c, unsigned w, unsigned h) { (void)c; (void)w; (void)h; return -95; }
int cm_get_texture_stats(struct cm_context *c, struct cm_texture_stats *o) { (void)c; memset(o, 0, sizeof(*o)); return 0; }
static void W32API no_gl(unsigned v) { (void)v; }
void *cm_get_proc(const char *n) { (void)n; return (void *)no_gl; }
int cm_share(struct cm_context *a, struct cm_context *b) { (void)a; (void)b; return 1; }
void cm_error(unsigned e) { (void)e; }
void cm_get_cost(struct cm_context *c, struct cm_cost *o) { (void)c; if (o) memset(o, 0, sizeof(*o)); }
struct cm_device *cm_device_open(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a)
{ t.classic_opens++; return classic_attempt(x, o, a, 0); }
struct cm_device *cm_device_probe(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a)
{ t.classic_probes++; return classic_attempt(x, o, a, 1); }
void cm_device_close(struct cm_device *d) { (void)d; }
struct cm_context *cm_device_context(struct cm_device *d, struct cm_context *s, int b, unsigned a, unsigned st)
{ (void)d; (void)s; (void)b; (void)a; (void)st; t.contexts++; return (struct cm_context *)&fake_context; }
int cm_device_present(struct cm_device *d) { (void)d; return 0; }
int cm_device_present_plane(struct cm_device *d, unsigned p) { (void)d; (void)p; return 0; }
int cm_device_present_window(struct cm_device *d, unsigned p, unsigned o[4]) { (void)d; (void)p; (void)o; return -95; }
int cm_device_lease_gamma(const struct cm_device *d) { (void)d; return 0; }
int cm_device_window_present(const struct cm_device *d) { (void)d; return 0; }
int cm_device_follow(struct cm_device *d, const struct ciuki_w32_render3d_args *a) { (void)d; (void)a; return 0; }
void cm_device_state(const struct cm_device *d, struct cm_device_status *s) { (void)d; if (s) memset(s, 0, sizeof(*s)); }
int cm_device_can_follow(const struct cm_device *d) { (void)d; return 0; }

/* ---- the module DLL: opens family 19 (sdk/mesa/device.c with i740_cm_driver) ---- */
static struct cm_device *m_device_open(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a)
{
    struct ciuki_drm_info info;
    t.module_opens++;
    if (t.dll_refuses) return NULL;
    return !wire(x, o, a, CIUKI_DRM_OPEN, &info) && info.driver == 19 ? &module_device : NULL;
}
static struct cm_device *m_device_probe(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a)
{
    struct ciuki_drm_info info;
    t.module_probes++;
    return !wire(x, o, a, CIUKI_DRM_QUERY, &info) && info.driver == 19 ? &module_probe_device : NULL;
}
static const struct { const char *name; void *function; } exports[] = {
#define E(name, f) {"cm_" #name, (void *)(f)}
    E(platform_initialize, cm_platform_initialize), E(platform_shutdown, cm_platform_shutdown), E(create, cm_create),
    E(destroy, cm_destroy), E(make_current, cm_make_current), E(swap, cm_swap), E(finish, cm_finish),
    E(swap_control, cm_swap_control), E(set_swap_interval, cm_set_swap_interval), E(wait_swap, cm_wait_swap),
    E(get_proc, cm_get_proc), E(share, cm_share), E(error, cm_error), E(get_cost, cm_get_cost),
    E(device_open, m_device_open), E(device_probe, m_device_probe), E(device_close, cm_device_close),
    E(device_context, cm_device_context), E(device_present, cm_device_present),
    E(device_present_plane, cm_device_present_plane), E(device_present_window, cm_device_present_window),
    E(device_lease_gamma, cm_device_lease_gamma), E(device_window_present, cm_device_window_present),
    E(device_follow, cm_device_follow), E(device_state, cm_device_state), E(device_can_follow, cm_device_can_follow),
#undef E
};
static char handle;
void *gl_test_module_load(const char *name) { t.loads++; return !t.dll_missing && !strcmp(name, "ciukigl-i740.dll") ? &handle : 0; }
void *gl_test_module_symbol(void *m, const char *name)
{
    assert(m == &handle);
    for (unsigned i = 0; i < sizeof(exports) / sizeof(exports[0]); i++)
        if (!strcmp(name, exports[i].name)) return exports[i].function;
    return 0;
}
void gl_test_module_free(void *m) { (void)m; }

/* ---- USER and the display lease (as the WGL tests) ---- */
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
BOOL w32_user_gl_target(DWORD dc, DWORD *v) { if (dc != (DWORD)(uintptr_t)t.dc) return 0; v[0] = 640; v[1] = 480; v[2] = 7; v[3] = 1; return 1; }
BOOL w32_user_gl_damage(DWORD dc) { return dc == (DWORD)(uintptr_t)t.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0] = 640; v[1] = 480; v[2] = 16; return 1; }
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7 && w == 640 && h == 480 && bpp == 16);
    *l = (struct dd_lease){1, TOKEN, GENERATION, w, h, bpp, w * 2, 2 /* CIUKI_PRESENT_RGB565 */};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
int32_t w32_user_gl_window(DWORD dc, DWORD action, DWORD *out) { (void)dc; (void)action; (void)out; return -1; }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p) { (void)p; a->result = 1; return 0; }
void gl_test_pause_ms(unsigned ms) { (void)ms; }

extern HGLRC W32API w32_gl_caps_context(HDC);

static HGLRC context(void)
{
    HGLRC rc = wglCreateContext(t.dc);
    assert(rc && wglMakeCurrent(t.dc, rc) && gl_current()->mesa_private);
    return rc;
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    if (argc < 2) return 2;
    const char *s = argv[1];
    static uint16_t pixels[640 * 480];
    struct w32_dib dib = test_dib(pixels, 640, 480, 16, 0, 1);
    t.dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(t.dc);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1,
        .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, .iPixelType = PFD_TYPE_RGBA,
        .cColorBits = 16, .cDepthBits = 16};
    int format = ChoosePixelFormat(t.dc, &pfd);
    assert(format && SetPixelFormat(t.dc, format, &pfd));
    t.family = !strcmp(s, "classic") ? 1u : 19u;
    t.dll_missing=!strcmp(s,"module-missing");
    t.dll_refuses=!strcmp(s,"module-refused");
    if (t.dll_missing || t.dll_refuses) {
        /* Execute the real software rasterizer after an unavailable family
         * provider, not merely a successful selector return code. */
        HGLRC software=wglCreateContext(t.dc);
        assert(software && wglMakeCurrent(t.dc,software) && !gl_current()->mesa_private);
        w32_glClearColor(1.0f,0.0f,0.0f,1.0f);
        w32_glClear(GL_COLOR_BUFFER_BIT);
        w32_glReadBuffer(GL_BACK);
        unsigned char pixel[4]={0};
        w32_glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        assert(pixel[0]==255 && pixel[1]==0 && pixel[2]==0);
        assert(w32_glGetError()==GL_NO_ERROR);
        assert(SwapBuffers(t.dc));
        assert(t.loads && (t.dll_missing ? !t.module_opens : t.module_opens>0));
        assert(wglMakeCurrent(0,0) && wglDeleteContext(software));
        /* Close and reopen as a full-screen application returning/restarting. */
        software=wglCreateContext(t.dc);
        assert(software && wglMakeCurrent(t.dc,software) && !gl_current()->mesa_private);
        assert(wglMakeCurrent(0,0) && wglDeleteContext(software));
        printf("PASS %s: software context, red pixel, present, close and reopen\n",s);
        return 0;
    }
    if (!strcmp(s, "query-refused")) t.query_busy = 1;
    if (!strcmp(s, "module-caps")) {
        HGLRC caps = w32_gl_caps_context(t.dc);
        assert(caps && wglMakeCurrent(t.dc, caps) && gl_current()->mesa_private);
        assert(!strcmp(t.wire, "QQ") && !t.classic_probes && t.module_probes == 1 && t.loads == 1);
        assert(gl_module_selected() && !strcmp(gl_module_name(), "ciukigl-i740.dll"));
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(caps));
        printf("PASS module-caps: wire %s (QUERY names family 19, the module's one probe), no OPEN, no classic probe\n", t.wire);
        return 0;
    }
    HGLRC rc = context();
    char first[32];
    snprintf(first, sizeof first, "%s", t.wire);
    if (!strcmp(s, "module")) {
        assert(!strcmp(first, "QO") && !t.classic_opens && t.module_opens == 1 && t.loads == 1);
        assert(!strcmp(gl_module_name(), "ciukigl-i740.dll"));
    } else if (!strcmp(s, "classic")) {
        assert(!strcmp(first, "QO") && t.classic_opens == 1 && !t.module_opens && !t.loads);
        assert(!strcmp(gl_module_name(), "classic"));
    } else if (!strcmp(s, "query-refused")) {
        assert(!strcmp(first, "QOCO") && t.classic_opens == 1 && t.module_opens == 1 && t.loads == 1);
        assert(!strcmp(gl_module_name(), "ciukigl-i740.dll"));
    } else return 2;
    /* A second context shares the process's device: no request at all; a
     * fresh device after the first is closed opens with no QUERY. */
    HGLRC peer = wglCreateContext(t.dc);
    assert(peer && wglMakeCurrent(t.dc, peer) && !strcmp(t.wire, first));
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(peer) && wglDeleteContext(rc));
    rc = context();
    assert(strlen(t.wire) == strlen(first) + 1 && t.wire[strlen(first)] == 'O');
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    printf("PASS %s: first device %s, shared peer adds nothing, reopened device adds only its OPEN (wire %s)\n",
           s, first, t.wire);
    return 0;
}
