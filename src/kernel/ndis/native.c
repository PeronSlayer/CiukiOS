/* Registry, task, packet and quarantine wiring. Never calls foreign code.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "native.h"
#include "fence.h"
#include "execution.h"
#include "nt_runtime.h"
#include "netif.h"
#include "package.h"
#include <ciuki/sha256.h>
#include <stddef.h>
#include <ciuki/clock.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/power_source.h>
#include <ciuki/power.h>
#include <ciuki/power_system.h>
#include <ciuki/mm.h>
#include <ciuki/kpages.h>
#include <ciuki/abi.h>
static struct ndis_native *adapters[NDIS_HOST_MAX];
extern bool ndis_installed_replaceable(const struct pci_func *) __attribute__((weak));
bool ndis_package_busy(const struct pci_func *p)
{
    if(!p) return false;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        const struct ndis_native *n=adapters[i];
        if(n && n->pci.bus==p->bus && n->pci.dev==p->dev && n->pci.fn==p->fn)
            return !ndis_installed_replaceable || !ndis_installed_replaceable(p);
    }
    return false;
}
/* The initial NT pool (Windows' initial nonpaged pool); it grows per
 * allocation through nt_grow (Windows' expansion nonpaged pool). */
#define NT_POOL_BYTES 65536u
static int nt_start(struct ndis_native *);
uint32_t ndis_net_resident_pages(void)
{
    struct mm_ledger ledger;ledger_snapshot(&ledger);uint32_t used=0;
    for(unsigned z=0;z<3;z++) used+=ledger.zone[z].resident[MM_NET];
    return used;
}
static bool net_budget(uint32_t pages)
{ uint32_t used=ndis_net_resident_pages();return used<=NDIS_NET_BUDGET_PAGES && pages<=NDIS_NET_BUDGET_PAGES-used; }
/* Expansion pool run: zeroed, physically contiguous, pinned, charged to
 * MM_NET within the F6 promise, borrowed writable into the host. */
static int nt_grow(void *ctx,uint32_t va,uint32_t pages,uint32_t *physical,struct mm_pin *pin)
{
    struct ndis_native *n=ctx;
    if(!n->task || !pages || !mm_pin || !mm_unpin || !net_budget(pages)) return -ENOMEM;
    uint32_t p=pmm_alloc_contig(pages);
    if(!p) return -ENOMEM;
    mm_claim(p,pages,MM_NET);
    *pin=(struct mm_pin){.first_pfn=p/4096,.pages=pages,.generation=n->memory.generation,
        .address_mask=UINT32_MAX,.alignment=4096,.direction=MM_PIN_CPU};
    if(mm_pin(pin)) { for(uint32_t at=0;at<pages*4096;at+=4096) mm_free(p+at,MM_NET);return -ENOMEM; }
    memset(P2V(p),0,pages*4096);
    for(uint32_t at=0;at<pages*4096;at+=4096) if(as_map_borrowed(&n->task->as,va+at,p+at,PTE_U|PTE_W)) {
        while(at) { at-=4096;(void)as_revoke_borrowed(&n->task->as,va+at,p+at); }
        if(mm_unpin(pin,n->memory.generation)) return -EBUSY; /* uncertain: never freed */
        for(uint32_t f=0;f<pages*4096;f+=4096) mm_free(p+f,MM_NET);
        return -ENOMEM;
    }
    *physical=p;return 0;
}
static int nt_shrink(void *ctx,uint32_t va,uint32_t pages,uint32_t physical,struct mm_pin *pin)
{
    struct ndis_native *n=ctx;
    for(uint32_t at=0;at<pages*4096;at+=4096)
        if(n->task && as_revoke_borrowed(&n->task->as,va+at,physical+at)) return -EBUSY;
    if(!mm_unpin || mm_unpin(pin,n->memory.generation)) return -EBUSY;
    for(uint32_t at=0;at<pages*4096;at+=4096) mm_free(physical+at,MM_NET);
    return 0;
}
static void *nt_store(void *ctx,void *old,uint32_t old_bytes,uint32_t bytes)
{
    (void)ctx;
    if(!bytes) { kpages_free_owner(old,old_bytes,MM_NET);return NULL; }
    return net_budget((bytes+4095)/4096)?kpages_alloc_owner(bytes,MM_NET):NULL;
}
static bool owned(void *ctx,uint32_t generation)
{
    struct ndis_native *n=ctx;
    bool valid=generation==n->memory.generation && !n->retained &&
        registry_valid(n->irq_claim,n->irq_generation) &&
        ndis_hardware_resources(n->host.image,&n->pci)==n->hardware;
    const struct resource *irq=registry_get((unsigned)n->irq_claim);
    valid=valid && irq && irq->state==RS_ACTIVE && irq->owner==n->owner;
    for(unsigned i=0;valid && i<n->host.port_count;i++) {
        const struct resource *port=registry_get((unsigned)n->port_claim[i]);
        valid=registry_valid(n->port_claim[i],n->port_generation[i]) && port && port->state==RS_ACTIVE && port->owner==n->owner;
    }
    for(unsigned i=0;valid && i<NDIS_HOST_MAPS;i++) if(n->memory.grant[i].admitted)
        valid=ndis_user_mapping_owned(&n->memory,&n->memory.grant[i].view);
    if(valid && n->memory.physical) valid=ndis_user_image_owned(&n->memory);
    if(valid && n->runtime_pin.ticket) valid=mm_pin_valid && mm_pin_valid(&n->runtime_pin,generation);
    return valid;
}
static bool mapping(void *ctx,const struct ndis_host_map *m)
{ return ndis_user_mapping_owned(&((struct ndis_native *)ctx)->memory,m); }
static int map(void *ctx,const struct ndis_host_map *m,bool install)
{ return ndis_user_mapping_apply(&((struct ndis_native *)ctx)->memory,m,install); }
static bool mask(void *ctx,bool on)
{ struct ndis_native *n=ctx;return n->hardware->mask(n,on); }
static int cause(void *ctx)
{ struct ndis_native *n=ctx;return n->hardware->cause(n); }
static void wake_host(void *ctx)
{ struct ndis_native *n=ctx;if(n->task && n->task->ndis_user_host==&n->host &&
    n->host.state==NDIS_HOST_LIVE) task_start(n->task); }
