/* Production owner/platform on the upstream display model.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main port_regression_main
#include "i915_port_test.c"
#undef main
#include "../../src/kernel/drivers/video/intel2d/i915_platform.h"
#include "../../src/kernel/drivers/video/render3d.h"
#include "../../src/kernel/drivers/video/linuxdrm/adapter.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
#include <ciuki/display_kms.h>
#include <ciuki/kernel.h>
#include <ciuki/hangdiag.h>
#include "../../src/kernel/drivers/video/xddx/include/xddx_services.h"
#include "../../src/kernel/drivers/video/linuxdrm/native_ddx.h"
#include "../../src/kernel/drivers/video/linuxdrm/native_vm_kernel.h"
#include <ciuki/mm.h>
#include <ciuki/task.h>
static struct task native_caller;
struct task *g_current=&native_caller;
static uint32_t native_cpu_flags=0x200;
uint32_t ldn_test_irq_save(void) { uint32_t f=native_cpu_flags;native_cpu_flags=0;return f; }
void ldn_test_irq_restore(uint32_t f) { native_cpu_flags=f; }
#ifndef I915_OWNER_UXA
uint32_t ldn_test_cr2(void) { CHECK(false);return 0; }
/* This fixture tests production owner/scope installation without touching
 * a BO. i915_native_vm_test exercises the real fault mapper separately. */
int vmm_alias_reserve(struct vmm_alias *v,uint32_t pages) { (void)v;(void)pages;CHECK(false);return -ENODEV; }
int vmm_alias_insert(struct vmm_alias *v,uint32_t i,uint32_t p,int c,bool r,bool w)
{ (void)v;(void)i;(void)p;(void)c;(void)r;(void)w;CHECK(false);return -ENODEV; }
void vmm_alias_revoke(struct vmm_alias *v,uint32_t i,uint32_t n) { (void)v;(void)i;(void)n;CHECK(false); }
int vmm_alias_release(struct vmm_alias *v) { (void)v;CHECK(false);return -ENODEV; }
#else
/* fx-intelops round 4 (tests/host/i915_uxa_owner_test.c): the UXA scenarios
 * run xf86-video-intel on this owner with the real kernel fault mapper; that
 * file supplies the CPU PTE transport and the scenario. */
struct pci_func;
static int uxa_scenario(const char *scenario,struct linuxdrm_device *dev,const struct pci_func *pci);
int uxa_host_fault_install(void);
#endif
const struct render3d_backend *render3d_intel_i915_backend(void);

static struct intel_engine owner_engine;
static struct fb_device owner_fb;
static const struct display_kms_provider *provider;
static bool lent,ports_free,guard,changing,can_draw=true,firmware_ready,service_busy,late_failure;
static unsigned publishes,changes_seen,takebacks,markers,bios_retries,revocations;
static bool fail_publish,fail_retire,fail_withdraw;
static bool bind_publish_failure;
static bool no_revoke;
static unsigned publication_failures;
static struct linuxdrm_ciuki_map *client_map;
static uint32_t installed_frame;
static unsigned client_revokes;
static bool attempt_history, attempt_storage;
static struct i915_port *bound_port;
static int native_scope_lifecycle(void *arg)
{
    struct xddx_services *services=arg;
    CHECK(guard && !can_draw);
    CHECK(intel_i915_shutdown()==-EBUSY); /* callback alone retains the owner */
    void *file=NULL;
    CHECK(!services->drm->open(services->drm_ctx,"i915",NULL,&file) && file);
    CHECK(!services->drm->close(services->drm_ctx,file));
    return 0;
}
static unsigned gpu_faults;
int __real_i915_port_create(const struct i915_port_io *, const struct i915_port_config *, struct i915_port **);
int __wrap_i915_port_create(const struct i915_port_io *io, const struct i915_port_config *cfg, struct i915_port **out)
{
    int error=__real_i915_port_create(io,cfg,out);
    if (!error) bound_port=*out;
    return error;
}
void hangdiag_event(enum hd_event event,const char *source,const char *reason)
{
    CHECK(event==HD_EVENT_GPU && !strcmp(source,"i915") && !strcmp(reason,"engine_hang"));
    CHECK(guard && !can_draw); /* notification stays inside console exclusion */
    gpu_faults++;
}
const struct fb_device *fbdev_get(void) { return &owner_fb; }
/* fx-intelops round 2 addendum: set while the 2D owner's stop runs, which
 * holds the presenter (fbdev.c change_admit): nothing under it may take the
 * presenter again (a non-recursive kmutex: a deadlock in the kernel). */
