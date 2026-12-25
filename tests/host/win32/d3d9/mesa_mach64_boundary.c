/* SPDX-License-Identifier: MIT
 * fx-d3d89: Production WGL stdcall front end -> shared Mesa (mach64 adapter,
 * sdk/mesa/drivers/mach64) -> copied DRM -> the drm.git mach64 DRI1 module
 * port in pseudo-DMA mode (src/kernel/drivers/video/mach64/mesa, unmodified
 * upstream mach64_dma.c/mach64_state.c/mach64_irq.c) -> the independent
 * register/VRAM decoder of tests/host/mesa_mach64_mock.h. As in the other
 * family boundaries, the owner layer around the module (the kernel's
 * mach64/mesa_owner.c: layout, idle/guard proofs, the 2D scanout copy) is
 * modelled here: the client layout is the owner's own mach64_mesa_layout
 * (xf86-video-mach64 6.9.6 atimach64exa.c DRI order), the depth is D16 only
 * (atidri.c ATIDRIKernelInit depth_bpp = 16), the desktop is RGB565 as in
 * tests/host/mesa_mach64_wgl_test.c. Display lease and MMIO are mocked; no
 * hardware timing or rasterization is inferred. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "mesa_mach64_mock.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/mach64/mesa_drm.h"
#include <ciuki/fbdev.h>
#include "attachments.inc"
#ifndef D3D_COLOR_BITS
#define D3D_COLOR_BITS 16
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
/* No hardware gamma: the Mach64 owner has no lease_gamma. */
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static void *allocate(void *ctx,size_t bytes) { return mock_alloc(ctx,bytes); }
static void deallocate(void *ctx,void *p) { mock_free(ctx,p); }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
/* The trial-class board: Rage Mobility (0x4c4d, as mesa_mach64_wgl_test.c),
 * 8 MiB, the 3D heap after a 640x480 RGB565 scanout (0x96000) up to the
 * owner's last page below the mock's VRAM end. */
#define MACH64_CHIPSET 0x4c4du
#define MACH64_HEAP_FIRST 0x96000u
#define MACH64_HEAP_END 0x7fe000u
static struct mach64_mesa_config current; /* the open client's layout */
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    (void)s;
    /* mesa_owner.c open_device: 16 or 32 bpp colour, D16 only. */
    if((a->format!=16 && a->format!=32) || a->levels!=16) return -95;
    struct mach64_mesa_config c;
    int e=mach64_mesa_layout(MACH64_CHIPSET,MACH64_HEAP_FIRST,MACH64_HEAP_END,a->width,a->height,a->format,&c);
    if(e) return e;
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=MACH64_MESA_DRIVER_ID,.chipset=MACH64_CHIPSET,
        .generation=model.generation,.width=a->width,.height=a->height,.color_bits=a->format,.depth_bits=16,
        .heap_first=c.heap_first,.heap_bytes=c.heap_bytes,.front=c.front,.back=c.back,.depth=c.depth,
        .color_pitch=c.pitch*(a->format/8u),.depth_pitch=c.pitch*2u,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.aperture_pitch=8192};
    if(a->kind==CIUKI_DRM_QUERY) { *p=NULL;return 0; }
    attachment_depth_bits=16;
    current=c;model.gpu.config=c;
    struct mach64_mesa_host h=mock_host(&model.gpu);
    model.gpu.drm=mach64_mesa_create(&h,&c);assert(model.gpu.drm);
    model.opens++;*p=&model.gpu;return 0;
}
static int close_device(void *p) {
    struct mock *m=p;assert(!mach64_mesa_idle(m->drm)); /* mesa_owner.c close: the module's idle proof */
    mach64_mesa_destroy(m->drm);m->drm=0;model.closes++;return 0;
}
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct mock *m=p;if(a->format) return -EINVAL; /* mesa_owner.c control */
    return mach64_mesa_control(m->drm,a->resource,data,bytes,&a->sequence_lo);
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    struct mock *m=p;
    if(region!=CIUKI_DRM_TEXTURE)return attachment_transfer(region,at,data,bytes,write);
    assert(write);
    int e=mach64_mesa_transfer(m->drm,region,at,data,bytes,1);
    if(!e) { model.uploads++;model.uploaded+=bytes; }
    return e;
}
static int present(void *p,const struct fb_device *fb) {
    struct mock *m=p;assert(fb->generation==model.generation && !mach64_mesa_idle(m->drm));
    model.presents++;return 0;
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    struct fb_device fb={.width=d3d_mode_w,.height=d3d_mode_h,.bpp=d3d_native_color_bits(),.generation=model.generation};
    int lease=a->token==model.token && a->generation==model.generation;
    int e=family_window_exchange(a,&lease);
    if(e<=0) return e;
    return drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
}
/* The module's refusals (preflight or its vertex verification) and faults. */
static unsigned mach64_rejected(void) {
    struct mach64_mesa_stats s;memset(&s,0,sizeof(s));
    if(model.gpu.drm) mach64_mesa_get_stats(model.gpu.drm,&s);
    return (unsigned)(s.rejected+s.faults);
}
#define D3D_SURFACE_SETUP (model.gpu.vram=calloc(1,MOCK_VRAM),assert(model.gpu.vram))
#define D3D_EXTRA_CLEANUP { printf("D3D_MESA mach64 draws=%u textured=%u multitextured=%u swaps=%u clears=%u hostdata=%llu window requests=%u presents=%u\n", \
    model.gpu.draws,model.gpu.textured,model.gpu.multitextured,model.gpu.swaps,model.gpu.clears, \
    (unsigned long long)model.gpu.uploaded,family_window_requests,family_window_presents); \
    free(model.gpu.vram);model.gpu.vram=NULL;free(model.gpu.saved);model.gpu.saved=NULL;assert(!model.gpu.allocations); }
