/* SPDX-License-Identifier: MIT
 * Production WGL + family device module + copied dispatcher + Linux verifier.
 * Only the physical owner boundary and display lease provider are mocked. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#include <ciuki/fbdev.h>
#include "tests/host/win32/gdi32/support.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "tests/host/drm_transport_model.h"
#include "src/kernel/drivers/video/i810/i8103d.h"
#include "mesa_i810_mock.h"
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#define WINDOW_MODEL_CAPS 1 /* fx-d3dsav round 6: the model answers the read-only QUERY */
/* fx-chromefin part 15: the lost-device records (opengl32 mesa.c follow). */
static unsigned lost_records,rebound_records;
static void lost_diag(const char *line) {
    if(!strncmp(line,"[gl] mesa phase=lost ",21)) lost_records++;
    if(!strncmp(line,"[gl] mesa phase=rebound ",24)) rebound_records++;
}
#define WINDOW_MODEL_DIAG_HOOK lost_diag
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
static struct {
    struct mock gpu;
    struct i8103d_device device;
    struct render3d_service *service;
    HDC dc;
    unsigned token,generation,initializes,presents,reads,selected_plane;
    int no_lease,retire_error;
    unsigned char *texture;
    unsigned pause_controls,replay_errors; /* fx-chromefin part 16 */
    unsigned client_closes; /* fx-chromefin part 16: kernel client closes (i810/mesa_drm.c close calls the guards once) */
    int arm_replay_error,transfer_error;
} model;
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) {return &empty_compat;}
int w32_strcmp(const char *a,const char *b) {return strcmp(a,b);}
void w32_diag(const char *a,const char *b,const char *c) {(void)a;(void)b;(void)c;}
#include "mesa_caps_extent.h" /* fx-gtad3d */
BOOL w32_user_gl_target(DWORD dc,DWORD *v) { if (caps_extent_target(dc, v)) return 1;if(dc!=model.dc)return 0;v[0]=640;v[1]=480;v[2]=7;v[3]=!window_model.on;return 1;}
BOOL w32_user_gl_damage(DWORD dc) { if (window_model.on && dc == model.dc) window_model.damage++; return dc == model.dc; }
BOOL w32_user_display_mode(DWORD *v) {v[0]=640;v[1]=480;v[2]=16;return 1;}
/* q3gl16: USER's real lease tuple (8 words, surface format last). */
#include <w32/display_lease.h>
#include "mesa_open_sequence.h" /* fx-i740 round 6 */
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window==7 && w==640 && h==480 && bpp==16);
    *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*2,bpp==32?1u:bpp==16?2u:4u /* CIUKI_PRESENT_* */};return 0;
}
void w32_user_display_release(uintptr_t window) {assert(window==7);}
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) {(void)p;a->result=1;return 0;}
static bool qualified(void *ctx,uint32_t generation) {return ((struct i8103d_device *)ctx)->qualified && generation==model.generation;}
int i8103d_mesa_submit(struct i8103d_device *d,const uint32_t *p,unsigned n) {assert(d==&model.device);return submit(&model.gpu,p,n);}
/* fx-intelops round 4 item 3: mesa_drm.c opens a client of the live i810
 * DRM module first (i810/mesa_module.h). This fixture covers the native
 * owner path, with no X DRI1 master, so the module answers as it does
 * without one (-ENODEV) and never hands out a client; tests/host/
 * i810_drm_test.c runs the module transport itself. */
