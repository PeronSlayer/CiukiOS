/* SPDX-License-Identifier: GPL-2.0-only */
#include "user_memory.h"
#include <ciuki/cpu.h>
#include <ciuki/kernel.h>
static bool stopped(struct ndis_user_memory *m)
{ return m && m->as && m->as->pd_phys && !m->as->memory && m->generation &&
    !m->retained && m->quiescent && m->quiescent(m->context); }
static bool span(uint32_t physical,uint32_t bytes)
{ return bytes && !(bytes&4095) && !(physical&4095) && bytes-1<=UINT32_MAX-physical; }
static int grant_aperture(struct ndis_user_memory *m,unsigned slot,int claim,gen_t gen,
                        uint32_t physical,uint32_t bytes,bool window)
{
    if(!stopped(m) || slot>=NDIS_HOST_MAPS || m->grant[slot].admitted ||
       !span(physical,bytes) || !registry_valid(claim,gen)) return 0;
    const struct resource *r=registry_get((unsigned)claim);
    if(!r || r->state!=RS_ACTIVE || r->type!=RES_MMIO || r->start>physical ||
       r->end<physical || bytes>r->end-physical || (!window && (r->start!=physical || r->end-r->start!=bytes)) || !vmm_cache_alias_ok(physical,bytes,PTE_PCD|PTE_PWT)) return 0;
    m->grant[slot]=(struct ndis_user_grant){.view={.physical=physical,.bytes=bytes,
        .generation=m->generation,.kind=NDIS_HOST_BAR,.uncached=true},.claim=claim,
        .claim_generation=gen,.claim_start=r->start,.claim_end=r->end,.admitted=true}; return 1;
}
int ndis_user_grant_bar(struct ndis_user_memory *m,unsigned slot,int claim,gen_t g,uint32_t physical,uint32_t bytes)
{ return grant_aperture(m,slot,claim,g,physical,bytes,false); }
int ndis_user_grant_window(struct ndis_user_memory *m,unsigned slot,int claim,gen_t g,uint32_t physical,uint32_t bytes)
{ return grant_aperture(m,slot,claim,g,physical,bytes,true); }
int ndis_user_grant_dma(struct ndis_user_memory *m,unsigned slot,const struct mm_pin *pin)
{
    if(!stopped(m) || slot>=NDIS_HOST_MAPS || m->grant[slot].admitted || !pin ||
       !pin->ticket || !mm_pin_valid || !mm_pin_valid(pin,m->generation) || pin->pfn_table ||
       !pin->pages || pin->first_pfn>=PMM_MAX_PAGES || pin->pages>PMM_MAX_PAGES-pin->first_pfn) return 0;
    for(uint32_t i=0;i<pin->pages;i++) if(!ledger_page_pinned(pin->first_pfn+i)) return 0;
    uint32_t physical=pin->first_pfn*4096u, bytes=pin->pages*4096u;
    /* The existing permanent CPU direct map is WB. Do not create a UC alias
     * of ordinary RAM. Noncoherent/UC DMA needs a separate qualified arena. */
    if(!vmm_cache_alias_ok(physical,bytes,0)) return 0;
    m->grant[slot]=(struct ndis_user_grant){.view={.physical=physical,.bytes=bytes,
        .generation=m->generation,.ticket=pin->ticket,.kind=NDIS_HOST_DMA},.pin=*pin,
        .admitted=true}; return 1;
}
bool ndis_user_mapping_owned(void *ctx,const struct ndis_host_map *view)
{
    struct ndis_user_memory *m=ctx;
    if(!m || m->retained || !view || view->generation!=m->generation) return false;
    for(unsigned i=0;i<NDIS_HOST_MAPS;i++) {
        const struct ndis_user_grant *g=&m->grant[i];
        if(!g->admitted || g->view.kind!=view->kind || g->view.physical!=view->physical ||
           g->view.bytes!=view->bytes || g->view.ticket!=view->ticket ||
           g->view.uncached!=view->uncached) continue;
        if(view->kind==NDIS_HOST_BAR) {
            const struct resource *r=registry_get((unsigned)g->claim);
            return registry_valid(g->claim,g->claim_generation) && r && r->state==RS_ACTIVE &&
                r->type==RES_MMIO && r->start==g->claim_start && r->end==g->claim_end && r->start<=view->physical && r->end>=view->physical && view->bytes<=r->end-view->physical;
        }
        if(!mm_pin_valid || !mm_pin_valid(&g->pin,m->generation)) return false;
        for(uint32_t p=0;p<g->pin.pages;p++)
            if(!ledger_page_pinned(g->pin.first_pfn+p)) return false;
        return true;
    }
    return false;
}
int ndis_user_mapping_apply(void *ctx,const struct ndis_host_map *view,bool install)
{
    struct ndis_user_memory *m=ctx;
    if(!m || !m->as || !view || !span(view->physical,view->bytes) ||
       (view->va&4095) || view->va<0x10000u || view->va>=0xc0000000u ||
       view->bytes>0xc0000000u-view->va || (install &&
        (!stopped(m) || !ndis_user_mapping_owned(m,view)))) return -EINVAL;
    uint32_t at=0;
    for(;at<view->bytes;at+=4096) {
        int err=install?as_map_borrowed(m->as,view->va+at,view->physical+at,
            PTE_U|PTE_W|(view->uncached?PTE_PCD|PTE_PWT:0)):
            as_revoke_borrowed(m->as,view->va+at,view->physical+at);
        if(err) {
            if(install) while(at) {
                at-=4096; (void)as_revoke_borrowed(m->as,view->va+at,view->physical+at);
            }
            return err;
        }
    }
    return 0;
}
static struct mm_pin *part(struct ndis_user_memory *m,unsigned i)
{ return i?&m->image_parts[i-1]:&m->image_pin; }
static bool released(const struct ndis_user_memory *m,uint32_t at)
{ unsigned page=at/4096;return !!(m->released[page/8]&(1u<<(page%8))); }
bool ndis_user_image_owned(const struct ndis_user_memory *m)
{
    if(!m || m->retained || !m->physical || !m->image_part_count || !mm_pin_valid) return false;
    for(unsigned i=0;i<m->image_part_count;i++) {
        const struct mm_pin *pin=i?&m->image_parts[i-1]:&m->image_pin;
        if(pin->ticket && !mm_pin_valid(pin,m->generation)) return false;
    }
    return true;
}
static void release(void *ctx,void *image,uint32_t bytes)
{
    struct ndis_user_memory *m=ctx;
    if(m->retained || !m->physical || image!=P2V(m->physical) || bytes>m->bytes) return;
    while(m->mapped) {
        uint32_t at=m->mapped-4096;
        if(released(m,at)) { m->mapped=at;continue; }
        if(as_revoke_borrowed(m->as,m->execution_base+at,m->physical+at)) {
            m->retained=true; return;
        }
        m->mapped=at;
    }
    for(unsigned i=0;i<m->image_part_count;i++) {
        struct mm_pin *pin=part(m,i);
        if(pin->ticket && (!mm_unpin || mm_unpin(pin,m->generation))) { m->retained=true;return; }
        pin->ticket=0;
    }
    for(uint32_t at=0;at<m->bytes;at+=4096) if(!released(m,at)) mm_free(m->physical+at,MM_NET);
    m->physical=m->bytes=0;
    m->image_part_count=0;memset(m->released,0,sizeof(m->released));
}
static void *allocate(void *ctx,uint32_t preferred,uint32_t bytes,uint32_t *base)
{
    (void)preferred;
    struct ndis_user_memory *m=ctx;
    if(!stopped(m) || m->physical || !mm_pin || !mm_unpin || !bytes ||
       bytes>NDIS_IMAGE_LIMIT || PAGE_ALIGN_UP(bytes)>m->reserved_bytes ||
       m->execution_base<0x10000 || (m->execution_base&4095) ||
       m->execution_base>=0xc0000000 || PAGE_ALIGN_UP(bytes)>0xc0000000-m->execution_base) return 0;
    m->bytes=PAGE_ALIGN_UP(bytes); m->physical=pmm_alloc_contig(m->bytes/4096);
    if(!m->physical) { m->bytes=0; return 0; }
    mm_claim(m->physical,m->bytes/4096,MM_NET);
    m->image_pin=(struct mm_pin){.first_pfn=m->physical/4096,.pages=m->bytes/4096,
        .generation=m->generation,.address_mask=UINT32_MAX,.alignment=4096,.direction=MM_PIN_CPU};
    m->image_part_count=1;
    if(mm_pin(&m->image_pin)) { release(m,P2V(m->physical),bytes); return 0; }
    for(;m->mapped<m->bytes;m->mapped+=4096) {
        if(as_map_borrowed(m->as,m->execution_base+m->mapped,m->physical+m->mapped,PTE_U|PTE_W)) {
            release(m,P2V(m->physical),bytes); return 0;
        }
    }
    *base=m->execution_base; return P2V(m->physical);
}
static int resident(void *ctx,void *image,uint32_t bytes,uint32_t base)
{
    struct ndis_user_memory *m=ctx;
    if(!stopped(m) || !m->physical || !mm_pin_valid ||
       !ndis_user_image_owned(m) || image!=P2V(m->physical) ||
       bytes>m->bytes || base!=m->execution_base) return 0;
    for(uint32_t at=0;at<bytes;at+=4096) {
        uint32_t pte=0;
        if(as_lookup(m->as,base+at,&pte)!=m->physical+at ||
           (pte&(PTE_P|PTE_U|PTE_BORROWED))!=(PTE_P|PTE_U|PTE_BORROWED) ||
           (pte&(PTE_PCD|PTE_PWT)) || !ledger_page_pinned((m->physical+at)/4096)) return 0;
    }
    return 1;
}
static int user_import(void *ctx,const struct ndis_export *symbol,uint32_t *address)
{
    struct ndis_user_memory *m=ctx;
    for(unsigned i=0;i<m->export_count;i++) {
        const struct ndis_user_export *e=&m->exports[i];
        if(e->symbol!=symbol || !e->bytes || e->address<0x10000 || e->address>=0xc0000000 ||
           e->bytes>0xc0000000-e->address || !as_range_ok(m->as,e->address,e->bytes,false)) continue;
        for(uint32_t at=0;at<e->bytes;) {
            uint32_t pte=0,phys=as_lookup(m->as,e->address+at,&pte);
            if(!(pte&PTE_U) || !ledger_page_pinned(phys/4096)) return 0;
            if(pte&PTE_W) return 0; /* immutable function veneers and tick data */
            uint32_t step=4096-((e->address+at)&4095);
            if(step>=e->bytes-at) break;
            at+=step;
        }
        *address=e->address; return 1;
    }
    return 0;
}
static int seal_code(void *ctx,const struct pe_image *p)
{
    struct ndis_user_memory *m=ctx;
    if(!stopped(m) || !p || p->base!=m->execution_base || p->size>m->bytes) return 0;
    for(unsigned i=0;i<p->section_count;i++)
        if(p->sections[i].rva>p->size || p->sections[i].span>p->size-p->sections[i].rva) return 0;
    unsigned runs=1;
    for(uint32_t at=4096;at<m->bytes;at+=4096)
        if(pe_discardable_page(p,at)!=pe_discardable_page(p,at-4096)) runs++;
    if(runs>16 || m->image_part_count!=1 || !ndis_user_image_owned(m)) return 0;
    if(runs>1) {
        /* No foreign execution/DMA has started. Claimed backing remains owned
         * across this bounded unpin/re-pin transaction. Failure rolls back the
         * entire pre-entry image; no partially split object is published. */
        if(mm_unpin(&m->image_pin,m->generation)) return 0;
        m->image_pin.ticket=0;m->image_part_count=0;
        for(uint32_t start=0;start<m->bytes;) {
            uint32_t end=start+4096;
            while(end<m->bytes && pe_discardable_page(p,end)==pe_discardable_page(p,start)) end+=4096;
            struct mm_pin *pin=part(m,m->image_part_count++);
            *pin=(struct mm_pin){.first_pfn=(m->physical+start)/4096,.pages=(end-start)/4096,
                .generation=m->generation,.address_mask=UINT32_MAX,.alignment=4096,.direction=MM_PIN_CPU};
            if(mm_pin(pin)) return 0;
            start=end;
        }
    }
    for(uint32_t at=0;at<p->size;at+=4096)
        if((pe_page_flags(p,at)&0x20000000u) && as_seal_borrowed(m->as,p->base+at,m->physical+at)) return 0;
    return 1;
}
static int discard_page(void *ctx,uint32_t page)
{
    struct ndis_user_memory *m=ctx;
    if(released(m,page)) return 1;
    for(unsigned i=0;i<m->image_part_count;i++) {
        struct mm_pin *pin=part(m,i);
        uint32_t start=pin->first_pfn*4096-m->physical,bytes=pin->pages*4096;
        if(start!=page || !pin->ticket) continue;
        for(uint32_t at=start;at<start+bytes;at+=4096)
            if(as_revoke_borrowed(m->as,m->execution_base+at,m->physical+at)) { m->retained=true;return 0; }
        struct mm_pin saved=*pin;pin->ticket=0;
        if(mm_unpin(&saved,m->generation)) { m->retained=true;return 0; }
        for(uint32_t at=start;at<start+bytes;at+=4096) {
            unsigned n=at/4096;m->released[n/8]|=(uint8_t)(1u<<(n%8));
            mm_free(m->physical+at,MM_NET);
        }
        return 1;
    }
    return 0;
}
static int discard_init(void *ctx,struct pe_image *p)
{
    struct ndis_user_memory *m=ctx;
    if(!stopped(m) || !ndis_user_image_owned(m) || p->image!=P2V(m->physical) ||
       p->base!=m->execution_base || p->size>m->bytes) return 0;
    return pe_discard(p,m,discard_page);
}
void ntimage_user_platform(struct ntimage_platform *p,struct ndis_user_memory *m)
{
    *p=(struct ntimage_platform){.memory={.context=m,.allocate=allocate,.release=release},
        .resident=resident,.image_budget=m->reserved_bytes,.user_host=true,.user_import=user_import,
        .flag_table=m->flag_table,.flag_workspace=m->flag_workspace,.seal_code=seal_code,.discard_init=discard_init,
        .vxd_provider=m->vxd_provider};
}
