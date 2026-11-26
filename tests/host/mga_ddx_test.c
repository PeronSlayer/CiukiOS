/* Actual MGA DDX entry points against a fake MMIO/VGA/DAC board; MIT. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "../../third_party/xf86-video-mga-2.0.1/ciuki/mga_port.h"
#define RAM (16u*1024*1024)
struct chip {
    uint8_t mmio[0x4000],vga[0x10000],dac[256],seq[256],crtc[256],attr[256],gfx[256],palette[768];
    uint8_t si,ci,ai,gi,di,misc,pi,pc; bool attr_data;
    uint8_t *fb;
    uint64_t time;
    unsigned live,maps,unmaps,writes,launches;
    uint32_t bpp,fifo_depth;
    uint32_t config[64];
    bool wedge,full,refuse_map,refuse_config,frozen;
    bool dma_running; /* fx-xddxinteg round 3: a Mesa client's primary DMA still executing */
    bool monitor,i2c_clock,i2c_data,expect_address,selected,reading,ack_clock,master_ack;
    unsigned phase,bit,word,edid_offset,edid_reads;
    uint8_t edid[128];
};
static struct chip chip;
static uint8_t vin(struct chip *c,unsigned p)
{
    switch(p) {
    case 0x3cc:return c->misc;
    case 0x3c4:return c->si;case 0x3c5:return c->seq[c->si];
    case 0x3d4:case 0x3b4:return c->ci;case 0x3d5:case 0x3b5:return c->crtc[c->ci];
    case 0x3ce:return c->gi;case 0x3cf:return c->gfx[c->gi];
    case 0x3c0:return c->ai;case 0x3c1:return c->attr[c->ai&31];
    case 0x3da:case 0x3ba:c->attr_data=false;return 8;
    case 0x3c6:return 255;case 0x3c9:{uint8_t v=c->palette[(unsigned)c->pi*3+c->pc];if(++c->pc==3){c->pc=0;c->pi++;}return v;}
    default:return 0;
    }
}
static void vout(struct chip *c,unsigned p,uint8_t v)
{
    switch(p) {
    case 0x3c2:c->misc=v;break;
    case 0x3c4:c->si=v;break;case 0x3c5:c->seq[c->si]=v;break;
    case 0x3d4:case 0x3b4:c->ci=v;break;case 0x3d5:case 0x3b5:c->crtc[c->ci]=v;break;
    case 0x3ce:c->gi=v;break;case 0x3cf:c->gfx[c->gi]=v;break;
    case 0x3c0:if(c->attr_data)c->attr[c->ai&31]=v;else c->ai=v;c->attr_data=!c->attr_data;break;
    case 0x3c7:case 0x3c8:c->pi=v;c->pc=0;break;
    case 0x3c9:c->palette[(unsigned)c->pi*3+c->pc]=v;if(++c->pc==3){c->pc=0;c->pi++;}break;
    default:break;
    }
}
static uint32_t reg32(struct chip *c,unsigned o){uint32_t v;memcpy(&v,c->mmio+o,4);return v;}
static void execute(struct chip *c,uint32_t v)
{
    unsigned pitch=reg32(c,0x1c8c),cpp=c->bpp/8;
    unsigned ctrl=reg32(c,0x1c00),op=ctrl&15,sgn=reg32(c,0x1c58);
    unsigned bounds=reg32(c,0x1c84),x0=bounds&65535,x1=bounds>>16;
    int y=(int)(v>>16),h=(int)(v&65535);
    if(op==4 && (ctrl&0x800)) {
        uint32_t fg=reg32(c,0x1c24);
        for(int row=0;row<h;row++)for(unsigned x=x0;x<x1;x++){
            assert((uint64_t)(y+row)*pitch*cpp+x*cpp+cpp<RAM);
            memcpy(c->fb+((size_t)(y+row)*pitch+x)*cpp,&fg,cpp);
        }
    } else if(op==8) {
        int xd=(sgn&1)?-1:1,yd=(sgn&4)?-1:1;
        int64_t source=reg32(c,0x1c6c);
        int32_t rowpitch=(int32_t)reg32(c,0x1c74);
        for(int row=0;row<h;row++,y+=yd,source+=rowpitch)
            for(unsigned x=0;x<=x1-x0;x++){
                size_t from=(size_t)(source+xd*(int)x)*cpp;
                size_t to=((size_t)y*pitch+(xd<0?x1-x:x0+x))*cpp;
                assert(from+cpp<RAM && to+cpp<RAM);memmove(c->fb+to,c->fb+from,cpp);
            }
    }
}
/* An EDID EEPROM on G-series DDC P1. Open-drain outputs are driven low
 * by GEN_IO_CTL, released high by pull-ups. This observes the driver's own
 * GPIO sequence; no EDID reader or I2C routine is replaced. */
