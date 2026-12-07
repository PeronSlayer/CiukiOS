/* SPDX-License-Identifier: MIT
 * Production platform/dispatcher/CCE with fake PCI, PFNs, pins and MMIO.
 * fx-legacydrm round 4: the CCE model consumes its ring asynchronously (as
 * time passes, cce_step), and fbdev's retained claim is modelled (enter,
 * park, resume, leave), so the retained-claim lifecycle of L.8.2 runs on the
 * production platform, owner, dispatcher, verifier and transport. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h> /* strcasecmp: FAT folds case; fx-folderids names the FIRMWARE folder by its ID */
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
#include "sdk/mesa/drivers/r128/wire.h"   /* fx-legacydrm round 4: the copied DRM_R128_* requests */
/* fx-legacydrm: the kernel IRQ glue (drm/dri1_irq_kernel.c) as a model: a
 * firmware-proven route on line 10, one chain member while installed. */
static int irq_claims,irq_member;
static unsigned irq_member_line;
static struct dri1_device *irq_bound;
static int k_attach(void *c,unsigned slot,unsigned irq) { (void)c;assert(slot==DRI1_DISPLAY_SLOT && irq_bound && !irq_member);irq_member=1;irq_member_line=irq;return 0; }
static int k_detach(void *c,unsigned slot,unsigned irq) { (void)c;assert(slot==DRI1_DISPLAY_SLOT && irq_member && irq==irq_member_line);irq_member=0;return 0; }
static uint64_t k_now(void *c) { (void)c;static uint64_t t;return t+=1000; }
static uint32_t k_lock(void *c) { (void)c;return 0; }
static void k_unlock(void *c,uint32_t f) { (void)c;(void)f; }
static int k_wait(void *c,unsigned slot,unsigned q,const volatile uint32_t *w,uint32_t seen,uint32_t ms) { (void)c;(void)slot;(void)q;(void)w;(void)seen;(void)ms;return 0; }
static void k_wake(void *c,unsigned slot,unsigned q) { (void)c;(void)slot;(void)q; }
const struct dri1_platform dri1_kernel_platform={NULL,k_attach,k_detach,k_now,k_lock,k_unlock,k_wait,k_wake};
int dri1_kernel_claim(unsigned slot,const struct pci_func *f,const char *owner) {
    assert(slot==DRI1_DISPLAY_SLOT && f && !strcmp(owner,"rage128-dri1") && !irq_claims);irq_claims++;return 10;
}
int dri1_kernel_bind(unsigned slot,struct dri1_device *d) { assert(slot==DRI1_DISPLAY_SLOT && !irq_member);irq_bound=d;return 0; }
int dri1_kernel_release(unsigned slot) { assert(slot==DRI1_DISPLAY_SLOT && !irq_member && irq_claims==1);irq_claims--;return 0; }
static struct r128_engine engine_model;
static struct resource resource_model;
static struct pci_func pci_model={.device=0x5046};
static struct vfs vfs_model;
static unsigned char *vram;
static uint32_t registers_model[0x4000/4];
static unsigned ddx_reclaims;
static int ddx_reclaim_model(void *ctx)
{
    assert(ctx==&engine_model);
    for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)assert(registers_model[shared_registers[i]/4]==0x12340000u+i);
    ddx_reclaims++;return 0;
}
static int in_section;
static unsigned next_pfn,held_pages,held_pins,allocations,revoked,stuck,valid_model=1;
static bool pfn_live[256];
static uint32_t read_model(void *ctx,unsigned reg) { (void)ctx;assert(in_section);return registers_model[reg/4]; }
static void write_model(void *ctx,unsigned reg,uint32_t value) {
    (void)ctx;assert(in_section);registers_model[reg/4]=value;
}
/* fx-legacydrm round 4: the CCE consumes the ring from RPTR to WPTR while
 * PM4_MICRO_CNTL is FREERUN, as time passes (each clock read), unless
 * stalled (cce_hold clock reads) or stuck. PACKET0/1 register writes land in
 * the register file (LAST_FRAME_REG 0x15e0, LAST_DISPATCH_REG 0x15e4);
 * PM4_IW_INDOFF names an indirect buffer, which must be one of the 8 DMA
 * buffers and begin with the request's HOSTDATA_BLT packet; a BITBLT_MULTI
 * into card offset 0 is PRESENT's original swap into the scanout. */
