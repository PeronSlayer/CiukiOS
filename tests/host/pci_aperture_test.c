/* Shared pre-TTM whole-aperture lease: production owner on resource/map
 * models. SPDX-License-Identifier: GPL-2.0-only */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include "src/kernel/core/pci_aperture.c"

#define BASE 0xe0000000u
#define BYTES 8192u
struct ciuki_boot_info g_boot;
static struct pci_func function = {.vendor=0x10de,.device=0x0110,.class_code=3,.bar={0,BASE}};
static struct resource claim;
static unsigned claims, maps, unmaps, releases, quarantines;
static void *mapping;
static const char *mode;
static int is(const char *s) { return !strcmp(mode,s); }
unsigned pci_count(void) { return 1; }
const struct pci_func *pci_get(unsigned i) { return i ? NULL : &function; }
uint32_t pci_bar_bytes(const struct pci_func *f,unsigned bar) { assert(f==&function);return bar==1 ? BYTES : 0; }
uint32_t pci_bar_flags(const struct pci_func *f,unsigned bar)
{ assert(f==&function && bar==1);return PCI_RES_MEM | (is("unset") ? PCI_RES_UNSET : 0); }
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    assert(type==RES_MMIO && start==BASE && end==BASE+BYTES && !share && !strcmp(owner,"pci-bios-aperture"));
    claims++;
    /* A live/firmware scanout, heap or instance tail overlaps the WHOLE
     * BAR and must refuse it. The service never downgrades to a subrange. */
    if(is("scanout") || is("heap") || is("tail"))return -EINVAL;
    claim=(struct resource){.start=start,.end=end,.generation=17,.state=RS_CLAIMED};return 1;
}
const struct resource *registry_get(unsigned i) { assert(i==1);return &claim; }
int registry_activate(int h,gen_t g)
{
    assert(h==1 && g==17 && mapping && claim.state==RS_CLAIMED);
    if(is("activate"))return -EIO;
    claim.state=RS_ACTIVE;return 0;
}
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{
    assert(h==1 && g==17 && !mapping && claim.state==RS_ACTIVE && proof(h,g));
    assert(!proof(h+1,g) && !proof(h,g+1));
    if(is("quiesce"))return -EIO;
    claim.state=RS_QUIESCING;return 0;
}
int registry_release(int h,gen_t g)
{
    assert(h==1 && g==17 && !mapping && (claim.state==RS_CLAIMED || claim.state==RS_QUIESCING));releases++;
    if(is("release"))return -EIO;
    claim.state=RS_RELEASED;return 0;
}
int registry_quarantine(int h,gen_t g) { assert(h==1 && g==17 && !mapping);quarantines++;return 0; }
void *vmm_ioremap(uint32_t base,uint32_t bytes,int cache,int *applied)
{
    assert(base==BASE && bytes==BYTES && cache==VMM_CACHE_WC && !mapping);maps++;
    if(is("recursive"))assert(!pci_bios_aperture_map(&function,1,BYTES));
    assert(pci_bios_aperture_idle()==-EBUSY);
    if(is("map"))return NULL;
    *applied=VMM_CACHE_UC; /* legitimate WC fallback */
    mapping=calloc(1,bytes);assert(mapping);return mapping;
}
void vmm_iounmap(void *p,uint32_t bytes) { assert(p==mapping && bytes==BYTES);free(p);mapping=NULL;unmaps++; }
int main(int argc,char **argv)
{
    assert(argc==2);mode=argv[1];
    g_boot.kernel_start=0x100000;g_boot.kernel_end=0x200000;
    g_boot.e820_count=1;g_boot.e820[0]=(struct ciuki_e820){.length=0x20000000,.type=CBI_E820_RAM};
    if(is("ram"))g_boot.e820[0].base=BASE;
    struct pci_func p=function;
    if(is("requester"))p.device++;
    uint32_t bytes=is("partial") ? BYTES/2 : BYTES;
    bool early=is("ram") || is("requester") || is("partial") || is("unset");
    bool conflict=is("scanout") || is("heap") || is("tail");
    bool fault=is("activate") || is("quiesce") || is("release");
    assert(!pci_bios_aperture_idle());
    void *m=pci_bios_aperture_map(&p,1,bytes);
    if(early || conflict || is("map") || is("activate"))assert(!m);
    else {
        assert(m && pci_bios_aperture_idle()==-EBUSY);
        /* Every page is writable before the first script memory access. */
        memset(m,0x5a,BYTES);
        assert(!pci_bios_aperture_map(&function,1,BYTES));
        struct pci_func other=function;other.device++;
        assert(pci_bios_aperture_unmap(&other,m,BYTES)==-EINVAL);
        assert(pci_bios_aperture_unmap(&function,m,BYTES/2)==-EINVAL);
        assert(pci_bios_aperture_unmap(&function,(uint8_t *)m+1,BYTES)==-EINVAL);
        assert(pci_bios_aperture_unmap(&function,m,BYTES)==(fault ? -EIO : 0));
    }
    assert(!mapping && unmaps==(maps && !is("map") ? 1u : 0u));
    if(fault) {
        assert(quarantines==1 && pci_bios_aperture_status(&function)==-EIO && pci_bios_aperture_idle()==-EBUSY);
        unsigned before=claims;
        assert(!pci_bios_aperture_map(&function,1,BYTES) && before==claims);
    } else {
        assert(!quarantines && !pci_bios_aperture_status(&function) && !pci_bios_aperture_idle());
        if(early)assert(!claims && !maps && !releases);
        if(conflict)assert(claims==1 && !maps && !releases);
        if(is("map"))assert(releases==1);
    }
    fprintf(stderr,"shared PCI BIOS aperture %s: PASS\n",mode);
    return 0;
}