#define D3D_TEXTURE_BYTES 4096u
#define D3D_DRIVER_ID 8
#define D3D_MODE_CHANGES 1 /* open_device sizes the client from the lease (d3d_mode_w/h) */
#define D3D_OPEN_SIZE(w,h) (*(w)=current.width,*(h)=current.height)
/* Mesa 7.11.2 mach64_context.c card_extensions: GL_ARB_multitexture (2 units),
 * GL_EXT_texture_edge_clamp, GL_MESA_ycbcr_texture: no texture_env_combine
 * or texture_env_add, so WineD3D takes its legacy texture-environment path. */
#define D3D_LEGACY_TEXENV 1
#define D3D_TEXENV_ADD 0
#define D3D_PLANE_OFFSET(back) ((back)?current.back:current.front)
/* fx-d3dbeta: the swaps the decoder counts (FRGD_SRC_BLIT back -> front) and
 * their planes, so a windowed Direct3D 7 Blt is checked as on the other DRI1
 * families (mesa_common.inc d3d_native_window_blt). */
#define D3D_SWAPS model.gpu.swaps
#define D3D_SWAP_PLANES(destination,source) (*(destination)=model.gpu.swap_destination,*(source)=model.gpu.swap_source)
#define D3D_DRAW_OFFSET() ((model.gpu.last_dst&0xfffffu)*8u)
#define D3D_REJECTED mach64_rejected()
#define D3D_TEXTURE_UPLOADS (unsigned)model.gpu.uploaded
#define D3D_TRIANGLES model.gpu.draws
#define D3D_BLEND_SQUARE 0 /* fx-d3d89: Mesa 7.11.2 mach64_context.c card_extensions: no GL_NV_blend_square */
/* fx-d3d89 round 2: the board the kernel reports (mesa_common.inc gl_host_display_query): the Rage Mobility the mock decodes (MACH64_CHIPSET, MOCK_VRAM). */
#define D3D_PCI_VENDOR 0x1002u
#define D3D_PCI_DEVICE MACH64_CHIPSET
#define D3D_VRAM_BYTES MOCK_VRAM
#define D3D_ADAPTER_NAME "AMD/ATI Rage Mobility AGP 2x Series"
/* fx-d3d89 round 3: the production owner has no present_plane, so its OPEN
 * reply has no CIUKI_DRM_INFO_PRESENT_PLANE (abi.h): opengl32 selects no plane
 * and a Direct3D 7 Flip is Wine's blit into the back buffer and the swap
 * (mesa_common.inc d3d_native_check_flip). */
#define D3D_SELECTED_PLANES 0
#include "mesa_common.inc"
