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
#include "mesa_unichrome_mock.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "tests/host/drm_transport_model.h" 
/* fx-chromefin part 14: the lost-device records (opengl32 mesa.c follow). */
static unsigned lost_records,rebound_records;
static void lost_diag(const char *line) {
    if(!strncmp(line,"[gl] mesa phase=lost ",21)) lost_records++;
    if(!strncmp(line,"[gl] mesa phase=rebound ",24)) rebound_records++;
}
#define WINDOW_MODEL_DIAG_HOOK lost_diag
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
static struct {
    struct uc_mock gpu;
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes;
    unsigned token,generation;
    int qualified,no_lease;
    unsigned bpp,queries;   /* fx-gpuhist round 25: the desktop depth (32, or 16 in the desktop16 run) */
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
BOOL w32_user_display_mode(DWORD *v) { v[0]=640;v[1]=480;v[2]=model.bpp;return 1; }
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
    (void)s; assert(a->format==model.bpp && (a->levels==16 || a->levels==24));
    struct uc_mesa_config c=uc_layout();
    c.depth_bits=a->levels;c.depth_pitch=a->levels==16?1280:2560;
    /* fx-gpuhist round 25: the kernel owner's 16-bit layout (unichrome/mesa_owner.c: (640 * 2 + 31) & ~31). */
    if(model.bpp==16) { c.color_bits=16;c.color_pitch=1280; }
    if(a->kind==CIUKI_DRM_QUERY) {
        /* The capability QUERY (opengl32's 16-bit window branch names the family by it): no device, as mesa_owner.c;
         * fx-i740 round 6: also opengl32's first-device preselect QUERY, which plans the layout only).
         * fx-gtad3d: the layout open_device plans, at the requested extent and refused above the mode, as
         * unichrome/mesa_owner.c open_device answers a QUERY; WineD3D's capability context (Mesa device.c
         * cm_device_probe) builds its read-only screen from it. */
        if(!a->width || !a->height || a->width>640 || a->height>480) return -EOPNOTSUPP;
        *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=5,.chipset=c.chipset,.generation=model.generation,
            .width=a->width,.height=a->height,.color_bits=c.color_bits,.depth_bits=c.depth_bits,.heap_first=c.heap_first,
            .heap_bytes=c.heap_bytes,.front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,
            .depth_pitch=c.depth_pitch,.texture=c.texture,.texture_bytes=c.texture_bytes,.aperture_pitch=8192};
        model.queries++;*p=NULL;return 0;
    }
    struct uc_mesa_host h={&model.gpu,uc_allocate,uc_deallocate,uc_submit};
    model.gpu.drm=uc_mesa_create(&h,&c); assert(model.gpu.drm);model.gpu.units=1;
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=5,.chipset=c.chipset,.generation=model.generation,
        .width=640,.height=480,.color_bits=c.color_bits,.depth_bits=c.depth_bits,.heap_first=c.heap_first,.heap_bytes=c.heap_bytes,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.aperture_pitch=8192};
    model.opens++; *p=&model.gpu;return 0;
}
static int close_device(void *p) { struct uc_mock *m=p;uc_mesa_destroy(m->drm);m->drm=0;model.closes++;return 0; }
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct uc_mock *m=p;return uc_mesa_wire(m->drm,a->resource,data,bytes);
}
/* fx-q3cpu round 5: as unichrome/mesa_owner.c control_ref. */
static int command_ref(void *p,struct ciuki_w32_render3d_args *a,const struct drm_control_ref *r) {
    struct uc_mock *m=p;
    if(a->bytes && a->bytes!=sizeof(r->ioctl)) return -EINVAL;
    struct uc_mesa_user user={r->user->ctx,r->user->read,r->user->write};
    return uc_mesa_wire_ref(m->drm,a->resource,a->bytes ? r->argument : NULL,a->bytes ? r->argument_bytes : 0,
                            a->bytes ? r->ioctl.data_address : 0,a->bytes ? r->ioctl.data_bytes : 0,&user);
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    (void)p;
    assert(region==CIUKI_DRM_TEXTURE && write); /* Captured Q3 frames never use CPU spans. */
    struct uc_mesa_config c=uc_layout(); assert(at<=c.texture_bytes && bytes<=c.texture_bytes-at);
    memcpy(model.texture+at,data,bytes); model.uploads++;model.uploaded+=bytes;return 0;
}
static int present(void *p,const struct fb_device *fb) { (void)p;assert(fb->generation==model.generation);model.presents++;return 0; }
/* fx-gpuhist round 24: the kernel's windowed swap (unichrome/mesa_owner.c present_window ->
 * unichrome3d_backend.c uc3d_mesa_present_rects, one 2D copy per box): the client's front plane into the drawable's
 * boxes, admitted against the window and the screen. */
