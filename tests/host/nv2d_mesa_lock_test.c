/* SPDX-License-Identifier: GPL-2.0-only
 * mesalock: serialisation of the NV04-NV2x engines between the presenter's
 * users (the nv2d 2D owner's stop/LeaveVT and setup, its cursor, the DOS mode
 * provider: all under the fbdev presenter) and the Linux v3.3 nouveau port
 * (nv2d/mesa_owner.c over mesa_platform.c), whose DRM operations the display
 * worker issues without the presenter and whose hardware probe runs from the
 * self-test. The real platform, client and dispatcher run against one host
 * register file; the nouveau port is replaced by a model that programs PFIFO
 * and PGRAPH through the platform's io where the port does (load, ioctl,
 * present, poll, unload). The 2D owner's hand-off (nv2d_mesa_stop) and
 * take-back (nv2d_mesa_restart, which probes under the presenter itself, as
 * fbdev_accel_probe does) are modelled as in adapter.c.
 *
 * Every register access must come from the thread holding the presenter; a
 * presenter-serialised request must find the registers it wrote unchanged
 * until it ends. Scenarios: concurrent (one presenter user and two Mesa
 * submitters), refused (a refused section touches nothing: no quarantine, a
 * refused poll is skipped), probe (the probe's hand-off, load, swap and
 * unload run in one section and the take-back after it).
 *
 * fx-nv30 round 6 (the DOS hand-off adopted by this port, design
 * f7-family-nvidia-nv30.md 18.1): nv2d's stop under the presenter, while the
 * engines are lent, runs the port's owner stop (nv2d_mesa_owner_stop) as
 * engine.c does (the real engine.c lent stop is tested in nv2d_test.c
 * lent_stop). The real render3d.c serves the service close. Scenarios:
 * handoff (a mode change against two live Mesa submitters: refused while a
 * request is at work, then the client closed and the port unloaded under the
 * stop's presenter with no re-entry and no take-back; pages, bus mastering
 * and the heap claim released; the qualification ended; a fresh probe in the
 * new generation qualifies, claims the heap of the new mode and serves a new
 * client), handoff_refused (a request or a teardown at work: refusal,
 * nothing touched), handoff_lost (a lost port: the engines given back with
 * nothing of the port called, its memory and claims retained, the client
 * quarantined and retained). No guest, no image. */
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
_Alignas(4096) static unsigned char physical_ram[10u*1024u*1024u];
#define V2P(p) ((uint32_t)((unsigned char *)(p)-physical_ram)+0x100000u)
#define P2V(p) ((void *)(physical_ram+((p)-0x100000u)))
static uint16_t pci_command=2;
void klog(const char *fmt,...) { (void)fmt; }
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t flags) { (void)flags; }
static void outl(uint16_t port,uint32_t value) { (void)port;(void)value; }
static uint16_t cpu_inw(uint16_t port) { (void)port;return pci_command; }
static void cpu_outw(uint16_t port,uint16_t value) { (void)port;pci_command=value; }
/* round 6: test_mesa_lock.py's mutants compile a changed scratch copy */
#ifndef NV2D_MESA_PLATFORM_SOURCE
#define NV2D_MESA_PLATFORM_SOURCE "src/kernel/drivers/video/nv2d/mesa_platform.c"
#endif
#include NV2D_MESA_PLATFORM_SOURCE

#define GEN 7u
#define ITERATIONS 200u
#define VRAM (32u*1024u*1024u)
#define PFIFO_CACHES 0x2500u
#define PFIFO_PUSH0 0x3200u
#define PGRAPH_STATUS 0x400700u
static struct nv2d engine_model;
static struct pci_func pci_model={.device=0x0110,.irq_line=11};
static uint8_t *heap_model;
static uint32_t registers_model[NV2D_MMIO_BYTES/4];
static _Thread_local int me;
static _Atomic int holder,section_owner;
static atomic_uint unlocked,overlaps,accesses,sections_entered,restarts;
static pthread_mutex_t presenter=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t chip=PTHREAD_MUTEX_INITIALIZER;
static int refuse;
static unsigned next_pfn;
static unsigned heap_claims,heap_releases,port_live;
static bool heap_live;

