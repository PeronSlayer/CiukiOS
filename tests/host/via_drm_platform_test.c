/* SPDX-License-Identifier: MIT; real kernel platform on PMM/IRQ/AGP models. */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#include <ciuki/agp.h>
#include <ciuki/task.h>
#include "../../src/kernel/drivers/video/unichrome/via_platform.h"
#include "../../src/kernel/drivers/video/unichrome/via_drm/master.h"
#include "../../src/kernel/drivers/video/drm/dri1_irq_kernel.h"
#include "../../src/kernel/drivers/video/drm/shared_map.h"
#include "../../src/kernel/drivers/video/xddx/include/xddx_services.h"
#include "../../src/kernel/drivers/video/xddx/include/xddx_drm.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define POOL_BASE 0x02000000u
static _Alignas(4096) uint8_t pool[4u<<20], mmio[UC_MMIO_BYTES];
static unsigned cursor=1, pages_live, pins, irq_claimed, attached, released, handler_calls, windows;
static int pin_error, unpin_error, stop_error, quiesce_error, detach_error;
static bool lease_valid=true;
static struct uc_via_stats device_stats;
static unsigned master_stops;
static struct uc_via_master_config config;
static struct uc_engine engine;
static struct fb_device fb={.phys=0xd0000000,.generation=42};
static struct pci_func pci={.bus=1,.vendor=0x1106,.device=0x3122,.irq_line=11,.irq_pin=1,.bar={0xd0000000,0xf0000000}};
static struct dri1_device *bound;
static uint32_t agp_state;
static unsigned agp_mode=2;
unsigned system_agp_setting(void) { return agp_mode; }
void *uc_via_test_p2v(uint32_t p) { assert(p>=POOL_BASE && p<POOL_BASE+sizeof(pool));return pool+(p-POOL_BASE); }
uint32_t pmm_alloc_contig(uint32_t pages)
{ assert((cursor+pages)*4096<sizeof(pool));uint32_t p=POOL_BASE+cursor*4096;cursor+=pages;pages_live+=pages;return p; }
void pmm_free(uint32_t p) { assert(p>=POOL_BASE && pages_live);pages_live--; }
int mm_pin(struct mm_pin *p)
{ assert(p->generation==42 && !p->ticket && p->pages && p->direction==MM_PIN_BIDIRECTIONAL);if(pin_error) return pin_error;p->ticket=1;pins+=p->pages;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation)
{ assert(p->generation==generation && p->ticket);if(unpin_error) return unpin_error;pins-=p->pages;p->ticket=0;return 0; }
void klog(const char *fmt,...) { (void)fmt; }
int kvsnprintf(char *s,size_t n,const char *fmt,va_list ap) { return vsnprintf(s,n,fmt,ap); }
int ksnprintf(char *s,size_t n,const char *fmt,...) { va_list ap;va_start(ap,fmt);int result=vsnprintf(s,n,fmt,ap);va_end(ap);return result; }
static unsigned borrowed;
static bool (*borrow_valid)(void *,uint64_t);
static void *borrow_ctx;
static uint64_t borrow_epoch;
static int rebind_error;
bool registry_valid(int h,gen_t generation)
{ return h==fb.handle && fb.present && generation==fb.generation && lease_valid; }
const struct xddx_drm_ops uc_via_master_drm_ops={0};
int uc_via_master_transport_bind(struct uc_via_master *m,void *ctx,uint64_t epoch,
    bool (*valid)(void *,uint64_t),const char *bus,struct uc_via_master_transport **out)
{ assert(m==(void *)1 && epoch==42 && !borrowed && valid(ctx,epoch) && !strcmp(bus,"pci:0000:01:00.0"));borrow_epoch=epoch;borrow_valid=valid;borrow_ctx=ctx;borrowed=1;*out=(void *)4;return 0; }
int uc_via_master_transport_unbind(struct uc_via_master_transport *t)
{ assert(t==(void *)4 && borrowed);if(!borrow_valid(borrow_ctx,borrow_epoch))return -ESTALE;borrowed=0;return 0; }
int uc_via_master_transport_rebind(struct uc_via_master_transport *t,uint64_t old,uint64_t next)
{
    assert(t==(void *)4 && borrowed && old==borrow_epoch && borrow_valid(borrow_ctx,next));
    if (rebind_error) return rebind_error;
    borrow_epoch=next;return 0;
}
int uc_via_master_ddx_attach(void *t,void *r,size_t n) { (void)t;(void)r;(void)n;return -ENODEV; }
int uc_via_master_ddx_retire(void *t) { assert(t==(void *)4);return device_stats.open_files>1?-EBUSY:0; }
int uc_via_master_ddx_vt(void *t,unsigned event) { assert(t==(void *)4);(void)event;return -ENODEV; }
void task_sleep_ms(uint32_t ms) { assert(ms); }
struct task *g_current;   /* fx-chromerec Part 7: may_sleep reads the running task */
void *vmm_reserve_mmio(uint32_t bytes) { windows++;return bytes==2u<<20 ? (void *)0xa0000000 : (void *)0xa1000000; }
void *vmm_replace_mmio(void *window,uint32_t capacity,uint32_t physical,uint32_t bytes)
{ assert(capacity==bytes && physical>=0xe0000000);return window; }
void vmm_release_mmio(void *window,uint32_t bytes) { assert(window && bytes && windows);windows--; }
static uint32_t rd(void *ctx,unsigned reg) { (void)ctx;return *(uint32_t *)(mmio+reg); }
static void wr(void *ctx,unsigned reg,uint32_t value) { (void)ctx;*(uint32_t *)(mmio+reg)=value; }
static bool valid(void *ctx) { (void)ctx;return lease_valid; }
static uint64_t clock_us(void *ctx) { (void)ctx;return 10000; }
void uc_engine_quarantine(struct uc_engine *e,const char *reason) { e->quarantined=true;e->reason=reason; }
struct uc_via_master *uc_via_master_start(const struct uc_via_master_config *c) { config=*c;return (void *)1; }
int uc_via_master_stop(struct uc_via_master *m) { assert(m==(void *)1);master_stops++;return stop_error; }
struct uc_via_device *uc_via_master_device(struct uc_via_master *m) { return m ? (void *)2 : NULL; }
int uc_via_engine_claim(struct uc_via_device *d) { assert(d==(void *)2);return quiesce_error; }
void uc_via_engine_release(struct uc_via_device *d) { assert(d==(void *)2); }
void uc_via_stats_get(const struct uc_via_device *d,struct uc_via_stats *s)
{ assert(d==(void *)2);*s=device_stats;s->maps_ready=true; }
int uc_via_irq_handler(struct uc_via_device *d) { assert(d==(void *)2);handler_calls++;return 1; }
static uint32_t lock(void *ctx) { (void)ctx;return 0; }
static void unlock(void *ctx,uint32_t f) { (void)ctx;assert(!f); }
static int attach(void *ctx,unsigned slot,unsigned line) { (void)ctx;assert(!slot && line==11);attached++;return 0; }
static int detach(void *ctx,unsigned slot,unsigned line)
{ (void)ctx;assert(!slot && line==11);if(detach_error) return detach_error;assert(attached);attached--;return 0; }
static uint64_t irq_now(void *ctx) { return clock_us(ctx); }
static void wake(void *ctx,unsigned slot,unsigned queue) { (void)ctx;(void)slot;(void)queue; }
static int wait_irq(void *ctx,unsigned slot,unsigned queue,const volatile uint32_t *word,uint32_t seen,uint32_t ms)
{ (void)ctx;(void)slot;(void)queue;(void)word;(void)seen;(void)ms;return 0; }
const struct dri1_platform dri1_kernel_platform={.lock=lock,.unlock=unlock,.now_us=irq_now,.attach=attach,.detach=detach,.wake=wake,.wait=wait_irq};
int dri1_kernel_claim(unsigned slot,const struct pci_func *p,const char *owner)
{ assert(!slot && p==&pci && !strcmp(owner,"unichrome-drm"));irq_claimed++;return 11; }
int dri1_kernel_bind(unsigned slot,struct dri1_device *d) { assert(!slot);bound=d;return 0; }
int dri1_kernel_release(unsigned slot)
{ assert(!slot);if(attached && dri1_irq_detach(bound)) return -EBUSY;irq_claimed--;released++;return 0; }
int ciuki_agp_pci_master(const struct ciuki_agp_pci *p) { assert(p->device==pci.device && p->bar[1]==pci.bar[1]);return 0; }
int ciuki_agp_bringup(const struct ciuki_agp_pci *p,struct ciuki_agp_status *s)
{ assert(p->device==pci.device);*s=(struct ciuki_agp_status){.aperture_base=0xe0000000};return 0; }
int ciuki_agp_drm_acquire(void) { assert(!agp_state);agp_state=1;return 0; }
int ciuki_agp_drm_release(void) { assert(agp_state==1);agp_state=0;return 0; }
int ciuki_agp_drm_info(struct ciuki_agp_info *i) { *i=(struct ciuki_agp_info){.mode=0x1f,.aperture_base=0xe0000000,.bridge_vendor=0x1106,.bridge_device=0x3123};return 0; }
int ciuki_agp_drm_enable(uint32_t mode) { assert(mode==0x1a);return 0; }
int ciuki_agp_drm_alloc(uint32_t bytes,uint32_t *h) { assert(bytes==32u<<20);*h=7;return 0; }
int ciuki_agp_drm_bind(uint32_t h,uint32_t off,uint32_t *bus) { assert(h==7 && !off);*bus=0xe0000000;return 0; }
int ciuki_agp_drm_unbind(uint32_t h) { assert(h==7);return 0; }
int ciuki_agp_drm_free(uint32_t h) { assert(h==7);return 0; }
struct drm_shared_map *drm_shared_map_create(void *p,uint32_t bytes) { assert(p && bytes==8192);return (void *)3; }
int drm_shared_map_control(struct drm_shared_map *m,uint32_t pid,uint32_t cmd,void *r,uint32_t n)
{ assert(m==(void *)3 && pid && cmd && r && n);return 0; }
int drm_shared_map_close(struct drm_shared_map *m) { assert(m==(void *)3);return 0; }
int main(void)
{
    engine.fb=&fb;engine.generation=42;engine.io=(struct uc_io){.read=rd,.write=wr,.valid=valid,.now=clock_us};
    uc_via_kernel_bind(&engine,&pci,mmio,16u<<20);
    assert(engine.drm_start && engine.drm_stop && engine.drm_quiesce);
    assert(!engine.drm_start(&engine,0x100000,0xf00000) && engine.drm==(void *)2);
    assert(config.heap_first==0x100000 && config.heap_bytes==0xf00000 && config.irq==11);
    const struct uc_via_platform *p=&config.platform;
    assert(!p->set_master(p->ctx));p->write32(NULL,4,0x12345678);assert(p->read32(NULL,4)==0x12345678);
    p->write8(NULL,9,0x12);assert(p->read8(NULL,9)==0x12);
    /* fx-chromerec Part 7 (review r4 finding 2): sync.c thread_context's
     * rule; without a running task (or, on i686, with interrupts off) the
     * module's DRI lock never waits. */
    struct task running={0};
    assert(p->may_sleep && !p->may_sleep(p->ctx));
    running.state=T_RUNNING;g_current=&running;assert(p->may_sleep(p->ctx));
    running.state=T_BLOCKED;assert(!p->may_sleep(p->ctx));g_current=NULL;
    lease_valid=false;p->write32(NULL,4,0);assert(p->read32(NULL,4)==UINT32_MAX && rd(NULL,4)==0x12345678);lease_valid=true;
    pin_error=-ENOMEM;assert(!p->alloc(NULL,9000) && !pins && !pages_live);pin_error=0;
    void *allocation=p->alloc(NULL,9000);assert(allocation && !((uintptr_t)allocation&4095) && pins==pages_live);
    uint32_t bus_address=p->virt_to_bus(NULL,allocation);assert(bus_address && p->virt_to_bus(NULL,(char *)allocation+8192)==bus_address+8192);
    assert(!p->virt_to_bus(NULL,mmio) && p->pin(NULL,mmio)==-EFAULT && !p->pin(NULL,allocation));
    unpin_error=-EBUSY;p->free(NULL,allocation);assert(pins && pages_live);unpin_error=0;p->free(NULL,allocation);assert(!pins && !pages_live);
    void *page=p->page_alloc(NULL);assert(page && p->virt_to_bus(NULL,page));p->page_free(NULL,page);assert(!pins && !pages_live);
    assert(!uc_via_kernel_dma_alloc(&engine,41,9000));
    lease_valid=false;assert(!uc_via_kernel_dma_alloc(&engine,42,9000));lease_valid=true;
    device_stats.lost=true;assert(!uc_via_kernel_dma_alloc(&engine,42,9000));device_stats.lost=false;
    assert(!uc_via_kernel_dma_alloc(&engine,42,0) && !uc_via_kernel_dma_alloc(&engine,42,SIZE_MAX));
    pin_error=-ENOMEM;assert(!uc_via_kernel_dma_alloc(&engine,42,9000) && !pins && !pages_live);pin_error=0;
    allocation=uc_via_kernel_dma_alloc(&engine,42,9000);
    assert(allocation && pins==pages_live && p->virt_to_bus(NULL,(char *)allocation+8999));
    unsigned retained_pages=pages_live;p->free(NULL,allocation);assert(pages_live==retained_pages);
    assert(!p->pin(NULL,allocation) && !p->pin(NULL,(char *)allocation+8192));
    unsigned stops=master_stops;
    assert(engine.drm_stop(&engine)==-EBUSY && master_stops==stops && engine.drm);
    assert(uc_via_kernel_dma_free(&engine,41,allocation,9000)==-ESTALE);
    engine.generation++;assert(uc_via_kernel_dma_free(&engine,42,allocation,9000)==-ESTALE);engine.generation--;
    fb.generation++;assert(uc_via_kernel_dma_free(&engine,42,allocation,9000)==-ESTALE);fb.generation--;
    assert(uc_via_kernel_dma_free(&engine,42,(char *)allocation+16,9000)==-EINVAL);
    assert(uc_via_kernel_dma_free(&engine,42,allocation,8999)==-EINVAL);
    device_stats.pinned_pages=1;assert(uc_via_kernel_dma_free(&engine,42,allocation,9000)==-EBUSY);device_stats.pinned_pages=0;
    device_stats.staging_buffers=1;assert(uc_via_kernel_dma_free(&engine,42,allocation,9000)==-EBUSY);device_stats.staging_buffers=0;
    device_stats.lost=true;assert(uc_via_kernel_dma_free(&engine,42,allocation,9000)==-EIO);device_stats.lost=false;
    unpin_error=-EBUSY;assert(uc_via_kernel_dma_free(&engine,42,allocation,9000)==-EBUSY && pins && pages_live);unpin_error=0;
    assert(!uc_via_kernel_dma_free(&engine,42,allocation,9000) && !pins && !pages_live);
    assert(uc_via_kernel_dma_free(&engine,42,allocation,9000)==-EINVAL);
    const struct uc_via_agp *a=&config.agp;
    agp_mode=0;assert(a->acquire(a->ctx)==-ENODEV && !agp_state);agp_mode=2;
    assert(!a->acquire(a->ctx));
    uint32_t mode,base,handle;uint16_t vendor,device;assert(!a->info(a->ctx,&mode,&base,&vendor,&device) && mode==0x1f && base==0xe0000000);
    assert(!a->enable(a->ctx,0x1a) && !a->alloc(a->ctx,32u<<20,&handle) && !a->bind(a->ctx,handle,0));
    assert(!p->ioremap(NULL,0xe0000000,32u<<20));
    void *heap=p->ioremap(NULL,0xe0000000,30u<<20),*ring=p->ioremap(NULL,0xe1e00000,2u<<20);assert(heap && ring && windows==2);
    p->iounmap(NULL,ring,2u<<20);p->iounmap(NULL,heap,30u<<20);assert(!windows);
    assert(!a->unbind(a->ctx,handle) && !a->free(a->ctx,handle) && !a->release(a->ctx));
    assert(!p->request_irq(NULL,engine.drm,11) && irq_claimed==1 && attached==1);
    assert(dri1_irq_dispatch(bound) && handler_calls==1);
    detach_error=-EBUSY;p->free_irq(NULL,11);assert(attached && !dri1_irq_dispatch(bound) && handler_calls==1);
    assert(p->irq_detached(NULL)==-EBUSY && attached);
    assert(engine.drm_stop(&engine)==-EBUSY && attached);detach_error=0;
    assert(!engine.drm_stop(&engine) && !irq_claimed && !attached && released==1 && !engine.drm);
    assert(!engine.drm_start(&engine,0x100000,0xf00000));
    for (unsigned cycle=0;cycle<3;cycle++) {
        assert(!p->request_irq(NULL,engine.drm,11) && irq_claimed==1 && attached==1);
        assert(p->irq_detached(NULL)==-EBUSY);
        p->free_irq(NULL,11);
        assert(!p->irq_detached(NULL) && !irq_claimed && !attached);
    }
    stop_error=-EBUSY;assert(engine.drm_stop(&engine)==-EBUSY && engine.drm);stop_error=0;
    device_stats.parked=true;engine.quarantined=false;engine.cpu_safe=true;
    assert(engine.drm_quiesce(&engine)==-EAGAIN && !engine.quarantined && engine.cpu_safe);
    device_stats.parked=false;
    quiesce_error=-EBUSY;assert(engine.drm_quiesce(&engine)==-EBUSY);quiesce_error=0;assert(!engine.drm_quiesce(&engine));
    assert(!engine.drm_stop(&engine));
    engine.quarantined=false;fb.size=640*480*4;
    struct xddx_services services={0};
    assert(!uc_via_kernel_ddx_bind(&engine,&services));
    assert(borrowed && services.drm==&uc_via_master_drm_ops &&
        services.dri1_attach && services.dri1_retire && services.dri1_vt==uc_via_master_ddx_vt &&
        !services.dri1_authorize(&engine));
    assert(config.heap_first==fb.size && config.heap_bytes==(16u<<20)-fb.size);
    stops=master_stops;
    assert(!engine.drm_stop(&engine) && engine.drm && master_stops==stops);
    allocation=uc_via_kernel_dma_alloc(&engine,42,9000);assert(allocation && pins);
    assert(uc_via_kernel_session_rebind(&engine,42)==-ESTALE);
    engine.session_away=true;engine.generation=fb.generation=43;
    assert(uc_via_kernel_session_rebind(&engine,42)==-ESTALE); /* no new active frame */
    fb.present=true;
    rebind_error=-EBUSY;
    assert(uc_via_kernel_session_rebind(&engine,42)==-EBUSY && borrow_epoch==42);
    assert(services.dri1_authorize(&engine)==-ESTALE);
    rebind_error=0;
    assert(!uc_via_kernel_session_rebind(&engine,42) && borrow_epoch==43 && !services.dri1_authorize(&engine));
    assert(uc_via_kernel_dma_free(&engine,42,allocation,9000)==-ESTALE);
    /* The display generation moved; the real physical pin is still ticket
     * 42 and is released through mm_unpin with that original identity. */
    assert(!uc_via_kernel_dma_free(&engine,43,allocation,9000) && !pins && !pages_live);
    engine.session_away=false;
    lease_valid=false;
    assert(services.dri1_authorize(&engine)==-ESTALE && engine.drm_stop(&engine)==-ESTALE &&
        uc_via_kernel_ddx_unbind(&engine)==-ESTALE && borrowed);
    lease_valid=true;
    assert(!uc_via_kernel_ddx_unbind(&engine) && !borrowed && !engine.drm && master_stops==stops+1);
    puts("VIA kernel platform: checked MMIO lease, pinned page runs and DMA addresses, allocator rollback/retention, AGP master and aperture ranges, shared IRQ deferred detach and stop refusal PASS");
    return 0;
}
