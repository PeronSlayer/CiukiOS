/* SPDX-License-Identifier: MIT
 * fx-d3dbeta round 2: Wine 9 Direct3D 7/8/9 on NVIDIA NV04-NV2x. Production
 * WGL stdcall front end -> shared Mesa 7.11.2 (the classic nouveau_vieux
 * driver and libdrm 2.4.33 through sdk/mesa/drivers/nouveau, the 64-bit
 * inline CONTROL form of its wire) -> the chip-independent DRM dispatcher
 * (src/kernel/drivers/video/drm/drm.c, unmodified: lease, render clients,
 * window drawables) -> a test DRM driver 10 laid out as the nv2d owner lays
 * out its clients (src/kernel/drivers/video/nv2d/mesa_owner.c open_device:
 * GEM names 1-3 for the DRI2 buffers, pitches only, PRESENT_PLANE) whose
 * controls reach the Linux v3.3 nouveau DRM 0.0.16 stand-in of
 * tests/host/mesa_nouveau_mock.h, as tests/host/mesa_nouveau_wgl_test.c
 * wires them.
 *
 * The capability screen WineD3D's adapter creates (opengl32
 * w32_gl_caps_context -> sdk/mesa/device.c render_open) runs on a render
 * client: drm.c's render OPEN (abi.h CIUKI_DRM_RENDER_TOKEN) reaches this
 * driver's open_render, a render file of the stand-in device whose every
 * request passes the Linux v6.1.100 render-node permission
 * (drm_ioctl_permit, DRM_RENDER_ALLOW: tests/host/drm_render_allow.h, the
 * table mesa_nouveau_test.c applies). That render minor is lane fx-nvops's
 * (wt/gpunv 2d131a74b, nv2d mesa_owner.c open_render); the integration tree
 * this lane is based on has none, so D3D_NOUVEAU_NO_RENDER_NODE builds the
 * driver table as this tree's nv_mesa_drm_driver is (no open_render): every
 * capability probe then fails and WineD3D has no HAL there.
 *
 * Chip: D3D_NV_CHIPSET 0x04 (RIVA TNT), 0x11 (GeForce2 MX, the default),
 * 0x25 (GeForce4 Ti). The stand-in decodes every pushed method against the
 * chip's Linux v3.3 object classes; it does not rasterize (raster model
 * off), so the DRI2 colour and depth buffers hold the constants
 * attachments.inc gives (the transport oracle of the DRI1 boundaries): a
 * CPU read of them inside an API scope returns those bytes, and a CPU access
 * outside every scope is a failure. No hardware timing or pixel claim. */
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
#include "drm_render_allow.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "attachments.inc"
#ifndef D3D_COLOR_BITS
#define D3D_COLOR_BITS 32
#endif
#ifndef D3D_NV_CHIPSET
#define D3D_NV_CHIPSET 0x11u
#endif
#if D3D_NV_CHIPSET == 0x04
#define D3D_NV_DEVICE 0x0020u        /* RIVA TNT */
#define D3D_NV_UNITS 2u              /* nv04_context.c 191-194 */
#define D3D_ADAPTER_NAME "NVIDIA RIVA TNT"
#elif D3D_NV_CHIPSET == 0x11
#define D3D_NV_DEVICE 0x0110u        /* GeForce2 MX/MX 400 */
#define D3D_NV_UNITS 2u              /* nv10_context.c 445-448 */
#define D3D_ADAPTER_NAME "NVIDIA GeForce2 MX/MX 400"
#elif D3D_NV_CHIPSET == 0x25
#define D3D_NV_DEVICE 0x0250u        /* GeForce4 Ti 4600 */
#define D3D_NV_UNITS 4u              /* nv20_context.c 459-461 */
#define D3D_ADAPTER_NAME "NVIDIA GeForce4 Ti 4600"
#else
#error "D3D_NV_CHIPSET: 0x04, 0x11 or 0x25"
#endif
struct nv_client { struct nouveau_mock m; int render,admitted; uint32_t width,height,zcpp; };
static struct {
    struct nouveau_mock gpu;          /* the lease holder's device (counters copied at its close) */
    struct nv_client *primary;
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes;
    unsigned render_opens,render_closes,render_requests,render_refused,render_live,admissions;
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
#include "window_family.inc"
BOOL w32_user_gl_target(DWORD dc,DWORD *v) {
    if(dc!=model.dc) { unsigned i;for(i=0;i<16;i++)if(extra_dc[i]==dc)break;if(i==16)return 0; }
    v[0]=d3d_mode_w;v[1]=d3d_mode_h;v[2]=7;v[3]=!d3d_windowed;return 1;
}
BOOL w32_user_gl_damage(DWORD dc) { return dc==model.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0]=d3d_mode_w;v[1]=d3d_mode_h;v[2]=D3D_COLOR_BITS;return 1; }
#include <w32/display_lease.h>
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window>=7 && window<24);
    *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),bpp==32?1u:bpp==16?2u:4u /* CIUKI_PRESENT_* */};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window>=7 && window<24); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
