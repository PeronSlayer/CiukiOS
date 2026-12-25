/* Connected Mesa/r300 -> real Radeon KMS -> retained ATI DDX back buffer.
 * This host-only bridge uses native kernel views, not process mappings or
 * the ILP32 wire. The fixture still owns server activation/serialization.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE 1
#include "ciuki_mesa.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "ddx_transport.h"
#include "ciuki_radeon_kms.h"
#include <drm.h>
#include <radeon_drm.h>
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct bridge {
    pthread_mutex_t lock;
    int fd;
    unsigned cs, imports, waits, maps, unmaps, fallback;
    /* fx-r300 c21 (design 21.34): the KMS provider's DRI2 back mode, where
     * PRESENT names the imported back (the kernel side, the server's copy,
     * is the fixture's radeon_ddx_present_submit). */
    int back_mode;
    int window_mode;
    unsigned pitch, width, height, presents, present_handle, cpp;
    /* fx-r300 c22 (design 21.35): the single run through the KMS provider:
     * PRESENT goes to the kernel's provider backend (its provider_present,
     * the server's copy) instead of being recorded for the fixture. */
    int (*present)(void *ctx, unsigned handle, unsigned pitch, unsigned width, unsigned height);
    void *present_ctx;
    int present_result;
    /* fx-r300 c24 (design 21.42): cm_display.buffers forwarded to the
     * worker test (the kernel's CIUKI_DRM_BUFFERS layout); the new pitch
     * becomes the one PRESENT must carry. */
    int (*buffers)(void *ctx, unsigned width, unsigned height, unsigned *back, unsigned *pitch);
    void *buffers_ctx;
    unsigned buffer_queries;
};
unsigned rk_ddx_model_3d_pixels(void);
static int bridge_buffers(void *opaque, uint32_t width, uint32_t height, uint32_t *front, uint32_t *back,
                          uint32_t *pitch)
{
    struct bridge *b = opaque;
    unsigned nb = 0, np = 0;
    pthread_mutex_lock(&b->lock);
    b->buffer_queries++;
    pthread_mutex_unlock(&b->lock);
    int e = b->buffers ? b->buffers(b->buffers_ctx, width, height, &nb, &np) : -EOPNOTSUPP;
    if (e) return e;
    pthread_mutex_lock(&b->lock);
    b->pitch = np; b->width = width; b->height = height;
    pthread_mutex_unlock(&b->lock);
    *front = 0; *back = nb; *pitch = np;
    return 0;
}

static int transport(void *opaque, unsigned request, void *data, size_t bytes)
{
    struct bridge *b = opaque;
    if (bytes != CG_DRM_IOC_SIZE(request) || (bytes && !data)) return -EINVAL;
    pthread_mutex_lock(&b->lock);
    int error;
    if (request == CG_DRM_IOCTL_MAP) {
        struct cg_drm_map *q = data;
        error = -EINVAL;
        if (!q->pad && (q->prot == 1 || q->prot == 3) && q->bytes && q->bytes <= SIZE_MAX) {
            void *view = radeon_kms_ddx_map(b->fd, q->offset, (size_t)q->bytes, &error);
            if (view) { q->address = (uintptr_t)view; b->maps++; }
        }
    } else if (request == CG_DRM_IOCTL_UNMAP) {
        const struct cg_drm_unmap *q = data;
        error = q->bytes > SIZE_MAX ? -EINVAL :
            radeon_kms_ddx_unmap((void *)(uintptr_t)q->address, (size_t)q->bytes);
        if (!error) b->unmaps++;
    } else if (request == CG_DRM_IOCTL_PRESENT) {
        const struct cg_drm_present *q = data;
        if (b->back_mode && q->handle && !q->offset && q->pitch == b->pitch && q->width == b->width &&
            q->height == b->height && q->cpp == (b->cpp ? b->cpp : 4)) {
            b->presents++;
            b->present_handle = q->handle;
            error = !b->window_mode && b->present ? b->present(b->present_ctx, q->handle, q->pitch, q->width, q->height) : 0;
            b->present_result = error;
        } else {
            /* A refused import must never pass via the legacy CPU fallback. */
            b->fallback++;
            error = -EOPNOTSUPP;
        }
    } else {
        error = radeon_kms_ddx_ioctl(b->fd, request, data);
        if (!error && request == DRM_IOCTL_RADEON_CS) b->cs++;
        if (!error && request == DRM_IOCTL_GEM_OPEN) b->imports++;
        if (!error && request == DRM_IOCTL_RADEON_GEM_WAIT_IDLE) b->waits++;
    }
    pthread_mutex_unlock(&b->lock);
    return error;
}

static int wgl_window_copy(void *opaque)
{
    struct bridge *b = opaque;
    return b->present ? b->present(b->present_ctx, b->present_handle, b->pitch, b->width, b->height) : -EINVAL;
}
int rk_classic_render_fragments(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                                unsigned color_bits, unsigned depth_bits,
                                int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx);
int rk_classic_render_fragments(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                                unsigned color_bits, unsigned depth_bits,
                                int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx)
{
#define REQUIRE(c) do { if (!(c)) { fprintf(stderr, "classic fragments: %u/%u line %d: %s\n", \
    color_bits, depth_bits, __LINE__, #c); abort(); } } while (0)
    uint32_t chipset = 0;
    struct drm_radeon_info info = {.request = RADEON_INFO_DEVICE_ID, .value = (uintptr_t)&chipset};
    REQUIRE(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_INFO, &info));
    const char *path = getenv("CIUKI_RADEON_CLASSIC_DDX_MODULE");
    void *module = path ? dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE) : NULL;
    REQUIRE(module);