static unsigned window_copies;
/* fx-gpuhist round 25: on the 16 bpp desktop the copy runs on a fake RGB565 screen: each translated box
 * (drm_window_rects) moves the client's 16-bit plane (a pattern standing in for its front buffer) at cpp 2; the
 * register-level 16-bit engine copy runs in unichrome_window_present_test.c on the real owner. */
static uint16_t screen16[1024*768];
static uint16_t plane16(uint32_t x,uint32_t y) { return (uint16_t)(x*5u+y*11u+3u); }
static int present_window(void *p,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    (void)p;
    assert(fb->generation==model.generation && fb->bpp==model.bpp && fb->width==1024 && plane==CIUKI_DRM_FRONT);
    assert(fb->pitch==1024*(model.bpp/8) && (model.bpp==32 || (fb->green_size==6 && fb->red_pos==11)));
    assert(w->x==100 && w->y==50 && w->count==2 && !drm_window_boxes_check(w,fb,640,480));
    if(model.bpp==16) {
        uint32_t rect[R3D_WINDOW_BOXES][6];unsigned n=drm_window_rects(w,rect);
        for(unsigned i=0;i<n;i++) for(uint32_t y=0;y<rect[i][5];y++) for(uint32_t x=0;x<rect[i][4];x++)
            screen16[(rect[i][3]+y)*1024+rect[i][2]+x]=plane16(rect[i][0]+x,rect[i][1]+y);
    }
    window_copies+=w->count;return 0;
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    open_sequence_note(a); /* fx-i740 round 6 */
    struct fb_device fb={.width=640,.height=480,.bpp=model.bpp,.pitch=640*(model.bpp/8),.generation=model.generation};
    if(model.bpp==16) { fb.red_size=5;fb.red_pos=11;fb.green_size=6;fb.green_pos=5;fb.blue_size=5; }
    int window_result; /* fx-d3dsav round 5; fx-gpuhist round 24: the window drawable's side */
    if (window_model_request(a,&fb,&window_result)) return window_result;
    int lease=(a->token==model.token && a->generation==model.generation) || window_model_lease(a);
    return drm_model_dispatch(model.service,10,a,data,&fb,lease);
}
static void triangle(void) {
    w32_glBegin(GL_TRIANGLES); w32_glColor4f(1,.5f,.25f,.5f);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);w32_glVertex3f(-.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);w32_glVertex3f(.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);w32_glVertex3f(-.5f,.5f,0);
    w32_glEnd();
}
/* fx-chromefin part 14: the lost-device path. A live full-screen UniChrome GL
 * client survives the kernel retiring its DRM client and draws again: an
 * accelerator recovery stop (the lease stays; the stop closes every client,
 * drm_close_excluded), a mode change (the stop, then a new display
 * generation of the same layout) and a lease revoke (no lease for a while,
 * then a new grant; drm_reap). The device follows the lease (sdk/mesa/
 * device.c cm_device_follow: its own lease reopened, or the new one) and the
 * family's rebound (sdk/mesa/drivers/unichrome/unichrome.c) gives back every
 * texture the old client's ALLOCMEM held. Each transition wipes the kernel's
 * texture memory (0xa5), as the desktop's reuse would. Afterwards the texture
 * the program kept and one it creates are sampled from disjoint allocations
 * of the new client holding their own texels; deleting both is refused by
 * nothing. Without the rebound Mesa's next flush ends the program (via_ioctl.c
 * viaCheckIdle aborts on the refused control); without the swap-out the new
 * texture's allocation lands on the old one; without the same-lease reopen a
 * recovery stop never draws again. */
