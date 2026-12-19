/* SPDX-License-Identifier: MIT
 * fx-i740 round 7: Wine's Direct3D over the Intel740's GL module.
 * Production WGL stdcall front end -> production opengl32, which selects the
 * module of DRM family 19 from the kernel's QUERY and loads ciukigl-i740.dll
 * (module_loader.inc: the family's host build, sdk/mesa-historical/i740
 * build_host_module) -> the Mesa 6.5.3 i740 renderer and the shared copied
 * device (sdk/mesa/device.c) -> production drm.c transport -> this fixture's
 * DRM driver, which does what the kernel frontend (i740/i740_3d_drm.c) and
 * the owner's 3D entry points (i740/owner.c i740_3d_open/submit/transfer/
 * present_plane/close) do, on the production session core: the planned
 * layout (i740_3d_plan), the AGP texture budget (i740_agp_texture_budget),
 * the verifier, the kernel batch buffers and fence (i740_3d_owner.c,
 * i740_3d_verify.c, i740_3d_exec.c) -> the chip model's batch engine and 3D
 * engine (tests/host/i740_3d_model.h). The display lease, the DDX and the
 * MMIO are mocked; the kernel frontend over owner.c and the real transport is
 * tests/host/i740_platform_test.c's. No hardware timing is inferred.
 *
 * The board modelled is an AGP Intel740 (8086:7800) with 8 MiB of local
 * memory at 320x240 RGB565 (16-bit depth: the only formats the family
 * renders), on a 128 MiB desktop whose bridge reports a 64 MiB aperture
 * (440BX default APSIZE): the texture range Intel's gfxdd32 budget gives it. */
/* The chip model first: TinyGL's zgl.h (through internal.h) defines X/Y/Z/W as macros. */
#include <stdio.h>
#include "tests/host/i740_3d_model.h"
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
#include "src/kernel/drivers/video/i740/i740_3d_owner.h"
#include "src/kernel/drivers/video/i740/i740_3d_drm.h"
#include "attachments.inc"

#define D3D_COLOR_BITS 16
enum {
    I740_LOCAL_BYTES = 8u << 20,       /* the board's local memory */
    I740_RAM_PAGES = (128u << 20) / 4096u,
    I740_APERTURE = 64u << 20,
    I740_AGP_BUS = 0xd0000000u,        /* the aperture base the bridge reports */
    I740_BATCH_BUS = 0x00200000u,      /* the kernel's contiguous batch pages (GFX.vxd PAGECONTIG) */
};

struct i740_gpu {
    struct i740_3d_owner owner;        /* production session core (zeroed, immovable) */
    struct i740_model chip;            /* the chip's 3D engine: registers kept between batches */
    uint8_t *local;                    /* local memory */
    uint32_t *batch;                   /* I740_3D_BATCH_BYTES of batch buffers, then the fence dword */
    unsigned client, generation, allocations;
    unsigned triangles, batches, batch_errors, kicks, quarantines, resets;
    unsigned long streams, dwords, refusals; /* the owner's counters summed over sessions */
    /* fx-d3d89: the chip's pixel and violation counters of the sessions before
     * the current one (model_init clears them at each open; a run's last
     * session need not rasterize, e.g. Direct3D 7's retarget step once the
     * 16-bit family renders windows). */
    unsigned long earlier_pixels, earlier_violations;
    uint32_t kick[2];
    unsigned fifo_words;
    uint64_t clock;
    const uint8_t *scope;              /* the transport's copy of the request inside one control */
    unsigned scope_bytes;
    uint32_t words[I740_3D_MAX_DWORDS + 64];
};
static struct {
    struct i740_gpu gpu;
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes;
    unsigned token,generation;
    int qualified,no_lease;
    HDC dc;
    unsigned char *texture;            /* the AGP texture range (CIUKI_DRM_AGP_TEXTURE) */
    struct i740_3d_layout layout;      /* the open client's */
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
    *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),bpp==32?1u:bpp==16?2u:4u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window>=7 && window<24); }
