/* ACPI real-mode wake workspace and CPU context, kernel private.
 * Firmware owns the S4BIOS memory image and boot restore; S3 retains RAM.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/arch.h>
#include <ciuki/power_sleep.h>
#include <ciuki/registry.h>
#include "sleep_pci.h"
#define WAKE_PHYS 0x18000u
extern const uint8_t acpi_wake_blob[], acpi_wake_blob_end[];
extern const uint32_t acpi_wake_pd_offset;
extern int acpi_arch_checkpoint(int (*)(void *), void *);
extern void fpu_power_save(void);
static uint32_t wake_pd, wake_pt;
static uint64_t mtrr[512], fixed[11], def_type, pat;
static unsigned variables;
static bool have_mtrr, have_fixed, have_pat;
static uint32_t debug_registers[6];
static const unsigned fixed_msr[11]={0x250,0x258,0x259,0x268,0x269,0x26a,0x26b,0x26c,0x26d,0x26e,0x26f};
volatile uint32_t acpi_arch_did_reset;
static struct sleep_pci_state pci_saved[32];
static uint32_t pci_read_sleep(void *ctx,unsigned r,unsigned bytes)
{
    const struct pci_func *p=ctx;
    outl(0xcf8,0x80000000u|(uint32_t)p->bus<<16|p->dev<<11|p->fn<<8|(r&~3u));
    uint32_t value=inl(0xcfc)>>(8*(r&3));
    return bytes==4 ? value : value&((1u<<(8*bytes))-1);
}
static void pci_write_sleep(void *ctx,unsigned r,unsigned bytes,uint32_t value)
{
    const struct pci_func *p=ctx;
    outl(0xcf8,0x80000000u|(uint32_t)p->bus<<16|p->dev<<11|p->fn<<8|(r&~3u));
    if(bytes==4)outl(0xcfc,value);else if(bytes==2)cpu_outw((uint16_t)(0xcfc+(r&3)),(uint16_t)value);
    else outb((uint16_t)(0xcfc+(r&3)),(uint8_t)value);
}
static const struct sleep_pci_ops pci_sleep_ops={pci_read_sleep,pci_write_sleep};
/* fx-cardbus round 2: the functions of a CardBus card (and of a bridge on
 * it) are the PC Card port's: their socket is off while the machine sleeps
 * and comes back after this restore, so the port saves and restores their
 * headers itself around the socket's power (drivers/pcmcia/pccard.c, as
 * Linux's PCI core does for them in pci_pm_resume_noirq). A removed card's
 * inventory tombstone (vendor 0xffff) has no header at all. */
