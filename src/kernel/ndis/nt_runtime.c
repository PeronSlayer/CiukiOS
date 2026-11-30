/* NT service mechanisms for the process-local shim; no foreign pointers are
 * dereferenced directly. Sources: docs/design/ndis-user-host.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "nt_runtime.h"
#include <ciuki/kernel.h>
#include <stddef.h>
#include "../../shared/unicode_upper.inc"
#include "../../../sdk/private/system_ansi.h"
_Static_assert(sizeof(struct ndis_nt_string)==8,"NT32 UNICODE_STRING");
_Static_assert(sizeof(struct ndis_nt_mdl32)==28,"NT32 MDL");
_Static_assert(offsetof(struct ndis_nt_mdl32,offset)==24,"NT32 MDL ByteOffset");
static bool live(struct ndis_nt_runtime *r)
{ return r && ndis_host_live(r->host) && mm_pin_valid && mm_pin_valid(&r->pin,r->host->generation); }
static int bad(struct ndis_nt_runtime *r,const char *why)
{ if(r && r->host) ndis_host_stop(r->host,why,0,0,r->ops.now?r->ops.now(r->ops.context)/10:0);return 0; }
static void poll_waits(struct ndis_nt_runtime *);
static int read_mem(struct ndis_nt_runtime *r,uint32_t address,void *out,uint32_t bytes)
{ return live(r) && r->ops.read(r->ops.context,address,out,bytes); }
static int write_mem(struct ndis_nt_runtime *r,uint32_t address,const void *in,uint32_t bytes)
{ return live(r) && r->ops.write(r->ops.context,address,in,bytes); }
static bool extent(uint32_t at,uint32_t bytes,uint32_t base,uint32_t span)
{ return bytes && at>=base && at-base<span && bytes<=span-(at-base); }
int ndis_nt_init(struct ndis_nt_runtime *r,struct ndis_user_host *h,const struct ndis_nt_ops *ops,
                  uint32_t arena,uint32_t bytes,const struct mm_pin *pin,uint32_t pin_offset)
{
    if(!r || !h || !ndis_host_live(h) || !ops || !ops->read || !ops->write || !ops->now ||
       !ops->enqueue || !ops->cancel || !ops->wait || !ops->wake || !pin || !mm_pin_valid ||
       !mm_pin_valid(pin,h->generation) || !bytes || (arena&4095) || (bytes&4095) ||
       arena<0x10000 || arena>=0xc0000000 || bytes>0xc0000000-arena || (pin_offset&4095) ||
       (uint64_t)pin_offset+bytes>pin->pages*4096ull) return 0;
    if(r->member) ndis_nt_namespace_leave(r); /* a previous incarnation's references */
    *r=(struct ndis_nt_runtime){.host=h,.ops=*ops,.arena=arena,.bytes=bytes,.pin=*pin,.pin_offset=pin_offset};
    r->allocation=r->allocation_initial;r->allocation_capacity=NDIS_NT_ALLOCS;
    r->run=r->run_initial;r->run_capacity=NDIS_NT_RUNS;r->run_count=1;
    r->run[0]=(struct ndis_nt_run){.address=arena,.pages=bytes/4096,
        .physical=pin->first_pfn*4096+pin_offset,.pin=*pin,.used=true};
    return 1;
}
void ndis_nt_stop(struct ndis_nt_runtime *r)
{
    if(!r || !r->host) return;
    ndis_nt_namespace_leave(r); /* before its deferred entries are dropped */
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) {
        if(r->dpc[i].queued) (void)r->ops.cancel(r->ops.context,r->dpc[i].token);
        r->dpc[i].queued=false;r->dpc[i].running_token=0;r->timer[i].armed=false;r->lock[i].held=false;
    }
    for(unsigned i=0;i<NDIS_NT_DEFERRED;i++) {
        if(r->deferred[i].state==NDIS_NT_DEFERRED_QUEUED) (void)r->ops.cancel(r->ops.context,r->deferred[i].token);
        r->deferred[i]=(struct ndis_nt_deferred){0};
    }
    for(unsigned i=0;i<NDIS_NT_RAISED;i++) { r->raised[i].live=false;r->raised[i].hold=0; }   /* round 32 */
    r->irql_depth=0;r->host->irql=0;r->host->synchronized=false;r->ops.wake(r->ops.context);
    for(unsigned i=0;i<NDIS_HOST_DEPTH;i++) { r->wait[i].active=false;r->wait[i].notify=false; }
    /* Pool/MDL and original ledger pins deliberately survive quarantine. */
}
int ndis_nt_raise(struct ndis_nt_runtime *r,uint8_t level,uint8_t *old)
{
    if(!live(r) || !old || level<r->host->irql || level>r->host->dirql ||
       r->irql_depth==NDIS_HOST_DEPTH) return bad(r,"nt-irql-raise");
    *old=r->host->irql;r->irql_stack[r->irql_depth++]=*old;r->host->irql=level;return 1;
}
int ndis_nt_lower(struct ndis_nt_runtime *r,uint8_t old)
{
    if(!live(r) || !r->irql_depth || old!=r->irql_stack[r->irql_depth-1] || old>r->host->irql)
        return bad(r,"nt-irql-restore");
    r->irql_depth--;r->host->irql=old;return 1;
}
int ndis_nt_lock_init(struct ndis_nt_runtime *r,uint32_t address)
{
    if(!live(r) || (address&3)) return bad(r,"nt-lock-address");
    unsigned slot=NDIS_NT_OBJECTS;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) {
        if(r->lock[i].initialized && r->lock[i].address==address) {
            if(r->lock[i].held) return bad(r,"nt-lock-reinitialize");slot=i;break;
        }
        if(!r->lock[i].initialized && slot==NDIS_NT_OBJECTS) slot=i;
    }
    uint32_t zero=0;
    if(slot==NDIS_NT_OBJECTS || !write_mem(r,address,&zero,4)) return bad(r,"nt-lock-capacity");
    r->lock[slot].address=address;r->lock[slot].initialized=true;return 1;
}
int ndis_nt_lock(struct ndis_nt_runtime *r,uint32_t address,bool at_dpc,uint8_t *old)
{
    if(!live(r) || !old || !r->host->depth || (at_dpc?r->host->irql!=2:r->host->irql>2)) return bad(r,"nt-lock-irql");
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->lock[i].initialized && r->lock[i].address==address) {
        if(r->lock[i].held) return bad(r,"nt-lock-reentry");
        *old=r->host->irql;
        if(!at_dpc && !ndis_nt_raise(r,2,old)) return 0;
        r->lock[i].held=true;r->lock[i].holder=r->host->active[r->host->depth-1].token;
        r->lock[i].old_irql=*old;r->lock[i].dpc=at_dpc;uint32_t one=1;
        if(!write_mem(r,address,&one,4)) return bad(r,"nt-lock-write");return 1;
    }
    return bad(r,"nt-lock-uninitialized");
}
int ndis_nt_unlock(struct ndis_nt_runtime *r,uint32_t address,bool at_dpc,uint8_t old)
{
    if(!live(r) || !r->host->depth || r->host->irql!=2) return bad(r,"nt-unlock-irql");
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->lock[i].initialized && r->lock[i].address==address) {
        if(!r->lock[i].held || r->lock[i].holder!=r->host->active[r->host->depth-1].token ||
           r->lock[i].dpc!=at_dpc || (!at_dpc && r->lock[i].old_irql!=old)) return bad(r,"nt-unlock-owner");
        uint32_t zero=0;if(!write_mem(r,address,&zero,4)) return bad(r,"nt-lock-write");
        r->lock[i].held=false;return at_dpc?1:ndis_nt_lower(r,old);
    }
    return bad(r,"nt-unlock-uninitialized");
}
/* Pool: Microsoft ExAllocatePoolWithTag. A request below PAGE_SIZE is 8-byte
 * aligned inside one page; PAGE_SIZE or more is page aligned; NULL when the
 * free pool cannot satisfy it. The initial arena is Windows' initial nonpaged
 * pool; when it is exhausted the pool grows per allocation, as Windows'
 * expansion nonpaged pool does: a new page of small allocations, or a run of
 * its own for a large one, charged to the host's quota by ops.grow. Freed
 * expansion runs return to the system. Records are kernel-private, sorted by
 * address, and their storage grows through ops.store under the same quota. */
