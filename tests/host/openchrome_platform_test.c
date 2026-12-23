/* Review r1 finding 6 (fx-chromefin part 9): the OpenChrome DDX's platform
 * seam on the real kernel platform. The production via_platform.c binds the
 * DDX (uc_via_kernel_ddx_bind: deferred-engine master start and the master
 * transport), serves its DMA snapshots (uc_via_kernel_dma_alloc/free) and
 * unbinds it, over the complete VIA module, master and transport; the other
 * DRI compositions replace exactly these functions with strong test
 * definitions on the replay model (openchrome_dri_kernel_test.c). Only the
 * kernel services around via_platform.c are modelled here: page allocator
 * and pins, MMIO windows, the shared IRQ line, AGP and the shared SAREA map.
 * The XF86DRI-facing transport requests run as the X server issues them
 * (Linux v6.1.100 drm_ioctl.c permissions, drm_auth.c magic, drm_context.c
 * contexts).
 * SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#include <ciuki/agp.h>
#include <ciuki/task.h>
#include "../../src/kernel/drivers/video/unichrome/via_platform.h"
#include "../../src/kernel/drivers/video/unichrome/via_drm/master.h"
#include "../../src/kernel/drivers/video/unichrome/via_drm/uc_via_drm.h"
#include "../../src/kernel/drivers/video/drm/dri1_irq_kernel.h"
#include "../../src/kernel/drivers/video/drm/shared_map.h"
#include "../../src/kernel/drivers/video/xddx/include/xddx_services.h"
#include "../../src/kernel/drivers/video/xddx/include/xddx_drm.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drm.h"

#define POOL_BASE 0x02000000u
static _Alignas(4096) uint8_t pool[16u<<20], mmio[UC_MMIO_BYTES], aperture[32u<<20];
static uint8_t page_used[sizeof(pool)/4096];
static unsigned pages_live, pins, irq_claimed, attached, windows;
static uint32_t agp_state;
static uint64_t clock_now=10000;
static struct engine_registers { uint32_t r[UC_MMIO_BYTES/4]; } regs;
static struct fb_device fb={.phys=0xd0000000,.size=640*480*4,.generation=42};
static struct pci_func pci={.bus=1,.vendor=0x1106,.device=0x3108,.irq_line=11,.irq_pin=1,.bar={0xd0000000,0xf0000000}};
static struct uc_engine engine;
static struct dri1_device *bound;
static bool lease_valid=true;
static bool stop_task;
bool fbdev_stop_task(void) { return stop_task; }
/* fx-recland: fx-chromerec's via_platform.c reads the running task
 * (may_sleep through task_current: a running task may block, as the VIA
 * module assumed while the service was absent) and the frame's registry
 * record (uc_via_kernel_session_rebind). This seam is one running host
 * task and never rebinds a retained DOS session. */
static struct task seam_task={.state=T_RUNNING};
struct task *g_current=&seam_task;
bool registry_valid(int handle,gen_t generation)
{ (void)handle;(void)generation;assert(!"the DDX seam never rebinds a retained session");return false; }

