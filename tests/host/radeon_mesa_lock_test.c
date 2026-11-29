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
 * CLOSE each run in one section). No guest, no image.
 *
 * fx-legacydrm round 5 (mesa-drm-port.md L.8.1, L.9): the asynchronous CP.
 * The client's claim is retained between its requests (fbdev_render3d_park,
 * the CP running); the model's fbdev refuses the desktop's 2D requests while
 * the claim is held, resumes it for the next request, and the display
 * worker's poll (drm_reap, its own thread) releases it after the hold. DRM
 * requests and the poll take the service reservation, as the kernel
 * (render3d_transport.c service_enter). The scratch registers (the ages
 * CIUKI_DRM_AGES and IRQ_WAIT read without a section, as Mesa reads them
 * from the register map in Linux) are not 2D state: their reads are counted
 * apart. Scenarios parked (a parked claim refuses the desktop's 2D, the
 * poll releases it, AGES reads only scratch) and parked_power (a suspend
 * with the claim parked). */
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
/* fx-legacydrm round 6 (R5-2): 8 MiB, the 5.25 MiB private GART of the
 * ati 6.14.6 DDX's default texture heap and the PCI GART table. */
_Alignas(4096) static unsigned char physical_ram[8u*1024u*1024u];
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
/* fx-legacydrm round 5: fbdev's 3D claim (accel_inflight) and its park. */
static int claim_held,claim_parked;
static atomic_uint refused_2d,resumes,polls_released,scratch_reads;
static pthread_mutex_t reservation=PTHREAD_MUTEX_INITIALIZER;
static unsigned next_pfn,held_pins;
static atomic_uint allocations;

