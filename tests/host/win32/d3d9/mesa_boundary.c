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
BOOL w32_user_gl_target(DWORD dc,DWORD *v) {
    if(dc!=model.dc) { unsigned i;for(i=0;i<16;i++)if(extra_dc[i]==dc)break;if(i==16)return 0; }
    v[0]=d3d_mode_w;v[1]=d3d_mode_h;v[2]=7;v[3]=1;return 1;
}
BOOL w32_user_gl_damage(DWORD dc) { return dc==model.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0]=d3d_mode_w;v[1]=d3d_mode_h;v[2]=D3D_COLOR_BITS;return 1; }
extern DWORD W32API w32_gdi_gamma_presenter(BOOL);
/* q3gl16: USER's real lease tuple (8 words, surface format last). */
#include <w32/display_lease.h>
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window>=7 && window<24);if(getenv("D3D_VERBOSE"))fprintf(stderr,"LEASE %ux%u %u\n",w,h,bpp); *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),bpp==32?1u:bpp==16?2u:4u /* CIUKI_PRESENT_* */};return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window>=7 && window<24); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static struct mesa_drm_config current; /* fx-d3dhl: the open client layout */
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
/* fx-d3dhl: the client layout the production Savage owner computes
 * (src/kernel/drivers/video/s3savage/savage3d_owner.c mesa_open): 128-byte
 * pitches, 16-row plane heights, guard pages between the planes, and the
 * texture heap from what the planes leave of the card heap. */
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    (void)s; if(a->format!=D3D_COLOR_BITS || (a->levels!=16 && a->levels!=24) || (a->format==16 && a->levels!=16)) return -95;
    struct mesa_drm_config c=layout();
    c.width=d3d_mode_w;c.height=d3d_mode_h;c.color_bits=a->format;c.depth_bits=a->levels;
    c.color_pitch=(c.width*(c.color_bits/8)+127u)&~127u;
    c.depth_pitch=(c.width*(c.depth_bits==16?2:4)+127u)&~127u;
    uint32_t color=(c.color_pitch*((c.height+15)&~15u)+4095u)&~4095u;
    uint32_t depth=(c.depth_pitch*((c.height+15)&~15u)+4095u)&~4095u;
    c.front=c.heap_first+4096;c.back=c.front+color+8192;c.depth=c.back+color+8192;c.texture=c.depth+depth+8192;
    uint64_t end=(uint64_t)c.heap_first+c.heap_bytes;
    c.texture_bytes=end>(uint64_t)c.texture+4096u ? (uint32_t)((end-c.texture-4096u)&~4095ull) : 0;
    assert(c.texture_bytes>=0x200000u);
    if(c.texture_bytes>layout().texture_bytes) c.texture_bytes=layout().texture_bytes; /* model.texture capacity */
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=1,.chipset=7,.generation=model.generation,
        .width=c.width,.height=c.height,.color_bits=c.color_bits,.depth_bits=c.depth_bits,.heap_first=c.heap_first,.heap_bytes=c.heap_bytes,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.aperture_pitch=8192};
    if(a->kind==CIUKI_DRM_QUERY) { *p=NULL;return 0; }
    attachment_depth_bits=a->levels;
    current=c;
    struct mesa_drm_host h={&model.gpu,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    model.gpu.drm=mesa_drm_create(&h,&c); assert(model.gpu.drm && !mesa_drm_start(model.gpu.drm));
    model.opens++; *p=&model.gpu;return 0;
}
static int close_device(void *p) { struct mock *m=p;mesa_drm_destroy(m->drm);m->drm=0;model.closes++;return 0; }
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct mock *m=p;return mesa_drm_wire_control(m->drm,a->resource,a->format,data,bytes,&a->sequence_lo);
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    (void)p;
    if(region!=CIUKI_DRM_TEXTURE)return attachment_transfer(region,at,data,bytes,write);
    assert(write);
    struct mesa_drm_config c=current; assert(at<=c.texture_bytes && bytes<=c.texture_bytes-at);
    memcpy(model.texture+at,data,bytes); model.uploads++;model.uploaded+=bytes;return 0;
}
static int present(void *p,const struct fb_device *fb) { (void)p;assert(fb->generation==model.generation);model.presents++;return 0; }
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    struct fb_device fb={.width=d3d_mode_w,.height=d3d_mode_h,.generation=model.generation};
    int lease=a->token==model.token && a->generation==model.generation;
    return drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
}

#define D3D_DRIVER_ID 1
#define D3D_PLANE_OFFSET(back) ((back)?current.back:current.front) /* fx-d3dhl */
#define D3D_DRAW_OFFSET() (((model.gpu.state[0x34]>>8)&0x3fffu)<<11)
#define D3D_REJECTED model.gpu.rejected
#define D3D_TEXTURE_UPLOADS model.uploaded
#include "mesa_common.inc"