#define LOAD(ret, name, args) ret (*name) args = (ret (*) args)dlsym(module, #name); REQUIRE(name)
    LOAD(struct cm_context *, cm_create, (const struct cm_display *, struct cm_context *));
    LOAD(int, cm_make_current, (struct cm_context *));
    LOAD(int, cm_swap, (struct cm_context *));
    LOAD(void, cm_destroy, (struct cm_context *));
    LOAD(void *, cm_get_proc, (const char *));
#undef LOAD
    struct bridge b = {.lock = PTHREAD_MUTEX_INITIALIZER, .fd = fd, .back_mode = 1,
        .pitch = pitch, .width = width, .height = height, .cpp = color_bits / 8, .present = present, .present_ctx = ctx};
    struct cm_display d = {.driver = RADEON_KMS_CLASSIC_FAMILY, .chipset = chipset, .width = width, .height = height,
        .color_bits = color_bits, .depth_bits = depth_bits, .double_buffer = 1, .back = name, .color_pitch = pitch,
        .stencil_bits = depth_bits == 24 ? 8 : 0, .opaque = &b, .ioctl = transport};
    struct cm_context *c = cm_create(&d, NULL);
    REQUIRE(c && cm_make_current(c));
#define GL(ret, name, args) ret (*name) args = (ret (*) args)cm_get_proc(#name); REQUIRE(name)
    GL(void, glViewport, (int, int, int, int));
    GL(void, glClearColor, (float, float, float, float));
    GL(void, glClearDepth, (double));
    GL(void, glClear, (unsigned));
    GL(void, glEnable, (unsigned));
    GL(void, glDisable, (unsigned));
    GL(void, glDepthFunc, (unsigned));
    GL(void, glDepthMask, (unsigned char));
    GL(void, glDepthRange, (double, double));
    GL(void, glScissor, (int, int, int, int));
    GL(void, glCullFace, (unsigned));
    GL(void, glFrontFace, (unsigned));
    GL(void, glShadeModel, (unsigned));
    GL(void, glClearStencil, (int));
    GL(void, glStencilFunc, (unsigned, int, unsigned));
    GL(void, glStencilOp, (unsigned, unsigned, unsigned));
    GL(void, glStencilMask, (unsigned));
    GL(void, glBlendFunc, (unsigned, unsigned));
    GL(void, glAlphaFunc, (unsigned, float));
    GL(void, glColor4f, (float, float, float, float));
    GL(void, glBegin, (unsigned));
    GL(void, glVertex3f, (float, float, float));
    GL(void, glVertex4f, (float, float, float, float));
    GL(void, glGenTextures, (int, unsigned *));
    GL(void, glDeleteTextures, (int, const unsigned *));
    GL(void, glBindTexture, (unsigned, unsigned));
    GL(void, glTexParameteri, (unsigned, unsigned, int));
    GL(void, glTexEnvi, (unsigned, unsigned, int));
    GL(void, glTexEnvfv, (unsigned, unsigned, const float *));
    GL(void, glTexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *));
    GL(void, glTexCoord4f, (float, float, float, float));
    GL(void, glActiveTexture, (unsigned));
    GL(void, glMultiTexCoord4f, (unsigned, float, float, float, float));
    GL(void, glGetIntegerv, (unsigned, int *));
    GL(void, glEnd, (void));
    GL(void, glReadPixels, (int, int, int, int, unsigned, unsigned, void *));
    GL(void, glFinish, (void));
    GL(unsigned, glGetError, (void));
#undef GL
#define TRI(z, r, g, b, a) do { glColor4f(r,g,b,a); glBegin(4); \
    glVertex3f(-.75f,-.75f,z); glVertex3f(.75f,-.75f,z); glVertex3f(0,.75f,z); glEnd(); } while (0)
