/* SPDX-License-Identifier: MIT
 * mesalock: serialisation of the Mach64 GUI engine and its 2D context
 * between the 2D owner (the X.Org DDX, whose requests the fbdev presenter
 * serialises) and the Mesa mach64 DRM operations (mach64/mesa_owner.c over
 * mesa_platform.c), which the display worker issues without the presenter.
 * The real platform, client and dispatcher run against one host chip; the
 * drm.git mach64 module is replaced by a model that streams its pseudo-DMA
 * register writes, idles and restores through the client's host callbacks
 * exactly where the port does (mesa/port.c: INIT_DMA, one ioctl, DMA idle,
 * owner restore). fbdev_render3d_enter/leave/yield are the presenter mutex as
 * in drivers/fbdev.c.
 *
 * Every register access and heap copy must come from the thread holding the
 * presenter; a desktop 2D request must find the 2D registers it wrote
 * unchanged until it ends. Scenarios: concurrent (one desktop 2D producer and
 * two Mesa submitters), refused (a refused section touches nothing and costs
 * no quarantine), fault (a module timeout inside a section quarantines and
 * releases the presenter). No guest, no image.
 *
 * fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.4): bus-master
 * DMA. With the owner's DMA ops the module model runs as a bus-master
 * instance (its ring and buffers from the platform's pinned DMA memory, PCI
 * bus mastering on, requests returning while the run continues): the
 * platform parks the claim between requests, the model's fbdev refuses the
 * desktop's 2D while a claim is held (parked or not), the next request
 * resumes it, the display worker's poll (its own thread, under the service
 * reservation) releases it after the hold or at once for a pending mode
 * change, and every release ends the run with the module's idle and the 2D
 * context restored inside a section. Scenario busmaster. */
#undef NDEBUG
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef CLOCKS_PER_SEC
#include <ciuki/kernel.h>
#define CIUKI_CPU_H
/* fx-legacydrm round 6: the platform's pinned DMA memory and PCI command
 * register over a modelled physical RAM. */
_Alignas(65536) static unsigned char physical_ram[1024u*1024u];
#define V2P(p) ((uint32_t)((unsigned char *)(p)-physical_ram)+0x100000u)
#define P2V(p) ((void *)(physical_ram+((p)-0x100000u)))
static uint16_t pci_command=2;
void klog(const char *fmt,...) { (void)fmt; }
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t flags) { (void)flags; }
static void outl(uint16_t port,uint32_t value) { (void)port;(void)value; }
static uint16_t cpu_inw(uint16_t port) { (void)port;return pci_command; }
static void cpu_outw(uint16_t port,uint16_t value) { (void)port;pci_command=value; }
#include "src/kernel/drivers/video/mach64/mesa_platform.c"

#define GEN 7u
#define ITERATIONS 200u
#define VRAM (8u*1024u*1024u)
#define DST_OFF_PITCH 0x100u /* 2D context registers the 3D stream also programs */
#define DP_SRC 0x2d8u
static struct m64_engine engine_model;
static struct pci_func pci_model={.device=0x4c4d};
static struct resource resource_model;
static uint8_t *vram;
static uint32_t registers_model[0x1000/4];
static _Thread_local int me;
static _Atomic int holder,section_owner;
static atomic_uint unlocked,overlaps,accesses,sections_entered;
static pthread_mutex_t presenter=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t chip=PTHREAD_MUTEX_INITIALIZER;
static int refuse,stuck;
/* fx-legacydrm round 6: fbdev's 3D claim (accel_inflight) and its park, the
 * service reservation, pinned pages, a pending mode change. */
static int claim_held,claim_parked,bus_master_mode,change_model;
static atomic_uint refused_2d,resumes,parks,released_runs,bm_requests,coalesced_runs;
static pthread_mutex_t reservation=PTHREAD_MUTEX_INITIALIZER;
static unsigned next_pfn,held_pins;