static void wake_worker(void *ctx)
{ struct ndis_native *n=ctx;if(n->wake_worker) n->wake_worker(n->worker_context); }
static void notify(void *ctx) { wake_host(ctx);wake_worker(ctx); }
static void complete_tx(void *ctx,uint32_t token,int status)
{ struct ndis_native *n=ctx;ndis_netif_tx_done(n,token,status);if(n->complete_tx) n->complete_tx(n->worker_context,token,status); }
static bool fence(void *ctx)
{
    struct ndis_native *n=ctx;uint16_t before=0,after=0;
    /* An optional native engine stop must precede decode removal. Its return
     * cannot suppress the independent command fence or backing retention. */
    bool idle=n->hardware->stop(n);
    bool disabled=ndis_pci_disable(&n->pci,&before,&after);
    return disabled && idle;
}
static bool interrupt(unsigned irq,const char *owner);
static void detach(void *ctx,uint32_t old)
{
    (void)old;struct ndis_native *n=ctx;
    if(n->irq_attached) {
        if(!irq_chain_remove(n->pci.irq_line,interrupt,n->owner)) n->irq_attached=false;
        else n->detach_pending=true; /* registry drops quarantined members, worker retries */
    }
    (void)registry_quarantine(n->irq_claim,n->irq_generation);
    for(unsigned i=0;i<n->port_count;i++)
        (void)registry_quarantine(n->port_claim[i],n->port_generation[i]);
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) if(n->memory.grant[i].admitted &&
        n->memory.grant[i].view.kind==NDIS_HOST_BAR)
        (void)registry_quarantine(n->memory.grant[i].claim,n->memory.grant[i].claim_generation);
}
static void retain(void *ctx)
{
    struct ndis_native *n=ctx;n->retained=n->memory.retained=true;
    ndis_nt_services_stop(&n->services);
    if(n->host.nt) ndis_nt_stop(n->host.nt);
    ndis_channel_stop(&n->channel,-1); /* accepted TX tokens complete once */
}
static void cancel(void *ctx)
{
    struct ndis_native *n=ctx;
    if(n->task && n->task->ndis_user_host!=&n->host) {
        /* A failed pre-attach bind must never start its raw user payload. */
        if(task_alive(n->task)) task_kill(n->task,-1);
        return;
    }
    if(n->task==g_current) g_need_resched=true;
    else if(n->task && task_alive(n->task)) task_start(n->task); /* return hook kills after fence */
}
static void record(void *ctx,const char *why,uint32_t vector,uint32_t offset)
{
    struct ndis_native *n=ctx;
    klog("[ndis] fault driver=%s vector=%u eip=+%x reason=%s",n->host.image->file,vector,offset,why);
}
static bool interrupt(unsigned irq,const char *owner)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct ndis_native *n=adapters[i];
        if(!n || n->owner!=owner || n->pci.irq_line!=irq || !ndis_host_live(&n->host)) continue;
        if(n->miniport.power_phase==4) return false;
        if(!ndis_host_interrupt(&n->host,ndis_execution_now())) return false;
        if(n->irq_delivery!=n->host.irq_token) n->dpc_phase=false;
        n->irq_accounted=false;
        n->irq_delivery=n->host.irq_token;
        if(!irq_chain_pending(irq,n->irq_claim,n->irq_generation,n->irq_delivery)) {
            ndis_host_stop(&n->host,"irq-pending-rejected",0,0,ndis_execution_now());return false;
        }
        wake_worker(n);return false; /* asynchronous != not-mine */
    }
    return false;
}
int ndis_native_bind(struct ndis_native *n,struct task *task,struct ntimage *image,unsigned index,
                      int claim,gen_t claim_gen,const char *owner,uint32_t generation,
                      uint32_t dispatcher,uint32_t stack_top,uint32_t stack_bytes,
                      struct ndis_channel_shared *shared,bool sharing)
{
    const struct pci_func *p=pci_get(index);
    const struct ndis_hardware *q=ndis_hardware_resources(image,p);
    if(!n || !task || !q || !owner || !generation || !shared || !n->wake_worker || !n->complete_tx ||
       !ndis_package_admit(image->file,image->hash,p,0) ||
       !q->shared_mask || !p->irq_pin || !pci_irq_routed(p) ||
       !registry_valid(claim,claim_gen) || stack_bytes<4096 || (stack_bytes&4095) ||
       stack_top<stack_bytes*NDIS_HOST_DEPTH || stack_top>=0xc0000000u) return 0;
    const struct resource *r=registry_get((unsigned)claim);
    if(!r || r->type!=RES_IRQ || r->state!=RS_ACTIVE || r->generation!=claim_gen ||
       r->start!=p->irq_line || r->end!=p->irq_line+1u || r->owner!=owner) return 0;
    unsigned slot=0;while(slot<NDIS_HOST_MAX && adapters[slot]) slot++;
    if(slot==NDIS_HOST_MAX || n->host.state!=NDIS_HOST_NEW || n->memory.generation!=generation) return 0;
    n->pci=*p;n->task=task;n->hardware=q;n->owner=owner;n->irq_claim=claim;n->irq_generation=claim_gen;
    if(n->host.port_count>6) return 0;
    n->port_count=n->host.port_count;
    for(unsigned i=0;i<n->host.port_count;i++) {
        if(n->host.ports[i].first>=n->host.ports[i].end || n->host.ports[i].end>65536) return 0;
        for(unsigned j=0;j<i;j++) if(n->host.ports[j].first<n->host.ports[i].end &&
            n->host.ports[i].first<n->host.ports[j].end) return 0;
        const struct resource *port=registry_get((unsigned)n->port_claim[i]);bool found=false;
        for(unsigned bar=0;bar<6;bar++) if((p->bar[bar]&1) && q->bar_bytes[bar] &&
            n->host.ports[i].first==(p->bar[bar]&~3u) &&
            n->host.ports[i].end-n->host.ports[i].first==q->bar_bytes[bar]) found=true;
        if(!found || !port || port->type!=RES_PORT || port->state!=RS_ACTIVE || port->owner!=owner ||
           port->generation!=n->port_generation[i] || port->start!=n->host.ports[i].first ||
           port->end!=n->host.ports[i].end || !registry_valid(n->port_claim[i],n->port_generation[i])) return 0;
    }
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) if(n->memory.grant[i].admitted && n->memory.grant[i].view.kind==NDIS_HOST_BAR) {
        const struct ndis_user_grant *grant=&n->memory.grant[i];bool found=false;
        for(unsigned bar=0;bar<6;bar++) if(!(p->bar[bar]&1) && q->bar_bytes[bar] &&
            grant->view.physical==(p->bar[bar]&~15u) && grant->view.bytes==q->bar_bytes[bar]) found=true;
        const struct resource *res=registry_get((unsigned)grant->claim);
        if(!found || !res || res->owner!=owner || !ndis_user_mapping_owned(&n->memory,&grant->view)) return 0;
    }
    n->host.image=image;n->host.admitted=true;n->host.native=n;
    if(n->shared_address<0x10000 || n->shared_address>=0xc0000000 ||
       sizeof(*shared)>0xc0000000-n->shared_address || ((uintptr_t)shared&4095) ||
       (n->shared_address&4095)) return 0;
    for(uint32_t at=0;at<sizeof(*shared);at+=4096) {
        uint32_t pte=0,phys=as_lookup(&task->as,n->shared_address+at,&pte);
        if(phys!=V2P(shared)+at || !(pte&PTE_W) || !ledger_page_pinned(phys/4096)) return 0;
    }
    struct ndis_host_ops ops={n,owned,mapping,map,mask,cause,notify,fence,detach,retain,cancel,record};
    if(!ndis_host_init(&n->host,image,generation,&ops,sharing,q->shared_mask,5)) return 0;
    adapters[slot]=n; /* boot owner before any fallible device/map operation */
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) if(n->memory.grant[i].admitted &&
        !ndis_host_mapping(&n->host,&n->memory.grant[i].view)) {
        ndis_host_stop(&n->host,"native-grant-install-failed",0,0,ndis_execution_now());return 0;
    }
    n->host.dispatcher=dispatcher;n->host.stack_bytes=stack_bytes;n->host.native=n;
    for(unsigned i=0;i<NDIS_HOST_DEPTH;i++) n->host.dispatch_stack[i]=stack_top-i*stack_bytes;
    n->host.channel=&n->channel;
    if(n->runtime_physical && !nt_start(n)) {
        ndis_host_stop(&n->host,"nt-service-init-failed",0,0,ndis_execution_now());return 0;
    }
    if(!ndis_channel_init(&n->channel,shared,generation,n,wake_host,wake_worker,complete_tx) ||
       (n->host.nt && !ndis_native_miniport_init(n)) ||
       !mask(n,true) || !ndis_user_attach(task,&n->host)) {
        ndis_host_stop(&n->host,"native-bind-failed",0,0,ndis_execution_now());return 0;
    }
    if((n->isr || n->dpc) && !ndis_native_irq_bind(n,n->isr,n->dpc)) return 0;
    ndis_native_tick(n);
    return 1; /* DriverEntry can precede MiniportISR registration. */
}
int ndis_native_irq_bind(struct ndis_native *n,uint32_t isr,uint32_t dpc)
{
    if(!n || !ndis_host_live(&n->host) || !n->hardware->shared_mask || n->irq_attached || !ntimage_executable(n->host.image,isr) ||
       (!n->service_isr && !ntimage_executable(n->host.image,dpc))) return 0;
    n->isr=isr;n->dpc=dpc;
    if(irq_chain_add(n->pci.irq_line,interrupt,n->owner)) {
        ndis_host_stop(&n->host,"irq-registration-failed",0,0,ndis_execution_now());return 0;
    }
    n->irq_attached=true;
    if(!n->hardware->mask(n,false)) {
        ndis_host_stop(&n->host,"irq-initial-rearm-failed",0,0,ndis_execution_now());return 0;
    }
    int pending=n->hardware->cause(n);
    if(pending<0) { ndis_host_stop(&n->host,"irq-initial-cause-failed",0,0,ndis_execution_now());return 0; }
    if(pending) {
        if(n->miniport.power_phase==4) return false;
        if(!ndis_host_interrupt(&n->host,ndis_execution_now())) return 0;
        n->irq_delivery=n->host.irq_token;n->irq_accounted=true;wake_worker(n);
    }
    return 1;
}
int ndis_native_take_result(struct ndis_native *n,uint32_t generation,uint32_t token,uint32_t *result)
{
    if(!n || !result || !ndis_host_live(&n->host) || generation!=n->host.generation || !token) return 0;
    uint32_t flags=irq_save();
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(n->result_token[i]==token) {
        *result=n->result[i];n->result_token[i]=0;irq_restore(flags);return 1;
    }
    irq_restore(flags);return 0;
}
int ndis_native_irq_unbind(struct ndis_native *n)
{
    if(!n || !ndis_host_live(&n->host) || !n->irq_attached || n->isr_callback || n->dpc_callback || n->host.irq_pending ||
       !n->hardware->mask(n,true) || irq_chain_remove(n->pci.irq_line,interrupt,n->owner)) return 0;
    n->irq_attached=false;n->isr=n->dpc=0;n->service_isr=false;n->service_object=0;return 1;
}
int ndis_native_enqueue(struct ndis_native *n,enum ndis_host_kind kind,uint32_t address,
                         unsigned argc,const uint32_t *args,uint64_t now,uint32_t *token)
{
    if(!n || !ndis_host_live(&n->host) || argc>6 || (argc && !args)) return 0;
    uint32_t flags=irq_save();unsigned slot=0;
    while(slot<NDIS_RING_SLOTS && (n->callback_token[slot] || n->result_token[slot])) slot++;
    if(slot==NDIS_RING_SLOTS) { irq_restore(flags);return 0; }
    uint32_t *vector=n->channel.shared->callback[slot];vector[0]=argc;
    for(unsigned i=0;i<argc;i++) vector[i+1]=args[i];
    uint32_t id=0;
    int ok=ndis_host_enqueue(&n->host,kind,address,n->shared_address+
        offsetof(struct ndis_channel_shared,callback)+slot*7*4,now,&id);
    if(ok) { n->callback_token[slot]=id;if(token) *token=id; }
    irq_restore(flags);return ok;
}
void ndis_native_poll(struct ndis_native *n)
{
    if(!n) return;
    if(n->host.nt && n->miniport.power_phase != 4) ndis_nt_poll(n->host.nt);
    if(n->ndis.miniport) ndis_mp_poll(&n->miniport);
    if(n->miniport.power_phase==4) return;
    if(n->detach_pending) {
        int rc=irq_chain_remove(n->pci.irq_line,interrupt,n->owner);
        if(!rc) n->detach_pending=n->irq_attached=false;
    }
    if(!ndis_host_live(&n->host) || !n->host.irq_pending || n->isr_callback || n->dpc_callback) return;
    uint32_t flags=irq_save();
    if(n->irq_delivery!=n->host.irq_token) {
        n->irq_delivery=n->host.irq_token;n->irq_accounted=true;n->dpc_phase=false;
    }
    n->channel.shared->irq_result[0]=n->channel.shared->irq_result[1]=0;
    uint32_t args[3]={n->shared_address+offsetof(struct ndis_channel_shared,irq_result),
        n->shared_address+offsetof(struct ndis_channel_shared,irq_result)+4,n->adapter_context};
    /* Round 23: a KSERVICE_ROUTINE takes (Interrupt, ServiceContext). */
    if(n->service_isr) { args[0]=n->service_object;args[1]=n->adapter_context; }
    if(!ndis_native_enqueue(n,NDIS_HOST_ISR,n->isr,n->service_isr?2:3,args,ndis_execution_now(),&n->isr_callback))
        ndis_host_stop(&n->host,"isr-queue-full",0,0,ndis_execution_now());
    irq_restore(flags);
}
int ndis_native_isr_result(struct ndis_native *n,uint32_t generation,uint32_t delivery,
                            bool recognized,bool queue_dpc,uint64_t now)
{
    if(!n || !ndis_host_live(&n->host) || generation!=n->host.generation ||
       delivery!=n->irq_delivery || !n->host.irq_pending || !n->isr_callback) return 0;
    if(!n->irq_accounted && !irq_chain_resolve_pending(n->pci.irq_line,n->irq_claim,n->irq_generation,delivery,recognized)) return 0;
    n->irq_accounted=true;
    n->isr_callback=0;
    if(queue_dpc && !recognized) return 0;
    if(queue_dpc) {
        uint32_t args[1]={n->adapter_context};
        /* The 5 ms ISR phase has completed; the separate DPC phase owns its
         * 50 ms budget. The outer callback's deadline is unchanged. */
        if(!n->dpc_phase) {
            n->dpc_phase=true;n->host.irq_deadline=now>UINT64_MAX-50000?UINT64_MAX:now+50000;
        }
        return ndis_native_enqueue(n,NDIS_HOST_DPC,n->dpc,1,args,now,&n->dpc_callback);
    }
    return ndis_host_rearm(&n->host,generation,delivery,now);
}
void ndis_native_callback_result(struct ndis_native *n,const struct ndis_host_event *e,uint32_t result)
{
    (void)result;
    if(!n || !e || !ndis_host_live(&n->host)) return;
    unsigned slot=0;while(slot<NDIS_RING_SLOTS && n->callback_token[slot]!=e->token) slot++;
    if(slot==NDIS_RING_SLOTS) { ndis_host_stop(&n->host,"unknown-native-callback",0,e->address,ndis_execution_now());return; }
    n->callback_token[slot]=0;
    /* Void NT DPC, work item or callback notification: no result slot. */
    if(n->host.nt && ndis_nt_void_done(n->host.nt,e->token)) return;
    if(e->token==n->isr_callback) {
        uint32_t recognized=__atomic_load_n(&n->channel.shared->irq_result[0],__ATOMIC_ACQUIRE);
        uint32_t queue=__atomic_load_n(&n->channel.shared->irq_result[1],__ATOMIC_ACQUIRE);
        /* Round 23: a KSERVICE_ROUTINE returns its BOOLEAN in AL. */
        if(n->service_isr) { recognized=(result&0xffu)!=0;queue=0; }
        if(recognized>1 || queue>1 || !ndis_native_isr_result(n,e->generation,n->irq_delivery,
              recognized!=0,queue!=0,ndis_execution_now()))
            ndis_host_stop(&n->host,"invalid-isr-result",0,e->address,ndis_execution_now());
    } else if(e->token==n->dpc_callback) {
        n->dpc_callback=0;
        if(!ndis_host_rearm(&n->host,e->generation,n->irq_delivery,ndis_execution_now()))
            ndis_host_stop(&n->host,"invalid-dpc-rearm",0,e->address,ndis_execution_now());
    } else { n->result_token[slot]=e->token;n->result[slot]=result;wake_worker(n); }
}
static bool quiescent(void *ctx)
{
    struct ndis_native *n=ctx;
    return n->task && n->task->state==T_BLOCKED && !n->host.depth && !n->retained;
}
int ndis_native_init_hold(struct ndis_native *n,bool acquire)
{
    if(!n) return 0;
    uint32_t flags=irq_save();
    bool ok=!acquire || (ndis_host_live(&n->host) && !n->host.init_retiring &&
        !n->host.depth && n->task && n->task->state==T_BLOCKED);
    if(ok) n->host.init_retiring=acquire;
    irq_restore(flags);
    if(ok && !acquire && ndis_host_live(&n->host)) n->host.ops.notify(n->host.ops.context);
    return ok;
}
int ndis_native_discard(struct ndis_native *n)
{
    if(!n || n->retained || (n->host.image && (n->host.image->entered || n->host.image->quarantined))) return 0;
    /* The shared \\Callback namespace slot, then the expansion pool runs,
     * while the task's address space exists. */
    if(n->nt.host) ndis_nt_namespace_leave(&n->nt);
    if(n->nt.host && !ndis_nt_pool_release(&n->nt)) { n->retained=true;return 0; }
    while(n->runtime_mapped) {
        uint32_t at=n->runtime_mapped-4096;
        if(as_revoke_borrowed(&n->task->as,n->runtime_base+at,n->runtime_physical+at)) {
            n->retained=true;return 0;
        }
        n->runtime_mapped=at;
    }
    if(n->runtime_pin.ticket && mm_unpin(&n->runtime_pin,n->memory.generation)) {
        n->retained=true;return 0;
    }
    for(uint32_t at=0;at<n->runtime_bytes;at+=4096) mm_free(n->runtime_physical+at,MM_NET);
    n->runtime_physical=n->runtime_bytes=0;
    if(n->host.image && !ntimage_unload(n->host.image)) return 0;
    if(n->task) { task_kill(n->task,-1);n->task=0; }
    return 1;
}
int ndis_native_prepare(struct ndis_native *n,struct ntimage *image,const void *file,uint32_t bytes,
                         const char *name,uint32_t generation,uint32_t reserved_bytes,
                         uint32_t image_base,uint32_t runtime_base)
{
    extern const uint8_t ndis_dispatch_start[],ndis_dispatch_end[];
    uint32_t dispatch_bytes=(uint32_t)(ndis_dispatch_end-ndis_dispatch_start);
    const uint32_t stacks=NDIS_HOST_DEPTH*4096;
    const uint32_t runtime_bytes=NDIS_RUNTIME_FIXED+stacks+PAGE_ALIGN_UP(sizeof(struct ndis_channel_shared))+NT_POOL_BYTES;
    const uint32_t metadata_bytes=PAGE_ALIGN_UP(sizeof(*n)+sizeof(struct ndis_flag_table)+sizeof(struct ndis_flag_workspace));
    /* Validate the installed package before task/image allocation. Reservation
     * is supplied by the F6 owner; this function never increases it. */
    if(!n || !image || !file || !bytes || bytes>NDIS_IMAGE_LIMIT || !generation ||
       n->task || n->runtime_physical || n->memory.physical || !mm_pin || !mm_unpin || !mm_pin_valid ||
       !reserved_bytes || reserved_bytes>NDIS_IMAGE_LIMIT || reserved_bytes<=runtime_bytes+metadata_bytes ||
       (runtime_base&4095) || runtime_base<0x10000 || runtime_base>=0xc0000000 ||
       runtime_bytes>0xc0000000-runtime_base || dispatch_bytes>256) return 0;
    uint8_t source_hash[32]; sha256(file,bytes,source_hash);
    if(!ndis_package_admit(name,source_hash,0,0)) return 0;
    struct task *t=task_create_user(name,P_DEVICE,runtime_base,runtime_base+NDIS_RUNTIME_FIXED+stacks,0,0,0);
    if(!t) return 0;
    n->task=t;n->host.image=image;
    n->memory.as=&t->as;n->memory.generation=generation;n->memory.execution_base=image_base;
    n->memory.reserved_bytes=reserved_bytes-runtime_bytes-metadata_bytes;n->memory.context=n;n->memory.quiescent=quiescent;
    n->runtime_base=runtime_base;n->runtime_physical=pmm_alloc_contig(runtime_bytes/4096);
    if(!n->runtime_physical) goto failed;
    n->runtime_bytes=runtime_bytes;mm_claim(n->runtime_physical,runtime_bytes/4096,MM_NET);
    n->runtime_pin=(struct mm_pin){.first_pfn=n->runtime_physical/4096,.pages=runtime_bytes/4096,
        .generation=generation,.address_mask=UINT32_MAX,.alignment=4096,.direction=MM_PIN_CPU};
    if(mm_pin(&n->runtime_pin)) goto failed;
    memset(P2V(n->runtime_physical),0,runtime_bytes);
    for(;n->runtime_mapped<runtime_bytes;n->runtime_mapped+=4096)
        if(as_map_borrowed(&t->as,runtime_base+n->runtime_mapped,n->runtime_physical+n->runtime_mapped,PTE_U|PTE_W)) goto failed;
    memcpy(P2V(n->runtime_physical),ndis_dispatch_start,dispatch_bytes);
    if(!ndis_nt_veneers((uint8_t *)P2V(n->runtime_physical)+256,NDIS_NT_EXPORTS*32,runtime_base+256,
        runtime_base+NDIS_TICK_PAGE,n->nt_exports,NDIS_NT_EXPORTS,&n->memory.export_count)) goto failed;
    /* fx-ndis round 21: IoFileObjectType's POBJECT_TYPE (tick page +16) and
     * the OBJECT_TYPE it names (+32, zeroed), in the sealed tick page. */
    *(uint32_t *)((uint8_t *)P2V(n->runtime_physical)+NDIS_TICK_PAGE+16)=runtime_base+NDIS_TICK_PAGE+32;
    unsigned ndis_count=0;
    if(!ndis_veneers((uint8_t *)P2V(n->runtime_physical)+256+NDIS_NT_EXPORTS*32,
        NDIS_VENEER_END-256-NDIS_NT_EXPORTS*32,runtime_base+256+NDIS_NT_EXPORTS*32,
        n->nt_exports+n->memory.export_count,NDIS_SERVICE_COUNT,&ndis_count)) goto failed;
    n->memory.export_count+=ndis_count;
    n->memory.exports=n->nt_exports;
    if(as_seal_borrowed(&t->as,runtime_base,n->runtime_physical) ||
       as_seal_borrowed(&t->as,runtime_base+4096,n->runtime_physical+4096) ||
       as_seal_borrowed(&t->as,runtime_base+8192,n->runtime_physical+8192) ||
       as_seal_borrowed(&t->as,runtime_base+NDIS_TICK_PAGE,n->runtime_physical+NDIS_TICK_PAGE)) goto failed;
    struct ntimage_platform platform;ntimage_user_platform(&platform,&n->memory);
    if(!ntimage_load(image,file,bytes,name,&platform)) goto failed;
    if(image_base<runtime_base+runtime_bytes && runtime_base<image_base+image->pe.size) goto failed;
    n->host.dispatcher=runtime_base;n->host.stack_bytes=4096;
    for(unsigned i=0;i<NDIS_HOST_DEPTH;i++) n->host.dispatch_stack[i]=runtime_base+NDIS_RUNTIME_FIXED+(i+1)*4096;
    n->shared_address=runtime_base+NDIS_RUNTIME_FIXED+stacks;
    return 1;
failed:
    (void)ndis_native_discard(n);return 0;
}

