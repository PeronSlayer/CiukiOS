/* SPDX-License-Identifier: MIT
 * Independent decoder for Linux PM4 output. It models private memory and
 * validates packet boundaries; it does not model silicon raster precision. */
#ifndef TEST_MESA_R128_MOCK_H
#define TEST_MESA_R128_MOCK_H
#include "ciuki_mesa.h"
#include "src/kernel/drivers/video/rage128/mesa_drm.h"
#include "src/kernel/drivers/video/rage128/mesa_cce.h"
#include "sdk/mesa/drivers/r128/wire.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
struct mock {
    struct r128_mesa *drm;
    unsigned char *memory,*depth_pixels;
    struct r128_mesa_config config;
    uint32_t dma_gpu;
    unsigned depth_clears;
    unsigned allocations,submits,draws,indexed,blits,clears,swaps,spans,presents;
    uint64_t uploaded;
    uint32_t registers[0x2000/4];
    int stuck,fail_submit;
    /* fx-legacydrm round 3: r128_mesa_present's original swap into a leased
     * scanout (card offset present_at, pitch present_pitch bytes). */
    int presenting;uint32_t present_at,present_pitch;
    /* fx-gpuhist round 24: r128_mesa_present_rects, the windowed swap: the
     * original swap's packet per visible box, from the private front or back
     * plane to the leased scanout (present_at, present_pitch), each box
     * inside the plane and the scanout's pitch. */
    int windowing;unsigned window_blits;
    uint32_t swap_source,swap_destination; /* fx-d3d89 round 2: the last swap blit's planes */
    unsigned getparams;uint32_t irq_answer;
    struct cm_r128_wire *saved;
    unsigned saved_command,saved_bytes;
    /* fx-legacydrm round 5 (L.10): a flip client. The ring may program
     * CRTC_OFFSET (r128_cce_dispatch_flip); every draw and colour clear must
     * target the plane the CRTC does not show. */
    int flip_allowed;
    unsigned flips_seen,crtc_reads,crtc_writes,shown_draws[2];
};
static struct r128_mesa_config layout(void) {
    return (struct r128_mesa_config){.chipset=0x5046,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x101000,.back=0x22f000,.depth=0x35d000,
        .color_pitch=2560,.depth_pitch=2560,.texture=0x490000,.texture_bytes=0xb6f000,.dma_first=0x48b000};
}
static void *allocate(void *ctx,size_t n) { struct mock *m=ctx;void *p=calloc(1,n);if(p) m->allocations++;return p; }
static void deallocate(void *ctx,void *p) { struct mock *m=ctx;if(p) { assert(m->allocations);m->allocations--;free(p); } }
static unsigned stride(uint32_t fmt) { return 4+!!(fmt&1u)+!!(fmt&0x40u)+2*!!(fmt&0x80u)+2*!!(fmt&0x100u); }
static void decode(struct mock *m,const uint32_t *p,unsigned count,const unsigned char *vertices,unsigned bytes,unsigned recursion) {
    assert(recursion<2);
    for(unsigned at=0;at<count;) {
        uint32_t header=p[at++];unsigned kind=header>>30,n=0;
        if(kind==2) { assert(header==0x80000000u);continue; }
        if(kind==1) {
            assert(count-at>=2);unsigned r0=header&0x7ffu,r1=(header>>11)&0x7ffu;
            m->registers[r0]=p[at++];m->registers[r1]=p[at++];continue;
        }
        n=((header>>16)&0x3fffu)+1;assert(n<=count-at);
        if(kind==0) {
            unsigned reg=(header&0x7ffu)*4;assert(reg+4*n<=sizeof(m->registers));
            /* no scanout/page-flip programming, except a flip client's
             * CRTC_OFFSET (fx-legacydrm round 5); CNTL only by MMIO */
            assert((reg!=0x224 || (m->flip_allowed && n==1)) && reg!=0x228);
            if(reg==0x224) {
                assert(p[at]==m->config.front || p[at]==m->config.back);
                assert(at>=3 && p[at-3]==(0x00000000u|(0x1720u/4u)) && p[at-2]==1u); /* R128_WAIT_UNTIL_PAGE_FLIPPED first */
                m->flips_seen++;
            }
            if(reg==0x738) { /* IW_INDOFF / IW_INDSIZE */
                assert(n==2 && !recursion && p[at]>=(m->dma_gpu?m->dma_gpu:m->config.dma_first));
                unsigned offset=p[at]-(m->dma_gpu?m->dma_gpu:m->config.dma_first);
                assert(offset<=bytes && p[at+1]<=(bytes-offset)/4);
                decode(m,(const void *)(vertices+offset),p[at+1],vertices,bytes,recursion+1);
            } else for(unsigned i=0;i<n;i++) m->registers[reg/4+i]=p[at+i];
        } else {
            assert(kind==3);
            switch(header&0xff00u) {
            case 0x2300: {
                assert(n>=4 && p[at]>=(m->dma_gpu?m->dma_gpu:m->config.dma_first));
                unsigned control=p[at+3],nv=control>>16,walk=control&0x30u;
                unsigned offset=p[at]-(m->dma_gpu?m->dma_gpu:m->config.dma_first),size=stride(p[at+2]);
                assert(offset<=bytes);
                if(walk==0x20u) { assert(n==4 && nv==p[at+1] && nv<=(bytes-offset)/(size*4)); }
                else {
                    assert(walk==0x10u && n==4+(nv+1)/2);
                    const uint16_t *ix=(const void *)(p+at+4);
                    for(unsigned i=0;i<nv;i++) assert((uint64_t)(ix[i]+1)*size*4<=bytes-offset);
                    assert(nv==3 && ix[0]==0 && ix[1]==1 && ix[2]==2);m->indexed++;
                }
                assert((control&15u)>=1 && (control&15u)<=7);
                uint32_t dest=m->registers[0x1c80/4],z=m->registers[0x1c90/4];
                assert((dest&0x1fffffu)==m->config.front/32 || (dest&0x1fffffu)==m->config.back/32);
                if(m->flip_allowed && m->registers[0x224/4]) {
                    assert((dest&0x1fffffu)*32u!=m->registers[0x224/4]);   /* never the shown page */
                    m->shown_draws[(dest&0x1fffffu)*32u==m->config.back]++;
                }
                assert(z==m->config.depth);m->draws++;break;
            }
            case 0x9400: {
                assert(n>=7 && p[at+6]==n-7);
                unsigned bpp=((p[at]>>8)&15u)==6?4:2;
                unsigned target=(p[at+1]&0x1fffffu)*32,pitch=(p[at+1]>>21)*8;
                unsigned x=p[at+4]&65535u,y=p[at+4]>>16,w=p[at+5]&65535u,h=p[at+5]>>16;
                assert(target>=m->config.texture && x+w<=pitch);
                assert((uint64_t)target+((uint64_t)(y+h-1)*pitch+x+w)*bpp<=m->config.texture+m->config.texture_bytes);
                assert((uint64_t)w*h*bpp==(uint64_t)p[at+6]*4);m->blits++;m->uploaded+=(uint64_t)w*h*bpp;break;
            }
            case 0x9a00: {
                assert(n==5);unsigned target=(p[at+1]&0x1fffffu)*32;
                assert(target==m->config.front || target==m->config.back || target==m->config.depth);
                if(m->flip_allowed && m->registers[0x224/4] && target!=m->config.depth)
                    assert(target!=m->registers[0x224/4]);   /* fx-legacydrm round 5: r128_cce_dispatch_clear's page swap */
                assert((p[at+4]>>16)<=m->config.width && (p[at+4]&65535u)<=m->config.height);
                if(target==m->config.depth)m->depth_clears++;
                if(m->memory && target==m->config.depth) {
                    assert(p[at+1]&0x80000000u);
                    unsigned x=p[at+3]>>16,y=p[at+3]&65535u,w=p[at+4]>>16,h=p[at+4]&65535u;
                    unsigned bpp=m->config.depth_bits==16?2:4;
                    assert(x+w<=m->config.width && y+h<=m->config.height);
                    for(unsigned iy=0;iy<h;iy++)for(unsigned ix=0;ix<w;ix++)
                        memcpy(m->depth_pixels+((y+iy)*m->config.width+x+ix)*bpp,&p[at+2],bpp);
                }
                m->clears++;break;
            }
            case 0x9b00: {
                assert(n==6);
                unsigned src=(p[at+1]&0x1fffffu)*32,dst=(p[at+2]&0x1fffffu)*32;
                if(m->memory && src==m->config.depth) {
                    assert((p[at+1]&0x80000000u) && dst==m->config.dma_first && !(p[at+2]&0x80000000u));
                    unsigned x=p[at+3]>>16,y=p[at+3]&65535u,w=p[at+5]>>16,h=p[at+5]&65535u;
                    unsigned bpp=m->config.depth_bits==16?2:4;
                    assert(x+w<=m->config.width && y<m->config.height && h==1 && !p[at+4]);
                    memcpy(m->memory+dst,m->depth_pixels+(y*m->config.width+x)*bpp,w*bpp);
                } else if(m->windowing && dst==m->present_at) {
                    unsigned bpp=m->config.color_bits/8;
                    unsigned sx=p[at+3]>>16,sy=p[at+3]&65535u,dx=p[at+4]>>16,w=p[at+5]>>16,h=p[at+5]&65535u;
                    assert((src==m->config.front || src==m->config.back) && (p[at+2]>>21)==m->present_pitch/bpp/8);
                    assert((p[at+1]>>21)==m->config.color_pitch/bpp/8);
                    assert((p[at]&0x7fff00ffu)==(0x72cc0000u|3u|(15u<<4)) && ((p[at]>>8)&15u)==(bpp==4?6u:4u));
                    assert(w && h && sx+w<=m->config.width && sy+h<=m->config.height && dx+w<=m->present_pitch/bpp);
                    m->window_blits++;
                } else if(m->presenting) {
                    /* The original swap: private front -> leased scanout, the
                     * whole drawable, memory source, no clip/mask/brush. */
                    unsigned bpp=m->config.color_bits/8;
                    assert(src==m->config.front && dst==m->present_at && (p[at+2]>>21)==m->present_pitch/bpp/8);
                    assert((p[at]&0x7fff00ffu)==(0x72cc0000u|3u|(15u<<4)) && ((p[at]>>8)&15u)==(bpp==4?6u:4u));
                    assert(!p[at+3] && !p[at+4] && p[at+5]==(m->config.width<<16|m->config.height));
                    m->presents++;
                } else { assert(src==m->config.back && dst==m->config.front);m->swaps++;m->swap_source=src;m->swap_destination=dst; }
                break;
            }
            default:assert(!"unexpected PM4 opcode");
            }
        }
        at+=n;
    }
}
static int submit(void *ctx,const uint32_t *p,unsigned n,const void *vertices,unsigned bytes) {
    struct mock *m=ctx;if(m->fail_submit) return -5;
    decode(m,p,n,vertices,bytes,0);m->submits++;return 0;
}
static int memory_transfer(void *ctx,uint32_t at,void *data,uint32_t bytes,int write) {
    struct mock *m=ctx;assert(m->memory && at>=m->config.heap_first &&
        (uint64_t)at+bytes<=m->config.heap_first+m->config.heap_bytes);
    if(write)memcpy(m->memory+at,data,bytes);else memcpy(data,m->memory+at,bytes);return 0;
}
static int idle(void *ctx) { return ((struct mock *)ctx)->stuck?-5:0; }
/* fx-legacydrm round 5: the owner's CRTC-only register access of a flip
 * client (mesa_owner.c crtc_access): other reads answer 0. */