/* No hardware gamma on this family (the i740 owner has no lease_gamma). */
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static void *allocate(void *ctx,size_t bytes) { struct i740_gpu *g=ctx;if(g)g->allocations++;return calloc(1,bytes); }
static void deallocate(void *ctx,void *p) { struct i740_gpu *g=ctx;if(g && p)g->allocations--;free(p); }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }

/* ---- the chip: low-priority FIFO, batch engine, fence (as i740_platform_test.c) ---- */
static void batch_engine(struct i740_gpu *g,uint32_t head,uint32_t bus) {
    uint32_t q=(head&0xffffu)+1u;
    unsigned n=0;
    g->batches++;
    for(unsigned hop=0;hop<=I740_3D_BUFFERS;hop++) {
        if(bus<I740_BATCH_BUS || (bus&7u) || bus-I740_BATCH_BUS+q*8u>I740_3D_BATCH_BYTES) { g->batch_errors++;return; }
        const uint32_t *b=g->batch+(bus-I740_BATCH_BUS)/4u;
        unsigned len=q*2u,at=0;
        uint32_t next=0;
        while(at<len) {
            unsigned k=i740_3d_insn_dwords(b+at,len-at);
            if(!k) { g->batch_errors++;return; }
            if(b[at]>>16==I740_3D_BATCH>>16) {
                if(at+2u!=len || (at&1u)) { g->batch_errors++;return; }
                q=(b[at]&0xffffu)+1u;next=b[at+1];
            } else if(b[at]==I740_3D_STORE) {
                if(model_run(&g->chip,g->words,n)) g->batch_errors++;
                n=0;
                if(b[at+1]!=I740_BATCH_BUS+I740_3D_BATCH_BYTES) { g->batch_errors++;return; }
                g->batch[I740_3D_BATCH_BYTES/4u]=b[at+2];
            } else if(b[at]!=I740_3D_NOP) {
                if(b[at]>>29==0 && !((b[at]>>16)&0x1fffu)) g->triangles+=((b[at]&0xffffu)+2u-2u)/24u;
                if(n+k>sizeof(g->words)/sizeof(*g->words)) { g->batch_errors++;return; }
                memcpy(g->words+n,b+at,k*4u);n+=k;
            }
            at+=k;
        }
        if(!next) break;
        bus=next;
    }
    if(n) g->batch_errors++; /* every chain ends with the kernel's fence */
}
static uint8_t chip_read8(void *c,uint32_t at) { (void)c;assert(at==I740_3D_LP_FIFO_COUNT);return 0; /* drained */ }
static void chip_write32(void *c,uint32_t at,uint32_t v) {
    struct i740_gpu *g=c;assert(at==I740_3D_LP_FIFO);
    g->kick[g->fifo_words++&1u]=v;
    if(!(g->fifo_words&1u)) { g->kicks++;batch_engine(g,g->kick[0],g->kick[1]); }
}
static uint64_t chip_now(void *c) { struct i740_gpu *g=c;return g->clock+=10; }
static int chip_idle(void *c) { (void)c;return 0; }
static void chip_publish(void *c) { (void)c; }
static uint32_t chip_fence(void *c) { struct i740_gpu *g=c;return g->batch[I740_3D_BATCH_BYTES/4u]; }
static int scope_copy(void *ctx,void *kernel,const void *client,unsigned bytes) {
    struct i740_gpu *g=ctx;const uint8_t *p=client;
    if(!g->scope || p<g->scope || bytes>g->scope_bytes || (unsigned)(p-g->scope)>g->scope_bytes-bytes) return -EFAULT;
    memcpy(kernel,p,bytes);return 0;
}
static int kernel_copy(void *ctx,void *kernel,const void *client,unsigned bytes) { (void)ctx;memcpy(kernel,client,bytes);return 0; }
static int reset_graphics(void *ctx) { struct i740_gpu *g=ctx;g->resets++;return 0; }
static void quarantine(void *ctx,const char *why) { struct i740_gpu *g=ctx;g->quarantines++;fprintf(stderr,"i740 quarantine: %s\n",why); }

/* i740_3d_query: the scanout at offset 0, the DDX's offscreen end after it and
 * the hardware cursor page; the AGP range the session would be granted. */
