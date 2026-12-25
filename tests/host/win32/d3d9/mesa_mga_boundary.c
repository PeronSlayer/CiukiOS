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
#include "mesa_mga_mock.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "attachments.inc"
static struct {
    struct mga_mock gpu;
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes;
    unsigned token,generation;
    int qualified,no_lease;
    HDC dc;
    unsigned char *texture;
} model;
static HDC extra_dc[16];
static unsigned open_w,open_h; /* fx-d3dbeta: the last open client's size */
static void *extra_pixels[16];
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a,const char *b) { return strcmp(a,b); }
void w32_diag(const char *event,const char *module,const char *detail) { (void)event;(void)module;(void)detail; }
#include "window_family.inc"
BOOL w32_user_gl_target(DWORD dc,DWORD *v) {
    if(dc!=model.dc) { unsigned i;for(i=0;i<16;i++)if(extra_dc[i]==dc)break;if(i==16)return 0; }
    v[0]=d3d_mode_w;v[1]=d3d_mode_h;v[2]=7;v[3]=!d3d_windowed;return 1; /* fx-d3dsav round 6: a captioned window; fx-d3dbeta: the current mode */
}
BOOL w32_user_gl_damage(DWORD dc) { return dc==model.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0]=d3d_mode_w;v[1]=d3d_mode_h;v[2]=32;return 1; }
extern DWORD W32API w32_gdi_gamma_presenter(BOOL);
/* q3gl16: USER's real lease tuple (8 words, surface format last). */
#include <w32/display_lease.h>
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window>=7 && window<24); *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),bpp==32?1u:bpp==16?2u:4u /* CIUKI_PRESENT_* */};return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window>=7 && window<24); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    (void)s; if(a->format!=32 || (a->levels!=16 && a->levels!=24)) return -95;
    struct mga_mesa_config c=mga_layout(2);
    /* fx-d3dbeta: as src/kernel/drivers/video/matrox/mesa_owner.c open_device: the client is the lease's size, at most
     * the current mode, with the owner's pitches; the mock's planes hold 640x480. */
    if(!a->width || !a->height || a->width>d3d_mode_w || a->height>d3d_mode_h) return -95;
    assert(a->width<=c.width && a->height<=c.height);
    c.width=a->width;c.height=a->height;c.color_pitch=(c.width*4u+31u)&~31u;c.depth_bits=a->levels;c.depth_pitch=c.color_pitch/4u*(a->levels==16?2u:4u);
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=2,.chipset=2,.generation=model.generation,
        .width=c.width,.height=c.height,.color_bits=32,.depth_bits=c.depth_bits,.heap_first=c.heap_first,.heap_bytes=c.heap_bytes,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.aperture_pitch=8192,
        .flags=CIUKI_DRM_INFO_PRESENT_PLANE}; /* fx-d3d89 round 3: the owner serves PRESENT_PLANE (abi.h CIUKI_DRM_INFO_PRESENT_PLANE) */
    if(a->kind==CIUKI_DRM_QUERY) { *p=NULL;return 0; }
    attachment_depth_bits=a->levels;open_w=c.width;open_h=c.height;
    model.gpu.config=c;
    struct mga_mesa_host h={&model.gpu,mga_allocate,mga_free,mga_decode,NULL,NULL};
    model.gpu.drm=mga_mesa_create(&h,&c);assert(model.gpu.drm);
    model.opens++; *p=&model.gpu;return 0;
}
static int close_device(void *p) { struct mga_mock *m=p;mga_mesa_destroy(m->drm);m->drm=0;model.closes++;return 0; }
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct mga_mock *m=p;int e=mga_mesa_control(m->drm,a->resource,data,bytes);
    if(!e && a->resource==DRM_MGA_SWAP) m->swaps++; /* fx-d3d89 round 2: the window drawable's mgaCopyBuffer */
    return e;
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    (void)p;
    if(region!=CIUKI_DRM_TEXTURE)return attachment_transfer(region,at,data,bytes,write);
    assert(write);
    struct mga_mesa_config c=mga_layout(2); assert(at<=c.texture_bytes && bytes<=c.texture_bytes-at);
    memcpy(model.texture+at,data,bytes); model.uploads++;model.uploaded+=bytes;return 0;
}
static int present(void *p,const struct fb_device *fb) { (void)p;assert(fb->generation==model.generation);model.presents++;return 0; }
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    struct fb_device fb={.width=d3d_mode_w,.height=d3d_mode_h,.bpp=d3d_native_color_bits(),.generation=model.generation};
    int lease=a->token==model.token && a->generation==model.generation;
    int e=family_window_exchange(a,&lease); /* fx-d3dsav round 6 */
    if(e<=0) return e;
    return drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
}

#define allocate mga_allocate
#define deallocate mga_free
#define layout() mga_layout(2)
#define D3D_DRIVER_ID 2
#define D3D_REJECTED 0u
#define D3D_TEXTURE_UPLOADS model.gpu.uploads
#define D3D_DRAW_OFFSET() model.gpu.registers[0x2cb8/4]
#define D3D_BLEND_SQUARE 0 /* fx-d3d89: Mesa 7.11.2 mga_xmesa.c card_extensions: no GL_NV_blend_square */
/* fx-d3d89 round 2: the DRI1 swap of a window drawable (the driver's
 * CopyBuffer: back plane into front plane), counted and its planes recorded
 * by the mock, for D3D7's windowed Blt (mesa_common.inc d3d_native_window_blt). */
#define D3D_SWAPS model.gpu.swaps
#define D3D_SWAP_PLANES(destination,source) (*(destination)=model.gpu.swap_destination,*(source)=model.gpu.swap_source)
#define D3D_SWAP_LAYOUT 1
/* fx-d3d89 round 2: the board the kernel reports (mesa_common.inc gl_host_display_query): G400 (chipset 2); the name is the hwids table's INF text as Control Panel shows it. */
#define D3D_PCI_VENDOR 0x102bu
#define D3D_PCI_DEVICE 0x0525u
#define D3D_VRAM_BYTES (16u<<20)
/* fx-d3d89 round 3 (item 6): the pci.ids name; the Spanish INF text lost its n-tilde in the ASCII fold (scripts/build_hwids.py) */
#define D3D_ADAPTER_NAME "Matrox Electronics Systems MGA G400/G450"
/* fx-d3dbeta: the owner sizes the client from the lease (d3d_mode_w/h), so
 * the scene's mode-change Reset runs here (mesa_common.inc D3D_MODE_CHANGES). */
#define D3D_MODE_CHANGES 1
#define D3D_OPEN_SIZE(w,h) (*(w)=open_w,*(h)=open_h)
#include "mesa_common.inc"
