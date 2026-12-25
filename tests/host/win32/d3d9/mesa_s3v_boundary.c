/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 25 (from fx-i740 round 7): Wine's Direct3D over the S3 ViRGE's GL module.
 * Production WGL stdcall front end -> production opengl32, whose classic adapter refuses DRM family 20 and
 * repeats the OPEN through ciukigl-s3v.dll (sdk/win32/opengl32/mesa.c reselect, module.c gl_module_dll;
 * module_loader.inc: the family's host build, sdk/mesa-historical/build.py build_host_module) -> the original
 * Mesa 6.5.3 s3v client with its X-less loader and client library (s3v_gl.c, s3v_session.c) -> production
 * drm.c transport -> this fixture's DRM driver, which does what the kernel frontend
 * (src/kernel/drivers/video/s3virge/s3v_3d_drm.c drm_open/drm_control/drm_transfer, swap) does on the
 * production ViRGE 3D owner: the partition planner (s3v_layout.c), the pins and the D5 verifier with the
 * DB019-B grammar (s3v_verify.c, s3v_3d_owner.c providers) and the kernel's own swap composer
 * (gpuhist_s3v_3d_swap_stream) -> the register-level chip model's command decoder and engine
 * (tests/host/s3v_chip_model.h chip_fetch), fed the verified copy as the original module's command DMA
 * would. The retained DRI1 owner, the original s3v_dma.c module and the X.Org DRI module between the frontend
 * and the chip are tests/host/s3v_retained_test.c's; tests/host/s3v_kernel_model.h is the same frontend model
 * for the module's own host tests. No hardware timing is inferred.
 *
 * The board modelled is a ViRGE (5333:5631) with 4 MiB at the harness mode (default 320x240) in 16 bpp
 * X1R5G5B5, the only colour format the family renders (s3v_3d_drm.c fill_info color_bits 16, the session's
 * 1555 screen; opengl32 module.h gl_module_family_555): the lease USER grants is CIUKI_PRESENT_XRGB1555.
 * The chip model rasterises the Rectangle Fill, the BitBLT and the plain Gouraud triangle and line; textured
 * and Z-buffered triangles (what WineD3D draws) are decoded and counted (`unmodelled`), not rasterised: the
 * pixel count of this fixture comes from the clears and the kernel's swaps. */
/* The chip model first: TinyGL's zgl.h (through internal.h) defines X/Y/Z/W as macros. */
#include <stdio.h>
#include "tests/host/s3v_chip_model.h"
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/historical/s3v_3d_owner.h"
#include "src/kernel/drivers/video/s3virge/s3v_3d_drm.h"
#include "attachments.inc"

#define D3D_COLOR_BITS 16
enum {
    S3V_BUFFER_BYTES = 65536u,          /* one DMA staging buffer (s3v_3d_drm.h S3V_DRM_MAX_TRANSFER) */
    S3V_DMA_BUS = 0x00800000u,          /* the bus address of the buffer the chip fetches the verified copy from */
    S3V_INDEX0 = 3u, S3V_INDEX1 = 5u,   /* the DMA buffer indices the frontend's grants name */
};

struct s3v_gpu {
    struct gpuhist_s3v_3d owner;        /* production session core (zeroed between sessions) */
    struct dri1_dma_platform plat;      /* its providers: pin, verify, unpin (gpuhist_s3v_3d_providers) */
    struct chip *chip;                  /* the engine: VRAM and the drawing registers */
    uint32_t *staging[S3V_DRM_BUFFERS]; /* the two granted staging buffers (UPLOAD regions 0x100, 0x101) */
    uint32_t *dma;                      /* the copy the chip fetches (the original module's DMA buffer) */
    unsigned index[S3V_DRM_BUFFERS];
    unsigned client, open, allocations;
    unsigned triangles, lines, swaps, quarantines;
    unsigned long streams, dwords, refusals;
};
static struct {
    struct s3v_gpu gpu;
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes;
    unsigned token,generation;
    int qualified,no_lease;
    HDC dc;
    unsigned char *texture;             /* mesa_common.inc's scratch (the heap is the chip's VRAM) */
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
/* The session's 16 bpp mode is X1R5G5B5: USER's lease names CIUKI_PRESENT_XRGB1555 (3), which opengl32 admits for
 * a family whose buffers are 5:5:5 (mesa.c gl_mesa_lease_555_family). */
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window>=7 && window<24 && bpp==16);
    *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),3u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window>=7 && window<24); }
