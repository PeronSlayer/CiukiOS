/* SPDX-License-Identifier: MIT
 * fx-mesanv: production WGL stdcall front end -> shared device adapter
 * (sdk/mesa/device.c) -> nouveau wire (cm_nouveau_wire_control) -> the
 * chip-independent DRM dispatcher (src/kernel/drivers/video/drm/drm.c) ->
 * a test DRM driver whose controls reach the Linux v3.3 nouveau DRM 0.0.16
 * stand-in of mesa_nouveau_mock.h. The kernel nouveau DRM port itself does
 * not exist yet (docs/validation/fx-mesanv.md); this proves the client half
 * on the real front end: pixel formats, leases, swaps and presents, the
 * share group, single-buffer front flush and the software provider. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "sdk/mesa/ciuki_mesa.h"
#include "mesa_nouveau_mock.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
static struct {
    struct nouveau_mock gpu;
    int gpu_live;
    struct render3d_service *service;
    unsigned presents,plane_presents,opens,closes,queries;
    unsigned gpu_width,gpu_height;   /* fx-gpuhist round 24: the open client's DRI2 buffer size */
    unsigned token,generation;
    int qualified,no_lease;
    HDC dc;
} model;
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a,const char *b) { return strcmp(a,b); }
void w32_diag(const char *event,const char *module,const char *detail) { (void)event;(void)module;(void)detail; }
#include "mesa_caps_extent.h" /* fx-gtad3d */
BOOL w32_user_gl_target(DWORD dc,DWORD *v) { if (caps_extent_target(dc, v)) return 1;
    if(dc!=model.dc) return 0;
    v[0]=640;v[1]=480;v[2]=7;v[3]=!window_model.on;return 1;
}
BOOL w32_user_gl_damage(DWORD dc) { if (window_model.on && dc == model.dc) window_model.damage++; return dc == model.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0]=640;v[1]=480;v[2]=32;return 1; }
#include <w32/display_lease.h>
#include "mesa_open_sequence.h" /* fx-i740 round 6 */
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window==7); *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),bpp==32?1u:bpp==16?2u:4u};return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window==7); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
static void *allocate(void *ctx,size_t n) { (void)ctx;return calloc(1,n); }
static void deallocate(void *ctx,void *p) { (void)ctx;free(p); }
/* Test DRM driver 10: the layout a kernel nouveau owner would publish (the
 * three DRI2 buffers in the client's private VRAM extent, 64-byte pitches). */
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **out) {
    (void)s;
    unsigned cpp=a->format/8,zcpp=a->levels==16?2:4,pitch=(a->width*cpp+63u)&~63u,zpitch=(a->width*zcpp+63u)&~63u;
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=CM_NOUVEAU_DRIVER_ID,.chipset=0x0110,.generation=model.generation,
        .width=a->width,.height=a->height,.color_bits=a->format,.depth_bits=a->levels,.heap_first=0x100000,.heap_bytes=0x1000000,
        .front=0x100000,.back=0x100000+pitch*a->height,.depth=0x100000+2*pitch*a->height,.color_pitch=pitch,.depth_pitch=zpitch,
        .texture=0x800000,.texture_bytes=0x800000,.aperture_pitch=a->width*4};
    if(a->kind==CIUKI_DRM_QUERY) { model.queries++;*out=NULL;return 0; }
    assert(!model.gpu_live);
    nvm_init(&model.gpu,0x11,0x0110,a->width,a->height,cpp,zcpp);model.gpu_live=1;model.gpu.raster_enabled=1;
    model.gpu_width=a->width;model.gpu_height=a->height;
    model.opens++;*out=&model.gpu;return 0;
}
static int close_device(void *ctx) {
    assert(ctx==&model.gpu && model.gpu_live && !model.gpu.channels_live);
    nvm_free(&model.gpu);model.gpu_live=0;model.closes++;return 0;
}
static int control(void *ctx,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    return a->format?-EINVAL:nouveau_mock_ioctl(ctx,a->resource,data,bytes);
}
static int transfer(void *ctx,uint32_t plane,uint32_t at,void *data,uint32_t bytes,bool write) {
    (void)ctx;(void)plane;(void)at;(void)data;(void)bytes;(void)write;
    return -EINVAL; /* nouveau BO data travels as copied BO_WRITE/BO_READ controls */
}
static int present(void *ctx,const struct fb_device *fb) { (void)ctx;assert(fb->generation==model.generation);model.presents++;return 0; }
static int present_plane(void *ctx,const struct fb_device *fb,uint32_t plane) {
    (void)ctx;(void)plane;assert(fb->generation==model.generation);model.plane_presents++;return 0;
}
/* fx-gpuhist round 24: the kernel owner's windowed swap (nv2d/mesa_owner.c present_window, the X server's DRI2
 * copy region per clip box): the front DRI2 buffer into the drawable's boxes, admitted against the window. */
