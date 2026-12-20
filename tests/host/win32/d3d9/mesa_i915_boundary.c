/* SPDX-License-Identifier: GPL-2.0-only
 * fx-d3dbeta round 2: Wine 9 Direct3D 7/8/9 on Intel gen2 (855GM). Production
 * WGL stdcall front end -> shared Mesa 7.11.2 (the classic i915 driver's i830
 * context and libdrm 2.4.33 libdrm_intel through sdk/mesa/drivers/i915) ->
 * the production transport's copies -> the chip-independent DRM dispatcher
 * (src/kernel/drivers/video/drm/drm.c: lease, render clients, window
 * drawables, reserve before the first OPEN) -> the shared Linux DRM layer's
 * CiukiOS adapter (src/kernel/drivers/video/linuxdrm/adapter.c, render minor
 * ld_open_render) -> the intel2d owner's i915 platform
 * (src/kernel/drivers/video/intel2d/i915_platform.c: probe, engine hand-over
 * and module bind, present_bo, unbind and take-back) -> the Linux v6.1.100
 * i915 module (src/kernel/drivers/video/intel2d/i915, host build of
 * tests/host/test_i915_port.py kernel_side) -> the gen2 model of
 * tests/host/i915_gpu_model.h, with the real 2D engine (intel2d/engine.c)
 * handing over and taking back, as tests/host/mesa_i915_wgl_kernel_test.c
 * runs the GL path.
 *
 * The wire: sdk/mesa/drivers/i915/wire.c sends each libdrm ioctl as one
 * CIUKI_DRM_CONTROL_REF naming 32-bit user addresses (an i686 CiukiOS
 * process). This 64-bit harness keeps that encoder (its checks run, and its
 * 64-bit answer EOPNOTSUPP is asserted) and wraps it (-Wl,--wrap) with the
 * same record whose addresses are tokens below 4 GiB valid for the request,
 * as tests/host/mesa_i915_kernel_test.c names a 64-bit client's memory to
 * the port: the argument's own pointers (GETPARAM value, PWRITE/PREAD data,
 * the EXECBUFFER2 object array and its relocation arrays) are tokens in the
 * copy the transport reads, the caller's own pointers go back unchanged.
 * The transport (render3d_transport.c direct_control, as
 * tests/host/drm_transport_model.h) copies the argument once and copies the
 * driver's control_out bytes back.
 *
 * Gallium gen3 (D3D_I915_GALLIUM, --driver i915g): the 915G (0x2582), whose
 * client i915_platform.c's layout names CG_FAMILY_I915 (14): opengl32
 * selects ciukigl-i915.dll (module.c gl_module_dll) and loads it through
 * the test hooks below, which dlopen a test copy of the host Gallium module
 * (Mesa 21.3.9 st/mesa, the i915 pipe driver, its winsys and libdrm 2.4.110
 * libdrm_intel unchanged; tests/host/win32/d3d9/build.py
 * gallium_test_module) whose CONTROL_REF wire is gallium_wire_arena.c: the
 * production drm_wire.c on arena copies below 4 GiB, which the user copies
 * here accept as the process's memory. Its colour buffers are the Gallium
 * frontend's resources, not DRI2 attachments: the classic attachment
 * oracle (the first three GEM_CREATEs) does not apply, and the frame
 * reaches the scanout by CIUKI_DRM_IOCTL_PRESENT (i915_platform.c
 * present_bo).
 *
 * The model rasterizes the gen2 3D pipeline subset a classic-Mesa frame
 * uses; the DRI2 colour and depth buffers are the client's GEM objects
 * (sdk/mesa/drivers/i915/i915.c named_buffer: front, back, depth, the
 * device's first three GEM_CREATEs). A CPU access to them (PREAD, PWRITE,
 * a GTT MAP) is an attachment transfer: allowed in the API scopes of
 * attachments.inc, counted there, a failure anywhere else. Host evidence of
 * the command path and its costs, not of silicon timing. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <stdarg.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "sdk/mesa/ciuki_mesa.h"
#include "sdk/mesa/device.h"   /* cm_exchange: the wire's exchange */
/* The 1024x768 desktop of the window case (window_family.inc), as
 * mesa_i915_wgl_kernel_test.c sizes the firmware's stolen range for it. */
#define SCAN_PAGES 0x400u
#include "i915_gpu_model.h"
#include "sdk/mesa/drivers/i915/wire.h"
#include "i915_drm.h"   /* libdrm 2.4.33 */
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "src/kernel/drivers/video/intel2d/i915_platform.h"
#define I915_APERTURE_HOST_NO_ADAPTER   /* the kernel's hooks are below: they count the attachments' CPU accesses */
#include "i915_aperture_host.h"
#include <ciuki/fbdev.h>
#include "attachments.inc"
#ifndef D3D_COLOR_BITS
#define D3D_COLOR_BITS 32
#endif
const struct render3d_backend *render3d_intel_i915_backend(void);
/* fx-d3dbeta round 2: build.py picks the chip. i915gen2: the 855GM (the
 * i830 context); i915e7221: the E7221 (0x258a), the one gen3 chip whose
 * client is the classic driver (its i915 context: i915_platform.c layout
 * answers driver 15 for it, sdk/mesa/drivers/i915 intel_chipset.h
 * PCI_CHIP_E7221_G), on the gen3 model with the owner's flush page, as
 * tests/host/mesa_i915_kernel_test.c run(0x258a) drives it. */