/* No hardware gamma on this family (s3v_module.c cm_device_lease_gamma answers 0). */
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static void *allocate(void *ctx,size_t bytes) { struct s3v_gpu *g=ctx;if(g)g->allocations++;return calloc(1,bytes); }
static void deallocate(void *ctx,void *p) { struct s3v_gpu *g=ctx;if(g && p)g->allocations--;free(p); }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }

/* The display snapshot the kernel plans from (s3virge_dri_describe): the live mode, 4 MiB, chip 5631. */
static struct gpuhist_dri_physical physical(void) {
    return (struct gpuhist_dri_physical){.generation=model.generation,.registers=0xe1000000u,.register_bytes=0x10000,
        .framebuffer=0xe0000000u,.framebuffer_bytes=CHIP_VRAM,.visible_bytes=d3d_mode_w*2u*d3d_mode_h,
        .width=d3d_mode_w,.height=d3d_mode_h,.pitch=d3d_mode_w*2u,.bpp=16,.device=0x5631};
}
/* s3v_3d_drm.c fill_info */
static void fill_info(struct ciuki_drm_info *info,const struct gpuhist_s3v_3d *s,unsigned buffers) {
    const struct gpuhist_s3v_layout *l=&s->layout;
    unsigned pitch=d3d_mode_w*2u,end=l->texture+l->texture_bytes;
    *info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=S3V_DRM_DRIVER_ID,.chipset=S3V_DRM_CHIPSET,
        .generation=model.generation,.width=d3d_mode_w,.height=d3d_mode_h,.color_bits=16,.depth_bits=16,
        .heap_first=l->back,.heap_bytes=end-l->back,.front=0,.back=l->back,.depth=l->depth,.color_pitch=pitch,
        .depth_pitch=pitch,.texture=l->texture,.texture_bytes=l->texture_bytes,.aperture_pitch=buffers,
        .flags=CIUKI_DRM_INFO_PRESENT_PLANE}; /* fx-d3d89 round 3: the owner serves PRESENT_PLANE (abi.h CIUKI_DRM_INFO_PRESENT_PLANE) */
}

/* One verified transaction on the owner's providers (pin, verify the staged copy, unpin), then the chip
 * executes the copy the verifier accepted. */
static int verified(struct s3v_gpu *g,const uint32_t *words,unsigned count) {
    void *pin=NULL;
    int e=g->plat.pin_resources(g->plat.ctx,g->client,model.generation,words,count,NULL,0,&pin);
    if(!e) e=g->plat.verify(g->plat.ctx,g->client,model.generation,words,count,NULL,0);
    if(pin) { int u=g->plat.unpin_resources(g->plat.ctx,pin);if(!e) e=u; }
    return e;
}
static void execute(struct s3v_gpu *g,const uint32_t *words,unsigned count) {
    memcpy(g->dma,words,count*4u);
    g->chip->pending_bus=S3V_DMA_BUS;g->chip->pending_from=0;g->chip->pending_to=count*4u;g->chip->pending=true;
    chip_fetch(g->chip);
    for(unsigned i=0;i<count;) {          /* DB019-B 15.6 headers: register dword index 29-16, count 15-0 */
        unsigned index=(words[i]>>16)&0x3fffu,n=words[i]&0xffffu,last=(index+n-1u)*4u;
        if(last==0xb57cu) g->triangles++; /* every triangle packet ends at 3YCNT (textured, Z or Gouraud) */
        if(last==0xb17cu) g->lines++;
        i+=n+1u;
    }
    g->streams++;g->dwords+=count;
}

