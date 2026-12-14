/* Trident DDX register fixture; generic VGA/DAC access derived from the
 * existing ViRGE host fixture. Chip MMIO behavior follows the Trident DDX.
 * Test double only, not silicon evidence. SPDX-License-Identifier: MIT */
#ifndef CIUKI_TRIDENT_DDX_MODEL_H
#define CIUKI_TRIDENT_DDX_MODEL_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "trident_port.h"
#define CHIP_BAR0 0xe0000000u
#define CHIP_BAR1 0xf0000000u
struct chip {
    uint16_t device;
    uint8_t misc, enable, feature, sr_index, cr_index, gr_index, ar_index;
    uint8_t sr[256], cr[256], gr[256], ar[32], dac[768], dac_mask, dac_read, dac_write;
    unsigned dac_read_phase, dac_write_phase, st01_reads;
    bool ar_data, no_retrace, hang_engine, bad_access, bad_map, fail_map, freeze_clock;
    uint32_t mmio[0x20000/4];
    uint8_t *vram, *regwin, vga[0x10000];
    uint32_t pattern[2]; unsigned pattern_at;
    unsigned vram_bytes, live_allocs, maps[3], unmaps[3], writes, commands;
    unsigned fail_alloc, allocations;
    uint64_t now_us, digest;
};
static void trace(struct chip *c, unsigned at, unsigned width, uint32_t value)
{
    c->writes++;
    uint32_t words[] = {at, width, value};
    for (unsigned i=0;i<sizeof(words);i++) { c->digest ^= ((uint8_t*)words)[i]; c->digest *= 1099511628211ull; }
}
static uint8_t chip_status1(struct chip *c)
{
    c->st01_reads++;
    c->ar_data = false;
    if (c->no_retrace) return 0;
    return (c->st01_reads / 3) & 1 ? 0x09 : 0x00;
}
static uint8_t chip_vga_read(struct chip *c, unsigned port)
{
    unsigned crtc = (c->misc & 1) ? 0x3D4 : 0x3B4;
    port &= ~0x8000u;
    switch (port) {
    case 0x3C0: return c->ar_index;
    case 0x3C1: return c->ar[c->ar_index & 31];
    case 0x3C2: return 0x10;
    case 0x3C3: return c->enable;
    case 0x3C4: return c->sr_index;
    case 0x3C5: return c->sr_index == 0x0e ? c->sr[c->sr_index] ^ 2 : c->sr[c->sr_index];
    case 0x3C6: return c->dac_mask;
    case 0x3C7: return 0;
    case 0x3C8: return c->dac_write;
    case 0x3C9: {
        uint8_t v = c->dac[c->dac_read * 3 + c->dac_read_phase];
        if (++c->dac_read_phase == 3) { c->dac_read_phase = 0; c->dac_read++; }
        return v;
    }
    case 0x3CA: return c->feature;
    case 0x3CC: return c->misc;
    case 0x3CE: return c->gr_index;
    case 0x3CF: return c->gr[c->gr_index];
    default:
        if (port == crtc) return c->cr_index;
        if (port == crtc + 1) {
            return c->cr[c->cr_index];
        }
        if (port == crtc + 6) return chip_status1(c);
        c->bad_access = true;
        return 0xff;
    }
}
static void chip_vga_write(struct chip *c, unsigned port, uint8_t v)
{
    unsigned crtc = (c->misc & 1) ? 0x3D4 : 0x3B4;
    port &= ~0x8000u;
    switch (port) {
    case 0x3C0:
        if (!c->ar_data) c->ar_index = v; else c->ar[c->ar_index & 31] = v;
        c->ar_data = !c->ar_data;
        break;
    case 0x3C2: c->misc = v; break;
    case 0x3C3: c->enable = v; break;
    case 0x3C4: c->sr_index = v; break;
    case 0x3C5: c->sr[c->sr_index] = c->sr_index == 0x0e ? v ^ 2 : v; break;
    case 0x3C6: c->dac_mask = v; break;
    case 0x3C7: c->dac_read = v; c->dac_read_phase = 0; break;
    case 0x3C8: c->dac_write = v; c->dac_write_phase = 0; break;
    case 0x3C9:
        c->dac[c->dac_write * 3 + c->dac_write_phase] = v;
        if (++c->dac_write_phase == 3) { c->dac_write_phase = 0; c->dac_write++; }
        break;
    case 0x3CE: c->gr_index = v; break;
    case 0x3CF: c->gr[c->gr_index] = v; break;
    default:
        if (port == crtc) c->cr_index = v;
        else if (port == crtc + 1) {
            c->cr[c->cr_index] = v;
        } else if (port == crtc + 6) c->feature = v;
        else c->bad_access = true;
    }
}

