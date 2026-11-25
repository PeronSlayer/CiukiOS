/* SPDX-License-Identifier: GPL-2.0-only
 * mesalock: serialisation of the Radeon CP, its PCI GART pages and the 2D
 * registers it saves and restores (saved_2d) between the 2D owner (whose
 * requests the fbdev presenter serialises) and the Mesa radeon DRM operations
 * (radeon2d/mesa_owner.c over mesa_platform.c), which the display worker
 * issues without the presenter. The real platform, client and dispatcher run
 * against one host chip; the Linux v4.4 CP transport and verifier are
 * replaced by models that program the shared register file through the
 * platform's own io exactly where the port does (CP begin/start/idle/stop,
 * ring tail, scratch read-back). fbdev_render3d_enter/leave/yield are the
 * presenter mutex as in drivers/fbdev.c.
 *
 * Every register access must come from the thread holding the presenter; a
 * desktop 2D request must find the 2D registers it wrote unchanged until it
 * ends. Scenarios: concurrent (one desktop 2D producer and two Mesa
 * submitters), refused (a refused section touches nothing and costs no
 * quarantine), fault (a CP timeout inside a section quarantines and releases
 * the presenter), open (OPEN, whose heap clear yields the presenter, and
 * CLOSE each run in one section). No guest, no image. */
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
_Alignas(4096) static unsigned char physical_ram[2u*1024u*1024u];
#define V2P(p) ((uint32_t)((unsigned char *)(p)-physical_ram)+0x100000u)
#define P2V(p) ((void *)(physical_ram+((p)-0x100000u)))
static uint16_t pci_command=2;
void klog(const char *fmt,...) { (void)fmt; }
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t flags) { (void)flags; }
static void outl(uint16_t port,uint32_t value) { (void)port;(void)value; }
static uint16_t cpu_inw(uint16_t port) { (void)port;return pci_command; }
static void cpu_outw(uint16_t port,uint16_t value) { (void)port;pci_command=value; }
#include "src/kernel/drivers/video/radeon2d/mesa_platform.c"

#define GEN 7u
#define ITERATIONS 200u
#define HEAP_FIRST 0x100000u
#define HEAP_BYTES (4u*1024u*1024u)
#define SCRATCH 0x15e0u /* RADEON_SCRATCH_REG0: the port's fence read-back */
static struct radeon_engine engine_model;
static struct radeon3d_device device3d;
static struct pci_func pci_model={.device=0x5144}; /* R100 QD, drm_pciids.h */
static struct vfs vfs_model;
static uint8_t *heap;
static uint32_t registers_model[RADEON_REGSIZE/4];
static _Thread_local int me;
static _Atomic int holder,section_owner;
static atomic_uint unlocked,overlaps,accesses,sections_entered;
static pthread_mutex_t presenter=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t chip=PTHREAD_MUTEX_INITIALIZER;
static int refuse,stuck;
static unsigned next_pfn,held_pins;
static atomic_uint allocations;

