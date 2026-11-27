/* NT service mechanisms for the process-local shim; no foreign pointers are
 * dereferenced directly. Sources: docs/design/ndis-user-host.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "nt_runtime.h"
#include <ciuki/kernel.h>
#include <stddef.h>
#include "../../shared/unicode_upper.inc"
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
    *r=(struct ndis_nt_runtime){.host=h,.ops=*ops,.arena=arena,.bytes=bytes,.pin=*pin,.pin_offset=pin_offset};return 1;
}
void ndis_nt_stop(struct ndis_nt_runtime *r)
{
    if(!r || !r->host) return;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) {
        if(r->dpc[i].queued) (void)r->ops.cancel(r->ops.context,r->dpc[i].token);
        r->dpc[i].queued=false;r->dpc[i].running_token=0;r->timer[i].armed=false;r->lock[i].held=false;
    }
    for(unsigned i=0;i<NDIS_NT_DEFERRED;i++) {
        if(r->deferred[i].state==NDIS_NT_DEFERRED_QUEUED) (void)r->ops.cancel(r->ops.context,r->deferred[i].token);
        r->deferred[i]=(struct ndis_nt_deferred){0};
    }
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
uint32_t ndis_nt_pool(struct ndis_nt_runtime *r,uint32_t type,uint32_t bytes,uint32_t tag)
{
    if(!live(r)) return 0;
    if(type>1 || (type==1 && r->host->irql>1) || r->host->irql>2 || !bytes)
        { bad(r,"nt-pool-type-or-irql");return 0; }
    if(bytes>r->bytes || bytes>UINT32_MAX-7) return 0;
    bytes=(bytes+7)&~7u;unsigned slot=0;
    while(slot<NDIS_NT_ALLOCS && r->allocation[slot].live) slot++;
    if(slot==NDIS_NT_ALLOCS) return 0;
    uint32_t alignment=bytes>=4096?4096:8;
    for(uint32_t offset=0;offset<=r->bytes-bytes;) {
        offset=(offset+alignment-1)&~(alignment-1);
        if(offset>r->bytes-bytes) break;
        /* NT small pool allocations cannot cross a page. */
        if(bytes<4096 && (offset&4095)+bytes>4096) { offset=(offset+4095)&~4095u;continue; }
        uint32_t next=offset;bool conflict=false;
        for(unsigned i=0;i<NDIS_NT_ALLOCS;i++) if(r->allocation[i].live &&
            r->arena+offset<r->allocation[i].address+r->allocation[i].bytes &&
            r->allocation[i].address<r->arena+offset+bytes) {
            uint32_t end=r->allocation[i].address-r->arena+r->allocation[i].bytes;
            if(end>next) next=end;conflict=true;
        }
        if(conflict) { offset=next;continue; }
        r->allocation[slot].address=r->arena+offset;r->allocation[slot].bytes=bytes;
        r->allocation[slot].tag=tag;r->allocation[slot].paged=type==1;r->allocation[slot].live=true;
        r->allocation[slot].host=false;
        return r->arena+offset;
    }
    return 0;
}
static int allocation(struct ndis_nt_runtime *r,uint32_t address)
{ for(unsigned i=0;i<NDIS_NT_ALLOCS;i++) if(r->allocation[i].live && r->allocation[i].address==address) return (int)i;return -1; }
int ndis_nt_free(struct ndis_nt_runtime *r,uint32_t address)
{
    if(!live(r)) return 0;
    int i=allocation(r,address);
    if(i<0 || r->allocation[i].host || r->host->irql>2 || (r->allocation[i].paged && r->host->irql>1)) return bad(r,"nt-pool-free");
    for(unsigned j=0;j<NDIS_NT_OBJECTS;j++) if(r->mdl[j].live &&
        (r->mdl[j].address==address || extent(r->mdl[j].buffer,r->mdl[j].bytes,address,r->allocation[i].bytes)))
        return bad(r,"nt-pool-mdl-still-owned");
    r->allocation[i].live=false;return 1;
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
    if(!live(r) || !extent(buffer,bytes,r->arena,r->bytes) || bytes>UINT32_MAX-(buffer&4095)-4095) return 0;
    bool owned=false;
    for(unsigned i=0;i<NDIS_NT_ALLOCS;i++) if(r->allocation[i].live &&
        extent(buffer,bytes,r->allocation[i].address,r->allocation[i].bytes)) owned=true;
    if(!owned) return 0;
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
        uint32_t pfn=r->pin.first_pfn+r->pin_offset/4096+((buffer-r->arena)/4096)+i;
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
    for(unsigned i=0;i<r->map_registers;i++) if(r->dma[i].active && r->dma[i].mdl==address)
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
int ndis_nt_dma_reserve(struct ndis_nt_runtime *r,unsigned count,uint32_t maximum_buffer)
{
    if(!live(r) || r->host->irql || !count || count>NDIS_NT_MAP_REGISTERS || r->map_registers ||
       !maximum_buffer || maximum_buffer>NDIS_NT_DMA_RESERVATION) return 0;
    /* NDIS's 64-register ceiling counts worst-case physical pages, not
     * just base send-buffer indices. An unaligned 1514-byte buffer needs 2. */
    uint32_t per_base=(maximum_buffer+8190u)/4096;
    if(count>NDIS_NT_MAP_REGISTERS/per_base) return 0;
    r->map_registers=count;r->map_maximum_buffer=maximum_buffer;return 1;
}
int ndis_nt_dma_start(struct ndis_nt_runtime *r,unsigned index,uint32_t mdl,enum mm_direction direction,
                       uint32_t mask,uint32_t alignment,uint32_t boundary,uint32_t max_segment,
                       struct ndis_nt_segment *segments,unsigned *count)
{
    if(!live(r) || !mm_pin || !mm_unpin || index>=r->map_registers || r->dma[index].active ||
       direction==MM_PIN_CPU || (unsigned)direction>MM_PIN_BIDIRECTIONAL || !segments || !count ||
       !*count || *count>NDIS_NT_MAP_REGISTERS || !alignment || (alignment&(alignment-1)) ||
       (boundary && (boundary&(boundary-1))) || (mask!=UINT32_MAX && (mask&(mask+1))) || !max_segment || r->host->irql>2) return 0;
    unsigned m=0;while(m<NDIS_NT_OBJECTS && (!r->mdl[m].live || r->mdl[m].address!=mdl)) m++;
    if(m==NDIS_NT_OBJECTS) return 0;
    for(unsigned i=0;i<r->map_registers;i++) if(r->dma[i].active && r->dma[i].mdl==mdl) return 0;
    uint64_t first=(uint64_t)r->pin.first_pfn*4096+r->pin_offset+r->mdl[m].buffer-r->arena;
    struct ndis_nt_mdl32 descriptor;
    if(!read_mem(r,mdl,&descriptor,sizeof(descriptor)) || descriptor.mapped!=r->mdl[m].buffer ||
       descriptor.offset!=(r->mdl[m].buffer&4095) || descriptor.start!=(r->mdl[m].buffer&~4095u) ||
       !descriptor.bytes || descriptor.bytes>r->mdl[m].bytes) return 0;
    uint32_t bytes=descriptor.bytes;
    if(bytes>r->map_maximum_buffer) return 0;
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
    if(!live(r) || !mm_unpin || generation!=r->host->generation || index>=r->map_registers ||
       !r->dma[index].active || ticket!=r->dma[index].pin.ticket || !mm_pin_valid(&r->dma[index].pin,generation)) return 0;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if(mm_unpin(&r->dma[index].pin,generation)) return 0;
    r->dma[index].active=false;r->dma_bytes-=r->dma[index].bytes;return 1;
}
int ndis_nt_dma_release(struct ndis_nt_runtime *r)
{
    if(!live(r) || r->host->irql) return 0;
    for(unsigned i=0;i<r->map_registers;i++) if(r->dma[i].active) return 0;
    r->map_registers=0;return 1;
}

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
{ int i=r?allocation(r,at):-1;if(i>=0 && r->allocation[i].host) r->allocation[i].live=false; }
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
static void callback_release(struct ndis_nt_runtime *r,unsigned i)
{
    if(r->callback[i].references || r->callback[i].permanent) return;
    identity_release(r,r->callback[i].address);r->callback[i]=(struct ndis_nt_callback){0};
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
        if(!create && !system) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
        unsigned slot=0;while(slot<NDIS_NT_CALLBACKS && r->callback[slot].live) slot++;
        uint32_t at=slot<NDIS_NT_CALLBACKS?identity(r,NT_TAG_OBJECT):0;
        if(!at) return live(r)?NT_STATUS_INSUFFICIENT_RESOURCES:NDIS_NT_CANCELLED;
        struct ndis_nt_callback *c=&r->callback[slot];
        *c=(struct ndis_nt_callback){.address=at,.system=system,.live=true,
            /* System objects are permanent and accept every registration. */
            .multiple=system?true:multiple,.permanent=system || (oa[3]&NT_OBJ_PERMANENT)};
        if(system) c->units=(uint8_t)ascii_units(system_callbacks[system-1].name,c->name);
        else { memcpy(c->name,text,units*2);c->units=(uint8_t)units; }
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
    if(slot==NDIS_NT_REGISTRATIONS || r->callback[c].references==UINT32_MAX || r->registration_sequence==UINT32_MAX) return 0;
    uint32_t at=identity(r,NT_TAG_REGISTRATION);
    if(!at) return 0;
    r->registration[slot]=(struct ndis_nt_registration){at,object,function,context,++r->registration_sequence,true};
    r->callback[c].references++;return at;
}
int ndis_nt_callback_unregister(struct ndis_nt_runtime *r,uint32_t address)
{
    int i=live(r)?registration_index(r,address):-1;
    if(i<0 || r->host->irql>2) return bad(r,"nt-callback-unregister");
    /* ExUnregisterCallback waits for a routine in progress. A routine still
     * running in this single host thread could never finish: a self-wait. */
    for(unsigned d=0;d<NDIS_HOST_DEPTH;d++) if(r->wait[d].active && r->wait[d].notify &&
        r->wait[d].notify_object==r->registration[i].object && r->wait[d].notify_sequence==r->registration[i].sequence)
        return bad(r,"nt-callback-unregister-busy");
    for(unsigned j=0;j<NDIS_NT_DEFERRED;j++) {
        struct ndis_nt_deferred *e=&r->deferred[j];
        if(e->kind!=NDIS_NT_DEFERRED_NOTIFY || e->registration!=address) continue;
        if(e->state==NDIS_NT_DEFERRED_RUNNING) return bad(r,"nt-callback-unregister-busy");
        if(e->state==NDIS_NT_DEFERRED_QUEUED && !r->ops.cancel(r->ops.context,e->token)) return bad(r,"nt-callback-cancel");
        *e=(struct ndis_nt_deferred){0};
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
static int notify_call(struct ndis_nt_runtime *r,unsigned d,int i)
{
    uint32_t args[3]={r->registration[i].context,r->wait[d].notify_arguments[0],r->wait[d].notify_arguments[1]},token=0;
    if(!r->ops.call || !r->ops.call(r->ops.context,NDIS_HOST_INLINE,r->registration[i].function,3,args,&token) || !token)
        return bad(r,"nt-callback-notify-queue");
    r->wait[d].notify_sequence=r->registration[i].sequence;r->wait[d].notify_call=token;
    r->host->inline_token[d]=token;return 1;
}
uint32_t ndis_nt_callback_notify(struct ndis_nt_runtime *r,uint32_t object,uint32_t argument1,uint32_t argument2)
{
    if(!live(r)) return NDIS_NT_CANCELLED;
    if(callback_index(r,object)<0 || r->host->irql>2 || !r->host->depth || !r->ops.call || !r->ops.result) {
        bad(r,"nt-callback-notify");return NDIS_NT_INVALID;
    }
    int first=next_registration(r,object,0);
    if(first<0) return NDIS_NT_SUCCESS;
    unsigned d=r->host->depth-1;
    if(r->wait[d].active || r->host->inline_token[d]) { bad(r,"nt-callback-notify-reentry");return NDIS_NT_INVALID; }
    memset(&r->wait[d],0,sizeof(r->wait[d]));
    r->wait[d].notify=true;r->wait[d].notify_object=object;
    r->wait[d].notify_arguments[0]=argument1;r->wait[d].notify_arguments[1]=argument2;
    r->wait[d].token=r->host->active[d].token;r->wait[d].generation=r->host->generation;
    if(!notify_call(r,d,first)) return NDIS_NT_INVALID;
    r->wait[d].active=true;return NDIS_NT_PENDING;
}
static int notify_resume(struct ndis_nt_runtime *r,unsigned d,struct trap_frame *tf)
{
    uint32_t value;
    if(!r->ops.result || !r->ops.result(r->ops.context,r->wait[d].notify_call,&value)) return -1;
    r->host->inline_token[d]=0;
    if(r->wait[d].generation!=r->host->generation || r->wait[d].token!=r->host->active[d].token) {
        bad(r,"nt-wait-generation");return -1;
    }
    int next=next_registration(r,r->wait[d].notify_object,r->wait[d].notify_sequence);
    if(next>=0) { (void)notify_call(r,d,next);return -1; }
    *tf=r->wait[d].frame;tf->eax=0;tf->edx=0; /* VOID */
    r->wait[d].active=r->wait[d].notify=false;return 1;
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
        if(!r->ops.call(r->ops.context,NDIS_HOST_PASSIVE,e->function,e->argc,e->arguments,&token) || !token) return;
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
        r->deferred[i]=(struct ndis_nt_deferred){0};
        if(live(r)) deferred_pump(r);
        return true;
    }
    return false;
}
