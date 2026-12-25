/* SPDX-License-Identifier: MIT
 * mesalock: serialisation of the Rage 128 CCE and its shared 2D registers
 * between the 2D owner (whose requests the fbdev presenter serialises) and
 * the Mesa r128 DRM operations (mesa_owner.c over mesa_platform.c), which the
 * display worker issues without the presenter. The real platform, client,
 * dispatcher, verifier and CCE transport run against one host chip whose
 * register file is shared by every producer; fbdev_render3d_enter/leave/yield
 * are the presenter mutex as in drivers/fbdev.c.
 *
 * Every register access must come from the thread holding the presenter; a
 * desktop 2D request must find the 2D registers it wrote unchanged until it
 * ends. Scenarios: concurrent (one desktop 2D producer and two Mesa
 * submitters at once), refused (a refused section touches nothing and costs
 * no quarantine), fault (a stuck CCE inside a section quarantines and
 * releases the presenter), deferred (a refused teardown section keeps the
 * CCE untouched; the next reserve ends it). No guest, no image.
 *
 * fx-legacydrm round 4 (mesa-drm-port.md L.8.2): the client's claim is
 * retained between its requests (fbdev_render3d_park, the CCE running); the
 * model's fbdev refuses the desktop's 2D requests while the claim is held
 * (accel_inflight), resumes it for the next request, and the display
 * worker's poll (drm_reap, its own thread) releases it after the hold. The
 * Mesa operations run under the render3d service reservation, as in the
 * kernel (render3d_transport.c service_enter). While the claim is parked,
 * nobody holds the presenter and every register access counts as unlocked. */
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
_Alignas(4096) static unsigned char physical_ram[1024u*1024u];
#define V2P(p) ((uint32_t)((unsigned char *)(p)-physical_ram)+0x100000u)
#define P2V(p) ((void *)(physical_ram+((p)-0x100000u)))
static uint16_t pci_command=2;
void klog(const char *fmt,...) { (void)fmt; }
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t flags) { assert(!flags); }
static void outl(uint16_t port,uint32_t value) { assert(port==0xcf8 && value==0x80000004u); }
static uint16_t cpu_inw(uint16_t port) { assert(port==0xcfc);return pci_command; }
static void cpu_outw(uint16_t port,uint16_t value) { assert(port==0xcfc);pci_command=value; }
#include "src/kernel/drivers/video/rage128/mesa_platform.c"
/* fx-legacydrm: the kernel IRQ glue (drm/dri1_irq_kernel.c): no firmware-
 * proven route in this model, so the module keeps its no-IRQ path. */
const struct dri1_platform dri1_kernel_platform;
int dri1_kernel_claim(unsigned slot,const struct pci_func *f,const char *owner) { (void)slot;(void)f;(void)owner;return -ENODEV; }
int dri1_kernel_bind(unsigned slot,struct dri1_device *d) { (void)slot;(void)d;return 0; }
int dri1_kernel_release(unsigned slot) { (void)slot;return 0; }

#define GEN 7u
#define ITERATIONS 150u
static struct r128_engine engine_model;
static struct resource resource_model;
static struct pci_func pci_model={.device=0x5046};
static struct vfs vfs_model;
static unsigned char *vram;
static uint32_t registers_model[0x4000/4];
static _Thread_local int me;
static _Atomic int holder,section_owner;
static atomic_uint unlocked,overlaps,accesses,sections_entered;
static pthread_mutex_t presenter=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t chip=PTHREAD_MUTEX_INITIALIZER; /* the model's own bookkeeping */
static int refuse,grant=-1; /* grant>=0: that many more sections, then refusals */
/* fx-legacydrm round 4: fbdev's 3D claim (accel_inflight) and its park; the
 * render3d service reservation. */
static int claim_held,claim_parked;
static atomic_uint refused_2d,resumes,polls_released;
static pthread_mutex_t reservation=PTHREAD_MUTEX_INITIALIZER;
static unsigned next_pfn,held_pages,held_pins,stuck;
static bool pfn_live[256];