/* Kernel services around via_platform.c. */
unsigned system_agp_setting(void) { return 2; }
void *uc_via_test_p2v(uint32_t p) { assert(p>=POOL_BASE && p<POOL_BASE+sizeof(pool));return pool+(p-POOL_BASE); }
uint32_t pmm_alloc_contig(uint32_t pages)
{
    for(uint32_t first=1;first+pages<=sizeof(page_used);first++) {
        uint32_t n=0;while(n<pages && !page_used[first+n])n++;
        if(n<pages){first+=n;continue;}
        memset(page_used+first,1,pages);pages_live+=pages;return POOL_BASE+first*4096;
    }
    return 0;
}
void pmm_free(uint32_t p)
{
    uint32_t i=(p-POOL_BASE)/4096;assert(p>=POOL_BASE && i<sizeof(page_used) && page_used[i] && pages_live);
    page_used[i]=0;pages_live--;
}
int mm_pin(struct mm_pin *p) { assert(p->generation==engine.generation && !p->ticket && p->pages);p->ticket=1;pins+=p->pages;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { assert(p->generation==generation && p->ticket);pins-=p->pages;p->ticket=0;return 0; }
void klog(const char *fmt,...) { (void)fmt; }
int kvsnprintf(char *s,size_t n,const char *fmt,va_list ap) { return vsnprintf(s,n,fmt,ap); }
int ksnprintf(char *s,size_t n,const char *fmt,...) { va_list ap;va_start(ap,fmt);int r=vsnprintf(s,n,fmt,ap);va_end(ap);return r; }
void task_sleep_ms(uint32_t ms) { clock_now+=ms*1000ull; }
/* A reserved window is mapped in place (the returned pointer is the
 * window); here each window is the aperture's own view of its range. */
void *vmm_reserve_mmio(uint32_t bytes) { windows++;return bytes==2u<<20 ? aperture+(30u<<20) : aperture; }
void *vmm_replace_mmio(void *window,uint32_t capacity,uint32_t physical,uint32_t bytes)
{
    assert(capacity==bytes && physical>=0xe0000000 && physical-0xe0000000+bytes<=sizeof(aperture));
    assert(window==aperture+(physical-0xe0000000));
    return window;
}
void vmm_release_mmio(void *window,uint32_t bytes) { assert(window && bytes && windows);windows--; }
void uc_engine_quarantine(struct uc_engine *e,const char *reason) { e->quarantined=true;e->reason=reason; }
static uint32_t lock(void *ctx) { (void)ctx;return 0; }
static void unlock(void *ctx,uint32_t f) { (void)ctx;(void)f; }
static int attach(void *ctx,unsigned slot,unsigned line) { (void)ctx;assert(!slot && line==11);attached++;return 0; }
static int detach(void *ctx,unsigned slot,unsigned line) { (void)ctx;assert(!slot && line==11 && attached);attached--;return 0; }
static uint64_t irq_now(void *ctx) { (void)ctx;return clock_now; }
static void wake(void *ctx,unsigned slot,unsigned queue) { (void)ctx;(void)slot;(void)queue; }
static int wait_irq(void *ctx,unsigned slot,unsigned queue,const volatile uint32_t *word,uint32_t seen,uint32_t ms)
{ (void)ctx;(void)slot;(void)queue;(void)word;(void)seen;clock_now+=ms*1000ull;return -ETIMEDOUT; }
const struct dri1_platform dri1_kernel_platform={.lock=lock,.unlock=unlock,.now_us=irq_now,.attach=attach,.detach=detach,.wake=wake,.wait=wait_irq};
int dri1_kernel_claim(unsigned slot,const struct pci_func *p,const char *owner)
{ assert(!slot && p==&pci && !strcmp(owner,"unichrome-drm"));irq_claimed++;return 11; }
int dri1_kernel_bind(unsigned slot,struct dri1_device *d) { assert(!slot);bound=d;return 0; }
int dri1_kernel_release(unsigned slot)
{ assert(!slot);if(attached && dri1_irq_detach(bound)) return -EBUSY;irq_claimed--;return 0; }
int ciuki_agp_pci_master(const struct ciuki_agp_pci *p) { assert(p->device==pci.device);return 0; }
int ciuki_agp_bringup(const struct ciuki_agp_pci *p,struct ciuki_agp_status *s)
{ assert(p->device==pci.device);*s=(struct ciuki_agp_status){.aperture_base=0xe0000000};return 0; }
int ciuki_agp_drm_acquire(void) { assert(!agp_state);agp_state=1;return 0; }
int ciuki_agp_drm_release(void) { assert(agp_state==1);agp_state=0;return 0; }
int ciuki_agp_drm_info(struct ciuki_agp_info *i)
{ *i=(struct ciuki_agp_info){.mode=0x1f,.aperture_base=0xe0000000,.bridge_vendor=0x1106,.bridge_device=0x3123};return 0; }
int ciuki_agp_drm_enable(uint32_t mode) { (void)mode;assert(agp_state==1);return 0; }
int ciuki_agp_drm_alloc(uint32_t bytes,uint32_t *h) { assert(bytes==32u<<20 && agp_state==1);*h=7;agp_state=2;return 0; }
int ciuki_agp_drm_bind(uint32_t h,uint32_t off,uint32_t *bus) { assert(h==7 && !off && agp_state==2);*bus=0xe0000000;agp_state=3;return 0; }
int ciuki_agp_drm_unbind(uint32_t h) { assert(h==7 && agp_state==3);agp_state=2;return 0; }
int ciuki_agp_drm_free(uint32_t h) { assert(h==7 && agp_state==2);agp_state=1;return 0; }
struct drm_shared_map *drm_shared_map_create(void *p,uint32_t bytes) { (void)p;(void)bytes;return NULL; }
int drm_shared_map_control(struct drm_shared_map *m,uint32_t pid,uint32_t cmd,void *r,uint32_t n)
{ (void)m;(void)pid;(void)cmd;(void)r;(void)n;return -EOPNOTSUPP; }
int drm_shared_map_close(struct drm_shared_map *m) { (void)m;return 0; }
/* The engine's register file: reads return what was written (the status
 * register reads idle), the CRTC index/data pair is kept apart. */
static uint32_t rd(void *ctx,unsigned reg) { (void)ctx;assert(reg+4<=UC_MMIO_BYTES);return regs.r[reg/4]; }
static void wr(void *ctx,unsigned reg,uint32_t value) { (void)ctx;assert(reg+4<=UC_MMIO_BYTES);regs.r[reg/4]=value; }
static bool valid(void *ctx) { (void)ctx;return lease_valid; }
static uint64_t clock_us(void *ctx) { (void)ctx;return clock_now+=10; }

static int control(const struct xddx_drm_ops *ops,void *t,void *f,uint32_t command,void *record,uint32_t bytes)
{ return ops->ioctl(t,f,command,record,bytes); }
int main(void)
{
    for(unsigned cycle=0;cycle<2;cycle++) {
        engine=(struct uc_engine){.fb=&fb,.generation=fb.generation,
            .io={.read=rd,.write=wr,.valid=valid,.now=clock_us}};
        uc_via_kernel_bind(&engine,&pci,mmio,16u<<20);
        assert(engine.drm_start && engine.drm_stop && engine.drm_quiesce);
        struct xddx_services services={0};
        assert(!uc_via_kernel_ddx_bind(&engine,&services) && engine.drm);
        assert(services.drm==&uc_via_master_drm_ops && services.drm_ctx && services.dri1_attach && services.dri1_retire);
        assert(!services.dri1_authorize(&engine) && uc_via_kernel_ddx_bind(&engine,&services)==-EBUSY);
        struct uc_via_stats stats;uc_via_stats_get(engine.drm,&stats);
        assert(stats.maps_ready && stats.open_files==1 && !stats.lost && pins && pages_live);
        const struct xddx_drm_ops *ops=services.drm;void *t=services.drm_ctx;
        /* The X server's file (first opener: the master) and a client's. */
        void *server=NULL,*client=NULL;
        assert(!ops->open(t,"via","pci:0000:01:00.0",&server) && server);
        assert(ops->open(t,"via","pci:0000:01:00.1",&client)<0 && !client);
        assert(!ops->open(t,"via","pci:0000:01:00.0",&client) && client);
        drm_auth_t magic={0};
        assert(!control(ops,t,client,DRM_IOCTL_GET_MAGIC,&magic,sizeof(magic)) && magic.magic==1);
        assert(control(ops,t,client,DRM_IOCTL_AUTH_MAGIC,&magic,sizeof(magic))==-13);
        drm_ctx_t context={0};
        assert(control(ops,t,client,DRM_IOCTL_ADD_CTX,&context,sizeof(context))==-13);
        assert(!control(ops,t,server,DRM_IOCTL_AUTH_MAGIC,&magic,sizeof(magic)));
        assert(control(ops,t,server,DRM_IOCTL_AUTH_MAGIC,&magic,sizeof(magic))==-22);
        assert(!control(ops,t,server,DRM_IOCTL_ADD_CTX,&context,sizeof(context)) && context.handle);
        drm_ctx_t further={0};
        assert(!control(ops,t,server,DRM_IOCTL_ADD_CTX,&further,sizeof(further)) && further.handle!=context.handle);
        uc_via_stats_get(engine.drm,&stats);uint32_t contexts=stats.contexts;
        /* The DDX's DMA snapshot on the platform's pinned page runs. */
        unsigned pinned=pins,live=pages_live;
        assert(!uc_via_kernel_dma_alloc(&engine,engine.generation+1,9000));
        void *snapshot=uc_via_kernel_dma_alloc(&engine,engine.generation,9000);
        assert(snapshot && pins>pinned && pages_live>live);
        memset(snapshot,0x5a,9000);
        assert(uc_via_kernel_ddx_unbind(&engine)==-EBUSY && engine.drm);
        assert(uc_via_kernel_dma_free(&engine,engine.generation,snapshot,8999)==-EINVAL);
        assert(!uc_via_kernel_dma_free(&engine,engine.generation,snapshot,9000) && pins==pinned && pages_live==live);
        assert(uc_via_kernel_dma_free(&engine,engine.generation,snapshot,9000)==-EINVAL);
        /* drm_context.c: rmctx of the further context, the client file's
         * close keeps the server's; the server context goes with its own. */
        assert(!control(ops,t,server,DRM_IOCTL_RM_CTX,&further,sizeof(further)));
        uc_via_stats_get(engine.drm,&stats);assert(stats.contexts==contexts-1);
        assert(control(ops,t,server,DRM_IOCTL_RM_CTX,&further,sizeof(further))==-22);
        assert(!ops->close(t,client));
        assert(ops->close(t,server)==-16);   /* the X server's context owner */
        assert(!control(ops,t,server,DRM_IOCTL_RM_CTX,&context,sizeof(context)));
        assert(!ops->close(t,server));
        lease_valid=false;assert(uc_via_kernel_ddx_unbind(&engine)==-ESTALE && engine.drm);lease_valid=true;
        /* r5/p1: every production authority/transport release sees the
         * same quarantine exception, including the VT DMA snapshot. */
        assert(!ops->open(t,"via","pci:0000:01:00.0",&server));
        snapshot=uc_via_kernel_dma_alloc(&engine,engine.generation,9000);assert(snapshot);
        engine.quarantined=true;
        for(unsigned state=0;state<2;state++) {
            stop_task=state!=0;engine.cpu_safe=state==0;
            assert(services.dri1_authorize(&engine)==-ESTALE);
            assert(services.dri1_retire(t)==-116);
            assert(control(ops,t,server,DRM_IOCTL_GET_MAGIC,&magic,sizeof(magic))==-116);
            assert(ops->close(t,server)==-116);
            assert(!uc_via_kernel_dma_alloc(&engine,engine.generation,4096));
            assert(uc_via_kernel_ddx_unbind(&engine)==-116);
            assert(uc_via_kernel_dma_free(&engine,engine.generation,snapshot,9000)==-EIO);
        }
        stop_task=true;engine.cpu_safe=true;
        assert(!services.dri1_authorize(&engine) && !services.dri1_retire(t));
        assert(!control(ops,t,server,DRM_IOCTL_GET_MAGIC,&magic,sizeof(magic)));
        void *stop_snapshot=uc_via_kernel_dma_alloc(&engine,engine.generation,4096);
        assert(stop_snapshot && !uc_via_kernel_dma_free(&engine,engine.generation,stop_snapshot,4096));
        lease_valid=false;
        assert(services.dri1_authorize(&engine)==-ESTALE && ops->close(t,server)==-116);
        lease_valid=true;
        assert(!uc_via_kernel_dma_free(&engine,engine.generation,snapshot,9000));
        assert(!ops->close(t,server));
        assert(!uc_via_kernel_ddx_unbind(&engine) && !engine.drm);
        stop_task=false;
        if(pins || pages_live || irq_claimed || attached || agp_state || windows)
            fprintf(stderr,"after unbind pins=%u pages=%u irq=%u attached=%u agp=%u windows=%u\n",
                pins,pages_live,irq_claimed,attached,agp_state,windows);
        assert(!pins && !pages_live && !irq_claimed && !attached && !agp_state && !windows);
        fb.generation++;
    }
    puts("OpenChrome DDX on the real kernel platform: via_platform.c DDX bind (deferred-engine master, transport), master/client files with magic authentication and contexts, DDX DMA snapshot on pinned runs, busy unbind refusal, stale and clean unbind PASS");
    return 0;
}