static void access_check(void) { accesses++; if(holder!=me)unlocked++; }
static uint32_t read_model(void *ctx,uint32_t reg) {
    (void)ctx;access_check();
    pthread_mutex_lock(&chip);uint32_t v=registers_model[reg/4];pthread_mutex_unlock(&chip);
    return v;
}
static void write_model(void *ctx,uint32_t reg,uint32_t value) {
    (void)ctx;access_check();
    pthread_mutex_lock(&chip);registers_model[reg/4]=value;pthread_mutex_unlock(&chip);
    sched_yield();
}
static atomic_ullong clock_model;
static uint64_t now_model(void *ctx) { (void)ctx;return ++clock_model; }
static int delay_model(void *ctx,uint32_t us) { (void)ctx;(void)us;return 0; }
static void drain_model(void *ctx) { (void)ctx; }
void radeon_engine_quarantine(struct radeon_engine *s,const char *reason) {
    assert(s==&engine_model && reason);s->active=false;s->quarantined=true;s->cpu_safe=false;
    write_model(NULL,0x0060,0); /* engine.c: the cursor hide */
}
int radeon_engine_idle(struct radeon_engine *s) { assert(s==&engine_model);(void)read_model(NULL,0x1740);s->cpu_safe=true;return 0; }
int radeon_mesa_display_write_byte(unsigned reg,uint8_t value) { write_model(NULL,reg&~3u,value);return 0; }
volatile uint8_t *radeon3d_owner_heap(uint32_t generation,struct render3d_extent *h,struct radeon_engine **e,struct vfs **v) {
    if(generation!=GEN)return NULL;
    *h=(struct render3d_extent){HEAP_FIRST,HEAP_BYTES};*e=&engine_model;*v=&vfs_model;return heap;
}
void radeon3d_owner_bind_mesa(struct radeon_mesa_owner *o) { device3d.mesa_owner=o; }
const struct pci_func *display_driver_owner(void) { return &pci_model; }
uint32_t pmm_alloc_contig(uint32_t pages) {
    if(next_pfn+pages>512)return 0;
    unsigned first=next_pfn;next_pfn+=pages;return 0x100000+first*4096;
}
void pmm_free(uint32_t phys) { (void)phys; }
void pmm_free_owned(uint32_t phys,enum mm_owner owner) { (void)phys;(void)owner; }
uint32_t vmm_kernel_pte(uint32_t va) { return (va-(uint32_t)(uintptr_t)physical_ram+0x100000u)|PTE_P|PTE_W; }
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags) { (void)phys;(void)bytes;(void)flags;return true; }
int mm_pin(struct mm_pin *p) { p->ticket=++held_pins;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { (void)generation;assert(p->ticket);p->ticket=0;held_pins--;return 0; }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner) { (void)owner;void *p=malloc(bytes);if(p)allocations++;return p; }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner) { (void)bytes;(void)owner;allocations--;free(p); }
int vfs_table_init(struct vfs *v,struct vfs_table *table,unsigned drive) { (void)v;(void)table;(void)drive;return 0; }
void vfs_table_destroy(struct vfs_table *table) { (void)table; }
int vfs_open(struct vfs_table *table,const char *path,unsigned flags,enum vfs_share share,uint8_t attr) {
    (void)table;(void)flags;(void)share;(void)attr;assert(strstr(path,"R100_cp.bin"));return 3;
}
int vfs_read(struct vfs_table *table,int fd,void *data,size_t bytes,size_t *done) { (void)table;(void)fd;memset(data,0,bytes);*done=bytes;return 0; }
int vfs_close(struct vfs_table *table,int fd) { (void)table;(void)fd;return 0; }
/* drivers/fbdev.c: the presenter mutex; refused sections return before it. */
int fbdev_render3d_enter(uint32_t generation) {
    if(refuse || generation!=engine_model.fb.generation)return -EBUSY;
    pthread_mutex_lock(&presenter);holder=me;sections_entered++;return 0;
}
void fbdev_render3d_leave(void) { assert(holder==me);holder=0;pthread_mutex_unlock(&presenter); }
void fbdev_render3d_yield(void) {
    assert(holder==me);holder=0;pthread_mutex_unlock(&presenter);sched_yield();
    pthread_mutex_lock(&presenter);holder=me;
}
bool fbdev_render3d_interrupted(void) { return false; }

