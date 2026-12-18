/* SPDX-License-Identifier: MIT
 * Production WGL stdcall front end -> shared Mesa -> copied DRM -> original r128 verifier.
 * Display lease and actual MMIO are mocked; no hardware timing is inferred. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "mesa_r128_mock.h"
#include "src/kernel/drivers/video/rage128/rage3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "tests/host/drm_transport_model.h"
#include "src/kernel/drivers/video/drm/dri1_irq.h"
#include <ciuki/fbdev.h>
#define WINDOW_MODEL_CAPS 1 /* fx-d3dsav round 6: the model answers the read-only QUERY */
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
static struct {
    struct mock gpu;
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
static int initialize(void *ctx,const struct r128_mesa_config *c) {
    struct mock *m=ctx;m->config=*c;model.opens++;return 0;
}
static int guards(void *ctx,const struct r128_mesa_config *c) { (void)c;return idle(ctx); }
static int transfer(void *ctx,const struct r128_mesa_config *c,uint32_t plane,uint32_t at,void *data,uint32_t bytes,int write) {
    (void)ctx;assert(plane==CIUKI_DRM_TEXTURE && at<=c->texture_bytes && bytes<=c->texture_bytes-at);
    if(write) memcpy(model.texture+at,data,bytes);else memcpy(data,model.texture+at,bytes);
    return 0;
}
static int present(void *ctx,const struct r128_mesa_config *c,const struct fb_device *fb) {
    (void)ctx;(void)c;assert(fb->generation==model.generation);model.presents++;return 0;
}
/* fx-gpuhist round 24: the window case's leased scanout (mesa_platform.c scanout): card offset 0 and the screen's
 * pitch; the verifier's r128_mesa_present_rects then copies each visible box (the mock decodes the packets). */
static int scanout(void *ctx,const struct r128_mesa_config *c,const struct fb_device *fb,uint32_t *at,uint32_t *pitch) {
    (void)ctx;assert(fb->generation==model.generation && fb->bpp==c->color_bits && fb->width==1024 && fb->height==768);
    *at=0;*pitch=fb->pitch;return 0;
}
/* fx-legacydrm round 5: the r128 transport's drm_wait_vblank_ioctl (the
 * shared DRI1 core) as a counter; a target ahead is reached at once. */
static struct { uint32_t count; unsigned queries,waits,calls; int fail; } vbl;
static int model_vblank(void *ctx,struct dri1_wait_vblank *w) {
    (void)ctx;vbl.calls++;
    if(vbl.fail) return vbl.fail;
    if(w->type&~DRI1_VBLANK_RELATIVE) return -22;   /* one CRTC, no flags in this model */
    int relative=(w->type&DRI1_VBLANK_RELATIVE)!=0;
    uint32_t want=relative?vbl.count+w->sequence:w->sequence;
    if(relative && !w->sequence) vbl.queries++;
    else { vbl.waits++; if((int32_t)(want-vbl.count)>0) vbl.count=want; }
    w->type&=~DRI1_VBLANK_RELATIVE;w->sequence=vbl.count;return 0;
}
/* fx-legacydrm round 5: the platform's layout check (mesa_platform.c
 * flip_layout) is the production test's; here every plan is showable. */
static int model_flip_layout(void *ctx,const struct r128_mesa_config *c) { (void)ctx;return c->color_pitch==2560u?0:-22; }
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    open_sequence_note(a); /* fx-i740 round 6 */
    /* fx-legacydrm round 5: the leased mode as fbdev reports it (a flip
     * lease needs its format and pitch; owners without flip_layout ignore). */
    struct fb_device fb={.width=640,.height=480,.bpp=32,.pitch=2560,.generation=model.generation};
    int window_result; /* fx-d3dsav round 5; fx-gpuhist round 24: the window drawable's side */
    if (window_model_request(a,&fb,&window_result)) return window_result;
    int lease=(a->token==model.token && a->generation==model.generation) || window_model_lease(a);
    /* fx-q3cpu round 5: through the production transport's copies. */
    int e=drm_model_dispatch(model.service,10,a,data,&fb,lease);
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
int main(int argc,char **argv) {
    (void)argv;
    setbuf(stdout,NULL);
    model.gpu.dma_gpu=R128_CCE_VERTEX_GPU;
    model.token=11;model.generation=12;model.qualified=1;
    struct r128_mesa_owner owner={.transport={.ctx=&model.gpu,.submit=submit,.idle=idle,.memory=memory_transfer,.dma_address=R128_CCE_VERTEX_GPU},
        .chipset=0x5046,.generation=12,.ready=1,.initialize=initialize,.guards=guards,.transfer=transfer,.present=present};
    struct r1283d_device device={.mesa_owner=&owner};
    const struct render3d_backend backend={.drm=&r128_mesa_drm_driver,.qualified=qualified};
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->admission=true;model.service->generation=12;
    model.service->host=(struct render3d_host){.ctx=&model.gpu,.alloc=allocate,.free=deallocate};
    model.service->device=&device;model.service->heap_first=0x100000;model.service->heap_end=0x1000000;
    model.texture=calloc(1,0x1000000);assert(model.texture);
    model.gpu.memory=model.texture;model.gpu.depth_pixels=calloc(1,640u*480u*4);assert(model.gpu.depth_pixels);
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    /* fx-gpuhist round 24: the window case runs the production present path (the owner's scanout hook, the verifier's
     * per-box swap packets); the full-screen cases below keep the owner's present. */
    owner.scanout=scanout;model.gpu.windowing=1;model.gpu.present_at=0;model.gpu.present_pitch=4096;
    window_model_case("Rage 128", model.dc, model.service, &model.opens, 0); /* fx-d3dsav round 5 */
    assert(model.gpu.window_blits==4 && model.opens==1 && !model.presents && model.gpu.draws==2);
    owner.scanout=NULL;model.gpu.windowing=0;model.opens=0;model.gpu.draws=model.gpu.depth_clears=0;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    open_sequence_first("Rage 128", "QQOCO"); /* fx-gpumerge round 4: the window context OPEN/CLOSE */ /* fx-i740 round 6 */
    assert(gl_current()->mesa_private && model.opens==1);
    /* fx-cxwglswap, fx-legacydrm round 5: the device has the kernel's wait
     * hook, but this owner installed no interrupt (IRQ_NR 0): procedure
     * lookup and both WGL strings show no swap control. */
    const char *(W32API *wgl_ext)(void)=wglGetProcAddress("wglGetExtensionsStringEXT");
    const char *(W32API *wgl_arb)(HDC)=wglGetProcAddress("wglGetExtensionsStringARB");
    assert(wgl_ext && wgl_arb && !strstr(wgl_ext(),"WGL_EXT_swap_control"));
    assert(!strcmp(wgl_ext(),wgl_arb(model.dc)));
    assert(!wglGetProcAddress("wglSwapIntervalEXT") && !wglGetProcAddress("wglGetSwapIntervalEXT"));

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
        GLenum error=w32_glGetError();
        if(error) fprintf(stderr,"GL error=0x%x before swap\n",error);
        assert(error==GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
        if(!frame) uploaded=model.gpu.uploaded;
        else assert(model.gpu.uploaded==uploaded);
    }
    printf("WGL costs: frames=%u triangles=%u upload=%u spans=%u\n",model.presents,model.gpu.draws,uploaded,model.reads);
    assert(model.presents==10 && model.gpu.draws==10 && model.gpu.depth_clears==10 && uploaded==512u*512u*4u+8u*8u*4u);
    assert((model.gpu.registers[0x1c98/4] & 0x70u)==0x20u); /* LEQUAL */
    assert((model.gpu.registers[0x1ca0/4] & 0xff0000u)==0x540000u); /* src alpha / inverse src alpha */
    /* Real swrast color/depth/stencil spans use the shared copied aliases. */
    w32_glActiveTextureARB(GL_TEXTURE1_ARB);w32_glDisable(GL_TEXTURE_2D);
    w32_glActiveTextureARB(GL_TEXTURE0_ARB);w32_glDisable(GL_TEXTURE_2D);
    w32_glDisable(GL_DEPTH_TEST);w32_glDisable(GL_BLEND);
    uint32_t rgba=0xff563412u,readback=0;
    w32_glRasterPos2f(0,0);w32_glDrawPixels(1,1,GL_RGBA,GL_UNSIGNED_BYTE,&rgba);w32_glFinish();
    w32_glReadPixels(320,240,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&readback);
    assert(readback==rgba);
    w32_glClearStencil(0xa5);w32_glClear(GL_STENCIL_BUFFER_BIT);
    uint8_t stencil_clear=0;w32_glReadPixels(0,0,1,1,GL_STENCIL_INDEX,GL_UNSIGNED_BYTE,&stencil_clear);
    assert(stencil_clear==0xa5);
    uint8_t stencil_source=0xa5;w32_glRasterPos2f(0,0);
    w32_glDrawPixels(1,1,GL_STENCIL_INDEX,GL_UNSIGNED_BYTE,&stencil_source);w32_glFinish();
    uint8_t stencil_value=0;w32_glReadPixels(320,240,1,1,GL_STENCIL_INDEX,GL_UNSIGNED_BYTE,&stencil_value);
    if(stencil_value!=0xa5)fprintf(stderr,"stencil=%x canonical=%x,%x clears=%u\n",stencil_value,model.gpu.depth_pixels[3],model.gpu.depth_pixels[640u*479u*4u+3],model.gpu.clears);
    assert(stencil_value==0xa5);
    float depth_value=.25f,depth_read=0;
    w32_glEnable(GL_DEPTH_TEST);w32_glDepthFunc(GL_ALWAYS);w32_glRasterPos2f(0,0);
    w32_glDrawPixels(1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&depth_value);w32_glFinish();
    w32_glReadPixels(320,240,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&depth_read);
    assert(depth_read>.2499f && depth_read<.2501f);
    struct cm_cost fallback_cost;cm_get_cost(gl_mesa_context(gl_current()),&fallback_cost);
    assert(!fallback_cost.error && fallback_cost.software_spans && w32_glGetError()==GL_NO_ERROR);
    puts("WGL real color/depth/stencil software span round trips through shared device PASS");
    HGLRC peer=wglCreateContext(model.dc);assert(peer && wglShareLists(rc,peer));
    assert(wglMakeCurrent(model.dc,peer) && w32_glIsTexture(textures[0]));
    w32_glViewport(0,0,640,480);w32_glBindTexture(GL_TEXTURE_2D,textures[0]);w32_glEnable(GL_TEXTURE_2D);
    triangle();assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
    assert(model.gpu.draws==11 && model.opens==1);
    assert(wglMakeCurrent(model.dc,rc) && wglDeleteContext(peer) && !model.closes);
    w32_glDeleteTextures(2,textures);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));assert(!model.service->drm);
    assert(DeleteDC(model.dc));
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    pfd.dwFlags&=~PFD_DOUBLEBUFFER;pfd.cDepthBits=16;pfd.cStencilBits=0;format=ChoosePixelFormat(model.dc,&pfd);
    assert(format && SetPixelFormat(model.dc,format,&pfd));
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLboolean double_buffer=1;w32_glGetBooleanv(GL_DOUBLEBUFFER,&double_buffer);assert(!double_buffer);
    w32_glViewport(0,0,640,480);triangle();w32_glFlush();assert(w32_glGetError()==GL_NO_ERROR);
    assert(model.presents==12 && model.gpu.draws==12 && model.opens==2);
    w32_glEnable(GL_DEPTH_TEST);w32_glDepthFunc(GL_ALWAYS);w32_glRasterPos2f(0,0);
    depth_value=.5f;depth_read=0;w32_glDrawPixels(1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&depth_value);w32_glFinish();
    w32_glReadPixels(320,240,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&depth_read);
    assert(depth_read>.499f && depth_read<.501f && w32_glGetError()==GL_NO_ERROR);
    puts("WGL D16 software depth span round trip PASS");
    unsigned swaps=model.gpu.swaps,presents_before_swap=model.presents;
    if(argc==1) assert(w32_gl_swap(model.dc) && model.gpu.swaps==swaps && model.presents==presents_before_swap+1);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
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
    {
        /* fx-legacydrm round 5 + fx-cxwglswap, end to end: the 2D owner
         * requalified for the new lease generation with its interrupt
         * installed (IRQ_NR 10). WGL -> Mesa driWaitForVBlank -> libdrm
         * drmWaitVBlank -> cm_device CIUKI_DRM_WAIT_VBLANK -> the transport's
         * copies -> drm_wait_vblank (client checks) -> r128 owner ->
         * the module's wait. */
        assert(DeleteDC(model.dc));
        model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
        pfd.dwFlags|=PFD_DOUBLEBUFFER;pfd.cDepthBits=24;pfd.cStencilBits=8;
        format=ChoosePixelFormat(model.dc,&pfd);assert(format && SetPixelFormat(model.dc,format,&pfd));
        owner.generation=model.generation;owner.irq=10;owner.wait_vblank=model_vblank;
        unsigned opens=model.opens;
        rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
        assert(model.opens==opens+1);
        const char *(W32API *ext)(void)=wglGetProcAddress("wglGetExtensionsStringEXT");
        BOOL (W32API *set_interval)(int)=wglGetProcAddress("wglSwapIntervalEXT");
        int (W32API *get_interval)(void)=wglGetProcAddress("wglGetSwapIntervalEXT");
        assert(ext && strstr(ext(),"WGL_EXT_swap_control") && set_interval && get_interval && get_interval()==1);
        w32_glViewport(0,0,640,480);
        unsigned presents=model.presents,kernel=drm_model.vblank_waits;
        /* Default interval 1: the first swap reads the counter, then waits one vblank. */
        triangle();assert(w32_gl_swap(model.dc) && model.presents==presents+1);
        assert(vbl.waits==1 && vbl.count==1 && vbl.queries==2 && drm_model.vblank_waits==kernel+3);
        assert(set_interval(2) && get_interval()==2);
        triangle();assert(w32_gl_swap(model.dc) && vbl.waits==2 && vbl.count==3);
        assert(set_interval(9) && get_interval()==4);   /* clamped to the provider's maximum */
        assert(set_interval(0) && get_interval()==0);
        unsigned calls=vbl.calls;
        triangle();assert(w32_gl_swap(model.dc) && vbl.calls==calls && model.presents==presents+3);
        /* The kernel's 3 s bound (-EBUSY): the frame is still presented,
         * swap control is withdrawn, later swaps make no kernel call. */
        assert(set_interval(1));
        vbl.fail=-16;calls=vbl.calls;
        triangle();assert(w32_gl_swap(model.dc) && model.presents==presents+4 && vbl.calls==calls+1);
        vbl.fail=0;calls=vbl.calls;
        assert(!strstr(ext(),"WGL_EXT_swap_control") && !wglGetProcAddress("wglSwapIntervalEXT"));
        assert(!set_interval(1));
        triangle();assert(w32_gl_swap(model.dc) && vbl.calls==calls && model.presents==presents+5);
        assert(w32_glGetError()==GL_NO_ERROR);
        assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
        printf("WGL_EXT_swap_control through CIUKI_DRM_WAIT_VBLANK: %u kernel waits, %u vblank waits, %u queries\n",
               drm_model.vblank_waits-kernel,vbl.waits,vbl.queries);
        puts("WGL swap control end to end on the kernel handler: interval 1/2/clamp/0, timeout fallback presents and withdraws PASS");
    }
    {
        /* fx-legacydrm round 5 (mesa-drm-port.md L.10): page flip end to
         * end. The owner can show the planes (flip_layout, CRTC register
         * access): the lease's OPEN gets CIUKI_DRM_INFO_PAGE_FLIP, the SDK
         * advertises pfAllowPageFlip, WGL's swap becomes Mesa's r128PageFlip
         * (its driWaitForVBlank first, WGL's default interval 1) and its
         * DRM_R128_FLIP; opengl32 sends no PRESENT; the close's cleanup gives
         * the console its CRTC_OFFSET/CNTL back. */
        assert(DeleteDC(model.dc));
        model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
        format=ChoosePixelFormat(model.dc,&pfd);assert(format && SetPixelFormat(model.dc,format,&pfd));
        owner.flip_layout=model_flip_layout;owner.transport.read=crtc_read;owner.transport.write=crtc_write;
        model.gpu.flip_allowed=1;model.gpu.registers[0x224/4]=0;model.gpu.registers[0x228/4]=0;
        unsigned opens=model.opens,presents=model.presents,flips=model.gpu.flips_seen,swaps=model.gpu.swaps,waits=vbl.waits;
        rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
        assert(model.opens==opens+1);
        w32_glViewport(0,0,640,480);
        for(unsigned f=0;f<6;f++) {
            w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();assert(w32_gl_swap(model.dc));
            assert(model.gpu.registers[0x224/4]==((f&1u)?model.gpu.config.front:model.gpu.config.back));
        }
        assert(w32_glGetError()==GL_NO_ERROR);
        assert(model.presents==presents && model.gpu.flips_seen==flips+6 && model.gpu.swaps==swaps && vbl.waits>=waits+6);
        assert(model.gpu.registers[0x228/4]==(1u<<16));
        assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
        assert(model.gpu.registers[0x224/4]==0 && model.gpu.registers[0x228/4]==0);
        printf("WGL page flip: 6 swaps as DRM_R128_FLIP after %u vblank waits, 0 PRESENT, console scanout restored at close\n",
               vbl.waits-waits);
        puts("WGL -> Mesa r128PageFlip -> kernel r128_cce_flip on a full-screen lease, no PRESENT, cleanup at close PASS");
    }
    caps_extent_case("Rage128",32,model.service); /* fx-gtad3d */
    assert(DeleteDC(model.dc));test_reset();free(model.gpu.depth_pixels);free(model.texture);free(model.service);assert(!model.gpu.allocations);
    /* fx-q3cpu round 5: a 32-bit build sends every command as CONTROL_REF,
     * its vertices copied once by the kernel into the DMA buffer. */
    printf("Rage128 wire: %u CONTROL_REF, %u inline CONTROL, %llu data bytes read (%s build)\n",drm_model.refs,drm_model.controls,
        (unsigned long long)drm_model.data_read,sizeof(void *)==4 ? "32-bit" : "64-bit");
    assert(sizeof(void *)==4 ? drm_model.refs && !drm_model.controls && drm_model.data_read : drm_model.controls && !drm_model.refs);
    puts("WGL -> shared Mesa -> copied DRM verifier: Q3 states, 10 GPU frames, zero software spans, initial texture upload only, shared contexts, single/front flush with no back copy, permanent fallback provider/state across leases and rebinds PASS");
}
