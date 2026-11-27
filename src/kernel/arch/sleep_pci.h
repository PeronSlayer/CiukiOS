/* PCI header restore after reset, without writing W1C status/BIST fields.
 * Bridge windows precede child endpoints. Native owners already stopped DMA.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SLEEP_PCI_H
#define CIUKI_SLEEP_PCI_H
#include <stdint.h>
struct sleep_pci_state { uint32_t config[16]; };
struct sleep_pci_ops {
    uint32_t (*read)(void *,unsigned,unsigned);
    void (*write)(void *,unsigned,unsigned,uint32_t);
};
static inline void sleep_pci_save(struct sleep_pci_state *s,const struct sleep_pci_ops *o,void *ctx)
{for(unsigned i=0;i<16;i++)s->config[i]=o->read(ctx,i*4,4);}
static inline int sleep_pci_restore(const struct sleep_pci_state *s,const struct sleep_pci_ops *o,void *ctx)
{
    unsigned type=(s->config[3]>>16)&127;
    if(type>2 || o->read(ctx,0,4)!=s->config[0])return -1;
    o->write(ctx,4,2,s->config[1]&~7u); /* decode/BM off while BARs move */
    if(type==1) {
        o->write(ctx,0x18,4,s->config[6]);
        o->write(ctx,0x1c,2,s->config[7]); /* do not write Secondary Status */
        for(unsigned r=0x20;r<=0x30;r+=4)o->write(ctx,r,4,s->config[r/4]);
        o->write(ctx,0x38,4,s->config[14]);
        o->write(ctx,0x3e,2,s->config[15]>>16);
    } else if(type==2) {
        for(unsigned r=0x18;r<=0x38;r+=4)o->write(ctx,r,4,s->config[r/4]);
        o->write(ctx,0x3e,2,s->config[15]>>16);
    } else o->write(ctx,0x30,4,s->config[12]);
    unsigned bars=type==0 ? 6 : type==1 ? 2 : 1;
    for(unsigned i=0;i<bars;i++) {
        unsigned r=0x10+4*i;o->write(ctx,r,4,s->config[r/4]);
        if(o->read(ctx,r,4)!=s->config[r/4])return -1;
    }
    o->write(ctx,0x0c,2,s->config[3]);
    o->write(ctx,0x3c,1,s->config[15]);
    o->write(ctx,4,2,s->config[1]);
    return o->read(ctx,4,2)==(s->config[1]&65535) ? 0 : -1;
}
#endif
