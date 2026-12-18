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
 * fixture's mode (USER's answer, gl_screen_mode: 640x480 in most fixtures,
 * 128x96 in the gen2 kernel gate): the capability context binds (its
 * read-only probe) and gl_caps_format admits the same formats of the
 * screen's colour depth for both, with no GPU client opened. The fixture's
 * w32_user_gl_target answers caps_extent_target() first. Formats of the
 * other depth are not asked: several fixtures model only the depth of their
 * display (they assert it in their open_device).
 *
 * Round 2 (review r1 finding 4): the swapchain's format question
 * (w32_gl_screen_format, the platform patch's context_choose_pixel_format)
 * at the larger window admits the same formats as the capability
 * enumeration at the mode, and none of the other depth.
 *
 * Round 2 (review r1 finding 6), CAPS_EXTENT_RACE: the fixture calls
 * caps_extent_fault() first in its gl_mesa_host_exchange and
 * caps_extent_display() in its USER mode answer. The case then models a
 * mode change that races a capability question: USER still reports a
 * 1024x768 mode until the kernel refuses an extent above the real mode with
 * EINVAL (drm.c dispatch, QUERY above the frame buffer); and transient and
 * final refusals of one QUERY. opengl32 asks again once (mesa.c
 * caps_ask_again) when the mode it reads again differs or the refusal is
 * transient (EBUSY, EAGAIN, ETIMEDOUT), never twice, and never for a final
 * refusal of the same mode (EINVAL, EACCES, EOPNOTSUPP).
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
#ifndef CIUKI_MESA_CAPS_EXTENT_H
#define CIUKI_MESA_CAPS_EXTENT_H
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#define CAPS_EXTENT_NO_CAPS_CONTEXT 1u
#define CAPS_EXTENT_RACE 2u
static struct { DWORD dc; unsigned width, height; } caps_extent_model;
/* CAPS_EXTENT_RACE's model: STALE, USER still reports the 1024x768 mode;
 * REFUSE, the error the next REFUSALS QUERYs get; QUERIES, the QUERYs seen
 * and the extent of the last one; MODE_W x MODE_H, the real mode. */
static struct {
    unsigned stale, refusals, queries, last_w, last_h, mode_w, mode_h;
    int refuse;
} caps_extent_race;
/* The fixture's gl_mesa_host_exchange asks this first: nonzero is the
 * kernel's answer to the request. */
static int caps_extent_fault(const struct ciuki_w32_render3d_args *a)
{
    if (a->action != CIUKI_R3D_DRM || a->kind != CIUKI_DRM_QUERY) return 0;
    caps_extent_race.queries++; caps_extent_race.last_w = a->width; caps_extent_race.last_h = a->height;
    if (caps_extent_race.stale && (a->width > caps_extent_race.mode_w || a->height > caps_extent_race.mode_h)) {
        caps_extent_race.stale = 0; /* the mode change has landed; USER reports it from now on */
        return -EINVAL;
    }
    if (caps_extent_race.refusals) { caps_extent_race.refusals--; return caps_extent_race.refuse; }
    return 0;
}
/* The fixture's USER mode answer (w32_user_display_caps or _mode) calls this
 * after filling V: the mode before the change while it is stale. */
static void caps_extent_display(DWORD *v)
{
    if (caps_extent_race.stale) { v[0] = 1024; v[1] = 768; }
}
static int caps_extent_target(DWORD dc, DWORD *v)
{
    if (!caps_extent_model.width || dc != caps_extent_model.dc) return 0;
    v[0] = caps_extent_model.width; v[1] = caps_extent_model.height; v[2] = 8; v[3] = 0;
    return 1;
}
extern HGLRC W32API w32_gl_caps_context(HDC);
extern BOOL W32API w32_gl_caps_format(HDC, int);
extern BOOL W32API w32_gl_screen_format(HDC, int);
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
/* A capability question refused once with REFUSE (REFUSALS times), or with
 * USER's mode stale (STALE): what gl_caps_format answers for FORMAT at the
 * 1018x741 window, and how many QUERYs it took. */
static BOOL caps_extent_raced(HDC dc, int format, unsigned stale, int refuse, unsigned refusals, unsigned *queries)
{
    caps_extent_race.stale = stale; caps_extent_race.refuse = refuse; caps_extent_race.refusals = refusals;
    caps_extent_race.queries = 0;
    caps_extent_model.dc = (DWORD)(uintptr_t)dc; caps_extent_model.width = 1018; caps_extent_model.height = 741;
    BOOL ok = w32_gl_caps_format(dc, format);
    caps_extent_model.width = caps_extent_model.height = 0;
    *queries = caps_extent_race.queries;
    caps_extent_race.stale = caps_extent_race.refusals = 0;
    return ok;
}
/* The capability context's probe at the 1018x741 window under the same
 * faults: did it bind, at which extent was its last QUERY asked. */
static int caps_extent_probe_raced(HDC dc, unsigned stale, int refuse, unsigned refusals,
                                   const struct render3d_service *service)
{
    caps_extent_race.stale = stale; caps_extent_race.refuse = refuse; caps_extent_race.refusals = refusals;
    caps_extent_race.queries = 0;
    caps_extent_model.dc = (DWORD)(uintptr_t)dc; caps_extent_model.width = 1018; caps_extent_model.height = 741;
    uint32_t handles = service->next_handle;
    HGLRC rc = w32_gl_caps_context(dc);
    int bound = rc && wglMakeCurrent(dc, rc);
    if (bound) assert(wglMakeCurrent(0, 0));
    if (rc) assert(wglDeleteContext(rc));
    assert(service->next_handle == handles && !service->drm);
    caps_extent_model.width = caps_extent_model.height = 0;
    caps_extent_race.stale = caps_extent_race.refusals = 0;
    return bound;
}
/* FAMILY's fixture: USER's mode (at most 640x480) of BITS colour depth, its
 * DRM service. FLAGS: CAPS_EXTENT_NO_CAPS_CONTEXT, CAPS_EXTENT_RACE. */
static void caps_extent_case_flags(const char *family, unsigned bits, const struct render3d_service *service,
                                   unsigned flags)
{
    DWORD mode[4] = {0, 0, 0, 0};
    assert(gl_screen_mode(mode) && mode[0] && mode[1] && mode[0] <= 640 && mode[1] <= 480);
    unsigned mw = mode[0], mh = mode[1];
    caps_extent_race.mode_w = mw; caps_extent_race.mode_h = mh;
    static uint32_t pixels[640 * 480];
    struct w32_dib dib = test_dib(pixels, 640, 480, bits, 0, 1);
    HDC dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(dc);
    unsigned admitted = caps_extent_admitted(dc, bits, mw, mh);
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
    unsigned fits = caps_extent_formats(dc, bits, mw, mh, service, &within);
    unsigned over = caps_extent_formats(dc, bits, 1018, 741, service, &larger);
    printf("%s capability window on the %ux%ux%u mode (pixel format %d, ranked %d): %ux%u bound=%d formats=%#x; "
           "1018x741 bound=%d formats=%#x\n", family, mw, mh, bits, format, ranked, mw, mh, within, fits, larger, over);
    assert(fits == admitted && over == fits);
    if (flags & CAPS_EXTENT_NO_CAPS_CONTEXT) assert(!within && !larger);
    else assert(within && larger);
    /* Round 2 (finding 4): the swapchain's question at the larger window. */
    {
        uint32_t handles = service->next_handle;
        caps_extent_model.dc = (DWORD)(uintptr_t)dc; caps_extent_model.width = 1018; caps_extent_model.height = 741;
        int count = DescribePixelFormat(dc, 1, sizeof(pfd), &pfd);
        unsigned screen = 0;
        for (int n = 1; n <= count; n++) {
            PIXELFORMATDESCRIPTOR f;
            assert(DescribePixelFormat(dc, n, sizeof(f), &f));
            BOOL ok = w32_gl_screen_format(dc, n);
            if (f.cColorBits == bits) assert(!ok == !(admitted & (1u << (n - 1))));
            else assert(!ok);
            if (ok) screen |= 1u << (n - 1);
        }
        caps_extent_model.width = caps_extent_model.height = 0;
        assert(screen == admitted && service->next_handle == handles && !service->drm);
        printf("%s swapchain format question at the 1018x741 window: formats=%#x (the mode's)\n", family, screen);
    }
    if (flags & CAPS_EXTENT_RACE) {
        int n = 0;
        while (!(admitted & (1u << n))) n++;
        int f = n + 1;
        unsigned q = 0;
        /* USER reported the old 1024x768 mode: the question at 1018x741 is
         * refused (EINVAL above the new frame buffer), the mode read again
         * differs, the question is asked once more at the new mode. */
        assert(caps_extent_raced(dc, f, 1, 0, 0, &q) && q == 2 && caps_extent_race.last_w == mw &&
               caps_extent_race.last_h == mh);
        /* A transient refusal is asked again once, after the pause. */
        static const int transient[] = {-EBUSY, -EAGAIN, -ETIMEDOUT};
        for (unsigned i = 0; i < 3; i++) assert(caps_extent_raced(dc, f, 0, transient[i], 1, &q) && q == 2);
        /* Never twice. */
        assert(!caps_extent_raced(dc, f, 0, -EBUSY, 2, &q) && q == 2);
        /* A final refusal with the same mode costs no second question. */
        static const int final[] = {-EINVAL, -EACCES, -EOPNOTSUPP, -EIO};
        for (unsigned i = 0; i < 4; i++) assert(!caps_extent_raced(dc, f, 0, final[i], 1, &q) && q == 1);
        caps_extent_race.refusals = 0;
        assert(caps_extent_formats(dc, bits, 1018, 741, service, &larger) == admitted); /* nothing left over */
        if (!(flags & CAPS_EXTENT_NO_CAPS_CONTEXT)) {
            /* The capability context's probe under the same race binds. */
            assert(caps_extent_probe_raced(dc, 1, 0, 0, service) && caps_extent_race.last_w == mw &&
                   caps_extent_race.last_h == mh);
            assert(caps_extent_probe_raced(dc, 0, -EBUSY, 1, service));
            assert(!caps_extent_probe_raced(dc, 0, -EBUSY, 2, service));
            assert(!caps_extent_probe_raced(dc, 0, -EACCES, 1, service));
        }
        printf("PASS fx-gtad3d round 2 %s: a capability question refused during a mode change (stale USER mode, "
               "EBUSY, EAGAIN, ETIMEDOUT) is asked once more and admitted; EINVAL, EACCES, EOPNOTSUPP, EIO of the "
               "same mode and a second refusal are final%s\n", family,
               flags & CAPS_EXTENT_NO_CAPS_CONTEXT ? "" : "; the capability probe likewise");
    }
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
