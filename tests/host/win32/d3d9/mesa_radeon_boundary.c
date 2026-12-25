/* SPDX-License-Identifier: MIT
 * fx-d3d89 round 2 (item 6): Production WGL stdcall front end -> shared Mesa
 * (R100 or R200 driver, sdk/mesa/drivers/radeon) -> copied DRM -> the
 * kernel's Radeon owner (src/kernel/drivers/video/radeon2d/mesa_owner.c,
 * unmodified) -> the original Linux v4.4 radeon verifier port
 * (radeon2d/mesa) -> the independent CP decoder of
 * tests/host/mesa_radeon_mock.h, as tests/host/mesa_radeon_wgl_test.c wires
 * them. Built twice: R100 (RV200, Radeon 7500) and, with D3D_RADEON_R200,
 * R200 (Radeon 8500), whose hardware constant blend colour WineD3D keeps
 * (ciuki-platform.patch W3 refinement). The owner's own open, control,
 * present and transfer run; the display lease, the window region's copy
 * (window_family.inc, as the other DRI1 families) and the colour/depth
 * attachments read by WineD3D (attachments.inc) are modelled. No hardware
 * timing or rasterization is inferred. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "radeon_drm.h"
#include "mesa_radeon_mock.h"
#include "src/kernel/drivers/video/radeon2d/radeon3d.h"
#include "src/kernel/drivers/video/radeon2d/mesa_owner.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "attachments.inc"
#ifndef D3D_COLOR_BITS
#define D3D_COLOR_BITS 32
#endif
#ifdef D3D_RADEON_R200
#define RADEON_PCI 0x514cu /* Radeon 8500 (R200 QL) */
#define RADEON_FAMILY FAMILY_R200
#define RADEON_R200 1
#else
#define RADEON_PCI 0x5157u /* Radeon 7500 (RV200 QW) */
#define RADEON_FAMILY FAMILY_RV200
#define RADEON_R200 0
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
/* No hardware gamma: the Radeon owner has no lease_gamma. */
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
/* The qualified owner's lifecycle callbacks (mesa_radeon_wgl_test.c). */
static int owner_initialize(void *ctx,const struct radeon_mesa_config *c) {
    struct mock *m=ctx;m->config=*c;
    m->registers[0x15e0/4]=m->registers[0x15e4/4]=m->registers[0x15e8/4]=0;
    return 0;
}
static int owner_guards(void *ctx,const struct radeon_mesa_config *c) { (void)c;return idle(ctx); }
static int owner_release(void *ctx) { (void)ctx;return 0; }
static struct radeon_mesa_owner owner;
static struct radeon_engine engine;
static struct radeon3d_device device;
/* The owner's driver; the window copy modelled. fx-d3d89 round 3: no
 * present_plane, as the production radeon_mesa_drm_driver (round 2 modelled
 * one, and D3D_PRODUCTION_DRIVER_TABLE=1 removed it). */
static struct drm_driver radeon_driver;
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    int e=radeon_mesa_drm_driver.open(s,a,i,p);
    if(!e && a->kind!=CIUKI_DRM_QUERY) { attachment_depth_bits=a->levels;model.opens++; }
    return e;
}
static int close_device(void *p) { int e=radeon_mesa_drm_driver.close(p);model.closes++;return e; }
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    if(region!=CIUKI_DRM_TEXTURE) return attachment_transfer(region,at,data,bytes,write);
    int e=radeon_mesa_drm_driver.transfer(p,region,at,data,bytes,write);
    if(!e && write) { model.uploads++;model.uploaded+=bytes; }
    return e;
}
static int present(void *p,const struct fb_device *fb) {
    int e=radeon_mesa_drm_driver.present(p,fb);
    if(!e) model.presents++;
    return e;
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    /* The leased scanout as the owner's present checks it (format, 64-byte pitch). */
    struct fb_device fb={.width=d3d_mode_w,.height=d3d_mode_h,.bpp=D3D_COLOR_BITS,
        .pitch=(d3d_mode_w*(D3D_COLOR_BITS/8u)+63u)&~63u,.generation=model.generation};
    int lease=a->token==model.token && a->generation==model.generation;
    int e=family_window_exchange(a,&lease);
    if(e<=0) return e;
    return drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
}
#define D3D_DRM_DRIVER (&radeon_driver)
#define D3D_NEXT_GENERATION (owner.generation++) /* fx-d3dbeta --probe-cost */
#define D3D_SURFACE_SETUP do { \
    memset(&model.gpu,0,sizeof(model.gpu)); \
    model.gpu.r200=RADEON_R200;model.gpu.origin_vertices=1; \
    model.gpu.vram=calloc(1,0x1000000);model.gpu.gart=calloc(1,RADEON_MESA_HEAP_BYTES); \
    assert(model.gpu.vram && model.gpu.gart); \
    owner=(struct radeon_mesa_owner){.transport={.ctx=&model.gpu,.submit=submit,.idle=idle,.gart_write=gart_write, \
        .memory=memory_transfer,.gart_write_user=gart_write_user}, \
        .chip={.pci_id=RADEON_PCI,.family=RADEON_FAMILY,.r200=RADEON_R200,.mc_fb_location=TEST_MC_FB_LOCATION, \
               .config_aper_size=0x04000000u}, \
        .generation=12,.ready=1,.initialize=owner_initialize,.guards=owner_guards,.release=owner_release}; \
    engine=(struct radeon_engine){.fb={.width=d3d_mode_w,.height=d3d_mode_h,.bpp=D3D_COLOR_BITS, \
        .pitch=(d3d_mode_w*(D3D_COLOR_BITS/8u)+63u)&~63u}}; \
    device=(struct radeon3d_device){.mesa_owner=&owner,.engine=&engine}; \
    radeon_driver=radeon_mesa_drm_driver; \
    radeon_driver.id=D3D_DRIVER_ID;radeon_driver.open=open_device;radeon_driver.close=close_device; \
    radeon_driver.transfer=transfer;radeon_driver.present=present; \
    radeon_driver.present_window=family_present_window; \
    model.service->device=&device;model.service->heap_first=0x200000;model.service->heap_end=0x1000000; \
} while(0)
#define D3D_EXTRA_CLEANUP { printf("D3D_MESA radeon draws=%u swaps=%u presents=%u clears=%u blits=%u texture_bytes=%llu gart_writes=%u window requests=%u presents=%u\n", \
    model.gpu.draws,model.gpu.swaps,model.gpu.presents,model.gpu.clears,model.gpu.blits, \
    (unsigned long long)model.gpu.uploaded,model.gpu.gart_writes,family_window_requests,family_window_presents); \
    free(model.gpu.vram);model.gpu.vram=NULL;free(model.gpu.gart);model.gpu.gart=NULL; \
    free(model.gpu.saved);model.gpu.saved=NULL;assert(!model.gpu.allocations); }
