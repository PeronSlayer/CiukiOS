/* SPDX-License-Identifier: MIT
 * Shared WGL-to-static-Mesa bridge. Device nomination and all chip code are
 * behind the copied device protocol and sdk/mesa's adapter registry. */
#define GL_MESA_IMPLEMENTATION 1   /* fx-voodoo12 round 3: this unit sets the module slot itself */
#include "internal.h"
#include "fast.h"
#include "mesa.h"
#if defined(W32_HOST_MODEL) && !defined(CIUKI_MESA_HOST)
/* Existing provider fixtures supply their own simulated GL driver. The real
 * Mesa/DRM fixture opts into the production bridge with CIUKI_MESA_HOST. */
BOOL W32API w32_gl_caps_format(HDC dc,int format) { (void)dc;(void)format;return 0; }
BOOL W32API w32_gl_screen_format(HDC dc,int format) { (void)dc;(void)format;return 0; }
BOOL W32API w32_gl_caps_gamma(HDC dc) { (void)dc;return 0; }
BOOL W32API w32_gl_caps_window(HDC dc) { (void)dc;return 0; }
BOOL W32API w32_gl_caps_generation(DWORD *out) { (void)out;return 0; } /* fx-d3dbeta */
int W32API w32_gl_caps_recorded_window(DWORD bits) { (void)bits;return -1; } /* fx-d3dbeta */
DWORD W32API w32_gl_caps_probes(DWORD *last) { if(last) *last=0;return 0; } /* fx-d3dbeta */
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
void **gl_mesa_fast_entries(struct gl_context *c) { (void)c; return 0; }
int gl_mesa_window_16bit_family(struct gl_context *c) { (void)c; return 0; }
int gl_mesa_present_planes(struct gl_context *c) { (void)c; return 1; }
uint32_t gl_mesa_agp_bytes(void) { return 0; }
BOOL W32API w32_gl_board_query(DWORD *out) { (void)out; return 0; }
BOOL W32API w32_gl_caps_format_board(HDC dc,int format) { (void)dc;(void)format;return 0; }
#else
#include "../../mesa/device.h"
#include "module.h"
#include "drm_backoff.h"   /* fx-r300 c23 */
#include "board.h"   /* fx-integfix6 (DM12): a 3D add-in board only through its adapter */
/* fx-d3d89 round 3: present_plane, the device's family presents a selected
 * plane (gl_mesa_present_planes). */
struct shared_device { struct cm_device *device; unsigned refs; int lost_logged; unsigned rebinds_logged; uint32_t refused_logged;
    unsigned present_plane, agp_bytes; };
struct mesa_state {
    struct shared_device *shared;
    struct cm_context *context;
    struct cm_cost previous,window_cost;
    struct cm_texture_stats texture_previous;
    unsigned frames,window_frames,fallback;
    uint64_t window_ms;
    unsigned window_swapping; /* fx-glwindow: the desktop was told of the first windowed swap */
    unsigned gl_errors; /* fx-d3dsav: nonzero glGetError answers of a rendering context */
    unsigned error_reported; /* fx-d3dbeta round 2: glGetError answered the sticky device error (gl_mesa_dispatch) */
    struct cm_cost reported; /* the device's cost record at that answer */
    /* fx-gpuplat round 4 (lead decision D4): a softpipe context of the
     * software provider (CIUKI_GL_SOFTWARE=softpipe): no device, its frames
     * land in the context's RAM back buffer, which present.c shows. */
    unsigned software, software_refused;
    /* fx-voodoo12 round 2: a context of the 3D add-in board's module
     * (board_bind): no device, the module's own session with the board.
     * fx-integfix6: identity is the board's adapter answer (board.h). */
    unsigned board;
    struct gl_board identity;
    struct cm_display display;
};
static struct shared_device *shared;
/* The probe has no heap. Only a successful OPEN of the shared display
 * device grants nonlocal storage. Its last close retires the grant. */
uint32_t gl_mesa_agp_bytes(void) {
    GL_GUARD;
    return shared ? shared->agp_bytes : 0;
}
/* fx-voodoo12 round 3 (module.h): the boundary calls that follow go to the
 * module of this context's adapter (the board's slot for a board context,
 * the primary adapter's otherwise). */
static struct mesa_state *use(struct gl_context *c) {
    struct mesa_state *m=c?c->mesa_private:0;
    gl_module_use_board(m && m->board);
    return m;
}
static int resize_drawable(struct gl_context *c,struct mesa_state *m) {
    if(m->display.width==c->sw.width && m->display.height==c->sw.height) return 1;
    if(cm_resize(m->context,c->sw.width,c->sw.height)) return 0;
    m->display.width=c->sw.width; m->display.height=c->sw.height;
    return 1;
}
int gl_mesa_board(struct gl_context *c) {
    struct mesa_state *m=c?c->mesa_private:0;
    return m && m->board;
}
/* fx-d3d89 round 3: may C present a selected plane (context.c
 * w32_gl_present_source)? A device context only when its family does
 * (plane_capability at the device's OPEN; a followed lease is the same
 * family's). The board and softpipe contexts present their own buffer and
 * keep their earlier answer. */
int gl_mesa_present_planes(struct gl_context *c) {
    struct mesa_state *m=c?c->mesa_private:0;
    if(!m) return 0;
    return m->board || m->software || (m->shared && m->shared->present_plane);
}
/* fx-glfast round 2 (F2, fast.h): the fast-call entry table of C's module,
 * only while the boundary calls go to that module. The generated thunks
 * resolve through gl_mesa_current_proc and gl_mesa_dispatch through use(),
 * so the two agree after every call that arms; an entry point resolved with
 * the boundary on the other module is refused here instead of kept. */
