/* Production address-space and user staging code with fake physical RAM.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/ndis/user_memory.h"
#include <ciuki/kernel.h>
#define CIUKI_CPU_H
#define KERNEL_VBASE 0xc0000000u
static uint8_t ram[1024*1024];
#define P2V(p) ((void *)(ram+(p)))
static uint32_t tables_next,frame_next;
static unsigned freed;
static uint32_t kpd[1024],kpd_phys;
uint32_t g_user_mappings;
static uint32_t *table_va(uint32_t p) { assert(p<sizeof(ram));return P2V(p); }
static uint32_t read_cr3(void) { return 0; }
static void write_cr3(uint32_t p) { (void)p; }
static void invlpg(uint32_t p) { (void)p; }
void kpreempt_point(void) { }
uint32_t pmm_alloc(void) { uint32_t p=tables_next;tables_next+=4096;assert(tables_next<0x40000);return p; }
uint32_t pmm_alloc_contig(uint32_t n) { uint32_t p=frame_next;frame_next+=n*4096;assert(frame_next<sizeof(ram));return p; }
void pmm_free(uint32_t p) { assert(p<sizeof(ram));freed++; }
static struct mm_pin live_pin;
static bool pin_live,quiescent=true;
static struct mm_pin extra_pin[15];
static bool extra_live[15];
static unsigned next_ticket,pin_calls,fail_pin_call;
int mm_pin(struct mm_pin *p) {
    if(++pin_calls==fail_pin_call) return -ENOMEM;
    p->ticket=++next_ticket;
    if(!pin_live) { live_pin=*p;pin_live=true;return 0; }
    for(unsigned i=0;i<15;i++) if(!extra_live[i]) { extra_pin[i]=*p;extra_live[i]=true;return 0; }
    return -ENOSPC;
}
bool mm_pin_valid(const struct mm_pin *p,uint32_t gen) {
    if(!p || p->generation!=gen) return false;
    if(pin_live && !memcmp(p,&live_pin,sizeof(*p))) return true;
    for(unsigned i=0;i<15;i++) if(extra_live[i] && !memcmp(p,&extra_pin[i],sizeof(*p))) return true;
    return false;
}
int mm_unpin(struct mm_pin *p,uint32_t gen) {
    assert(mm_pin_valid(p,gen));
    if(pin_live && p->ticket==live_pin.ticket) pin_live=false;
    else for(unsigned i=0;i<15;i++) if(extra_live[i] && p->ticket==extra_pin[i].ticket) extra_live[i]=false;
    return 0;
}
bool ledger_page_pinned(uint32_t pfn) {
    if(pin_live && pfn>=live_pin.first_pfn && pfn-live_pin.first_pfn<live_pin.pages) return true;
    for(unsigned i=0;i<15;i++) if(extra_live[i] && pfn>=extra_pin[i].first_pfn && pfn-extra_pin[i].first_pfn<extra_pin[i].pages) return true;
    return false;
}
static bool is_quiescent(void *c) { (void)c;return quiescent; }
static struct resource bar={.start=0xf1000000,.end=0xf1002000,.type=RES_MMIO,.state=RS_ACTIVE};
bool registry_valid(int claim,gen_t gen) { return claim==3 && gen==5 && bar.state==RS_ACTIVE; }
const struct resource *registry_get(unsigned claim) { assert(claim==3);return &bar; }
#include "vmm_user.inc"
#include "src/kernel/ndis/user_memory.c"
static struct aspace fresh(void)
{
    memset(ram,0,sizeof(ram));memset(kpd,0,sizeof(kpd));
    tables_next=0x3000;frame_next=0x80000;freed=g_user_mappings=0;
    pin_live=false;memset(extra_live,0,sizeof(extra_live));next_ticket=123;pin_calls=fail_pin_call=0;quiescent=true;bar.state=RS_ACTIVE;
    return (struct aspace){.pd_phys=4096,.owner=MM_NET};
}
int main(void)
{
    struct aspace as=fresh();
    struct ndis_user_memory m={.as=&as,.generation=77,.quiescent=is_quiescent,.execution_base=0x100000,.reserved_bytes=16384};
    assert(ndis_user_grant_bar(&m,0,3,5,bar.start,8192));
    assert(!ndis_user_grant_bar(&m,1,3,5,bar.start+1,8192));
    assert(!ndis_user_grant_bar(&m,1,3,6,bar.start,8192));
    assert(!ndis_user_grant_bar(&m,1,3,5,bar.start,4096)); /* no partial PCI claim */
    assert(ndis_user_grant_window(&m,2,3,5,bar.start+4096,4096));
    assert(ndis_user_mapping_owned(&m,&m.grant[2].view));
    assert(!ndis_user_grant_window(&m,3,3,5,bar.start+4096,8192));
    bar.end+=4096;assert(!ndis_user_mapping_owned(&m,&m.grant[2].view));bar.end-=4096;
    assert(ndis_user_mapping_owned(&m,&m.grant[2].view));
    memset(&m.grant[2],0,sizeof(m.grant[2]));
    struct ndis_host_map view=m.grant[0].view;view.va=0x200000;
    assert(ndis_user_mapping_owned(&m,&view));assert(!ndis_user_mapping_apply(&m,&view,true));
    uint32_t pte=0;assert(as_lookup(&as,view.va,&pte)==bar.start);
    assert((pte&(PTE_PCD|PTE_PWT|PTE_BORROWED|PTE_U))==(PTE_PCD|PTE_PWT|PTE_BORROWED|PTE_U));
    assert(as_map(&as,view.va,0x90000,PTE_U)<0);assert(as_replace_pages(&as,view.va,0,1,0,0,0)<0);
    struct aspace ua=as;ua.memory=(void *)1;
    assert(as_map_borrowed(&ua,0x300000,0x80000,PTE_U)<0);
    /* A preexisting borrowed collision rolls back only this transaction. */
    struct ndis_host_map collision=view;collision.va=0x1ff000;
    assert(ndis_user_mapping_apply(&m,&collision,true)<0);
    assert(!as_lookup(&as,0x1ff000,0) && as_lookup(&as,0x200000,0)==bar.start);
    bar.state=RS_QUARANTINED;assert(!ndis_user_mapping_owned(&m,&view));bar.state=RS_ACTIVE;
    bar.state=RS_QUIESCING;assert(!ndis_user_mapping_owned(&m,&view));bar.state=RS_ACTIVE;
    assert(!ndis_user_mapping_apply(&m,&view,false));assert(!g_user_mappings && !freed);
    /* Kernel WB alias blocks a UC grant; matching UC attributes pass. */
    kpd[768]=0x2000|PTE_P|PTE_W;table_va(0x2000)[0]=bar.start|PTE_P|PTE_W;
    assert(!ndis_user_grant_bar(&m,1,3,5,bar.start,8192));
    table_va(0x2000)[0]|=PTE_PCD|PTE_PWT;
    assert(ndis_user_grant_bar(&m,1,3,5,bar.start,8192));
    assert(!vmm_cache_alias_ok(bar.start,8192,0));kpd[768]=0;
    /* Separate staging pointer and execution VA, exact pinned user residency. */
    struct ntimage_platform p;ntimage_user_platform(&p,&m);
    uint32_t base=0;void *image=p.memory.allocate(&m,0xc1000000,8192,&base);
    assert(image==P2V(m.physical) && base==0x100000 && m.mapped==8192);
    assert(p.resident(&m,image,8192,base));
    struct pe_image code={.base=base,.size=8192,.section_count=2,
        .sections={{.rva=0,.span=4096,.flags=0x60000000},{.rva=4096,.span=4096,.flags=0xc0000000}}};
    code.sections[1].rva=4000;code.sections[1].span=8192;
    assert(!p.seal_code(&m,&code)); /* malformed before any mapping mutation */
    assert(as_range_ok(&as,base,1,true) && as_range_ok(&as,base+4096,1,true));
    code.sections[1].span=4192;code.sections[0].span=4000;
    code.sections[0].flags|=0x80000000;
    assert(p.seal_code(&m,&code)); /* writable code and shared data stay protected */
    assert(!as_range_ok(&as,base,1,true) && as_range_ok(&as,base+4096,1,true));
    assert(!p.resident(&m,image,8192,base+4096));
    quiescent=false;assert(!p.resident(&m,image,8192,base));quiescent=true;
    struct mm_pin original=m.image_pin;
    assert(ndis_user_grant_dma(&m,2,&original));
    struct ndis_host_map dma=m.grant[2].view;dma.va=0x300000;
    assert(ndis_user_mapping_owned(&m,&dma));
    live_pin.ticket++;assert(!ndis_user_mapping_owned(&m,&dma));live_pin.ticket--;
    assert(!ndis_user_mapping_apply(&m,&dma,true));
    unsigned before=freed;assert(!ndis_user_mapping_apply(&m,&dma,false));assert(freed==before && pin_live);
    p.memory.release(&m,image,8192);assert(!m.physical && !pin_live && freed==before+2);
    /* INIT shares page zero with live data; only its exclusive pages are
     * unpinned/freed, and repeated discard/release cannot double free. */
    image=p.memory.allocate(&m,0,16384,&base);assert(image);
    memset(image,0x55,16384);
    code=(struct pe_image){.image=image,.base=base,.size=16384,.headers=512,.section_count=4,
        .sections={{.rva=512,.span=2488,.flags=0x60000020},
                   {.rva=3000,.span=500,.flags=0xc0000040},
                   {.rva=3500,.span=8788,.flags=0xe2000020},
                   {.rva=12288,.span=4096,.flags=0xc0000040}}};
    assert(p.seal_code(&m,&code) && m.image_part_count==3 && ndis_user_image_owned(&m));
    assert(!as_range_ok(&as,base,1,true) && !as_range_ok(&as,base+4096,1,true));
    assert(as_range_ok(&as,base+12288,1,true));
    quiescent=false;assert(!p.discard_init(&m,&code));quiescent=true;
    before=freed;assert(p.discard_init(&m,&code));
    assert(freed==before+2 && !code.sections[2].span && ndis_user_image_owned(&m));
    assert(as_lookup(&as,base,0) && as_lookup(&as,base+12288,0));
    assert(!as_lookup(&as,base+4096,0) && !as_lookup(&as,base+8192,0));
    assert(!ledger_page_pinned(m.physical/4096+1));
    for(unsigned i=0;i<3500;i++) assert(((uint8_t *)image)[i]==0x55);
    for(unsigned i=3500;i<4096;i++) assert(!((uint8_t *)image)[i]);
    assert(((uint8_t *)image)[12288]==0x55);
    assert(p.discard_init(&m,&code) && freed==before+2);
    p.memory.release(&m,image,16384);assert(!m.physical && freed==before+4);
    /* Every split-pin acquisition failure rolls back the full pre-entry image. */
    for(unsigned fail=1;fail<=3;fail++) {
        image=p.memory.allocate(&m,0,16384,&base);assert(image);
        code.image=image;code.sections[2].span=8788;
        fail_pin_call=pin_calls+fail;
        before=freed;assert(!p.seal_code(&m,&code));
        p.memory.release(&m,image,16384);
        assert(!m.physical && !pin_live && freed==before+4);
        for(unsigned i=0;i<15;i++) assert(!extra_live[i]);
        fail_pin_call=0;
    }
    /* Reaping an uncertain alias never frees backing. */
    assert(!as_map_borrowed(&as,0x400000,0xf1000000,PTE_U|PTE_PCD|PTE_PWT));
    before=freed;unsigned tables=as.tables;as_destroy(&as);
    assert(freed==before+tables+1 && !as.pd_phys && !g_user_mappings);
    puts("PASS production borrowed mappings, rollback, cache aliases, staging VA, DMA ticket identity, safe reap");
    fflush(stdout);return 0;
}
