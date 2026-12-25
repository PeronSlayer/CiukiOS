/* Actual DDX sequences on independent MMIO/PLL/pixel storage.
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include "r128_port.h"
#include "../../src/kernel/drivers/video/rage128/ddx.h"
#define CHECK(c) do{if(!(c)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c);exit(1);}}while(0)
#define VRAM (8u*1024u*1024u)
struct model {
    uint32_t regs[0x4000/4],pll[64];
    uint8_t *fb, vga[65536], mmio[0x4000];
    uint8_t index;
    uint64_t now;
    unsigned allocs,maps,unmaps,writes,launches,pll_writes;
    unsigned width,height,bpp,pitch;
    bool hang,pll_hang,cache_hang;
    bool edid_present,scl,sda,drive;
    unsigned phase,stage,byte,offset,ddc_bytes;
    bool bus_active;
    uint8_t edid[256];
    bool rom_present;
    uint8_t rom[65536];
};
static struct model m;
static struct xddx *port;
/* EEPROM at A0h, open-drain SDA and clock edges independent of the DDX.
 * stage: address, offset, read bytes, unselected device. */
static void gpio(struct model *c,uint32_t value)
{
    bool clock=!(value&(1u<<18)),data=!(value&(1u<<17));
    if(clock && c->scl && data!=c->sda) {
        if(!data){c->bus_active=true;c->stage=c->phase=c->byte=0;c->drive=true;}
        else {c->bus_active=false;c->drive=true;}
    }
    if(c->bus_active && clock && !c->scl) {
        if(c->phase<8 && c->stage!=2)c->byte=(c->byte<<1)|data;
        c->phase++;
    }
    if(c->bus_active && !clock && c->scl) {
        if(c->phase==9) {
            if(c->stage==0)c->stage=c->edid_present && (c->byte&0xfe)==0xa0?(c->byte&1?2:1):3;
            else if(c->stage==1)c->offset=c->byte;
            else if(c->stage==2){c->offset=(c->offset+1)&255;c->ddc_bytes++;}
            c->phase=c->byte=0;
        }
        if(c->phase==8)c->drive=c->stage==2 || c->stage==3 || !c->edid_present ||
            (c->stage==0 && (c->byte&0xfe)!=0xa0);
        else c->drive=c->stage==2?!!(c->edid[c->offset]&(1u<<(7-c->phase))):true;
    }
    c->scl=clock;c->sda=data;
}
static uint32_t rd(void *ctx,uint32_t at,unsigned width)
{
    struct model *c=ctx;CHECK(at+width/8<=0x4000);
    if(at==0x68)return (c->regs[at/4]&~0xf00u)|(c->scl?1u<<10:0)|(c->sda && c->drive?1u<<9:0);
    if(at==0x1740)return c->hang?0x80000000u:64;
    if(at==0x184)return c->cache_hang?0x80000000u:0;
    if(at==0x44)return 4;
    if(at==0xc)return c->pll_hang?0x8000:c->pll[c->index&63];
    uint32_t v=c->regs[at/4]>>((at&3)*8);
    return width==8?v&255:width==16?v&65535:v;
}
static void launch(struct model *c,unsigned w,unsigned h)
{
    CHECK(w<=c->width && h<=c->height);c->launches++;
    uint32_t pos=c->regs[0x1438/4],src=c->regs[0x1434/4],dir=c->regs[0x16c0/4];
    unsigned rop=c->regs[0x146c/4]>>16&255,brush=c->regs[0x146c/4]>>4&15,bytes=c->bpp/8;
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++) {
        int dx=(pos&65535)+(dir&1?(int)x:-(int)x),dy=(pos>>16)+(dir&2?(int)y:-(int)y);
        CHECK(dx>=0 && dy>=0 && (unsigned)dx<c->width && (unsigned)dy<c->height);
        uint32_t value=0;
        if(rop==0xcc){
            int sx=(src&65535)+(dir&1?(int)x:-(int)x),sy=(src>>16)+(dir&2?(int)y:-(int)y);
            CHECK(sx>=0 && sy>=0 && (unsigned)sx<c->width && (unsigned)sy<c->height);
            memcpy(&value,c->fb+sy*c->pitch+sx*bytes,bytes);
        }else{
            CHECK(rop==0xf0);
            value=c->regs[0x147c/4];
            if(brush==0){
                unsigned origin=c->regs[0x1474/4];
                unsigned px=((unsigned)dx+(origin&7))&7,py=((unsigned)dy+((origin>>8)&7))&7;
                uint32_t bits=c->regs[(0x1480+(py/4)*4)/4];
                bool one=(bits>>(py%4*8+px))&1;
                if(!one)value=c->regs[0x1478/4];
            }
        }
        memcpy(c->fb+dy*c->pitch+dx*bytes,&value,bytes);
    }
}
static void wr(void *ctx,uint32_t at,unsigned width,uint32_t value)
{
    struct model *c=ctx;CHECK(at+width/8<=0x4000);c->writes++;
    if(at==0x68)gpio(c,value);
    if(at==8 && width==8){c->index=value;return;}
    if(at==0xc){c->pll[c->index&63]=value&~0x8000u;if(((c->index&63)>=2 && (c->index&63)<=7) || ((c->index&63)>=42 && (c->index&63)<=44)){c->pll_writes++;if(getenv("R128_LOG"))fprintf(stderr,"PLL idx=%x val=%x\n",c->index,value);}return;}
    unsigned shift=(at&3)*8;uint32_t mask=width==8?255:width==16?65535:UINT32_MAX;
    c->regs[at/4]=(c->regs[at/4]&~(mask<<shift))|((value&mask)<<shift);
    if(at==0x1598)launch(c,value>>16,value&65535);
    if(at==0x143c)launch(c,value&65535,value>>16);
}
static int map(void *ctx,enum xddx_map_kind kind,uint64_t phys,uint32_t bytes,void **out)
{
    struct model *c=ctx;(void)phys;c->maps++;
    if(kind==XDDX_MAP_FRAMEBUFFER){CHECK(bytes==VRAM);*out=c->fb;}
    else if(kind==XDDX_MAP_REGISTERS){CHECK(bytes==0x4000);*out=c->mmio;}
    else {CHECK(bytes==65536);*out=c->vga;}
    return 0;
}
static void unmap(void *ctx,enum xddx_map_kind k,void *p,uint32_t bytes)
{(void)k;(void)p;(void)bytes;((struct model *)ctx)->unmaps++;}
static uint8_t pin(void *ctx,uint16_t p){(void)ctx;(void)p;return 0;}
static void pout(void *ctx,uint16_t p,uint8_t v){(void)ctx;(void)p;(void)v;}
static uint64_t now(void *ctx){struct model *c=ctx;c->now+=10000;return c->now;}
static void delay(void *ctx,unsigned us){((struct model *)ctx)->now+=us;}
static void *alloc(void *ctx,size_t bytes){void *p=calloc(1,bytes);if(p)((struct model *)ctx)->allocs++;return p;}
static void release(void *ctx,void *p,size_t bytes){(void)bytes;if(p){CHECK(((struct model *)ctx)->allocs);((struct model *)ctx)->allocs--;free(p);}}
static int rom(void *ctx,uint8_t *out,unsigned bytes){struct model *c=ctx;CHECK(bytes<=65536);if(c->rom_present){memcpy(out,c->rom,bytes);return 0;}memset(out,0,bytes);return -1;}
static void log_message(void *ctx,const char *fmt,va_list ap){(void)ctx;if(getenv("R128_LOG"))vfprintf(stderr,fmt,ap);}
static struct xddx_services services={.ctx=&m,.map=map,.unmap=unmap,.reg_read=rd,.reg_write=wr,.port_in=pin,.port_out=pout,
    .now_us=now,.delay_us=delay,.alloc=alloc,.free=release,.rom=rom,.log=log_message};