#define D3D_TEXTURE_BYTES 4096u
#define D3D_DRIVER_ID 7 /* RADEON_MESA_DRIVER_ID */
#define D3D_MODE_CHANGES 1 /* the owner sizes the client from the lease (d3d_mode_w/h) */
#define D3D_OPEN_SIZE(w,h) (*(w)=model.gpu.config.width,*(h)=model.gpu.config.height)
/* Mesa 7.11.2 radeon_context.c / r200_context.c card_extensions: texture_env_combine
 * and texture_env_add, GL_NV_blend_square; R100 three texture units, R200 six
 * (radeon_screen.c DRI_CONF_MAX_TEXTURE_UNITS). */
#define D3D_LEGACY_TEXENV 0
#define D3D_TEXENV_ADD 1
#define D3D_BLEND_SQUARE 1
#define D3D_BLEND_FACTOR RADEON_R200 /* r200_state.c blend_factor; R100 has no constant colour */
#define D3D_TEXTURE_UNITS (RADEON_R200?6u:3u)
#define D3D_PLANE_OFFSET(back) ((back)?model.gpu.config.back:model.gpu.config.front)
#define D3D_DRAW_OFFSET() (model.gpu.registers[0x1c40/4]-FB_BASE) /* RB3D_COLOROFFSET */
#define D3D_REJECTED 0u
#define D3D_TEXTURE_UPLOADS (unsigned)(model.gpu.uploaded+model.gpu.gart_bytes)
#define D3D_TRIANGLES model.gpu.draws
/* The window drawable's DRI1 swap (radeon_cp_dispatch_swap: back into front). */
#define D3D_SWAPS model.gpu.swaps
#define D3D_SWAP_PLANES(destination,source) (*(destination)=model.gpu.swap_destination,*(source)=model.gpu.swap_source)
/* fx-d3d89 round 2: the board the kernel reports (mesa_common.inc gl_host_display_query). */
#define D3D_PCI_VENDOR 0x1002u
#define D3D_PCI_DEVICE RADEON_PCI
#define D3D_VRAM_BYTES (64u<<20) /* TEST_MC_FB_LOCATION: 64 MiB at FB_BASE */
#ifdef D3D_RADEON_R200
#define D3D_ADAPTER_NAME "RADEON 8500 SERIES"
/* WineD3D's table knows 1002:514c (CARD_AMD_RADEON_8500): its entry stays. */
#define D3D_WINED3D_DESCRIPTION "ATI RADEON 8500 SERIES"
#define D3D_WINED3D_DRIVER "ati2dvag.dll"
#else
#define D3D_ADAPTER_NAME "RADEON 7500 SERIES"
#endif
/* fx-d3d89 round 3: the production owner has no present_plane, so its OPEN
 * reply has no CIUKI_DRM_INFO_PRESENT_PLANE (abi.h): opengl32 selects no plane
 * and a Direct3D 7 Flip is Wine's blit into the back buffer and the swap
 * (mesa_common.inc d3d_native_check_flip). */
#define D3D_SELECTED_PLANES 0
#include "mesa_common.inc"
