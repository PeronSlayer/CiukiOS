/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: opengl32's 3D add-in board provider (sdk/win32/
 * opengl32/mesa.c voodoo_bind, module.c gl_module_select_voodoo /
 * gl_module_release_voodoo / gl_module_voodoo_mode) through the production
 * WGL front end in the host model. The primary adapter's classic module is
 * a fake that refuses every device (so the primary path ends on the
 * software provider), the Voodoo module a fake DLL loaded through module.c's
 * loader hooks that records the cm_display it is given. The board's
 * presence is the kernel's answer to CM_VOODOO_QUERY under
 * CIUKI_DRM_VOODOO_TOKEN (gl_mesa_host_exchange). One scenario per process
 * (module selection is per process), chosen by argv[1]:
 *   fullscreen  default setting, full-screen lease: ciukigl-voodoo2.dll,
 *               page_flip 1, the swap shown by the board (no CPU frame)
 *   refused-relay  the same, the module copies (relay refused): the RAM
 *               buffer reaches the screen through the lease's FRAME
 *   windowed    default setting, a window: the board is not asked
 *   window-env  MESA_GLX_FX=window: the window goes to the board, page_flip
 *               0, its copy reaches the window DC
 *   window-reg  the same value from the Voodoo2 control panel's Glide key
 *   disable     MESA_GLX_FX=disable: a full-screen context stays primary
 *   precedence  the environment's "f" over the registry's "w"
 *   glide-key-first  the Glide key ("fullscreen") before the Voodoo2 key ("w")
 *   voodoo2-key the Voodoo2 key alone ("Window": 'W' also selects the window)
 *   noboard     QUERY answers ENODEV: no module load, primary path
 *   refusal     the module's context fails: released (shutdown, unload),
 *               one refusal record, the primary family's OPEN follows
 *   d3d-caps-first  WineD3D's capability context first: the primary
 *               family is selected for the process and a later full-screen
 *               GL context stays there (round 2); fx-voodoo12 round 3: then
 *               WineD3D's second adapter, the board: its capability context
 *               (gl_caps_context_board) opens a windowed 640x480 session on
 *               the board's module beside the primary one, its formats,
 *               gamma and window answers are the board's, and its device
 *               context (gl_board_context) takes the board full screen
 *               while the primary context keeps the primary module; GL calls
 *               of the two contexts reach their own modules (one dispatch
 *               cache per slot)
 *   voodoo1     device 0001 names ciukigl-voodoo1.dll
 *   registry-reader  fx-voodoo12 round 4: the board's cm_display carries
 *               opengl32's HKLM reader (cm_display.registry, module.c
 *               gl_module_registry): the Display page's Glide-key and
 *               Voodoo2-key values come back as text (REG_SZ as it is,
 *               REG_DWORD in decimal), an absent or oversized value as 0;
 *               the primary adapter's contexts get none
 * fx-voodoo12 round 3, the second adapter (WineD3D, gl_board_query):
 *   adapter2-query    a Voodoo2 12 MiB: device, revision, FBI and TMU 0
 *                     memory; one QUERY, no module load
 *   adapter2-noboard  QUERY answers ENODEV: no adapter (query FALSE), the
 *                     board contexts fail at wglMakeCurrent, nothing loaded
 *   adapter2-disable  MESA_GLX_FX=disable: no adapter, no QUERY
 *   adapter2-refused  the board's session fails: wglMakeCurrent fails, the
 *                     module is released, neither the primary family nor
 *                     the software provider serves the context
 *   adapter2-first    the board's capability context before any primary
 *                     context: the primary adapter's later probe still
 *                     selects the primary family */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#include "tests/host/win32/gdi32/support.h"
#include "ciuki_mesa.h"
#include "device.h"
#include "src/kernel/drivers/video/voodoo/voodoo_wire.h"
#include <w32/display_lease.h>

const char *gl_module_name(void);
int gl_module_selected(void);
int gl_module_voodoo_loaded(void);
const char *gl_module_voodoo_name(void);
HGLRC W32API w32_gl_caps_context(HDC);   /* context.c: Wine's private capability context */
/* fx-voodoo12 round 3: WineD3D's second adapter (context.c, mesa.c). */
HGLRC W32API w32_gl_caps_context_board(HDC);
HGLRC W32API w32_gl_board_context(HDC);
BOOL W32API w32_gl_board_query(DWORD *);
BOOL W32API w32_gl_caps_format_board(HDC, int);
BOOL W32API w32_gl_caps_gamma(HDC);
BOOL W32API w32_gl_caps_window(HDC);