static unsigned cce_hold,cce_packets,indirect_count,presents_seen;
static unsigned indirect_buffer[64];
static void cce_step(void) {
    if(stuck || !(registers_model[0x7fc/4]&(1u<<30)) || !platform.dma[0].pointer)return;
    const uint32_t *ring=platform.dma[0].pointer;const unsigned mask=R128_CCE_RING_BYTES/4-1;
    unsigned head=registers_model[0x710/4]&mask,tail=registers_model[0x714/4]&mask;
    while(head!=tail) {
        uint32_t h=ring[head];unsigned kind=h>>30,n=((h>>16)&0x3fffu)+1;
        cce_packets++;
        if(kind==2){head=(head+1)&mask;continue;}
        if(kind==1){
            registers_model[(h&0x7ffu)]=ring[(head+1)&mask];registers_model[(h>>11)&0x7ffu]=ring[(head+2)&mask];
            head=(head+3)&mask;continue;
        }
        if(kind==0) {
            unsigned reg=(h&0x7ffu)*4;
            for(unsigned i=0;i<n;i++)registers_model[(reg/4+((h&0x8000u)?0:i))&(0x4000/4-1)]=ring[(head+1+i)&mask];
            if(reg==0x738) {
                uint32_t at=ring[(head+1)&mask],dwords=ring[(head+2)&mask];
                assert(at>=R128_CCE_VERTEX_GPU && (at-R128_CCE_VERTEX_GPU)%R128_CCE_BUFFER_BYTES==0);
                unsigned index=(at-R128_CCE_VERTEX_GPU)/R128_CCE_BUFFER_BYTES;assert(index<R128_CCE_BUFFERS);
                const uint32_t *b=(const uint32_t *)((const uint8_t *)platform.dma[0].pointer+R128_CCE_VERTEX_OFFSET+at-R128_CCE_VERTEX_GPU);
                assert((b[0]&0xc000ff00u)==0xc0009400u && ((b[0]>>16)&0x3fffu)+2==dwords);
                if(indirect_count<64)indirect_buffer[indirect_count]=index;
                indirect_count++;
            }
        } else if((h&0xff00u)==0x9b00u && !(ring[(head+3)&mask]&0x1fffffu)) {
            /* fx-legacydrm round 3: PRESENT is the original r128_cce_dispatch_swap. */
            assert(n==6);
            assert((ring[(head+1)&mask]&0x72000000u)==0x72000000u); /* memory copy, clips/mask disabled */
            assert((ring[(head+2)&mask]&0x1fffffu)==0x101000u/32u); /* the client's private front */
            assert((ring[(head+3)&mask]>>21)==2560u/4u/8u);         /* authenticated visible scanout only */
            presents_seen++;
        }
        head=(head+1+n)&mask;
    }
    registers_model[0x710/4]=head;
}
static uint64_t clock_us;
static uint64_t now_model(void *ctx) {
    (void)ctx;if(cce_hold)cce_hold--;else cce_step();
    return clock_us++;
}
static void drain_model(void *ctx) { (void)ctx; }
static bool valid_io(void *ctx) { (void)ctx;return valid_model; }
int r128_engine_idle_2d(struct r128_engine *e) { assert(e==&engine_model);e->cpu_safe=true;return 0; }
void r128_quarantine(struct r128_engine *e,const char *reason) { assert(reason);e->active=false;e->quarantined=true; }
struct r128_engine *r128_mesa_display(uint32_t gen,struct vfs **vfs,uint32_t *bytes) {
    if(gen!=7 || !valid_model || engine_model.quarantined)return NULL;
    *vfs=&vfs_model;*bytes=0x1000000;return &engine_model;
}
int r128_mesa_display_write_byte(unsigned reg,uint8_t value) { assert(reg==8);registers_model[reg/4]=(registers_model[reg/4]&~255u)|value;return 0; }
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
/* drivers/fbdev.c: the client's claim (accel_inflight) is kept by park and
 * refused to enter while held; resume needs it parked. */
static int claim_held,claim_parked,park_screen,change_pending;
static unsigned parks,resumes,sleeps;
int fbdev_render3d_enter(uint32_t generation) {
    assert(!in_section);if(generation!=engine_model.fb.generation || claim_held)return -EBUSY;
    in_section=1;claim_held=1;return 0;
}
void fbdev_render3d_leave(void) { assert(in_section && claim_held);in_section=0;claim_held=claim_parked=park_screen=0; }
void fbdev_render3d_park(void) { assert(in_section && claim_held && !claim_parked);in_section=0;claim_parked=1;parks++; }
void fbdev_render3d_park_screen(bool clear) { assert(in_section && claim_held);park_screen=clear; }
int fbdev_render3d_resume(uint32_t generation) {
    assert(!in_section);if(!claim_parked || generation!=engine_model.fb.generation)return -EIO;
    claim_parked=0;park_screen=0;in_section=1;resumes++;return 0;
}
int fbdev_render3d_sleep(void) { assert(in_section);sleeps++;clock_us+=1000;return 0; }
bool fbdev_change_pending(void) { return change_pending; }
void fbdev_render3d_yield(void) { assert(in_section); }
bool fbdev_render3d_interrupted(void) { return false; }
/* fx-legacydrm round 6 (R5-6): the display's record of the plane the
 * module's flip shows, and its software pointer waiting for it. */
