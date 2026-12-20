/* Registry, task, packet and quarantine wiring. Never calls foreign code.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "native.h"
#include "ownership.h"
#include "fence.h"
#include "execution.h"
#include "nt_runtime.h"
#include "netif.h"
#include "userhost_kernel.h"
#include "package.h"
#include "vxd_provider.h"
#include "system_vm_native.h"
#include "le.h"
/* Small host harnesses omit the native V86 adapter. An LE image never
 * enters without it; the canonical kernel links all ndis translation units. */
#pragma weak ndis_system_vm_native_prepare
#pragma weak ndis_system_vm_native_release
#include "pccard.h"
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
        if(n && !n->nonpci && n->pci.bus==p->bus && n->pci.dev==p->dev && n->pci.fn==p->fn)
            return !ndis_installed_replaceable || !ndis_installed_replaceable(p);
        /* fx-ndis round 33 (decision 4): a team member's function runs in
         * its group's host; its package (its driver image, its own record)
         * is that host's while it runs: the group's answer (installed.c
         * routes a member to its group). */
        for(unsigned k=0;n && k<n->member_count;k++) {
            const struct pci_func *q=&n->member[k].pci;
            if(q->bus==p->bus && q->dev==p->dev && q->fn==p->fn)
                return !ndis_installed_replaceable || !ndis_installed_replaceable(p);
        }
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
void ndis_native_retain_memory(struct ndis_native *n)
{
    n->retained=n->memory.retained=true;
    for(unsigned i=0;i<n->module_count;i++) if(n->modules[i]) n->modules[i]->memory.retained=true;   /* round 32: empty slots */
}
/* ISA IRQ containment is at the interrupt controller: an exclusive line
 * has no PCI INTx-disable bit. Weak only for small host fixtures. */
extern void pic_mask(unsigned) __attribute__((weak));
extern void pic_unmask(unsigned) __attribute__((weak));
bool ndis_native_isa_range(const struct ndis_native *n,unsigned type,uint32_t base,uint32_t bytes)
{
    if(!n || !n->nonpci || !bytes || base>UINT32_MAX-bytes) return false;
    for(unsigned i=0;i<n->isa.count;i++) {
        const struct ndis_cm_item *x=&n->isa.item[i];
        unsigned t=x->type==NDIS_CM_IO && (x->flags&NDIS_CM_IO_MEMORY)?NDIS_CM_MEM:x->type;
        if(t==type && base>=x->start && base-x->start<=x->length && bytes<=x->length-(base-x->start)) return true;
    }
    return false;
}
static bool isa_mask(struct ndis_native *n,bool on)
{
    if(n && n->pccard) {
        struct ndis_pccard *c=n->pccard;
        if(!on && !pcc_owned(c->device,c->generation)) {
            /* An absent source stays gated while the socket delivers its
             * removal. Completing an old ISR must not turn detect loss into
             * a fault or unmask a replacement card. */
            struct pcc_state state;
            return !pcc_cleanup_snapshot(c->device,c->generation,&state);
        }
        return pcc_irq_gate(c->device,c->generation,on);
    }
    if(!n || !n->nonpci || !pic_mask || !pic_unmask) return false;
    bool primary=false;
    for(unsigned i=0;i<n->isa.count;i++) if(n->isa.item[i].type==NDIS_CM_IRQ) {
        unsigned line=n->isa.item[i].start;if(line>=16) return false;
        if(line==n->pci.irq_line) primary=true;
        if(on || !(n->isa_irq_attached&(1u<<line))) pic_mask(line);else pic_unmask(line);
    }
    return primary;
}
static int isa_cause(struct ndis_native *n)
{ (void)n;return 0; /* edge-triggered: the ISR handles the latched delivery */ }
static bool isa_stop(struct ndis_native *n)
{
    if(!isa_mask(n,true)) return false;
    if(n->pccard) return true; /* 16-bit PC Card has no host bus-master DMA */
    (void)ndis_sysdma_fence(&n->sysdma);
    /* Mask every assigned channel, including one the driver never opened. */
    for(unsigned i=0;i<n->isa.count;i++) if(n->isa.item[i].type==NDIS_CM_DMA) {
        const unsigned ch=n->isa.item[i].start;
        if(!n->sysdma.ops.out || ch>7 || ch==4) return false;
        uint32_t f=n->sysdma.ops.exclude?n->sysdma.ops.exclude(n->sysdma.ops.context):0;
        ndis_sysdma_mask(&n->sysdma.ops,ch,true);
        if(n->sysdma.ops.restore) n->sysdma.ops.restore(n->sysdma.ops.context,f);
    }
    if(n->isa_bus_master_used) return false;
    for(unsigned i=0;i<n->isa.count;i++)
        if(n->isa.item[i].type==NDIS_CM_DMA && (n->isa.item[i].flags&NDIS_CM_DMA_MASTER)) return false;
    return true;
}
static bool isa_original_fence(struct ndis_native *n,const struct ndis_cm_assignment *a)
{
    if(n->isa_bus_master_used) return false;
    for(unsigned i=0;i<a->count;i++) {
        const struct ndis_cm_item *x=&a->item[i];
        if(x->type==NDIS_CM_IRQ) {
            if(!pic_mask || x->start>=16) return false;
            pic_mask(x->start==2?9:x->start);
        } else if(x->type==NDIS_CM_DMA) {
            if(!n->sysdma.ops.out || x->start>7 || x->start==4 || (x->flags&NDIS_CM_DMA_MASTER)) return false;
            uint32_t f=n->sysdma.ops.exclude?n->sysdma.ops.exclude(n->sysdma.ops.context):0;
            ndis_sysdma_mask(&n->sysdma.ops,x->start,true);
            if(n->sysdma.ops.restore) n->sysdma.ops.restore(n->sysdma.ops.context,f);
        }
    }
    return true;
}
bool ndis_native_isa_setup(struct ndis_native *n)
{
    if(!n || !n->nonpci || n->pci.irq_line>=16 || !ndis_native_isa_range(n,NDIS_CM_IRQ,n->pci.irq_line,1)) return false;
    n->isa_hardware=(struct ndis_hardware){.name=n->pccard?"PC Card socket owner":"ISA Configuration Manager",.shared_mask=true,
        .mask=isa_mask,.cause=isa_cause,.stop=isa_stop};
    n->hardware=&n->isa_hardware;return true;
}
static bool owned(void *ctx,uint32_t generation)
{
    struct ndis_native *n=ctx;
    if(n->pccard) {
        /* Existing ownership survives raw detect loss until ds.c withdraws
         * this exact binding. Treating detect loss as a host fault here
         * races the socket's normal surprise-removal callback and retains
         * an otherwise clean insertion forever. New admission uses the
         * stronger pcc_owned() check in prepare/grants/bind. */
        struct pcc_state state;
        if(generation!=n->memory.generation || n->retained || n->pccard->retained || !n->pccard->installed ||
           pcc_cleanup_snapshot(n->pccard->device,n->pccard->generation,&state)) return false;
        for(unsigned i=0;i<n->port_count;i++) if(!ndis_pccard_claim(n,n->port_claim[i],n->port_generation[i]) ||
           !registry_valid(n->port_claim[i],n->port_generation[i])) return false;
        return true;
    }
    bool valid=generation==n->memory.generation && !n->retained &&
        registry_valid(n->irq_claim,n->irq_generation) &&
        (n->nonpci?n->hardware==&n->isa_hardware:ndis_hardware_resources(n->host.image,&n->pci)==n->hardware);
    const struct resource *irq=registry_get((unsigned)n->irq_claim);
    valid=valid && irq && irq->state==RS_ACTIVE && ndis_owner_matches(irq->owner,n->owner);
    for(unsigned i=0;valid && n->nonpci && i<n->isa_claims.count;i++) {
        const struct resource *r=registry_get((unsigned)n->isa_claims.handle[i]);
        valid=registry_valid(n->isa_claims.handle[i],n->isa_claims.generation[i]) && r &&
              r->state==RS_ACTIVE && ndis_owner_matches(r->owner,n->owner);
    }
    for(unsigned k=0;valid && k<n->member_count;k++) {                 /* round 32: team members */
        const struct ndis_native_member *e=&n->member[k];
        const struct resource *line=registry_get((unsigned)e->irq_claim);
        valid=registry_valid(e->irq_claim,e->irq_generation) && line && line->state==RS_ACTIVE && ndis_owner_matches(line->owner,n->owner) &&
              ndis_hardware_resources(n->host.image,&e->pci)==e->hardware;
    }
    for(unsigned i=0;valid && i<n->host.port_count;i++) {
        const struct resource *port=registry_get((unsigned)n->port_claim[i]);
        valid=registry_valid(n->port_claim[i],n->port_generation[i]) && port && port->state==RS_ACTIVE && ndis_owner_matches(port->owner,n->owner);
    }
    for(unsigned i=0;valid && i<NDIS_HOST_MAPS;i++) if(n->memory.grant[i].admitted)
        valid=ndis_user_mapping_owned(&n->memory,&n->memory.grant[i].view);
    if(valid && n->memory.physical) valid=ndis_user_image_owned(&n->memory);
    for(unsigned i=0;valid && i<n->module_count;i++) valid=!n->modules[i] || ndis_user_image_owned(&n->modules[i]->memory);
    if(valid && n->runtime_pin.ticket) valid=mm_pin_valid && mm_pin_valid(&n->runtime_pin,generation);
    return valid;
}
static bool mapping(void *ctx,const struct ndis_host_map *m)
{ return ndis_user_mapping_owned(&((struct ndis_native *)ctx)->memory,m); }
static int map(void *ctx,const struct ndis_host_map *m,bool install)
{ return ndis_user_mapping_apply(&((struct ndis_native *)ctx)->memory,m,install); }
/* fx-ndis round 32 (teams): a member function's PCI 2.3 INTx disable and
 * interrupt status (the generic installed-INF description, profiles.c,
 * which every member has: ndis_hardware_resources). */
static bool function_intx_mask(const struct pci_func *p,bool masked);
static int function_intx_cause(const struct pci_func *p);
static bool mask(void *ctx,bool on)
{
    struct ndis_native *n=ctx;bool ok=n->hardware->mask(n,on);
    /* A member whose MiniportISR is not connected stays masked. */
    for(unsigned k=0;k<n->member_count;k++) if(on || n->member[k].connected) ok=function_intx_mask(&n->member[k].pci,on) && ok;
    return ok;
}
static int cause(void *ctx)
{
    struct ndis_native *n=ctx;int any=n->hardware->cause(n);
    for(unsigned k=0;any>=0 && k<n->member_count;k++) {
        if(!n->member[k].connected) continue;
        int c=function_intx_cause(&n->member[k].pci);
        any=c<0?c:(any|c);
    }
    return any;
}
static void wake_host(void *ctx)
{ struct ndis_native *n=ctx;if(n->task && n->task->ndis_user_host==&n->host &&
    n->host.state==NDIS_HOST_LIVE) task_start(n->task); }
