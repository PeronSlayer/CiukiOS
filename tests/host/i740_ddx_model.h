/* i740 register/pixel model; hardware evidence remains separate. MIT. */
#ifndef I740_DDX_MODEL_H
#define I740_DDX_MODEL_H
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "../../third_party/xf86-video-i740-1.3.6/ciuki/i740_port.h"
#define I740_FB 0xe0000000u
#define I740_REG 0xf0000000u
#define I740_RAM (4u*1024u*1024u)
struct i740_model {
    uint8_t *reg, *frame, *vga;
    uint8_t cr[256],seq[256],gr[256],attr[32],dac[768],xr[256],mr[256];
    uint8_t cursor_dac[768];
    uint8_t ci,si,gi,ai,xi,mi,misc,dacmask;
    unsigned dacread,dacwrite;
    bool attr_data, frozen, hang, dead, no_retrace;
    unsigned st01_reads;
    unsigned width,height,bpp,pitch,ram;
    unsigned reads,writes,launches,allocs,maps,map_calls,alloc_calls,fifo_count;
    int fail_map,fail_alloc,fail_write;
    bool drop_cursor_restore;
    uint32_t fifo[12];
    /* fx-i740 round 3: a batch-buffer start in the low-priority FIFO
     * (0x80020000|(q-1), bus address; docs/design/i740-3d-commands.md
     * "Transport") is handed to the fixture's batch engine. */
    void (*batch)(void *ctx, uint32_t head, uint32_t bus);
    void *batch_ctx;
    uint32_t batch_head;
    bool batch_pending;
    unsigned batches;
    uint64_t time;
    bool ddc_present,ddc_stuck,ddc_clock,ddc_data,slave_data,ddc_read,ddc_active,ddc_selected,ddc_segment;
    unsigned ddc_phase,ddc_bits,ddc_byte,ddc_stage,edid_offset,edid_segment,edid_reads;
    uint8_t edid[1024];
};
/* Independent EEPROM slave: RX address/subaddress, ACK, TX data, ACK/NACK.
 * The DDX and pinned X server master still perform every register edge. */
