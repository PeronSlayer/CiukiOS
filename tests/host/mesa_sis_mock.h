/* SPDX-License-Identifier: MIT. Independent register-stream observer. */
#ifndef CIUKI_MESA_SIS_MOCK_H
#define CIUKI_MESA_SIS_MOCK_H
#include "src/kernel/drivers/video/sis/mesa_drm.h"
#include "ciuki_mesa.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
struct mock {
    struct sis_mesa *drm;
    unsigned submits,words,triangles,swaps,rejected,states,allocations;
    uint32_t state[1024];
};
static void *allocate(void *ctx,size_t bytes) { struct mock *m=ctx;if(m)m->allocations++;return calloc(1,bytes); }
static void deallocate(void *ctx,void *p) { struct mock *m=ctx;if(m && p)m->allocations--;free(p); }
static int gpu_idle(void *ctx) { (void)ctx;return 0; }
static int submit(void *ctx,const struct cm_sis_pair *p,unsigned n) {
    struct mock *m=ctx;m->submits++;m->words+=n*2;
    for(unsigned i=0;i<n;i++) {
        unsigned reg=p[i].reg&65535u;
        assert((reg>=0x8200 && reg<=0x8240) || (reg>=0x8800 && reg<=0x8b60));
        assert((p[i].reg&CM_SIS_BYTE)?reg==0x8b50:!(reg&3));
        if(reg==0x8240) {
            assert(p[i].value==UINT32_MAX);
            if(m->state[0x23c/4]==0x3cc00) m->swaps++;
        } else if(reg>=0x8800) {
            m->state[(reg-0x8000)/4]=p[i].value;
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
        int e=sis_mesa_control(m->drm,command,p,bytes);if(e)m->rejected++;return e;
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