void **gl_mesa_fast_entries(struct gl_context *c) {
    const unsigned slot=gl_mesa_board(c)?1u:0u;
    return (unsigned)gl_module_board_active()==slot ? gl_fast_entries(slot) : 0;
}
void *gl_mesa_current_proc(const char *name) {
    (void)use(gl_current());
    return gl_module_get_proc(name);
}
static int open_error; /* fx-q3native: the kernel's answer to the last DRM_OPEN */
static int query_error; /* fx-gtad3d round 2: the kernel's answer to the last DRM_QUERY */
static uint32_t reply_family; /* fx-gpuplat round 4: the family of the last DRM OPEN/QUERY reply */
/* fx-d3dbeta: the display generation the last DRM OPEN/QUERY reply named
 * (ciuki_drm_info.generation, the kernel's frame-buffer generation: a mode
 * change starts a new one). */
static uint32_t reply_generation;
/* fx-d3dbeta: the last kernel error of the current capability probe (any
 * request; 0 when every request was answered). */
static int probe_error;
/* fx-d3d89 round 3: the flags of the last answered DRM OPEN (abi.h
 * ciuki_drm_info.flags; none from a record of an earlier SDK's size). */
static uint32_t open_flags,open_agp_bytes;
/* fx-r300 c23 (drm_backoff.h): EAGAIN repeated by libdrm pauses here. */
static struct gl_drm_backoff drm_backoff;
static void gate_pause(unsigned ms);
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
    unsigned pause=gl_drm_backoff_ms(&drm_backoff,a,e);
    if(pause) gate_pause(pause);
    if(a->kind==CIUKI_DRM_OPEN) open_error=e;
    if(a->kind==CIUKI_DRM_QUERY) query_error=e;
    if(e) probe_error=e; /* fx-d3dbeta */
    if(!e && a->kind==CIUKI_DRM_OPEN) {
        const struct ciuki_drm_info *info=a->bytes==sizeof(*info)?payload:NULL;
        open_flags=info?info->flags:0;
        open_agp_bytes=info?info->agp_texture_bytes:0;
    }
    if(!e && payload && (a->kind==CIUKI_DRM_OPEN || a->kind==CIUKI_DRM_QUERY) &&
       a->bytes==sizeof(struct ciuki_drm_info)) {
        reply_family=((const struct ciuki_drm_info *)payload)->driver;
        reply_generation=((const struct ciuki_drm_info *)payload)->generation; /* fx-d3dbeta */
    }
    return e;
}
/* fx-gpuhist round 21: one metadata QUERY of the display at the desktop's size (never a client, never a layout that
 * reserves anything): the kernel names the family that owns the display (ciuki_drm_info.driver, which exchange()
 * also records for reselect()). 0 with *family set, or the kernel's negative errno. */
static int query_family(unsigned width,unsigned height,unsigned bits,unsigned depth,uint32_t *family) {
    struct ciuki_drm_info info={0};
    struct ciuki_w32_render3d_args a={.header={1,sizeof(a),W32_RENDER3D,0},.action=CIUKI_R3D_DRM,
        .kind=CIUKI_DRM_QUERY,.width=width,.height=height,.format=bits,.levels=depth,.bytes=sizeof(info)};
    int e=exchange(0,&a,&info);
    if(e) return e;
    if(info.version!=CIUKI_DRM_VERSION) return -22;
    *family=info.driver;
    return 0;
}
/* fx-gpuhist round 17's gl_mesa_lease_555_family is gone in round 25: present.c gl_mesa_lease no longer refuses a 5:5:5
 * lease (the kernel converts the frame's layout, drm.c drm_present_convert). */
/* fx-gpuhist round 21 (lead decision 1): may a window of a 15/16-bit desktop take the GPU window region? Only a family
 * that renders at the desktop's own depth and format (module.h gl_module_window16: the Riva 128 and the ViRGE, whose kernel
 * sessions admit no other 16-bit mode, and, round 22, the Savage, whose 16 bpp mode is always R5G6B5). The answer of a
 * definitive QUERY is kept per desktop size (a hardware context asks again at every present); a refusal that may be
 * transient (EBUSY, ETIMEDOUT, EAGAIN) is not kept. */
static int open_transient(int e);
static struct { unsigned width,height; int answer; } window16;
int gl_mesa_window_16bit_family(struct gl_context *c) {
    DWORD mode[4]={0,0,0,0};
    uint32_t family=0;
    (void)c;
    if(!gl_screen_mode(mode) || mode[2]!=16 || !mode[0] || !mode[1]) return 0;
    if(window16.answer && window16.width==mode[0] && window16.height==mode[1]) return window16.answer>0;
    int e=query_family(mode[0],mode[1],16,16,&family);
    int ok=!e && gl_module_window16(family);
    if(!e || !open_transient(e)) { window16.width=mode[0]; window16.height=mode[1]; window16.answer=ok?1:-1; }
    return ok;
}
/* fx-integfix6 (board.h): the gate a board adapter's private requests take. */
int gl_mesa_render3d(struct ciuki_w32_render3d_args *a,void *payload) { return exchange(0,a,payload); }
/* fx-gpuplat round 4 (module.h, lead decision D1): the module that serves
 * the family the kernel names; its DRM OPEN/QUERY reply names the family
 * (ciuki_drm_info.driver, recorded by exchange()). A successful attempt fixes
 * the module for the process.
 * fx-i740 round 6 (lead decision, option (a), amending D1): as Windows 98's
 * opengl32 reads the ICD the display driver registered (the OpenGLDrivers
 * value, e.g. Intel's i740 gfx.inf line 348) before its one DrvCreateContext,
 * the first device of a process asks the kernel which family serves the
 * request with one read-only DRM QUERY and selects that family's module
 * before its one OPEN (or capability probe): no OPEN is refused and closed
 * by a module that has no cm_driver for the family. Once a module is
 * selected no QUERY is added. If the QUERY itself fails, the D1 attempt
 * below still applies: the module in use tries, and when its refused reply
 * names a module family the attempt is repeated once through that DLL. */