/* ---- the Linux v4.4 CP transport (mesa/transport.c), modelled ---- */
struct radeon_mesa_cp { struct radeon_mesa_io io; void *gart; uint32_t gart_bus; uint32_t fence; bool running, suspended; };
struct radeon_mesa_cp *radeon_mesa_cp_create(const struct radeon_mesa_io *io,const struct radeon_mesa_chip *chip,const void *fw,size_t bytes) {
    (void)chip;(void)fw;(void)bytes;
    struct radeon_mesa_cp *c=io->alloc(io->ctx,sizeof(*c));if(!c)return NULL;
    memset(c,0,sizeof(*c));c->io=*io;
    c->gart=io->dma_alloc(io->ctx,RADEON_MESA_GART_BYTES,&c->gart_bus);
    if(!c->gart){io->free(io->ctx,c);return NULL;}
    return c;
}
int radeon_mesa_cp_begin(struct radeon_mesa_cp *c) {
    /* radeon_cp_init_ring_buffer/radeon_do_cp_start: ring base, the 2D
     * defaults the CP rewrites, then CP_CSQ_CNTL. */
    c->io.write(c->io.ctx,0x0700,c->gart_bus);
    c->io.write(c->io.ctx,0x16e0,0xc0ffee00u); /* DEFAULT_PITCH_OFFSET */
    c->io.write(c->io.ctx,0x146c,0x12345678u); /* DP_GUI_MASTER_CNTL */
    c->io.write(c->io.ctx,0x0740,0x10000000u);c->running=true;return 0;
}
int radeon_mesa_cp_submit(struct radeon_mesa_cp *c,const uint32_t *w,unsigned n,const struct radeon_mesa_dma *d,unsigned nd) {
    (void)d;(void)nd;
    c->io.write(c->io.ctx,0x16e0,0xd5d5d500u|(n&0xff));   /* the stream reprograms the 2D state */
    c->io.write(c->io.ctx,0x142c,w && n?w[0]:0);
    c->io.write(c->io.ctx,0x0714,++c->fence);             /* CP_RB_WPTR */
    if(stuck)return -EBUSY;                               /* radeon_do_wait_for_idle: -EBUSY on timeout */
    c->io.write(c->io.ctx,SCRATCH,c->fence);
    return c->io.read(c->io.ctx,SCRATCH)==c->fence?0:-EIO;
}
int radeon_mesa_cp_gart_write(struct radeon_mesa_cp *c,uint32_t at,const void *data,uint32_t bytes) {
    memcpy((uint8_t *)c->gart+RADEON_MESA_HEAP_OFFSET+at,data,bytes);c->io.barrier(c->io.ctx);return 0;
}
/* fx-q3cpu round 6: the one-copy GART write of CONTROL_REF. */
int radeon_mesa_cp_gart_write_user(struct radeon_mesa_cp *c,uint32_t at,const struct radeon_mesa_user *u,uint32_t address,uint32_t bytes) {
    int e=bytes && u->read(u->ctx,(uint8_t *)c->gart+RADEON_MESA_HEAP_OFFSET+at,address,bytes)?-EFAULT:0;
    c->io.barrier(c->io.ctx);return e;
}
int radeon_mesa_cp_idle(struct radeon_mesa_cp *c) {
    if(stuck)return -EBUSY;
    return c->io.read(c->io.ctx,0x0e40)&0x80000000u?-EBUSY:0; /* RBBM_STATUS */
}
/* fx-legacydrm: never reached without a claimed line (below). */
int radeon_mesa_cp_irq_init(struct radeon_mesa_cp *c,struct dri1_device *v,const struct dri1_platform *p,unsigned slot) {
    (void)c;(void)v;(void)p;(void)slot;return -EOPNOTSUPP;
}
int radeon_mesa_cp_irq_install(struct radeon_mesa_cp *c,unsigned irq) { (void)c;(void)irq;return -EOPNOTSUPP; }
int radeon_mesa_cp_wait_vblank(struct radeon_mesa_cp *c,struct dri1_wait_vblank *w) { (void)c;(void)w;return -EOPNOTSUPP; }
unsigned radeon_mesa_cp_irq(const struct radeon_mesa_cp *c) { (void)c;return 0; }
/* fx-legacydrm round 3: radeon_suspend masks every interrupt; the resume's
 * radeon_do_resume_cp rewrites the ring base and, through its engine reset
 * and ring initialisation, the 2D defaults (modelled as begin does). */
int radeon_mesa_cp_suspend(struct radeon_mesa_cp *c) {
    if(c->suspended)return -EINVAL;
    c->io.write(c->io.ctx,0x0040,0);c->suspended=true;return 0;
}
int radeon_mesa_cp_resume(struct radeon_mesa_cp *c) {
    if(!c->suspended)return -EINVAL;
    c->io.write(c->io.ctx,0x0700,c->gart_bus);
    c->io.write(c->io.ctx,0x16e0,0xc0ffee00u);
    c->io.write(c->io.ctx,0x146c,0x12345678u);
    c->suspended=false;return 0;
}
/* fx-legacydrm: the kernel IRQ glue (drm/dri1_irq_kernel.c): no firmware-
 * proven route in this model, so the module keeps its no-IRQ path. */