static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    struct s3v_gpu *g=&model.gpu;
    struct gpuhist_dri_physical phys=physical();
    *p=NULL;
    if(a->token==CIUKI_DRM_DESKTOP_TOKEN) return -EOPNOTSUPP;
    /* s3v_3d_drm.c drm_open: a lease is the whole screen. A window drawable's windowed session (s->window_open, or a
     * QUERY naming S3V_DRM_OPEN_WINDOWED) is not modelled here: refused as the kernel refuses a request it cannot
     * serve (the windowed session's host evidence is tests/host/s3v_wgl_test.c and s3v_retained_test.c). */
    if(s->window_open || (a->kind==CIUKI_DRM_QUERY && a->resource==S3V_DRM_OPEN_WINDOWED)) return -EOPNOTSUPP;
    if(a->width!=d3d_mode_w || a->height!=d3d_mode_h) return -EOPNOTSUPP;
    if(a->kind==CIUKI_DRM_QUERY) {
        struct gpuhist_s3v_3d probe;
        memset(&probe,0,sizeof(probe));
        int e=gpuhist_s3v_3d_plan(&probe,&phys,0);
        if(e) return e;
        fill_info(i,&probe,0);
        return 0;
    }
    if(g->open) return -EBUSY;
    memset(&g->owner,0,sizeof(g->owner));
    int e=gpuhist_s3v_3d_plan(&g->owner,&phys,0);
    if(e) return e;
    gpuhist_s3v_3d_providers(&g->owner,&g->plat);
    g->client=a->token;g->open=1;
    g->index[0]=S3V_INDEX0;g->index[1]=S3V_INDEX1;
    fill_info(i,&g->owner,g->index[0]|(g->index[1]<<8));
    attachment_depth_bits=16;
    model.opens++;*p=g;return 0;
}
static int close_device(void *p) {
    struct s3v_gpu *g=p;
    assert(g==&model.gpu && g->open);
    int e=gpuhist_s3v_3d_release(&g->owner);  /* -16 while a pin or an alias is outstanding */
    if(e) return e;
    g->open=0;model.closes++;return 0;
}
/* s3v_3d_drm.c swap(): the kernel's own BitBLT of the back plane onto the screen, composed from the session's plan,
 * verified as such (swap mode) and executed. A lease's presentation is this swap (drm_present answers EOPNOTSUPP):
 * it counts as the frame's present. */
