/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_HOST_MESA_I810_MOCK_H
#define CIUKI_HOST_MESA_I810_MOCK_H
#include "ciuki_mesa.h"
#include "src/kernel/drivers/video/i810/mesa_drm.h"
#include "third_party/linux-dri1-drm/i810/i810_drm.h"
#include "drivers/i810/wire.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct mock {
    struct i810_mesa *drm;
    struct i810_mesa_config config;
    struct cm_i810_wire last;
    unsigned char last_vertices[4096];
    unsigned submissions,draws,clears,swaps,tex[2],uploads,spans;
    uint32_t blend,depth,filter[2],wrap[2],clip[2];
    uint32_t draw_target;
    uint32_t swap_source,swap_destination; /* fx-d3d89 round 2: the last swap blit's planes */
    uint32_t tex_address[2]; /* fx-chromefin part 15: each unit's last texture map address */
};
static void *allocate(void *ctx,size_t n) { (void)ctx;return calloc(1,n); }
static void deallocate(void *ctx,void *p) { (void)ctx;free(p); }
static int submit(void *ctx,const uint32_t *p,unsigned n) {
    struct mock *m=ctx;
    assert(!(n&1));m->submissions++;
    for(unsigned at=0;at<n;) {
        uint32_t op=p[at++];unsigned count=0;
        if(op==0)continue;
        if(op==0x0a800000u) { uint32_t v=p[at++];assert((v&~4095u)==m->config.front || (v&~4095u)==m->config.back);m->draw_target=v&~4095u;continue; }
        if(op==0x0b000000u) { assert((p[at++]&~4095u)==m->config.depth);continue; }
        if(op==0x7d850000u) { assert(p[at++]==0x200u);continue; }
        if(op==0x7d800003u) { count=4; }
        else if(op==0x7d810001u) { assert((p[at]&65535u)<m->config.width && (p[at]>>16)<m->config.height);m->clip[0]=p[at];m->clip[1]=p[at+1];count=2; }
        else if(op==0x7d010000u || op==0x7d830000u)count=1;
        else if(op==0x7d000002u) {
            unsigned unit=p[at]>>28;assert(unit<2);
            /* MI2 supports both log2 dimensions and exact (dimension-1)
             * fields; D3D7's offscreen copy exercises the latter. Mesa's
             * i810_3d_reg.h / i810texstate.c define both encodings. */
            unsigned sizes=p[at+1],log2=sizes>>31;
            assert(!(sizes & (log2?~0x800f000fu:~0x01ff01ffu)));
            unsigned pitch=8u<<(p[at]&15),h=log2?1u<<((sizes>>16)&15):((sizes>>16)&511u)+1u;
            assert(p[at+2]>=m->config.texture && (uint64_t)p[at+2]+pitch*h<=m->config.texture+m->config.texture_bytes);
            m->tex[unit]++;m->tex_address[unit]=p[at+2];count=3;
        } else if((op&0xff000000u)==0x7f000000u) {
            count=(op&0x3ffffu)+1;assert(count>=12);m->draws++;
        } else if(op==0x50000003u) {
            assert(p[at+2]>=m->config.front && p[at+2]<m->config.texture);m->clears++;count=4;
        } else if(op==0x50c00004u) {
            assert(p[at+2]>=m->config.front && p[at+2]<m->config.back);
            assert(p[at+4]>=m->config.back && p[at+4]<m->config.depth);m->swaps++;count=5;
            m->swap_destination=p[at+2];m->swap_source=p[at+4];
        } else {
            assert((op>>29)==3 && ((op>>24)&31)<29);
            if((op&0xff000000u)==0x68000000u)m->blend=op;
            if((op&0xff000000u)==0x62000000u)m->depth=op;
            if((op&0xfff80000u)==0x7c100000u)m->filter[(op>>16)&1]=op;
            if((op&0xfff80000u)==0x7c080000u)m->wrap[(op>>16)&1]=op;
        }
        assert(count<=n-at);at+=count;
    }
    return 0;
}
static int control(void *ctx,unsigned cmd,void *data,size_t bytes) {
    struct mock *m=ctx;
    if(cmd==DRM_I810_VERTEX) {
        struct cm_i810_wire *w=data;m->last=*w;
        assert(w->vertex_bytes<=4096);memcpy(m->last_vertices,w+1,w->vertex_bytes);
    }
    if(cmd==DRM_I810_CLEAR)printf("clear flags=%u\n",((struct cm_i810_wire *)data)->clear.flags);
    return i810_mesa_control(m->drm,cmd,data,(unsigned)bytes);
}
static int upload(void *ctx,uint32_t at,const void *p,uint32_t bytes) {
    struct mock *m=ctx;(void)p;
    assert(at>=m->config.texture && bytes<=m->config.texture+m->config.texture_bytes-at);m->uploads++;return 0;
}
static int spans(void *ctx,int write) { struct mock *m=ctx;(void)write;m->spans++;return 0; }
#endif
