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
 * w32_user_gl_damage, and runs window_model_case() with its DC and service. */
#ifndef CIUKI_MESA_WINDOW_REFUSAL_H
#define CIUKI_MESA_WINDOW_REFUSAL_H
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#define WINDOW_MODEL_TOKEN 21u
static struct {
    int on;
    HDC dc;
    struct render3d_service *service;
    unsigned requests, releases, swapping, damage, refused, provider_records, open_records;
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
    if (!window_model.on || a->kind == CIUKI_DRM_QUERY) return 0;
    assert(a->token == WINDOW_MODEL_TOKEN && a->generation == window_model.service->generation);
    if (a->kind != CIUKI_DRM_OPEN || !drm_window_open_refused(window_model.service)) return 0;
    window_model.refused++;
    return -95;   /* -EOPNOTSUPP, display_drawable_drm_control */
}
static void window_model_case(const char *family, HDC dc, struct render3d_service *s, const unsigned *opens, int rgb565)
{
    /* The family's kernel driver table has no present_window. */
    assert(drm_window_open_refused(s));
    memset(&window_model, 0, sizeof(window_model));
    window_model.on = 1; window_model.dc = dc; window_model.service = s;
    unsigned none = 0, before = opens ? *opens : 0;
    if (!opens) opens = &none;   /* no counter: !s->drm is the evidence */
    HGLRC rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc));
    struct gl_context *c = gl_current();
    assert(c && !c->mesa_private && !c->mesa_window && *opens == before && !s->drm && !window_model.swapping);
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
    printf("%s: windowed WGL context: %s, software provider, frame composed into the window PASS\n", family,
           rgb565 ? "16 bpp (no GPU region asked; the kernel would refuse the window OPEN: no window present)"
                  : "the kernel refused the window drawable's DRM_OPEN (no window present), region given back");
}
#endif