static unsigned lower_bound(const struct ndis_nt_runtime *r,uint32_t address)
{
    unsigned lo=0,hi=r->allocation_count;
    while(lo<hi) { unsigned mid=lo+(hi-lo)/2;if(r->allocation[mid].address<address) lo=mid+1;else hi=mid; }
    return lo;
}
static int allocation(const struct ndis_nt_runtime *r,uint32_t address)
{
    unsigned i=lower_bound(r,address);
    return i<r->allocation_count && r->allocation[i].address==address?(int)i:-1;
}
static int containing(const struct ndis_nt_runtime *r,uint32_t address,uint32_t bytes)
{
    unsigned i=lower_bound(r,address);
    if(i<r->allocation_count && r->allocation[i].address==address) return extent(address,bytes,address,r->allocation[i].bytes)?(int)i:-1;
    if(!i) return -1;
    i--;return extent(address,bytes,r->allocation[i].address,r->allocation[i].bytes)?(int)i:-1;
}
const struct ndis_nt_allocation *ndis_nt_allocation_at(const struct ndis_nt_runtime *r,uint32_t address)
{ int i=r?allocation(r,address):-1;return i<0?NULL:&r->allocation[i]; }
const struct ndis_nt_allocation *ndis_nt_allocation_containing(const struct ndis_nt_runtime *r,uint32_t address,uint32_t bytes)
{ int i=r?containing(r,address,bytes):-1;return i<0?NULL:&r->allocation[i]; }
static int run_of(const struct ndis_nt_runtime *r,uint32_t address,uint32_t bytes)
{
    for(unsigned u=0;u<r->run_count;u++) if(r->run[u].used && extent(address,bytes,r->run[u].address,r->run[u].pages*4096)) return (int)u;
    return -1;
}
bool ndis_nt_pool_physical(const struct ndis_nt_runtime *r,uint32_t address,uint32_t bytes,uint32_t *physical,const struct mm_pin **pin)
{
    int u=r && physical?run_of(r,address,bytes):-1;
    if(u<0) return false;
    *physical=r->run[u].physical+(address-r->run[u].address);
    if(pin) *pin=&r->run[u].pin;
    return true;
}
int ndis_nt_pool_run_of(const struct ndis_nt_runtime *r,uint32_t physical,uint32_t bytes)
{
    if(!r || !bytes) return -1;
    for(unsigned u=0;u<r->run_count;u++) if(r->run[u].used && !r->run[u].retained &&
        extent(physical,bytes,r->run[u].physical,r->run[u].pages*4096)) return (int)u;
    return -1;
}
/* Kernel-private storage growth: double, copy, release the old block. */
static bool grow_store(struct ndis_nt_runtime *r,void **items,unsigned *capacity,unsigned count,
                       size_t size,const void *initial)
{
    if(!r->ops.store || *capacity>UINT32_MAX/2/size) return false;
    unsigned next=*capacity*2;uint32_t bytes=(uint32_t)(next*size);
    if(r->store_bytes>UINT32_MAX-bytes) return false;
    void *p=r->ops.store(r->ops.context,NULL,0,bytes);
    if(!p) return false;
    memcpy(p,*items,count*size);
    if(*items!=initial) {
        r->store_bytes-=(uint32_t)(*capacity*size);
        (void)r->ops.store(r->ops.context,*items,(uint32_t)(*capacity*size),0);
    }
    r->store_bytes+=bytes;*items=p;*capacity=next;return true;
}
static bool reserve_record(struct ndis_nt_runtime *r)
{
    return r->allocation_count<r->allocation_capacity ||
        grow_store(r,(void **)&r->allocation,&r->allocation_capacity,r->allocation_count,
                   sizeof(r->allocation[0]),r->allocation_initial);
}
static bool fit(const struct ndis_nt_runtime *r,unsigned u,uint32_t bytes,uint32_t alignment,uint32_t *out)
{
    const struct ndis_nt_run *run=&r->run[u];
    uint32_t base=run->address,end=base+run->pages*4096,cursor=base;
    unsigned i=lower_bound(r,base);
    for(;;) {
        uint32_t next=i<r->allocation_count && r->allocation[i].address<end?r->allocation[i].address:end;
        uint32_t at=(cursor+alignment-1)&~(alignment-1);
        /* NT small pool allocations do not cross a page. */
        if(bytes<4096 && (at&4095)+bytes>4096) at=(at+4095)&~4095u;
        if(at>=cursor && at<next && bytes<=next-at) { *out=at;return true; }
        if(next==end) return false;
        cursor=r->allocation[i].address+r->allocation[i].bytes;i++;
    }
}
static bool window_bit(const struct ndis_nt_runtime *r,unsigned page)
{ return (r->window_used[page/32]>>(page%32))&1u; }
static void window_mark(struct ndis_nt_runtime *r,uint32_t address,uint32_t pages,bool used)
{
    unsigned first=(address-r->window)/4096;
    for(unsigned p=first;p<first+pages;p++) {
        if(used) r->window_used[p/32]|=1u<<(p%32);else r->window_used[p/32]&=~(1u<<(p%32));
    }
}
static int expand(struct ndis_nt_runtime *r,uint32_t pages,bool small)
{
    if(!r->ops.grow || !r->ops.shrink || !r->window_bytes || !pages || pages>r->window_bytes/4096) return -1;
    unsigned total=r->window_bytes/4096,first=total;
    for(unsigned p=0,span=0;p<total;p++) {
        span=window_bit(r,p)?0:span+1;
        if(span==pages) { first=p+1-pages;break; }
    }
    if(first==total) return -1;
    unsigned u=1;while(u<r->run_count && r->run[u].used) u++;
    if(u==r->run_count) {
        if(r->run_count==r->run_capacity && !grow_store(r,(void **)&r->run,&r->run_capacity,r->run_count,
            sizeof(r->run[0]),r->run_initial)) return -1;
        r->run[r->run_count++]=(struct ndis_nt_run){0};
    }
    uint32_t va=r->window+first*4096,physical=0;struct mm_pin pin={0};
    if(r->ops.grow(r->ops.context,va,pages,&physical,&pin) || !physical || (physical&4095)) {
        while(r->run_count>1 && !r->run[r->run_count-1].used) r->run_count--;
        return -1;
    }
    window_mark(r,va,pages,true);
    r->run[u]=(struct ndis_nt_run){.address=va,.pages=pages,.physical=physical,.pin=pin,.used=true,.small=small};
    r->committed+=pages*4096;if(r->committed>r->peak) r->peak=r->committed;
    return (int)u;
}
static void release_run(struct ndis_nt_runtime *r,unsigned u)
{
    struct ndis_nt_run *run=&r->run[u];
    if(!u || !run->used || run->live || run->views || run->retained) return;
    if(r->ops.shrink(r->ops.context,run->address,run->pages,run->physical,&run->pin)) { run->retained=true;return; }
    window_mark(r,run->address,run->pages,false);r->committed-=run->pages*4096;
    *run=(struct ndis_nt_run){0};
    while(r->run_count>1 && !r->run[r->run_count-1].used) r->run_count--;
}
static void remove_record(struct ndis_nt_runtime *r,unsigned i)
{
    unsigned u=r->allocation[i].run;
    memmove(&r->allocation[i],&r->allocation[i+1],(r->allocation_count-i-1)*sizeof(r->allocation[0]));
    r->allocation[--r->allocation_count]=(struct ndis_nt_allocation){0};
    if(u<r->run_count && r->run[u].live) { r->run[u].live--;release_run(r,u); }
}
uint32_t ndis_nt_pool(struct ndis_nt_runtime *r,uint32_t type,uint32_t bytes,uint32_t tag)
{ return ndis_nt_pool_aligned(r,type,bytes,tag,8); }
uint32_t ndis_nt_pool_aligned(struct ndis_nt_runtime *r,uint32_t type,uint32_t bytes,uint32_t tag,uint32_t minimum)
{
    if(!live(r)) return 0;
    if(type>1 || (type==1 && r->host->irql>1) || r->host->irql>2 || !bytes ||
       minimum<8 || minimum>4096 || (minimum&(minimum-1)))
        { bad(r,"nt-pool-type-or-irql");return 0; }
    if(bytes>UINT32_MAX-4095) return 0;
    bytes=(bytes+minimum-1)&~(minimum-1);
    uint32_t alignment=bytes>=4096?4096:minimum,at=0;bool small=bytes<4096;
    if(!reserve_record(r)) return 0;
    int u=-1;
    for(unsigned i=0;i<r->run_count && u<0;i++) if(r->run[i].used && !r->run[i].retained &&
        (!i || (small && r->run[i].small)) && fit(r,i,bytes,alignment,&at)) u=(int)i;
    if(u<0) {
        u=expand(r,small?1:(bytes+4095)/4096,small);
        if(u<0) return 0;
        at=r->run[u].address;
    }
    unsigned i=lower_bound(r,at);
    memmove(&r->allocation[i+1],&r->allocation[i],(r->allocation_count-i)*sizeof(r->allocation[0]));
    r->allocation[i]=(struct ndis_nt_allocation){.address=at,.bytes=bytes,.tag=tag,.run=(uint32_t)u,
        .paged=type==1,.live=true};
    r->allocation_count++;r->run[u].live++;
    return at;
}
int ndis_nt_free(struct ndis_nt_runtime *r,uint32_t address)
{
    if(!live(r)) return 0;
    int i=allocation(r,address);
    if(i<0 || r->allocation[i].host || r->host->irql>2 || (r->allocation[i].paged && r->host->irql>1)) return bad(r,"nt-pool-free");
    for(unsigned j=0;j<NDIS_NT_OBJECTS;j++) if(r->mdl[j].live &&
        (r->mdl[j].address==address || extent(r->mdl[j].buffer,r->mdl[j].bytes,address,r->allocation[i].bytes)))
        return bad(r,"nt-pool-mdl-still-owned");
    remove_record(r,(unsigned)i);return 1;
}
int ndis_nt_pool_window(struct ndis_nt_runtime *r,uint32_t window,uint32_t bytes)
{
    if(!r || !r->host || !r->ops.grow || !r->ops.shrink || r->window_bytes || !bytes || ((window|bytes)&4095) ||
       bytes>NDIS_NT_POOL_WINDOW_LIMIT || window<0x10000 || window>=0xc0000000 || bytes>0xc0000000-window ||
       (window<r->arena+r->bytes && r->arena<window+bytes)) return 0;
    r->window=window;r->window_bytes=bytes;memset(r->window_used,0,sizeof(r->window_used));return 1;
}
int ndis_nt_pool_view(struct ndis_nt_runtime *r,unsigned u,bool add)
{
    if(!r || u>=r->run_count || !r->run[u].used) return 0;
    if(add) { if(r->run[u].views==UINT32_MAX) return 0;r->run[u].views++;return 1; }
    if(!r->run[u].views) return 0;
    r->run[u].views--;release_run(r,u);return 1;
}
int ndis_nt_pool_release(struct ndis_nt_runtime *r)
{
    if(!r || !r->run) return 1;
    int ok=1;
    for(unsigned u=1;u<r->run_count;u++) {
        struct ndis_nt_run *run=&r->run[u];
        if(!run->used || run->retained) { if(run->retained) ok=0;continue; }
        if(!r->ops.shrink || r->ops.shrink(r->ops.context,run->address,run->pages,run->physical,&run->pin)) { run->retained=true;ok=0;continue; }
        r->committed-=run->pages*4096;*run=(struct ndis_nt_run){0};
    }
    if(!ok) return 0; /* retained runs keep their records and storage */
    r->allocation_count=0;r->run_count=1;
    if(r->allocation!=r->allocation_initial && r->ops.store)
        (void)r->ops.store(r->ops.context,r->allocation,(uint32_t)(r->allocation_capacity*sizeof(r->allocation[0])),0);
    if(r->run!=r->run_initial && r->ops.store) {
        r->run_initial[0]=r->run[0];
        (void)r->ops.store(r->ops.context,r->run,(uint32_t)(r->run_capacity*sizeof(r->run[0])),0);
    }
    r->allocation=r->allocation_initial;r->allocation_capacity=NDIS_NT_ALLOCS;
    memset(r->allocation_initial,0,sizeof(r->allocation_initial));
    r->run=r->run_initial;r->run_capacity=NDIS_NT_RUNS;r->store_bytes=0;
    memset(r->window_used,0,sizeof(r->window_used));
    return 1;
}
int ndis_nt_dpc_init(struct ndis_nt_runtime *r,uint32_t object,uint32_t function,uint32_t context)
{
    if(!live(r) || !object || !ntimage_executable(r->host->image,function)) return bad(r,"nt-dpc-function");
    unsigned slot=NDIS_NT_OBJECTS;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) {
        if(r->dpc[i].live && r->dpc[i].address==object) { if(r->dpc[i].queued || r->dpc[i].running_token) return bad(r,"nt-dpc-reinitialize");slot=i;break; }
        if(!r->dpc[i].live && slot==NDIS_NT_OBJECTS) slot=i;
    }
    if(slot==NDIS_NT_OBJECTS) return 0;
    r->dpc[slot].address=object;r->dpc[slot].callback=function;r->dpc[slot].context=context;r->dpc[slot].live=true;return 1;
}
int ndis_nt_dpc_insert(struct ndis_nt_runtime *r,uint32_t object,uint32_t a,uint32_t b)
{
    if(!live(r)) return 0;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->dpc[i].live && r->dpc[i].address==object) {
        if(r->dpc[i].queued) return 0;
        uint32_t args[4]={object,r->dpc[i].context,a,b};
        if(!r->ops.enqueue(r->ops.context,r->dpc[i].callback,4,args,&r->dpc[i].token)) return 0;
        r->dpc[i].queued=true;return 1;
    }
    return bad(r,"nt-dpc-uninitialized");
}
int ndis_nt_dpc_remove(struct ndis_nt_runtime *r,uint32_t object)
{
    if(!live(r)) return 0;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->dpc[i].live && r->dpc[i].address==object) {
        if(!r->dpc[i].queued || !r->ops.cancel(r->ops.context,r->dpc[i].token)) return 0;
        r->dpc[i].queued=false;return 1;
    }
    return bad(r,"nt-dpc-uninitialized");
}
void ndis_nt_dpc_started(struct ndis_nt_runtime *r,uint32_t token)
{
    if(!r || !token) return;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->dpc[i].queued && r->dpc[i].token==token) {
        r->dpc[i].queued=false;r->dpc[i].running_token=token;
    }
    for(unsigned i=0;i<NDIS_NT_DEFERRED;i++)
        if(r->deferred[i].state==NDIS_NT_DEFERRED_QUEUED && r->deferred[i].token==token) r->deferred[i].state=NDIS_NT_DEFERRED_RUNNING;
    /* fx-ndis round 32: the I/O manager's cancel routine call starts with
     * the cancel spin lock held at DISPATCH_LEVEL. */
    for(unsigned i=0;i<NDIS_NT_RAISED;i++) if(r->raised[i].live && !r->raised[i].started && r->raised[i].token==token) {
        r->raised[i].started=true;
        if(!r->host || r->irql_depth>=NDIS_HOST_DEPTH || r->raised[i].level<r->host->irql || *r->raised[i].hold) {
            r->raised[i].conflict=true;continue;
        }
        *r->raised[i].hold=true;
        r->irql_stack[r->irql_depth++]=r->raised[i].below;r->host->irql=r->raised[i].level;
    }
}
int ndis_nt_call_raised(struct ndis_nt_runtime *r,uint32_t token,uint8_t below,uint8_t level,bool *hold)
{
    if(!r || !token || !hold || below>level) return 0;
    for(unsigned i=0;i<NDIS_NT_RAISED;i++) if(!r->raised[i].live) {
        r->raised[i].token=token;r->raised[i].below=below;r->raised[i].level=level;r->raised[i].hold=hold;
        r->raised[i].started=r->raised[i].conflict=false;r->raised[i].live=true;return 1;
    }
    return 0;
}
void ndis_nt_call_raised_end(struct ndis_nt_runtime *r,uint32_t token,bool *started,bool *conflict)
{
    if(started) *started=false;
    if(conflict) *conflict=false;
    if(!r || !token) return;
    for(unsigned i=0;i<NDIS_NT_RAISED;i++) if(r->raised[i].live && r->raised[i].token==token) {
        if(started) *started=r->raised[i].started;
        if(conflict) *conflict=r->raised[i].conflict;
        r->raised[i].live=false;r->raised[i].hold=0;
    }
}
int ndis_nt_event_init(struct ndis_nt_runtime *r,uint32_t object,bool notification,int32_t count,int32_t limit)
{
    if(!live(r) || !object || count<0 || count>limit || limit<1) return bad(r,"nt-event-state");
    for(unsigned d=0;d<NDIS_HOST_DEPTH;d++) if(r->wait[d].active)
        for(unsigned j=0;j<r->wait[d].count;j++) if(r->wait[d].object[j]==object) return bad(r,"nt-event-waiting");
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(!r->event[i].live || r->event[i].address==object) {
        uint32_t header[4]={notification?0x00040000u:0x00040001u,(uint32_t)count,object+8,object+8};
        if(!write_mem(r,object,header,sizeof(header))) return bad(r,"nt-event-memory");
        r->event[i].address=object;r->event[i].count=count;r->event[i].limit=limit;
        r->event[i].notification=notification;r->event[i].live=true;return 1;
    }
    return 0;
}
int ndis_nt_event_set(struct ndis_nt_runtime *r,uint32_t object,int32_t increment,int32_t *previous)
{
    if(!live(r) || !previous || increment<1) return bad(r,"nt-event-increment");
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->event[i].live && r->event[i].address==object) {
        *previous=r->event[i].count;
        if(r->event[i].limit==1) r->event[i].count=1;
        else { if(increment>r->event[i].limit-r->event[i].count) return bad(r,"nt-semaphore-limit");r->event[i].count+=increment; }
        poll_waits(r);r->ops.wake(r->ops.context);return 1;
    }
    return bad(r,"nt-event-uninitialized");
}
int ndis_nt_event_reset(struct ndis_nt_runtime *r,uint32_t object,int32_t *previous)
{
    if(!live(r) || !previous) return 0;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->event[i].live && r->event[i].address==object) {
        *previous=r->event[i].count;r->event[i].count=0;return 1;
    }
    return bad(r,"nt-event-uninitialized");
}
static uint64_t add_time(uint64_t now,uint64_t delta) { return delta>UINT64_MAX-now?UINT64_MAX:now+delta; }
static int due_time(struct ndis_nt_runtime *r,int64_t due,uint64_t *out)
{
    uint64_t now=r->ops.now(r->ops.context);
    if(due<0) *out=add_time(now,0u-(uint64_t)due);
    else {
        if(!r->ops.system_time) return 0;
        uint64_t wall=r->ops.system_time(r->ops.context);
        *out=due<=(int64_t)wall?now:add_time(now,(uint64_t)due-wall);
    }
    return 1;
}
struct wait_context { struct ndis_nt_runtime *r; unsigned index; };
static bool ready(void *ctx)
{ struct wait_context *w=ctx;return !live(w->r) || w->r->event[w->index].count>0; }
static int event_index(struct ndis_nt_runtime *r,uint32_t object)
{
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->event[i].live && r->event[i].address==object) return (int)i;
    return -1;
}
static void poll_waits(struct ndis_nt_runtime *r)
{
    if(!live(r)) return;
    for(unsigned d=0;d<NDIS_HOST_DEPTH;d++) {
        if(!r->wait[d].active || r->wait[d].ready || r->wait[d].notify) continue;
        unsigned signaled=0,first=NDIS_NT_OBJECTS;
        for(unsigned j=0;j<r->wait[d].count;j++) {
            int i=event_index(r,r->wait[d].object[j]);
            if(i<0) { bad(r,"nt-wait-object-lost");return; }
            if(r->event[i].count>0) { signaled++;if(first==NDIS_NT_OBJECTS) first=j; }
        }
        if((r->wait[d].all && signaled==r->wait[d].count) || (!r->wait[d].all && signaled)) {
            for(unsigned j=0;j<r->wait[d].count;j++) if(r->wait[d].all || j==first) {
                int i=event_index(r,r->wait[d].object[j]);
                if(!r->event[i].notification) r->event[i].count--;
            }
            r->wait[d].result=r->wait[d].boolean_result?1:r->wait[d].all?0:first;
        } else if(r->ops.now(r->ops.context)>=r->wait[d].due)
            r->wait[d].result=r->wait[d].boolean_result || r->wait[d].delay?0:NDIS_NT_TIMEOUT;
        else continue;
        r->wait[d].ready=true;r->ops.wake(r->ops.context);
    }
}
uint32_t ndis_nt_wait_begin(struct ndis_nt_runtime *r,const uint32_t *objects,unsigned count,
                            bool all,const int64_t *timeout,bool boolean_result)
{
    if(!live(r)) return NDIS_NT_CANCELLED;
    if(!objects || !count || count>NDIS_NT_OBJECTS || !r->host->depth || r->host->irql>1 ||
       !r->host->virtual_if || r->host->synchronized) { bad(r,"nt-wait-context");return NDIS_NT_INVALID; }
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->lock[i].held) { bad(r,"nt-wait-lock");return NDIS_NT_INVALID; }
    for(unsigned i=0;i<count;i++) {
        if(event_index(r,objects[i])<0) { bad(r,"nt-wait-object");return NDIS_NT_INVALID; }
        for(unsigned j=0;j<i;j++) if(objects[j]==objects[i]) return NDIS_NT_INVALID;
    }
    unsigned d=r->host->depth-1;
    if(r->wait[d].active) { bad(r,"nt-wait-reentry");return NDIS_NT_INVALID; }
    uint64_t due=UINT64_MAX;
    if(timeout && *timeout==0) due=r->ops.now(r->ops.context);
    else if(timeout && !due_time(r,*timeout,&due)) return NDIS_NT_INVALID;
    memset(&r->wait[d],0,sizeof(r->wait[d]));
    memcpy(r->wait[d].object,objects,count*4);r->wait[d].count=count;
    r->wait[d].all=all;r->wait[d].due=due;r->wait[d].boolean_result=boolean_result;
    r->wait[d].token=r->host->active[d].token;r->wait[d].generation=r->host->generation;
    r->wait[d].active=true;poll_waits(r);
    if(r->wait[d].ready) { r->wait[d].active=false;return r->wait[d].result; }
    return NDIS_NT_PENDING;
}
uint32_t ndis_nt_delay_begin(struct ndis_nt_runtime *r,uint64_t delta)
{
    if(!live(r) || r->host->irql || !r->host->depth || !r->host->virtual_if || r->host->synchronized) {
        bad(r,"nt-delay-context");return NDIS_NT_INVALID;
    }
    unsigned d=r->host->depth-1;
    if(r->wait[d].active) return NDIS_NT_INVALID;
    memset(&r->wait[d],0,sizeof(r->wait[d]));r->wait[d].active=true;r->wait[d].delay=true;
    r->wait[d].due=add_time(r->ops.now(r->ops.context),delta);
    r->wait[d].token=r->host->active[d].token;r->wait[d].generation=r->host->generation;
    poll_waits(r);
    if(r->wait[d].ready) { r->wait[d].active=false;return 0; }
    return NDIS_NT_PENDING;
}
int ndis_nt_wait_park(struct ndis_nt_runtime *r,struct trap_frame *tf)
{
    if(!live(r) || !tf || !r->host->depth) return 0;
    unsigned d=r->host->depth-1;
    if(!r->wait[d].active || r->wait[d].parked) return 0;
    r->wait[d].frame=*tf;r->wait[d].parked=true;return 1;
}
static int notify_resume(struct ndis_nt_runtime *,unsigned,struct trap_frame *);
int ndis_nt_wait_resume(struct ndis_nt_runtime *r,struct trap_frame *tf)
{
    if(!live(r) || !tf || !r->host->depth) return 0;
    unsigned d=r->host->depth-1;
    if(!r->wait[d].active || !r->wait[d].parked) return 0;
    if(r->wait[d].notify) return notify_resume(r,d,tf);
    poll_waits(r);
    if(!r->wait[d].ready) return -1;
    if(r->wait[d].generation!=r->host->generation || r->wait[d].token!=r->host->active[d].token) {
        bad(r,"nt-wait-generation");return -1;
    }
    *tf=r->wait[d].frame;tf->eax=r->wait[d].result;tf->edx=0;r->wait[d].active=false;return 1;
}
uint32_t ndis_nt_wait(struct ndis_nt_runtime *r,uint32_t object,const int64_t *timeout)
{
    if(!live(r)) return NDIS_NT_CANCELLED;
    if(r->host->irql>1) { bad(r,"nt-wait-irql");return NDIS_NT_INVALID; }
    unsigned i=0;while(i<NDIS_NT_OBJECTS && (!r->event[i].live || r->event[i].address!=object)) i++;
    if(i==NDIS_NT_OBJECTS) { bad(r,"nt-wait-object");return NDIS_NT_INVALID; }
    uint64_t due=UINT64_MAX;
    if(timeout && *timeout==0) due=r->ops.now(r->ops.context);
    else if(timeout && !due_time(r,*timeout,&due)) return NDIS_NT_INVALID;
    struct wait_context w={r,i};
    if(!ready(&w) && !r->ops.wait(r->ops.context,ready,&w,due)) return live(r)?NDIS_NT_TIMEOUT:NDIS_NT_CANCELLED;
    if(!live(r)) return NDIS_NT_CANCELLED;
    if(!r->event[i].count) return NDIS_NT_TIMEOUT;
    if(!r->event[i].notification) r->event[i].count--;
    return NDIS_NT_SUCCESS;
}
int ndis_nt_timer_init(struct ndis_nt_runtime *r,uint32_t object)
{
    if(!live(r) || !object) return 0;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(!r->timer[i].live || r->timer[i].address==object) {
        r->timer[i].address=object;r->timer[i].live=true;r->timer[i].armed=false;return 1;
    }
    return 0;
}
int ndis_nt_timer_set(struct ndis_nt_runtime *r,uint32_t object,int64_t due,uint32_t period_ms,uint32_t dpc,bool *previous)
{
    if(!live(r) || !previous || r->host->irql>2) return 0;
    bool found=!dpc;
    for(unsigned j=0;j<NDIS_NT_OBJECTS;j++) if(r->dpc[j].live && r->dpc[j].address==dpc) found=true;
    if(!found) return bad(r,"nt-timer-dpc");
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->timer[i].live && r->timer[i].address==object) {
        uint64_t when;if(!due_time(r,due,&when)) return 0;
        *previous=r->timer[i].armed;r->timer[i].due=when;r->timer[i].dpc=dpc;
        r->timer[i].period=(uint64_t)period_ms*10000;r->timer[i].armed=true;return 1;
    }
    return bad(r,"nt-timer-object");
}
int ndis_nt_timer_cancel(struct ndis_nt_runtime *r,uint32_t object,bool *previous)
{
    if(!live(r) || !previous) return 0;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->timer[i].live && r->timer[i].address==object) {
        *previous=r->timer[i].armed;r->timer[i].armed=false;return 1;
    }
    return bad(r,"nt-timer-object");
}
static void deferred_pump(struct ndis_nt_runtime *);
void ndis_nt_poll(struct ndis_nt_runtime *r)
{
    if(!live(r)) return;
    poll_waits(r);
    deferred_pump(r);
    uint64_t now=r->ops.now(r->ops.context);
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->timer[i].armed && now>=r->timer[i].due) {
        uint64_t period=r->timer[i].period;r->timer[i].armed=period && now<=UINT64_MAX-period;
        if(r->timer[i].armed) r->timer[i].due=now+period;
        if(r->timer[i].dpc) (void)ndis_nt_dpc_insert(r,r->timer[i].dpc,(uint32_t)now,(uint32_t)(now>>32));
        r->ops.wake(r->ops.context);
    }
}
uint32_t ndis_nt_mdl(struct ndis_nt_runtime *r,uint32_t buffer,uint32_t bytes)
{
    uint32_t first=0;
    if(!live(r) || !bytes || bytes>UINT32_MAX-(buffer&4095)-4095 || containing(r,buffer,bytes)<0 ||
       !ndis_nt_pool_physical(r,buffer,bytes,&first,NULL)) return 0;
    unsigned slot=0;while(slot<NDIS_NT_OBJECTS && r->mdl[slot].live) slot++;
    if(slot==NDIS_NT_OBJECTS) return 0;
    uint32_t pages=(bytes+(buffer&4095)+4095)/4096,span=28+pages*4;
    if(span>32767) return 0;
    uint32_t address=ndis_nt_pool(r,0,span,0x6c644d4e);
    if(!address) return 0;
    struct ndis_nt_mdl32 mdl={.size=(uint16_t)span,.flags=4,.mapped=buffer,
        .start=buffer&~4095u,.bytes=bytes,.offset=buffer&4095};
    if(!write_mem(r,address,&mdl,28)) { bad(r,"nt-mdl-write");return 0; }
    for(uint32_t i=0;i<pages;i++) {
        uint32_t pfn=(first-(buffer&4095))/4096+i;
        if(!write_mem(r,address+28+i*4,&pfn,4)) { bad(r,"nt-mdl-write");return 0; }
    }
    r->mdl[slot].address=address;r->mdl[slot].buffer=buffer;r->mdl[slot].bytes=bytes;r->mdl[slot].live=true;
    return address;
}
uint32_t ndis_nt_map_mdl(struct ndis_nt_runtime *r,uint32_t address,uint32_t mode,uint32_t cache,uint32_t requested)
{
    if(!live(r) || mode!=0 || cache!=1 || requested) return 0; /* owned WB, kernel-personality view */
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->mdl[i].live && r->mdl[i].address==address) {
        /* Never trust a driver's overwritten MDL/PFN array. Its original
         * allocation and exact live ledger token determine the mapping. */
        r->mdl[i].mapped=true;return r->mdl[i].buffer;
    }
    return 0;
}
int ndis_nt_free_mdl(struct ndis_nt_runtime *r,uint32_t address)
{
    if(!live(r)) return 0;
    for(unsigned i=0;i<NDIS_NT_MAP_POOL;i++) if(r->dma[i].active && r->dma[i].mdl==address)
        return bad(r,"nt-mdl-dma-owned");
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->mdl[i].live && r->mdl[i].address==address) {
        r->mdl[i].live=false;return ndis_nt_free(r,address);
    }
    return bad(r,"nt-mdl-free");
}
int ndis_nt_unicode_equal(struct ndis_nt_runtime *r,uint32_t first,uint32_t second,bool ignore_case,bool *equal)
{
    struct ndis_nt_string a,b;
    if(!equal) return bad(r,"nt-unicode-equal-output");
    *equal=false;
    if(!live(r) || r->host->irql || !read_mem(r,first,&a,8) || !read_mem(r,second,&b,8) ||
       (a.length&1) || (b.length&1) || a.length>a.maximum || b.length>b.maximum ||
       a.length>4096 || b.length>4096 ||
       (a.length && (a.buffer<0x10000 || a.buffer>=0xc0000000 || a.length>0xc0000000-a.buffer)) ||
       (b.length && (b.buffer<0x10000 || b.buffer>=0xc0000000 || b.length>0xc0000000-b.buffer)))
        return bad(r,"nt-unicode-equal-descriptor");
    if(a.length!=b.length) return 1;
    uint8_t left[128],right[128];
    for(unsigned done=0;done<a.length;) {
        unsigned n=a.length-done;if(n>sizeof(left)) n=sizeof(left);
        if(!read_mem(r,a.buffer+done,left,n) || !read_mem(r,b.buffer+done,right,n))
            return bad(r,"nt-unicode-equal-buffer");
        for(unsigned i=0;i<n;i+=2) {
            uint16_t x=pe_u16(left+i),y=pe_u16(right+i);
            if(ignore_case) { x=cu_unicode_upper(x);y=cu_unicode_upper(y); }
            if(x!=y) return 1;
        }
        done+=n;
    }
    *equal=true;return 1;
}
uint32_t ndis_nt_unicode_append(struct ndis_nt_runtime *r,uint32_t destination,uint32_t source,bool append)
{
    struct ndis_nt_string d,s;
    if(!read_mem(r,destination,&d,8) || !read_mem(r,source,&s,8) ||
       (append && ((d.length&1) || d.length>d.maximum)) || (s.length&1) || s.length>s.maximum)
        { bad(r,"nt-unicode-descriptor");return NDIS_NT_INVALID; }
    uint32_t at=append?d.length:0,bytes=s.length;
    if(bytes>d.maximum-at) { if(append) return NDIS_NT_SMALL;bytes=(d.maximum-at)&~1u; }
    if(d.buffer>UINT32_MAX-at || bytes>UINT32_MAX-d.buffer-at || bytes>UINT32_MAX-s.buffer || bytes>4096)
        return NDIS_NT_INVALID;
    uint8_t copy[128];
    /* memmove direction permits overlapping counted buffers. */
    bool reverse=d.buffer+at>s.buffer && d.buffer+at<s.buffer+bytes;
    for(uint32_t done=0;done<bytes;) {
        uint32_t n=bytes-done;if(n>sizeof(copy)) n=sizeof(copy);
        uint32_t off=reverse?bytes-done-n:done;
        if(!read_mem(r,s.buffer+off,copy,n) || !write_mem(r,d.buffer+at+off,copy,n)) {
            bad(r,"nt-unicode-buffer");return NDIS_NT_INVALID;
        }
        done+=n;
    }
    d.length=(uint16_t)(at+bytes);
    if(!write_mem(r,destination,&d,8)) { bad(r,"nt-unicode-write");return NDIS_NT_INVALID; }
    return NDIS_NT_SUCCESS;
}
/* fx-ndis round 32 (agent H): the set holding dma[] index i, or -1. */
static int map_range_of(const struct ndis_nt_runtime *r,unsigned index)
{
    for(unsigned k=0;k<NDIS_NT_MAP_RANGES;k++)
        if(r->map_range[k].live && index>=r->map_range[k].base && index-r->map_range[k].base<r->map_range[k].count) return (int)k;
    return -1;
}
int ndis_nt_dma_reserve_for(struct ndis_nt_runtime *r,uint32_t owner,unsigned count,uint32_t maximum_buffer,unsigned *base)
{
    if(!live(r) || r->host->irql || !count || count>NDIS_NT_MAP_REGISTERS || !base ||
       !maximum_buffer || maximum_buffer>NDIS_NT_DMA_RESERVATION) return 0;
    /* NDIS's 64-register ceiling counts worst-case physical pages, not
     * just base send-buffer indices. An unaligned 1514-byte buffer needs 2. */
    uint32_t per_base=(maximum_buffer+8190u)/4096;
    if(count>NDIS_NT_MAP_REGISTERS/per_base) return 0;
    int slot=-1;
    for(unsigned k=0;k<NDIS_NT_MAP_RANGES;k++) {
        if(r->map_range[k].live && r->map_range[k].owner==owner) return 0;   /* once per adapter */
        if(!r->map_range[k].live && slot<0) slot=(int)k;
    }
    if(slot<0) return 0;
    /* The lowest free run of count entries. */
    for(unsigned at=0;at+count<=NDIS_NT_MAP_POOL;) {
        unsigned clash=NDIS_NT_MAP_POOL;
        for(unsigned i=at;i<at+count && clash==NDIS_NT_MAP_POOL;i++) if(map_range_of(r,i)>=0) clash=i;
        if(clash==NDIS_NT_MAP_POOL) {
            r->map_range[slot]=(__typeof__(r->map_range[0])){.owner=owner,.maximum=maximum_buffer,.base=at,.count=count,.live=true};
            r->map_registers+=count;*base=at;return 1;
        }
        const int k=map_range_of(r,clash);at=r->map_range[k].base+r->map_range[k].count;
    }
    return 0;
}
int ndis_nt_dma_reserve(struct ndis_nt_runtime *r,unsigned count,uint32_t maximum_buffer)
{ unsigned base;return ndis_nt_dma_reserve_for(r,0,count,maximum_buffer,&base); }
int ndis_nt_dma_start(struct ndis_nt_runtime *r,unsigned index,uint32_t mdl,enum mm_direction direction,
                       uint32_t mask,uint32_t alignment,uint32_t boundary,uint32_t max_segment,
                       struct ndis_nt_segment *segments,unsigned *count)
{
    const int set=index<NDIS_NT_MAP_POOL?map_range_of(r,index):-1;
    if(!live(r) || !mm_pin || !mm_unpin || set<0 || r->dma[index].active ||
       direction==MM_PIN_CPU || (unsigned)direction>MM_PIN_BIDIRECTIONAL || !segments || !count ||
       !*count || *count>NDIS_NT_MAP_REGISTERS || !alignment || (alignment&(alignment-1)) ||
       (boundary && (boundary&(boundary-1))) || (mask!=UINT32_MAX && (mask&(mask+1))) || !max_segment || r->host->irql>2) return 0;
    unsigned m=0;while(m<NDIS_NT_OBJECTS && (!r->mdl[m].live || r->mdl[m].address!=mdl)) m++;
    if(m==NDIS_NT_OBJECTS) return 0;
    for(unsigned i=0;i<NDIS_NT_MAP_POOL;i++) if(r->dma[i].active && r->dma[i].mdl==mdl) return 0;
    uint32_t base=0;
    if(!ndis_nt_pool_physical(r,r->mdl[m].buffer,r->mdl[m].bytes,&base,NULL)) return 0;
    uint64_t first=base;
    struct ndis_nt_mdl32 descriptor;
    if(!read_mem(r,mdl,&descriptor,sizeof(descriptor)) || descriptor.mapped!=r->mdl[m].buffer ||
       descriptor.offset!=(r->mdl[m].buffer&4095) || descriptor.start!=(r->mdl[m].buffer&~4095u) ||
       !descriptor.bytes || descriptor.bytes>r->mdl[m].bytes) return 0;
    uint32_t bytes=descriptor.bytes;
    if(bytes>r->map_range[set].maximum) return 0;
    if(bytes>NDIS_NT_DMA_RESERVATION-r->dma_bytes) return 0;
    if(first>UINT32_MAX || bytes-1>UINT32_MAX-first || (first&(alignment-1)) ||
       ((first+bytes-1)&~(uint64_t)mask)) return 0;
    unsigned used=0;uint32_t remaining=bytes,physical=(uint32_t)first;
    while(remaining) {
        if(used==*count) return 0;
        uint32_t n=remaining;if(n>max_segment) n=max_segment;
        if(boundary && n>boundary-(physical&(boundary-1))) n=boundary-(physical&(boundary-1));
        segments[used++]=(struct ndis_nt_segment){physical,n};remaining-=n;physical+=n;
    }
    struct mm_pin pin={.generation=r->host->generation,.first_pfn=(uint32_t)first/4096,
        .pages=((uint32_t)(first&4095)+bytes+4095)/4096,.address_mask=mask,
        .alignment=1,.direction=direction};
    if(mm_pin(&pin)) return 0;
    r->dma[index].pin=pin;r->dma[index].mdl=mdl;r->dma[index].bytes=bytes;r->dma[index].active=true;*count=used;
    r->dma_bytes+=bytes;
    __atomic_thread_fence(__ATOMIC_RELEASE);return 1;
}
int ndis_nt_dma_complete(struct ndis_nt_runtime *r,unsigned index,uint32_t generation,uint32_t ticket)
{
    if(!live(r) || !mm_unpin || generation!=r->host->generation || index>=NDIS_NT_MAP_POOL || map_range_of(r,index)<0 ||
       !r->dma[index].active || ticket!=r->dma[index].pin.ticket || !mm_pin_valid(&r->dma[index].pin,generation)) return 0;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if(mm_unpin(&r->dma[index].pin,generation)) return 0;
    r->dma[index].active=false;r->dma_bytes-=r->dma[index].bytes;return 1;
}
int ndis_nt_dma_release_for(struct ndis_nt_runtime *r,uint32_t owner)
{
    if(!live(r) || r->host->irql) return 0;
    for(unsigned k=0;k<NDIS_NT_MAP_RANGES;k++) if(r->map_range[k].live && r->map_range[k].owner==owner) {
        for(unsigned i=0;i<r->map_range[k].count;i++) if(r->dma[r->map_range[k].base+i].active) return 0;
        r->map_registers-=r->map_range[k].count;memset(&r->map_range[k],0,sizeof(r->map_range[k]));
    }
    return 1;
}
int ndis_nt_dma_release(struct ndis_nt_runtime *r) { return ndis_nt_dma_release_for(r,0); }

