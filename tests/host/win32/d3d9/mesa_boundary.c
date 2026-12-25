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
#include "attachments.inc"
#ifndef D3D_COLOR_BITS
#define D3D_COLOR_BITS 32
#endif
static struct {
    struct mock gpu;
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes;
    unsigned token,generation;
    int qualified,no_lease;
    HDC dc;
    unsigned char *texture;
} model;
static HDC extra_dc[16];
static void *extra_pixels[16];
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a,const char *b) { return strcmp(a,b); }
void w32_diag(const char *event,const char *module,const char *detail) { (void)event;(void)module;(void)detail; }
/* fx-d3dsav round 2 (--windowed): a captioned window (no lease) whose GPU
 * region USER asks the desktop for (fx-glwindow, as tests/host/mesa_wgl_test.c);
 * the DRM token is the drawable handle 21 and swaps are windowed presents. */
extern int d3d_windowed;
static unsigned window_requests,window_swapping,window_presents;
extern BOOL d3d_native_caps_window_extent(HDC,DWORD *,DWORD *); /* fx-gtad3d (platform.c) */
BOOL w32_user_gl_target(DWORD dc,DWORD *v) {
    if(d3d_native_caps_window_extent(dc,&v[0],&v[1])) { v[2]=7;v[3]=0;return 1; }
    if(dc!=model.dc) { unsigned i;for(i=0;i<16;i++)if(extra_dc[i]==dc)break;if(i==16)return 0; }
    v[0]=d3d_mode_w;v[1]=d3d_mode_h;v[2]=7;v[3]=!d3d_windowed;return 1;
}
int32_t w32_user_gl_window(DWORD dc,DWORD action,DWORD *out) {
    (void)dc; assert(d3d_windowed && action<=2);
    if(action==1) { window_requests++; out[0]=21; out[1]=model.generation; out[2]=d3d_mode_w; out[3]=d3d_mode_h; }
    if(action==2) window_swapping++;
    return 0;
}
/* fx-d3dsav round 4: the plane each windowed present copied (the kernel
 * repaints exposures from the front plane, display_drawable.c). */
static unsigned window_plane;
static int present_window(void *p,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    (void)p; assert(fb->generation==model.generation && w && w->count==1 && w->x==100 && w->y==50);
    assert(plane==CIUKI_DRM_FRONT || plane==CIUKI_DRM_BACK);
    window_plane=plane; window_presents++; return 0;
}
#define D3D_PRESENT_WINDOW present_window
#define D3D_WINDOW_RENDERING 1 /* fx-d3dsav round 6; fx-d3d89: at 16 bpp too (mesa_common.inc) */
#define D3D_WINDOW_REQUESTS window_requests
#define D3D_WINDOW_PRESENTS window_presents
#define D3D_WINDOW_PLANE window_plane
/* fx-d3dsav round 4: the DRI1 swap's EXA copy (mesa_mock.h on_swap): the
 * destination (E2, PBD) and source (E4, SBD) offsets of the last one. */
static uint32_t swap_destination,swap_source;
static void record_swap(struct mock *m,const uint32_t *packet) { (void)packet; swap_destination=m->bitmap[0]; swap_source=m->bitmap[2]; }
#define D3D_SWAPS model.gpu.swaps
#define D3D_SWAP_PLANES(destination,source) (*(destination)=swap_destination,*(source)=swap_source)
BOOL w32_user_gl_damage(DWORD dc) { return dc==model.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0]=d3d_mode_w;v[1]=d3d_mode_h;v[2]=D3D_COLOR_BITS;return 1; }
extern DWORD W32API w32_gdi_gamma_presenter(BOOL);
/* q3gl16: USER's real lease tuple (8 words, surface format last). */
#include <w32/display_lease.h>
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window>=7 && window<24);if(getenv("D3D_VERBOSE"))fprintf(stderr,"LEASE %ux%u %u\n",w,h,bpp); *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),bpp==32?1u:bpp==16?2u:4u /* CIUKI_PRESENT_* */};return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window>=7 && window<24); }
/* fx-d3dsav round 2: the kernel's s3savage lease_gamma takes a hardware
 * ramp on a 32 bpp lease (SR1B = 18h) and refuses 16 bpp (CLUT bypassed). */