extern int copy_user(void *,const void *,uint32_t);
static int nt_read(void *ctx,uint32_t address,void *out,uint32_t bytes)
{
    struct ndis_native *n=ctx;
    if(!n->task || !as_range_ok(&n->task->as,address,bytes,false)) return 0;
    uint8_t *p=out;
    while(bytes) {
        uint32_t flags=0,physical=as_lookup(&n->task->as,address,&flags);
        if(!physical || physical>=0x30000000 || !(flags&PTE_U) || (flags&(PTE_PCD|PTE_PWT)) || !ledger_page_pinned(physical/4096)) return 0;
        unsigned count=4096-(address&4095);if(count>bytes) count=bytes;
        memcpy(p,P2V(physical),count);p+=count;address+=count;bytes-=count;
    }
    return 1;
}
static int nt_write(void *ctx,uint32_t address,const void *in,uint32_t bytes)
{
    struct ndis_native *n=ctx;
    if(n->task && ndis_host_live(&n->host) && address>=n->host.image->pe.base &&
       address-n->host.image->pe.base<n->host.image->pe.size &&
       as_range_ok(&n->task->as,address,bytes,false))
        return ndis_flags_store(&n->host,address,in,bytes);
    if(!n->task || !as_range_ok(&n->task->as,address,bytes,true)) return 0;
    const uint8_t *p=in;
    while(bytes) {
        uint32_t flags=0,physical=as_lookup(&n->task->as,address,&flags);
        if(!physical || physical>=0x30000000 || (flags&(PTE_U|PTE_W))!=(PTE_U|PTE_W) ||
           (flags&(PTE_PCD|PTE_PWT)) || !ledger_page_pinned(physical/4096)) return 0;
        unsigned count=4096-(address&4095);if(count>bytes) count=bytes;
        memcpy(P2V(physical),p,count);p+=count;address+=count;bytes-=count;
    }
    return 1;
}
static uint64_t nt_now(void *ctx)
{ (void)ctx;uint64_t us=ndis_execution_now();return us>UINT64_MAX/10?UINT64_MAX:us*10; }
static uint64_t nt_wall(void *ctx)
{
    (void)ctx;struct clock_seed seed;file_clock_snapshot(&seed);
    if(!seed.valid || seed.utc<0 || (uint64_t)seed.utc>UINT64_MAX/10000000-11644473600ull) return 0;
    uint64_t base=((uint64_t)seed.utc+11644473600ull)*10000000;
    uint64_t delta=g_ticks>=seed.tick?g_ticks-seed.tick:0;
    return delta>(UINT64_MAX-base)/10000?UINT64_MAX:base+delta*10000;
}
static int nt_enqueue(void *ctx,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{ return ndis_native_enqueue(ctx,NDIS_HOST_DPC,fn,argc,args,ndis_execution_now(),token); }
static int nt_call(void *ctx,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{
    /* DPC: another host's ExNotifyCallback step from a DISPATCH_LEVEL caller. */
    if(kind!=NDIS_HOST_PASSIVE && kind!=NDIS_HOST_INLINE && kind!=NDIS_HOST_DPC) return 0;
    return ndis_native_enqueue(ctx,kind,fn,argc,args,ndis_execution_now(),token);
}
static int nt_result(void *ctx,uint32_t token,uint32_t *value)
{ struct ndis_native *n=ctx;return ndis_native_take_result(n,n->host.generation,token,value); }
/* KeQuerySystemTime: the time of day Win32 reports, independent of the
 * qualification that absolute NT timers require. */
static uint64_t nt_time_of_day(void *ctx)
{
    (void)ctx;struct ciuki_timespec now;
    if(file_clock_now(CLOCK_REALTIME,0,&now) || now.tv_sec<0 ||
       (uint64_t)now.tv_sec>UINT64_MAX/10000000-11644473600ull) return 0;
    return ((uint64_t)now.tv_sec+11644473600ull)*10000000+(uint64_t)now.tv_nsec/100;
}
static bool nt_cancel(void *ctx,uint32_t token)
{
    struct ndis_native *n=ctx;
    if(!ndis_host_cancel_queued(&n->host,n->host.generation,token)) return false;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(n->callback_token[i]==token) n->callback_token[i]=0;
    return true;
}
static bool nt_wait(void *ctx,bool (*predicate)(void *),void *argument,uint64_t due)
{
    struct ndis_native *n=ctx;uint32_t flags=read_eflags();
    if(n->host.depth && !predicate(argument)) {
        /* A synchronous kernel wait cannot dispatch user ISR/DPC work on
         * this same thread. The f6-06 user wait bridge must yield through a
         * user continuation; never pretend a self-dependent wait succeeded
         * or report an early timeout. No selected NT export calls this yet. */
        ndis_host_stop(&n->host,"user-wait-continuation-required",0,0,ndis_execution_now());return false;
    }
    uint64_t current=nt_now(n),delta=due>current?due-current:0;
    uint64_t ms=delta/10000+(delta%10000!=0);
    uint64_t ticks=due==UINT64_MAX || ms>UINT64_MAX-g_ticks?UINT64_MAX:g_ticks+ms;
    irq_restore(flags|0x200u);
    bool result=kwait_wait_until(&n->nt_wait,predicate,argument,ticks);
    irq_restore(flags);return result;
}
static void nt_wake(void *ctx)
{ struct ndis_native *n=ctx;kwait_wake_irq(&n->nt_wait,false);wake_host(n); }
static int nt_stall(void *ctx,uint32_t us)
{
    (void)ctx;if(us>1000) return -EINVAL;
    uint32_t flags=read_eflags();irq_restore(flags|0x200u);int result=udelay(us);irq_restore(flags);return result;
}
static uint32_t nt_port(void *ctx,uint32_t address,unsigned width,bool write,uint32_t value,bool *ok)
{
    struct ndis_native *n=ctx;*ok=false;
    if(!ndis_host_live(&n->host) || (width!=1 && width!=2 && width!=4) ||
       address>65535 || width>65536-address) return 0;
    for(unsigned i=0;i<n->host.port_count;i++) if(address>=n->host.ports[i].first &&
        address+width<=n->host.ports[i].end) {
        *ok=true;
        if(write) { if(width==1) outb((uint16_t)address,(uint8_t)value);
            else if(width==2) cpu_outw((uint16_t)address,(uint16_t)value);else outl((uint16_t)address,value);return 0; }
        return width==1?inb((uint16_t)address):width==2?cpu_inw((uint16_t)address):inl((uint16_t)address);
    }
    return 0;
}
static bool nt_mmio(void *ctx,uint32_t address,unsigned width,uint32_t value)
{
    struct ndis_native *n=ctx;
    if(!ndis_host_live(&n->host) || (address&(width-1))) return false;
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) {
        const struct ndis_host_map *m=&n->host.mappings[i];
        if(m->live && m->kind==NDIS_HOST_BAR && address>=m->va && address-m->va<m->bytes && width<=m->bytes-(address-m->va)) {
            if(width==1) *(volatile uint8_t *)(uintptr_t)address=(uint8_t)value;
            else if(width==2) *(volatile uint16_t *)(uintptr_t)address=(uint16_t)value;
            else *(volatile uint32_t *)(uintptr_t)address=value;
            __asm__ volatile("" ::: "memory");return true;
        }
    }
    return false;
}
/* Cache-only power facts (power_source.h); never calls firmware. */
static bool nt_power(void *ctx,struct ndis_nt_power_facts *f)
{
    (void)ctx;struct power_source_snapshot snapshot;power_source_snapshot(&snapshot);
    static struct ciuki_power_status status; /* boot-pinned scratch; syscall context is UP-serialized */
    uint32_t flags=irq_save();power_source_status(&status);
    *f=(struct ndis_nt_power_facts){.acpi=snapshot.active && snapshot.provider==POWER_SOURCE_ACPI,
        .apm=snapshot.active && snapshot.provider==POWER_SOURCE_APM,
        .standby=power_source_standby_reason()==CIUKI_POWER_STANDBY_AVAILABLE,
        .hibernate=power_source_can_hibernate(),.soft_off=power_source_can_off(),
        .lid=status.lid_open<=1,.ac=snapshot.active?snapshot.status.ac:UINT32_MAX};
    /* fx-ndis round 11: the settings the console desktop last applied. */
    f->settings_valid=power_settings_snapshot && power_settings_snapshot(&f->settings);
    unsigned count=status.battery_count<NDIS_NT_POWER_BATTERIES?status.battery_count:NDIS_NT_POWER_BATTERIES;
    for(unsigned i=0;i<count;i++) {
        const struct ciuki_power_battery *b=&status.batteries[i];
        f->battery[i].present=b->present;f->battery[i].unit=b->unit;f->battery[i].state=b->state;
        f->battery[i].full=b->full;f->battery[i].remaining=b->remaining;f->battery[i].rate=b->rate;
        f->battery[i].voltage=b->voltage;f->battery[i].seconds=b->seconds;
    }
    f->batteries=count;irq_restore(flags);return true;
}
/* \\Device\\PhysicalMemory views: the ACPI table windows' policy (BIOS and
 * EBDA area, E820 ACPI/NVS, the firmware reserved tail; never kernel-owned
 * RAM or device windows), mapped read-only and write-back into the host. */
static int nt_firmware(void *ctx,uint32_t physical,uint32_t bytes,uint32_t va,bool map)
{
    struct ndis_native *n=ctx;
    if(!n->task || !bytes || ((physical|bytes|va)&4095) || physical>UINT32_MAX-bytes) return -EINVAL;
    if(!map) {
        for(uint32_t at=0;at<bytes;at+=4096) (void)as_revoke_borrowed(&n->task->as,va+at,physical+at);
        return 0;
    }
    unsigned count=g_boot.e820_count<CIUKI_E820_MAX?g_boot.e820_count:CIUKI_E820_MAX;
    if(!acpi_firmware_extent(g_boot.e820,count,physical,bytes,true) || !vmm_cache_alias_ok(physical,bytes,0)) return -EACCES;
    for(uint32_t at=0;at<bytes;at+=4096) if(!pmm_is_reserved(physical+at)) return -EACCES;
    for(uint32_t at=0;at<bytes;at+=4096) if(as_map_borrowed(&n->task->as,va+at,physical+at,PTE_U)) {
        while(at) { at-=4096;(void)as_revoke_borrowed(&n->task->as,va+at,physical+at); }
        return -ENOMEM;
    }
    return 0;
}
/* Round 11 views (nt_services.h): the class of a range outside the pool. */
static bool firmware_range(uint32_t physical,uint32_t bytes)
{
    unsigned count=g_boot.e820_count<CIUKI_E820_MAX?g_boot.e820_count:CIUKI_E820_MAX;
    if(!acpi_firmware_extent(g_boot.e820,count,physical,bytes,true) || !vmm_cache_alias_ok(physical,bytes,0)) return false;
    for(uint32_t at=0;at<bytes;at+=4096) if(!pmm_is_reserved(physical+at)) return false;
    return true;
}
static const struct ndis_user_grant *bar_grant(struct ndis_native *n,uint32_t physical,uint32_t bytes)
{
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) {
        const struct ndis_user_grant *g=&n->memory.grant[i];
        if(g->admitted && g->view.kind==NDIS_HOST_BAR && physical>=g->view.physical &&
           physical-g->view.physical<g->view.bytes && bytes<=g->view.bytes-(physical-g->view.physical) &&
           ndis_user_mapping_owned(&n->memory,&g->view)) return g;
    }
    return NULL;
}
static unsigned nt_classify(void *ctx,uint32_t physical,uint32_t bytes)
{
    struct ndis_native *n=ctx;
    if(!bytes || ((physical|bytes)&4095) || physical>UINT32_MAX-bytes) return NDIS_NT_VIEW_NONE;
    if(bar_grant(n,physical,bytes)) return NDIS_NT_VIEW_BAR;
    return firmware_range(physical,bytes)?NDIS_NT_VIEW_FIRMWARE:NDIS_NT_VIEW_NONE;
}
static int nt_install(void *ctx,unsigned kind,uint32_t physical,uint32_t bytes,uint32_t va,bool write,bool map)
{
    struct ndis_native *n=ctx;
    if(kind==NDIS_NT_VIEW_FIRMWARE) return write?-EACCES:nt_firmware(ctx,physical,bytes,va,map);
    if(!n->task || !bytes || ((physical|bytes|va)&4095) || physical>UINT32_MAX-bytes) return -EINVAL;
    if(!map) {
        for(uint32_t at=0;at<bytes;at+=4096) (void)as_revoke_borrowed(&n->task->as,va+at,physical+at);
        return 0;
    }
    uint32_t flags=PTE_U|(write?PTE_W:0);
    if(kind==NDIS_NT_VIEW_POOL) {
        /* The runtime proved the range is one of this host's pinned runs. */
        for(uint32_t at=0;at<bytes;at+=4096) if(!ledger_page_pinned((physical+at)/4096)) return -EACCES;
    } else if(kind==NDIS_NT_VIEW_BAR) {
        const struct ndis_user_grant *g=bar_grant(n,physical,bytes);
        if(!g) return -EACCES;
        if(g->view.uncached) flags|=PTE_PCD|PTE_PWT;
    } else return -EACCES;
    for(uint32_t at=0;at<bytes;at+=4096) if(as_map_borrowed(&n->task->as,va+at,physical+at,flags)) {
        while(at) { at-=4096;(void)as_revoke_borrowed(&n->task->as,va+at,physical+at); }
        return -ENOMEM;
    }
    return 0;
}
static void nt_refused(void *ctx,uint32_t physical,uint32_t bytes,bool write)
{
    struct ndis_native *n=ctx;
    klog("[ndis] physical view refused driver=%s range=0x%08x-0x%08x access=%s",
         n->host.image?n->host.image->file:"?",physical,physical+bytes-1,write?"read-write":"read");
}
/* DbgPrint (fx-ndis round 19): the driver's sanitised, bounded line. */
static void nt_debug(void *ctx,const char *text)
{
    struct ndis_native *n=ctx;
    klog("[ndis] DbgPrint driver=%s: %s",n->host.image?n->host.image->file:"?",text);
}
/* fx-ndis round 20: the PCI PDO's IRP_MN_READ_CONFIG/WRITE_CONFIG. */
static unsigned nt_pci(void *ctx,bool write,unsigned offset,void *data,unsigned bytes)
{ return write?ndis_native_pci_write(ctx,offset,data,bytes):ndis_native_pci_read(ctx,offset,data,bytes); }
/* fx-ndis round 23: IoConnectInterrupt/IoDisconnectInterrupt. The line is
 * the adapter's own (the registry claim); one binding per host, NDIS or NT. */
