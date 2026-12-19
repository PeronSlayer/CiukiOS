/* SPDX-License-Identifier: GPL-2.0-only */
#include "userhost.h"
#include <ciuki/kernel.h>
#include "nt_runtime.h"
#pragma weak ndis_flags_reach
#include "native.h"
static uint64_t budget(enum ndis_host_kind k)
{
    switch(k) {
    case NDIS_HOST_ISR:return 5000;
    case NDIS_HOST_DPC:return 50000;
    case NDIS_HOST_PASSIVE:return 500000;
    case NDIS_HOST_LIFECYCLE:return 10000000;
    case NDIS_HOST_INLINE:return 50000;
    }
    return 0;
}
static uint64_t deadline(uint64_t now,uint64_t us)
{ return now>UINT64_MAX-us?UINT64_MAX:now+us; }
bool ndis_user_host_available(void) {
#ifdef CIUKI_NDIS_HOST_MODEL
    return false;
#else
    return true;
#endif
}
bool ndis_host_live(const struct ndis_user_host *h)
{ return h && h->image && h->ops.owned && h->state==NDIS_HOST_LIVE && h->generation &&
    !h->image->quarantined && h->ops.owned(h->ops.context,h->generation); }
int ndis_host_init(struct ndis_user_host *h,struct ntimage *image,uint32_t generation,
                    const struct ndis_host_ops *ops,bool shared,bool masker,uint8_t dirql)
{
#ifndef CIUKI_NDIS_HOST_MODEL
    if(!ndis_user_host_available() || !h || !h->admitted || !h->native || &h->native->host!=h ||
       (h->native->nonpci?h->native->hardware!=&h->native->isa_hardware:
        h->native->hardware!=ndis_hardware_resources(image,&h->native->pci))) return 0;
#endif
    if(!h || h->state!=NDIS_HOST_NEW || !image || !image->loaded ||
       !image->platform.user_host || image->quarantined || !generation || !ops ||
       !ops->owned || !ops->mapping || !ops->map || !ops->mask || !ops->cause ||
       !ops->notify || !ops->fence || !ops->detach || !ops->retain || !ops->cancel ||
       !ops->record || dirql<=2 || (shared && !masker) || !ops->owned(ops->context,generation)) return 0;
    h->image=image; h->generation=generation; h->ops=*ops; h->dirql=dirql;
    h->virtual_if=true; h->state=NDIS_HOST_LIVE;
    return 1;
}
void ndis_host_stop(struct ndis_user_host *h,const char *why,uint32_t vector,uint32_t eip,uint64_t now)
{
    if(!h || h->state!=NDIS_HOST_LIVE) return;
    h->state=NDIS_HOST_FENCING; /* no admission, deliveries or user return */
    h->retired_generation=h->generation; h->generation=0;
    h->image->quarantined=true; h->port_count=0;
    h->fault_vector=vector;
    h->fault_offset=eip>=h->image->pe.base && eip-h->image->pe.base<h->image->pe.size ?
        eip-h->image->pe.base:UINT32_MAX;
    h->irq_masked=h->ops.mask(h->ops.context,true);
    h->idle_proved=h->ops.fence(h->ops.context);
    h->ops.detach(h->ops.context,h->retired_generation);
    /* Retain precedes revocation and ordinary reaping, even when the device
     * stop claims idle. The boot quarantine owner never points into user RAM. */
    h->ops.retain(h->ops.context);
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) if(h->mappings[i].live) {
        if(!h->ops.map(h->ops.context,&h->mappings[i],false)) h->mappings[i].live=false;
    }
    h->count=h->depth=0; h->irq_pending=false; h->irq_token=0;
    h->irql=0; h->synchronized=false;
    h->cancel_deadline=deadline(now,NDIS_HOST_TIMER_US);
    h->state=NDIS_HOST_QUARANTINED;
    h->ops.record(h->ops.context,why,vector,h->fault_offset);
    h->ops.cancel(h->ops.context); /* fence and retain are complete first */
}
void ndis_host_watchdog(struct ndis_user_host *h,uint64_t now)
{
    if(!h) return;
    if(h->state==NDIS_HOST_QUARANTINED) {
        /* Never destroy a suspended kernel continuation. A stalled native
         * operation retains its stack/backing and is diagnosed once. */
        if(h->syscall_active && now>=h->cancel_deadline && !h->cancellation_stalled) {
            h->cancellation_stalled=true;
            h->ops.record(h->ops.context,"native-cancellation-stalled",0,UINT32_MAX);
        }
        return;
    }
    if(h->state!=NDIS_HOST_LIVE) return;
    if(!ndis_host_live(h)) { ndis_host_stop(h,"ownership-revoked",0,0,now); return; }
    bool expired=h->irq_pending && now>=h->irq_deadline;
    for(unsigned i=0;i<h->depth;i++) expired|=now>=h->active[i].deadline;
    for(unsigned i=0;i<h->count;i++) expired|=now>=h->queue[(h->head+i)%NDIS_HOST_QUEUE].deadline;
    if(expired) ndis_host_stop(h,"callback-timeout",0,0,now);
}
int ndis_host_mapping(struct ndis_user_host *h,const struct ndis_host_map *m)
{
    if(!ndis_host_live(h) || !m || m->generation!=h->generation || !m->bytes ||
       (m->bytes&4095) || (m->va&4095) || (m->physical&4095) || m->va<0x10000 ||
       m->va>=0xc0000000 || m->bytes>0xc0000000-m->va ||
       m->bytes-1>UINT32_MAX-m->physical ||
       (m->kind!=NDIS_HOST_BAR && m->kind!=NDIS_HOST_DMA) ||
       (m->kind==NDIS_HOST_BAR && !m->uncached) ||
       (m->kind==NDIS_HOST_DMA && !m->ticket) || !h->ops.mapping(h->ops.context,m)) return 0;
    unsigned slot=NDIS_HOST_MAPS;
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) {
        const struct ndis_host_map *a=&h->mappings[i];
        if(!a->live) { if(slot==NDIS_HOST_MAPS) slot=i; continue; }
        if(m->va<a->va+a->bytes && a->va<m->va+m->bytes) return 0;
        /* Do not create conflicting cache aliases of the same physical page. */
        if((uint64_t)m->physical<(uint64_t)a->physical+a->bytes &&
           (uint64_t)a->physical<(uint64_t)m->physical+m->bytes && m->uncached!=a->uncached) return 0;
    }
    if(slot==NDIS_HOST_MAPS || h->ops.map(h->ops.context,m,true)) return 0;
    h->mappings[slot]=*m; h->mappings[slot].live=true; return 1;
}
void ndis_host_ports(const struct ndis_user_host *h,uint8_t bitmap[ARCH_IO_BYTES])
{
    bool live=ndis_host_live(h);
    (void)arch_io_bitmap(bitmap,live?h->ports:0,live?h->port_count:0);
}
int ndis_host_enqueue(struct ndis_user_host *h,enum ndis_host_kind kind,uint32_t address,
                       uint32_t argument,uint64_t now,uint32_t *token)
{
    if(!ndis_host_live(h) || !budget(kind) || !ntimage_executable(h->image,address) ||
       h->count==NDIS_HOST_QUEUE || h->next_token==UINT32_MAX) return 0;
    uint32_t id=++h->next_token;
    struct ndis_host_event *e=&h->queue[(h->head+h->count)%NDIS_HOST_QUEUE];
    *e=(struct ndis_host_event){id,address,argument,h->generation,kind,deadline(now,budget(kind))};
    h->count++; if(token) *token=id; h->ops.notify(h->ops.context); return 1;
}
int ndis_host_take(struct ndis_user_host *h,uint64_t now,struct ndis_host_event *event)
{
    ndis_host_watchdog(h,now);
    if(!ndis_host_live(h) || !event || !h->count || h->depth==NDIS_HOST_DEPTH || h->sti_shadow || h->init_retiring) return 0;
    unsigned pick=h->head;
    if(h->depth) {
        if((!h->virtual_if || h->synchronized || h->irql>=h->dirql) && !h->inline_token[h->depth-1]) return 0;
        /* A pending ISR preempts ordinary work; a parked wait admits DPCs,
         * a parked PASSIVE_LEVEL wait also admits PASSIVE work (a Windows
         * system worker thread runs while a driver thread waits), and an
         * inline call admits only its kernel-owned continuation token. */
        unsigned i=0;
        bool waiting=h->nt && h->nt->wait[h->depth-1].active;
        for(;i<h->count;i++) {
            enum ndis_host_kind k=h->queue[(h->head+i)%NDIS_HOST_QUEUE].kind;
            if((h->queue[(h->head+i)%NDIS_HOST_QUEUE].token==h->inline_token[h->depth-1] && k==NDIS_HOST_INLINE) ||
               (k==NDIS_HOST_ISR && h->virtual_if && !h->synchronized && h->irql<h->dirql) ||
               (waiting && k==NDIS_HOST_DPC && h->irql<2) || (waiting && k==NDIS_HOST_PASSIVE && !h->irql)) break;
        }
        if(i==h->count) return 0;
        pick=(h->head+i)%NDIS_HOST_QUEUE;
    } else if(h->virtual_if && !h->synchronized) {
        for(unsigned i=0;i<h->count;i++) if(h->queue[(h->head+i)%NDIS_HOST_QUEUE].kind==NDIS_HOST_ISR) {
            pick=(h->head+i)%NDIS_HOST_QUEUE;break;
        }
    }
    struct ndis_host_event e=h->queue[pick];
    if(!ntimage_executable(h->image,e.address)) {
        ndis_host_stop(h,"callback-retired",0,e.address,now);return 0;
    }
    struct ntimage *destination=h->image;
    if((ndis_flags_reach && !ndis_flags_reach(destination,e.address)) ||
       (!ndis_flags_reach && destination->platform.flag_table && destination->platform.flag_table->graph)) {
        ndis_host_stop(h,"callback-code-preparation",0,e.address,now);return 0;
    }
    if(e.kind==NDIS_HOST_ISR && (!h->virtual_if || h->synchronized)) return 0;
    /* Compact the bounded queue; ordinary order and ISR order are preserved. */
    while(pick!=h->head) {
        unsigned prev=(pick+NDIS_HOST_QUEUE-1)%NDIS_HOST_QUEUE;
        h->queue[pick]=h->queue[prev]; pick=prev;
    }
    h->head=(h->head+1)%NDIS_HOST_QUEUE; h->count--;
    if(h->depth && e.deadline>h->active[0].deadline) e.deadline=h->active[0].deadline;
    h->saved_irql[h->depth]=h->irql;
    h->active[h->depth++]=e;
    h->graph_return[h->depth-1]=0;
    h->irql=e.kind==NDIS_HOST_INLINE?h->irql:e.kind==NDIS_HOST_ISR?h->dirql:e.kind==NDIS_HOST_DPC?2:0;
    if(h->nt) {
        h->nt->callback_irql_depth[h->depth-1]=h->nt->irql_depth;
        ndis_nt_dpc_started(h->nt,e.token);
    }
    *event=e; return 1;
}
int ndis_host_complete(struct ndis_user_host *h,uint32_t generation,uint32_t token,uint64_t now)
{
    ndis_host_watchdog(h,now);
    if(!ndis_host_live(h) || generation!=h->generation || !h->depth ||
       h->active[h->depth-1].token!=token || (h->synchronized && h->active[h->depth-1].kind!=NDIS_HOST_INLINE)) return 0;
    if(h->nt) {
        if(h->nt->irql_depth!=h->nt->callback_irql_depth[h->depth-1]) return 0;
        for(unsigned i=0;i<NDIS_NT_OBJECTS;i++)
            if(h->nt->lock[i].held && h->nt->lock[i].holder==token) return 0;
    }
    h->depth--;
    h->irql=h->saved_irql[h->depth];
    return 1;
}
bool ndis_host_cancel_queued(struct ndis_user_host *h,uint32_t generation,uint32_t token)
{
    if(!ndis_host_live(h) || h->generation!=generation || !token) return false;
    for(unsigned i=0;i<h->count;i++) if(h->queue[(h->head+i)%NDIS_HOST_QUEUE].token==token) {
        for(unsigned j=i;j+1<h->count;j++)
            h->queue[(h->head+j)%NDIS_HOST_QUEUE]=h->queue[(h->head+j+1)%NDIS_HOST_QUEUE];
        h->count--;return true;
    }
    return false;
}
int ndis_host_deliver(struct ndis_user_host *h,struct trap_frame *tf,uint64_t now)
{
    if(!h || !tf || (tf->cs&3)!=3 || (tf->eflags&0x20000) ||
       h->dispatcher<0x10000 || h->dispatcher>=0xc0000000 ||
       !h->stack_bytes || h->depth>=NDIS_HOST_DEPTH) return 0;
    unsigned depth=h->depth;
    uint32_t top=h->dispatch_stack[depth];
    if(top<0x10000 || top>0xc0000000 || (top&15) || h->stack_bytes>top-0x10000) return 0;
    struct ndis_host_event e;
    if(!ndis_host_take(h,now,&e)) return 0;
    h->continuation[depth]=*tf; h->continuation_valid[depth]=true;
    tf->eip=h->dispatcher; tf->user_esp=top;
    tf->eax=e.address; tf->ebx=e.argument; tf->ecx=e.token; tf->edx=e.generation;
    tf->esi=(uint32_t)e.kind;
    if(h->native) {
        struct ndis_native *n=h->native;unsigned slot=0;
        while(slot<NDIS_RING_SLOTS && n->callback_token[slot]!=e.token) slot++;
        if(slot<NDIS_RING_SLOTS && n->register_callback[slot]) {
            /* A RET from the register callback reaches the same sealed
             * dispatcher continuation as CALL/stdcall. The private stack
             * holds its return, token and generation; no foreign pointer
             * or instruction supplies the completion identity. */
            const uint32_t stack[]={h->dispatcher_return,e.token,e.generation};
            if(!h->dispatcher_return || !h->nt || !h->nt->ops.write ||
               !h->nt->ops.write(h->nt->ops.context,top-sizeof(stack),stack,sizeof(stack))) {
                ndis_host_stop(h,"register-callback-stack",0,e.address,now);return 0;
            }
            const struct ndis_register_callback *r=&n->callback_registers[slot];
            tf->eip=e.address;tf->user_esp=top-sizeof(stack);
            tf->eax=r->eax;tf->ebx=r->ebx;tf->ecx=r->ecx;tf->edx=r->edx;
            tf->esi=r->esi;tf->edi=r->edi;tf->ebp=r->ebp;
        }
    }
    tf->eflags=(tf->eflags&~(0x3000u|0x20000u|0x4000u|0x100u|0x400u))|0x202u;
    return 1;
}
int ndis_host_return_event(struct ndis_user_host *h,struct trap_frame *tf,uint32_t generation,
                           uint32_t token,uint64_t now)
{
    if(!h || !tf || !h->depth || !h->continuation_valid[h->depth-1]) return 0;
    unsigned depth=h->depth-1;
    if(!ndis_host_complete(h,generation,token,now)) return 0;
    *tf=h->continuation[depth];h->continuation_valid[depth]=false;
    return 1;
}
int ndis_host_interrupt(struct ndis_user_host *h,uint64_t now)
{
    if(!ndis_host_live(h)) return 0;
    if(h->irq_pending) return 1; /* coalesce without extending the deadline */
    if(h->irq_sequence==UINT32_MAX || !h->ops.mask(h->ops.context,true)) {
        ndis_host_stop(h,"source-mask-failed",0,0,now); return 0;
    }
    h->irq_masked=true; h->irq_pending=true; h->irq_token=++h->irq_sequence;
    h->irq_deadline=deadline(now,budget(NDIS_HOST_ISR));
    h->ops.notify(h->ops.context); return 1;
}
int ndis_host_rearm(struct ndis_user_host *h,uint32_t generation,uint32_t token,uint64_t now)
{
    ndis_host_watchdog(h,now);
    if(!ndis_host_live(h) || generation!=h->generation || !h->irq_pending ||
       token!=h->irq_token || h->synchronized || !h->virtual_if) return 0;
    int cause=h->ops.cause(h->ops.context);
    if(cause<0) { ndis_host_stop(h,"pending-recheck-failed",0,0,now); return 0; }
    if(cause) { h->ops.notify(h->ops.context); return 1; } /* retain original deadline */
    if(!h->ops.mask(h->ops.context,false)) { ndis_host_stop(h,"source-rearm-failed",0,0,now); return 0; }
    h->irq_pending=false; h->irq_masked=false;
    /* Closing the unmask race is a native operation, not a user assertion. */
    cause=h->ops.cause(h->ops.context);
    if(cause<0) { ndis_host_stop(h,"pending-recheck-failed",0,0,now); return 0; }
    if(cause && !ndis_host_interrupt(h,now)) return 0;
    return 1;
}
int ndis_host_gp(struct ndis_user_host *h,struct trap_frame *tf,uint8_t opcode)
{
    if(!ndis_host_live(h) || !tf || tf->vector!=13 || tf->err ||
       (tf->cs&3)!=3 || (tf->eflags&0x20000) || tf->eip>=0xbfffffff) return 0;
    if(opcode!=0xfa && opcode!=0xfb && opcode!=0xf4) return 0;
    bool enable=opcode==0xfb && !h->virtual_if;
    ndis_host_retired(h,tf);
    if(opcode==0xfa) h->virtual_if=false;
    else if(opcode==0xfb) {
        h->virtual_if=true;
        if(enable) { h->sti_shadow=true;h->shadow_tf=!!(tf->eflags&0x100);tf->eflags|=0x100; }
    }
    tf->eip++; tf->eflags=(tf->eflags&~0x3000u)|0x202u;
    if(opcode==0xfb) h->ops.notify(h->ops.context);
    return opcode==0xf4?2:1; /* native caller yields; timer remains enabled */
}
void ndis_host_retired(struct ndis_user_host *h,struct trap_frame *tf)
{
    if(!h || !tf || !h->sti_shadow) return;
    h->sti_shadow=false;
    tf->eflags=(tf->eflags&~0x100u)|(h->shadow_tf?0x100u:0);
    h->ops.notify(h->ops.context);
}
int ndis_host_debug(struct ndis_user_host *h,struct trap_frame *tf)
{
    if(!ndis_host_live(h) || !tf || tf->vector!=1 || (tf->cs&3)!=3 || !h->sti_shadow) return 0;
    bool external=h->shadow_tf;
    ndis_host_retired(h,tf);
    return !external; /* Guest-requested debug remains an unsupported fault. */
}
uint32_t ndis_host_flags(const struct ndis_user_host *h,uint32_t physical)
{ return (physical&~(0x3200u|(h->sti_shadow&&!h->shadow_tf?0x100u:0)))|2u|(h->virtual_if?0x200u:0); }
int ndis_host_restore_flags(struct ndis_user_host *h,uint32_t saved)
{
    if(!ndis_host_live(h) || (saved&(0x3000u|0x4000u|0x20000u))) return 0;
    h->virtual_if=!!(saved&0x200u);
    if(h->virtual_if) h->ops.notify(h->ops.context);
    return 1;
}