static int plan(struct i740_3d_layout *l) {
    unsigned pitch=d3d_mode_w*2u,end=((pitch*d3d_mode_h+4095u)&~4095u)+4096u;
    uint32_t bytes=i740_agp_texture_budget(I740_RAM_PAGES,I740_APERTURE,0);
    assert(bytes==I740_APERTURE);
    return i740_3d_plan(d3d_mode_w,d3d_mode_h,16,pitch,0,end,I740_LOCAL_BYTES,I740_AGP_BUS,bytes,l);
}
#define D3D_TEXTURE_BYTES I740_APERTURE
/* i740_3d_drm.c fill_info */
static void fill_info(struct ciuki_drm_info *info,const struct i740_3d_layout *l) {
    uint32_t size=l->pitch*l->height;
    *info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=I740_DRM_DRIVER_ID,.chipset=I740_DRM_CHIPSET,
        .generation=model.generation,.width=l->width,.height=l->height,.color_bits=16,.depth_bits=16,
        .heap_first=l->back,.heap_bytes=l->depth+size-l->back,.front=l->front,.back=l->back,.depth=l->depth,
        .color_pitch=l->pitch,.depth_pitch=l->pitch,.texture=0,.texture_bytes=0,.aperture_pitch=l->width*4u,
        .agp_texture=l->texture_bus,.agp_texture_bytes=l->texture_bytes,
        .flags=CIUKI_DRM_INFO_PRESENT_PLANE}; /* fx-d3d89 round 3: the owner serves PRESENT_PLANE (abi.h CIUKI_DRM_INFO_PRESENT_PLANE) */
}
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    (void)s;*p=NULL;
    struct i740_3d_layout l;
    if(a->token==CIUKI_DRM_DESKTOP_TOKEN) return -EOPNOTSUPP;
    int e=plan(&l);
    if(e) return e;
    if(a->width!=l.width || a->height!=l.height) return -EOPNOTSUPP;
    fill_info(i,&l);
    if(a->kind==CIUKI_DRM_QUERY) return 0;
    struct i740_gpu *g=&model.gpu;
    if(g->owner.state!=I740_3D_CLOSED) return -EBUSY;
    struct i740_3d_owner_ops ops={.ctx=g,
        .io={.ctx=g,.read8=chip_read8,.write32=chip_write32,.now_us=chip_now,.idle=chip_idle,.publish=chip_publish,
             .fence=chip_fence,.pause=NULL},
        .batch={.cpu=g->batch,.bus=I740_BATCH_BUS,.fence_cpu=g->batch+I740_3D_BATCH_BYTES/4u,
                .fence_bus=I740_BATCH_BUS+I740_3D_BATCH_BYTES},
        .copy_from=scope_copy,.reset_graphics=reset_graphics,.quarantine=quarantine};
    unsigned generation=0;
    e=i740_3d_owner_open(&g->owner,&l,&ops,a->token,&generation);
    if(e) return e;
    g->earlier_pixels+=g->chip.pixels;g->earlier_violations+=g->chip.violations; /* fx-d3d89 */
    model_init(&g->chip,&g->owner.binding,g->local,model.texture);
    g->client=a->token;g->generation=generation;
    model.layout=l;attachment_depth_bits=16;
    model.opens++;*p=g;return 0;
}
static int close_device(void *p) {
    struct i740_gpu *g=p;
    assert(g==&model.gpu);
    /* owner.c gl3d_end: revoke, idle proof, 2D hand-back, close */
    unsigned long streams=g->owner.streams,dwords=g->owner.dwords_accepted,refusals=g->owner.refusals;
    int e=i740_3d_owner_revoke(&g->owner);
    if(!e) e=i740_3d_owner_restore2d(&g->owner);
    if(!e) e=i740_3d_owner_close(&g->owner); /* clears the session's counters */
    if(e) return e;
    g->streams+=streams;g->dwords+=dwords;g->refusals+=refusals;
    model.closes++;return 0;
}
/* fx-d3dbeta: the client's swap packets (i740_context.c i740_swap_buffers:
 * the 12-dword 2D BLT copy of the back plane into the front plane), counted
 * with their planes from each accepted stream by the grammar's instruction
 * lengths, for D3D7's windowed Blt (mesa_common.inc d3d_native_window_blt). */