static void access_check(void) { accesses++; if(holder!=me)unlocked++; }
static uint32_t read_model(void *ctx,uint32_t reg) {
    (void)ctx;
    if(reg>=SCRATCH && reg<=SCRATCH+12u) {
        scratch_reads++;
        pthread_mutex_lock(&chip);uint32_t v=registers_model[reg/4];pthread_mutex_unlock(&chip);
        return v;
    }
    access_check();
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
    if(next_pfn+pages>sizeof(physical_ram)/4096u)return 0;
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
/* drivers/fbdev.c: the presenter mutex; refused sections return before it.
 * fx-legacydrm round 5: a held claim (parked or not) refuses a new one. */
int fbdev_render3d_enter(uint32_t generation) {
    if(refuse || generation!=engine_model.fb.generation)return -EBUSY;
    pthread_mutex_lock(&presenter);
    if(claim_held){pthread_mutex_unlock(&presenter);return -EBUSY;}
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
static int change_pending;
bool fbdev_change_pending(void) { return change_pending; }
void fbdev_render3d_yield(void) {
    assert(holder==me);holder=0;pthread_mutex_unlock(&presenter);sched_yield();
    pthread_mutex_lock(&presenter);holder=me;
}
bool fbdev_render3d_interrupted(void) { return false; }
/* fx-legacydrm round 6 (R5-6): the display's record of the module's shown
 * plane, written inside the claim (presenter held by this thread). */
static uint32_t shown_offset_seen=UINT32_MAX;
static int shown_settled_seen,pointer_owed_model;
void fbdev_render3d_scanout(uint32_t offset,bool settled) {
    assert(holder==me && claim_held);shown_offset_seen=offset;shown_settled_seen=settled;
}
bool fbdev_render3d_pointer_owed(void) { assert(holder==me);return pointer_owed_model && shown_offset_seen && !shown_settled_seen; }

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
/* fx-legacydrm round 5: the asynchronous CP (mesa/transport.c). queue
 * starts the CP once and leaves it running; the model's CP completes the
 * words at once (the scratch fence). release idles and stops it. */
int radeon_mesa_cp_queue(struct radeon_mesa_cp *c,const uint32_t *w,unsigned n,const struct radeon_mesa_dma *d,unsigned nd) {
    (void)d;(void)nd;
    if(!c->running){c->io.write(c->io.ctx,0x0740,0x10000000u);c->running=true;}
    c->io.write(c->io.ctx,0x16e0,0xd5d5d500u|(n&0xff));
    c->io.write(c->io.ctx,0x142c,w && n?w[0]:0);
    c->io.write(c->io.ctx,0x0714,++c->fence);
    if(stuck)return -EBUSY;
    pthread_mutex_lock(&chip);registers_model[SCRATCH/4+1]=c->fence;pthread_mutex_unlock(&chip);
    return 0;
}
int radeon_mesa_cp_release(struct radeon_mesa_cp *c) {
    if(!c->running)return 0;
    if(stuck)return -EBUSY;
    (void)c->io.read(c->io.ctx,0x0e40);
    c->io.write(c->io.ctx,0x0740,0);c->running=false;return 0;
}
int radeon_mesa_cp_ages(struct radeon_mesa_cp *c,uint32_t *scratch) {
    for(unsigned i=0;i<4;i++)scratch[i]=c->io.read(c->io.ctx,SCRATCH+4*i);
    return 0;
}
int radeon_mesa_cp_wait_irq(struct radeon_mesa_cp *c,uint32_t seq) { (void)c;(void)seq;return -EOPNOTSUPP; }
int radeon_mesa_cp_running(const struct radeon_mesa_cp *c) { return c->running; }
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
    if(c->running){c->io.write(c->io.ctx,0x0740,0);c->running=false;}   /* CP_STOP with idle */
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
static struct radeon_mesa_config last_config; /* fx-legacydrm round 5: the layout the owner planned */
struct radeon_mesa *radeon_mesa_create(const struct radeon_mesa_host *h,const struct radeon_mesa_config *c) {
    struct radeon_mesa *m=h->alloc(h->ctx,sizeof(*m));if(m){m->h=*h;m->c=*c;}last_config=*c;return m;
}
void radeon_mesa_destroy(struct radeon_mesa *m) { if(m)m->h.free(m->h.ctx,m); }
int radeon_mesa_control(struct radeon_mesa *m,unsigned cmd,const void *data,uint32_t bytes,struct radeon_mesa_result *r) {
    (void)cmd;(void)bytes;
    uint32_t words[4]={0xc0001000u,1,2,3},scratch[4];
    memset(r,0,sizeof(*r));
    /* IRQ_WAIT: the asynchronous verifier's wait on LAST_SWI only. */
    if(cmd==0x17u && m->h.ages)return m->h.ages(m->h.ctx,scratch,3,0);
    int e=m->h.gart_write(m->h.ctx,0,data,4);
    /* fx-legacydrm round 5: the asynchronous verifier queues and reads the
     * hardware's ages instead of submitting and idling. */
    if(m->h.queue) {
        if(!e)e=m->h.queue(m->h.ctx,words,4,NULL,0);
        if(!e)e=m->h.ages(m->h.ctx,scratch,RADEON_MESA_NO_WAIT,0);
        return e;
    }
    if(!e)e=m->h.submit(m->h.ctx,words,4,NULL,0);
    if(!e)e=m->h.idle(m->h.ctx);
    return e;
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
    uint32_t words[3]={0xc0021c00u,offset,pitch},scratch[4];
    if(!m->h.queue)return m->h.submit(m->h.ctx,words,3,NULL,0);
    /* The asynchronous swap, then the wait for it (LAST_FRAME). */
    int e=m->h.queue(m->h.ctx,words,3,NULL,0);
    return e?e:m->h.ages(m->h.ctx,scratch,0,0);
}
/* fx-gpuhist round 24: PRESENT_WINDOW's per-box swap, modelled as the full-screen one (the packets are
 * radeon_window_present_test.c's); no box submits nothing. */
int radeon_mesa_present_rects(struct radeon_mesa *m,uint32_t offset,uint32_t pitch,uint32_t plane,const uint32_t (*rect)[6],unsigned count) {
    (void)plane;(void)rect;
    return count?radeon_mesa_present(m,offset,pitch):0;
}
void radeon_mesa_get_stats(const struct radeon_mesa *m,struct radeon_mesa_stats *s) { (void)m;memset(s,0,sizeof(*s)); }
/* fx-legacydrm round 5 (L.10): the verifier's flip state as a flag the
 * flip scenario sets (the module's packets are mesa_radeon_test.c's); the
 * cleanup ends with the owner's scanout_home, as verifier.c's does. */
static int stub_flipped;
int radeon_mesa_flipping(const struct radeon_mesa *m) { (void)m;return stub_flipped; }
/* fx-legacydrm round 6 (R5-6): the plane the stub's last flip shows. */
static uint32_t stub_shown_offset,stub_shown_frame;
int radeon_mesa_shown(const struct radeon_mesa *m,uint32_t *offset,uint32_t *frame) {
    (void)m;if(!stub_flipped || !stub_shown_offset)return 0;
    *offset=stub_shown_offset;*frame=stub_shown_frame;return 1;
}
int radeon_mesa_flip_cleanup(struct radeon_mesa *m) {
    if(!stub_flipped)return 0;
    int e=m->h.scanout_home?m->h.scanout_home(m->h.ctx):-EOPNOTSUPP;
    if(!e)stub_flipped=0;
    return e;
}
void radeon_mesa_get_async_stats(const struct radeon_mesa *m,struct radeon_mesa_async_stats *s) { (void)m;memset(s,0,sizeof(*s)); }

/* ---- the render3d backend of radeon3d_owner.c, reduced to the DRM path ---- */
static bool qualification(void *d,uint32_t gen) { return d==&device3d && gen==GEN && device3d.mesa_owner && device3d.mesa_owner->ready; }
static void backend_quarantine(void *d) { (void)d;radeon_mesa_owner_lost(NULL); }
static const struct render3d_backend backend={.drm=&radeon_mesa_drm_driver,.qualified=qualification,
    .quarantine=backend_quarantine,.reserve=radeon_mesa_owner_reserve,.unreserve=radeon_mesa_owner_unreserve};

/* ---- the desktop: one 2D request under the presenter (fbdev accel op) ---- */
static void desktop_request(unsigned i) {
    pthread_mutex_lock(&presenter);
    /* fbdev refuses a 2D request while a 3D claim is held (parked or not):
     * the desktop draws with the CPU instead, no register access. */
    if(claim_held){refused_2d++;pthread_mutex_unlock(&presenter);sched_yield();return;}
    holder=me;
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
    pthread_mutex_lock(&reservation);
    int e=drm_dispatch(service,10,&a,data,bytes,&fb,true);
    pthread_mutex_unlock(&reservation);
    return e;
}
/* fx-legacydrm round 5: the display worker's poll; the hold elapses between
 * polls (the model clock jumps). */
static bool lease_live(uint32_t p,uint32_t t,uint32_t g) { (void)p;(void)t;(void)g;return true; }
static atomic_int mesa_running;
static void *poller(void *arg) {
    (void)arg;me=4;
    while(mesa_running) {
        pthread_mutex_lock(&reservation);
        bool parked=platform.parked;
        clock_model+=RADEON_MESA_HOLD_US;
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
        uint32_t out=0x5a000000u|(i<<4)|(unsigned)me,back=0,command=i;
        uint32_t at=4096u*(unsigned)me;
        assert(!dispatch(CIUKI_DRM_UPLOAD,CIUKI_DRM_TEXTURE,at,&out,4,0));
        assert(!dispatch(CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,at,&back,4,0) && back==out);
        assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&command,4,1));
        assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0,0));
    }
    mesa_running--;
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
    assert(!unlocked && presenter_free() && !claim_held && !platform.retained && !platform.parked);
    assert(!radeon_mesa_owner_stop());
    free(service);free(heap);
    assert(!allocations);
}
static void concurrent(void) {
    pthread_t t[4];
    mesa_running=2;
    assert(!pthread_create(&t[0],0,desktop,0));
    assert(!pthread_create(&t[1],0,mesa,(void *)(intptr_t)2));
    assert(!pthread_create(&t[2],0,mesa,(void *)(intptr_t)3));
    assert(!pthread_create(&t[3],0,poller,0));
    for(unsigned i=0;i<4;i++)assert(!pthread_join(t[i],0));
    fprintf(stderr,"concurrent: accesses=%u sections=%u resumes=%u unlocked=%u overlaps=%u refused_2d=%u released_by_poll=%u\n",
        accesses,sections_entered,resumes,unlocked,overlaps,refused_2d,polls_released);
    assert(!unlocked && !overlaps);
    /* fx-legacydrm round 5: each Mesa operation is one section (entered,
     * or a parked claim resumed); the poller's releases add theirs. */
    assert(sections_entered>=2u*4u*ITERATIONS && resumes);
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
/* fx-legacydrm round 5 (L.8.1): the parked claim. */
static void parked(void) {
    me=2;
    uint32_t desktop_pitch=registers_model[0x16e0/4],desktop_master=registers_model[0x146c/4];
    assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0,0));
    assert(sections_entered==1 && claim_parked && platform.parked && platform.retained && presenter_free() && !unlocked);
    assert(registers_model[0x0740/4]);   /* the CP keeps running */
    /* A desktop 2D request meanwhile is refused and touches no register. */
    unsigned touched=accesses;me=1;desktop_request(0);
    assert(refused_2d==1 && accesses==touched && !overlaps);
    /* CIUKI_DRM_AGES and IRQ_WAIT: no section, only the scratch registers. */
    me=5;unsigned scratch=scratch_reads;
    struct ciuki_w32_render3d_args g=base;g.kind=CIUKI_DRM_AGES;g.bytes=sizeof(struct ciuki_drm_ages);
    struct ciuki_drm_ages ages;
    pthread_mutex_lock(&reservation);
    assert(!drm_ages(service,10,&g,&ages) && ages.count==4 && ages.age[1]==registers_model[SCRATCH/4+1] && ages.age[1]);
    g.token=5;assert(drm_ages(service,10,&g,&ages)==-EACCES && !ages.count);g.token=base.token;
    assert(drm_ages(service,11,&g,&ages)==-EACCES);
    pthread_mutex_unlock(&reservation);
    uint32_t command=0;
    assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&command,4,0x17u));
    assert(accesses==touched && scratch_reads>=scratch+8 && sections_entered==1 && claim_parked && presenter_free());
    /* The display worker's poll before the hold keeps the claim; after it,
     * releases it: the CP stopped, the desktop's 2D registers back. */
    me=4;
    pthread_mutex_lock(&reservation);drm_reap(service,lease_live);pthread_mutex_unlock(&reservation);
    assert(claim_parked && platform.retained);
    clock_model+=RADEON_MESA_HOLD_US;
    pthread_mutex_lock(&reservation);drm_reap(service,lease_live);pthread_mutex_unlock(&reservation);
    assert(!claim_held && !platform.parked && !platform.retained && !registers_model[0x0740/4] && !unlocked);
    assert(registers_model[0x16e0/4]==desktop_pitch && registers_model[0x146c/4]==desktop_master);
    me=1;desktop_request(1);assert(refused_2d==1 && accesses>touched && !overlaps && !unlocked);
    /* A pending mode change: the request's end releases instead of parking. */
    me=2;assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0,0) && claim_parked);
    change_pending=1;command=1;
    assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&command,4,1));
    assert(!claim_held && !platform.retained && !platform.parked && presenter_free() && !unlocked);
    change_pending=0;
    assert(!service->quarantined && platform.owner.ready && !engine_model.quarantined);
}
/* fx-legacydrm round 5: the display's power transaction with the claim
 * parked (the CP retained): suspend stops the CP and keeps the desktop's 2D
 * registers the first request saved; resume gives them back; the next
 * request resumes the claim and starts the CP again. */
