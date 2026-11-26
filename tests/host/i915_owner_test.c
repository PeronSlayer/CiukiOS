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
const struct render3d_backend *render3d_intel_i915_backend(void);

static struct intel_engine owner_engine;
static struct fb_device owner_fb;
static const struct display_kms_provider *provider;
static bool lent,ports_free,guard,can_draw=true,firmware_ready,service_busy,late_failure;
static unsigned publishes,changes_seen,takebacks,markers,bios_retries,revocations;
const struct fb_device *fbdev_get(void) { return &owner_fb; }
int fbdev_accel_exclusive(const struct fb_device *fb,int (*fn)(void *),void *ctx)
{ CHECK(fb==&owner_fb); return fn(ctx); }
int fbdev_render3d_enter(uint32_t generation) { return generation==owner_fb.generation ? 0 : -EBUSY; }
void fbdev_render3d_leave(void) { }
int fbdev_kms_begin(void) { CHECK(!guard); guard=true; can_draw=false; return 0; }
int fbdev_kms_publish(const struct fb_device *fb)
{
    CHECK(guard && fb->mapped && fb->phys>=GMADR_BUS);
    gen_t gen=owner_fb.generation;
    if (!owner_fb.present || fb->mapped!=owner_fb.mapped || fb->width!=owner_fb.width || fb->height!=owner_fb.height ||
        fb->bpp!=owner_fb.bpp || fb->pitch!=owner_fb.pitch) gen++;
    owner_fb=*fb; owner_fb.generation=gen; owner_fb.handle=1; owner_fb.present=true;
    publishes++;
    return 0;
}
int fbdev_kms_withdraw(void) { CHECK(guard); owner_fb.present=false; return 0; }
void fbdev_kms_end(bool drawable,bool firmware)
{ if (!guard) return; guard=false; can_draw=drawable; firmware_ready=firmware; }
int display_kms_register(const struct display_kms_provider *p) { CHECK(!provider); provider=p;return 0; }
void display_kms_unregister(const struct display_kms_provider *p) { CHECK(provider==p);provider=NULL; }
void display_kms_changed(void) { changes_seen++; }
int w32_render3d_locked(int (*fn)(void *),void *arg) { CHECK(!service_busy);return fn(arg); }
int w32_render3d_try_locked(int (*fn)(void *),void *arg) { return service_busy ? -EBUSY : fn(arg); }
int display_attempt_session(struct vfs *v,const char *key,const struct pci_func *p,bool clear,bool *previous)
{ (void)v;(void)p; CHECK(!strcmp(key,"kms-i915")); if(previous)*previous=false; markers+=clear ? 10u : 1u;return 0; }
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
void intel2d_i915_quarantine(const char *why) { intel_engine_quarantine(&owner_engine,why); }
void intel2d_i915_revoke(void) { M.lost=true;revocations++; }
int intel2d_i915_display_lease(bool acquire)
{ lent=acquire; if(acquire){ M.win_first=0;M.win_pages=ENTRIES; } return 0; }
int intel2d_i915_firmware_ports(bool release) { CHECK(lent);ports_free=release;return 0; }
uint8_t intel2d_i915_port_read(uint16_t port) { CHECK(lent && !ports_free);return dm_port_read(NULL,port); }
void intel2d_i915_port_write(uint16_t port,uint8_t value) { CHECK(lent && !ports_free);dm_port_write(NULL,port,value); }
const void *intel2d_i915_aperture_map(uint32_t off,uint32_t bytes) { return model_aperture_map(NULL,off,bytes); }
void intel2d_i915_aperture_unmap(const void *p,uint32_t bytes) { model_aperture_unmap(NULL,p,bytes); }
int linuxdrm_kernel_init(void) { model_platform_init();return 0; }
void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o) { (void)o; }
uint32_t pmm_total_usable(void) { return RAM_PAGES; }
void klog(const char *fmt,...)
{ if(getenv("I915_PORT_VERBOSE")){ va_list ap;va_start(ap,fmt);vfprintf(stderr,fmt,ap);fputc('\n',stderr);va_end(ap); } }
void render3d_init(struct render3d_service *s,const struct render3d_host *h,uint32_t generation,
    const struct render3d_backend *b,void *device,struct render3d_extent heap)
{ (void)heap; s->host=*h;s->generation=generation;s->backend=b;s->device=device;s->admission=true; }
void render3d_device_lost(struct render3d_service *s) { s->quarantined=true;s->admission=false; }
static void *owner_alloc(void *ctx,size_t bytes) { (void)ctx;return calloc(1,bytes); }
static void owner_free(void *ctx,void *p) { (void)ctx;free(p); }

int main(int argc,char **argv)
{
    bool failed=argc>1 && !strcmp(argv[1],"late-failure");
    M.window=aligned_alloc(4096,(RAM_PAGES+OWNER_PAGES)*4096u);
    M.scan=aligned_alloc(4096,SCAN_BYTES);
    model_reset(0x27a2,0x27a0,true); M.ifpaddr=IFP_BUS|1u;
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
    CHECK(!intel_i915_bind((struct vfs *)(uintptr_t)1,&pci));
    CHECK(provider && lent && can_draw && markers==11 && !takebacks && publishes && changes_seen);
    struct linuxdrm_device *dev=linuxdrm_bound();CHECK(dev);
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
    CHECK(!provider->firmware_begin() && ports_free && firmware_ready && !can_draw && linuxdrm_device_held(dev));
    dos_session(&display_gen3[3]);
    if(failed) late_failure=true; else M.pgtbl_stuck=true;
    int e=provider->firmware_end(true);
    if(failed) {
        CHECK(e==-EIO && revocations && !bios_retries && !can_draw && M.lost);
        unsigned writes=M.pte_writes;
        provider->poll();CHECK(M.pte_writes==writes && !can_draw);
        puts("PASS production i915 KMS owner: late module restore failure revokes and contains before firmware takeover, no retry, resources retained");
        return 0;
    }
    CHECK(!e && !ports_free && can_draw && !firmware_ready && !linuxdrm_device_held(dev) && bios_retries==1);
    CHECK(!provider->firmware_begin());
    /* Entry abort: the broker released its claims without running a guest. */
    CHECK(!provider->firmware_end(true) && can_draw);
    service_busy=true;CHECK(intel_i915_shutdown()==-EBUSY && linuxdrm_bound()==dev);
    service_busy=false;
    CHECK(!intel_i915_shutdown() && !provider && !lent && !linuxdrm_bound() && !takebacks);
    free(M.window);free(M.scan);
    puts("PASS production i915 KMS owner: one bind/ASD marker, provider and scaled panel modes, stable IDs, master exclusion/lastclose publication, growth then shrink without intel2d restart, DPMS, DOS VGA authority and early retry, abort return, clean stop reservation refusal");
    return 0;
}
