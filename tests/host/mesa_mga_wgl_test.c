/* SPDX-License-Identifier: MIT
 * Production WGL stdcall front end -> shared Mesa -> copied DRM -> verifier.
 * Display lease and actual MMIO are mocked; no hardware timing is inferred. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "tests/host/drm_transport_model.h"
#include "mesa_mga_mock.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
static struct {
    struct mga_mock gpu;
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes;
    unsigned token,generation;
    int qualified,no_lease;
    HDC dc;
    unsigned char *texture;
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
extern DWORD W32API w32_gdi_gamma_presenter(BOOL);
/* q3gl16: USER's real lease tuple (8 words, surface format last). */
#include <w32/display_lease.h>
#include "mesa_open_sequence.h" /* fx-i740 round 6 */
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window==7); *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),bpp==32?1u:bpp==16?2u:4u /* CIUKI_PRESENT_* */};return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window==7); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    (void)s; assert(a->format==32 && (a->levels==16 || a->levels==24));
    struct mga_mesa_config c=mga_layout(2);
    c.depth_bits=a->levels;c.depth_pitch=a->levels==16?1280:2560;
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=2,.chipset=2,.generation=model.generation,
        .width=640,.height=480,.color_bits=32,.depth_bits=c.depth_bits,.heap_first=c.heap_first,.heap_bytes=c.heap_bytes,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.aperture_pitch=8192};
    /* fx-i740 round 6: a QUERY plans the layout only, as the kernel owner
     * (matrox/mesa_owner.c: no private for CIUKI_DRM_QUERY; drm.c refuses a
     * planning open that returns one) */
    if(a->kind==CIUKI_DRM_QUERY) { *p=NULL;return 0; }
    model.gpu.config=c;
    struct mga_mesa_host h={&model.gpu,mga_allocate,mga_free,mga_decode,NULL,NULL};
    model.gpu.drm=mga_mesa_create(&h,&c);assert(model.gpu.drm);
    model.opens++; *p=&model.gpu;return 0;
}
static int close_device(void *p) { struct mga_mock *m=p;mga_mesa_destroy(m->drm);m->drm=0;model.closes++;return 0; }
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct mga_mock *m=p;return mga_mesa_control(m->drm,a->resource,data,bytes);
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    (void)p;
    assert(region==CIUKI_DRM_TEXTURE && write); /* Captured Q3 frames never use CPU spans. */
    struct mga_mesa_config c=mga_layout(2); assert(at<=c.texture_bytes && bytes<=c.texture_bytes-at);
    memcpy(model.texture+at,data,bytes); model.uploads++;model.uploaded+=bytes;return 0;
}
static int present(void *p,const struct fb_device *fb) { (void)p;assert(fb->generation==model.generation);model.presents++;return 0; }
/* fx-gpuhist round 24: the kernel's matrox/mesa_owner.c present_window (its per-box BITBLT runs at register level in
 * tests/host/mga_window_present_test.c): the intact front plane into the drawable's two boxes, admitted against the
 * window (the client's planes have the window's size) and the screen. */