static void model_ddc_lines(struct i740_model *c,bool clock,bool data)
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
static uint8_t model_vga_in(struct i740_model *c,uint16_t p)
{
    switch(p) {
    case 0x3cc:return c->misc;
    case 0x3c4:return c->si;case 0x3c5:return c->seq[c->si];
    case 0x3ce:return c->gi;case 0x3cf:return c->gr[c->gi];
    case 0x3d4:case 0x3b4:return c->ci;
    case 0x3d5:case 0x3b5:return c->cr[c->ci];
    case 0x3d6:return c->xi;
    case 0x3d7:
        if(c->xi==0x63)return (uint8_t)((c->ddc_stuck?0:c->ddc_clock?2:0)|((!c->ddc_present || (c->ddc_data && c->slave_data))?1:0));
        if(c->xi==0x20 && c->hang)return 1;
        return c->xr[c->xi];
    case 0x3d2:return c->mi;
    case 0x3d3:return c->mr[c->mi];
    case 0x3c0:return c->ai;case 0x3c1:return c->attr[c->ai&31];
    case 0x3da:case 0x3ba:
        c->attr_data=false;
        return c->no_retrace?0:(uint8_t)((c->st01_reads++&1u)?8:0);
    case 0x3c6:return c->dacmask;
    case 0x3c7:return 0;
    case 0x3c8:return (uint8_t)(c->dacwrite/3);
    case 0x3c9:return (c->xr[0x80]&1?c->cursor_dac:c->dac)[c->dacread++%768];
    default:return 0;
    }
}
static void model_vga_out(struct i740_model *c,uint16_t p,uint8_t v)
{
    switch(p) {
    case 0x3c2:c->misc=v;break;
    case 0x3c4:c->si=v;break;case 0x3c5:c->seq[c->si]=v;break;
    case 0x3ce:c->gi=v;break;case 0x3cf:c->gr[c->gi]=v;break;
    case 0x3d4:case 0x3b4:c->ci=v;break;
    case 0x3d5:case 0x3b5:c->cr[c->ci]=v;break;
    case 0x3d6:c->xi=v;break;
    case 0x3d7:
        if(c->drop_cursor_restore && c->xi==0xa4)break;
        c->xr[c->xi]=v;if(c->xi==0x1c)model_ddc_lines(c,!(v&0x40),!(v&8));break;
    case 0x3d2:c->mi=v;break;
    case 0x3d3:c->mr[c->mi]=v;break;
    case 0x3c0:
        if(c->attr_data)c->attr[c->ai&31]=v;else c->ai=v;
        c->attr_data=!c->attr_data;break;
    case 0x3c6:c->dacmask=v;break;
    case 0x3c7:c->dacread=(unsigned)v*3;break;
    case 0x3c8:c->dacwrite=(unsigned)v*3;break;
    case 0x3c9:(c->xr[0x80]&1?c->cursor_dac:c->dac)[c->dacwrite++%768]=v;break;
    default:break;
    }
}
static uint32_t model_pixel(struct i740_model *c, unsigned x, unsigned y)
{ uint32_t v=0;memcpy(&v,c->frame+y*c->pitch+x*(c->bpp/8),c->bpp/8);return v; }
static void model_execute(struct i740_model *c)
{
    uint32_t *p=c->fifo;
    c->launches++;
    if(c->hang)return;
    assert(p[0]==0x6000000a && p[1]==(c->pitch<<16|c->pitch));
    unsigned bytes=c->bpp/8,w=p[11]&65535,h=p[11]>>16;
    bool solid=(p[5]&0x80000)!=0,pattern=(p[5]&0x40000)!=0 && !solid;
    int xstep=(p[5]&0x100)?-1:1,ystep=(p[5]&0x200)?-(int)c->pitch:(int)c->pitch;
    assert(w && w<=c->pitch && h && h<=c->height);
    assert((p[5]&255)==(solid||pattern?0xf0:0xcc));
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++) {
        int dst=(int)p[8]+(int)y*ystep+(int)x*xstep;
        assert(dst>=0 && (unsigned)dst<I740_RAM);
        if(solid || pattern) {
            uint32_t color=p[2];
            if(pattern) {
                unsigned row=(unsigned)dst/c->pitch,col=((unsigned)dst%c->pitch)/bytes;
                assert(p[6]+8<=I740_RAM);
                color=(c->frame[p[6]+(row&7)]&(0x80u>>(col&7)))?p[3]:p[2];
            }
            c->frame[dst]=(uint8_t)(color>>((x%bytes)*8));
        } else {
            int src=(int)p[7]+(int)y*ystep+(int)x*xstep;
            assert(src>=0 && (unsigned)src<I740_RAM);
            c->frame[dst]=c->frame[src];
        }
    }
}
static int model_read(void *ctx,uint64_t physical,unsigned width,uint32_t *out)
{
    struct i740_model *c=ctx;
    assert(physical>=I740_REG && physical-I740_REG<=0x80000-width/8);
    unsigned at=(unsigned)(physical-I740_REG);c->reads++;
    if(c->dead)return -5;
    if(width==8 && at>=0x3b0 && at<0x3e0){*out=model_vga_in(c,(uint16_t)at);return 0;}
    if(c->hang && (at==0x3040 || at==0x3041)){*out=15;return 0;}
    if(at==0x3040){*out=c->fifo_count;return 0;}
    if(c->hang && at==0x40010){*out=0x80000000u;return 0;}
    *out=0;memcpy(out,c->reg+at,width/8);return 0;
}
static int model_write(void *ctx,uint64_t physical,unsigned width,uint32_t v)
{
    struct i740_model *c=ctx;
    assert(physical>=I740_REG && physical-I740_REG<=0x80000-width/8);
    unsigned at=(unsigned)(physical-I740_REG);c->writes++;
    if(c->dead)return -5;
    if(c->fail_write==0){c->fail_write=-1;return -5;}
    if(c->fail_write>0)c->fail_write--;
    if(width==8 && at>=0x3b0 && at<0x3e0){model_vga_out(c,(uint16_t)at,(uint8_t)v);return 0;}
    memcpy(c->reg+at,&v,width/8);
    if(at==0x1000 && width==32 && c->batch_pending) {
        c->batch_pending=false;c->batches++;
        if(!c->hang && c->batch)c->batch(c->batch_ctx,c->batch_head,v);
        return 0;
    }
    if(at==0x1000 && width==32 && !c->fifo_count && (v>>16)==0x8002u && c->batch) {
        c->batch_pending=true;c->batch_head=v;return 0;
    }
    if(at==0x1000 && width==32) {
        assert(c->fifo_count<12);c->fifo[c->fifo_count++]=v;
        if(c->fifo_count==12){model_execute(c);c->fifo_count=0;}
    }
    return 0;
}
static uint32_t model_reg_read(void *ctx,uint32_t at,unsigned width)
{uint32_t value=0;assert(!model_read(ctx,(uint64_t)I740_REG+at,width,&value));return value;}
static void model_reg_write(void *ctx,uint32_t at,unsigned width,uint32_t v)
{assert(!model_write(ctx,(uint64_t)I740_REG+at,width,v));}
static uint8_t model_in(void *ctx,uint16_t p){return model_vga_in(ctx,p);}
static void model_out(void *ctx,uint16_t p,uint8_t v){model_vga_out(ctx,p,v);}
static int model_map(void *ctx,enum xddx_map_kind kind,uint64_t physical,uint32_t bytes,void **out)
{
    struct i740_model *c=ctx;*out=NULL;
    if(c->fail_map>=0 && (int)c->map_calls++==c->fail_map)return -12;
    if(kind==XDDX_MAP_VGA && physical==0xa0000 && bytes==0x10000)*out=c->vga;
    else if(kind==XDDX_MAP_FRAMEBUFFER && physical==I740_FB && bytes==I740_RAM)*out=c->frame;
    else if(kind==XDDX_MAP_REGISTERS && physical==I740_REG && bytes==0x80000)*out=c->reg;
    else return -22;
    c->maps++;return 0;
}
static void model_unmap(void *ctx,enum xddx_map_kind kind,void *p,uint32_t bytes)
{struct i740_model *c=ctx;assert(c->maps);c->maps--;}
static uint64_t model_now(void *ctx)
{struct i740_model *c=ctx;if(!c->frozen)c->time+=1000;return c->time;}
static void model_delay(void *ctx,unsigned us)
{struct i740_model *c=ctx;if(!c->frozen)c->time+=us;}
static void *model_alloc(void *ctx,size_t bytes)
{
    struct i740_model *c=ctx;
    if(c->fail_alloc>=0 && (int)c->alloc_calls++==c->fail_alloc)return NULL;
    void *p=calloc(1,bytes);if(p)c->allocs++;return p;
}
static void model_free(void *ctx,void *p,size_t bytes)
{struct i740_model *c=ctx;assert(p && bytes && c->allocs);c->allocs--;free(p);}
static void model_log(void *ctx,const char *format,va_list args)
{if(getenv("I740_VERBOSE"))vfprintf(stderr,format,args);}
static struct xddx_services model_services(struct i740_model *c)
{
    return (struct xddx_services){.ctx=c,.map=model_map,.unmap=model_unmap,
        .reg_read=model_reg_read,.reg_write=model_reg_write,.port_in=model_in,.port_out=model_out,
        .now_us=model_now,.delay_us=model_delay,.alloc=model_alloc,.free=model_free,
        .physical_read=model_read,.physical_write=model_write,.log=model_log};
}
static struct xddx_pci model_pci(uint16_t vendor,uint16_t device)
{
    return (struct xddx_pci){.vendor=vendor,.device=device,.revision=1,.primary=true,
        .bar0=I740_FB,.bar={I740_FB,I740_REG},.bar_bytes={0x1000000,0x80000}};
}
static void model_init(struct i740_model *c,unsigned bpp)
{
    memset(c,0,sizeof(*c));c->fail_map=c->fail_alloc=c->fail_write=-1;
    c->reg=calloc(1,0x80000);c->frame=calloc(1,I740_RAM);c->vga=calloc(1,0x10000);
    assert(c->reg && c->frame && c->vga);
    c->width=640;c->height=480;c->bpp=bpp;c->pitch=640*(bpp/8);c->ram=I740_RAM;
    c->ddc_clock=c->ddc_data=c->slave_data=true;
    c->misc=1;c->dacmask=255;c->seq[0]=3;c->attr[0x10]=1;
    c->xr[0x55]=4;c->xr[0x56]=4;c->cr[0x11]=0x80;
    for(unsigned i=0;i<768;i++)c->dac[i]=(uint8_t)(i*13);
    for(unsigned i=0;i<768;i++)c->cursor_dac[i]=(uint8_t)(i*19+7);
}
static void model_fini(struct i740_model *c)
{assert(!c->allocs && !c->maps);free(c->reg);free(c->frame);free(c->vga);}
#endif