static void wake_worker(void *ctx)
{ struct ndis_native *n=ctx;if(n->wake_worker) n->wake_worker(n->worker_context); }
static void notify(void *ctx) { wake_host(ctx);wake_worker(ctx); }
static void complete_tx(void *ctx,uint32_t token,int status)
{
    struct ndis_native *n=ctx;
    if(n->miniport.medium==NDIS_MEDIUM_IRDA) ndis_irda_tx_done(&n->irda,token,status);
    ndis_netif_tx_done(n,token,status);if(n->complete_tx) n->complete_tx(n->worker_context,token,status);
}
static bool fence(void *ctx)
{
    struct ndis_native *n=ctx;uint16_t before=0,after=0;
    /* An optional native engine stop must precede decode removal. Its return
     * cannot suppress the independent command fence or backing retention. */
    bool idle=n->hardware->stop(n);
    bool disabled=n->nonpci?true:ndis_pci_disable(&n->pci,&before,&after);
    /* Round 32 (teams): every member's function is fenced too; the group is
     * one isolation unit. */
    for(unsigned k=0;k<n->member_count;k++) {
        idle=n->member[k].hardware->stop(n) && idle;
        disabled=ndis_pci_disable(&n->member[k].pci,&before,&after) && disabled;
    }
    /* fx-ndis round 32 (agent G): the host's system-DMA channels masked. */
    (void)ndis_sysdma_fence(&n->sysdma);
    return disabled && idle;
}
static bool interrupt(unsigned irq,const char *owner);
static void detach(void *ctx,uint32_t old)
{
    struct ndis_native *n=ctx;
    const struct ndis_vxd_provider *p=n->memory.vxd_provider;
    if(p && p->generation==old && p->revoke) p->revoke(p->context,old);
    for(unsigned i=0;i<NDIS_NATIVE_ISRS;i++) n->isrs[i].live=false;
    ndis_sysdma_stop(&n->sysdma,true);          /* round 32 (agent G): DMA claims quarantined with the host's others */
    if(n->pccard && n->irq_attached) { pcc_irq_detach(n->pccard->device,n);n->irq_attached=false;n->isa_irq_attached=0; }
    if(n->irq_attached) {
        if(!irq_chain_remove(n->pci.irq_line,interrupt,n->owner)) {
            n->irq_attached=false;
            if(n->nonpci) n->isa_irq_attached&=(uint16_t)~(1u<<n->pci.irq_line);
        }
        else n->detach_pending=true; /* registry drops quarantined members, worker retries */
    }
    if(n->nonpci) for(unsigned line=1;line<16;line++) if(line!=n->pci.irq_line && (n->isa_irq_attached&(1u<<line))) {
        if(irq_chain_remove(line,interrupt,n->owner)) n->isa_irq_detach|=(uint16_t)(1u<<line);
        else n->isa_irq_attached&=(uint16_t)~(1u<<line);
    }
    if(n->nonpci) for(unsigned i=0;i<n->isa_claims.count;i++)
        (void)registry_quarantine(n->isa_claims.handle[i],n->isa_claims.generation[i]);
    if(n->nonpci && !n->pccard) ndis_isa_restore_quarantine(n->isa_restore_guard);
    if(!n->pccard) (void)registry_quarantine(n->irq_claim,n->irq_generation);
    for(unsigned k=0;k<n->member_count;k++) {                          /* round 32: team members' lines */
        struct ndis_native_member *e=&n->member[k];
        if(e->line_attached) {
            if(!irq_chain_remove(e->pci.irq_line,interrupt,n->owner)) e->line_attached=false;
            else e->detach_pending=true;
        }
        if(e->own_line) (void)registry_quarantine(e->irq_claim,e->irq_generation);
    }
    for(unsigned i=0;!n->pccard && i<n->port_count;i++)
        (void)registry_quarantine(n->port_claim[i],n->port_generation[i]);
    for(unsigned i=0;!n->pccard && i<NDIS_HOST_MAPS;i++) if(n->memory.grant[i].admitted &&
        n->memory.grant[i].view.kind==NDIS_HOST_BAR)
        (void)registry_quarantine(n->memory.grant[i].claim,n->memory.grant[i].claim_generation);
}
static void retain(void *ctx)
{
    struct ndis_native *n=ctx;ndis_native_retain_memory(n);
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
static struct ndis_native_member *line_member(struct ndis_native *n,unsigned irq)
{
    for(unsigned k=0;k<n->member_count;k++) if(n->member[k].own_line && n->member[k].line_attached && n->member[k].pci.irq_line==irq) return &n->member[k];
    return 0;
}
static bool card_interrupt(unsigned irq,void *context)
{
    struct ndis_native *n=context;
    if(!n || !n->pccard || !ndis_host_live(&n->host) || irq!=n->pci.irq_line) return false;
    if(!ndis_host_interrupt(&n->host,ndis_execution_now())) return false;
    n->irq_delivery=n->host.irq_token;n->irq_accounted=true;n->dpc_phase=false;n->isa_irq_pending|=(uint16_t)(1u<<irq);wake_worker(n);
    return true; /* this socket source was gated; no shared PIC mask */
}
static bool interrupt(unsigned irq,const char *owner)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct ndis_native *n=adapters[i];
        if(!n || !ndis_owner_matches(n->owner,owner) || !ndis_host_live(&n->host)) continue;
        /* Round 32 (teams): a member's own line is part of the host's one
         * delivery (its INTx masked with the others); its pending
         * accounting carries its own claim. */
        struct ndis_native_member *e=n->pci.irq_line==irq?0:line_member(n,irq);
        bool isa_line=n->nonpci && irq<16 && (n->isa_irq_attached&(1u<<irq));
        if(n->pci.irq_line!=irq && !e && !isa_line) continue;
        if(n->miniport.power_phase==4) return false;
        if(!ndis_host_interrupt(&n->host,ndis_execution_now())) return false;
        if(isa_line) {
            if(n->irq_delivery!=n->host.irq_token) n->dpc_phase=false;
            n->irq_delivery=n->host.irq_token;n->irq_accounted=true;
            n->isa_irq_pending|=(uint16_t)(1u<<irq);
            for(unsigned k=0;k<n->isa.count;k++) if(n->isa.item[k].type==NDIS_CM_IRQ && n->isa.item[k].start==irq) {
                if(!irq_chain_pending(irq,n->isa_claims.handle[k],n->isa_claims.generation[k],n->irq_delivery))
                    ndis_host_stop(&n->host,"isa-irq-pending-rejected",0,0,ndis_execution_now());
                wake_worker(n);return false;
            }
            ndis_host_stop(&n->host,"isa-irq-claim-missing",0,0,ndis_execution_now());return false;
        }
        if(e) {
            if(n->irq_delivery!=n->host.irq_token) { n->dpc_phase=false;n->irq_accounted=true;n->irq_delivery=n->host.irq_token; }
            if(e->line_pending && e->line_delivery==n->irq_delivery) { wake_worker(n);return false; }
            e->line_pending=true;e->line_delivery=n->irq_delivery;
            if(!irq_chain_pending(irq,e->irq_claim,e->irq_generation,e->line_delivery)) {
                ndis_host_stop(&n->host,"irq-pending-rejected",0,0,ndis_execution_now());return false;
            }
            wake_worker(n);return false;
        }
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
/* fx-cardbus round 2: the installed-package service (wt/ndis
 * src/kernel/ndis/installed.c; weak until that line is merged):
 * ndis_installed_schedule queues the scan ndis_installed_start runs at boot
 * on the kmod worker; ndis_installed_removed retires the instance of a
 * function that left (its slot and BDF freed, so the card can come back). */
extern void ndis_installed_schedule(void) __attribute__((weak));
extern void ndis_installed_removed(const struct pci_func *p) __attribute__((weak));
extern void ndis_installed_arrived(const struct pci_func *p) __attribute__((weak));
/* fx-cardbus (docs/design/pccard-cardbus.md 7): the function of a CardBus
 * adapter is about to leave with its card (registry.c hot-plug
 * notification, task context): its installed owner halts/unloads first,
 * with a fallback fault fence before the function disappears (RK
 * wrkc15_7.htm: removal of a PC Card adapter is an orderly shutdown).
 * Round 2: a network function that arrives (a CardBus NIC inserted, or one
 * present at boot whose socket came up after net_init) starts its
 * installed NDIS package as the boot scan would, off the PC Card thread
 * (Windows 98 loads the card's driver when the card is configured, RK
 * wrkc24_2 "PC Card class"); the native drivers had the first look (net.c
 * is the first subscriber). */
void ndis_native_pci_hotplug(const struct pci_func *p,bool added)
{
    if(!p) return;
    if(added) {
        /* Package IDs also cover bus functions with a non-network class
         * (round 26). Let the same admission scan used at boot decide. */
        if(ndis_installed_arrived) ndis_installed_arrived(p);
        if(ndis_installed_schedule) ndis_installed_schedule();
        return;
    }
    /* The installed owner first runs Halt/Unload while the socket is still
     * powered. Only an unretired host takes the fault fence below. */
    if(ndis_installed_removed) ndis_installed_removed(p);
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        struct ndis_native *n=adapters[i];
        if(!n || !ndis_host_live(&n->host)) continue;
        bool matches=n->pci.bus==p->bus && n->pci.dev==p->dev && n->pci.fn==p->fn;
        for(unsigned k=0;k<n->member_count;k++) {
            const struct pci_func *m=&n->member[k].pci;
            matches|=m->bus==p->bus && m->dev==p->dev && m->fn==p->fn;
        }
        if(!matches) continue;
        ndis_host_stop(&n->host,"device-removed",0,0,ndis_execution_now());
        klog("[ndis] adapter %02x:%02x.%u removed with its card; host stopped",p->bus,p->dev,p->fn);
    }
}
int ndis_native_bind(struct ndis_native *n,struct task *task,struct ntimage *image,unsigned index,
                      int claim,gen_t claim_gen,const char *owner,uint32_t generation,
                      uint32_t dispatcher,uint32_t stack_top,uint32_t stack_bytes,
                      struct ndis_channel_shared *shared,bool sharing)
{
    if(!n) return 0;
    if(n->pccard && (!n->pccard->present || n->pccard->retained ||
       !pcc_owned(n->pccard->device,n->pccard->generation))) return 0;
    const struct pci_func *p=n->nonpci?&n->pci:pci_get(index);
    if(n->nonpci && (!image || !image->loaded || image->quarantined || !image->platform.user_host ||
       !image->platform.flag_table || !image->platform.flag_table->sealed || !ndis_native_isa_setup(n))) return 0;
    const struct ndis_hardware *q=n->nonpci?&n->isa_hardware:ndis_hardware_resources(image,p);
    if(!n || !task || !q || !owner || !generation || !shared || !n->wake_worker || !n->complete_tx ||
       !ndis_package_admit(image->file,image->hash,n->nonpci?NULL:p,0) ||
       !q->shared_mask || (!n->nonpci && (!p->irq_pin || !pci_irq_routed(p))) ||
       (n->nonpci && (sharing || !ndis_native_isa_range(n,NDIS_CM_IRQ,p->irq_line,1))) ||
       (!n->pccard && !registry_valid(claim,claim_gen)) || stack_bytes<4096 || (stack_bytes&4095) ||
       stack_top<stack_bytes*NDIS_HOST_DEPTH || stack_top>=0xc0000000u) return 0;
    const struct resource *r=n->pccard?NULL:registry_get((unsigned)claim);
    if(!n->pccard && (!r || r->type!=RES_IRQ || r->state!=RS_ACTIVE || r->generation!=claim_gen ||
       r->start!=p->irq_line || r->end!=p->irq_line+1u || !ndis_owner_matches(r->owner,owner))) return 0;
    unsigned slot=0;while(slot<NDIS_HOST_MAX && adapters[slot]) slot++;
    if(slot==NDIS_HOST_MAX || n->host.state!=NDIS_HOST_NEW || n->memory.generation!=generation) return 0;
    /* Round 32 (teams): each member's line claim is the host owner's, its
     * own when its line differs from the host's. */
    for(unsigned k=0;k<n->member_count;k++) {
        struct ndis_native_member *e=&n->member[k];
        const struct resource *line=registry_get((unsigned)e->irq_claim);
        e->own_line=e->pci.irq_line!=p->irq_line;
        if(!e->hardware || !e->hardware->shared_mask || !e->pci.irq_pin || !pci_irq_routed(&e->pci) || !line ||
           line->type!=RES_IRQ || line->state!=RS_ACTIVE || !ndis_owner_matches(line->owner,owner) || line->start!=e->pci.irq_line ||
           line->end!=e->pci.irq_line+1u || !registry_valid(e->irq_claim,e->irq_generation) ||
           (!e->own_line && (e->irq_claim!=claim || e->irq_generation!=claim_gen)) ||
           (e->pci.bus==p->bus && e->pci.dev==p->dev && e->pci.fn==p->fn)) return 0;
    }
    n->pci=*p;n->task=task;n->hardware=q;n->owner=owner;n->irq_claim=claim;n->irq_generation=claim_gen;
    if(n->host.port_count>sizeof(n->host.ports)/sizeof(n->host.ports[0])) return 0;
    n->port_count=n->host.port_count;
    for(unsigned i=0;i<n->host.port_count;i++) {
        if(n->host.ports[i].first>=n->host.ports[i].end || n->host.ports[i].end>65536) return 0;
        for(unsigned j=0;j<i;j++) if(n->host.ports[j].first<n->host.ports[i].end &&
            n->host.ports[i].first<n->host.ports[j].end) return 0;
        const struct resource *port=registry_get((unsigned)n->port_claim[i]);bool found=
            ndis_native_isa_range(n,NDIS_CM_IO,n->host.ports[i].first,n->host.ports[i].end-n->host.ports[i].first);
        for(unsigned f=0;f<=n->member_count;f++) {                     /* round 32: or a team member's BAR */
            const struct pci_func *fp=f?&n->member[f-1].pci:p;const struct ndis_hardware *fq=f?n->member[f-1].hardware:q;
            for(unsigned bar=0;fq && bar<6;bar++) if((fp->bar[bar]&1) && fq->bar_bytes[bar] &&
                n->host.ports[i].first==(fp->bar[bar]&~3u) &&
                n->host.ports[i].end-n->host.ports[i].first==fq->bar_bytes[bar]) found=true;
        }
        if(!found || !port || port->type!=RES_PORT || port->state!=RS_ACTIVE || !(n->pccard?ndis_pccard_claim(n,n->port_claim[i],n->port_generation[i]):ndis_owner_matches(port->owner,owner)) ||
           port->generation!=n->port_generation[i] ||
           (n->pccard?(port->start>n->host.ports[i].first || port->end<n->host.ports[i].end):
             (port->start!=n->host.ports[i].first || port->end!=n->host.ports[i].end)) || !registry_valid(n->port_claim[i],n->port_generation[i])) return 0;
    }
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) if(n->memory.grant[i].admitted && n->memory.grant[i].view.kind==NDIS_HOST_BAR) {
        const struct ndis_user_grant *grant=&n->memory.grant[i];bool found=
            ndis_native_isa_range(n,NDIS_CM_MEM,grant->view.physical,grant->view.bytes);
        for(unsigned f=0;f<=n->member_count;f++) {                     /* round 32: or a team member's BAR */
            const struct pci_func *fp=f?&n->member[f-1].pci:p;const struct ndis_hardware *fq=f?n->member[f-1].hardware:q;
            for(unsigned bar=0;fq && bar<6;bar++) if(!(fp->bar[bar]&1) && fq->bar_bytes[bar] &&
                grant->view.physical==(fp->bar[bar]&~15u) && grant->view.bytes==fq->bar_bytes[bar]) found=true;
        }
        const struct resource *res=registry_get((unsigned)grant->claim);
        if(!found || !res || !(n->pccard?ndis_pccard_claim(n,grant->claim,grant->claim_generation):ndis_owner_matches(res->owner,owner)) || !ndis_user_mapping_owned(&n->memory,&grant->view)) return 0;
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
    if(!ndis_host_init(&n->host,image,generation,&ops,sharing,q->shared_mask,n->nonpci?(uint8_t)(27u-p->irq_line):5u)) return 0;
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
/* fx-ndis round 24 (lead decision 2): the chain of routines on the host's
 * line. The first connection attaches the line to the kernel's IRQ chain
 * and rearms it; later ones join the list in connection order, as
 * KeConnectInterrupt inserts a shared object at the tail of the vector's
 * list. A routine outside the host's executable images is refused. */
int ndis_native_irq_connect(struct ndis_native *n,const struct ndis_native_isr *e)
{
    if(!n || !e || !ndis_host_live(&n->host) || !n->hardware->shared_mask ||
       (!(n->nonpci && !e->service && !e->shared && !e->isr) && !ntimage_executable(n->host.image,e->isr)) ||
       ((!e->service || (e->fullmac && e->dpc)) && !ntimage_executable(n->host.image,e->dpc)) ||
       (e->service && !e->fullmac && e->dpc) || (e->fullmac && !e->service)) return 0;
    unsigned line=e->line?e->line:n->pci.irq_line;
    if(n->nonpci && (!line || line>=16 || !ndis_native_isa_range(n,NDIS_CM_IRQ,line,1))) return 0;
    if(!n->nonpci && line!=n->pci.irq_line) return 0;
    unsigned slot=NDIS_NATIVE_ISRS;bool any=false;
    for(unsigned i=0;i<NDIS_NATIVE_ISRS;i++) {
        const struct ndis_native_isr *c=&n->isrs[i];
        if(!c->live) { if(slot==NDIS_NATIVE_ISRS) slot=i;continue; }
        if(e->service && c->service && c->object==e->object) return 0;
        if(n->nonpci && c->line!=line) continue;
        any=true;
        /* KeConnectInterrupt: chaining needs ShareVector on both and the same Mode. */
        if(!c->shared || !e->shared || c->latched!=e->latched) return 0;
        /* One NDIS entry per adapter (round 32: a team's members each have
         * theirs, told apart by MiniportAdapterContext); objects once. */
        if(e->service?(c->service && c->object==e->object):(!c->service && c->context==e->context)) return 0;
    }
    if(slot==NDIS_NATIVE_ISRS || (any && !(n->nonpci?(n->isa_irq_attached&(1u<<line)):n->irq_attached))) return 0;
    n->isrs[slot]=*e;n->isrs[slot].live=true;n->isrs[slot].line=(uint8_t)line;
    if(any) return 1;
    if(n->pccard?pcc_irq_attach(n->pccard->device,card_interrupt,n,n->owner):irq_chain_add(line,interrupt,n->owner)) {
        n->isrs[slot].live=false;
        ndis_host_stop(&n->host,"irq-registration-failed",0,0,ndis_execution_now());return 0;
    }
    if(line==n->pci.irq_line) n->irq_attached=true;
    if(n->nonpci) n->isa_irq_attached|=(uint16_t)(1u<<line);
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
int ndis_native_irq_bind(struct ndis_native *n,uint32_t isr,uint32_t dpc)
{
    if(!n) return 0;
    bool latched=n->nonpci;
    if(n->nonpci) for(unsigned i=0;i<n->isa.count;i++)
        if(n->isa.item[i].type==NDIS_CM_IRQ && n->isa.item[i].start==n->pci.irq_line)
            latched=!(n->isa.item[i].flags&NDIS_CM_IRQ_LEVEL);
    struct ndis_native_isr e={.isr=isr,.dpc=dpc,.context=n->adapter_context,
        .shared=!n->nonpci || n->miniport.interrupt_shared,.latched=latched};
    return ndis_native_irq_connect(n,&e);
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
int ndis_native_irq_disconnect(struct ndis_native *n,bool service,uint32_t key)
{
    if(!n || !ndis_host_live(&n->host) || !n->irq_attached || n->isr_callback || n->dpc_callback || n->host.irq_pending) return 0;
    unsigned found=NDIS_NATIVE_ISRS,live=0;
    for(unsigned i=0;i<NDIS_NATIVE_ISRS;i++) if(n->isrs[i].live) {
        live++;
        if(n->isrs[i].service==service && (service?n->isrs[i].object==key:
           (key?n->isrs[i].isr==key:n->isrs[i].context==n->adapter_context))) found=i;   /* round 32: the first adapter's */
    }
    if(found==NDIS_NATIVE_ISRS) return 0;
    unsigned line=n->isrs[found].line;
    if(n->nonpci) {
        live=0;for(unsigned i=0;i<NDIS_NATIVE_ISRS;i++) if(n->isrs[i].live && n->isrs[i].line==line) live++;
    }
    if(live==1) {
        if(!n->hardware->mask(n,true)) return 0;
        if(n->pccard) pcc_irq_detach(n->pccard->device,n);
        else if(irq_chain_remove(line,interrupt,n->owner)) return 0;
    }
    n->isrs[found].live=false;
    if(live==1) {
        if(line==n->pci.irq_line) n->irq_attached=false;
        if(n->nonpci) n->isa_irq_attached&=(uint16_t)~(1u<<line);
    }
    return 1;
}
int ndis_native_irq_unbind(struct ndis_native *n) { return ndis_native_irq_disconnect(n,false,0); }
int ndis_native_enqueue(struct ndis_native *n,enum ndis_host_kind kind,uint32_t address,
                         unsigned argc,const uint32_t *args,uint64_t now,uint32_t *token)
{
    if(!n || !ndis_host_live(&n->host) || argc>9 || (argc && !args)) return 0;
    uint32_t flags=irq_save();unsigned slot=0;
    while(slot<NDIS_RING_SLOTS && (n->callback_token[slot] || n->result_token[slot])) slot++;
    if(slot==NDIS_RING_SLOTS) { irq_restore(flags);return 0; }
    uint32_t *vector=n->channel.shared->callback[slot];vector[0]=argc;
    n->register_callback[slot]=false;
    for(unsigned i=0;i<argc;i++) vector[i+1]=args[i];
    uint32_t id=0;
    int ok=ndis_host_enqueue(&n->host,kind,address,n->shared_address+
        offsetof(struct ndis_channel_shared,callback)+slot*(uint32_t)sizeof(n->channel.shared->callback[0]),now,&id);
    if(ok) { n->callback_token[slot]=id;if(token) *token=id; }
    irq_restore(flags);return ok;
}
int ndis_native_enqueue_registers(struct ndis_native *n,uint32_t address,
                                  const struct ndis_register_callback *registers,uint64_t now,uint32_t *token)
{
    if(!n || !registers) return 0;
    uint32_t flags=irq_save(),id=0;
    int ok=ndis_native_enqueue(n,NDIS_HOST_LIFECYCLE,address,0,NULL,now,&id);
    if(ok) {
        unsigned slot=0;while(slot<NDIS_RING_SLOTS && n->callback_token[slot]!=id) slot++;
        n->callback_registers[slot]=*registers;n->register_callback[slot]=true;
        if(token) *token=id;
    }
    irq_restore(flags);return ok;
}
/* fx-ndis round 24: a delivery starts at the first connected routine. */
static bool isr_begin(struct ndis_native *n)
{
    n->isr_at=0;n->dpc_owed=0;n->isr_any=n->isr_pass=false;
    if(n->nonpci) {
        n->isa_irq_active=0;
        for(unsigned line=1;line<16;line++) if(n->isa_irq_pending&(1u<<line)) { n->isa_irq_active=(uint8_t)line;break; }
    }
    while(n->isr_at<NDIS_NATIVE_ISRS && (!n->isrs[n->isr_at].live ||
          (n->nonpci && n->isrs[n->isr_at].line!=n->isa_irq_active))) n->isr_at++;
    return n->isr_at<NDIS_NATIVE_ISRS;
}
static int isr_enqueue(struct ndis_native *n,uint64_t now)
{
    const struct ndis_native_isr *e=&n->isrs[n->isr_at];
    if(n->nonpci) n->host.dirql=e->dirql?e->dirql:(uint8_t)(27u-e->line);
    if(!e->service && !e->isr) {
        /* NdisMRegisterInterrupt(RequestIsr=FALSE) on an exclusive ISA
         * line: NDIS queues HandleInterrupt without a MiniportISR call. */
        n->isr_callback=UINT32_MAX;
        return ndis_native_isr_result(n,n->host.generation,n->irq_delivery,true,true,now);
    }
    n->channel.shared->irq_result[0]=n->channel.shared->irq_result[1]=0;
    uint32_t args[3]={n->shared_address+offsetof(struct ndis_channel_shared,irq_result),
        n->shared_address+offsetof(struct ndis_channel_shared,irq_result)+4,e->context};
    /* Round 23: a KSERVICE_ROUTINE takes (Interrupt, ServiceContext). */
    if(e->service) { args[0]=e->object;args[1]=e->context; }
    if(e->fullmac) args[0]=e->context;
    return ndis_native_enqueue(n,NDIS_HOST_ISR,e->isr,e->fullmac?1:e->service?2:3,args,now,&n->isr_callback);
}
static int dpc_next(struct ndis_native *n,uint64_t now)
{
    unsigned i=0;while(!(n->dpc_owed&(1u<<i))) i++;
    n->dpc_owed&=(uint8_t)~(1u<<i);
    uint32_t args[1]={n->isrs[i].context};
    /* The 5 ms ISR phase has completed; the separate DPC phase owns its
     * 50 ms budget. The outer callback's deadline is unchanged. */
    if(!n->dpc_phase) {
        n->dpc_phase=true;n->host.irq_deadline=now>UINT64_MAX-50000?UINT64_MAX:now+50000;
    }
    return ndis_native_enqueue(n,NDIS_HOST_DPC,n->isrs[i].dpc,1,args,now,&n->dpc_callback);
}
void ndis_native_poll(struct ndis_native *n)
{
    if(!n) return;
    const struct ndis_vxd_provider *provider=n->memory.vxd_provider;
    if(provider && provider->poll && provider->generation==n->host.generation && ndis_host_live(&n->host))
        provider->poll(provider->context,provider->generation);
    if(n->host.nt && n->miniport.power_phase != 4) ndis_nt_poll(n->host.nt);
    if(n->fullmac) ndis_native_fullmac_poll(n);
    else if(n->ndis.miniport) ndis_mp_poll(&n->miniport);
    if(!n->fullmac && !n->system_shutdown_issued && n->upper.live && ndis_host_live(&n->host)) ndis_upper_poll(&n->upper);
    if(n->ndis.binding && ndis_host_live(&n->host)) (void)ndis_bind_poll(n->ndis.binding);   /* round 29 */
    if(n->miniport.power_phase==4) return;
    /* fx-ndis round 33 (agent C): a member driver whose DriverEntry failed joins them. */
    if(!n->system_shutdown_issued && ndis_host_live(&n->host)) ndis_native_member_drivers_poll(n);
    /* fx-ndis round 32 (agent G): held driver images (native_ndis.c). */
    if(ndis_host_live(&n->host)) (void)ndis_native_held_poll(n,ndis_execution_now());
    if(n->detach_pending && !n->pccard) {
        int rc=irq_chain_remove(n->pci.irq_line,interrupt,n->owner);
        if(!rc) {
            n->detach_pending=n->irq_attached=false;
            if(n->nonpci) n->isa_irq_attached&=(uint16_t)~(1u<<n->pci.irq_line);
        }
    }
    for(unsigned line=1;n->nonpci && line<16;line++) if((n->isa_irq_detach&(1u<<line)) &&
        !irq_chain_remove(line,interrupt,n->owner)) {
        n->isa_irq_detach&=(uint16_t)~(1u<<line);n->isa_irq_attached&=(uint16_t)~(1u<<line);
    }
    for(unsigned k=0;k<n->member_count;k++) if(n->member[k].detach_pending &&       /* round 32 */
        !irq_chain_remove(n->member[k].pci.irq_line,interrupt,n->owner)) n->member[k].detach_pending=n->member[k].line_attached=false;
    if(!ndis_host_live(&n->host) || !n->host.irq_pending || n->isr_callback || n->dpc_callback) return;
    uint32_t flags=irq_save();
    if(n->irq_delivery!=n->host.irq_token) {
        n->irq_delivery=n->host.irq_token;n->irq_accounted=true;n->dpc_phase=false;
    }
    if(!isr_begin(n) || !isr_enqueue(n,ndis_execution_now())) ndis_host_stop(&n->host,"isr-queue-full",0,0,ndis_execution_now());
    irq_restore(flags);
}
/* One routine's result advances the chain (ReactOS KiChainedDispatch):
 * level-sensitive ends at the first recognition; latched walks on and passes
 * again while a pass recognised. At the end the kernel's shared-line
 * accounting learns whether any routine recognised it, the owed DPCs run,
 * then the line is rearmed. A DPC request without recognition, or from a
 * KSERVICE routine, is invalid. */
int ndis_native_isr_result(struct ndis_native *n,uint32_t generation,uint32_t delivery,
                            bool recognized,bool queue_dpc,uint64_t now)
{
    if(!n || !ndis_host_live(&n->host) || generation!=n->host.generation ||
       delivery!=n->irq_delivery || !n->host.irq_pending || !n->isr_callback || n->isr_at>=NDIS_NATIVE_ISRS) return 0;
    const struct ndis_native_isr *e=&n->isrs[n->isr_at];
    if(!e->live || (queue_dpc && (!recognized || (e->service && !e->fullmac)))) return 0;
    n->isr_callback=0;
    if(recognized) n->isr_any=n->isr_pass=true;
    if(queue_dpc) n->dpc_owed|=(uint8_t)(1u<<n->isr_at);
    bool done=recognized && (!e->latched || (!e->service && !e->isr));
    if(!done) {
        unsigned next=n->isr_at+1u;
        while(next<NDIS_NATIVE_ISRS && (!n->isrs[next].live ||
              (n->nonpci && n->isrs[next].line!=n->isa_irq_active))) next++;
        if(next<NDIS_NATIVE_ISRS) n->isr_at=(uint8_t)next;
        else if(!e->latched || !n->isr_pass) done=true;
        else { bool any=n->isr_any;uint8_t owed=n->dpc_owed;(void)isr_begin(n);n->isr_any=any;n->dpc_owed=owed; }
    }
    if(!done) return isr_enqueue(n,now);
    if(!n->irq_accounted && !irq_chain_resolve_pending(n->pci.irq_line,n->irq_claim,n->irq_generation,delivery,n->isr_any)) return 0;
    n->irq_accounted=true;
    for(unsigned k=0;n->nonpci && k<n->isa.count;k++) if(n->isa.item[k].type==NDIS_CM_IRQ) {
        unsigned line=n->isa.item[k].start;
        if(line!=n->isa_irq_active || !(n->isa_irq_pending&(1u<<line))) continue;
        if(!n->pccard && !irq_chain_resolve_pending(line,n->isa_claims.handle[k],n->isa_claims.generation[k],delivery,n->isr_any)) return 0;
        n->isa_irq_pending&=(uint16_t)~(1u<<line);
    }
    if(n->nonpci && n->isa_irq_pending) {
        uint8_t owed=n->dpc_owed;
        if(!isr_begin(n)) return 0;
        n->dpc_owed=owed;return isr_enqueue(n,now);
    }
    for(unsigned k=0;k<n->member_count;k++) {                          /* round 32: members' own lines */
        struct ndis_native_member *m=&n->member[k];
        if(!m->line_pending) continue;
        if(!irq_chain_resolve_pending(m->pci.irq_line,m->irq_claim,m->irq_generation,m->line_delivery,n->isr_any)) return 0;
        m->line_pending=false;
    }
    if(n->dpc_owed) return dpc_next(n,now);
    return ndis_host_rearm(&n->host,generation,delivery,now);
}
void ndis_native_callback_result(struct ndis_native *n,const struct ndis_host_event *e,uint32_t result)
{
    (void)result;
    if(!n || !e || !ndis_host_live(&n->host)) return;
    unsigned slot=0;while(slot<NDIS_RING_SLOTS && n->callback_token[slot]!=e->token) slot++;
    if(slot==NDIS_RING_SLOTS) { ndis_host_stop(&n->host,"unknown-native-callback",0,e->address,ndis_execution_now());return; }
    n->register_callback[slot]=false;
    n->callback_token[slot]=0;
    /* Void NT DPC, work item or callback notification: no result slot. */
    if(n->host.nt && ndis_nt_void_done(n->host.nt,e->token)) return;
    if(e->token==n->isr_callback) {
        uint32_t recognized=__atomic_load_n(&n->channel.shared->irq_result[0],__ATOMIC_ACQUIRE);
        uint32_t queue=__atomic_load_n(&n->channel.shared->irq_result[1],__ATOMIC_ACQUIRE);
        /* Round 23: a KSERVICE_ROUTINE returns its BOOLEAN in AL. */
        if(n->isr_at<NDIS_NATIVE_ISRS && n->isrs[n->isr_at].service) {
            recognized=(result&0xffu)!=0;
            queue=recognized && n->isrs[n->isr_at].fullmac && n->isrs[n->isr_at].dpc;
        }
        if(recognized>1 || queue>1 || !ndis_native_isr_result(n,e->generation,n->irq_delivery,
              recognized!=0,queue!=0,ndis_execution_now()))
            ndis_host_stop(&n->host,"invalid-isr-result",0,e->address,ndis_execution_now());
    } else if(e->token==n->dpc_callback) {
        n->dpc_callback=0;
        if(n->dpc_owed?!dpc_next(n,ndis_execution_now()):!ndis_host_rearm(&n->host,e->generation,n->irq_delivery,ndis_execution_now()))
            ndis_host_stop(&n->host,"invalid-dpc-rearm",0,e->address,ndis_execution_now());
    } else { n->result_token[slot]=e->token;n->result[slot]=result;wake_worker(n); }
}
static bool quiescent(void *ctx)
{
    struct ndis_native *n=ctx;
    return n->task && n->task->state==T_BLOCKED && !n->host.depth && !n->retained;
}
static bool isa_released_idle(int handle,gen_t generation)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        const struct ndis_native *n=adapters[i];
        if(!n || !n->nonpci || !n->host.orderly || n->host.state!=NDIS_HOST_FENCING ||
           !n->host.idle_proved || n->host.depth || n->host.syscall_active ||
           n->irq_attached || n->isa_irq_attached || n->retained || n->task) continue;
        for(const struct ndis_isa_restore_guard *g=n->isa_restore_guard;g;g=g->next)
            if(g->handle==handle && g->generation==generation) return true;
        for(unsigned k=0;k<n->isa_claims.count;k++)
            if(n->isa_claims.handle[k]==handle && n->isa_claims.generation[k]==generation) return true;
    }
    return false;
}
static bool pci_released_idle(int handle,gen_t generation)
{
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        const struct ndis_native *n=adapters[i];
        if(!n || n->nonpci || !n->host.orderly || n->host.state!=NDIS_HOST_FENCING ||
           !n->host.idle_proved || n->task || n->retained || n->memory.retained ||
           n->host.depth || n->host.syscall_active || n->irq_attached || n->detach_pending) continue;
        bool attached=false;
        for(unsigned k=0;k<n->member_count;k++) attached|=n->member[k].line_attached || n->member[k].detach_pending;
        if(attached) continue;
        if(n->irq_claim==handle && n->irq_generation==generation) return true;
        for(unsigned k=0;k<n->member_count;k++)
            if(n->member[k].own_line && n->member[k].irq_claim==handle && n->member[k].irq_generation==generation) return true;
        for(unsigned k=0;k<n->port_count;k++)
            if(n->port_claim[k]==handle && n->port_generation[k]==generation) return true;
        for(unsigned k=0;k<NDIS_HOST_MAPS;k++) {
            const struct ndis_user_grant *g=&n->memory.grant[k];
            if(g->admitted && g->view.kind==NDIS_HOST_BAR && g->claim==handle && g->claim_generation==generation) return true;
        }
    }
    return false;
}
static int pci_release_claim(int handle,gen_t generation)
{
    const struct resource *r=handle>=0?registry_get((unsigned)handle):NULL;
    if(!r || r->generation!=generation) return -EIO;
    /* A line or BAR can occur in more than one native view. */
    if(r->state==RS_RELEASED) return 0;
    if(r->state==RS_ACTIVE && registry_quiesce(handle,generation,pci_released_idle)) return -EIO;
    return registry_release(handle,generation);
}
static int pci_release_claims(struct ndis_native *n)
{
    if(pci_release_claim(n->irq_claim,n->irq_generation)) return -EIO;
    for(unsigned k=0;k<n->member_count;k++)
        if(n->member[k].own_line && pci_release_claim(n->member[k].irq_claim,n->member[k].irq_generation)) return -EIO;
    for(unsigned k=0;k<n->port_count;k++)
        if(pci_release_claim(n->port_claim[k],n->port_generation[k])) return -EIO;
    for(unsigned k=0;k<NDIS_HOST_MAPS;k++) {
        const struct ndis_user_grant *g=&n->memory.grant[k];
        if(g->admitted && g->view.kind==NDIS_HOST_BAR && pci_release_claim(g->claim,g->claim_generation)) return -EIO;
    }
    return 0;
}
/* A successful Halt/Unload does not itself authorize reuse. Only this
 * trusted worker path can retire entered ISA images: the PIC/8237 fence,
 * no executing callback, no user mappings, and enumerator restoration all
 * precede registry idle proofs. Fault stops continue to retain everything. */