static unsigned window_copies;
static int present_window(void *p,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    struct mga_mock *m=p;
    assert(m==&model.gpu && fb->generation==model.generation && fb->bpp==32 && m->config.color_bits==32 && plane==CIUKI_DRM_FRONT);
    assert(w->x==100 && w->y==50 && w->count==2 && !drm_window_boxes_check(w,fb,m->config.width,m->config.height));
    window_copies+=w->count;return 0;
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    open_sequence_note(a); /* fx-i740 round 6 */
    struct fb_device fb={.width=640,.height=480,.bpp=32,.pitch=2560,.generation=model.generation};
    int window_result; /* fx-d3dsav round 5; fx-gpuhist round 24: the window drawable's side */
    if (window_model_request(a,&fb,&window_result)) return window_result;
    int lease=(a->token==model.token && a->generation==model.generation) || window_model_lease(a);
    /* fx-q3cpu round 5: through the production transport's copies. */
    return drm_model_dispatch(model.service,10,a,data,&fb,lease);
}
static void triangle(void) {
    w32_glBegin(GL_TRIANGLES); w32_glColor4f(1,.5f,.25f,.5f);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);w32_glVertex3f(-.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);w32_glVertex3f(.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);w32_glVertex3f(-.5f,.5f,0);
    w32_glEnd();
}
int main(int argc,char **argv) {
    (void)argv;
    setbuf(stdout,NULL);
    model.token=11;model.generation=12;model.qualified=1;
    const struct drm_driver driver={.id = 2, .open = open_device, .close = close_device, .control = command,
        .transfer = transfer, .present = present, .present_window = present_window,
        .control_out = mga_mesa_reply_bytes};
    const struct render3d_backend backend={.drm=&driver,.qualified=qualified};
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->admission=true;model.service->generation=12;
    model.service->host=(struct render3d_host){.alloc=mga_allocate,.free=mga_free};
    model.texture=calloc(1,mga_layout(2).texture_bytes);assert(model.texture);
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    window_model_case("MGA", model.dc, model.service, &model.opens, 0); /* fx-d3dsav round 5 */
    /* fx-gpuhist round 24: two swaps, two boxes each, through the kernel table's present_window; the window's client
     * was opened and closed with its context; the counters below start from the full-screen case. */
    assert(window_copies==4 && model.opens==1 && model.closes==1 && !model.presents && model.gpu.triangles==2);
    model.opens=model.closes=0;model.gpu.triangles=0;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    open_sequence_first("MGA", "QOCO"); /* fx-gpumerge round 4: the window context OPEN/CLOSE */ /* fx-i740 round 6 */
    assert(gl_current()->mesa_private && model.opens==1);
    uint16_t gamma[768];
    w32_gdi_gamma_presenter(TRUE); /* Another software presenter cannot claim gamma for this GPU route. */
    assert(!GetDeviceGammaRamp(model.dc,gamma));w32_gdi_gamma_presenter(FALSE);
    GLint viewport[4]={0};w32_glGetIntegerv(GL_VIEWPORT,viewport);assert(viewport[2]==640 && viewport[3]==480);
    GLint alpha=-1,stencil=-1;w32_glGetIntegerv(GL_ALPHA_BITS,&alpha);w32_glGetIntegerv(GL_STENCIL_BITS,&stencil);
    assert(alpha==0 && stencil==8);
    printf("Mesa vendor=%s renderer=%s\n",w32_glGetString(GL_VENDOR),w32_glGetString(GL_RENDERER));
    w32_glViewport(0,0,640,480);
    w32_glEnable(GL_DEPTH_TEST);w32_glDepthFunc(GL_LEQUAL);w32_glEnable(GL_BLEND);
    w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    GLuint textures[2];w32_glGenTextures(2,textures);
    printf("Mesa texture ids=%u,%u\n",textures[0],textures[1]);
    for(unsigned unit=0;unit<2;unit++) {
        unsigned side=unit?8:512;uint32_t *data=malloc(side*side*4);assert(data);
        for(unsigned i=0;i<side*side;i++) data[i]=0xffffffffu;
        w32_glActiveTextureARB(GL_TEXTURE0_ARB+unit);w32_glBindTexture(GL_TEXTURE_2D,textures[unit]);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP);
        w32_glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,side,side,0,GL_RGBA,GL_UNSIGNED_BYTE,data);
        w32_glEnable(GL_TEXTURE_2D);free(data);
    }
    unsigned uploaded=0;
    for(unsigned frame=0;frame<10;frame++) {
        w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();
        assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
        if(!frame) uploaded=model.gpu.uploads;
        else assert(model.gpu.uploads==uploaded);
    }
    printf("WGL costs: frames=%u triangles=%u upload=%u spans=%u\n",model.presents,model.gpu.triangles,uploaded,model.reads);
    assert(model.presents==10 && model.gpu.triangles==10 && uploaded==512u*512u*4u+8u*8u*4u);
    assert((model.gpu.registers[0x2c58/4]&255u)==0x22u);
    assert((model.gpu.registers[0x2c7c/4]&255u)==0x54u);
    HGLRC peer=wglCreateContext(model.dc);assert(peer && wglShareLists(rc,peer));
    assert(wglMakeCurrent(model.dc,peer) && w32_glIsTexture(textures[0]));
    w32_glViewport(0,0,640,480);w32_glBindTexture(GL_TEXTURE_2D,textures[0]);w32_glEnable(GL_TEXTURE_2D);
    triangle();assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
    assert(model.gpu.triangles==11 && model.opens==1);
    GLuint child;w32_glGenTextures(1,&child);w32_glBindTexture(GL_TEXTURE_2D,child);
    uint32_t child_pixels[64];memset(child_pixels,255,sizeof(child_pixels));
    w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,8,8,0,GL_RGBA,GL_UNSIGNED_BYTE,child_pixels);
    triangle();assert(w32_gl_swap(model.dc) && model.gpu.triangles==12);
    assert(wglMakeCurrent(model.dc,rc) && wglDeleteContext(peer) && !model.closes);
    w32_glActiveTextureARB(GL_TEXTURE0_ARB);w32_glBindTexture(GL_TEXTURE_2D,child);
    assert(w32_glIsTexture(child));triangle();assert(w32_gl_swap(model.dc) && model.gpu.triangles==13);
    w32_glDeleteTextures(1,&child);
    w32_glDeleteTextures(2,textures);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));assert(model.closes==1 && !model.service->drm);
    assert(DeleteDC(model.dc));
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    pfd.dwFlags&=~PFD_DOUBLEBUFFER;pfd.cDepthBits=16;pfd.cStencilBits=0;format=ChoosePixelFormat(model.dc,&pfd);
    assert(format && SetPixelFormat(model.dc,format,&pfd));
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLboolean double_buffer=1;w32_glGetBooleanv(GL_DOUBLEBUFFER,&double_buffer);assert(!double_buffer);
    w32_glViewport(0,0,640,480);triangle();w32_glFlush();assert(w32_glGetError()==GL_NO_ERROR);
    assert(model.presents==14 && model.gpu.triangles==14 && model.opens==2);
    unsigned swaps=model.gpu.submits;
    if(argc==1) assert(w32_gl_swap(model.dc) && model.gpu.triangles==14 && model.gpu.submits>=swaps && model.presents==15);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==2);
    model.qualified=0;rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    assert(!gl_current()->mesa_private && model.opens==2);
    assert(GetDeviceGammaRamp(model.dc,gamma)); /* Existing software gamma remains available. */
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    model.qualified=1;model.no_lease=1;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && !gl_current()->mesa_private);
    GLuint texture;w32_glGenTextures(1,&texture);w32_glBindTexture(GL_TEXTURE_2D,texture);
    uint32_t pixel=0xff123456u;w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
    w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();w32_glTranslatef(2,3,4);
    GLuint list=w32_glGenLists(1);w32_glNewList(list,GL_COMPILE);w32_glColor3f(.25f,.5f,.75f);w32_glEndList();
    model.no_lease=0;model.generation++;model.token++;
    model.service->generation=model.generation;
    GLfloat matrix[16]={0};w32_glGetFloatv(GL_MODELVIEW_MATRIX,matrix);
    assert(!gl_current()->mesa_private && model.opens==2 && matrix[12]==2 && matrix[13]==3 && matrix[14]==4);
    assert(w32_glIsTexture(texture) && w32_glIsList(list));
    assert(wglMakeCurrent(0,0) && wglMakeCurrent(model.dc,rc) && !gl_current()->mesa_private && model.opens==2);
    w32_glDeleteTextures(1,&texture);w32_glDeleteLists(list,1);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    caps_extent_case("MGA",32,model.service); /* fx-gtad3d */
    assert(DeleteDC(model.dc));test_reset();free(model.texture);free(model.service);
    /* fx-q3cpu round 5: SET_FENCE's fence and the SAREA came back. */
    printf("MGA wire: %u inline CONTROL, %u replies (%llu bytes)\n",drm_model.controls,drm_model.replies,(unsigned long long)drm_model.replied);
    assert(drm_model.controls && drm_model.replies);
    puts("WGL -> shared Mesa -> copied DRM verifier: Q3 states, 10 GPU frames, zero software spans, initial texture upload only, shared contexts, single/front flush with no back copy, permanent fallback provider/state across leases and rebinds PASS");
}
