/* SPDX-License-Identifier: MIT
 * Shared WGL-to-static-Mesa bridge. Device nomination and all chip code are
 * behind the copied device protocol and sdk/mesa's adapter registry. */
#define GL_MESA_IMPLEMENTATION 1   /* fx-voodoo12 round 3: this unit sets the module slot itself */
#include "internal.h"
#include "mesa.h"
#if defined(W32_HOST_MODEL) && !defined(CIUKI_MESA_HOST)
/* Existing provider fixtures supply their own simulated GL driver. The real
 * Mesa/DRM fixture opts into the production bridge with CIUKI_MESA_HOST. */
BOOL W32API w32_gl_caps_format(HDC dc,int format) { (void)dc;(void)format;return 0; }
BOOL W32API w32_gl_caps_gamma(HDC dc) { (void)dc;return 0; }
BOOL W32API w32_gl_caps_window(HDC dc) { (void)dc;return 0; }
int gl_mesa_bind(struct gl_context *c) { (void)c; return 0; }
void gl_mesa_unbind(struct gl_context *c) { (void)c; }
void gl_mesa_close(struct gl_context *c) { (void)c; }
int gl_mesa_dispatch(struct gl_context *c,unsigned i,const union gl_arg *a,union gl_arg *r) { (void)c;(void)i;(void)a;(void)r;return 0; }
int gl_mesa_present(struct gl_context *c,int front) { (void)c;(void)front;return -1; }
int gl_mesa_swap_control(struct gl_context *c) { (void)c;return 0; }
int gl_mesa_swap_interval(struct gl_context *c,int interval) { (void)c;(void)interval;return 0; }
int gl_mesa_software(struct gl_context *c) { (void)c;return 0; }
void *gl_mesa_context(struct gl_context *c) { (void)c; return 0; }
int gl_mesa_window_present(struct gl_context *c) { (void)c; return 0; }
int gl_mesa_share(struct gl_context *s,struct gl_context *d) { (void)s;(void)d;return 1; }
int gl_mesa_extension(const char *name) { (void)name;return 1; }
void gl_mesa_shutdown(void) {}
int gl_mesa_board(struct gl_context *c) { (void)c; return 0; }
BOOL W32API w32_gl_board_query(DWORD *out) { (void)out; return 0; }
BOOL W32API w32_gl_caps_format_board(HDC dc,int format) { (void)dc;(void)format;return 0; }
#else
#include "../../mesa/device.h"
#include "module.h"
#include "../../../src/kernel/drivers/video/voodoo/voodoo_wire.h"
struct shared_device { struct cm_device *device; unsigned refs; int lost_logged; unsigned rebinds_logged; uint32_t refused_logged; };
struct mesa_state {
    struct shared_device *shared;
    struct cm_context *context;
    struct cm_cost previous,window_cost;
    unsigned frames,window_frames,fallback;
    uint64_t window_ms;
    unsigned window_swapping; /* fx-glwindow: the desktop was told of the first windowed swap */
    unsigned gl_errors; /* fx-d3dsav: nonzero glGetError answers of a rendering context */
    /* fx-gpuplat round 4 (lead decision D4): a softpipe context of the
     * software provider (CIUKI_GL_SOFTWARE=softpipe): no device, its frames
     * land in the context's RAM back buffer, which present.c shows. */
    unsigned software, software_refused;
    /* fx-voodoo12 round 2: a context of the 3D add-in board's module
     * (voodoo_bind): no device, the module's own session with the board. */
    unsigned voodoo;
    struct cm_display display;
};
static struct shared_device *shared;
/* fx-voodoo12 round 3 (module.h): the boundary calls that follow go to the
 * module of this context's adapter (the board's slot for a board context,
 * the primary adapter's otherwise). */
static struct mesa_state *use(struct gl_context *c) {
    struct mesa_state *m=c?c->mesa_private:0;
    gl_module_use_board(m && m->voodoo);
    return m;
}
int gl_mesa_board(struct gl_context *c) {
    struct mesa_state *m=c?c->mesa_private:0;
    return m && m->voodoo;
}
void *gl_mesa_current_proc(const char *name) {
    (void)use(gl_current());
    return gl_module_get_proc(name);
}
static int open_error; /* fx-q3native: the kernel's answer to the last DRM_OPEN */
static uint32_t reply_family; /* fx-gpuplat round 4: the family of the last DRM OPEN/QUERY reply */
static int exchange(void *unused,struct ciuki_w32_render3d_args *a,void *payload) {
    (void)unused;
    a->result=a->error=0;
#ifdef W32_HOST_MODEL
    extern int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *,void *);
    int e=gl_mesa_host_exchange(a,payload);
#else
    extern DWORD w32r_gate(DWORD,DWORD,DWORD,DWORD);
    a->address=(uint32_t)(uintptr_t)payload;
    int e=(int32_t)w32r_gate(CIUKI_SYS_W32,(DWORD)(uintptr_t)a,sizeof(*a),0);
    e=e<0?e:a->error?-(int)a->error:a->result?0:-5;
#endif
    if(a->kind==CIUKI_DRM_OPEN) open_error=e;
    if(!e && payload && (a->kind==CIUKI_DRM_OPEN || a->kind==CIUKI_DRM_QUERY) &&
       a->bytes==sizeof(struct ciuki_drm_info))
        reply_family=((const struct ciuki_drm_info *)payload)->driver;
    return e;
}
/* fx-gpuplat round 4 (module.h, lead decision D1): the module that serves
 * the family the kernel names. The module in use tries first, so a classic
 * family (1-10) costs no request beyond today's; its DRM OPEN/QUERY reply
 * names the family (ciuki_drm_info.driver, recorded by exchange()). When
 * that is a Gallium family, the classic adapter has refused it (no
 * cm_driver for it; sdk/mesa/device.c closes the OPEN), and the attempt is
 * repeated once through the family's DLL. A successful attempt fixes the
 * module for the process. */