#define LOST_SIDE 128u
#define LOST_BYTES (LOST_SIDE*LOST_SIDE*4u)
static GLuint lost_texture(unsigned char byte) {
    static unsigned char texels[LOST_BYTES]; memset(texels,byte,sizeof(texels));
    GLuint t=0;w32_glGenTextures(1,&t);w32_glBindTexture(GL_TEXTURE_2D,t);
    w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,LOST_SIDE,LOST_SIDE,0,GL_RGBA,GL_UNSIGNED_BYTE,texels);
    assert(w32_glGetError()==GL_NO_ERROR);
    return t;
}
/* One frame sampling t on unit 0; the swap's result. */
static BOOL lost_frame(GLuint t) {
    w32_glViewport(0,0,640,480);w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    w32_glEnable(GL_TEXTURE_2D);w32_glBindTexture(GL_TEXTURE_2D,t);
    w32_glBegin(GL_TRIANGLES);w32_glColor4f(1,1,1,1);
    w32_glTexCoord2f(0,0);w32_glVertex3f(-.5f,-.5f,0);w32_glTexCoord2f(1,0);w32_glVertex3f(.5f,-.5f,0);
    w32_glTexCoord2f(0,1);w32_glVertex3f(-.5f,.5f,0);w32_glEnd();
    assert(w32_glGetError()==GL_NO_ERROR);
    return w32_gl_swap(model.dc);
}
/* HC_SubA_HTXnL0BasL of unit 0 (the mock's bank 1): the level-0 texture base. */
static uint32_t lost_base(void) { return model.gpu.state[1][0]; }
static int lost_texels(uint32_t base,unsigned char byte) {
    struct uc_mesa_config c=uc_layout();
    if(base<c.texture || base-c.texture>c.texture_bytes-LOST_BYTES) return 0;
    for(unsigned i=0;i<LOST_BYTES;i++) if(model.texture[base-c.texture+i]!=byte) return 0;
    return 1;
}
static bool lost_live(uint32_t pid,uint32_t token,uint32_t generation)
{ (void)pid; return !model.no_lease && token==model.token && generation==model.generation; }
enum lost_transition { LOST_RECOVERY, LOST_MODE, LOST_REVOKE };
static void lost_case(enum lost_transition how) {
    static const char *const names[]={"recovery stop","mode change","lease revoke"};
    unsigned opens=model.opens,closes=model.closes,rejected=model.gpu.rejected;
    unsigned lost=lost_records,rebound=rebound_records;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLuint kept=lost_texture(0x5a);
    for(unsigned f=0;f<2;f++) assert(lost_frame(kept));
    uint32_t old_base=lost_base();unsigned presents=model.presents,triangles=model.gpu.triangles;
    if(!lost_texels(old_base,0x5a) || model.opens!=opens+1)
        fprintf(stderr,"lost %s: base %#x opens %u/%u\n",names[how],old_base,model.opens,opens);
    assert(lost_texels(old_base,0x5a) && model.opens==opens+1);
    if(how==LOST_REVOKE) {
        model.no_lease=1;model.token++;model.generation++;model.service->generation=model.generation;
        drm_reap(model.service,lost_live);
    } else {
        assert(!drm_close_service(model.service));   /* the accelerator stop retires every client */
        if(how==LOST_MODE) { model.generation++;model.service->generation=model.generation; }
    }
    assert(!model.service->drm && model.closes==closes+1);
    memset(model.texture,0xa5,uc_layout().texture_bytes);
    if(how==LOST_REVOKE) {
        /* The program keeps rendering while it has no lease: nothing reaches
         * the kernel, nothing ends it, no frame is shown. */
        for(unsigned f=0;f<3;f++) assert(!lost_frame(kept));
        assert(model.presents==presents && lost_records==lost+1);
        model.no_lease=0;model.token++;model.generation++;model.service->generation=model.generation;
    }
    /* Within two presents the device is lost and reopened on the lease. */
    for(unsigned f=0;f<2 && rebound_records==rebound;f++) (void)lost_frame(kept);
    assert(rebound_records==rebound+1 && lost_records==lost+1 && model.opens==opens+2);
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error);
    /* It draws again: the kept texture and a new one, each from its own
     * allocation of the new client, with its own texels. */
    GLuint fresh=lost_texture(0xc3);
    unsigned shown=model.presents;
    assert(lost_frame(kept));uint32_t kept_base=lost_base();
    assert(lost_frame(fresh));uint32_t fresh_base=lost_base();
    assert(model.presents==shown+2 && model.gpu.triangles>triangles);
    if(!lost_texels(kept_base,0x5a) || !lost_texels(fresh_base,0xc3) ||
       (kept_base<fresh_base+LOST_BYTES && fresh_base<kept_base+LOST_BYTES))
        fprintf(stderr,"lost %s: kept base %#x fresh base %#x\n",names[how],kept_base,fresh_base);
    assert(lost_texels(kept_base,0x5a) && lost_texels(fresh_base,0xc3));
    assert(kept_base>=fresh_base+LOST_BYTES || fresh_base>=kept_base+LOST_BYTES);
    w32_glDeleteTextures(1,&kept);w32_glDeleteTextures(1,&fresh);
    assert(lost_frame(0) && model.gpu.rejected==rejected);
    cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==closes+2 && !model.service->drm);
    printf("lost device %s: no exit, reopened (lost %u, rebound %u), kept texture %#x->%#x, new texture %#x, frames shown PASS\n",
           names[how],lost_records-lost,rebound_records-rebound,old_base,kept_base,fresh_base);
}
static void lost_device(void) {
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    assert(DeleteDC(model.dc));
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    model.qualified=1;model.no_lease=0;
    lost_case(LOST_RECOVERY);lost_case(LOST_MODE);lost_case(LOST_REVOKE);
}
/* fx-gpuhist round 25 (lead decision 3): the Unichrome on an R5G6B5 16 bpp desktop. Mesa 7.11.2 via_screen.c
 * viaFillInModes builds 5:6:5 visuals at 16 bits, so the windowed context (opengl32 gl_module_window16 names family 5
 * by the QUERY) and the full-screen lease are hardware RGB565 contexts whose streams the copied verifier admits. */
