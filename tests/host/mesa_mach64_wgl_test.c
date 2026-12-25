/* SPDX-License-Identifier: MIT
 * Production WGL stdcall front end -> shared Mesa (mach64 adapter) -> copied
 * DRM dispatcher -> mach64 family client -> the unmodified drm.git module in
 * pseudo-DMA mode -> independent register/VRAM decoder. Only the physical
 * owner and the display lease provider are mocked. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#include <ciuki/fbdev.h>
#include "tests/host/win32/gdi32/support.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/mach64/mesa_drm.h"
#include "ciuki_mesa.h"
#include "mesa_mach64_mock.h"
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#define WINDOW_MODEL_CAPS 1 /* fx-d3dsav round 7: the model answers the read-only QUERY; releasing a capability
                              context no longer exits (sdk/mesa/drivers/mach64/mach64.c) */
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
static struct {
    struct mock gpu;
    struct mach64_mesa_owner owner;
    struct mach64_mesa_device device;
    struct render3d_service *service;
    HDC dc;
    unsigned token, generation, initializes, presents, guard_checks;
    int no_lease, retire_error;
} model;
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
#include "mesa_caps_extent.h" /* fx-gtad3d */
BOOL w32_user_gl_target(DWORD dc, DWORD *v) { if (caps_extent_target(dc, v)) return 1; if (dc != model.dc) return 0; v[0] = 640; v[1] = 480; v[2] = 7; v[3] = !window_model.on; return 1; }
BOOL w32_user_gl_damage(DWORD dc) { if (window_model.on && dc == model.dc) window_model.damage++; return dc == model.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0] = 640; v[1] = 480; v[2] = 16; return 1; }
#include <w32/display_lease.h>
#include "mesa_open_sequence.h" /* fx-i740 round 6 */
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7 && w == 640 && h == 480 && bpp == 16);
    *l = (struct dd_lease){!model.no_lease, model.token, model.generation, w, h, bpp, w * 2, 2u /* CIUKI_PRESENT_RGB565 */};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p) { (void)p; a->result = 1; return 0; }
static bool qualified(void *device, uint32_t generation)
{ struct mach64_mesa_device *d = device; return d->owner->ready && generation == model.generation; }
static int initialize(void *ctx, const struct mach64_mesa_config *c) { struct mock *m = ctx; m->config = *c; model.initializes++; return 0; }
static int guards(void *ctx, const struct mach64_mesa_config *c) { (void)ctx; (void)c; model.guard_checks++; return model.retire_error; }
static int owner_idle(void *ctx) { (void)ctx; return 0; }
static int present(void *ctx, const struct mach64_mesa_config *c, const struct fb_device *fb)
{
    (void)ctx; assert(fb->generation == model.generation && fb->bpp == 16 && c->width == 640);
    model.presents++; return 0;
}
/* fx-gpuhist round 24: the owner's windowed swap (mesa_platform.c present_window): the front plane into the
 * drawable's boxes, already admitted by the real mesa_owner.c against the window and the screen. */