#define RGB(r,g,b) do { unsigned char pixel[4] = {0}; \
    glReadPixels((int)width/2,(int)height/2,1,1,0x1908,0x1401,pixel); \
    if (pixel[0] != (r) || pixel[1] != (g) || pixel[2] != (b)) \
        fprintf(stderr,"fragment RGB got %u,%u,%u expected %u,%u,%u\n",pixel[0],pixel[1],pixel[2],r,g,b); \
    REQUIRE(pixel[0] == (r) && pixel[1] == (g) && pixel[2] == (b) && !glGetError()); } while (0)
    glViewport(0, 0, (int)width, (int)height); glDisable(0x0bd0); /* GL_DITHER: exact quantization cases */
    /* Fragment-state comparisons read one interior pixel. Bound those
     * draws/clears at that pixel too; the final PRESENT below still draws
     * the full triangle and is checked at the actual scanout. */
    glClearColor(0,0,0,1); glClear(0x4000);
    glEnable(0x0c11); glScissor((int)width/2, (int)height/2, 1, 1);
    glClearColor(0, 0, 0, 1); glClearDepth(1); glEnable(0x0b71);
    /* GL enum order differs from the hardware register compare order.
     * Exhaust all functions at less/equal/greater without sharing the
     * model's compare helper or expected table. */
    static const unsigned expected[] = {0, 1, 2, 3, 4, 5, 6, 7};
    for (unsigned f = 0; f < 8; f++) for (unsigned relation = 0; relation < 3; relation++) {
        glDepthMask(1); glClear(0x4100); glDepthFunc(0x207); TRI(0, 0,0,1,1);
        glDepthFunc(0x200 + f); TRI(((float)relation - 1) * .5f, 1,0,0,1);
        unsigned accepted = (expected[f] >> relation) & 1;
        RGB(accepted ? 255 : 0, 0, accepted ? 0 : 255);
    }
    /* No-write depth: the near red draw must not hide a middle green draw. */
    glDepthMask(1); glClear(0x4100); glDepthFunc(0x207); TRI(.5f, 0,0,1,1);
    glDepthFunc(0x201); glDepthMask(0); TRI(-.5f, 1,0,0,1);
    glDepthMask(1); TRI(0, 0,1,0,1); RGB(0,255,0);
    if (depth_bits == 24) {
        glEnable(0x0b90); glDisable(0x0b71); /* GL_STENCIL_TEST, no depth */
        glStencilMask(255); glClearStencil(128);
        glStencilOp(0x1e00, 0x1e00, 0x1e00); /* KEEP */
        for (unsigned f = 0; f < 8; f++) for (unsigned relation = 0; relation < 3; relation++) {
            glClear(0x4500); glStencilFunc(0x200 + f, (int)(64 + relation * 64), 255);
            TRI(0, 1,0,0,1);
            unsigned accepted = (expected[f] >> relation) & 1;
            RGB(accepted ? 255 : 0, 0, 0);
        }
        static const unsigned ops[] = {0x1e00,0,0x1e01,0x1e02,0x1e03,0x150a,0x8507,0x8508};
        static const unsigned values[][8] = {{255,240,252,255,254,240,240,254}, {0,0,12,1,0,15,1,15}};
        for (unsigned endpoint = 0; endpoint < 2; endpoint++)
         for (unsigned op = 0; op < 8; op++) for (unsigned branch = 0; branch < 3; branch++) {
            glClearStencil(endpoint ? 0 : 255);
            glStencilMask(255); glClear(0x4500); glStencilMask(15);
            glStencilFunc(branch == 0 ? 0x200 : 0x207, 0x3c, 255);
            glEnable(0x0b71); glDepthFunc(branch == 1 ? 0x200 : 0x207);
            glStencilOp(branch == 0 ? ops[op] : 0x1e00, branch == 1 ? ops[op] : 0x1e00,
                        branch == 2 ? ops[op] : 0x1e00);
            glFinish();
            unsigned before = rk_ddx_model_3d_pixels();
            TRI(0, 1,0,0,1);
            unsigned char value = 0;
            glReadPixels((int)width/2, (int)height/2, 1, 1, 0x1901, 0x1401, &value);
            unsigned error = glGetError();
            if (value != values[endpoint][op] || error)
                fprintf(stderr, "stencil endpoint=%u op=%u branch=%u got=%u expected=%u GL error=%x\n",
                        endpoint, op, branch, value, values[endpoint][op], error);
            REQUIRE(value == values[endpoint][op] && !error);
            if (branch == 2) {
                unsigned after = rk_ddx_model_3d_pixels();
                int software = chipset >= 0x5144 && chipset <= 0x5147 && (op == 4 || op == 6);
                REQUIRE(software ? after == before : after > before);
            }
            RGB(branch == 2 ? 255 : 0, 0, 0);
        }
        glDisable(0x0b90); glStencilMask(255);
    }
    /* Quantization and state boundaries use a tiny GPU triangle and a
     * one-pixel scissor. This bounds test cost independently of resolution;
     * it does not switch the renderer or cap production features. */
    glDisable(0x0b71); glClear(0x4000);
    glEnable(0x0c11); glScissor((int)width/2, (int)height/2, 1, 1);
    float dx = 4.0f / width, dy = 4.0f / height;