static int reselect(void) {
    if(gl_module_selected() || !gl_module_dll(reply_family)) return 0;
    return gl_module_select(reply_family)==1;
}
static void selected(void) {
    if(!gl_module_selected()) (void)gl_module_select(reply_family);
}
/* fx-q3native: the device answers a DRM_OPEN with a transient refusal while
 * the full-screen lease that the caller has just been granted is still being
 * activated (2D engine initialization, the mode's 3D admission, a pinned
 * preparation): EBUSY, ETIMEDOUT or EAGAIN. Provider selection is permanent
 * for the HGLRC (GL state cannot move between providers once the program has
 * used it), so it is made only on a definitive answer: retry within one
 * bound, as a Windows ICD's DrvCreateContext/DrvSetContext completes after
 * the driver's mode set instead of failing. Any other answer is final. */
#define GL_MESA_OPEN_PAUSE_MS 10u
#define GL_MESA_OPEN_BOUND_MS 5000u
static int open_transient(int e) { return e==-16 || e==-110 || e==-11; }
static const char gl_mesa_reason[]="mesa";
static void open_pause(void) {
#ifdef W32_HOST_MODEL
    extern void gl_test_pause_ms(unsigned) __attribute__((weak));
    if(gl_test_pause_ms) gl_test_pause_ms(GL_MESA_OPEN_PAUSE_MS);
#else
    extern void *W32API GetModuleHandleA(const char *);
    extern void *W32API GetProcAddress(void *,const char *);
    static void (W32API *sleep)(DWORD);
    static unsigned bound;
    if(!bound) {
        bound=1;
        void *module=GetModuleHandleA("kernel32.dll");
        if(module) sleep=(void (W32API *)(DWORD))GetProcAddress(module,"Sleep");
    }
    if(sleep) sleep(GL_MESA_OPEN_PAUSE_MS);
#endif
}
static void open_record(int e,unsigned attempts,uint64_t waited) {
    char line[128]; unsigned at=0;
    static const char head[]="[gl] mesa phase=open result=";
    for(unsigned i=0;head[i];i++) line[at++]=head[i];
    const char *r=e?"refused":"opened";
    while(*r) line[at++]=*r++;
    static const char key[]=" error=";
    for(unsigned i=0;key[i];i++) line[at++]=key[i];
    unsigned n=e<0?(unsigned)-e:(unsigned)e; char digits[12]; unsigned count=0;
    if(e<0) line[at++]='-';
    do { digits[count++]=(char)('0'+n%10); n/=10; } while(n);
    while(count) line[at++]=digits[--count];
    static const char tries[]=" attempts=";
    for(unsigned i=0;tries[i];i++) line[at++]=tries[i];
    n=attempts; do { digits[count++]=(char)('0'+n%10); n/=10; } while(n);
    while(count) line[at++]=digits[--count];
    static const char ms[]=" waited_ms=";
    for(unsigned i=0;ms[i];i++) line[at++]=ms[i];
    uint64_t w=waited; do { digits[count++]=(char)('0'+w%10); w/=10; } while(w && count<12);
    while(count) line[at++]=digits[--count];
    line[at++]='\n'; line[at]=0; gl_debug_write(line,at);
}
static struct cm_device *open_device(struct gl_context *c,struct ciuki_w32_render3d_args *a) {
    uint64_t start=gl_now_ms();
    unsigned attempts=0;
    struct cm_device *device=0;
    for(;;) {
        open_error=0; attempts++; reply_family=0;
        device=cm_device_open(exchange,0,a);
        if(!device && reselect()) device=cm_device_open(exchange,0,a);
        if(device) selected();
        if(device || !open_transient(open_error)) break;
        /* Frozen or absent clock: the attempt count carries the same bound. */
        uint64_t now=gl_now_ms();
        if(attempts>=GL_MESA_OPEN_BOUND_MS/GL_MESA_OPEN_PAUSE_MS ||
           (start && now && now-start>=GL_MESA_OPEN_BOUND_MS)) break;
        open_pause();
        /* The lease can be revoked or replaced while waiting. */
        struct ciuki_w32_render3d_args again;
        if(!gl_mesa_lease(c,&again)) break;
        *a=again;
    }
    uint64_t end=gl_now_ms();
    open_record(device?0:open_error?open_error:-5,attempts,start && end>=start?end-start:0);
    return device;
}
/* fx-d3dsav round 2: WineD3D's D3DCAPS2_FULLSCREENGAMMA/DDCAPS2_PRIMARYGAMMA
 * (Wine 9 platform patch, adapter_gl.c): the nominated family presents device
 * gamma on its full-screen lease (cm_driver.lease_gamma), answered for the
 * current read-only capability context of DC. */
BOOL W32API w32_gl_caps_gamma(HDC dc) {
    GL_GUARD;
    struct gl_context *c=gl_current();
    struct mesa_state *m=c && c->capability && c->dc==dc ? use(c) : 0;
    /* fx-voodoo12 round 3: the board's capability context (WineD3D's second
     * adapter): its ramp is the board's own CLUT (CM_VOODOO_GAMMA), not a
     * family's lease path; not offered (round 2 gap). */
    return m && !m->voodoo && cm_device_lease_gamma(m->shared->device);
}
/* fx-d3dsav round 6 (lead decision 2026-11-23 03:25 item 1): WineD3D's
 * WINED3DCAPS2_CANRENDERWINDOWED / WINEDDCAPS2_CANRENDERWINDOWED (Wine 9
 * platform patch, adapter_gl.c and directx.c; D3DCAPS2_CANRENDERWINDOWED and
 * DDCAPS2_CANRENDERWINDOWED, "The driver is capable of rendering in windowed
 * mode."): a windowed context of the nominated family reaches the screen on
 * the GPU only when its kernel driver presents windows (cm_driver.
 * window_present; elsewhere the kernel refuses the window drawable's OPEN,
 * round 5) and the window region applies, which needs a 32 bpp screen
 * (XRGB8888; fx-glwindow: 16 bpp contexts never ask for a region).
 * Answered for the current read-only capability context of DC, as
 * gl_caps_gamma. */
