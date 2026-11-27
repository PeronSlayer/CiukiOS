/* SPDX-License-Identifier: MIT
 * Real owner PCI backend with a CF8/CFC model; no privileged host access. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/registry.h>
#define CIUKI_CPU_H
static uint8_t config[2][256];
static uint32_t address=0x12345678;
static unsigned accesses, depth;
static struct pci_func owner={.bus=1,.dev=2,.fn=3,.vendor=0x10de,.device=0x0110};
static struct pci_func peer={.bus=0,.dev=0,.fn=1,.vendor=0x10de,.device=0x01a4};
static uint32_t irq_save(void) { assert(!depth);depth=1;return 7; }
static void irq_restore(uint32_t f) { assert(depth==1 && f==7);depth=0; }
static unsigned selected(void) { return ((address>>8)&0xffff)==0x113 ? 0 : 1; }
static uint32_t inl(uint16_t port)
{
    assert(depth==1);accesses++;
    if(port==0xcf8)return address;
    assert(port==0xcfc && (address&0x80000000));
    unsigned at=address&0xfc;uint32_t value=0;
    for(unsigned i=0;i<4;i++)value|=(uint32_t)config[selected()][at+i]<<(i*8);
    return value;
}
static void outl(uint16_t port,uint32_t value)
{
    assert(depth==1);accesses++;
    if(port==0xcf8){address=value;return;}
    assert(port==0xcfc);
    unsigned at=address&0xfc;
    for(unsigned i=0;i<4;i++)config[selected()][at+i]=value>>(i*8);
}
static uint16_t cpu_inw(uint16_t port)
{ assert(port==0xcfc);return (uint16_t)inl(port); }
static void cpu_outw(uint16_t port,uint16_t value)
{
    assert(depth==1 && (port==0xcfc || port==0xcfe));accesses++;
    unsigned at=(address&0xfc)+(port-0xcfc);
    for(unsigned i=0;i<2;i++)config[selected()][at+i]=value>>(i*8);
}
static void outb(uint16_t port,uint8_t value)
{ assert(depth==1 && port>=0xcfc && port<=0xcff);accesses++;config[selected()][(address&0xfc)+port-0xcfc]=value; }
#include "../../src/kernel/drivers/video/nv2d/mesa_pci.h"
static bool platform_lost;
const struct pci_func *display_driver_owner(void) { return &owner; }
unsigned pci_count(void) { return 2; }
const struct pci_func *pci_get(unsigned i) { return i==0 ? &owner : i==1 ? &peer : NULL; }
static void init(void)
{
    memset(config,0,sizeof(config));platform_lost=false;
    uint32_t id=(uint32_t)owner.device<<16 | owner.vendor;
    memcpy(config[0],&id,4);id=(uint32_t)peer.device<<16 | peer.vendor;memcpy(config[1],&id,4);
    config[0][4]=7;config[0][6]=0xf9;config[0][7]=0x91;
    address=0x12345678;accesses=depth=0;
}
int main(void)
{
    init();uint32_t value;
    assert(!nv2d_pci_read(platform_lost,0x113,0,4,&value) && value==0x011010de);
    assert(!nv2d_pci_read(platform_lost,1,0,4,&value) && value==0x01a410de);
    assert(!nv2d_pci_read(platform_lost,0x113,7,1,&value) && value==0x91);
    assert(!nv2d_pci_write(platform_lost,0x113,4,2,2) && config[0][4]==2 && config[0][6]==0xf9 && config[0][7]==0x91);
    assert(!nv2d_pci_write(platform_lost,0x113,0x3c,1,11) && config[0][0x3c]==11);
    assert(!nv2d_pci_write(platform_lost,0x113,0x10,4,0xe0000008));
    assert(!nv2d_pci_read(platform_lost,0x113,0x10,4,&value) && value==0xe0000008);
    assert(!nv2d_pci_master_command(1) && (config[0][4]&4));
    config[0][4]=0;assert(!nv2d_pci_master_command(0) && !platform_lost); /* already decode-disabled */
    unsigned before=accesses;
    assert(nv2d_pci_write(platform_lost,1,4,2,7)==-EACCES && nv2d_pci_write(platform_lost,0x114,4,2,7)==-EACCES);
    assert(nv2d_pci_read(platform_lost,0x113,1,4,&value)==-EINVAL && nv2d_pci_read(platform_lost,0x113,256,1,&value)==-EINVAL);
    assert(nv2d_pci_read(platform_lost,0x113,0,3,&value)==-EINVAL && nv2d_pci_read(platform_lost,0x113,0,4,NULL)==-EINVAL);
    assert(accesses==before && address==0x12345678 && !depth);
    config[0][0]=0xff;config[0][1]=0xff;
    assert(nv2d_pci_master_command(1)==-ENODEV && !(config[0][4]&4));
    assert(nv2d_pci_read(platform_lost,0x113,0x10,4,&value)==-ENODEV && value==0xffffffff);
    assert(nv2d_pci_write(platform_lost,0x113,0x10,4,0)==-ENODEV && address==0x12345678 && !depth);
    before=accesses;platform_lost=true;
    assert(nv2d_pci_read(platform_lost,0x113,0,4,&value)==-ENODEV && nv2d_pci_write(platform_lost,0x113,4,2,7)==-EACCES);
    assert(accesses==before);
    puts("Bound PCI platform: CF8 locking/restore, identity, widths, W1C-safe command writes, read-only peers, DMA off without decode, lost/invalid refusals PASS");
    return 0;
}