static void access_check(void) { accesses++; if(holder!=me)unlocked++; }
static uint32_t read_model(void *ctx,uint32_t reg) {
    (void)ctx;access_check();
    pthread_mutex_lock(&chip);uint32_t v=registers_model[reg/4];pthread_mutex_unlock(&chip);return v;
}
static void write_model(void *ctx,uint32_t reg,uint32_t value) {
    (void)ctx;access_check();
    pthread_mutex_lock(&chip);registers_model[reg/4]=value;pthread_mutex_unlock(&chip);
    sched_yield();
}
static uint8_t read8_model(void *ctx,uint32_t reg) { return (uint8_t)read_model(ctx,reg&~3u); }
static void write8_model(void *ctx,uint32_t reg,uint8_t v) { write_model(ctx,reg&~3u,v); }
static atomic_ullong clock_model;
static uint64_t now_model(void *ctx) { (void)ctx;return ++clock_model; }
static void delay_model(void *ctx,unsigned us) { (void)ctx;(void)us; }
static void drain_model(void *ctx) { (void)ctx; }
static bool valid_model(void *ctx) { (void)ctx;return true; }

/* ---- adapter.c, as the platform calls it ---- */
int nv2d_mesa_view(struct nv2d_mesa_view *v) {
    if(!engine_model.active || engine_model.quarantined)return -ENODEV;
    *v=(struct nv2d_mesa_view){.engine=&engine_model,.fb=engine_model.fb,.bar0=0xfd000000u,.bar1=0xe0000000u,
        .bar1_bytes=VRAM,.vram_bytes=VRAM,.device=0x0110};
    return 0;
}
/* engine.c stop: cursor hide, idle, PFIFO caches off; then lent with the
 * port's owner stop (adapter.c nv2d_mesa_lend, round 6). */
int nv2d_mesa_lend(int (*port_stop)(void *),void *ctx) {
    assert(port_stop);
    write_model(NULL,PFIFO_PUSH0,0);write_model(NULL,PFIFO_CACHES,0);
    engine_model.active=false;engine_model.cpu_safe=true;engine_model.lent=true;
    engine_model.port_stop=port_stop;engine_model.port_ctx=ctx;return 0;
}
void nv2d_mesa_unlend(void) { engine_model.lent=false;engine_model.port_stop=NULL;engine_model.port_ctx=NULL; }
/* fbdev_accel_probe: the take-back probes under the presenter itself. */
int nv2d_mesa_restart(void) {
    engine_model.lent=false;engine_model.port_stop=NULL;engine_model.port_ctx=NULL;
    assert(holder!=me); /* never from inside a section: the presenter is not recursive */
    pthread_mutex_lock(&presenter);holder=me;
    write_model(NULL,PFIFO_CACHES,1);write_model(NULL,PFIFO_PUSH0,1);
    engine_model.active=true;restarts++;
    holder=0;pthread_mutex_unlock(&presenter);
    return 0;
}
/* adapter.c: the heap claim lives from a begin to its clean end (round 6). */
volatile uint8_t *nv2d_mesa_heap(uint32_t first,uint32_t bytes) {
    (void)first;(void)bytes;assert(!heap_live);heap_live=true;heap_claims++;return heap_model;
}
int nv2d_mesa_heap_release(void) {
    assert(heap_live && !port_live); /* only once nouveau is unloaded */
    heap_live=false;heap_releases++;return 0;
}
unsigned nv2d_architecture(uint16_t device) { (void)device;return 0x10; }
const struct pci_func *display_driver_owner(void) { return &pci_model; }
static unsigned live_pages;
uint32_t pmm_alloc_contig(uint32_t pages) {
    if(next_pfn+pages>2304)return 0;
    unsigned first=next_pfn;next_pfn+=pages;live_pages+=pages;return 0x100000+first*4096;
}
void pmm_free(uint32_t phys) { (void)phys;assert(live_pages);if(!--live_pages)next_pfn=0; }
void pmm_free_owned(uint32_t phys,enum mm_owner owner) { (void)owner;pmm_free(phys); }
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags) { (void)phys;(void)bytes;(void)flags;return true; }
static unsigned held_pins;
int mm_pin(struct mm_pin *p) { p->ticket=++held_pins;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { (void)generation;p->ticket=0;held_pins--;return 0; }
static char cookie[16];
static unsigned cookie_reserves,cookie_releases;
void *vmm_reserve_mmio(uint32_t bytes) { (void)bytes;cookie_reserves++;return cookie; }
/* fx-kmod K2 (KM10.5): the family module's exit gives the platform window back (*_mesa_module_release). */
void vmm_release_mmio(void *window,uint32_t bytes) { assert(window==cookie && bytes);cookie_releases++; }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner) { (void)owner;return malloc(bytes); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner) { (void)bytes;(void)owner;free(p); }
/* render3d.c is linked (round 6); the DRM-only service runs no software job. */
int render3d_scalar_slice(const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],
                          struct render3d_job *j,const struct render3d_host *h) { (void)q;(void)r;(void)j;(void)h;abort(); }