#define SMALL(z,r,g,b,a) do { glColor4f(r,g,b,a); glBegin(4); \
    glVertex3f(-dx,-dy,z); glVertex3f(dx,-dy,z); glVertex3f(0,dy,z); glEnd(); } while(0)
    static const unsigned samples[] = {0,1,7,8,15,16,23,24,31,32,63,64,95,96,127,128,159,160,191,192,223,224,247,248,254,255};
    for (unsigned i=0;i<sizeof(samples)/sizeof(samples[0]);i++) {
        unsigned v=samples[i]; SMALL(0,v/255.0f,v/255.0f,v/255.0f,1);
        if (color_bits==16) RGB((v>>3)*255/31,(v>>2)*255/63,(v>>3)*255/31);
        else RGB(v,v,v);
    }
    unsigned char guard[4]={0};
    glReadPixels((int)width/2+1,(int)height/2,1,1,0x1908,0x1401,guard);
    REQUIRE(!guard[0] && !guard[1] && !guard[2] && !glGetError());
    glEnable(0x0b71); glDepthFunc(0x207); glDepthMask(1);
    static const float zsamples[]={-1,-.99999f,-.75f,-.5f,-.00001f,0,.00001f,.5f,.75f,.99999f,1};
    for (unsigned range=0;range<3;range++) {
        double near=range==1?.25:range==2?1:0, far=range==1?.75:range==2?0:1;
        glDepthRange(near,far);
        for (unsigned i=0;i<sizeof(zsamples)/sizeof(zsamples[0]);i++) {
            float z=zsamples[i], got=0; glClear(0x4100); SMALL(z,1,0,0,1);
            RGB(255,0,0);
            glReadPixels((int)width/2,(int)height/2,1,1,0x1902,0x1406,&got);
            double want=(near+far)/2+(far-near)*z/2;
            double tolerance=.5/(depth_bits==16?65535.0:16777215.0)+0x1p-22;
            if (!(got>=want-tolerance && got<=want+tolerance))
                fprintf(stderr,"depth boundary range=%u z=%g got=%.9g want=%.9g\n",range,z,got,want);
            REQUIRE(got>=want-tolerance && got<=want+tolerance && !glGetError());
        }
    }
    glDepthRange(0,1); glDisable(0x0b71);
    glEnable(0x0b44); glFrontFace(0x901); glCullFace(0x405);
    SMALL(0,0,1,0,1); RGB(0,255,0);
    glCullFace(0x404); SMALL(0,1,0,0,1); RGB(0,255,0);
    glFrontFace(0x900); SMALL(0,0,0,1,1); RGB(0,0,255);
    glDisable(0x0b44); glFrontFace(0x901); glShadeModel(0x1d00);
    glBegin(4); glColor4f(1,0,0,1);glVertex3f(-dx,-dy,0);
    glColor4f(0,1,0,1);glVertex3f(dx,-dy,0);glColor4f(0,0,1,1);glVertex3f(0,dy,0);glEnd(); RGB(0,0,255);
    glShadeModel(0x1d01); glDisable(0x0c11);