static void preselect(const struct ciuki_w32_render3d_args *request) {
    if(gl_module_selected()) return;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=*request;
    a.header=(struct ciuki_w32_header){1,sizeof(a),W32_RENDER3D,0};
    a.action=CIUKI_R3D_DRM; a.kind=CIUKI_DRM_QUERY; a.bytes=sizeof(info);
    reply_family=0;
    if(exchange(0,&a,&info) || !reply_family) return;
    (void)gl_module_select(reply_family);
}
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
static void open_pause(void) { gate_pause(GL_MESA_OPEN_PAUSE_MS); }
static void gate_pause(unsigned ms) {
#ifdef W32_HOST_MODEL
    extern void gl_test_pause_ms(unsigned) __attribute__((weak));
    if(gl_test_pause_ms) gl_test_pause_ms(ms);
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
    if(sleep) sleep(ms);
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
/* fx-d3d89 round 3: does the family of the device just opened (or followed)
 * present a selected plane? Its kernel driver says so in the OPEN reply
 * (abi.h CIUKI_DRM_INFO_PRESENT_PLANE), or its module does it itself
 * (module.h gl_module_presents_planes). */
static unsigned plane_capability(void) {
    return (open_flags&CIUKI_DRM_INFO_PRESENT_PLANE) || gl_module_presents_planes(reply_family);
}
static struct cm_device *open_device(struct gl_context *c,struct ciuki_w32_render3d_args *a) {
    uint64_t start=gl_now_ms();
    unsigned attempts=0;
    struct cm_device *device=0;
    preselect(a);
    for(;;) {
        open_error=0; attempts++; reply_family=0; open_flags=open_agp_bytes=0;
        device=cm_device_open(exchange,0,a);
        if(!device && reselect()) device=cm_device_open(exchange,0,a);
        /* fx-gpuhist round 21 (lead decision 2): a process whose first context is a window drawable. The classic
         * adapter's plain OPEN of a family it has no driver for is refused by the kernel for want of the family's
         * windowed request (ViRGE, Riva 128), so no reply named the family. A metadata QUERY of the display
         * names it (the same request a lease-first process answers its selection with); the OPEN is then
         * repeated through the family's module, which asks for the windowed session itself. */
        if(!device && !reply_family && c->mesa_window && !gl_module_selected()) {
            DWORD mode[4]={0,0,0,0};
            uint32_t family=0;
            if(gl_screen_mode(mode) && mode[0] && mode[1] && (mode[2]==16 || mode[2]==32) &&
               !query_family(mode[0],mode[1],mode[2],c->depth_bits,&family) && reselect())
                device=cm_device_open(exchange,0,a);
        }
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
     * adapter): its ramp is the board's own CLUT (its adapter's private
     * channel), not a family's lease path; not offered (round 2 gap). */
    return m && !m->board && cm_device_lease_gamma(m->shared->device);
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
 * gl_caps_gamma. fx-gpuhist round 25 (lead decision 8): on a 16 bpp desktop
 * too, for a family whose hardware renders windows at the desktop's 16-bit
 * depth (gl_mesa_window_16bit_family, module.h gl_module_window16: the same
 * answer the window branch of present.c gl_mesa_lease gives a windowed
 * context), as the Windows 98 drivers of these chips reported
 * D3DCAPS2_CANRENDERWINDOWED at 16 bpp. 5:5:5 desktops are 16 bpp to user32;
 * the kernel converts between the 5:6:5 and 5:5:5 layouts (drm.c, round 25). */
BOOL W32API w32_gl_caps_window(HDC dc) {
    extern int W32API GetDeviceCaps(HDC,int);
    GL_GUARD;
    struct gl_context *c=gl_current();
    struct mesa_state *m=c && c->capability && c->dc==dc ? use(c) : 0;
    /* fx-voodoo12 round 3: a board shows windows only through its
     * module's window copy (a CPU read-back into the software provider's
     * buffer), not on the GPU: not reported (a pass-through board's own
     * Direct3D driver renders full screen through the relay). */
    if(!m || m->board || !cm_device_window_present(m->shared->device)) return 0;
    int bits=GetDeviceCaps(dc,12 /* BITSPIXEL */);
    return bits>=24 || (bits==16 && gl_mesa_window_16bit_family(c));
}
/* fx-d3dbeta (lead decision 2 of 2026-12-19, the probe cost): the answer of
 * the process's capability probes, kept for the display generation it was
 * asked in. Since fx-drmrender a probe of a family with a render node opens
 * a render client, and on i915 and radeon without the KMS provider and on
 * vmwgfx that client's reservation loads the family's Linux module and its
 * close unloads it (src/kernel/drivers/video/drm/drm.h). WineD3D asks it at
 * every adapter creation (Direct3DCreate8/9, Wine's DirectDraw) and the
 * authored DirectDraw at the first GetCaps of every object (ddraw glcaps.c).
 * Windows' DirectDraw reads DDCAPS2_CANRENDERWINDOWED from the HAL
 * information its display driver reported (DrvGetDirectDrawInfo: DD_HALINFO,
 * "the capabilities of the hardware and driver", its ddCaps and
 * lpD3DGlobalDriverData; Microsoft Learn, winddi.h and ddrawint.h), not by
 * creating a 3D context per object; no Microsoft Learn page states when the
 * driver is asked again. Here that information
 * is the capability probe's, so it is kept per display generation: the
 * kernel's frame-buffer generation (ciuki_drm_info.generation), which every
 * mode change replaces. A capability context that binds records it (the
 * family, and whether its kernel driver presents windows); the authored
 * DirectDraw reads it through gl_caps_recorded_window while the generation
 * is still the current one, and WineD3D keys its adapter cache on
 * gl_caps_generation (Wine 9 platform patch, adapter_gl.c). A refused probe
 * records nothing here. Its callers keep a refusal of their own only when
 * gl_caps_probes reports it final: a refusal the kernel gave as EBUSY,
 * ETIMEDOUT or EAGAIN (open_transient, as for window16 above), or a local
 * allocation or Mesa context failure, may not hold for the next probe. */
static struct {
    unsigned valid,window;
    uint32_t generation,levels;
} caps_record;
static void text(char *line,unsigned *at,const char *s);
static void number(char *line,unsigned *at,const char *key,uint64_t n);
/* Capability probes (capability-context binds that asked the kernel) of the
 * process, and the last one's result: 0 ready, 1 refused (final), 2 refused
 * (may be transient). Host tests read them, the log line below shows them on
 * hardware. */
unsigned gl_mesa_caps_probes;
static unsigned caps_last;
#define CAPS_READY 0
#define CAPS_REFUSED 1
#define CAPS_TRANSIENT 2
static void caps_probe_record(int result,const struct ciuki_w32_render3d_args *a) {
    static const char *const results[]={"ready","refused","transient"};
    char line[160]; unsigned at=0;
    gl_mesa_caps_probes++; caps_last=(unsigned)result;
    text(line,&at,"[gl] mesa phase=caps result="); text(line,&at,results[result]);
    number(line,&at," generation=",reply_generation); number(line,&at," family=",reply_family);
    number(line,&at," size=",a->width); number(line,&at,"x",a->height); number(line,&at,"x",a->format);
    number(line,&at," depth=",a->levels); number(line,&at," probes=",gl_mesa_caps_probes);
    text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
}
/* The current display generation, as a read-only DRM QUERY names it (no
 * client, nothing reserved; drm.c QUERY: EINVAL above the frame buffer,
 * EACCES without an admission): at the current mode's extent and colour
 * depth, with the depth buffer the last capability probe used, else 16 and
 * then 24 bits (every family's own formats include one of them). */
static int caps_generation_now(uint32_t *generation) {
    DWORD mode[4]={0,0,0,0};
    if(!gl_screen_mode(mode) || !mode[0] || !mode[1]) return 0;
    unsigned format=mode[2]==15 || mode[2]==16 ? 16u : mode[2]==24 || mode[2]==32 ? 32u : 0u;
    if(!format) return 0;
    const unsigned levels[3]={caps_record.valid?caps_record.levels:16u,16u,24u};
    for(unsigned i=0;i<3;i++) {
        if(i && levels[i]==levels[0]) continue;
        struct ciuki_drm_info info={0};
        struct ciuki_w32_render3d_args a={.header={1,sizeof(a),W32_RENDER3D,0},.action=CIUKI_R3D_DRM,
            .kind=CIUKI_DRM_QUERY,.width=mode[0],.height=mode[1],.format=format,.levels=levels[i],.bytes=sizeof(info)};
        if(!exchange(0,&a,&info) && info.version==CIUKI_DRM_VERSION) { *generation=info.generation; return 1; }
    }
    return 0;
}
/* Private Wine platform contract (fx-d3dbeta): the current display
 * generation, for WineD3D's per-process adapter cache. FALSE when no family
 * answers (no 3D: nothing to keep). */
BOOL W32API w32_gl_caps_generation(DWORD *out) {
    GL_GUARD;
    uint32_t generation=0;
    if(!out || !caps_generation_now(&generation)) return 0;
    *out=generation;
    return 1;
}
/* Private (fx-d3dbeta): gl_caps_window's answer from this process's
 * capability record, when it was made in the current display generation:
 * 1 or 0, as gl_caps_window answers on a screen of BITS bits per pixel; -1
 * when the process has no answer of this generation (the caller then asks
 * through a capability context, which records one). */
int W32API w32_gl_caps_recorded_window(DWORD bits) {
    GL_GUARD;
    uint32_t generation=0;
    if(!caps_record.valid || !caps_generation_now(&generation) || generation!=caps_record.generation) return -1;
    if(!caps_record.window) return 0;
    return bits>=24 || (bits==16 && gl_mesa_window_16bit_family(0)) ? 1 : 0;
}
/* Private (fx-d3dbeta): the process's capability probes so far, and in
 * *LAST the last one's result (CAPS_READY, CAPS_REFUSED, CAPS_TRANSIENT).
 * A caller that saw exactly one probe during its question, refused as
 * CAPS_REFUSED, may keep the refusal for the generation. */
DWORD W32API w32_gl_caps_probes(DWORD *last) {
    GL_GUARD;
    if(last) *last=caps_last;
    return gl_mesa_caps_probes;
}
/* fx-d3d89 round 3 (item 4): the colour depth of the screen as USER reports
 * it now (gl_screen_mode: the desktop's mode, or the full-screen mode this
 * process set), 16 for a 15/16-bit mode and 32 for a 24/32-bit one; 0 when
 * USER reports none. */
static unsigned screen_color_bits(void) {
    DWORD mode[4]={0,0,0,0};
    if(!gl_screen_mode(mode)) return 0;
    return mode[2]==15 || mode[2]==16 ? 16u : mode[2]==24 || mode[2]==32 ? 32u : 0u;
}
/* fx-gtad3d: the extent a capability question (WineD3D's pixel-format
 * enumeration, gl_caps_format, and its capability context's probe,
 * gl_mesa_bind) is asked at: the capability window's, at most the screen's
 * current mode. A Windows ICD's pixel formats belong to the device, not to
 * a window's size (Microsoft Learn, DescribePixelFormat: "the pixel format
 * identified by iPixelFormat of the device associated with hdc", "The pixel
 * formats that a device context supports are identified by positive
 * one-based integer indexes"; ChoosePixelFormat: "an appropriate pixel
 * format supported by a device context"), as X11/GLX fbconfigs belong to
 * the screen (Mesa 7.11.2 savage_xmesa.c savageFillInModes, from
 * savageInitScreen: once per screen, from its depth). WineD3D's capability
 * window is created at the screen's size
 * (Wine 9 platform patch, adapter_gl.c wined3d_caps_gl_ctx_create) and keeps
 * that client size when another program changes the mode while WineD3D
 * creates its adapter (the T23 trial, boot 187: GTA III's 1018x741 window
 * after Half-Life set 640x480). The kernel plans a layout only within the
 * frame buffer (drm.c QUERY: EINVAL above it; savage3d_owner.c mesa_open:
 * EOPNOTSUPP above the mode), so every format was refused, WineD3D found
 * none and the program lost its HAL. A window larger than the screen
 * renders at most the screen's extent (the full-screen lease is the mode's
 * size), so the question is asked there; a window within the screen is
 * asked at its own size, as before. */
static void caps_extent_mode(unsigned *w,unsigned *h,DWORD *mode) {
    mode[0]=mode[1]=mode[2]=mode[3]=0;
    if(!gl_screen_mode(mode) || !mode[0] || !mode[1]) { mode[0]=mode[1]=mode[2]=mode[3]=0; return; }
    if(*w>mode[0]) *w=mode[0];
    if(*h>mode[1]) *h=mode[1];
}
/* fx-gtad3d round 2 (review r1 finding 6): a capability question the
 * kernel refused (E) is asked once more when the refusal may belong to a
 * mode change that raced the question, never more than once. The mode
 * (width, height, colour depth) is read again and the window's extent
 * (W0 x H0) clamped to it: if the mode differs from the one the question
 * was clamped to (ASKED), the question is asked again at once at the new
 * extent (drm.c QUERY: EINVAL above the new frame buffer, EACCES while the
 * frame buffer's generation is not the service's); if it is the same, only
 * a transient refusal (open_transient: EBUSY while an OPEN or a close holds
 * the service, drm.c drm_exclusive; EAGAIN from a parked service,
 * render3d_transport.c; ETIMEDOUT) is asked again, after the same pause as
 * the OPEN retry (GL_MESA_OPEN_PAUSE_MS). Any other refusal with the same
 * mode is final, as before: a refused format costs no pause and no second
 * question, so a family or a machine without 3D (EACCES from a service
 * with no admission) is not slowed. Safe: a QUERY is read-only metadata
 * (drm.c dispatch: no client, no reservation). Cheap: at most one more
 * system call and one pause per question. A mode change that USER has not
 * yet reported when the refusal is read is not seen; the question is then
 * refused as in round 1. */
static int caps_ask_again(int e,const DWORD *asked,unsigned w0,unsigned h0,unsigned *w,unsigned *h) {
    if(!e) return 0;
    DWORD now[4];
    unsigned nw=w0,nh=h0;
    caps_extent_mode(&nw,&nh,now);
    if(now[0]!=asked[0] || now[1]!=asked[1] || now[2]!=asked[2]) { *w=nw; *h=nh; return 1; }
    if(!open_transient(e)) return 0;
    open_pause();
    return 1;
}
/* Private Wine capability enumeration: one bounded read-only layout query. */
BOOL W32API w32_gl_caps_format(HDC dc,int format) {
    GL_GUARD;
    PIXELFORMATDESCRIPTOR pfd;
    unsigned w,h,window;
    if(!gl_target(dc,&w,&h,&window) || !DescribePixelFormat(dc,format,sizeof(pfd),&pfd)) return 0;
    if(pfd.cStencilBits && pfd.cDepthBits!=24) return 0;
    /* Wine's i915 path uses D24S8 for D24X8 (adapter_gl.c 4517-4521).
     * The DRM QUERY has no stencil field; these loaders require S8 with
     * Z24. FBO depth attachments remain the Mesa driver's decision. */
    if(pfd.cDepthBits==24 && !pfd.cStencilBits) return 0;
    unsigned w0=w,h0=h;
    DWORD mode[4];
    caps_extent_mode(&w,&h,mode);
    struct ciuki_drm_info info={0};
    struct ciuki_w32_render3d_args a={.header={1,sizeof(a),W32_RENDER3D,0},
        .action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_QUERY,.width=w,.height=h,
        .format=pfd.cColorBits,.levels=pfd.cDepthBits,.bytes=sizeof(info)};
    int e=exchange(0,&a,&info);
    if(caps_ask_again(e,mode,w0,h0,&w,&h)) { /* fx-gtad3d round 2 */
        info=(struct ciuki_drm_info){0};
        a.width=w; a.height=h; a.context=0;
        e=exchange(0,&a,&info);
    }
    return !e && info.version==CIUKI_DRM_VERSION &&
        info.color_bits==a.format && info.depth_bits==a.levels;
}
/* fx-d3d89 round 3 (item 4): the drawable matches the screen's depth on
 * every family. WineD3D reads the formats a family admits once, at adapter
 * creation (gl_caps_format, both depths: a game sets its mode afterwards);
 * the Wine 9 platform patch (W11, context_gl.c context_choose_pixel_format)
 * asks this question when it selects the swapchain's drawable, after the
 * device's mode change: a format of the family's (gl_caps_format) and of the
 * screen's current colour depth. A family's DRM QUERY answers which
 * colour/depth pairs its GL renders, not the depth of the scanout it
 * presents to: the tdfx module admits 32/24 on the VSA-100 in a 16 bpp mode
 * (tdfx_mesa_layout) and its present then refuses the 32-bit drawable
 * (tdfx/mesa_owner.c present, -13); no family's OPEN, and no common DRM
 * code, compares the two (Savage, nv2d, Rage 128, Mach64 and Radeon refuse
 * only at present, Rage 128 and Mach64 by quarantining the service). As
 * Windows 98's ICDs, whose accelerated formats are those of the display
 * mode (OpenGL FAQ 5.030; gdi32 pixelformat.c offered_formats), and as
 * X11/GLX, where a drawable's visual has the window's depth (glXMakeCurrent
 * BadMatch otherwise). No GL lock: gl_caps_format takes it.
 * fx-gtad3d round 2 (review r1 finding 4): this question goes through
 * gl_caps_format, so it is asked at the window's extent clamped to the
 * current mode (caps_extent_mode) and asked again once on a refusal that raced a
 * mode change (caps_ask_again), as the capability enumeration. A swapchain
 * window larger than the mode (a full-screen program's window sized before
 * its mode change) is admitted the formats of the mode's colour depth
 * instead of none. Only this admission is clamped: the rendering context's
 * own DRM OPEN is not. It is asked at its lease's extent (present.c
 * gl_mesa_lease: USER's full-screen lease, which must have the drawable's
 * size, refusal "size" otherwise) or its window drawable's (refusal
 * "window"), and the kernel admits or refuses that OPEN as before. So a
 * drawable larger than the mode now fails at wglMakeCurrent instead of at
 * the format choice ("Can't find a suitable pixel format"): a new context
 * binds the software provider, which the platform patch refuses for a
 * WineD3D device (context_gl.c wined3d_context_gl_set_gl_context: GL_VERSION
 * without "Mesa", "A failed lease must not select CiukiOS's software
 * provider"), and an existing hardware context whose lease is gone takes
 * the q3vid lost path (gl_mesa_bind). The device is refused either way, as
 * a Windows ICD refuses a drawable it cannot render. */
BOOL W32API w32_gl_screen_format(HDC dc,int format) {
    PIXELFORMATDESCRIPTOR pfd;
    unsigned screen=screen_color_bits();
    if(screen && (!DescribePixelFormat(dc,format,sizeof(pfd),&pfd) || pfd.cColorBits!=screen)) return 0;
    return w32_gl_caps_format(dc,format);
}
/* fx-voodoo12 round 3: the same question for WineD3D's second adapter, the
 * 3D add-in board (Wine 9 platform patch: adapter_gl.c
 * wined3d_adapter_init_fb_cfgs and context_gl.c context_choose_pixel_format
 * on the board's adapter). fx-integfix6: the board's own limits answer
 * (gl_board_format, its adapter); no request. */
BOOL W32API w32_gl_caps_format_board(HDC dc,int format) {
    GL_GUARD;
    PIXELFORMATDESCRIPTOR pfd;
    if(!DescribePixelFormat(dc,format,sizeof(pfd),&pfd)) return 0;
    return gl_board_format(pfd.cColorBits,pfd.cAlphaBits,pfd.cDepthBits,pfd.cStencilBits);
}
void *gl_mesa_context(struct gl_context *c) {
    struct mesa_state *m=c->mesa_private; return m?m->context:0;
}
int gl_mesa_window_present(struct gl_context *c) {
    struct mesa_state *m=c->mesa_private;
    return m && !m->software && !m->board && c->mesa_window && !c->capability && cm_device_window_present(m->shared->device);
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
/* fx-voodoo12 round 2, fx-integfix6 (board.h): a 3D add-in board's
 * context. The board's adapter (a family file) answers what the board is,
 * which module it names, its setting and its private request channel; the
 * bridge below decides when a context goes to the board (by default a
 * full-screen context; windowed ones too when the setting asks, each frame
 * then read back into the software provider's RAM buffer, which present.c
 * shows) and owns the context's state. */
static unsigned board_refused_logged;
static void board_record(const char *what,uint32_t device,int fullscreen,int error) {
    char line[192]; unsigned at=0;
    text(line,&at,what);
    text(line,&at," dll="); text(line,&at,gl_board_module(device)?gl_board_module(device):"none");
    text(line,&at,fullscreen?" mode=fullscreen":" mode=window");
    number(line,&at," error=",(unsigned)(error<0?-error:error));
    text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
}
static int board_bind(struct gl_context *c,int fullscreen) {
    /* Round 2: the process's first context, full screen (or windowed with
     * the setting's window choice). Round 3: a context of WineD3D's second
     * adapter (board_adapter) always asks the board, whatever the primary
     * module serves; its capability context opens a windowed session
     * without the relay. */
    if(!c->board_adapter && (c->capability || gl_module_selected())) return 0;
    if(!c->back_color || !c->sw.width || !c->sw.height) return 0;
    if(c->capability) fullscreen=0;
    if(!c->board_adapter && !fullscreen && gl_board_setting()!=GL_BOARD_WINDOW) return 0;
    struct gl_board board;
    if(!gl_board_query(&board) || gl_board_select(board.device)!=1) return 0;
    gl_module_use_board(1);
    struct mesa_state *m=gl_alloc(sizeof(*m));
    int e=-12;
    if(m) {
        unsigned w=c->sw.width,h=c->sw.height;
        if(c->capability && w>board.caps_width) w=board.caps_width;
        if(c->capability && h>board.caps_height) h=board.caps_height;
        m->board=1; m->identity=board;
        m->display=(struct cm_display){.driver=board.family,.chipset=board.device,.width=w,
            .height=h,.color_bits=32,.alpha_bits=c->alpha_bits?8u:0u,.depth_bits=c->depth_bits?16u:0u,
            .stencil_bits=c->stencil_bits?8u:0u,.double_buffer=c->doublebuffer?1:0,.color_pitch=c->sw.width*4u,
            .framebuffer=(unsigned char *)c->back_color,.framebuffer_bytes=c->sw.width*c->sw.height*4u,
            .ioctl=gl_board_ioctl,.page_flip=fullscreen?1u:0u,
            /* fx-voodoo12 round 4: the module reads its Display Properties
             * page's keys through opengl32 (the module cannot import
             * advapi32): the page's settings reach this context as they
             * reach the board's own programs. */
            .registry=gl_module_registry};
        m->context=cm_create(&m->display,0);
        e=m->context && cm_make_current(m->context)?0:-5;
    }
    if(e) {
        /* A failed board session: no context of the module exists, the
         * module is released (gl_board_release). Round 2 contexts fall
         * back to the primary adapter's family; a second-adapter context
         * fails (gl_mesa_bind). Recorded once per process. */
        if(m && m->context) cm_destroy(m->context);
        gl_dealloc(m);
        gl_board_release();
        gl_module_use_board(0);
        if(!board_refused_logged++) board_record("[gl] module refused reason=open",board.device,fullscreen,e);
        return 0;
    }
    gl_board_created();
    c->mesa_private=m;
    if(c->capability) return 1;
    if(!c->doublebuffer) {
        ((void (*)(unsigned))cm_get_proc("glDrawBuffer"))(GL_FRONT);
        ((void (*)(unsigned))cm_get_proc("glReadBuffer"))(GL_FRONT);
    }
    board_record(board.opened_record,board.device,fullscreen,0);
    c->path_hardware=1; c->path_reason=board.reason;
    gl_sw_record(c,0);
    return 1;
}
/* fx-voodoo12 round 3: WineD3D's second adapter (gl_board_query): the
 * board's PCI device (out[0]), revision (out[1]), frame-buffer and texture
 * memory in bytes (out[2], out[3]) when a board is present and its setting
 * does not disable it; FALSE otherwise. One query, no session. */
BOOL W32API w32_gl_board_query(DWORD *out) {
    GL_GUARD;
    struct gl_board board;
    if(!out || !gl_board_query(&board)) return 0;
    out[0]=board.device; out[1]=board.revision; out[2]=board.frame_bytes; out[3]=board.texture_bytes;
    return 1;
}
int gl_mesa_bind(struct gl_context *c) {
    struct ciuki_w32_render3d_args a={0};
    struct mesa_state *m=use(c);
    if(m && (m->software || m->board)) return cm_make_current(m->context)?1:-1;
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
        if(!board_bind(c,!window)) return -1;
        if(!c->capability && c->mesa_window) gl_mesa_window_refused(c,0);
        return 1;
    }
    if(c->capability) {
        if(m) return cm_make_current(m->context)?1:-1;
        /* Query the nominated driver for this DC's color/depth configuration. */
        a.width=c->sw.width;a.height=c->sw.height;a.format=c->sw.rgb565?16:32;a.levels=c->depth_bits;
        DWORD mode[4];
        caps_extent_mode(&a.width,&a.height,mode); /* fx-gtad3d */
        preselect(&a);
        reply_family=0;
        query_error=0;
        probe_error=0; /* fx-d3dbeta */
        struct cm_device *device=cm_device_probe(exchange,0,&a);
        if(!device && reselect()) device=cm_device_probe(exchange,0,&a);
        /* fx-gtad3d round 2: once more if the kernel refused the probe's
         * QUERY during a mode change (caps_ask_again); a reply the module
         * refused (query_error 0) is final. */
        if(!device && caps_ask_again(query_error,mode,c->sw.width,c->sw.height,&a.width,&a.height)) {
            reply_family=0;
            device=cm_device_probe(exchange,0,&a);
            if(!device && reselect()) device=cm_device_probe(exchange,0,&a);
        }
        /* fx-d3dbeta review r1: a kernel ENOMEM is a passing memory condition, not a property of the generation. */
        if(!device) { caps_probe_record(open_transient(probe_error) || probe_error==-12 ?CAPS_TRANSIENT:CAPS_REFUSED,&a); return -1; }
        selected();
        struct shared_device *local=gl_alloc(sizeof(*local));
        m=gl_alloc(sizeof(*m));
        if(!local || !m) { gl_dealloc(local);gl_dealloc(m);cm_device_close(device);caps_probe_record(CAPS_TRANSIENT,&a);return -1; }
        local->device=device;local->refs=1;m->shared=local;
        m->context=cm_device_context(device,0,c->doublebuffer,c->alpha_bits,c->stencil_bits);
        if(!m->context) { cm_device_close(device);gl_dealloc(local);gl_dealloc(m);caps_probe_record(CAPS_TRANSIENT,&a);return -1; }
        c->mesa_private=m;
        /* fx-d3dbeta: the answer of this generation (caps_record). */
        caps_record.valid=1; caps_record.generation=reply_generation; caps_record.levels=a.levels;
        caps_record.window=cm_device_window_present(device)?1u:0u;
        caps_probe_record(CAPS_READY,&a);
        return 1;
    }
    int leased=gl_mesa_lease(c,&a);
    /* fx-voodoo12 round 2: the first context of a process with a board
     * (board_bind); a window drawable's GPU region goes back, the window
     * shows the RAM copy. */
    if(!m && !shared) {
        int window=!leased || c->mesa_window;
        if(board_bind(c,!window)) {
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
        if(!resize_drawable(c,m)) return -1;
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
        unsigned planes=plane_capability();
        shared=gl_alloc(sizeof(*shared));
        if(!shared) { cm_device_close(device); return 0; }
        shared->device=device; shared->present_plane=planes; shared->agp_bytes=open_agp_bytes;
    }
    m=gl_alloc(sizeof(*m));
    if(m) {
        m->context=cm_device_context(shared->device,gl_mesa_share_peer(c),c->doublebuffer,c->alpha_bits,c->stencil_bits);
        m->shared=shared;
    }
    if(!m || !m->context) {
        gl_dealloc(m);
        if(fresh) { cm_device_close(shared->device); gl_dealloc(shared); shared=0; }
        /* fx-gpuhist round 21: a window drawable's module refused the context (a single-buffered one: the front plane of a
         * windowed session is the screen): the window stays on the software provider, so its region goes back. */
        if(c->mesa_window) gl_mesa_window_refused(c,-5);
        return 0;
    }
    m->display.width=c->sw.width; m->display.height=c->sw.height;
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
    if(m->software || m->board) { cm_destroy(m->context); c->mesa_private=0; gl_dealloc(m); return; }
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
    if(src && (src->board || dst->board)) return src->board && dst->board && cm_share(dst->context,src->context);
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
    /* fx-glfast: the device's cost and error state is read where it can
     * change what the program sees (glGetError, glFlush, glFinish; the
     * swap reads it in gl_mesa_present), not after every call. A failed
     * submission is sticky in the family's cost record (cm_cost.error), so
     * the glGetError that follows it still answers GL_INVALID_OPERATION, as
     * it did when every call raised it. */
    const int boundary=id==ID_glGetError || id==ID_glFlush || id==ID_glFinish;
    /* fx-d3dbeta round 2: GetError returns the flag it reports and resets
     * it (OpenGL 1.5 section 2.5: "GetError should be called in a loop until
     * it returns NO_ERROR"); WineD3D's checkGLcall (wined3d_check_gl_call)
     * loops so. The sticky device error is therefore generated once here
     * per failure, and again by each glFlush or glFinish below (as
     * KHR_robustness has the commands after a reset generate CONTEXT_LOST
     * while GetError behaves normally), never by glGetError for itself:
     * raised before and after every glGetError it made that loop endless
     * (a Direct3D program spinning in its error check after a failed
     * present). Swaps keep failing (gl_mesa_present reads cm_cost.error).
     * cm_cost counts no failures, so a failure is told from the one already
     * reported by the device's work since that report: a driver that clears
     * its error and fails again (savage.c when it gets the lock back) moves
     * its counters in between, a GetError loop moves none. */
    if(id==ID_glGetError) {
        struct cm_cost cost; cm_get_cost(m->context,&cost);
        const struct cm_cost *r=&m->reported;
        int moved=cost.error!=r->error || cost.submissions!=r->submissions || cost.draws!=r->draws ||
            cost.command_bytes!=r->command_bytes || cost.vertex_bytes!=r->vertex_bytes ||
            cost.upload_bytes!=r->upload_bytes || cost.software_spans!=r->software_spans;
        if(!cost.error) m->error_reported=0;
        else if(!m->error_reported || moved) { cm_error(GL_INVALID_OPERATION); m->error_reported=1; m->reported=cost; }
    }
    void **entries=gl_fast_entries(dispatch_slot);
    void *called=0;
    switch(id) {
#include "mesa_dispatch.inc"
    default: cm_error(GL_INVALID_OPERATION); break;
    }
    if(!boundary) {
        /* The call ran on this thread's current context, current in Mesa:
         * the thread's next calls go straight to Mesa (fast.h). */
        gl_fast_arm(c,id,called);
        return 1;
    }
    if(id==ID_glGetError) error_record(c,m,(unsigned)result->i);
    struct cm_cost cost; cm_get_cost(m->context,&cost);
    if(cost.error && id!=ID_glGetError) cm_error(GL_INVALID_OPERATION);
    if(!c->mesa_independent_planes && (id==ID_glFlush || id==ID_glFinish)) {
        int buffer=GL_BACK;
        ((void (*)(unsigned,int *))cm_get_proc("glGetIntegerv"))(GL_DRAW_BUFFER,&buffer);
        /* A softpipe frame reaches the window through the software
         * presenter (gl_present shows the RAM buffer it drew into). */
        if((buffer==GL_FRONT || buffer==GL_FRONT_AND_BACK) && !(m->software || m->board?gl_present(c,1):gl_mesa_present(c,1)))
            cm_error(GL_INVALID_OPERATION);
    }
    /* Round 2 (F6): glGetError is itself always a locked call, but it leaves
     * the thread armed like any other call on its current context (nothing
     * above changes Mesa's current context or the module boundary). WineD3D
     * asks glGetError after its GL calls (checkGLcall, active in this
     * build): when glGetError disarmed the thread, the call after each check
     * took the lock too, and a checked call cost more than before fx-glfast
     * (host: 76 ns against 60 ns). glFlush and glFinish may present and do
     * not arm. */
    if(id==ID_glGetError) gl_fast_arm(c,id,called);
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
    if(m->board) {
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
                text(line,&at,m->identity.resized_record);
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
    /* SwapBuffers refreshes the window target even when the application
     * keeps its HGLRC current across WM_SIZE. Follow only after BUFFERS
     * has replaced the drawable's storage and the device's dimensions. */
    if(!resize_drawable(c,m)) return 0;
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
    /* fx-hlreturn: the leased screen shows this frame (a flip, a swap or a
     * selected plane, front-buffer drawing included). A window's swap is the
     * desktop's matter (gl_mesa_window_swapping). */
    if(!c->mesa_window) gl_lease_presented(lease.token,lease.generation);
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
        struct cm_texture_stats t,*old=&m->texture_previous;
        if(gl_module_get_texture_stats(m->context,&t)) {
            at=0;
            text(line,&at,"[3d] textures");
            number(line,&at," ms=",clock-m->window_ms);
            number(line,&at," textured=",t.textured-old->textured);
            number(line,&at," untextured=",t.untextured-old->untextured);
            number(line,&at," lru=",t.lru-old->lru);
            number(line,&at," mru=",t.mru-old->mru);
            number(line,&at," nonalloc=",t.nonalloc-old->nonalloc);
            number(line,&at," parameters=",t.parameters-old->parameters);
            text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
            for(unsigned i=0;i<2;i++) if(t.heap[i].size) {
                at=0;
                text(line,&at,"[3d] texture-heap");
                number(line,&at," heap=",i);
                number(line,&at," size=",t.heap[i].size);
                number(line,&at," used=",t.heap[i].used);
                number(line,&at," largest=",t.heap[i].largest);
                number(line,&at," placeholder=",t.heap[i].placeholder);   /* fx-hllight */
                text(line,&at,"\n"); line[at]=0; gl_debug_write(line,at);
            }
            *old=t;
        }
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
void gl_mesa_shutdown(void) {
    caps_record.valid=0; /* fx-d3dbeta: the process's answer ends with its GL */
    cm_platform_shutdown();
}
#endif