int ndis_native_stop(struct ndis_native *n,const char *why)
{
    if(!n) return -EINVAL;
    const struct ndis_vxd_provider *p=n->memory.vxd_provider;
    if(n->host.state==NDIS_HOST_STOPPED) return 0;
    if(p && (!p->generation || p->generation!=n->memory.generation ||
       p->generation!=(n->host.orderly?n->host.retired_generation:n->host.generation))) return -EIO;
    if(n->host.orderly && n->host.state==NDIS_HOST_FENCING && n->orderly_waiting_drain) {
        if(!n->task || n->task==g_current || n->task->state!=T_BLOCKED || n->host.depth || n->host.syscall_active) return -EAGAIN;
        const int e=p && p->cleanup?p->cleanup(p->context,p->generation):0;
        if(e && e!=-EAGAIN) goto failed;
        if(e || (p && p->drained && !p->drained(p->context,p->generation))) return -EAGAIN;
        n->orderly_waiting_drain=false;
        goto provider_drained;
    }
    if(!ndis_host_live(&n->host) || n->retained) return -EIO;
    if(!n->task || n->task==g_current || n->task->state!=T_BLOCKED || n->host.depth || n->host.syscall_active) return -EAGAIN;
    for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) if(n->held[i].live) return -EBUSY;
    for(unsigned i=0;i<n->unload_walk.count;i++) if(n->unload_walk.kept[i]) return -EBUSY;
    if(!n->nonpci) {
        const int e=ndis_native_unload(n,ndis_execution_now());
        if(e) return e;
    }
    uint32_t f=irq_save();
    n->host.orderly=true;n->host.state=NDIS_HOST_FENCING;
    n->host.retired_generation=n->host.generation;n->host.generation=0;
    if(p && p->generation==n->host.retired_generation && p->revoke) p->revoke(p->context,p->generation);
    n->host.port_count=0;irq_restore(f);
    if(n->nonpci) n->host.idle_proved=n->hardware && n->hardware->stop(n);
    else {
        uint16_t before,after;
        /* Returned Halt/Unload, then independent command readback. The
         * fault fence deliberately cannot make this orderly proof. */
        n->host.idle_proved=ndis_pci_disable(&n->pci,&before,&after);
        for(unsigned k=0;k<n->member_count;k++)
            n->host.idle_proved=ndis_pci_disable(&n->member[k].pci,&before,&after) && n->host.idle_proved;
    }
    if(!n->host.idle_proved) goto failed;
    for(unsigned i=0;i<NDIS_NATIVE_ISRS;i++) n->isrs[i].live=false;
    if(n->pccard && n->irq_attached) { pcc_irq_detach(n->pccard->device,n);n->irq_attached=false;n->isa_irq_attached=0; }
    if(!n->nonpci && n->irq_attached) {
        int e=irq_chain_remove(n->pci.irq_line,interrupt,n->owner);
        if(e && e!=-ENOENT) goto failed;
        n->irq_attached=false;
    }
    for(unsigned k=0;k<n->member_count;k++) if(n->member[k].line_attached) {
        int e=irq_chain_remove(n->member[k].pci.irq_line,interrupt,n->owner);
        if(e && e!=-ENOENT) goto failed;
        n->member[k].line_attached=n->member[k].detach_pending=false;
    }
    for(unsigned line=1;line<16;line++) if(n->isa_irq_attached&(1u<<line)) {
        int e=irq_chain_remove(line,interrupt,n->owner);
        if(e && e!=-ENOENT) goto failed;
        n->isa_irq_attached&=(uint16_t)~(1u<<line);
    }
    n->irq_attached=n->detach_pending=false;n->isa_irq_detach=0;
    if(p && p->cleanup) {
        const int e=p->cleanup(p->context,p->generation);
        if(e && e!=-EAGAIN) goto failed;
        if(e) { n->orderly_waiting_drain=true;return -EAGAIN; }
    }
    if(p && p->drained && !p->drained(p->context,p->generation)) {
        n->orderly_waiting_drain=true;return -EAGAIN;
    }