static int nt_connect(void *ctx,bool install,uint32_t routine,uint32_t context,uint32_t object)
{
    struct ndis_native *n=ctx;
    if(install) {
        if(n->irq_attached) return 0;
        n->service_isr=true;n->service_object=object;n->adapter_context=context;
        if(ndis_native_irq_bind(n,routine,0)) return 1;
        n->service_isr=false;n->service_object=0;return 0;
    }
    if(!n->service_isr || n->service_object!=object || !n->hardware->mask(n,true) || n->isr_callback ||
       n->host.irq_pending) return 0;
    return ndis_native_irq_unbind(n);
}
static int nt_start(struct ndis_native *n)
{
    kwait_init(&n->nt_wait);
    struct ndis_nt_ops ops={n,nt_read,nt_write,nt_now,nt_wall,nt_enqueue,nt_cancel,nt_wait,nt_wake,
        nt_call,nt_result,nt_time_of_day,nt_grow,nt_shrink,nt_store};
    struct clock_seed seed;file_clock_snapshot(&seed);
    if(!seed.valid || !seed.qualified) ops.system_time=0;
    uint32_t offset=n->runtime_bytes-NT_POOL_BYTES;
    if(!ndis_nt_init(&n->nt,&n->host,&ops,n->runtime_base+offset,NT_POOL_BYTES,&n->runtime_pin,offset) ||
       !ndis_nt_pool_window(&n->nt,n->runtime_base+NDIS_NT_POOL_WINDOW_OFFSET,NDIS_NT_POOL_WINDOW_LIMIT) ||
       !ndis_nt_namespace_join(&n->nt)) return 0; /* the global \\Callback namespace */
    n->host.nt=&n->nt;n->services=(struct ndis_nt_services){.runtime=&n->nt,.context=n,
        .connect=nt_connect,.irq_line=n->pci.irq_line,.config_write=ndis_native_config_write,.config_value=ndis_native_config_value,
        .port=nt_port,.mmio=nt_mmio,.stall=nt_stall,.power=nt_power,.classify=nt_classify,.install=nt_install,.refused=nt_refused,
        .veneer_base=n->runtime_base+256,.tick_address=n->runtime_base+NDIS_TICK_PAGE,
        .file_type=n->runtime_base+NDIS_TICK_PAGE+32,.pci_bus=n->pci.bus,.pci_slot=n->pci.dev,.pci_function=n->pci.fn,.debug=nt_debug,.pci=nt_pci};return 1;
}
/* PO_CB_AC_STATUS on a change of the provider's cached AC line state
 * (Microsoft: TRUE on A/C power, FALSE on battery). Unknown is no change. */