static struct xddx_pci pci={.vendor=0x1002,.device=0x5245,.bar0=0xe0000000,.primary=false,
    .bar={0xe0000000,0,0xe8000000},.bar_bytes={VRAM,0,0x4000}};
static void begin(unsigned bpp)
{
    memset(&m,0,sizeof(m));m.fb=calloc(1,VRAM);CHECK(m.fb);
    m.scl=m.sda=m.drive=true;
    m.width=640;m.height=480;m.bpp=bpp;m.pitch=640*(bpp/8);
    m.regs[0xf8/4]=VRAM;m.regs[0x50/4]=0x03000000u|((bpp==32?6:bpp==16?4:2)<<8);
    m.regs[0x200/4]=79u<<16;m.regs[0x208/4]=479u<<16;m.regs[0x22c/4]=80;
    struct xddx_option opt={"VGAAccess","false"};
    /* Options must outlive the port. */
    static const struct xddx_option opts[]={{"VGAAccess","false"}};(void)opt;
    CHECK(!r128_port_open(&pci,&services,opts,1,&port));
}
static void end(void)
{
    r128_port_destroy(port);port=NULL;
    CHECK(!m.allocs);CHECK(m.maps==m.unmaps);free(m.fb);
}
static void run_mode(unsigned bpp,unsigned depth)
{
    begin(bpp);
    if(depth==15)m.regs[0x50/4]=0x03000300;
    struct xddx_layout l={bpp,depth,640};struct xddx_mode mode={640,480,0};
    int e=r128_port_attach(port,&l,&mode);
    if(e)fprintf(stderr,"attach=%d fault=%s\n",e,r128_port_fault(port));
    CHECK(!e);
    struct r128_port_info i;r128_port_info(port,&i);
    CHECK(i.accel && i.hw_cursor && i.scanout_kept);CHECK(i.cursor_offset>=VRAM-R128_PORT_TAIL_BYTES);
    /* fx-e500cursor round 2: what the glue checks against its tail: the
     * image at info->FB + cursor_offset, every CRTC's 1 KiB inside VRAM */
    CHECK((const volatile uint8_t *)i.cursor_image==m.fb+i.cursor_offset);
    CHECK(i.cursor_bytes>=1024 && i.cursor_bytes%1024==0 && i.cursor_offset+i.cursor_bytes<=VRAM);
    CHECK(!m.pll_writes);CHECK(m.regs[0x200/4]==79u<<16);
    CHECK(!r128_port_fill(port,2,3,8,7,0x12345678));CHECK(!r128_port_sync(port));
    uint32_t pixel=0;memcpy(&pixel,m.fb+3*m.pitch+2*(bpp/8),bpp/8);
    CHECK(pixel==(0x12345678u&(bpp==32?UINT32_MAX:bpp==16?65535:255)));
    for(unsigned d=0;d<4;d++) {
        unsigned dx=d&1?4:0,dy=d&2?5:1;
        uint8_t expected[8*7*4];unsigned bytes=bpp/8;
        for(unsigned y=0;y<7;y++)memcpy(expected+y*8*bytes,m.fb+(3+y)*m.pitch+2*bytes,8*bytes);
        CHECK(!r128_port_copy(port,2,3,dx,dy,8,7));CHECK(!r128_port_sync(port));
        for(unsigned y=0;y<7;y++)CHECK(!memcmp(expected+y*8*bytes,m.fb+(dy+y)*m.pitch+dx*bytes,8*bytes));
    }
    CHECK(!r128_port_fill(port,16,16,8,8,0));
    uint8_t pattern[8]={0xaa,0x55,0xaa,0x55,0xaa,0x55,0xaa,0x55};
    CHECK(!r128_port_pattern(port,16,16,8,8,pattern,1,0));CHECK(!r128_port_sync(port));
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++) {
        pixel=0;memcpy(&pixel,m.fb+(16+y)*m.pitch+(16+x)*(bpp/8),bpp/8);if(pixel!=((pattern[y]>>(7-x))&1u))fprintf(stderr,"pattern bpp=%u x=%u y=%u pixel=%x brush=%x data=%x dir=%x\n",bpp,x,y,pixel,m.regs[0x146c/4],m.regs[0x1480/4],m.regs[0x16c0/4]);CHECK(pixel==((pattern[y]>>(7-x))&1u));
    }
    uint8_t source[512]={1},mask[512]={1};
    CHECK(!r128_port_cursor_image(port,source,mask));CHECK(!r128_port_cursor_colors(port,0x123456,0xabcdef));
    CHECK(!r128_port_cursor_move(port,-5,17));CHECK(!r128_port_cursor_show(port,true));CHECK(m.regs[0x50/4]&(1u<<16));
    CHECK(!r128_port_cursor_show(port,false));
    for(int p=0;p<4;p++)CHECK(!r128_port_dpms(port,p));
    CHECK(!r128_port_dpms(port,0));
    for(unsigned n=0;n<3;n++){CHECK(!r128_port_leave(port));CHECK(!r128_port_attach(port,&l,&mode));}
    CHECK(!r128_port_leave(port));
    CHECK(m.regs[0x200/4]==79u<<16);CHECK(m.regs[0x208/4]==479u<<16);CHECK(m.regs[0x22c/4]==80);
    CHECK(!r128_port_enter(port,&l,&mode));CHECK(m.pll_writes>0);
    CHECK(!r128_port_leave(port));CHECK(m.regs[0x200/4]==79u<<16);
    end();
}
static void failures(void)
{
    begin(32);struct xddx_layout l={32,24,640};struct xddx_mode mode={640,480,0};
    m.regs[0x224/4]=4096;unsigned writes=m.writes;CHECK(r128_port_attach(port,&l,&mode)<0);CHECK(m.writes==writes);end();
    begin(32);CHECK(!r128_port_attach(port,&l,&mode));
    m.hang=true;CHECK(r128_port_sync(port)==-110);CHECK(r128_port_fault(port));
    writes=m.writes;CHECK(r128_port_fill(port,0,0,1,1,0)<0);
    uint8_t source[512]={1},mask[512]={1},saved_tail[R128_PORT_TAIL_BYTES];
    memcpy(saved_tail,m.fb+VRAM-R128_PORT_TAIL_BYTES,sizeof(saved_tail));
    CHECK(r128_port_cursor_image(port,source,mask)<0);
    CHECK(r128_port_cursor_colors(port,1,2)<0);
    CHECK(r128_port_cursor_move(port,1,2)<0);
    CHECK(r128_port_cursor_show(port,true)<0);
    CHECK(r128_port_dpms(port,0)<0);
    CHECK(!memcmp(saved_tail,m.fb+VRAM-R128_PORT_TAIL_BYTES,sizeof(saved_tail)));
    CHECK(m.writes==writes);m.hang=false;end();
    begin(32);m.pll_hang=true;CHECK(r128_port_enter(port,&l,&mode)<0);CHECK(r128_port_fault(port));m.pll_hang=false;end();
    struct xddx_pci bad=pci;bad.device=0xdead;CHECK(r128_port_open(&bad,&services,NULL,0,&port)==-19);
}
static void edid_bus(void)
{
    begin(32);m.edid_present=true;
    const uint8_t header[8]={0,255,255,255,255,255,255,0};memcpy(m.edid,header,8);
    m.edid[8]=0x0d;m.edid[9]=0xaf;m.edid[18]=1;m.edid[19]=3;m.edid[20]=0x80;
    m.edid[23]=120;m.edid[24]=2;m.edid[126]=1;
    for(unsigned i=38;i<54;i++)m.edid[i]=1;
    uint8_t timing[18]={0xa0,0x0f,0x20,0,0x31,0x58,0x1c,0x20,40,128,0x14,0,0,0,0,0,0,0x1e};
    memcpy(m.edid+54,timing,18);
    m.edid[128]=2;m.edid[129]=3;m.edid[130]=4;
    for(unsigned block=0;block<2;block++){unsigned sum=0;for(unsigned i=0;i<127;i++)sum+=m.edid[block*128+i];m.edid[block*128+127]=(uint8_t)(0u-sum);}
    struct xddx_layout l={32,24,800};struct xddx_mode mode={800,600,0};
    CHECK(!r128_port_enter(port,&l,&mode));CHECK(m.ddc_bytes>=256);
    struct r128_port_info info;r128_port_info(port,&info);CHECK(info.width==800 && info.height==600);
    end();
}
static void rom16(unsigned at,unsigned value){m.rom[at]=(uint8_t)value;m.rom[at+1]=(uint8_t)(value>>8);}
static void rom32(unsigned at,uint32_t value){rom16(at,value);rom16(at+2,value>>16);}
static void panel(void)
{
    uint16_t previous=pci.device;pci.device=0x4c46;begin(32);m.rom_present=true;
    m.rom[0]=0x55;m.rom[1]=0xaa;m.rom[2]=128;
    rom16(0x48,0x100);rom16(0x130,0x200);rom16(0x140,0x350);rom16(0x12e,0x300);
    rom16(0x208,10300);rom16(0x20e,2950);rom16(0x210,65);rom32(0x212,12500);rom32(0x216,25000);
    memcpy(m.rom+0x400,"M3      ",8);rom16(0x412,0x500);rom16(0x519,640);rom16(0x51b,480);
    rom16(0x540,0x600);rom16(0x600,640);rom16(0x602,480);rom16(0x605,0x620);
    rom16(0x620,2517);rom16(0x628,99);rom16(0x62a,79);rom16(0x62c,81);m.rom[0x62e]=12;
    rom16(0x62f,524);rom16(0x631,479);rom16(0x633,489|(2u<<11));
    struct xddx_layout l={32,24,640};struct xddx_mode mode={640,480,0};
    CHECK(!r128_port_attach(port,&l,&mode));CHECK(!r128_port_dpms(port,3));CHECK(!r128_port_dpms(port,0));
    CHECK(!(m.regs[0x3f8/4]&(1u<<25))); /* inactive secondary CRTC stays off */
    CHECK(!r128_port_leave(port));CHECK(!r128_port_enter(port,&l,&mode));CHECK(!r128_port_leave(port));
    end();pci.device=previous;
    begin(32);m.rom_present=true;m.rom[0]=0x55;m.rom[1]=0xaa;rom16(0x48,0xffff);
    CHECK(r128_port_enter(port,&l,&mode)<0);CHECK(r128_port_fault(port));end();
}
static bool io_live=true;
static struct r128_arena arena;
/* fx-xddxinteg round 2: the Mesa owner's power pass seen by the DDX owner's
 * accel_ops.power. Each call records the port state it ran in. */