#include "src/kernel/drivers/video/i810/mesa_module.h"
int i810_mesa_module_query(struct i810_mesa_module_screen *s) {(void)s;return -ENODEV;}
int i810_mesa_module_open(struct i810_mesa_module **c,struct i810_mesa_module_screen *s) {(void)s;*c=NULL;return -ENODEV;}
int i810_mesa_module_close(struct i810_mesa_module *c) {(void)c;assert(!"no module client");return -EINVAL;}
void i810_mesa_module_discard(struct i810_mesa_module *c) {if(c)assert(!"no module client");}   /* round 11 */
int i810_mesa_module_control(struct i810_mesa_module *c,unsigned command,void *data,uint32_t bytes)
{(void)c;(void)command;(void)data;(void)bytes;assert(!"no module client");return -EINVAL;}
int i810_mesa_module_access(struct i810_mesa_module *c,uint32_t offset,void *data,uint32_t bytes,bool write)
{(void)c;(void)offset;(void)data;(void)bytes;(void)write;assert(!"no module client");return -EINVAL;}
int i810_mesa_module_present(struct i810_mesa_module *c,bool back,const struct i810_mesa_surface *fb,const uint32_t (*rect)[6],unsigned count)
{(void)c;(void)back;(void)fb;(void)rect;(void)count;assert(!"no module client");return -EINVAL;}
int i8103d_mesa_initialize(struct i8103d_device *d,const struct i810_mesa_config *c) {
    assert(d==&model.device);model.gpu.config=*c;model.initializes++;
    model.transfer_error=model.arm_replay_error;model.arm_replay_error=0;   /* fx-chromefin part 16: the replay's first UPLOAD */
    return 0;
}
int i8103d_mesa_guards(struct i8103d_device *d,const struct i810_mesa_config *c,bool init) {
    assert(d==&model.device && c->front==model.gpu.config.front && !init);
    if(!model.retire_error) model.client_closes++;
    return model.retire_error;
}
int i8103d_mesa_present(struct i8103d_device *d,const struct i810_mesa_config *c,const struct fb_device *fb) {
    assert(d==&model.device && c->front==model.gpu.config.front && fb->generation==model.generation);model.presents++;return 0;
}
int i8103d_mesa_present_plane(struct i8103d_device *d,const struct i810_mesa_config *c,
    const struct fb_device *fb,uint32_t plane) {
    assert(plane==CIUKI_DRM_FRONT || plane==CIUKI_DRM_BACK);
    if(fb->bpp!=16) return -95;
    assert(d==&model.device && c->front==model.gpu.config.front && c->back==model.gpu.config.back);
    assert(fb->generation==model.generation);model.selected_plane=plane;model.presents++;return 0;
}
/* fx-gpuhist round 24: the owner's windowed swap (i8103d_owner.c i8103d_mesa_present_rects, one GFX_OP_BLT per box),
 * reached through the real mesa_drm.c present_window: the client's front plane into the drawable's two boxes on the
 * 16 bpp desktop, already admitted against the window and the screen and translated (drm_window_rects). */