static void parked_power(void) {
    me=2;
    uint32_t desktop_pitch=registers_model[0x16e0/4];
    assert(!dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0,0) && claim_parked && platform.retained);
    me=9;holder=me;
    assert(!radeon_mesa_owner_power(false) && platform.suspended && !platform.retained && !registers_model[0x0740/4]);
    registers_model[0x0700/4]=0;pci_command&=~4u;
    assert(!radeon_mesa_owner_power(true) && !platform.suspended && registers_model[0x16e0/4]==desktop_pitch);
    holder=0;me=2;
    unsigned resumed=resumes;
    uint32_t command=1;
    assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&command,4,1) && resumes==resumed+1 && platform.retained);
    assert(registers_model[0x0740/4] && !unlocked && presenter_free() && claim_parked);
}
static void fault(void) {
    me=2;stuck=1;uint32_t command=1;
    assert(dispatch(CIUKI_DRM_CONTROL,0,0,&command,4,1)==-EBUSY); /* the CP's own timeout */
    assert(service->quarantined && !service->admission && !platform.owner.ready && engine_model.quarantined);
    assert(presenter_free() && !unlocked);
}

/* fx-legacydrm round 5 (mesa-drm-port.md L.10): the page-flip layout on the
 * production platform, owner and dispatcher. Only a present lease's OPEN of
 * the mode's size and format flips (drm_dispatch_lease), only while CRTC2 is
 * off on a two-CRTC chip; from its OPEN to its release the 2D owner leaves
 * CRTC_OFFSET/CNTL out of its scanout proof; PRESENT is refused before any
 * section; the close writes the console's scanout (CRTC2's as read) back in
 * its section, before the release. */
