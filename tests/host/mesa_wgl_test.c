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
#include "mesa_mock.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include <time.h>
#include <math.h>
#include "mesa_open_sequence.h" /* fx-i740 round 6 */
#include "mesa_presented.h" /* fx-hlreturn */
static uint64_t control_cpu_ns;
static uint64_t mesa_clock_ms;
static unsigned mesa_second_records;
uint64_t gl_test_now_ms(void) { return mesa_clock_ms; }
static unsigned mesa_open_records;
static char mesa_open_last[128];
static unsigned provider_records; /* fx-hlplay-gl round 2 */
static void q3vid_record(const char *line); /* mesa_q3vid.inc */
/* fx-glfast (mesa_glfast.inc): what a request made from inside Mesa does. */
static void glfast_exchange(const struct ciuki_w32_render3d_args *a);
/* fx-glcost (mesa_glcost.inc): system calls per steady frame. */
static void glcost_exchange(const struct ciuki_w32_render3d_args *a);
static void glcost_display(void);
static void glcost_user_target(void);
static int glfast_fail_read;
static void q3vid_after_open(void);
static char provider_last[256];
/* fx-glqual: the selection record that follows a context onto Mesa. */
static unsigned mesa_select_records;
static int presenter_live;
static unsigned resume_after_emit,close_blocked,close_refusals;
void mesa_presenter_begin(uint32_t *,uint32_t *);
void mesa_presenter_compose(int);
void mesa_presenter_block_begin(int);
void mesa_presenter_close_refused(int);
void mesa_presenter_end(void);
int mesa_presenter_control(void *,struct ciuki_w32_render3d_args *,void *,
    int (*)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *));
void test_gl_diagnostic(const char *line)
{
    q3vid_record(line);
    if (!strncmp(line,"[gl] path=render3d phase=select reason=mesa ",44)) {
        assert(strlen(line)<246 && strstr(line," c=") && strstr(line," width=640 height=480"));
        mesa_select_records++;
    }
    if (!strncmp(line,"[gl] provider=software reason=",30)) {
        assert(strlen(line)<sizeof(provider_last) && strstr(line," c=") && strstr(line," width=640 height=480"));
        strcpy(provider_last,line); provider_records++;
    }
    if (!strncmp(line,"[gl] second",11)) {
        assert(strlen(line)<246 && strstr(line," ms=") && strstr(line," frames=") &&
            strstr(line," submissions=") && strstr(line," software_spans=0") &&
            strstr(line," vertex_bytes=") && strstr(line," upload_bytes=") && strstr(line," fallback=0"));
        mesa_second_records++;
    }
    if (!strncmp(line,"[gl] mesa phase=open ",21)) {
        assert(strlen(line)<sizeof(mesa_open_last));
        strcpy(mesa_open_last,line); mesa_open_records++;
    }
}
static uint64_t cpu_ns(void)
{
    struct timespec t;assert(!clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&t));
    return (uint64_t)t.tv_sec*1000000000u+(uint64_t)t.tv_nsec;
}
static struct {
    struct mock gpu;
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes,events,waits;
    unsigned inline_controls,ref_controls; /* fx-q3cpu round 3: CONTROL / CONTROL_REF */
    unsigned token,generation;
    int qualified,no_lease;
    int layout_change; /* q3vid: the next DRM_OPEN answers another layout */
    unsigned open_busy,pauses; /* fx-q3native */
    unsigned eagain; /* fx-r300 c23: device requests answered EAGAIN (a kept client's device away) */
    unsigned last_emit,last_wait,event_waits; /* fx-chromefin part 16: the events the kernel answered */
    unsigned open_format,open_levels; /* q3gl16: the DRM drawable opened */
    HDC dc;
    unsigned char *texture;
} model;
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a,const char *b) { return strcmp(a,b); }
void w32_diag(const char *event,const char *module,const char *detail) { (void)event;(void)module;(void)detail; }
/* fx-glwindow: a captioned window (no lease) whose GPU region USER asks
 * the desktop for; the DRM token is the drawable handle. */
static int window_mode;
static unsigned window_requests,window_swapping,window_presents,window_plane;
static unsigned window_releases,window_refusals,window_damage; /* fx-d3dsav round 5 */
#include "mesa_caps_extent.h" /* fx-gtad3d */
BOOL w32_user_gl_target(DWORD dc,DWORD *v) {
    glcost_user_target();
    if(caps_extent_target(dc,v)) return 1;
    if(dc!=model.dc) return 0;
    v[0]=640;v[1]=480;v[2]=7;v[3]=!window_mode;return 1;
}
int32_t w32_user_gl_window(DWORD dc,DWORD action,DWORD *out) {
    assert(dc==model.dc && window_mode && action<=2);
    if(action==1) { window_requests++; out[0]=21; out[1]=model.generation; out[2]=640; out[3]=480; }
    if(action==2) window_swapping++;
    if(!action) window_releases++;
    return 0;
}
BOOL w32_user_gl_damage(DWORD dc) { if(window_mode && dc==model.dc) window_damage++; return dc==model.dc; }
/* fx-hlplay-gl round 2: the colour depth of the program's full-screen mode. */
static unsigned display_bpp=32;
/* user32's w32_user_display_mode is only the full-screen mode THIS process set (0 for a window process); the desktop's own mode
 * is w32_user_display_caps (fx-gpuhist round 22: opengl32's gl_screen_mode asks the latter first). */
BOOL w32_user_display_mode(DWORD *v) { if(window_mode) return 0; v[0]=640;v[1]=480;v[2]=display_bpp;return 1; }
BOOL w32_user_display_caps(DWORD *v) { v[0]=640;v[1]=480;v[2]=display_bpp;caps_extent_display(v);return 1; } /* fx-gtad3d round 2 */
extern DWORD W32API w32_gdi_gamma_presenter(BOOL);
/* q3gl16: USER's real tuple (w32/display_lease.h), written whole as
 * user32 display.c does (*out = w->lease, 8 words with the surface format
 * of fx-hlplay-soft round 4). The old 7-word fake hid a stack overflow in
 * opengl32's private copy of the struct. */
#include <w32/display_lease.h>
static unsigned lease_x555; /* the desktop leased a x1r5g5b5 16-bit mode */
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window==7);
    *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),
        bpp==32?CIUKI_PRESENT_XRGB8888:bpp==16?(lease_x555?CIUKI_PRESENT_XRGB1555:CIUKI_PRESENT_RGB565):CIUKI_PRESENT_INDEX8};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window==7); }
static unsigned cpu_frames; static uint16_t cpu_frame_pixel; /* q3gl16: CPU-provider FRAME */
/* fx-d3dsav round 2: the kernel's s3savage lease_gamma takes the ramp of a
 * 32 bpp lease into the CLUT and refuses 16 bpp (SR1B = 10h upstream). */