provider_drained:
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) if(n->host.mappings[i].live) {
        if(map(n,&n->host.mappings[i],false)) goto failed;
        n->host.mappings[i].live=false;
    }
    n->host.count=n->host.depth=0;n->host.irq_pending=false;
    ndis_nt_services_stop(&n->services);ndis_nt_stop(&n->nt);
    ndis_channel_stop(&n->channel,-1);
    /* Restoring an initially active enumerator tuple may otherwise
     * reactivate an old IRQ/DMA channel after its pins have been freed.
     * Restore it disabled, fence both tuples again, and only then unpin. */
    if(n->nonpci && !n->pccard) {
        struct ndis_cm_assignment original;
        if(ndis_isa_restore_reserve(&n->isa_id,n->owner,&n->isa_claims,&original,&n->isa_restore_guard) ||
           !isa_original_fence(n,&original) || ndis_isa_restore(&n->isa_id) ||
           !isa_original_fence(n,&original) || !n->hardware->stop(n)) goto failed;
    }
    ndis_sysdma_stop(&n->sysdma,false);
    for(unsigned i=0;i<NDIS_SYSDMA_CHANNELS;i++) if(n->sysdma_pin[i].pages) goto failed;
    for(unsigned i=0;i<NDIS_NT_MAP_POOL;i++) if(n->nt.dma[i].active) {
        if(!mm_unpin || mm_unpin(&n->nt.dma[i].pin,n->memory.generation)) goto failed;
        n->nt.dma[i].active=false;
    }
    for(unsigned i=0;i<16;i++) if(n->ndis.shared[i].live) {
        if(!mm_unpin || mm_unpin(&n->ndis.shared[i].pin,n->memory.generation)) goto failed;
        n->ndis.shared[i].live=false;
    }
    ndis_native_fullmac_release(n);
    if(n->upper.live) ndis_upper_release(&n->upper);
    n->host.image->entered=false;
    for(unsigned i=0;i<n->module_count;i++) if(n->modules[i]) n->modules[i]->image.entered=false;
    /* Remove the timer's task registration before discard kills that task.
     * It must not turn this proved orderly shutdown into a host-exit fault. */
    ndis_user_reaped(n->task);
    if(!ndis_native_discard(n) || n->memory.retained) goto failed;
    if(n->pccard) {
        if(ndis_pccard_cleanup(n->pccard)) goto failed;
    } else if(n->nonpci) {
        if(ndis_isa_release(&n->isa_claims,isa_released_idle)) goto failed;
        if(ndis_isa_restore_release(&n->isa_restore_guard,isa_released_idle)) goto failed;
        ndis_isa_stopped(&n->isa_id);
    } else {
        if(pci_release_claims(n)) goto failed;
        ndis_hardware_retire(&n->pci,n->hardware);
        for(unsigned k=0;k<n->member_count;k++) ndis_hardware_retire(&n->member[k].pci,n->member[k].hardware);
    }
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(adapters[i]==n) adapters[i]=NULL;
    n->host.orderly=false;n->host.state=NDIS_HOST_STOPPED;
    return 0;
