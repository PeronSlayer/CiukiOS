/* SPDX-License-Identifier: MIT; independent decoder, no Linux emit macros. */
#ifndef CIUKI_MESA_MGA_MOCK_H
#define CIUKI_MESA_MGA_MOCK_H
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "sdk/mesa/ciuki_mesa.h"
#include "sdk/mesa/drivers/mga/mga_wire.h"
#include "src/kernel/drivers/video/matrox/mesa_drm.h"
#include "mga_drm.h"
#include "mesa_clear_oracle.h"
struct mga_mock {
    struct clear_oracle *oracle;
    struct mga_mesa_drm *drm;
    struct mga_mesa_config config;
    unsigned submits,triangles,uploads,swaps,words,pipes;
    unsigned getparams,fences,softraps;   /* fx-legacydrm: GETPARAM/SET_FENCE through the kernel module */
    /* fx-legacydrm round 6 (L.12.2): the verifier's asynchronous host. Each
     * reservation hands out the next of four DMA buffers (bus addresses the
     * emitters must relocate to); queue decodes against that buffer. */
    uint32_t reserved_bus;unsigned reservations,queues;bool reserved;
    unsigned char *captured;unsigned captured_bytes;
    uint32_t swap_source,swap_destination;   /* fx-d3d89 round 2: the last BITBLT copy's SRCORG and DSTORG */
    unsigned registers[0x1000];
};
static struct mga_mesa_config mga_layout(unsigned chip) {
    return (struct mga_mesa_config){.chipset=chip,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .heap_first=0x200000,.heap_bytes=0xe00000,.front=0x201000,.back=0x32f000,.depth=0x45d000,
        .color_pitch=2560,.depth_pitch=2560,.texture=0x600000,.texture_bytes=0x800000,
        .warp_bus=0x1000000,.vertex_bus=0x1100000,.primary_bus=0x1200000};
}
static void *mga_allocate(void *p,size_t bytes) { (void)p;return calloc(1,bytes); }
static void mga_free(void *p,void *a) { (void)p;free(a); }
static int mga_decode(void *opaque,const uint32_t *p,unsigned n,const void *vertices,unsigned bytes,const void *warp,unsigned code_bytes) {
    struct mga_mock *m=opaque;
    assert(n && n%5==0 && code_bytes==32768 && warp);
    const unsigned char *code=warp;assert(code[0] || code[1] || code[2] || code[3]);
    unsigned secondary=0;
    for(unsigned at=0;at<n;at+=5) {
        uint32_t selectors=p[at];
        for(unsigned j=0;j<4;j++) {
            unsigned selector=(selectors>>(8*j))&255u;
            unsigned reg=(selector&128u?0x2c00u:0x1c00u)+((selector&127u)*4u),v=p[at+1+j];
            m->registers[reg/4]=v;
            if(reg==0x2c48) m->softraps++;   /* mga_set_fence's SOFTRAP (fx-legacydrm) */
            if(m->oracle && reg==0x1d00) {
                struct clear_oracle *o=m->oracle;
                unsigned xy=m->registers[0x1c84/4],yh=m->registers[0x1c88/4];
                unsigned plane=clear_plane(o,m->registers[0x2cb8/4]);
                unsigned bits=plane==2?o->depth_bits:o->color_bits;
                assert((m->registers[0x1c04/4]&3u)==(bits==16?1u:2u));
                clear_pixels(o,plane,xy&65535,yh>>16,(xy>>16)-(xy&65535),yh&65535,m->registers[0x1c24/4],m->registers[0x1c1c/4]);
            }
            if(m->oracle && reg==0x1d88) {
                struct clear_oracle *o=m->oracle;
                assert(m->registers[0x2cb8/4]==o->offsets[0] && m->registers[0x2cb4/4]==o->offsets[1]);
                unsigned xy=m->registers[0x1c84/4];
                clear_copy(o,xy&65535,v>>16,(xy>>16)-(xy&65535)+1,v&65535);
            }
            /* fx-d3d89 round 2: a BITBLT (DWGCTL opcode 8) started by YDSTLEN|EXEC,
             * as mga_dma_dispatch_swap copies each box from SRCORG to DSTORG. */
            if(reg==0x1d88 && (m->registers[0x1c00/4]&15u)==8u) { m->swap_source=m->registers[0x2cb4/4];m->swap_destination=m->registers[0x2cb8/4]; }
            if(reg==0x2cb8) assert(v==m->config.front || v==m->config.back || v==m->config.depth ||
                (v>=m->config.texture && v<m->config.texture+m->config.texture_bytes));
            if(reg==0x1c0c) assert(v==m->config.depth);
            if(reg==0x2c40) { assert(v==(m->config.vertex_bus|3u));secondary=1; }
            if(reg==0x2c44) {
                assert(secondary && v==m->config.vertex_bus+bytes && vertices);
                unsigned stride=(m->registers[0x1dcc/4]&15u)==9?40u:32u;
                assert(bytes%(3*stride)==0);m->triangles+=bytes/(3*stride);
            }
            if(reg==0x2cd0) assert(v==m->config.vertex_bus);
            if(reg==0x2cd4) {
                assert(v==m->config.vertex_bus+12 && bytes>=16 && vertices);
                const uint32_t *index=vertices;
                unsigned stride=(m->registers[0x1dcc/4]&15u)==9?40u:32u;
                for(unsigned k=0;k<3;k++) assert(index[k]==m->config.vertex_bus+16+k*stride);
                m->triangles++;
            }
            if(reg==0x1dc0 || reg==0x1dd8) { if(v&3u) { assert(v>=m->config.warp_bus && v<m->config.warp_bus+32768);m->pipes++; } }
        }
    }
    if(bytes && !secondary) m->uploads+=bytes;
    m->submits++;m->words+=n;return 0;
}
__attribute__((unused)) static int mga_buffer(void *opaque,uint32_t *bus) {
    struct mga_mock *m=opaque;
    if(!m->reserved) { m->reserved_bus=0x1100000u+(m->reservations%4u)*0x10000u;m->reservations++;m->reserved=true; }
    *bus=m->reserved_bus;return 0;
}
__attribute__((unused)) static int mga_queue(void *opaque,const uint32_t *p,unsigned n,const void *vertices,unsigned bytes) {
    struct mga_mock *m=opaque;
    uint32_t code_bytes=0;const void *code=mga_mesa_microcode(m->drm,&code_bytes);
    uint32_t vertex_bus=m->config.vertex_bus;
    if(bytes) { assert(m->reserved);m->config.vertex_bus=m->reserved_bus;m->reserved=false; }
    int e=mga_decode(m,p,n,vertices,bytes,code,code_bytes);
    m->config.vertex_bus=vertex_bus;m->queues++;
    return e;
}
static int mga_mock_control(void *p,unsigned cmd,void *data,size_t bytes) {
    struct mga_mock *m=p;
    if(cmd==DRM_MGA_VERTEX && bytes) {
        free(m->captured);m->captured=malloc(bytes);assert(m->captured);
        memcpy(m->captured,data,bytes);m->captured_bytes=(unsigned)bytes;
    }
    int error=mga_mesa_control(m->drm,cmd,data,(unsigned)bytes);
    if(!error && cmd==DRM_MGA_GETPARAM) {
        const uint32_t *words=(const uint32_t *)((const unsigned char *)data+sizeof(struct cm_mga_wire));
        assert(bytes==sizeof(struct cm_mga_wire)+8+sizeof(drm_mga_sarea_t));
        if(words[0]==MGA_PARAM_IRQ_NR) assert(words[1]==0);   /* no device instance: no line */
        m->getparams++;
    }
    if(!error && cmd==DRM_MGA_SET_FENCE) m->fences++;
    if(error) {
        const struct cm_mga_wire *h=data;
        const drm_mga_sarea_t *s=(const void *)((const unsigned char *)data+sizeof(*h)+h->argument_bytes);
        fprintf(stderr,"MGA command=%u error=%d tw=%08x th=%08x ctl=%08x pipe=%u stride=%u maccess=%08x dwg=%08x\n",cmd,error,s->tex_state[0].texwidth,s->tex_state[0].texheight,s->tex_state[0].texctl,s->warp_pipe,s->vertsize,s->context_state.maccess,s->context_state.dwgctl);
    }
    return error;
}
#endif