static bool presenter_held;
static unsigned releases;
int fbdev_accel_exclusive(const struct fb_device *fb,int (*fn)(void *),void *ctx)
{ CHECK(fb==&owner_fb && !presenter_held); return fn(ctx); }
int fbdev_render3d_enter(uint32_t generation) { CHECK(!presenter_held); return generation==owner_fb.generation ? 0 : -EBUSY; }
void fbdev_render3d_leave(void) { }
int fbdev_kms_begin(void) { if (changing || guard) return -EBUSY; guard=true; can_draw=false; return 0; }
int fbdev_kms_publish(const struct fb_device *fb)
{
    CHECK(guard && fb->mapped && fb->phys>=GMADR_BUS);
    if (fail_publish && (bind_publish_failure || fb->bpp==32)) { publication_failures++; return -ENOSPC; }
    gen_t gen=owner_fb.generation;
    if (!owner_fb.present || fb->mapped!=owner_fb.mapped || fb->width!=owner_fb.width || fb->height!=owner_fb.height ||
        fb->bpp!=owner_fb.bpp || fb->pitch!=owner_fb.pitch) gen++;
    owner_fb=*fb; owner_fb.generation=gen; owner_fb.handle=1; owner_fb.present=true;
    publishes++;
    return 0;
}
int fbdev_kms_withdraw(void)
{ CHECK(guard); if(fail_withdraw){publication_failures++;return -ENOSPC;} owner_fb.present=false; return 0; }
int __real_i915_port_console_retire(struct i915_port *p);
int __wrap_i915_port_console_retire(struct i915_port *p)
{
    if (fail_retire && owner_fb.bpp==32) { publication_failures++;return -ENOSPC; }
    return __real_i915_port_console_retire(p);
}
void fbdev_kms_end(bool drawable,bool firmware)
{ if (!guard) return; guard=false; can_draw=drawable; firmware_ready=firmware; }
int display_kms_register(const struct display_kms_provider *p) { CHECK(!provider); provider=p;return 0; }
int display_kms_unregister(const struct display_kms_provider *p) { CHECK(provider==p);provider=NULL;return 0; }
void display_kms_changed(void) { changes_seen++; }
int w32_render3d_locked(int (*fn)(void *),void *arg) { CHECK(!service_busy);return fn(arg); }
int w32_render3d_try_locked(int (*fn)(void *),void *arg) { return service_busy ? -EBUSY : fn(arg); }
int display_attempt_session(struct vfs *v,const char *key,const struct pci_func *p,bool clear,bool *previous)
{ (void)v;(void)p; CHECK(!strcmp(key,"kms-i915")); if(previous)*previous=attempt_history;
  markers+=clear ? 10u : 1u;return attempt_storage ? -EIO : 0; }
int biosvm_video_prepare(void) { return 0; }
const void *biosvm_video_rom(uint32_t *bytes) { return dm_rom(NULL,bytes); }
int biosvm_video_switch(uint16_t id,uint8_t info[256])
{ CHECK(id==0x118 && ports_free && firmware_ready); memset(info,0,256); bios_retries++; M.pgtbl_stuck=false;return 0; }
int intel2d_i915_view(struct intel2d_i915_view *v)
{
    *v=(struct intel2d_i915_view){.engine=&owner_engine,.fb=owner_fb,.device=M.device,.bridge_device=M.bridge,
        .mmio_bus=MMIO_BUS,.aperture_bus=GMADR_BUS,.aperture_bytes=APERTURE,
        .gtt_bus=M.gen3 ? GTT_BUS : 0,.ifp_bus=M.gen3 ? IFP_BUS : 0,.gen3=M.gen3,
        .stolen_bus=SCAN_BUS,.stolen_bytes=SCAN_BYTES};
    return 0;
}
bool intel2d_i915_mmio_ok(uint32_t off,unsigned bytes,bool write)
{ (void)write;return off<MMIO_BYTES && bytes<=MMIO_BYTES-off; }
uint32_t intel2d_i915_mmio_read(uint32_t off,unsigned bytes) { return mmio_read(NULL,off,bytes); }
void intel2d_i915_mmio_write(uint32_t off,uint32_t value,unsigned bytes)
{
    if (late_failure && off==0x70030) { late_failure=false; M.lost=true; }
    mmio_write(NULL,off,value,bytes);
}
unsigned intel2d_i915_pte_count(void) { return ENTRIES; }
uint32_t intel2d_i915_pte_read(unsigned i) { return pte_read(NULL,i); }
void intel2d_i915_pte_write(unsigned i,uint32_t v) { pte_write(NULL,i,v); }
int intel2d_i915_config_read(unsigned f,unsigned off,uint32_t *v,unsigned bytes) { return pci_read(NULL,f,off,v,bytes); }
int intel2d_i915_config_write(unsigned f,unsigned off,uint32_t v,unsigned bytes) { return pci_write(NULL,f,off,v,bytes); }
void intel2d_i915_ifp_write(uint32_t off,uint32_t value) { ifp_write(NULL,off,value); }
void intel2d_i915_wbinvd(void) { wbinvd(NULL); }
void intel2d_i915_clflush(void *p,unsigned long bytes) { clflush(NULL,p,bytes); }
bool intel2d_i915_live(void) { return !M.lost; }
uint64_t intel2d_i915_now_us(void) { return M.clock/1000u; }
int intel2d_i915_handover(struct intel_handover *h) { return intel_engine_handover(&owner_engine,h); }
int intel2d_i915_takeback(void) { takebacks++;return intel_engine_takeback(&owner_engine,o_now(NULL)+INTEL_WAIT_US); }
int intel2d_i915_release(void) { releases++;return intel_engine_release(&owner_engine); }
void intel2d_i915_quarantine(const char *why) { intel_engine_quarantine(&owner_engine,why); }
void intel2d_i915_revoke(void) { M.lost=true;revocations++; }
int intel2d_i915_display_lease(bool acquire)
{ lent=acquire; if(acquire){ M.win_first=0;M.win_pages=ENTRIES; } return 0; }
int intel2d_i915_firmware_ports(bool release) { CHECK(lent);ports_free=release;return 0; }
uint8_t intel2d_i915_port_read(uint16_t port) { CHECK(lent && !ports_free);return dm_port_read(NULL,port); }
void intel2d_i915_port_write(uint16_t port,uint8_t value) { CHECK(lent && !ports_free);dm_port_write(NULL,port,value); }
#ifndef I915_OWNER_CLIENT_MAPS
/* fx-intelops round 4: a harness whose render client maps GTT pages
 * (I915_OWNER_CLIENT_MAPS, tests/host/mesa_i915_uxa_wgl_owner.c) takes
 * these and the owner's client-map hooks from i915_aperture_host.h. */