BOOL W32API w32_gl_caps_window(HDC dc) {
    extern int W32API GetDeviceCaps(HDC,int);
    GL_GUARD;
    struct gl_context *c=gl_current();
    struct mesa_state *m=c && c->capability && c->dc==dc ? use(c) : 0;
    /* fx-voodoo12 round 3: the board shows windows only through the
     * xm_glide window copy (a CPU read-back into the software provider's
     * buffer), not on the GPU: not reported (the 3dfx Voodoo2 kit's Direct3D
     * driver renders full screen through the pass-through relay). */
    return m && !m->voodoo && cm_device_window_present(m->shared->device) && GetDeviceCaps(dc,12 /* BITSPIXEL */)>=24;
}
/* Private Wine capability enumeration: one bounded read-only layout query. */
BOOL W32API w32_gl_caps_format(HDC dc,int format) {
    GL_GUARD;
    PIXELFORMATDESCRIPTOR pfd;
    unsigned w,h,window;
    if(!gl_target(dc,&w,&h,&window) || !DescribePixelFormat(dc,format,sizeof(pfd),&pfd)) return 0;
    if(pfd.cStencilBits && pfd.cDepthBits!=24) return 0;
    struct ciuki_drm_info info={0};
    struct ciuki_w32_render3d_args a={.header={1,sizeof(a),W32_RENDER3D,0},
        .action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_QUERY,.width=w,.height=h,
        .format=pfd.cColorBits,.levels=pfd.cDepthBits,.bytes=sizeof(info)};
    return !exchange(0,&a,&info) && info.version==CIUKI_DRM_VERSION &&
        info.color_bits==a.format && info.depth_bits==a.levels;
}
/* fx-voodoo12 round 3: the same question for WineD3D's second adapter, the
 * 3D add-in board (Wine 9 platform patch: adapter_gl.c
 * wined3d_adapter_init_fb_cfgs and context_gl.c context_choose_pixel_format
 * on the board's adapter). Voodoo Graphics and Voodoo2 have a 16-bit depth
 * buffer that shares the aux buffer with destination alpha, and no stencil
 * (Glide3x grDepthBufferMode/grAlphaCombine; Mesa 6.2.1 drivers/glide/
 * fxapi.c fxMesaCreateContext: stencil only on Voodoo4/5), so a format
 * qualifies with 16 depth bits, no stencil and no alpha; the board renders
 * RGB565 whatever the desktop's depth. No request: the board's limits. */
BOOL W32API w32_gl_caps_format_board(HDC dc,int format) {
    GL_GUARD;
    PIXELFORMATDESCRIPTOR pfd;
    if(!DescribePixelFormat(dc,format,sizeof(pfd),&pfd)) return 0;
    return pfd.cDepthBits==16 && !pfd.cStencilBits && !pfd.cAlphaBits;
}
void *gl_mesa_context(struct gl_context *c) {
    struct mesa_state *m=c->mesa_private; return m?m->context:0;
}
int gl_mesa_window_present(struct gl_context *c) {
    struct mesa_state *m=c->mesa_private;
    return m && !m->software && !m->voodoo && c->mesa_window && !c->capability && cm_device_window_present(m->shared->device);
}
static void text(char *line,unsigned *at,const char *s);
static void number(char *line,unsigned *at,const char *key,uint64_t n);
/* fx-hlplay-gl round 2: the provider choice is permanent for the HGLRC; a
 * context left on the software provider because its window had no
 * full-screen lease at its first wglMakeCurrent says so once, with USER's
 * reason (window: not a top-level captionless popup, or hidden and not
 * sized to the full-screen mode; refused: the lease request failed, with
 * its error; size: the lease does not match the drawable; target: no USER
 * window). Not on the frame path: one bounded line per context. */
static void provider_record(struct gl_context *c) {
    char line[256]; unsigned at=0;
    text(line,&at,"[gl] provider=software reason=");
    text(line,&at,gl_mesa_lease_refusal?gl_mesa_lease_refusal:"unknown");
    number(line,&at," error=",(unsigned)(gl_mesa_lease_error<0?-gl_mesa_lease_error:gl_mesa_lease_error));
    number(line,&at," c=",(uintptr_t)c->handle);
    number(line,&at," width=",c->sw.width);
    number(line,&at," height=",c->sw.height);
    number(line,&at," bpp=",c->sw.rgb565?16:32);
    text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
}
/* q3vid: the device follows the program's lease (sdk/mesa/device.c
 * cm_device_follow): a revoke (Alt+Tab, a click on the desktop, the
 * activation of another program) and the next grant of the same mode keep
 * the HGLRC on the hardware, as a Windows ICD's context survives a
 * deactivation. One bounded record per transition. */
