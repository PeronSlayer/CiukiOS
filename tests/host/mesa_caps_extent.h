/* SPDX-License-Identifier: MIT
 * fx-gtad3d: WineD3D's capability window larger than the screen's current
 * mode, per family. On the T23 trial (boot 187) GTA III's capability window
 * (Wine 9 platform patch, adapter_gl.c wined3d_caps_gl_ctx_create: a hidden
 * WS_OVERLAPPEDWINDOW of SM_CXSCREEN x SM_CYSCREEN) had a 1018x741 client on
 * the 1024x768 desktop when Half-Life set 640x480; every capability QUERY
 * then asked for 1018x741, above the frame buffer (drm.c dispatch: EINVAL),
 * WineD3D found no pixel format and the program lost its Direct3D HAL. A
 * Windows ICD's pixel formats belong to the device, not to a window's size
 * (Microsoft Learn, DescribePixelFormat: "The pixel formats that a device
 * context supports are identified by positive one-based integer indexes"),
 * as GLX fbconfigs belong to the screen (Mesa 7.11.2 savage_xmesa.c
 * savageFillInModes).
 *
 * The case asks, through opengl32's private WineD3D entry points, what a
 * capability window of the mode's size and one of 1018x741 admit on the
 * fixture's 640x480 mode: the capability context binds (its read-only
 * probe) and gl_caps_format admits the same formats of the screen's colour
 * depth for both, with no GPU client opened. The fixture's
 * w32_user_gl_target answers caps_extent_target() first. Formats of the
 * other depth are not asked: several fixtures model only the depth of their
 * display (they assert it in their open_device).
 *
 * The capability window's pixel format: WineD3D asks ChoosePixelFormat for
 * the screen's colour depth and no depth buffer (platform patch,
 * wined3d_caps_gl_ctx_create). In production gdi32 ranks first the formats
 * the system OpenGL offers (pixelformat.c offered_formats, the render3d
 * QUERY with CIUKI_R3D_QUERY_SYSTEM_GL: the family's Mesa formats, e.g.
 * tdfx3d_backend.c gl_depth_formats, D24S8 only on a 32 bpp VSA-100). The
 * WGL fixtures do not model that QUERY, so where ChoosePixelFormat's choice
 * is not one the family admits the case takes the admitted double-buffered
 * format that ranking gives (closest to WineD3D's request, as
 * ChoosePixelFormat's precision cost).
 *
 * CAPS_EXTENT_NO_CAPS_CONTEXT: the family's GL has no read-only capability
 * context (nouveau: Mesa 7.11.2 nouveau_context.c nouveau_context_init
 * allocates a hardware FIFO channel, nouveau_channel_alloc, so
 * sdk/mesa/drivers/nouveau/nouveau.c create refuses a read-only display);
 * its formats are still asked and its bind must be refused at both extents
 * (fx-gtad3d item 3: no WineD3D HAL on that family, an owner decision). */
#define CAPS_EXTENT_NO_CAPS_CONTEXT 1u
#ifndef CIUKI_MESA_CAPS_EXTENT_H
#define CIUKI_MESA_CAPS_EXTENT_H
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
static struct { DWORD dc; unsigned width, height; } caps_extent_model;
static int caps_extent_target(DWORD dc, DWORD *v)
{
    if (!caps_extent_model.width || dc != caps_extent_model.dc) return 0;
    v[0] = caps_extent_model.width; v[1] = caps_extent_model.height; v[2] = 8; v[3] = 0;
    return 1;
}
extern HGLRC W32API w32_gl_caps_context(HDC);
extern BOOL W32API w32_gl_caps_format(HDC, int);
/* The formats of BITS colour depth a capability window of W x H admits
 * (bit n-1 for format n); *bound: its capability context became current. */
static unsigned caps_extent_formats(HDC dc, unsigned bits, unsigned w, unsigned h,
                                    const struct render3d_service *service, int *bound)
{
    caps_extent_model.dc = (DWORD)(uintptr_t)dc; caps_extent_model.width = w; caps_extent_model.height = h;
    uint32_t handles = service->next_handle;
    HGLRC rc = w32_gl_caps_context(dc);
    *bound = rc && wglMakeCurrent(dc, rc);
    PIXELFORMATDESCRIPTOR pfd;
    int count = DescribePixelFormat(dc, 1, sizeof(pfd), &pfd);
    assert(count > 0 && count <= 32);
    unsigned mask = 0;
    for (int n = 1; n <= count; n++) {
        assert(DescribePixelFormat(dc, n, sizeof(pfd), &pfd));
        if (pfd.cColorBits == bits && w32_gl_caps_format(dc, n)) mask |= 1u << (n - 1);
    }
    if (*bound) assert(wglMakeCurrent(0, 0));
    if (rc) assert(wglDeleteContext(rc));
    /* Read-only questions: no GPU client was opened or is open. */
    assert(service->next_handle == handles && !service->drm);
    caps_extent_model.width = caps_extent_model.height = 0;
    return mask;
}
/* The formats of BITS colour depth a capability window of W x H admits,
 * without a capability context (gl_caps_format alone). */
