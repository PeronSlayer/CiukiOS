/* Private display-driver resident rows. SPDX-License-Identifier: GPL-2.0-only
 * Callers serialize all access with the presenter and prove the engine idle
 * before release. Registry extents exclude scanout, cursors, queues and 3D.
 * Windows DDHAL primary/offscreen ownership: no unclaimed video address is
 * admitted merely because it lies inside a framebuffer BAR. */
#ifndef CIUKI_VIDEO_RESIDENT_HEAP_H
#define CIUKI_VIDEO_RESIDENT_HEAP_H
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/abi.h>
#include <ciuki/registry.h>
#include <ciuki/fbdev.h>
#include <ciuki/kernel.h>
struct resident_heap {
    int claim;
    gen_t generation;
    uint32_t phys, pitch, floor, limit, max_rows, first, end, bytes, capacity;
    const char *owner;
    void *window;
    uint8_t *mapping;
    bool initialized;
};
static inline void resident_heap_init(struct resident_heap *h,const struct fb_device *fb,
                                      uint32_t limit,uint32_t max_rows,const char *owner)
{
    /* A retained claim is never overwritten by a failed/repeated activation. */
    if (h->initialized && h->claim>=0) return;
    void *window=h->window; uint32_t capacity=h->capacity;
    *h=(struct resident_heap){.claim=-1,.owner=owner,.window=window,.capacity=capacity,.initialized=true};
    if (!fb || !fb->pitch || !max_rows || fb->phys>UINT32_MAX-limit) return;
    h->phys=fb->phys; h->pitch=fb->pitch; h->floor=fb->size;
    h->limit=limit; h->max_rows=max_rows;
}
static inline bool resident_heap_live(const struct resident_heap *h)
{ return h->initialized && h->claim>=0 && registry_valid(h->claim,h->generation); }
static inline bool resident_heap_band(const struct resident_heap *h,int32_t y,int32_t height,uint32_t visible_rows)
{
    if(y<0 || height<0)return false;
    uint64_t end=(uint64_t)(uint32_t)y+(uint32_t)height;
    return end<=visible_rows || (resident_heap_live(h) && (uint32_t)y>=h->first && end<=h->end);
}
static inline uint32_t resident_heap_align(uint32_t pitch)
{
    uint32_t a=4096,b=pitch;
    while (b) { uint32_t r=a%b;a=b;b=r; }
    return pitch/a<=UINT32_MAX/4096 ? pitch/a*4096 : 0;
}
static inline uint32_t resident_heap_rows(struct resident_heap *h,uint32_t *first)
{
    if (first) *first=0;
    if (resident_heap_live(h)) { if(first)*first=h->first;return h->end; }
    if (!h->initialized || h->claim>=0 || !h->pitch || h->floor>=h->limit) return 0;
    uint32_t align=resident_heap_align(h->pitch);
    if (!align) return 0;
    uint64_t cap=(uint64_t)h->pitch*h->max_rows;
    uint32_t limit=h->limit;
    if(cap<limit)limit=(uint32_t)cap;
    limit&=~4095u;
    uint64_t start=((uint64_t)h->floor+align-1)/align*align;
    if(start>=limit)return 0;
    static struct registry_inventory_copy inventory;
    registry_inventory(&inventory);
    if(inventory.truncated)return 0;
    uint32_t best=0,best_end=0;
    /* Maximal free intervals begin at the lower bound or after one resource.
     * At most 65 candidates; no per-byte/VRAM-sized scan under presenter. */
    for(unsigned candidate=0;candidate<=inventory.resource_count;candidate++) {
        uint64_t at=start;
        if(candidate) {
            const struct resource *r=&inventory.resources[candidate-1];
            if(r->type!=RES_MMIO || r->state==RS_RELEASED || r->end<=h->phys)continue;
            uint64_t after=(uint64_t)r->end-h->phys;
            at=(after+align-1)/align*align;
            if(at<start)at=start;
        }
        if(at>=limit)continue;
        uint32_t end=limit; bool used=false;
        for(unsigned i=0;i<inventory.resource_count;i++) {
            const struct resource *r=&inventory.resources[i];
            if(r->type!=RES_MMIO || r->state==RS_RELEASED || r->end<=h->phys+at || r->start>=h->phys+limit)continue;
            if(r->start<=h->phys+at){used=true;break;}
            uint32_t before=(r->start-h->phys)&~4095u;
            if(before<end)end=before;
        }
        if(!used && end>at && end-at>best_end-best){best=(uint32_t)at;best_end=end;}
    }
    if(best_end<=best || best_end/h->pitch<=best/h->pitch)return 0;
    int claim=registry_claim(RES_MMIO,h->phys+best,h->phys+best_end,h->owner,false);
    if(claim<0)return 0;
    h->claim=claim;
    const struct resource *r=registry_get((unsigned)claim);
    if(!r)return 0; /* retain the unknown handle; never publish an unproved row */
    h->generation=r->generation;
    if(registry_activate(claim,h->generation)){registry_quarantine(claim,h->generation);return 0;}
    h->first=best/h->pitch;h->end=best_end/h->pitch;h->bytes=best_end-best;
    if(first)*first=h->first;
    return h->end;
}
static inline uint8_t *resident_heap_cpu(struct resident_heap *h,uint32_t *first,
                                          uint32_t *end,uint32_t *pitch)
{
    uint32_t begin=0,last=resident_heap_rows(h,&begin);
    if(first)*first=begin;
    if(end)*end=last;
    if(pitch)*pitch=h->pitch;
    if(!last)return NULL;
    if(!h->mapping) {
        if(h->capacity<h->bytes) {
            if(h->window)vmm_release_mmio(h->window,h->capacity);
            h->window=vmm_reserve_mmio(h->bytes);h->capacity=h->window?h->bytes:0;
        }
        uint32_t physical=h->phys+h->first*h->pitch;
        if(h->window && vmm_cache_alias_ok(physical,h->bytes,0))
            h->mapping=vmm_alias_write_combined(h->window,h->capacity,physical,h->bytes);
    }
    return h->mapping;
}
/* Application-owned CPU source rows. WC is preferred; when it is absent,
 * one temporary UC alias is permitted only after an exact cache-alias proof.
 * This never publishes a UC pointer as offscreen_cpu or accesses unclaimed
 * rows. Caller has synchronized and retains the engine drawing exclusion. */