static void follow_text(char *line,unsigned *at,const char *s);
static void follow_number(char *line,unsigned *at,const char *key,uint64_t n);
static void lost_record(struct shared_device *s) {
    struct cm_device_status st; cm_device_state(s->device,&st);
    if(!st.lost || s->lost_logged) return;
    s->lost_logged=1;
    char line[200]; unsigned at=0;
    follow_text(line,&at,"[gl] mesa phase=lost");
    follow_number(line,&at," token=",st.token); follow_number(line,&at," generation=",st.generation);
    follow_number(line,&at," rebinds=",st.rebinds);
    follow_text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
}
static int follow(struct shared_device *s,const struct ciuki_w32_render3d_args *a) {
    lost_record(s);
    int f=cm_device_follow(s->device,a);
    struct cm_device_status st; cm_device_state(s->device,&st);
    char line[200]; unsigned at=0;
    if(st.rebinds!=s->rebinds_logged) {
        s->rebinds_logged=st.rebinds; s->lost_logged=0;
        follow_text(line,&at,"[gl] mesa phase=rebound");
        follow_number(line,&at," token=",st.token); follow_number(line,&at," generation=",st.generation);
        follow_number(line,&at," rebinds=",st.rebinds); follow_number(line,&at," replayed_bytes=",st.replayed_bytes);
    } else if(f<0 && cm_device_can_follow(s->device) && s->refused_logged!=a->token) {
        s->refused_logged=a->token;
        follow_text(line,&at,"[gl] mesa phase=rebind result=refused");
        follow_number(line,&at," token=",a->token); follow_number(line,&at," generation=",a->generation);
        follow_number(line,&at," width=",a->width); follow_number(line,&at," height=",a->height);
        follow_number(line,&at," error=",(unsigned)(st.error<0?-st.error:st.error));
    }
    if(at) { follow_text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at); }
    if(st.lost) lost_record(s);
    return f;
}
/* fx-gpuplat round 4 (lead decision D4): CIUKI_GL_SOFTWARE=softpipe makes
 * a context without a hardware lease a softpipe context of the Gallium
 * module (ciukigl-softpipe.dll) drawing into the software provider's RAM
 * back buffer (XRGB8888, c->back_color), which present.c shows as it shows
 * the fixed-function provider's frames. The buffer and size are the
 * drawable's at this bind. */
static const char gl_softpipe_reason[]="softpipe";
static int software_bind(struct gl_context *c) {
    if(c->capability || !gl_module_software_softpipe() || !c->back_color || !c->sw.width || !c->sw.height ||
       gl_module_select(GL_MODULE_FAMILY_SOFTPIPE)!=1) return 0;
    struct mesa_state *m=gl_alloc(sizeof(*m));
    if(!m) return 0;
    m->software=1;
    m->display=(struct cm_display){.driver=GL_MODULE_FAMILY_SOFTPIPE,.width=c->sw.width,.height=c->sw.height,
        .color_bits=32,.alpha_bits=c->alpha_bits?8u:0u,.depth_bits=!c->depth_bits?0u:c->depth_bits<=16?16u:24u,
        .stencil_bits=c->stencil_bits?8u:0u,.double_buffer=c->doublebuffer?1:0,.color_pitch=c->sw.width*4u,
        .framebuffer=(unsigned char *)c->back_color,.framebuffer_bytes=c->sw.width*c->sw.height*4u};
    if(m->display.stencil_bits) m->display.depth_bits=24u;
    m->context=cm_create(&m->display,gl_mesa_share_peer(c));
    if(!m->context || !cm_make_current(m->context)) {
        if(m->context) cm_destroy(m->context);
        gl_dealloc(m);
        return 0;
    }
    c->mesa_private=m;
    if(!c->doublebuffer) {
        ((void (*)(unsigned))cm_get_proc("glDrawBuffer"))(GL_FRONT);
        ((void (*)(unsigned))cm_get_proc("glReadBuffer"))(GL_FRONT);
    }
    c->path_hardware=0; c->path_reason=gl_softpipe_reason;
    gl_sw_record(c,0);
    return 1;
}
/* fx-voodoo12 round 2 (docs/design/f7-family-3dfx-voodoo.md, fx-voodoo12
 * sections 3-5): the 3dfx Voodoo Graphics / Voodoo2 add-in board. As on
 * Windows 9x with such a board, the desktop stays on the primary adapter
 * (Windows 98 Resource Kit: a secondary display must be a display adapter
 * with a secondary-display driver; the Voodoo boards are 3D-only), and a
 * GL program reaches the board through a GL that drives Glide: Mesa's
 * fxMesa opengl32 (drivers/windows/fx/fxwgl.c) or 3dfx's own ICD, both of
 * which take the board full screen. So by default a full-screen context
 * (the window holds the full-screen lease, USER's captionless top-level
 * popup) uses the board, which shows its frames through the VGA
 * pass-through relay; windowed contexts stay on the primary adapter. The
 * setting (gl_module_voodoo_mode, MESA_GLX_FX) may also send windowed
 * contexts to the board ('w': xm_glide's window copy, each frame read back
 * into the software provider's RAM buffer, which present.c shows) or keep
 * the board out ('d'). The board's request channel is the kernel owner's
 * private wire (voodoo_wire.h) under CIUKI_DRM_VOODOO_TOKEN (abi.h). */
static int voodoo_ioctl(void *opaque,unsigned request,void *data,size_t bytes) {
    struct ciuki_w32_render3d_args a={.header={1,sizeof(a),W32_RENDER3D,0},.action=CIUKI_R3D_DRM,
        .kind=CIUKI_DRM_CONTROL,.token=CIUKI_DRM_VOODOO_TOKEN,.resource=request,.bytes=(uint32_t)bytes};
    return exchange(opaque,&a,data);
}
static const char gl_voodoo_reason[]="voodoo";
static unsigned voodoo_refused_logged;
static void voodoo_record(const char *what,uint32_t device,int fullscreen,int error) {
    char line[192]; unsigned at=0;
    text(line,&at,what);
    text(line,&at," dll="); text(line,&at,gl_module_voodoo_dll(device)?gl_module_voodoo_dll(device):"none");
    text(line,&at,fullscreen?" mode=fullscreen":" mode=window");
    number(line,&at," error=",(unsigned)(error<0?-error:error));
    text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
}
/* The board as opengl32 reports it to WineD3D (gl_board_query) and binds
 * it: present (QUERY answered with a known device), a module named for it,
 * and the setting not 'd' (the 3dfx control panel's "disable"). */