static unsigned i740_swaps;
static uint32_t i740_swap_source,i740_swap_destination;
static void count_swaps(const uint32_t *p,unsigned n) {
    for(unsigned at=0;at<n;) {
        unsigned len=i740_3d_insn_dwords(p+at,n-at);
        assert(len); /* the verifier accepted the stream: every header has a length */
        if(p[at]==I740_3D_BLT && p[at+5]==I740_3D_BLT_COPY && p[at+7]==model.layout.back && p[at+8]==model.layout.front) {
            i740_swaps++;i740_swap_source=p[at+7];i740_swap_destination=p[at+8];
        }
        at+=len;
    }
}
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct i740_gpu *g=p;int e;
    switch(a->resource) {
    case I740_DRM_CMD_SUBMIT:
        if(!data || !bytes || bytes%4u || bytes/4u>I740_3D_MAX_DWORDS) return -EINVAL;
        g->scope=data;g->scope_bytes=bytes;
        e=i740_3d_owner_submit(&g->owner,g->client,g->generation,data,bytes/4u);
        g->scope=NULL;g->scope_bytes=0;
        if(!e) count_swaps(data,bytes/4u);
        return e;
    case I740_DRM_CMD_IDLE:
        return bytes?-EINVAL:0;
    default:
        return -ENOTTY;
    }
}
/* owner.c i740_3d_transfer: the AGP range (texture uploads), or packed rows of a
 * plane (the shared client's spans: application readback only, attachments.inc). */
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    struct i740_gpu *g=p;const struct i740_3d_layout *l=&model.layout;
    assert(g==&model.gpu && g->owner.state==I740_3D_OPEN);
    if(!data || !bytes || bytes>65536u) return -EINVAL;
    if(region==CIUKI_DRM_AGP_TEXTURE) {
        if(at>l->texture_bytes || bytes>l->texture_bytes-at) return -EINVAL;
        if(write) { memcpy(model.texture+at,data,bytes);model.uploads++;model.uploaded+=bytes; }
        else { memcpy(data,model.texture+at,bytes);model.reads++; }
        return 0;
    }
    unsigned total=l->width*2u*l->height;
    if(region<CIUKI_DRM_FRONT || region>CIUKI_DRM_DEPTH || ((at|bytes)&1u) || at>total || bytes>total-at) return -EINVAL;
    return attachment_transfer(region,at,data,bytes,write);
}
static int present(void *p,const struct fb_device *fb) { (void)p;assert(fb->generation==model.generation);model.presents++;return 0; }
/* owner.c i740_3d_present_plane: FRONT is the scanout (the client's swap packet
 * already copied the frame); BACK is copied by the kernel's own 2D packet
 * through the verifier and the batch path. */
static unsigned back_copies;
static int present_i740(void *p,const struct fb_device *fb,uint32_t plane) {
    struct i740_gpu *g=p;const struct i740_3d_layout *l=&model.layout;
    if(plane==CIUKI_DRM_BACK) {
        const uint32_t words[14]={I740_3D_FLUSH,I740_3D_BLT,(l->pitch<<16)|l->pitch,0,0,0,I740_3D_BLT_COPY,
            0,l->back,l->front,0,0,(l->height<<16)|(l->width*2u),I740_3D_FLUSH};
        g->owner.ops.copy_from=kernel_copy;
        int e=i740_3d_owner_submit(&g->owner,g->client,g->generation,words,14);
        g->owner.ops.copy_from=scope_copy;
        if(e) return e;
        back_copies++;
    }
    return present(p,fb);
}
#define D3D_PRESENT_PLANE(p,fb,plane) present_i740(p,fb,plane)
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    struct fb_device fb={.width=d3d_mode_w,.height=d3d_mode_h,.bpp=d3d_native_color_bits(),.generation=model.generation};
    int lease=a->token==model.token && a->generation==model.generation;
    int e=family_window_exchange(a,&lease);
    if(e<=0) return e;
    return drm_dispatch(model.service,10,a,data,a->bytes,&fb,lease);
}