static void *allocate(void *ctx,size_t n) { (void)ctx;return calloc(1,n); }
static void deallocate(void *ctx,void *p) { (void)ctx;free(p); }
/* The nv2d owner's layout (mesa_owner.c open_device): its checks, the GEM
 * names of the DRI2 buffers (no offsets), the pitches and PRESENT_PLANE. */
static int layout(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i) {
    if((a->format!=16 && a->format!=32) || (a->levels!=16 && a->levels!=24) ||
       !a->width || !a->height || a->width>2048 || a->height>2048) return -EOPNOTSUPP;
    uint32_t cpp=a->format/8u,zcpp=a->levels==16?2u:4u;
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=CM_NOUVEAU_DRIVER_ID,.chipset=D3D_NV_DEVICE,
        .generation=s->generation,.width=a->width,.height=a->height,.color_bits=a->format,.depth_bits=a->levels,
        .heap_first=s->heap_first,.heap_bytes=s->heap_end-s->heap_first,
        .color_pitch=(a->width*cpp+63u)&~63u,.depth_pitch=(a->width*zcpp+63u)&~63u,.aperture_pitch=a->width*4u,
        .flags=CIUKI_DRM_INFO_PRESENT_PLANE};
    return 0;
}
/* The transport oracle's constants (attachments.inc) in the DRI2 colour and
 * depth buffers of a new device. */
static void fill_dri2(struct nouveau_mock *m,unsigned zcpp) {
    for(unsigned n=0;n<NVM_BOS;n++) {
        struct nvm_bo *b=&m->bos[n];
        if(!b->live || !b->name || b->name>CM_NOUVEAU_NAME_DEPTH) continue;
        unsigned bpp=b->name==CM_NOUVEAU_NAME_DEPTH?zcpp:d3d_native_color_bits()/8u;
        uint32_t value=b->name==CM_NOUVEAU_NAME_DEPTH?0x12345678u:bpp==2?0x5a3cu:0x0013579bu;
        for(uint32_t at=0;at+bpp<=b->size;at+=bpp) memcpy(b->data+at,&value,bpp);
    }
}
static struct nv_client *client_new(const struct ciuki_w32_render3d_args *a,int render) {
    struct nv_client *c=calloc(1,sizeof(*c));if(!c) return NULL;
    unsigned cpp=a->format/8u,zcpp=a->levels==16?2u:4u;
    nvm_init(&c->m,D3D_NV_CHIPSET,D3D_NV_DEVICE,a->width,a->height,cpp,zcpp);
    /* A lease holder's device first runs the adapter's rendered admission
     * (sdk/mesa/drivers/nouveau/admission.c: two triangles read back), which
     * needs the stand-in's raster model; it ends with CM_NOUVEAU_ADMISSION. */
    c->m.raster_enabled=!render;c->render=render;c->width=a->width;c->height=a->height;c->zcpp=zcpp;
    fill_dri2(&c->m,zcpp);
    return c;
}
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **out) {
    int e=layout(s,a,i);if(e) return e;
    if(a->kind==CIUKI_DRM_QUERY) { *out=NULL;return 0; }
    assert(!model.primary);
    struct nv_client *c=client_new(a,0);if(!c) return -ENOMEM;
    attachment_depth_bits=a->levels;model.primary=c;model.opens++;*out=c;
    return 0;
}
#ifndef D3D_NOUVEAU_NO_RENDER_NODE
/* fx-nvops's render minor (wt/gpunv nv2d mesa_owner.c open_render): a render
 * file of the device beside the lease holder's; its layout is QUERY's. */