/* NT callback objects: Microsoft ExCreateCallback, ExRegisterCallback,
 * ExUnregisterCallback, ExNotifyCallback and "Using a System-Defined Callback
 * Object"; ReactOS ntoskrnl/ex/callback.c for the open/create split. Objects
 * and registrations are host pool identities, never kernel pointers. Names
 * other than the system objects are local to this isolated host. */
#define NT_STATUS_UNSUCCESSFUL 0xc0000001u
#define NT_STATUS_INVALID_HANDLE 0xc0000008u
#define NT_STATUS_OBJECT_TYPE_MISMATCH 0xc0000024u
#define NT_STATUS_OBJECT_NAME_INVALID 0xc0000033u
#define NT_STATUS_OBJECT_NAME_NOT_FOUND 0xc0000034u
#define NT_STATUS_OBJECT_PATH_SYNTAX_BAD 0xc000003bu
#define NT_STATUS_INSUFFICIENT_RESOURCES 0xc000009au
#define NT_OBJ_VALID 0x7f2u /* OBJ_INHERIT through OBJ_FORCE_ACCESS_CHECK */
#define NT_OBJ_PERMANENT 0x10u
#define NT_OBJ_CASE_INSENSITIVE 0x40u
#define NT_TAG_OBJECT 0x624f6243u /* 'CbOb' */
#define NT_TAG_REGISTRATION 0x67526243u /* 'CbRg' */
static const struct { const char *name; uint8_t system; } system_callbacks[]={
    {"\\Callback\\PowerState",NDIS_NT_CALLBACK_POWER_STATE},
    {"\\Callback\\SetSystemTime",NDIS_NT_CALLBACK_SET_SYSTEM_TIME},
    {"\\Callback\\ProcessorAdd",NDIS_NT_CALLBACK_PROCESSOR_ADD},
};
uint32_t ndis_nt_host_pool(struct ndis_nt_runtime *r,uint32_t bytes,uint32_t tag)
{
    uint32_t at=ndis_nt_pool(r,0,bytes,tag);
    int i=at?allocation(r,at):-1;
    if(i<0) return 0;
    r->allocation[i].host=true;return at;
}
void ndis_nt_host_free(struct ndis_nt_runtime *r,uint32_t at)
{ int i=r?allocation(r,at):-1;if(i>=0 && r->allocation[i].host) remove_record(r,(unsigned)i); }
static uint32_t identity(struct ndis_nt_runtime *r,uint32_t tag)
{
    uint32_t at=ndis_nt_host_pool(r,16,tag);
    uint8_t zero[16]={0};
    if(at && !write_mem(r,at,zero,sizeof(zero))) { ndis_nt_host_free(r,at);return 0; }
    return at;
}
static void identity_release(struct ndis_nt_runtime *r,uint32_t at) { ndis_nt_host_free(r,at); }
static bool units_equal(const uint16_t *a,unsigned an,const uint16_t *b,unsigned bn,bool fold)
{
    if(an!=bn) return false;
    for(unsigned i=0;i<an;i++) {
        uint16_t x=a[i],y=b[i];
        if(fold) { x=cu_unicode_upper(x);y=cu_unicode_upper(y); }
        if(x!=y) return false;
    }
    return true;
}
static unsigned ascii_units(const char *text,uint16_t *out)
{ unsigned n=0;while(text[n] && n<NDIS_NT_CALLBACK_NAME) { out[n]=(uint8_t)text[n];n++; }return n; }
static int callback_index(const struct ndis_nt_runtime *r,uint32_t object)
{
    for(unsigned i=0;i<NDIS_NT_CALLBACKS;i++) if(r->callback[i].live && r->callback[i].address==object) return (int)i;
    return -1;
}
static int registration_index(const struct ndis_nt_runtime *r,uint32_t address)
{
    for(unsigned i=0;i<NDIS_NT_REGISTRATIONS;i++) if(r->registration[i].live && r->registration[i].address==address) return (int)i;
    return -1;
}
/* Round 11: the kernel's \Callback namespace. Microsoft "Callback Objects":
 * a driver creates a callback object and other drivers request notification
 * for it; ExCreateCallback opens an existing object on behalf of the caller,
 * AllowMultipleCallbacks is ignored when opening, OBJ_PERMANENT keeps it.
 * A record lives while a host's proxy references it, or while permanent. */