static uint32_t shown_offset_seen=UINT32_MAX;
static int shown_settled_seen,pointer_owed_model;
static unsigned shown_calls;
void fbdev_render3d_scanout(uint32_t offset,bool settled) {
    assert(in_section);shown_offset_seen=offset;shown_settled_seen=settled;shown_calls++;
}
bool fbdev_render3d_pointer_owed(void) { assert(in_section);return pointer_owed_model && shown_offset_seen && !shown_settled_seen; }
/* fx-hostfail: drivers/fbdev.c fbdev_render3d_prepare/_prepared (fx-hlaccel round 2, 745fa6515): the
 * owner's heap reservation is bracketed by the display's preparation, which retires an idle 2D
 * resident lease of this mode generation first; refused while a 3D section or claim is held, a
 * preparation is open or the generation is not the display's. */
static int preparing;
static unsigned prepares;
int fbdev_render3d_prepare(uint32_t generation) {
    if(preparing || in_section || claim_held || generation!=engine_model.fb.generation)return -EBUSY;
    preparing=1;prepares++;return 0;
}
void fbdev_render3d_prepared(void) { assert(preparing);preparing=0; }
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags) { assert(phys && bytes && !flags);return true; }
int mm_pin(struct mm_pin *p) { assert(p->generation==7 && p->alignment==4096 && p->address_mask==UINT32_MAX);p->ticket=++held_pins;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { assert(!(pci_command&4) && p->ticket && generation==7 && held_pins);p->ticket=0;held_pins--;return 0; }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner) { assert(owner==MM_IO_REQUEST);void *p=malloc(bytes);if(p)allocations++;return p; }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner) { assert(bytes && owner==MM_IO_REQUEST && allocations);allocations--;free(p); }
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *owner,bool share) {
    assert(type==RES_MMIO && first==0xe0100000u && end==0xe1000000u && !share && strstr(owner,"mesa"));
    assert(resource_model.state==RS_RELEASED);resource_model=(struct resource){.start=first,.end=end,.generation=11,.state=RS_CLAIMED};return 1;
}
const struct resource *registry_get(unsigned handle) { assert(handle==1);return &resource_model; }
int registry_activate(int h,gen_t gen) { assert(h==1 && gen==11);resource_model.state=RS_ACTIVE;return 0; }
int registry_quiesce(int h,gen_t gen,registry_idle_proof_fn proof) {
    assert(h==1 && gen==11);if(!proof(h,gen))return -EIO;resource_model.state=RS_QUIESCING;return 0;
}
int registry_release(int h,gen_t gen) { assert(h==1 && gen==11);assert(resource_model.state==RS_QUIESCING || resource_model.state==RS_CLAIMED);resource_model.state=RS_RELEASED;return 0; }
void *vmm_reserve_mmio(uint32_t bytes) { assert(bytes==32u*1024u*1024u);return vram; }
/* fx-kmod K2 (KM10.5): the family module's exit gives the platform window back (*_mesa_module_release). */
static unsigned window_releases;
void vmm_release_mmio(void *window,uint32_t bytes) { assert(window==vram && bytes==32u*1024u*1024u);window_releases++; }
void *vmm_replace_mmio(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes) { assert(window==vram && capacity==32u*1024u*1024u && phys==0xe0100000 && bytes==0xf00000);return window; }
void vmm_revoke_mmio(void *mapping,uint32_t bytes) { assert(mapping==vram && bytes==0xf00000 && !held_pins);revoked++; }
int vfs_table_init(struct vfs *v,struct vfs_table *table,unsigned drive) { assert(v==&vfs_model && table && drive==2);return 0; }
void vfs_table_destroy(struct vfs_table *table) { assert(table); }
int vfs_open(struct vfs_table *table,const char *path,unsigned flags,enum vfs_share share,uint8_t attr) { assert(table && !strcasecmp(path,"C:/System/Firmware/r128_cce.bin") && flags==VFS_READ && share==VFS_DENY_WRITE && !attr);return 3; }
int vfs_read(struct vfs_table *table,int fd,void *data,size_t bytes,size_t *done) { assert(table && fd==3 && bytes==2048);memset(data,0,bytes);*done=bytes;return 0; }
int vfs_close(struct vfs_table *table,int fd) { assert(table && fd==3);return 0; }
void render3d_device_lost(struct render3d_service *s) { s->admission=false; }
void render3d_init(struct render3d_service *s,const struct render3d_host *h,uint32_t gen,const struct render3d_backend *b,void *d,struct render3d_extent heap) {
    memset(s,0,sizeof(*s));s->host=*h;s->generation=gen;s->backend=b;s->device=d;s->heap_first=heap.first;s->heap_end=heap.first+heap.bytes;s->admission=true;
}
static bool qualification(void *d,uint32_t gen) { return d==&platform.device && gen==7 && platform.owner.ready; }
const struct render3d_backend *r1283d_backend(void) {
    static const struct render3d_backend b={.drm=&r128_mesa_drm_driver,.qualified=qualification,.reserve=r128_mesa_owner_reserve,.unreserve=r128_mesa_owner_unreserve};return &b;
}
static bool lease_live(uint32_t pid,uint32_t token,uint32_t generation) { (void)pid;(void)token;(void)generation;return true; }
static void shared_registers_are_2d(void) {
    for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)assert(registers_model[shared_registers[i]/4]==0x12340000u+i);
}
/* One copied DRM_R128_* request (cm_r128_wire header + payload). */
static _Alignas(4) unsigned char wire_bytes[sizeof(struct cm_r128_wire)+CM_R128_BUFFER_BYTES];
static struct ciuki_drm_info info;
static int control(struct render3d_service *s,unsigned cmd,const uint32_t argument[8],unsigned payload,uint32_t *hw_frame) {
    struct cm_r128_wire *w=(void *)wire_bytes;memset(wire_bytes,0,sizeof(wire_bytes));
    w->version=CM_R128_WIRE_VERSION;memcpy(w->argument,argument,8*sizeof(uint32_t));w->vertex_bytes=payload;
    w->state.nbox=1;w->state.boxes[0]=(struct drm_clip_rect){0,0,640,480};
    if(payload)memset(wire_bytes+sizeof(*w),0x3c,payload);
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_CONTROL,.resource=cmd,.generation=7,.token=4,
        .context=1,.bytes=(uint32_t)(sizeof(*w)+payload)};
    int e=drm_dispatch(s,10,&a,wire_bytes,a.bytes,&engine_model.fb,true);
    if(hw_frame)*hw_frame=a.sequence_hi;
    return e;
}
static int blit(struct render3d_service *s) {
    /* 16 x 16 ARGB8888 into the client's texture heap (an indirect buffer). */
    const uint32_t b[8]={8,info.texture,6,0,0,16,16,0};
    return control(s,DRM_R128_BLIT,b,CM_R128_BUFFER_BYTES,NULL);
}
static const uint32_t clear_args[8]={R128_BACK,0x12345678u,0,0xffffffffu,0xffffffffu};
static const uint32_t no_args[8];
int main(void) {
    setbuf(stdout,NULL);
    vram=malloc(0xf00000);assert(vram);resource_model.state=RS_RELEASED;
    engine_model.fb=(struct fb_device){.generation=7,.width=640,.height=480,.bpp=32,.size=0x100000,.phys=0xe0000000,.pitch=2560};
    engine_model.active=true;engine_model.io=(struct r128_io){.read=read_model,.write=write_model,.now=now_model,.drain=drain_model,.valid=valid_io};
    engine_model.ddx_reclaim=ddx_reclaim_model;
    registers_model[0x1740/4]=64;registers_model[0x7b8/4]=128;
    for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)registers_model[shared_registers[i]/4]=0x12340000u+i;
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    struct render3d_host h={.alloc=allocate,.free=deallocate};assert(!r128_mesa_owner_attach(s,&h,7));
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.width=640,.height=480,.format=32,.levels=24,.generation=7,.token=4,.bytes=sizeof(struct ciuki_drm_info)};
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&engine_model.fb,true) && held_pins==2 && held_pages && platform.cce);
    /* fx-legacydrm: the module's interrupt installed after the CCE started
     * (r128_driver_irq_preinstall left GEN_INT_CNTL off), the line claimed. */
    assert(irq_claims==1 && irq_member && irq_member_line==10 && platform.owner.irq==10 && !registers_model[0x40/4]);
    for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)assert(registers_model[shared_registers[i]/4]==0x12340000u+i);
    assert(ddx_reclaims==1);
    assert(r128_mesa_owner_stop()==-EBUSY);
    uint32_t pixel=0x89abcdef;a.kind=CIUKI_DRM_UPLOAD;a.format=CIUKI_DRM_TEXTURE;a.resource=0;a.bytes=4;
    assert(!drm_dispatch(s,10,&a,&pixel,4,&engine_model.fb,true));a.kind=CIUKI_DRM_READ;pixel=0;
    assert(!drm_dispatch(s,10,&a,&pixel,4,&engine_model.fb,true) && pixel==0x89abcdef);
    assert(!claim_held && !platform.retained);   /* transfers: CPU copies, the claim left */
    /* fx-legacydrm round 4 (lead decision 1; mesa-drm-port.md L.8.2): the
     * retained claim. The first request saves the 2D owner's registers,
     * starts the CCE and parks the claim with the CCE running (A1); the 2D
     * registers stay the 3D's until the release. */
    {
        uint32_t frame=0;
        assert(!control(s,DRM_R128_CLEAR,clear_args,0,&frame));
        assert(claim_held && claim_parked && park_screen && platform.parked && platform.retained && !engine_model.cpu_safe);
        assert(parks==1 && cce_packets);
        assert(registers_model[0x7fc/4]&(1u<<30));   /* PM4_MICRO_CNTL FREERUN: the CCE keeps running */
        /* The next request resumes the claim; no 2D register is saved again. */
        unsigned r=resumes;
        assert(!control(s,DRM_R128_CLEAR,clear_args,0,NULL) && resumes==r+1 && claim_parked);
        /* A3/A4: each buffered request (BLIT: the original indirect buffer)
         * takes the next free DMA buffer of the original freelist. With the
         * CCE stalled, eight requests take the eight buffers; the ninth waits
         * in r128_freelist_get on LAST_DISPATCH_REG until the engine ran the
         * first, and then reuses buffer 0. */
        cce_hold=1000000;indirect_count=0;
        for(unsigned i=0;i<R128_CCE_BUFFERS;i++)assert(!blit(s));
        assert(!indirect_count);   /* queued, not yet executed: nothing waited */
        cce_hold=200;
        assert(!blit(s));
        assert(indirect_count==R128_CCE_BUFFERS+1 || indirect_count==R128_CCE_BUFFERS);
        cce_step();
        assert(indirect_count==R128_CCE_BUFFERS+1);
        for(unsigned i=0;i<R128_CCE_BUFFERS;i++)assert(indirect_buffer[i]==i);
        assert(indirect_buffer[R128_CCE_BUFFERS]==0);
        /* LAST_DISPATCH_REG: the ninth's age (ages start at 1 on this
         * transport, above r128_do_init_cce's register value 0). */
        assert(registers_model[0x15e4/4]==R128_CCE_BUFFERS+1);
        /* A5: Mesa's frame throttle. Three swaps with the engine stalled:
         * the third reply waits (presenter sleeps) until at most
         * R128_MAX_OUTSTANDING swaps are pending, then shows the hardware's
         * LAST_FRAME_REG. */
        cce_hold=1000000;
        assert(!control(s,DRM_R128_SWAP,no_args,0,&frame) && frame==0);
        assert(!control(s,DRM_R128_SWAP,no_args,0,&frame) && frame==0);
        unsigned slept=sleeps;cce_hold=3;
        assert(!control(s,DRM_R128_SWAP,no_args,0,&frame) && frame>=1 && sleeps>slept);
        assert(!control(s,DRM_R128_CCE_IDLE,no_args,0,&frame) && frame==3);   /* glFinish: all done */
        /* The display worker's hold: a parked claim is kept for
         * R128_MESA_HOLD_US after its last request, then released (A2): the
         * module's idle and stop, the 2D owner's registers back. */
        drm_reap(s,lease_live);
        assert(claim_parked && platform.retained);
        assert(ddx_reclaims==1);   /* parked: the 2D registers are still the 3D's */
        clock_us+=R128_MESA_HOLD_US;
        drm_reap(s,lease_live);
        assert(!claim_held && !platform.parked && !platform.retained && engine_model.cpu_safe && !s->quarantined);
        /* fx-xddxinteg round 2: the release gives the DDX owner the engine
         * back once the CCE stopped and the 2D registers are restored. */
        assert(ddx_reclaims==2);
        assert(!(registers_model[0x7fc/4]&(1u<<30)));   /* the CCE stopped */
        shared_registers_are_2d();
        /* A pending mode change: the request releases at once instead of parking. */
        change_pending=1;
        assert(!control(s,DRM_R128_CLEAR,clear_args,0,NULL) && !claim_held && !platform.retained);
        shared_registers_are_2d();
        assert(ddx_reclaims==3);
        change_pending=0;
        /* PRESENT waits for its swap: nothing it queued writes the scanout
         * when the claim parks, so the desktop's CPU presents may pass. */
        assert(!control(s,DRM_R128_CLEAR,clear_args,0,NULL) && claim_parked);
        presents_seen=0;
        cce_hold=50;   /* the engine late: only PRESENT's own idle lets its swap run before the park */
    }
    a.kind=CIUKI_DRM_PRESENT;a.bytes=0;assert(!drm_dispatch(s,10,&a,NULL,0,&engine_model.fb,true));
    assert(presents_seen==1 && claim_parked && park_screen && platform.retained);
    /* fx-legacydrm round 3 (lead decision 6): a power pass keeps the client:
     * suspend stops nothing that runs (synchronous CCE) and remembers
     * GEN_INT_CNTL; the modelled power loss clears the shared 2D registers,
     * the microcode-visible ring state and bus mastering; resume repairs
     * them, and the next PRESENT runs on the same client. */
    {
        /* fx-legacydrm round 4: suspended with the CCE retained and the claim
         * parked: the suspend stops the CCE, the registers kept for resume are
         * the 2D owner's (saved at the first request), and the next request
         * resumes the parked claim and starts the CCE again. */
        in_section=1;
        assert(r128_mesa_owner_power(true)==-EINVAL);
        assert(ddx_reclaims==3);   /* PRESENT parked again: no release */
        assert(!r128_mesa_owner_power(false) && platform.suspended && platform.cce && !platform.retained);
        assert(ddx_reclaims==3);
        assert(!(registers_model[0x7fc/4]&(1u<<30)));
        assert(r128_mesa_owner_power(false)==-EINVAL);
        for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)registers_model[shared_registers[i]/4]=0;
        registers_model[0x700/4]=registers_model[0x17c/4]=0;pci_command&=~4u;
        assert(!r128_mesa_owner_power(true) && !platform.suspended && (pci_command&4u));
        assert(ddx_reclaims==4);   /* fx-xddxinteg round 2: resume reclaims as a release does */
        assert(registers_model[0x700/4] && registers_model[0x17c/4]);
        shared_registers_are_2d();
        in_section=0;
    }
    assert(claim_parked);
    assert(!drm_dispatch(s,10,&a,NULL,0,&engine_model.fb,true) && !s->quarantined && presents_seen==2 && claim_parked);
    stuck=1;assert(drm_dispatch(s,10,&a,NULL,0,&engine_model.fb,true)==-EBUSY && s->quarantined && !s->admission && !engine_model.cpu_safe);
    assert(!claim_held && !in_section);   /* a lost owner's claim is left, not parked */
    assert(drm_close_service(s)==-EBUSY && held_pins==2 && held_pages && !revoked);
    stuck=0;registers_model[0x710/4]=registers_model[0x714/4]&0x7fffffffu;
    assert(!drm_close_service(s) && !held_pins && !held_pages && !allocations && revoked==1 && !(pci_command&4));
    /* fx-legacydrm: the original r128_do_cleanup_cce uninstalled it; the claim went after. */
    assert(!irq_member && !irq_claims && !platform.owner.irq && !irq_bound);
    assert(!r128_mesa_owner_stop());free(s);free(vram);
    assert(!r128_mesa_owner_power(false));   /* no client: nothing to keep */
    /* fx-legacydrm round 4 (A7): bounded waits. A fresh owner and client;
     * the engine never runs: the ninth buffered request gives up after
     * R128_MESA_WAIT_US (the owner's loss, quarantined, nothing freed);
     * then the frame throttle on another client does the same. */
    for(unsigned round=0;round<2;round++) {
        memset(&platform,0,sizeof(platform));platform.claim=-1;
        memset(&engine_model,0,sizeof(engine_model));
        engine_model.fb=(struct fb_device){.generation=7,.width=640,.height=480,.bpp=32,.size=0x100000,.phys=0xe0000000,.pitch=2560};
        engine_model.active=true;engine_model.io=(struct r128_io){.read=read_model,.write=write_model,.now=now_model,.drain=drain_model,.valid=valid_io};
        vram=malloc(0xf00000);assert(vram);
        s=calloc(1,sizeof(*s));assert(s);assert(!r128_mesa_owner_attach(s,&h,7));
        a=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.width=640,.height=480,.format=32,.levels=24,.generation=7,.token=4,.bytes=sizeof(info)};
        assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&engine_model.fb,true));
        unsigned slept=sleeps;uint64_t started=clock_us;
        if(!round) {
            cce_hold=UINT32_MAX;
            for(unsigned i=0;i<R128_CCE_BUFFERS;i++)assert(!blit(s));
            assert(blit(s)==-EBUSY);
        } else {
            assert(!control(s,DRM_R128_SWAP,no_args,0,NULL) && !control(s,DRM_R128_SWAP,no_args,0,NULL));
            cce_hold=UINT32_MAX;
            for(unsigned i=0;i<2;i++)assert(!control(s,DRM_R128_SWAP,no_args,0,NULL));
            assert(control(s,DRM_R128_SWAP,no_args,0,NULL)==-EBUSY);
        }
        assert(clock_us-started>=R128_MESA_WAIT_US && sleeps>slept && s->quarantined && platform.lost && !claim_held);
        assert(platform.cce && held_pins==2 && drm_close_service(s));   /* the owner's loss: everything pinned */
        /* Explicit requalification in the fixture: the engine runs again and
         * the client closes through the normal release and teardown. */
        cce_hold=0;platform.lost=false;platform.owner.ready=1;engine_model.quarantined=false;engine_model.active=true;
        s->quarantined=false;s->admission=true;
        assert(!drm_close_service(s) && !platform.cce && !held_pins && !held_pages && !claim_held && !irq_claims);
        assert(!r128_mesa_owner_stop());
        free(s);free(vram);next_pfn=0;
    }
    /* fx-legacydrm round 5 (mesa-drm-port.md L.10): page flip on the
     * production dispatcher, owner, platform, verifier and CCE transport. */
    {
        memset(&platform,0,sizeof(platform));platform.claim=-1;
        memset(&engine_model,0,sizeof(engine_model));
        engine_model.fb=(struct fb_device){.generation=7,.width=640,.height=480,.bpp=32,.size=0x100000,.phys=0xe0000000,.pitch=2560};
        engine_model.active=true;engine_model.io=(struct r128_io){.read=read_model,.write=write_model,.now=now_model,.drain=drain_model,.valid=valid_io};
        registers_model[0x224/4]=0;registers_model[0x228/4]=0x200u;   /* the console's scanout (a CNTL bit kept) */
        vram=malloc(0xf00000);assert(vram);
        s=calloc(1,sizeof(*s));assert(s);assert(!r128_mesa_owner_attach(s,&h,7));
        struct ciuki_w32_render3d_args o={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_QUERY,.width=640,.height=480,.format=32,.levels=24,
            .generation=7,.token=4,.bytes=sizeof(info)};
        /* QUERY plans no flip; a window drawable or the desktop's token
         * (drm_dispatch) neither; an 80-byte record of an earlier SDK gets
         * the same layout and no flag; a client smaller than the leased mode
         * or a mode whose pitch is not the planes' neither. */
        memset(&info,0xee,sizeof(info));
        assert(!drm_dispatch_lease(s,10,&o,&info,sizeof(info),&engine_model.fb) && !info.flags);
        o.kind=CIUKI_DRM_OPEN;memset(&info,0xee,sizeof(info));
        assert(!drm_dispatch(s,10,&o,&info,sizeof(info),&engine_model.fb,true) && !info.flags);
        struct ciuki_drm_info plain=info;
        o.kind=CIUKI_DRM_CLOSE;o.bytes=0;assert(!drm_dispatch(s,10,&o,NULL,0,&engine_model.fb,true) && !held_pages);next_pfn=0;
        o.kind=CIUKI_DRM_OPEN;o.bytes=CIUKI_DRM_INFO_V1_BYTES;o.context=0;memset(&info,0xee,sizeof(info));
        assert(!drm_dispatch_lease(s,10,&o,&info,CIUKI_DRM_INFO_V1_BYTES,&engine_model.fb) && info.flags==0xeeeeeeeeu);
        assert(!memcmp(&info,&plain,CIUKI_DRM_INFO_V1_BYTES-8) && info.back==plain.back);
        o.kind=CIUKI_DRM_CLOSE;o.bytes=0;assert(!drm_dispatch(s,10,&o,NULL,0,&engine_model.fb,true) && !held_pages);next_pfn=0;
        o.kind=CIUKI_DRM_OPEN;o.bytes=sizeof(info);o.context=0;o.width=320;o.height=240;
        assert(!drm_dispatch_lease(s,10,&o,&info,sizeof(info),&engine_model.fb) && !info.flags);
        o.kind=CIUKI_DRM_CLOSE;o.bytes=0;assert(!drm_dispatch(s,10,&o,NULL,0,&engine_model.fb,true) && !held_pages);next_pfn=0;
        engine_model.fb.pitch=4096;   /* a padded scanout pitch: the planes' 2560 cannot be shown */
        o.kind=CIUKI_DRM_OPEN;o.bytes=sizeof(info);o.context=0;o.width=640;o.height=480;
        assert(!drm_dispatch_lease(s,10,&o,&info,sizeof(info),&engine_model.fb) && !info.flags);
        struct cm_r128_wire *w=(void *)wire_bytes;
        struct ciuki_w32_render3d_args f={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_CONTROL,.resource=DRM_R128_FLIP,.generation=7,
            .token=4,.context=o.context,.bytes=sizeof(*w)};
        memset(wire_bytes,0,sizeof(wire_bytes));w->version=CM_R128_WIRE_VERSION;
        assert(drm_dispatch(s,10,&f,w,sizeof(*w),&engine_model.fb,true)==-EOPNOTSUPP && !s->quarantined);
        o.kind=CIUKI_DRM_CLOSE;o.bytes=0;assert(!drm_dispatch(s,10,&o,NULL,0,&engine_model.fb,true) && !held_pages);next_pfn=0;
        engine_model.fb.pitch=2560;
        /* The full-screen lease's OPEN: the planes are scanouts, FLIP admitted. */
        o.kind=CIUKI_DRM_OPEN;o.bytes=sizeof(info);o.context=0;
        assert(!drm_dispatch_lease(s,10,&o,&info,sizeof(info),&engine_model.fb) && info.flags==CIUKI_DRM_INFO_PAGE_FLIP);
        assert(info.front==plain.front && info.back==plain.back && info.color_pitch==2560);
        f.context=o.context;
        /* Three flips through the CCE model: r128_do_init_pageflip by MMIO
         * at the first (the front shown, the latch on), then the ring's
         * CRTC_OFFSET after WAIT_UNTIL_PAGE_FLIPPED: back, front, back. */
        const uint32_t pages[3]={info.back,info.front,info.back};
        /* fx-legacydrm round 6 (R5-6): each FLIP tells the display the plane
         * it shows. The engine is late (cce_hold): unsettled, no wait, unless
         * the lease's software pointer is owed (the second flip): then the
         * claim parks only once LAST_FRAME_REG reached the flip's frame. */
        cce_hold=100000;
        for(unsigned i=0;i<3;i++) {
            memset(wire_bytes,0,sizeof(wire_bytes));w->version=CM_R128_WIRE_VERSION;
            w->state.pfAllowPageFlip=1;w->state.pfCurrentPage=(int)(i&1u);
            unsigned slept=sleeps,calls=shown_calls;
            pointer_owed_model=i==1;
            if(i==1)cce_hold=5;
            assert(!drm_dispatch(s,10,&f,w,sizeof(*w),&engine_model.fb,true));
            assert(registers_model[0x228/4]==(0x200u|(1u<<16)) && claim_parked && platform.retained);
            assert(shown_offset_seen==pages[i] && platform.shown_offset==pages[i] && shown_calls>calls);
            if(i==1)assert(shown_settled_seen && platform.shown_settled && sleeps>slept && registers_model[0x15e0/4]==platform.shown_frame);
            else assert(!shown_settled_seen && sleeps==slept);
            if(i==1)cce_hold=100000;
            cce_step();
            assert(registers_model[0x224/4]==pages[i] && registers_model[0x1720/4]==1u);
        }
        pointer_owed_model=0;cce_hold=0;
        /* fx-legacydrm round 5 (L.11): the display's kept power cycle does
         * not keep a page-flipping client: refused, nothing touched, the
         * owner not lost (the display's stop path decides). */
        in_section=1;
        assert(r128_mesa_owner_power(false)==-EBUSY && !platform.lost && !platform.suspended && platform.cce);
        in_section=0;
        /* PRESENT is refused before any section (no claim taken, no quarantine). */
        unsigned r=resumes;
        o.kind=CIUKI_DRM_PRESENT;o.bytes=0;
        assert(drm_dispatch(s,10,&o,NULL,0,&engine_model.fb,true)==-EINVAL && resumes==r && !s->quarantined && claim_parked);
        /* fx-legacydrm round 6 (R5-6): the display worker's release (the CCE
         * idle ran every flip) settles the shown plane. */
        clock_us+=R128_MESA_HOLD_US+1000;
        assert(!poll(NULL) && !claim_held && !platform.retained && shown_settled_seen && shown_offset_seen==info.back);
        /* A refused close (the engine stuck) still writes the console's
         * scanout back and keeps everything; the retry completes: the module's
         * cleanup (page 0 by the ring, page 1 being shown), idle, the saved
         * CRTC_OFFSET/CNTL again, then the release and the heap's return. */
        stuck=1;o.kind=CIUKI_DRM_CLOSE;
        assert(drm_dispatch(s,10,&o,NULL,0,&engine_model.fb,true)==-EBUSY && s->drm && s->quarantined && held_pins==2);
        assert(registers_model[0x224/4]==0 && registers_model[0x228/4]==0x200u);
        assert(shown_offset_seen==0 && shown_settled_seen && !platform.shown_offset);   /* R5-6: row 0 followed again */
        stuck=0;registers_model[0x710/4]=registers_model[0x714/4]&0x7fffffffu;
        platform.lost=false;platform.owner.ready=1;engine_model.quarantined=false;engine_model.active=true;
        s->quarantined=false;s->admission=true;   /* explicit requalification in the fixture */
        assert(!drm_close_service(s) && !s->drm && !held_pins && !held_pages && !platform.cce);
        assert(registers_model[0x224/4]==0 && registers_model[0x228/4]==0x200u && !claim_held);
        assert(!r128_mesa_owner_stop());
        free(s);free(vram);next_pfn=0;
        puts("r128 page flip (fx-legacydrm round 5): a full-screen lease's OPEN only (not QUERY, a window or desktop "
             "token, an 80-byte record, a smaller client or a padded scanout pitch), three original r128_cce_flip through "
             "the CCE (init by MMIO, CRTC_OFFSET by the ring), PRESENT refused untouched, the close's cleanup restoring the "
             "console scanout also when refused, heap returned after it PASS");
        puts("r128 page flip shown plane (fx-legacydrm round 6, R5-6): each flip tells the display the plane it shows, "
             "unsettled without a wait while the engine is late, the claim parked only after LAST_FRAME_REG reached the "
             "flip while the lease's software pointer is owed, settled by the poll's release, row 0 at the close also "
             "when refused PASS");
    }
    assert(!allocations);
    /* fx-kmod K2 (KM10.5): RAGE128.CKM's exit gives the aperture window back once, never while the
     * heap is mapped or claimed. */
    platform.claim=3; rage128_mesa_module_release(); assert(!window_releases);   /* a heap claim still held */
    platform.claim=-1; platform.linear=NULL;
    void *window=platform.window; rage128_mesa_module_release();
    assert(window_releases==(window ? 1u : 0u) && !platform.window && !platform.capacity);
    rage128_mesa_module_release(); assert(window_releases==(window ? 1u : 0u));
    puts("RAGE128.CKM exit: the Mesa platform's aperture window given back once, kept while the heap is held PASS");
    assert(prepares && !preparing);   /* every heap reservation closed its display preparation */
    puts("r128 production platform: existing PCI owner, firmware, real PFN/pin bindings, heap guards, state restore, "
         "power pass keeping the client (fx-legacydrm round 3), quarantine and deferred release PASS");
    puts("r128 asynchronous CCE (fx-legacydrm round 4): retained claim parked between requests with the CCE running, "
         "resumed by the next request, 8 DMA buffers of the original freelist reused by LAST_DISPATCH_REG age, Mesa's "
         "2-frame throttle on the hardware LAST_FRAME_REG, release after the hold and for a pending mode change with the "
         "2D registers back, PRESENT waiting for its swap, power with the claim parked, bounded buffer and frame waits PASS");
}