static uint32_t pixel_read(struct chip *c, unsigned x, unsigned y, unsigned pitch, unsigned cpp)
{
    uint64_t at=(uint64_t)y*pitch+(uint64_t)x*cpp;
    if(at+cpp>c->vram_bytes) { c->bad_access=true; return 0; }
    uint32_t p=0; memcpy(&p,c->vram+at,cpp); return p;
}
static void pixel_write(struct chip *c, unsigned x, unsigned y, unsigned pitch, unsigned cpp, uint32_t p)
{
    uint64_t at=(uint64_t)y*pitch+(uint64_t)x*cpp;
    if(at+cpp>c->vram_bytes) { c->bad_access=true; return; }
    memcpy(c->vram+at,&p,cpp);
}
static void chip_execute(struct chip *c, bool blade)
{
    uint32_t cmd=c->mmio[(blade?0x2144:0x2128)/4];
    unsigned dx,dy,sx,sy,w,h,cpp,pitch,rop;
    bool copy,pat; int xdir=1,ydir=1;
    if(blade) {
        uint32_t format=c->mmio[0x21b8/4];
        cpp=(format>>29)==0?1:(format>>29)==2?4:2;
        pitch=((format>>20)&0x1ff)*8*cpp;
        dx=c->mmio[0x2108/4]&0xfff; dy=(c->mmio[0x2108/4]>>16)&0xfff;
        unsigned ex=c->mmio[0x210c/4]&0xfff,ey=(c->mmio[0x210c/4]>>16)&0xfff;
        if(cmd&2) xdir=ydir=-1;
        w=(unsigned)(xdir*((int)ex-(int)dx)+1); h=(unsigned)(ydir*((int)ey-(int)dy)+1);
        sx=c->mmio[0x2100/4]&0xfff; sy=(c->mmio[0x2100/4]>>16)&0xfff;
        copy=(cmd>>29)==7; pat=(cmd&0x7000)==0x7000; rop=c->mmio[0x2148/4]&255;
    } else {
        bool xp4=c->device==0x2100 || c->device==0x2200;
        unsigned operation=((uint8_t*)c->mmio)[0x2125]&3;
        cpp=operation==0?1:operation==1?2:4;
        if(xp4) cpp=((c->mmio[0x2124/4]>>8)&3)==0?1:((c->mmio[0x2124/4]>>8)&3)==1?2:4;
        pitch=c->mmio[0x2150/4]>>18;
        dx=c->mmio[0x2138/4]>>16; dy=c->mmio[0x2138/4]&0xffff;
        sx=c->mmio[0x213c/4]>>16; sy=c->mmio[0x213c/4]&0xffff;
        w=c->mmio[0x2140/4]>>16; h=c->mmio[0x2140/4]&0xffff;
        if(cmd&0x200)xdir=-1; if(cmd&0x100)ydir=-1;
        copy=(cmd&4)!=0; pat=(cmd&0x20)!=0;
        rop=((uint8_t*)c->mmio)[0x2127];
    }
    if(w>4096 || h>4096 || !pitch) { c->bad_access=true; return; }
    for(unsigned j=0;j<h;j++)for(unsigned i=0;i<w;i++) {
        unsigned x=(unsigned)((int)dx+xdir*(int)i),y=(unsigned)((int)dy+ydir*(int)j);
        if(blade && (cmd&1u)) {
            uint32_t lo=c->mmio[0x2154/4],hi=c->mmio[0x2158/4];
            if(x<(lo&0xfffu) || x>(hi&0xfffu) || y<((lo>>16)&0xfffu) || y>((hi>>16)&0xfffu))continue;
        }
        uint32_t src=copy?pixel_read(c,(unsigned)((int)sx+xdir*(int)i),(unsigned)((int)sy+ydir*(int)j),pitch,cpp):c->mmio[(blade?0x2160:0x2158)/4];
        if(pat) {
            uint32_t word=blade?c->pattern[(y&7)/4]:c->mmio[(0x2180+((y&7)/4)*4)/4];
            bool bit=(word>>((y&3)*8+7-(x&7)))&1;
            src=c->mmio[(blade?(bit?0x2174:0x2178):(bit?0x2158:0x215c))/4];
        }
        /* The production entry points request GXcopy, whose ROP is either S or P. */
        if(rop!=0xcc && rop!=0xf0) { c->bad_access=true; return; }
        pixel_write(c,x,y,pitch,cpp,src);
    }
}
static uint32_t chip_reg_read(void *ctx, uint32_t at, unsigned width)
{
    struct chip *c = ctx; c->now_us++;
    if ((at >= 0x3b0 && at < 0x3e0) || (at >= 0x83b0 && at < 0x83e0)) {
        uint32_t v = chip_vga_read(c, at);
        if (width == 16) v |= (uint32_t)chip_vga_read(c, at+1)<<8;
        return v;
    }
    if (at == 0x2120) return c->hang_engine ? (width == 8 ? 0x80 : 0xfa800000u) : 0;
    uint32_t v = 0;
    if (at > 0x20000-width/8) { c->bad_access=true; return ~0u; }
    memcpy(&v, (uint8_t*)c->mmio+at, width/8); return v;
}
static void chip_reg_write(void *ctx, uint32_t at, unsigned width, uint32_t v)
{
    struct chip *c = ctx; c->now_us++; trace(c,at,width,v);
    if ((at >= 0x3b0 && at < 0x3e0) || (at >= 0x83b0 && at < 0x83e0)) {
        chip_vga_write(c,at,(uint8_t)v);
        if (width == 16) chip_vga_write(c,at+1,(uint8_t)(v>>8));
        return;
    }
    if (at > 0x20000-width/8) { c->bad_access=true; return; }
    memcpy((uint8_t*)c->mmio+at,&v,width/8);
    if(at==0x216c && (v&0x10000000u)) c->pattern_at=0;
    if(at==0x2170) c->pattern[c->pattern_at++&1]=v;
    bool blade=c->device!=0x9910 && c->device!=0x8820 && c->device!=0x2100 && c->device!=0x2200;
    if ((blade && at == 0x210c) || (!blade && at == 0x2124)) { c->commands++; chip_execute(c,blade); }
}
static uint8_t chip_port_in(void *ctx, uint16_t at)
{ struct chip *c=ctx; c->now_us++; return chip_vga_read(c,at); }
static void chip_port_out(void *ctx, uint16_t at, uint8_t v)
{ struct chip *c=ctx; c->now_us++; trace(c,at,8,v); chip_vga_write(c,at,v); }
static int chip_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    struct chip *c=ctx;
    if (c->fail_map) return -12;
    if (kind==XDDX_MAP_REGISTERS && physical==CHIP_BAR1 && (bytes==0x10000 || bytes==0x20000)) *out=c->regwin;
    else if (kind==XDDX_MAP_FRAMEBUFFER && physical==CHIP_BAR0 && bytes==c->vram_bytes) *out=c->vram;
    else if (kind==XDDX_MAP_VGA && physical==0xa0000 && bytes==0x10000) *out=c->vga;
    else { fprintf(stderr,"map kind=%u phys=%llx bytes=%x\n",kind,(unsigned long long)physical,bytes); c->bad_map=true; return -22; }
    c->maps[kind]++; return 0;
}
static void chip_unmap(void *ctx, enum xddx_map_kind kind, void *memory, uint32_t bytes)
{ struct chip *c=ctx; c->unmaps[kind]++; (void)memory; (void)bytes; }
static void chip_delay(void *ctx, unsigned us) { ((struct chip*)ctx)->now_us+=us; }
static uint64_t chip_now(void *ctx) { struct chip *c=ctx; return c->freeze_clock?0:++c->now_us; }
static void *chip_alloc(void *ctx, size_t size)
{
    struct chip *c=ctx; if (++c->allocations==c->fail_alloc) return NULL;
    void *p=malloc(size); if(p)c->live_allocs++; return p;
}
static void chip_free(void *ctx, void *p, size_t size)
{ struct chip *c=ctx; (void)size; if(p)c->live_allocs--; free(p); }
static void chip_init(struct chip *c, uint16_t device)
{
    memset(c,0,sizeof(*c)); c->device=device; c->vram_bytes=4u<<20;
    c->vram=calloc(1,c->vram_bytes+4096); c->regwin=calloc(1,0x20000);
    if(!c->vram || !c->regwin) abort();
    memset(c->vram+c->vram_bytes,0xa5,4096);
    c->cr[0x11]=0x80; c->misc=0xef; c->enable=1; c->sr[0]=3; c->sr[1]=1;
    c->cr[0x1f]=0x0f; c->cr[0x60]=4; /* 4/8 MiB straps: XP5 differs */
    if(device==0x2200) { free(c->vram); c->vram_bytes=8u<<20; c->vram=calloc(1,c->vram_bytes+4096); memset(c->vram+c->vram_bytes,0xa5,4096); }
    c->gr[0x42]=0x80; c->gr[0x52]=0x30; /* TFT, 1024x768, CRT initially active */
    c->sr[0x16]=0x40; c->sr[0x17]=0x10;
    c->ar[0x10]=0x41; c->ar_index=0x20; c->dac_mask=0xff;
    c->digest=1469598103934665603ull;
}
static struct xddx_services chip_services(struct chip *c)
{
    return (struct xddx_services){.ctx=c,.map=chip_map,.unmap=chip_unmap,
        .reg_read=chip_reg_read,.reg_write=chip_reg_write,.port_in=chip_port_in,.port_out=chip_port_out,
        .delay_us=chip_delay,.now_us=chip_now,.alloc=chip_alloc,.free=chip_free};
}
static void chip_free_all(struct chip *c) { free(c->vram); free(c->regwin); }
#endif