static int voodoo_present(struct cm_voodoo_info *info) {
    *info=(struct cm_voodoo_info){0};
    /* QUERY needs no session (fx-voodoo12 round 3: the kernel answers the
     * memory from Glide's own detection path): ENODEV without a board. */
    return gl_module_voodoo_mode()!=GL_MODULE_VOODOO_DISABLE && !voodoo_ioctl(0,CM_VOODOO_QUERY,info,sizeof(*info)) &&
           gl_module_voodoo_dll(info->device);
}
/* fx-voodoo12 round 3: the largest drawable a capability context asks the
 * board for: 640x480, the mode every Voodoo Graphics (4 MiB) and Voodoo2
 * board opens (voodoo_modes.inc), whatever the desktop's size. */
#define VOODOO_CAPS_WIDTH 640u
#define VOODOO_CAPS_HEIGHT 480u
static int voodoo_bind(struct gl_context *c,int fullscreen) {
    /* Round 2: the process's first context, full screen (or windowed with
     * 'w'). Round 3: a context of WineD3D's second adapter (board_adapter)
     * always asks the board, whatever the primary module serves; its
     * capability context opens a windowed session without the relay. */
    if(!c->board_adapter && (c->capability || gl_module_selected())) return 0;
    if(!c->back_color || !c->sw.width || !c->sw.height) return 0;
    if(c->capability) fullscreen=0;
    int mode=gl_module_voodoo_mode();
    if(!c->board_adapter && !fullscreen && mode!=GL_MODULE_VOODOO_WINDOW) return 0;
    struct cm_voodoo_info info;
    if(!voodoo_present(&info) || gl_module_select_voodoo(info.device)!=1) return 0;
    gl_module_use_board(1);
    struct mesa_state *m=gl_alloc(sizeof(*m));
    int e=-12;
    if(m) {
        unsigned w=c->sw.width,h=c->sw.height;
        if(c->capability && w>VOODOO_CAPS_WIDTH) w=VOODOO_CAPS_WIDTH;
        if(c->capability && h>VOODOO_CAPS_HEIGHT) h=VOODOO_CAPS_HEIGHT;
        m->voodoo=1;
        m->display=(struct cm_display){.driver=GL_MODULE_FAMILY_VOODOO,.chipset=info.device,.width=w,
            .height=h,.color_bits=32,.alpha_bits=c->alpha_bits?8u:0u,.depth_bits=c->depth_bits?16u:0u,
            .stencil_bits=c->stencil_bits?8u:0u,.double_buffer=c->doublebuffer?1:0,.color_pitch=c->sw.width*4u,
            .framebuffer=(unsigned char *)c->back_color,.framebuffer_bytes=c->sw.width*c->sw.height*4u,
            .ioctl=voodoo_ioctl,.page_flip=fullscreen?1u:0u,
            /* fx-voodoo12 round 4: the module's Glide reads the 3dfx control
             * panel's keys through opengl32 (the module cannot import
             * advapi32): the Display page's refresh, gamma and swap interval
             * reach this context as they reach a Glide game. */
            .registry=gl_module_registry};
        m->context=cm_create(&m->display,0);
        e=m->context && cm_make_current(m->context)?0:-5;
    }
    if(e) {
        /* A failed board session: no context of the module exists, the
         * module is released (gl_module_release_voodoo). Round 2 contexts
         * fall back to the primary adapter's family; a second-adapter
         * context fails (gl_mesa_bind). Recorded once per process. */
        if(m && m->context) cm_destroy(m->context);
        gl_dealloc(m);
        gl_module_release_voodoo();
        gl_module_use_board(0);
        if(!voodoo_refused_logged++) voodoo_record("[gl] module refused reason=open",info.device,fullscreen,e);
        return 0;
    }
    gl_module_voodoo_created();
    c->mesa_private=m;
    if(c->capability) return 1;
    if(!c->doublebuffer) {
        ((void (*)(unsigned))cm_get_proc("glDrawBuffer"))(GL_FRONT);
        ((void (*)(unsigned))cm_get_proc("glReadBuffer"))(GL_FRONT);
    }
    voodoo_record("[gl] voodoo opened",info.device,fullscreen,0);
    c->path_hardware=1; c->path_reason=gl_voodoo_reason;
    gl_sw_record(c,0);
    return 1;
}
/* fx-voodoo12 round 3: WineD3D's second adapter (gl_board_query): the
 * board's PCI device (out[0]), revision (out[1]), frame-buffer and texture
 * memory in bytes (out[2], out[3]: FBI and TMU 0, the memory Glide's
 * grSstQueryHardware reports) when a board is present and the setting does
 * not disable it; FALSE otherwise. One QUERY, no session. */