static int desktop16(void) {
    model.token=11;model.generation=12;model.qualified=1;model.bpp=16;
    const struct drm_driver driver={.id = 5, .open = open_device, .close = close_device, .control = command,
        .transfer = transfer, .present = present, .present_window = present_window, .control_ref = command_ref,
        .control_out = uc_mesa_reply_bytes};
    const struct render3d_backend backend={.drm=&driver,.qualified=qualified};
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->admission=true;model.service->generation=12;
    model.service->host=(struct render3d_host){.alloc=uc_allocate,.free=uc_deallocate};
    model.texture=calloc(1,uc_layout().texture_bytes);assert(model.texture);
    static uint16_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,16,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=16,.cDepthBits=16};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    window_model_case("Unichrome", model.dc, model.service, &model.opens, 1);
    assert(window_copies==4 && model.opens==1 && model.closes==1 && !model.presents && model.queries>=1 && !model.gpu.rejected);
    for(uint32_t y=0;y<768;y++) for(uint32_t x=0;x<1024;x++) {
        int in=(x>=100 && x<420 && y>=50 && y<530) || (x>=420 && x<740 && y>=50 && y<290);
        assert(screen16[y*1024+x]==(in?plane16(x-100,y-50):0));
    }
    /* The full-screen 16-bit lease: an RGB565/Z16 hardware context, frames presented, no software span. */
    model.opens=model.closes=0;model.gpu.triangles=model.gpu.blits=0;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    assert(gl_current()->mesa_private && model.opens==1);
    GLint bits[4]={0};w32_glGetIntegerv(GL_RED_BITS,&bits[0]);w32_glGetIntegerv(GL_GREEN_BITS,&bits[1]);
    w32_glGetIntegerv(GL_BLUE_BITS,&bits[2]);w32_glGetIntegerv(GL_DEPTH_BITS,&bits[3]);
    assert(bits[0]==5 && bits[1]==6 && bits[2]==5 && bits[3]==16);
    w32_glViewport(0,0,640,480);w32_glEnable(GL_DEPTH_TEST);w32_glDepthFunc(GL_LEQUAL);
    for(unsigned frame=0;frame<3;frame++) {
        w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();
        assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
    }
    assert(model.presents==3 && model.gpu.triangles==3 && !model.gpu.rejected);
    assert(model.gpu.state[0][0x42]==(0x10000u|1280u));   /* HC_SubA_HDBFM: HC_HDBFM_RGB565 | pitch 1280 */
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==1 && !model.service->drm);
    caps_extent_case(model.bpp==16?"Unichrome (16 bpp desktop)":"Unichrome",model.bpp,model.service); /* fx-gtad3d */
    assert(DeleteDC(model.dc));test_reset();free(model.texture);free(model.service);
    puts("WGL -> complete Unichrome on an R5G6B5 16 bpp desktop: QUERY names family 5, windowed 16-bit hardware context "
         "presented as two boxes per swap on the fake RGB565 screen, full-screen RGB565/Z16 lease with HC_HDBFM_RGB565 at "
         "pitch 1280, three GPU frames, zero software spans, nothing refused by the verifier PASS");
    return 0;
}
int main(int argc,char **argv) {
    setbuf(stdout,NULL);
    if(argc>1 && !strcmp(argv[1],"desktop16")) return desktop16();
    model.bpp=32;
    model.token=11;model.generation=12;model.qualified=1;
    const struct drm_driver driver={.id = 5, .open = open_device, .close = close_device, .control = command,
        .transfer = transfer, .present = present, .present_window = present_window, .control_ref = command_ref,
        .control_out = uc_mesa_reply_bytes};
    const struct render3d_backend backend={.drm=&driver,.qualified=qualified};
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->admission=true;model.service->generation=12;
    model.service->host=(struct render3d_host){.alloc=uc_allocate,.free=uc_deallocate};
    model.texture=calloc(1,uc_layout().texture_bytes);assert(model.texture);
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    window_model_case("Unichrome", model.dc, model.service, &model.opens, 0); /* fx-d3dsav round 5 */
    /* fx-gpuhist round 24: the window case opened and closed one hardware client; its two swaps were two copies of
     * two boxes each, no full-screen PRESENT. The counters below start after it. */
    assert(window_copies==4 && model.opens==1 && model.closes==1 && !model.presents);
    model.opens=model.closes=0;model.gpu.triangles=model.gpu.blits=0;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    open_sequence_first("Unichrome", "QOCO"); /* fx-gpumerge round 4: the window context OPEN/CLOSE */ /* fx-i740 round 6 */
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
        if(!frame) uploaded=model.uploaded;
        else assert(model.uploaded==uploaded);
    }
    printf("WGL costs: frames=%u triangles=%u upload=%u spans=%u\n",model.presents,model.gpu.triangles,uploaded,model.reads);
    assert(model.presents==10 && model.gpu.triangles==10 && uploaded==512u*512u*4u+8u*8u*4u);
    assert((model.gpu.state[3][0]&8) && model.gpu.state[0][0x15]==0x30000);
    HGLRC peer=wglCreateContext(model.dc);assert(peer && wglShareLists(rc,peer));
    assert(wglMakeCurrent(model.dc,peer) && w32_glIsTexture(textures[0]));
    w32_glViewport(0,0,640,480);w32_glBindTexture(GL_TEXTURE_2D,textures[0]);w32_glEnable(GL_TEXTURE_2D);
    triangle();assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
    assert(model.gpu.triangles==11 && model.opens==1);
    assert(wglMakeCurrent(model.dc,rc) && wglDeleteContext(peer) && !model.closes);
    w32_glDeleteTextures(2,textures);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));assert(model.closes==1 && !model.service->drm);
    assert(DeleteDC(model.dc));
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    pfd.dwFlags&=~PFD_DOUBLEBUFFER;pfd.cDepthBits=16;pfd.cStencilBits=0;format=ChoosePixelFormat(model.dc,&pfd);
    assert(format && SetPixelFormat(model.dc,format,&pfd));
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLboolean double_buffer=1;w32_glGetBooleanv(GL_DOUBLEBUFFER,&double_buffer);assert(!double_buffer);
    w32_glViewport(0,0,640,480);triangle();w32_glFlush();assert(w32_glGetError()==GL_NO_ERROR);
    assert(model.presents==12 && model.gpu.triangles==12 && model.opens==2);
    unsigned swaps=model.gpu.blits;
    if(argc==1) assert(w32_gl_swap(model.dc) && model.gpu.blits==swaps && model.presents==13);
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
    /* fx-q3cpu round 5: every command crossed the transport's copies; the
     * ALLOCMEM replies came back (Mesa via_alloc_texture refuses index 0). */
    printf("Unichrome wire: %u CONTROL_REF, %u inline CONTROL, %u replies (%llu bytes), %llu data bytes read (%s build)\n",
        drm_model.refs,drm_model.controls,drm_model.replies,(unsigned long long)drm_model.replied,
        (unsigned long long)drm_model.data_read,sizeof(void *)==4 ? "32-bit" : "64-bit");
    assert(drm_model.replies>=2 && (sizeof(void *)==4 ? drm_model.refs && !drm_model.controls : drm_model.controls && !drm_model.refs));
    caps_extent_case(model.bpp==16?"Unichrome (16 bpp desktop)":"Unichrome",model.bpp,model.service); /* fx-gtad3d */
    lost_device(); /* fx-chromefin part 14 */
    assert(DeleteDC(model.dc));test_reset();free(model.texture);free(model.service);
    puts("WGL -> shared Mesa -> copied DRM verifier: Q3 states, 10 GPU frames, zero software spans, initial texture upload only, shared contexts, single/front flush with no back copy, permanent fallback provider/state across leases and rebinds PASS");
}