static int open_render(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **out) {
    struct ciuki_w32_render3d_args q=*a;q.kind=CIUKI_DRM_QUERY;
    int e=layout(s,&q,i);if(e) return e;
    struct nv_client *c=client_new(a,1);if(!c) return -ENOMEM;
    model.render_opens++;model.render_live++;*out=c;
    return 0;
}
#endif
/* The counters of the closing lease holder stay readable (D3D_TRIANGLES,
 * D3D_EXTRA_CLEANUP) until the next OPEN. */
static int close_device(void *p) {
    struct nv_client *c=p;
    assert(!c->m.channels_live);
    if(c->render) { model.render_closes++;model.render_live--; }
    else {
        assert(c==model.primary);model.primary=NULL;model.closes++;
        nvm_free(&model.gpu);model.gpu=c->m;memset(model.gpu.bos,0,sizeof(model.gpu.bos));
    }
    nvm_free(&c->m);free(c);
    return 0;
}
/* The wire's command indices (wire.h) as the Linux v6.1.100 requests they
 * stand for, as mesa_nouveau_test.c linux_request maps them. */
static unsigned long linux_request(unsigned command) {
    if(command<=0x06u || (command>=0x40u && command<=0x44u)) return ('d'<<8)|(0x40u+command);   /* DRM_NOUVEAU_* */
    switch(command) {
    case CM_NOUVEAU_GEM_CLOSE: return ('d'<<8)|0x09u;   /* DRM_IOCTL_GEM_CLOSE */
    case CM_NOUVEAU_GEM_FLINK: return ('d'<<8)|0x0au;   /* DRM_IOCTL_GEM_FLINK */
    case CM_NOUVEAU_GEM_OPEN: return ('d'<<8)|0x0bu;    /* DRM_IOCTL_GEM_OPEN */
    case CM_NOUVEAU_BO_WRITE: case CM_NOUVEAU_BO_READ: return CIUKI_DRM_IOCTL_MAP;
    default: return CIUKI_DRM_IOCTL_PRESENT;            /* SWAP, ADMISSION: the lease holder's */
    }
}
/* A CPU access to a DRI2 colour or depth buffer is the BO family's
 * attachment transfer: allowed in the scopes attachments.inc opens, counted
 * as there, a failure anywhere else. */