static unsigned window_copies;
static int present_window(void *ctx, const struct mach64_mesa_config *c, const struct fb_device *fb, uint32_t offset,
                          const struct render3d_window *w)
{
    (void)ctx;
    assert(fb->generation == model.generation && fb->bpp == 16 && c->color_bits == 16 && c->width == 640 && c->height == 480);
    assert(offset == c->front && w->x == 100 && w->y == 50 && w->count == 2 && !drm_window_boxes_check(w, fb, c->width, c->height));
    window_copies += w->count; return 0;
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    open_sequence_note(a); /* fx-i740 round 6 */
    struct fb_device fb = {.width = 640, .height = 480, .bpp = 16, .pitch = 1280, .size = 640 * 480 * 2, .generation = model.generation};
    int window_result; /* fx-d3dsav round 5; fx-gpuhist round 24: the window drawable's side */
    if (window_model_request(a, &fb, &window_result)) return window_result;
    int e = drm_dispatch(model.service, 10, a, data, a->bytes, &fb,
                         (a->token == model.token && a->generation == model.generation) || window_model_lease(a));
    if (e && a->kind != CIUKI_DRM_QUERY) fprintf(stderr, "DRM kind=%u command=%u bytes=%u error=%d\n", a->kind, a->resource, a->bytes, e);
    return e;
}
static void triangle(void)
{
    w32_glBegin(GL_TRIANGLES); w32_glColor4f(1, .5f, .25f, .5f);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0); w32_glVertex3f(-.5f, -.5f, 0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0); w32_glVertex3f(.5f, -.5f, 0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1); w32_glVertex3f(-.5f, .5f, 0);
    w32_glEnd();
}
static void ownership(void)
{
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_QUERY, .width = 640, .height = 480, .format = 16, .levels = 16,
        .token = model.token, .generation = model.generation, .bytes = sizeof(struct ciuki_drm_info)};
    struct ciuki_drm_info info;
    assert(!gl_mesa_host_exchange(&a, &info) && info.driver == 8 && !model.initializes && !model.service->drm);
    a.levels = 24; assert(gl_mesa_host_exchange(&a, &info) == -95); a.levels = 16;
    a.kind = CIUKI_DRM_OPEN; assert(!gl_mesa_host_exchange(&a, &info) && model.initializes == 1);
    a.kind = CIUKI_DRM_PRESENT; a.bytes = 0; unsigned count = model.presents;
    struct fb_device fb = {.width = 640, .height = 480, .bpp = 16, .generation = model.generation};
    assert(drm_dispatch(model.service, 11, &a, NULL, 0, &fb, true) == -13);
    a.token++; assert(gl_mesa_host_exchange(&a, NULL) == -13); a.token--;
    a.generation++; assert(gl_mesa_host_exchange(&a, NULL) == -13); a.generation--;
    a.context++; assert(gl_mesa_host_exchange(&a, NULL) == -13); a.context--;
    assert(drm_dispatch(model.service, 10, &a, NULL, 0, &fb, false) == -13 && model.presents == count);
    a.kind = CIUKI_DRM_CLOSE; model.retire_error = -5;
    assert(gl_mesa_host_exchange(&a, NULL) == -5 && model.service->drm);
    model.retire_error = 0; model.owner.ready = 1; model.service->quarantined = false; model.service->admission = true;
    assert(!gl_mesa_host_exchange(&a, NULL) && !model.service->drm);
    puts("Mach64 family module: read-only QUERY (D16 only), process/token/generation/handle/lease rejection, failed retirement retains client PASS");
}
/* fx-d3dsav round 7 (lead decision 2 on round 6): WineD3D's adapter probe
 * on a read-only capability context (opengl32 gl_caps_context), as
 * wined3d_caps_gl_ctx_create/_destroy run it. Upstream Mesa 7.11.2 mach64
 * flushes on every release (_mesa_make_current -> mach64DDFlush ->
 * mach64FlushDMALocked: DRM_MACH64_FLUSH) and waits on glFinish
 * (mach64DDFinish -> mach64WaitForIdleLocked: DRM_MACH64_IDLE), exit(-1)
 * on any error; before round 7 the read-only device refused both and the
 * process exited here. The context reaches no DRM client: no OPEN, no
 * module initialisation, no command. */