static unsigned caps_extent_admitted(HDC dc, unsigned bits, unsigned w, unsigned h)
{
    caps_extent_model.dc = (DWORD)(uintptr_t)dc; caps_extent_model.width = w; caps_extent_model.height = h;
    PIXELFORMATDESCRIPTOR pfd;
    int count = DescribePixelFormat(dc, 1, sizeof(pfd), &pfd);
    unsigned mask = 0;
    for (int n = 1; n <= count; n++)
        if (DescribePixelFormat(dc, n, sizeof(pfd), &pfd) && pfd.cColorBits == bits && w32_gl_caps_format(dc, n))
            mask |= 1u << (n - 1);
    caps_extent_model.width = caps_extent_model.height = 0;
    return mask;
}
/* FAMILY's fixture: a 640x480 mode of BITS colour depth, its DRM service.
 * FLAGS: CAPS_EXTENT_NO_CAPS_CONTEXT. */
static void caps_extent_case_flags(const char *family, unsigned bits, const struct render3d_service *service,
                                   unsigned flags)
{
    static uint32_t pixels[640 * 480];
    struct w32_dib dib = test_dib(pixels, 640, 480, bits, 0, 1);
    HDC dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(dc);
    unsigned admitted = caps_extent_admitted(dc, bits, 640, 480);
    assert(admitted);
    /* WineD3D's capability format (adapter_gl.c wined3d_caps_gl_ctx_create,
     * the platform patch's colour depth of the current mode). */
    PIXELFORMATDESCRIPTOR pfd = {.nSize = sizeof(pfd), .nVersion = 1,
        .dwFlags = PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_DRAW_TO_WINDOW,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = (uint8_t)bits, .iLayerType = PFD_MAIN_PLANE};
    int ranked = ChoosePixelFormat(dc, &pfd), format = ranked;
    assert(ranked);
    if (!(admitted & (1u << (ranked - 1)))) {
        unsigned best = ~0u;
        for (int n = 1; n <= 32; n++) {
            PIXELFORMATDESCRIPTOR f;
            if (!(admitted & (1u << (n - 1))) || !DescribePixelFormat(dc, n, sizeof(f), &f) ||
                !(f.dwFlags & PFD_DOUBLEBUFFER)) continue;
            unsigned depth = f.cDepthBits >= 16 ? f.cDepthBits - 16u : 256u + 16u - f.cDepthBits;
            unsigned cost = depth * 512u + f.cStencilBits;
            if (cost < best) { best = cost; format = n; }
        }
        assert(best != ~0u);
    }
    assert(DescribePixelFormat(dc, format, sizeof(pfd), &pfd) && SetPixelFormat(dc, format, &pfd));
    int within = 0, larger = 0;
    unsigned fits = caps_extent_formats(dc, bits, 640, 480, service, &within);
    unsigned over = caps_extent_formats(dc, bits, 1018, 741, service, &larger);
    printf("%s capability window on the 640x480x%u mode (pixel format %d, ranked %d): 640x480 bound=%d formats=%#x; "
           "1018x741 bound=%d formats=%#x\n", family, bits, format, ranked, within, fits, larger, over);
    assert(fits == admitted && over == fits);
    if (flags & CAPS_EXTENT_NO_CAPS_CONTEXT) assert(!within && !larger);
    else assert(within && larger);
    assert(DeleteDC(dc));
    printf("PASS fx-gtad3d %s: a capability window larger than the mode admits the mode's formats%s, no GPU client\n",
           family, flags & CAPS_EXTENT_NO_CAPS_CONTEXT ? " (no read-only capability context on this family: no WineD3D HAL)"
                                                         : " and binds");
}
static void caps_extent_case(const char *family, unsigned bits, const struct render3d_service *service)
{
    caps_extent_case_flags(family, bits, service, 0);
}
#endif
