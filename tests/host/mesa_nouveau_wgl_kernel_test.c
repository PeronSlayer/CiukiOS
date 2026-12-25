/* SPDX-License-Identifier: MIT
 * fx-mesanv stage 2: production WGL stdcall front end -> shared device
 * adapter (sdk/mesa/device.c) -> nouveau wire (cm_nouveau_wire_control) ->
 * the chip-independent DRM dispatcher (src/kernel/drivers/video/drm/drm.c)
 * -> DRM driver 10 of the nv2d owner (nv2d/mesa_owner.c) -> the Linux v3.3
 * nouveau DRM port, on the GeForce2 MX (NV11) model of nouveau_gpu_model.h.
 * Frames, swaps (2D-engine copies) and presents into the model's scanout,
 * the share group, single-buffer front flush and the software provider. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "sdk/mesa/ciuki_mesa.h"
#include "nouveau_gpu_model.h"
#include "src/kernel/drivers/video/nv2d/mesa_owner.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "tests/host/drm_transport_model.h" 
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
static struct nvgm gpu;
static void *cookie;
static struct {
    struct render3d_service *service;
    unsigned begins,ends;
    unsigned token,generation;
    int qualified,no_lease;
    HDC dc;
} model;
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a,const char *b) { return strcmp(a,b); }
void w32_diag(const char *event,const char *module,const char *detail) { (void)event;(void)module;(void)detail; }
BOOL w32_user_gl_target(DWORD dc,DWORD *v) {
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
/* The nv2d owner's services on the model (nv2d/mesa_platform.c on hardware). */
static void *t_alloc(void *c, size_t n) { (void)c; return malloc(n); }
static void t_free(void *c, void *p) { (void)c; free(p); }
static uint32_t t_read(void *c, uint32_t o) { (void)c; return nvgm_read(&gpu, o); }
static void t_write(void *c, uint32_t o, uint32_t v) { (void)c; nvgm_write(&gpu, o, v); }
static uint8_t t_read8(void *c, uint32_t o) { (void)c; return nvgm_read8(&gpu, o); }
static void t_write8(void *c, uint32_t o, uint8_t v) { (void)c; nvgm_write8(&gpu, o, v); }
static uint64_t t_now(void *c) { (void)c; return gpu.now_ns; }
static void t_delay(void *c, unsigned us) { (void)c; gpu.now_ns += (uint64_t)us * 1000u; }
static void *t_dma_alloc(void *c, uint32_t *bus) { (void)c; return nvgm_page_alloc(&gpu, bus); }
static void t_dma_free(void *c, void *p, uint32_t bus) { (void)c; nvgm_page_free(&gpu, p, bus); }
static void t_step(void *c) { (void)c; gpu.now_ns += 1000; nvgm_pump(&gpu); }
static unsigned pauses;
static void t_pause(void *c) { (void)c; pauses++; gpu.now_ns += 1000000; } /* mesa_platform.c: task_sleep_ms(1) */
/* fbdev_render3d_enter: -EBUSY while the desktop holds the presenter. */
static unsigned busy_sections, sections;
static int t_enter(void *c) { (void)c; sections++; if (busy_sections) { busy_sections--; return -EBUSY; } return 0; }
static unsigned busy_at_wait;
static void t_busy_at_wait(void) { busy_sections = busy_at_wait; }
static void t_idle_after_wait(void) { busy_sections = 0; }   /* the desktop's draw ends with the wait */
static void *t_cpu_reserve(void *ctx, uint32_t bytes)
{ (void)ctx; return nvgm_cpu_reserve(&gpu, bytes); }
static int t_cpu_bind(void *ctx, void *view, const uint32_t *frames, uint32_t count, int iomem)
{ (void)ctx; return nvgm_cpu_bind(&gpu, view, frames, count, iomem); }
static void t_cpu_release(void *ctx, void *view, uint32_t bytes)
{ (void)ctx; nvgm_cpu_release(&gpu, view, bytes); }
static const struct nv_mesa_io io = {
    .cpu_reserve = t_cpu_reserve, .cpu_bind = t_cpu_bind, .cpu_release = t_cpu_release,.alloc = t_alloc, .free = t_free, .read = t_read, .write = t_write,
    .read8 = t_read8, .write8 = t_write8, .now_ns = t_now, .delay_us = t_delay, .dma_alloc = t_dma_alloc,
    .dma_free = t_dma_free, .step = t_step};