static void attachment_bo(const struct nouveau_mock *m,uint32_t command,const void *record) {
    if(command!=CM_NOUVEAU_BO_READ && command!=CM_NOUVEAU_BO_WRITE) return;
    const struct cm_nouveau_wire *w=record;const struct cm_nouveau_bo_range *r=(const void *)(w+1);
    for(unsigned n=0;n<NVM_BOS;n++) {
        const struct nvm_bo *b=&m->bos[n];
        if(!b->live || b->handle!=r->handle || !b->name || b->name>CM_NOUVEAU_NAME_DEPTH) continue;
        if(!(attachment_access || attachment_front_update || attachment_flip_blit)) {
            fprintf(stderr,"nouveau: CPU %s of DRI2 buffer %u (%u bytes) outside every attachment scope\n",
                command==CM_NOUVEAU_BO_READ?"read":"write",b->name,r->bytes);
            assert(!"attachment access outside its scope");
        }
        if(command==CM_NOUVEAU_BO_READ) attachment_read_bytes+=r->bytes; else attachment_write_bytes+=r->bytes;
    }
}
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct nv_client *c=p;
    if(a->format) return -EINVAL;
    if(c->render) {
        model.render_requests++;
        int permit=dra_render_permit(&dra_nouveau_table,linux_request(a->resource));
        if(permit) { model.render_refused++;return permit; }
    }
    /* The admission's reads are the device's own lifecycle check, before
     * any Direct3D frame; after it the raster model is off and the DRI2
     * buffers hold the oracle's constants again. */
    if(c->admitted && bytes>=sizeof(struct cm_nouveau_wire)+sizeof(struct cm_nouveau_bo_range))
        attachment_bo(&c->m,a->resource,data);
    int e=nouveau_mock_ioctl(&c->m,a->resource,data,bytes);
    if(!c->render && !c->admitted && a->resource==CM_NOUVEAU_ADMISSION) {
        const struct cm_nouveau_wire *w=data;
        assert(!e && w->bytes==sizeof(int32_t) && !*(const int32_t *)(w+1)); /* the rendered admission passed */
        assert(c->m.triangles>=2 && c->m.fragments && !c->m.raster_errors);
        c->admitted=1;c->m.raster_enabled=0;fill_dri2(&c->m,c->zcpp);model.admissions++;
    }
    if(!e && !c->render && a->resource==CM_NOUVEAU_BO_WRITE) { model.uploads++;model.uploaded+=bytes; }
    if(!e && !c->render && a->resource==CM_NOUVEAU_BO_READ) model.reads++;
    return e;
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    (void)p;(void)region;(void)at;(void)data;(void)bytes;(void)write;
    return -EINVAL; /* nouveau BO data travels as copied BO_WRITE/BO_READ controls */
}
static int present(void *p,const struct fb_device *fb) {
    struct nv_client *c=p;
    assert(!c->render && fb->generation==model.generation);
    model.presents++;return 0;
}
static int present_plane(void *,const struct fb_device *,uint32_t); /* mesa_common.inc: the selected plane */
static struct drm_driver nouveau_driver;
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    struct fb_device fb={.width=d3d_mode_w,.height=d3d_mode_h,.bpp=D3D_COLOR_BITS,
        .pitch=(d3d_mode_w*(D3D_COLOR_BITS/8u)+63u)&~63u,.generation=model.generation};
    int lease=a->token==model.token && a->generation==model.generation;
    int e=family_window_exchange(a,&lease);
    if(e<=0) return e;
    /* A render client's authority is its live process, not a lease
     * (render3d_transport.c: display_render_drm_live, then drm_dispatch with
     * the request verified). */
    if(a->token==CIUKI_DRM_RENDER_TOKEN) lease=1;
    /* render3d_transport.c: the present lease's requests are drm_dispatch_lease's
     * (display_present_drm_control with drm_lease_dispatch; drm.c window_open is
     * false for its OPEN); a render client's and a window drawable's drm_dispatch's. */
    if(lease && !d3d_windowed && a->token==model.token)
        return drm_dispatch_lease(model.service,10,a,data,a->bytes,&fb);
    return drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
}
#define D3D_DRM_DRIVER (&nouveau_driver)
#ifdef D3D_NOUVEAU_NO_RENDER_NODE
#define D3D_OPEN_RENDER NULL
/* drm.c refuses the render OPEN of a driver without open_render, device.c
 * render_open leaves the probe without a client and the nouveau probe screen
 * is refused (mesa_common.inc capability_guard). */
#define D3D_CAPS_REFUSED "no render minor on the nv2d owner (fx-nvops not in this tree)"
#else
#define D3D_OPEN_RENDER open_render
#endif
#define D3D_SURFACE_SETUP do { \
    nouveau_driver=(struct drm_driver){.id=CM_NOUVEAU_DRIVER_ID,.open=open_device,.close=close_device, \
        .control=command,.transfer=transfer,.present=present,.present_plane=present_plane, \
        .present_window=family_present_window,.open_render=D3D_OPEN_RENDER}; \
    model.service->device=&model; \
    model.service->heap_first=4u<<20;model.service->heap_end=31u<<20; \
} while(0)
#define D3D_EXTRA_CLEANUP { printf("D3D_MESA nouveau NV%02X pushbufs=%u methods=%u draws=%u swaps=%u bo_writes=%u (%llu bytes) " \
    "bo_reads=%u (%llu bytes) render: opens=%u closes=%u requests=%u refused=%u window requests=%u presents=%u\n", \
    (unsigned)D3D_NV_CHIPSET,model.gpu.pushbufs,model.gpu.methods,model.gpu.draws,model.gpu.swaps,model.gpu.bo_writes, \
    (unsigned long long)model.gpu.write_bytes,model.gpu.bo_reads,(unsigned long long)model.gpu.read_bytes, \
    model.render_opens,model.render_closes,model.render_requests,model.render_refused, \
    family_window_requests,family_window_presents); \
    assert(!model.primary && !model.render_live && !model.render_refused); }
