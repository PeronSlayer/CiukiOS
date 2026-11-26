/* Reserved NORMAL-page pool for an upstream DDX's non-failing X allocations.
 * Private kernel glue, no server types. SPDX-License-Identifier: MIT */
#ifndef XDDX_POOL_H
#define XDDX_POOL_H
#include <ciuki/kpages.h>
struct xddx_pool { uint8_t *base; uint32_t capacity, used, peak; };
struct xddx_pool_chunk { uint32_t bytes, used, pad[2]; };
static inline int xddx_pool_reserve(struct xddx_pool *p,uint32_t bytes)
{
    if(bytes<32 || (bytes&15) || bytes>UINT32_MAX-15)return -22;
    if(p->base)return 0;
    p->base=kpages_alloc(bytes);if(!p->base)return -12;
    p->capacity=bytes;p->used=0;
    struct xddx_pool_chunk *c=(void *)p->base;
    c->bytes=bytes-sizeof(*c);c->used=0;return 0;
}
static inline void xddx_pool_trim(struct xddx_pool *p)
{
    if(p->base && !p->used){kpages_free(p->base,p->capacity);p->base=0;p->capacity=0;}
}
static inline struct xddx_pool_chunk *xddx_pool_next(struct xddx_pool *p,struct xddx_pool_chunk *c)
{
    uint8_t *next=(uint8_t *)(c+1)+c->bytes;
    return next<p->base+p->capacity?(void *)next:0;
}
static inline void *xddx_pool_alloc(struct xddx_pool *p,size_t bytes)
{
    if(!p->base || !bytes || bytes>p->capacity)return 0;
    uint32_t need=((uint32_t)bytes+15u)&~15u;
    for(struct xddx_pool_chunk *c=(void *)p->base;c;c=xddx_pool_next(p,c)){
        if(c->used)continue;
        struct xddx_pool_chunk *n;
        while((n=xddx_pool_next(p,c)) && !n->used)c->bytes+=sizeof(*n)+n->bytes;
        if(c->bytes<need)continue;
        if(c->bytes>=need+sizeof(*c)+16){
            n=(void *)((uint8_t *)(c+1)+need);n->bytes=c->bytes-need-sizeof(*n);n->used=0;c->bytes=need;
        }
        c->used=1;p->used+=c->bytes;
        if(p->used>p->peak)p->peak=p->used;
        return c+1;
    }
    return 0;
}
static inline void xddx_pool_free(struct xddx_pool *p,void *address)
{
    if(!address || !p->base)return;
    struct xddx_pool_chunk *c=(struct xddx_pool_chunk *)address-1;
    if((uint8_t *)c<p->base || (uint8_t *)c>=p->base+p->capacity || !c->used)return;
    c->used=0;p->used-=c->bytes;
    xddx_pool_trim(p);
}
#endif