static void gpio_change(struct chip *c,uint8_t control)
{
    bool clock=!(control&8),data=!(control&2);
    bool old_clock=c->i2c_clock,old_data=c->i2c_data;
    c->i2c_clock=clock;c->i2c_data=data;
    if(clock && old_clock && data!=old_data){
        c->phase=data?4:0;c->bit=c->word=0;c->expect_address=true;c->selected=false;return;
    }
    if(!old_clock && clock){
        if(c->phase==0){
            c->word=(c->word<<1)|data;
            if(++c->bit==8){
                if(c->expect_address){c->selected=(c->word&0xfe)==0xa0;c->reading=(c->word&1)!=0;c->expect_address=false;}
                else if(c->selected)c->edid_offset=c->word&127;
                c->phase=1;c->ack_clock=false;
            }
        }else if(c->phase==1)c->ack_clock=true;
        else if(c->phase==3)c->master_ack=!data;
    }
    if(old_clock && !clock){
        if(c->phase==1 && c->ack_clock){c->phase=c->selected?(c->reading?2u:0u):4u;c->bit=c->word=0;}
        else if(c->phase==2 && ++c->bit==8){c->phase=3;c->edid_reads++;}
        else if(c->phase==3){
            /* The first fall after bit 8 only enters phase 3 above; this
             * branch is the fall of the master's following ACK bit. */
            c->phase=c->master_ack?2u:4u;c->bit=0;c->edid_offset=(c->edid_offset+1)&127;
        }
    }
}
static uint8_t gpio_read(struct chip *c)
{
    uint8_t v=(uint8_t)~c->dac[0x2a];
    if(c->monitor && c->selected){
        bool low=c->phase==1 || (c->phase==2 && !(c->edid[c->edid_offset]&(128u>>c->bit)));
        if(low)v&=(uint8_t)~2u;
    }
    return v;
}
static uint32_t readreg(void *ctx,uint32_t o,unsigned bits)
{
    struct chip *c=ctx;assert(o+bits/8<=sizeof(c->mmio));
    if(o==0x1e20)return (uint32_t)(c->time++%525);
    if(o==0x1e10)return c->full?0:(bits==8?c->fifo_depth:(c->fifo_depth|0x200));
    if(o==0x1e16)return c->wedge || c->dma_running?1:0;
    /* STATUS: DWGENGSTS (bit 16) busy and ENDPRDMASTS (bit 17) clear while
     * the primary DMA runs (G400 spec 4.1.9.2); never in vertical retrace. */
    if(o==0x1e14)return c->dma_running?0x10000:0x20000;
    if(o==0x3c00)return c->di;
    if(o==0x3c0a)return c->di==0x4f || c->di==0x8f ? 0x40 : c->di==0x2b ? gpio_read(c) : c->dac[c->di];
    if(o>=0x1fb0 && o<=0x1fdf && bits==8)return vin(c,o-0x1c00);
    uint32_t v=0;memcpy(&v,c->mmio+o,bits/8);return v;
}
static void writereg(void *ctx,uint32_t o,unsigned bits,uint32_t v)
{
    struct chip *c=ctx;assert(o+bits/8<=sizeof(c->mmio));c->writes++;
    if(o==0x3c00)c->di=(uint8_t)v;
    else if(o==0x3c0a){if(c->monitor && c->di==0x2a)gpio_change(c,(uint8_t)v);c->dac[c->di]=(uint8_t)v;}
    else if(o>=0x1fb0 && o<=0x1fdf && bits==8)vout(c,o-0x1c00,(uint8_t)v);
    memcpy(c->mmio+o,&v,bits/8);
    if(o==0x1d88){c->launches++;execute(c,v);}
}
static int map(void *ctx,enum xddx_map_kind kind,uint64_t phys,uint32_t bytes,void **out)
{
    struct chip *c=ctx;if(c->refuse_map)return -12;
    if(kind==XDDX_MAP_REGISTERS){assert(phys==0xf0000000 && bytes==0x4000);*out=c->mmio;}
    else if(kind==XDDX_MAP_FRAMEBUFFER){assert(phys==0xe0000000 && bytes<=RAM);*out=c->fb;}
    else {assert(kind==XDDX_MAP_VGA && phys==0xa0000 && bytes==0x10000);*out=c->vga;}
    if(getenv("MGA_VERBOSE"))fprintf(stderr,"map %u %llx %u\n",kind,(unsigned long long)phys,bytes);c->maps++;return 0;
}
static void unmap(void *ctx,enum xddx_map_kind kind,void *addr,uint32_t bytes)
{struct chip *c=ctx;(void)kind;(void)addr;(void)bytes;c->unmaps++;}
static uint8_t in(void *ctx,uint16_t p){return vin(ctx,p);}
static void out(void *ctx,uint16_t p,uint8_t v){vout(ctx,p,v);}
static void delay(void *ctx,unsigned us){((struct chip *)ctx)->time+=us;}
static uint64_t now(void *ctx){struct chip *c=ctx;if(!c->frozen)c->time+=1000;return c->time;}
static void *alloc(void *ctx,size_t n){void *p=calloc(1,n);if(p)((struct chip *)ctx)->live++;return p;}
static void release(void *ctx,void *p,size_t n){(void)n;if(p){assert(((struct chip *)ctx)->live);((struct chip *)ctx)->live--;free(p);}}
static int config_read(void *ctx,unsigned o,uint32_t *v){*v=((struct chip *)ctx)->config[o/4];return 0;}
static int config_write(void *ctx,unsigned o,uint32_t mask,uint32_t v)
{struct chip *c=ctx;if(c->refuse_config)return -5;c->config[o/4]=(c->config[o/4]&~mask)|(v&mask);return 0;}
static void logmsg(void *ctx,const char *s,va_list a){(void)ctx;if(getenv("MGA_VERBOSE"))vfprintf(stderr,s,a);}
static const struct xddx_services board_services={.ctx=&chip,.map=map,.unmap=unmap,.reg_read=readreg,.reg_write=writereg,
    .port_in=in,.port_out=out,.delay_us=delay,.now_us=now,.alloc=alloc,.free=release,.config_read=config_read,.config_write=config_write,.log=logmsg};