/* drivers/fbdev.c: the presenter mutex; refused sections return before it. */
int fbdev_render3d_enter(uint32_t generation) {
    if(refuse || generation!=engine_model.fb.generation)return -EBUSY;
    assert(holder!=me);
    pthread_mutex_lock(&presenter);holder=me;sections_entered++;return 0;
}
void fbdev_render3d_leave(void) { assert(holder==me);holder=0;pthread_mutex_unlock(&presenter); }

/* ---- the Linux v3.3 nouveau port (mesa/port.c), modelled through its io ---- */
struct nv_mesa { const struct nv_mesa_io *io; uint32_t sequence; };
int nv_mesa_create(const struct nv_mesa_io *io,const struct nv_mesa_config *c,struct nv_mesa **out) {
    (void)c;struct nv_mesa *m=io->alloc(io->ctx,sizeof(*m));if(!m)return -ENOMEM;
    m->io=io;m->sequence=0;
    /* nouveau_load: PFIFO reinitialised with its own channels, PGRAPH reset. */
    io->write(io->ctx,PFIFO_CACHES,0x11);io->write(io->ctx,PFIFO_PUSH0,0x11);
    (void)io->bus_master(io->ctx,1);
    port_live++;
    *out=m;return 0;
}
int nv_mesa_destroy(struct nv_mesa *m) {
    m->io->write(m->io->ctx,PFIFO_CACHES,0);m->io->write(m->io->ctx,PFIFO_PUSH0,0);
    m->io->free(m->io->ctx,m);assert(port_live);port_live--;return 0;
}
static int submit(struct nv_mesa *m,uint32_t word) {
    /* A pushbuf through the port's channel: the DMA put, then the fence. */
    m->io->write(m->io->ctx,PFIFO_PUSH0,0x11u|(word<<8));
    m->io->write(m->io->ctx,PFIFO_CACHES,0x11u|(++m->sequence<<8));
    if(m->io->read(m->io->ctx,PFIFO_CACHES)!=(0x11u|(m->sequence<<8)))return -EIO;
    return m->io->read(m->io->ctx,PGRAPH_STATUS)?-EBUSY:0;
}
int nv_mesa_wire(struct nv_mesa *m,uint32_t command,void *record,uint32_t bytes) { (void)record;(void)bytes;return submit(m,command); }
int nv_mesa_control(struct nv_mesa *m,uint32_t command,void *payload,uint32_t bytes) { return nv_mesa_wire(m,command,payload,bytes); }
/* fx-q3cpu round 5: CONTROL_REF and the reply size reach the same model. */
int nv_mesa_control_ref(struct nv_mesa *m,uint32_t command,void *argument,uint32_t argument_bytes,uint32_t data_address,
                        uint32_t data_bytes,const struct nv_mesa_user *user) {
    (void)data_address;(void)data_bytes;(void)user;return nv_mesa_wire(m,command,argument,argument_bytes);
}
uint32_t nv_mesa_reply_bytes(uint32_t command,const void *record,uint32_t bytes) { (void)command;(void)record;(void)bytes;return 0; }
int nv_mesa_swap(struct nv_mesa *m) { return submit(m,0xa); }
int nv_mesa_present(struct nv_mesa *m) { return submit(m,0xb); }
/* fx-gpuhist round 24: the window present (nv2d/mesa_owner.c present_window) reaches the same model. */
int nv_mesa_present_window(struct nv_mesa *m,uint32_t back,const uint32_t (*rect)[6],unsigned count) {
    (void)back;(void)rect;(void)count;return submit(m,0xc);
}
/* fx-gpuhist round 26: the CPU copy of a 16-bit frame of the other layout (nv2d/mesa_owner.c convert_present); the model has
 * no 5:5:5 desktop, so only the link is needed. */