static void access_check(void) { accesses++; if(holder!=me)unlocked++; }
static uint32_t read_model(void *ctx,unsigned reg) {
    (void)ctx;access_check();
    pthread_mutex_lock(&chip);uint32_t v=registers_model[(reg&0xfff)/4];pthread_mutex_unlock(&chip);return v;
}
static void write_model(void *ctx,unsigned reg,uint32_t value) {
    (void)ctx;access_check();
    pthread_mutex_lock(&chip);registers_model[(reg&0xfff)/4]=value;pthread_mutex_unlock(&chip);
    sched_yield();
}
static atomic_ullong clock_model;
static uint64_t now_model(void *ctx) { (void)ctx;return ++clock_model; }
static void drain_model(void *ctx) { (void)ctx; }
/* engine.c / the DDX, as the platform calls them */
static int sync_model(void *ctx) { assert(ctx==&engine_model);(void)read_model(NULL,0x800u+0x738u);return 0; }
int m64_dri_restore(struct m64_engine *s,uint32_t bus_cntl) {
    (void)bus_cntl;assert(s==&engine_model);
    write_model(NULL,0x800u+DST_OFF_PITCH,0x2d2d0000u); /* the DDX re-emits its cached 2D context */
    write_model(NULL,0x800u+DP_SRC,0x2d2d0001u);
    s->cpu_safe=true;return 0;
}
/* fx-gpuhist round 24: mesa_platform.c's window present links the per-box copy; not exercised by this lock model. */
int m64_present_rects(struct m64_engine *s,uint32_t offset,uint32_t pitch,const uint32_t (*rect)[6],unsigned count) {
    (void)s;(void)offset;(void)pitch;(void)rect;(void)count;return -95;
}
int m64_present_offscreen(struct m64_engine *s,uint32_t offset,uint32_t pitch,uint32_t width,uint32_t height) {
    (void)pitch;(void)width;(void)height;assert(s==&engine_model);
    write_model(NULL,0x800u+DST_OFF_PITCH,offset);
    return m64_dri_restore(s,0);
}
void m64_quarantine(struct m64_engine *s,const char *reason) {
    assert(reason);s->active=false;s->quarantined=true;s->cpu_safe=false;
    write_model(NULL,0x800u+0x418u,0); /* the cursor hide */
}
struct m64_engine *mach64_mesa_display(uint32_t generation) { return generation==GEN && engine_model.active ? &engine_model : NULL; }
const struct pci_func *display_driver_owner(void) { return &pci_model; }
/* A 2D resident allocation may cover the cached Mesa plan until prepare.
 * Every registry claim must occur inside the prepared mode pin. */