failed:
    (void)why;
    n->orderly_waiting_drain=false;
    if(n->nonpci && !n->pccard) ndis_isa_restore_quarantine(n->isa_restore_guard);
    n->host.orderly=false;n->host.state=NDIS_HOST_LIVE;
    n->host.generation=n->host.retired_generation;
    ndis_host_stop(&n->host,n->nonpci?"isa-orderly-release-failed":"pci-orderly-release-failed",0,0,ndis_execution_now());
    return -EIO;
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
    const struct ndis_vxd_provider *p=n->memory.vxd_provider;
    if(p && (!p->generation || (n->memory.generation && p->generation!=n->memory.generation))) return 0;
    if(p && ndis_host_live(&n->host)) return 0;
    if(p && (n->host.depth || n->host.syscall_active || (n->task && n->task==g_current) ||
       (n->task && n->task->state!=T_BLOCKED && n->task->state!=T_DEAD && n->task->state!=T_ZOMBIE))) return 0;
    if(p && p->revoke) p->revoke(p->context,p->generation);
    if(p && p->cleanup && p->cleanup(p->context,p->generation)) return 0;
    if(p && p->drained && !p->drained(p->context,p->generation)) return 0;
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
    while(n->module_count) {                       /* round 24: export drivers, importers first */
        struct ndis_native_module *m=n->modules[n->module_count-1];
        if(m && m->image.loaded && !ntimage_unload(&m->image)) return 0;
        n->modules[--n->module_count]=0;
    }
    n->module_set=(struct ndis_module_set){0};
    memset(n->module_unload,0,sizeof(n->module_unload));(void)ndis_unload_walk_init(&n->unload_walk,0);n->unload_phase=0;
    memset(n->held,0,sizeof(n->held));memset(&n->held_release,0,sizeof(n->held_release));   /* round 32 (agent G) */
    /* A revoked/drained VM lease is released after every image/runtime
     * borrower, while its AS still exists for exact alias withdrawal. */
    if(n->system_vm) {
        if(p && p->release && !p->release(p->context,p->generation)) return 0;
        n->memory.vxd_provider=NULL;
        if(!ndis_system_vm_native_release || !ndis_system_vm_native_release(n)) { n->retained=true;return 0; }
        p=NULL;
    }
    if(n->task) { task_kill(n->task,-1);n->task=0; }
    if(p && p->release && !p->release(p->context,p->generation)) return 0;
    n->memory.vxd_provider=NULL;
    return 1;
}
/* fx-ndis round 25: one import edge of the unload walk (an image importing
 * one of the host's export drivers; modules the host's export table
 * provides are not part of it). */
