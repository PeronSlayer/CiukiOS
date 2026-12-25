/* SPDX-License-Identifier: MIT. Independent register-stream observer. */
#ifndef CIUKI_MESA_SIS_MOCK_H
#define CIUKI_MESA_SIS_MOCK_H
#include "src/kernel/drivers/video/sis/mesa_drm.h"
#include "ciuki_mesa.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "mesa_clear_oracle.h"
struct mock {
    struct clear_oracle *oracle;
    struct sis_mesa *drm;
    unsigned submits,words,triangles,swaps,rejected,states,allocations;
    uint32_t state[1024];
    uint32_t swap_source,swap_destination; /* fx-d3d89 round 2: the last swap blit's SRC_ADDR and DST_ADDR */
};
static void *allocate(void *ctx,size_t bytes) { struct mock *m=ctx;if(m)m->allocations++;return calloc(1,bytes); }
static void deallocate(void *ctx,void *p) { struct mock *m=ctx;if(m && p)m->allocations--;free(p); }
static int gpu_idle(void *ctx) { (void)ctx;return 0; }
/* Independently check both triangles forming a masked clear rectangle,
 * then apply only the packet's component masks to the pixel planes. */
static inline float clear_float(uint32_t word) {float f;memcpy(&f,&word,4);return f;}
static inline void sis_clear_triangle(struct mock *m,unsigned reg) {
    struct clear_oracle *o=m->oracle;uint32_t *s=m->state;
    unsigned fire=s[0x9f8/4]&0x3f00;
    if(reg==0x8870 && fire==0x1100) {
        assert(!o->triangle_pending);o->triangle_pending=1;
        assert(s[0x83c/4]==s[0x80c/4] && s[0x838/4]==s[0x868/4]);
        return;
    }
    if(reg!=0x8840 || fire!=0x900)return;
    assert(o->triangle_pending);o->triangle_pending=0;
    assert(s[0x808/4]==s[0x838/4] && s[0x83c/4]==s[0x86c/4]);
    unsigned x=(unsigned)clear_float(s[0x868/4]),y=(unsigned)clear_float(s[0x80c/4]);
    unsigned right=(unsigned)clear_float(s[0x808/4]),bottom=(unsigned)clear_float(s[0x86c/4]);
    assert(x<right && y<bottom && right<=640 && bottom<=480);
    assert(s[0xa54/4]==((y<<13)|(bottom-1)) && s[0xa58/4]==((x<<13)|(right-1)));
    assert((s[0xa04/4]&0xc000)==0xc000);
    uint32_t mask=s[0xa24/4];
    if(mask)clear_pixels(o,clear_plane(o,s[0xa28/4]*2),x,y,right-x,bottom-y,s[0x870/4],mask);
    if(s[0xa00/4]&0x100000) {
        assert(s[0xa04/4]&0x1000);
        assert(s[0xa14/4]*4==o->offsets[2]);
        float z=clear_float(s[0x804/4]);assert(z==0 || z==1);
        uint32_t value=z?(o->depth_bits==16?65535:0xffffff):0;
        if(s[0xa00/4]&0x800000)value|=((s[0xa44/4]>>8)&255)<<24;
        clear_pixels(o,2,x,y,right-x,bottom-y,value,s[0xa10/4]);
    }
}
static int submit(void *ctx,const struct cm_sis_pair *p,unsigned n) {
    struct mock *m=ctx;m->submits++;m->words+=n*2;
    for(unsigned i=0;i<n;i++) {
        unsigned reg=p[i].reg&65535u;
        assert((reg>=0x8200 && reg<=0x8240) || (reg>=0x8800 && reg<=0x8b60));
        assert((p[i].reg&CM_SIS_BYTE)?reg==0x8b50:!(reg&3));
        if(reg==0x8240) {
            assert(p[i].value==UINT32_MAX);
            if(m->state[0x23c/4]==0x3cc00) { m->swaps++;m->swap_source=m->state[0x200/4];m->swap_destination=m->state[0x210/4]; }
            if(m->oracle) {
                struct clear_oracle *o=m->oracle;
                unsigned xy=m->state[0x20c/4],wh=m->state[0x218/4];
                if(m->state[0x23c/4]==0x3cc00) {
                    assert(m->state[0x210/4]==o->offsets[0] && m->state[0x200/4]==o->offsets[1]);
                    clear_copy(o,xy>>16,xy&65535,wh&65535,wh>>16);
                } else {
                    assert(m->state[0x23c/4]==0x3f000);
                    unsigned plane=clear_plane(o,m->state[0x210/4]);
                    unsigned bits=plane==2?o->depth_bits:o->color_bits;
                    assert(m->state[0x204/4]>>30==(bits==16?2u:3u));
                    assert((m->state[0x214/4]&65535)==640u*(bits==16?2u:4u));
                    clear_pixels(o,plane,xy>>16,xy&65535,wh&65535,wh>>16,m->state[0x21c/4],~0u);
                }
            }
        } else if(reg>=0x8800) {
            m->state[(reg-0x8000)/4]=p[i].value;
            if(m->oracle)sis_clear_triangle(m,reg);
            if(reg==0x8870 && (m->state[0x9f8/4]&0x3f00)==0x1100) m->triangles++;
            m->states++;
        } else m->state[(reg-0x8000)/4]=p[i].value;
    }
    return 0;
}
static struct sis_mesa_config layout(void) {
    return (struct sis_mesa_config){.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x101000,.back=0x231000,.depth=0x361000,
        .color_pitch=2560,.depth_pitch=2560,.texture=0x491000,.texture_bytes=0xb6e000};
}
static int control(void *ctx,unsigned command,void *p,size_t bytes) {
    struct mock *m=ctx;
    if(command==CM_SIS_SUBMIT) {
        int e=sis_mesa_control(m->drm,command,p,bytes);if(e){m->rejected++;if(m->oracle){fprintf(stderr,"SiS clear submit rejected error=%d bytes=%zu\n",e,bytes);}}return e;
    }
    /* Mesa's host UAPI uses host-width longs/pointers; only fixed-width
     * records cross the CiukiOS wire, exactly as the production adapter. */
    struct host_mem { int context; unsigned long offset,size; void *key; };
    struct host_mem *h=p;assert(bytes==sizeof(*h));
    struct cm_sis_memory w={.context=h->context,.size=command==4?h->size:0,.key=command==5?(uintptr_t)h->key:0};
    int e=sis_mesa_control(m->drm,command,&w,sizeof(w));
    if(!e) { h->offset=w.offset;h->size=w.size;h->key=(void *)(uintptr_t)w.key; }return e;
}
#endif