static void ac_status(struct ndis_native *n)
{
    struct power_source_snapshot snapshot;power_source_snapshot(&snapshot);
    if(!snapshot.active || snapshot.status.ac>2) return;
    bool online=snapshot.status.ac==1;
    if(n->ac_known && n->ac_online!=online)
        (void)ndis_nt_callback_system(n->host.nt,NDIS_NT_CALLBACK_POWER_STATE,NDIS_NT_PO_CB_AC_STATUS,online);
    n->ac_known=true;n->ac_online=online;
}
/* \Callback\SetSystemTime (Microsoft, system-defined callback objects:
 * routines run "whenever the system time changes"; both arguments unused):
 * a step of the system clock since the last host tick. */
static void time_changed(struct ndis_native *n)
{
    if(!file_clock_generation) return;
    uint32_t generation=file_clock_generation();
    if(n->clock_known && n->clock_generation!=generation)
        (void)ndis_nt_callback_system(n->host.nt,NDIS_NT_CALLBACK_SET_SYSTEM_TIME,0,0);
    n->clock_known=true;n->clock_generation=generation;
}
static bool state_lock_sent;
void ndis_power_state_change(bool entering_s0)
{
    /* Microsoft PowerState: FALSE before the system leaves S0, TRUE once it
     * has re-entered S0; the routines run before devices change state. A
     * routine that does not return is the watchdog's; the transition is not
     * held beyond this bound. */
    if(entering_s0 && !state_lock_sent) return;
    state_lock_sent=!entering_s0;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct ndis_native *n=adapters[i];
        if(!n || !n->host.nt || !ndis_host_live(&n->host)) continue;
        uint32_t flags=irq_save();
        (void)ndis_nt_callback_system(n->host.nt,NDIS_NT_CALLBACK_POWER_STATE,NDIS_NT_PO_CB_SYSTEM_STATE_LOCK,entering_s0);
        irq_restore(flags);
    }
    uint64_t end=deadline_after_ms(2000);
    for(;;) {
        bool idle=true;
        for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
            struct ndis_native *n=adapters[i];
            if(n && n->host.nt && ndis_host_live(&n->host) && !ndis_nt_callback_idle(n->host.nt)) idle=false;
        }
        if(idle || deadline_passed(end)) return;
        task_sleep_ms(1);
    }
}
void ndis_native_tick(struct ndis_native *n)
{
    if(!n || !n->runtime_physical || !ndis_host_live(&n->host)) return;
    if(n->host.nt && n->miniport.power_phase != 4) { ac_status(n);time_changed(n);ndis_nt_poll(n->host.nt); }
    uint32_t *tick=(uint32_t *)((uint8_t *)P2V(n->runtime_physical)+NDIS_TICK_PAGE);
    uint64_t value=g_ticks;
    __atomic_store_n(tick+2,(uint32_t)(value>>32),__ATOMIC_RELEASE);
    __atomic_store_n(tick,(uint32_t)value,__ATOMIC_RELEASE);
    __atomic_store_n(tick+1,(uint32_t)(value>>32),__ATOMIC_RELEASE);
}
static uint32_t config_address(const struct pci_func *p,unsigned offset)
{ return 0x80000000u|((uint32_t)p->bus<<16)|((uint32_t)p->dev<<11)|((uint32_t)p->fn<<8)|(offset&0xfcu); }
unsigned ndis_native_pci_read(struct ndis_native *n,unsigned offset,void *out,unsigned bytes)
{
    if(!n || !out || !bytes || offset>=256 || bytes>256-offset || !ndis_host_live(&n->host)) return 0;
    uint8_t *p=out;unsigned done=0;
    while(done<bytes) {
        uint32_t flags=irq_save();outl(0xcf8,config_address(&n->pci,0));
        if(inl(0xcfc)!=((uint32_t)n->pci.device<<16|n->pci.vendor)) { irq_restore(flags);break; }
        unsigned at=offset+done;outl(0xcf8,config_address(&n->pci,at));uint32_t word=inl(0xcfc);
        unsigned count=4-(at&3);if(count>bytes-done) count=bytes-done;
        for(unsigned i=0;i<count;i++) p[done+i]=(uint8_t)(word>>(((at&3)+i)*8));
        irq_restore(flags);done+=count;
    }
    return done;
}
unsigned ndis_native_pci_write(struct ndis_native *n,unsigned offset,const void *in,unsigned bytes)
{
    /* The driver cannot bypass the host's command/DMA lifecycle, size BARs,
     * acknowledge common PCI W1C status or change routing. */
    if(!n || !in || !bytes || bytes>32 || offset<0x40 || offset>=256 || bytes>256-offset || !ndis_host_live(&n->host)) return 0;
    for(unsigned i=0;i<bytes;i++) if(!(n->hardware->config_write[(offset+i)/32]&(1u<<((offset+i)%32)))) return 0;
    unsigned done=0;const uint8_t *p=in;
    while(done<bytes) {
        uint32_t flags=irq_save();outl(0xcf8,config_address(&n->pci,0));
        if(inl(0xcfc)!=((uint32_t)n->pci.device<<16|n->pci.vendor)) { irq_restore(flags);break; }
        outl(0xcf8,config_address(&n->pci,offset+done));outb((uint16_t)(0xcfc+((offset+done)&3)),p[done]);
        irq_restore(flags);done++;
    }
    return done;
}
bool ndis_native_pci_intx_mask(struct ndis_native *n,bool masked)
{
    if(!n || n->pci.dev>=32 || n->pci.fn>=8) return false;
    uint32_t flags=irq_save();outl(0xcf8,config_address(&n->pci,0));
    if(inl(0xcfc)!=((uint32_t)n->pci.device<<16|n->pci.vendor)) { irq_restore(flags);return false; }
    outl(0xcf8,config_address(&n->pci,4));uint16_t command=cpu_inw(0xcfc);
    uint16_t next=masked?(uint16_t)(command|0x400u):(uint16_t)(command&~0x400u);
    cpu_outw(0xcfc,next);bool ok=cpu_inw(0xcfc)==next;irq_restore(flags);return ok;
}
bool ndis_native_pci_decode(struct ndis_native *n,bool master)
{
    if(!n || n->pci.dev>=32 || n->pci.fn>=8 || (master &&
       (!ndis_host_live(&n->host) || !n->miniport.attributes_set || !n->nt.map_registers))) return false;
    uint32_t flags=irq_save();outl(0xcf8,config_address(&n->pci,0));
    if(inl(0xcfc)!=((uint32_t)n->pci.device<<16|n->pci.vendor)) { irq_restore(flags);return false; }
    outl(0xcf8,config_address(&n->pci,4));uint16_t command=cpu_inw(0xcfc);
    uint16_t next=(uint16_t)((command&~7u)|3u|(master?4u:0u));
    cpu_outw(0xcfc,next);bool ok=cpu_inw(0xcfc)==next;irq_restore(flags);return ok;
}
int ndis_native_pci_intx_cause(struct ndis_native *n)
{
    if(!n) return -1;
    uint32_t flags=irq_save();outl(0xcf8,config_address(&n->pci,0));
    if(inl(0xcfc)!=((uint32_t)n->pci.device<<16|n->pci.vendor)) { irq_restore(flags);return -1; }
    outl(0xcf8,config_address(&n->pci,4));uint16_t status=cpu_inw(0xcfe);irq_restore(flags);
    return status==0xffff?-1:!!(status&8u);
}
bool ndis_native_no_idle_proof(struct ndis_native *n)
{ (void)n;return false; /* the independent PCI fence still runs; all pins stay held */ }
/* Intel 8255x manual 6.3.2 and 8.4: SCB M is independent of the CU/RU
 * command byte. Read causes without acknowledging them before the ISR. */
