/* SPDX-License-Identifier: MIT
 * fx-d3dsav round 5 (lead decision 2026-11-23 02:20 item 1): a windowed
 * WGL context on a family whose kernel DRM driver has no present_window.
 *
 * The kernel (core/display_drawable.c display_drawable_drm_control) refuses
 * the window drawable's CIUKI_DRM_OPEN with EOPNOTSUPP when
 * drm_window_open_refused() is true for the bound service; before round 5
 * the OPEN succeeded and every swap failed (drm_present_window: EOPNOTSUPP).
 * This model applies the same rule with the real drm.c helper on the test's
 * service, i.e. on that family's driver table, and checks the client side:
 * opengl32 keeps the HGLRC on its software provider, gives the GPU region
 * back (USER action 0), records the choice once, and the software frame
 * reaches the window through the RAM composition (StretchDIBits + damage).
 * A 16 bpp context never asks for a region (fx-glwindow: XRGB8888 only), so
 * there the record says reason=window and no OPEN is sent.
 *
 * The including test calls window_model_open() first in its
 * gl_mesa_host_exchange, answers !window_model.on as USER's lease
 * eligibility (w32_user_gl_target values[3]), counts window_model.damage in
 * w32_user_gl_damage, and runs window_model_case() with its DC and service.
 *
 * fx-gpuhist round 24 (lead decision 4): every family of this header gets a
 * kernel window present. For such a family (drm_window_open_refused false)
 * window_model_case() runs the acceptance case instead: the windowed context
 * is a hardware context bound through the window's GPU region, its swaps are
 * CIUKI_DRM_PRESENT_WINDOW of the intact front plane reaching the family's
 * real kernel table (drm.c drm_present_window, as core/display_drawable.c
 * calls it), the drawable's boxes those of a window at 100,50 on a 1024x768
 * screen with its lower right part covered. The including test then calls
 * window_model_request() first (it answers the window drawable's
 * PRESENT_WINDOW and refuses its PRESENT/PRESENT_PLANE, as the kernel does)
 * and ORs window_model_lease(a) into the authority it gives drm_dispatch (the
 * drawable authorises its client, display_drawable_drm_control). */
#ifndef CIUKI_MESA_WINDOW_REFUSAL_H
#define CIUKI_MESA_WINDOW_REFUSAL_H
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "mesa_presented.h" /* fx-hlreturn: every swap is checked */
#define WINDOW_MODEL_TOKEN 21u
static struct {
    int on;
    HDC dc;
    struct render3d_service *service;
    unsigned requests, releases, swapping, damage, refused, provider_records, open_records, queries;
    unsigned presents, present_plane, present_boxes, present_errors;   /* round 24: the acceptance case */
    char provider[256], open[128];
} window_model;
/* USER's GPU window region (user32 paint.c w32_user_gl_window): 1 asks for
 * the client area (handle, generation, width, height), 2 the first GPU
 * swap, 0 gives it back. */
int32_t w32_user_gl_window(DWORD dc, DWORD action, DWORD *out)
{
    assert(window_model.on && dc == window_model.dc && action <= 2);
    if (action == 1) {
        window_model.requests++;
        out[0] = WINDOW_MODEL_TOKEN; out[1] = window_model.service->generation; out[2] = 640; out[3] = 480;
    }
    if (action == 2) window_model.swapping++;
    if (!action) window_model.releases++;
    return 0;
}
void test_gl_diagnostic(const char *line)
{
#ifdef WINDOW_MODEL_DIAG_HOOK
    WINDOW_MODEL_DIAG_HOOK(line); /* fx-chromefin part 14: the includer's own records */
#endif
    if (!window_model.on) return;
    if (!strncmp(line, "[gl] provider=software reason=", 30)) {
        assert(strlen(line) < sizeof(window_model.provider));
        strcpy(window_model.provider, line); window_model.provider_records++;
    }
    if (!strncmp(line, "[gl] mesa phase=open ", 21)) {
        assert(strlen(line) < sizeof(window_model.open));
        strcpy(window_model.open, line); window_model.open_records++;
    }
}
/* The window drawable's authority for a request of the windowed client:
 * the kernel's OPEN refusal (EOPNOTSUPP), or 0 to let the test's own
 * exchange handle the request (a family with a window present, never one
 * of the families that include this file). */
static int window_model_open(const struct ciuki_w32_render3d_args *a)
{
    if (!window_model.on) return 0;
    /* round 22: opengl32's window-first metadata QUERY (mesa.c open_device, round 21 decision 2) follows a window OPEN that
     * named no family. These families have no module, so the kernel's answer changes nothing for the client (reselect
     * finds no DLL); the model answers it with a refusal, as a kernel that plans no layout would, rather than reaching the
     * including test's driver mock, which opens a device for any request. One QUERY at most. */
    if (a->kind == CIUKI_DRM_QUERY) {
        window_model.queries++;
        /* round 24: a family that presents windows answers it (the 16-bit window branch names the family by it). */
        return drm_window_open_refused(window_model.service) ? -95 : 0;
    }
    assert(a->token == WINDOW_MODEL_TOKEN && a->generation == window_model.service->generation);
    if (a->kind != CIUKI_DRM_OPEN || !drm_window_open_refused(window_model.service)) return 0;
    window_model.refused++;
    return -95;   /* -EOPNOTSUPP, display_drawable_drm_control */
}
/* round 24: true for a request of the window drawable's client (the
 * drawable's token and generation): the drawable authorises it. */