static unsigned window_copies;
int i8103d_mesa_present_rects(struct i8103d_device *d,const struct i810_mesa_config *c,const struct fb_device *fb,
    uint32_t offset,const uint32_t (*rect)[6],unsigned count) {
    assert(d==&model.device && c->front==model.gpu.config.front && fb->generation==model.generation && fb->bpp==16);
    assert(offset==c->front && count==2 && c->width==640 && c->height==480 && fb->width==1024);
    assert(rect[0][0]==0 && rect[0][1]==0 && rect[0][2]==100 && rect[0][3]==50 && rect[0][4]==320 && rect[0][5]==480);
    assert(rect[1][0]==320 && rect[1][1]==0 && rect[1][2]==420 && rect[1][3]==50 && rect[1][4]==320 && rect[1][5]==240);
    window_copies+=count;return 0;
}
int i8103d_mesa_transfer(struct i8103d_device *d,const struct i810_mesa_config *c,uint32_t plane,uint32_t at,void *data,uint32_t bytes,bool write) {
    assert(d==&model.device && plane==CIUKI_DRM_TEXTURE && write);
    assert(at<=c->texture_bytes && bytes<=c->texture_bytes-at);
    if(model.transfer_error) { int e=model.transfer_error;model.transfer_error=0;model.replay_errors++;return e; }
    memcpy(model.texture+at,data,bytes);model.gpu.uploads++;return 0;
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    open_sequence_note(a); /* fx-i740 round 6 */
    struct fb_device fb={.width=640,.height=480,.bpp=16,.pitch=1280,.size=640*480*2,.generation=model.generation};
    int window_result; /* fx-d3dsav round 5; fx-gpuhist round 24: the window drawable's side */
    if (window_model_request(a,&fb,&window_result)) return window_result;
    /* fx-chromefin part 16: the lease composes (display_present.c admission answers EAGAIN to a CONTROL). */
    if(model.pause_controls && a->token==model.token && a->generation==model.generation &&
       (a->kind==CIUKI_DRM_CONTROL || a->kind==CIUKI_DRM_CONTROL_REF)) { model.pause_controls--;return -11; }
    /* fx-q3cpu round 5: through the production transport's copies. */
    return drm_model_dispatch(model.service,10,a,data,&fb,
                              (a->token==model.token && a->generation==model.generation) || window_model_lease(a));
}
static void triangle(void) {
    w32_glBegin(GL_TRIANGLES);w32_glColor4f(1,.5f,.25f,.5f);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);w32_glVertex3f(-.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);w32_glVertex3f(.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);w32_glVertex3f(-.5f,.5f,0);w32_glEnd();
}
static void ownership(void) {
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_QUERY,.width=640,.height=480,.format=16,.levels=16,
        .token=model.token,.generation=model.generation,.bytes=sizeof(struct ciuki_drm_info)};
    struct ciuki_drm_info info;
    assert(!gl_mesa_host_exchange(&a,&info) && info.driver==4 && !model.initializes && !model.service->drm);
    a.kind=CIUKI_DRM_OPEN;assert(!gl_mesa_host_exchange(&a,&info) && model.initializes==1);
    a.kind=CIUKI_DRM_PRESENT;a.bytes=0;unsigned count=model.presents;
    struct fb_device fb={.width=640,.height=480,.generation=model.generation};
    assert(drm_dispatch(model.service,11,&a,NULL,0,&fb,true)==-13);
    a.token++;assert(gl_mesa_host_exchange(&a,NULL)==-13);a.token--;
    a.generation++;assert(gl_mesa_host_exchange(&a,NULL)==-13);a.generation--;
    a.context++;assert(gl_mesa_host_exchange(&a,NULL)==-13);a.context--;
    assert(drm_dispatch(model.service,10,&a,NULL,0,&fb,false)==-13 && model.presents==count);
    a.kind=CIUKI_DRM_CLOSE;model.retire_error=-5;
    assert(gl_mesa_host_exchange(&a,NULL)==-5 && model.service->drm);
    model.retire_error=0;assert(!gl_mesa_host_exchange(&a,NULL) && !model.service->drm);
    puts("Production family module: read-only QUERY, process/token/generation/handle/lease rejection, failed retirement retains client PASS");
}
/* fx-chromefin part 15 (lead decision 1 on the Part 14 report): the same-lease
 * reopen of sdk/mesa/device.c cm_device_follow on the i810's own model (the
 * production family module i810/mesa_drm.c behind the real drm.c and the
 * transport's copies). An accelerator recovery stop closes every DRM client
 * (drm.c drm_close_service -> drm_close_excluded) while the program keeps its
 * lease: the same token and generation. The old client's next request answers
 * EACCES, the device is lost, and the next present opens the same lease again
 * (a new i8103d_mesa_initialize), writes the touched texture granules back
 * (cm_i810_texture reaches the device through display.upload) and tells the
 * family (i810.c rebound: the next submission's contended lock re-emits the
 * state). The stop wipes the kernel's texture memory (0xa5). Afterwards the
 * program draws again: frames reach the screen, its kept texture is mapped at
 * its address with intact texels and a texture it creates now is uploaded to
 * the new client. Without the same-lease reopen no frame is shown again. */
