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
 * unload run in one section and the take-back after it). No guest, no image. */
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
#include "src/kernel/drivers/video/nv2d/mesa_platform.c"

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
/* engine.c stop: cursor hide, idle, PFIFO caches off; then lent. */
int nv2d_mesa_stop(void) {
    write_model(NULL,PFIFO_PUSH0,0);write_model(NULL,PFIFO_CACHES,0);
    engine_model.active=false;engine_model.cpu_safe=true;engine_model.lent=true;return 0;
}
void nv2d_mesa_unlend(void) { engine_model.lent=false; }
/* fbdev_accel_probe: the take-back probes under the presenter itself. */
int nv2d_mesa_restart(void) {
    engine_model.lent=false;
    assert(holder!=me); /* never from inside a section: the presenter is not recursive */
    pthread_mutex_lock(&presenter);holder=me;
    write_model(NULL,PFIFO_CACHES,1);write_model(NULL,PFIFO_PUSH0,1);
    engine_model.active=true;restarts++;
    holder=0;pthread_mutex_unlock(&presenter);
    return 0;
}
volatile uint8_t *nv2d_mesa_heap(uint32_t first,uint32_t bytes) { (void)first;(void)bytes;return heap_model; }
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
void *vmm_reserve_mmio(uint32_t bytes) { (void)bytes;return cookie; }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner) { (void)owner;return malloc(bytes); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner) { (void)bytes;(void)owner;free(p); }
void render3d_init(struct render3d_service *s,const struct render3d_host *h,uint32_t gen,const struct render3d_backend *b,void *d,struct render3d_extent heap) {
    memset(s,0,sizeof(*s));s->host=*h;s->generation=gen;s->backend=b;s->device=d;
    s->heap_first=heap.first;s->heap_end=heap.first+heap.bytes;s->admission=true;
}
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
    *out=m;return 0;
}
int nv_mesa_destroy(struct nv_mesa *m) {
    m->io->write(m->io->ctx,PFIFO_CACHES,0);m->io->write(m->io->ctx,PFIFO_PUSH0,0);
    m->io->free(m->io->ctx,m);return 0;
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
    struct render3d_host h={.alloc=host_alloc,.free=host_free};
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
    assert(!drm_close_service(service) && !service->drm && !platform.loaded && !engine_model.lent);
    assert(restarts==before+1 && !unlocked && presenter_free());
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

int main(int argc,char **argv) {
    assert(argc==2);
    setup();
    if(!strcmp(argv[1],"concurrent"))concurrent();
    else if(!strcmp(argv[1],"refused"))refused();
    else if(!strcmp(argv[1],"probe")) { }
    else return 2;
    teardown();
    fprintf(stderr,"nv2d mesa lock %s: PASS\n",argv[1]);
    return 0;
}