#ifndef D3D_I915_GEN3
#define D3D_I915_GEN3 0
#endif
#ifndef D3D_I915_GALLIUM
#define D3D_I915_GALLIUM 0
#endif
#if D3D_I915_GALLIUM && !D3D_I915_GEN3
#error "the Gallium i915 driver serves gen3 only"
#endif
#if D3D_I915_GALLIUM
#define D3D_I915_DEVICE 0x2582u      /* 915G: CG_FAMILY_I915 (i915_platform.c layout) */
#define D3D_I915_BRIDGE 0x2580u
#define D3D_I915_NAME "915G"
#define D3D_I915_3D M.g3
#elif D3D_I915_GEN3
#define D3D_I915_DEVICE 0x258au      /* E7221 */
#define D3D_I915_BRIDGE 0x2588u
#define D3D_I915_NAME "E7221"
#define D3D_I915_3D M.g3               /* the model's gen3 pipeline (gen3_3d_command) */
#else
#define D3D_I915_DEVICE 0x3582u      /* 855GM */
#define D3D_I915_BRIDGE 0x3580u
#define D3D_I915_NAME "855GM"
#define D3D_I915_3D M.g3d              /* the model's gen2 pipeline (i915_gen2_3d) */
#endif
static struct {
    struct { unsigned triangles; } gpu;   /* the host context (mesa_common.inc); triangles: D3D_I915_3D.tris */
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes;
    unsigned render_opens,render_closes,render_live,render_requests;
    unsigned token,generation;
    int qualified,no_lease;
    HDC dc;
    unsigned char *texture;
} model;
/* The lease holder's (or window drawable's) client: its DRI2 objects and
 * their last GTT offsets (EXECBUFFER2's presumed offsets). */
static struct {
    void *client;
    unsigned creates;
    uint32_t front,back,depth;
    uint64_t front_offset,back_offset,front_mmap,back_mmap,depth_mmap;
    uint64_t front_size,back_size;
    uint32_t width,height;
    unsigned swaps;
} primary;
static void *render_clients[8];
static int fail_selected_present;   /* mesa_common.inc's: a failing present */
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

/* ---- the intel2d owner's lease services (driver.c intel2d_i915_*) over the
 * model and the real 2D engine, and the kernel services i915_platform.c
 * calls (as tests/host/mesa_i915_wgl_kernel_test.c, gen2) ------------------ */
static struct {
    struct intel_engine engine;
    struct fb_device fb;
    unsigned takebacks,quarantines,losses;
    char lastklog[200];
} own;
int intel2d_i915_view(struct intel2d_i915_view *v) {
    if(!own.engine.active && !own.engine.handed) return -ENODEV;
    *v=(struct intel2d_i915_view){.engine=&own.engine,.fb=own.fb,.device=M.device,.bridge_device=M.bridge,
        .subsystem_vendor=0x8086,.subsystem_device=M.device,.revision=2,.mmio_bus=MMIO_BUS,
        .aperture_bus=GMADR_BUS,.aperture_bytes=APERTURE,.stolen_bus=SCAN_BUS,.stolen_bytes=SCAN_BYTES,.plane_pipe=0};
    if(D3D_I915_GEN3) { v->gtt_bus=GTT_BUS;v->ifp_bus=IFP_BUS;v->gen3=true; }
    return 0;
}
bool intel2d_i915_mmio_ok(uint32_t offset,unsigned bytes,bool write) { (void)write;return offset<MMIO_BYTES && bytes<=4; }
uint32_t intel2d_i915_mmio_read(uint32_t offset,unsigned bytes) { return mmio_read(NULL,offset,bytes); }
void intel2d_i915_mmio_write(uint32_t offset,uint32_t value,unsigned bytes) { mmio_write(NULL,offset,value,bytes); }
uint32_t intel2d_i915_pte_read(unsigned index) { return pte_read(NULL,index); }
void intel2d_i915_pte_write(unsigned index,uint32_t pte) { pte_write(NULL,index,pte); }
unsigned intel2d_i915_pte_count(void) { return ENTRIES; }
int intel2d_i915_config_read(unsigned function,unsigned where,uint32_t *value,unsigned bytes)
{ return pci_read(NULL,function,where,value,bytes); }
void intel2d_i915_clflush(void *address,unsigned long bytes) { clflush(NULL,address,bytes); }
/* The gen3 owner services (a gen2 platform never calls them), with
 * driver.c's admitted writes (the flush page the owner enabled, GDRST 0/1),
 * as tests/host/mesa_i915_kernel_test.c and gallium_i915_port_kernel.c. */
