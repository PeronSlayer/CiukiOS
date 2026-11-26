/* Register and pixel model, not silicon evidence. SPDX-License-Identifier: MIT */
#ifndef RIVA_DDX_MODEL_H
#define RIVA_DDX_MODEL_H
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "../../third_party/xf86-video-nv-2.1.17/ciuki/riva_port.h"
#define RIVA_BAR0 0xe1000000u
#define RIVA_BAR1 0xe0000000u
#define RIVA_RAM (4u*1024u*1024u)
struct riva_model {
    uint8_t *reg, *frame, *vga;
    uint8_t cr[256],seq[256],gr[256],attr[32],dac[768];
    uint8_t ci,si,gi,ai,misc,dacmask;
    unsigned dacread,dacwrite;
    bool attr_data, frozen, hang, dead;
    unsigned width,height,bpp,pitch,ram,fifo_free,expand_row,expand_word;
    unsigned reads,writes,launches,allocs,maps,map_calls,alloc_calls;
    int fail_map,fail_alloc,fail_write;
    uint32_t fail_write_at; /* one-shot fault at an exact upstream register */
    uint64_t time,digest;
    bool ddc_present,ddc_stuck,ddc_clock,ddc_data,slave_data,ddc_read,ddc_active,ddc_selected,ddc_segment;
    unsigned ddc_phase,ddc_bits,ddc_byte,ddc_stage,edid_offset,edid_segment,edid_reads;
    uint8_t edid[1024];
};
/* Independent EEPROM slave: RX address/subaddress, ACK, TX data, ACK/NACK.
 * The DDX and pinned X server master still perform every register edge. */
