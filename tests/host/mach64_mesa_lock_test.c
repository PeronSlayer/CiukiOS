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
 * releases the presenter). No guest, no image. */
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
void klog(const char *fmt,...) { (void)fmt; }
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
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *owner,bool share) {
    assert(type==RES_MMIO && !share && strstr(owner,"mesa") && resource_model.state==RS_RELEASED);
    resource_model=(struct resource){.start=first,.end=end,.generation=11,.state=RS_CLAIMED};return 1;
}
const struct resource *registry_get(unsigned handle) { assert(handle==1);return &resource_model; }
int registry_activate(int h,gen_t gen) { assert(h==1 && gen==11);resource_model.state=RS_ACTIVE;return 0; }
int registry_quiesce(int h,gen_t gen,registry_idle_proof_fn proof) {
    assert(h==1 && gen==11);if(!proof(h,gen))return -EIO;resource_model.state=RS_QUIESCING;return 0;
}
int registry_release(int h,gen_t gen) { assert(h==1 && gen==11);resource_model.state=RS_RELEASED;return 0; }
void *vmm_reserve_mmio(uint32_t bytes) { (void)bytes;return vram; }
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
    pthread_mutex_lock(&presenter);holder=me;sections_entered++;return 0;
}
void fbdev_render3d_leave(void) { assert(holder==me);holder=0;pthread_mutex_unlock(&presenter); }
void fbdev_render3d_yield(void) {
    assert(holder==me);holder=0;pthread_mutex_unlock(&presenter);sched_yield();
    pthread_mutex_lock(&presenter);holder=me;
}
bool fbdev_render3d_interrupted(void) { return false; }
/* ---- the drm.git mach64 module (mesa/port.c), modelled through its host ---- */
struct mach64_mesa { struct mach64_mesa_host h; struct mach64_mesa_config c; struct mach64_mesa_stats st; };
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
int mach64_mesa_writable(unsigned reg) { return reg<MACH64_MESA_REGISTER_BYTES && !(reg&3u); }
static int ioctl_model(struct mach64_mesa *m,uint32_t word) {
    /* One pseudo-DMA stream: the 3D/2D context words, then idle, then the
     * owner restore (ATIMach64Sync), as port.c runs every ioctl. */
    int e=m->h.write(m->h.ctx,DST_OFF_PITCH,word);
    if(!e)e=m->h.write(m->h.ctx,DP_SRC,word^0xffu);
    if(!e && stuck) { m->st.faults++;return -EBUSY; } /* mach64_do_wait_for_idle */
    if(!e && m->h.read(m->h.ctx,0x738u)==UINT32_MAX)e=-EIO;
    if(!e && m->h.restore)e=m->h.restore(m->h.ctx);
    if(e)m->st.faults++;
    return e;
}
struct mach64_mesa *mach64_mesa_create(const struct mach64_mesa_host *h,const struct mach64_mesa_config *c) {
    struct mach64_mesa *m=h->alloc(h->ctx,sizeof(*m));if(!m)return NULL;
    memset(m,0,sizeof(*m));m->h=*h;m->c=*c;
    if(ioctl_model(m,0x1u)) { h->free(h->ctx,m);return NULL; }
    return m;
}
void mach64_mesa_destroy(struct mach64_mesa *m) { if(!m)return;(void)m->h.write(m->h.ctx,0x4a0u-0x400u,0);m->h.free(m->h.ctx,m); }
int mach64_mesa_control(struct mach64_mesa *m,unsigned cmd,void *data,uint32_t bytes,uint32_t *result) {
    (void)data;(void)bytes;*result=0;m->st.submissions++;return ioctl_model(m,0x30000u|cmd);
}
int mach64_mesa_idle(struct mach64_mesa *m) { return stuck?-EBUSY:m->h.read(m->h.ctx,0x738u)==UINT32_MAX?-EIO:0; }
int mach64_mesa_transfer(struct mach64_mesa *m,uint32_t plane,uint32_t at,void *data,uint32_t bytes,int write) {
    (void)plane;int e=mach64_mesa_idle(m);if(e)return e;
    return m->h.memory(m->h.ctx,m->c.texture+at,data,bytes,write);
}
void mach64_mesa_get_stats(const struct mach64_mesa *m,struct mach64_mesa_stats *s) { *s=m->st; }

/* ---- the desktop: one 2D request under the presenter (DDX accel op) ---- */
static void desktop_request(unsigned i) {
    pthread_mutex_lock(&presenter);holder=me;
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
    return drm_dispatch(service,10,&a,data,bytes,&fb,true);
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
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true) && service->drm && a.context);
    base.context=a.context;
    assert(sections_entered==1 && !unlocked && presenter_free());
    unlocked=overlaps=accesses=sections_entered=0;
}
static void teardown(void) {
    me=9;
    assert(!drm_close_service(service) && !service->drm && !platform.reserved && !unlocked && presenter_free());
    holder=me;assert(!mach64_mesa_owner_stop(&engine_model));holder=0;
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

int main(int argc,char **argv) {
    assert(argc==2);
    setup();
    if(!strcmp(argv[1],"concurrent"))concurrent();
    else if(!strcmp(argv[1],"refused"))refused();
    else if(!strcmp(argv[1],"fault")) { fault();fprintf(stderr,"mach64 mesa lock %s: PASS\n",argv[1]);return 0; }
    else return 2;
    teardown();
    fprintf(stderr,"mach64 mesa lock %s: PASS\n",argv[1]);
    return 0;
}