/* fx-intelops round 10: the owner's aperture views, mapped and unmapped
 * (read by i915_uxa_owner_test.c, which includes this file). */
static unsigned aperture_maps __attribute__((unused)), aperture_unmaps __attribute__((unused));
const void *intel2d_i915_aperture_map(uint32_t off,uint32_t bytes)
{ const void *v=model_aperture_map(NULL,off,bytes); if (v) aperture_maps++; return v; }
void intel2d_i915_aperture_unmap(const void *p,uint32_t bytes) { aperture_unmaps++; model_aperture_unmap(NULL,p,bytes); }
#endif
int linuxdrm_kernel_init(void)
{
    if (no_revoke) { struct linuxdrm_platform p=PLATFORM;p.unmap=NULL;return linuxdrm_init(&p); }
    model_platform_init();return 0;
}
const struct linuxdrm_platform *linuxdrm_kernel_platform(void) { return &PLATFORM; }
static int owner_map(void *ctx,struct linuxdrm_ciuki_map *m,uint32_t pages,uint32_t prot,
    uint32_t *address,void **cookie)
{
    (void)ctx;(void)prot;CHECK(pages==1 && !client_map);
    client_map=m;installed_frame=linuxdrm_ciuki_map_frame(m,0);CHECK(installed_frame);
    *address=0x20000000;*cookie=m;return 0;
}
static void owner_revoke(void *ctx,void *cookie,uint32_t first,uint32_t count)
{ (void)ctx;CHECK(cookie==client_map && !first && count==1);installed_frame=0;client_revokes++; }
static int owner_unmap(void *ctx,void *cookie)
{ (void)ctx;CHECK(cookie==client_map);linuxdrm_ciuki_map_released(client_map);client_map=NULL;installed_frame=0;return 0; }
#ifndef I915_OWNER_CLIENT_MAPS
void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o)
{
    model_revoke_hook=linuxdrm_ciuki_revoke;
    o->map_client=owner_map;o->revoke_client=owner_revoke;o->unmap_client=owner_unmap;
}
#endif
uint32_t pmm_total_usable(void) { return RAM_PAGES; }
/* fx-intelops round 4: the kernel services of the provider's X server
 * (intel2d/i915_uxa.inc): the heap (counted, balanced at the end of the
 * UXA scenarios), the PIT ticks (hosted ktime_ticks reads g_ticks), the
 * task sleep (the model's clock advances with it) and the log text. */
volatile uint64_t g_ticks;
static unsigned kheap_live;
void *(kmalloc)(size_t size) { void *p=malloc(size ? size : 1); if (p) kheap_live++; return p; }
void kfree(void *p) { if (!p) return; CHECK(kheap_live); kheap_live--; free(p); }
void task_sleep_ms(uint32_t ms) { g_ticks+=ms; delay_us(NULL,ms*1000u); }
int kvsnprintf(char *buf,size_t size,const char *fmt,va_list ap) { return vsnprintf(buf,size,fmt,ap); }
/* The kernel log. The UXA scenarios read it as the server's log: an
 * X_ERROR message ("(EE)", xf86DrvMsg through i915_uxa.inc sv_log) counts
 * (the hardware cursor, the glyph caches and every optional ScreenInit
 * facility report their failure only there), and the provider's own
 * records ("[display] i915 uxa ...") are kept for the scenario's checks. */
static unsigned klog_x_errors __attribute__((unused));   /* read by the UXA scenarios only */
static char klog_last_uxa[256];
void klog(const char *fmt,...)
{
    char line[512];
    va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    if (strstr(line,"(EE)")) { klog_x_errors++; fprintf(stderr,"klog X error: %s\n",line); }
    if (strstr(line,"[display] i915 uxa refused ")) klog_x_errors++;   /* the KMS server touches no register */
    if (!strncmp(line,"[display] i915 uxa ",19) && strncmp(line,"[display] i915 uxa server: ",27))
        snprintf(klog_last_uxa,sizeof(klog_last_uxa),"%s",line);
    if (getenv("I915_PORT_VERBOSE")) fprintf(stderr,"%s\n",line);
}
void render3d_init(struct render3d_service *s,const struct render3d_host *h,uint32_t generation,
    const struct render3d_backend *b,void *device,struct render3d_extent heap)
{ (void)heap; s->host=*h;s->generation=generation;s->backend=b;s->device=device;s->admission=true; }
void render3d_device_lost(struct render3d_service *s) { s->quarantined=true;s->admission=false; }
/* render3d.c is not linked: its close as this fixture's services need it,
 * with no contexts or jobs (render3d.c render3d_close_retained 930-934,
 * render3d_close 972-978 and close_excluded 979-1003). */