#define RECOVERY_SIDE 64u
#define RECOVERY_BYTES (RECOVERY_SIDE*RECOVERY_SIDE*2u) /* the i810's 16-bit texel formats */
static GLuint recovery_texture(unsigned char byte) {
    static unsigned char texels[RECOVERY_SIDE*RECOVERY_SIDE*4]; memset(texels,byte,sizeof(texels));
    GLuint t=0;w32_glGenTextures(1,&t);w32_glBindTexture(GL_TEXTURE_2D,t);
    w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,RECOVERY_SIDE,RECOVERY_SIDE,0,GL_RGBA,GL_UNSIGNED_BYTE,texels);
    assert(w32_glGetError()==GL_NO_ERROR);
    return t;
}
static BOOL recovery_frame(GLuint t) {
    w32_glViewport(0,0,640,480);w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    w32_glActiveTextureARB(GL_TEXTURE0_ARB);w32_glEnable(GL_TEXTURE_2D);w32_glBindTexture(GL_TEXTURE_2D,t);
    w32_glBegin(GL_TRIANGLES);w32_glColor4f(1,1,1,1);
    w32_glTexCoord2f(0,0);w32_glVertex3f(-.5f,-.5f,0);w32_glTexCoord2f(1,0);w32_glVertex3f(.5f,-.5f,0);
    w32_glTexCoord2f(0,1);w32_glVertex3f(-.5f,.5f,0);w32_glEnd();
    assert(w32_glGetError()==GL_NO_ERROR);
    return w32_gl_swap(model.dc);
}
static uint32_t recovery_offset(uint32_t address) {
    assert(address>=model.gpu.config.texture && address-model.gpu.config.texture<=model.gpu.config.texture_bytes-RECOVERY_BYTES);
    return address-model.gpu.config.texture;
}
static void recovery_case(void) {
    static uint16_t pixels[640*480];struct w32_dib dib=test_dib(pixels,640,480,16,0,1);
    assert(DeleteDC(model.dc));model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=16,.cDepthBits=16};
    int format=ChoosePixelFormat(model.dc,&pfd);assert(format && SetPixelFormat(model.dc,format,&pfd));
    unsigned opens=model.initializes,lost=lost_records,rebound=rebound_records;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    assert(model.initializes==opens+1 && model.service->drm);
    GLuint kept=recovery_texture(0x5a);
    for(unsigned f=0;f<2;f++) assert(recovery_frame(kept));
    uint32_t kept_address=model.gpu.tex_address[0],at=recovery_offset(kept_address);
    static unsigned char saved[RECOVERY_BYTES];memcpy(saved,model.texture+at,RECOVERY_BYTES);
    for(unsigned i=0;i<RECOVERY_BYTES;i++) assert(saved[i]!=0xa5);
    uint32_t token=model.token,generation=model.generation;
    /* The recovery stop: every client closed, the lease stays. */
    assert(!drm_close_service(model.service) && !model.service->drm);
    memset(model.texture,0xa5,model.gpu.config.texture_bytes);
    unsigned presents=model.presents,draws=model.gpu.draws;
    /* Within two presents the device is lost and reopened on its own lease. */
    for(unsigned f=0;f<2 && rebound_records==rebound;f++) (void)recovery_frame(kept);
    if(rebound_records!=rebound+1 || model.initializes!=opens+2)
        fprintf(stderr,"part 15 i810 recovery: lost %u rebound %u opens %u/%u presents %u/%u\n",lost_records-lost,
                rebound_records-rebound,model.initializes,opens,model.presents,presents);
    assert(lost_records==lost+1 && rebound_records==rebound+1 && model.initializes==opens+2);
    assert(model.token==token && model.generation==generation && model.service->drm);
    assert(!memcmp(model.texture+at,saved,RECOVERY_BYTES));   /* the touched granules written again */
    /* It draws again: the kept texture at its address, then a new one. */
    unsigned shown=model.presents;
    assert(recovery_frame(kept));
    assert(model.presents==shown+1 && model.gpu.draws>draws && model.gpu.tex_address[0]==kept_address);
    assert(!memcmp(model.texture+at,saved,RECOVERY_BYTES));
    unsigned uploads=model.gpu.uploads;
    GLuint fresh=recovery_texture(0xc3);
    assert(recovery_frame(fresh));
    uint32_t fresh_address=model.gpu.tex_address[0],fresh_at=recovery_offset(fresh_address);
    assert(model.presents==shown+2 && model.gpu.uploads>uploads);
    assert(fresh_at>=at+RECOVERY_BYTES || at>=fresh_at+RECOVERY_BYTES);
    for(unsigned i=0;i<RECOVERY_BYTES;i++) assert(model.texture[fresh_at+i]!=0xa5);
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    w32_glDeleteTextures(1,&kept);w32_glDeleteTextures(1,&fresh);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    printf("chromefin P15 i810 recovery stop: same lease reopened (lost %u, rebound %u, opens %u), kept texture %#x intact, new texture %#x, frames shown PASS\n",
           lost_records-lost,rebound_records-rebound,model.initializes-opens,kept_address,fresh_address);
}
static void recovery_dc(void) {
    static uint16_t pixels[640*480];struct w32_dib dib=test_dib(pixels,640,480,16,0,1);
    assert(DeleteDC(model.dc));model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=16,.cDepthBits=16};
    int format=ChoosePixelFormat(model.dc,&pfd);assert(format && SetPixelFormat(model.dc,format,&pfd));
}
/* fx-chromefin part 16 (review r7 finding 1): a paused lease resumes on the
 * client it kept (sdk/mesa/device.c exchange: EAGAIN on a CONTROL while the
 * display composes; resume: AGES, the replay of the touched granules, the
 * family's rebound only). The desktop reused the covered texture memory
 * (0xa5): the replay writes the kept texture back, and afterwards it is
 * mapped at the same address, nothing is uploaded again, no OPEN, no rebound
 * record, frames are shown, nothing errs. i810 textures live in Mesa's own
 * heap (driTexHeap), so nothing is freed in the kernel. The i810 has no
 * reopened hook (i810.c: its rebound's work holds on a resume as on a
 * reopen), so this case cannot tell a reverted split from the split: it
 * guards the resume path itself. */
