/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 26 (the i386 harness mode, build.py output_dir): Wine's Direct3D over the Riva 128's GL module.
 * Production WGL stdcall front end -> production opengl32, whose classic adapter refuses DRM family 16 and
 * repeats the OPEN through ciukigl-riva128.dll (sdk/win32/opengl32/mesa.c reselect, module.c gl_module_dll;
 * module_loader.inc: the family's host build, sdk/utah-historical/build.py build_host_module, an i386 object) ->
 * the whole Utah-GLX closure (Mesa 3.2 core, the nv driver, the X-less server layer) with riva_client.c and
 * riva_wire.c -> production drm.c transport -> this fixture's DRM driver, which does what the kernel frontend
 * (src/kernel/drivers/video/riva128/nv3_3d_drm.c drm_open/drm_control/drm_transfer/drm_close) does on the
 * production session owner: the partition planner (nv3_3d_plan), the owner (nv3_3d_owner.c: open, the copied and
 * verified stream, the executor and its idle proof, revoke, the 2D hand-back, close) with the D5 verifier and the
 * executor (nv3_3d_verify.c, nv3_3d_exec.c) -> the shared chip model (tests/host/riva_chip_model.h: it renders the
 * verified pairs up to the Gouraud/Z triangle and the 2D blit). The kernel's frontend over the real driver, the 2D
 * owner and the register-level NV3 model is tests/host/riva128_adapter_test.c's (the display provider needs the
 * whole boot environment); tests/host/riva_kernel_model.h is the same session model the module's own host tests use.
 * No hardware timing is inferred.
 *
 * The board modelled is a Riva 128 (10de:0018) with 4 MiB at the harness mode, 320x240 in 15 bpp X1R5G5B5, the only colour format the
 * family renders (nv3_3d_drm.c drm_open color_bits 16; opengl32 module.h gl_module_family_555): the lease USER
 * grants is CIUKI_PRESENT_XRGB1555. A lease's swap is the original Utah blit through the verified stream into the
 * front plane (nothing is presented by the kernel: cm_flipped, cm_device_present_plane), so the frame's present
 * counted here is the stream's 2D blit. The windowed session (OPEN_WINDOWED, PRESENT_WINDOW) is not modelled: a
 * window drawable's OPEN is refused as the kernel refuses a request it cannot serve here (tests/host/riva_wgl_test.c
 * window scenarios and riva_module_test.c are its host evidence).
 *
 * Plane transfers (the module's software fallbacks, application readback) go through attachments.inc exactly as for
 * the other families (constant pixels, access only inside an explicit API scope); the texture heap is the model's
 * real VRAM. The chip model decodes the Gouraud and Z-buffered triangle; the textured triangle is drawn with its
 * vertex colours (no texel fetch): the pixel count comes from the clears, the triangles and the swaps' blits. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "sdk/mesa/ciuki_mesa.h"
#include "sdk/mesa/device.h"
#define WIDTH 320u    /* the harness mode (platform.c): the chip model is compiled for it */
#define HEIGHT 240u
#include "tests/host/riva_chip_model.h"
#include "tests/host/riva_kernel_model.h"
/* the chip model's names (WIDTH, FRONT, ...) are macros: the harness' own code below does not use them */
#undef WIDTH
#undef HEIGHT
#undef VRAM
#undef FRONT
#undef BACK
#undef DEPTH
#undef TEXTURE
#undef CACHE
#undef USABLE
#include "attachments.inc"

#define D3D_COLOR_BITS 16
enum { RIVA_WIDTH = 320u, RIVA_HEIGHT = 240u, RIVA_VRAM_BYTES = 4u << 20 };

struct riva_gpu {
    unsigned client, open, allocations, generation;
    unsigned triangles, streams_n, refusals, quarantines;
    unsigned long pairs;
};
static struct {
    struct riva_gpu gpu;
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes;
    unsigned token,generation;
    int qualified,no_lease;
    HDC dc;
    unsigned char *texture;             /* mesa_common.inc's scratch */
} model;
static struct nv3_3d_owner lease_owner;   /* immovable: it carries the 32 KiB staging copy */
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
/* The 3D mode is X1R5G5B5: USER's lease names CIUKI_PRESENT_XRGB1555 (3), which opengl32 admits for a family whose
 * buffers are 5:5:5 (mesa.c gl_mesa_lease_555_family). */
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window>=7 && window<24 && bpp==16);
    *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),3u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window>=7 && window<24); }
/* No hardware gamma on this family (riva_module.c cm_device_lease_gamma answers 0). */
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static void *allocate(void *ctx,size_t bytes) { struct riva_gpu *g=ctx;if(g)g->allocations++;return calloc(1,bytes); }
static void deallocate(void *ctx,void *p) { struct riva_gpu *g=ctx;if(g && p)g->allocations--;free(p); }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }

/* nv3_3d_drm.c drm_open: the info of QUERY and OPEN (the lease's whole screen), then the session. */
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    struct riva_gpu *g=&model.gpu;
    *p=NULL;
    if(a->token==CIUKI_DRM_DESKTOP_TOKEN) return -EOPNOTSUPP;
    /* a window drawable's windowed session is not modelled here (header comment) */
    if(s->window_open || (a->kind==CIUKI_DRM_QUERY && a->resource==CIUKI_RIVA_OPEN_WINDOWED)) return -EOPNOTSUPP;
    if(a->width!=layout.width || a->height!=layout.height) return -EOPNOTSUPP;
    fill_info(i,s->generation);
    if(a->kind==CIUKI_DRM_QUERY) { ++kernel.queries;return 0; }
    if(g->open) return -EBUSY;
    memset(&lease_owner,0,sizeof(lease_owner));
    win_pending_count=0;
    unsigned owner_generation=0;
    int e=nv3_3d_owner_open(&lease_owner,&layout,&win_ops,a->token,&owner_generation);
    if(e) return e;
    reset_model();                       /* the chip's objects are the session's own */
    g->client=a->token;g->generation=owner_generation;g->open=1;
    attachment_depth_bits=16;
    ++kernel.opens;model.opens++;*p=g;return 0;
}
/* nv3_3d_drm.c drm_close -> riva128_3d_close: revoke (the idle proof), the 2D hand-back, release. */
static int close_device(void *p) {
    struct riva_gpu *g=p;
    assert(g==&model.gpu && g->open);
    int e=nv3_3d_owner_revoke(&lease_owner);
    if(!e) e=nv3_3d_owner_restore2d(&lease_owner);
    if(!e) e=nv3_3d_owner_close(&lease_owner);
    if(e) return e;
    g->open=0;++kernel.closes;model.closes++;return 0;
}
static void count_triangles(struct riva_gpu *g,const struct ciuki_riva_pair *w,unsigned n) {
    for(unsigned i=0;i<n;i++)   /* riva_chip_model.h model_execute: a vertex trigger with a second and a third index */
        if(w[i].offset==NV3_3D_VERTEX && (w[i].value&0xff0u)) g->triangles++;
}
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct riva_gpu *g=p;
    assert(g==&model.gpu && g->open);
    switch(a->resource) {
    case CIUKI_RIVA_CMD_SUBMIT: {
        if(!data || !bytes || (bytes%8u) || bytes/8u>CIUKI_RIVA_MAX_PAIRS) return -EINVAL;
        unsigned before=blits;
        int e=nv3_3d_owner_submit(&lease_owner,g->client,g->generation,data,bytes/8u);
        if(e) { if(e==-EINVAL) g->refusals++;else g->quarantines++;return e; }  /* an invalid stream fails its request */
        g->streams_n++;g->pairs+=bytes/8u;++accepted_streams;accepted_pairs+=bytes/8u;
        count_triangles(g,data,bytes/8u);
        model.presents+=blits-before;    /* the swap's blit of the back plane onto the shown front plane */
        return 0;
    }
    case CIUKI_RIVA_CMD_IDLE:
        if(bytes) return -EINVAL;
        return wio_idle(0);
    default:
        return -ENOTTY;
    }
}
/* nv3_3d_drm.c drm_transfer -> riva128_3d_transfer: the texture heap (real VRAM) or a plane (application readback). */
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    struct riva_gpu *g=p;
    assert(g==&model.gpu && g->open);
    if(!data || !bytes || bytes>CIUKI_RIVA_TRANSFER_BYTES) return -EINVAL;
    if(region==CIUKI_DRM_TEXTURE) {
        if(at>layout.texture_bytes || bytes>layout.texture_bytes-at) return -EINVAL;
        if(write) { memcpy(vram+layout.texture+at,data,bytes);model.uploads++;model.uploaded+=bytes; }
        else { memcpy(data,vram+layout.texture+at,bytes);model.reads++; }
        return 0;
    }
    unsigned total=layout.pitch*layout.height;
    if(region<CIUKI_DRM_FRONT || region>CIUKI_DRM_DEPTH || ((at|bytes)&1u) || at>total || bytes>total-at) return -EINVAL;
    return attachment_transfer(region,at,data,bytes,write);
}
/* nv3_3d_drm.c drm_present: no CPU presentation of a plane, no page flip (the driver has no present_plane either). */
static int present(void *p,const struct fb_device *fb) { (void)p;assert(fb->generation==model.generation);return -EOPNOTSUPP; }
#define D3D_PRESENT_PLANE(p,fb,plane) ((void)(plane),present(p,fb))
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    struct fb_device fb={.width=d3d_mode_w,.height=d3d_mode_h,.bpp=d3d_native_color_bits(),.generation=model.generation};
    int lease=a->token==model.token && a->generation==model.generation;
    int e=family_window_exchange(a,&lease);
    if(e<=0) return e;
    /* The display lease's OPEN is drm_dispatch_lease (render3d_transport.c; drm.c window_open is false for it); a
     * plain drm_dispatch OPEN is a window drawable's client, which this driver serves only as its windowed session
     * (open_device refuses it). Everything after the OPEN is the one dispatch. */
    if(a->kind==CIUKI_DRM_OPEN && lease && !d3d_windowed && a->token==model.token)
        return drm_dispatch_lease(model.service,10,a,data,a->bytes,&fb);
    return drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
}