static unsigned gamma_hardware_calls;
static unsigned short gamma_last[768];
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) {
    if(a->action==W32_DISPLAY_GAMMA && a->first==W32_DISPLAY_GAMMA_HARDWARE) {
        if(D3D_COLOR_BITS!=32) { a->error=95;a->result=0;return 0; }
        gamma_hardware_calls++;memcpy(gamma_last,p,sizeof(gamma_last));
    }
    a->result=1;return 0;
}
static unsigned hardware_gamma(unsigned short *last) {
    if(last) memcpy(last,gamma_last,sizeof(gamma_last));
    return gamma_hardware_calls;
}
#define D3D_HARDWARE_GAMMA(last) hardware_gamma(last)
static struct mesa_drm_config current; /* fx-d3dhl: the open client layout */
/* fx-d3dsav round 2 (lead decision 5): the trial SuperSavage's heaps, so the
 * unchanged Mesa 7.11.2 driCalculateMaxTextureLevels (savage_xmesa.c: 2 units,
 * 4 bytes per texel, 2048 at most) gives the value it gives there. Card heap:
 * the owner's mesa_open layout of the trial's recorded 640x480x16/D16 client
 * (card_bytes=13037568 plus three 614400-byte planes, four guard pages and
 * the 4096-byte pads: heap_bytes 0xe39000). AGP heap: the 16 MiB fx-agpport
 * gives every real client at agp=on, the default (savage_agp_client; record
 * agp_texture=d0000000 agp_bytes=16777216); the capability QUERY gets none,
 * as from the owner (mesa_open answers QUERY before the AGP heap). */