static struct {
    const char *scenario;
    uint32_t board;              /* PCI device answered by QUERY, 0 none */
    int eligible;                /* USER: a full-screen popup (lease) */
    const char *env, *reg_glide, *reg_voodoo2;
    int refuse_create, copy;
    int primary;                 /* the primary family answers QUERY (Wine's capability probe) */
    unsigned probes, primary_contexts;
    unsigned queries, drm_opens, frames, records, refusal_records, opened_records;
    unsigned loads, unloads, initialized, shutdowns, creates, destroys, swaps, finishes;
    char last_record[256];
    const char *loaded;
    struct cm_display display;
    HDC dc;
    unsigned primary_clears;     /* glClear reached the primary module */
    /* fx-voodoo12 round 4: other values of the two keys (registry-reader),
     * and the reader's calls by name */
    struct { const char *path, *name, *text; } values[8];
    unsigned registry_calls, glx_calls;
} t;

static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *event, const char *module, const char *detail) { (void)event; (void)module; (void)detail; }
void test_gl_diagnostic(const char *line)
{
    if (!strncmp(line, "[gl] module refused reason=open", 31)) t.refusal_records++;
    if (!strncmp(line, "[gl] voodoo opened", 18)) t.opened_records++;
    if (!strncmp(line, "[gl] module refused", 19) || !strncmp(line, "[gl] voodoo", 11)) {
        t.records++;
        snprintf(t.last_record, sizeof(t.last_record), "%s", line);
    }
}

/* ---- USER and the display (present.c's host bindings) ------------------- */
BOOL w32_user_gl_target(DWORD dc, DWORD *v)
{
    if (dc != (DWORD)(uintptr_t)t.dc) return 0;
    v[0] = 640; v[1] = 480; v[2] = 7; v[3] = (DWORD)t.eligible;
    return 1;
}
BOOL w32_user_gl_damage(DWORD dc) { return dc == (DWORD)(uintptr_t)t.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0] = 640; v[1] = 480; v[2] = 32; return 1; }
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7);
    *l = (struct dd_lease){1, 21, 22, w, h, bpp, w * (bpp / 8), bpp == 32 ? 1u : 2u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
static uint32_t frame_pixel;
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p)
{
    if (a->action == W32_DISPLAY_FRAME && p) { t.frames++; memcpy(&frame_pixel, p, 4); }
    a->result = 1;
    return 0;
}

/* ---- the kernel: the board's QUERY, the primary adapter's DRM ----------- */
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    if (a->token == CIUKI_DRM_VOODOO_TOKEN) {
        assert(a->action == CIUKI_R3D_DRM && a->kind == CIUKI_DRM_CONTROL &&
               (a->resource == CM_VOODOO_QUERY || a->resource == CM_VOODOO_IDENTITY) &&
               a->bytes == sizeof(struct cm_voodoo_info) && data);
        t.queries++;
        if (!t.board) return -19;
        *(struct cm_voodoo_info *)data = (struct cm_voodoo_info){.device = t.board, .revision = 2, .fbi_mb = 4,
                                                                 .tmus = 2, .tmu_mb = {4, 4}};
        return 0;
    }
    if (a->kind == CIUKI_DRM_OPEN) t.drm_opens++;
    if (a->kind == CIUKI_DRM_QUERY && t.primary && data && a->bytes == sizeof(struct ciuki_drm_info)) {
        /* A classic family (sdk/mesa: 1 = Savage) describes the primary
         * adapter for the read-only capability context. */
        *(struct ciuki_drm_info *)data = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = 1,
            .width = a->width, .height = a->height, .color_bits = a->format, .depth_bits = a->levels};
        return 0;
    }
    return -19;   /* no primary hardware in this model: the software provider */
}

/* ---- module.c's host hooks: the setting and the loader ------------------ */
unsigned gl_test_module_env(const char *name, char *value, unsigned bytes)
{
    if (!t.env || strcmp(name, "MESA_GLX_FX")) return 0;
    snprintf(value, bytes, "%s", t.env);
    return (unsigned)strlen(value);
}
unsigned gl_test_module_registry(const char *path, const char *name, char *value, unsigned bytes)
{
    t.registry_calls++;
    const char *v = 0;
    if (!strcmp(name, "MESA_GLX_FX")) {
        t.glx_calls++;
        v = !strcmp(path, "Software\\3Dfx Interactive\\Voodoo2\\Glide") ? t.reg_glide :
            !strcmp(path, "Software\\3Dfx Interactive\\Voodoo2") ? t.reg_voodoo2 : 0;
    }
    for (unsigned i = 0; !v && i < sizeof(t.values) / sizeof(*t.values) && t.values[i].name; i++)
        if (!strcmp(path, t.values[i].path) && !strcmp(name, t.values[i].name)) v = t.values[i].text;
    /* RegQueryValueEx: ERROR_MORE_DATA for a value the buffer cannot hold */
    if (!v || strlen(v) + 1u > bytes) return 0;
    snprintf(value, bytes, "%s", v);
    return (unsigned)strlen(value);
}