static unsigned window_copies;
static int present_window(void *ctx,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    assert(ctx==&model.gpu && model.gpu_live && fb->generation==model.generation && plane==CIUKI_DRM_FRONT);
    assert(w->x==100 && w->y==50 && w->count==2 && !drm_window_boxes_check(w,fb,model.gpu_width,model.gpu_height));
    window_copies+=w->count;return 0;
}
static const struct drm_driver nouveau_test_driver={.id = CM_NOUVEAU_DRIVER_ID, .open = open_device,
    .close = close_device, .control = control, .transfer = transfer, .present = present,
    .present_plane = present_plane, .present_window = present_window};
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    open_sequence_note(a); /* fx-i740 round 6 */
    /* fx-d3d89 round 4: the screen at the depth the client opens with (drm.c refuses another drawable depth at OPEN). */
    struct fb_device fb={.width=640,.height=480,.bpp=32,.generation=model.generation};
    int window_result; /* fx-d3dsav round 5; fx-gpuhist round 24: the window drawable's side */
    if (window_model_request(a, &fb, &window_result)) return window_result;
    int lease=(a->token==model.token && a->generation==model.generation) || window_model_lease(a);
    int e=drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
    if(e) fprintf(stderr,"DRM kind=%u command=%u bytes=%u error=%d\n",a->kind,a->resource,a->bytes,e);
    return e;
}
static void triangle(void) {
    w32_glBegin(GL_TRIANGLES); w32_glColor4f(1,.5f,.25f,.5f);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);w32_glVertex3f(-.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);w32_glVertex3f(.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);w32_glVertex3f(-.5f,.5f,0);
    w32_glEnd();
}
int main(void) {
    setbuf(stdout,NULL);
    model.token=11;model.generation=12;model.qualified=1;
    const struct render3d_backend backend={.drm=&nouveau_test_driver,.qualified=qualified};
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->admission=true;model.service->generation=12;
    model.service->host=(struct render3d_host){.ctx=NULL,.alloc=allocate,.free=deallocate};
    model.service->heap_first=0x100000;model.service->heap_end=0x1000000;
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    window_model_case("nouveau", model.dc, model.service, &model.opens, 0); /* fx-d3dsav round 5 */
    /* fx-gpuhist round 24: two swaps of two boxes each reached the mirrored table's present_window; the window's
     * client was opened and closed once, nothing went through the full-screen present. */
    assert(window_copies==4 && model.opens==1 && model.closes==1 && !model.presents && !model.plane_presents && !model.gpu_live);
    model.opens=model.closes=0;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    open_sequence_first("nouveau", "QOCO"); /* fx-gpumerge round 4: the window context OPEN/CLOSE */ /* fx-i740 round 6 */
    assert(gl_current()->mesa_private && model.opens==1 && model.gpu.channels_live==1);
    assert(model.gpu.triangles>=2 && model.gpu.fragments && !model.gpu.raster_errors);
    model.gpu.raster_enabled=0;
    GLint viewport[4]={0};w32_glGetIntegerv(GL_VIEWPORT,viewport);assert(viewport[2]==640 && viewport[3]==480);
    GLint stencil=-1;w32_glGetIntegerv(GL_STENCIL_BITS,&stencil);assert(stencil==8);
    printf("Mesa vendor=%s renderer=%s\n",w32_glGetString(GL_VENDOR),w32_glGetString(GL_RENDERER));
    w32_glEnable(GL_DEPTH_TEST);w32_glDepthFunc(GL_LEQUAL);w32_glEnable(GL_BLEND);
    w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    GLuint textures[2];w32_glGenTextures(2,textures);
    for(unsigned unit=0;unit<2;unit++) {
        unsigned side=unit?8:256;uint32_t *data=malloc(side*side*4);assert(data);
        for(unsigned i=0;i<side*side;i++) data[i]=0xff8040c0u^i;
        w32_glActiveTextureARB(GL_TEXTURE0_ARB+unit);w32_glBindTexture(GL_TEXTURE_2D,textures[unit]);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        w32_glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,side,side,0,GL_RGBA,GL_UNSIGNED_BYTE,data);
        w32_glEnable(GL_TEXTURE_2D);free(data);
    }
    unsigned writes=0;
    for(unsigned frame=0;frame<10;frame++) {
        w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();
        GLenum error=w32_glGetError();
        if(error) fprintf(stderr,"GL error=0x%x before swap\n",error);
        assert(error==GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
        assert(!cost.error && cost.fallback_mask<2);
        if(frame==1) writes=model.gpu.bo_writes;
    }
    /* Texture images are written once; later frames carry only commands. */
    assert(model.gpu.swaps==10 && model.presents==10 && model.gpu.draws>=10);
    printf("WGL frames: presents=%u swaps=%u draws=%u pushbufs=%u BO writes=%u (frame 1) -> %u\n",
           model.presents,model.gpu.swaps,model.gpu.draws,model.gpu.pushbufs,writes,model.gpu.bo_writes);
    uint32_t readback=0;unsigned reads=model.gpu.bo_reads;
    w32_glReadPixels(320,240,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&readback);
    assert(w32_glGetError()==GL_NO_ERROR && model.gpu.bo_reads>reads);
    /* Share group: a second context on the same lease and device. */
    HGLRC peer=wglCreateContext(model.dc);assert(peer && wglShareLists(rc,peer));
    assert(wglMakeCurrent(model.dc,peer) && w32_glIsTexture(textures[0]) && model.opens==1 && model.gpu.channels_live==2);
    w32_glViewport(0,0,640,480);w32_glBindTexture(GL_TEXTURE_2D,textures[0]);w32_glEnable(GL_TEXTURE_2D);
    triangle();assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
    assert(wglMakeCurrent(model.dc,rc) && wglDeleteContext(peer) && model.gpu.channels_live==1 && !model.closes);
    w32_glDeleteTextures(2,textures);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));assert(!model.service->drm && model.closes==1);
    puts("WGL nouveau: 10 GPU frames (DRI2 swap + present), BO read-back, share group on one DRI screen, close PASS");
    /* Single buffer (XRGB8888 with the format's Z16, the desktop's 32 bpp lease): glFlush
     * presents the front buffer without a back-to-front copy. RGB565/Z16
     * is covered by test_mesa_nouveau.py (the lease follows the desktop). */
    assert(DeleteDC(model.dc));
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    pfd=(PIXELFORMATDESCRIPTOR){.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24};
    format=ChoosePixelFormat(model.dc,&pfd);assert(format && SetPixelFormat(model.dc,format,&pfd));
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    if(!gl_current()->mesa_private || model.opens!=2) fprintf(stderr,"single buffer: mesa=%p opens=%u closes=%u depth=%u stencil=%u alpha=%u double=%d\n",gl_current()->mesa_private,model.opens,model.closes,gl_current()->depth_bits,gl_current()->stencil_bits,gl_current()->alpha_bits,gl_current()->doublebuffer);
    assert(gl_current()->mesa_private && model.opens==2);
    assert(model.gpu.triangles>=2 && !model.gpu.raster_errors);
    model.gpu.raster_enabled=0;
    GLboolean double_buffer=1;w32_glGetBooleanv(GL_DOUBLEBUFFER,&double_buffer);assert(!double_buffer);
    unsigned presents=model.presents+model.plane_presents,swaps=model.gpu.swaps;
    w32_glViewport(0,0,640,480);triangle();w32_glFlush();assert(w32_glGetError()==GL_NO_ERROR);
    assert(model.presents+model.plane_presents>presents && model.gpu.swaps==swaps);
    puts("WGL nouveau single buffer: front flush presents without a back copy PASS");
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    caps_extent_case_flags("nouveau",32,model.service,CAPS_EXTENT_NO_CAPS_CONTEXT); /* fx-gtad3d item 3 */
    /* Without qualification the software provider remains. */
    model.qualified=0;rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    assert(!gl_current()->mesa_private);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    assert(DeleteDC(model.dc));test_reset();free(model.service);
    puts("WGL -> shared Mesa nouveau -> copied DRM dispatcher: GPU frames, share group, single buffer, software provider without qualification PASS");
    return 0;
}
