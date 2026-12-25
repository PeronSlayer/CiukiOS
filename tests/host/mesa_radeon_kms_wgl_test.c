/* SPDX-License-Identifier: MIT
 * Production WGL/Mesa context and presentation selection. The LP64
 * supplemental tier calls the process transport directly: its pointers
 * do not fit the real ILP32 CONTROL_REF record. The i386 build uses the
 * production wire and is a lead execution gate. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#include "driver.h"
#include "tests/host/win32/gdi32/support.h"
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#include <w32/display_lease.h>
#define RADEON_KMS_LOADER_TRANSPORT_ONLY
#include "mesa_radeon_kms_loader_test.c"
static HDC dc;
static unsigned windowed, opens, closes, window_presents, target_bits = 32;
static unsigned target_width = 64, target_height = 32;
HGLRC W32API w32_gl_caps_context(HDC);
static const struct ciuki_w32_compat compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
void test_gl_diagnostic(const char *line) { (void)line; }
BOOL w32_user_gl_target(DWORD handle, DWORD *v)
{
    if (handle != dc) return 0;
    v[0] = target_width; v[1] = target_height; v[2] = 7; v[3] = !windowed; return 1;
}
BOOL w32_user_gl_damage(DWORD handle) { return handle == dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0] = 64; v[1] = 32; v[2] = target_bits; return 1; }
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7);
    *l = (struct dd_lease){1, 11, 12, w, h, bpp, w * (bpp / 8), bpp == 32 ? 1u : 2u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
int32_t w32_user_gl_window(DWORD handle, DWORD action, DWORD *v)
{
    assert(windowed && handle == dc && action <= 2);
    if (action == 1) { v[0] = 21; v[1] = 12; v[2] = target_width; v[3] = target_height; }
    return 0;
}
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p)
{ (void)p; a->result = 1; return 0; }
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    switch (a->kind) {
    case CIUKI_DRM_QUERY: case CIUKI_DRM_OPEN: case CIUKI_DRM_BUFFERS: {
        if (a->kind == CIUKI_DRM_OPEN) { a->context = ++opens; }
        if (a->kind == CIUKI_DRM_BUFFERS) {
            unsigned front, back, pitch;
            assert(!buffers(&k, a->width, a->height, &front, &back, &pitch));
        }
        struct ciuki_drm_info info = {.version = CIUKI_DRM_VERSION, .driver = CM_RADEON_KMS_DRIVER_ID,
            .chipset = k.device, .generation = 12, .width = a->width, .height = a->height,
            .color_bits = a->format, .depth_bits = a->levels,
            .back = a->kind == CIUKI_DRM_QUERY ? 0u : k.server_name, .color_pitch = k.pitch};
        assert(a->bytes == sizeof(info)); memcpy(data, &info, sizeof(info)); return 0;
    }
    case CIUKI_DRM_CLOSE: closes++; return 0;
    case CIUKI_DRM_CONTROL:
        /* There is no separate Voodoo add-in adapter in this fixture. */
        assert(a->token == CIUKI_DRM_VOODOO_TOKEN); return -ENODEV;
    case CIUKI_DRM_CONTROL_REF: {
        struct ciuki_drm_ioctl_ref *r = data;
        return transport(&k, a->resource, (void *)(uintptr_t)r->argument_address, r->argument_bytes);
    }
    case CIUKI_DRM_PRESENT_WINDOW:
        assert(windowed && k.presents); window_presents++; a->levels = 2; a->ordinal_lo = 1; return 0;
    default: fprintf(stderr, "unexpected WGL kind %u\n", a->kind); abort();
    }
}
int __real_cm_radeon_kms_wire_control(void *, cm_exchange, unsigned, void *, size_t);
static int process_exchange(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{ (void)opaque; return gl_mesa_host_exchange(a, data); }
int __wrap_cm_radeon_kms_wire_control(void *, cm_exchange, unsigned, void *, size_t);
int __wrap_cm_radeon_kms_wire_control(void *opaque, cm_exchange exchange, unsigned request, void *data, size_t bytes)
{
    if (sizeof(void *) == 4) return __real_cm_radeon_kms_wire_control(opaque, exchange, request, data, bytes);
    (void)opaque; (void)exchange;
    return transport(&k, request, data, bytes);
}
static void session(unsigned device, int window)
{
    memset(&k, 0, sizeof(k)); k.device = device; k.name = 100; k.server_name = 99; k.pitch = 256;
    k.width = target_width = 64; k.height = target_height = 32;
    (void)new_bo(k.pitch * 32, k.server_name);
    windowed = window; opens = closes = window_presents = 0;
    static uint32_t pixels[64 * 32];
    struct w32_dib dib = test_dib(pixels, 64, 32, 32, 0, 1);
    dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0); assert(dc);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1,
        .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = 32, .cDepthBits = 24, .cStencilBits = 8};
    int pf = ChoosePixelFormat(dc, &pfd); assert(pf && SetPixelFormat(dc, pf, &pfd));
    HGLRC caps = w32_gl_caps_context(dc);
    assert(caps && wglMakeCurrent(dc, caps) && gl_current()->mesa_private);
    assert(strstr((const char *)w32_glGetString(GL_RENDERER), "R100") ||
           strstr((const char *)w32_glGetString(GL_RENDERER), "R200"));
    GLint max_texture = 0;
    w32_glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture); assert(max_texture >= 1024);
    w32_glFlush(); w32_glFinish(); assert(w32_glGetError() == GL_NO_ERROR);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(caps));
    assert(!opens && !closes && !k.cs && !k.maps && !k.presents && k.creates == 1);
    HGLRC rc = wglCreateContext(dc); assert(rc && wglMakeCurrent(dc, rc) && gl_current()->mesa_private);
    w32_glViewport(0, 0, 64, 32);
    w32_glClearColor(1, 0, 0, 1); w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(dc));
    assert(k.cs && k.presents && opens == 1 && (!window || window_presents == 1));
    k.stale = 1;
    assert(w32_gl_swap(dc) && k.queries == 1 && (!window || window_presents == 2));
    void *context = gl_mesa_context(gl_current());
    target_width = 130; target_height = 70;
    assert(w32_gl_swap(dc) && gl_mesa_context(gl_current()) == context); /* no rebind after WM_SIZE */
    w32_glViewport(0, 0, 130, 70); w32_glClear(GL_COLOR_BUFFER_BIT);
    assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(dc) && k.width == 130 && opens == 1);
    target_width = 64; target_height = 32;
    assert(wglMakeCurrent(dc, rc) && gl_mesa_context(gl_current()) == context);
    w32_glClear(GL_COLOR_BUFFER_BIT);
    assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(dc) && k.width == 64 && opens == 1);
    k.refuse_unmap = 1;
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    assert(!closes && k.maps > k.unmaps);
    k.refuse_unmap = 0;
    /* A new device operation retries the owner WGL released. QUERY itself
     * allocates no BO, opens no kernel client and sends no DRM command. */
    struct ciuki_w32_render3d_args q = {.width = 64, .height = 32, .format = 32, .levels = 24};
    struct cm_device *probe = cm_device_probe(process_exchange, NULL, &q);
    assert(probe); cm_device_close(probe);
    assert(closes == 1 && k.maps == k.unmaps);
    assert(DeleteDC(dc));
    for (unsigned i = 1; i <= k.next; i++) free(k.bo[i].data);
    printf("WGL classic KMS %04x %s: production context, GEM/CS, DDX back, ESTALE, presentation route PASS (%s wire)\n",
           device, window ? "window" : "fullscreen", sizeof(void *) == 4 ? "production ILP32" : "supplemental native");
}
int main(void)
{
    session(0x5144, 0); session(0x5144, 1); session(0x514c, 0); session(0x514c, 1);
    return 0;
}
