/* Production resident/protected write probe with fake page observations.
 * No faulting CPU access or foreign code. SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/ndis/userhost_kernel.h"
#include <ciuki/kernel.h>
static uint32_t ptes[8],pinned[8];
static unsigned observed;
static uint8_t image_bytes[8192];
static struct ndis_flag_table flags;
static bool owned(void *ctx,uint32_t generation) { (void)ctx;return generation==7; }
bool as_range_ok(const struct aspace *as,uint32_t address,uint32_t bytes,bool write)
{
    (void)as;
    if(!bytes || address<0x100000 || address>=0x108000 || bytes>0x108000-address) return false;
    for(unsigned i=(address-0x100000)/4096;i<=(address-0x100000+bytes-1)/4096;i++)
        if((ptes[i]&(PTE_P|PTE_U))!=(PTE_P|PTE_U) || (write && !(ptes[i]&PTE_W))) return false;
    return true;
}
uint32_t as_lookup(const struct aspace *as,uint32_t address,uint32_t *pte)
{
    (void)as;observed++;
    if(address<0x100000 || address>=0x108000) return 0;
    unsigned index=(address-0x100000)/4096;
    if(pte) *pte=ptes[index];
    return (ptes[index]&PTE_P)?0x80000+index*4096:0;
}
bool ledger_page_pinned(uint32_t pfn)
{ return pfn>=0x80 && pfn<0x88 && pinned[pfn-0x80]; }
#include "flag_probe.inc"
int main(void)
{
    struct ntimage image={.loaded=true,.platform={.flag_table=&flags},
        .pe={.image=image_bytes,.base=0x102000,.size=sizeof(image_bytes),.section_count=2,
             .sections={{.rva=0,.span=4096,.flags=0xe0000000u},
                        {.rva=4096,.span=4096,.flags=0xc0000000u}}}};
    struct ndis_user_host host={.image=&image,.generation=7,.state=NDIS_HOST_LIVE,.ops={.owned=owned}};
    struct task task={.ndis_user_host=&host};
    flags=(struct ndis_flag_table){.sealed=true,.base=image.pe.base,.size=image.pe.size};
    for(unsigned i=0;i<8;i++) { ptes[i]=PTE_P|PTE_U|PTE_W;pinned[i]=1; }
    ptes[2]&=~PTE_W;ptes[3]&=~PTE_W; /* protected original writable PE */
    uint8_t before[sizeof(image_bytes)];memset(image_bytes,0x3c,sizeof(image_bytes));memcpy(before,image_bytes,sizeof(before));
    unsigned checks=0;
    for(unsigned width=1;width<=4;width++) for(unsigned address=0x100000;address<=0x108000;address++) {
        observed=0;
        int expected=width<=0x108000-address;
        assert(flag_probe_write(&task,address,width)==expected);assert(observed<=3);checks++;
    }
    for(unsigned page=0;page<8;page++) for(unsigned mode=0;mode<6;mode++) {
        uint32_t saved=ptes[page];
        if(mode==0) ptes[page]&=~PTE_P;
        if(mode==1) ptes[page]&=~PTE_U;
        if(mode==2) ptes[page]|=PTE_PCD;
        if(mode==3) ptes[page]|=PTE_PWT;
        if(mode==4) pinned[page]=0;
        if(mode==5) ptes[page]&=~PTE_W;
        int expected=mode==5 && (page==2 || page==3);
        for(unsigned width=1;width<=4;width++) {
            uint32_t at=0x100000+page*4096;
            assert(flag_probe_write(&task,at,width)==expected);checks++;
            if(page) { assert(flag_probe_write(&task,at-1,width+1)==expected);checks++; }
        }
        ptes[page]=saved;pinned[page]=1;
    }
    for(unsigned mode=0;mode<8;mode++) {
        if(mode==0) image.pe.sections[0].flags&=~0x80000000u;
        if(mode==1) image.pe.sections[0].span=4095;
        if(mode==2) image.pe.sections[1].span=0; /* retired INIT */
        if(mode==3) flags.sealed=false;
        if(mode==4) flags.image_hash[0]++;
        if(mode==5) host.generation++;
        if(mode==6) host.state=NDIS_HOST_QUARANTINED;
        if(mode==7) task.ndis_user_host=NULL;
        uint32_t at=mode==1?0x102fff:mode==2?0x103000:0x102000;
        assert(!flag_probe_write(&task,at,1));checks++;
        image.pe.sections[0].flags|=0x80000000u;image.pe.sections[0].span=image.pe.sections[1].span=4096;
        flags.sealed=true;flags.image_hash[0]=0;host.generation=7;host.state=NDIS_HOST_LIVE;task.ndis_user_host=&host;
    }
    assert(!flag_probe_write(&task,0x102000,0));assert(!flag_probe_write(&task,0,1));
    assert(!flag_probe_write(&task,0xbfffffff,2));assert(!flag_probe_write(&task,0xc0000000,1));
    assert(!flag_probe_write(&task,UINT32_MAX,UINT32_MAX));
    assert(!memcmp(before,image_bytes,sizeof(before)) && host.state==NDIS_HOST_LIVE);
    printf("PASS %u production stack-write probes: original PE permissions, cross-page residency, pins/cache/retirement, no writes\n",checks+5);
    return 0;
}