/* ---- the GL module (module_loader.inc) ---- */
#define D3D_MODULE_DLL "ciukigl-i740.dll"
#define D3D_MODULE_SYMBOL(name) i740_host_##name
#include "module_loader.inc"

static void i740_setup(void) {
    model.gpu.local=calloc(1,I740_LOCAL_BYTES);
    model.gpu.batch=calloc(1,I740_3D_BATCH_BYTES+4096u);
    assert(model.gpu.local && model.gpu.batch);
}
static void i740_cleanup(void) {
    struct i740_gpu *g=&model.gpu;
    if(module_calls.loads) module_check_loaded();
    printf("D3D_MESA i740 module loads=%u resolved=%u batches=%u kicks=%u streams=%lu dwords=%lu refusals=%lu "
        "triangles=%u pixels=%lu back_copies=%u violations=%lu batch_errors=%u quarantines=%u resets=%u\n",
        module_calls.loads,module_calls.resolved,g->batches,g->kicks,g->streams,g->dwords,
        g->refusals,g->triangles,g->earlier_pixels+g->chip.pixels,back_copies,g->earlier_violations+g->chip.violations,
        g->batch_errors,g->quarantines,g->resets);
    assert(!g->batch_errors && !g->quarantines && !g->earlier_violations && !g->chip.violations && !g->refusals);
    assert(g->owner.state==I740_3D_CLOSED);
    free(g->local);free(g->batch);
    memset(g,0,sizeof(*g)); /* the next process (a later run) starts from a zeroed owner */
}
#define D3D_SURFACE_SETUP i740_setup()
#define D3D_EXTRA_CLEANUP i740_cleanup();
#define D3D_DRIVER_ID I740_DRM_DRIVER_ID
#define D3D_TEXTURE_UNITS 1u          /* one texture unit (Intel740 3D engine) */
#define D3D_LEGACY_TEXENV 1           /* no texture_env_combine: WineD3D's legacy fixed-function path */
#define D3D_TEXENV_ADD 0              /* Mesa 6.5.3 leaves texture_env_add off; Intel's HAL has no ADD (TextureBlendCaps 0x7F) */
#define D3D_PLANE_OFFSET(back) ((back)?model.layout.back:model.layout.front)
/* fx-d3dbeta: plan() lays the session out at the current mode (owner.c
 * i740_3d_open: gl3d_plan at the window size), so the scene's mode-change
 * Reset runs here too (mesa_common.inc D3D_MODE_CHANGES). */
#define D3D_MODE_CHANGES 1
#define D3D_OPEN_SIZE(w,h) (*(w)=model.layout.width,*(h)=model.layout.height)
#define D3D_SWAPS i740_swaps
#define D3D_SWAP_PLANES(destination,source) (*(destination)=i740_swap_destination,*(source)=i740_swap_source)
#define D3D_DRAW_OFFSET() (model.gpu.chip.colour_offset)
#define D3D_REJECTED ((unsigned)model.gpu.owner.refusals+model.gpu.batch_errors+model.gpu.chip.violations)
#define D3D_TEXTURE_UPLOADS model.uploaded
#define D3D_TRIANGLES model.gpu.triangles
/* fx-d3d89 round 2: the board the kernel reports (mesa_common.inc gl_host_display_query): Intel740 AGP; WineD3D keeps its fx-i740 card entry, the authored DirectDraw takes adapter_names.inc. */
#define D3D_PCI_VENDOR 0x8086u
#define D3D_PCI_DEVICE I740_DRM_CHIPSET
#define D3D_VRAM_BYTES (8u<<20)
#define D3D_ADAPTER_NAME "Intel 82740 (i740) AGP Graphics Accelerator"
#define D3D_WINED3D_DESCRIPTION "Intel740 Win9x PV4.0" /* WineD3D's card entry (fx-i740) */
#define D3D_WINED3D_DRIVER "gfxdrv.drv"
#include "mesa_common.inc"