static struct ndis_nt_global {
    uint16_t name[NDIS_NT_CALLBACK_NAME];
    uint8_t units;
    bool live,multiple,permanent;
    uint32_t hosts,serial;
} globals[NDIS_NT_GLOBAL_CALLBACKS];
static struct ndis_nt_runtime *members[NDIS_HOST_MAX];
static uint32_t global_serial,registration_clock,chain_clock;
static bool member_of(const struct ndis_nt_runtime *r)
{ for(unsigned i=0;r && i<NDIS_HOST_MAX;i++) if(members[i]==r) return true;return false; }
static int global_find(const uint16_t *text,unsigned units,bool fold)
{
    for(unsigned g=0;g<NDIS_NT_GLOBAL_CALLBACKS;g++)
        if(globals[g].live && units_equal(text,units,globals[g].name,globals[g].units,fold)) return (int)g;
    return -1;
}
static void global_drop(unsigned global,uint32_t serial)
{
    if(!global || global>NDIS_NT_GLOBAL_CALLBACKS) return;
    struct ndis_nt_global *g=&globals[global-1];
    if(!g->live || g->serial!=serial || !g->hosts) return;
    if(!--g->hosts && !g->permanent) *g=(struct ndis_nt_global){0};
}
static void callback_release(struct ndis_nt_runtime *r,unsigned i)
{
    if(r->callback[i].references || r->callback[i].permanent) return;
    global_drop(r->callback[i].global,r->callback[i].global_serial);
    identity_release(r,r->callback[i].address);r->callback[i]=(struct ndis_nt_callback){0};
}
/* The proxy's shared record, or 0 for a host-local/system object. */
static unsigned proxy_global(const struct ndis_nt_runtime *r,uint32_t object,uint32_t *serial)
{
    int c=callback_index(r,object);
    if(c<0 || !r->callback[c].global) return 0;
    *serial=r->callback[c].global_serial;return r->callback[c].global;
}
uint32_t ndis_nt_callback_create(struct ndis_nt_runtime *r,uint32_t output,uint32_t attributes,bool create,bool multiple)
{
    if(!live(r)) return NDIS_NT_CANCELLED;
    uint32_t oa[6];struct ndis_nt_string name;uint16_t text[NDIS_NT_CALLBACK_NAME];
    if(r->host->irql>1 || !read_mem(r,attributes,oa,sizeof(oa))) { bad(r,"nt-callback-create");return NDIS_NT_INVALID; }
    if(oa[0]!=24 || (oa[3]&~NT_OBJ_VALID)) return NDIS_NT_INVALID;
    if(oa[1]) return NT_STATUS_INVALID_HANDLE; /* this host issues no directory handles */
    if(!oa[2]) return NT_STATUS_UNSUCCESSFUL; /* unnamed callback objects are not permitted */
    if(!read_mem(r,oa[2],&name,8) || (name.length&1) || name.length>name.maximum) { bad(r,"nt-callback-name");return NDIS_NT_INVALID; }
    unsigned units=name.length/2;
    if(!units) return NT_STATUS_OBJECT_NAME_INVALID;
    if(units>NDIS_NT_CALLBACK_NAME) return create?NT_STATUS_INSUFFICIENT_RESOURCES:NT_STATUS_OBJECT_NAME_NOT_FOUND;
    if(!read_mem(r,name.buffer,text,name.length)) { bad(r,"nt-callback-name");return NDIS_NT_INVALID; }
    if(text[0]!='\\') return NT_STATUS_OBJECT_PATH_SYNTAX_BAD;
    for(unsigned i=0;i<units;i++)
        if(!text[i] || (text[i]=='\\' && (i+1==units || text[i+1]=='\\'))) return NT_STATUS_OBJECT_NAME_INVALID;
    bool fold=(oa[3]&NT_OBJ_CASE_INSENSITIVE)!=0;
    uint16_t known[NDIS_NT_CALLBACK_NAME];
    unsigned n=ascii_units("\\Callback",known);
    if(units_equal(text,units,known,n,fold)) return NT_STATUS_OBJECT_TYPE_MISMATCH; /* a directory */
    int found=-1;uint8_t system=NDIS_NT_CALLBACK_DRIVER;
    for(unsigned i=0;i<sizeof(system_callbacks)/sizeof(system_callbacks[0]);i++) {
        n=ascii_units(system_callbacks[i].name,known);
        if(units_equal(text,units,known,n,fold)) { system=system_callbacks[i].system;break; }
    }
    for(unsigned i=0;i<NDIS_NT_CALLBACKS && found<0;i++) if(r->callback[i].live &&
        (system?r->callback[i].system==system:
         !r->callback[i].system && units_equal(text,units,r->callback[i].name,r->callback[i].units,fold))) found=(int)i;
    if(found<0) {
        /* A driver name another host created is opened through the kernel. */
        int g=!system && r->member?global_find(text,units,fold):-1;
        if(!create && !system && g<0) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
        if(!system && r->member && g<0) {
            unsigned free_slot=0;while(free_slot<NDIS_NT_GLOBAL_CALLBACKS && globals[free_slot].live) free_slot++;
            if(free_slot==NDIS_NT_GLOBAL_CALLBACKS || global_serial==UINT32_MAX) return NT_STATUS_INSUFFICIENT_RESOURCES;
            g=(int)free_slot;
        }
        unsigned slot=0;while(slot<NDIS_NT_CALLBACKS && r->callback[slot].live) slot++;
        uint32_t at=slot<NDIS_NT_CALLBACKS?identity(r,NT_TAG_OBJECT):0;
        if(!at) return live(r)?NT_STATUS_INSUFFICIENT_RESOURCES:NDIS_NT_CANCELLED;
        struct ndis_nt_callback *c=&r->callback[slot];
        *c=(struct ndis_nt_callback){.address=at,.system=system,.live=true,
            /* System objects are permanent and accept every registration. */
            .multiple=system?true:multiple,.permanent=system || (oa[3]&NT_OBJ_PERMANENT)};
        if(system) c->units=(uint8_t)ascii_units(system_callbacks[system-1].name,c->name);
        else { memcpy(c->name,text,units*2);c->units=(uint8_t)units; }
        if(g>=0) {
            struct ndis_nt_global *o=&globals[g];
            if(!o->live) { /* created here: name, multiplicity and permanence as requested */
                *o=(struct ndis_nt_global){.units=(uint8_t)units,.live=true,.multiple=multiple,
                    .permanent=(oa[3]&NT_OBJ_PERMANENT)!=0,.serial=++global_serial};
                memcpy(o->name,text,units*2);
            }
            o->hosts++;c->global=(uint8_t)(g+1);c->global_serial=o->serial;
            c->multiple=o->multiple;c->permanent=o->permanent; /* opening ignores AllowMultipleCallbacks */
        }
        found=(int)slot;
    }
    struct ndis_nt_callback *c=&r->callback[found];
    if(c->references==UINT32_MAX) return NT_STATUS_INSUFFICIENT_RESOURCES;
    if(!write_mem(r,output,&c->address,4)) { callback_release(r,(unsigned)found);bad(r,"nt-callback-output");return NDIS_NT_INVALID; }
    c->references++;return NDIS_NT_SUCCESS;
}
int ndis_nt_object_reference(struct ndis_nt_runtime *r,uint32_t object,bool add,uint32_t *count)
{
    int i=live(r)?callback_index(r,object):-1;
    if(i<0 || !count) return bad(r,"nt-object-not-owned");
    struct ndis_nt_callback *c=&r->callback[i];
    if(add) { if(c->references==UINT32_MAX) return bad(r,"nt-object-overflow");c->references++; }
    else { if(!c->references) return bad(r,"nt-object-underflow");c->references--; }
    *count=c->references;callback_release(r,(unsigned)i);return 1;
}
/* A live registration of a shared record in any member host. */
static bool global_registered(unsigned global,uint32_t serial)
{
    for(unsigned m=0;m<NDIS_HOST_MAX;m++) {
        struct ndis_nt_runtime *h=members[m];uint32_t s=0;
        if(h && live(h)) for(unsigned i=0;i<NDIS_NT_REGISTRATIONS;i++)
            if(h->registration[i].live && proxy_global(h,h->registration[i].object,&s)==global && s==serial) return true;
    }
    return false;
}
uint32_t ndis_nt_callback_register(struct ndis_nt_runtime *r,uint32_t object,uint32_t function,uint32_t context)
{
    if(!live(r)) return 0;
    int c=callback_index(r,object);
    if(c<0 || r->host->irql>2 || !ntimage_executable(r->host->image,function)) { bad(r,"nt-callback-register");return 0; }
    unsigned slot=NDIS_NT_REGISTRATIONS;
    for(unsigned i=0;i<NDIS_NT_REGISTRATIONS;i++) {
        if(r->registration[i].live && r->registration[i].object==object && !r->callback[c].multiple) return 0;
        if(!r->registration[i].live && slot==NDIS_NT_REGISTRATIONS) slot=i;
    }
    /* A single-callback shared object takes one registration in all hosts. */
    if(r->callback[c].global && !r->callback[c].multiple &&
       global_registered(r->callback[c].global,r->callback[c].global_serial)) return 0;
    if(slot==NDIS_NT_REGISTRATIONS || r->callback[c].references==UINT32_MAX || registration_clock==UINT32_MAX) return 0;
    uint32_t at=identity(r,NT_TAG_REGISTRATION);
    if(!at) return 0;
    /* One clock for every host: a shared object's routines run in global
     * registration order. */
    r->registration[slot]=(struct ndis_nt_registration){at,object,function,context,++registration_clock,true};
    r->registration_sequence=registration_clock;
    r->callback[c].references++;return at;
}
/* A notifier waiting on this host's step proceeds without it (the step
 * returned, was cancelled, or this host stopped). */