static int window_model_lease(const struct ciuki_w32_render3d_args *a)
{
    return window_model.on && a->token == WINDOW_MODEL_TOKEN && a->generation == window_model.service->generation;
}
/* round 24: the drawable's side of the window drawable's requests, before
 * the including test's own exchange. Returns 1 with *result set when the
 * request is answered here: the refusal of a family without a window
 * present (window_model_open), PRESENT and PRESENT_PLANE of the window
 * client (-EACCES: no lease), and PRESENT_WINDOW, which goes to the real
 * drm_present_window with the drawable's placed boxes on a 1024x768 screen
 * of the test's format (pid 10, the tests' client process). */
static int window_model_request(struct ciuki_w32_render3d_args *a, const struct fb_device *fb, int *result)
{
    if (!window_model.on) return 0;
    int refused = window_model_open(a);
    if (refused) { *result = refused; return 1; }
    if (!window_model_lease(a)) return 0;
    if (a->kind == CIUKI_DRM_PRESENT || a->kind == CIUKI_DRM_PRESENT_PLANE) { *result = -13; return 1; }
    if (a->kind != CIUKI_DRM_PRESENT_WINDOW) return 0;
    struct fb_device screen = *fb;
    screen.width = 1024; screen.height = 768; screen.pitch = 1024 * (fb->bpp ? fb->bpp / 8 : 4);
    screen.size = screen.pitch * 768;
    struct render3d_window w = {.x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                .box = {{100, 50, 420, 530}, {420, 50, 740, 290}}};
    *result = drm_present_window(window_model.service, 10, a, &screen, &w);
    if (*result) window_model.present_errors++;
    else { window_model.presents++; window_model.present_plane = a->resource; window_model.present_boxes += w.count; }
    return 1;
}
/* fx-d3dsav round 6: opengl32's private gl_caps_window (WineD3D's
 * WINED3DCAPS2_CANRENDERWINDOWED) over a read-only capability context, in
 * the tests whose DRM model answers the read-only QUERY as the kernel does
 * (no private device) and define WINDOW_MODEL_CAPS: Rage 128, i810, 3dfx.
 * The MGA, SiS, Unichrome, Radeon and nouveau models open no capability
 * context; on Mach64 releasing one exits the process upstream
 * (mach64DDFlush -> mach64FlushDMALocked on the read-only device; reported,
 * fx-d3dsav round 6). Every family's answer also follows from its adapter
 * table (test_presenter_display.test_window_present_families). */
extern HGLRC W32API w32_gl_caps_context(HDC);
extern BOOL W32API w32_gl_caps_window(HDC);
#ifdef WINDOW_MODEL_CAPS
static int window_model_caps(HDC dc)
{
    HGLRC caps = w32_gl_caps_context(dc);
    assert(caps && wglMakeCurrent(dc, caps) && gl_current()->mesa_private);
    int answer = w32_gl_caps_window(dc);
    assert(!w32_gl_caps_window((HDC)(uintptr_t)0x7777));   /* another DC: no answer */
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(caps));
    return answer;
}
#endif
/* round 24: the acceptance case (the family's kernel table presents
 * windows). The context is a hardware context bound through the window's
 * GPU region (a 16-bit one too: opengl32 gl_module_window16 names the
 * family, whose 16-bit buffers are the desktop's R5G6B5); two swaps are two
 * PRESENT_WINDOW of the front plane through the real kernel table; nothing
 * is composed in RAM; the client closes with the context. */