void intel2d_i915_ifp_write(uint32_t offset,uint32_t value) {
    if(!D3D_I915_GEN3) { M.error="gen2 flush-page write";return; }
    ifp_write(NULL,offset,value);
}
int intel2d_i915_config_write(unsigned function,unsigned where,uint32_t value,unsigned bytes) {
    if(D3D_I915_GEN3 && ((function==1 && where==0x60 && bytes==4 && value==(IFP_BUS|1u)) ||
                         (function==0 && where==0xc0 && bytes==1 && value<=1u)))
        return pci_write(NULL,function,where,value,bytes);
    M.error=D3D_I915_GEN3?"configuration write outside the owner's admitted set":"gen2 configuration write";
    return -EPERM;
}
/* The 2D owner's gen3 publication: the flush-page write. */
static int o_publish3(void *c,const void *p,unsigned bytes,struct intel_wait *w)
{ (void)c;(void)p;(void)bytes;(void)w;M.ifp_writes++;return 0; }
void intel2d_i915_wbinvd(void) { wbinvd(NULL); }
bool intel2d_i915_live(void) { return !M.lost; }
uint64_t intel2d_i915_now_us(void) { return M.clock/1000u; }
int intel2d_i915_handover(struct intel_handover *h) {
    int e=intel_engine_handover(&own.engine,h);
    if(!e) { M.win_first=h->window_first;M.win_pages=h->window_pages; }
    return e;
}
int intel2d_i915_takeback(void) { own.takebacks++;return intel_engine_takeback(&own.engine,o_now(0)+INTEL_WAIT_US); }
void intel2d_i915_quarantine(const char *why) { own.quarantines++;intel_engine_quarantine(&own.engine,why); }
/* The scene's transport failure (mesa_common.inc d3d_native_fail_present) is the
 * kernel's own transient refusal on this family: present_bo's section_enter
 * answers -EBUSY, as fbdev_render3d_enter does while the framebuffer's
 * generation is changing (i915_platform.c present_bo: "a refused section
 * touched nothing"). Only the PRESENT enters a section during that Flip. */
int fbdev_render3d_enter(uint32_t generation) {
    if(fail_selected_present) return -EBUSY;
    return generation==own.fb.generation?0:-EBUSY;
}
void fbdev_render3d_leave(void) { }
int linuxdrm_kernel_init(void) { model_platform_init();return 0; }
uint32_t pmm_total_usable(void) { return 4096u; }
void klog(const char *fmt,...) {
    va_list ap;va_start(ap,fmt);vsnprintf(own.lastklog,sizeof(own.lastklog),fmt,ap);va_end(ap);
    if(getenv("I915_PORT_VERBOSE")) fprintf(stderr,"klog: %s\n",own.lastklog);
}
void render3d_init(struct render3d_service *s,const struct render3d_host *host,uint32_t generation,
                   const struct render3d_backend *backend,void *device,struct render3d_extent heap) {
    (void)heap;
    s->host=*host;s->generation=generation;s->backend=backend;s->device=device;s->admission=true;
}
void render3d_device_lost(struct render3d_service *s) { own.losses++;s->quarantined=true;s->admission=false; }

/* ---- the 64-bit seam of the i915 wire ------------------------------------ */
#define TOKEN_BASE 0x10000000u
static struct token { uint8_t *host; uint32_t bytes,base; } tokens[80];
static unsigned ntokens;
static uint32_t next_token;
static uint32_t token(const void *host,uint64_t bytes) {
    if(!host || !bytes) return 0;
    assert(ntokens<sizeof(tokens)/sizeof(tokens[0]) && bytes<(64u<<20));
    tokens[ntokens++]=(struct token){(uint8_t *)host,(uint32_t)bytes,next_token};
    uint32_t t=next_token;next_token+=(((uint32_t)bytes+4095u)&~4095u)+4096u;
    return t;
}
#if D3D_I915_GALLIUM
/* The Gallium module DLL (module.c's LoadLibraryA/GetProcAddress hooks): the
 * test copy of the host module, loaded once; its wire's arena. */