static inline int resident_heap_upload(struct resident_heap *h,const struct fb_rect *r,
                                        const void *rows,uint32_t stride,unsigned pixel_bytes)
{
    if(!r || !rows || !pixel_bytes || pixel_bytes>4 || r->x<0 || r->width<=0 || r->height<=0 ||
       !resident_heap_band(h,r->y,r->height,0) ||
       ((uint64_t)(uint32_t)r->x+(uint32_t)r->width)*pixel_bytes>h->pitch ||
       (uint64_t)(uint32_t)r->width*pixel_bytes>stride)return -EOPNOTSUPP;
    uint64_t extent=(uint64_t)((uint32_t)r->height-1)*stride+(uint32_t)r->width*pixel_bytes;
    if(extent>UINT32_MAX || (uintptr_t)rows>UINTPTR_MAX-extent)return -EOPNOTSUPP;
    uint8_t *base=resident_heap_cpu(h,NULL,NULL,NULL);
    bool transient=false;
    if(!base) {
        uint32_t physical=h->phys+h->first*h->pitch;
        if(!h->window || !vmm_cache_alias_ok(physical,h->bytes,PTE_PCD|PTE_PWT))return -EOPNOTSUPP;
        base=vmm_replace_mmio(h->window,h->capacity,physical,h->bytes);
        if(!base)return -EOPNOTSUPP;
        transient=true;
    }
    volatile uint8_t *dst=base+(size_t)((uint32_t)r->y-h->first)*h->pitch+(uint32_t)r->x*pixel_bytes;
    const uint8_t *src=rows;
    uint32_t width=(uint32_t)r->width*pixel_bytes;
    for(int32_t y=0;y<r->height;y++) {
        for(uint32_t x=0;x<width;x++)dst[(size_t)y*h->pitch+x]=src[(size_t)y*stride+x];
    }
    framebuffer_write_drain();
    if(transient)vmm_revoke_mmio(h->window,h->capacity);
    return 0;
}
/* write_rect's rows describe the whole destination; pass only its clipped
 * native band to the upload routine. Callers prove GPU idle first. */
static inline int resident_heap_write(struct resident_heap *h,const struct fb_rect *dst,
                                      const struct fb_rect *clip,const void *rows,
                                      uint32_t stride,unsigned pixel_bytes)
{
    if(!dst || !clip || !rows || !pixel_bytes || pixel_bytes>4 || dst->width<=0 || dst->height<=0 ||
       clip->width<=0 || clip->height<=0 || clip->x<dst->x || clip->y<dst->y ||
       (int64_t)clip->x+clip->width>(int64_t)dst->x+dst->width ||
       (int64_t)clip->y+clip->height>(int64_t)dst->y+dst->height ||
       (uint64_t)(uint32_t)dst->width*pixel_bytes>stride)return -EOPNOTSUPP;
    uint64_t extent=(uint64_t)((uint32_t)dst->height-1)*stride+(uint32_t)dst->width*pixel_bytes;
    if(extent>UINTPTR_MAX || (uintptr_t)rows>UINTPTR_MAX-(uintptr_t)extent)return -EOPNOTSUPP;
    uintptr_t source=(uintptr_t)rows;
    if(h->mapping && source<(uintptr_t)h->mapping+h->bytes && source+(uintptr_t)extent>(uintptr_t)h->mapping)
        return -EOPNOTSUPP;
    const uint8_t *in=(const uint8_t *)rows+(uint64_t)((int64_t)clip->y-dst->y)*stride+
        (uint64_t)((int64_t)clip->x-dst->x)*pixel_bytes;
    return resident_heap_upload(h,clip,in,stride,pixel_bytes);
}
/* registry_quiesce has no context argument; presenter serialization makes
 * this translation-unit-local proof target exclusive for the short call. */
static struct resident_heap *resident_heap_releasing;
static inline bool resident_heap_proof(int claim,gen_t generation)
{
    struct resident_heap *h=resident_heap_releasing;
    return h && claim==h->claim && generation==h->generation && !h->mapping;
}
static inline int resident_heap_release(struct resident_heap *h,bool idle)
{
    if(!h->initialized || h->claim<0)return 0;
    if(!idle){registry_quarantine(h->claim,h->generation);return -EIO;}
    if(h->mapping){vmm_revoke_mmio(h->window,h->capacity);h->mapping=NULL;}
    resident_heap_releasing=h;
    const struct resource *r=registry_get((unsigned)h->claim);
    int e=r && r->generation==h->generation && r->state==RS_CLAIMED ? 0 :
        registry_quiesce(h->claim,h->generation,resident_heap_proof);
    if(!e)e=registry_release(h->claim,h->generation);
    resident_heap_releasing=NULL;
    if(e){registry_quarantine(h->claim,h->generation);return e;}
    h->claim=-1;h->first=h->end=h->bytes=0;
    return 0;
}
static inline void resident_heap_destroy(struct resident_heap *h)
{
    if(h->initialized && h->claim<0 && h->window) {
        vmm_release_mmio(h->window,h->capacity);h->window=NULL;h->capacity=0;
    }
}
#endif
