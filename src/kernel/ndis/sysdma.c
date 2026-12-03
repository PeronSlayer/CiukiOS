/* fx-ndis round 32 (agent G): system DMA through the 8237A controllers
 * (sysdma.h). SPDX-License-Identifier: GPL-2.0-only */
#include "sysdma.h"
#include <stddef.h>
/* Primary controller (channels 0-3): address 0x00+2c, count 0x01+2c, single
 * mask 0x0a, mode 0x0b, clear byte pointer 0x0c. Secondary (5-7): address
 * 0xc0+4c, count 0xc2+4c, mask 0xd4, mode 0xd6, clear byte pointer 0xd8.
 * Page registers per the PC AT. */
static const uint8_t page_port[8]={0x87,0x83,0x81,0x82,0,0x8b,0x89,0x8a};
static uint16_t address_port(unsigned c) { return c<4?(uint16_t)(c*2u):(uint16_t)(0xc0u+(c&3u)*4u); }
static uint16_t count_port(unsigned c) { return c<4?(uint16_t)(c*2u+1u):(uint16_t)(0xc2u+(c&3u)*4u); }
static uint16_t mask_port(unsigned c) { return c<4?0x0au:0xd4u; }
static uint16_t mode_port(unsigned c) { return c<4?0x0bu:0xd6u; }
static uint16_t pointer_port(unsigned c) { return c<4?0x0cu:0xd8u; }
void ndis_sysdma_mask(const struct ndis_sysdma_ops *o,unsigned c,bool masked)
{ o->out(o->context,mask_port(c),(uint8_t)((c&3u)|(masked?4u:0u))); }
/* Masked, the byte pointer cleared, the mode, the address (A15-A0, or A16-A1
 * for a 16-bit channel), the page (A23-A16, or A23-A17), the count less
 * one (bytes, or words), unmasked. */
void ndis_sysdma_program(const struct ndis_sysdma_ops *o,unsigned c,uint8_t mode,uint32_t physical,uint32_t bytes)
{
    const bool wide=c>=4;
    const uint32_t address=wide?(physical>>1)&0xffffu:physical&0xffffu;
    const uint8_t page=(uint8_t)(wide?(physical>>16)&0xfeu:(physical>>16)&0xffu);
    const uint32_t count=(wide?bytes/2u:bytes)-1u;
    ndis_sysdma_mask(o,c,true);
    o->out(o->context,pointer_port(c),0);
    o->out(o->context,mode_port(c),(uint8_t)((mode&0xfcu)|(c&3u)));
    o->out(o->context,address_port(c),(uint8_t)address);
    o->out(o->context,address_port(c),(uint8_t)(address>>8));
    o->out(o->context,page_port[c],page);
    o->out(o->context,count_port(c),(uint8_t)count);
    o->out(o->context,count_port(c),(uint8_t)(count>>8));
    ndis_sysdma_mask(o,c,false);
}
/* HalReadDmaCounter: the count register read until two reads agree on its
 * high byte (bounded), plus one, modulo 64 Ki; words for a 16-bit channel. */