extern bool pccard_card_bus(unsigned bus) __attribute__((weak));
static bool sleep_skip(const struct pci_func *p)
{ return !p || p->vendor==0xffff || (pccard_card_bus && pccard_card_bus(p->bus)); }
uint32_t acpi_arch_wake_prepare(void)
{
    uint16_t kib, ebda;
    memcpy(&kib,P2V(0x413),2); memcpy(&ebda,P2V(0x40e),2);
    if ((uint32_t)kib*1024<WAKE_PHYS+PAGE_SIZE || (uint32_t)ebda*16<WAKE_PHYS+PAGE_SIZE ||
        !pmm_is_reserved(WAKE_PHYS) || (size_t)(acpi_wake_blob_end-acpi_wake_blob)>PAGE_SIZE) return 0;
    bool ram=false;
    for (unsigned i=0;i<g_boot.e820_count && i<CIUKI_E820_MAX;i++) {
        const struct ciuki_e820 *e=&g_boot.e820[i];
        if (e->type==1 && e->base<=WAKE_PHYS && e->length>=PAGE_SIZE &&
            WAKE_PHYS-e->base<=e->length-PAGE_SIZE) ram=true;
    }
    if (!ram) return 0;
    if (!wake_pd) {
        wake_pd=pmm_alloc(); if (!wake_pd) return 0;
        mm_claim(wake_pd,1,MM_TABLE);
        wake_pt=pmm_alloc();
        if (!wake_pt) { mm_free(wake_pd,MM_TABLE); wake_pd=0; return 0; }
        mm_claim(wake_pt,1,MM_TABLE);
    }
    uint32_t *pd=P2V(wake_pd), *pt=P2V(wake_pt);
    memset(pd,0,PAGE_SIZE); memset(pt,0,PAGE_SIZE);
    memcpy(pd+768,(uint32_t *)P2V(vmm_kernel_pd())+768,256*sizeof(uint32_t));
    pt[WAKE_PHYS/PAGE_SIZE]=WAKE_PHYS|PTE_P|PTE_W;
    pd[0]=wake_pt|PTE_P|PTE_W;
    memcpy(P2V(WAKE_PHYS),acpi_wake_blob,acpi_wake_blob_end-acpi_wake_blob);
    memcpy((uint8_t *)P2V(WAKE_PHYS)+acpi_wake_pd_offset,&wake_pd,4);
    return WAKE_PHYS;
}
int acpi_arch_sleep_enter(int (*enter)(void *),void *arg)
{
    /* Called with IF clear after device quiescence. Save the lazy FPU owner
     * before reset, so its next #NM restores the actual task image. */
    unsigned functions=pci_count();if(functions>32)return -ENOSPC;
    uint32_t selector=inl(0xcf8);
    for(unsigned i=0;i<functions;i++)if(!sleep_skip(pci_get(i)))sleep_pci_save(&pci_saved[i],&pci_sleep_ops,(void *)pci_get(i));
    fpu_power_save();
    __asm__ volatile("mov %%dr0,%0;mov %%dr1,%1;mov %%dr2,%2;mov %%dr3,%3;mov %%dr6,%4;mov %%dr7,%5"
        : "=r"(debug_registers[0]),"=r"(debug_registers[1]),"=r"(debug_registers[2]),"=r"(debug_registers[3]),"=r"(debug_registers[4]),"=r"(debug_registers[5]));
    uint32_t a,b,c,d; cpuid(1,&a,&b,&c,&d);
    have_mtrr=(d&(1u<<12))!=0; have_pat=(d&(1u<<16))!=0;
    if (have_mtrr) {
        uint64_t cap=rdmsr(0xfe); variables=(unsigned)(cap&255);
        have_fixed=(cap&256)!=0; def_type=rdmsr(0x2ff);
        for (unsigned i=0;i<variables*2;i++) mtrr[i]=rdmsr(0x200+i);
        if (have_fixed) for(unsigned i=0;i<11;i++) fixed[i]=rdmsr(fixed_msr[i]);
    }
    if(have_pat) pat=rdmsr(0x277);
    uint8_t elcr0=inb(0x4d0),elcr1=inb(0x4d1);
    uint64_t tsc=g_cpu_tsc ? read_tsc_unserialized() : 0;
    acpi_arch_did_reset=0;
    int result=acpi_arch_checkpoint(enter,arg);
    if(acpi_arch_did_reset && g_cpu_tsc)wrmsr(0x10,tsc);
    uint32_t cr0=read_cr0(),cr4=read_cr4(),cr3=read_cr3();
    write_cr0((cr0|CR0_CD)&~CR0_NW); wbinvd();
    write_cr4(cr4&~CR4_PGE);write_cr3(cr3);
    if(have_mtrr) {
        wrmsr(0x2ff,def_type&~(1ull<<11));
        for(unsigned i=0;i<variables*2;i++) wrmsr(0x200+i,mtrr[i]);
        if(have_fixed) for(unsigned i=0;i<11;i++) wrmsr(fixed_msr[i],fixed[i]);
    }
    if(have_pat) wrmsr(0x277,pat);
    if(have_mtrr) wrmsr(0x2ff,def_type);
    wbinvd();write_cr3(cr3);write_cr4(cr4);write_cr0(cr0);
    uint32_t debug_off=0;
    __asm__ volatile("mov %0,%%dr7"::"r"(debug_off));
    __asm__ volatile("mov %0,%%dr0;mov %1,%%dr1;mov %2,%%dr2;mov %3,%%dr3;mov %4,%%dr6"
        ::"r"(debug_registers[0]),"r"(debug_registers[1]),"r"(debug_registers[2]),"r"(debug_registers[3]),"r"(debug_registers[4]));
    /* Restore bridge buses/windows before looking up children by BDF. */
    for(unsigned pass=0;pass<2;pass++)for(unsigned i=0;i<functions;i++) {
        bool bridge=((pci_saved[i].config[3]>>16)&127)!=0;
        if(bridge!=(pass==0) || sleep_skip(pci_get(i)))continue;
        if(sleep_pci_restore(&pci_saved[i],&pci_sleep_ops,(void *)pci_get(i)))result=-5;
    }
    outl(0xcf8,selector);
    outb(0x4d0,elcr0);outb(0x4d1,elcr1);pic_pit_resume();
    __asm__ volatile("mov %0,%%dr7"::"r"(debug_registers[5]));
    return result;
}