static bool preparation_model,refuse_preparation,refuse_heap_claim;
static unsigned preparations,prepared_returns;
int fbdev_render3d_prepare(uint32_t generation) {
    assert(generation==GEN && !preparation_model && !claim_held);
    if(refuse_preparation)return -EBUSY;
    preparation_model=true;preparations++;return 0;
}
void fbdev_render3d_prepared(void) {
    assert(preparation_model);preparation_model=false;prepared_returns++;
}
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *owner,bool share) {
    assert(preparation_model);
    if(refuse_heap_claim)return -EBUSY;
    assert(type==RES_MMIO && !share && strstr(owner,"mesa") && resource_model.state==RS_RELEASED);
    resource_model=(struct resource){.start=first,.end=end,.generation=11,.state=RS_CLAIMED};return 1;
}
const struct resource *registry_get(unsigned handle) { assert(handle==1);return &resource_model; }
int registry_activate(int h,gen_t gen) { assert(h==1 && gen==11);resource_model.state=RS_ACTIVE;return 0; }
int registry_quiesce(int h,gen_t gen,registry_idle_proof_fn proof) {
    assert(h==1 && gen==11);if(!proof(h,gen))return -EIO;resource_model.state=RS_QUIESCING;return 0;
}
int registry_release(int h,gen_t gen) { assert(h==1 && gen==11);resource_model.state=RS_RELEASED;return 0; }
static unsigned window_reserves,window_releases;
void *vmm_reserve_mmio(uint32_t bytes) { (void)bytes;window_reserves++;return vram; }
/* fx-kmod K2 (KM10.5): the family module's exit gives the platform window back (*_mesa_module_release). */
void vmm_release_mmio(void *window,uint32_t bytes) { assert(window==vram && bytes);window_releases++; }
void *vmm_replace_mmio(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes) {
    (void)capacity;(void)bytes;return (uint8_t *)window+(phys-engine_model.fb.phys);
}
void vmm_revoke_mmio(void *mapping,uint32_t bytes) { (void)mapping;(void)bytes; }
void render3d_device_lost(struct render3d_service *s) { s->admission=false; }
void render3d_init(struct render3d_service *s,const struct render3d_host *h,uint32_t gen,const struct render3d_backend *b,void *d,struct render3d_extent heap) {
    memset(s,0,sizeof(*s));s->host=*h;s->generation=gen;s->backend=b;s->device=d;
    s->heap_first=heap.first;s->heap_end=heap.first+heap.bytes;s->admission=true;
}
/* drivers/fbdev.c: the presenter mutex; refused sections return before it. */
int fbdev_render3d_enter(uint32_t generation) {
    if(refuse || generation!=engine_model.fb.generation)return -EBUSY;
    pthread_mutex_lock(&presenter);
    if(claim_held){pthread_mutex_unlock(&presenter);return -EBUSY;}
    claim_held=1;holder=me;sections_entered++;return 0;
}
void fbdev_render3d_leave(void) { assert(holder==me && claim_held);claim_held=0;holder=0;pthread_mutex_unlock(&presenter); }
void fbdev_render3d_yield(void) {
    assert(holder==me);holder=0;pthread_mutex_unlock(&presenter);sched_yield();
    pthread_mutex_lock(&presenter);holder=me;
}
int fbdev_render3d_sleep(void) {
    assert(holder==me && claim_held);holder=0;pthread_mutex_unlock(&presenter);sched_yield();
    pthread_mutex_lock(&presenter);holder=me;return 0;
}
bool fbdev_render3d_interrupted(void) { return false; }
/* fx-legacydrm round 6 (L.8.1): a held claim (parked or not) refuses a new
 * one; park keeps it and frees the presenter; resume takes it back. */
