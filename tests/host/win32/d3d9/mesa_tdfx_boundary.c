/* SPDX-License-Identifier: MIT
 * fx-d3d89 round 2 (item 6): Production WGL stdcall front end -> shared Mesa
 * (the Mesa 7.11.2 tdfx driver over the complete Glide3x h5 DRI library) ->
 * copied DRM -> the kernel's tdfx owner (src/kernel/drivers/video/tdfx/
 * mesa_owner.c, unmodified: layout, open, control, transfer, present) -> the
 * command-FIFO verifier (mesa_drm.c) and transport (mesa_transport.c) -> the
 * independent chip model of tests/host/mesa_tdfx_mock.h, as
 * tests/host/mesa_tdfx_wgl_test.c wires them. Built twice: Voodoo3
 * (PCI 121a:0005, 16 bpp only, two TMUs, no texture_env_combine) and, with
 * D3D_TDFX_NAPALM, the VSA-100 (121a:0009, Voodoo4/Voodoo5, 32 bpp,
 * napalm_extensions). Glide keeps one board per process: one chip per
 * binary. The display lease, the window region's copy (window_family.inc)
 * and the colour/depth attachments read by WineD3D (attachments.inc) are
 * modelled; the chip model executes 2D blits and counts 3D commands. No
 * raster, timing or hardware claim. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "ciuki_mesa.h"
#include "mesa_tdfx_mock.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "attachments.inc"
#ifdef D3D_TDFX_NAPALM
#define TDFX_DEVICE 0x0009u    /* VSA-100: Voodoo4 4500, Voodoo5 5500 */
#ifndef D3D_COLOR_BITS
#define D3D_COLOR_BITS 32      /* build.py --color 16: its 16 bpp mode */
#endif
#define TDFX_HEAP_END 0x2000000u
#define TDFX_NAPALM 1
#else
#define TDFX_DEVICE 0x0005u    /* Voodoo3 */
#define D3D_COLOR_BITS 16      /* tdfx_mesa_layout: 32 bpp only on napalm */
#define TDFX_HEAP_END 0x1000000u
#define TDFX_NAPALM 0
#endif
static struct {
    struct { unsigned rejected; } gpu;
    struct chip *chip;
    struct tdfx_mesa_owner owner;
    struct tdfx_mesa_config config;   /* the last client's layout (tdfx_mesa_layout) */
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes,submits;
    unsigned token,generation;
    int qualified,no_lease;
    HDC dc;
    unsigned char *texture;
} model;
static struct tdfx_fifo_stats fifo_stats;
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
extern DWORD W32API w32_gdi_gamma_presenter(BOOL);
#include <w32/display_lease.h>
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window>=7 && window<24);
    *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),bpp==32?1u:bpp==16?2u:4u /* CIUKI_PRESENT_* */};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window>=7 && window<24); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
/* The qualified owner (tdfx3d_owner.c/mesa_platform.c on the target), as
 * mesa_tdfx_wgl_test.c fakes it: verified packets through the transport. */