static unsigned gamma_hardware; static uint16_t gamma_last[768];
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) {
    glcost_display();
    if(a->action==W32_DISPLAY_FRAME && p) { cpu_frames++; memcpy(&cpu_frame_pixel,p,2); }
    if(a->action==W32_DISPLAY_GAMMA && a->first==W32_DISPLAY_GAMMA_HARDWARE) {
        if(display_bpp!=32) { a->error=95;a->result=0;return 0; }
        gamma_hardware++;memcpy(gamma_last,p,sizeof(gamma_last));
    }
    a->result=1;return 0;
}
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    (void)s; assert((a->format==32 || a->format==16) && (a->levels==16 || a->levels==24));
    /* q3gl16: savage3d_owner.c mesa_open refuses RGB565 with D24 (Mesa's
     * 16 bpp Savage screen is Z16 only, savage_xmesa.c savageInitScreen). */
    if(a->format==16 && a->levels==24) return -EOPNOTSUPP;
    struct mesa_drm_config c=layout();
    c.depth_bits=a->levels;c.depth_pitch=a->levels==16?1280:2560;
    /* fx-hlplay-gl round 2: an RGB565 drawable (16 bpp mode), mesa_savage_test rgb565_frame's layout. */
    if(a->format==16) { c.color_bits=16;c.color_pitch=1280; }
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=1,.chipset=7,.generation=model.generation,
        .width=640,.height=480,.color_bits=c.color_bits,.depth_bits=c.depth_bits,.heap_first=c.heap_first,.heap_bytes=c.heap_bytes,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.aperture_pitch=8192};
    if(model.layout_change) i->texture_bytes-=65536;
    /* fx-d3dsav round 6: a read-only layout QUERY (WineD3D's capability
     * context, opengl32 gl_caps_*) opens no client: the kernel's open
     * answers it with no private device (drm.c drm_dispatch). */
    if(a->kind==CIUKI_DRM_QUERY) { *p=NULL; return 0; }
    model.open_format=a->format;model.open_levels=a->levels;
    struct mesa_drm_host h={&model.gpu,allocate,deallocate,submit,async_tail,async_wait,submit_more,NULL,NULL};
    model.gpu.drm=mesa_drm_create(&h,&c); assert(model.gpu.drm && !mesa_drm_start(model.gpu.drm));
    model.opens++; *p=&model.gpu;return 0;
}
static int close_device(void *p) { struct mock *m=p;mesa_drm_destroy(m->drm);m->drm=0;model.closes++;return 0; }
/* fx-chromefin part 16: the event count travels in sequence_lo (savage_wire.c). */
static void note_event(const struct ciuki_w32_render3d_args *a,int e) {
    if(e) return;
    if(a->resource==DRM_SAVAGE_BCI_EVENT_EMIT) model.last_emit=a->sequence_lo;
    if(a->resource==DRM_SAVAGE_BCI_EVENT_WAIT) { model.last_wait=a->sequence_lo; model.event_waits++; }
}
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    if(a->resource==DRM_SAVAGE_BCI_EVENT_EMIT) model.events++;
    if(a->resource==DRM_SAVAGE_BCI_EVENT_WAIT) model.waits++;
    uint64_t start=cpu_ns();
    struct mock *m=p;int e=mesa_drm_wire_control(m->drm,a->resource,a->format,data,bytes,&a->sequence_lo);
    model.inline_controls++;
    note_event(a,e);
    control_cpu_ns+=cpu_ns()-start;return e;
}
/* fx-q3cpu round 3: CONTROL_REF, as savage3d_owner.c mesa_control_ref with
 * the transport's copy_from_user (one address space here, so an address is
 * the pointer itself; only a 32-bit build sends this record). */
static int host_user_read(void *ctx,void *dst,uint32_t address,uint32_t bytes) {
    (void)ctx; if(bytes) memcpy(dst,(const void *)(uintptr_t)address,bytes); return 0;
}
static int ref_read(void *ctx,void *dst,uintptr_t address,uint32_t bytes) {
    const struct drm_user_copy *u=ctx; return address>UINT32_MAX ? -14 : u->read(u->ctx,dst,(uint32_t)address,bytes);
}
static int command_ref(void *p,struct ciuki_w32_render3d_args *a,const struct drm_control_ref *r) {
    if(a->resource==DRM_SAVAGE_BCI_EVENT_EMIT) model.events++;
    if(a->resource==DRM_SAVAGE_BCI_EVENT_WAIT) model.waits++;
    uint64_t start=cpu_ns();
    struct mock *m=p;
    int e=mesa_drm_wire_control_ref(m->drm,a->resource,a->format,a->bytes ? &r->ref : NULL,ref_read,(void *)r->user,&a->sequence_lo);
    note_event(a,e);
    model.ref_controls++;
    control_cpu_ns+=cpu_ns()-start;return e;
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    assert(region==CIUKI_DRM_TEXTURE && write); /* Captured Q3 frames never use CPU spans. */
    struct mesa_drm_config c=layout(); assert(at<=c.texture_bytes && bytes<=c.texture_bytes-at);
    assert(!async_wait(p,async_tail(p)));
    memcpy(model.texture+at,data,bytes); model.uploads++;model.uploaded+=bytes;return 0;
}
static int present(void *p,const struct fb_device *fb) { assert(fb->generation==model.generation);assert(!async_wait(p,async_tail(p)));model.presents++;return 0; }
static int present_window(void *p,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    assert(fb->generation==model.generation && w && w->count==1 && w->x==100 && w->y==50);
    assert(!async_wait(p,async_tail(p))); window_presents++; window_plane=plane; return 0;
}
void gl_test_pause_ms(unsigned ms) { model.pauses++; mesa_clock_ms+=ms; }
static int presenter_dispatch(void *s,uint32_t pid,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes,const struct fb_device *fb) {
    if(a->kind==CIUKI_DRM_AGES) return drm_ages(s,pid,a,data);
    return drm_dispatch_lease(s,pid,a,data,bytes,fb);
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    open_sequence_note(a); /* fx-i740 round 6 */
    { int f=caps_extent_fault(a); if(f) return f; } /* fx-gtad3d round 2 */
    glfast_exchange(a);
    glcost_exchange(a);
    if(glfast_fail_read && a->kind==CIUKI_DRM_READ) return -5;
    /* fx-d3d89 round 4: the screen at the model's display depth (drm.c refuses another drawable depth at OPEN). */
    struct fb_device fb={.width=640,.height=480,.bpp=(uint8_t)display_bpp,.generation=model.generation};
    /* fx-q3native: img55 trial log, the game's DRM_OPEN during the lease's
     * 2D activation answered EBUSY (w32_render3d_call native prepare). */
    if(a->kind==CIUKI_DRM_OPEN && model.open_busy) { model.open_busy--; return -16; }
    if(a->kind!=CIUKI_DRM_OPEN && model.eagain) { model.eagain--; return -11; }   /* fx-r300 c23 */
    int lease=!model.no_lease && a->token==model.token && a->generation==model.generation;
    /* fx-glwindow: the drawable authorises the windowed client (display_drawable.c). */
    if(window_mode) {
        assert(!lease || a->token!=21);
        lease=a->token==21 && a->generation==model.generation;
        if(a->kind==CIUKI_DRM_PRESENT || a->kind==CIUKI_DRM_PRESENT_PLANE) return -13;
        /* fx-d3dsav round 5: display_drawable_drm_control refuses the OPEN
         * when the family's DRM driver has no present_window (drm.c). */
        if(a->kind==CIUKI_DRM_OPEN && lease && drm_window_open_refused(model.service)) { window_refusals++; return -95; }
        if(a->kind==CIUKI_DRM_PRESENT_WINDOW) {
            struct fb_device screen={.width=1024,.height=768,.bpp=(uint8_t)display_bpp,.generation=model.generation};
            struct render3d_window w={.x=100,.y=50,.count=1,.box={{100,50,740,530}}};
            return lease ? drm_present_window(model.service,10,a,&screen,&w) : -13;
        }
    }
    /* fx-q3cpu round 3: the transport's direct_control wraps the caller's
     * record with its copy_from_user. */
    struct drm_user_copy user={0,host_user_read,NULL};
    struct drm_control_ref ref={.user=&user,.record_bytes=a->kind==CIUKI_DRM_CONTROL_REF ? a->bytes : 0};
    if(a->kind==CIUKI_DRM_CONTROL_REF) {
        if(a->bytes) { assert(a->bytes==sizeof(ref.ref)); memcpy(&ref.ref,data,sizeof(ref.ref)); }
        data=&ref;
    }
    /* fx-chromefin part 16: an AGES outside a composed lease goes to drm_ages
     * itself, as core/render3d_transport.c direct_ages (drm_dispatch has no
     * AGES and answers EINVAL). */
    int e=presenter_live && a->kind!=CIUKI_DRM_QUERY ?
        mesa_presenter_control(model.service,a,data,presenter_dispatch) :
        a->kind==CIUKI_DRM_AGES ? (a->bytes!=sizeof(struct ciuki_drm_ages) ? -EINVAL : drm_ages(model.service,10,a,data)) :
        drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
    if(resume_after_emit && e==-11 &&
       (a->kind==CIUKI_DRM_CONTROL || a->kind==CIUKI_DRM_CONTROL_REF) && a->resource==DRM_SAVAGE_BCI_EVENT_EMIT) {
        resume_after_emit=0;
        mesa_presenter_compose(0); /* deterministic: EMIT refused, its WAIT has not run */
    }
    if(close_blocked && a->kind==CIUKI_DRM_CLOSE && (e==-11 || e==-16)) {
        assert(model.service->drm); /* the authenticated owner is still live */
        close_blocked=0; close_refusals++;
        mesa_presenter_close_refused(e);
    }
    if(!e && a->kind==CIUKI_DRM_OPEN) q3vid_after_open();
    return e;
}
static void triangle(void) {
    w32_glBegin(GL_TRIANGLES); w32_glColor4f(1,.5f,.25f,.5f);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);w32_glVertex3f(-.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);w32_glVertex3f(.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);w32_glVertex3f(-.5f,.5f,0);
    w32_glEnd();
}
/* fx-q3mesa2: Quake III's 2D path as tr_backend.c/tr_shade.c/tr_image.c issue
 * it. RB_SetGL2D, R_CreateImage (upload, filters, clamp, unbind), then
 * RB_StageIteratorGeneric with locked arrays and glDrawElements. */