int nv_mesa_present_cpu(struct nv_mesa *m,uint32_t back,const uint32_t (*rect)[6],unsigned count,nv_mesa_cpu_copy copy,void *ctx) {
    (void)back;(void)rect;(void)count;(void)copy;(void)ctx;return submit(m,0xd);
}
int nv_mesa_poll(struct nv_mesa *m) { return m->io->read(m->io->ctx,0x100u)==UINT32_MAX?-EIO:0; /* NV03_PMC_INTR_0 */ }
void nv_mesa_get_stats(const struct nv_mesa *m,struct nv_mesa_stats *s) { (void)m;memset(s,0,sizeof(*s)); }

/* ---- a presenter user: LeaveVT/setup or the cursor of the 2D owner ---- */
static void presenter_request(unsigned i) {
    pthread_mutex_lock(&presenter);holder=me;
    if(section_owner)overlaps++;
    section_owner=me;
    uint32_t saved[2]={registers_model[PFIFO_CACHES/4],registers_model[PFIFO_PUSH0/4]};
    for(unsigned k=0;k<3;k++) {
        uint32_t v=0xd0000000u|(i<<8)|k;
        write_model(NULL,PFIFO_CACHES,v);
        sched_yield();
        if(read_model(NULL,PFIFO_CACHES)!=v)overlaps++;
    }
    write_model(NULL,PFIFO_CACHES,saved[0]);write_model(NULL,PFIFO_PUSH0,saved[1]);
    section_owner=0;holder=0;pthread_mutex_unlock(&presenter);
}
static void *desktop(void *arg) { (void)arg;me=1;for(unsigned i=0;i<ITERATIONS;i++)presenter_request(i);return NULL; }