static void capability_release(void)
{
    unsigned opens = model.initializes;
    HGLRC caps = w32_gl_caps_context(model.dc);
    assert(caps && wglMakeCurrent(model.dc, caps) && gl_current()->mesa_private);
    assert(w32_glGetString(GL_RENDERER) && w32_glGetError() == GL_NO_ERROR);
    w32_glFlush(); w32_glFinish();
    /* fx-gpuhist round 25 (lead decision 8): Mach64 (family 8) renders windows at the 16-bit desktop's depth
     * (module.h gl_module_window16, mach64.c window_present): WineD3D's windowed rendering is reported on this
     * 16 bpp DC; another DC still gets no answer. */
    extern int W32API GetDeviceCaps(HDC, int);
    assert(GetDeviceCaps(model.dc, 12 /* BITSPIXEL */) == 16);
    assert(w32_glGetError() == GL_NO_ERROR && w32_gl_caps_window(model.dc) == 1);
    assert(!w32_gl_caps_window((HDC)(uintptr_t)0x7777));
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(caps));
    assert(model.initializes == opens && !model.service->drm);
    /* Twice: the release path holds no state of the first context. */
    caps = w32_gl_caps_context(model.dc);
    assert(caps && wglMakeCurrent(model.dc, caps) && wglMakeCurrent(0, 0) && wglDeleteContext(caps));
    assert(model.initializes == opens && !model.service->drm);
    puts("Mach64: capability context flush, glFinish and release (DRM_MACH64_FLUSH/IDLE of an idle ring) without a DRM client or exit PASS");
}
int main(void)
{
    setbuf(stdout, NULL); model.token = 11; model.generation = 12;
    struct mock *m = &model.gpu;
    m->vram = calloc(1, MOCK_VRAM); assert(m->vram);
    model.owner = (struct mach64_mesa_owner){.ctx = m, .chipset = 0x4c4d, .generation = 12, .ready = 1, .read = mock_read,
        .write = mock_write, .delay = mock_delay, .memory = mock_memory, .restore = mock_restore, .log = mock_log,
        .idle = owner_idle, .initialize = initialize, .guards = guards, .present = present,
        .present_window = present_window};
    model.device = (struct mach64_mesa_device){.owner = &model.owner, .heap_first = 0x96000, .heap_bytes = 0x7fe000 - 0x96000};
    const struct render3d_backend backend = {.drm = &mach64_mesa_drm_driver, .qualified = qualified};
    model.service = calloc(1, sizeof(*model.service)); assert(model.service);
    model.service->backend = &backend; model.service->device = &model.device; model.service->admission = true;
    model.service->generation = 12; model.service->heap_first = 0x96000; model.service->heap_end = 0x7fe000;
    model.service->host = (struct render3d_host){.ctx = m, .alloc = mock_alloc, .free = mock_free};
    ownership();
    open_sequence_reset(); /* fx-i740 round 6: ownership() sent its own requests */
    static uint16_t pixels[640 * 480]; struct w32_dib dib = test_dib(pixels, 640, 480, 16, 0, 1);
    model.dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0); assert(model.dc);
    /* Quake III asks for 24 depth bits; Mach64 has D16 only, so the
     * accelerated set offers RGB565/D16 and ChoosePixelFormat takes it. */
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = 16, .cDepthBits = 24};
    int format = ChoosePixelFormat(model.dc, &pfd); assert(format);
    PIXELFORMATDESCRIPTOR chosen; assert(DescribePixelFormat(model.dc, format, sizeof(chosen), &chosen));
    assert(chosen.cColorBits == 16 && chosen.cDepthBits == 16 && !chosen.cStencilBits);
    assert(SetPixelFormat(model.dc, format, &pfd));
    capability_release(); /* fx-d3dsav round 7 */
    window_model_case("Mach64", model.dc, model.service, &model.initializes, 1); /* fx-d3dsav round 5 */
    /* fx-gpuhist round 24: two swaps, two boxes each, through the real mesa_owner.c; the window's two frames were
     * drawn and swapped by the real module on the mock chip, then the counters below start from the full-screen case. */
    assert(window_copies == 4 && m->swaps == 2 && m->draws == 2 && !m->multitextured && model.presents == 0);
    m->swaps = m->draws = m->clears = m->depth_clears = m->textured = 0;
    HGLRC rc = wglCreateContext(model.dc); assert(rc && wglMakeCurrent(model.dc, rc) && gl_current()->mesa_private);
    open_sequence_first("Mach64", "QQQQQOCO"); /* fx-gpumerge round 4: window16 QUERY, window context OPEN/CLOSE */ /* fx-i740 round 6: the QUERY, then the read-only probes of capability_release()'s contexts */
    printf("Mesa vendor=%s renderer=%s\n", w32_glGetString(GL_VENDOR), w32_glGetString(GL_RENDERER));
    GLint viewport[4] = {0}; w32_glGetIntegerv(GL_VIEWPORT, viewport); assert(viewport[2] == 640 && viewport[3] == 480);
    w32_glViewport(0, 0, 640, 480);
    w32_glEnable(GL_DEPTH_TEST); w32_glDepthFunc(GL_LEQUAL); w32_glEnable(GL_BLEND); w32_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    GLuint textures[2]; w32_glGenTextures(2, textures);
    for (unsigned unit = 0; unit < 2; unit++) {
        unsigned edge = unit ? 8 : 256; uint32_t *data = malloc(edge * edge * 4); assert(data); memset(data, 255, edge * edge * 4);
        w32_glActiveTextureARB(GL_TEXTURE0_ARB + unit); w32_glBindTexture(GL_TEXTURE_2D, textures[unit]);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT); w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
        w32_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        w32_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, edge, edge, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        w32_glEnable(GL_TEXTURE_2D); free(data);
    }
    uint64_t uploaded = 0;
    for (unsigned frame = 0; frame < 10; frame++) {
        if (frame == 5) w32_glBlendFunc(GL_ONE, GL_ONE);
        w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); triangle();
        assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost; cm_get_cost(gl_mesa_context(gl_current()), &cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
        if (!frame) uploaded = m->uploaded; else assert(m->uploaded == uploaded);
    }
    printf("WGL costs: presents=%u triangles=%u multitextured=%u clears=%u swaps=%u upload=%llu\n",
        model.presents, m->draws, m->multitextured, m->clears, m->swaps, (unsigned long long)uploaded);
    /* ARGB4444 on a 16 bpp screen (mach64_tex.c): 256x256 and one 64-texel row. */
    assert(model.presents == 10 && m->draws == 10 && m->multitextured == 10 && m->swaps == 10 &&
           m->depth_clears == 10 && uploaded == 256u * 256u * 2u + 64u * 2u);
    assert(((m->last_scale >> 16) & 0x3fu) == 0x09u && (m->last_z & 0x71u) == 0x21u); /* ONE/ONE, LEQUAL */
    /* Real swrast colour/depth spans use the shared copied aliases. */
    w32_glActiveTextureARB(GL_TEXTURE1_ARB); w32_glDisable(GL_TEXTURE_2D);
    w32_glActiveTextureARB(GL_TEXTURE0_ARB); w32_glDisable(GL_TEXTURE_2D);
    w32_glDisable(GL_DEPTH_TEST); w32_glDisable(GL_BLEND);
    uint16_t rgb = 0xf81f, readback = 0;
    w32_glRasterPos2f(0, 0); w32_glDrawPixels(1, 1, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, &rgb); w32_glFinish();
    w32_glReadPixels(320, 240, 1, 1, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, &readback);
    assert(readback == rgb);
    float depth_value = .5f, depth_read = 0;
    w32_glEnable(GL_DEPTH_TEST); w32_glDepthFunc(GL_ALWAYS); w32_glRasterPos2f(0, 0);
    w32_glDrawPixels(1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth_value); w32_glFinish();
    w32_glReadPixels(320, 240, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth_read);
    assert(depth_read > .499f && depth_read < .501f);
    struct cm_cost spans; cm_get_cost(gl_mesa_context(gl_current()), &spans);
    assert(!spans.error && spans.software_spans && w32_glGetError() == GL_NO_ERROR);
    puts("WGL real RGB565 colour and D16 software span round trips through the shared device PASS");
    HGLRC peer = wglCreateContext(model.dc); assert(peer && wglShareLists(rc, peer));
    assert(wglMakeCurrent(model.dc, peer) && w32_glIsTexture(textures[0]));
    w32_glViewport(0, 0, 640, 480); w32_glBindTexture(GL_TEXTURE_2D, textures[0]); w32_glEnable(GL_TEXTURE_2D);
    triangle(); assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(model.dc));
    assert(m->draws == 11 && model.initializes == 3); /* fx-gpuhist round 24: the window case opened one client too */
    /* fx-d3dbeta: a double-buffered context drawing to GL_FRONT targets the front plane and GL_BACK the back
     * plane (Mesa 7.11.2 mach64_state.c mach64DDDrawBuffer: drawOffset/drawPitch from the screen's front or back
     * buffer, re-emitted as DST_OFF_PITCH); fx-d3d89 round 1 recorded Direct3D 7 flips drawn to GL_FRONT landing
     * on the back plane while the flip chain was bound to selected planes. */
    w32_glDrawBuffer(GL_FRONT); triangle(); w32_glFinish();
    assert(w32_glGetError() == GL_NO_ERROR && m->draws == 12 && m->last_dst == mock_offset_pitch(m->config.front, m->config.pitch));
    w32_glDrawBuffer(GL_BACK); triangle(); w32_glFinish();
    assert(w32_glGetError() == GL_NO_ERROR && m->draws == 13 && m->last_dst == mock_offset_pitch(m->config.back, m->config.pitch));
    puts("WGL double-buffered GL_FRONT and GL_BACK draws reach the front and back planes PASS");
    assert(wglMakeCurrent(model.dc, rc) && wglDeleteContext(peer));
    w32_glDeleteTextures(2, textures); assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !model.service->drm);
    /* Single-buffered: draws go to the private front; flush presents it. */
    pfd.dwFlags &= ~PFD_DOUBLEBUFFER; pfd.cDepthBits = 16;
    assert(DeleteDC(model.dc)); model.dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0); assert(model.dc);
    format = ChoosePixelFormat(model.dc, &pfd); assert(format && SetPixelFormat(model.dc, format, &pfd));
    rc = wglCreateContext(model.dc); assert(rc && wglMakeCurrent(model.dc, rc) && gl_current()->mesa_private);
    GLboolean double_buffer = 1; w32_glGetBooleanv(GL_DOUBLEBUFFER, &double_buffer); assert(!double_buffer);
    unsigned swaps = m->swaps, presents = model.presents;
    w32_glViewport(0, 0, 640, 480); triangle(); w32_glFlush();
    assert(w32_glGetError() == GL_NO_ERROR && m->last_dst == mock_offset_pitch(m->config.front, m->config.pitch));
    assert(w32_gl_swap(model.dc) && m->swaps == swaps && model.presents > presents);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !model.service->drm);
    /* Without a lease at the first bind the context stays on the software
     * provider for its lifetime. */
    model.no_lease = 1; rc = wglCreateContext(model.dc); assert(rc && wglMakeCurrent(model.dc, rc) && !gl_current()->mesa_private);
    model.no_lease = 0; assert(wglMakeCurrent(0, 0) && wglMakeCurrent(model.dc, rc) && !gl_current()->mesa_private);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    caps_extent_case("Mach64", 16, model.service); /* fx-gtad3d */
    assert(DeleteDC(model.dc)); test_reset(); free(model.service); free(m->vram); free(m->saved); assert(!m->allocations);
    puts("WGL -> shared Mesa -> copied DRM -> drm.git mach64 module: Q3 D24 request on D16 hardware, 10 GPU frames, zero spans, initial upload only, sharing, front-buffer flush, permanent fallback PASS");
}