#include <dlfcn.h>
static void *gallium;
static struct { unsigned loads,refused,resolved; } module_calls;
static uint64_t arena_base,arena_bytes;
void *gl_test_module_load(const char *name) {
    if(strcmp(name,"ciukigl-i915.dll")) { module_calls.refused++;return 0; }
    module_calls.loads++;
    if(!gallium && !(gallium=dlopen(D3D_GALLIUM_MODULE,RTLD_NOW|RTLD_LOCAL))) {
        fprintf(stderr,"dlopen %s: %s\n",D3D_GALLIUM_MODULE,dlerror());exit(1);
    }
    return gallium;
}
void *gl_test_module_symbol(void *m,const char *name) {
    assert(m==gallium);
    void *f=dlsym(m,name);
    if(f) module_calls.resolved++;
    return f;
}
void gl_test_module_free(void *m) { assert(m==gallium); }
static uint8_t *arena_host(uint32_t address,uint32_t bytes) {
    if(!arena_bytes && gallium) {
        int (*query)(uint64_t *,uint64_t *,unsigned *)=(int (*)(uint64_t *,uint64_t *,unsigned *))dlsym(gallium,"cm_test_wire_arena");
        unsigned requests=0;
        if(!query || query(&arena_base,&arena_bytes,&requests)) arena_bytes=0;
    }
    if(arena_bytes && address>=arena_base && address-arena_base<=arena_bytes && bytes<=arena_bytes-(address-arena_base))
        return (uint8_t *)(uintptr_t)address;
    return NULL;
}
#endif
static uint8_t *untoken(uint32_t address,uint32_t bytes) {
    for(unsigned i=0;i<ntokens;i++) {
        struct token *t=&tokens[i];
        if(address>=t->base && address-t->base<=t->bytes && bytes<=t->bytes-(address-t->base)) return t->host+(address-t->base);
    }
#if D3D_I915_GALLIUM
    return arena_host(address,bytes);
#else
    return NULL;
#endif
}
static int t_read(void *ctx,void *dst,uint32_t address,uint32_t bytes) {
    (void)ctx;if(!bytes) return 0;
    uint8_t *p=untoken(address,bytes);if(!p) return -EFAULT;
    memcpy(dst,p,bytes);return 0;
}
static int t_write(void *ctx,uint32_t address,const void *src,uint32_t bytes) {
    (void)ctx;if(!bytes) return 0;
    uint8_t *p=untoken(address,bytes);if(!p) return -EFAULT;
    memcpy(p,src,bytes);return 0;
}
static const struct drm_user_copy TOKENS={NULL,t_read,t_write};
int __real_cm_i915_wire_control(void *,cm_exchange,unsigned,void *,size_t);
int __wrap_cm_i915_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes);
int __wrap_cm_i915_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes) {
    int refused=__real_cm_i915_wire_control(opaque,exchange,command,data,bytes);
    if(refused!=-95) return refused;   /* its checks; -95: the 64-bit answer, the request was valid */
    const struct cm_i915_request *r=data;
    unsigned char user[CM_I915_ARGUMENT_MAX];
    memcpy(user,r->argument,r->bytes);
    ntokens=0;next_token=TOKEN_BASE;
    struct drm_i915_gem_exec_object2 staged[64],*objects=NULL;
    unsigned count=0;
    switch(command) {
    case DRM_IOCTL_I915_GETPARAM: {
        struct drm_i915_getparam *g=(void *)user;
        g->value=(int *)(uintptr_t)token(g->value,sizeof(int));
        break;
    }
    case DRM_IOCTL_I915_GEM_PWRITE: case DRM_IOCTL_I915_GEM_PREAD: {
        struct drm_i915_gem_pwrite *w=(void *)user;
        w->data_ptr=token((void *)(uintptr_t)w->data_ptr,w->size);
        break;
    }
    case DRM_IOCTL_I915_GEM_EXECBUFFER2: {
        struct drm_i915_gem_execbuffer2 *eb=(void *)user;
        objects=(void *)(uintptr_t)eb->buffers_ptr;count=eb->buffer_count;
        assert(count<=64);
        memcpy(staged,objects,count*sizeof(*staged));
        for(unsigned i=0;i<count;i++)
            staged[i].relocs_ptr=token((void *)(uintptr_t)objects[i].relocs_ptr,
                (uint64_t)objects[i].relocation_count*sizeof(struct drm_i915_gem_relocation_entry));
        eb->buffers_ptr=token(staged,count*sizeof(*staged));
        break;
    }
    }
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL_REF,.resource=command,.bytes=sizeof(struct ciuki_drm_ioctl_ref)};
    struct ciuki_drm_ioctl_ref ref={token(user,r->bytes),r->bytes,0,0};
    int e=exchange(opaque,&a,&ref);
    /* The reply bytes the transport copied back; the caller's own pointers. */
    switch(command) {
    case DRM_IOCTL_I915_GETPARAM:
        ((struct drm_i915_getparam *)user)->value=((const struct drm_i915_getparam *)r->argument)->value;break;
    case DRM_IOCTL_I915_GEM_PWRITE: case DRM_IOCTL_I915_GEM_PREAD:
        ((struct drm_i915_gem_pwrite *)user)->data_ptr=((const struct drm_i915_gem_pwrite *)r->argument)->data_ptr;break;
    case DRM_IOCTL_I915_GEM_EXECBUFFER2:
        ((struct drm_i915_gem_execbuffer2 *)user)->buffers_ptr=((const struct drm_i915_gem_execbuffer2 *)r->argument)->buffers_ptr;
        for(unsigned i=0;i<count;i++) objects[i].offset=staged[i].offset;
        break;
    }
    memcpy(r->argument,user,r->bytes);
    return e;
}

/* ---- the driver table drm.c sees: the adapter's own entries, counted ---- */
static struct drm_driver i915_driver;
static unsigned open_w,open_h;
static int is_render(void *p) { for(unsigned i=0;i<8;i++) if(p && render_clients[i]==p) return 1;return 0; }
static int w_open(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **out) {
    int e=linuxdrm_ciuki_driver.open(s,a,i,out);
    if(e || a->kind==CIUKI_DRM_QUERY) return e;
    assert(!primary.client);
    memset(&primary,0,sizeof(primary));primary.client=*out;primary.width=a->width;primary.height=a->height;
    attachment_depth_bits=a->levels;open_w=a->width;open_h=a->height;model.opens++;
    return 0;
}
static int w_open_render(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **out) {
    int e=linuxdrm_ciuki_driver.open_render(s,a,i,out);
    if(e) return e;
    unsigned n=0;while(n<8 && render_clients[n]) n++;
    assert(n<8);render_clients[n]=*out;model.render_opens++;model.render_live++;
    return 0;
}
/* The window drawable's PRESENT_WINDOW reaches the adapter's own
 * (linuxdrm/adapter.c ld_present_window: the frame its last PRESENT named,
 * through i915_platform.c present_window_bo); counted here as
 * window_family.inc's family_present_window counts the DRI1 owners'. */
static int w_present_window(void *p,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    assert(w && w->count==1 && w->x==100 && w->y==50);
    assert(plane==CIUKI_DRM_FRONT || plane==CIUKI_DRM_BACK);
    int e=linuxdrm_ciuki_driver.present_window(p,fb,plane,w);
    if(!e) { family_window_plane=plane;family_window_presents++; }
    return e;
}
static int w_close(void *p) {
    int render=is_render(p);
    int e=linuxdrm_ciuki_driver.close(p);
    if(e) return e;
    if(render) { for(unsigned i=0;i<8;i++) if(render_clients[i]==p) render_clients[i]=NULL;model.render_closes++;model.render_live--; }
    else { assert(p==primary.client);primary.client=NULL;model.closes++; }
    return 0;
}
static int w_control_ref(void *p,struct ciuki_w32_render3d_args *a,const struct drm_control_ref *r) {
    if(is_render(p)) model.render_requests++;
    return linuxdrm_ciuki_driver.control_ref(p,a,r);
}