#undef SMALL
    /* Canonical clipping through the complete original HW/SW TCL paths.
     * Read a single protected interior pixel, including a triangle whose
     * last input vertex is behind the eye. Division before clipping would
     * reject it. Flat colour belongs to the original provoking vertex. */
    glEnable(0x0c11); glScissor((int)width/2, (int)height/2, 1, 1);
    for (unsigned plane=0;plane<6;plane++) for (unsigned outside=0;outside<2;outside++) {
        glClearColor(0,0,1,1); glClear(0x4000); glColor4f(1,0,0,1);
        glFinish(); unsigned before = rk_ddx_model_3d_pixels();
        float vertices[3][4]={{-1,-1,0,1},{3,-1,0,1},{-1,3,0,1}};
        for(unsigned i=0;i<3;i++) {
            if(plane/2==2) vertices[i][2]=plane&1?1:-1;
            if(outside) vertices[i][plane/2]+=plane&1?8:-8;
        }
        glBegin(4);
        for(unsigned i=0;i<3;i++) glVertex4f(vertices[i][0],vertices[i][1],vertices[i][2],vertices[i][3]);
        glEnd(); RGB(outside?0:255,0,outside?255:0);
        unsigned after = rk_ddx_model_3d_pixels();
        REQUIRE(outside ? after==before : after>before);
    }
    glClearColor(0,0,0,1); glClear(0x4000); glShadeModel(0x1d00);
    glBegin(4); glColor4f(1,0,0,1); glVertex4f(-2,-2,0,1);
    glColor4f(0,1,0,1); glVertex4f(2,-2,0,1);
    glColor4f(0,0,1,1); glVertex4f(0,3,0,-1); glEnd(); RGB(0,0,255);
    /* Cull the back side. The selected interior sample lies in the odd
     * strip triangle; its flat colour comes from vertex four, not three. */
    glEnable(0x0b44); glCullFace(0x405); glFrontFace(0x901); glClear(0x4000);
    glBegin(5); glColor4f(1,0,0,1); glVertex3f(-dx,-dy,0); glVertex3f(dx,-dy,0);
    glColor4f(0,1,0,1); glVertex3f(-dx,dy,0);
    glColor4f(0,0,1,1); glVertex3f(dx,dy,0); glEnd(); RGB(0,0,255);
    glDisable(0x0b44); glShadeModel(0x1d01); glDisable(0x0c11);
    /* A clipped smooth ramp in the register model's sample convention.
     * radeon_state.c:1392,1420 adds 1/8 to both viewport offsets; r200's
     * r200UpdateWindow does not. At the selected sample that gives weights
     * 35/128,37/128 for R100, and 9/32,9/32 for R200. These literals check
     * the emitted state, not the undocumented physical sampling offset. */
    glViewport((int)width/2-4,(int)height/2-4,8,8);
    glEnable(0x0c11); glScissor((int)width/2,(int)height/2,1,1); glClear(0x4000);
    glBegin(4);glColor4f(0,0,0,1);glVertex3f(-1,-1,0);
    glColor4f(1,0,0,1);glVertex3f(3,-1,0);glColor4f(0,1,0,1);glVertex3f(-1,3,0);glEnd();
    int r100_viewport=chipset==0x5144 || chipset==0x5159 || chipset==0x5157;
    if(color_bits==16) {
        if(r100_viewport) RGB(65,72,0); else RGB(74,72,0);
    } else {
        if(r100_viewport) RGB(70,74,0); else RGB(72,72,0);
    }
    glViewport(0,0,(int)width,(int)height);
    /* Original Mesa texture producers -> real GEM/CS verifier/CP. Raw
     * literal sampler/combiner fixtures supply the separate register
     * oracle. Readback uses original Mesa spans, never this test's model. */
    unsigned textures[6]; glGenTextures(6,textures);
    glBindTexture(0x0de1,textures[0]); glEnable(0x0de1);
    glTexParameteri(0x0de1,0x2801,0x2600); glTexParameteri(0x0de1,0x2800,0x2600);
    glTexEnvi(0x2300,0x2200,0x1e01);
    const unsigned char image[]={255,0,0,255,0,255,0,255,0,0,255,255,255,255,255,255};
    glTexImage2D(0x0de1,0,0x8058,2,2,0,0x1908,0x1401,image);
    static const struct {unsigned wrap;float s,t;unsigned r,g,b;} tex_samples[]={
        {0x2901,-.25f,.25f,0,255,0}, {0x8370,-.25f,.25f,255,0,0},
        {0x812f,-.25f,.75f,0,0,255}, {0x812d,1.25f,.25f,0,0,0}
    };
    for(unsigned i=0;i<sizeof(tex_samples)/sizeof(*tex_samples);i++) {
        glTexParameteri(0x0de1,0x2802,(int)tex_samples[i].wrap);
        glTexParameteri(0x0de1,0x2803,0x812f);
        glTexCoord4f(tex_samples[i].s,tex_samples[i].t,0,1);
        glFinish();unsigned before=rk_ddx_model_3d_pixels();
        TRI(0,1,1,1,1);RGB(tex_samples[i].r,tex_samples[i].g,tex_samples[i].b);
        REQUIRE(rk_ddx_model_3d_pixels()>before);
    }
    glTexParameteri(0x0de1,0x2800,0x2601);glTexParameteri(0x0de1,0x2802,0x812f);
    glTexCoord4f(.5f,.5f,0,1);TRI(0,1,1,1,1);
    if(color_bits==16) RGB(131,129,131); else RGB(128,128,128);
    /* Projective Q is independent of clip W. This sample is red only
     * after the original producer and reference both retain Q=2. */
    glTexParameteri(0x0de1,0x2800,0x2600);glTexCoord4f(.75f,.5f,0,2);
    TRI(0,1,1,1,1);RGB(255,0,0);
    const unsigned char constant_texel[]={128,64,32,128};
    glTexImage2D(0x0de1,0,0x8058,1,1,0,0x1908,0x1401,constant_texel);
    glTexCoord4f(0,0,0,1);
    const float env[]={64/255.f,64/255.f,64/255.f,64/255.f};
    glTexEnvfv(0x2300,0x2201,env);
    static const struct {unsigned op,r,g,b,r565,g565,b565;} env_samples[]={
        {0x1e01,128,64,32,131,64,32}, {0x2100,32,8,2,32,8,0},
        {0x0104,192,96,48,197,97,49}, {0x2101,96,48,24,98,48,24},
        {0x0be2,64,40,22,65,40,16}
    };
    for(unsigned i=0;i<sizeof(env_samples)/sizeof(*env_samples);i++) {
        glTexEnvi(0x2300,0x2200,(int)env_samples[i].op);
        glFinish();unsigned before=rk_ddx_model_3d_pixels();
        TRI(0,64/255.f,32/255.f,16/255.f,128/255.f);
        if(color_bits==16) RGB(env_samples[i].r565,env_samples[i].g565,env_samples[i].b565);
        else RGB(env_samples[i].r,env_samples[i].g,env_samples[i].b);
        REQUIRE(rk_ddx_model_3d_pixels()>before);
    }
    int units=0;glGetIntegerv(0x84e2,&units);REQUIRE(units>=3 && units<=6);
    const unsigned char gray[]={128,128,128,255};
    for(int unit=0;unit<units;unit++) {
        glActiveTexture(0x84c0u+(unsigned)unit);glEnable(0x0de1);glBindTexture(0x0de1,textures[unit]);
        glTexParameteri(0x0de1,0x2801,0x2600);glTexParameteri(0x0de1,0x2800,0x2600);
        glTexImage2D(0x0de1,0,0x8058,1,1,0,0x1908,0x1401,gray);
        glMultiTexCoord4f(0x84c0u+(unsigned)unit,0,0,0,1);
        glTexEnvi(0x2300,0x2200,unit?0x2100:0x1e01);
    }
    TRI(0,1,1,1,1);
    if(units==3) { if(color_bits==16) RGB(32,32,32); else RGB(32,32,32); }
    else { if(color_bits==16) RGB(0,4,0); else RGB(4,4,4); }
    for(int unit=0;unit<units;unit++) {glActiveTexture(0x84c0u+(unsigned)unit);glDisable(0x0de1);}
    /* Each unit has its own environment atom. Sparse enabled units and
     * changed constants must reach their actual TFACTOR registers too. */
    static const unsigned constants[][3]={{64,128,192},{128,192,64},{192,64,128}};
    static const unsigned constants565[][3]={{65,129,197},{131,194,65},{197,64,131}};
    for(int unit=0;unit<units;unit++) {
        const unsigned *expected=constants[unit%3], *expected565=constants565[unit%3];
        float factor[4]={expected[0]/255.f,expected[1]/255.f,expected[2]/255.f,1};
        glActiveTexture(0x84c0u+(unsigned)unit);glEnable(0x0de1);
        glTexEnvi(0x2300,0x2200,0x0be2);glTexEnvfv(0x2300,0x2201,factor);
        TRI(0,factor[0],factor[1],factor[2],1);
        if(color_bits==16) RGB(expected565[0],expected565[1],expected565[2]);
        else RGB(expected[0],expected[1],expected[2]);
        glDisable(0x0de1);
    }
    glActiveTexture(0x84c0);glDeleteTextures(6,textures);
    glDisable(0x0c11);
    glClearColor(0,0,0,1);
    glClear(0x4000); TRI(0, 0,0,1,1);
    glEnable(0x0be2); glBlendFunc(0x302, 0x303); TRI(0, 1,0,0,.5f);
    /* RGB565 truncates to 5 bits; original spantmp2.h reads floor(n*255/31). */
    if (color_bits == 16) RGB(131,0,123); else RGB(128,0,127);
    glDisable(0x0be2); glEnable(0x0bc0); glAlphaFunc(0x204, .5f);
    TRI(0, 0,1,0,.25f); /* GL_GREATER discards */
    if (color_bits == 16) RGB(131,0,123); else RGB(128,0,127);
    TRI(0, 0,1,0,1); RGB(0,255,0); glDisable(0x0bc0);
    /* Final frame is checked independently at the programmed scanout by
     * the worker, after actual GEM/CS and ATI DRI2 CopyRegion. */
    REQUIRE(!cm_swap(c) && !glGetError());
    REQUIRE(cm_make_current(NULL)); cm_destroy(c);
    REQUIRE(b.cs && b.presents == 1 && !b.fallback && b.maps == b.unmaps);
    REQUIRE(!pthread_mutex_destroy(&b.lock)); REQUIRE(!dlclose(module));
    printf("classic fragments: %04x RGB%u Z%u all 24 depth compares, no-write depth, %s26 colour boundaries, 33 depth/range samples, scissor/cull/flat shading, six-plane/negative-W clipping and strip parity, texture wrap/linear/Q/env/all units, alpha and blend via real GEM/CS/DDX PASS\n",
           chipset, color_bits, depth_bits, depth_bits == 24 ? "24 stencil compares/48 masked S8 endpoint ops, " : "");
    return 0;