/* The fake board module: every boundary function with its declared type;
 * its GL entry points with the types mesa_dispatch.inc and mesa.c call
 * them with (the function sanitizer checks). */
struct cm_context { int unused; };
static struct cm_context board_context;
static unsigned gl_clears;
static void v_glClear(GLbitfield m) { (void)m; gl_clears++; }
static const GLubyte *v_glGetString(unsigned int n)
{
    /* Mesa 6.2.1 fxMesa's strings on a Voodoo2 as the MESA lane measured
     * them (build/codex/voodoo12-r3-glstrings.txt). */
    return (const GLubyte *)(n == GL_VERSION ? "1.2 Mesa 6.2.1" : n == GL_VENDOR ? "Brian Paul" :
                             n == GL_RENDERER ? "Mesa Glide v0.62 Voodoo2" : "");
}
static void v_glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { (void)r; (void)g; (void)b; (void)a; }
static void v_glViewport(GLint x, GLint y, GLsizei w, GLsizei h) { (void)x; (void)y; (void)w; (void)h; }
static void v_glFlushFinish(void) {}
static unsigned int v_glGetError(void) { return GL_NO_ERROR; }
static void v_glGetIntegerv(unsigned int n, GLint *v) { if (n == GL_DRAW_BUFFER) *v = GL_BACK; }
static void v_glBuffer(unsigned int b) { (void)b; }
static void v_platform_initialize(void) { t.initialized++; }
static void v_platform_shutdown(void) { t.shutdowns++; }
static struct cm_context *v_create(const struct cm_display *d, struct cm_context *s)
{
    assert(!s);
    t.creates++;
    t.display = *d;
    return t.refuse_create ? 0 : &board_context;
}
static void v_destroy(struct cm_context *c) { assert(c == &board_context); t.destroys++; }
static int v_make_current(struct cm_context *c) { return !c || c == &board_context; }
static int shown(void)
{
    if (!t.copy) return 1;
    for (uint32_t y = 0; y < t.display.height; y++)
        for (uint32_t x = 0; x < t.display.width; x++)
            ((uint32_t *)(t.display.framebuffer + y * t.display.color_pitch))[x] = 0xff336699u;
    return 0;
}
static int v_swap(struct cm_context *c) { assert(c == &board_context); t.swaps++; return shown(); }
static int v_finish(struct cm_context *c) { assert(c == &board_context); t.finishes++; return shown(); }
static int v_swap_control(struct cm_context *c) { (void)c; return !t.copy; }
static int v_set_swap_interval(struct cm_context *c, int i) { (void)c; (void)i; return 0; }
static int v_wait_swap(struct cm_context *c) { (void)c; return -95; }
static int v_configured_query(const struct cm_display *d, struct cm_voodoo_info *out, size_t bytes)
{
    assert(d->driver == CM_VOODOO_FAMILY && d->chipset == t.board && d->registry && bytes == sizeof(*out));
    return d->ioctl(d->opaque, CM_VOODOO_QUERY, out, bytes);
}
static void *v_get_proc(const char *n)
{
    if (!strcmp(n, "glCiukiVoodooQuery")) return (void *)v_configured_query;
    static const struct { const char *name; void *f; } procs[] = {
        {"glClear", (void *)v_glClear}, {"glClearColor", (void *)v_glClearColor}, {"glViewport", (void *)v_glViewport},
        {"glFlush", (void *)v_glFlushFinish}, {"glFinish", (void *)v_glFlushFinish}, {"glGetError", (void *)v_glGetError},
        {"glGetIntegerv", (void *)v_glGetIntegerv}, {"glDrawBuffer", (void *)v_glBuffer}, {"glReadBuffer", (void *)v_glBuffer},
        {"glGetString", (void *)v_glGetString}};
    for (unsigned i = 0; i < sizeof(procs) / sizeof(*procs); i++)
        if (!strcmp(n, procs[i].name)) return procs[i].f;
    return 0;
}
static int v_share(struct cm_context *a, struct cm_context *b) { return a == b; }
static void v_error(unsigned e) { (void)e; }
static void v_get_cost(struct cm_context *c, struct cm_cost *o) { (void)c; memset(o, 0, sizeof(*o)); }
static struct cm_device *v_device_open(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a) { (void)x; (void)o; (void)a; return 0; }
static struct cm_device *v_device_probe(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a) { (void)x; (void)o; (void)a; return 0; }
static void v_device_close(struct cm_device *d) { (void)d; }
static struct cm_context *v_device_context(struct cm_device *d, struct cm_context *s, int b, unsigned a, unsigned st) { (void)d; (void)s; (void)b; (void)a; (void)st; return 0; }
static int v_device_present(struct cm_device *d) { (void)d; return -95; }
static int v_device_present_plane(struct cm_device *d, unsigned p) { (void)d; (void)p; return -95; }
static int v_device_present_window(struct cm_device *d, unsigned p, unsigned o[4]) { (void)d; (void)p; (void)o; return -95; }
static int v_device_lease_gamma(const struct cm_device *d) { (void)d; return 0; }
static int v_device_window_present(const struct cm_device *d) { (void)d; return 0; }
static int v_device_follow(struct cm_device *d, const struct ciuki_w32_render3d_args *a) { (void)d; (void)a; return -1; }
static void v_device_state(const struct cm_device *d, struct cm_device_status *s) { (void)d; memset(s, 0, sizeof(*s)); }
static int v_device_can_follow(const struct cm_device *d) { (void)d; return 0; }
static const struct { const char *name; void *function; } board_exports[] = {
#define V(name) {"cm_" #name, (void *)v_##name}
    V(platform_initialize), V(platform_shutdown), V(create), V(destroy), V(make_current), V(swap), V(finish),
    V(swap_control), V(set_swap_interval), V(wait_swap), V(get_proc), V(share), V(error), V(get_cost),
    V(device_open), V(device_probe), V(device_close), V(device_context), V(device_present),
    V(device_present_plane), V(device_present_window), V(device_lease_gamma), V(device_window_present),
    V(device_follow), V(device_state), V(device_can_follow),
#undef V
};
static char board_handle;
void *gl_test_module_load(const char *name)
{
    if (strcmp(name, "ciukigl-voodoo1.dll") && strcmp(name, "ciukigl-voodoo2.dll")) return 0;
    t.loads++;
    t.loaded = !strcmp(name, "ciukigl-voodoo1.dll") ? "ciukigl-voodoo1.dll" : "ciukigl-voodoo2.dll";
    return &board_handle;
}
void *gl_test_module_symbol(void *m, const char *name)
{
    assert(m == &board_handle);
    for (unsigned i = 0; i < sizeof(board_exports) / sizeof(*board_exports); i++)
        if (!strcmp(name, board_exports[i].name)) return board_exports[i].function;
    return 0;
}
void gl_test_module_free(void *m) { assert(m == &board_handle); t.unloads++; }