static void pause_case(void) {
    recovery_dc();
    unsigned opens=model.initializes,lost=lost_records,rebound=rebound_records;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLuint kept=recovery_texture(0x5a);
    for(unsigned f=0;f<2;f++) assert(recovery_frame(kept));
    uint32_t kept_address=model.gpu.tex_address[0],at=recovery_offset(kept_address);
    static unsigned char saved[RECOVERY_BYTES];memcpy(saved,model.texture+at,RECOVERY_BYTES);
    for(unsigned cycle=0;cycle<3;cycle++) {
        unsigned uploads=model.gpu.uploads,shown=model.presents;
        model.pause_controls=1;memset(model.texture,0xa5,model.gpu.config.texture_bytes);
        (void)recovery_frame(kept);   /* its CONTROL set aside; the next request resumes */
        assert(!model.pause_controls && model.gpu.uploads>uploads && !memcmp(model.texture+at,saved,RECOVERY_BYTES));
        uploads=model.gpu.uploads;
        for(unsigned f=0;f<2;f++) assert(recovery_frame(kept));
        if(model.gpu.tex_address[0]!=kept_address || model.gpu.uploads!=uploads)
            fprintf(stderr,"part 16 i810 pause cycle %u: texture %#x/%#x uploads %u/%u\n",cycle,model.gpu.tex_address[0],
                    kept_address,model.gpu.uploads,uploads);
        assert(model.gpu.tex_address[0]==kept_address && model.gpu.uploads==uploads && model.presents>=shown+2);
        assert(!memcmp(model.texture+at,saved,RECOVERY_BYTES));
        struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    }
    assert(model.initializes==opens+1 && lost_records==lost && rebound_records==rebound && model.service->drm);
    w32_glDeleteTextures(1,&kept);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    printf("chromefin P16 i810 pause: resumed three times on its own client (no OPEN, no rebound record), kept texture %#x "
           "written back by the replay and mapped at its address, nothing uploaded again PASS\n",kept_address);
}
/* fx-chromefin part 16 (review r7 finding 2): after a recovery stop the
 * reopen's OPEN (i8103d_mesa_initialize) succeeds and the replay's first
 * UPLOAD is refused: the kernel's CPU transfer deadline (ETIMEDOUT), an
 * engine fault (EIO), a dropped qualification (EINVAL). The device stays
 * lost: no rebound record, nothing reaches the half-restored client. The
 * next present closes it, opens again, replays and tells the family once.
 * With the old line (rebinds counted and the device live before the replay)
 * the failing present writes the rebound record and later presents reuse the
 * half-restored client, whose texture memory is still 0xa5. */