#undef RGB
#undef TRI
#undef REQUIRE
}
int rk_classic_render_resize(int fd, unsigned name, unsigned pitch,
                            int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                            int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *));
int rk_classic_render_resize(int fd, unsigned name, unsigned pitch,
                            int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                            int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *))
{
    uint32_t chipset = 0;
    struct drm_radeon_info info = {.request = RADEON_INFO_DEVICE_ID, .value = (uintptr_t)&chipset};
    if (radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_INFO, &info)) return -ENODEV;
    const char *path = getenv("CIUKI_RADEON_CLASSIC_DDX_MODULE");
    void *module = path ? dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE) : NULL;
    if (!module) return -ENODEV;
#define LOAD(ret, name, args) ret (*name) args = (ret (*) args)dlsym(module, #name); if (!name) abort()
    LOAD(struct cm_context *, cm_create, (const struct cm_display *, struct cm_context *));
    LOAD(int, cm_resize, (struct cm_context *, unsigned, unsigned));
    LOAD(int, cm_swap, (struct cm_context *));
    LOAD(void, cm_destroy, (struct cm_context *));
    LOAD(void *, cm_get_proc, (const char *));
#undef LOAD
    struct bridge b = {.lock = PTHREAD_MUTEX_INITIALIZER, .fd = fd, .back_mode = 1,
        .pitch = pitch, .width = 320, .height = 240, .present = present, .present_ctx = ctx,
        .buffers = buffers, .buffers_ctx = ctx};
    struct cm_display d = {.driver = RADEON_KMS_CLASSIC_FAMILY, .chipset = chipset, .width = 320, .height = 240,
        .color_bits = 32, .depth_bits = 24, .double_buffer = 1, .back = name, .color_pitch = pitch,
        .opaque = &b, .ioctl = transport, .buffers = bridge_buffers};
    struct cm_context *c = cm_create(&d, NULL);
    if (!c) abort();
    void (*viewport)(int, int, int, int) = cm_get_proc("glViewport");
    void (*clear_color)(float, float, float, float) = cm_get_proc("glClearColor");
    void (*clear)(unsigned) = cm_get_proc("glClear");
    void (*color)(float, float, float) = cm_get_proc("glColor3f");
    void (*begin)(unsigned) = cm_get_proc("glBegin");
    void (*vertex)(float, float) = cm_get_proc("glVertex2f");
    void (*end)(void) = cm_get_proc("glEnd");
    unsigned (*error)(void) = cm_get_proc("glGetError");
    static const unsigned sizes[][2] = {{320, 240}, {130, 70}, {402, 302}, {320, 240}};
    clear_color(0, 1, 0, 1); color(0, 0, 1); /* preserved GL state across each resize */
    for (unsigned i = 0; i < 4; i++) {
        unsigned w = sizes[i][0], h = sizes[i][1];
        if (cm_resize(c, w, h)) abort();
        viewport(0, 0, (int)w, (int)h); clear(0x4000);
        begin(4); vertex(-.75f, -.75f); vertex(.75f, -.75f); vertex(0, .75f); end();
        if (error() || cm_swap(c) || error()) abort();
    }
    cm_destroy(c);
    int e = b.presents == 4 && b.buffer_queries == 3 && !b.fallback && b.maps == b.unmaps ? 0 : -EPROTO;
    pthread_mutex_destroy(&b.lock); dlclose(module); return e;
}
int rk_classic_wgl_render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, int window,
                          int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx);