static void model_ddc_lines(struct riva_model *c,bool clock,bool data)
{
    bool oldclock=c->ddc_clock,olddata=c->ddc_data;
    c->ddc_clock=clock;c->ddc_data=data;
    if(!c->ddc_present)return;
    if(oldclock && clock && olddata!=data) {
        c->ddc_active=!data;c->ddc_phase=0;c->ddc_bits=c->ddc_byte=c->ddc_stage=0;
        c->slave_data=true;return;
    }
    if(!c->ddc_active)return;
    if(!oldclock && clock) {
        if(c->ddc_phase==0) {
            if(c->ddc_bits<8) {
                c->ddc_byte=c->ddc_byte*2+(data?1:0);
                if(++c->ddc_bits==8) {
                    if(!c->ddc_stage) {
                        c->ddc_selected=(c->ddc_byte&254)==0xa0 || (c->ddc_byte&254)==0x60;
                        c->ddc_segment=(c->ddc_byte&254)==0x60;
                        c->ddc_read=(c->ddc_byte&1)!=0;
                    } else if(c->ddc_selected) {
                        if(c->ddc_segment)c->edid_segment=c->ddc_byte;
                        else c->edid_offset=c->ddc_byte;
                    }
                }
            } else c->ddc_bits=9;
        } else {
            if(c->ddc_bits<8)c->ddc_bits++;
            else {c->ddc_bits=9;c->ddc_selected=!data;}
        }
    }
    if(oldclock && !clock) {
        if(c->ddc_phase==0) {
            if(c->ddc_bits==8)c->slave_data=!c->ddc_selected;
            else if(c->ddc_bits==9) {
                c->ddc_stage++;c->ddc_bits=c->ddc_byte=0;c->slave_data=true;
                if(c->ddc_read && c->ddc_selected)c->ddc_phase=1;
            }
        } else if(c->ddc_bits==9) {
            c->edid_offset=(c->edid_offset+1)&255;c->edid_reads++;c->ddc_bits=0;
            if(!c->ddc_selected){c->ddc_active=false;c->slave_data=true;return;}
        }
        if(c->ddc_phase==1) {
            unsigned offset=(c->edid_segment*256+c->edid_offset)%sizeof(c->edid);
            c->slave_data=c->ddc_bits<8 ? ((c->edid[offset]>>(7-c->ddc_bits))&1)!=0:true;
        }
    }
}
static uint8_t model_vga_in(struct riva_model *c,uint16_t p)
{
    switch(p) {
    case 0x3cc:return c->misc;
    case 0x3c4:return c->si;case 0x3c5:return c->seq[c->si];
    case 0x3ce:return c->gi;case 0x3cf:return c->gr[c->gi];
    case 0x3d4:case 0x3b4:return c->ci;
    case 0x3d5:case 0x3b5:return c->ci==0x3e ?
        (uint8_t)((c->ddc_stuck?0:c->ddc_clock?4:0)|((!c->ddc_present || (c->ddc_data && c->slave_data))?8:0)) : c->cr[c->ci];
    case 0x3c0:return c->ai;case 0x3c1:return c->attr[c->ai&31];
    case 0x3da:case 0x3ba:c->attr_data=false;return 0;
    case 0x3c6:return c->dacmask;
    case 0x3c7:return 0;
    case 0x3c8:return (uint8_t)(c->dacwrite/3);
    case 0x3c9:return c->dac[c->dacread++%768];
    default:return 0;
    }
}
static void model_vga_out(struct riva_model *c,uint16_t p,uint8_t v)
{
    switch(p) {
    case 0x3c2:c->misc=v;break;
    case 0x3c4:c->si=v;break;case 0x3c5:c->seq[c->si]=v;break;
    case 0x3ce:c->gi=v;break;case 0x3cf:c->gr[c->gi]=v;break;
    case 0x3d4:case 0x3b4:c->ci=v;break;
    case 0x3d5:case 0x3b5:c->cr[c->ci]=v;if(c->ci==0x3f)model_ddc_lines(c,(v&0x20)!=0,(v&0x10)!=0);break;
    case 0x3c0:
        if(c->attr_data)c->attr[c->ai&31]=v;else c->ai=v;
        c->attr_data=!c->attr_data;break;
    case 0x3c6:c->dacmask=v;break;
    case 0x3c7:c->dacread=(unsigned)v*3;break;
    case 0x3c8:c->dacwrite=(unsigned)v*3;break;
    case 0x3c9:c->dac[c->dacwrite++%768]=v;break;
    default:break;
    }
}
static uint32_t word(const uint8_t *p)
{ uint32_t v;memcpy(&v,p,4);return v; }
static void putword(uint8_t *p,uint32_t v) { memcpy(p,&v,4); }
static bool normalize(uint64_t physical,uint32_t bytes,uint32_t *off)
{
    if(physical>=RIVA_BAR0 && bytes<=0x1000000 && physical-RIVA_BAR0<=0x1000000-bytes)
        *off=(uint32_t)(physical-RIVA_BAR0);
    else if(physical>=RIVA_BAR1+0xc00000u && bytes<=0x8000 && physical-(RIVA_BAR1+0xc00000u)<=0x8000-bytes)
        *off=(uint32_t)(physical-RIVA_BAR1);
    else return false;
    return true;
}
static int model_map(void *ctx,enum xddx_map_kind kind,uint64_t physical,uint32_t bytes,void **out)
{
    struct riva_model *c=ctx;*out=0;
    if(c->fail_map>=0 && (int)c->map_calls++==c->fail_map)return -12;
    if(kind==XDDX_MAP_VGA && physical==0xa0000 && bytes==0x10000)*out=c->vga;
    else if(kind==XDDX_MAP_FRAMEBUFFER && physical==RIVA_BAR1 && bytes==c->ram)*out=c->frame;
    else {uint32_t off;if(!normalize(physical,bytes,&off))return -22;*out=c->reg+off;}
    c->maps++;return 0;
}
static void model_unmap(void *ctx,enum xddx_map_kind kind,void *p,uint32_t bytes)
{ struct riva_model *c=ctx;(void)kind;(void)p;(void)bytes;assert(c->maps);c->maps--; }
static uint32_t model_pixel(struct riva_model *c,unsigned x,unsigned y)
{ uint32_t v=0;memcpy(&v,c->frame+y*c->pitch+x*(c->bpp/8),c->bpp/8);return v; }
static void model_store(struct riva_model *c,unsigned x,unsigned y,uint32_t v)
{ memcpy(c->frame+y*c->pitch+x*(c->bpp/8),&v,c->bpp/8); }
static void model_launch(struct riva_model *c,uint32_t at,uint32_t v)
{
    c->launches++;
    if(c->hang)return;
    if(at==0x80a404) {
        uint32_t xy=word(c->reg+0x80a400),rop=word(c->reg+0x800300);
        unsigned x=xy>>16,y=xy&65535,w=v>>16,h=v&65535;
        assert(x+w<=c->width && y+h<=c->height);
        for(unsigned yy=y;yy<y+h;yy++)for(unsigned xx=x;xx<x+w;xx++) {
            uint32_t color=word(c->reg+0x80a3fc);
            if(rop==0xf0) {
                unsigned bit=(yy&3)*8+(xx&7);
                uint32_t pat=word(c->reg+0x804318+(yy%8/4)*4);
                color=word(c->reg+(((pat>>bit)&1)?0x804314:0x804310));
                if(c->bpp==16)color&=0x7fffu; /* RGB555 pattern alpha is not scanout data. */
                else if(c->bpp==32)color&=0xffffffu;
            } else assert(rop==0xcc);
            model_store(c,xx,yy,color);
        }
    } else {
        uint32_t src=word(c->reg+0x808300),dst=word(c->reg+0x808304);
        unsigned sx=src&65535,sy=src>>16,dx=dst&65535,dy=dst>>16,w=v&65535,h=v>>16;
        assert(sx+w<=c->width && dx+w<=c->width && sy+h<=c->height && dy+h<=c->height);
        uint32_t *tmp=malloc((size_t)w*h*4);assert(tmp);
        for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)tmp[y*w+x]=model_pixel(c,sx+x,sy+y);
        for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)model_store(c,dx+x,dy+y,tmp[y*w+x]);
        free(tmp);
    }
}
static uint16_t model_port(uint32_t off)
{
    if((off>=0xc0000 && off<0xc1000) || (off>=0x601000 && off<0x604000) ||
       (off>=0x681000 && off<0x684000))return (uint16_t)(off&0xfff);
    return 0;
}
static int model_read(void *ctx,uint64_t physical,unsigned width,uint32_t *out)
{
    struct riva_model *c=ctx;uint32_t off;
    assert(normalize(physical,width/8,&off));c->reads++;
    if(c->dead)return -5;
    if(width==16 && off>=0x800000 && (off&0x1fff)==0x10){*out=c->hang?0:c->fifo_free;return 0;}
    if(width==32 && off==0x4006b0){*out=c->hang?1:0;return 0;}
    uint16_t port=model_port(off);
    if(width==8 && port){*out=model_vga_in(c,port);return 0;}
    *out=0;memcpy(out,c->reg+off,width/8);return 0;
}
static int model_write(void *ctx,uint64_t physical,unsigned width,uint32_t v)
{
    struct riva_model *c=ctx;uint32_t off;
    assert(normalize(physical,width/8,&off));c->writes++;
    c->digest^=((uint64_t)off<<32)^v^width;c->digest*=1099511628211ull;
    if(c->dead)return -5;
    if(c->fail_write_at && c->fail_write_at==off){c->fail_write_at=0;return -5;}
    if(c->fail_write==0){c->fail_write=-1;return -5;}
    if(c->fail_write>0)c->fail_write--;
    uint16_t port=model_port(off);
    if(width==8 && port){model_vga_out(c,port,(uint8_t)v);return 0;}
    memcpy(c->reg+off,&v,width/8);
    if(width==32 && off==0x80b3fc)c->expand_row=c->expand_word=0;
    if(width==32 && off>=0x80b400 && off<0x80b800) {
        uint32_t point=word(c->reg+0x80b3fc),clip=word(c->reg+0x80b3e8),dims=word(c->reg+0x80b3f4);
        unsigned x=point&65535,y=point>>16,bits=dims&65535;
        uint32_t fg=word(c->reg+0x80b3f0),bg=word(c->reg+0x80b3ec);
        if(c->bpp==16){fg&=0x7fff;bg&=0x7fff;}else if(c->bpp==32){fg&=0xffffff;bg&=0xffffff;}
        for(unsigned b=0;b<32;b++)if(x+c->expand_word*32+b<(clip&65535))
            model_store(c,x+c->expand_word*32+b,y+c->expand_row,(v>>b)&1?fg:bg);
        if(++c->expand_word*32>=bits){c->expand_word=0;c->expand_row++;}
    }
    if(width==32 && (off==0x80a404 || off==0x808308))model_launch(c,off,v);
    return 0;
}
static uint32_t model_reg_read(void *ctx,uint32_t at,unsigned width)
{ uint32_t value=0;model_read(ctx,(uint64_t)RIVA_BAR0+at,width,&value);return value; }
static void model_reg_write(void *ctx,uint32_t at,unsigned width,uint32_t v)
{ (void)model_write(ctx,(uint64_t)RIVA_BAR0+at,width,v); }
static uint8_t model_in(void *ctx,uint16_t p) { return model_vga_in(ctx,p); }
static void model_out(void *ctx,uint16_t p,uint8_t v) { model_vga_out(ctx,p,v); }
static uint64_t model_now(void *ctx)
{ struct riva_model *c=ctx;if(!c->frozen)c->time+=1000;return c->time; }
static void model_delay(void *ctx,unsigned us)
{ struct riva_model *c=ctx;if(!c->frozen)c->time+=us; }
static void *model_alloc(void *ctx,size_t bytes)
{
    struct riva_model *c=ctx;
    if(c->fail_alloc>=0 && (int)c->alloc_calls++==c->fail_alloc)return 0;
    void *p=calloc(1,bytes);if(p)c->allocs++;return p;
}
static void model_free(void *ctx,void *p,size_t bytes)
{struct riva_model *c=ctx;(void)bytes;assert(p && c->allocs);c->allocs--;free(p);}
static struct xddx_services model_services(struct riva_model *c)
{
    return (struct xddx_services){.ctx=c,.map=model_map,.unmap=model_unmap,.reg_read=model_reg_read,
        .reg_write=model_reg_write,.port_in=model_in,.port_out=model_out,.now_us=model_now,.delay_us=model_delay,
        .alloc=model_alloc,.free=model_free,.physical_read=model_read,.physical_write=model_write};
}
static struct xddx_pci model_pci(void)
{
    return (struct xddx_pci){.vendor=0x12d2,.device=0x18,.revision=0x20,.bar0=RIVA_BAR0,.primary=true,
        .bar={RIVA_BAR0,RIVA_BAR1},.bar_bytes={0x1000000,0x1000000}};
}
static void model_init(struct riva_model *c,unsigned depth)
{
    memset(c,0,sizeof(*c));c->fail_map=c->fail_alloc=c->fail_write=-1;
    c->ram=RIVA_RAM;c->fifo_free=0xfffc;c->reg=calloc(1,0x1000000);c->frame=calloc(1,0x800000);c->vga=calloc(1,0x10000);
    assert(c->reg && c->frame && c->vga);
    c->width=640;c->height=480;c->bpp=depth==24?32:depth==15?16:8;c->pitch=c->width*(c->bpp/8);
    c->ddc_clock=c->ddc_data=c->slave_data=true;
    c->misc=1;c->dacmask=0xff;c->seq[0]=3;c->seq[6]=0x99;c->attr[0x10]=1;c->cr[0x31]=0x78;
    c->cr[0x11]=0x80;
    c->cr[0x12]=0xdf;c->cr[0x07]=2;c->cr[0x13]=(uint8_t)(c->pitch/8);
    for(unsigned i=0;i<768;i++)c->dac[i]=(uint8_t)(i*13);
    putword(c->reg+0x100000,2);putword(c->reg+0x100200,0x1000u|(c->bpp==32?3:c->bpp/8)<<8|20u);
    putword(c->reg+0x200,0x1100);putword(c->reg+0x101000,0x40);putword(c->reg+0x680504,0x640d);
    putword(c->reg+0x680508,0x500d);putword(c->reg+0x400650,c->pitch);
    c->digest=1469598103934665603ull;
}
static void model_fini(struct riva_model *c)
{assert(!c->allocs && !c->maps);free(c->reg);free(c->frame);free(c->vga);}
#endif