static void remote_complete(const struct ndis_nt_deferred *e)
{
    struct ndis_nt_runtime *a=e->source;
    if(e->kind!=NDIS_NT_DEFERRED_REMOTE || !member_of(a) || !live(a) || e->source_depth>=NDIS_HOST_DEPTH) return;
    __typeof__(a->wait[0]) *w=&a->wait[e->source_depth];
    if(!w->active || !w->notify || !w->remote || w->notify_chain!=e->source_chain) return;
    w->remote=false;w->remote_done=true;a->ops.wake(a->ops.context);
}
int ndis_nt_callback_unregister(struct ndis_nt_runtime *r,uint32_t address)
{
    int i=live(r)?registration_index(r,address):-1;
    if(i<0 || r->host->irql>2) return bad(r,"nt-callback-unregister");
    /* ExUnregisterCallback waits for a routine in progress. A routine still
     * running in this single host thread could never finish: a self-wait. */
    for(unsigned d=0;d<NDIS_HOST_DEPTH;d++) if(r->wait[d].active && r->wait[d].notify && !r->wait[d].remote &&
        r->wait[d].notify_object==r->registration[i].object && r->wait[d].notify_sequence==r->registration[i].sequence)
        return bad(r,"nt-callback-unregister-busy");
    for(unsigned j=0;j<NDIS_NT_DEFERRED;j++) {
        struct ndis_nt_deferred *e=&r->deferred[j];
        if((e->kind!=NDIS_NT_DEFERRED_NOTIFY && e->kind!=NDIS_NT_DEFERRED_REMOTE) || e->registration!=address) continue;
        if(e->state==NDIS_NT_DEFERRED_RUNNING) return bad(r,"nt-callback-unregister-busy");
        if(e->state==NDIS_NT_DEFERRED_QUEUED && !r->ops.cancel(r->ops.context,e->token)) return bad(r,"nt-callback-cancel");
        remote_complete(e);*e=(struct ndis_nt_deferred){0};
    }
    int c=callback_index(r,r->registration[i].object);
    if(c<0 || !r->callback[c].references) return bad(r,"nt-callback-object-lost");
    identity_release(r,address);r->registration[i]=(struct ndis_nt_registration){0};
    r->callback[c].references--;callback_release(r,(unsigned)c);return 1;
}
/* Next live registration of object after sequence, in registration order. */
static int next_registration(const struct ndis_nt_runtime *r,uint32_t object,uint32_t after)
{
    int best=-1;
    for(unsigned i=0;i<NDIS_NT_REGISTRATIONS;i++) if(r->registration[i].live && r->registration[i].object==object &&
        r->registration[i].sequence>after && (best<0 || r->registration[i].sequence<r->registration[best].sequence)) best=(int)i;
    return best;
}
/* The next routine of a chain: this host's own object, or a shared record's
 * registrations in every member host by the global clock. */