struct import_edge { struct ndis_native *n;unsigned image; };
static int import_edge(void *ctx,const char *module)
{
    struct import_edge *e=ctx;char name[NDIS_MODULE_NAME];
    if(!ndis_module_name(module,name)) return 0;
    for(unsigned j=0;j<e->n->module_count;j++)
        if(e->n->modules[j] && !strncmp(e->n->modules[j]->name,name,NDIS_MODULE_NAME)) return ndis_unload_walk_import(&e->n->unload_walk,e->image,j);
    return 1;
}
int ndis_native_prepare(struct ndis_native *n,struct ntimage *image,const void *file,uint32_t bytes,
                         const char *name,uint32_t generation,uint32_t reserved_bytes,
                         uint32_t image_base,uint32_t runtime_base,
                         const struct ndis_native_module_source *modules,unsigned module_count)
{
    extern const uint8_t ndis_dispatch_start[],ndis_dispatch_end[],ndis_dispatch_return[];
    uint32_t dispatch_bytes=(uint32_t)(ndis_dispatch_end-ndis_dispatch_start);
    const uint32_t stacks=NDIS_DISPATCH_STACKS;
    const uint32_t runtime_bytes=NDIS_RUNTIME_FIXED+stacks+PAGE_ALIGN_UP(sizeof(struct ndis_channel_shared))+NT_POOL_BYTES;
    const uint32_t metadata_bytes=PAGE_ALIGN_UP(sizeof(*n)+sizeof(struct ndis_flag_table)+sizeof(struct ndis_flag_workspace));
    /* Validate the installed package before task/image allocation. Reservation
     * is supplied by the F6 owner; this function never increases it. */
    if(!n || !image || !file || !bytes || bytes>NDIS_IMAGE_LIMIT || !generation ||
       n->task || n->runtime_physical || n->memory.physical || !mm_pin || !mm_unpin || !mm_pin_valid ||
       !reserved_bytes || reserved_bytes>NDIS_IMAGE_LIMIT || reserved_bytes<=runtime_bytes+metadata_bytes ||
       (runtime_base&4095) || runtime_base<0x10000 || runtime_base>=0xc0000000 ||
       runtime_bytes>0xc0000000-runtime_base || dispatch_bytes>256 || module_count>=NDIS_HOST_MODULES ||
       (module_count && !modules) || n->module_count ||
       image_base+NDIS_MODULE_OFFSET+module_count*NDIS_MODULE_STRIDE>runtime_base) return 0;
    if(n->memory.vxd_provider && n->memory.vxd_provider->generation!=generation) return 0;
    uint8_t source_hash[32]; sha256(file,bytes,source_hash);
    if(!ndis_package_admit(name,source_hash,0,0)) return 0;
    struct task *t=task_create_user(name,P_DEVICE,runtime_base,runtime_base+NDIS_RUNTIME_FIXED+stacks,0,0,0);
    if(!t) return 0;
    n->task=t;n->host.image=image;
    n->memory.as=&t->as;n->memory.generation=generation;n->memory.execution_base=image_base;
    n->memory.reserved_bytes=reserved_bytes-runtime_bytes-metadata_bytes;n->memory.context=n;n->memory.quiescent=quiescent;
    if(le_is(file,bytes)) {
        uint32_t before=ndis_net_resident_pages();
        if(!ndis_system_vm_native_prepare || !ndis_system_vm_native_prepare(n)) goto failed;
        uint32_t after=ndis_net_resident_pages(),charged=after>before?(after-before)*4096u:0;
        if(charged>n->memory.reserved_bytes) goto failed;
        n->memory.reserved_bytes-=charged;
    }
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
    for(uint32_t at=0;at<NDIS_RUNTIME_FIXED;at+=4096)
        if(as_seal_borrowed(&t->as,runtime_base+at,n->runtime_physical+at)) goto failed;
    /* fx-ndis round 24: the export drivers first, dependencies first (the
     * order the plan gives), each against the modules already loaded; the
     * driver's pages are what the modules leave of the reservation. */
    n->module_set=(struct ndis_module_set){0};
    for(unsigned i=0;i<module_count;i++) {
        struct ndis_native_module *m=modules[i].module;
        if(!m || !modules[i].file || !modules[i].bytes || !ndis_module_name(modules[i].name,m->name)) goto failed;
        m->memory=(struct ndis_user_memory){.as=&t->as,.exports=n->nt_exports,.export_count=n->memory.export_count,
            .generation=generation,.execution_base=image_base+NDIS_MODULE_OFFSET+i*NDIS_MODULE_STRIDE,
            .reserved_bytes=n->memory.reserved_bytes,.quiescent=quiescent,.context=n,
            .flag_table=&m->flags,.flag_workspace=n->memory.flag_workspace,.vxd_provider=n->memory.vxd_provider};
        struct ntimage_platform mp;ntimage_user_platform(&mp,&m->memory);mp.modules=&n->module_set;
        n->modules[n->module_count++]=m;
        if(!ntimage_load(&m->image,modules[i].file,modules[i].bytes,m->name,&mp) ||
           !ndis_module_add(&n->module_set,&m->image,m->name) || m->memory.bytes>n->memory.reserved_bytes) goto failed;
        n->memory.reserved_bytes-=m->memory.bytes;
    }
    struct ntimage_platform platform;ntimage_user_platform(&platform,&n->memory);
    /* Round 32: always the host's module set (empty without export
     * drivers), so images loaded later into the running host are found by
     * address and as executable code like the ones loaded here. */
    platform.modules=&n->module_set;
    if(!ntimage_load(image,file,bytes,name,&platform)) goto failed;
    if(image_base<runtime_base+runtime_bytes && runtime_base<image_base+image->pe.size) goto failed;
    /* fx-ndis round 25: the unload walk's import graph (the driver is image
     * module_count) and each export driver's DllUnload. */
    if(!ndis_unload_walk_init(&n->unload_walk,module_count)) goto failed;
    for(unsigned i=0;i<=module_count;i++) {
        struct import_edge e={n,i};
        if(i<module_count) n->module_unload[i]=ntimage_dll_unload(&n->modules[i]->image);
        if(!ntimage_dependencies(i<module_count?modules[i].file:file,i<module_count?modules[i].bytes:bytes,import_edge,&e)) goto failed;
    }
    n->unload_phase=0;
    n->host.dispatcher=runtime_base;n->host.stack_bytes=NDIS_DISPATCH_STACK_BYTES;
    n->host.dispatcher_return=runtime_base+(uint32_t)(ndis_dispatch_return-ndis_dispatch_start);
    for(unsigned i=0;i<NDIS_HOST_DEPTH;i++)
        n->host.dispatch_stack[i]=runtime_base+NDIS_RUNTIME_FIXED+(i+1)*NDIS_DISPATCH_STACK_BYTES;
    n->shared_address=runtime_base+NDIS_RUNTIME_FIXED+stacks;
    return 1;
failed:
    (void)ndis_native_discard(n);return 0;
}