static int swap(struct s3v_gpu *g) {
    uint32_t words[GPUHIST_S3V_SWAP_MAX_WORDS];
    int n=gpuhist_s3v_3d_swap_stream(&g->owner,g->client,words,GPUHIST_S3V_SWAP_MAX_WORDS);
    if(n<=0) return n;
    int e=gpuhist_s3v_3d_swap_mode(&g->owner,true);
    if(e) return e;
    e=verified(g,words,(unsigned)n);
    int off=gpuhist_s3v_3d_swap_mode(&g->owner,false);
    if(!e) e=off;
    if(e) { g->refusals++;return e; }
    execute(g,words,(unsigned)n);
    g->swaps++;model.presents++;
    return 0;
}
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct s3v_gpu *g=p;
    assert(g==&model.gpu && g->open);
    switch(a->resource) {
    case S3V_DRM_CMD_SUBMIT: {
        const struct s3v_drm_submit *w=data;
        unsigned slot;
        if(!w || bytes!=sizeof(*w)) return -EINVAL;
        for(slot=0;slot<S3V_DRM_BUFFERS && w->index!=g->index[slot];slot++) {}
        if(slot==S3V_DRM_BUFFERS) return -EINVAL;          /* a buffer this file was not granted */
        if(!w->bytes || (w->bytes&3u) || w->bytes>S3V_BUFFER_BYTES) return -EINVAL;
        int e=verified(g,g->staging[slot],w->bytes/4u);
        if(e) { g->refusals++;return e; }                    /* an invalid stream fails its request (round 23) */
        execute(g,g->staging[slot],w->bytes/4u);
        return 0;
    }
    case S3V_DRM_CMD_IDLE:
        return bytes?-EINVAL:0;
    case S3V_DRM_CMD_SWAP:
        return bytes?-EINVAL:swap(g);
    default:
        return -ENOTTY;
    }
}
/* s3v_3d_drm.c drm_transfer: the staging buffers (stream words), the texture heap in VRAM, or a plane (the shared
 * client's spans: application readback only, attachments.inc). */
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    struct s3v_gpu *g=p;const struct gpuhist_s3v_layout *l=&g->owner.layout;
    assert(g==&model.gpu && g->open);
    if(!data || !bytes || bytes>S3V_DRM_MAX_TRANSFER) return -EINVAL;
    if(region>=S3V_DRM_REGION_STAGING && region<S3V_DRM_REGION_STAGING+S3V_DRM_BUFFERS) {
        if(!write || at>S3V_BUFFER_BYTES || bytes>S3V_BUFFER_BYTES-at) return -EINVAL;
        memcpy((uint8_t *)g->staging[region-S3V_DRM_REGION_STAGING]+at,data,bytes);
        return 0;
    }
    if(region==CIUKI_DRM_TEXTURE) {
        if(at>l->texture_bytes || bytes>l->texture_bytes-at) return -EINVAL;
        if(write) { memcpy(g->chip->vram+l->texture+at,data,bytes);model.uploads++;model.uploaded+=bytes; }
        else { memcpy(data,g->chip->vram+l->texture+at,bytes);model.reads++; }
        return 0;
    }
    unsigned total=d3d_mode_w*2u*d3d_mode_h;
    if(region<CIUKI_DRM_FRONT || region>CIUKI_DRM_DEPTH || ((at|bytes)&1u) || at>total || bytes>total-at) return -EINVAL;
    return attachment_transfer(region,at,data,bytes,write);
}
/* s3v_3d_drm.c drm_present: no CPU presentation of a plane, no page flip. */
static int present(void *p,const struct fb_device *fb) { (void)p;assert(fb->generation==model.generation);return -EOPNOTSUPP; }
/* fx-gpuhist round 26: s3v_3d_drm.c drm_present_plane, the request DirectDraw's Flip reaches (WineD3D D3D7): a lease's BACK
 * is the kernel's swap, FRONT is the scanout itself and copies nothing (a window's present is PRESENT_WINDOW). Round 27:
 * a FRONT present shows the frame the engine drew on the scanout plane (the driver now draws where glDrawBuffer says), so
 * it counts as the frame's present, as the kernel's swap does for BACK. */
static int present_s3v(void *p,const struct fb_device *fb,uint32_t plane) {
    struct s3v_gpu *g=p;
    assert(g==&model.gpu && g->open && fb->generation==model.generation);
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -EINVAL;
    if(d3d_windowed) return -EOPNOTSUPP;
    if(plane==CIUKI_DRM_BACK) return swap(g);
    model.presents++;
    return 0;
}
#define D3D_PRESENT_PLANE(p,fb,plane) present_s3v(p,fb,plane)
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    struct fb_device fb={.width=d3d_mode_w,.height=d3d_mode_h,.bpp=d3d_native_color_bits(),.generation=model.generation};
    int lease=a->token==model.token && a->generation==model.generation;
    int e=family_window_exchange(a,&lease);
    if(e<=0) return e;
    /* The display lease's OPEN is drm_dispatch_lease (render3d_transport.c; drm.c window_open is false for it); a
     * plain drm_dispatch OPEN is a window drawable's client, which this driver serves only as its windowed session
     * (open_device refuses it, as above). Everything after the OPEN is the one dispatch. */
    if(a->kind==CIUKI_DRM_OPEN && lease && !d3d_windowed && a->token==model.token)
        return drm_dispatch_lease(model.service,10,a,data,a->bytes,&fb);
    return drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
}