static uint16_t e100_port(struct ndis_native *n)
{
    if(!n || !n->hardware || n->pci.vendor!=0x8086 || n->pci.device!=0x1229 ||
       !(n->pci.bar[1]&1) || n->hardware->bar_bytes[1]<12) return 0;
    uint32_t base=n->pci.bar[1]&~3u;
    if(!base || base>65524) return 0;
    for(unsigned i=0;i<n->port_count;i++) {
        const struct resource *r=registry_get((unsigned)n->port_claim[i]);
        if(r && r->type==RES_PORT && r->state==RS_ACTIVE && r->owner==n->owner &&
           r->start==base && r->end-base==n->hardware->bar_bytes[1] &&
           registry_valid(n->port_claim[i],n->port_generation[i])) return (uint16_t)base;
    }
    return 0;
}
bool ndis_native_e100_mask(struct ndis_native *n,bool masked)
{
    uint16_t base=e100_port(n);if(!base) return false;
    uint8_t before=inb((uint16_t)(base+3));if(before==0xff) return false;
    outb((uint16_t)(base+3),(uint8_t)((before&0xfcu)|(masked?1u:0u)));
    uint8_t after=inb((uint16_t)(base+3));return after!=0xff && !!(after&1)==masked;
}
int ndis_native_e100_cause(struct ndis_native *n)
{
    uint16_t base=e100_port(n);if(!base) return -1;
    uint8_t status=inb((uint16_t)(base+1));return status==0xff?-1:!!(status&0xfcu);
}