/* ---- the primary adapter's classic module: refuses every device -------- */
/* internal.h renames the two calls the WGL units make directly (the
 * selected module's); the classic module's own names are defined here. */
#undef cm_make_current
#undef cm_get_proc
static char primary_device;
static struct cm_context primary_context;
void cm_platform_initialize(void) {}
void cm_platform_shutdown(void) {}
struct cm_context *cm_create(const struct cm_display *d, struct cm_context *s) { (void)d; (void)s; return 0; }
void cm_destroy(struct cm_context *c) { (void)c; }
int cm_make_current(struct cm_context *c) { return !c || c == &primary_context; }
int cm_swap(struct cm_context *c) { (void)c; return -5; }
int cm_finish(struct cm_context *c) { (void)c; return -5; }
int cm_swap_control(struct cm_context *c) { (void)c; return 0; }
int cm_set_swap_interval(struct cm_context *c, int i) { (void)c; (void)i; return -95; }
int cm_wait_swap(struct cm_context *c) { (void)c; return -95; }
int cm_flipped(struct cm_context *c) { (void)c; return 0; }
int cm_resize(struct cm_context *c, unsigned w, unsigned h)
{
    (void)c; (void)w; (void)h;
    return -95; /* This fixture's primary provider has no drawable storage. */
}
int cm_get_texture_stats(struct cm_context *c, struct cm_texture_stats *o) { (void)c; memset(o, 0, sizeof(*o)); return 0; }
static void p_glClear(GLbitfield m) { (void)m; t.primary_clears++; }
static const GLubyte *p_glGetString(unsigned int n) { return (const GLubyte *)(n == GL_VERSION ? "1.3 Mesa 7.11.2" : ""); }
void *cm_get_proc(const char *n)
{
    /* The primary module's GL: glClear is counted apart from the board's. */
    if (!strcmp(n, "glClear")) return (void *)p_glClear;
    if (!strcmp(n, "glGetString")) return (void *)p_glGetString;
    return 0;
}
int cm_share(struct cm_context *a, struct cm_context *b) { (void)a; (void)b; return 0; }
void cm_error(unsigned e) { (void)e; }
void cm_get_cost(struct cm_context *c, struct cm_cost *o) { (void)c; memset(o, 0, sizeof(*o)); }
struct cm_device *cm_device_open(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a)
{
    /* The primary family's OPEN: through the kernel (counted), refused. */
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args r = *a;
    r.kind = CIUKI_DRM_OPEN; r.bytes = sizeof(info);
    (void)x(o, &r, &info);
    return 0;
}
struct cm_device *cm_device_probe(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a)
{
    /* The primary family's read-only probe (sdk/mesa/device.c: one QUERY). */
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args r = *a;
    r.action = CIUKI_R3D_DRM; r.kind = CIUKI_DRM_QUERY; r.bytes = sizeof(info);
    t.probes++;
    return x(o, &r, &info) ? 0 : (struct cm_device *)&primary_device;
}
void cm_device_close(struct cm_device *d) { (void)d; }
struct cm_context *cm_device_context(struct cm_device *d, struct cm_context *s, int b, unsigned a, unsigned st)
{
    (void)s; (void)b; (void)a; (void)st;
    if (d != (struct cm_device *)&primary_device) return 0;
    t.primary_contexts++;
    return &primary_context;
}
int cm_device_present(struct cm_device *d) { (void)d; return -5; }
int cm_device_present_plane(struct cm_device *d, unsigned p) { (void)d; (void)p; return -5; }
int cm_device_present_window(struct cm_device *d, unsigned p, unsigned o[4]) { (void)d; (void)p; (void)o; return -5; }
int cm_device_lease_gamma(const struct cm_device *d) { (void)d; return 0; }
int cm_device_window_present(const struct cm_device *d) { (void)d; return 0; }
int cm_device_follow(struct cm_device *d, const struct ciuki_w32_render3d_args *a) { (void)d; (void)a; return -1; }
void cm_device_state(const struct cm_device *d, struct cm_device_status *s) { (void)d; memset(s, 0, sizeof(*s)); }
int cm_device_can_follow(const struct cm_device *d) { (void)d; return 0; }

