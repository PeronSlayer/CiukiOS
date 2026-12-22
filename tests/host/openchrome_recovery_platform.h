/* Host kernel services for production via_platform.c. The DRI authority,
 * transport, DMA snapshots and master lifetime are never replaced.
 * This fixture selects the supported PCI/polled hardware transport.
 * SPDX-License-Identifier: MIT */
#include <ciuki/agp.h>
#include <ciuki/task.h>
#include <ciuki/desktop.h>
#include "src/kernel/drivers/video/drm/dri1_irq_kernel.h"
#include "src/kernel/drivers/video/drm/shared_map.h"
#define RECOVERY_POOL_BASE 0x02000000u
static _Alignas(4096) uint8_t recovery_pool[16u<<20];
static uint8_t recovery_pages[sizeof(recovery_pool)/4096];
static unsigned recovery_live_pages,recovery_pins;
unsigned system_agp_setting(void) { return 0; }
void *uc_via_test_p2v(uint32_t p)
{ assert(p>=RECOVERY_POOL_BASE && p<RECOVERY_POOL_BASE+sizeof(recovery_pool));return recovery_pool+(p-RECOVERY_POOL_BASE); }
uint32_t pmm_alloc_contig(uint32_t pages)
{
    for(unsigned first=1;first+pages<=sizeof(recovery_pages);first++) {
        unsigned n=0;while(n<pages && !recovery_pages[first+n])n++;
        if(n<pages){first+=n;continue;}
        memset(recovery_pages+first,1,pages);recovery_live_pages+=pages;
        return RECOVERY_POOL_BASE+first*4096;
    }
    return 0;
}
void pmm_free(uint32_t p)
{
    unsigned i=(p-RECOVERY_POOL_BASE)/4096;
    assert(i<sizeof(recovery_pages) && recovery_pages[i] && recovery_live_pages);
    recovery_pages[i]=0;recovery_live_pages--;
}
int mm_pin(struct mm_pin *p) { assert(p->pages && !p->ticket);p->ticket=1;recovery_pins+=p->pages;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t epoch)
{ assert(p->ticket && p->generation==epoch && recovery_pins>=p->pages);recovery_pins-=p->pages;p->ticket=0;return 0; }
int kvsnprintf(char *p,size_t n,const char *fmt,va_list ap) { return vsnprintf(p,n,fmt,ap); }
int ksnprintf(char *p,size_t n,const char *fmt,...)
{ va_list ap;va_start(ap,fmt);int e=vsnprintf(p,n,fmt,ap);va_end(ap);return e; }
void task_sleep_ms(uint32_t ms) { clock_us+=ms*1000ull;uc_replay_progress(ms*1000); }
static uint32_t recovery_irq_lock(void *ctx) { (void)ctx;return 0; }
static void recovery_irq_unlock(void *ctx,uint32_t flags) { (void)ctx;(void)flags; }
const struct dri1_platform dri1_kernel_platform={.lock=recovery_irq_lock,.unlock=recovery_irq_unlock};
int dri1_kernel_claim(unsigned slot,const struct pci_func *p,const char *owner)
{ (void)slot;(void)p;(void)owner;return -ENODEV; }
int dri1_kernel_bind(unsigned slot,struct dri1_device *d) { (void)slot;(void)d;return -ENODEV; }
int dri1_kernel_release(unsigned slot) { (void)slot;return -ENODEV; }
int ciuki_agp_pci_master(const struct ciuki_agp_pci *p) { assert(p->device==functions[3].device);return 0; }
/* The media/Mesa composition lends SAREA through its existing map model. */
struct drm_shared_map *drm_shared_map_create(void *p,uint32_t bytes) { (void)p;(void)bytes;return NULL; }
int drm_shared_map_control(struct drm_shared_map *m,uint32_t pid,uint32_t cmd,void *r,uint32_t n)
{ (void)m;(void)pid;(void)cmd;(void)r;(void)n;return -EOPNOTSUPP; }
int drm_shared_map_close(struct drm_shared_map *m) { (void)m;return 0; }
void kwait_wake_all(struct kwait *w) { (void)w; }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner) { (void)owner;return calloc(1,bytes); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner) { (void)bytes;(void)owner;free(p); }
int registry_offer_takeover(int h,gen_t epoch,const char *owner,registry_idle_proof_fn proof)
{
    (void)h;(void)epoch;(void)owner;(void)proof;
    assert(!"this test has no lost 3D service or quarantined heap takeover");return -EIO;
}
