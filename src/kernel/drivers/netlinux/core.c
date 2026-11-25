/* Shared bounded service ownership for Linux NIC units.
 * Calls run under the netif mutex; the IRQ scheduling publication is protected
 * by the caller's existing IRQ exclusion. No callbacks execute in a top half.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "core.h"

#define NLC_EIO 5
#define NLC_EBUSY 16
#define NLC_ENODEV 19
#define NLC_EMSGSIZE 90

static int fail(struct nlc_owner *o)
{ if(o)o->fault=true;return -NLC_EIO; }
static bool live(const struct nlc_skb *s)
{
    if(!s || !s->owner || !s->allocated || s->capacity!=NLC_DATA_BYTES)return false;
    const struct nlc_owner *o=s->owner;
    for(unsigned i=0;i<NLC_SKBS;i++)if(&o->skb[i]==s) {
        uintptr_t head=(uintptr_t)(o->storage+i*NLC_DATA_BYTES);
        uintptr_t data=(uintptr_t)s->data;
        return s->head==(uint8_t *)head && data>=head && data-head<=s->capacity &&
            s->length<=s->capacity-(unsigned)(data-head);
    }
    return false;
}
static bool direction_valid(enum nlc_dma_direction d)
{ return d==NLC_TO_DEVICE || d==NLC_FROM_DEVICE || d==NLC_BIDIRECTIONAL; }
void nlc_dma_barrier(void) { __asm__ volatile("" ::: "memory"); }

int nlc_owner_init(struct nlc_owner *o,void *storage,uint32_t bus,size_t bytes)
{
    if(!o || !storage || !bus || bytes<NLC_DATA_BYTES ||
       bytes>UINT32_MAX || bus>UINT32_MAX-(bytes-1))return -EINVAL;
    memset(o,0,sizeof(*o));o->storage=storage;o->bus=bus;o->bytes=bytes;
    unsigned count=bytes/NLC_DATA_BYTES;
    if(count>NLC_SKBS)count=NLC_SKBS;
    for(unsigned i=0;i<count;i++) {
        o->skb[i].owner=o;o->skb[i].head=o->storage+i*NLC_DATA_BYTES;
        o->skb[i].capacity=NLC_DATA_BYTES;
    }
    return 0;
}
int nlc_owner_stop(struct nlc_owner *o)
{
    if(!o)return -EINVAL;
    o->stopping=true;
    for(unsigned i=0;i<NLC_CALLBACKS;i++) {
        if(o->callbacks[i]) {o->callbacks[i]->disabled=true;o->callbacks[i]->pending=false;}
        if(o->napi[i]) {o->napi[i]->enabled=false;o->napi[i]->scheduled=false;}
    }
    return o->in_callback ? -NLC_EBUSY : 0;
}
int nlc_owner_restart(struct nlc_owner *o)
{
    if(!o || o->fault)return -NLC_EIO;
    if(o->in_callback)return -NLC_EBUSY;
    o->stopping=false;
    /* NAPI remains disabled, just as after netif_napi_add(). A caller must
     * explicitly enable it. Timers/work remain cancelled until rearmed. */
    for(unsigned i=0;i<NLC_CALLBACKS;i++)
        if(o->callbacks[i])o->callbacks[i]->disabled=false;
    return 0;
}
int nlc_callback_init(struct nlc_owner *o,struct nlc_callback *c,
                      void (*run)(struct nlc_callback *))
{
    if(!o || !c || !run || o->stopping)return -EINVAL;
    for(unsigned i=0;i<NLC_CALLBACKS;i++)if(o->callbacks[i]==c)return -NLC_EBUSY;
    for(unsigned i=0;i<NLC_CALLBACKS;i++)if(!o->callbacks[i]) {
        if(o->callback_serial==UINT32_MAX)return -ENOSPC;
        *c=(struct nlc_callback){.owner=o,.run=run,.generation=++o->callback_serial};
        o->callbacks[i]=c;return 0;
    }
    return -ENOSPC;
}
int nlc_callback_schedule(struct nlc_callback *c,uint64_t deadline)
{
    if(!c || !c->owner || !c->run)return -EINVAL;
    if(c->disabled || c->owner->stopping || c->owner->fault)return -NLC_ENODEV;
    c->deadline=deadline;c->pending=true;return 0;
}
int nlc_callback_cancel(struct nlc_callback *c)
{
    if(!c || !c->owner)return -EINVAL;
    c->pending=false;c->disabled=true;
    return c->running ? -NLC_EBUSY : 0;
}
int nlc_callback_remove(struct nlc_callback *c)
{
    if(!c || !c->owner)return -EINVAL;
    if(nlc_callback_cancel(c))return -NLC_EBUSY;
    struct nlc_owner *o=c->owner;
    for(unsigned i=0;i<NLC_CALLBACKS;i++)if(o->callbacks[i]==c) {
        o->callbacks[i]=0;memset(c,0,sizeof(*c));return 0;
    }
    return fail(o);
}
unsigned nlc_dispatch(struct nlc_owner *o,uint64_t now,unsigned budget)
{
    if(!o || o->stopping || o->fault || o->in_callback)return 0;
    if(budget>NLC_WORK_BUDGET)budget=NLC_WORK_BUDGET;
    /* Snapshot ready work once. A callback rearming itself, or arming an
     * earlier table slot, must wait for another worker pass. */
    unsigned ready=0,done=0;
    struct nlc_callback *snapshot[NLC_CALLBACKS];
    uint32_t generation[NLC_CALLBACKS];
    for(unsigned i=0;i<NLC_CALLBACKS;i++) {
        struct nlc_callback *c=o->callbacks[i];
        snapshot[i]=c;generation[i]=c ? c->generation : 0;
        if(c && !c->disabled && c->pending && (int64_t)(now-c->deadline)>=0)ready|=1u<<i;
    }
    for(unsigned i=0;i<NLC_CALLBACKS && done<budget && !o->stopping && !o->fault;i++) {
        struct nlc_callback *c=o->callbacks[i];
        if(!(ready&(1u<<i)) || !c || c!=snapshot[i] || c->generation!=generation[i] ||
           c->disabled || !c->pending ||
           (int64_t)(now-c->deadline)<0)continue;
        c->pending=false;c->running=true;o->in_callback++;
        c->run(c);
        o->in_callback--;c->running=false;done++;
        if(c->disabled || o->stopping)c->pending=false;
    }
    return done;
}
int nlc_napi_add(struct nlc_owner *o,struct nlc_napi *n,
                 int (*poll)(struct nlc_napi *,int),unsigned weight)
{
    if(!o || !n || !poll || !weight || weight>64 || o->stopping)return -EINVAL;
    for(unsigned i=0;i<NLC_CALLBACKS;i++)if(o->napi[i]==n)return -NLC_EBUSY;
    for(unsigned i=0;i<NLC_CALLBACKS;i++)if(!o->napi[i]) {
        *n=(struct nlc_napi){.owner=o,.poll=poll,.weight=weight};o->napi[i]=n;return 0;
    }
    return -ENOSPC;
}
int nlc_napi_enable(struct nlc_napi *n)
{
    if(!n || !n->owner)return -EINVAL;
    if(n->enabled)return -NLC_EBUSY;
    if(n->owner->stopping || n->owner->fault)return -NLC_ENODEV;
    n->enabled=true;return 0;
}
bool nlc_napi_schedule(struct nlc_napi *n)
{
    if(!n || !n->owner || !n->enabled || n->owner->stopping || n->owner->fault || n->scheduled)
        return false;
    n->scheduled=true;return true;
}
bool nlc_napi_complete(struct nlc_napi *n,unsigned work)
{
    (void)work;
    if(!n || !n->owner || !n->enabled || !n->scheduled || n->owner->stopping ||
       (n->running && !n->poll_budget))return false;
    n->scheduled=false;return true;
}
int nlc_napi_disable(struct nlc_napi *n)
{
    if(!n || !n->owner)return -EINVAL;
    n->enabled=false;n->scheduled=false;return n->running ? -NLC_EBUSY : 0;
}
int nlc_napi_remove(struct nlc_napi *n)
{
    if(!n || !n->owner)return -EINVAL;
    if(nlc_napi_disable(n))return -NLC_EBUSY;
    struct nlc_owner *o=n->owner;
    for(unsigned i=0;i<NLC_CALLBACKS;i++)if(o->napi[i]==n) {
        o->napi[i]=0;memset(n,0,sizeof(*n));return 0;
    }
    return fail(o);
}
int nlc_napi_poll(struct nlc_napi *n,unsigned budget)
{
    if(!n || !n->owner)return -EINVAL;
    struct nlc_owner *o=n->owner;
    if(!n->enabled || !n->scheduled || o->stopping || o->fault)return 0;
    if(n->running || o->in_callback)return -NLC_EBUSY;
    if(budget>n->weight)budget=n->weight;
    n->poll_budget=budget;n->running=true;o->in_callback++;
    int work=n->poll(n,(int)budget);
    o->in_callback--;n->running=false;n->poll_budget=0;
    if(work<0 || (unsigned)work>budget)return fail(o);
    /* A full budget retains ownership; explicit completion is the only
     * normal release. Poll(0) can clean TX but must not complete NAPI. */
    if(!n->enabled || o->stopping)n->scheduled=false;
    return work;
}
struct nlc_skb *nlc_skb_alloc(struct nlc_owner *o,unsigned size)
{
    if(!o || !size || size>NLC_DATA_BYTES || o->stopping || o->fault)return 0;
    for(unsigned i=0;i<NLC_SKBS;i++) {
        struct nlc_skb *s=&o->skb[i];
        if(s->owner && !s->allocated) {
            s->allocated=true;s->data=s->head;s->length=0;s->queued=false;s->mappings=0;
            return s;
        }
    }
    return 0;
}
int nlc_skb_reserve(struct nlc_skb *s,unsigned bytes)
{
    if(!live(s))return -EINVAL;
    if(s->length || s->mappings || s->queued || bytes>s->capacity-(unsigned)(s->data-s->head))
        return fail(s->owner);
    s->data+=bytes;return 0;
}
void *nlc_skb_put(struct nlc_skb *s,unsigned bytes)
{
    if(!live(s))return 0;
    unsigned offset=(unsigned)(s->data-s->head);
    if(s->mappings || s->queued || bytes>s->capacity-offset-s->length) {fail(s->owner);return 0;}
    void *tail=s->data+s->length;s->length+=bytes;return tail;
}
int nlc_skb_pull(struct nlc_skb *s,unsigned bytes)
{
    if(!live(s))return -EINVAL;
    if(s->mappings || s->queued || bytes>s->length)return fail(s->owner);
    s->data+=bytes;s->length-=bytes;return 0;
}
int nlc_skb_free(struct nlc_skb *s)
{
    if(!s || !s->owner)return -EINVAL;
    if(!s->allocated || s->mappings || s->queued)return fail(s->owner);
    s->allocated=false;s->length=0;s->data=s->head;return 0;
}
int nlc_rx_submit(struct nlc_owner *o,struct nlc_skb *s)
{
    if(!o || !live(s))return -EINVAL;
    if(s->owner!=o || s->queued || s->mappings || !s->length || s->length>1514)
        return fail(o);
    if(o->stopping || o->fault)return -NLC_ENODEV;
    if(o->rx_count==NLC_RX_QUEUE)return -ENOSPC;
    unsigned tail=(o->rx_head+o->rx_count)%NLC_RX_QUEUE;
    s->queued=true;o->rx[tail]=s;o->rx_count++;return 0;
}
int nlc_rx_copy(struct nlc_owner *o,void *out,unsigned capacity)
{
    if(!o || !out)return -EINVAL;
    if(!o->rx_count)return 0;
    struct nlc_skb *s=o->rx[o->rx_head];
    if(!live(s) || !s->queued || s->owner!=o || s->mappings)return fail(o);
    if(s->length>capacity)return -NLC_EMSGSIZE;
    unsigned length=s->length;memcpy(out,s->data,length);
    o->rx[o->rx_head]=0;o->rx_head=(o->rx_head+1)%NLC_RX_QUEUE;o->rx_count--;
    s->queued=false;int e=nlc_skb_free(s);return e ? e : (int)length;
}
int nlc_dma_map(struct nlc_owner *o,struct nlc_skb *s,unsigned offset,unsigned length,
                enum nlc_dma_direction direction,uint32_t *bus)
{
    if(!o || !live(s) || !bus)return -EINVAL;
    if(s->owner!=o || s->queued || s->mappings || !length || !direction_valid(direction) ||
       offset>s->capacity || length>s->capacity-offset)return fail(o);
    unsigned data_offset=(unsigned)((uintptr_t)s->data-(uintptr_t)s->head);
    if(direction==NLC_TO_DEVICE && (offset<data_offset || offset-data_offset>s->length ||
       length>s->length-(offset-data_offset)))return fail(o);
    if(o->stopping || o->fault)return -NLC_ENODEV;
    /* An skb's head always denotes its own fixed arena slot. Validate that
     * relation before forming the bus address, even for a corrupt record. */
    unsigned slot=NLC_SKBS;
    for(unsigned i=0;i<NLC_SKBS;i++)if(&o->skb[i]==s) {slot=i;break;}
    if(slot==NLC_SKBS || s->head!=o->storage+slot*NLC_DATA_BYTES ||
       slot*NLC_DATA_BYTES+offset+length>o->bytes)return fail(o);
    for(unsigned i=0;i<NLC_DMA_MAPS;i++)if(!o->maps[i].active) {
        uint32_t address=o->bus+slot*NLC_DATA_BYTES+offset;
        o->maps[i]=(struct nlc_dma_map){.skb=s,.bus=address,.offset=offset,
            .length=length,.direction=direction,.active=true};
        s->mappings++;nlc_dma_barrier();*bus=address;return 0;
    }
    return -ENOSPC;
}
int nlc_dma_unmap(struct nlc_owner *o,uint32_t bus,unsigned length,enum nlc_dma_direction direction)
{
    if(!o || !direction_valid(direction))return -EINVAL;
    for(unsigned i=0;i<NLC_DMA_MAPS;i++) {
        struct nlc_dma_map *m=&o->maps[i];
        if(m->active && m->bus==bus) {
            if(m->length!=length || m->direction!=direction || !live(m->skb) ||
               m->skb->owner!=o || m->skb->mappings!=1)return fail(o);
            nlc_dma_barrier();m->skb->mappings--;memset(m,0,sizeof(*m));return 0;
        }
    }
    return fail(o);
}
