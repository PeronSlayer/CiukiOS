/* Register model for the real xf86-video-sis DDX; no production use.
 * SiS register layouts/packet encoding: upstream sis_regs.h, sis300_accel.h,
 * sis310_accel.h. SPDX-License-Identifier: MIT */
#ifndef CIUKI_SIS_DDX_MODEL_H
#define CIUKI_SIS_DDX_MODEL_H
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "sis_port.h"
#define SIS_TEST_FB 0xe0000000u
#define SIS_TEST_MMIO 0xf0000000u
#define SIS_TEST_IO 0xd000u
#define SIS_TEST_VRAM (16u*1024u*1024u)
struct sis_chip {
    uint8_t indexed[64][256], index[64];
    uint8_t mmio[65536], vga[65536], ports[256];
    uint8_t *vram;
    uint8_t rom[65536];
    bool rom_present;
    uint32_t bridge_config[64];
    unsigned live, maps[3], unmaps[3], reads, writes, commands;
    size_t live_bytes, peak_bytes, live_pages, peak_pages;
    unsigned status_phase, allocations, fail_alloc, ring_packets;
    bool hang, fail_map, retrace_stuck;
    uint8_t retrace_value;
    uint16_t device;
    uint64_t now, digest;
    /* fx-sis315win, optional: the 315/330 VRAM-queue register writes the model consumed, in order (reg, value). */
    uint32_t *log;
    unsigned log_n, log_cap;
};
static void chip_trace(struct sis_chip *c,unsigned kind,unsigned reg,unsigned value)
{
    c->digest^=(uint64_t)kind<<48|(uint64_t)reg<<32|value;
    c->digest*=1099511628211ull;
}
static void *chip_alloc(void *ctx,size_t bytes)
{
    struct sis_chip *c=ctx;
    if (++c->allocations==c->fail_alloc) return NULL;
    void *p=calloc(1,bytes);
    if(p) {
        c->live++; c->live_bytes+=bytes; c->live_pages+=(bytes+4095)/4096;
        if(c->live_bytes>c->peak_bytes) c->peak_bytes=c->live_bytes;
        if(c->live_pages>c->peak_pages) c->peak_pages=c->live_pages;
    }
    return p;
}
static void chip_free(void *ctx,void *p,size_t bytes)
{
    struct sis_chip *c=ctx; assert(c->live && c->live_bytes>=bytes && c->live_pages>=(bytes+4095)/4096);
    c->live--; c->live_bytes-=bytes; c->live_pages-=(bytes+4095)/4096; free(p);
}
static int chip_map(void *ctx,enum xddx_map_kind kind,uint64_t phys,uint32_t bytes,void **out)
{
    struct sis_chip *c=ctx;
    if(c->fail_map) return -12;
    if(kind==XDDX_MAP_REGISTERS && phys==SIS_TEST_MMIO && bytes<=65536) *out=c->mmio;
    else if(kind==XDDX_MAP_FRAMEBUFFER && phys==SIS_TEST_FB && bytes<=SIS_TEST_VRAM) *out=c->vram;
    else if(kind==XDDX_MAP_VGA && phys==0xa0000 && bytes<=65536) *out=c->vga;
    else { fprintf(stderr,"bad map kind=%u phys=%llx size=%x\n",kind,(unsigned long long)phys,bytes); return -22; }
    c->maps[kind]++; return 0;
}
static void chip_unmap(void *ctx,enum xddx_map_kind kind,void *p,uint32_t bytes)
{ (void)p;(void)bytes; ((struct sis_chip *)ctx)->unmaps[kind]++; }
static uint32_t chip_read(void *ctx,uint32_t off,unsigned width)
{
    struct sis_chip *c=ctx; assert(off+width/8<=65536);
    c->reads++;
    if(off==0x8242 || off==0x85ce) return c->hang ? 0 : 0xffff;
    if(off==0x8240) return c->hang ? 0 : (width==16 ? 0xffff : 0xffffe000u);
    uint32_t v=0; memcpy(&v,c->mmio+off,width/8); return v;
}
static uint32_t chip_reg(struct sis_chip *c,unsigned off)
{ uint32_t v; memcpy(&v,c->mmio+off,4); return v; }
static uint32_t chip_rop(unsigned rop,uint32_t p,uint32_t src,uint32_t dst)
{
    uint32_t out=0;
    for(unsigned bit=0;bit<32;bit++) {
        unsigned i=((p>>bit&1)<<2)|((src>>bit&1)<<1)|(dst>>bit&1);
        out|=(uint32_t)(rop>>i&1)<<bit;
    }
    return out;
}
static void chip_execute(struct sis_chip *c)
{
    unsigned cmd=chip_reg(c,0x823c), rop=cmd>>8&255;
    unsigned w=chip_reg(c,0x8218)&65535, h=chip_reg(c,0x8218)>>16;
    unsigned sb=chip_reg(c,0x8200), db=chip_reg(c,0x8210);
    unsigned sp=chip_reg(c,0x8204)&65535, dp=chip_reg(c,0x8214)&65535;
    int sx=(int)(chip_reg(c,0x8208)>>16), sy=(int)(chip_reg(c,0x8208)&65535);
    int dx=(int)(chip_reg(c,0x820c)>>16), dy=(int)(chip_reg(c,0x820c)&65535);
    bool is300=c->device==0x300 || c->device==0x5300 || c->device==0x6300;
    unsigned depth=is300 ? chip_reg(c,0x8204)>>30 : cmd>>16&3;
    unsigned bytes=depth==3 || (!is300 && depth==2) ? 4 : depth==2 || (!is300 && depth==1) ? 2 : 1;
    int xs=1,ys=1;
    if(is300) { xs=(cmd&0x10000) ? 1 : -1; ys=(cmd&0x20000) ? 1 : -1; }
    else if(rop==0xcc && sb==db) {
        if(dx>sx) { xs=-1; sx+=(int)w-1; dx+=(int)w-1; }
        if(dy>sy) { ys=-1; sy+=(int)h-1; dy+=(int)h-1; }
    }
    assert(!(cmd&15)); /* this fixture submits BITBLT primitives */
    c->commands++;
    for(unsigned yy=0;yy<h;yy++) for(unsigned xx=0;xx<w;xx++) {
        int x=dx+(int)xx*xs,y=dy+(int)yy*ys;
        assert(x>=0 && y>=0);
        uint64_t at=(uint64_t)db+(unsigned)y*dp+(unsigned)x*bytes;
        assert(at+bytes<=SIS_TEST_VRAM);
        uint32_t dst=0,src=0,pat=chip_reg(c,0x821c);
        memcpy(&dst,c->vram+at,bytes);
        if(rop==0xcc) {
            int a=sx+(int)xx*xs,b=sy+(int)yy*ys; assert(a>=0 && b>=0);
            uint64_t from=(uint64_t)sb+(unsigned)b*sp+(unsigned)a*bytes;
            assert(from+bytes<=SIS_TEST_VRAM); memcpy(&src,c->vram+from,bytes);
        }
        if(cmd&0x80) {
            unsigned row=(unsigned)y&7;
            uint8_t pattern=(uint8_t)(chip_reg(c,row<4 ? 0x822c : 0x8230)>>(8*(row&3)));
            pat=pattern&(0x80u>>((unsigned)x&7)) ? pat : chip_reg(c,0x8220);
        }
        uint32_t v=chip_rop(rop,pat,src,dst); memcpy(c->vram+at,&v,bytes);
    }
}
static void chip_consume(struct sis_chip *c,uint32_t wp)
{
    uint32_t rp=chip_reg(c,0x85c8),base=chip_reg(c,0x85c0),mask=512*1024-1;
    assert(base+512*1024<=SIS_TEST_VRAM && wp<=mask && rp<=mask);
    unsigned budget=512*1024/4;
    while(rp!=wp && budget--) {
        uint32_t header,value; memcpy(&header,c->vram+base+rp,4); rp=(rp+4)&mask;
        c->ring_packets++;
        if(header==0x168f0000) continue;
        assert((header&0xffff0000)==0x16800000);
        memcpy(&value,c->vram+base+rp,4); rp=(rp+4)&mask;
        unsigned reg=header&65535; assert(reg>=0x8200 && reg<0x8600);
        memcpy(c->mmio+reg,&value,4); chip_trace(c,3,reg,value);
        if(c->log && c->log_n+2<=c->log_cap) { c->log[c->log_n++]=reg; c->log[c->log_n++]=value; }
        if(reg==0x823c) chip_execute(c);
    }
    assert(rp==wp); memcpy(c->mmio+0x85c8,&wp,4);
}
static void chip_write(void *ctx,uint32_t off,unsigned width,uint32_t value)
{
    struct sis_chip *c=ctx; assert(off+width/8<=65536); c->writes++;
    chip_trace(c,1,off,value); memcpy(c->mmio+off,&value,width/8);
    if(off==0x85c4 && !c->hang) {
        if(c->indexed[0x44/2][0x26]&0x40) chip_consume(c,value);
        else memcpy(c->mmio+0x85c8,&value,4);
    }
    if(off==0x8240 && (c->device==0x300 || c->device==0x5300 || c->device==0x6300)) chip_execute(c);
}
static unsigned chip_block(uint16_t port)
{
    if(port>=SIS_TEST_IO && port<SIS_TEST_IO+128) return (port-SIS_TEST_IO)/2;
    switch(port & ~1u) {
    case 0x3c4: return 0x44/2;
    case 0x3d4: case 0x3b4: return 0x54/2;
    case 0x3ce: return 0x4e/2;
    case 0x3c0: return 0x40/2;
    default: return 63;
    }
}
/* Main register banks include offsets through 7fh. */
static uint8_t chip_in(void *ctx,uint16_t port)
{
    struct sis_chip *c=ctx;
    if(port==SIS_TEST_IO+0x5a || port==0x3da || port==0x3ba)
        return c->retrace_stuck ? c->retrace_value : (++c->status_phase&1) ? 9 : 0;
    if(port==SIS_TEST_IO+0x4c || port==0x3cc) return 1;
    unsigned block=chip_block(port);
    if(block<63) {
        if(!(port&1)) return c->index[block];
        if(block==0x22 && c->index[block]==5) return c->indexed[block][5]==0x86 ? 0xa1 : 0;
        return c->indexed[block][c->index[block]];
    }
    return c->ports[port&255];
}
static void chip_out(void *ctx,uint16_t port,uint8_t value)
{
    struct sis_chip *c=ctx; c->writes++; chip_trace(c,2,port,value);
    unsigned block=chip_block(port);
    if(block<63) {
        if(!(port&1)) c->index[block]=value;
        else {
            c->indexed[block][c->index[block]]=value;
            if(block==0x44/2 && c->index[block]==0x26 && (value&1)) memset(c->mmio+0x85c8,0,4);
        }
    } else c->ports[port&255]=value;
}
static uint64_t chip_now(void *ctx) { struct sis_chip *c=ctx; c->now+=100; return c->now; }
static void chip_delay(void *ctx,unsigned us) { struct sis_chip *c=ctx; c->now+=us; }
static int chip_rom(void *ctx,uint8_t *out,unsigned n)
{
    struct sis_chip *c=ctx;
    if(!c->rom_present) return -19;
    if(n>sizeof(c->rom)) return -22;
    memcpy(out,c->rom,n); return 0;
}
static int chip_config(void *ctx,unsigned off,uint32_t *out)
{
    struct sis_chip *c=ctx; *out=0;
    if(off==0) *out=(uint32_t)c->device<<16|0x1039;
    else if(off==0x10) *out=SIS_TEST_FB;
    else if(off==0x14) *out=SIS_TEST_MMIO;
    else if(off==0x18) *out=SIS_TEST_IO|1;
    return 0;
}
static int chip_pci_at(void *ctx,unsigned index,struct xddx_pci_function *out)
{
    (void)ctx;
    if(index) return -2;
    *out=(struct xddx_pci_function){.vendor_id=0x1039,.device_id=0x0630,.device_class=0x060000};
    return 0;
}
static int chip_pci_read(void *ctx,uint8_t bus,uint8_t dev,uint8_t fn,unsigned off,uint32_t *out)
{
    struct sis_chip *c=ctx; (void)bus;(void)dev;(void)fn; *out=c->bridge_config[off/4];
    if(off==0) *out=0x06301039;
    if(off==0x64 && c->device==0x6325) *out=0xa0;
    if(off==0x60) *out=0xb0000000u; /* UMA enabled, 16 MiB (bits 6:4 == 3). */
    return 0;
}
static int chip_pci_write(void *ctx,uint8_t bus,uint8_t dev,uint8_t fn,unsigned off,unsigned width,uint32_t value)
{
    struct sis_chip *c=ctx; assert(!bus && !dev && !fn && width==32 && (off==0x50 || off==0xa0));
    c->bridge_config[off/4]=value; chip_trace(c,4,off,value); return 0;
}
static void chip_log(void *ctx,const char *fmt,va_list ap)
{ (void)ctx; if(getenv("SIS_DDX_VERBOSE")) vfprintf(stderr,fmt,ap); }
static void chip_init(struct sis_chip *c,uint16_t device)
{
    memset(c,0,sizeof(*c)); c->device=device;
    c->vram=calloc(1,SIS_TEST_VRAM); assert(c->vram);
    uint8_t *sr=c->indexed[0x44/2];
    sr[0x14]=device==0x300 || device==0x6300 || device==0x5300 ? 0x8f : 0x40;
    sr[0x28]=0x6e; sr[0x29]=0x0f; sr[0x3a]=0x30;
    c->indexed[0x54/2][0x34]=3;
    c->indexed[0x54/2][0x79]=0x40;
    c->digest=1469598103934665603ull;
}
static struct xddx_services chip_services(struct sis_chip *c)
{
    return (struct xddx_services){.ctx=c,.map=chip_map,.unmap=chip_unmap,.reg_read=chip_read,.reg_write=chip_write,
        .port_in=chip_in,.port_out=chip_out,.now_us=chip_now,.delay_us=chip_delay,.alloc=chip_alloc,.free=chip_free,
        .rom=chip_rom,.config_read=chip_config,.pci_at=chip_pci_at,.pci_read=chip_pci_read,.pci_write=chip_pci_write,.log=chip_log};
}
#endif