BOOL W32API w32_gl_board_query(DWORD *out) {
    GL_GUARD;
    struct cm_voodoo_info info;
    if(!out || !voodoo_present(&info)) return 0;
    out[0]=info.device; out[1]=info.revision; out[2]=info.fbi_mb<<20; out[3]=info.tmu_mb[0]<<20;
    return 1;
}
int gl_mesa_bind(struct gl_context *c) {
    struct ciuki_w32_render3d_args a={0};
    struct mesa_state *m=use(c);
    if(m && (m->software || m->voodoo)) return cm_make_current(m->context)?1:-1;
    if(!m && c->mesa_selected) return c->capability || c->board_adapter?-1:0;
    c->mesa_selected=1;
    /* fx-voodoo12 round 3: a second-adapter context is the board's or
     * nothing (never the primary family's, never the software provider). */
    if(c->board_adapter) {
        int window=1;
        if(!c->capability) {
            int leased=gl_mesa_lease(c,&a);
            window=!leased || c->mesa_window;
        }
        if(!voodoo_bind(c,!window)) return -1;
        if(!c->capability && c->mesa_window) gl_mesa_window_refused(c,0);
        return 1;
    }
    if(c->capability) {
        if(m) return cm_make_current(m->context)?1:-1;
        /* Query the nominated driver for this DC's color/depth configuration. */
        a.width=c->sw.width;a.height=c->sw.height;a.format=c->sw.rgb565?16:32;a.levels=c->depth_bits;
        reply_family=0;
        struct cm_device *device=cm_device_probe(exchange,0,&a);
        if(!device && reselect()) device=cm_device_probe(exchange,0,&a);
        if(!device) return -1;
        selected();
        struct shared_device *local=gl_alloc(sizeof(*local));
        m=gl_alloc(sizeof(*m));
        if(!local || !m) { gl_dealloc(local);gl_dealloc(m);cm_device_close(device);return -1; }
        local->device=device;local->refs=1;m->shared=local;
        m->context=cm_device_context(device,0,c->doublebuffer,c->alpha_bits,c->stencil_bits);
        if(!m->context) { cm_device_close(device);gl_dealloc(local);gl_dealloc(m);return -1; }
        c->mesa_private=m;return 1;
    }
    int leased=gl_mesa_lease(c,&a);
    /* fx-voodoo12 round 2: the first context of a process with a board
     * (voodoo_bind); a window drawable's GPU region goes back, the window
     * shows the RAM copy. */
    if(!m && !shared) {
        int window=!leased || c->mesa_window;
        if(voodoo_bind(c,!window)) {
            if(c->mesa_window) gl_mesa_window_refused(c,0);
            return 1;
        }
    }
    if(!leased) {
        if(!m && software_bind(c)) return 1;
        if(!m) provider_record(c);
        /* q3vid: a hardware context whose lease is momentarily gone (the
         * program deactivated, or the mode being set again) stays current;
         * its work is discarded until the lease returns. */
        if(m && cm_device_can_follow(m->shared->device)) { lost_record(m->shared); return cm_make_current(m->context)?1:-1; }
        return m?-1:0;
    }
    if(m) {
        int f=follow(m->shared,&a);
        if(f<0 || !cm_make_current(m->context)) return -1;
        /* fx-d3dsav round 2: the ramp once the device follows the lease. */
        if(f) gl_mesa_gamma_lease(c,a.token,a.generation,cm_device_lease_gamma(m->shared->device));
        return 1;
    }
    if(shared && follow(shared,&a)<0) return 0;
    int fresh=!shared;
    if(fresh) {
        gl_hw_coherent(c); gl_hw_close(c);
        struct cm_device *device=open_device(c,&a);
        /* fx-d3dsav round 5: a refused window drawable stays on the software
         * provider; its region goes back and the choice is recorded once. */
        if(!device) {
            if(c->mesa_window) { gl_mesa_window_refused(c,open_error?open_error:-5); provider_record(c); }
            return 0;
        }
        shared=gl_alloc(sizeof(*shared));
        if(!shared) { cm_device_close(device); return 0; }
        shared->device=device;
    }
    m=gl_alloc(sizeof(*m));
    if(m) {
        m->context=cm_device_context(shared->device,gl_mesa_share_peer(c),c->doublebuffer,c->alpha_bits,c->stencil_bits);
        m->shared=shared;
    }
    if(!m || !m->context) {
        gl_dealloc(m);
        if(fresh) { cm_device_close(shared->device); gl_dealloc(shared); shared=0; }
        return 0;
    }
    shared->refs++; c->mesa_private=m;
    gl_mesa_gamma_lease(c,a.token,a.generation,cm_device_lease_gamma(shared->device)); /* fx-d3dsav round 2 */
    gl_hw_close(c);
    if(!c->doublebuffer) {
        ((void (*)(unsigned))cm_get_proc("glDrawBuffer"))(GL_FRONT);
        ((void (*)(unsigned))cm_get_proc("glReadBuffer"))(GL_FRONT);
    }
    /* fx-glqual: the selection record follows the provider. The classic
     * encoder's record at wglCreateContext (often software while the lease's
     * admission was still in progress, upd12p) was the last word in the log
     * for a context that rendered on Mesa's hardware path all along. */
    if(c->path_reason!=gl_mesa_reason || !c->path_hardware) {
        c->path_hardware=1; c->path_reason=gl_mesa_reason;
        gl_sw_record(c,0);
    }
    return 1;
}
/* fx-d3dsav: GL errors of a rendering context, the "no GL errors" evidence
 * of Direct3D over WineD3D (whose checkGLcall reads glGetError after its GL
 * calls while the d3d ERR channel is on, the Wine default) and of any GL
 * program. The first error of a context is recorded with its value, the
 * total once at context close; capability contexts (Wine's caps probing,
 * which tolerates errors by design) are not counted. */