static void window_model_accepted(const char *family, HDC dc, struct render3d_service *s, const unsigned *opens, int rgb565)
{
    extern int W32API GetDeviceCaps(HDC, int);
#ifdef WINDOW_MODEL_CAPS
    unsigned caps_before = opens ? *opens : 0;
    int bits = GetDeviceCaps(dc, 12 /* BITSPIXEL */);
    /* round 25 (lead decision 8): WineD3D's windowed rendering is reported on a 16 bpp desktop too, for a family
     * whose hardware renders windows at the desktop's 16-bit depth (opengl32 gl_caps_window over
     * gl_mesa_window_16bit_family, module.h gl_module_window16): every family that reaches this acceptance case. */
    assert(bits >= 24 || bits == 16);
    assert(window_model_caps(dc) == 1 && (!opens || *opens == caps_before) && !s->drm);
    const char *caps = bits >= 24 ? "gl_caps_window 1; " : "gl_caps_window 1 (16 bpp DC); ";
#else
    const char *caps = "";
#endif
    memset(&window_model, 0, sizeof(window_model));
    window_model.on = 1; window_model.dc = dc; window_model.service = s;
    unsigned none = 0, before = opens ? *opens : 0;
    if (!opens) opens = &none;
    HGLRC rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc));
    struct gl_context *c = gl_current();
    assert(c && c->mesa_private && c->mesa_window);
    assert(window_model.requests == 1 && !window_model.refused && !window_model.releases);
    assert(s->drm && (opens == &none || *opens == before + 1));
    assert(!window_model.provider_records);
    w32_glViewport(0, 0, 640, 480);
    w32_glDisable(GL_DEPTH_TEST); w32_glDisable(GL_TEXTURE_2D); w32_glDisable(GL_BLEND);
    for (unsigned frame = 0; frame < 2; frame++) {
        w32_glClearColor(0, 0, 1, 1); w32_glClear(GL_COLOR_BUFFER_BIT);
        w32_glBegin(GL_TRIANGLES); w32_glColor3f(1, 0, 0);
        w32_glVertex2f(-1, -1); w32_glVertex2f(1, -1); w32_glVertex2f(-1, 1);
        w32_glEnd();
        assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(dc));
    }
    assert(window_model.presents == 2 && window_model.present_plane == CIUKI_DRM_FRONT && window_model.present_boxes == 4);
    assert(!window_model.present_errors && window_model.swapping == 1 && !window_model.damage);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !s->drm);
    window_model.on = 0;
    printf("%s: %swindowed WGL context (%s): hardware context through the window's GPU region, two swaps as "
           "PRESENT_WINDOW of the front plane into the window's 2 visible boxes through the family's kernel "
           "present_window, nothing composed in RAM PASS\n", family, caps, rgb565 ? "16-bit on a 16 bpp desktop" : "32-bit");
}
static void window_model_case(const char *family, HDC dc, struct render3d_service *s, const unsigned *opens, int rgb565)
{
    if (!drm_window_open_refused(s)) { window_model_accepted(family, dc, s, opens, rgb565); return; }
    /* The family's kernel driver table has no present_window, and its Mesa
     * adapter reports no windowed rendering to WineD3D (round 6). */
    assert(drm_window_open_refused(s));
#ifdef WINDOW_MODEL_CAPS
    unsigned caps_before = opens ? *opens : 0;
    assert(!window_model_caps(dc) && (!opens || *opens == caps_before) && !s->drm);
    const char *caps = "gl_caps_window 0; ";
#else
    const char *caps = "";
#endif
    memset(&window_model, 0, sizeof(window_model));
    window_model.on = 1; window_model.dc = dc; window_model.service = s;
    unsigned none = 0, before = opens ? *opens : 0;
    if (!opens) opens = &none;   /* no counter: !s->drm is the evidence */
    HGLRC rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc));
    struct gl_context *c = gl_current();
    assert(c && !c->mesa_private && !c->mesa_window);
    assert(window_model.queries <= 1 && *opens == before);
    assert(!s->drm && !window_model.swapping);
    assert(window_model.provider_records == 1);
    if (rgb565) {
        /* No region is asked for a 16 bpp context; no OPEN reaches the kernel. */
        assert(!window_model.requests && !window_model.releases && !window_model.refused && !window_model.open_records);
        assert(strstr(window_model.provider, "[gl] provider=software reason=window error=0 "));
    } else {
        assert(window_model.requests == 1 && window_model.releases == 1 && window_model.refused == 1);
        assert(window_model.open_records == 1 && strstr(window_model.open, "result=refused error=-95 attempts=1"));
        assert(strstr(window_model.provider, "[gl] provider=software reason=window-open error=95 "));
    }
    /* The software provider renders and its frame is composed into the window. */
    w32_glViewport(0, 0, 640, 480);
    w32_glDisable(GL_DEPTH_TEST); w32_glDisable(GL_TEXTURE_2D); w32_glDisable(GL_BLEND);
    w32_glClearColor(0, 0, 1, 1); w32_glClear(GL_COLOR_BUFFER_BIT);
    w32_glBegin(GL_TRIANGLES); w32_glColor3f(1, 0, 0);
    w32_glVertex2f(-1, -1); w32_glVertex2f(3, -1); w32_glVertex2f(-1, 3);
    w32_glEnd();
    unsigned char pixel[4] = {0};
    w32_glReadPixels(320, 240, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    assert(w32_glGetError() == GL_NO_ERROR && pixel[0] > 200 && pixel[2] < 50);
    assert(w32_gl_swap(dc) && window_model.damage == 1);
    assert(window_model.requests == (rgb565 ? 0u : 1u) && !window_model.swapping && *opens == before && !s->drm);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    window_model.on = 0;
    printf("%s: %swindowed WGL context: %s, software provider, frame composed into the window PASS\n", family, caps,
           rgb565 ? "16 bpp (no GPU region asked; the kernel would refuse the window OPEN: no window present)"
                  : "the kernel refused the window drawable's DRM_OPEN (no window present), region given back");
}
#endif