int rk_classic_wgl_render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, int window,
                          int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx)
{
    uint32_t chipset = 0;
    struct drm_radeon_info info = {.request = RADEON_INFO_DEVICE_ID, .value = (uintptr_t)&chipset};
    if (radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_INFO, &info)) return -ENODEV;
    const char *path = getenv("CIUKI_RADEON_CLASSIC_DDX_MODULE");
    if (!path) return -ENODEV;
    void *module = dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    if (!module) return -ENODEV;
    int (*wgl)(const struct cm_display *, int, int (*)(void *)) =
        (int (*)(const struct cm_display *, int, int (*)(void *)))dlsym(module, "cm_test_wgl_render");
    if (!wgl) { dlclose(module); return -ENOSYS; }
    struct bridge b = {.lock = PTHREAD_MUTEX_INITIALIZER, .fd = fd, .back_mode = 1, .window_mode = window,
        .pitch = pitch, .width = width, .height = height, .present = present, .present_ctx = ctx};
    struct cm_display d = {.driver = RADEON_KMS_CLASSIC_FAMILY, .chipset = chipset, .width = width, .height = height,
        .color_bits = 32, .depth_bits = 24, .double_buffer = 1, .back = name, .color_pitch = pitch,
        .opaque = &b, .ioctl = transport};
    int e = wgl(&d, window, wgl_window_copy);
    if (!e && (!b.cs || !b.presents || b.fallback || b.maps != b.unmaps)) e = -EPROTO;
    pthread_mutex_destroy(&b.lock); dlclose(module);
    return e;
}

/* back_mode 0: the layout names the buffer as front (the legacy direct
 * path: blit into it and wait); 1: as the KMS provider's DRI2 back (c21:
 * blit, flush without a wait, PRESENT of its handle). Colours follow frame
 * parity. */
static int render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                  int back_mode, int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *present_ctx,
                  int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *), void *buffers_ctx,
                  int (*between)(void *), void *between_ctx, unsigned frames);
int rk_gallium_render_back(int fd, unsigned name, unsigned pitch, unsigned width,
                           unsigned height, unsigned frame, int back_mode)
{
    return render(fd, name, pitch, width, height, frame, back_mode, NULL, NULL, NULL, NULL, NULL, NULL, 1);
}
/* fx-r300 c22: the DRI2 back mode with PRESENT given to `present` (the
 * worker test's forwarding to the kernel's provider backend). */
int rk_gallium_render_provider(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                               unsigned frame, int (*present)(void *, unsigned, unsigned, unsigned, unsigned),
                               void *ctx);
int rk_gallium_render_provider(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                               unsigned frame, int (*present)(void *, unsigned, unsigned, unsigned, unsigned),
                               void *ctx)
{
    return render(fd, name, pitch, width, height, frame, 1, present, ctx, NULL, NULL, NULL, NULL, 1);
}
/* fx-r300 c24 (design 21.42): one context, two frames. The first (colours
 * of frame + 1) is presented into the back `name` (the client imports and
 * holds it); `between` then has the server set a mode on the same screen
 * (a DRI2 invalidation); the second frame's present gets the kernel's
 * ESTALE, the production r300.c asks cm_display.buffers (forwarded to
 * `buffers`), imports the new back by name and presents into it. */
int rk_gallium_render_requery(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                              int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                              int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *), void *buffers_ctx,
                              int (*between)(void *), void *between_ctx);
int rk_gallium_render_requery(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                              int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                              int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *), void *buffers_ctx,
                              int (*between)(void *), void *between_ctx)
{
    return render(fd, name, pitch, width, height, frame, 1, present, ctx, buffers, buffers_ctx, between, between_ctx, 2);
}
int rk_classic_render_lifecycle(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                                int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                                int (*between)(void *), void *between_ctx);
int rk_classic_render_lifecycle(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                                int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                                int (*between)(void *), void *between_ctx)
{
    return render(fd, name, pitch, width, height, 1, 1, present, ctx, NULL, NULL, between, between_ctx, 3);
}
static int render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                  int back_mode, int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *present_ctx,
                  int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *), void *buffers_ctx,
                  int (*between)(void *), void *between_ctx, unsigned frames)
{
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "live Mesa check line %d: %s\n", __LINE__, #c); \
    abort(); } } while (0)
    uint32_t chipset = 0;
    struct drm_radeon_info info = {.request = RADEON_INFO_DEVICE_ID, .value = (uintptr_t)&chipset};
    CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_INFO, &info));
    unsigned renderer = radeon_kms_renderer(0x1002, chipset);
    const int classic = renderer == RADEON_KMS_CLASSIC_FAMILY;
    const char *path = getenv(classic ? "CIUKI_RADEON_CLASSIC_DDX_MODULE" : "CIUKI_R300_GALLIUM_DDX_MODULE");
    CHECK(path && *path);
    /* A process keeps its Mesa driver module mapped until exit, as CiukiOS's
     * per-process loader does. NODELETE keeps that lifetime across this
     * fixture's repeated frames: dlclose would otherwise unmap the module's
     * pthread_once-initialized globals (still referenced, never freed by
     * upstream Mesa) and turn them into unsymbolizable leak reports. */
    void *module = dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    if (!module) fprintf(stderr, "dlopen: %s\n", dlerror());
    CHECK(module);