static void error_record(struct gl_context *c,struct mesa_state *m,unsigned value) {
    if(c->capability || !value || ++m->gl_errors!=1) return;
    char line[256]; unsigned at=0;
    text(line,&at,"[gl] mesa error="); number(line,&at,"",value);
    number(line,&at," c=",(uintptr_t)c->handle);
    text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
}
void gl_mesa_close(struct gl_context *c) {
    struct mesa_state *m=use(c); if(!m) return;
    if(m->software || m->voodoo) { cm_destroy(m->context); c->mesa_private=0; gl_dealloc(m); return; }
    if(m->gl_errors) {
        char line[256]; unsigned at=0;
        number(line,&at,"[gl] mesa errors=",m->gl_errors); number(line,&at," c=",(uintptr_t)c->handle);
        text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
    }
    cm_destroy(m->context); c->mesa_private=0;
    if(!--m->shared->refs) {
        cm_device_close(m->shared->device); if(shared==m->shared) shared=0; gl_dealloc(m->shared);
    }
    gl_dealloc(m);
}
void gl_mesa_unbind(struct gl_context *c) {
    struct mesa_state *m=use(c);
    if(m) { if(!c->capability) (void)cm_finish(m->context); (void)cm_make_current(NULL); }
}
int gl_mesa_share(struct gl_context *s,struct gl_context *d) {
    if(s->capability || d->capability) return 0;
    struct mesa_state *src=s->mesa_private,*dst=use(d);
    if(!dst) return 1;
    if(src && (src->software || dst->software)) return src->software && dst->software && cm_share(dst->context,src->context);
    if(src && (src->voodoo || dst->voodoo)) return src->voodoo && dst->voodoo && cm_share(dst->context,src->context);
    return src && src->shared==dst->shared && cm_share(dst->context,src->context);
}
int gl_mesa_dispatch(struct gl_context *c,unsigned id,const union gl_arg *a,union gl_arg *result) {
    if(!c->mesa_private) return 0;
    /* fx-voodoo12 round 3: the generated cases keep one entry cache per
     * module slot (mesa_dispatch.inc, sdk/mesa/generate_dispatch.py). */
    const unsigned dispatch_slot=gl_mesa_board(c)?1u:0u;
    if(c->capability && (id==ID_glBegin || id==ID_glDrawArrays || id==ID_glDrawElements ||
        id==ID_glRectd || id==ID_glRectdv || id==ID_glRectf || id==ID_glRectfv ||
        id==ID_glRecti || id==ID_glRectiv || id==ID_glRects || id==ID_glRectsv ||
        id==ID_glEvalMesh1 || id==ID_glEvalMesh2 || id==ID_glReadPixels ||
        id==ID_glClear || id==ID_glDrawPixels || id==ID_glCopyPixels || id==ID_glBitmap ||
        id==ID_glCopyTexImage1D || id==ID_glCopyTexImage2D || id==ID_glCopyTexSubImage1D ||
        id==ID_glCopyTexSubImage2D || id==ID_glCallList || id==ID_glCallLists)) {
        gl_error(c,GL_INVALID_OPERATION);return 1;
    }
    struct mesa_state *m=use(c);
    if(!cm_make_current(m->context)) { gl_error(c,GL_INVALID_OPERATION); return 1; }
    if(id==ID_glGetError && c->error) { result->i=c->error; c->error=0; error_record(c,m,(unsigned)result->i); return 1; }
    switch(id) {
#include "mesa_dispatch.inc"
    default: cm_error(GL_INVALID_OPERATION); break;
    }
    if(id==ID_glGetError) error_record(c,m,(unsigned)result->i);
    struct cm_cost cost; cm_get_cost(m->context,&cost);
    if(cost.error) cm_error(GL_INVALID_OPERATION);
    if(!c->mesa_independent_planes && (id==ID_glFlush || id==ID_glFinish)) {
        int buffer=GL_BACK;
        ((void (*)(unsigned,int *))cm_get_proc("glGetIntegerv"))(GL_DRAW_BUFFER,&buffer);
        /* A softpipe frame reaches the window through the software
         * presenter (gl_present shows the RAM buffer it drew into). */
        if((buffer==GL_FRONT || buffer==GL_FRONT_AND_BACK) && !(m->software || m->voodoo?gl_present(c,1):gl_mesa_present(c,1)))
            cm_error(GL_INVALID_OPERATION);
    }
    return 1;
}
static void text(char *line,unsigned *at,const char *s) {
    while(*s && *at<245) line[(*at)++]=*s++;
}
static void number(char *line,unsigned *at,const char *key,uint64_t n) {
    text(line,at,key); char digits[24]; unsigned count=0;
    do { digits[count++]=(char)('0'+n%10); n/=10; } while(n);
    while(count && *at<245) line[(*at)++]=digits[--count];
}
static void follow_text(char *line,unsigned *at,const char *s) {
    while(*s && *at<195) line[(*at)++]=*s++;
}
static void follow_number(char *line,unsigned *at,const char *key,uint64_t n) {
    follow_text(line,at,key); char digits[24]; unsigned count=0;
    do { digits[count++]=(char)('0'+n%10); n/=10; } while(n);
    while(count && *at<195) line[(*at)++]=digits[--count];
}
/* fx-gpuplat round 4: a softpipe context of the software provider (D4):
 * its frames take the software presenter's path, so swap control is that
 * provider's timed wait (swap_control.c), not a device's. */