static void access_check(void) {
    accesses++;
    if(holder!=me)unlocked++;
}
static uint32_t read_model(void *ctx,unsigned reg) {
    (void)ctx;access_check();
    pthread_mutex_lock(&chip);uint32_t v=registers_model[reg/4];pthread_mutex_unlock(&chip);
    return v;
}
static void write_model(void *ctx,unsigned reg,uint32_t value) {
    (void)ctx;access_check();
    pthread_mutex_lock(&chip);
    registers_model[reg/4]=value;
    if(reg==0x714 && !stuck)registers_model[0x710/4]=value&0x7fffffffu;
    pthread_mutex_unlock(&chip);
    sched_yield();
}
static atomic_ullong clock_model;
static uint64_t now_model(void *ctx) { (void)ctx;return ++clock_model; }
static void drain_model(void *ctx) { (void)ctx; }
static bool valid_io(void *ctx) { (void)ctx;return true; }
int r128_engine_idle_2d(struct r128_engine *e) { assert(e==&engine_model);access_check();e->cpu_safe=true;return 0; }
void r128_quarantine(struct r128_engine *e,const char *reason) { assert(reason);e->active=false;e->quarantined=true; }
struct r128_engine *r128_mesa_display(uint32_t gen,struct vfs **vfs,uint32_t *bytes) {
    if(gen!=GEN || engine_model.quarantined)return NULL;
    *vfs=&vfs_model;*bytes=0x1000000;return &engine_model;
}
int r128_mesa_display_write_byte(unsigned reg,uint8_t value) {
    access_check();assert(reg==8);registers_model[reg/4]=(registers_model[reg/4]&~255u)|value;return 0;
}
const struct pci_func *display_driver_owner(void) { return &pci_model; }
uint32_t pmm_alloc_contig(uint32_t pages) {
    if(next_pfn+pages>256)return 0;
    unsigned first=next_pfn;next_pfn+=pages;
    for(unsigned i=first;i<next_pfn;i++){assert(!pfn_live[i]);pfn_live[i]=true;held_pages++;}
    return 0x100000+first*4096;
}
void pmm_free(uint32_t phys) { unsigned i=(phys-0x100000)/4096;assert(i<256 && pfn_live[i]);pfn_live[i]=false;held_pages--; }
void pmm_free_owned(uint32_t phys,enum mm_owner owner) { assert(owner==MM_DMA);pmm_free(phys); }
uint32_t vmm_kernel_pte(uint32_t va) { return (va-(uint32_t)(uintptr_t)physical_ram+0x100000u)|PTE_P|PTE_W; }
/* drivers/fbdev.c: the presenter mutex; refused sections return before it. */
int fbdev_render3d_enter(uint32_t generation) {
    if(refuse || !grant || generation!=engine_model.fb.generation)return -EBUSY;
    pthread_mutex_lock(&presenter);
    if(claim_held){pthread_mutex_unlock(&presenter);return -EBUSY;}
    if(grant>0)grant--;
    claim_held=1;holder=me;sections_entered++;return 0;
}
void fbdev_render3d_leave(void) { assert(holder==me && claim_held);claim_held=claim_parked=0;holder=0;pthread_mutex_unlock(&presenter); }
void fbdev_render3d_park(void) { assert(holder==me && claim_held && !claim_parked);claim_parked=1;holder=0;pthread_mutex_unlock(&presenter); }
void fbdev_render3d_park_screen(bool clear) { assert(holder==me && clear); }
int fbdev_render3d_resume(uint32_t generation) {
    pthread_mutex_lock(&presenter);
    if(!claim_parked || generation!=engine_model.fb.generation){pthread_mutex_unlock(&presenter);return -EIO;}
    claim_parked=0;holder=me;sections_entered++;resumes++;return 0;
}
int fbdev_render3d_sleep(void) {
    assert(holder==me);holder=0;pthread_mutex_unlock(&presenter);sched_yield();
    pthread_mutex_lock(&presenter);holder=me;return 0;
}
bool fbdev_change_pending(void) { return false; }
void fbdev_render3d_yield(void) {
    assert(holder==me);holder=0;pthread_mutex_unlock(&presenter);sched_yield();
    pthread_mutex_lock(&presenter);holder=me;
}
bool fbdev_render3d_interrupted(void) { return false; }
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags) { assert(phys && bytes && !flags);return true; }
int mm_pin(struct mm_pin *p) { p->ticket=++held_pins;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { assert(p->ticket && generation==GEN && held_pins);p->ticket=0;held_pins--;return 0; }
static atomic_uint allocations_atomic;
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner) { assert(owner==MM_IO_REQUEST);void *p=malloc(bytes);if(p)allocations_atomic++;return p; }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner) { assert(bytes && owner==MM_IO_REQUEST);allocations_atomic--;free(p); }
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
void *vmm_reserve_mmio(uint32_t bytes) { assert(bytes==32u*1024u*1024u);return vram; }
/* fx-kmod K2 (KM10.5): the family module's exit gives the platform window back (*_mesa_module_release). */
void vmm_release_mmio(void *window,uint32_t bytes) { (void)window;(void)bytes; }
void *vmm_replace_mmio(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes) { (void)capacity;(void)phys;(void)bytes;return window; }
void vmm_revoke_mmio(void *mapping,uint32_t bytes) { (void)mapping;(void)bytes; }
int vfs_table_init(struct vfs *v,struct vfs_table *table,unsigned drive) { (void)v;(void)table;(void)drive;return 0; }
void vfs_table_destroy(struct vfs_table *table) { (void)table; }
int vfs_open(struct vfs_table *table,const char *path,unsigned flags,enum vfs_share share,uint8_t attr) {
    (void)table;(void)path;(void)flags;(void)share;(void)attr;return 3;
}
int vfs_read(struct vfs_table *table,int fd,void *data,size_t bytes,size_t *done) { (void)table;(void)fd;memset(data,0,bytes);*done=bytes;return 0; }
int vfs_close(struct vfs_table *table,int fd) { (void)table;(void)fd;return 0; }
void render3d_device_lost(struct render3d_service *s) { s->admission=false; }
void render3d_init(struct render3d_service *s,const struct render3d_host *h,uint32_t gen,const struct render3d_backend *b,void *d,struct render3d_extent heap) {
    memset(s,0,sizeof(*s));s->host=*h;s->generation=gen;s->backend=b;s->device=d;
    s->heap_first=heap.first;s->heap_end=heap.first+heap.bytes;s->admission=true;
}
static bool qualification(void *d,uint32_t gen) { return d==&platform.device && gen==GEN && platform.owner.ready; }
const struct render3d_backend *r1283d_backend(void) {
    static const struct render3d_backend b={.drm=&r128_mesa_drm_driver,.qualified=qualification,
        .reserve=r128_mesa_owner_reserve,.unreserve=r128_mesa_owner_unreserve};
    return &b;
}