/* ---- the GL module (module_loader.inc) ---- */
#define D3D_MODULE_DLL "ciukigl-s3v.dll"
#define D3D_MODULE_SYMBOL(name) s3v_host_##name
#include "module_loader.inc"

static void s3v_setup(void) {
    struct s3v_gpu *g=&model.gpu;
    g->chip=calloc(1,sizeof(*g->chip));
    g->dma=calloc(1,S3V_BUFFER_BYTES);
    for(unsigned i=0;i<S3V_DRM_BUFFERS;i++) g->staging[i]=calloc(1,S3V_BUFFER_BYTES);
    assert(g->chip && g->dma && g->staging[0] && g->staging[1]);
    chip_run_add(g->chip,S3V_DMA_BUS,g->dma,S3V_BUFFER_BYTES);
}
static void s3v_cleanup(void) {
    struct s3v_gpu *g=&model.gpu;
    struct chip *c=g->chip;
    if(module_calls.loads) module_check_loaded();
    printf("D3D_MESA s3v module loads=%u resolved=%u streams=%lu dwords=%lu refusals=%lu triangles=%u lines=%u "
        "swaps=%u packets=%u fills=%u blits=%u unmodelled=%u pixels=%llu violations=%u quarantines=%u\n",
        module_calls.loads,module_calls.resolved,g->streams,g->dwords,g->refusals,g->triangles,g->lines,g->swaps,
        c->packets,c->fills,c->blits,c->unmodelled,(unsigned long long)c->pixels,c->error?1u:0u,g->quarantines);
    if(c->error) fprintf(stderr,"s3v chip violation: %s\n",c->error);
    assert(!c->error && !g->refusals && !g->quarantines && !g->owner.rejected);
    assert(!g->open);
    for(unsigned i=0;i<S3V_DRM_BUFFERS;i++) free(g->staging[i]);
    free(g->dma);free(c);
    memset(g,0,sizeof(*g)); /* the next process (a later run) starts from a zeroed owner */
}
#define D3D_TEXTURE_BYTES 4096u
#define D3D_SURFACE_SETUP s3v_setup()
#define D3D_EXTRA_CLEANUP s3v_cleanup();
#define D3D_DRIVER_ID S3V_DRM_DRIVER_ID
/* Mesa 6.5.3 s3v (s3v_context.c s3vCreateContext): ctx->Const.MaxTextureUnits = 1 and s3vInitExtensions enables
 * nothing (s3v_dd.c), so no GL_ARB_multitexture, no texture_env_combine and no texture_env_add (the core's default
 * list leaves both off): WineD3D's legacy texture environment on one unit. */
#define D3D_TEXTURE_UNITS 1u
#define D3D_LEGACY_TEXENV 1
#define D3D_TEXENV_ADD 0
#define D3D_PLANE_OFFSET(back) ((back)?model.gpu.owner.layout.back:0u)
#define D3D_DRAW_OFFSET() (chip_r(model.gpu.chip,0xb4d8) /* 3D DEST_BASE of the last state block */)
#define D3D_REJECTED ((unsigned)model.gpu.refusals+(model.gpu.chip->error?1u:0u))
#define D3D_TEXTURE_UPLOADS model.uploaded
#define D3D_TRIANGLES model.gpu.triangles
/* fx-d3d89 round 2: the board the kernel reports (mesa_common.inc gl_host_display_query): ViRGE (S3V_DRM_CHIPSET, CHIP_VRAM). */
#define D3D_PCI_VENDOR 0x5333u
#define D3D_PCI_DEVICE S3V_DRM_CHIPSET
#define D3D_VRAM_BYTES CHIP_VRAM
#define D3D_ADAPTER_NAME "S3 Graphics 86c325 ViRGE"
#include "mesa_common.inc"
