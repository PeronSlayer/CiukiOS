/* fx-ndis round 32 (agent G): the kernel side of an NDIS host's system DMA
 * (sysdma.h): the 8237A ports, the RES_DMA claim of the channel (as the
 * resource registry claims every other host resource; a stopped host's
 * claim is quarantined, an orderly release quiesces it with the channel
 * masked as the idle proof, as drivers/netlinux/isa.c releases its ISA
 * DMA channel), and map buffers from the ISA DMA zone below 16 MiB
 * (pmm_alloc_dma_run, pinned for the device as the floppy controller's
 * bounce page is). Kernel only. SPDX-License-Identifier: GPL-2.0-only */
#include "native.h"
#include "ownership.h"
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include <ciuki/registry.h>
static void out(void *c,uint16_t port,uint8_t value) { (void)c;outb(port,value); }
static uint8_t in(void *c,uint16_t port) { (void)c;return inb(port); }
static uint32_t exclude(void *c) { (void)c;return irq_save(); }
static void restore(void *c,uint32_t flags) { (void)c;irq_restore(flags); }
static int claim(void *c,unsigned channel,int *handle,uint32_t *generation)
{
    struct ndis_native *n=c;
    if(n->nonpci) {
        for(unsigned i=0;i<n->isa.count;i++) if(n->isa.item[i].type==NDIS_CM_DMA && n->isa.item[i].start==channel) {
            const int h=n->isa_claims.handle[i];const gen_t g=n->isa_claims.generation[i];
            const struct resource *r=registry_get((unsigned)h);
            if(!registry_valid(h,g) || !r || !ndis_owner_matches(r->owner,n->owner) || r->state!=RS_ACTIVE) return -EBUSY;
            *handle=h;*generation=g;return 0;
        }
        return -EBUSY;
    }
    int k=registry_claim(RES_DMA,channel,channel+1,n->owner?n->owner:"ndis",false);
    if(k<0) return -EBUSY;
    const struct resource *r=registry_get((unsigned)k);
    if(!r || registry_activate(k,r->generation)) { if(r) (void)registry_release(k,r->generation);return -EBUSY; }
    *handle=k;*generation=r->generation;return 0;
}
/* The idle proof of a channel's release: masked (Intel 8237A single mask
 * register; mask and mode registers are write-only, the status register is
 * not read: reading it clears other channels' terminal-count bits). */
static bool masked(int handle,gen_t generation)
{
    (void)generation;const struct resource *r=registry_get((unsigned)handle);
    if(!r || r->type!=RES_DMA || r->start>7) return false;
    uint32_t flags=irq_save();outb(r->start<4?0x0a:0xd4,(uint8_t)((r->start&3u)|4u));irq_restore(flags);
    return true;
}
static void release(void *c,unsigned channel,int handle,uint32_t generation,bool quarantine)
{
    struct ndis_native *n=c;
    if(handle<0) return;
    if(n->nonpci && !quarantine) return; /* assignment remains owned until the device stops */
    if(quarantine) { (void)registry_quarantine(handle,generation);return; }
    int e=registry_quiesce(handle,generation,masked);
    if(!e) e=registry_release(handle,generation);
    if(e) klog("[ndis] %s: DMA channel %u release failed (%d)",n->owner?n->owner:"ndis",channel,e);
}
static void *buffer(void *c,uint32_t bytes,uint32_t *physical)
{
    struct ndis_native *n=c;
    unsigned slot=0;while(slot<NDIS_SYSDMA_CHANNELS && n->sysdma_pin[slot].pages) slot++;
    if(slot==NDIS_SYSDMA_CHANNELS || !mm_pin || bytes<4096 || (bytes&(bytes-1u))) return 0;
    const uint32_t pages=bytes/4096u,p=pmm_alloc_dma_run(pages,pages);
    if(!p) return 0;
    mm_claim(p,pages,MM_DMA);
    struct mm_pin pin={.generation=n->memory.generation?n->memory.generation:1u,.first_pfn=p/4096u,.pages=pages,
        .address_mask=0xffffffu,.alignment=bytes,.boundary=bytes,.direction=MM_PIN_BIDIRECTIONAL};
    if(mm_pin(&pin)) { for(uint32_t i=0;i<pages;i++) mm_free(p+i*4096u,MM_DMA);return 0; }
    n->sysdma_pin[slot]=pin;
    memset(P2V(p),0,bytes);*physical=p;return P2V(p);
}
static void buffer_free(void *c,void *data,uint32_t bytes,uint32_t physical,bool quarantine)
{
    struct ndis_native *n=c;(void)data;
    for(unsigned i=0;i<NDIS_SYSDMA_CHANNELS;i++) {
        struct mm_pin *pin=&n->sysdma_pin[i];
        if(!pin->pages || pin->first_pfn!=physical/4096u || pin->pages!=bytes/4096u) continue;
        /* A quarantined host's map buffer stays pinned, as its other pins. */
        if(quarantine) return;
        if(!pin->ticket || (mm_unpin && !mm_unpin(pin,pin->generation)))
            for(uint32_t k=0;k<pin->pages;k++) mm_free(physical+k*4096u,MM_DMA);
        else { klog("[ndis] %s: DMA map buffer %x kept (unpin failed)",n->owner?n->owner:"ndis",physical);return; }
        memset(pin,0,sizeof(*pin));return;
    }
}
/* The host's ops; its services reach them (ndis_services.h sysdma). */
void ndis_sysdma_kernel_ops(struct ndis_native *n)
{
    if(!n) return;
    n->sysdma.ops=(struct ndis_sysdma_ops){n,out,in,exclude,restore,claim,release,buffer,buffer_free};
    n->ndis.sysdma=&n->sysdma;
}