/* ---- the transport (render3d_transport.c direct_control) ---------------- */
static int dri2_handle(uint32_t handle) {
    return handle && (handle==primary.front || handle==primary.back || handle==primary.depth);
}
static int dri2_mmap(uint64_t offset) {
    return offset && (offset==primary.front_mmap || offset==primary.back_mmap || offset==primary.depth_mmap);
}
static void attachment_cpu(const char *what,uint32_t bytes,int write) {
    if(!(attachment_access || attachment_front_update || attachment_flip_blit)) {
        fprintf(stderr,"i915: CPU %s of a DRI2 buffer (%u bytes) outside every attachment scope\n",what,bytes);
        assert(!"attachment access outside its scope");
    }
    if(write) attachment_write_bytes+=bytes; else attachment_read_bytes+=bytes;
}
/* The kernel's hooks for the owner (i915_aperture_host.h's, with the DRI2
 * buffers' accounting). libdrm keeps a buffer's GTT map once made
 * (drm_intel_gem_bo_map_gtt: bo_gem->gtt_virtual until the buffer is freed),
 * so Mesa's later CPU reads and writes of an attachment are no transport
 * request: they are the page loads and write-backs of the host aperture
 * (i915_aperture_host.c: a page faults in at its first access after each
 * request and its changed bytes go back at the next). Each is counted and
 * scope-checked there; making the map is no access. */
static int mapping_attachment;                    /* control_ref: this MAP is a DRI2 buffer's */
static void *attachment_maps[8];
static unsigned char attachment_pages[APERTURE/4096u/8u];   /* aperture pages loaded for those maps */
static int attachment_map(const void *map) {
    for(unsigned i=0;i<8;i++) if(attachment_maps[i]==map) return 1;
    return 0;
}
static void attachment_page(uint32_t frame,int set) {
    uint32_t bus=frame&~0xFFFu;
    if(!ap_is_aperture(bus)) return;
    uint32_t page=(bus-GMADR_BUS)>>12;
    if(set) attachment_pages[page/8]|=(unsigned char)(1u<<(page%8));
    else attachment_pages[page/8]&=(unsigned char)~(1u<<(page%8));
}
static int ap_frame(void *map,uint32_t index,uint32_t *frame,int *kernel) {
    *kernel=0;
    *frame=linuxdrm_ciuki_map_frame(map,index);
    int e=0;
    if(!(*frame&LINUXDRM_CIUKI_FRAME_VALID)) { *kernel=1;e=linuxdrm_ciuki_fault(map,index,frame); }
    if(e) return e;
    int attachment=attachment_map(map);
    attachment_page(*frame,attachment);
    if(attachment) attachment_cpu("GTT page load",4096u,0);
    return 0;
}
static int ap_rw(uint32_t frame,uint32_t off,uint8_t *buf,uint32_t n,int write) {
    uint32_t bus=frame&~0xFFFu,page=(bus-GMADR_BUS)>>12;
    if(write && ap_is_aperture(bus) && (attachment_pages[page/8]>>(page%8)&1u)) attachment_cpu("GTT write-back",n,1);
    return ap_frame_rw(frame,off,buf,n,write);
}
static int ap_map_client(void *ctx,struct linuxdrm_ciuki_map *m,uint32_t pages,uint32_t prot,uint32_t *address,void **cookie) {
    (void)ctx;
    int e=aph_map(m,pages,prot,address,cookie);
    if(!e && mapping_attachment) {
        unsigned i=0;while(i<8 && attachment_maps[i]) i++;
        assert(i<8);attachment_maps[i]=m;
    }
    return e;
}
static void ap_revoke_client(void *ctx,void *cookie,uint32_t first,uint32_t count) { (void)ctx;aph_revoke(cookie,first,count); }
static int ap_unmap_client(void *ctx,void *cookie) {
    (void)ctx;
    void *m=aph_unmap(cookie);
    for(unsigned i=0;i<8;i++) if(attachment_maps[i]==m) attachment_maps[i]=NULL;
    linuxdrm_ciuki_map_released(m);
    return 0;
}
void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o) {
    static const struct aph_ops ops={.frame=ap_frame,.rw=ap_rw,.is_aperture=ap_is_aperture};
    aph_init(&ops);
    model_revoke_hook=linuxdrm_ciuki_revoke;
    o->map_client=ap_map_client;o->revoke_client=ap_revoke_client;o->unmap_client=ap_unmap_client;
}
/* render3d_transport.c: the present lease's requests go to drm_dispatch_lease
 * (display_present_drm_control with drm_lease_dispatch), whose OPEN drm.c does
 * not take for a window drawable's (window_open false): the adapter's client
 * then presents into the lease (ld_present_bo -> present_bo). A render
 * client's and the window drawable's go to drm_dispatch, verified. */