/* ---- the desktop: one 2D request under the presenter (fbdev accel op) ---- */
static void desktop_request(unsigned i) {
    pthread_mutex_lock(&presenter);
    /* fbdev refuses a 2D request while a 3D claim is held (parked or
     * not): the desktop draws with the CPU instead, no register access. */
    if(claim_held){refused_2d++;pthread_mutex_unlock(&presenter);sched_yield();return;}
    holder=me;
    if(section_owner)overlaps++;
    section_owner=me;
    for(unsigned k=0;k<ARRAY_SIZE(shared_registers);k+=3) {
        uint32_t v=0xd0000000u|(i<<8)|k;
        write_model(NULL,shared_registers[k],v);
        sched_yield();
        if(read_model(NULL,shared_registers[k])!=v)overlaps++;
    }
    section_owner=0;holder=0;pthread_mutex_unlock(&presenter);
}
static void *desktop(void *arg) { (void)arg;me=1;for(unsigned i=0;i<ITERATIONS;i++)desktop_request(i);return NULL; }

static struct render3d_service *service;
static struct fb_device fb;
static struct ciuki_w32_render3d_args base={.action=CIUKI_R3D_DRM,.width=640,.height=480,.format=32,.levels=24,.generation=GEN,.token=4};
static int dispatch(unsigned kind,unsigned plane,uint32_t at,void *data,uint32_t bytes) {
    struct ciuki_w32_render3d_args a=base;a.kind=kind;a.format=plane;a.resource=at;a.bytes=bytes;
    pthread_mutex_lock(&reservation);
    int e=drm_dispatch(service,10,&a,data,bytes,&fb,true);
    pthread_mutex_unlock(&reservation);
    return e;
}
/* fx-legacydrm round 4: the display worker's poll; the hold elapses between
 * polls (the model clock jumps). */
