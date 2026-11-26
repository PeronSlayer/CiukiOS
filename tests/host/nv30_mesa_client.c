/* SPDX-License-Identifier: MIT
 * fx-nv30 round 7 (directive: Mesa nv30 on the real nouveau units): the GL
 * client of nv30_mesa_client.h. Mesa 21.3.9's nv30 driver, the nouveau DRM
 * winsys and libdrm 2.4.110 libdrm_nouveau, all unchanged inside the -m32
 * Gallium module (softpipe + the nv30 family), are driven through the
 * private cm_* boundary as opengl32 drives them (cm_get_proc, cm_create,
 * cm_make_current, cm_swap). The display's ioctl is the host's: on CiukiOS
 * it is the CONTROL_REF wire to V/drm/drm.c and the layer's adapter; here
 * the host sends every Linux DRM request to a DRM file of the bound nouveau
 * module (one copy of the argument, as the transport), MAP/UNMAP to the
 * layer's MAP (linuxdrm_map/linuxdrm_map_pages with the D2 amendment: VRAM
 * objects through BAR1, write-combined) and PRESENT to the object's kernel
 * view after the writers' wait.
 *
 * The frame is the one tests/host/gallium_nv30_test.c draws on its fixture
 * (64x64, clear (0, 0.5, 1), a red/green/blue triangle at z 0.25, depth
 * test LESS), now executed by the real module: Mesa's pushes go through
 * nouveau_gem_ioctl_pushbuf with the CiukiOS verifier (listed change 1),
 * nvkm's channel and the board model's DMA pusher and 3D engine; Mesa's
 * fences are the 3D engine's FENCE_VALUE writes into its notifier, which the
 * client polls through its mapping. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "GL/gl.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "nv30_mesa_client.h"

#define W 64u
#define H 64u

typedef void (*gl_fn)(void);
static struct {
    void (*ClearColor)(GLclampf, GLclampf, GLclampf, GLclampf);
    void (*Clear)(GLbitfield);
    void (*ClearDepth)(GLclampd);
    void (*Enable)(GLenum);
    void (*MatrixMode)(GLenum);
    void (*LoadIdentity)(void);
    void (*Ortho)(GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble);
    void (*Begin)(GLenum);
    void (*End)(void);
    void (*Vertex3f)(GLfloat, GLfloat, GLfloat);
    void (*Color3f)(GLfloat, GLfloat, GLfloat);
    const GLubyte *(*GetString)(GLenum);
    GLenum (*GetError)(void);
    void (*Viewport)(GLint, GLint, GLsizei, GLsizei);
    void (*Finish)(void);
    void (*DepthFunc)(GLenum);
    void (*GetIntegerv)(GLenum, GLint *);
} gl;

static int load(void)
{
#define L(field, name) if (!(*(void **)&gl.field = cm_get_proc(#name))) return -1
    L(ClearColor, glClearColor); L(Clear, glClear); L(ClearDepth, glClearDepth); L(Enable, glEnable);
    L(MatrixMode, glMatrixMode); L(LoadIdentity, glLoadIdentity); L(Ortho, glOrtho); L(Begin, glBegin);
    L(End, glEnd); L(Vertex3f, glVertex3f); L(Color3f, glColor3f); L(GetString, glGetString);
    L(GetError, glGetError); L(Viewport, glViewport); L(Finish, glFinish); L(DepthFunc, glDepthFunc);
    L(GetIntegerv, glGetIntegerv);
#undef L
    return 0;
}

struct display_ctx {
    const struct nv30m_host *host;
    struct nv30m_result *r;
};

static int display_ioctl(void *opaque, unsigned request, void *arg, size_t size)
{
    struct display_ctx *d = opaque;
    d->r->requests++;
    if (request == CG_DRM_IOCTL_MAP)
        d->r->maps++;
    else if (request == CG_DRM_IOCTL_UNMAP)
        d->r->unmaps++;
    return d->host->ioctl(d->host->ctx, request, arg, size);
}

#define FAIL(what) do { r->failed_line = __LINE__; r->failed = (what); goto out; } while (0)

int nv30m_frame(const struct nv30m_host *host, uint32_t chipset, struct nv30m_result *r)
{
    struct display_ctx dc = {host, r};
    struct cm_display d;
    struct cm_context *c = NULL;
    unsigned char *framebuffer = NULL;
    memset(r, 0, sizeof(*r));
    if (load())
        FAIL("cm_get_proc");
    /* The display of a buffer-object family (sdk/mesa/device.c bo_device_open
     * fills the same fields from the kernel's ciuki_drm_info): a linear
     * framebuffer record the frontend validates (display_valid), the
     * family and the chip, and the ioctl path. */
    memset(&d, 0, sizeof(d));
    framebuffer = calloc(1, W * 4 * H);
    if (!framebuffer)
        FAIL("framebuffer");
    d.driver = CG_FAMILY_NV30;
    d.chipset = chipset;
    d.width = W;
    d.height = H;
    d.color_bits = 32;
    d.depth_bits = 24;
    d.stencil_bits = 8;
    d.double_buffer = 1;
    d.framebuffer = framebuffer;
    d.framebuffer_bytes = W * 4 * H;
    d.color_pitch = W * 4;
    d.opaque = &dc;
    d.ioctl = display_ioctl;
    c = cm_create(&d, NULL);   /* returns its context current, as the classic loader */
    if (!c)
        FAIL("cm_create");
    snprintf(r->renderer, sizeof(r->renderer), "%s", (const char *)gl.GetString(GL_RENDERER));
    snprintf(r->vendor, sizeof(r->vendor), "%s", (const char *)gl.GetString(GL_VENDOR));
    {
        /* round 7: upstream's 16 fragment samplers (nv30_screen.c:399-401), not capped */
        GLint units = 0;
        gl.GetIntegerv(0x8872 /* GL_MAX_TEXTURE_IMAGE_UNITS */, &units);
        r->texture_units = (unsigned)units;
    }
    gl.Viewport(0, 0, (GLsizei)W, (GLsizei)H);
    gl.MatrixMode(GL_PROJECTION);
    gl.LoadIdentity();
    gl.Ortho(0, W, 0, H, -1, 1);
    gl.MatrixMode(GL_MODELVIEW);
    gl.LoadIdentity();
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_LESS);
    gl.ClearColor(0.0f, 0.5f, 1.0f, 1.0f);
    gl.ClearDepth(1.0);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    gl.Begin(GL_TRIANGLES);
    gl.Color3f(1.0f, 0.0f, 0.0f);
    gl.Vertex3f(8.0f, 8.0f, 0.25f);
    gl.Color3f(0.0f, 1.0f, 0.0f);
    gl.Vertex3f(56.0f, 8.0f, 0.25f);
    gl.Color3f(0.0f, 0.0f, 1.0f);
    gl.Vertex3f(32.0f, 56.0f, 0.25f);
    gl.End();
    r->gl_error = gl.GetError();
    gl.Finish();   /* submits the frame and waits for its fence */
    r->swap = cm_swap(c);
    {
        unsigned w = 0, h = 0, pitch = 0;
        const uint32_t *img = host->presented(host->ctx, &w, &h, &pitch);
        uint64_t sx = 0, sy = 0;
        if (!img)
            FAIL("no PRESENT reached the host");
        r->presents = 1;
        r->width = w;
        r->height = h;
        for (unsigned y = 0; y < h; y++)
            for (unsigned x = 0; x < w; x++) {
                uint32_t p = img[y * pitch + x] & 0x00ffffffu;
                if (p == 0x000080ffu) {
                    r->clear_pixels++;
                } else {
                    /* Gouraud red/green/blue: some channel set, never the clear colour */
                    r->covered++;
                    sx += x;
                    sy += y;
                }
            }
        if (r->covered) {
            unsigned cx = (unsigned)(sx / r->covered), cy = (unsigned)(sy / r->covered);
            r->centroid = img[cy * pitch + cx];
            /* the triangle's centroid (32, 24) in GL's bottom-up window is row
             * 39 of the top-down scanout (63.5 - 24) */
            if (cx < 31 || cx > 33 || cy < 38 || cy > 41)
                FAIL("the covered pixels' centre is not the triangle's");
        }
    }
out:
    if (c) {
        (void)cm_make_current(NULL);
        cm_destroy(c);
    }
    free(framebuffer);
    return r->failed_line ? -1 : 0;
}