/* ---- the GL module (module_loader.inc) ---- */
/* gpuhist round 27: DirectDraw's Flip (opengl32's present with a source: cm_finish, then PRESENT_PLANE) is answered by the
 * module (riva_module.c cm_device_present_plane: BACK is the original swap's blit, counted by command() above as every swap
 * is; FRONT is the shown plane itself, a frame already on the screen), never by the kernel, which has no PRESENT here. */
#define D3D_MODULE_PRESENTS_PLANES 1
#define D3D_MODULE_PRESENTED(plane,e) do { if(!(e) && (plane)==CIUKI_DRM_FRONT) model.presents++; } while(0)
#define D3D_MODULE_DLL "ciukigl-riva128.dll"
#define D3D_MODULE_SYMBOL(name) riva128_host_##name
#include "module_loader.inc"

static void riva_setup(void) {
    assert(d3d_mode_w==RIVA_WIDTH && d3d_mode_h==RIVA_HEIGHT);   /* the chip model's mode */
    CHECK(nv3_3d_plan(RIVA_WIDTH,RIVA_HEIGHT,15,RIVA_WIDTH*2,0,RIVA_VRAM_BYTES,&layout)==0);
    vram=calloc(1,RIVA_VRAM_BYTES);assert(vram);
    reset_model();
}
static void riva_cleanup(void) {
    struct riva_gpu *g=&model.gpu;
    if(module_calls.loads) module_check_loaded();
    struct cm_cost cost;D3D_MODULE_SYMBOL(cm_get_cost)(NULL,&cost);   /* the module's totals since the process started */
    printf("D3D_MESA riva128 module loads=%u resolved=%u streams=%u pairs=%lu refusals=%u triangles=%u glue_draws=%llu "
        "blits=%u unmodelled=0 pixels=%u idles=%u violations=%u quarantines=%u batch_errors=0\n",
        module_calls.loads,module_calls.resolved,g->streams_n,g->pairs,g->refusals,g->triangles,(unsigned long long)cost.draws,blits,
        model_draws,idle_calls,failures,g->quarantines);
    assert(!failures && !g->refusals && !g->quarantines && !lease_owner.quarantined && !g->open);
    free(vram);vram=NULL;
    memset(&lease_owner,0,sizeof(lease_owner));
    memset(g,0,sizeof(*g)); /* the next process (a later run) starts from a zeroed owner */
}
#define D3D_TEXTURE_BYTES 4096u
#define D3D_SURFACE_SETUP riva_setup()
#define D3D_EXTRA_CLEANUP riva_cleanup();
#define D3D_DRIVER_ID CIUKI_RIVA_DRIVER_ID
/* Mesa 3.2 core (Utah-GLX): the nv driver programs the NV03's one texture engine from Unit[0] only (riva_ctx.c:815, 853,
 * 1047, 1109: round 26 finding), and since gpuhist round 27 (lead decision 2) the module's context offers one unit
 * (riva_gl.c: ctx->Const.MaxTextureUnits = 1, as Mesa 6.5.3's s3v and G200 mga contexts do), so the probe prints units=1.
 * The core predates texture_env_combine and texture_env_add: WineD3D's legacy texture environment with one stage, as
 * the Intel740 (fx-i740). */
#define D3D_TEXTURE_UNITS 1u
#define D3D_LEGACY_TEXENV 1
#define D3D_TEXENV_ADD 0
#define D3D_PLANE_OFFSET(back) ((back)?layout.back:layout.front)
#define D3D_DRAW_OFFSET() (chip.colour /* the 3D colour surface the last SetObject bound */)
#define D3D_REJECTED ((unsigned)model.gpu.refusals+failures)
#define D3D_TEXTURE_UPLOADS model.uploaded
#define D3D_TRIANGLES model.gpu.triangles
/* fx-d3d89 round 2: the board the kernel reports (mesa_common.inc gl_host_display_query): RIVA 128 (RIVA_VRAM_BYTES). */
#define D3D_PCI_VENDOR 0x12d2u
#define D3D_PCI_DEVICE 0x0018u
#define D3D_VRAM_BYTES RIVA_VRAM_BYTES
#define D3D_ADAPTER_NAME "NVidia / SGS Thomson (Joint Venture) Riva128"
#include "mesa_common.inc"