static struct { unsigned draws,empty,alpha_zero,verbose,cva; uint32_t descr,ctrl,addr,blend,local; } q3;
static void q3_draw(struct mock *m,uint32_t header,const uint32_t *v,unsigned count,unsigned stride) {
    (void)header;(void)v;(void)count;(void)stride;
    q3.draws++;
    q3.descr=m->state[0x27];q3.ctrl=m->state[0x20];q3.addr=m->state[0x22];q3.blend=m->state[0x24];q3.local=m->state[0x1e];
    if(q3.verbose) printf("  draw header=%08x count=%u stride=%u local=%08x texctrl0=%08x addr0=%08x blend0=%08x descr=%08x zctrl=%08x dest=%08x draw0=%08x draw1=%08x x=%08x y=%08x z=%08x\n",
        header,count,stride,m->state[0x1e],m->state[0x20],m->state[0x22],m->state[0x24],m->state[0x27],m->state[0x32],m->state[0x34],m->state[0x35],m->state[0x36],v[0],v[1],v[2]);
    if(!(q3.descr&(1u<<25))) return;
    struct mesa_drm_config c=layout();
    uint32_t at=(q3.addr&~7u)-c.texture; unsigned bytes=0,zero_alpha=1,any=0;
    unsigned w=1u<<(q3.descr&15),h=1u<<((q3.descr>>4)&15),fmt=(q3.descr>>8)&15;
    bytes=w*h*(fmt==3?4:fmt>=12?1:2);
    for(unsigned i=0;i<bytes;i++) if(model.texture[at+i]) { any=1; break; }
    if(fmt==3) for(unsigned i=3;i<bytes;i+=4) if(model.texture[at+i]) { zero_alpha=0; break; }
    if(!any) q3.empty++;
    if(fmt==3 && zero_alpha) q3.alpha_zero++;
}
static GLuint q3_image(unsigned w,unsigned h,int internal,int mip,uint32_t pixel) {
    GLuint id;w32_glGenTextures(1,&id);w32_glBindTexture(GL_TEXTURE_2D,id);
    uint32_t *data=malloc(w*h*4);assert(data);
    for(unsigned level=0;;level++) {
        for(unsigned i=0;i<w*h;i++) data[i]=pixel;
        w32_glTexImage2D(GL_TEXTURE_2D,level,internal,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,data);
        if(!mip || (w==1 && h==1)) break;
        w=w>1?w/2:1;h=h>1?h/2:1;
    }
    free(data);
    assert(w32_glGetError()==GL_NO_ERROR);
    w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,mip?GL_LINEAR_MIPMAP_NEAREST:GL_LINEAR);
    w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,mip?GL_REPEAT:GL_CLAMP);
    w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,mip?GL_REPEAT:GL_CLAMP);
    w32_glBindTexture(GL_TEXTURE_2D,0);
    return id;
}
static void q3_stretch(GLuint image,float x,float y,float w,float h,float s1,float t1,float s2,float t2) {
    static float xyz[4][4],st[4][2];static unsigned char colors[4][4];
    static const unsigned indexes[6]={3,0,2,2,0,1};
    float px[4]={x,x+w,x+w,x},py[4]={y,y,y+h,y+h},ps[4]={s1,s2,s2,s1},pt[4]={t1,t1,t2,t2};
    for(unsigned i=0;i<4;i++) {
        xyz[i][0]=px[i];xyz[i][1]=py[i];xyz[i][2]=0;st[i][0]=ps[i];st[i][1]=pt[i];
        memset(colors[i],255,4);
    }
    w32_glEnableClientState(GL_COLOR_ARRAY);w32_glColorPointer(4,GL_UNSIGNED_BYTE,0,colors);
    w32_glEnableClientState(GL_TEXTURE_COORD_ARRAY);w32_glTexCoordPointer(2,GL_FLOAT,0,st);
    w32_glVertexPointer(3,GL_FLOAT,16,xyz);
    if(q3.cva) w32_glLockArraysEXT(0,4);
    w32_glBindTexture(GL_TEXTURE_2D,image);
    w32_glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_INT,indexes);
    if(q3.cva) w32_glUnlockArraysEXT();
}
static void q3_2d(void) {
    model.gpu.on_draw=q3_draw;model.gpu.delta_draws=0;
    GLint max_size=0;w32_glGetIntegerv(GL_MAX_TEXTURE_SIZE,&max_size);
    q3.cva=strstr((const char *)w32_glGetString(GL_EXTENSIONS),"GL_EXT_compiled_vertex_array")!=0;
    printf("Q3 limits: max_texture=%d compiled_vertex_array=%u\n",max_size,q3.cva);
    /* GL_SetDefaultState */
    w32_glActiveTextureARB(GL_TEXTURE1_ARB);w32_glDisable(GL_TEXTURE_2D);
    w32_glActiveTextureARB(GL_TEXTURE0_ARB);w32_glEnable(GL_TEXTURE_2D);
    w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    w32_glClearDepth(1.0f);w32_glCullFace(GL_FRONT);w32_glColor4f(1,1,1,1);
    w32_glShadeModel(GL_SMOOTH);w32_glDepthFunc(GL_LEQUAL);
    w32_glEnableClientState(GL_VERTEX_ARRAY);
    w32_glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);w32_glDepthMask(GL_TRUE);
    w32_glDisable(GL_DEPTH_TEST);w32_glEnable(GL_SCISSOR_TEST);w32_glDisable(GL_CULL_FACE);w32_glDisable(GL_BLEND);
    GLuint levelshot=q3_image(256,256,GL_RGB8,0,0xff806040u),levelshot3=q3_image(512,512,3,0,0xff806040u);
    GLuint font=q3_image(256,256,GL_RGBA8,0,0x80ffffffu),font4=q3_image(256,256,4,0,0x80ffffffu);
    GLuint world=q3_image(128,128,GL_RGB8,1,0xff204060u),huge=q3_image(max_size,max_size,GL_RGB8,0,0xff806040u);
    GLuint odd=q3_image(512,256,GL_RGB8,0,0xff806040u),tiny=q3_image(8,8,GL_RGBA8,0,0xffffffffu);
    assert(w32_glGetError()==GL_NO_ERROR);
    struct cm_cost before;cm_get_cost(gl_mesa_context(gl_current()),&before);
    unsigned triangles=model.gpu.triangles,expected=0;
    for(unsigned frame=0;frame<3;frame++) {
        /* RB_SetGL2D */
        w32_glViewport(0,0,640,480);w32_glScissor(0,0,640,480);
        w32_glMatrixMode(GL_PROJECTION);w32_glLoadIdentity();w32_glOrtho(0,640,480,0,0,1);
        w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
        w32_glEnable(GL_BLEND);w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
        w32_glDepthMask(GL_FALSE);w32_glDisable(GL_DEPTH_TEST);
        w32_glDisable(GL_CULL_FACE);w32_glDisable(GL_CLIP_PLANE0);
        q3.verbose=!frame && getenv("Q3_VERBOSE");
        if(q3.verbose) puts(" levelshot RGB8 256:");
        q3_stretch(levelshot,0,0,640,480,0,0,1,1);expected+=2;
        if(q3.verbose) puts(" levelshot internal=3 512:");
        q3_stretch(levelshot3,0,0,640,480,0,0,1,1);expected+=2;
        if(q3.verbose) puts(" detail mip repeat:");
        q3_stretch(world,0,0,640,480,0,0,2.5f,2);expected+=2;
        if(q3.verbose) puts(" 1024 RGB:");
        q3_stretch(huge,0,0,640,480,0,0,1,1);expected+=2;
        if(q3.verbose) puts(" 512x256 RGB:");
        q3_stretch(odd,0,0,640,480,0,0,1,1);expected+=2;
        if(q3.verbose) puts(" 8x8:");
        q3_stretch(tiny,300,200,32,32,0,0,1,1);expected+=2;
        if(q3.verbose) puts(" font:");
        for(unsigned i=0;i<20;i++) { q3_stretch(i&1?font4:font,16+i*16,64,16,16,i/16.f,.25f,(i+1)/16.f,.3125f);expected+=2; }
        assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
    }
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
    printf("Q3 2D: draws=%u triangles=%u expected=%u empty_textures=%u zero_alpha=%u fallback=%x spans=%llu rejected=%u submissions=%llu\n",
        q3.draws,model.gpu.triangles-triangles,expected,q3.empty,q3.alpha_zero,cost.fallback_mask,
        (unsigned long long)(cost.software_spans-before.software_spans),model.gpu.rejected,(unsigned long long)(cost.submissions-before.submissions));
    assert(model.gpu.triangles-triangles==expected && !q3.empty && !q3.alpha_zero && !cost.error && !cost.fallback_mask &&
        cost.software_spans==before.software_spans && !model.gpu.rejected);
    /* Three frames: uploads on the first, then draws + swap + swap event. */
    assert(cost.submissions-before.submissions<=20 && !model.gpu.delta_draws);
    GLuint all[]={levelshot,levelshot3,font,font4,world,huge,odd,tiny};
    w32_glDeleteTextures(8,all);
    model.gpu.on_draw=0;
}
/* fx-q3mesa2: Quake III's in-game states (tr_backend.c RB_BeginDrawingView,
 * tr_shade.c RB_StageIteratorLightmappedMultitexture / Generic /
 * DrawMultitextured / ProjectDlightTexture / RB_FogPass, tr_sky.c, marks
 * with polygon offset, weapon depth range, alpha-tested and additive
 * stages, both cull faces, portal clip plane). Owner gate: every state
 * runs in hardware, zero software spans, zero rejected submissions. */