static void replay_error_case(int error,const char *name) {
    recovery_dc();
    unsigned opens=model.initializes,lost=lost_records,rebound=rebound_records,failed=model.replay_errors;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLuint kept=recovery_texture(0x5a);
    for(unsigned f=0;f<2;f++) assert(recovery_frame(kept));
    uint32_t kept_address=model.gpu.tex_address[0],at=recovery_offset(kept_address);
    static unsigned char saved[RECOVERY_BYTES];memcpy(saved,model.texture+at,RECOVERY_BYTES);
    assert(!drm_close_service(model.service) && !model.service->drm);   /* the recovery stop */
    memset(model.texture,0xa5,model.gpu.config.texture_bytes);
    model.arm_replay_error=error;
    unsigned client_closes=model.client_closes;
    unsigned presents=model.presents;
    mesa_presented.activating=1;   /* mesa.c: follow() 0, the frame goes nowhere */
    assert(recovery_frame(kept) && !mesa_presented.activating);   /* lost, reopened, the replay refused */
    if(model.initializes!=opens+2 || model.replay_errors!=failed+1 || rebound_records!=rebound)
        fprintf(stderr,"part 16 i810 replay %s: opens %u/%u errors %u rebound %u\n",name,model.initializes,opens,
                model.replay_errors-failed,rebound_records-rebound);
    assert(model.initializes==opens+2 && model.replay_errors==failed+1 && !model.transfer_error);
    assert(rebound_records==rebound && lost_records==lost+1 && model.presents==presents && model.service->drm);
    assert(model.client_closes==client_closes);   /* the old handle's CLOSE found no client (EACCES) */
    (void)recovery_frame(kept);   /* closes the half-restored client, reopens, replays, tells the family once */
    assert(model.initializes==opens+3 && rebound_records==rebound+1 && !memcmp(model.texture+at,saved,RECOVERY_BYTES));
    assert(model.client_closes==client_closes+1);   /* the half-restored client closed once */
    unsigned shown=model.presents;
    assert(recovery_frame(kept) && model.presents==shown+1 && model.gpu.tex_address[0]==kept_address);
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    w32_glDeleteTextures(1,&kept);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    printf("chromefin P16 i810 replay refused (%s, %d): device stays lost, no rebound, the next present closes the half-restored "
           "client and reopens once (opens %u), kept texture intact PASS\n",name,error,model.initializes-opens);
}
int main(void) {
    setbuf(stdout,NULL);model.token=11;model.generation=12;
    model.device=(struct i8103d_device){.qualified=true,.generation=12,.width=640,.height=480,
        .heap={{0x100000,8*1024*1024},0x800000,0x7121}};
    const struct render3d_backend backend={.drm=&i810_mesa_drm_driver,.qualified=qualified};
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->device=&model.device;model.service->admission=true;model.service->generation=12;
    model.service->heap_first=0x100000;model.service->heap_end=0x900000;
    model.service->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    model.texture=calloc(1,8*1024*1024);assert(model.texture);ownership();
    open_sequence_reset(); /* fx-i740 round 6: ownership() sent its own requests */
    static uint16_t pixels[640*480];struct w32_dib dib=test_dib(pixels,640,480,16,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=16,.cDepthBits=16};
    int format=ChoosePixelFormat(model.dc,&pfd);assert(format && SetPixelFormat(model.dc,format,&pfd));
    window_model_case("i810", model.dc, model.service, &model.initializes, 1); /* fx-d3dsav round 5 */
    /* fx-gpuhist round 24: the 16-bit window context drew two frames on the module and its two swaps were two copies
     * of two boxes each, no full-screen PRESENT; the counters below start after it. */
    assert(window_copies==4 && model.initializes==2 && !model.presents && model.gpu.draws==2);
    model.gpu.draws=model.gpu.clears=model.gpu.swaps=model.gpu.submissions=0;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    open_sequence_first("i810", "QQQOCO"); /* fx-i740 round 6; fx-gpumerge round 4: window16 QUERY, window context OPEN/CLOSE */
    w32_glEnable(GL_DEPTH_TEST);w32_glDepthFunc(GL_LEQUAL);w32_glEnable(GL_BLEND);w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    GLuint textures[2];w32_glGenTextures(2,textures);
    for(unsigned unit=0;unit<2;unit++) {
        unsigned edge=unit?8:512;uint32_t *data=malloc(edge*edge*4);assert(data);memset(data,255,edge*edge*4);
        w32_glActiveTextureARB(GL_TEXTURE0_ARB+unit);w32_glBindTexture(GL_TEXTURE_2D,textures[unit]);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP);
        w32_glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,edge,edge,0,GL_RGBA,GL_UNSIGNED_BYTE,data);
        w32_glEnable(GL_TEXTURE_2D);free(data);
    }
    unsigned uploaded=0;
    for(unsigned frame=0;frame<10;frame++) {
        if(frame==5)w32_glBlendFunc(GL_ONE,GL_ONE);
        w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans && cost.upload_bytes==524544);
        if(!frame)uploaded=model.gpu.uploads;else assert(uploaded==model.gpu.uploads);
    }
    assert(model.presents==10 && model.gpu.draws==10 && !model.reads && model.gpu.clears==20);
    extern BOOL W32API w32_gl_present_source(HDC,unsigned);
    unsigned copied=model.gpu.swaps;
    assert(w32_gl_present_source(model.dc,GL_BACK) && w32_gl_swap(model.dc));
    assert(model.selected_plane==CIUKI_DRM_BACK && model.presents==11 && model.gpu.swaps==copied);
    assert(!gl_current()->mesa_present_source);
    assert(w32_gl_present_source(model.dc,GL_FRONT) && w32_gl_swap(model.dc));
    assert(model.selected_plane==CIUKI_DRM_FRONT && model.presents==12 && model.gpu.swaps==copied);
    HGLRC peer=wglCreateContext(model.dc);assert(peer && wglShareLists(rc,peer));
    assert(wglMakeCurrent(model.dc,peer) && w32_glIsTexture(textures[0]));
    assert(wglMakeCurrent(model.dc,rc) && wglDeleteContext(peer));
    /* q3vid: a hardware context follows its window's next lease of the same
     * layout instead of failing wglMakeCurrent (GLW_InitDriver treats that
     * as fatal); while the new lease cannot be opened yet (the old client
     * still holds the device: EBUSY) it stays on its own. */
    model.token++;assert(wglMakeCurrent(model.dc,rc));model.token--;
    assert(wglMakeCurrent(model.dc,rc) && model.service->drm);
    w32_glDeleteTextures(2,textures);assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    pfd.dwFlags&=~PFD_DOUBLEBUFFER;
    assert(DeleteDC(model.dc));model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    format=ChoosePixelFormat(model.dc,&pfd);assert(format && SetPixelFormat(model.dc,format,&pfd));
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    unsigned swaps=model.gpu.swaps;triangle();w32_glFlush();assert(w32_gl_swap(model.dc) && model.gpu.swaps==swaps);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    model.no_lease=1;rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && !gl_current()->mesa_private);
    model.no_lease=0;assert(wglMakeCurrent(0,0) && wglMakeCurrent(model.dc,rc) && !gl_current()->mesa_private);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    recovery_case(); /* fx-chromefin part 15 */
    pause_case(); /* fx-chromefin part 16 */
    replay_error_case(-110,"CPU transfer deadline");replay_error_case(-5,"engine fault");
    replay_error_case(-22,"dropped qualification");
    caps_extent_case("i810",16,model.service); /* fx-gtad3d */
    assert(DeleteDC(model.dc));test_reset();free(model.texture);free(model.service);
    /* fx-q3cpu round 5: the SAREA ages (last_enqueue/dispatch/quiescent)
     * came back with every control. */
    printf("i810 wire: %u inline CONTROL, %u replies (%llu bytes)\n",drm_model.controls,drm_model.replies,(unsigned long long)drm_model.replied);
    assert(drm_model.controls && drm_model.replies==drm_model.controls);
    puts("WGL: ten real Mesa frames, two textures, zero spans/readback, sharing, lease change, single/front buffer and permanent fallback PASS");
}