static int route(struct ciuki_w32_render3d_args *a,void *data,int lease) {
    if(lease && !d3d_windowed && a->token==model.token)
        return drm_dispatch_lease(model.service,10,a,data,a->bytes,&own.fb);
    return drm_dispatch(model.service,10,a,data,a->bytes,&own.fb,lease);
}
static int control_ref(struct ciuki_w32_render3d_args *a,void *data,int lease) {
    if(a->bytes!=sizeof(struct ciuki_drm_ioctl_ref) || !data) return -EINVAL;
    struct drm_control_ref r={.user=&TOKENS,.record_bytes=a->bytes};
    memcpy(&r.ioctl,data,sizeof(r.ioctl));
    if(r.ioctl.argument_bytes>CIUKI_DRM_IOCTL_ARGUMENT_MAX) return -EINVAL;
    unsigned char k[CIUKI_DRM_IOCTL_ARGUMENT_MAX];
    r.argument_bytes=r.ioctl.argument_bytes;
    if(r.argument_bytes) { if(t_read(NULL,k,r.ioctl.argument_address,r.argument_bytes)) return -EFAULT;r.argument=k; }
    int client=a->token!=CIUKI_DRM_RENDER_TOKEN;   /* the lease holder or the window drawable */
    uint32_t command=a->resource;
#if D3D_I915_GALLIUM
    if(client) {   /* no DRI2 attachments: the frontend's resources are the module's own objects */
        if(command==DRM_IOCTL_I915_GEM_PWRITE) { model.uploads++;model.uploaded+=(unsigned)((const struct drm_i915_gem_pwrite *)k)->size; }
        if(command==DRM_IOCTL_I915_GEM_PREAD) model.reads++;
        if(command==CIUKI_DRM_IOCTL_MAP) {
            const struct ciuki_drm_map *m=(const void *)k;
            if(m->prot&2u) { model.uploads++;model.uploaded+=(unsigned)m->bytes; }
            else model.reads++;
        }
    }
#endif
    if(client && !D3D_I915_GALLIUM && primary.creates>=3) {
        if(command==DRM_IOCTL_I915_GEM_PREAD || command==DRM_IOCTL_I915_GEM_PWRITE) {
            const struct drm_i915_gem_pwrite *w=(const void *)k;
            if(dri2_handle(w->handle)) attachment_cpu(command==DRM_IOCTL_I915_GEM_PREAD?"PREAD":"PWRITE",(uint32_t)w->size,
                command==DRM_IOCTL_I915_GEM_PWRITE);
            else if(command==DRM_IOCTL_I915_GEM_PWRITE) { model.uploads++;model.uploaded+=(unsigned)w->size; }
            else model.reads++;
        }
        if(command==CM_I915_MAP) {
            const struct cm_i915_map *m=(const void *)k;
            if(dri2_mmap(m->offset)) mapping_attachment=1;   /* its accesses: ap_frame, ap_rw */
            else if(m->prot&2u) { model.uploads++;model.uploaded+=(unsigned)m->bytes; }
            else model.reads++;
        }
    }
    int e=route(a,&r,lease);
    mapping_attachment=0;
    if(e && getenv("I915_PORT_VERBOSE")) fprintf(stderr,"DRM token=%x command=%08x error=%d (%s)\n",a->token,command,e,own.lastklog);
    uint32_t out=drm_control_out(model.service,command,k,r.argument_bytes);
    if(out) assert(!t_write(NULL,r.ioctl.argument_address,k,out));
    if(e || !client) return e;
    if(!D3D_I915_GALLIUM && command==DRM_IOCTL_I915_GEM_CREATE && primary.creates<3) {
        /* i915.c acquire_device: front, back, depth */
        const struct drm_i915_gem_create *g=(const void *)k;
        uint32_t *slot[3]={&primary.front,&primary.back,&primary.depth};
        if(primary.creates==0) primary.front_size=g->size;
        if(primary.creates==1) primary.back_size=g->size;
        *slot[primary.creates++]=g->handle;
    }
    if(command==DRM_IOCTL_I915_GEM_MMAP_GTT) {
        const struct drm_i915_gem_mmap_gtt *m=(const void *)k;
        if(m->handle==primary.front) primary.front_mmap=m->offset;
        if(m->handle==primary.back) primary.back_mmap=m->offset;
        if(m->handle==primary.depth) primary.depth_mmap=m->offset;
    }
    if(command==DRM_IOCTL_I915_GEM_EXECBUFFER2) {
        const struct drm_i915_gem_execbuffer2 *eb=(const void *)k;
        for(unsigned i=0;i<eb->buffer_count;i++) {
            struct drm_i915_gem_exec_object2 o;
            assert(!t_read(NULL,&o,(uint32_t)eb->buffers_ptr+i*(uint32_t)sizeof(o),sizeof(o)));
            if(o.handle==primary.front) primary.front_offset=o.offset;
            if(o.handle==primary.back) primary.back_offset=o.offset;
        }
    }
    if(command==CM_I915_PRESENT) {
        model.presents++;primary.swaps++;
#if D3D_I915_GALLIUM   /* the frontend's colour buffer is the object the PRESENT names (sdk/gallium/i915.c present) */
        const struct ciuki_drm_present *p=(const void *)k;
        primary.back=p->handle;primary.back_size=(uint64_t)p->pitch*p->height;
#endif
    }
    return e;
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    int lease=a->token==model.token && a->generation==model.generation;
    int e=family_window_exchange(a,&lease);
    if(e<=0) return e;
    /* A render client's authority is its live process, not a lease
     * (render3d_transport.c: display_render_drm_live, then drm_dispatch with
     * the request verified). */
    if(a->token==CIUKI_DRM_RENDER_TOKEN) lease=1;
    ap_sync();   /* the client's stores through its GTT maps reach the aperture first */
    if(a->kind==CIUKI_DRM_CONTROL_REF) return control_ref(a,data,lease);
    e=route(a,data,lease);
    if(e && getenv("I915_PORT_VERBOSE")) fprintf(stderr,"DRM token=%x kind=%u error=%d\n",a->token,a->kind,e);
    return e;
}