uint32_t ndis_sysdma_read_count(const struct ndis_sysdma_ops *o,unsigned c)
{
    uint32_t count=0xffff00u,old;
    for(unsigned tries=0;tries<8;tries++) {
        old=count;
        o->out(o->context,pointer_port(c),0);
        count=o->in(o->context,count_port(c));
        count|=(uint32_t)o->in(o->context,count_port(c))<<8;
        if(!(0xffff00u&(old^count))) break;
    }
    count=(count+1u)&0xffffu;
    return c>=4?count*2u:count;
}
int ndis_sysdma_find(const struct ndis_sysdma *d,uint32_t handle)
{
    if(!d || !handle) return -1;
    for(unsigned i=0;i<NDIS_SYSDMA_CHANNELS;i++) if(d->channel[i].live && d->channel[i].handle==handle) return (int)i;
    return -1;
}
uint32_t ndis_sysdma_register(struct ndis_sysdma *d,const struct ndis_sysdma_description *q,uint32_t maximum,uint32_t handle,
                              unsigned *index)
{
    if(!d || !q || !index || !handle || !d->ops.out) return NDIS_SYSDMA_RESOURCES;
    const unsigned c=q->channel;
    /* HalpDmaInitializeEisaAdapter for a subordinate device: 8-bit on the
     * primary controller, 16-bit on the secondary; channel 4 cascades. */
    if(c>7 || c==4 || q->port || (q->width==0 && c>3) || (q->width==1 && c<5) || q->width>1) return NDIS_SYSDMA_RESOURCES;
    unsigned slot=NDIS_SYSDMA_CHANNELS;
    for(unsigned i=0;i<NDIS_SYSDMA_CHANNELS;i++) {
        if(d->channel[i].live && d->channel[i].channel==c) return NDIS_SYSDMA_RESOURCE_CONFLICT;   /* already this host's */
        if(!d->channel[i].live && slot==NDIS_SYSDMA_CHANNELS) slot=i;
    }
    if(slot==NDIS_SYSDMA_CHANNELS) return NDIS_SYSDMA_RESOURCES;
    const uint32_t block=c>=4?NDIS_SYSDMA_BLOCK_16:NDIS_SYSDMA_BLOCK_8;
    uint32_t bytes=4096;
    while(bytes<block && bytes<maximum) bytes<<=1;
    int claim=-1;uint32_t generation=0;
    if(d->ops.claim(d->ops.context,c,&claim,&generation)) return NDIS_SYSDMA_RESOURCE_CONFLICT;
    uint32_t physical=0;
    void *buffer=d->ops.buffer(d->ops.context,bytes,&physical);
    if(!buffer || (physical&(bytes-1u)) || physical>=0x1000000u || bytes>0x1000000u-physical) {
        if(buffer) d->ops.buffer_free(d->ops.context,buffer,bytes,physical,false);
        d->ops.release(d->ops.context,c,claim,generation,false);
        return NDIS_SYSDMA_RESOURCES;
    }
    struct ndis_sysdma_channel *k=&d->channel[slot];
    *k=(struct ndis_sysdma_channel){.handle=handle,.buffer=buffer,.physical=physical,.bytes=bytes,.claim=claim,
        .generation=generation,.channel=(uint8_t)c,.live=true,.wide=c>=4};
    /* DMA_MODE: request mode (demand 0, single 1) and auto-initialize. */
    k->mode=(uint8_t)((q->demand?0u:1u)<<6|(q->auto_initialize?0x10u:0u));
    const uint32_t flags=d->ops.exclude(d->ops.context);
    ndis_sysdma_mask(&d->ops,c,true);
    d->ops.restore(d->ops.context,flags);
    *index=slot;return NDIS_SYSDMA_SUCCESS;
}
uint32_t ndis_sysdma_register_master(struct ndis_sysdma *d,unsigned c,uint32_t handle,unsigned *index)
{
    if(!d || !index || !handle || !d->ops.out || !d->ops.claim || !d->ops.exclude || !d->ops.restore || c>7 || c==4)
        return NDIS_SYSDMA_RESOURCES;
    unsigned slot=NDIS_SYSDMA_CHANNELS;
    for(unsigned i=0;i<NDIS_SYSDMA_CHANNELS;i++) {
        if(d->channel[i].live && (d->channel[i].channel==c || d->channel[i].handle==handle)) return NDIS_SYSDMA_RESOURCE_CONFLICT;
        if(!d->channel[i].live && slot==NDIS_SYSDMA_CHANNELS) slot=i;
    }
    if(slot==NDIS_SYSDMA_CHANNELS) return NDIS_SYSDMA_RESOURCES;
    int claim=-1;uint32_t generation=0;
    if(d->ops.claim(d->ops.context,c,&claim,&generation)) return NDIS_SYSDMA_RESOURCE_CONFLICT;
    d->channel[slot]=(struct ndis_sysdma_channel){.handle=handle,.claim=claim,.generation=generation,
        .channel=(uint8_t)c,.mode=0xc0,.live=true,.wide=c>=4,.cascade=true};
    const uint32_t flags=d->ops.exclude(d->ops.context);
    ndis_sysdma_mask(&d->ops,c,true);
    d->ops.out(d->ops.context,mode_port(c),(uint8_t)(0xc0u|(c&3u)));
    ndis_sysdma_mask(&d->ops,c,false);
    d->ops.restore(d->ops.context,flags);
    *index=slot;return NDIS_SYSDMA_SUCCESS;
}
uint32_t ndis_sysdma_setup(struct ndis_sysdma *d,unsigned i,uint32_t mdl,uint32_t offset,uint32_t length,bool write)
{
    if(!d || i>=NDIS_SYSDMA_CHANNELS || !d->channel[i].live) return NDIS_SYSDMA_RESOURCES;
    struct ndis_sysdma_channel *k=&d->channel[i];
    if(k->cascade || k->busy || !length || length>k->bytes || (k->wide && (length&1u))) return NDIS_SYSDMA_RESOURCES;
    /* WRITE_TRANSFER (memory to device) 2, READ_TRANSFER 1, in bits 2-3. */
    const uint8_t mode=(uint8_t)(k->mode|(write?0x08u:0x04u));
    const uint32_t flags=d->ops.exclude(d->ops.context);
    ndis_sysdma_program(&d->ops,k->channel,mode,k->physical,length);
    d->ops.restore(d->ops.context,flags);
    k->busy=true;k->write=write;k->mdl=mdl;k->offset=offset;k->length=length;
    return NDIS_SYSDMA_SUCCESS;
}
uint32_t ndis_sysdma_complete(struct ndis_sysdma *d,unsigned i,uint32_t mdl,uint32_t offset,uint32_t length,bool write,
                              uint32_t *copy)
{
    if(copy) *copy=0;
    if(!d || i>=NDIS_SYSDMA_CHANNELS || !d->channel[i].live) return NDIS_SYSDMA_RESOURCES;
    struct ndis_sysdma_channel *k=&d->channel[i];
    if(k->cascade) return NDIS_SYSDMA_RESOURCES;
    const uint32_t flags=d->ops.exclude(d->ops.context);
    ndis_sysdma_mask(&d->ops,k->channel,true);
    d->ops.restore(d->ops.context,flags);
    const bool busy=k->busy,same=k->mdl==mdl && k->offset==offset && k->length==length && k->write==write;
    k->busy=false;
    if(!busy || !same) return NDIS_SYSDMA_RESOURCES;
    if(copy && !write) *copy=length;
    return NDIS_SYSDMA_SUCCESS;
}
uint32_t ndis_sysdma_counter(struct ndis_sysdma *d,unsigned i)
{
    if(!d || i>=NDIS_SYSDMA_CHANNELS || !d->channel[i].live || d->channel[i].cascade) return 0;
    const uint32_t flags=d->ops.exclude(d->ops.context);
    uint32_t count=ndis_sysdma_read_count(&d->ops,d->channel[i].channel);
    d->ops.restore(d->ops.context,flags);
    return count;
}
static void channel_release(struct ndis_sysdma *d,unsigned i,bool quarantine)
{
    struct ndis_sysdma_channel *k=&d->channel[i];
    const uint32_t flags=d->ops.exclude(d->ops.context);
    ndis_sysdma_mask(&d->ops,k->channel,true);
    d->ops.restore(d->ops.context,flags);
    if(k->buffer) d->ops.buffer_free(d->ops.context,k->buffer,k->bytes,k->physical,quarantine);
    d->ops.release(d->ops.context,k->channel,k->claim,k->generation,quarantine);
    *k=(struct ndis_sysdma_channel){.claim=-1};
}
void ndis_sysdma_deregister(struct ndis_sysdma *d,unsigned i)
{ if(d && i<NDIS_SYSDMA_CHANNELS && d->channel[i].live) channel_release(d,i,false); }
unsigned ndis_sysdma_fence(struct ndis_sysdma *d)
{
    unsigned n=0;
    if(!d || !d->ops.out) return 0;
    const uint32_t flags=d->ops.exclude(d->ops.context);
    for(unsigned i=0;i<NDIS_SYSDMA_CHANNELS;i++) if(d->channel[i].live) { ndis_sysdma_mask(&d->ops,d->channel[i].channel,true);d->channel[i].busy=false;n++; }
    d->ops.restore(d->ops.context,flags);
    return n;
}
void ndis_sysdma_stop(struct ndis_sysdma *d,bool quarantine)
{
    if(!d || !d->ops.out) return;
    for(unsigned i=0;i<NDIS_SYSDMA_CHANNELS;i++) if(d->channel[i].live) channel_release(d,i,quarantine);
}