static int owner_submit(void *ctx,const struct tdfx_mesa_config *c,const uint32_t *w,uint32_t n) {
    (void)ctx;model.submits++;
    int e=tdfx_fifo_submit(&chip_io,c,w,n,&fifo_stats);
    if(!e) chip_assert_restored(model.chip);
    return e;
}
static int owner_memory(void *ctx,uint32_t at,void *data,uint32_t bytes,int write) {
    (void)ctx;assert(at>=model.service->heap_first && bytes<=VRAM_BYTES-at && !model.chip->enabled);
    if(write) memcpy(model.chip->vram+at,data,bytes); else memcpy(data,model.chip->vram+at,bytes);
    return 0;
}
static void owner_lost(void *ctx) { (void)ctx;assert(!"owner lost"); }
struct tdfx_mesa_owner *tdfx3d_mesa_owner(void *device) { return device==&model.owner ? &model.owner : NULL; }
static struct drm_driver tdfx_drm; /* the owner's driver; the window copy modelled */
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    int e=tdfx_mesa_drm_driver.open(s,a,i,p);
    if(!e && a->kind!=CIUKI_DRM_QUERY) {
        assert(!tdfx_mesa_layout(TDFX_DEVICE,a->width,a->height,a->format,a->levels,s->heap_first,s->heap_end,&model.config));
        attachment_depth_bits=a->levels;model.opens++;
    }
    return e;
}
static int close_device(void *p) { int e=tdfx_mesa_drm_driver.close(p);if(!e)model.closes++;return e; }
/* WineD3D's colour/depth readbacks reach the modelled attachments; the
 * production transfer (tiled back/aux rows) is covered by
 * mesa_tdfx_wgl_test.c. Textures go through the FIFO (packet 5). */
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    (void)p;return attachment_transfer(region,at,data,bytes,write);
}
static int present(void *p,const struct fb_device *fb) {
    int e=tdfx_mesa_drm_driver.present(p,fb);
    if(!e) model.presents++;
    return e;
}
static int control(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    int e=tdfx_mesa_drm_driver.control(p,a,data,bytes);
    if(e) { model.gpu.rejected++;fprintf(stderr,"DRM control command=%#x bytes=%u error=%d\n",a->resource,bytes,e); }
    return e;
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    /* The leased scanout at 0 (owner.scanout), the mode's pitch. */
    struct fb_device fb={.width=d3d_mode_w,.height=d3d_mode_h,.bpp=D3D_COLOR_BITS,
        .pitch=d3d_mode_w*(D3D_COLOR_BITS/8u),.generation=model.generation};
    int lease=a->token==model.token && a->generation==model.generation;
    int e=family_window_exchange(a,&lease);
    if(e<=0) return e;
    e=drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
    if(e && a->kind!=CIUKI_DRM_CONTROL)
        fprintf(stderr,"DRM kind=%u %ux%u format=%u levels=%u error=%d\n",a->kind,a->width,a->height,a->format,a->levels,e);
    return e;
}
/* fx-d3d89 round 3 (item 3): gdi32's accelerated pixel formats
 * (pixelformat.c accelerated_formats -> gdi32/render3d.c -> provider.inc
 * query_caps, one CIUKI_R3D_QUERY per format) come on the target from the
 * kernel's tdfx caps at the mode's depth (round 4: the system OpenGL's,
 * tdfx3d_backend.c system_gl_caps), filtered per format by
 * render3d_transport.c render3d_filter_query. The
 * boundary answers that QUERY with both production functions over a
 * qualified device of the boundary's chip and mode, so ChoosePixelFormat
 * (the capability guard's and WineD3D's) ranks what a CiukiOS Voodoo3 or
 * VSA-100 ranks. Every other render3d action keeps the former answer
 * (-ENOSYS: the native encoder's contexts are not modelled here); its
 * execution entries are not reachable. */
#include "src/kernel/drivers/video/render3d_transport.h"
#include "src/kernel/drivers/video/tdfx/tdfx3d.h"
int tdfx3d_encode(const struct tdfx3d_experiment *d,const struct render3d_request *q,
    struct render3d_resource *const r[R3D_REFS],struct tdfx3d_commands *out)
{ (void)d;(void)q;(void)r;(void)out;assert(!"native encoder");return -ENOSYS; }
int tdfx3d_experiment_run(struct tdfx3d_experiment *d,const struct render3d_request *q,
    struct render3d_resource *const r[R3D_REFS])
{ (void)d;(void)q;(void)r;assert(!"native encoder");return -ENOSYS; }
int tdfx3d_owner_attach(struct render3d_service *s,const struct render3d_host *h,uint32_t g)
{ (void)s;(void)h;(void)g;assert(!"native owner");return -ENOSYS; }
static unsigned gdi_queries,gdi_accelerated,native_queries,native_accelerated;
int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *a,void *payload) {
    if(a->action!=CIUKI_R3D_QUERY) return -ENOSYS;
    assert(payload && a->bytes==sizeof(struct ciuki_r3d_caps));
    struct tdfx3d_experiment d={.chip=TDFX_NAPALM?TDFX3D_VSA100:TDFX3D_VOODOO3,.generation=12,.qualified=true,
        .claimed=true,.shadow_valid=true,.phase_pass={true,true,true,true},.texture_bytes=2u<<20,
        .mode_width=d3d_mode_w,.mode_height=d3d_mode_h,.mode_bpp=D3D_COLOR_BITS};
    /* fx-d3d89 round 4 (lead decision 2): gdi32 ranks with the system
     * OpenGL's QUERY (CIUKI_R3D_QUERY_SYSTEM_GL), answered by the production
     * render3d_wire_system_gl/render3d_filter_query over the backend's
     * system_gl_caps (Mesa's formats); the native caps stay the encoder's. */
    /* opengl32's hardware provider still asks the native QUERY (resource 0) before a native OPEN. */
    assert(a->resource==CIUKI_R3D_QUERY_SYSTEM_GL || !a->resource);
    struct render3d_service service={.backend=tdfx3d_backend(),.device=&d};
    struct ciuki_r3d_caps snapshot,system_gl,filtered;
    tdfx3d_backend()->query_caps(&d,&snapshot);
    assert(snapshot.depth_formats==CIUKI_R3D_D16);
    render3d_wire_system_gl(&service,&snapshot,&system_gl);
    render3d_filter_query(&snapshot,&system_gl,a,&filtered);
    memcpy(payload,&filtered,sizeof(filtered));
    if(a->resource) { gdi_queries++;gdi_accelerated+=filtered.features!=0; }
    else { native_queries++;native_accelerated+=filtered.features!=0; }
    return 0;
}
#define D3D_DRM_DRIVER (&tdfx_drm)
#define D3D_NEXT_GENERATION (model.owner.generation++) /* fx-d3dbeta --probe-cost */
#define D3D_SURFACE_SETUP do { \
    model.chip=chip_new(); \
    model.owner=(struct tdfx_mesa_owner){.ready=1,.generation=12,.device=TDFX_DEVICE,.scanout=0, \
        .scanout_pitch=d3d_mode_w*(D3D_COLOR_BITS/8u),.ctx=&model,.submit=owner_submit,.memory=owner_memory, \
        .lost=owner_lost}; \
    tdfx_drm=tdfx_mesa_drm_driver; \
    tdfx_drm.id=D3D_DRIVER_ID;tdfx_drm.open=open_device;tdfx_drm.close=close_device; \
    tdfx_drm.control=control;tdfx_drm.transfer=transfer;tdfx_drm.present=present; \
    tdfx_drm.present_window=family_present_window; \
    model.service->device=&model.owner;model.service->heap_first=0x300000u;model.service->heap_end=TDFX_HEAP_END; \
} while(0)
#define D3D_EXTRA_CLEANUP { printf("D3D_MESA tdfx triangles=%llu blits=%llu swaps=%llu texture_words=%llu submits=%u " \
    "window requests=%u presents=%u gdi queries=%u accelerated=%u native queries=%u accelerated=%u\n",(unsigned long long)model.chip->triangles,(unsigned long long)model.chip->blits, \
    (unsigned long long)model.chip->swaps,(unsigned long long)model.chip->texture_words,model.submits, \
    family_window_requests,family_window_presents,gdi_queries,gdi_accelerated,native_queries,native_accelerated); \
    assert(!model.chip->dropped_seen);chip_free(model.chip);model.chip=NULL; }
