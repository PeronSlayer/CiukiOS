/* SPDX-License-Identifier: MIT
 * Production platform/dispatcher/CCE with fake PCI, PFNs, pins and MMIO. */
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
static int in_section;
static unsigned next_pfn,held_pages,held_pins,allocations,revoked,stuck,valid_model=1;
static bool pfn_live[256];
static uint32_t read_model(void *ctx,unsigned reg) { (void)ctx;assert(in_section);return registers_model[reg/4]; }
static void write_model(void *ctx,unsigned reg,uint32_t value) {
    (void)ctx;assert(in_section);registers_model[reg/4]=value;
    if(reg==0x714 && value && !(value&0x80000000u)) {
        const uint32_t *ring=platform.dma[0].pointer;
        unsigned head=registers_model[0x710/4],mask=R128_CCE_RING_BYTES/4-1;
        /* fx-legacydrm round 3: PRESENT is the original r128_cce_dispatch_swap
         * run by the client's verifier: BITBLT_MULTI (7 words) then the swap's
         * LAST_FRAME_REG write (PACKET0 0x15e0, 2 words). */
        assert(((value-head)&mask)==9 && ring[head]==0xc0059b00u);
        assert((ring[(head+1)&mask]&0x72000000u)==0x72000000u); /* memory copy, clips/mask disabled */
        assert((ring[(head+2)&mask]&0x1fffffu)==0x101000u/32u); /* the client's private front */
        assert(!(ring[(head+3)&mask]&0x1fffffu) && (ring[(head+3)&mask]>>21)==2560u/4u/8u); /* authenticated visible scanout only */
        assert(ring[(head+7)&mask]==0x15e0u/4u);
    }
    if(reg==0x714 && !stuck)registers_model[0x710/4]=value&0x7fffffffu;
}
static uint64_t now_model(void *ctx) { (void)ctx;static uint64_t time;return time++; }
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
int fbdev_render3d_enter(uint32_t generation) { assert(!in_section);if(generation!=engine_model.fb.generation)return -EBUSY;in_section=1;return 0; }
void fbdev_render3d_leave(void) { assert(in_section);in_section=0; }
void fbdev_render3d_yield(void) { assert(in_section); }
bool fbdev_render3d_interrupted(void) { return false; }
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
int main(void) {
    setbuf(stdout,NULL);
    vram=malloc(0xf00000);assert(vram);resource_model.state=RS_RELEASED;
    engine_model.fb=(struct fb_device){.generation=7,.width=640,.height=480,.bpp=32,.size=0x100000,.phys=0xe0000000,.pitch=2560};
    engine_model.active=true;engine_model.io=(struct r128_io){.read=read_model,.write=write_model,.now=now_model,.drain=drain_model,.valid=valid_io};
    registers_model[0x1740/4]=64;registers_model[0x7b8/4]=128;
    for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)registers_model[shared_registers[i]/4]=0x12340000u+i;
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    struct render3d_host h={.alloc=allocate,.free=deallocate};assert(!r128_mesa_owner_attach(s,&h,7));
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.width=640,.height=480,.format=32,.levels=24,.generation=7,.token=4,.bytes=sizeof(struct ciuki_drm_info)};
    struct ciuki_drm_info info;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&engine_model.fb,true) && held_pins==2 && held_pages && platform.cce);
    /* fx-legacydrm: the module's interrupt installed after the CCE started
     * (r128_driver_irq_preinstall left GEN_INT_CNTL off), the line claimed. */
    assert(irq_claims==1 && irq_member && irq_member_line==10 && platform.owner.irq==10 && !registers_model[0x40/4]);
    for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)assert(registers_model[shared_registers[i]/4]==0x12340000u+i);
    assert(r128_mesa_owner_stop()==-EBUSY);
    uint32_t pixel=0x89abcdef;a.kind=CIUKI_DRM_UPLOAD;a.format=CIUKI_DRM_TEXTURE;a.resource=0;a.bytes=4;
    assert(!drm_dispatch(s,10,&a,&pixel,4,&engine_model.fb,true));a.kind=CIUKI_DRM_READ;pixel=0;
    assert(!drm_dispatch(s,10,&a,&pixel,4,&engine_model.fb,true) && pixel==0x89abcdef);
    a.kind=CIUKI_DRM_PRESENT;a.bytes=0;assert(!drm_dispatch(s,10,&a,NULL,0,&engine_model.fb,true));
    /* fx-legacydrm round 3 (lead decision 6): a power pass keeps the client:
     * suspend stops nothing that runs (synchronous CCE) and remembers
     * GEN_INT_CNTL; the modelled power loss clears the shared 2D registers,
     * the microcode-visible ring state and bus mastering; resume repairs
     * them, and the next PRESENT runs on the same client. */
    {
        in_section=1;
        assert(r128_mesa_owner_power(true)==-EINVAL);
        assert(!r128_mesa_owner_power(false) && platform.suspended && platform.cce);
        assert(r128_mesa_owner_power(false)==-EINVAL);
        for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)registers_model[shared_registers[i]/4]=0;
        registers_model[0x700/4]=registers_model[0x17c/4]=0;pci_command&=~4u;
        assert(!r128_mesa_owner_power(true) && !platform.suspended && (pci_command&4u));
        assert(registers_model[0x700/4] && registers_model[0x17c/4]);
        for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)assert(registers_model[shared_registers[i]/4]==0x12340000u+i);
        in_section=0;
    }
    assert(!drm_dispatch(s,10,&a,NULL,0,&engine_model.fb,true) && !s->quarantined);
    stuck=1;assert(drm_dispatch(s,10,&a,NULL,0,&engine_model.fb,true)==-EBUSY && s->quarantined && !s->admission && !engine_model.cpu_safe);
    assert(drm_close_service(s)==-EBUSY && held_pins==2 && held_pages && !revoked);
    stuck=0;registers_model[0x710/4]=registers_model[0x714/4]&0x7fffffffu;
    assert(!drm_close_service(s) && !held_pins && !held_pages && !allocations && revoked==1 && !(pci_command&4));
    /* fx-legacydrm: the original r128_do_cleanup_cce uninstalled it; the claim went after. */
    assert(!irq_member && !irq_claims && !platform.owner.irq && !irq_bound);
    assert(!r128_mesa_owner_stop());free(s);free(vram);
    assert(!r128_mesa_owner_power(false));   /* no client: nothing to keep */
    puts("r128 production platform: existing PCI owner, firmware, real PFN/pin bindings, heap guards, state restore, "
         "power pass keeping the client (fx-legacydrm round 3), quarantine and deferred release PASS");
}
