/* CPU-reset PCI boundary: real policy with a modeled configuration space.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../src/kernel/arch/sleep_pci.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t config[64];
static unsigned writes;
static uint32_t read_config(void *ctx,unsigned reg,unsigned bytes)
{
    (void)ctx;assert(reg+bytes<=64);uint32_t value=0;
    for(unsigned i=0;i<bytes;i++)value|=(uint32_t)config[reg+i]<<(8*i);return value;
}
static void write_config(void *ctx,unsigned reg,unsigned bytes,uint32_t value)
{
    (void)ctx;assert(reg+bytes<=64);writes++;
    for(unsigned i=0;i<bytes;i++) {
        /* A write to W1C Status, Secondary Status, BIST or the header type
         * is a driver bug even when a zero value happens to be harmless. */
        unsigned r=reg+i;assert(r!=6 && r!=7 && r!=14 && r!=15);
        if(config[14]==1)assert(r!=0x1e && r!=0x1f);
        if(config[14]==2)assert(r!=0x16 && r!=0x17);
        config[r]=(uint8_t)(value>>(8*i));
    }
}
int main(void)
{
    const struct sleep_pci_ops ops={read_config,write_config};
    for(unsigned type=0;type<3;type++) {
        for(unsigned i=0;i<64;i++)config[i]=(uint8_t)(i*7+1);
        config[14]=(uint8_t)type;config[4]=7;config[5]=0;
        struct sleep_pci_state saved;sleep_pci_save(&saved,&ops,NULL);
        for(unsigned r=0x10;r<0x3c;r++)config[r]=0;
        config[4]=0;config[12]=0;config[13]=0;
        if(type==1)config[0x1e]=0xa5;if(type==2)config[0x16]=0xa5;
        assert(!sleep_pci_restore(&saved,&ops,NULL));
        unsigned bars=type==0 ? 6 : type==1 ? 2 : 1;
        for(unsigned i=0;i<bars;i++)assert(read_config(NULL,0x10+4*i,4)==saved.config[4+i]);
        assert(read_config(NULL,4,2)==7 && read_config(NULL,12,2)==(saved.config[3]&65535));
        if(type==1)assert(config[0x1e]==0xa5);if(type==2)assert(config[0x16]==0xa5);
        unsigned before=writes;config[0]^=1;
        assert(sleep_pci_restore(&saved,&ops,NULL)<0 && writes==before);
    }
    puts("PASS reset context: PCI endpoint/bridge/CardBus BARs/windows, decode ordering, W1C/BIST exclusion and changed-device refusal");
    return 0;
}