#define SAVAGE_TRIAL_HEAP_BYTES 0xe39000u
#define SAVAGE_TRIAL_AGP_TEXTURE 0xd0000000u
#define SAVAGE_TRIAL_AGP_BYTES (16u<<20)
#define D3D_TEXTURE_BYTES SAVAGE_TRIAL_HEAP_BYTES
static unsigned char *agp_heap;
static unsigned agp_uploads;
extern int d3d_rwstream;
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
/* fx-d3dhl: the client layout the production Savage owner computes
 * (src/kernel/drivers/video/s3savage/savage3d_owner.c mesa_open): 128-byte
 * pitches, 16-row plane heights, guard pages between the planes, and the
 * texture heap from what the planes leave of the card heap. */
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    (void)s; if(a->format!=D3D_COLOR_BITS || (a->levels!=16 && a->levels!=24) || (a->format==16 && a->levels!=16)) return -95;
    struct mesa_drm_config c=layout();
    c.heap_bytes=SAVAGE_TRIAL_HEAP_BYTES; /* fx-d3dsav round 2 */
    c.width=d3d_mode_w;c.height=d3d_mode_h;c.color_bits=a->format;c.depth_bits=a->levels;
    /* fx-gtad3d: a QUERY plans the layout of the extent it asks for
     * (savage3d_owner.c mesa_open: .width=a->width,.height=a->height, refused
     * above the mode), as the capability probe's (Mesa device_open requires
     * the reply's extent to be the request's); an OPEN's is the mode's. */
    if(a->kind==CIUKI_DRM_QUERY) {
        if(a->width>d3d_mode_w || a->height>d3d_mode_h) return -95;
        c.width=a->width;c.height=a->height;
    }
    c.color_pitch=(c.width*(c.color_bits/8)+127u)&~127u;
    c.depth_pitch=(c.width*(c.depth_bits==16?2:4)+127u)&~127u;
    uint32_t color=(c.color_pitch*((c.height+15)&~15u)+4095u)&~4095u;
    uint32_t depth=(c.depth_pitch*((c.height+15)&~15u)+4095u)&~4095u;
    c.front=c.heap_first+4096;c.back=c.front+color+8192;c.depth=c.back+color+8192;c.texture=c.depth+depth+8192;
    uint64_t end=(uint64_t)c.heap_first+c.heap_bytes;
    c.texture_bytes=end>(uint64_t)c.texture+4096u ? (uint32_t)((end-c.texture-4096u)&~4095ull) : 0;
    assert(c.texture_bytes>=0x200000u);
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=1,.chipset=7,.generation=model.generation,
        .width=c.width,.height=c.height,.color_bits=c.color_bits,.depth_bits=c.depth_bits,.heap_first=c.heap_first,.heap_bytes=c.heap_bytes,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.aperture_pitch=8192,
        .flags=CIUKI_DRM_INFO_PRESENT_PLANE}; /* fx-d3d89 round 3: the owner serves PRESENT_PLANE (abi.h CIUKI_DRM_INFO_PRESENT_PLANE) */
    if(a->kind==CIUKI_DRM_QUERY) { *p=NULL;return 0; }
    if(d3d_rwstream!=2) {
        c.agp_texture=SAVAGE_TRIAL_AGP_TEXTURE;c.agp_texture_bytes=SAVAGE_TRIAL_AGP_BYTES;
    }
    i->agp_texture=c.agp_texture;i->agp_texture_bytes=c.agp_texture_bytes;
    if(c.agp_texture_bytes && !agp_heap) { agp_heap=calloc(1,SAVAGE_TRIAL_AGP_BYTES);assert(agp_heap); }
    attachment_depth_bits=a->levels;
    current=c;
    struct mesa_drm_host h={&model.gpu,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    model.gpu.drm=mesa_drm_create(&h,&c); assert(model.gpu.drm && !mesa_drm_start(model.gpu.drm));
    model.gpu.on_swap=record_swap; /* fx-d3dsav round 4 */
    model.opens++; *p=&model.gpu;return 0;
}
static int close_device(void *p) { struct mock *m=p;mesa_drm_destroy(m->drm);m->drm=0;model.closes++;return 0; }
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct mock *m=p;return mesa_drm_wire_control(m->drm,a->resource,a->format,data,bytes,&a->sequence_lo);
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    (void)p;
    if(region==CIUKI_DRM_AGP_TEXTURE) { /* fx-d3dsav round 2: the trial's AGP heap */
        assert(write && agp_heap && at<=SAVAGE_TRIAL_AGP_BYTES && bytes<=SAVAGE_TRIAL_AGP_BYTES-at);
        memcpy(agp_heap+at,data,bytes);agp_uploads++;model.uploaded+=bytes;return 0;
    }
    if(region!=CIUKI_DRM_TEXTURE)return attachment_transfer(region,at,data,bytes,write);
    assert(write);
    struct mesa_drm_config c=current; assert(at<=c.texture_bytes && bytes<=c.texture_bytes-at);
    memcpy(model.texture+at,data,bytes); model.uploads++;model.uploaded+=bytes;return 0;
}
static int present(void *p,const struct fb_device *fb) { (void)p;assert(fb->generation==model.generation);model.presents++;return 0; }
#include "rwframe.h"
extern DWORD W32API __real_GetTickCount(void);
DWORD W32API __wrap_GetTickCount(void) { return d3d_rwframe ? rw.ms : __real_GetTickCount(); }
uint64_t gl_test_now_ms(void) { return d3d_rwframe ? (uint64_t)rw.ms+1 : 0; }
void test_gl_diagnostic(const char *line) {
    if(d3d_rwframe && !strncmp(line,"[3d] texture",12)) fputs(line,stdout);
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    if(d3d_rwframe) {
        rw.exchanges++;
        if(a->kind!=CIUKI_DRM_CONTROL && a->kind!=CIUKI_DRM_CONTROL_REF &&
           a->kind!=CIUKI_DRM_AGES && a->kind!=CIUKI_DRM_WAIT_VBLANK) rw.queued++;
    }
    struct fb_device fb={.width=d3d_mode_w,.height=d3d_mode_h,.bpp=d3d_native_color_bits(),.generation=model.generation};
    int lease=a->token==model.token && a->generation==model.generation;
    /* fx-d3dsav round 2: the drawable authorises the client. Round 11: an
     * open window drawable (token 21) stays one after the program goes to
     * full screen, until its context closes (the window target's last
     * frame is read through it while DirectDraw replaces the swapchain). */
    if(d3d_windowed || a->token==21) {
        lease=a->token==21 && a->generation==model.generation;
        if(a->kind==CIUKI_DRM_PRESENT || a->kind==CIUKI_DRM_PRESENT_PLANE) return -13;
        /* fx-d3dsav round 5: display_drawable_drm_control refuses the OPEN on
         * a family whose DRM driver has no present_window (never Savage). */
        if(a->kind==CIUKI_DRM_OPEN && lease && drm_window_open_refused(model.service)) return -95;
        if(a->kind==CIUKI_DRM_PRESENT_WINDOW) {
            struct fb_device screen={.width=1024,.height=768,.bpp=d3d_native_color_bits(),.generation=model.generation};
            struct render3d_window w={.x=100,.y=50,.count=1,.box={{100,50,100+(int)d3d_mode_w,50+(int)d3d_mode_h}}};
            return lease ? drm_present_window(model.service,10,a,&screen,&w) : -13;
        }
    }
    return drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
}