static void scenario(uint16_t device,uint8_t revision,unsigned bpp,bool failures)
{
    memset(&chip,0,sizeof(chip));chip.fb=calloc(1,RAM);assert(chip.fb);chip.misc=1;chip.bpp=bpp;chip.fifo_depth=device==0x520 || device==0x521 ? 64 : 16;chip.dac[0x1a]=0x19;
    chip.monitor=device==0x521 && bpp==32;chip.phase=4;chip.i2c_clock=chip.i2c_data=true;
    static const uint8_t header[8]={0,255,255,255,255,255,255,0};memcpy(chip.edid,header,8);
    chip.edid[8]=0x12;chip.edid[9]=0x34;chip.edid[18]=1;chip.edid[19]=3;chip.edid[23]=120;
    for(unsigned i=38;i<54;i++)chip.edid[i]=1;
    for(unsigned i=0;i<127;i++)chip.edid[127]-=chip.edid[i];
    struct xddx_pci pci={.vendor=0x102b,.device=device,.revision=revision,.bar0=0xe0000000,.primary=true,
        .bar={0xe0000000,0xf0000000},.bar_bytes={RAM,0x4000}};
    const struct xddx_option options[]={{"NoDDC1","true"},{"PciRetry","false"}};
    struct xddx *p=NULL;assert(!mga_port_open(&pci,&board_services,options,2,&p));
    struct xddx_layout layout={bpp,bpp==8?8:bpp==16?16:24,640};struct xddx_mode mode={640,480,60};
    int e=mga_port_enter(p,&layout,&mode);if(e)fprintf(stderr,"enter %x/%x/%u=%d fault=%s\n",device,revision,bpp,e,mga_port_fault(p));assert(!e);
    struct mga_info info;mga_port_info(p,&info);assert(info.accel && info.hw_cursor && info.pitch_bytes==640*(bpp/8));
    unsigned cpp=bpp/8;uint32_t colour=0x123456;
    if(chip.monitor){assert(info.edid && chip.edid_reads>=128);}
    assert(!mga_port_fill(p,1,2,8,4,colour));assert(chip.launches);
    for(unsigned y=2;y<6;y++)for(unsigned x=1;x<9;x++)assert(!memcmp(chip.fb+(y*640+x)*cpp,&colour,cpp));
    unsigned char *reference=malloc(640*480*cpp);assert(reference);
    static const int moves[][2]={{2,2},{-1,-1},{2,-1},{-1,2}};
    for(unsigned k=0;k<4;k++) {
        memcpy(reference,chip.fb,640*480*cpp);
        unsigned char saved[8*4*4];
        for(unsigned y=0;y<4;y++)memcpy(saved+y*8*cpp,reference+((2+y)*640+1)*cpp,8*cpp);
        int dx=1+moves[k][0],dy=2+moves[k][1];
        for(unsigned y=0;y<4;y++)memcpy(reference+(((unsigned)dy+y)*640+(unsigned)dx)*cpp,saved+y*8*cpp,8*cpp);
        assert(!mga_port_copy(p,1,2,dx,dy,8,4));assert(!memcmp(reference,chip.fb,640*480*cpp));
    }
    free(reference);
    uint8_t source[512]={1},mask[512]={3};
    assert(!mga_port_cursor_image(p,source,mask));
    assert(chip.fb[info.cursor_offset+7]==0x80 && chip.fb[info.cursor_offset+15]==0xc0);
    assert(!mga_port_cursor_colors(p,0x102030,0xf0e0d0));
    assert(chip.dac[0x8]==0x10 && chip.dac[0xc]==0xf0);
    assert(!mga_port_cursor_move(p,12,34));assert(!mga_port_cursor_show(p,true));assert(chip.dac[6]==3);
    assert(!mga_port_cursor_show(p,false));
    assert(!mga_port_dpms(p,3));assert(!mga_port_dpms(p,0));
    assert(!mga_port_restore(p));
    assert(!mga_port_enter(p,&layout,&(struct xddx_mode){640,480,75}));
    assert(!mga_port_leave(p));assert(!mga_port_enter(p,&layout,&mode));
    if(failures) {
        unsigned before=chip.writes;
        assert(mga_port_enter(p,&layout,&(struct xddx_mode){4096,4096,60})==-22);
        assert(chip.writes==before);
        chip.frozen=device==0x521;
        chip.full=true;assert(mga_port_fill(p,2,2,4,4,1)==-110);
        mga_port_info(p,&info);assert(info.engine_timeouts && mga_port_fault(p));
        chip.full=false;chip.frozen=false;
    }
    mga_port_destroy(p);assert(!chip.live && chip.maps==chip.unmaps);free(chip.fb);
    printf("MGA %04x rev%02x %u bpp: mode, fill/copy pixels, cursor, DPMS, VT and cleanup PASS\n",device,revision,bpp);
}