void fbdev_render3d_park_screen(bool clear) { assert(holder==me && claim_held && clear); }
void fbdev_render3d_park(void) { assert(holder==me && claim_held);claim_parked=1;parks++;holder=0;pthread_mutex_unlock(&presenter); }
int fbdev_render3d_resume(uint32_t generation) {
    pthread_mutex_lock(&presenter);
    if(!claim_parked || generation!=engine_model.fb.generation){pthread_mutex_unlock(&presenter);return -EIO;}
    claim_parked=0;holder=me;sections_entered++;resumes++;return 0;
}
bool fbdev_change_pending(void) { return change_model; }
uint32_t pmm_alloc_contig(uint32_t pages) {
    if(next_pfn+pages>sizeof(physical_ram)/4096u)return 0;
    unsigned first=next_pfn;next_pfn+=pages;return 0x100000+first*4096;
}
void pmm_free(uint32_t phys) { (void)phys; }
void pmm_free_owned(uint32_t phys,enum mm_owner owner) { (void)phys;(void)owner; }
uint32_t vmm_kernel_pte(uint32_t va) { return (va-(uint32_t)(uintptr_t)physical_ram+0x100000u)|PTE_P|PTE_W; }
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags) { (void)phys;(void)bytes;(void)flags;return true; }
int mm_pin(struct mm_pin *p) { assert(p->direction==MM_PIN_TO_DEVICE);p->ticket=++held_pins;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { (void)generation;assert(p->ticket);p->ticket=0;held_pins--;return 0; }
/* ---- the drm.git mach64 module (mesa/port.c), modelled through its host ---- */
struct mach64_mesa {
    struct mach64_mesa_host h; struct mach64_mesa_config c; struct mach64_mesa_stats st;
    /* fx-legacydrm round 6: a bus-master instance's ring and buffers in the
     * platform's DMA memory and whether its run continues after a request. */
    void *ring,*buffers; uint32_t ring_bus,buffers_bus; int bm,running;
};
uint32_t mach64_mesa_resident_bytes(void) { return 4096; }
/* fx-legacydrm: the device's interrupt instance and the DRI1 kernel slot.
 * No proven route here (dri1_kernel_claim -ENODEV): the irq-free path; the
 * instance is created and removed around every client. */
static unsigned irq_instances;
struct mach64_mesa *mach64_mesa_irq_create(const struct mach64_mesa_host *h) {
    struct mach64_mesa *m=h->alloc(h->ctx,sizeof(*m));if(m)irq_instances++;return m;
}
void mach64_mesa_irq_destroy(struct mach64_mesa *m) { assert(irq_instances);irq_instances--;platform.service->host.free(platform.service->host.ctx,m); }
int mach64_mesa_irq_init(struct mach64_mesa *m,struct dri1_device *v,const struct dri1_platform *p,unsigned s) { (void)m;(void)v;(void)p;(void)s;return -22; }
int mach64_mesa_irq_install(struct mach64_mesa *m,unsigned irq) { (void)m;(void)irq;return -22; }
int mach64_mesa_irq_uninstall(struct mach64_mesa *m) { (void)m;return 0; }
int mach64_mesa_irq_wait_vblank(struct mach64_mesa *m,struct dri1_wait_vblank *w) { (void)m;(void)w;return -95; }
void mach64_mesa_set_irq(struct mach64_mesa *m,unsigned line) { (void)m;assert(!line); }
const struct dri1_platform dri1_kernel_platform;
int dri1_kernel_claim(unsigned slot,const struct pci_func *p,const char *owner) { (void)slot;(void)p;(void)owner;return -19; }
int dri1_kernel_bind(unsigned slot,struct dri1_device *d) { (void)slot;(void)d;return 0; }
int dri1_kernel_release(unsigned slot) { (void)slot;return 0; }
int mach64_mesa_config_valid(const struct mach64_mesa_config *c) { return c && c->texture_bytes>=65536u; }
unsigned mach64_mesa_granularity(uint32_t bytes) { (void)bytes;return 16; }
int mach64_mesa_writable(unsigned reg) { return reg<MACH64_MESA_REGISTER_BYTES && !(reg&3u) && reg!=0x518u; }
static int ioctl_model(struct mach64_mesa *m,uint32_t word) {
    /* One pseudo-DMA stream: the 3D/2D context words, then idle, then the
     * owner restore (ATIMach64Sync), as port.c runs every ioctl.
     * fx-legacydrm round 6: a bus-master instance kicks its run (the kick
     * register, admitted only while bus mastering is on) and returns. */
    int e=m->h.write(m->h.ctx,DST_OFF_PITCH,word);
    if(!e)e=m->h.write(m->h.ctx,DP_SRC,word^0xffu);
    if(!e && stuck) { m->st.faults++;return -EBUSY; } /* mach64_do_wait_for_idle */
    if(!e && m->h.read(m->h.ctx,0x738u)==UINT32_MAX)e=-EIO;
    if(!e && m->bm) { e=m->h.write(m->h.ctx,0x518u /* DST_HEIGHT_WIDTH */,0);if(!e){
        if(m->running)coalesced_runs++;
        m->running=1;bm_requests++;
    } }
    else if(!e && m->h.restore)e=m->h.restore(m->h.ctx);
    if(e)m->st.faults++;
    return e;
}
struct mach64_mesa *mach64_mesa_create(const struct mach64_mesa_host *h,const struct mach64_mesa_config *c) {
    struct mach64_mesa *m=h->alloc(h->ctx,sizeof(*m));if(!m)return NULL;
    memset(m,0,sizeof(*m));m->h=*h;m->c=*c;
    if(h->dma_alloc && bus_master_mode) {
        /* port.c: the 16 KiB size-aligned ring and the buffers, then the
         * module's DMA test (here: passes) with bus mastering already on. */
        assert(platform.master && (pci_command&4u));
        m->ring=h->dma_alloc(h->ctx,MACH64_MESA_RING_BYTES,MACH64_MESA_RING_BYTES,&m->ring_bus);
        m->buffers=h->dma_alloc(h->ctx,MACH64_MESA_BUFFERS*MACH64_MESA_BUFFER_BYTES,4096u,&m->buffers_bus);
        assert(m->ring && m->buffers && !(m->ring_bus&(MACH64_MESA_RING_BYTES-1u)) && held_pins==2);
        m->bm=1;
    }
    if(ioctl_model(m,0x1u)) { h->free(h->ctx,m);return NULL; }
    m->running=0;   /* port.c: the first idle stops the test's run */
    return m;
}
void mach64_mesa_destroy(struct mach64_mesa *m) {
    if(!m)return;
    assert(!m->running);
    (void)m->h.write(m->h.ctx,0x4a0u-0x400u,0);
    if(m->bm) { m->h.dma_free(m->h.ctx,m->buffers,MACH64_MESA_BUFFERS*MACH64_MESA_BUFFER_BYTES,m->buffers_bus);
                m->h.dma_free(m->h.ctx,m->ring,MACH64_MESA_RING_BYTES,m->ring_bus); }
    m->h.free(m->h.ctx,m);
}
int mach64_mesa_control(struct mach64_mesa *m,unsigned cmd,void *data,uint32_t bytes,uint32_t *result) {
    (void)data;(void)bytes;*result=0;m->st.submissions++;return ioctl_model(m,0x30000u|cmd);
}
int mach64_mesa_idle(struct mach64_mesa *m) {
    if(m->running)return -EBUSY;   /* every path that idles ran the release first */
    return stuck?-EBUSY:m->h.read(m->h.ctx,0x738u)==UINT32_MAX?-EIO:0;
}
int mach64_mesa_bus_master(const struct mach64_mesa *m) { return m && m->bm; }
int mach64_mesa_bm_register(unsigned reg) { return reg==0x518u || reg==0x680u || reg==0x684u; }
int mach64_mesa_busy(struct mach64_mesa *m) { return m->running; }
/* port.c: the module's idle (reads, the ring stop's writes), then the 2D
 * context restored; inside the caller's section. */
int mach64_mesa_release(struct mach64_mesa *m) {
    if(!m->bm)return 0;
    (void)m->h.read(m->h.ctx,0x738u);
    int e=m->h.write(m->h.ctx,0x5b4u /* SRC_CNTL */,0);
    if(!e)e=m->h.restore(m->h.ctx);
    if(!e){m->running=0;released_runs++;}
    return e;
}
int mach64_mesa_transfer(struct mach64_mesa *m,uint32_t plane,uint32_t at,void *data,uint32_t bytes,int write) {
    (void)plane;int e=mach64_mesa_idle(m);if(e)return e;
    return m->h.memory(m->h.ctx,m->c.texture+at,data,bytes,write);
}
void mach64_mesa_get_stats(const struct mach64_mesa *m,struct mach64_mesa_stats *s) { *s=m->st; }

/* ---- the desktop: one 2D request under the presenter (DDX accel op) ---- */
static void desktop_request(unsigned i) {
    pthread_mutex_lock(&presenter);
    /* fx-legacydrm round 6: fbdev refuses a 2D request while a 3D claim is
     * held (a parked bus-master run included). */
    if(claim_held || claim_parked){refused_2d++;pthread_mutex_unlock(&presenter);sched_yield();return;}
    holder=me;
    if(section_owner)overlaps++;
    section_owner=me;
    for(unsigned k=0;k<4;k++) {
        uint32_t v=0xd0000000u|(i<<8)|k;
        write_model(NULL,0x800u+DST_OFF_PITCH,v);write_model(NULL,0x800u+DP_SRC,~v);
        sched_yield();
        if(read_model(NULL,0x800u+DST_OFF_PITCH)!=v || read_model(NULL,0x800u+DP_SRC)!=~v)overlaps++;
    }
    section_owner=0;holder=0;pthread_mutex_unlock(&presenter);
}
static void *desktop(void *arg) { (void)arg;me=1;for(unsigned i=0;i<ITERATIONS;i++)desktop_request(i);return NULL; }

static struct render3d_service *service;
static struct fb_device fb;
static struct ciuki_w32_render3d_args base={.action=CIUKI_R3D_DRM,.width=64,.height=64,.format=16,.levels=16,.generation=GEN,.token=4};
static int dispatch(unsigned kind,unsigned plane,uint32_t at,void *data,uint32_t bytes) {
    struct ciuki_w32_render3d_args a=base;a.kind=kind;a.format=plane;a.resource=kind==CIUKI_DRM_CONTROL?3u:at;a.bytes=bytes;
    /* The kernel's render3d service reservation serialises every DRM
     * request with the display worker's poll (render3d_transport.c). */
    pthread_mutex_lock(&reservation);
    int e=drm_dispatch(service,10,&a,data,bytes,&fb,true);
    pthread_mutex_unlock(&reservation);
    return e;
}
static void *mesa(void *arg) {
    me=(int)(intptr_t)arg;
    for(unsigned i=0;i<ITERATIONS;i++) {
        uint32_t out=0x5a000000u|(i<<4)|(unsigned)me,back=0,command=i;
        uint32_t at=4096u*(unsigned)me;
        assert(!dispatch(CIUKI_DRM_UPLOAD,CIUKI_DRM_TEXTURE,at,&out,4));
        assert(!dispatch(CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,at,&back,4) && back==out);
        assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&command,4));
        assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0));
    }
    return NULL;
}
static bool presenter_free(void) {
    if(pthread_mutex_trylock(&presenter))return false;
    pthread_mutex_unlock(&presenter);return holder==0;
}
static void *host_alloc(void *ctx,size_t n) { (void)ctx;return calloc(1,n); }
static void host_free(void *ctx,void *p) { (void)ctx;free(p); }
static void setup(void) {
    vram=calloc(1,VRAM);assert(vram);resource_model.state=RS_RELEASED;
    pci_command=2;next_pfn=0;
    engine_model=(struct m64_engine){.active=true,.cpu_safe=true,.touched=true,.vram_bytes=VRAM};
    engine_model.io=(struct m64_io){0,read_model,write_model,now_model,drain_model};
    engine_model.ops.ctx=&engine_model;engine_model.ops.sync=sync_model;
    engine_model.fb=(struct fb_device){.generation=GEN,.width=640,.height=480,.bpp=16,.pitch=1280,.size=640*480*2,.phys=0xe0000000u};
    fb=engine_model.fb;
    service=calloc(1,sizeof(*service));assert(service);
    struct render3d_host h={.alloc=host_alloc,.free=host_free};
    me=9;holder=me; /* attach reads BUS_CNTL once, as the display owner's prepare */
    assert(!mach64_mesa_backend()->attach(service,&h,GEN));
    holder=0;
    unlocked=overlaps=accesses=sections_entered=0;
    /* Admission and registry refusal both leave the mode pin balanced and
     * the idle heap free; the following OPEN must be able to retry. */
    refuse_preparation=true;
    assert(reserve(NULL)==-EBUSY && !preparation_model && resource_model.state==RS_RELEASED);
    refuse_preparation=false;refuse_heap_claim=true;
    assert(reserve(NULL)==-EBUSY && !preparation_model && resource_model.state==RS_RELEASED);
    refuse_heap_claim=false;
    assert(preparations==prepared_returns);
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true) && service->drm && a.context);
    base.context=a.context;
    assert(sections_entered==1 && !unlocked && presenter_free() && !claim_held && !claim_parked);
    unlocked=overlaps=accesses=sections_entered=0;
}
static void teardown(void) {
    me=9;
    assert(preparations && preparations==prepared_returns && !preparation_model);
    /* fx-kmod K2 (KM10.5): MACH64.CKM's real exit release. While the client holds the heap claim
     * and alias nothing goes back; after the close and the owner's stop the window goes back once. */
    bool live=platform.linear || platform.claim>=0;
    mach64_mesa_module_release();assert(live ? !window_releases : window_releases==window_reserves);
    assert(!drm_close_service(service) && !service->drm && !platform.reserved && !unlocked && presenter_free());
    /* fx-legacydrm round 6: no run, no parked claim, no pinned page and no
     * bus mastering after the close. */
    assert(!platform.retained && !platform.parked && !claim_held && !claim_parked && !held_pins &&
           !platform.master && !(pci_command&4u));
    holder=me;assert(!mach64_mesa_owner_stop(&engine_model));holder=0;
    assert(!platform.linear && platform.claim<0 && window_reserves<=1);
    mach64_mesa_module_release();assert(window_releases==window_reserves && !platform.window);
    mach64_mesa_module_release();assert(window_releases==window_reserves);   /* nothing left to give back */
    free(service);free(vram);
}
static void concurrent(void) {
    pthread_t t[3];
    assert(!pthread_create(&t[0],0,desktop,0));
    assert(!pthread_create(&t[1],0,mesa,(void *)(intptr_t)2));
    assert(!pthread_create(&t[2],0,mesa,(void *)(intptr_t)3));
    for(unsigned i=0;i<3;i++)assert(!pthread_join(t[i],0));
    fprintf(stderr,"concurrent: accesses=%u sections=%u unlocked=%u overlaps=%u\n",accesses,sections_entered,unlocked,overlaps);
    assert(!unlocked && !overlaps);
    assert(sections_entered==2u*4u*ITERATIONS);
    assert(!service->quarantined && platform.owner.ready && !engine_model.quarantined && presenter_free());
}
static void refused(void) {
    me=2;uint32_t data=0x11223344u,command=1;
    refuse=1;
    assert(dispatch(CIUKI_DRM_UPLOAD,CIUKI_DRM_TEXTURE,0,&data,4)==-EBUSY);
    assert(dispatch(CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,0,&data,4)==-EBUSY);
    assert(dispatch(CIUKI_DRM_CONTROL,0,0,&command,4)==-EBUSY);
    assert(dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0)==-EBUSY);
    me=9;assert(drm_close_service(service)==-EBUSY && service->drm);
    assert(!accesses && !sections_entered && !service->quarantined && service->admission && platform.owner.ready &&
        !engine_model.quarantined && presenter_free());
    refuse=0;me=2;
    assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0));
    assert(sections_entered==1 && !unlocked && presenter_free());
}
static void fault(void) {
    me=2;stuck=1;uint32_t command=1;
    assert(dispatch(CIUKI_DRM_CONTROL,0,0,&command,4)==-EBUSY); /* the module's own timeout */
    assert(service->quarantined && !service->admission && !platform.owner.ready && engine_model.quarantined);
    assert(presenter_free() && !unlocked);
}