const struct dri1_platform dri1_kernel_platform;
int dri1_kernel_claim(unsigned slot,const struct pci_func *f,const char *owner) { (void)slot;(void)f;(void)owner;return -ENODEV; }
int dri1_kernel_bind(unsigned slot,struct dri1_device *d) { (void)slot;(void)d;return 0; }
int dri1_kernel_release(unsigned slot) { (void)slot;return 0; }
int radeon_mesa_cp_destroy(struct radeon_mesa_cp *c) {
    if(!c)return 0;
    c->io.write(c->io.ctx,0x0740,0);                      /* CP_CSQ_CNTL off */
    c->io.write(c->io.ctx,0x16e0,0x0bad0000u);            /* lastclose's engine reset */
    c->io.dma_free(c->io.ctx,c->gart,RADEON_MESA_GART_BYTES,c->gart_bus);
    c->io.free(c->io.ctx,c);return 0;
}
/* ---- the Linux v4.4 verifier (mesa/verifier.c), modelled through the host ---- */
struct radeon_mesa { struct radeon_mesa_host h; struct radeon_mesa_config c; };
struct radeon_mesa *radeon_mesa_create(const struct radeon_mesa_host *h,const struct radeon_mesa_config *c) {
    struct radeon_mesa *m=h->alloc(h->ctx,sizeof(*m));if(m){m->h=*h;m->c=*c;}return m;
}
void radeon_mesa_destroy(struct radeon_mesa *m) { if(m)m->h.free(m->h.ctx,m); }
int radeon_mesa_control(struct radeon_mesa *m,unsigned cmd,const void *data,uint32_t bytes,struct radeon_mesa_result *r) {
    (void)cmd;(void)bytes;
    uint32_t words[4]={0xc0001000u,1,2,3};
    int e=m->h.gart_write(m->h.ctx,0,data,4);
    if(!e)e=m->h.submit(m->h.ctx,words,4,NULL,0);
    if(!e)e=m->h.idle(m->h.ctx);
    memset(r,0,sizeof(*r));return e;
}
/* fx-q3cpu round 5: CONTROL_REF reaches the same modelled verifier. */
int radeon_mesa_control_ref(struct radeon_mesa *m,unsigned cmd,const void *argument,uint32_t argument_bytes,
                            uint32_t data_address,uint32_t data_bytes,const struct radeon_mesa_user *user,struct radeon_mesa_result *r) {
    (void)data_address;(void)data_bytes;(void)user;return radeon_mesa_control(m,cmd,argument,argument_bytes,r);
}
int radeon_mesa_transfer(struct radeon_mesa *m,uint32_t plane,uint32_t at,void *data,uint32_t bytes,int write) {
    (void)plane;return m->h.memory(m->h.ctx,m->c.texture+at,data,bytes,write);
}
int radeon_mesa_present(struct radeon_mesa *m,uint32_t offset,uint32_t pitch) {
    uint32_t words[3]={0xc0021c00u,offset,pitch};return m->h.submit(m->h.ctx,words,3,NULL,0);
}
void radeon_mesa_get_stats(const struct radeon_mesa *m,struct radeon_mesa_stats *s) { (void)m;memset(s,0,sizeof(*s)); }

/* ---- the render3d backend of radeon3d_owner.c, reduced to the DRM path ---- */
static bool qualification(void *d,uint32_t gen) { return d==&device3d && gen==GEN && device3d.mesa_owner && device3d.mesa_owner->ready; }
static void backend_quarantine(void *d) { (void)d;radeon_mesa_owner_lost(NULL); }
static const struct render3d_backend backend={.drm=&radeon_mesa_drm_driver,.qualified=qualification,
    .quarantine=backend_quarantine,.reserve=radeon_mesa_owner_reserve,.unreserve=radeon_mesa_owner_unreserve};

/* ---- the desktop: one 2D request under the presenter (fbdev accel op) ---- */
static void desktop_request(unsigned i) {
    pthread_mutex_lock(&presenter);holder=me;
    if(section_owner)overlaps++;
    section_owner=me;
    for(unsigned k=0;k<ARRAY_SIZE(saved_2d);k+=2) {
        uint32_t v=0xd0000000u|(i<<8)|k;
        write_model(NULL,saved_2d[k],v);
        sched_yield();
        if(read_model(NULL,saved_2d[k])!=v)overlaps++;
    }
    section_owner=0;holder=0;pthread_mutex_unlock(&presenter);
}
static void *desktop(void *arg) { (void)arg;me=1;for(unsigned i=0;i<ITERATIONS;i++)desktop_request(i);return NULL; }