static bool lease_live(uint32_t p,uint32_t t,uint32_t g) { (void)p;(void)t;(void)g;return true; }
static atomic_int mesa_running;
static void *poller(void *arg) {
    (void)arg;me=4;
    while(mesa_running) {
        pthread_mutex_lock(&reservation);
        bool parked=platform.parked;
        clock_model+=R128_MESA_HOLD_US;
        drm_reap(service,lease_live);
        if(parked && !platform.parked && !platform.retained)polls_released++;
        pthread_mutex_unlock(&reservation);
        sched_yield();
    }
    return NULL;
}
static void *mesa(void *arg) {
    me=(int)(intptr_t)arg;
    for(unsigned i=0;i<ITERATIONS;i++) {
        uint32_t out=0x5a000000u|(i<<4)|(unsigned)me,back=0;
        uint32_t at=4096u*(unsigned)me;
        assert(!dispatch(CIUKI_DRM_UPLOAD,CIUKI_DRM_TEXTURE,at,&out,4));
        assert(!dispatch(CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,at,&back,4) && back==out);
        assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0));
    }
    return NULL;
}
static bool presenter_free(void) {
    if(pthread_mutex_trylock(&presenter))return false;
    pthread_mutex_unlock(&presenter);return holder==0;
}

static void setup(void) {
    vram=malloc(0xf00000);assert(vram);resource_model.state=RS_RELEASED;
    engine_model.fb=(struct fb_device){.generation=GEN,.width=640,.height=480,.bpp=32,.size=0x100000,.phys=0xe0000000,.pitch=2560};
    engine_model.active=true;engine_model.cpu_safe=true;
    engine_model.io=(struct r128_io){.read=read_model,.write=write_model,.now=now_model,.drain=drain_model,.valid=valid_io};
    registers_model[0x1740/4]=64;registers_model[0x7b8/4]=128;
    fb=engine_model.fb;
    service=calloc(1,sizeof(*service));assert(service);
    struct render3d_host h={.alloc=allocate,.free=deallocate};
    assert(!r128_mesa_owner_attach(service,&h,GEN));
    me=9;
    /* Admission and registry refusal both leave the mode pin balanced and
     * the idle heap free; the following OPEN must be able to retry. */
    refuse_preparation=true;
    assert(r128_mesa_owner_reserve(NULL)==-EBUSY && !preparation_model && resource_model.state==RS_RELEASED);
    refuse_preparation=false;refuse_heap_claim=true;
    assert(r128_mesa_owner_reserve(NULL)==-EBUSY && !preparation_model && resource_model.state==RS_RELEASED);
    refuse_heap_claim=false;
    assert(preparations==prepared_returns);
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true) && platform.cce && a.context);
    base.context=a.context;
    assert(presenter_free());
    unlocked=overlaps=accesses=sections_entered=0;
}
static void teardown(void) {
    me=9;
    assert(preparations && preparations==prepared_returns && !preparation_model);
    if(service->drm)assert(!drm_close_service(service));
    assert(!platform.cce && !held_pins && !held_pages && presenter_free() && !claim_held);
    assert(!r128_mesa_owner_stop());
    free(service);free(vram);
    assert(!allocations_atomic);
}