/* fx-legacydrm round 6 (L.12.4): bus-master runs under parked claims. */
static bool live_lease(uint32_t pid,uint32_t token,uint32_t generation) { (void)pid;(void)token;(void)generation;return true; }
static void *poller(void *arg) {
    (void)arg;me=4;
    for(unsigned i=0;i<4u*ITERATIONS;i++) {
        pthread_mutex_lock(&reservation);
        clock_model+=5000u;   /* the display worker runs every few milliseconds */
        drm_reap(service,live_lease);
        pthread_mutex_unlock(&reservation);
        sched_yield();
    }
    return NULL;
}
static void busmaster(void) {
    pthread_t t[4];
    assert(platform.master && (pci_command&4u) && held_pins==2);
    assert(!pthread_create(&t[0],0,desktop,0));
    assert(!pthread_create(&t[1],0,mesa,(void *)(intptr_t)2));
    assert(!pthread_create(&t[2],0,mesa,(void *)(intptr_t)3));
    assert(!pthread_create(&t[3],0,poller,0));
    for(unsigned i=0;i<4;i++)assert(!pthread_join(t[i],0));
    fprintf(stderr,"busmaster: accesses=%u sections=%u unlocked=%u overlaps=%u requests=%u parks=%u resumes=%u releases=%u coalesced=%u refused_2d=%u\n",
        accesses,sections_entered,unlocked,overlaps,bm_requests,parks,resumes,released_runs,coalesced_runs,refused_2d);
    /* The open's DMA test kicked once; every control parked once. */
    assert(!unlocked && !overlaps && bm_requests==2u*ITERATIONS+1u && parks==2u*ITERATIONS);
    /* Two threads share one client. Adjacent controls can append to one
     * run; every run is drained before a transfer or present. The open's
     * DMA test is the one request outside this run accounting. */
    assert(released_runs+coalesced_runs+1u==bm_requests && !service->quarantined &&
           platform.owner.ready && !engine_model.quarantined);
    assert(!platform.retained && !claim_held && !claim_parked && presenter_free());
    /* Exercise that legal interleaving deterministically as well. */
    unsigned drained=released_runs,appends=coalesced_runs;
    me=2;uint32_t command=7;
    assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&command,4));
    assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&command,4));
    assert(claim_parked && released_runs==drained && coalesced_runs==appends+1);
    assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0) && released_runs==drained+1 &&
           !platform.retained && !claim_held && !claim_parked && presenter_free());
    /* The last control's run: parked, then the poll's hold expires. */
    assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&command,4) && claim_parked && platform.parked && platform.retained);
    /* The desktop's 2D request is refused while the run's claim is parked. */
    unsigned refused=refused_2d;me=1;desktop_request(9999u);assert(refused_2d==refused+1 && !overlaps);
    unsigned released=released_runs;
    me=4;pthread_mutex_lock(&reservation);drm_reap(service,live_lease);pthread_mutex_unlock(&reservation);
    assert(claim_parked && released_runs==released);   /* within the 20 ms hold */
    clock_model+=M64_MESA_HOLD_US;
    pthread_mutex_lock(&reservation);drm_reap(service,live_lease);pthread_mutex_unlock(&reservation);
    assert(!claim_parked && !claim_held && released_runs==released+1 && !platform.retained && presenter_free());
    /* A pending mode change releases at the end of the request instead of
     * parking. */
    me=2;change_model=1;
    assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&command,4) && !claim_parked && !claim_held && released_runs==released+2);
    change_model=0;
    assert(presenter_free());
}
int main(int argc,char **argv) {
    assert(argc==2);
    bus_master_mode=!strcmp(argv[1],"busmaster");
    setup();
    if(!strcmp(argv[1],"concurrent"))concurrent();
    else if(!strcmp(argv[1],"refused"))refused();
    else if(!strcmp(argv[1],"busmaster"))busmaster();
    else if(!strcmp(argv[1],"fault")) { fault();fprintf(stderr,"mach64 mesa lock %s: PASS\n",argv[1]);return 0; }
    else return 2;
    teardown();
    fprintf(stderr,"mach64 mesa lock %s: PASS\n",argv[1]);
    return 0;
}