/* ---- fx-ndis round 32 (hot binding): images into and out of a running host (native.h) ---- */
bool ndis_native_quiescent(struct ndis_native *n) { return n && quiescent(n); }
static int module_slot(struct ndis_native *n)
{
    for(unsigned i=0;i<n->module_count;i++) if(!n->modules[i]) return (int)i;
    if(n->module_count>=NDIS_HOST_MODULES-1u) return -1;
    return (int)n->module_count;
}
static void module_drop(struct ndis_native *n,unsigned i)
{
    struct ndis_native_module *m=n->modules[i];
    unsigned at=0;
    for(unsigned k=0;k<n->module_set.count;k++)
        if(n->module_set.module[k].image!=&m->image) n->module_set.module[at++]=n->module_set.module[k];
    for(unsigned k=at;k<n->module_set.count;k++) memset(&n->module_set.module[k],0,sizeof(n->module_set.module[k]));
    n->module_set.count=at;
    n->modules[i]=0;n->module_unload[i]=0;          /* an empty slot: the next load may take it */
}
int ndis_native_module_unload(struct ndis_native *n,unsigned i)
{
    if(!n || i>=n->module_count || !n->modules[i] || n->retained || !quiescent(n)) return 0;
    struct ndis_native_module *m=n->modules[i];
    if(i<n->unload_walk.count && (n->unload_walk.started || n->unload_walk.load_count[i])) return 0;   /* still imported */
    const uint32_t bytes=m->memory.bytes;
    if(m->image.loaded && !ntimage_unload(&m->image)) return 0;
    if(m->memory.retained) { n->retained=true;return 0; }                /* a page could not be revoked */
    if(i<n->unload_walk.count && !ndis_unload_walk_clear(&n->unload_walk,i)) return 0;
    module_drop(n,i);
    n->memory.reserved_bytes+=bytes;
    return 1;
}
int ndis_native_modules_load(struct ndis_native *n,const struct ndis_native_module_source *sources,unsigned count,uint32_t budget,
                             unsigned *index)
{
    /* fx-ndis round 32 (agent G): a held image's release in progress ends
     * first (the walk graph grows only when idle); each of its routines is
     * bounded by NDIS_UNLOAD_BOUND_US, and so is this wait. */
    for(unsigned spin=0;n && ndis_native_held_busy(n) && ndis_host_live(&n->host);spin++) {
        if(spin>(NDIS_HOST_MODULES+2u)*(NDIS_UNLOAD_BOUND_US/1000u+1u) || ndis_native_held_poll(n,ndis_execution_now())==-EIO) return 0;
        if(ndis_native_held_busy(n)) task_sleep_ms(1);
    }
    if(!n || !n->task || !sources || !count || !index || count>NDIS_HOST_MODULES || n->retained || !quiescent(n) ||
       !n->host.image || !n->host.image->loaded || n->unload_walk.started) return 0;
    /* fx-ndis round 32 (agent G): an image still held by its device objects
     * is loaded: IopLoadDriver answers STATUS_IMAGE_ALREADY_LOADED for its
     * driver until the driver object goes (ReactOS 0.4.15 io/iomgr/driver.c). */
    for(unsigned k=0;k<count;k++) {
        char name[NDIS_MODULE_NAME];
        if(!ndis_module_name(sources[k].name,name)) return 0;
        for(unsigned e=0;e<NDIS_BIND_PROTOCOLS;e++) {
            const int m=n->held[e].live?n->held[e].module:-1;
            if(m>=0 && (unsigned)m<n->module_count && n->modules[m] && !strncmp(n->modules[m]->name,name,NDIS_MODULE_NAME)) {
                klog("[ndis] %s: %s is still loaded (held by device objects): not loaded again until it unloads",
                     n->owner?n->owner:"ndis",name);
                return 0;
            }
        }
    }
    unsigned loaded=0;
    for(;loaded<count;loaded++) {
        const struct ndis_native_module_source *source=&sources[loaded];
        struct ndis_native_module *m=source->module;
        int slot=module_slot(n);
        const uint32_t image_base=n->memory.execution_base;
        if(slot<0 || !m || !source->file || !source->bytes || source->bytes>NDIS_IMAGE_LIMIT ||
           image_base+NDIS_MODULE_OFFSET+((uint32_t)slot+1u)*NDIS_MODULE_STRIDE>n->runtime_base) break;
        /* The pages the host may still take: its reservation's rest, at
         * most budget more (the F6 network budget left now). */
        uint32_t left=n->memory.reserved_bytes>n->memory.bytes?n->memory.reserved_bytes-n->memory.bytes:0;
        if(left>budget) left=budget;
        memset(m,0,sizeof(*m));
        if(!ndis_module_name(source->name,m->name)) break;
        m->memory=(struct ndis_user_memory){.as=&n->task->as,.exports=n->nt_exports,.export_count=n->memory.export_count,
            .generation=n->memory.generation,.execution_base=image_base+NDIS_MODULE_OFFSET+(uint32_t)slot*NDIS_MODULE_STRIDE,
            .reserved_bytes=left,.quiescent=quiescent,.context=n,.flag_table=&m->flags,.flag_workspace=n->memory.flag_workspace,
            .vxd_provider=n->memory.vxd_provider};
        if((unsigned)slot==n->unload_walk.count && !ndis_unload_walk_grow(&n->unload_walk)) break;
        if((unsigned)slot<n->unload_walk.count && !ndis_unload_walk_clear(&n->unload_walk,(unsigned)slot)) break;
        struct ntimage_platform mp;ntimage_user_platform(&mp,&m->memory);mp.modules=&n->module_set;
        if(!ntimage_load(&m->image,source->file,source->bytes,m->name,&mp)) break;
        if(!ndis_module_add(&n->module_set,&m->image,m->name) || m->memory.bytes>left) {
            (void)ntimage_unload(&m->image);break;
        }
        n->modules[slot]=m;if((unsigned)slot==n->module_count) n->module_count++;
        n->memory.reserved_bytes-=m->memory.bytes;budget-=m->memory.bytes;   /* the call's budget is for all its images */
        n->module_unload[slot]=ntimage_dll_unload(&m->image);
        struct import_edge e={n,(unsigned)slot};
        index[loaded]=(unsigned)slot;
        if(!ntimage_dependencies(source->file,source->bytes,import_edge,&e)) { loaded++;break; }
    }
    if(loaded==count) return 1;
    /* Roll back this call's images, the last first (each imports only
     * earlier ones): nothing of the running host changes. */
    while(loaded--) {
        const unsigned slot=index[loaded];
        if(slot<n->module_count && n->modules[slot]==sources[loaded].module) (void)ndis_native_module_unload(n,slot);
    }
    return 0;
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
    if(n->task && ndis_host_live(&n->host) && ndis_host_image_at(&n->host,address) &&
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
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(n->callback_token[i]==token) {
        n->callback_token[i]=0;n->register_callback[i]=false;
    }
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
/* fx-ndis round 32 (agent H): a team member's PDO (nt_services.h member_pci). */
static unsigned nt_member_pci(void *ctx,unsigned index,bool write,unsigned offset,void *data,unsigned bytes)
{ struct ndis_native *n=ctx;return index<n->member_count?ndis_native_member_pci(n,&n->member[index],write,offset,data,bytes):0; }
/* fx-ndis round 24 (lead decision 4): the function's place in the NT PnP
 * tree (nt_services.c pnp_instance_id). Bus 0 hangs below the root PCI bus
 * devnode, ACPI\PNP0A03\0 at Level 3 under the ACPI HAL (Root\ACPI_HAL\0000,
 * ACPI_HAL\PNP0C08\0) or PCI_HAL\PNP0A03\0 at Level 2 under the standard PC
 * HAL (Root\PCI_HAL\0000); another bus below the PCI-to-PCI or CardBus
 * bridge whose secondary bus it is, whose own instance path is built the
 * same way (bounded depth). */
static uint32_t config_address(const struct pci_func *p,unsigned offset);
static bool bridge_config(const struct pci_func *p,unsigned offset,uint32_t *word)
{
    uint32_t flags=irq_save();outl(0xcf8,config_address(p,0));
    bool same=inl(0xcfc)==((uint32_t)p->device<<16|p->vendor);
    if(same) { outl(0xcf8,config_address(p,offset));*word=inl(0xcfc); }
    irq_restore(flags);return same;
}
static const struct pci_func *bridge_above(uint8_t bus)
{
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);uint32_t buses;
        if(p && ((p->header_type&0x7fu)==1 || (p->header_type&0x7fu)==2) && p->bus!=bus &&
           bridge_config(p,0x18,&buses) && ((buses>>8)&0xffu)==bus) return p;
    }
    return 0;
}
static void pnp_put(char *out,unsigned cap,unsigned *at,const char *text)
{ while(*text && *at+1<cap) out[(*at)++]=*text++;out[*at]=0; }
static void pnp_hex(char *out,unsigned cap,unsigned *at,uint32_t value,unsigned digits,bool lower)
{
    char c[9];if(!digits) { digits=1;while(digits<8 && value>>(digits*4)) digits++; }
    for(unsigned i=0;i<digits;i++) { unsigned d=(value>>((digits-1-i)*4))&15u;c[i]=(char)(d<10?'0'+d:(lower?'a':'A')+d-10); }
    c[digits]=0;pnp_put(out,cap,at,c);
}
/* The parent devnode of p (path, Level) and p's BusQueryInstanceID. */
static bool pnp_place(const struct pci_func *p,bool acpi,unsigned depth,char *parent,unsigned pcap,uint8_t *level,
                      char *instance,unsigned icap)
{
    unsigned at=0;instance[0]=0;pnp_hex(instance,icap,&at,(uint32_t)(p->dev<<3|p->fn),2,false);
    const struct pci_func *b=p;
    for(unsigned up=0;b->bus;up++) {                     /* every bridge's device/function up to the root bus */
        if(up==8 || !(b=bridge_above(b->bus))) return false;
        pnp_hex(instance,icap,&at,(uint32_t)(b->dev<<3|b->fn),2,false);
    }
    if(!p->bus) {
        unsigned n=0;parent[0]=0;pnp_put(parent,pcap,&n,acpi?"ACPI\\PNP0A03\\0":"PCI_HAL\\PNP0A03\\0");
        *level=acpi?3:2;return true;
    }
    const struct pci_func *bridge=bridge_above(p->bus);
    char grand[160],own[40];uint8_t above;
    if(!bridge || depth==8 || !pnp_place(bridge,acpi,depth+1,grand,sizeof(grand),&above,own,sizeof(own))) return false;
    unsigned n=0;parent[0]=0;
    pnp_put(parent,pcap,&n,"PCI\\VEN_");pnp_hex(parent,pcap,&n,bridge->vendor,4,false);
    pnp_put(parent,pcap,&n,"&DEV_");pnp_hex(parent,pcap,&n,bridge->device,4,false);
    pnp_put(parent,pcap,&n,"&SUBSYS_");pnp_hex(parent,pcap,&n,(uint32_t)bridge->sub_device<<16|bridge->sub_vendor,8,false);
    pnp_put(parent,pcap,&n,"&REV_");pnp_hex(parent,pcap,&n,bridge->revision,2,false);
    pnp_put(parent,pcap,&n,"\\");pnp_hex(parent,pcap,&n,above,0,true);pnp_put(parent,pcap,&n,"&");
    pnp_hex(parent,pcap,&n,ndis_nt_pnp_crc32(grand),0,true);pnp_put(parent,pcap,&n,"&");pnp_put(parent,pcap,&n,own);
    *level=(uint8_t)(above+1u);return n+1<pcap;
}
static int nt_pnp_instance(void *ctx,char *parent,unsigned pcap,uint8_t *level,char *instance,unsigned icap)
{
    struct ndis_native *n=ctx;struct ndis_nt_power_facts facts;
    bool acpi=nt_power(n,&facts) && facts.acpi;
    if(n->nonpci) {
        const char *root=n->isa_id.origin==NDIS_ISA_ACPI?"ACPI\\PNP0A03\\0":"HTREE\\ROOT\\0";
        if(strlen(root)>=pcap || strlen(n->isa_id.instance)>=icap) return 0;
        memcpy(parent,root,strlen(root)+1);memcpy(instance,n->isa_id.instance,strlen(n->isa_id.instance)+1);
        *level=1;return 1;
    }
    return pnp_place(&n->pci,acpi,0,parent,pcap,level,instance,icap);
}
/* fx-ndis round 23: IoConnectInterrupt/IoDisconnectInterrupt on the
 * adapter's own line (the registry claim). Round 24 (lead decision 2): the
 * routine joins the host's chain beside other KSERVICE routines and the
 * NDIS MiniportISR, as Windows chains them. */
static int nt_connect(void *ctx,bool install,uint32_t routine,uint32_t context,uint32_t object,bool shared,bool latched)
{
    struct ndis_native *n=ctx;
    if(install) {
        struct ndis_native_isr e={.isr=routine,.context=context,.object=object,.service=true,.shared=shared,.latched=latched};
        if(n->nonpci) {
            uint32_t vector;
            if(!nt_read(n,object+0x24,&vector,4) || vector<0x31 || vector>0x3f) return 0;
            e.line=(uint8_t)(vector-0x30u);
            if(!nt_read(n,object+0x29,&e.dirql,1) || e.dirql<27u-e.line || e.dirql>31) return 0;
        }
        return ndis_native_irq_connect(n,&e);
    }
    if(!n->hardware->mask(n,true)) return 0;
    int ok=ndis_native_irq_disconnect(n,true,object);
    if(n->irq_attached || n->isa_irq_attached) (void)n->hardware->mask(n,false);
    return ok;
}
/* fx-ndis round 24 (lead decision 3): the host's per-thread block and its
 * exception dispatch. 8 KiB of host pool (the FS segment limit
 * arch_w32_fs_encode gives) whose first bytes are the NT_TIB the driver's
 * SEH prologues read and write through FS (ExceptionList
 * EXCEPTION_CHAIN_END, StackBase/StackLimit the dispatch stacks' extent,
 * Self), the rest zero; FS selects it whenever the host runs
 * (userhost_kernel.c ndis_user_tib, ndis_user_return). */