int gl_mesa_software(struct gl_context *c) {
    struct mesa_state *m=c->mesa_private;
    return m && m->software;
}
int gl_mesa_swap_control(struct gl_context *c) {
    struct mesa_state *m=use(c);
    return m && cm_swap_control(m->context);
}
int gl_mesa_swap_interval(struct gl_context *c,int interval) {
    struct mesa_state *m=use(c);
    return m && !cm_set_swap_interval(m->context,interval);
}
int gl_mesa_present(struct gl_context *c,int front) {
    struct mesa_state *m=use(c); if(!m) return -1;
    if(m->voodoo) {
        /* fx-voodoo12 round 2: the board's swap (grBufferSwap). The module
         * answers 1 when the board shows the frame itself (the session
         * holds the pass-through relay: nothing to present here), 0 when it
         * copied the frame into the RAM buffer it was created on (the
         * window copy, or a full-screen session whose relay was refused):
         * -2 tells present.c to show that buffer. A drawable that changed
         * size since the bind is refused, as softpipe's. */
        if((unsigned char *)c->back_color!=m->display.framebuffer || c->sw.width!=m->display.width ||
           c->sw.height!=m->display.height) {
            if(!m->software_refused++) {
                char line[96]; unsigned at=0;
                text(line,&at,"[gl] voodoo resized drawable refused");
                number(line,&at," c=",(uintptr_t)c->handle); text(line,&at,"\n"); line[at]=0;
                gl_debug_write(line,at);
            }
            return 0;
        }
        int e=(front || !c->doublebuffer)?cm_finish(m->context):cm_swap(m->context);
        if(e<0) return 0;
        m->frames++;
        return e==1?1:-2;
    }
    if(m->software) {
        /* A softpipe frame lands in the RAM back buffer it was created on;
         * -2 tells present.c to show that buffer. A drawable that changed
         * size (or buffer) since the bind keeps the context's size: the
         * frame is refused, recorded once. */
        if((unsigned char *)c->back_color!=m->display.framebuffer || c->sw.width!=m->display.width ||
           c->sw.height!=m->display.height) {
            if(!m->software_refused++) {
                char line[96]; unsigned at=0;
                text(line,&at,"[gl] softpipe resized drawable refused");
                number(line,&at," c=",(uintptr_t)c->handle); text(line,&at,"\n"); line[at]=0;
                gl_debug_write(line,at);
            }
            return 0;
        }
        int e=(front || !c->doublebuffer)?cm_finish(m->context):cm_swap(m->context);
        if(e) return 0;
        m->frames++;
        return -2;
    }
    struct ciuki_w32_render3d_args lease={0};
    if(!gl_mesa_lease(c,&lease)) { lost_record(m->shared); return 0; }
    int f=follow(m->shared,&lease);
    if(f<0) return 0;
    /* fx-d3dsav round 2: a new GDI ramp or a new grant reaches the colormap. */
    if(f) gl_mesa_gamma_lease(c,lease.token,lease.generation,cm_device_lease_gamma(m->shared->device));
    unsigned source=c->mesa_present_source;
    int e=(source || front || !c->doublebuffer)?cm_finish(m->context):cm_swap(m->context);
    if(!e && source && !front && c->doublebuffer && cm_swap_control(m->context))
        e=cm_wait_swap(m->context);
    if(!f) {
        /* q3vid: the new lease is still activating (its DRM_OPEN answered
         * EBUSY) or went again: this frame went nowhere, the next present
         * asks again. */
        struct cm_cost now; cm_get_cost(m->context,&now); m->previous=now;
        return 1;
    }
    if(!e && c->mesa_window) {
        /* fx-glwindow: the DRI1 windowed swap; the first one tells the
         * desktop the region now shows GPU frames. */
        unsigned out[4]={0,0,0,0};
        e=cm_device_present_window(m->shared->device,source==GL_BACK?CIUKI_DRM_BACK:CIUKI_DRM_FRONT,out);
        if(!e && !m->window_swapping) { gl_mesa_window_swapping(c); m->window_swapping=1; }
    } else if(!e && !source && cm_flipped(m->context)) {
        /* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.10): the
         * module page-flips this full-screen lease's planes; the swap's
         * DRM FLIP showed the frame (front-buffer drawing is on the shown
         * page), and the kernel refuses PRESENT for such a client. */
    } else if(!e) e=source ? cm_device_present_plane(m->shared->device,
        source==GL_FRONT?CIUKI_DRM_FRONT:CIUKI_DRM_BACK) : cm_device_present(m->shared->device);
    struct cm_cost now; cm_get_cost(m->context,&now);
    if(e || now.error) return 0;
    c->hardware_draws+=now.draws-m->previous.draws;
    c->software_draws+=now.software_spans-m->previous.software_spans;
    m->frames++;
    m->fallback|=now.fallback_mask;
    uint64_t clock=gl_now_ms();
    if (!m->window_ms && clock) {
        m->window_ms=clock;m->window_cost=m->previous;m->window_frames=m->frames-1;
        m->fallback=now.fallback_mask;
    }
    if (clock && clock-m->window_ms>=1000) {
        char line[256]; unsigned at=0;
        text(line,&at,"[gl] second");
        number(line,&at," ms=",clock-m->window_ms);
        number(line,&at," frames=",m->frames-m->window_frames);
        number(line,&at," submissions=",now.submissions-m->window_cost.submissions);
        number(line,&at," software_spans=",now.software_spans-m->window_cost.software_spans);
        number(line,&at," vertex_bytes=",now.vertex_bytes-m->window_cost.vertex_bytes);
        number(line,&at," upload_bytes=",now.upload_bytes-m->window_cost.upload_bytes);
        number(line,&at," fallback=",m->fallback);
        text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
        m->window_ms=clock;m->window_frames=m->frames;m->window_cost=now;m->fallback=0;
    }
    /* fx-q3mesa2: the owner's hardware runs need the software-fallback and
     * batching figures without setting CIUKI_GL_CENSUS: frames 1 and 60 and
     * every 600th go to the kernel log by default (one bounded line; the
     * figures are for that one frame). The census keeps its 60-frame rate. */
    if(m->frames==1 || m->frames==60 || m->frames%600==0 || (c->census && m->frames%60==0)) {
        char line[256]; unsigned at=0;
        text(line,&at,c->census?"MESA_FRAME":"[gl] mesa");
        number(line,&at," frame=",m->frames);
        number(line,&at," submissions=",now.submissions-m->previous.submissions);
        number(line,&at," draws=",now.draws-m->previous.draws);
        number(line,&at," software_spans=",now.software_spans-m->previous.software_spans);
        number(line,&at," command_bytes=",now.command_bytes-m->previous.command_bytes);
        number(line,&at," vertex_bytes=",now.vertex_bytes-m->previous.vertex_bytes);
        number(line,&at," upload_bytes=",now.upload_bytes-m->previous.upload_bytes);
        number(line,&at," fallback=",now.fallback_mask);
        text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
    }
    m->previous=now;
    return 1;
}
void gl_mesa_shutdown(void) { cm_platform_shutdown(); }
#endif
