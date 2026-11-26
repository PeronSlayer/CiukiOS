/* GD5446 replay of QEMU v9.2.0 hw/display/cirrus_vga.c, with additional
 * Laguna storage for its upstream sequences. This is a host model, not
 * qualification of a guest or board. SPDX-License-Identifier: MIT */
#ifndef CIRRUS_DDX_MODEL_H
#define CIRRUS_DDX_MODEL_H
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cirrus_port.h"
#define CIR_FB 0xe0000000u
#define CIR_REG 0xe1000000u
#define CIR_VRAM (4u << 20)
struct cir_model {
    uint8_t sr[256], cr[256], gr[256], ar[32], dac[768], hidden_palette[48];
    uint8_t si, ci, gi, ai, misc, mask, hdr, hidden_lock;
    bool attr_data;
    unsigned dr, dw, dp, wp, cursor_x, cursor_y;
    uint8_t *vram, regs[0x4000], vga[0x10000];
    unsigned live, allocations, maps[3], unmaps[3], starts, reads, writes, delays, status_reads;
    unsigned fail_alloc, fail_map;
    uint32_t host_words[512];
    unsigned host_count;
    uint64_t now, digest;
    bool hang, bad, laguna, freeze_clock;
    char log[256];
};
static void cm_trace(struct cir_model *c, unsigned port, unsigned v)
{
    c->writes++;
    for (unsigned i=0;i<4;i++) { c->digest ^= (port >> (8*i)) & 255; c->digest *= 1099511628211ull; }
    c->digest ^= v; c->digest *= 1099511628211ull;
}
static unsigned cm_gr_value(struct cir_model *c, unsigned at, unsigned n)
{ unsigned v=0; for (unsigned b=0;b<n;b++) v |= (unsigned)c->gr[at+b] << (8*b); return v; }
static void cm_blit(struct cir_model *c)
{
    c->starts++;
    if (c->hang) { c->gr[0x31] |= 3; return; }
    unsigned w=cm_gr_value(c,0x20,2)+1, h=cm_gr_value(c,0x22,2)+1;
    unsigned dp=cm_gr_value(c,0x24,2), sp=cm_gr_value(c,0x26,2), mode=c->gr[0x30];
    int64_t dst=cm_gr_value(c,0x28,3), src=cm_gr_value(c,0x2c,3);
    unsigned bytes=((mode>>4)&3)+1;
    int dir=(mode&1)?-1:1;
    const unsigned colors[4]={1,0x11,0x13,0x15};
    if (mode & 0x0e) { c->bad=true; return; }
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
        int64_t d=dst+dir*((int64_t)y*dp+x), s=src+dir*((int64_t)y*sp+x);
        if (d<0 || d>=CIR_VRAM || s<0 || s>=CIR_VRAM) { c->bad=true; return; }
        uint8_t value=(mode&0xc0)==0xc0 ? c->gr[colors[x%bytes]] : c->vram[s];
        if (c->gr[0x32]!=0x0d) { c->bad=true; return; }
        c->vram[d]=value;
    }
    c->gr[0x31] &= (uint8_t)~3u;
}
static void cm_gr_write(struct cir_model *c, unsigned i, uint8_t v)
{
    uint8_t old=c->gr[i];
    if (i==0x21 || i==0x23 || i==0x25 || i==0x27) v &= 0x1f;
    if (i==0x2a || i==0x2e) v &= 0x3f;
    c->gr[i]=v;
    if (i==0x31) {
        if ((old&4) && !(v&4) && !c->hang) c->gr[i]=0;
        else if (!(old&2) && (v&2)) cm_blit(c);
    } else if (i==0x2a && (c->gr[0x31]&0x80)) cm_blit(c);
}
static uint8_t cm_gr_read(struct cir_model *c, unsigned i)
{
    if (i==0x31) { c->status_reads++; if (c->hang) return 3; }
    return c->gr[i];
}
static uint8_t cm_in(void *ctx, uint16_t p)
{
    struct cir_model *c=ctx; c->reads++; c->now++;
    switch (p) {
    case 0x3c0: return c->ai;
    case 0x3c1: return c->ar[c->ai&31];
    case 0x3c2: return 0x10;
    case 0x3c3: return 1;
    case 0x3c4: return c->si;
    case 0x3c5:
        if ((c->si&31)==0x10) return c->sr[0x10];
        if ((c->si&31)==0x11) return c->sr[0x11];
        return c->sr[c->si];
    case 0x3c6: if (++c->hidden_lock==5) { c->hidden_lock=0; return c->hdr; } return c->mask;
    case 0x3c7: return 0;
    case 0x3c8: c->hidden_lock=0; return (uint8_t)c->dw;
    case 0x3c9: {
        uint8_t v=(c->sr[0x12]&2)?c->hidden_palette[(c->dr&15)*3+c->dp]:c->dac[c->dr*3+c->dp];
        if (++c->dp==3) { c->dp=0;c->dr=(c->dr+1)&255; } return v;
    }
    case 0x3cc: return c->misc;
    case 0x3ce: return c->gi;
    case 0x3cf: return cm_gr_read(c,c->gi);
    case 0x3b4: case 0x3d4: return c->ci;
    case 0x3b5: case 0x3d5: return c->cr[c->ci];
    case 0x3ba: case 0x3da: c->attr_data=false; return (uint8_t)((c->reads&1)?9:0);
    case 0x3ca: return 0;
    default: c->bad=true; return 255;
    }
}
static void cm_out(void *ctx, uint16_t p, uint8_t v)
{
    struct cir_model *c=ctx;c->now++;cm_trace(c,p,v);
    switch (p) {
    case 0x3c0: if (!c->attr_data) c->ai=v; else c->ar[c->ai&31]=v; c->attr_data=!c->attr_data;break;
    case 0x3c2: c->misc=v;break;
    case 0x3c3: break;
    case 0x3c4: c->si=v;break;
    case 0x3c5:
        if (c->si==6) c->sr[6]=(v&0x17)==0x12?0x12:0x0f;
        else if (c->si==0x17 && !c->laguna) c->sr[0x17]=(c->sr[0x17]&0x38)|(v&0xc7);
        else if ((c->si&31)==0x10) { c->sr[0x10]=v;c->cursor_x=(unsigned)v*8+(c->si>>5); }
        else if ((c->si&31)==0x11) { c->sr[0x11]=v;c->cursor_y=(unsigned)v*8+(c->si>>5); }
        else c->sr[c->si]=v;
        break;
    case 0x3c6: if(c->hidden_lock==4)c->hdr=v;else c->mask=v;c->hidden_lock=0;break;
    case 0x3c7: c->dr=v;c->dp=0;c->hidden_lock=0;break;
    case 0x3c8: c->dw=v;c->wp=0;c->hidden_lock=0;break;
    case 0x3c9:
        if(c->sr[0x12]&2)c->hidden_palette[(c->dw&15)*3+c->wp]=v;
        else c->dac[c->dw*3+c->wp]=v;
        if(++c->wp==3){c->wp=0;c->dw=(c->dw+1)&255;}break;
    case 0x3ce:c->gi=v;break;
    case 0x3cf:cm_gr_write(c,c->gi,v);break;
    case 0x3b4:case 0x3d4:c->ci=v;break;
    case 0x3b5:case 0x3d5:c->cr[c->ci]=v;break;
    case 0x3ba:case 0x3da:break;
    default:c->bad=true;break;
    }
}
/* QEMU MMIO byte aliases, independently decoded to the graphics registers. */
static unsigned cm_blt_index(unsigned at)
{
    static const uint8_t offsets[0x22]={0,0x10,0x12,0x14,1,0x11,0x13,0x15,
        0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x28,0x29,0x2a,255,
        0x2c,0x2d,0x2e,0x2f,0x30,255,0x32,0x33,0x34,0x35,255,255,0x38,0x39};
    return at==0x40?0x31:at<sizeof(offsets)?offsets[at]:255;
}
static uint32_t cm_reg_read(void *ctx,uint32_t at,unsigned width)
{
    struct cir_model *c=ctx;uint32_t v=0;
    if(at+width/8>sizeof(c->regs)){c->bad=true;return ~0u;}
    if(c->laguna){
        if(at<0x80 && !(at&3) && width==8)return c->cr[at/4];
        if(at==0x404)return c->hang?0:255;
        if(at==0x400)return c->hang?7:0;
        memcpy(&v,c->regs+at,width/8);return v;
    }
    for(unsigned b=0;b<width/8;b++) {
        unsigned p=at+b;
        unsigned i=cm_blt_index(p>=0x100?p-0x100:0xffff);
        uint8_t value=p<0x20?cm_in(c,(uint16_t)(p+0x3c0)):i!=255?cm_gr_read(c,i):0;
        v|=(uint32_t)value<<(b*8);
    }
    c->now++;return v;
}
static void cm_laguna_blit(struct cir_model *c,uint32_t extents)
{
    uint32_t dest=0,source=0,color=0;uint16_t mode=0,format=0;
    memcpy(&dest,c->regs+0x520,4);memcpy(&source,c->regs+0x540,4);
    memcpy(&mode,c->regs+0x586,2);memcpy(&color,c->regs+0x5e4,4);memcpy(&format,c->regs+0xc0,2);
    unsigned bytes=(format&0x3000)?((format&0x3000)>>12)+1:1;
    unsigned pitch=((unsigned)c->cr[0x13] | (unsigned)(c->cr[0x1b]&0x10)<<4 | (unsigned)(c->cr[0x1d]&1)<<9)*8;
    int direction=(mode&0x8000)?-1:1;
    for(unsigned y=0;y<(extents>>16);y++)for(unsigned x=0;x<(extents&0xffff);x++){
        int64_t d=((int)(dest>>16)+direction*(int)y)*(int64_t)pitch+((dest&0xffff)+x)*bytes;
        int64_t s=((int)(source>>16)+direction*(int)y)*(int64_t)pitch+((source&0xffff)+x)*bytes;
        if(d<0 || d+bytes>CIR_VRAM || s<0 || s+bytes>CIR_VRAM){c->bad=true;return;}
        if((mode&0x70)==0x70)memcpy(c->vram+d,&color,bytes);
        else for(unsigned b=0;b<bytes;b++)c->vram[d+b]=c->vram[s+b];
    }
}
static void cm_reg_write(void *ctx,uint32_t at,unsigned width,uint32_t value)
{
    struct cir_model *c=ctx;
    if(at+width/8>sizeof(c->regs)){c->bad=true;return;}
    if(c->laguna){
        if(at<0x80 && !(at&3) && width==8){c->cr[at/4]=(uint8_t)value;cm_trace(c,at,value);return;}
        memcpy(c->regs+at,&value,width/8);cm_trace(c,at,value);
        if(at==0x800 && width==32){
            if(c->host_count<512)c->host_words[c->host_count++]=value;
            else c->bad=true;
        }
        if(at==0x700 && width==32 && !c->hang)cm_laguna_blit(c,value);
        return;
    }
    for(unsigned b=0;b<width/8;b++) {
        unsigned p=at+b;uint8_t v=(uint8_t)(value>>(8*b));
        unsigned i=cm_blt_index(p>=0x100?p-0x100:0xffff);
        if(p<0x20)cm_out(c,(uint16_t)(p+0x3c0),v);
        else if(i!=255){cm_trace(c,0x10000+p,v);cm_gr_write(c,i,v);}
    }
}
static int cm_map(void *ctx,enum xddx_map_kind k,uint64_t phys,uint32_t n,void **out)
{
    struct cir_model *c=ctx;*out=NULL;
    if(c->fail_map && --c->fail_map==0)return -12;
    if(k==XDDX_MAP_FRAMEBUFFER && phys==CIR_FB && n<=CIR_VRAM)*out=c->vram;
    else if(k==XDDX_MAP_REGISTERS && phys==CIR_REG && n<=sizeof(c->regs))*out=c->regs;
    else if(k==XDDX_MAP_VGA && phys==0xa0000 && n==sizeof(c->vga))*out=c->vga;
    else {c->bad=true;return -22;}
    c->maps[k]++;return 0;
}
static void cm_unmap(void *ctx,enum xddx_map_kind k,void *p,uint32_t n)
{struct cir_model *c=ctx;(void)p;(void)n;c->unmaps[k]++;}
static void *cm_alloc(void *ctx,size_t n)
{struct cir_model *c=ctx;c->allocations++;if(c->fail_alloc && --c->fail_alloc==0)return NULL;void *p=calloc(1,n);if(p)c->live++;return p;}
static void cm_free(void *ctx,void *p,size_t n)
{struct cir_model *c=ctx;(void)n;assert(c->live);c->live--;free(p);}
static uint64_t cm_now(void *ctx){struct cir_model *c=ctx;if(c->freeze_clock)return 0;c->now+=1000;return c->now;}
static void cm_delay(void *ctx,unsigned us){struct cir_model *c=ctx;c->now+=us;c->delays++;}
static void cm_log(void *ctx,const char *f,va_list a){struct cir_model *c=ctx;vsnprintf(c->log,sizeof(c->log),f,a);}
static struct xddx_services cm_services(struct cir_model *c)
{
    return (struct xddx_services){.ctx=c,.map=cm_map,.unmap=cm_unmap,.reg_read=cm_reg_read,.reg_write=cm_reg_write,
        .port_in=cm_in,.port_out=cm_out,.alloc=cm_alloc,.free=cm_free,.now_us=cm_now,.delay_us=cm_delay,.log=cm_log};
}
static struct xddx_pci cm_pci(unsigned device,bool mmio)
{
    bool lg=device>=0xd0;
    struct xddx_pci p={.vendor=0x1013,.device=(uint16_t)device,.bar0=CIR_FB,.primary=true};
    p.bar[0]=CIR_FB;p.bar_bytes[0]=CIR_VRAM;
    if(mmio || lg){p.bar[1]=CIR_REG;p.bar_bytes[1]=0x4000;}
    if(lg && device!=0xd6){p.bar0=CIR_REG;p.bar[0]=CIR_REG;p.bar_bytes[0]=0x4000;p.bar[1]=CIR_FB;p.bar_bytes[1]=CIR_VRAM;}
    return p;
}
static void cm_init(struct cir_model *c,unsigned device)
{
    memset(c,0,sizeof(*c));c->vram=calloc(1,CIR_VRAM);assert(c->vram);
    c->misc=1;c->mask=255;c->sr[6]=0x12;
    /* QEMU cirrus_reset: 4 MiB, 64-bit memory config, PCI, MCLK. */
    c->sr[0x0f]=0x98;c->sr[0x17]=0x20;c->sr[0x1f]=0x2d;c->sr[0x15]=4;c->gr[0x18]=0x0f;
    c->cr[0x27]=0xb8;c->laguna=device>=0xd0;c->sr[0x14]=3;
    c->cr[1]=79;c->cr[0x12]=0xdf;c->cr[7]=2;c->cr[0x13]=80;c->sr[7]=1;
    c->digest=1469598103934665603ull;
}
#endif