static struct render3d_service *service;
static bool alive(uint32_t pid,uint32_t token,uint32_t generation) { (void)pid;(void)token;(void)generation;return true; }
static struct fb_device fb;
static struct ciuki_w32_render3d_args base={.action=CIUKI_R3D_DRM,.width=64,.height=64,.format=32,.levels=24,.generation=GEN,.token=4};
static int dispatch(unsigned kind,void *data,uint32_t bytes) {
    struct ciuki_w32_render3d_args a=base;a.kind=kind;a.format=0;a.resource=kind==CIUKI_DRM_CONTROL?5u:0;a.bytes=bytes;
    return drm_dispatch(service,10,&a,data,bytes,&fb,true);
}
static void *mesa(void *arg) {
    me=(int)(intptr_t)arg;
    for(unsigned i=0;i<ITERATIONS;i++) {
        uint32_t record[4]={i,(unsigned)me,0,0};
        assert(!dispatch(CIUKI_DRM_CONTROL,record,sizeof(record)));
        assert(!dispatch(CIUKI_DRM_PRESENT,NULL,0));
        drm_reap(service,alive); /* the dispatcher's poll of the live client */
        assert(!service->quarantined);
    }
    return NULL;
}
static bool presenter_free(void) {
    if(pthread_mutex_trylock(&presenter))return false;
    pthread_mutex_unlock(&presenter);return holder==0;
}
static void *host_alloc(void *ctx,size_t n) { (void)ctx;return calloc(1,n); }
static void host_free(void *ctx,void *p) { (void)ctx;free(p); }
static uint64_t host_now(void *ctx) { (void)ctx;return ++clock_model; }
static void setup(void) {
    heap_model=calloc(1,VRAM);assert(heap_model);
    engine_model=(struct nv2d){.active=true,.cpu_safe=true,.touched=true,.device=0x0110,.architecture=0x10};
    engine_model.io=(struct nv2d_io){0,read_model,write_model,read8_model,write8_model,now_model,delay_model,drain_model,valid_model};
    engine_model.fb=(struct fb_device){.generation=GEN,.width=640,.height=480,.bpp=32,.pitch=2560,.size=640*480*4};
    fb=engine_model.fb;
    me=9;
    /* The self-test's hardware probe: one section, then the take-back. */
    assert(!nv2d_mesa_probe(GEN) && platform.qualified && restarts==1 && !engine_model.lent);
    assert(sections_entered==1 && !unlocked && presenter_free());
    service=calloc(1,sizeof(*service));assert(service);
    struct render3d_host h={.alloc=host_alloc,.free=host_free,.now_us=host_now};
    assert(!render3d_nouveau_backend()->attach(service,&h,GEN));
    unlocked=overlaps=accesses=sections_entered=0;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true) && service->drm && a.context);
    base.context=a.context;
    assert(sections_entered==1 && !unlocked && engine_model.lent && platform.loaded && presenter_free());
    unlocked=overlaps=accesses=sections_entered=0;
}
static void teardown(void) {
    me=9;unsigned before=restarts;
    /* fx-kmod K2 (KM10.5): NVIDIA.CKM's real exit release keeps the cookie range while a heap is held. */
    bool held=platform.heap!=NULL;
    nv2d_mesa_module_release();assert(held ? !cookie_releases : cookie_releases==cookie_reserves);
    assert(!drm_close_service(service) && !service->drm && !platform.loaded && !engine_model.lent);
    assert(restarts==before+1 && !unlocked && presenter_free());
    /* round 6: the clean close released the heap claim, the pages and bus mastering */
    assert(!heap_live && heap_releases==heap_claims && !live_pages && !held_pins && !(pci_command&4u));
    assert(!engine_model.port_stop);
    /* After the close no heap is held: the range goes back once, then nothing. */
    assert(!platform.heap && cookie_reserves<=1);
    nv2d_mesa_module_release();assert(cookie_releases==cookie_reserves && !platform.cookie);
    nv2d_mesa_module_release();assert(cookie_releases==cookie_reserves);
    free(service);free(heap_model);
}
static void concurrent(void) {
    pthread_t t[3];
    assert(!pthread_create(&t[0],0,desktop,0));
    assert(!pthread_create(&t[1],0,mesa,(void *)(intptr_t)2));
    assert(!pthread_create(&t[2],0,mesa,(void *)(intptr_t)3));
    for(unsigned i=0;i<3;i++)assert(!pthread_join(t[i],0));
    fprintf(stderr,"concurrent: accesses=%u sections=%u unlocked=%u overlaps=%u\n",accesses,sections_entered,unlocked,overlaps);
    assert(!unlocked && !overlaps);
    assert(sections_entered==2u*3u*ITERATIONS);
    assert(!service->quarantined && platform.owner.ready && !platform.lost && presenter_free());
}
static void refused(void) {
    me=2;uint32_t record[4]={0};
    refuse=1;
    assert(dispatch(CIUKI_DRM_CONTROL,record,sizeof(record))==-EBUSY);
    assert(dispatch(CIUKI_DRM_PRESENT,NULL,0)==-EBUSY);
    drm_reap(service,alive); /* a refused poll is skipped */
    assert(!service->quarantined);
    me=9;assert(drm_close_service(service)==-EBUSY && service->drm && platform.loaded && engine_model.lent);
    assert(!accesses && !sections_entered && !service->quarantined && service->admission && platform.owner.ready &&
        !platform.lost && presenter_free());
    refuse=0;me=2;
    assert(!dispatch(CIUKI_DRM_PRESENT,NULL,0));
    assert(sections_entered==1 && !unlocked && presenter_free());
}

/* ---- round 6: the DOS hand-off ---- */
/* engine.c stop while lent (nv2d_test.c lent_stop runs the real one): the
 * port's owner stop under the presenter, then the PFIFO-off proof. */