#define D3D_TEXTURE_BYTES 4096u
#define D3D_RENDER_OPENS model.render_opens
#define D3D_RENDER_LIVE model.render_live
#define D3D_DRIVER_ID CM_NOUVEAU_DRIVER_ID
/* The layout follows the request (the leased mode), as the nv2d owner's. */
#define D3D_MODE_CHANGES 1
#define D3D_OPEN_SIZE(w,h) (*(w)=model.primary?model.primary->width:0,*(h)=model.primary?model.primary->height:0)
#define D3D_NEXT_GENERATION ((void)0) /* the owner's generation is the service's (layout) */
#define D3D_TEXTURE_UNITS D3D_NV_UNITS
#define D3D_LEGACY_TEXENV 0
#define D3D_TEXENV_ADD 1
#define D3D_BLEND_SQUARE 1
/* Wine 9 patch W12: NV1x/NV2x have the hardware constant colour
 * (nv10_state_raster.c), NV04/NV05 none (nv04_state_raster.c). */
#define D3D_BLEND_FACTOR (D3D_NV_CHIPSET>=0x10)
#define D3D_REJECTED 0u
/* The plane the 3D engine draws into: the colour surface offset last decoded
 * (mesa_nouveau_mock.h color_offset), and the DRI2 front or back buffer's. */
static unsigned dri2_offset(unsigned name) {
    assert(model.primary);
    for(unsigned n=0;n<NVM_BOS;n++) if(model.primary->m.bos[n].live && model.primary->m.bos[n].name==name)
        return model.primary->m.bos[n].offset;
    assert(!"no DRI2 buffer");return 0;
}
#define D3D_DRAW_OFFSET() (assert(model.primary && model.primary->m.color_offsets),model.primary->m.color_offset)
#define D3D_PLANE_OFFSET(back) dri2_offset((back)?CM_NOUVEAU_NAME_BACK:CM_NOUVEAU_NAME_FRONT)
/* The window drawable's DRI2 swap (CM_NOUVEAU_SWAP, the nv2d DDX copy of the
 * back buffer into the front buffer, mesa_nouveau_mock.h). */
#define D3D_SWAPS (model.primary?model.primary->m.swaps:0u)
#define D3D_SWAP_PLANES(destination,source) (*(destination)=dri2_offset(CM_NOUVEAU_NAME_FRONT),*(source)=dri2_offset(CM_NOUVEAU_NAME_BACK))
#define D3D_TEXTURE_UPLOADS model.uploaded
#define D3D_TRIANGLES (model.primary?model.primary->m.draws:model.gpu.draws)
#define D3D_PCI_VENDOR 0x10deu
/* Wine 9 directx.c card table: 10de:0020 CARD_NVIDIA_RIVA_TNT and 10de:0110
 * CARD_NVIDIA_GEFORCE2_MX are known (nv4_disp.dll, their table names equal
 * CiukiOS's); 10de:0250 is not (wined3d.dll, CiukiOS's description). */
#if D3D_NV_CHIPSET != 0x25
#define D3D_WINED3D_DRIVER "nv4_disp.dll"
#endif
#define D3D_PCI_DEVICE D3D_NV_DEVICE
#define D3D_VRAM_BYTES (32u<<20) /* NOUVEAU_GETPARAM_FB_SIZE of the stand-in */
#include "mesa_common.inc"