#define ENTRY(ret, name, args) ret (*name) args = (ret (*) args)dlsym(module, #name); CHECK(name)
    ENTRY(void, cm_platform_initialize, (void));
    ENTRY(void, cm_platform_shutdown, (void));
    ENTRY(struct cm_context *, cm_create, (const struct cm_display *, struct cm_context *));
    ENTRY(int, cm_make_current, (struct cm_context *));
    ENTRY(int, cm_swap, (struct cm_context *));
    ENTRY(void, cm_destroy, (struct cm_context *));
    ENTRY(void *, cm_get_proc, (const char *));
#undef ENTRY
    struct bridge b = {.lock = PTHREAD_MUTEX_INITIALIZER, .fd = fd, .back_mode = back_mode, .pitch = pitch,
                       .width = width, .height = height, .present = present, .present_ctx = present_ctx,
                       .buffers = buffers, .buffers_ctx = buffers_ctx};
    struct cm_display display = {.driver = renderer, .chipset = chipset, .width = width, .height = height,
        .color_bits = 32, .depth_bits = 24, .double_buffer = 1, .front = back_mode ? 0 : name,
        .back = back_mode ? name : 0, .color_pitch = pitch, .opaque = &b, .ioctl = transport,
        .buffers = buffers ? bridge_buffers : NULL};
    const char *debug = getenv("RADEON_DEBUG");
    char *saved_debug = debug ? strdup(debug) : NULL;
    CHECK(!debug || saved_debug);
    /* Same runtime linear-surface setting as the existing byte-oracled
     * Gallium command fixtures; no production driver/build option changes. */
    CHECK(!setenv("RADEON_DEBUG", "notiling", 1));
    cm_platform_initialize();
    struct cm_context *context = cm_create(&display, NULL);
    CHECK(saved_debug ? !setenv("RADEON_DEBUG", saved_debug, 1) : !unsetenv("RADEON_DEBUG"));
    free(saved_debug);
    CHECK(context && cm_make_current(context));
#define PROC(ret, name, args) ret (*name) args = (ret (*) args)cm_get_proc(#name); CHECK(name)
    PROC(void, glViewport, (int, int, int, int));
    PROC(void, glClearColor, (float, float, float, float));
    PROC(void, glClear, (unsigned));
    PROC(void, glShadeModel, (unsigned));
    PROC(void, glColor3f, (float, float, float));
    PROC(void, glBegin, (unsigned));
    PROC(void, glVertex2f, (float, float));
    PROC(void, glEnd, (void));
    PROC(unsigned, glGetError, (void));
#undef PROC
    glViewport(0, 0, (int)width, (int)height);
    /* c24: with `between`, a first frame (frame + 1's colours) before it. */
    for (unsigned pass = 0; pass < frames; pass++) {
        const unsigned odd = (pass + 1 == frames ? frame : frame + pass + 1u) & 1u;
        glClearColor(0, odd ? 1 : 0, odd ? 0 : 1, 1);
        glClear(0x4000); /* GL_COLOR_BUFFER_BIT */
        glShadeModel(0x1d00); /* GL_FLAT */
        glColor3f(odd ? 0 : 1, 0, odd ? 1 : 0);
        glBegin(4); /* GL_TRIANGLES */
        glVertex2f(-0.75f, -0.75f); glVertex2f(0.75f, -0.75f); glVertex2f(0, 0.75f);
        glEnd();
        CHECK(!glGetError());
        int swapped = cm_swap(context);
        if (swapped) fprintf(stderr, "live Mesa: cm_swap %d (PRESENT %u, result %d, buffers queried %u, fallback %u, "
                             "imports %u)\n", swapped, b.presents, b.present_result, b.buffer_queries, b.fallback, b.imports);
        CHECK(!swapped && !glGetError());
        if (pass + 1 < frames) {
            CHECK(b.presents == pass + 1 && !b.present_result && (classic ? b.imports > 1 : b.imports == 1) && !b.buffer_queries);
            CHECK(!between(between_ctx));
        }
    }
    /* c21: the DRI2 back path presents once and never waits for its own
     * fence (the server's copy is ordered by the kernel). */
    const unsigned swap_waits = b.waits;
    /* c24: after the invalidation the stale back's PRESENT answers ESTALE,
     * one query, the new back's PRESENT succeeds (3 with the first frame). */
    const unsigned want_presents = frames + (buffers ? 1u : 0u);
    if (back_mode) CHECK(b.presents == want_presents && b.present_handle && (classic || !swap_waits) && !b.fallback &&
                         !b.present_result && b.buffer_queries == (buffers ? 1u : 0u));
    CHECK(cm_make_current(NULL));
    cm_destroy(context); /* drain the real winsys submission worker before releasing b */
    cm_platform_shutdown();
    CHECK(b.cs && (classic ? b.imports > 1 : b.imports == (buffers ? 2u : 1u)) &&
          (back_mode || b.waits) && !b.fallback && b.maps == b.unmaps);
    printf("live Mesa: frame %u (%s), real CS %u/import %u/wait %u (at swap %u), views %u/%u, PRESENT %u, CPU fallback %u, "
           "buffers queried %u\n", frame, buffers ? "DRI2 back, re-queried after ESTALE" : back_mode ? "DRI2 back" : "front",
           b.cs, b.imports, b.waits, swap_waits, b.maps, b.unmaps, b.presents, b.fallback, b.buffer_queries);
    CHECK(!pthread_mutex_destroy(&b.lock));
    CHECK(!dlclose(module));
    return 0;
#undef CHECK
}
