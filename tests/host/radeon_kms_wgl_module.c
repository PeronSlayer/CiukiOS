/* SPDX-License-Identifier: MIT
 * Supplemental LP64 WGL boundary connected to the actual DRM/DDX fixture.
 * Only the ILP32 pointer conversion and display/DC service are host seams.
 * Rendering, GEM/CS, classic loader and WGL dispatch are production code.
 */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#include "driver.h"
#include "tests/host/win32/gdi32/support.h"
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#include <w32/display_lease.h>
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
static const struct cm_display *active;
static int (*present_window)(void *);
static HDC dc;
static unsigned windowed, opens, closes;
static const struct ciuki_w32_compat compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
void test_gl_diagnostic(const char *line) { (void)line; }
BOOL w32_user_gl_target(DWORD handle, DWORD *v)
{
    if (handle != dc) return 0;
    v[0] = active->width; v[1] = active->height; v[2] = 7; v[3] = !windowed; return 1;
}
BOOL w32_user_gl_damage(DWORD handle) { return handle == dc; }
BOOL w32_user_display_mode(DWORD *v)
{ v[0] = active->width; v[1] = active->height; v[2] = active->color_bits; return 1; }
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
    if (action == 1) { v[0] = 21; v[1] = 12; v[2] = active->width; v[3] = active->height; }
    return 0;
}
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p)
{ (void)a; (void)p; assert(!"unexpected CPU display fallback"); return -EOPNOTSUPP; }
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    switch (a->kind) {
    case CIUKI_DRM_QUERY: case CIUKI_DRM_OPEN: {
        if (a->kind == CIUKI_DRM_OPEN) a->context = ++opens;
        struct ciuki_drm_info info = {.version = CIUKI_DRM_VERSION, .driver = active->driver,
            .chipset = active->chipset, .generation = 12, .width = a->width, .height = a->height,
            .color_bits = a->format, .depth_bits = a->levels,
            .back = a->kind == CIUKI_DRM_QUERY ? 0u : active->back, .color_pitch = active->color_pitch};
        assert(a->bytes == sizeof(info)); memcpy(data, &info, sizeof(info)); return 0;
    }
    case CIUKI_DRM_CLOSE: closes++; return 0;
    case CIUKI_DRM_CONTROL:
        assert(a->token == CIUKI_DRM_VOODOO_TOKEN); return -ENODEV;
    case CIUKI_DRM_PRESENT_WINDOW:
        assert(windowed && present_window);
        a->levels = 2; a->ordinal_lo = 1; return present_window(active->opaque);
    default: assert(!"unexpected connected WGL request"); return -EINVAL;
    }
}
int __wrap_cm_radeon_kms_wire_control(void *, cm_exchange, unsigned, void *, size_t);
int __wrap_cm_radeon_kms_wire_control(void *opaque, cm_exchange exchange, unsigned request, void *data, size_t bytes)
{
    (void)opaque; (void)exchange;
    return active->ioctl(active->opaque, request, data, bytes);
}
int cm_test_wgl_render(const struct cm_display *, int, int (*)(void *));
int cm_test_wgl_render(const struct cm_display *display, int window, int (*window_copy)(void *))
{
    active = display; windowed = !!window; present_window = window_copy; opens = closes = 0;
    void *pixels = calloc(display->height, display->width * (display->color_bits / 8)); assert(pixels);
    struct w32_dib dib = test_dib(pixels, display->width, display->height, display->color_bits, 0, 1);
    dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0); assert(dc);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1,
        .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = display->color_bits, .cDepthBits = 24, .cStencilBits = 8};
    int pf = ChoosePixelFormat(dc, &pfd); assert(pf && SetPixelFormat(dc, pf, &pfd));
    HGLRC rc = wglCreateContext(dc); assert(rc && wglMakeCurrent(dc, rc) && gl_current()->mesa_private);
    w32_glViewport(0, 0, display->width, display->height);
    w32_glClearColor(0, 1, 0, 1); w32_glClear(GL_COLOR_BUFFER_BIT);
    w32_glColor3f(0, 0, 1); w32_glBegin(GL_TRIANGLES);
    w32_glVertex2f(-.75f, -.75f); w32_glVertex2f(.75f, -.75f); w32_glVertex2f(0, .75f); w32_glEnd();
    assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(dc));
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    assert(opens == 1 && closes == 1 && DeleteDC(dc));
    free(pixels); active = NULL; dc = 0;
    return 0;
}