static void flip(void) {
    me=9;
    assert(!drm_close_service(service) && !held_pins && !(next_pfn=0) && !service->drm && !platform.cp);
    /* A 320x240x32 mode (the 4 MiB model heap holds its planes and a 1 MiB
     * texture heap); the client is the mode's size and format. */
    engine_model.fb.width=320;engine_model.fb.height=240;engine_model.fb.pitch=1280;engine_model.fb.size=320*240*4;
    fb=engine_model.fb;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a=base;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);a.width=320;a.height=240;a.context=0;
    /* Not through the present lease (a window or the desktop's token): no flip. */
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true) && !info.flags && !last_config.flip);
    assert(!engine_model.scanout_lent && !drm_close_service(service) && !held_pins && !(next_pfn=0));
    /* A two-CRTC chip with CRTC2 on: no flip (radeon_cp_dispatch_flip moves CRTC2 too). */
    uint32_t single=platform.owner.chip.flags&0x00040000u;
    platform.owner.chip.flags&=~0x00040000u;
    registers_model[0x3f8/4]=1u<<25;registers_model[0x328/4]=0x100u;registers_model[0x324/4]=0x1234000u;
    a.context=0;assert(!drm_dispatch_lease(service,10,&a,&info,sizeof(info),&fb) && !info.flags && !last_config.flip);
    assert(!drm_close_service(service) && !held_pins && !(next_pfn=0));
    /* CRTC2 off: the full-screen lease flips; CRTC2's values seed the module. */
    registers_model[0x3f8/4]=0;
    a.context=0;assert(!drm_dispatch_lease(service,10,&a,&info,sizeof(info),&fb) && info.flags==CIUKI_DRM_INFO_PAGE_FLIP);
    assert(last_config.flip==1 && !last_config.crtc_offset_cntl && last_config.crtc2_offset_cntl==0x100u);
    assert(engine_model.scanout_lent && info.color_pitch==fb.pitch);
    base.context=a.context;
    /* The module flipped: the CRTC shows the client's back plane. */
    stub_flipped=1;
    registers_model[0x224/4]=info.back;registers_model[0x228/4]=1u<<16;
    registers_model[0x324/4]=info.back;registers_model[0x328/4]=0x100u|(1u<<16);
    /* fx-legacydrm round 6 (R5-6): a flipping client's request tells the
     * display the plane its last flip shows; LAST_FRAME (SCRATCH_REG0)
     * behind that flip: unsettled; the lease's pointer owed: the claim parks
     * only after the hardware reached it. */
    uint32_t payload=0;
    stub_shown_offset=info.back;stub_shown_frame=7;registers_model[SCRATCH/4]=6;
    assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&payload,4,1) && shown_offset_seen==info.back && !shown_settled_seen);
    assert(claim_parked && platform.retained && !platform.shown_settled);
    registers_model[SCRATCH/4]=7;stub_shown_frame=8;pointer_owed_model=1;
    stub_shown_offset=info.front;
    registers_model[SCRATCH/4]=8;   /* the model's CP already ran the second flip: no sleep needed */
    assert(!dispatch(CIUKI_DRM_CONTROL,0,0,&payload,4,1) && shown_offset_seen==info.front && shown_settled_seen);
    pointer_owed_model=0;
    unsigned sections=sections_entered;
    assert(dispatch(CIUKI_DRM_PRESENT,0,0,NULL,0,0)==-EINVAL && sections_entered==sections && !service->quarantined);
    /* L.11: the kept power cycle refuses a page-flipping client untouched. */
    assert(radeon_mesa_owner_power(false)==-EBUSY && !platform.lost && !platform.suspended && platform.cp);
    assert(!drm_close_service(service) && !held_pins && !(next_pfn=0) && !service->drm && !stub_flipped);
    assert(shown_offset_seen==0 && shown_settled_seen && !platform.shown_offset);   /* R5-6: row 0 again */
    assert(!registers_model[0x224/4] && !registers_model[0x228/4]);
    assert(registers_model[0x324/4]==0x1234000u && registers_model[0x328/4]==0x100u);
    assert(!engine_model.scanout_lent && !unlocked && presenter_free());
    /* A single-CRTC chip (RADEON_SINGLE_CRTC) flips whatever 0x3f8 reads, and
     * its console restore leaves CRTC2's registers alone. */
    platform.owner.chip.flags|=0x00040000u;registers_model[0x3f8/4]=1u<<25;
    a.context=0;assert(!drm_dispatch_lease(service,10,&a,&info,sizeof(info),&fb) && info.flags==CIUKI_DRM_INFO_PAGE_FLIP);
    stub_flipped=1;registers_model[0x224/4]=info.front;registers_model[0x324/4]=0x5555000u;
    assert(!drm_close_service(service) && !held_pins && !(next_pfn=0) && !registers_model[0x224/4] && registers_model[0x324/4]==0x5555000u);
    platform.owner.chip.flags=(platform.owner.chip.flags&~0x00040000u)|single;registers_model[0x3f8/4]=0;
    /* teardown() closes the client the setup opened: reopen one. */
    engine_model.fb.width=640;engine_model.fb.height=480;engine_model.fb.pitch=2560;engine_model.fb.size=640*480*4;
    fb=engine_model.fb;
    a=base;a.kind=CIUKI_DRM_OPEN;a.bytes=sizeof(info);a.context=0;
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),&fb,true));
    base.context=a.context;
    fprintf(stderr,"flip: lease-only layout, CRTC2 rule, scanout lent to the module until the release, PRESENT refused, "
        "console scanout restored at close, shown plane told to the display (R5-6)\n");
}
int main(int argc,char **argv) {
    assert(argc==2);
    setup();
    if(!strcmp(argv[1],"concurrent"))concurrent();
    else if(!strcmp(argv[1],"refused"))refused();
    else if(!strcmp(argv[1],"fault")) { fault();fprintf(stderr,"radeon mesa lock %s: PASS\n",argv[1]);return 0; }
    else if(!strcmp(argv[1],"open")) { }
    else if(!strcmp(argv[1],"power"))power();
    else if(!strcmp(argv[1],"parked"))parked();
    else if(!strcmp(argv[1],"parked_power"))parked_power();
    else if(!strcmp(argv[1],"flip"))flip();
    else return 2;
    teardown();
    fprintf(stderr,"radeon mesa lock %s: PASS\n",argv[1]);
    return 0;
}