bool render3d_close_retained(const struct render3d_service *s,int error)
{
    return s && error==-EIO && s->quarantined && !s->busy && !s->queued &&
        !__atomic_load_n(&s->drm_exclusive,__ATOMIC_SEQ_CST) && !__atomic_load_n(&s->drm_users,__ATOMIC_SEQ_CST);
}
int render3d_close(struct render3d_service *s)
{
    if (!render3d_drm_exclude(s)) return -EBUSY;
    int e=s->drm ? drm_close_excluded(s) : 0;
    if (!e) {
        s->admission=false;
        if (s->busy) e=-EBUSY;
        else {
            if (!s->quarantined && s->backend && s->backend->detach) s->backend->detach(s,s->device);
            e=s->quarantined && !s->hardware_retired ? -EIO : 0;
        }
    }
    render3d_drm_unexclude(s);
    return e;
}
static void *owner_alloc(void *ctx,size_t bytes) { (void)ctx;return calloc(1,bytes); }
static void owner_free(void *ctx,void *p) { (void)ctx;free(p); }
static int owner_ioctl(const struct drm_driver *driver,void *client,uint32_t cmd,void *arg)
{
    struct ciuki_w32_render3d_args a={.resource=cmd};
    struct drm_control_ref r={.record_bytes=sizeof(struct ciuki_drm_ioctl_ref),
        .ioctl={.argument_address=0x10000,.argument_bytes=_IOC_SIZE(cmd)},
        .argument=arg,.argument_bytes=_IOC_SIZE(cmd)};
    return driver->control_ref(client,&a,&r);
}