static struct render3d_service *service;
static struct fb_device fb;
static struct ciuki_w32_render3d_args base={.action=CIUKI_R3D_DRM,.width=64,.height=64,.format=32,.levels=24,.generation=GEN,.token=4};
static int dispatch(unsigned kind,unsigned plane,uint32_t at,void *data,uint32_t bytes,unsigned resource) {
    struct ciuki_w32_render3d_args a=base;a.kind=kind;a.format=plane;a.resource=kind==CIUKI_DRM_CONTROL?resource:at;a.bytes=bytes;
    return drm_dispatch(service,10,&a,data,bytes,&fb,true);
}
static void *mesa(void *arg) {
    me=(int)(intptr_t)arg;
    for(unsigned i=0;i<ITERATIONS;i++) {
        uint32_t out=0x5a000000u|(i<<4)|(unsigned)me,back=0,command=i;
        uint32_t at=4096u*(unsigned)me;
        assert(!dispatch(CIUKI_DRM_UPLOAD,CIUKI_DRM_TEXTURE,at,&out,4,0));
        assert(!dispatch(CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,at,&back,4,0) && back==out);
        assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&command,4,1));
        assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0,0));
    }
    return NULL;
}
static bool presenter_free(void) {
    if(pthread_mutex_trylock(&presenter))return false;
    pthread_mutex_unlock(&presenter);return holder==0;
}
static void setup(void) {
    heap=calloc(1,HEAP_BYTES);assert(heap);
    engine_model=(struct radeon_engine){.active=true,.cpu_safe=true,.memory_location=0x00ffe000u};
    engine_model.io=(struct radeon_io){0,read_model,write_model,now_model,delay_model,drain_model};
    engine_model.fb=(struct fb_device){.generation=GEN,.width=640,.height=480,.bpp=32,.pitch=2560,.size=640*480*4};
    registers_model[0x0148/4]=0x00ffe000u;registers_model[0x0108/4]=0x08000000u;
    fb=engine_model.fb;
    me=9;holder=me; /* the owner record is prepared once, by the display owner */
    assert(!radeon_mesa_owner_prepare(GEN) && device3d.mesa_owner);
    holder=0;
    device3d.engine=&engine_model;
    service=calloc(1,sizeof(*service));assert(service);
    service->backend=&backend;service->device=&device3d;service->generation=GEN;service->admission=true;
    service->heap_first=HEAP_FIRST;service->heap_end=HEAP_FIRST+HEAP_BYTES;
    service->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    unlocked=overlaps=accesses=sections_entered=0;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true) && platform.cp && a.context);
    base.context=a.context;
    assert(sections_entered==1 && !unlocked && presenter_free());
    /* The CP's 2D defaults were given back before the section ended. */
    assert(registers_model[0x16e0/4]!=0xc0ffee00u && registers_model[0x146c/4]!=0x12345678u);
    unlocked=overlaps=accesses=sections_entered=0;
}
static void teardown(void) {
    me=9;
    assert(!drm_close_service(service) && !service->drm && !platform.cp && !platform.master);
    assert(!unlocked && presenter_free());
    assert(!radeon_mesa_owner_stop());
    free(service);free(heap);
    assert(!allocations);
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
    assert(dispatch(CIUKI_DRM_UPLOAD,CIUKI_DRM_TEXTURE,0,&data,4,0)==-EBUSY);
    assert(dispatch(CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,0,&data,4,0)==-EBUSY);
    assert(dispatch(CIUKI_DRM_CONTROL,0,0,&command,4,1)==-EBUSY);
    assert(dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0,0)==-EBUSY);
    me=9;assert(drm_close_service(service)==-EBUSY && service->drm && platform.cp);
    assert(!accesses && !sections_entered && !service->quarantined && service->admission && platform.owner.ready &&
        !engine_model.quarantined && presenter_free());
    refuse=0;me=2;
    assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0,0));
    assert(sections_entered==1 && !unlocked && presenter_free());
}
/* fx-legacydrm round 3 (lead decision 6): the display's power transaction
 * (the presenter held: no 3D section) suspends and resumes the module with
 * the client kept; the 2D registers mesalock restores are given back after
 * the resume's engine reset, and the client presents again afterwards. */
static void power(void) {
    me=9;holder=me;
    uint32_t pitch=registers_model[0x16e0/4],master=registers_model[0x146c/4];
    assert(radeon_mesa_owner_power(true)==-EINVAL);
    assert(!radeon_mesa_owner_power(false) && platform.suspended && platform.cp && !registers_model[0x0040/4]);
    assert(radeon_mesa_owner_power(false)==-EINVAL);
    registers_model[0x0700/4]=0;pci_command&=~4u;           /* the power loss */
    assert(!radeon_mesa_owner_power(true) && !platform.suspended && (pci_command&4u) && registers_model[0x0700/4]);
    assert(registers_model[0x16e0/4]==pitch && registers_model[0x146c/4]==master);
    holder=0;me=2;
    assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0,0) && !service->quarantined && platform.owner.ready);
    assert(!unlocked && presenter_free());
}
static void fault(void) {
    me=2;stuck=1;uint32_t command=1;
    assert(dispatch(CIUKI_DRM_CONTROL,0,0,&command,4,1)==-EBUSY); /* the CP's own timeout */
    assert(service->quarantined && !service->admission && !platform.owner.ready && engine_model.quarantined);
    assert(presenter_free() && !unlocked);
}

int main(int argc,char **argv) {
    assert(argc==2);
    setup();
    if(!strcmp(argv[1],"concurrent"))concurrent();
    else if(!strcmp(argv[1],"refused"))refused();
    else if(!strcmp(argv[1],"fault")) { fault();fprintf(stderr,"radeon mesa lock %s: PASS\n",argv[1]);return 0; }
    else if(!strcmp(argv[1],"open")) { }
    else if(!strcmp(argv[1],"power"))power();
    else return 2;
    teardown();
    fprintf(stderr,"radeon mesa lock %s: PASS\n",argv[1]);
    return 0;
}