struct chain_pick { struct ndis_nt_runtime *host; int index; };
static struct chain_pick chain_next(struct ndis_nt_runtime *r,unsigned d,uint32_t after)
{
    struct chain_pick best={r,-1};
    uint32_t serial=0;unsigned global=r->wait[d].notify_global;
    if(!global) { best.index=next_registration(r,r->wait[d].notify_object,after);return best; }
    if(!globals[global-1].live) return best;
    serial=globals[global-1].serial;
    for(unsigned m=0;m<NDIS_HOST_MAX;m++) {
        struct ndis_nt_runtime *h=members[m];uint32_t s=0;
        if(!h || !live(h)) continue;
        for(unsigned i=0;i<NDIS_NT_REGISTRATIONS;i++) {
            const struct ndis_nt_registration *g=&h->registration[i];
            if(!g->live || g->sequence<=after || proxy_global(h,g->object,&s)!=global || s!=serial) continue;
            if(best.index<0 || g->sequence<best.host->registration[best.index].sequence) { best.host=h;best.index=(int)i; }
        }
    }
    return best;
}
static int notify_call(struct ndis_nt_runtime *r,unsigned d,int i)
{
    uint32_t args[3]={r->registration[i].context,r->wait[d].notify_arguments[0],r->wait[d].notify_arguments[1]},token=0;
    if(!r->ops.call || !r->ops.call(r->ops.context,NDIS_HOST_INLINE,r->registration[i].function,3,args,&token) || !token)
        return bad(r,"nt-callback-notify-queue");
    r->wait[d].notify_sequence=r->registration[i].sequence;r->wait[d].notify_call=token;
    r->host->inline_token[d]=token;return 1;
}
static struct ndis_nt_deferred *deferred_slot(struct ndis_nt_runtime *);
static void deferred_pump(struct ndis_nt_runtime *);
/* Another host's routine runs in that host (its own isolated address space),
 * at PASSIVE_LEVEL, or DISPATCH_LEVEL for a DISPATCH notifier, while the
 * caller stays parked. A host that cannot take the step is faulted and its
 * routines leave the chain. */