static int begin(void *ctx,struct nv_mesa_config *c) {
    (void)ctx;model.begins++;
    c->bar0=0xd0000000u;c->bar1=NVGM_BAR1;c->bar1_bytes=c->vram_bytes=32u<<20;c->irq=11;
    c->mmio_cookie=(uintptr_t)cookie;c->heap=gpu.vram+(4u<<20);c->heap_first=4u<<20;c->heap_bytes=27u<<20;
    /* fx-gpuhist round 24: the window case's desktop is 1024x768 (mesa_window_refusal.h window_model_request). */
    c->ram_budget=32u<<20;c->scanout_offset=0;c->scanout_pitch=window_model.on?4096:2560;
    return 0;
}
static int end(void *ctx,int lost) { (void)ctx;model.ends++;assert(!lost);return 0; }
static struct nv_mesa_owner owner={.io=&io,.pci_device=0x0110,.ready=1,.begin=begin,.end=end};
/* opengl32's 3D add-in board query (voodoo_board.c, CIUKI_DRM_VOODOO_TOKEN)
 * reaches the bound display driver as one inline CONTROL; nv2d is no board
 * and refuses it. It is not a nouveau wire request. */
static unsigned board_probes;
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    open_sequence_note(a); /* fx-i740 round 6 */
    struct fb_device fb={.width=640,.height=480,.bpp=32,.pitch=2560,.generation=model.generation};
    int window_result; /* fx-d3dsav round 5; fx-gpuhist round 24: the window drawable's side */
    if (window_model_request(a, &fb, &window_result)) return window_result;
    int lease=(a->token==model.token && a->generation==model.generation) || window_model_lease(a);
    /* fx-q3cpu round 5: through the production transport's copies. */
    int e=drm_model_dispatch(model.service,10,a,data,&fb,lease);
    if(a->kind==CIUKI_DRM_CONTROL && a->token==CIUKI_DRM_VOODOO_TOKEN) { board_probes++; assert(e); }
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
    nvgm_init(&gpu,0x11,0x0110,32u<<20);
    gpu.raster_enabled=1;
    cookie=malloc(16u<<20);assert(cookie); /* an exclusive, never dereferenced range */
    for(uint32_t i=0;i<640*480*4;i++) gpu.vram[i]=0x11;
    owner.generation=12;
    const struct render3d_backend backend={.drm=&nv_mesa_drm_driver,.qualified=qualified};
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->admission=true;model.service->generation=12;model.service->device=&owner;
    model.service->host=(struct render3d_host){.ctx=NULL,.alloc=allocate,.free=deallocate};
    model.service->heap_first=4u<<20;model.service->heap_end=31u<<20;
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    /* fx-gpuhist round 24: the window case through the real nv2d/mesa_owner.c present_window and the port: per swap
     * one DRI2 back -> front blit and one blit per visible box into the 1024x768 scanout; nothing outside the boxes. */
    for(uint32_t i=0;i<1024*768*4;i++) gpu.vram[i]=0x11;
    unsigned window_blits=gpu.blits;
    window_model_case("nouveau (kernel driver)", model.dc, model.service, NULL, 0); /* fx-d3dsav round 5 */
    assert(gpu.blits==window_blits+6 && model.begins==1 && model.ends==1 && !gpu.pusher_errors && !gpu.dma_faults);
    for(uint32_t y=0;y<768;y++) for(uint32_t x=0;x<1024;x++) {
        int boxed=(x>=100 && x<420 && y>=50 && y<530) || (x>=420 && x<740 && y>=50 && y<290);
        if(!boxed) for(unsigned b=0;b<4;b++) assert(gpu.vram[(y*1024+x)*4+b]==0x11);
    }
    puts("nouveau (kernel driver): window frames: two DRI2 swaps and two box copies each into the 1024x768 scanout, every pixel outside the boxes untouched PASS");
    for(uint32_t i=0;i<1024*768*4;i++) gpu.vram[i]=0x11;
    model.begins=model.ends=0;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    open_sequence_first("nouveau (kernel driver)", "QOCO"); /* fx-gpumerge round 4: the window context OPEN/CLOSE */ /* fx-i740 round 6 */
    assert(gl_current()->mesa_private && model.begins==1);
    assert(gpu.triangles>=2 && gpu.fragments && !gpu.raster_errors);
    gpu.raster_enabled=0; /* advanced frames below retain command/copy coverage */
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
        if(frame==1) writes=gpu.blits;
    }
    /* Every swap is a back-to-front blit and every present a front-to-
     * scanout blit through the server's 2D channel. */
    assert(gpu.blits>=20 && gpu.draws>=10 && !gpu.pusher_errors && !gpu.dma_faults);
    int changed=0;for(uint32_t i=0;i<640*480*4;i++) changed|=gpu.vram[i]!=0x11;
    assert(changed); /* PRESENT reached the scanout */
    printf("WGL frames: %u blits (%u after frame 1), %u draws, %u methods, %u interrupts-driven context switches\n",
           gpu.blits,writes,gpu.draws,gpu.methods,gpu.ctx_switches);
    uint32_t readback=0;
    w32_glReadPixels(320,240,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&readback);
    assert(w32_glGetError()==GL_NO_ERROR);
    /* Share group: a second context on the same lease and device. */
    HGLRC peer=wglCreateContext(model.dc);assert(peer && wglShareLists(rc,peer));
    unsigned peer_triangles=gpu.triangles;
    assert(wglMakeCurrent(model.dc,peer) && w32_glIsTexture(textures[0]) && model.begins==1);
    assert(gpu.triangles==peer_triangles); /* one bootstrap per device, no share-group mutation */
    w32_glViewport(0,0,640,480);w32_glBindTexture(GL_TEXTURE_2D,textures[0]);w32_glEnable(GL_TEXTURE_2D);
    triangle();assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
    assert(wglMakeCurrent(model.dc,rc) && wglDeleteContext(peer) && !model.ends);
    w32_glDeleteTextures(2,textures);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));assert(!model.service->drm && model.ends==1);
    puts("WGL nouveau (kernel port): 10 GPU frames (2D-engine swap + present into the scanout), read-back, share group on one DRI screen, close PASS");
    {
        /* fx-gpunv A9 end to end: WGL_EXT_swap_control -> Mesa 7.11.2
         * driWaitForVBlank -> libdrm drmWaitVBlank -> CIUKI_DRM_WAIT_VBLANK
         * -> the transport's copy -> drm.c -> nv2d/mesa_owner.c wait_vblank
         * (sleeping outside the presenter section) -> nv_mesa_wait_vblank ->
         * v3.3 drm_wait_vblank; the model's CRTC0 vblank interrupt reaches
         * nouveau_irq_handler -> nv04_vblank_crtc0_isr -> drm_handle_vblank
         * at the wait steps. Without pause (above) the owner has no vblank
         * path and WGL showed no swap control. */
        const uint64_t period = 16683333u;
        owner.pause = t_pause; gpu.vblank_ns = period;
        gpu.raster_enabled = 1; /* the admission bootstrap's rendered check */
        rc = wglCreateContext(model.dc);
        assert(rc && wglMakeCurrent(model.dc, rc) && gl_current()->mesa_private);
        gpu.raster_enabled = 0;
        const char *(W32API *ext)(void) = wglGetProcAddress("wglGetExtensionsStringEXT");
        BOOL (W32API *set_interval)(int) = wglGetProcAddress("wglSwapIntervalEXT");
        int (W32API *get_interval)(void) = wglGetProcAddress("wglGetSwapIntervalEXT");
        assert(ext && strstr(ext(), "WGL_EXT_swap_control") && set_interval && get_interval && get_interval() == 1);
        w32_glViewport(0, 0, 640, 480);
        for (int interval = 1; interval <= 2; interval++) {
            assert(set_interval(interval) && get_interval() == interval);
            triangle(); assert(w32_gl_swap(model.dc));
            uint64_t last = gpu.now_ns;
            unsigned kernel = drm_model.vblank_waits, vblanks = gpu.vblanks[0], blits = gpu.blits;
            for (unsigned frame = 0; frame < 4; frame++) {
                triangle(); assert(w32_gl_swap(model.dc));
                /* driWaitForVBlank: at least interval vblanks since the last
                 * swap's, each seen within a 1 ms pause of the latch. */
                assert(gpu.now_ns - last + 2000000u >= (uint64_t)interval * period);
                last = gpu.now_ns;
            }
            assert(drm_model.vblank_waits > kernel && gpu.vblanks[0] - vblanks >= 4u * (unsigned)interval);
            assert(gpu.blits == blits + 8 && !gpu.pusher_errors && !gpu.dma_faults);
            printf("WGL nouveau swap interval %d: 4 swaps over %u CRTC0 vblanks, %u kernel vblank waits PASS\n",
                   interval, gpu.vblanks[0] - vblanks, drm_model.vblank_waits - kernel);
        }
        /* The presenter busy at the wait (the desktop draws): the owner
         * sleeps outside it and retries, the swap still waits its vblank. */
        owner.enter = t_enter;
        drm_model.before_vblank = t_busy_at_wait;
        {
            busy_at_wait = 5;
            unsigned before = pauses, waits = drm_model.vblank_waits, vb = gpu.vblanks[0], blits = gpu.blits;
            sections = 0;
            triangle(); assert(w32_gl_swap(model.dc) && !busy_sections && gpu.blits == blits + 2);
            assert(pauses - before >= 5 && drm_model.vblank_waits > waits && gpu.vblanks[0] >= vb + 2);
            printf("WGL nouveau swap interval 2 with the presenter busy 5 times at the vblank wait: %u sections, "
                   "%u pauses over %u kernel waits, each retried outside the presenter PASS\n", sections, pauses - before,
                   drm_model.vblank_waits - waits);
        }
        /* fx-gpunv review r1 finding 4: the presenter busy through the whole 3 s bound is a transient
         * refusal: the wait answers -EAGAIN, not the bound's -EBUSY, which withdraws swap control (below).
         * The classic client fails that frame only: nouveau.c's swap returns the wait's answer after the
         * DRI2 copy, so SwapBuffers answers FALSE and mesa.c presents nothing for it; swap control stays
         * and the next swap waits and presents. */
        {
            busy_at_wait = 4000;   /* more 1 ms pauses than the bound has */
            drm_model.after_vblank = t_idle_after_wait;
            unsigned before = pauses, blits = gpu.blits, waits0 = drm_model.vblank_waits;
            triangle();
            int swapped = w32_gl_swap(model.dc) != 0;
            if (swapped || gpu.blits != blits + 1 || pauses - before < 3000 || drm_model.vblank_waits != waits0 + 1)
                printf("busy-bound swap: swapped %d, blits +%u, pauses %u, kernel waits %u\n", swapped,
                       gpu.blits - blits, pauses - before, drm_model.vblank_waits - waits0);
            assert(!swapped && gpu.blits == blits + 1);   /* the DRI2 copy only: the frame is not shown */
            assert(pauses - before >= 3000 && drm_model.vblank_waits == waits0 + 1);
            drm_model.before_vblank = NULL; drm_model.after_vblank = NULL; busy_at_wait = 0; busy_sections = 0;
            const char *(W32API *ext2)(void) = wglGetProcAddress("wglGetExtensionsStringEXT");
            assert(strstr(ext2(), "WGL_EXT_swap_control") && get_interval() == 2);
            unsigned waits = drm_model.vblank_waits, vb = gpu.vblanks[0];
            blits = gpu.blits;
            triangle(); assert(w32_gl_swap(model.dc) && drm_model.vblank_waits > waits && gpu.blits == blits + 2);
            assert(gpu.vblanks[0] >= vb + 1);
            printf("WGL nouveau swap with the presenter busy through the 3 s bound: -EAGAIN after %u pauses, that "
                   "frame fails alone, swap control kept, the next swap waits and presents PASS\n", pauses - before);
        }
        drm_model.before_vblank = NULL; busy_at_wait = 0;
        owner.enter = NULL;
        /* Interval 0: no wait at all. */
        assert(set_interval(0));
        unsigned kernel = drm_model.vblank_waits;
        triangle(); assert(w32_gl_swap(model.dc) && drm_model.vblank_waits == kernel);
        /* A vblank interrupt that stops: the owner's 3 s bound answers
         * EBUSY, Mesa swaps that frame and swap control is withdrawn. */
        assert(set_interval(1));
        gpu.vblank_ns = 0;
        uint64_t stalled = gpu.now_ns; unsigned blits = gpu.blits, before_pauses = pauses;
        triangle(); assert(w32_gl_swap(model.dc) && gpu.blits == blits + 2);
        assert(gpu.now_ns - stalled >= 3000000000ull && pauses - before_pauses >= 2900);
        assert(!strstr(ext(), "WGL_EXT_swap_control") && !wglGetProcAddress("wglSwapIntervalEXT") && !set_interval(1));
        kernel = drm_model.vblank_waits;
        triangle(); assert(w32_gl_swap(model.dc) && drm_model.vblank_waits == kernel && gpu.blits == blits + 4);
        assert(w32_glGetError() == GL_NO_ERROR);
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !model.service->drm);
        owner.pause = NULL;
        puts("WGL nouveau swap control end to end on the v3.3 port's vblank interrupt: interval 1/2/0, "
             "stopped interrupt presents and withdraws PASS");
    }
    /* Single buffer (XRGB8888 with the format's Z16, the desktop's 32 bpp lease): glFlush
     * presents the front buffer without a back-to-front copy. RGB565/Z16
     * is covered by test_mesa_nouveau.py (the lease follows the desktop). */
    assert(DeleteDC(model.dc));
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    pfd=(PIXELFORMATDESCRIPTOR){.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24};
    format=ChoosePixelFormat(model.dc,&pfd);assert(format && SetPixelFormat(model.dc,format,&pfd));
    gpu.raster_enabled=1;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    assert(gl_current()->mesa_private && model.begins==3 /* fx-gpunv A9: the swap control context opened the second */);
    gpu.raster_enabled=0;
    GLboolean double_buffer=1;w32_glGetBooleanv(GL_DOUBLEBUFFER,&double_buffer);assert(!double_buffer);
    unsigned blits=gpu.blits;
    w32_glViewport(0,0,640,480);triangle();w32_glFlush();assert(w32_glGetError()==GL_NO_ERROR);
    assert(gpu.blits==blits+1); /* front -> scanout only, no back copy */
    puts("WGL nouveau single buffer: front flush presents without a back copy PASS");
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    /* A functional failure after a successful kernel OPEN must close the
     * DRM port and leave this WGL context on the software provider. */
    gpu.raster_enabled=1;gpu.drop_triangles=1;
    unsigned failed_begins=model.begins,failed_ends=model.ends;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    assert(!gl_current()->mesa_private && !model.service->drm);
    assert(model.begins>failed_begins && model.begins-failed_begins==model.ends-failed_ends);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    gpu.drop_triangles=0;gpu.raster_enabled=0;
    puts("WGL nouveau: automatic rendered bootstrap failure closes the port and selects software PASS");
    /* Without qualification the software provider remains. */
    model.qualified=0;rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    assert(!gl_current()->mesa_private);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    /* fx-q3cpu round 5: the in-place replies (GETPARAM, CHANNEL_ALLOC,
     * GEM_NEW/INFO, GEM_PUSHBUF, BO_READ...) came back through the copy;
     * a 32-bit build sent every request as CONTROL_REF, its pushbuf arrays
     * and BO bytes copied by the port itself. */
    /* fx-integfix10 (704724430): the model answers the board token on the
     * add-in route (display_addin_route, ENODEV) before the DRM wire, as
     * w32_render3d_call does: counted in addin_probes, never in controls. */
    unsigned wire_controls=drm_model.controls;
    printf("Nouveau wire: %u CONTROL_REF, %u inline CONTROL, %u replies (%llu bytes), %llu data bytes read, %llu written (%s build); "
        "%u refused add-in board queries\n",
        drm_model.refs,wire_controls,drm_model.replies,(unsigned long long)drm_model.replied,
        (unsigned long long)drm_model.data_read,(unsigned long long)drm_model.data_written,sizeof(void *)==4 ? "32-bit" : "64-bit",
        board_probes);
    assert(board_probes==drm_model.addin_probes);
    assert(drm_model.replies && (sizeof(void *)==4 ? drm_model.refs && !wire_controls && drm_model.data_read :
                                                   wire_controls && !drm_model.refs));
    assert(DeleteDC(model.dc));test_reset();free(model.service);
    assert(!gpu.pages_live);free(cookie);nvgm_free(&gpu);
    puts("WGL -> shared Mesa nouveau -> copied DRM dispatcher -> nv2d DRM driver 10 -> Linux v3.3 nouveau port: frames, share group, single buffer, software provider without qualification PASS");
    return 0;
}
