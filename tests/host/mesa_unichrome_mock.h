/* SPDX-License-Identifier: MIT; independent MMIO packet decoder. */
#ifndef UC_MESA_MOCK_H
#define UC_MESA_MOCK_H
#include "ciuki_mesa.h"
#include <ciuki/abi.h>
#include "src/kernel/drivers/video/unichrome/mesa_drm.h"
#include "via_drm.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct uc_mock {
    struct uc_mesa_drm *drm;
    unsigned submits,words,triangles,blits,rejected,states,vertices;
    unsigned selector,phase,stride,remaining,units;
    uint32_t state[4][256],blit[16];
    unsigned swaps;uint32_t swap_source,swap_destination; /* fx-d3d89 round 2: copies (ROP 0xCC), SRCBASE/DSTBASE */
    uint32_t captured[15001];
    unsigned captured_bytes;
};
static void *uc_allocate(void *p,size_t n) { (void)p;return calloc(1,n); }
static void uc_deallocate(void *p,void *v) { (void)p;free(v); }
static int uc_submit(void *ctx,const uint32_t *words,unsigned count) {
    struct uc_mock *m=ctx;assert(!(count&1));m->submits++;m->words+=count;
    for(unsigned i=0;i<count;i+=2) {
        unsigned r=words[i];uint32_t v=words[i+1];
        if(r==0x43c) { m->selector=v;m->phase=m->remaining=0; }
        else if(r>=0x440 && r<=0x47c && !(r&3)) {
            if(m->selector==0x14030000) continue; /* literal stipple bitmap */
            if(m->selector) {
                unsigned bank=m->selector==0x10000?0:m->selector==0x20000?1:m->selector==0x1020000?2:3;
                m->state[bank][v>>24]=v&0xffffff;m->states++;
                if(bank==3 && !(v>>24)) m->units=(v&8)?2:1;
            } else if(!m->phase) {
                assert((v&0xfe000000u)==0xec000000u);m->stride=0;
                for(unsigned bit=7;bit<=14;bit++) if(v&(1u<<bit)) m->stride+=(bit==7 || bit==8)?m->units:1;
                assert(m->stride);m->phase=1;
            } else if(m->phase==1) { assert((v&0xfe000000u)==0xee000000u);m->phase=2; }
            else if(!m->remaining && (v&0xfff00000u)==0xee100000u) {
                /* HC_HPMType_Tri, with the original via_tris.c cycling:
                 * independent triangles, or AFP strip/fan vertices. */
                assert((v&0x000f0000u)==0x00020000u && m->vertices>=3);
                if(!(v&0xc0)) { assert(!(m->vertices%3));m->triangles+=m->vertices/3; }
                else {
                    assert((v&0xc0)==0x40 && ((v&0x3f)==0x38 || (v&0x3f)==0x1c));
                    m->triangles+=m->vertices-2;
                }
                m->vertices=0;m->phase=0;
            } else {
                if(!m->remaining) { m->remaining=m->stride;m->vertices++; }
                m->remaining--;
            }
        } else {
            assert(r<=0x38 && !(r&3));m->blit[r/4]=v;if(!r) m->blits++;
            /* via_ioctl.c viaBlit writes GECMD (0x00) after SRCBASE (0x30) and
             * DSTBASE (0x34), in 8-byte units; viaCopyBuffer copies with ROP 0xCC. */
            if(!r && (v>>24)==0xccu) { m->swaps++;m->swap_source=m->blit[0x30/4]<<3;m->swap_destination=m->blit[0x34/4]<<3; }
        }
    }
    return 0;
}
static int uc_control(void *ctx,unsigned command,void *data,size_t bytes) {
    struct uc_mock *m=ctx;int e=uc_mesa_ioctl(m->drm,command,data,bytes);
    if(!e && command==DRM_VIA_PCICMD) {
        const drm_via_cmdbuffer_t *b=data;const uint32_t *p=(const uint32_t *)b->buf;
        for(unsigned i=0;i+1<b->size/4;i++) if(p[i]==0xf210f110 && !p[i+1]) {
            assert(b->size<=60000);memcpy(m->captured,p,b->size);m->captured_bytes=b->size;break;
        }
    }
    /* fx-viadrm: VIA_DMA_INITIALIZED is forwarded; its refusal (no AGP ring
     * on the PIO port) selects PCICMD and is not a verifier rejection. */
    if(e && command!=DRM_VIA_DMA_INIT && command!=CIUKI_DRM_IOCTL_MAP && command!=CIUKI_DRM_IOCTL_UNMAP) { m->rejected++;fprintf(stderr,"uc control command=%u error=%d\n",command,e); }return e;
}
static struct uc_mesa_config uc_layout(void) {
    return (struct uc_mesa_config){.chipset=0x3122,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x103000,.back=0x231000,.depth=0x35f000,
        .color_pitch=2560,.depth_pitch=2560,.texture=0x500000,.texture_bytes=0xaff000};
}
static unsigned uc_color_argument(unsigned code,unsigned shift,uint32_t diffuse,uint32_t texture,uint32_t current) {
    unsigned v;
    switch(code&15) {
    case 0:v=0;break;case 1:v=(diffuse>>shift)&255;break;
    case 3:v=(texture>>shift)&255;break;case 4:v=(current>>shift)&255;break;
    case 5:v=diffuse>>24;break;case 7:v=texture>>24;break;case 8:v=current>>24;break;
    default:assert(!"unexpected combiner source");v=0;
    }
    return code&16?255-v:v;
}
static unsigned uc_alpha_argument(unsigned code,uint32_t diffuse,uint32_t texture,uint32_t current,unsigned constant) {
    unsigned v=(code&7)==0?diffuse>>24:(code&7)==2?current>>24:(code&7)==3?constant:texture>>24;
    return code&8?255-v:v;
}
static uint32_t uc_mock_combine(const struct uc_mock *m,unsigned unit,uint32_t diffuse,uint32_t texture,uint32_t current) {
    const uint32_t *r=m->state[unit+1];uint32_t result=0;
    for(unsigned shift=0;shift<32;shift+=8) {
        unsigned expression=r[shift==24?0x83:0x80],op=r[0x81];int a,b,c,bias;
        if(shift==24) {
            a=uc_alpha_argument((expression>>14)&31,diffuse,texture,current,(r[0x89]>>16)&255);
            b=uc_alpha_argument((expression>>7)&31,diffuse,texture,current,(r[0x89]>>8)&255);
            c=uc_alpha_argument(expression&31,diffuse,texture,current,r[0x89]&255);
            unsigned selector=(op>>3)&7;
            bias=selector==0?diffuse>>24:selector==2?current>>24:selector==3?(r[0x8a]&255)*2:texture>>24;
            if(op&64) bias=255-bias;
            if(op&128) c=-c;
        } else {
            a=uc_color_argument((expression>>14)&63,shift,diffuse,texture,current);
            b=uc_color_argument((expression>>7)&63,shift,diffuse,texture,current);
            c=uc_color_argument(expression&63,shift,diffuse,texture,current);
            bias=uc_color_argument((op>>14)&31,shift,diffuse,texture,current);
            if(op&0x80000) c=-c;
        }
        int v=(a*(b+c)+bias*255+127)/255;if(v<0) v=0;if(v>255) v=255;result|=(uint32_t)v<<shift;
    }
    return result;
}
#endif