static unsigned q3_fallback_check(const char *name) {
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
    if(cost.fallback_mask || cost.error) printf("Q3 state \"%s\": fallback_mask=%x error=%d\n",name,cost.fallback_mask,cost.error);
    assert(w32_glGetError()==GL_NO_ERROR);
    return cost.fallback_mask || cost.error;
}
static float q3_xyz[64][4],q3_st0[64][2],q3_st1[64][2];static unsigned char q3_colors[64][4];
static unsigned q3_surface(float z,float size,unsigned quads) {
    static unsigned indexes[96];unsigned n=0;
    for(unsigned q=0;q<quads;q++) {
        float x=-size+q*size*.5f,y=-size*.5f;
        float px[4]={x,x+size,x+size,x},py[4]={y,y,y+size,y+size};
        for(unsigned i=0;i<4;i++) {
            unsigned v=q*4+i;
            q3_xyz[v][0]=px[i];q3_xyz[v][1]=py[i];q3_xyz[v][2]=z-q*4.f;
            q3_st0[v][0]=px[i]/64;q3_st0[v][1]=py[i]/64;q3_st1[v][0]=(i==1||i==2)?.9f:.1f;q3_st1[v][1]=i>1?.9f:.1f;
            q3_colors[v][0]=200;q3_colors[v][1]=180;q3_colors[v][2]=160;q3_colors[v][3]=128;
        }
        unsigned base=q*4;unsigned order[6]={3,0,2,2,0,1};
        for(unsigned i=0;i<6;i++) indexes[n++]=base+order[i];
    }
    if(q3.cva) w32_glLockArraysEXT(0,quads*4);
    w32_glDrawElements(GL_TRIANGLES,n,GL_UNSIGNED_INT,indexes);
    if(q3.cva) w32_glUnlockArraysEXT();
    return quads*2;
}
static void q3_select(unsigned unit) { w32_glActiveTextureARB(GL_TEXTURE0_ARB+unit);w32_glClientActiveTextureARB(GL_TEXTURE0_ARB+unit); }
static unsigned q3_depth_clears;
static void q3_clear(struct mock *m,const uint32_t *p,uint32_t mask) {
    (void)m;
    assert(p[0]==layout().depth && p[2]==0 && mask==0x00ffffffu);
    assert(p[3]==0 && p[4]==0x01e00280u);
    q3_depth_clears++;
}
static void q3_world(void) {
    GLuint wall=q3_image(256,256,3,1,0xff8090a0u),lightmap=q3_image(128,128,GL_RGB,0,0xff404040u);
    GLuint glow=q3_image(64,64,4,1,0x80ffc080u),fog=q3_image(256,32,4,0,0x40ffffffu),dlight=q3_image(128,128,3,0,0xff303030u);
    GLuint sky=q3_image(256,256,3,0,0xff6080c0u),hud=q3_image(64,64,4,0,0xc0ffffffu),console=q3_image(256,256,4,0,0xa0202020u);
    GLuint luminance=q3_image(64,64,GL_RGB5,1,0xff808080u),rgba4=q3_image(64,64,GL_RGBA4,1,0x80808080u);
    static const float projection[16]={1.f,0,0,0, 0,1.3333f,0,0, 0,0,-1.002f,-1, 0,0,-8.008f,0};
    struct cm_cost before;cm_get_cost(gl_mesa_context(gl_current()),&before);
    unsigned failures=0,triangles=0,rejected=model.gpu.rejected,presents=model.presents;
    struct cm_cost previous=before;
    unsigned gpu=model.gpu.submits,words=model.gpu.words,events=model.events,waits=model.waits;
    unsigned long long first_submissions=0;
    model.gpu.on_clear=q3_clear;q3_depth_clears=0;
    for(unsigned frame=0;frame<4;frame++) {
        /* RE_BeginFrame / RB_DrawBuffer */
        w32_glDrawBuffer(GL_BACK);w32_glDisable(GL_STENCIL_TEST);
        /* RB_BeginDrawingView */
        w32_glMatrixMode(GL_PROJECTION);w32_glLoadMatrixf(projection);w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
        w32_glViewport(0,0,640,480);w32_glScissor(0,0,640,480);
        w32_glDepthMask(GL_TRUE);w32_glEnable(GL_DEPTH_TEST);w32_glDepthFunc(GL_LEQUAL);w32_glDisable(GL_BLEND);w32_glDisable(GL_ALPHA_TEST);
        w32_glClear(GL_DEPTH_BUFFER_BIT);
        w32_glDisable(GL_CLIP_PLANE0);w32_glEnable(GL_CULL_FACE);w32_glCullFace(GL_FRONT);
        w32_glDisable(GL_POLYGON_OFFSET_FILL);w32_glPolygonOffset(-1,-2);w32_glColorMask(1,1,1,1);
        failures+=q3_fallback_check("begin view, depth-only clear");
        /* sky: depth range 1..1, immediate-mode strips, then clouds */
        w32_glDepthRange(1,1);w32_glDisable(GL_CULL_FACE);w32_glDepthMask(GL_FALSE);
        w32_glColor3f(1,1,1);w32_glBindTexture(GL_TEXTURE_2D,sky);
        w32_glPushMatrix();w32_glTranslatef(0,0,0);
        w32_glBegin(GL_TRIANGLE_STRIP);
        for(unsigned i=0;i<6;i++) { w32_glTexCoord2f(i*.2f,i&1);w32_glVertex3f(-300+i*120.f,i&1?200.f:-200.f,-100); }
        w32_glEnd();w32_glPopMatrix();triangles+=4;
        w32_glDepthRange(0,1);w32_glEnable(GL_CULL_FACE);w32_glDepthMask(GL_TRUE);
        failures+=q3_fallback_check("sky box (depth range 1..1, triangle strip)");
        /* lightmapped multitexture world */
        w32_glVertexPointer(3,GL_FLOAT,16,q3_xyz);
        w32_glEnableClientState(GL_COLOR_ARRAY);w32_glColorPointer(4,GL_UNSIGNED_BYTE,0,q3_colors);
        q3_select(0);w32_glEnableClientState(GL_TEXTURE_COORD_ARRAY);w32_glBindTexture(GL_TEXTURE_2D,wall);w32_glTexCoordPointer(2,GL_FLOAT,0,q3_st0);
        static const int env[]={GL_MODULATE,GL_ADD,GL_DECAL,GL_REPLACE};
        static const char *const env_name[]={"multitexture lightmap MODULATE","multitexture ADD","multitexture DECAL","multitexture REPLACE (r_lightmap)"};
        for(unsigned e=0;e<4;e++) {
            q3_select(1);w32_glEnable(GL_TEXTURE_2D);w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,env[e]);
            w32_glEnableClientState(GL_TEXTURE_COORD_ARRAY);w32_glBindTexture(GL_TEXTURE_2D,lightmap);w32_glTexCoordPointer(2,GL_FLOAT,0,q3_st1);
            triangles+=q3_surface(-60-e*10.f,400,4); /* crosses every frustum plane: tnl clipping */
            w32_glDisable(GL_TEXTURE_2D);w32_glDisableClientState(GL_TEXTURE_COORD_ARRAY);q3_select(0);
            failures+=q3_fallback_check(env_name[e]);
        }
        /* generic stages: blend pairs, alpha tests, depth func equal, cull modes */
        static const struct { const char *name;int src,dst,alpha,ref_half,equal,mask,cull,offset,texture; } stage[]={
            {"opaque single texture",0,0,0,0,0,1,GL_FRONT,0,0},
            {"filter DST_COLOR/ZERO lightmap pass, depth EQUAL",GL_DST_COLOR,GL_ZERO,0,0,1,0,GL_FRONT,0,1},
            {"additive ONE/ONE",GL_ONE,GL_ONE,0,0,0,0,GL_FRONT,0,2},
            {"blend SRC_ALPHA/ONE_MINUS_SRC_ALPHA",GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,0,0,0,0,0,0,2},
            {"ZERO/SRC_COLOR",GL_ZERO,GL_SRC_COLOR,0,0,0,0,GL_BACK,0,1},
            {"DST_COLOR/SRC_COLOR detail",GL_DST_COLOR,GL_SRC_COLOR,0,0,0,0,GL_FRONT,0,8},
            {"ONE/ONE_MINUS_SRC_COLOR",GL_ONE,GL_ONE_MINUS_SRC_COLOR,0,0,0,0,GL_FRONT,0,2},
            {"SRC_ALPHA/ONE",GL_SRC_ALPHA,GL_ONE,0,0,0,0,GL_FRONT,0,2},
            {"ZERO/ONE_MINUS_SRC_COLOR",GL_ZERO,GL_ONE_MINUS_SRC_COLOR,0,0,0,0,GL_FRONT,0,2},
            {"ONE_MINUS_DST_COLOR/ONE",GL_ONE_MINUS_DST_COLOR,GL_ONE,0,0,0,0,GL_FRONT,0,2},
            {"DST_COLOR/ONE dlight, depth EQUAL",GL_DST_COLOR,GL_ONE,0,0,1,0,GL_FRONT,0,4},
            {"alpha test GT0",0,0,GL_GREATER,0,0,1,0,0,2},
            {"alpha test LT128",0,0,GL_LESS,1,0,1,0,0,2},
            {"alpha test GE128, blended",GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_GEQUAL,1,0,1,GL_FRONT,0,2},
            {"mark with polygon offset",GL_ZERO,GL_ONE_MINUS_SRC_COLOR,0,0,0,0,GL_FRONT,1,2},
            {"fog pass, depth EQUAL",GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,0,0,1,0,GL_FRONT,0,3},
            {"RGB5 texture",0,0,0,0,0,1,GL_FRONT,0,9},
            {"RGBA4 texture blended",GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,0,0,0,0,GL_FRONT,0,10}};
        GLuint images[]={wall,lightmap,glow,fog,dlight,sky,hud,console,wall,luminance,rgba4};
        for(unsigned i=0;i<sizeof(stage)/sizeof(stage[0]);i++) {
            if(stage[i].cull) { w32_glEnable(GL_CULL_FACE);w32_glCullFace(stage[i].cull); } else w32_glDisable(GL_CULL_FACE);
            if(stage[i].src) { w32_glEnable(GL_BLEND);w32_glBlendFunc(stage[i].src,stage[i].dst); } else w32_glDisable(GL_BLEND);
            if(stage[i].alpha) { w32_glEnable(GL_ALPHA_TEST);w32_glAlphaFunc(stage[i].alpha,stage[i].ref_half?.5f:0); } else w32_glDisable(GL_ALPHA_TEST);
            w32_glDepthFunc(stage[i].equal?GL_EQUAL:GL_LEQUAL);w32_glDepthMask(stage[i].mask?GL_TRUE:GL_FALSE);
            if(stage[i].offset) w32_glEnable(GL_POLYGON_OFFSET_FILL); else w32_glDisable(GL_POLYGON_OFFSET_FILL);
            w32_glBindTexture(GL_TEXTURE_2D,images[stage[i].texture]);
            triangles+=q3_surface(-40-i*3.f,20+i,2);
            failures+=q3_fallback_check(stage[i].name);
        }
        w32_glDisable(GL_POLYGON_OFFSET_FILL);w32_glDisable(GL_ALPHA_TEST);w32_glDisable(GL_BLEND);w32_glDepthFunc(GL_LEQUAL);w32_glDepthMask(GL_TRUE);
        /* portal clip plane and an entity with its own modelview */
        static const double plane[4]={0,0,-1,-10};
        w32_glEnable(GL_CLIP_PLANE0);w32_glClipPlane(GL_CLIP_PLANE0,plane);
        w32_glBindTexture(GL_TEXTURE_2D,wall);triangles+=q3_surface(-30,30,2);
        w32_glDisable(GL_CLIP_PLANE0);
        failures+=q3_fallback_check("portal user clip plane");
        static const float entity[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 5,-3,-20,1};
        w32_glLoadMatrixf(entity);w32_glDepthRange(0,.3);
        triangles+=q3_surface(-5,6,2);
        w32_glDepthRange(0,1);w32_glLoadIdentity();
        failures+=q3_fallback_check("weapon model (depth range 0..0.3, entity matrix)");
        /* HUD and console: RB_SetGL2D */
        w32_glViewport(0,0,640,480);w32_glScissor(0,0,640,480);
        w32_glMatrixMode(GL_PROJECTION);w32_glLoadIdentity();w32_glOrtho(0,640,480,0,0,1);
        w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
        w32_glEnable(GL_BLEND);w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
        w32_glDepthMask(GL_FALSE);w32_glDisable(GL_DEPTH_TEST);w32_glDisable(GL_CULL_FACE);w32_glDisable(GL_CLIP_PLANE0);
        q3_stretch(console,0,0,640,240,0,0,1,1);triangles+=2;
        for(unsigned i=0;i<12;i++) { q3_stretch(hud,8+i*40,440,32,32,0,0,1,1);triangles+=2; }
        failures+=q3_fallback_check("HUD and console 2D");
        assert(w32_gl_swap(model.dc));
        failures+=q3_fallback_check("swap");
        assert(q3_depth_clears==frame+1);
        struct cm_cost current;cm_get_cost(gl_mesa_context(gl_current()),&current);
        unsigned jobs=model.gpu.submits-gpu;
        printf("Q3 frame cost: frame=%u gpu_submissions=%u words=%u command_submissions=%llu vertex_bytes=%llu event_ioctls=%u wait_ioctls=%u redundant_gpu_fences=0\n",
            frame,jobs,model.gpu.words-words,(unsigned long long)(current.submissions-previous.submissions),
            (unsigned long long)(current.vertex_bytes-previous.vertex_bytes),model.events-events,model.waits-waits);
        assert(jobs==current.submissions-previous.submissions);
        if(frame)assert(current.vertex_bytes-previous.vertex_bytes<65536);
        gpu=model.gpu.submits;words=model.gpu.words;events=model.events;waits=model.waits;previous=current;
        if(!frame) { struct cm_cost c;cm_get_cost(gl_mesa_context(gl_current()),&c);first_submissions=c.submissions-before.submissions; }
    }
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
    unsigned long long steady=(cost.submissions-before.submissions-first_submissions)/3;
    printf("Q3 world: frames=4 draws=%llu fallback=%x software_spans=%llu rejected=%u submissions_first_frame=%llu submissions_per_steady_frame=%llu state_failures=%u\n",
        (unsigned long long)(cost.draws-before.draws),cost.fallback_mask,(unsigned long long)(cost.software_spans-before.software_spans),
        model.gpu.rejected-rejected,first_submissions,steady,failures);
    (void)triangles;
    assert(!failures && !cost.error && !cost.fallback_mask && cost.software_spans==before.software_spans &&
        model.gpu.rejected==rejected && model.presents==presents+4 && cost.draws>before.draws);
    /* Mesa's own batching: a steady frame is a handful of command buffers
     * (scissor changes, the swap and its event), never one per surface. */
    assert(steady<=8 && !model.gpu.delta_draws);
    GLuint all[]={wall,lightmap,glow,fog,dlight,sky,hud,console,luminance,rgba4};
    w32_glDeleteTextures(10,all);
    model.gpu.on_clear=0;
    w32_glDisableClientState(GL_COLOR_ARRAY);w32_glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    w32_glEnable(GL_DEPTH_TEST);w32_glDepthMask(GL_TRUE);w32_glMatrixMode(GL_PROJECTION);w32_glLoadIdentity();w32_glMatrixMode(GL_MODELVIEW);
}
#include "mesa_q3perf.inc"
#include "mesa_hlgl.inc" /* fx-hlplay-gl */
#include "mesa_hldecal.inc" /* fx-hldecal */
#include "mesa_q3gl16.inc" /* q3gl16 */
#include "mesa_q3vid.inc" /* q3vid */
#include "mesa_glfast.inc" /* fx-glfast */
#include "mesa_glcost.inc" /* fx-glcost */
static void q3vid_after_open(void) { if(q3vid_revoke_after_open) { q3vid_revoke_after_open=0; q3vid_revoke(); } }
#include "mesa_wgl_d3dtests.inc"
int main(int argc,char **argv) {
    (void)argv;
    setbuf(stdout,NULL);
    model.token=11;model.generation=12;model.qualified=1;
    int softpipe=argc>1 && !strcmp(argv[1],"--extensions-softpipe");
    if(softpipe) { model.qualified=0;model.no_lease=1; }
    const struct drm_driver driver={.id = 1, .open = open_device, .close = close_device, .control = command,
        .transfer = transfer, .present = present, .present_window = present_window, .control_ref = command_ref};
    const struct render3d_backend backend={.drm=&driver,.qualified=qualified};
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->admission=true;model.service->generation=12;
    model.service->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    model.texture=calloc(1,layout().texture_bytes);assert(model.texture);
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    if(softpipe) {
        assert(gl_current()->mesa_private && !model.opens && d3dtests_module);
        d3dtests_extensions(1);
        assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
        gl_mesa_shutdown();
        assert(DeleteDC(model.dc));test_reset();free(model.texture);free(model.service);
        return 0;
    }
    open_sequence_first("Savage", "QO"); /* fx-i740 round 6 */
    assert(gl_current()->mesa_private && model.opens==1);
    d3dtests_extensions(0);
    /* fx-cxwglswap: this integration head has no kernel vblank callback.
     * Procedure lookup and both WGL strings must reflect that absence. */
    const char *(W32API *wgl_ext)(void)=wglGetProcAddress("wglGetExtensionsStringEXT");
    const char *(W32API *wgl_arb)(HDC)=wglGetProcAddress("wglGetExtensionsStringARB");
    assert(wgl_ext && wgl_arb && !strstr(wgl_ext(),"WGL_EXT_swap_control"));
    assert(!strcmp(wgl_ext(),wgl_arb(model.dc)));
    assert(!wglGetProcAddress("wglSwapIntervalEXT") && !wglGetProcAddress("wglGetSwapIntervalEXT"));

    uint16_t gamma[768];
    /* fx-d3dsav round 2: the Savage family takes a 32 bpp lease's device ramp
     * in hardware: the bind sent the current ramp and registered the context
     * as GDI's device-ramp presenter; a new ramp reaches the CLUT with the
     * next swap. A 16 bpp lease is refused and device gamma stays blocked,
     * whatever another software presenter claims. */
    if(display_bpp==32) {
        assert(gamma_hardware==1 && GetDeviceGammaRamp(model.dc,gamma));
        for(unsigned i=0;i<768;i++) gamma[i]=(uint16_t)((i&255)*200u);
        assert(SetDeviceGammaRamp(model.dc,gamma));
    } else {
        w32_gdi_gamma_presenter(TRUE);
        assert(!gamma_hardware && !GetDeviceGammaRamp(model.dc,gamma));w32_gdi_gamma_presenter(FALSE);
    }
    GLint viewport[4]={0};w32_glGetIntegerv(GL_VIEWPORT,viewport);assert(viewport[2]==640 && viewport[3]==480);
    GLint alpha=-1,stencil=-1;w32_glGetIntegerv(GL_ALPHA_BITS,&alpha);w32_glGetIntegerv(GL_STENCIL_BITS,&stencil);
    assert(alpha==0 && stencil==8);
    printf("Mesa vendor=%s renderer=%s\n",w32_glGetString(GL_VENDOR),w32_glGetString(GL_RENDERER));
    w32_glViewport(0,0,640,480);
    if (getenv("GLCOST_BENCH")) return glcost_bench(); /* fx-glcost: system calls per steady frame */
    if (getenv("Q3MESA_BENCH")) { q3_bench(); return 0; } /* fx-q3mesa host microbenchmark */
    if (getenv("GLFAST_BENCH")) { glfast_bench(); glfast_services_on(); q3_bench(); glfast_services_off(); return 0; } /* fx-glfast host microbenchmark */
    if (getenv("GLFAST_TEST")) { /* tests/host/test_glfast.py: one case per process */
        glfast_case(getenv("GLFAST_TEST"),rc);
        assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
        return 0;
    }
    /* GL_EXT_vertex_array_bgra applies to ArrayElement and queries too.
     * The D3D8 indexed path checks the separate TNL array decoder. */
    {
        static const GLubyte bgra[]={0x40,0x80,0xcb,0xff};
        const GLenum format=0x80e1 /* GL_BGRA */;
        GLint size=0;
        GLfloat color[4];
        assert(strstr((const char *)w32_glGetString(GL_EXTENSIONS),"GL_EXT_vertex_array_bgra"));
        w32_glColorPointer(format,GL_FLOAT,0,bgra);
        assert(w32_glGetError()==GL_INVALID_VALUE);
        w32_glColorPointer(format,GL_UNSIGNED_BYTE,0,bgra);
        w32_glGetIntegerv(0x8081 /* GL_COLOR_ARRAY_SIZE */,&size);
        assert(size==(GLint)format);
        w32_glEnableClientState(GL_COLOR_ARRAY);
        w32_glArrayElement(0);
        w32_glGetFloatv(0x0b00 /* GL_CURRENT_COLOR */,color);
        for(unsigned i=0;i<4;i++) assert((unsigned)(color[i]*255+0.5f)==bgra[i==3?3:2-i]);
        w32_glDisableClientState(GL_COLOR_ARRAY);
        w32_glColorPointer(4,GL_FLOAT,0,NULL);
        w32_glColor4f(1,1,1,1);
        assert(!w32_glGetError());
    }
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
        if(!frame && display_bpp==32) assert(gamma_hardware==2 && !memcmp(gamma_last,gamma,sizeof(gamma)));
    }
    if(display_bpp==32) printf("PASS fx-d3dsav Savage lease gamma in hardware: loads=%u\n",gamma_hardware);
    printf("WGL costs: frames=%u triangles=%u upload=%u spans=%u upload_records=%u\n",model.presents,model.gpu.triangles,uploaded,model.reads,model.uploads);
    assert(model.presents==10 && model.gpu.triangles==10 && uploaded==512u*512u*4u+2048u);
    /* fx-q3mesa3: Savage texture records use the 256 KiB kernel bound
     * (1 MiB level: 4 records, the 2 KiB texture: 1); 64 KiB made 17. */
    assert(model.uploads==5);
    assert((model.gpu.state[0x27]&(3u<<25))==(3u<<25));
    assert((model.gpu.state[0x27]&255u)==0x99u && ((model.gpu.state[0x27]>>12)&255u)==0x33u);
    assert((model.gpu.state[0x32]&7u)==6u); /* Mesa reverses LEQUAL to GEQUAL. */
    assert((model.gpu.state[0x1e]&0x77u)==0x45u); /* SAM_SrcAlpha / DAM_1SrcAlpha. */
    { unsigned t=model.gpu.triangles,p=model.presents; q3_2d(); q3_world(); q3_perf(); glfast_case("threads",rc); model.gpu.triangles=t;model.presents=p; }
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
    unsigned swaps=model.gpu.swaps;
    if(argc==1) assert(w32_gl_swap(model.dc) && model.gpu.swaps==swaps && model.presents==13);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==2);
    model.qualified=0;rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    assert(!gl_current()->mesa_private && model.opens==2);
    assert(GetDeviceGammaRamp(model.dc,gamma)); /* Existing software gamma remains available. */
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    model.qualified=1;model.no_lease=1;
    unsigned providers=provider_records;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && !gl_current()->mesa_private);
    /* fx-hlplay-gl round 2: the permanent software-provider choice is
     * recorded once, with USER's reason (here the lease reply is inactive). */
    assert(provider_records==providers+1 && strstr(provider_last,"reason=refused error=0 "));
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
    assert(provider_records==providers+1); /* once per context, not per make-current */
    w32_glDeleteTextures(1,&texture);w32_glDeleteLists(list,1);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    /* fx-q3native: a transient DRM_OPEN refusal at wglMakeCurrent (the lease
     * still activating) is retried before the provider choice is made
     * permanent; the old bridge latched the legacy encoder for the HGLRC. */
    model.open_busy=3;model.pauses=0;mesa_open_records=0;mesa_select_records=0;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    assert(!model.open_busy && model.pauses==3 && model.opens==3 && mesa_open_records==1);
    assert(strstr(mesa_open_last,"result=opened error=0 attempts=4 waited_ms=30"));
    /* fx-glqual: the log says the context moved to the hardware provider
     * (upd12p: only the creation's software selection was ever recorded). */
    assert(mesa_select_records==1);
    assert(wglMakeCurrent(0,0) && wglMakeCurrent(model.dc,rc) && mesa_select_records==1);   /* once per context */
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==3);
    /* A display that never frees is bounded (5 s, 10 ms pauses); the context
     * then keeps the legacy provider, as before. */
    model.open_busy=UINT32_MAX;model.pauses=0;mesa_open_records=0;mesa_select_records=0;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && !gl_current()->mesa_private);
    assert(model.pauses==499 && model.opens==3 && mesa_open_records==1 && strstr(mesa_open_last,"result=refused error=-16 attempts=500"));
    assert(!mesa_select_records);   /* fx-glqual: no Mesa selection without a Mesa device */
    model.open_busy=0;
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    /* A definitive refusal (device not qualified: EACCES) is not retried. */
    model.qualified=0;model.pauses=0;mesa_open_records=0;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && !gl_current()->mesa_private);
    assert(!model.pauses && mesa_open_records==1 && strstr(mesa_open_last,"result=refused error=-13 attempts=1"));
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));model.qualified=1;
    puts("fx-q3native: transient DRM_OPEN refusals retried within 5 s before the permanent provider choice; definitive refusal immediate PASS");
    {   /* fx-r300 c23 (lead decision 3, sdk/win32/opengl32/drm_backoff.h): a
         * device request the kernel answers EAGAIN (the kept client's device
         * away) and libdrm's drmIoctl repeats pauses in opengl32's gate: the
         * first answer at once, then 1, 2, 4, 8, 16, 32, 32 ms; any other
         * answer ends the streak; QUERY never waits. Through the real gate
         * (gl_mesa_render3d, the exchange every adapter and the Gallium
         * modules' libdrm reach). */
        extern int gl_mesa_render3d(struct ciuki_w32_render3d_args *,void *);
        struct ciuki_w32_render3d_args r={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_CONTROL_REF};
        model.eagain=8; model.pauses=0; uint64_t clock0=mesa_clock_ms;
        for(unsigned i=0;i<8;i++) assert(gl_mesa_render3d(&r,NULL)==-11);
        assert(model.pauses==7 && mesa_clock_ms-clock0==1+2+4+8+16+32+32);
        r.kind=CIUKI_DRM_CONTROL;
        assert(gl_mesa_render3d(&r,NULL)!=-11 && model.pauses==7);           /* the streak ends */
        model.eagain=2; r.kind=CIUKI_DRM_CONTROL_REF;
        assert(gl_mesa_render3d(&r,NULL)==-11 && model.pauses==7);           /* first again: no pause */
        r.kind=CIUKI_DRM_QUERY;
        assert(gl_mesa_render3d(&r,NULL)==-11 && model.pauses==7 && !model.eagain);   /* QUERY never waits */
        puts("fx-r300 c23: EAGAIN of a device request repeated by libdrm pauses 1..32 ms in opengl32's gate (first at once, streak ended by any other answer, QUERY never) PASS");
    }
    {   /* fx-d3dsav round 6: WineD3D's windowed caps (opengl32 private
         * gl_caps_window over a read-only capability context): Savage presents
         * windows, on this 32 bpp desktop. */
        extern HGLRC W32API w32_gl_caps_context(HDC);
        extern BOOL W32API w32_gl_caps_window(HDC);
        unsigned opens=model.opens;
        HGLRC caps=w32_gl_caps_context(model.dc);
        assert(caps && wglMakeCurrent(model.dc,caps) && gl_current()->mesa_private);
        assert(w32_gl_caps_window(model.dc)==1 && !w32_gl_caps_window((HDC)(uintptr_t)0x7777));
        assert(wglMakeCurrent(0,0) && wglDeleteContext(caps) && model.opens==opens && !model.service->drm);
        assert(!w32_gl_caps_window(model.dc)); /* no capability context current */
        puts("fx-d3dsav round 6: gl_caps_window 1 on Savage at 32 bpp, no DRM client PASS");
    }
    {   /* fx-glwindow: a windowed Quake III (r_fullscreen 0): no lease, the
         * window's GPU region binds the Mesa context to the hardware and its
         * swaps are DRI1 windowed swaps of the intact front plane. */
        window_mode=1; unsigned presents=model.presents,opens=model.opens;
        rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
        assert(gl_current()->mesa_window && window_requests>=1 && model.opens==opens+1);
        w32_glViewport(0,0,640,480);
        for(unsigned frame=0;frame<3;frame++) {
            w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();
            assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
        }
        assert(window_presents==3 && window_plane==CIUKI_DRM_FRONT && window_swapping==1 && model.presents==presents);
        assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
        assert(!window_refusals && !window_releases && !drm_window_open_refused(model.service));
        window_mode=0;
        puts("fx-glwindow: windowed Mesa context bound through the window's GPU region, DRI1 windowed swaps of the front plane, one swapping notice PASS");
    }
    {   /* fx-d3dsav round 5: the same window on a family whose kernel DRM
         * driver has no present_window. The kernel refuses the OPEN; the
         * HGLRC stays on the software provider, the region goes back, the
         * choice is recorded once, and the frame is composed from RAM. */
        const struct render3d_backend *savage=model.service->backend;
        struct drm_driver no_window=*savage->drm; no_window.present_window=NULL;
        struct render3d_backend other=*savage; other.drm=&no_window;
        model.service->backend=&other;
        window_mode=1; unsigned opens=model.opens,requests=window_requests,swapping=window_swapping,presents=window_presents;
        mesa_open_records=0;provider_records=0;window_damage=0;
        rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
        assert(!gl_current()->mesa_private && !gl_current()->mesa_window && model.opens==opens && !model.service->drm);
        assert(window_requests==requests+1 && window_releases==1 && window_refusals==1 && window_swapping==swapping);
        assert(mesa_open_records==1 && strstr(mesa_open_last,"result=refused error=-95 attempts=1"));
        assert(provider_records==1 && strstr(provider_last,"[gl] provider=software reason=window-open error=95 "));
        w32_glViewport(0,0,640,480);w32_glDisable(GL_DEPTH_TEST);w32_glDisable(GL_TEXTURE_2D);w32_glDisable(GL_BLEND);
        w32_glClearColor(0,0,1,1);w32_glClear(GL_COLOR_BUFFER_BIT);
        w32_glBegin(GL_TRIANGLES);w32_glColor3f(1,0,0);w32_glVertex2f(-1,-1);w32_glVertex2f(3,-1);w32_glVertex2f(-1,3);w32_glEnd();
        unsigned char pixel[4]={0};w32_glReadPixels(320,240,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        assert(w32_glGetError()==GL_NO_ERROR && pixel[0]>200 && pixel[2]<50);
        assert(w32_gl_swap(model.dc) && window_damage==1 && window_presents==presents && window_requests==requests+1);
        assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
        window_mode=0; model.service->backend=savage;
        puts("fx-d3dsav round 5: window drawable OPEN refused on a family without window presents, software provider, region given back, frame composed PASS");
    }
    hl_gl(32);
    hl_gl(16); /* fx-hlplay-gl round 2: hl.exe's default 640x480x16 mode */
    hl_decal(32); /* fx-hldecal */
    hl_decal(16);
    q3_gl16(); /* q3gl16: the trial crash at the first wglMakeCurrent of a 16 bpp Quake III */
    {   /* A live Savage application keeps issuing actual Mesa commands
         * behind its console. The production kernel refuses those commands,
         * not the ICD; no error reaches upstream's fatal ioctl path. */
        assert(!model.service->drm);
        mesa_presenter_begin(&model.token,&model.generation);
        model.service->generation=model.generation; presenter_live=1;
        rc=wglCreateContext(model.dc); assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
        w32_glViewport(0,0,640,480); triangle(); assert(w32_gl_swap(model.dc));
        unsigned opens=model.opens, closes=model.closes, submits=model.gpu.submits, presents=model.presents;
        uint32_t token=model.token, generation=model.generation;
        mesa_presenter_compose(1);
        GLuint tex; w32_glGenTextures(1,&tex); w32_glBindTexture(GL_TEXTURE_2D,tex);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        uint32_t image[64*64]; for(unsigned i=0;i<64*64;i++) image[i]=0xff123456;
        w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,image);
        w32_glEnable(GL_TEXTURE_2D);
        for(unsigned f=0;f<3;f++) {
            w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); triangle();
            w32_glFlush(); w32_glFinish(); assert(w32_gl_swap(model.dc));
            assert(w32_glGetError()==GL_NO_ERROR && gl_current()->mesa_private);
        }
        assert(model.gpu.submits==submits && model.presents==presents && model.opens==opens && model.closes==closes);
        unsigned uploads=model.uploads;
        mesa_presenter_compose(0);
        w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); triangle(); assert(w32_gl_swap(model.dc));
        printf("CDS resume: submits=%u/%u presents=%u/%u uploads=%u/%u\n",
            submits,model.gpu.submits,presents,model.presents,uploads,model.uploads);
        assert(w32_glGetError()==GL_NO_ERROR && model.gpu.submits>submits && model.presents>presents && model.uploads>uploads);
        assert(model.token==token && model.generation==generation && model.opens==opens && model.closes==closes);
        mesa_presenter_compose(1); resume_after_emit=1;
        w32_glFinish(); /* real Savage EMIT -> resume -> WAIT(virtual) */
        assert(!resume_after_emit && w32_glGetError()==GL_NO_ERROR && gl_current()->mesa_private);
        triangle(); assert(w32_gl_swap(model.dc));
        assert(model.opens==opens && model.token==token && model.generation==generation);
        puts("PASS fx-u13glerror virtual fence: production Mesa EMIT suppressed, resume before matching WAIT, same-tuple rendering survives");
        mesa_presenter_compose(1);
        w32_glDeleteTextures(1,&tex);
        assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
        assert(model.closes==closes+1 && !model.service->drm);
        /* Initially hidden drawable: association already composed the
         * lease when its first real WGL bind constructs the ICD context. */
        rc=wglCreateContext(model.dc); assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
        triangle(); w32_glFinish(); assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
        assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
        mesa_presenter_compose(0);
        for(int frame=0;frame<2;frame++) {
            rc=wglCreateContext(model.dc); assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
            triangle(); w32_glFinish(); assert(wglMakeCurrent(0,0));
            mesa_presenter_block_begin(frame); close_blocked=1;
            unsigned before=close_refusals, ended=model.closes;
            assert(wglDeleteContext(rc));
            assert(!close_blocked && close_refusals==before+1 && model.closes==ended+1 && !model.service->drm);
            if(!frame) mesa_presenter_compose(0);
            /* The same tuple accepts another context; no orphan owns OPEN. */
            rc=wglCreateContext(model.dc); assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
            assert(model.token==token && model.generation==generation);
            assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
        }
        puts("PASS fx-u13glerror teardown: production transition EAGAIN and frame EBUSY retain CLOSE ownership, retry, retire kernel client and reopen same tuple");
        mesa_presenter_compose(1);
        rc=wglCreateContext(model.dc); assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
        triangle(); w32_glFinish(); assert(w32_glGetError()==GL_NO_ERROR);
        mesa_presenter_end(); /* a true revoke during composition stays a lost lease */
        q3vid_revoke();
        triangle(); w32_glFinish(); assert(w32_glGetError()==GL_NO_ERROR);
        assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
        presenter_live=0; q3vid_grant();
        q3vid_lost_records=q3vid_rebound_records=q3vid_refused_records=0;
        puts("PASS fx-u13glerror production WGL/Mesa -> kernel: paused commands discarded, textures replayed, same-tuple resume, hidden bind, close and revoke while composed");
    }
    savage_window16(); /* fx-gpuhist round 22: a window context on a 16 bpp desktop */
    q3vid(); /* q3vid: vid_restart with the lease revoked and granted again */
    q3vid_recovery(); /* fx-chromefin part 15: the same-lease reopen after a recovery stop */
    q3vid_pause(); /* fx-chromefin part 16: a paused lease resumed on its own client */
    {   /* fx-gtad3d: both of the Savage's depths (the T23 trial's GTA III ran at 32 bpp, Half-Life's mode was 16) */
        unsigned bpp=display_bpp;
        display_bpp=32;caps_extent_case_flags("Savage",32,model.service,CAPS_EXTENT_RACE); /* round 2: the mode-change race */
        display_bpp=16;caps_extent_case("Savage (16 bpp)",16,model.service);
        display_bpp=bpp;
    }
    assert(DeleteDC(model.dc));test_reset();free(model.texture);free(model.service);
    /* fx-q3cpu round 3: a 32-bit Mesa sends every Savage command as
     * CONTROL_REF; a 64-bit host model keeps the inline record. */