extern struct xddx *xddx_current;
static unsigned power_calls;
static int power_resume[4],power_result;
static enum xddx_state power_state[4];
int r128_mesa_owner_power(bool resume)
{
    struct r128_port_info i;r128_port_info(xddx_current,&i);
    CHECK(power_calls<4);power_resume[power_calls]=resume;power_state[power_calls]=i.state;power_calls++;
    return power_result;
}

static int pause_model(void *arg){(void)arg;return 0;}
static void *arena_alloc(void *ctx,size_t n){(void)ctx;return r128_arena_alloc(&arena,n);}
static void arena_free(void *ctx,void *p,size_t n){(void)ctx;(void)n;r128_arena_free(&arena,p);}
static uint32_t engine_read(void *ctx,unsigned reg){return rd(ctx,reg,32);}
static void engine_write(void *ctx,unsigned reg,uint32_t value){wr(ctx,reg,32,value);}
static bool engine_valid(void *ctx){(void)ctx;return io_live;}
static void engine_drain(void *ctx){(void)ctx;}
static void binding(void)
{
    begin(32);r128_port_destroy(port);port=NULL;
    struct xddx_services sv=services;sv.alloc=arena_alloc;sv.free=arena_free;
    struct r128_engine engine={.cpu_safe=true,.cursor_hidden=true,.cursor_offset=VRAM-R128_PORT_TAIL_BYTES};
    struct fb_device fb={.width=640,.height=480,.pitch=2560,.bpp=32,.size=640*480*4,.mapped=m.fb,.present=true,
        .red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8};
    struct r128_io io={&m,engine_read,engine_write,now,engine_drain,engine_valid};
    /* A refused firmware attachment must leave the picture and CPU proof
     * intact so the presenter can keep its VESA/software fallback. */
    unsigned refused_writes=m.writes;m.regs[0x224/4]=4096;
    CHECK(r128_ddx_start(&engine,&pci,&sv,&fb,io)==-95);
    CHECK(!engine.touched && !engine.active && engine.cpu_safe && !engine.quarantined);
    CHECK(m.writes==refused_writes && !arena.in_use && !arena.bytes);
    m.regs[0x224/4]=0;
    CHECK(!r128_ddx_start(&engine,&pci,&sv,&fb,io));CHECK(engine.ops.capabilities(&engine)==3);
    struct fb_rect r={3,4,8,9};CHECK(!engine.ops.fill_rect(&engine,&r,0x1234));
    CHECK(!engine.ops.copy_rect(&engine,&r,7,8));CHECK(engine.cpu_safe);
    CHECK(!r128_ddx_resident_rows(&engine,512,1536));m.height=1536;
    struct fb_rect back={4,513,8,7},gap={0,490,2,2};
    CHECK(!engine.ops.fill_rect(&engine,&back,0x765432));
    uint32_t resident_pixel;memcpy(&resident_pixel,m.fb+513*fb.pitch+4*4,4);CHECK(resident_pixel==0x765432);
    CHECK(!engine.ops.copy_rect(&engine,&back,4,30));
    memcpy(&resident_pixel,m.fb+30*fb.pitch+4*4,4);CHECK(resident_pixel==0x765432);
    CHECK(engine.ops.fill_rect(&engine,&gap,0)==-EOPNOTSUPP);
    CHECK(engine.ops.flip(&engine,1536-fb.height+1,false)==-EINVAL);
    CHECK(!engine.ops.flip(&engine,512,true));CHECK(m.regs[0x224/4]==512*fb.pitch);
    engine.ops.panic_home(&engine);CHECK(!m.regs[0x224/4] && !engine.scanout_row);
    CHECK(!r128_ddx_resident_rows(&engine,0,0));m.height=480;
    CHECK(engine.ops.fill_rect(&engine,&back,0)==-EOPNOTSUPP);
    struct accel_cursor cursor={0};cursor.mask[0]=cursor.image[0]=0x80000000u;
    CHECK(!engine.ops.cursor_set(&engine,&cursor));CHECK(!engine.ops.cursor_show(&engine,true));
    CHECK(!engine.ops.cursor_move(&engine,-7,15));CHECK(!engine.ops.dpms(&engine,3));CHECK(!engine.ops.dpms(&engine,0));
    unsigned writes=m.writes;
    CHECK(r128_ddx_mode(&pci,&sv,640,480,0,2560)==-22);
    CHECK(r128_ddx_mode(&pci,&sv,640,480,24,1921)==-22);
    CHECK(r128_ddx_mode(&pci,&sv,640,480,32,1280)==-22);
    CHECK(!r128_ddx_leased() && engine.active && engine.cpu_safe && !engine.quarantined && m.writes==writes);
    CHECK(engine.ops.dpms(&engine,4)==-22);
    CHECK(engine.active && engine.cpu_safe && !engine.quarantined);
    engine.cpu_safe=false;CHECK(!engine.ops.cursor_move(&engine,5,6));CHECK(!engine.cpu_safe);
    CHECK(!engine.ops.sync(&engine) && engine.cpu_safe);
    /* fx-xddxinteg round 2: the native owner's set_pause, wait_vblank,
     * panic_home and power on the DDX owner. */
    CHECK(engine.ops.set_pause && engine.ops.wait_vblank && engine.ops.panic_home && engine.ops.power);
    engine.ops.set_pause(&engine,pause_model,&m);CHECK(engine.pause==pause_model && engine.pause_arg==&m);
    m.regs[0x44/4]=0;CHECK(!engine.ops.wait_vblank(&engine));CHECK(m.regs[0x44/4]&4u);   /* VSYNC acknowledged */
    CHECK(engine.active && engine.cpu_safe && !engine.quarantined);
    m.regs[0x7fc/4]=1u<<30;m.regs[0x704/4]=1u<<31;m.regs[0x228/4]=3;m.regs[0x224/4]=4096;
    engine.ops.panic_home(&engine);
    CHECK(!m.regs[0x7fc/4] && m.regs[0x704/4]==1u<<27 && !m.regs[0x228/4] && !m.regs[0x224/4]);
    m.regs[0x704/4]=0;
    /* A page-flipping client refuses the suspend: nothing else happens. */
    power_calls=0;power_result=-16;writes=m.writes;
    CHECK(engine.ops.power(&engine,false)==-16);CHECK(power_calls==1 && !power_resume[0] && power_state[0]==XDDX_ACTIVE);
    struct r128_port_info pi;r128_port_info(xddx_current,&pi);CHECK(pi.state==XDDX_ACTIVE);
    CHECK(engine.active && !engine.quarantined);
    /* suspend: the client's CCE stop while the DDX owns the VT, then
     * LeaveVT (xf86PM.c suspend); resume: the restored scanout attached,
     * then the client (xf86PM.c resume, R128EnterVT's CCE start). */
    power_calls=0;power_result=0;
    CHECK(!engine.ops.cursor_show(&engine,true));
    CHECK(!engine.ops.power(&engine,false));CHECK(power_calls==1 && !power_resume[0] && power_state[0]==XDDX_ACTIVE);
    r128_port_info(xddx_current,&pi);CHECK(pi.state==XDDX_AWAY);
    CHECK(engine.active && engine.cpu_safe && engine.cursor_hidden && !engine.quarantined);
    CHECK(engine.ops.wait_vblank(&engine)==-EOPNOTSUPP && !engine.quarantined);   /* the firmware's VT */
    CHECK(!engine.ops.power(&engine,true));CHECK(power_calls==2 && power_resume[1] && power_state[1]==XDDX_ACTIVE);
    r128_port_info(xddx_current,&pi);CHECK(pi.state==XDDX_ACTIVE && pi.accel && pi.pitch_bytes==2560);
    CHECK(engine.active && engine.cpu_safe && engine.cursor_hidden && !engine.quarantined);
    CHECK(engine.ops.capabilities(&engine)==3);
    CHECK(!engine.ops.fill_rect(&engine,&r,0x5678));CHECK(!engine.ops.cursor_set(&engine,&cursor));
    CHECK(!engine.ops.wait_vblank(&engine));
    /* A resume whose restored scanout differs is the owner's loss. */
    CHECK(!engine.ops.power(&engine,false));m.regs[0x224/4]=4096;
    CHECK(engine.ops.power(&engine,true)<0);CHECK(engine.quarantined && !engine.active && !engine.cpu_safe);
    CHECK(power_calls==3);m.regs[0x224/4]=0;
    CHECK(engine.ops.power(&engine,true)==-ENODEV && engine.ops.power(&engine,false)==-ENODEV);
    r128_ddx_close();CHECK(!arena.in_use && !arena.bytes);
    memset(&engine,0,sizeof(engine));engine.cpu_safe=engine.cursor_hidden=true;engine.cursor_offset=VRAM-R128_PORT_TAIL_BYTES;
    CHECK(!r128_ddx_start(&engine,&pci,&sv,&fb,io));CHECK(engine.ops.capabilities(&engine)==3);
    CHECK(!engine.ops.stop(&engine));r128_ddx_close();CHECK(!arena.in_use && !arena.bytes);
    for(unsigned action=0;action<5;action++) {
        memset(&engine,0,sizeof(engine));engine.cpu_safe=engine.cursor_hidden=true;
        CHECK(!r128_ddx_start(&engine,&pci,&sv,&fb,io));
        io_live=false;writes=m.writes;
        CHECK(!engine.ops.capabilities(&engine));
        int e=action==0?engine.ops.fill_rect(&engine,&r,0):
            action==1?engine.ops.cursor_set(&engine,&cursor):
            action==2?engine.ops.cursor_move(&engine,5,6):
            action==3?engine.ops.cursor_show(&engine,true):engine.ops.dpms(&engine,0);
        CHECK(e<0 && !engine.cpu_safe && !engine.active && engine.quarantined);
        CHECK(m.writes==writes);
        io_live=true;r128_ddx_close();CHECK(!arena.bytes && !arena.in_use);CHECK(!m.allocs);CHECK(m.maps==m.unmaps);
    }
    CHECK(!r128_ddx_mode(&pci,&sv,640,480,16,1280));
    CHECK(!r128_ddx_mode(&pci,&sv,800,600,16,1600));
    CHECK(!r128_ddx_mode(&pci,&sv,640,480,8,640));
    CHECK(!r128_ddx_mode(&pci,&sv,800,600,8,800));
    CHECK(!r128_ddx_mode_end());CHECK(!arena.bytes && !arena.in_use);
    /* fx-e500cursor round 2: the glue's restart after a refused cursor:
     * upstream's Option "SWcursor" (info->swCursor), no cursor, the tail
     * untouched by uploads, rectangles still accelerated */
    memset(&engine,0,sizeof(engine));engine.cpu_safe=engine.cursor_hidden=true;engine.cursor_offset=VRAM-R128_PORT_TAIL_BYTES;
    static uint8_t tail[R128_PORT_TAIL_BYTES];memcpy(tail,m.fb+VRAM-R128_PORT_TAIL_BYTES,sizeof(tail));
    r128_ddx_software_cursor(true);
    CHECK(!r128_ddx_start(&engine,&pci,&sv,&fb,io));CHECK(engine.ops.capabilities(&engine)==1);
    struct r128_port_info sw;r128_ddx_info(&sw);CHECK(!sw.hw_cursor && !sw.cursor_image && !sw.cursor_bytes);
    CHECK(engine.ops.cursor_set(&engine,&cursor)<0 && engine.ops.cursor_show(&engine,true)<0);
    CHECK(!memcmp(tail,m.fb+VRAM-R128_PORT_TAIL_BYTES,sizeof(tail)));
    CHECK(!engine.ops.fill_rect(&engine,&r,0x2468));
    CHECK(!engine.ops.stop(&engine));r128_ddx_close();r128_ddx_software_cursor(false);
    r128_ddx_info(&sw);CHECK(!sw.hw_cursor && !sw.state);
    CHECK(!arena.in_use && !arena.bytes);
    fprintf(stderr,"r128 native DDX binding: arena peak=%u/%u bytes, guarded callbacks PASS\n",arena.peak,R128_ARENA_BYTES);
    free(m.fb);
}
int main(void)
{
    run_mode(32,24);run_mode(16,16);run_mode(16,15);run_mode(8,8);failures();edid_bus();panel();binding();
    fprintf(stderr,"r128 DDX: PASS (XAA pixels, cursor, DPMS, VT, PLL, refusal, timeouts, allocations)\n");return 0;
}