int main(int argc,char **argv)
{
    bool failed=argc>1 && !strcmp(argv[1],"late-failure");
    const char *scenario=argc>1 ? argv[1] : "main";
    attempt_history=!strcmp(scenario,"attempt-history");
    attempt_storage=!strcmp(scenario,"attempt-storage");
    no_revoke=!strcmp(scenario,"hold-no-revoke");
    bind_publish_failure=!strcmp(scenario,"bind-publish-failure");
    fail_publish=bind_publish_failure;
    model_memory_alloc();
    /* The layer's boot-lifetime allocations (linuxdrm_init) before the
     * model's counters start: these scenarios check the teardown's balance. */
    if (!strncmp(scenario,"native-ddx",10) || !strcmp(scenario,"owner-stop-client") || !strncmp(scenario,"uxa",3))
        model_platform_init();
    bool gpu_gen2=!strcmp(scenario,"gpu-error-gen2") ||
        (!strncmp(scenario,"uxa",3) && strstr(scenario,"-gen2"));
    bool gpu_failure=!strcmp(scenario,"gpu-error-failure");
    model_reset(gpu_gen2 ? 0x3582 : 0x27a2,gpu_gen2 ? 0x3580 : 0x27a0,!gpu_gen2);
    if (!gpu_gen2) M.ifpaddr=IFP_BUS|1u;
    dm_firmware(true,2048); dm_make_rom(true,true);
    dm_make_edid(DM.edid[0],false);DM.has_edid[0]=true;DM.crt_load=true;
    dm_make_edid(DM.edid[1],true);DM.has_edid[1]=true;
    owner_fb=(struct fb_device){.width=1024,.height=768,.pitch=2048,.size=2048u*768,.phys=GMADR_BUS,.mapped=M.scan,
        .bpp=16,.red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5,.mode_id=0x118,
        .present=true,.handle=1,.generation=42};
    owner_io=(struct intel_io){0,o_read,o_write,o_pte,o_set_pte,o_publish3,o_status,o_now,o_relax,o_valid};
    CHECK(!intel_reserve(&owner_engine,&owner_fb,&owner_io,(uint32_t *)(M.window+RAM_PAGES*4096u),
        WINDOW_BUS+RAM_PAGES*4096u,ENTRIES,M.device));
    CHECK(!intel_engine_start(&owner_engine));
    struct pci_func pci={.vendor=0x8086,.device=M.device};
#ifdef I915_OWNER_UXA
    /* The IGD's function, 00:02.0: the DDX's busid. The bind starts the
     * provider's X server, whose lazy BO aliases fault from its first
     * CPU access: the #PF path is installed before it. */
    if (!strncmp(scenario,"uxa",3)) { pci.dev=2; CHECK(!uxa_host_fault_install()); }
#endif
    if (!strcmp(scenario,"owner-stop-client")) {
        /* fx-intelops round 2 addendum (the lead, 2026-12-19 17:20): no KMS
         * provider (no intel_i915_bind): a render client's OPEN loads the
         * module, which holds the engine (handed); the 2D owner's stop of a
         * mode change (driver.c runtime_stop, under the presenter) closes
         * the client and unloads the module inside the caller's section,
         * the engine comes back stopped, and the change proceeds. */
        const struct render3d_backend *backend=render3d_intel_i915_backend();
        uint32_t gen=owner_fb.generation;
        CHECK(!intel_i915_probe(gen) && takebacks==1 && !owner_engine.handed && !linuxdrm_bound());
        CHECK(!intel_i915_owner_stop());                  /* nothing attached, nothing loaded: a no-op */
        struct render3d_service *s=calloc(1,sizeof(*s));CHECK(s);
        struct render3d_host host={.alloc=owner_alloc,.free=owner_free};
        CHECK(!backend->attach(s,&host,gen));
        struct ciuki_w32_render3d_args open={.kind=CIUKI_DRM_OPEN,.token=7,.generation=gen,.format=16,.levels=24,
            .width=64,.height=48,.bytes=sizeof(struct ciuki_drm_info)};
        struct ciuki_drm_info info;
        int e=drm_dispatch(s,90,&open,&info,sizeof(info),&owner_fb,true);
        if (e) fprintf(stderr,"owner-stop-client OPEN: %d\n",e);
        CHECK(!e && drm_client_pid(s)==90 && owner_engine.handed && linuxdrm_bound());
        struct linuxdrm_device *dev=linuxdrm_bound();
        /* A request at work, or another holder of the DRM exclusion (an
         * OPEN, a CLOSE, a teardown): refused transiently, nothing touched. */
        s->drm_users=1;
        presenter_held=true;
        CHECK(intel_i915_owner_stop()==-EBUSY);
        presenter_held=false;
        s->drm_users=0;
        CHECK(drm_client_pid(s)==90 && owner_engine.handed && linuxdrm_bound()==dev && s->admission);
        s->drm_exclusive=true;
        CHECK(intel_i915_owner_stop()==-EBUSY && drm_client_pid(s)==90 && owner_engine.handed);
        s->drm_exclusive=false;
        /* The stop under the presenter: the client's CLOSE, the module's
         * unload, the engine released stopped (no take-back, no restart),
         * the admission closed and the backend detached. */
        unsigned before=takebacks;
        presenter_held=true;
        CHECK(!intel_i915_owner_stop());
        CHECK(!drm_client_pid(s) && !s->admission && !owner_engine.handed && !linuxdrm_bound());
        CHECK(takebacks==before && releases==1);
        /* The rest of runtime_stop: the 2D engine stops and the change goes on. */
        CHECK(!intel_engine_stop(&owner_engine));
        presenter_held=false;
        CHECK(backend->reserve(s->device)==-ENODEV || !linuxdrm_bound());
        free(s);
        CHECK(!M.error && !M.runs_live && M.allocs==M.frees);
        model_memory_free();
        puts("PASS i915 owner stop with a render client (no KMS provider): a request at work or another DRM holder "
             "refuses (-EBUSY, nothing touched); the stop under the presenter closes the client, unloads the module "
             "in the caller's section, releases the engine stopped (no take-back), closes the admission; the 2D stop "
             "and the mode change proceed");
        return 0;
    }
    int bind_error=intel_i915_bind((struct vfs *)(uintptr_t)1,&pci);
    if (bind_publish_failure) {
        CHECK(bind_error==-ENOSPC && publication_failures==1 && revocations && !can_draw && !provider);
        CHECK(intel_i915_bind((struct vfs *)(uintptr_t)1,&pci)==-EIO);
        puts("PASS production i915 KMS owner: initial publication failure returned, failed bind stays contained");return 0;
    }
    CHECK(!bind_error);
    CHECK(provider && lent && can_draw && markers==11 && !takebacks && publishes && changes_seen);
    CHECK(!intel_i915_probe(owner_fb.generation) && linuxdrm_bound() && !takebacks);
    struct linuxdrm_device *dev=linuxdrm_bound();CHECK(dev);
#ifdef I915_OWNER_UXA
    if (!strncmp(scenario,"uxa",3)) return uxa_scenario(scenario,dev,&pci);
#endif
    if (!strncmp(scenario,"native-kernel",13)) {
        struct xddx_services services={0};
        CHECK(!intel_i915_ddx_services(&services,NULL) && services.drm && services.drm_ctx);
        CHECK(intel_i915_ddx_call(NULL,NULL)==-EINVAL);
        if (!strcmp(scenario,"native-kernel-publish-failure")) {
            bind_publish_failure=fail_publish=true;
            CHECK(intel_i915_ddx_call(native_scope_lifecycle,&services)==-ENOSPC);
            CHECK(publication_failures && !can_draw && linuxdrm_bound()==dev);
            puts("PASS persistent i915 native scope: exact publication errno survives containment, callback released, display backing retained");
            return 0;
        }
        CHECK(!intel_i915_ddx_call(native_scope_lifecycle,&services) && can_draw && !guard);
        CHECK(!intel_i915_shutdown() && !provider && !lent && !linuxdrm_bound());
        CHECK(intel_i915_ddx_call(native_scope_lifecycle,&services)==-ENODEV);
        model_memory_free();
        puts("PASS persistent i915 owner: default native kernel mapper and guarded callback, master/lastclose console publication, checked shutdown");
        return 0;
    }
    if (!strncmp(scenario,"native-ddx",10)) {
        struct xddx_services services={0}, before={0};
        const struct linuxdrm_file_mapper incomplete={0};
        CHECK(intel_i915_ddx_services(&services,&incomplete)==-EINVAL && !memcmp(&services,&before,sizeof(services)));
        CHECK(!intel_i915_ddx_services(&services,&NATIVE_MAPPER));
        CHECK(services.drm && services.drm_ctx);
        CHECK(intel_i915_ddx_services(&services,&NATIVE_MAPPER)==-EBUSY);
        void *file=NULL;
        CHECK(!services.drm->open(services.drm_ctx,"i915",NULL,&file) && file);
        CHECK(!can_draw && !guard);
        if (strcmp(scenario,"native-ddx")) {
            bind_publish_failure=fail_publish=true;
            bool closing=!strcmp(scenario,"native-ddx-close-failure");
            int error=closing ? services.drm->close(services.drm_ctx,file) :
                services.drm->ioctl(services.drm_ctx,file,DRM_IOCTL_DROP_MASTER,NULL,0);
            CHECK(error==-ENOSPC && publication_failures && revocations && !can_draw);
            CHECK(intel_i915_shutdown()==-EBUSY && provider && lent);
            if (closing) {
                CHECK(!services.drm->close(services.drm_ctx,file));
                CHECK(services.drm->close(services.drm_ctx,file)==-EBADF);
            }
            puts("PASS production i915 native DDX owner: publication error reaches drop/close, consumed close token retries without double release, failed display retained");
            return 0;
        }
        CHECK(intel_i915_shutdown()==-EBUSY && provider && lent);
        struct drm_i915_gem_create bo={.size=4096};
        CHECK(!services.drm->ioctl(services.drm_ctx,file,DRM_IOCTL_I915_GEM_CREATE,&bo,sizeof(bo)));
        struct drm_i915_gem_mmap request={.handle=bo.handle,.size=4096};
        struct xddx_drm_ioctl_map alias={0};
        CHECK(!services.drm->ioctl_mapped(services.drm_ctx,file,DRM_IOCTL_I915_GEM_MMAP,
                                        &request,sizeof(request),&alias));
        CHECK(alias.address && alias.lease && alias.bytes==4096);
        CHECK(!native_fault_alias(native_alias_at((unsigned long)alias.address),LINUXDRM_CACHING_CACHED));
        ((uint8_t*)alias.address)[4095]=0x6a;
        CHECK(services.drm->close(services.drm_ctx,file)==-EBUSY);
        CHECK(!services.drm->ioctl(services.drm_ctx,file,DRM_IOCTL_DROP_MASTER,NULL,0));
        CHECK(can_draw); /* The same retained console is published again. */
        CHECK(!services.drm->ioctl(services.drm_ctx,file,DRM_IOCTL_SET_MASTER,NULL,0));
        CHECK(!can_draw);
        native_release_error=-EBUSY;
        CHECK(services.drm->unmap(services.drm_ctx,alias.lease)==-EBUSY);
        CHECK(intel_i915_shutdown()==-EBUSY && provider && lent);
        native_release_error=0;
        CHECK(!services.drm->unmap(services.drm_ctx,alias.lease));
        struct drm_gem_close close={.handle=bo.handle};
        CHECK(!services.drm->ioctl(services.drm_ctx,file,DRM_IOCTL_GEM_CLOSE,&close,sizeof(close)));
        CHECK(!services.drm->close(services.drm_ctx,file) && can_draw);
        struct linuxdrm_file *render=NULL;
        CHECK(!linuxdrm_open(dev,88,1,&render));
        CHECK(intel_i915_shutdown()==-EBUSY && provider && lent);
        CHECK(!services.drm->open(services.drm_ctx,"i915",NULL,&file));
        CHECK(!services.drm->close(services.drm_ctx,file));
        CHECK(!linuxdrm_close(render));
        CHECK(!intel_i915_shutdown() && !provider && !lent);
        CHECK(services.drm->open(services.drm_ctx,"i915",NULL,&file)==-ENODEV);
        if (M.error || M.runs_live || M.allocs!=M.frees) { fprintf(stderr,"native owner cleanup: error=%s runs=%u allocs=%u frees=%u\n",M.error?M.error:"-",M.runs_live,M.allocs,M.frees); model_dump_live(); }
        CHECK(!M.error && !M.runs_live && M.allocs==M.frees);
        model_memory_free();
        puts("PASS production i915 native DDX owner: one persistent device, generation/master exclusion, CPU-file alias, drop/set console publication, failed release and shutdown retention, complete teardown");
        return 0;
    }
    if (gpu_gen2 || gpu_failure || !strcmp(scenario,"gpu-error-gen3")) {
        struct fb_device before=owner_fb;
        struct linuxdrm_file *render=NULL;
        CHECK(bound_port && !linuxdrm_open(dev,79,1,&render));
        uint32_t target=bo_create(render,4096),batch=bo_create(render,4096);
        M.hang=true; M.reset_clobber=true; M.reset_stuck=gpu_failure;
        CHECK(!exec_blit(render,target,batch,0x11223344,M.gen3));
        bool recovered=!gpu_gen2 && !gpu_failure;
        CHECK(i915_port_gpu_error(bound_port)==(recovered ? 0 : -EIO));
        CHECK(gpu_faults==1 && !revocations && can_draw && !guard && lent && provider);
        CHECK(owner_fb.mapped==before.mapped && owner_fb.width==before.width && owner_fb.height==before.height &&
              owner_fb.pitch==before.pitch && owner_fb.bpp==before.bpp && owner_fb.generation==before.generation);
        ((uint32_t *)owner_fb.mapped)[0]=0x12345678;
        CHECK(rd32(owner_fb.phys-GMADR_BUS)==0x12345678);
        struct i915_port_stats stats;
        i915_port_stats(bound_port,&stats);
        CHECK(stats.render_wedged==!recovered && !stats.quarantined && !stats.fault);
        if (recovered) {
            CHECK(!exec_blit(render,target,batch,0x55667788,true) && !bo_wait(render,target,100000000));
        } else {
            CHECK(exec_blit(render,target,batch,0x55667788,M.gen3)==-EIO && can_draw && !revocations);
            CHECK(intel_i915_shutdown()==-EBUSY && linuxdrm_bound()==dev && can_draw);
            M.hang=false; M.reset_stuck=false;
        }
        bo_close(render,target); bo_close(render,batch); CHECK(!linuxdrm_close(render));
        CHECK(!i915_port_poll(bound_port));
        if (gpu_failure) {
            /* Pinned Linux leaves display IRQs disabled on reset failure.
             * Even with the modeled writer now retired, its incomplete
             * display commits cannot authorize module/backing release. */
            unsigned runs=M.runs_live;
            CHECK(intel_i915_shutdown()==-EBUSY && linuxdrm_bound()==dev && M.runs_live==runs);
            CHECK(provider && lent && !revocations && gpu_faults==1);
            puts("PASS production i915 failed reset: native diagnostic and retained CPU console; module and backing retained after engine retirement while display interrupts remain disabled");
            return 0;
        }
        if (gpu_gen2) {
            CHECK(!provider->firmware_begin() && !can_draw && ports_free);
            dos_session(&display_gen2[2]);
            CHECK(!provider->firmware_end(true) && can_draw && !ports_free);
            CHECK(!linuxdrm_open(dev,79,1,&render));
            target=bo_create(render,4096); batch=bo_create(render,4096);
            CHECK(exec_blit(render,target,batch,0x99887766,false)==-EIO && can_draw);
            bo_close(render,target); bo_close(render,batch); CHECK(!linuxdrm_close(render));
            CHECK(gpu_faults==1 && !revocations);
        }
        CHECK(!provider->blank(true) && !provider->blank(false) && can_draw);
        CHECK(!intel_i915_shutdown() && !provider && !lent && !linuxdrm_bound());
        CHECK(gpu_faults==1 && !revocations);
        model_memory_free();
        printf("PASS production i915 GPU error: %s, native diagnostic, same framebuffer/mode/generation, CPU drawing and DPMS, idle-gated teardown\n",
               recovered ? "upstream reset restores rendering" : "upstream wedges rendering without losing the display");
        return 0;
    }
    struct ciuki_display_info info={0};CHECK(!provider->query(&info) && info.mode_count);
    uint16_t grow=0,small=0;
    for(unsigned i=0;i<info.mode_count;i++) {
        const struct ciuki_display_mode *m=&info.modes[i];
        if(m->width==1280 && m->height==1024 && m->bpp==32) grow=m->id;
        if(m->width==800 && m->height==600 && m->bpp==32) small=m->id;
    }
    CHECK(grow && small);
    struct linuxdrm_file *master=NULL;
    CHECK(!linuxdrm_open(dev,77,0,&master)); CHECK(!can_draw);
    CHECK(provider->firmware_begin()==-EBUSY && !linuxdrm_device_held(dev));
    CHECK(provider->set(grow,0)==-EBUSY);
    CHECK(!linuxdrm_close(master) && can_draw);
    fail_publish=!strcmp(scenario,"mode-publish-failure");
    fail_retire=!strcmp(scenario,"mode-retire-failure");
    if (fail_publish || fail_retire) {
        CHECK(provider->set(grow,0)==-ENOSPC && publication_failures==1 && revocations && !can_draw);
        CHECK(intel_i915_bind((struct vfs *)(uintptr_t)1,&pci)==-EIO);
        puts("PASS production i915 KMS owner: committed mode publication/retirement failure returned, device contained");
        return 0;
    }
    CHECK(!provider->set(grow,0) && owner_fb.bpp==32 && owner_fb.generation!=42 && !takebacks);
    CHECK(!provider->set(small,0) && owner_fb.width==800 && can_draw && intel2d_i915_live());
    uint16_t stable=small;CHECK(!provider->query(&info));
    CHECK(!provider->set(stable,0));
    const struct render3d_backend *backend=render3d_intel_i915_backend();
    for (unsigned round=0;round<3;round++) {
        struct render3d_service *service=calloc(1,sizeof(*service));CHECK(service);
        struct render3d_host host={.alloc=owner_alloc,.free=owner_free};
        CHECK(!backend->attach(service,&host,owner_fb.generation));
        CHECK(!backend->reserve(service->device));
        struct ciuki_w32_render3d_args request={.kind=CIUKI_DRM_OPEN,.format=32,.levels=24,.width=64,.height=48};
        struct ciuki_drm_info layout;
        void *client=NULL;
        CHECK(!backend->drm->open(service,&request,&layout,&client) && client && can_draw);
        CHECK(!backend->drm->close(client));
        backend->unreserve(service->device);
        backend->detach(service,service->device);
        free(service);
        CHECK(linuxdrm_bound()==dev && can_draw && !takebacks);
    }
    CHECK(!provider->blank(true) && !provider->blank(false));
    bool failed_return=!strcmp(scenario,"firmware-publish-failure") || !strcmp(scenario,"firmware-retire-failure");
    if (failed_return) CHECK(!provider->set(grow,0));
    /* Keep a real adapter GTT mapping installed across firmware ownership. */
    struct render3d_service *mapped_service=calloc(1,sizeof(*mapped_service));CHECK(mapped_service);
    struct render3d_host mapped_host={.alloc=owner_alloc,.free=owner_free};
    CHECK(!backend->attach(mapped_service,&mapped_host,owner_fb.generation));
    CHECK(!backend->reserve(mapped_service->device));
    struct ciuki_w32_render3d_args request={.kind=CIUKI_DRM_OPEN,.format=32,.levels=24,.width=64,.height=48};
    struct ciuki_drm_info layout;void *client=NULL;
    const struct drm_driver *driver=backend->drm;
    CHECK(!driver->open(mapped_service,&request,&layout,&client));
    struct drm_i915_gem_create obj={.size=4096};
    CHECK(!owner_ioctl(driver,client,DRM_IOCTL_I915_GEM_CREATE,&obj));
    struct drm_i915_gem_mmap_gtt offset={.handle=obj.handle};
    CHECK(!owner_ioctl(driver,client,DRM_IOCTL_I915_GEM_MMAP_GTT,&offset));
    struct ciuki_drm_map map={.offset=offset.offset,.bytes=4096,.prot=PROT_READ|PROT_WRITE};
    CHECK(!owner_ioctl(driver,client,CIUKI_DRM_IOCTL_MAP,&map) && installed_frame);
    if (no_revoke) {
        CHECK(linuxdrm_device_hold(dev)==-EOPNOTSUPP && !linuxdrm_device_held(dev) && installed_frame);
        CHECK(!owner_unmap(NULL,client_map) && !driver->close(client));
        backend->unreserve(mapped_service->device);backend->detach(mapped_service,mapped_service->device);free(mapped_service);
        CHECK(!intel_i915_shutdown());model_memory_free();
        puts("PASS production i915 KMS owner: missing PTE revocation hook refuses hold reversibly");return 0;
    }
    if (!strcmp(scenario,"hold-cached-frame") || !strcmp(scenario,"hold-cached-fault")) {
        /* Bypass the adapter revoke hook deliberately: a cached accessor
         * must consult the layer even if its old frame has not been cleared. */
        model_revoke_hook=NULL;
        CHECK(!linuxdrm_device_hold(dev));
        uint32_t frame=~0u;
        if (!strcmp(scenario,"hold-cached-frame")) CHECK(!linuxdrm_ciuki_map_frame(client_map,0));
        else CHECK(linuxdrm_ciuki_fault(client_map,0,&frame)==-EBUSY && !frame);
        CHECK(!linuxdrm_device_release(dev));model_revoke_hook=linuxdrm_ciuki_revoke;
    }
    unsigned revoked=client_revokes;
    fail_withdraw=!strcmp(scenario,"firmware-withdraw-failure");
    if (fail_withdraw) {
        CHECK(provider->firmware_begin()==-ENOSPC && publication_failures==1 && revocations && !can_draw);
        puts("PASS production i915 KMS owner: firmware withdrawal failure returned and contained");return 0;
    }
    CHECK(!provider->firmware_begin() && ports_free && firmware_ready && !can_draw && linuxdrm_device_held(dev));
    uint32_t frame=~0u;
    if (!failed_return) {
        CHECK(client_revokes>revoked && !installed_frame);
        CHECK(!linuxdrm_ciuki_map_frame(client_map,0));
        CHECK(linuxdrm_ciuki_fault(client_map,0,&frame)==-EBUSY && !frame);
    }
    CHECK(driver->close(client)==-EBUSY && client_map);
    dos_session(&display_gen3[3]);
    fail_publish=!strcmp(scenario,"firmware-publish-failure");
    fail_retire=!strcmp(scenario,"firmware-retire-failure");
    if(failed) late_failure=true; else if(!failed_return) M.pgtbl_stuck=true;
    int e=provider->firmware_end(true);
    if(failed_return) {
        CHECK(e==-ENOSPC && publication_failures==1 && revocations && !bios_retries && !can_draw);
        CHECK(intel_i915_bind((struct vfs *)(uintptr_t)1,&pci)==-EIO);
        puts("PASS production i915 KMS owner: resumed module publication/retirement failure returned and contained without firmware retry");
        return 0;
    }
    if(failed) {
        CHECK(e==-EIO && revocations && !bios_retries && !can_draw && M.lost);
        unsigned writes=M.pte_writes;
        provider->poll();CHECK(M.pte_writes==writes && !can_draw);
        puts("PASS production i915 KMS owner: late module restore failure revokes and contains before firmware takeover, no retry, resources retained");
        return 0;
    }
    CHECK(!e && !ports_free && can_draw && !firmware_ready && !linuxdrm_device_held(dev) && bios_retries==1);
    CHECK(!linuxdrm_ciuki_fault(client_map,0,&frame) && frame && linuxdrm_ciuki_map_frame(client_map,0)==frame);
    CHECK(!owner_unmap(NULL,client_map));
    CHECK(!driver->close(client));
    backend->unreserve(mapped_service->device);backend->detach(mapped_service,mapped_service->device);free(mapped_service);
    CHECK(!provider->firmware_begin());
    /* Entry abort: the broker released its claims without running a guest. */
    CHECK(!provider->firmware_end(true) && can_draw);
    service_busy=true;CHECK(intel_i915_shutdown()==-EBUSY && linuxdrm_bound()==dev);
    service_busy=false;
    CHECK(!intel_i915_shutdown() && !provider && !lent && !linuxdrm_bound() && !takebacks);
    model_memory_free();
    puts("PASS production i915 KMS owner: one bind/ASD marker, provider and scaled panel modes, stable IDs, master exclusion/lastclose publication, growth then shrink without intel2d restart, DPMS, DOS VGA authority and early retry, abort return, clean stop reservation refusal");
    return 0;
}