static bool remote_queue(struct ndis_nt_runtime *r,unsigned d,struct chain_pick p)
{
    struct ndis_nt_runtime *b=p.host;
    if(!b->ops.call) { bad(b,"nt-callback-remote-unsupported");return false; }
    struct ndis_nt_deferred *e=deferred_slot(b);
    if(!e) { bad(b,"nt-callback-backlog");return false; }
    const struct ndis_nt_registration *g=&b->registration[p.index];
    e->kind=NDIS_NT_DEFERRED_REMOTE;e->registration=g->address;e->function=g->function;
    e->arguments[0]=g->context;e->arguments[1]=r->wait[d].notify_arguments[0];e->arguments[2]=r->wait[d].notify_arguments[1];
    e->argc=3;e->dispatch=r->wait[d].notify_irql>=2;e->source=r;e->source_depth=(uint8_t)d;e->source_chain=r->wait[d].notify_chain;
    r->wait[d].remote=true;r->wait[d].remote_done=false;r->wait[d].notify_sequence=g->sequence;
    deferred_pump(b);
    if(!live(b)) { r->wait[d].remote=false;return false; }
    return true;
}
/* 1 a step is pending, 0 a contained fault of the caller, 2 the chain ended. */
static int notify_step(struct ndis_nt_runtime *r,unsigned d,struct chain_pick p)
{
    while(p.index>=0) {
        if(p.host==r) return notify_call(r,d,p.index)?1:0;
        uint32_t sequence=p.host->registration[p.index].sequence;
        if(remote_queue(r,d,p)) return 1;
        if(!live(r)) return 0;
        p=chain_next(r,d,sequence);
    }
    return 2;
}
uint32_t ndis_nt_callback_notify(struct ndis_nt_runtime *r,uint32_t object,uint32_t argument1,uint32_t argument2)
{
    if(!live(r)) return NDIS_NT_CANCELLED;
    int c=callback_index(r,object);
    if(c<0 || r->host->irql>2 || !r->host->depth || !r->ops.call || !r->ops.result) {
        bad(r,"nt-callback-notify");return NDIS_NT_INVALID;
    }
    unsigned d=r->host->depth-1;
    if(r->wait[d].active || r->host->inline_token[d]) { bad(r,"nt-callback-notify-reentry");return NDIS_NT_INVALID; }
    memset(&r->wait[d],0,sizeof(r->wait[d]));
    r->wait[d].notify=true;r->wait[d].notify_object=object;
    r->wait[d].notify_arguments[0]=argument1;r->wait[d].notify_arguments[1]=argument2;
    r->wait[d].notify_global=r->callback[c].global;r->wait[d].notify_irql=r->host->irql;
    r->wait[d].notify_chain=++chain_clock;
    r->wait[d].token=r->host->active[d].token;r->wait[d].generation=r->host->generation;
    struct chain_pick first=chain_next(r,d,0);
    int step=first.index<0?2:notify_step(r,d,first);
    if(step!=1) { r->wait[d].notify=false;return step?NDIS_NT_SUCCESS:NDIS_NT_INVALID; }
    r->wait[d].active=true;return NDIS_NT_PENDING;
}
static int notify_resume(struct ndis_nt_runtime *r,unsigned d,struct trap_frame *tf)
{
    if(r->wait[d].remote) return -1; /* the other host's routine has not returned */
    if(!r->wait[d].remote_done) {
        uint32_t value;
        if(!r->ops.result || !r->ops.result(r->ops.context,r->wait[d].notify_call,&value)) return -1;
        r->host->inline_token[d]=0;
    }
    r->wait[d].remote_done=false;
    if(r->wait[d].generation!=r->host->generation || r->wait[d].token!=r->host->active[d].token) {
        bad(r,"nt-wait-generation");return -1;
    }
    int step=notify_step(r,d,chain_next(r,d,r->wait[d].notify_sequence));
    if(step!=2) return -1;
    *tf=r->wait[d].frame;tf->eax=0;tf->edx=0; /* VOID */
    r->wait[d].active=r->wait[d].notify=false;return 1;
}
int ndis_nt_namespace_hosts(const char *name)
{
    uint16_t text[NDIS_NT_CALLBACK_NAME];unsigned units=name?ascii_units(name,text):0;
    int g=units?global_find(text,units,false):-1;
    return g<0?-1:(int)globals[g].hosts;
}
int ndis_nt_namespace_join(struct ndis_nt_runtime *r)
{
    if(!r || !r->host) return 0;
    if(member_of(r)) { r->member=true;return 1; }
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(!members[i]) { members[i]=r;r->member=true;return 1; }
    return 0;
}
void ndis_nt_namespace_leave(struct ndis_nt_runtime *r)
{
    if(!r || !member_of(r)) { if(r) r->member=false;return; }
    for(unsigned i=0;i<NDIS_NT_DEFERRED;i++) if(r->deferred[i].kind==NDIS_NT_DEFERRED_REMOTE) {
        if(r->deferred[i].state==NDIS_NT_DEFERRED_QUEUED) (void)r->ops.cancel(r->ops.context,r->deferred[i].token);
        struct ndis_nt_deferred e=r->deferred[i];r->deferred[i]=(struct ndis_nt_deferred){0};
        remote_complete(&e);
    }
    for(unsigned i=0;i<NDIS_NT_CALLBACKS;i++) if(r->callback[i].live && r->callback[i].global) {
        global_drop(r->callback[i].global,r->callback[i].global_serial);
        r->callback[i].global=0;r->callback[i].global_serial=0;
    }
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(members[i]==r) members[i]=NULL;
    r->member=false;
    /* Callers parked on this host's steps now continue; wake them. */
    for(unsigned m=0;m<NDIS_HOST_MAX;m++) if(members[m] && live(members[m])) members[m]->ops.wake(members[m]->ops.context);
}
/* Pending entries enter the bounded host queue in FIFO order; a full queue
 * leaves them pending for the next poll, never drops or reorders them. */
static void deferred_pump(struct ndis_nt_runtime *r)
{
    for(;;) {
        int pick=-1;
        for(unsigned i=0;i<NDIS_NT_DEFERRED;i++) if(r->deferred[i].state==NDIS_NT_DEFERRED_PENDING &&
            (pick<0 || r->deferred[i].serial<r->deferred[pick].serial)) pick=(int)i;
        if(pick<0) return;
        struct ndis_nt_deferred *e=&r->deferred[pick];uint32_t token=0;
        if(!r->ops.call) { bad(r,"nt-deferred-unsupported");return; }
        if(!r->ops.call(r->ops.context,e->dispatch?NDIS_HOST_DPC:NDIS_HOST_PASSIVE,e->function,e->argc,e->arguments,&token) || !token) return;
        e->token=token;e->state=NDIS_NT_DEFERRED_QUEUED;
    }
}
static struct ndis_nt_deferred *deferred_slot(struct ndis_nt_runtime *r)
{
    if(r->deferred_serial==UINT32_MAX) return NULL;
    for(unsigned i=0;i<NDIS_NT_DEFERRED;i++) if(!r->deferred[i].state) {
        r->deferred[i]=(struct ndis_nt_deferred){.serial=++r->deferred_serial,.state=NDIS_NT_DEFERRED_PENDING};
        return &r->deferred[i];
    }
    return NULL;
}
int ndis_nt_work_schedule(struct ndis_nt_runtime *r,uint32_t item)
{
    uint32_t header[2];
    if(!live(r) || r->host->irql>2 || !r->ops.call || !read_mem(r,item,header,8) ||
       !ntimage_executable(r->host->image,header[1])) return bad(r,"nt-work-item");
    /* A queued WORK_QUEUE_ITEM inserted again corrupts the worker list on
     * Windows; a running one may be queued again by its own routine. */
    for(unsigned i=0;i<NDIS_NT_DEFERRED;i++) if(r->deferred[i].kind==NDIS_NT_DEFERRED_WORK && r->deferred[i].item==item &&
        r->deferred[i].state!=NDIS_NT_DEFERRED_RUNNING) return bad(r,"nt-work-item-requeued");
    struct ndis_nt_deferred *e=deferred_slot(r);
    if(!e) return bad(r,"nt-work-backlog");
    e->kind=NDIS_NT_DEFERRED_WORK;e->item=item;e->function=header[1];
    e->arguments[0]=item;e->arguments[1]=header[0];e->argc=2;
    deferred_pump(r);return live(r);
}
int ndis_nt_deferred_call(struct ndis_nt_runtime *r,uint32_t function,unsigned argc,const uint32_t *args,bool dispatch)
{
    if(!live(r) || argc>3 || (argc && !args) || !r->ops.call || !ntimage_executable(r->host->image,function)) return 0;
    struct ndis_nt_deferred *e=deferred_slot(r);
    if(!e) return 0;
    e->kind=NDIS_NT_DEFERRED_CALL;e->function=function;e->argc=(uint8_t)argc;e->dispatch=dispatch?1u:0u;
    for(unsigned i=0;i<argc;i++) e->arguments[i]=args[i];
    deferred_pump(r);return live(r);
}
int ndis_nt_callback_system(struct ndis_nt_runtime *r,unsigned system,uint32_t argument1,uint32_t argument2)
{
    if(!live(r) || !system) return -1;
    int c=-1;
    for(unsigned i=0;i<NDIS_NT_CALLBACKS;i++) if(r->callback[i].live && r->callback[i].system==system) c=(int)i;
    if(c<0) return 0;
    int queued=0;
    for(int i=next_registration(r,r->callback[c].address,0);i>=0;
        i=next_registration(r,r->callback[c].address,r->registration[i].sequence)) {
        struct ndis_nt_deferred *e=deferred_slot(r);
        if(!e) { bad(r,"nt-callback-backlog");return -1; }
        e->kind=NDIS_NT_DEFERRED_NOTIFY;e->registration=r->registration[i].address;e->function=r->registration[i].function;
        e->arguments[0]=r->registration[i].context;e->arguments[1]=argument1;e->arguments[2]=argument2;e->argc=3;
        queued++;
    }
    deferred_pump(r);return live(r)?queued:-1;
}
bool ndis_nt_callback_idle(const struct ndis_nt_runtime *r)
{
    if(!r) return true;
    for(unsigned i=0;i<NDIS_NT_DEFERRED;i++) if(r->deferred[i].kind==NDIS_NT_DEFERRED_NOTIFY) return false;
    return true;
}
bool ndis_nt_void_done(struct ndis_nt_runtime *r,uint32_t token)
{
    if(!r || !token) return false;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->dpc[i].running_token==token) { r->dpc[i].running_token=0;return true; }
    for(unsigned i=0;i<NDIS_NT_DEFERRED;i++) if(r->deferred[i].state==NDIS_NT_DEFERRED_RUNNING && r->deferred[i].token==token) {
        struct ndis_nt_deferred e=r->deferred[i];
        r->deferred[i]=(struct ndis_nt_deferred){0};
        remote_complete(&e);
        if(live(r)) deferred_pump(r);
        return true;
    }
    return false;
}