static bool seh_executable(void *ctx,uint32_t address)
{ struct ndis_native *n=ctx;return ntimage_executable(n->host.image,address); }
static bool seh_start(struct ndis_native *n)
{
    uint32_t tib=ndis_nt_pool_aligned(&n->nt,0,8192,0x4249544bu,4096);   /* 'KTIB': the FS limit is 8 KiB */
    if(!tib) return false;
    uint32_t low=n->host.dispatch_stack[NDIS_HOST_DEPTH-1]-n->host.stack_bytes;
    uint32_t block[7]={NDIS_SEH_END,n->host.dispatch_stack[0],low,0,0,0,tib};
    if(!nt_write(n,tib,block,sizeof(block))) return false;
    n->host.tib=tib;
    n->host.seh=(struct ndis_seh){.context=n,.read=nt_read,.write=nt_write,.executable=seh_executable,
                                  .tib=tib,.eh3=ndis_nt_seh_handler(n->runtime_base+256)};
    return n->host.seh.eh3!=0;
}
/* fx-ndis round 31: control-device names are global across hosts (control_syscall.c). */
bool ndis_control_link_owned(void *,const char *) __attribute__((weak));   /* host harnesses link no call 110 */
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
        .connect=nt_connect,.irq_line=n->pci.irq_line,.config_write=ndis_native_config_write,.config_value=ndis_native_config_value,.config_key=ndis_native_config_key,.pnp_instance=nt_pnp_instance,
        .port=nt_port,.mmio=nt_mmio,.stall=nt_stall,.power=nt_power,.classify=nt_classify,.install=nt_install,.refused=nt_refused,
        .link_taken=ndis_control_link_owned,.veneer_base=n->runtime_base+256,.tick_address=n->runtime_base+NDIS_TICK_PAGE,
        .file_type=n->runtime_base+NDIS_TICK_PAGE+32,.pci_bus=n->pci.bus,.pci_slot=n->pci.dev,.pci_function=n->pci.fn,.debug=nt_debug,.pci=nt_pci,.member_pci=nt_member_pci};
    if(n->nonpci) { n->services.isa=&n->isa_id;n->services.isa_resources=&n->isa; }
    return seh_start(n);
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
static bool system_shutdown_miniport(struct ndis_miniport *m)
{
    if(!m || m->shutdown_complete) return true;
    if(m->shutdown_issued) {
        ndis_mp_poll(m);
        if(m->state==NDIS_MP_STOPPED && !m->lifecycle) m->shutdown_complete=true;
        return m->shutdown_complete;
    }
    if(m->state==NDIS_MP_NEW || m->state==NDIS_MP_STOPPED || m->state==NDIS_MP_FAILED) {
        m->shutdown_complete=true;return true;
    }
    const bool v51=m->chars.major==5 && m->chars.minor==1;
    if(!(v51?m->chars.shutdown:m->shutdown)) { m->shutdown_complete=true;return true; }
    if(m->state==NDIS_MP_RUNNING && ndis_mp_shutdown(m)) m->shutdown_issued=true;
    else ndis_mp_poll(m);
    return false;
}
void ndis_native_system_shutdown(void)
{
    /* A callback's result does not prove DMA idle. The caller follows this
     * notification with net_power_quiesce's actual hardware fence. Keep
     * scheduling/interrupts available for callbacks in isolated hosts. */
    const uint64_t end=deadline_after_ms(NDIS_UNLOAD_BOUND_US/1000u);
    for(unsigned wait=0;;wait++) {
        bool pending=false;
        for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
            struct ndis_native *n=adapters[i];
            if(!n || n->system_shutdown_complete || !ndis_host_live(&n->host)) continue;
            if(n->fullmac) {
                n->system_shutdown_issued=true;
                int done=ndis_native_fullmac_shutdown(n);
                if(done>0) { n->system_shutdown_complete=true;continue; }
                if(done<0) { ndis_host_stop(&n->host,"system-shutdown-state",0,0,ndis_execution_now());continue; }
            } else {
                n->system_shutdown_issued=true;
                bool done=system_shutdown_miniport(&n->miniport);
                for(unsigned k=0;k<n->upper.member_count;k++)
                    if(!system_shutdown_miniport(n->upper.member[k].miniport)) done=false;
                for(unsigned k=0;k<NDIS_BIND_INSTANCES;k++)
                    if(!system_shutdown_miniport(n->upper.instance[k])) done=false;
                if(done) { n->system_shutdown_complete=true;continue; }
            }
            if(deadline_passed(end) || wait>NDIS_UNLOAD_BOUND_US/1000u) {
                ndis_host_stop(&n->host,"system-shutdown-timeout",0,0,ndis_execution_now());continue;
            }
            ndis_native_poll(n);pending=true;
        }
        if(!pending) return;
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
/* fx-ndis round 32 (teams): config reads and writes of one function of
 * the host (the first adapter's or a member's), under the same rules. */
static unsigned function_read(const struct pci_func *f,unsigned offset,void *out,unsigned bytes)
{
    uint8_t *p=out;unsigned done=0;
    while(done<bytes) {
        uint32_t flags=irq_save();outl(0xcf8,config_address(f,0));
        if(inl(0xcfc)!=((uint32_t)f->device<<16|f->vendor)) { irq_restore(flags);break; }
        unsigned at=offset+done;outl(0xcf8,config_address(f,at));uint32_t word=inl(0xcfc);
        unsigned count=4-(at&3);if(count>bytes-done) count=bytes-done;
        for(unsigned i=0;i<count;i++) p[done+i]=(uint8_t)(word>>(((at&3)+i)*8));
        irq_restore(flags);done+=count;
    }
    return done;
}
static unsigned function_write(const struct pci_func *f,const struct ndis_hardware *q,unsigned offset,const void *in,unsigned bytes)
{
    for(unsigned i=0;i<bytes;i++) if(!(q->config_write[(offset+i)/32]&(1u<<((offset+i)%32)))) return 0;
    unsigned done=0;const uint8_t *p=in;
    while(done<bytes) {
        uint32_t flags=irq_save();outl(0xcf8,config_address(f,0));
        if(inl(0xcfc)!=((uint32_t)f->device<<16|f->vendor)) { irq_restore(flags);break; }
        outl(0xcf8,config_address(f,offset+done));outb((uint16_t)(0xcfc+((offset+done)&3)),p[done]);
        irq_restore(flags);done++;
    }
    return done;
}
unsigned ndis_native_member_pci(struct ndis_native *n,const struct ndis_native_member *e,bool write,unsigned offset,void *data,unsigned bytes)
{
    if(!n || !e || !data || !bytes || offset>=256 || bytes>256-offset || !ndis_host_live(&n->host)) return 0;
    if(!write) return function_read(&e->pci,offset,data,bytes);
    if(bytes>32 || offset<0x40) return 0;
    return function_write(&e->pci,e->hardware,offset,data,bytes);
}
unsigned ndis_native_pci_read(struct ndis_native *n,unsigned offset,void *out,unsigned bytes)
{
    if(!n || n->nonpci || !out || !bytes || offset>=256 || bytes>256-offset || !ndis_host_live(&n->host)) return 0;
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
    if(!n || n->nonpci || !in || !bytes || bytes>32 || offset<0x40 || offset>=256 || bytes>256-offset || !ndis_host_live(&n->host)) return 0;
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
static bool function_intx_mask(const struct pci_func *f,bool masked)
{
    if(f->dev>=32 || f->fn>=8) return false;
    uint32_t flags=irq_save();outl(0xcf8,config_address(f,0));
    if(inl(0xcfc)!=((uint32_t)f->device<<16|f->vendor)) { irq_restore(flags);return false; }
    outl(0xcf8,config_address(f,4));uint16_t command=cpu_inw(0xcfc);
    uint16_t next=masked?(uint16_t)(command|0x400u):(uint16_t)(command&~0x400u);
    cpu_outw(0xcfc,next);bool ok=cpu_inw(0xcfc)==next;irq_restore(flags);return ok;
}
static bool function_decode(const struct pci_func *f,bool master)
{
    if(f->dev>=32 || f->fn>=8) return false;
    uint32_t flags=irq_save();outl(0xcf8,config_address(f,0));
    if(inl(0xcfc)!=((uint32_t)f->device<<16|f->vendor)) { irq_restore(flags);return false; }
    outl(0xcf8,config_address(f,4));uint16_t command=cpu_inw(0xcfc);
    uint16_t next=(uint16_t)((command&~7u)|3u|(master?4u:0u));
    cpu_outw(0xcfc,next);bool ok=cpu_inw(0xcfc)==next;irq_restore(flags);return ok;
}
static int function_intx_cause(const struct pci_func *f)
{
    uint32_t flags=irq_save();outl(0xcf8,config_address(f,0));
    if(inl(0xcfc)!=((uint32_t)f->device<<16|f->vendor)) { irq_restore(flags);return -1; }
    outl(0xcf8,config_address(f,4));uint16_t status=cpu_inw(0xcfe);irq_restore(flags);
    return status==0xffff?-1:!!(status&8u);
}
bool ndis_native_pci_intx_mask(struct ndis_native *n,bool masked)
{ return n && (n->nonpci?isa_mask(n,masked):function_intx_mask(&n->pci,masked)); }
bool ndis_native_pci_decode(struct ndis_native *n,bool master)
{
    if(!n || (master && (!ndis_host_live(&n->host) || !n->miniport.attributes_set || !n->nt.map_registers))) return false;
    return n->nonpci?true:function_decode(&n->pci,master);
}
bool ndis_native_fullmac_decode(struct ndis_native *n)
{
    if(!n || !n->fullmac || !ndis_host_live(&n->host)) return false;
    return n->nonpci?true:function_decode(&n->pci,true);
}
int ndis_native_pci_intx_cause(struct ndis_native *n)
{ return n?(n->nonpci?isa_cause(n):function_intx_cause(&n->pci)):-1; }
/* ---- fx-ndis round 32 (teams, round 31 lead decision 1) ------------------
 * A team's member adapters in the first adapter's host: Microsoft "Intermediate
 * Driver ... load balancing" (an IM driver such as Intel ANS binds several
 * physical adapters of one or more miniport drivers below one virtual
 * miniport); one miniport driver serves every adapter of its kind (one
 * NdisMRegisterMiniport, MiniportInitialize per adapter: ReactOS 0.4.15
 * drivers/network/ndis/ndis/miniport.c NdisIAddDevice/NdisIPnPStartDevice).
 * The members' functions are claimed by the installed host's owner before
 * the bind; their INTx masks, causes and fences are the host's (one
 * isolation unit), their interrupt lines join the kernel's chains with the
 * host's handler. */
int ndis_native_member_join(struct ndis_native *n,const struct pci_func *p,int irq_claim,gen_t irq_generation)
{
    if(!n || !p || n->host.state!=NDIS_HOST_NEW || !n->host.image || n->member_count>=NDIS_TEAM_MEMBERS-1) return 0;
    const struct ndis_hardware *q=ndis_hardware_resources(n->host.image,p);
    if(!q || !q->shared_mask) return 0;
    for(unsigned k=0;k<n->member_count;k++) {
        const struct pci_func *o=&n->member[k].pci;
        if(o->bus==p->bus && o->dev==p->dev && o->fn==p->fn) return 0;
    }
    struct ndis_native_member *e=&n->member[n->member_count];
    *e=(struct ndis_native_member){.native=n,.pci=*p,.hardware=q,.irq_claim=irq_claim,.irq_generation=irq_generation,.live=true};
    if(!function_intx_mask(&e->pci,true) || !function_decode(&e->pci,false)) { memset(e,0,sizeof(*e));return 0; }
    n->member_count++;return 1;
}
bool ndis_native_member_decode(struct ndis_native *n,const struct ndis_miniport *m)
{
    if(!n || !m || !ndis_host_live(&n->host) || !m->attributes_set || !n->nt.map_registers) return false;
    for(unsigned k=0;k<n->member_count;k++) if(ndis_upper_member(&n->upper,n->member[k].upper)==m) return function_decode(&n->member[k].pci,true);
    return false;
}
/* The member's MiniportISR registration: its NDIS entry on the host's
 * chain (context: its MiniportAdapterContext) and, on a line of its own,
 * that line joins the kernel's chain with the host's handler, unmasked
 * (its INTx enable) and checked for a pending cause, as the first line's
 * first connection is (ndis_native_irq_connect). */
int ndis_native_member_irq(struct ndis_native *n,struct ndis_native_member *e,bool install,uint32_t isr,uint32_t dpc,uint32_t context)
{
    if(!n || !e || !e->live || !ndis_host_live(&n->host)) return 0;
    if(install) {
        struct ndis_native_isr entry={.isr=isr,.dpc=dpc,.context=context,.shared=true};
        if(!ndis_native_irq_connect(n,&entry)) return 0;
        if(e->own_line && !e->line_attached) {
            if(irq_chain_add(e->pci.irq_line,interrupt,n->owner)) {
                ndis_host_stop(&n->host,"irq-registration-failed",0,0,ndis_execution_now());return 0;
            }
            e->line_attached=true;
        }
        e->connected=true;
        if(!n->host.irq_masked && !function_intx_mask(&e->pci,false)) {
            ndis_host_stop(&n->host,"irq-initial-rearm-failed",0,0,ndis_execution_now());return 0;
        }
        int pending=function_intx_cause(&e->pci);
        if(pending<0) { ndis_host_stop(&n->host,"irq-initial-cause-failed",0,0,ndis_execution_now());return 0; }
        if(pending && !n->host.irq_pending) {
            if(!ndis_host_interrupt(&n->host,ndis_execution_now())) return 0;
            n->irq_delivery=n->host.irq_token;n->irq_accounted=true;wake_worker(n);
        }
        return 1;
    }
    if(n->isr_callback || n->dpc_callback || n->host.irq_pending) return 0;
    unsigned found=NDIS_NATIVE_ISRS;
    for(unsigned i=0;i<NDIS_NATIVE_ISRS;i++) if(n->isrs[i].live && !n->isrs[i].service && n->isrs[i].context==context) found=i;
    if(found==NDIS_NATIVE_ISRS || !function_intx_mask(&e->pci,true)) return 0;
    n->isrs[found].live=false;e->connected=false;
    if(e->line_attached) {
        if(irq_chain_remove(e->pci.irq_line,interrupt,n->owner)) e->detach_pending=true;
        else e->line_attached=false;
    }
    return 1;
}
/* fx-ndis round 32 (agent H): Disable/Enable of the team's first adapter
 * alone (upper.h ndis_upper_first_disable), and whether it feeds the netif. */
int ndis_native_first_disable(struct ndis_native *n,bool disabled)
{ return n && ndis_host_live(&n->host) && n->member_count && n->upper.live && ndis_upper_first_disable(&n->upper,disabled); }
bool ndis_native_first_feeds(struct ndis_native *n)
{ return n && (!n->upper.live || ndis_upper_netif(&n->upper)==&n->miniport); }
bool ndis_native_members_halted(struct ndis_native *n)
{ return !n || !n->member_count || !n->upper.live || ndis_upper_members_halt(&n->upper); }
struct ndis_miniport *ndis_native_member_miniport(struct ndis_native *n,unsigned k)
{ return n && k<n->member_count?ndis_upper_member(&n->upper,n->member[k].upper):0; }
int ndis_native_member_disable(struct ndis_native *n,unsigned k,bool disabled)
{ return n && k<n->member_count && ndis_host_live(&n->host) && ndis_upper_member_disable(&n->upper,n->member[k].upper,disabled); }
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
        if(r && r->type==RES_PORT && r->state==RS_ACTIVE && ndis_owner_matches(r->owner,n->owner) &&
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