static void fault_scenario(bool config)
{
    memset(&chip,0,sizeof(chip));chip.fb=calloc(1,RAM);assert(chip.fb);chip.bpp=32;chip.fifo_depth=64;chip.misc=1;
    struct xddx_pci pci={.vendor=0x102b,.device=0x521,.revision=3,.bar0=0xe0000000,.primary=true,
        .bar={0xe0000000,0xf0000000},.bar_bytes={RAM,0x4000}};
    struct xddx *p=NULL;const struct xddx_option options[]={{"NoDDC","true"},{"PciRetry","false"}};
    chip.refuse_map=!config;chip.refuse_config=config;
    assert(!mga_port_open(&pci,&board_services,options,2,&p));
    struct xddx_layout l={32,24,640};struct xddx_mode m={640,480,60};
    int e=mga_port_enter(p,&l,&m);assert(e<0);
    if(config)assert(mga_port_fault(p) && !strcmp(mga_port_fault(p),"config_write_failed"));
    else assert(!chip.writes);
    chip.refuse_config=false;mga_port_destroy(p);
    assert(!chip.live && chip.maps==chip.unmaps);free(chip.fb);
    puts(config?"MGA checked PCI failure: bounded refusal and cleanup PASS":"MGA mapping failure: no register writes, clean firmware/software fallback PASS");
}
#ifndef CIUKI_MGA_DDX_PLATFORM_TEST
int main(void)
{
    static const uint16_t devices[]={0x520,0x521,0x525,0x525,0x2527};
    static const uint8_t revisions[]={3,3,0x10,0x80,0x80};
    static const unsigned depths[]={8,16,24,32};
    for(unsigned i=0;i<5;i++)for(unsigned j=0;j<4;j++)scenario(devices[i],revisions[i],depths[j],j==3);
    fault_scenario(false);fault_scenario(true);
    puts("mga DDX: PASS");return 0;
}

#endif