static void concurrent(void) {
    pthread_t t[4];
    mesa_running=1;
    assert(!pthread_create(&t[0],0,desktop,0));
    assert(!pthread_create(&t[1],0,mesa,(void *)(intptr_t)2));
    assert(!pthread_create(&t[2],0,mesa,(void *)(intptr_t)3));
    assert(!pthread_create(&t[3],0,poller,0));
    for(unsigned i=0;i<3;i++)assert(!pthread_join(t[i],0));
    mesa_running=0;assert(!pthread_join(t[3],0));
    fprintf(stderr,"concurrent: accesses=%u sections=%u resumes=%u unlocked=%u overlaps=%u refused_2d=%u released_by_poll=%u\n",
        accesses,sections_entered,resumes,unlocked,overlaps,refused_2d,polls_released);
    assert(!unlocked && !overlaps);
    /* Each Mesa operation is one section (entered, or a parked claim
     * resumed); the poller's releases add theirs. */
    assert(sections_entered>=2u*3u*ITERATIONS && resumes);
    assert(!service->quarantined && platform.owner.ready && !engine_model.quarantined && presenter_free());
}
static void refused(void) {
    me=2;uint32_t data=0x11223344u;
    refuse=1;
    assert(dispatch(CIUKI_DRM_UPLOAD,CIUKI_DRM_TEXTURE,0,&data,4)==-EBUSY);
    assert(dispatch(CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,0,&data,4)==-EBUSY);
    assert(dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0)==-EBUSY);
    assert(!accesses && !sections_entered && !service->quarantined && service->admission && platform.owner.ready &&
        !engine_model.quarantined && presenter_free());
    refuse=0;
    assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0));
    /* fx-legacydrm round 4: the swap left the claim parked (presenter free). */
    assert(sections_entered==1 && !unlocked && presenter_free() && claim_parked);
    /* A desktop 2D request meanwhile is refused and touches no register;
     * the display worker's poll after the hold releases the claim, and the
     * next 2D request runs with its registers. */
    unsigned touched=accesses;me=1;desktop_request(0);
    assert(refused_2d==1 && accesses==touched && !overlaps);
    me=4;clock_model+=R128_MESA_HOLD_US;drm_reap(service,lease_live);
    assert(!claim_held && !platform.retained && !unlocked && presenter_free());
    me=1;desktop_request(1);assert(refused_2d==1 && accesses>touched && !overlaps && !unlocked);
}
static void fault(void) {
    me=2;
    stuck=1;
    int e=dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0);
    assert(e); /* a stuck CCE inside the section: a fault, quarantined */
    assert(service->quarantined && !service->admission && !platform.owner.ready && presenter_free() && !unlocked);
    stuck=0;registers_model[0x710/4]=registers_model[0x714/4]&0x7fffffffu;
}
static void deferred(void) {
    me=9;
    /* fx-legacydrm round 4: the client's claim parked with the CCE retained
     * (a PRESENT). CLOSE resumes it (no new section needed) and must release
     * the CCE and leave the claim: the dispatcher's unreserve then needs a
     * new section, which is refused, so the teardown is deferred and touches
     * nothing. A close that parked instead would let the unreserve resume
     * the claim and tear down at once. */
    assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0) && claim_parked && platform.retained);
    grant=0;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_CLOSE;a.bytes=0;
    assert(!drm_dispatch(service,10,&a,NULL,0,&fb,true) && !service->drm);
    assert(!grant && platform.cce && platform.reserved && !platform.lost && presenter_free() && !claim_held && !platform.retained);
    unsigned touched=accesses;
    r128_mesa_owner_unreserve(NULL); /* still refused */
    assert(platform.cce && accesses==touched && presenter_free());
    grant=-1;
    /* The next reserve (OPEN) ends the deferred teardown in a section first. */
    assert(!r128_mesa_owner_reserve(NULL));
    assert(!platform.cce && platform.reserved && !held_pins && !unlocked && presenter_free());
    r128_mesa_owner_unreserve(NULL);
    assert(!platform.reserved && !platform.lost);
}

int main(int argc,char **argv) {
    assert(argc==2);
    setup();
    if(!strcmp(argv[1],"concurrent"))concurrent();
    else if(!strcmp(argv[1],"refused"))refused();
    else if(!strcmp(argv[1],"fault")) { fault();fprintf(stderr,"r128 mesa lock %s: PASS\n",argv[1]);return 0; }
    else if(!strcmp(argv[1],"deferred")) { deferred();assert(!r128_mesa_owner_stop());free(service);free(vram);
        fprintf(stderr,"r128 mesa lock %s: PASS\n",argv[1]);return 0; }
    else return 2;
    teardown();
    fprintf(stderr,"r128 mesa lock %s: PASS\n",argv[1]);
    return 0;
}