static int mode_change_stop(void) {
    pthread_mutex_lock(&presenter);holder=me;
    int e=0;
    if(engine_model.lent) {
        if(!engine_model.port_stop || engine_model.port_stop(engine_model.port_ctx) || engine_model.lent) e=-EBUSY;
        else {
            engine_model.port_stop=NULL;engine_model.port_ctx=NULL;
            write_model(NULL,PFIFO_PUSH0,0);write_model(NULL,PFIFO_CACHES,0);
            if(read_model(NULL,PFIFO_PUSH0) || read_model(NULL,PFIFO_CACHES) || read_model(NULL,PGRAPH_STATUS)) e=-EIO;
        }
    }
    holder=0;pthread_mutex_unlock(&presenter);
    return e;
}
/* The mode set's 2D start in the new generation (nv2d_engine_init, DM9). */
static void mode_set(uint32_t generation) {
    pthread_mutex_lock(&presenter);holder=me;
    assert(!engine_model.lent && !engine_model.active);
    engine_model.fb.generation=generation;fb.generation=generation;
    write_model(NULL,PFIFO_CACHES,1);write_model(NULL,PFIFO_PUSH0,1);
    engine_model.active=true;
    holder=0;pthread_mutex_unlock(&presenter);
}
static atomic_int stop_done;
static atomic_uint mesa_ok,mesa_refused;
static void *mesa_until_stopped(void *arg) {
    me=(int)(intptr_t)arg;
    for(unsigned i=0;i<4u*ITERATIONS;i++) {
        uint32_t record[4]={i,(unsigned)me,0,0};
        int a=dispatch(CIUKI_DRM_CONTROL,record,sizeof(record)),b=dispatch(CIUKI_DRM_PRESENT,NULL,0);
        drm_reap(service,alive);
        if(!a && !b) mesa_ok++; else mesa_refused++;
        assert(!service->quarantined);
        if(stop_done && i>=ITERATIONS) break;
    }
    return NULL;
}
static void *mode_changer(void *arg) {
    (void)arg;me=4;
    unsigned refusals=0;
    while(mesa_ok<ITERATIONS/4u) sched_yield();   /* the clients are drawing */
    for(;;) {
        int e=mode_change_stop();
        if(!e) break;
        assert(e==-EBUSY);refusals++;               /* a request at work: the mode set retries */
        if(refusals>100000u) { fprintf(stderr,"handoff: the stop never succeeded\n"); abort(); }
        assert(engine_model.lent && platform.loaded && heap_live && service->drm);
        sched_yield();
    }
    stop_done=1;
    fprintf(stderr,"handoff: stop refused %u times while a request was at work\n",refusals);
    return NULL;
}
static void handoff(void) {
    unsigned restarts_before=restarts;
    pthread_t t[3];
    assert(!pthread_create(&t[0],0,mesa_until_stopped,(void *)(intptr_t)2));
    assert(!pthread_create(&t[1],0,mesa_until_stopped,(void *)(intptr_t)3));
    assert(!pthread_create(&t[2],0,mode_changer,0));
    for(unsigned i=0;i<3;i++)assert(!pthread_join(t[i],0));
    fprintf(stderr,"handoff: accesses=%u sections=%u unlocked=%u overlaps=%u ok=%u refused=%u\n",accesses,
            sections_entered,unlocked,overlaps,mesa_ok,mesa_refused);
    /* No register access outside the presenter, no presenter re-entry (the
     * model's presenter asserts it), no take-back inside the stop. */
    assert(!unlocked && !overlaps && restarts==restarts_before && presenter_free());
    /* The client closed, the port unloaded, everything of it released. */
    assert(!service->drm && !service->admission && !service->quarantined && !platform.consumer);
    assert(!platform.loaded && !port_live && !engine_model.lent && !engine_model.port_stop);
    assert(!heap_live && heap_releases==heap_claims && !live_pages && !held_pins && !(pci_command&4u));
    assert(!platform.qualified && platform.ended && !platform.owner.ready && !platform.lost);
    /* PFIFO off as the 2D stop's proof left it. */
    assert(!registers_model[PFIFO_PUSH0/4] && !registers_model[PFIFO_CACHES/4]);
    /* Restore: nothing of the old generation is reused. */
    struct render3d_host h={.alloc=host_alloc,.free=host_free,.now_us=host_now};
    me=9;
    assert(render3d_nouveau_backend()->attach(service,&h,GEN)==-ENODEV);
    mode_set(GEN+1u);
    assert(render3d_nouveau_backend()->attach(service,&h,GEN+1u)==-ENODEV);  /* owner_stopped: not qualified */
    unsigned claims_before=heap_claims;
    assert(!nv2d_mesa_probe(GEN+1u) && platform.qualified && !platform.ended && engine_model.active);
    assert(heap_claims==claims_before+1 && !heap_live);   /* the probe claimed and released the new mode's heap */
    assert(!render3d_nouveau_backend()->attach(service,&h,GEN+1u) && platform.consumer==service);
    base.generation=GEN+1u;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true) && service->drm && a.context);
    base.context=a.context;
    assert(platform.loaded && heap_live && engine_model.lent && engine_model.port_stop);
    me=2;assert(!dispatch(CIUKI_DRM_PRESENT,NULL,0));
    assert(!unlocked && presenter_free());
}
static void handoff_refused(void) {
    me=4;unsigned before=accesses;
    /* A request at work (drm.c drm_use passed, its section not entered). */
    __atomic_add_fetch(&service->drm_users,1,__ATOMIC_SEQ_CST);
    assert(mode_change_stop()==-EBUSY);
    __atomic_sub_fetch(&service->drm_users,1,__ATOMIC_SEQ_CST);
    /* A CLOSE, an OPEN or a teardown holds the service's exclusion. */
    assert(render3d_drm_exclude(service));
    assert(mode_change_stop()==-EBUSY);
    render3d_drm_unexclude(service);
    /* The probe at work. */
    platform.probing=true;assert(mode_change_stop()==-EBUSY);platform.probing=false;
    /* Nothing touched: the client and the port live, lent, the heap held. */
    assert(accesses==before && service->drm && service->admission && platform.loaded && port_live && heap_live);
    assert(engine_model.lent && engine_model.port_stop && (pci_command&4u) && !platform.lost && presenter_free());
    /* The qualification of the generation ended with the first stop. */
    assert(!platform.qualified && platform.ended && !platform.owner.ready);
    /* The retry once nothing is at work succeeds. */
    assert(!mode_change_stop() && !service->drm && !platform.loaded && !heap_live && !engine_model.lent);
}
static void handoff_lost(void) {
    me=2;
    /* The poll finds the device gone: quarantine, the port is lost. */
    registers_model[0x100u/4]=UINT32_MAX;
    drm_reap(service,alive);
    registers_model[0x100u/4]=0;
    assert(service->quarantined && platform.lost && service->drm && platform.loaded && engine_model.lent);
    me=4;unsigned before=accesses,pages=live_pages;
    assert(!mode_change_stop());
    /* The engines back to the 2D owner, nothing of the port called: only
     * the 2D stop's PFIFO-off proof touched registers. */
    assert(accesses==before+5u && !engine_model.lent && !(pci_command&4u));
    /* Retained for the boot: the client, the port's memory, the heap claim. */
    assert(service->drm && service->quarantined && !service->admission && platform.loaded && port_live);
    assert(heap_live && live_pages==pages && held_pins && !platform.qualified);
    struct render3d_host h={.alloc=host_alloc,.free=host_free,.now_us=host_now};
    me=9;mode_set(GEN+1u);
    assert(nv2d_mesa_probe(GEN+1u)==-EACCES && render3d_nouveau_backend()->attach(service,&h,GEN+1u)==-ENODEV);
    assert(!unlocked && presenter_free());
}

int main(int argc,char **argv) {
    assert(argc==2);
    setup();
    if(!strcmp(argv[1],"concurrent"))concurrent();
    else if(!strcmp(argv[1],"refused"))refused();
    else if(!strcmp(argv[1],"probe")) { }
    else if(!strcmp(argv[1],"handoff"))handoff();
    else if(!strcmp(argv[1],"handoff_refused")) { handoff_refused(); fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]); return 0; }
    else if(!strcmp(argv[1],"handoff_lost")) { handoff_lost(); fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]); return 0; }
    else return 2;
    teardown();
    fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]);
    return 0;
}