/* ---- boot: the 2D owner, the self-test's probe, the backend ------------- */
static struct render3d_backend backend_counted;
static int attached;
static void detach_backend(void) {
    if(!attached) return;
    const struct render3d_backend *real=render3d_intel_i915_backend();
    real->detach(model.service,model.service->device);attached=0;
}
static void boot(void) {
    static int booted;
    detach_backend();   /* a new display generation: the self-test's probe again, then the attach */
    if(!booted) {
        M.window=aligned_alloc(4096,(size_t)(RAM_PAGES+OWNER_PAGES)*4096u);
        M.scan=aligned_alloc(4096,SCAN_BYTES);
        assert(M.window && M.scan);
        model_platform_init();
        model_reset(D3D_I915_DEVICE,D3D_I915_BRIDGE,D3D_I915_GEN3);
        if(D3D_I915_GEN3) M.ifpaddr=IFP_BUS|1u;   /* driver.c start(): the owner enabled its flush page */
        M.regs[R_HWS_PGA/4]=OWNER_HWS;
        unsigned cpp=D3D_COLOR_BITS/8u;
        own.fb=(struct fb_device){.width=1024,.height=768,.pitch=1024u*cpp,.size=1024u*cpp*768u,.phys=GMADR_BUS,
            .mapped=M.scan,.bpp=D3D_COLOR_BITS,.present=true,.handle=1,.generation=model.generation};
        if(cpp==4) { own.fb.red_size=8;own.fb.red_pos=16;own.fb.green_size=8;own.fb.green_pos=8;own.fb.blue_size=8; }
        else { own.fb.red_size=5;own.fb.red_pos=11;own.fb.green_size=6;own.fb.green_pos=5;own.fb.blue_size=5; }
        M.lease_pages=(own.fb.pitch*own.fb.height+4095u)/4096u;
        memset(M.scan,0x11,own.fb.size);
        owner_io=(struct intel_io){0,o_read,o_write,o_pte,o_set_pte,D3D_I915_GEN3?o_publish3:o_publish,o_status,o_now,
                                   o_relax,o_valid};
        assert(!intel_reserve(&own.engine,&own.fb,&owner_io,(uint32_t *)(M.window+RAM_PAGES*4096u),
                              WINDOW_BUS+RAM_PAGES*4096u,ENTRIES,D3D_I915_DEVICE));
        assert(!intel_engine_start(&own.engine) && !intel_engine_selfcheck(&own.engine,o_now(0)+INTEL_WAIT_US));
        booted=1;
    }
    own.fb.generation=model.generation;
    /* The self-test check's hardware probe qualifies the backend for this
     * display generation (i915_platform.c intel_i915_probe). */
    int e=intel_i915_probe(model.generation);
    if(e) { fprintf(stderr,"i915 probe %d: %s / %s\n",e,own.lastklog,M.lastlog);exit(1); }
    const struct render3d_backend *real=render3d_intel_i915_backend();
    assert(real->drm==&linuxdrm_ciuki_driver);
    const struct render3d_host host={.ctx=&model.gpu,.alloc=allocate,.free=deallocate};
    assert(!real->attach(model.service,&host,model.generation));
    backend_counted=*real;backend_counted.drm=&i915_driver;
    model.service->backend=&backend_counted;attached=1;
}
#define D3D_DRM_DRIVER (&i915_driver)
#define D3D_SURFACE_SETUP do { \
    i915_driver=(struct drm_driver){.id=CM_I915_DRIVER_ID,.open=w_open,.close=w_close, \
        .control=linuxdrm_ciuki_driver.control,.transfer=linuxdrm_ciuki_driver.transfer, \
        .present=linuxdrm_ciuki_driver.present,.poll=linuxdrm_ciuki_driver.poll, \
        .present_window=w_present_window,.control_ref=w_control_ref, \
        .control_out=linuxdrm_ciuki_driver.control_out,.buffers=linuxdrm_ciuki_driver.buffers, \
        .open_render=w_open_render}; \
    boot(); \
} while(0)
#define D3D_NEXT_GENERATION boot()
#define D3D_EXTRA_CLEANUP { printf("D3D_MESA i915 " D3D_I915_NAME " batches=%u triangles=%u rects=%u pixels=%u blits=%u " \
    "uploads=%u (%u bytes) reads=%u presents=%u render: opens=%u closes=%u requests=%u takebacks=%u losses=%u " \
    "aperture loads=%u writebacks=%u\n", \
    M.batches,D3D_I915_3D.tris,D3D_I915_3D.rects,D3D_I915_3D.pixels,M.nblits,model.uploads,model.uploaded,model.reads,model.presents, \
    model.render_opens,model.render_closes,model.render_requests,own.takebacks,own.losses,aps.loads,aps.writebacks); \
    if(M.error) fprintf(stderr,"model error: %s (%s)\n",M.error,M.lastlog); \
    assert(!primary.client && !model.render_live && !M.error && !own.losses); \
    D3D_MODULE_CHECK; \
    detach_backend(); }
#if D3D_I915_GALLIUM   /* opengl32 loaded ciukigl-i915.dll alone and resolved its boundary */
#define D3D_MODULE_CHECK (printf("D3D_MESA module ciukigl-i915.dll loads=%u resolved=%u refused=%u\n", \
    module_calls.loads,module_calls.resolved,module_calls.refused),assert(module_calls.loads && !module_calls.refused))