#if UINTPTR_MAX<=0xffffffffu
    assert(model.ref_controls && !model.inline_controls);
#else
    assert(model.inline_controls && !model.ref_controls);
#endif
    /* fx-q3cpu2 round 2: the skipped vertex prefix on Mesa's own command
     * buffers. On this host model the wire replaces every skipped prefix
     * with NaNs before the kernel verifier sees it, so one draw naming a
     * skipped vertex would have been refused above (zero rejected
     * submissions is every case's gate). */
    extern unsigned long long cm_savage_vertex_named,cm_savage_vertex_skipped;
    printf("fx-q3cpu2 vertex prefix through Mesa: %llu of %llu vertex bytes skipped (%llu%%), no draw named one PASS\n",
        cm_savage_vertex_skipped,cm_savage_vertex_named,
        cm_savage_vertex_named ? cm_savage_vertex_skipped*100u/cm_savage_vertex_named : 0u);
    assert(cm_savage_vertex_skipped && cm_savage_vertex_skipped<cm_savage_vertex_named);
    printf("Savage wire: %u CONTROL_REF, %u inline CONTROL (%s build) PASS\n",model.ref_controls,model.inline_controls,
        UINTPTR_MAX<=0xffffffffu ? "32-bit" : "64-bit");
    puts("WGL -> shared Mesa -> copied DRM verifier: Q3 states, 10 GPU frames, zero software spans, initial texture upload only, shared contexts, single/front flush with no back copy, permanent fallback provider/state across leases and rebinds PASS");
}