#define D3D_EXTRA_CLEANUP { printf("D3D_MESA agp_heap uploads=%u window requests=%u swapping=%u presents=%u\n", \
    agp_uploads,window_requests,window_swapping,window_presents);free(agp_heap);agp_heap=NULL; }
#define D3D_DRIVER_ID 1
#define D3D_MODE_CHANGES 1 /* fx-d3d89: open_device sizes the client from d3d_mode_w/h */
#define D3D_OPEN_SIZE(w,h) (*(w)=current.width,*(h)=current.height)
#define D3D_PLANE_OFFSET(back) ((back)?current.back:current.front) /* fx-d3dhl */
#define D3D_DRAW_OFFSET() (((model.gpu.state[0x34]>>8)&0x3fffu)<<11)
#define D3D_REJECTED model.gpu.rejected
#define D3D_TEXTURE_UPLOADS model.uploaded
#define D3D_BLEND_SQUARE 0 /* fx-d3d89: Mesa 7.11.2 savage_xmesa.c/savagestate.c: no GL_NV_blend_square */
/* fx-d3d89 round 2: the board the kernel reports (mesa_common.inc gl_host_display_query): the trial ThinkPad T23's SuperSavage IX/C (chipset 7). */
#define D3D_PCI_VENDOR 0x5333u
#define D3D_PCI_DEVICE 0x8c2eu
#define D3D_VRAM_BYTES (d3d_rwstream?15532032u:(16u<<20))
#define D3D_ADAPTER_NAME "S3 Graphics SuperSavage IX/C SDR"

/* Observe the draw itself. A bound GL image and a successful LockRect do
 * not imply the texture unit was enabled when this packet went to Savage. */
static uint32_t rw_address;
const unsigned char *rw_local_texture(unsigned bytes) {
    uint32_t offset=(rw_address&~7u)-current.texture;
    assert((rw_address&7)==2 && bytes<=current.texture_bytes && offset<=current.texture_bytes-bytes);
    return model.texture+offset;
}
static void rw_draw(struct mock *m,uint32_t header,const uint32_t *v,unsigned count,unsigned stride) {
    (void)header;
    rw.packets++;
    rw.desc=m->state[0x27];
    rw_address=m->state[0x22];
    rw.control=m->state[0x20];
    rw.blend=m->state[0x24];
    if(rw.desc&0x02000000u) rw.textured++;
    if(count && stride>=5) rw.diffuse=v[4];
    if(rw.draws_per_texture) {
        /* Verify residency at execution time, including the first draw
         * after each eviction. The first ARGB8888 texel begins tile zero. */
        unsigned index=((rw.packets-rw.pressure_start-1)/rw.draws_per_texture)%16;
        const unsigned char *first=rw_local_texture(4);
        for(unsigned b=0;b<4;b++)
            assert(first[b]==(unsigned char)(index*31+b*3));
    }
}
static void W32API rw_gl_begin(GLenum mode) {
    rw.begin++;
    w32_glBegin(mode);
}
static void W32API rw_gl_elements(GLenum mode,GLsizei count,GLenum type,const void *indices) {
    rw.elements++;
    w32_glDrawElements(mode,count,type,indices);
}
#define D3D_RW_PROCS
#include "mesa_common.inc"

unsigned rw_base_level(void) {
    GLint saved=unit0_select(),level=-1;
    w32_glGetTexParameteriv(GL_TEXTURE_2D,0x813c /* GL_TEXTURE_BASE_LEVEL */,&level);
    unit_restore(saved);
    assert(!w32_glGetError() && level>=0);
    return (unsigned)level;
}

void rw_measure(struct rw_metrics *out) {
    w32_glFinish();
    assert(!w32_glGetError() && !current.agp_texture_bytes && current.texture_bytes==13037568);
    model.gpu.on_draw=rw_draw;
    struct cm_texture_stats stats;
    assert(cm_get_texture_stats(gl_mesa_context(gl_current()),&stats));
    rw.enabled=stats.textured;
    rw.disabled=stats.untextured;
    rw.lru=stats.lru;
    rw.mru=stats.mru;
    rw.nonalloc=stats.nonalloc;
    rw.parameters=stats.parameters;
    rw.used=stats.heap[0].used;
    rw.largest=stats.heap[0].largest;
    assert(stats.heap[0].size && rw.used+rw.largest<=stats.heap[0].size);
    rw.triangles=model.gpu.triangles;
    rw.uploaded=model.uploaded;
    rw.display_queries=d3d_native_display_queries();
    *out=rw;
}