/* ---- one context, one frame -------------------------------------------- */
static uint32_t pixels[640 * 480];
static void session(void)
{
    struct w32_dib dib = test_dib(pixels, 640, 480, 32, 0, 1);
    t.dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(t.dc);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1,
        .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, .iPixelType = PFD_TYPE_RGBA,
        .cColorBits = 32, .cDepthBits = 16};
    int format = ChoosePixelFormat(t.dc, &pfd);
    assert(format && SetPixelFormat(t.dc, format, &pfd));
    HGLRC rc = wglCreateContext(t.dc);
    assert(rc && wglMakeCurrent(t.dc, rc));
    w32_glViewport(0, 0, 640, 480);
    w32_glClearColor(0, 0, 1, 1);
    w32_glClear(GL_COLOR_BUFFER_BIT);
    assert(w32_glGetError() == GL_NO_ERROR);
    (void)w32_gl_swap(t.dc);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    assert(DeleteDC(t.dc));
}

static void expect_board(const char *dll, int fullscreen)
{
    assert(t.loads == 1 && t.initialized == 1 && t.loaded && !strcmp(t.loaded, dll));
    /* fx-voodoo12 round 3: the board's module has its own slot; the
     * primary adapter's stays unselected (no primary context). */
    assert(gl_module_voodoo_loaded() && !strcmp(gl_module_voodoo_name(), dll) && !gl_module_selected());
    assert(t.creates == 1 && t.destroys == 1 && !t.unloads && t.queries == 2 && !t.drm_opens);
    assert(t.display.driver == 22u && t.display.chipset == t.board && t.display.width == 640 && t.display.height == 480);
    assert(t.display.color_bits == 32 && t.display.color_pitch == 640 * 4 && t.display.framebuffer &&
           t.display.framebuffer_bytes == 640 * 480 * 4 && t.display.ioctl && t.display.double_buffer == 1);
    assert(t.display.depth_bits == 16 && !t.display.stencil_bits && !t.display.read_only);
    assert((int)t.display.page_flip == fullscreen);
    assert(t.display.registry);   /* fx-voodoo12 round 4: opengl32's HKLM reader */
    assert(gl_clears == 1 && t.swaps == 1);
    assert(t.opened_records == 1 && !t.refusal_records);
    assert(strstr(t.last_record, dll) && strstr(t.last_record, fullscreen ? "mode=fullscreen" : "mode=window"));
}
static void expect_primary(unsigned queries)
{
    assert(!t.loads && !t.creates && t.queries == queries && !gl_clears);
    assert(strcmp(gl_module_name(), "ciukigl-voodoo1.dll") && strcmp(gl_module_name(), "ciukigl-voodoo2.dll"));
    assert(!gl_module_voodoo_loaded());
}
/* A DC on the 640x480 test surface with a pixel format of `depth` bits. */
static int surface(unsigned depth)
{
    struct w32_dib dib = test_dib(pixels, 640, 480, 32, 0, 1);
    t.dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(t.dc);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1,
        .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, .iPixelType = PFD_TYPE_RGBA,
        .cColorBits = 32, .cDepthBits = (uint8_t)depth};
    int format = ChoosePixelFormat(t.dc, &pfd);
    assert(format && SetPixelFormat(t.dc, format, &pfd));
    return format;
}
/* Another pixel format of the DC's set with `depth` depth bits and no
 * stencil (DescribePixelFormat order), 0 if none. */