/* fx-ndis round 19: counted-string services shared by the NT Rtl* and the
 * NDIS Ndis*String exports. Ported from ReactOS 0.4.15 sdk/lib/rtl/unicode.c
 * (RtlInitAnsiString, RtlInitUnicodeString, RtlAnsiStringToUnicodeString,
 * RtlUnicodeStringToAnsiString, RtlFreeUnicodeString) and
 * drivers/network/ndis/ndis/string.c, with the system ANSI code page of
 * sdk/private/system_ansi.h (Windows-1252, the code page of every supported
 * system locale). Strings are read through the host's memory callbacks; an
 * unreadable string is a contained fault. */
uint16_t ndis_nt_upcase(uint16_t c) { return cu_unicode_upper(c); }
static int string_units(struct ndis_nt_runtime *r,uint32_t at,unsigned unit,uint32_t limit,uint32_t *count)
{
    for(uint32_t n=0;;n++) {
        uint16_t c=0;
        if(n==limit) { *count=n;return 1; }
        if(at>UINT32_MAX-n*unit || !read_mem(r,at+n*unit,&c,unit)) return bad(r,"nt-string-read");
        if(!c) { *count=n;return 1; }
    }
}
int ndis_nt_ansi_init(struct ndis_nt_runtime *r,uint32_t dest,uint32_t source)
{
    /* RtlInitAnsiString/RtlInitString: Length = strlen, at most MAXUSHORT-1;
     * MaximumLength = Length+1; a NULL source gives an empty string. */
    uint32_t n=0;
    if(!live(r) || (source && !string_units(r,source,1,0xfffeu,&n))) return 0;
    struct ndis_nt_string str={(uint16_t)n,source?(uint16_t)(n+1):0,source};
    return write_mem(r,dest,&str,8)?1:bad(r,"nt-string-write");
}
int ndis_nt_unicode_init(struct ndis_nt_runtime *r,uint32_t dest,uint32_t source)
{
    /* RtlInitUnicodeString: Length = wcslen*2, at most (MAXUSHORT & ~1) - 2. */
    uint32_t n=0;
    if(!live(r) || (source && !string_units(r,source,2,0x7ffeu,&n))) return 0;
    struct ndis_nt_string str={(uint16_t)(n*2),source?(uint16_t)(n*2+2):0,source};
    return write_mem(r,dest,&str,8)?1:bad(r,"nt-string-write");
}
#define NT_STATUS_BUFFER_OVERFLOW 0x80000005u
#define NT_STATUS_NO_MEMORY 0xc0000017u
#define NT_STATUS_INVALID_PARAMETER_2 0xc00000f0u
static uint32_t ansi_to_unicode(struct ndis_nt_runtime *r,uint32_t dest,struct ndis_nt_string a,bool allocate,bool *ok)
{
    struct ndis_nt_string u;*ok=false;
    if(!live(r) || !read_mem(r,dest,&u,8)) { bad(r,"nt-ansi-unicode-descriptor");return 0; }
    uint32_t length=((uint32_t)a.length+1)*2;
    if(length>0xffffu) { *ok=true;return NT_STATUS_INVALID_PARAMETER_2; }
    u.length=(uint16_t)(length-2);
    if(allocate) {
        u.buffer=ndis_nt_pool(r,1,length,0x72747355u);u.maximum=(uint16_t)length;
        if(!live(r)) return 0;
        if(!u.buffer) { *ok=write_mem(r,dest,&u,8)!=0;if(!*ok) bad(r,"nt-ansi-unicode-output");return NT_STATUS_NO_MEMORY; }
    } else if(u.length>=u.maximum) {
        *ok=write_mem(r,dest,&u,8)!=0;if(!*ok) bad(r,"nt-ansi-unicode-output");return NT_STATUS_BUFFER_OVERFLOW;
    }
    uint8_t bytes[128],wide[256];
    for(uint32_t at=0;at<a.length;) {
        uint32_t take=a.length-at>sizeof(bytes)?(uint32_t)sizeof(bytes):a.length-at;size_t produced,required;
        if(!read_mem(r,a.buffer+at,bytes,take) ||
           ciuki_ansi_to_utf16(ciuki_system_ansi_page(),bytes,take,wide,sizeof(wide),&produced,&required)!=CIUKI_ANSI_OK ||
           produced!=take*2 || !write_mem(r,u.buffer+at*2,wide,take*2)) { bad(r,"nt-ansi-unicode-copy");return 0; }
        at+=take;
    }
    uint16_t nul=0;
    if(!write_mem(r,u.buffer+u.length,&nul,2) || !write_mem(r,dest,&u,8)) { bad(r,"nt-ansi-unicode-output");return 0; }
    *ok=true;return 0;
}
uint32_t ndis_nt_ansi_to_unicode(struct ndis_nt_runtime *r,uint32_t dest,uint32_t source,bool allocate,bool *ok)
{
    struct ndis_nt_string a;*ok=false;
    if(!live(r) || !read_mem(r,source,&a,8)) { bad(r,"nt-ansi-unicode-descriptor");return 0; }
    return ansi_to_unicode(r,dest,a,allocate,ok);
}
uint32_t ndis_nt_initialize_string(struct ndis_nt_runtime *r,uint32_t dest,uint32_t source,bool *ok)
{
    /* NdisInitializeString: RtlInitAnsiString on the source, then
     * RtlAnsiStringToUnicodeString allocating the destination. */
    uint32_t n=0;*ok=false;
    if(!live(r) || (source && !string_units(r,source,1,0xfffeu,&n))) return 0;
    struct ndis_nt_string a={(uint16_t)n,source?(uint16_t)(n+1):0,source};
    return ansi_to_unicode(r,dest,a,true,ok);
}
uint32_t ndis_nt_uptime_ms(struct ndis_nt_runtime *r)
{
    /* KeQueryTickCount x KeQueryTimeIncrement / 10,000 (ReactOS
     * NdisGetSystemUpTime): milliseconds of the monotonic clock. */
    uint64_t t=r && r->ops.now?r->ops.now(r->ops.context):0,q=0,rem=0;
    for(unsigned bit=64;bit--;) { rem=(rem<<1)|((t>>bit)&1);if(rem>=10000) { rem-=10000;q|=1ull<<bit; } }
    return (uint32_t)q;
}
uint32_t ndis_nt_unicode_to_ansi(struct ndis_nt_runtime *r,uint32_t dest,uint32_t source,bool allocate,bool *ok)
{
    /* Unit by unit through the code page table, as the single-byte
     * RtlUnicodeToMultiByteN does: a unit the ACP cannot represent (or a
     * surrogate) becomes the code page's default character '?'. */
    struct ndis_nt_string u,a;*ok=false;uint32_t status=0;
    if(!live(r) || !read_mem(r,source,&u,8) || !read_mem(r,dest,&a,8)) { bad(r,"nt-unicode-ansi-descriptor");return 0; }
    uint32_t units=u.length/2u,length=units+1;
    a.length=(uint16_t)(length-1);
    if(allocate) {
        a.buffer=ndis_nt_pool(r,1,length,0x72747341u);a.maximum=(uint16_t)length;
        if(!live(r)) return 0;
        if(!a.buffer) { *ok=true;return NT_STATUS_NO_MEMORY; }
    } else if(a.length>=a.maximum) {
        if(!a.maximum) { *ok=write_mem(r,dest,&a,8)!=0;if(!*ok) bad(r,"nt-unicode-ansi-output");return NT_STATUS_BUFFER_OVERFLOW; }
        status=NT_STATUS_BUFFER_OVERFLOW;a.length=(uint16_t)(a.maximum-1);
    }
    uint8_t wide[256],bytes[128];
    for(uint32_t at=0;at<a.length;) {
        uint32_t take=a.length-at>sizeof(bytes)?(uint32_t)sizeof(bytes):a.length-at;
        if(!read_mem(r,u.buffer+at*2,wide,take*2)) { bad(r,"nt-unicode-ansi-copy");return 0; }
        for(uint32_t i=0;i<take;i++) {
            int b=ciuki_ansi_byte(ciuki_system_ansi_page(),(uint32_t)wide[i*2]|((uint32_t)wide[i*2+1]<<8));
            bytes[i]=b<0?(uint8_t)'?':(uint8_t)b;
        }
        if(!write_mem(r,a.buffer+at,bytes,take)) { bad(r,"nt-unicode-ansi-copy");return 0; }
        at+=take;
    }
    uint8_t nul=0;
    if(!write_mem(r,a.buffer+a.length,&nul,1) || !write_mem(r,dest,&a,8)) { bad(r,"nt-unicode-ansi-output");return 0; }
    *ok=true;return status;
}
int ndis_nt_unicode_free(struct ndis_nt_runtime *r,uint32_t string)
{
    struct ndis_nt_string u;
    if(!live(r) || !read_mem(r,string,&u,8)) return bad(r,"nt-unicode-free");
    if(!u.buffer) return 1;
    static const uint8_t zero[8];
    return ndis_nt_free(r,u.buffer) && (write_mem(r,string,zero,8) || bad(r,"nt-unicode-free"));
}
/* fx-ndis round 32 (agent G): nt_runtime.h ndis_nt_pending_in. */
static bool pending_range(uint32_t at,uint32_t base,uint32_t bytes) { return at && at>=base && at-base<bytes; }
int ndis_nt_pending_in(const struct ndis_nt_runtime *r,uint32_t base,uint32_t bytes,const char **what,uint32_t *address)
{
    if(!r || !what || !address || !bytes) return 0;
    *what=0;*address=0;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->timer[i].live && r->timer[i].armed) {
        uint32_t routine=0;
        for(unsigned d=0;d<NDIS_NT_OBJECTS;d++) if(r->dpc[d].live && r->dpc[d].address==r->timer[i].dpc) routine=r->dpc[d].callback;
        if(pending_range(r->timer[i].address,base,bytes) || pending_range(r->timer[i].dpc,base,bytes) || pending_range(routine,base,bytes)) {
            *what="armed timer";*address=r->timer[i].address;return 1;
        }
    }
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->dpc[i].live && (r->dpc[i].queued || r->dpc[i].running_token) &&
        (pending_range(r->dpc[i].address,base,bytes) || pending_range(r->dpc[i].callback,base,bytes))) {
        *what=r->dpc[i].queued?"queued DPC":"running DPC";*address=r->dpc[i].address;return 1;
    }
    for(unsigned i=0;i<NDIS_NT_DEFERRED;i++) if(r->deferred[i].kind!=NDIS_NT_DEFERRED_FREE && r->deferred[i].state &&
        pending_range(r->deferred[i].function,base,bytes)) {
        *what=r->deferred[i].kind==NDIS_NT_DEFERRED_WORK?"queued work item":
              r->deferred[i].kind==NDIS_NT_DEFERRED_CALL?"queued miniport callback":"callback notification";
        *address=r->deferred[i].function;return 2;
    }
    for(unsigned i=0;i<NDIS_NT_REGISTRATIONS;i++) if(r->registration[i].live && pending_range(r->registration[i].function,base,bytes)) {
        *what="callback registration";*address=r->registration[i].function;return 2;
    }
    return 0;
}