#else
#define D3D_MODULE_CHECK ((void)0)
#endif
#define D3D_TEXTURE_BYTES 4096u
#define D3D_RENDER_OPENS model.render_opens
#define D3D_RENDER_LIVE model.render_live
#define D3D_DRIVER_ID (D3D_I915_GALLIUM?14u /* CG_FAMILY_I915 */:CM_I915_DRIVER_ID)
#define D3D_MODE_CHANGES 1
#define D3D_OPEN_SIZE(w,h) (*(w)=open_w,*(h)=open_h)
#if D3D_I915_GALLIUM
#define D3D_TEXTURE_UNITS 8u          /* Mesa 21.3.9 i915_screen.c: PIPE_SHADER_CAP_MAX_TEXTURE_SAMPLERS I915_TEX_UNITS */
#define D3D_PIXEL_SHADER_MODEL 2u
#elif D3D_I915_GEN3
#define D3D_TEXTURE_UNITS 8u          /* i915_context.h I915_TEX_UNITS */
#define D3D_PIXEL_SHADER_MODEL 2u     /* gen3: ARB_fragment_shader (intel_extensions.c, driconf fragment_shader default true) */
#else
#define D3D_TEXTURE_UNITS 4u          /* i830_context.h I830_TEX_UNITS */
#endif
#define D3D_LEGACY_TEXENV 0
#define D3D_TEXENV_ADD 1
#define D3D_BLEND_SQUARE 1
#define D3D_BLEND_FACTOR 1
#define D3D_REJECTED ((unsigned)(M.error!=NULL))
#define D3D_SELECTED_PLANES 0         /* i915_platform.c has no present_plane: Flip is Wine's blit and the swap */
#define D3D_PRESENT_PLANE(p,fb,plane) ((void)(p),(void)(fb),(void)(plane),-EOPNOTSUPP)
#if !D3D_I915_GALLIUM   /* the DRI2 front and back buffers */
#define D3D_DRAW_OFFSET() (D3D_I915_3D.color_base)
#define D3D_PLANE_OFFSET(back) ((unsigned)((back)?primary.back_offset:primary.front_offset))
#define D3D_SWAP_PLANES(destination,source) (*(destination)=(uint32_t)primary.front_offset,*(source)=(uint32_t)primary.back_offset)
#endif
#define D3D_SWAPS primary.swaps
#define D3D_TEXTURE_UPLOADS model.uploaded
#define D3D_TRIANGLES D3D_I915_3D.tris
#define D3D_PCI_VENDOR 0x8086u
#define D3D_PCI_DEVICE D3D_I915_DEVICE
#define D3D_VRAM_BYTES (32u<<20)
#if D3D_I915_GALLIUM
#define D3D_ADAPTER_NAME "Intel(R) 82915G/GV/910GL Express Chipset Family"   /* sdk/win32/opengl32/adapter_names.inc */
#define D3D_WINED3D_DESCRIPTION D3D_ADAPTER_NAME   /* Wine 9 directx.c card table CARD_INTEL_915G */
#define D3D_WINED3D_DRIVER "igxprd32.dll"          /* DRIVER_INTEL_GMA900 */
#elif D3D_I915_GEN3
#define D3D_ADAPTER_NAME "Intel i915G / E7221 (gen3)"   /* sdk/win32/opengl32/adapter_names.inc */
#define D3D_WINED3D_DESCRIPTION "Intel(R) E7221G"   /* Wine 9 directx.c card table, DRIVER_INTEL_GMA900 */
#define D3D_WINED3D_DRIVER "igxprd32.dll"
#else
#define D3D_ADAPTER_NAME "Intel 82852/855GM Integrated Graphics Device"
#define D3D_WINED3D_DESCRIPTION "Intel(R) 82852/82855 GM/GME Graphics Controller"
#define D3D_WINED3D_DRIVER "ialmrnt5.dll"
#endif
/* fx-d3dbeta round 2: the render-target switch's copy of GL_BACK into the
 * target's texture is the blitter's on this family (Mesa 7.11.2
 * intel_tex_copy.c intel_copy_texsubimage: intelEmitCopyBlit), not CPU
 * spans. The GPU model logs its blits (M.blits, at most 32, a log the
 * statistics only count): the bracket restarts the log, sums the rows of
 * the blits whose source lies in a DRI2 colour buffer, and gives the count
 * back. */
static unsigned switch_logged_blits;
static void rt_switch_gpu_begin(void) { switch_logged_blits=M.nblits;M.nblits=0; }
static unsigned long long rt_switch_gpu_read(void) {
    unsigned long long bytes=0;
    for(unsigned i=0;i<M.nblits;i++) {
        const struct blit *b=&M.blits[i];
        if(b->op==0x40) continue;                  /* a colour fill reads no source */
        int back=primary.back_size && b->src>=primary.back_offset && b->src-primary.back_offset<primary.back_size;
        int front=primary.front_size && b->src>=primary.front_offset && b->src-primary.front_offset<primary.front_size;
        if(back || front) bytes+=(unsigned long long)b->width*b->height;
    }
    unsigned total=switch_logged_blits+M.nblits;
    M.nblits=total<32u?total:32u;
    return bytes;
}
#define D3D_RT_SWITCH_GPU_BEGIN() rt_switch_gpu_begin()
#define D3D_RT_SWITCH_GPU_READ() rt_switch_gpu_read()
#if !D3D_I915_GALLIUM
#define D3D_ATTACHMENT_READS_UNSPANNED 1   /* ap_frame: the GTT page loads of the DRI2 buffers */
#endif
#include "mesa_common.inc"