static int format_with(unsigned depth, unsigned stencil)
{
    PIXELFORMATDESCRIPTOR pfd;
    int count = DescribePixelFormat(t.dc, 1, sizeof(pfd), &pfd);
    for (int f = 1; f <= count; f++)
        if (DescribePixelFormat(t.dc, f, sizeof(pfd), &pfd) && pfd.cDepthBits == depth && pfd.cStencilBits == stencil &&
            !pfd.cAlphaBits) return f;
    return 0;
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    assert(argc == 2);
    t.scenario = argv[1];
    const char *s = t.scenario;
    t.board = 2;
    if (!strcmp(s, "fullscreen")) {
        t.eligible = 1;
        session();
        expect_board("ciukigl-voodoo2.dll", 1);
        assert(!t.frames);   /* the board's relay shows the frame: no CPU frame on the primary */
    } else if (!strcmp(s, "refused-relay")) {
        t.eligible = 1; t.copy = 1;
        session();
        expect_board("ciukigl-voodoo2.dll", 1);
        assert(t.frames == 1 && frame_pixel == 0xff336699u);   /* the copy, through the lease's FRAME */
    } else if (!strcmp(s, "windowed")) {
        session();
        expect_primary(0);
    } else if (!strcmp(s, "window-env") || !strcmp(s, "window-reg")) {
        if (!strcmp(s, "window-env")) t.env = "window"; else t.reg_glide = "w";
        t.copy = 1;
        session();
        expect_board("ciukigl-voodoo2.dll", 0);
        /* The copy reached the window DC (GDI keeps the RGB, not the X byte). */
        assert(!t.frames && (pixels[0] & 0xffffffu) == 0x336699u && (pixels[640 * 480 - 1] & 0xffffffu) == 0x336699u);
    } else if (!strcmp(s, "disable")) {
        t.env = "disable"; t.eligible = 1;
        session();
        expect_primary(0);
        assert(t.drm_opens >= 1);   /* the primary family was asked */
    } else if (!strcmp(s, "precedence")) {
        t.env = "f"; t.reg_glide = "w"; t.reg_voodoo2 = "w";
        session();            /* windowed: the environment's 'f' wins over both keys */
        expect_primary(0);
    } else if (!strcmp(s, "glide-key-first")) {
        t.reg_glide = "fullscreen"; t.reg_voodoo2 = "w";
        session();            /* windowed: the Glide key is read before the Voodoo2 key */
        expect_primary(0);
    } else if (!strcmp(s, "voodoo2-key")) {
        t.reg_voodoo2 = "Window"; t.copy = 1;
        session();            /* no Glide key: the Voodoo2 key's 'W' sends the window to the board */
        expect_board("ciukigl-voodoo2.dll", 0);
    } else if (!strcmp(s, "noboard")) {
        t.board = 0; t.eligible = 1;
        session();
        expect_primary(1);
        assert(t.drm_opens >= 1);
    } else if (!strcmp(s, "refusal")) {
        t.eligible = 1; t.refuse_create = 1;
        session();
        assert(t.loads == 1 && t.unloads == 1 && t.initialized == 1 && t.shutdowns == 1 && t.creates == 1);
        assert(!gl_module_selected() || !strcmp(gl_module_name(), "classic"));
        assert(t.refusal_records == 1 && !t.opened_records && strstr(t.last_record, "ciukigl-voodoo2.dll") &&
               strstr(t.last_record, "mode=fullscreen"));
        assert(t.drm_opens >= 1 && !gl_clears);   /* the primary family's OPEN followed */
    } else if (!strcmp(s, "d3d-caps-first")) {
        /* WineD3D (Wine 9 + ciuki-platform.patch wined3d_caps_gl_ctx_create)
         * queries its adapter on opengl32's private read-only context
         * (gl_caps_context) before any device context: that context is the
         * primary family's (voodoo_bind never takes capability contexts),
         * and with one module per process the board's module cannot serve
         * the full-screen device context that follows. */
        HGLRC (W32API *caps)(HDC) = w32_gl_caps_context;
        t.primary = 1; t.eligible = 1;
        struct w32_dib dib = test_dib(pixels, 640, 480, 32, 0, 1);
        t.dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
        PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1,
            .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, .iPixelType = PFD_TYPE_RGBA,
            .cColorBits = 32, .cDepthBits = 16};
        int format = ChoosePixelFormat(t.dc, &pfd);
        assert(format && SetPixelFormat(t.dc, format, &pfd));
        HGLRC probe = caps(t.dc);
        assert(probe && wglMakeCurrent(t.dc, probe) && t.probes == 1 && t.primary_contexts == 1);
        assert(gl_module_selected() && !strcmp(gl_module_name(), "classic"));
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(probe) && DeleteDC(t.dc));
        session();
        assert(!t.loads && !t.creates && !t.queries && !t.opened_records);
        /* Round 3: the same process enumerates the board as its second
         * adapter (WineD3D, patched wined3d_init: gl_board_query, then the
         * adapter's probe on gl_caps_context_board). */
        DWORD q[4] = {0};
        assert(w32_gl_board_query(q) && q[0] == 2 && t.queries == 2 && t.loads == 1);
        int board_format = surface(16);
        HGLRC board_caps = w32_gl_caps_context_board(t.dc);
        assert(board_caps && wglMakeCurrent(t.dc, board_caps));
        assert(t.loads == 1 && t.creates == 1 && gl_module_voodoo_loaded() && !strcmp(gl_module_voodoo_name(), "ciukigl-voodoo2.dll"));
        assert(!strcmp(gl_module_name(), "classic"));                /* the primary slot is untouched */
        assert(t.display.width == 640 && t.display.height == 480 && !t.display.page_flip && !t.display.read_only);
        assert(!strcmp((const char *)w32_glGetString(GL_VERSION), "1.2 Mesa 6.2.1"));   /* the board's GL */
        assert(w32_gl_caps_format_board(t.dc, board_format));         /* 16-bit depth, no stencil */
        int deep = format_with(24, 0);
        assert(deep && !w32_gl_caps_format_board(t.dc, deep));       /* no 24-bit depth on the board */
        assert(!w32_gl_caps_gamma(t.dc) && !w32_gl_caps_window(t.dc));
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(board_caps) && t.destroys == 1 && !t.unloads);
        /* A primary context and the board's device context side by side:
         * each GL call reaches its own module. */
        HGLRC primary = caps(t.dc);
        assert(primary && wglMakeCurrent(t.dc, primary));
        assert(!strcmp((const char *)w32_glGetString(GL_VERSION), "1.3 Mesa 7.11.2"));
        HGLRC device = w32_gl_board_context(t.dc);
        assert(device && wglMakeCurrent(t.dc, device));
        assert(t.creates == 2 && t.display.page_flip == 1 && t.display.width == 640);   /* full screen: the lease */
        w32_glClear(GL_COLOR_BUFFER_BIT);
        assert(gl_clears == 1 && !t.primary_clears);
        assert(!strcmp((const char *)w32_glGetString(GL_VERSION), "1.2 Mesa 6.2.1"));
        assert(wglMakeCurrent(t.dc, primary));
        assert(!strcmp((const char *)w32_glGetString(GL_VERSION), "1.3 Mesa 7.11.2"));
        assert(wglMakeCurrent(t.dc, device));
        w32_glClear(GL_COLOR_BUFFER_BIT);
        assert(gl_clears == 2 && !t.primary_clears && t.loads == 1);
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(device) && wglDeleteContext(primary));
        assert(t.destroys == 2 && !t.unloads && DeleteDC(t.dc));
    } else if (!strcmp(s, "adapter2-query")) {
        DWORD q[4] = {0};
        assert(w32_gl_board_query(q) && q[0] == 2 && q[1] == 2 && q[2] == 4u << 20 && q[3] == 4u << 20);
        assert(t.queries == 2 && t.loads == 1 && gl_module_voodoo_loaded());
    } else if (!strcmp(s, "adapter2-noboard") || !strcmp(s, "adapter2-disable")) {
        if (!strcmp(s, "adapter2-noboard")) t.board = 0; else t.env = "disable";
        DWORD q[4] = {0};
        assert(!w32_gl_board_query(q) && t.queries == (t.board ? 0u : 1u));
        surface(16);
        HGLRC board_caps = w32_gl_caps_context_board(t.dc), device = w32_gl_board_context(t.dc);
        assert(board_caps && !wglMakeCurrent(t.dc, board_caps));
        t.eligible = 1;
        assert(device && !wglMakeCurrent(t.dc, device));
        assert(!t.loads && !t.creates && !t.probes && !t.drm_opens && !gl_module_selected());
        assert(wglDeleteContext(board_caps) && wglDeleteContext(device) && DeleteDC(t.dc));
    } else if (!strcmp(s, "adapter2-refused")) {
        t.refuse_create = 1; t.eligible = 1;
        surface(16);
        HGLRC device = w32_gl_board_context(t.dc);
        assert(device && !wglMakeCurrent(t.dc, device));
        assert(t.loads == 1 && t.unloads == 1 && t.shutdowns == 1 && t.creates == 1 && !gl_module_voodoo_loaded());
        assert(!t.drm_opens && !t.probes && !gl_module_selected() && t.refusal_records == 1);
        assert(!wglMakeCurrent(t.dc, device));                       /* the choice is permanent */
        assert(t.creates == 1 && wglDeleteContext(device) && DeleteDC(t.dc));
    } else if (!strcmp(s, "adapter2-first")) {
        t.primary = 1;
        surface(16);
        HGLRC board_caps = w32_gl_caps_context_board(t.dc);
        assert(board_caps && wglMakeCurrent(t.dc, board_caps) && t.loads == 1 && !gl_module_selected());
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(board_caps));
        HGLRC probe = w32_gl_caps_context(t.dc);
        assert(probe && wglMakeCurrent(t.dc, probe) && t.probes == 1 && t.primary_contexts == 1);
        assert(gl_module_selected() && !strcmp(gl_module_name(), "classic") && gl_module_voodoo_loaded());
        assert(!strcmp((const char *)w32_glGetString(GL_VERSION), "1.3 Mesa 7.11.2"));
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(probe) && DeleteDC(t.dc));
    } else if (!strcmp(s, "voodoo1")) {
        t.board = 1; t.eligible = 1;
        session();
        expect_board("ciukigl-voodoo1.dll", 1);
    } else if (!strcmp(s, "registry-reader")) {
        /* The values apps/control/voodoo_settings.inc writes: REG_SZ refresh
         * and gamma, the REG_DWORD swap interval (decimal text, as Glide3x
         * cvg/init/parse.c:1041-1046 prints it). */
        static const char glide[] = "Software\\3Dfx Interactive\\Voodoo2\\Glide",
                          voodoo2[] = "Software\\3Dfx Interactive\\Voodoo2";
        t.values[0].path = glide; t.values[0].name = "SSTV2_REFRESH_640x480"; t.values[0].text = "75";
        t.values[1].path = glide; t.values[1].name = "FX_GLIDE_SWAPINTERVAL"; t.values[1].text = "0";
        t.values[2].path = voodoo2; t.values[2].name = "SSTV2_GAMMA"; t.values[2].text = "1.70";
        t.values[3].path = glide; t.values[3].name = "SSTV2_RGAMMA"; t.values[3].text = "1.234567890123";
        t.eligible = 1; t.primary = 1;
        session();
        expect_board("ciukigl-voodoo2.dll", 1);
        char value[256];
        unsigned calls = t.registry_calls;
        assert(t.display.registry(glide, "SSTV2_REFRESH_640x480", value, sizeof(value)) == 2 && !strcmp(value, "75"));
        assert(t.display.registry(glide, "FX_GLIDE_SWAPINTERVAL", value, sizeof(value)) == 1 && !strcmp(value, "0"));
        assert(t.display.registry(voodoo2, "SSTV2_GAMMA", value, sizeof(value)) == 4 && !strcmp(value, "1.70"));
        assert(!t.display.registry(glide, "SSTV2_GAMMA", value, sizeof(value)) && !value[0]);   /* other key */
        assert(!t.display.registry(glide, "SSTV2_REFRESH_800x600", value, sizeof(value)));     /* absent */
        char small[12];
        assert(!t.display.registry(glide, "SSTV2_RGAMMA", small, sizeof(small)) && !small[0]); /* does not fit */
        assert(!t.display.registry(0, "SSTV2_GAMMA", value, sizeof(value)) &&
               !t.display.registry(glide, 0, value, sizeof(value)) &&
               !t.display.registry(glide, "SSTV2_GAMMA", 0, 64) &&
               !t.display.registry(glide, "SSTV2_GAMMA", value, 0));
        assert(t.registry_calls == calls + 6);       /* the same module.c reader the setting uses */
        /* A primary-adapter context (the classic family on Wine's
         * capability probe) is not given the reader: only the board's
         * module reads the 3dfx keys. */
        HGLRC (W32API *caps)(HDC) = w32_gl_caps_context;
        surface(16);
        HGLRC probe = caps(t.dc);
        assert(probe && wglMakeCurrent(t.dc, probe) && t.primary_contexts == 1);
        assert(t.registry_calls == calls + 6 && t.creates == 1);
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(probe) && DeleteDC(t.dc));
    } else {
        fprintf(stderr, "unknown scenario %s\n", s);
        return 2;
    }
    test_reset();
    printf("PASS voodoo wgl %s: queries=%u loads=%u unloads=%u creates=%u swaps=%u frames=%u drm_opens=%u\n", s,
           t.queries, t.loads, t.unloads, t.creates, t.swaps, t.frames, t.drm_opens);
    return 0;
}