static uint32_t crtc_read(void *ctx,unsigned reg) {
    struct mock *m=ctx;if(reg!=0x224 && reg!=0x228) return 0;
    m->crtc_reads++;return m->registers[reg/4];
}
static int crtc_write(void *ctx,unsigned reg,uint32_t value) {
    struct mock *m=ctx;assert(m->flip_allowed && (reg==0x224 || reg==0x228));
    m->crtc_writes++;m->registers[reg/4]=value;return 0;
}
static int control(void *ctx,unsigned command,void *data,size_t bytes) {
    struct mock *m=ctx;struct cm_r128_wire *w=data;
    if(command==DRM_R128_VERTEX && bytes>sizeof(*w)) {
        free(m->saved);m->saved=malloc(bytes);assert(m->saved);memcpy(m->saved,data,bytes);
        m->saved_command=command;m->saved_bytes=(unsigned)bytes;
    }
    uint32_t frame=0,dispatch=0;
    int e=r128_mesa_control(m->drm,command,data,(uint32_t)bytes,&frame,&dispatch);
    if(command==DRM_R128_GETPARAM) { m->getparams++;if(!e)m->irq_answer=frame; }
    if(!e) { w->state.last_frame=frame;w->state.last_dispatch=dispatch; }return e;
}
#endif
