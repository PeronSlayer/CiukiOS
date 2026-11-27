/* Actual NV ROM borrower on modeled PCI config/claims, including cleanup
 * faults. No GPU emulator or physical-access test. SPDX-License-Identifier: GPL-2.0-only */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#define CIUKI_CPU_H
#define KERNEL_VBASE 0xc0000000u
static uint32_t irq_save(void);
static void irq_restore(uint32_t);
static void outl(uint16_t, uint32_t);
static void cpu_outw(uint16_t, uint16_t);
static uint32_t inl(uint16_t);
#include "src/kernel/core/pci_rom.c"
#include "src/kernel/drivers/video/nv2d/rom.c"

#define BASE 0xe0000000u
#define BYTES 0x20000u
struct ciuki_boot_info g_boot;
static struct pci_func function = {.bus=0,.dev=2,.vendor=0x10de,.device=0x0110,.class_code=3,.command=2};
static struct resource claim;
static uint8_t image[BYTES];
static uint32_t command=0xa5000002u, rom_bar=BASE, saved_bar=BASE, selector, window=BYTES;
static uint32_t resource_flags=PCI_RES_MEM|PCI_RES_READONLY;
static unsigned configs, writes, locks, claims, maps, unmaps, activations, quiesces, releases, quarantines;
static const char *mode;
static bool held;
static void *mapping;
static int is(const char *s) { return !strcmp(mode,s); }
static uint32_t expected_base(void) { return is("no-assignment") ? 0xfebe0000u : BASE; }
static uint32_t irq_save(void) { assert(!locks++);return 0x200; }
static void irq_restore(uint32_t f) { assert(f==0x200 && locks==1);locks--; }
static void cpu_outw(uint16_t p,uint16_t v) { (void)p;(void)v;abort(); }
static void outl(uint16_t port,uint32_t value)
{
    assert(locks==1);
    if(port==0xcf8) { selector=value;return; }
    assert(port==0xcfc && (selector&255)==0x30); /* Never touch command/status or resize. */
    assert(value==saved_bar || (value&~1u)==expected_base());
    writes++;
    if(is("enable") && writes==1)return;
    if(is("restore") && writes==2)return;
    rom_bar=value;
}
static uint32_t inl(uint16_t port)
{
    assert(port==0xcfc && locks==1);
    assert((selector&~255u)==(0x80000000u|(uint32_t)function.bus<<16|(uint32_t)function.dev<<11));
    configs++;
    switch(selector&255) {
    case 0:return is("removed") ? UINT32_MAX : ((uint32_t)function.device<<16|function.vendor);
    case 4:return is("command-removed") ? UINT32_MAX : command;
    case 0x30:return rom_bar;
    default:abort();
    }
}
unsigned pci_count(void) { return 1; }
bool pci_inventory_complete(void) { return true; }
const struct pci_func *pci_get(unsigned i) { return i ? NULL : &function; }
uint32_t pci_bar_bytes(const struct pci_func *p,unsigned bar) { assert(p==&function);return bar==PCI_BAR_ROM ? window : 0; }
uint32_t pci_bar_flags(const struct pci_func *p,unsigned bar) { assert(p==&function);return bar==PCI_BAR_ROM ? resource_flags : 0; }
unsigned registry_count(void) { return held ? 1 : 0; }
int registry_claim(enum res_type type,uint32_t base,uint32_t end,const char *owner,bool share)
{
    assert(!held && type==RES_MMIO && base==expected_base() && end==base+BYTES && !share && !strcmp(owner,"pci-rom"));
    claims++;
    if(is("conflict"))return -EBUSY;
    held=true;claim=(struct resource){.type=type,.start=base,.end=end,.owner=owner,.generation=7,.state=RS_CLAIMED};
    return 9;
}
const struct resource *registry_get(unsigned h) { assert(h==9 && held);return &claim; }
int registry_activate(int h,gen_t g)
{
    assert(h==9 && g==7 && held && mapping && !writes);activations++;
    if(is("activate"))return -EIO;
    claim.state=RS_ACTIVE;return 0;
}
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{
    assert(h==9 && g==7 && held && !mapping && rom_bar==saved_bar && command==0xa5000002u);
    assert(claim.state==RS_ACTIVE && proof(h,g) && !proof(h+1,g) && !proof(h,g+1));quiesces++;
    if(is("quiesce"))return -EIO;
    claim.state=RS_QUIESCING;return 0;
}
int registry_release(int h,gen_t g)
{
    assert(h==9 && g==7 && held && !mapping && rom_bar==saved_bar);releases++;
    assert(claim.state==RS_CLAIMED || claim.state==RS_QUIESCING);
    if(is("release"))return -EIO;
    claim.state=RS_RELEASED;held=false;return 0;
}
int registry_quarantine(int h,gen_t g)
{
    assert(h==9 && g==7 && held && !mapping);quarantines++;claim.state=RS_QUARANTINED;return 0;
}
void *vmm_ioremap(uint32_t base,uint32_t bytes,int cache,int *applied)
{
    assert(base==expected_base() && bytes<=65536 && cache==VMM_CACHE_UC && held && !mapping && !writes);
    assert(bytes<=window);maps++;*applied=VMM_CACHE_UC;
    assert(nv2d_rom_unload_ready()==-EBUSY);
    if(is("recursive")) {
        unsigned char discarded[64];
        assert(nv2d_rom_copy(&function,discarded,sizeof(discarded))==-EBUSY);
    }
    if(is("map"))return NULL;
    mapping=malloc(bytes);assert(mapping);memcpy(mapping,image,bytes);return mapping;
}
void vmm_iounmap(void *p,uint32_t bytes)
{
    assert(p==mapping && bytes<=65536 && held);unmaps++;free(mapping);mapping=NULL;
}
uint32_t vmm_kernel_pte(uint32_t va) { (void)va;abort(); }
void *vmm_reserve_mmio(uint32_t bytes) { (void)bytes;abort(); }
void *vmm_replace_mmio(void *p,uint32_t capacity,uint32_t base,uint32_t bytes)
{ (void)p;(void)capacity;(void)base;(void)bytes;abort(); }
void vmm_release_mmio(void *p,uint32_t bytes) { (void)p;(void)bytes;abort(); }
static void one_image(unsigned at,unsigned bytes,bool last)
{
    image[at]=0x55;image[at+1]=0xaa;image[at+0x18]=0x20;
    memcpy(image+at+0x20,"PCIR",4);
    image[at+0x30]=(uint8_t)(bytes/512);
    image[at+0x31]=(uint8_t)(bytes/512>>8);
    image[at+0x35]=last?0x80:0;
}
int main(int argc,char **argv)
{
    assert(argc==2);mode=argv[1];
    g_boot.kernel_start=0x100000;g_boot.kernel_end=0x200000;
    g_boot.e820_count=1;g_boot.e820[0]=(struct ciuki_e820){.base=0,.length=0x20000000,.type=CBI_E820_RAM};
    one_image(0,512,true);
    uint32_t capacity=65536;
    int expected=512;
    if(is("multi")) { one_image(0,512,false);one_image(512,1024,true);expected=1536; }
    if(is("enabled")) saved_bar=rom_bar=BASE|1;
    if(is("bad-signature")) { image[0]=0;expected=-EINVAL; }
    if(is("bad-pcir")) { image[0x18]=0xff;image[0x19]=0xff;expected=-EINVAL; }
    if(is("zero-length")) { image[0x30]=0;expected=-EINVAL; }
    if(is("image-overrun")) { one_image(0,BYTES+512,true);expected=-EINVAL; }
    if(is("capacity")) { one_image(0,65536,true);capacity=4096;expected=-ENOSPC; }
    if(is("unterminated")) { one_image(0,65536,false);expected=-ENOSPC; }
    if(is("last-header")) { capacity=512+32;one_image(0,512,false);one_image(512,512,true);expected=-EINVAL; }
    if(is("conflict")) expected=-EBUSY;
    if(is("map")) expected=-ENOMEM;
    if(is("enable")) expected=-ENODEV;
    bool unsafe=is("restore")||is("activate")||is("quiesce")||is("release");
    if(unsafe)expected=-EIO;
    bool early=is("no-size")||is("bad-flags")||is("unaligned")||is("ram")||
        is("kernel")||is("overflow")||is("memory-off")||is("removed")||is("command-removed")||is("requester")||is("header");
    if(is("no-assignment")) saved_bar=rom_bar=0;
    if(is("no-size")) window=0;
    if(is("bad-flags")) resource_flags&=~PCI_RES_MEM;
    if(is("unaligned")) saved_bar=rom_bar=BASE+2048;
    if(is("ram")) g_boot.e820[0].base=BASE;
    if(is("kernel")) { g_boot.kernel_start=BASE;g_boot.kernel_end=BASE+BYTES; }
    if(is("overflow")) { saved_bar=rom_bar=0xfffff800u;window=2048; }
    if(is("memory-off")) command&=~2u;
    if(is("header")) function.header_type=1;
    struct pci_func requester=function;
    if(is("requester"))requester.device++;
    if(early)expected=-ENODEV;
    unsigned char out[65536+16];memset(out,0xcc,sizeof(out));
    assert(!nv2d_rom_unload_ready());
    assert(nv2d_rom_copy(&requester,out,capacity)==expected);
    for(unsigned i=capacity;i<sizeof(out);i++)assert(out[i]==0xcc);
    assert(!mapping && !locks);
    assert(activations == (maps && !is("map") ? 1u : 0u));
    if(expected>0) { assert(!memcmp(out,image,(size_t)expected));assert(!nv2d_rom_unload_ready()); }
    if(unsafe) {
        assert(held && quarantines==1 && nv2d_rom_unload_ready()==-EBUSY);
        unsigned before=configs, claims_before=claims, releases_before=releases;
        assert(nv2d_rom_copy(&requester,out,capacity)==-EIO);
        assert(configs==before && claims==claims_before && releases==releases_before && held);
    } else {
        assert(!held && !quarantines && !nv2d_rom_unload_ready() && rom_bar==saved_bar);
        if(early)assert(!claims && !maps && !writes);
        else if(is("conflict"))assert(claims==1 && !maps && !writes);
        else if(is("map"))assert(releases==1 && !writes && !unmaps && !quiesces);
        else assert(writes==2 && unmaps==1 && quiesces==1 && releases==1);
    }
    fprintf(stderr,"nv2d ROM %s: PASS\n",mode);return 0;
}