#define D3D_TEXTURE_BYTES 4096u
#define D3D_DRIVER_ID 9 /* CM_TDFX_DRIVER */
#define D3D_MODE_CHANGES 1 /* the client is the lease's size (d3d_mode_w/h) */
#define D3D_OPEN_SIZE(w,h) (*(w)=model.config.width,*(h)=model.config.height)
/* Mesa 7.11.2 tdfx_context.c: card_extensions (GL_EXT_texture_env_add, no
 * combine) on every chip, napalm_extensions (GL_ARB/EXT_texture_env_combine,
 * GL_NV_blend_square, S3TC) on the VSA-100; two TMUs except Banshee
 * (MaxTextureUnits). */
#define D3D_LEGACY_TEXENV (!TDFX_NAPALM)
#define D3D_TEXENV_ADD 1
#define D3D_BLEND_SQUARE TDFX_NAPALM
#define D3D_TEXTURE_UNITS 2u
#define D3D_REJECTED model.gpu.rejected
#define D3D_TEXTURE_UPLOADS (unsigned)(model.chip->texture_words*4u)
#define D3D_TRIANGLES (unsigned)model.chip->triangles
/* The window drawable's swap (Glide3x h5 grDRIBufferSwap: the tiled back
 * buffer blitted into the linear front buffer, one copy per cliprect). */
#define D3D_SWAPS (unsigned)model.chip->swaps
#define D3D_SWAP_PLANES(destination,source) (*(destination)=model.chip->swap_destination,*(source)=model.chip->swap_source)
#define D3D_PLANE_OFFSET(back) ((back)?model.config.back:model.config.front)
/* The 3D colour buffer Glide last selected (FBI colBufferAddr, index 0x7b;
 * mesa_drm.c I_COLADDR). */
#define D3D_DRAW_OFFSET() (model.chip->fbi[0x7b]&0x3ffffffu)
/* fx-d3d89 round 2: the board the kernel reports (mesa_common.inc gl_host_display_query). */
#define D3D_PCI_VENDOR 0x121au
#define D3D_PCI_DEVICE TDFX_DEVICE
#ifdef D3D_TDFX_NAPALM
#define D3D_VRAM_BYTES (32u<<20) /* Voodoo4 4500: 32 MiB (the chip model's VRAM) */
#define D3D_ADAPTER_NAME "3Dfx Interactive Voodoo 4 / Voodoo 5"
#else
#define D3D_VRAM_BYTES (16u<<20) /* Voodoo3 2000/3000: 16 MiB */
#define D3D_ADAPTER_NAME "3Dfx Interactive Voodoo 3"
#endif
/* fx-d3d89 round 3: the production owner has no present_plane, so its OPEN
 * reply has no CIUKI_DRM_INFO_PRESENT_PLANE (abi.h): opengl32 selects no plane
 * and a Direct3D 7 Flip is Wine's blit into the back buffer and the swap
 * (mesa_common.inc d3d_native_check_flip). */
#define D3D_SELECTED_PLANES 0
#include "mesa_common.inc"
