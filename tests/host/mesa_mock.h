/* SPDX-License-Identifier: MIT
 * Packet decoding independent of Mesa's GL dispatch and kernel verifier. */
#ifndef CIUKI_MESA_HOST_MOCK_H
#define CIUKI_MESA_HOST_MOCK_H
#include "ciuki_mesa.h"
#include "src/kernel/drivers/video/s3savage/mesa_drm.h"
#include "savage_drm.h"
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct mock {
    struct mesa_drm *drm;
    unsigned submits,words,triangles,swaps,rejected,states;
    uint32_t state[64];
    /* fx-q3mesa2: called for every draw packet with its header and vertex words. */
    void (*on_draw)(struct mock *,uint32_t header,const uint32_t *vertices,unsigned count,unsigned stride);
    unsigned draws,delta_draws; /* delta_draws: draws relying on register state of an earlier submission */
    uint32_t bitmap[4]; /* E2-E5: PBD offset/descriptor, SBD offset/descriptor */
    void (*on_clear)(struct mock *,const uint32_t *packet,uint32_t mask);
    void (*on_swap)(struct mock *,const uint32_t *packet);
    void *frame_oracle;
    uint64_t completed_ticket;
    unsigned completion_waits;
    /* fx-q3cpu round 4: a submit_more chunk is continued by the next call:
     * one submission (one owner stream behind one fence) spans them, so the
     * state/scissor blocks and the write mask carry over; continued counts
     * the chunks, fences the closing submit calls. */
    unsigned continuing,in_more,continued,fences,open_state,open_clip;
    uint32_t open_mask;
    /* fx-savagefam: the client's chip uses the Savage3D register set and
     * its 8-dword vertex (Linux savage_state.c, SAVAGE_SKIP_ALL_S3D). */
    unsigned s3d;
};
static void *allocate(void *ctx,size_t bytes) { (void)ctx; return calloc(1,bytes); }
static void deallocate(void *ctx,void *p) { (void)ctx; free(p); }
static unsigned popcount(unsigned x) { unsigned n=0; for(;x;x>>=1) n+=x&1; return n; }
static int submit(void *ctx,const uint32_t *words,unsigned count) {
    struct mock *m=ctx; m->submits++; m->words+=count;
    if(getenv("MOCK_DUMP")) { printf("SUBMIT %u words:",count); for(unsigned i=0;i<count && i<120;i++) printf(" %08x",words[i]); puts(""); }
    unsigned state_block=0,clip_block=0;
    uint32_t write_mask=UINT32_MAX; /* the PIO owner resets it on entry */
    if(m->continuing) { state_block=m->open_state; clip_block=m->open_clip; write_mask=m->open_mask; }
    for(unsigned at=0;at<count;) {
        uint32_t h=words[at++];
        if((h&0xff000000u)==0x96000000u) {
            unsigned reg=h&0xffff,n=(h>>16)&255;
            assert(n<=count-at);
            for(unsigned i=0;i<n;i++) if(reg+i<64) m->state[reg+i]=words[at+i];
            for(unsigned i=0;i<n;i++) if(reg+i>=0xe2 && reg+i<=0xe5) m->bitmap[reg+i-0xe2]=words[at+i];
            for(unsigned i=0;i<n;i++) if(reg+i==0xd7) write_mask=words[at+i];
            /* fx-q3mesa2: the complete S4 block (0x1e..0x34) and the scissor
             * pair must precede the first draw of every submission. */
            if(reg<=0x1e && reg+n>0x34) state_block=1;
            if(reg<=0x35 && reg+n>0x36) clip_block=1;
            m->states++; at+=n;
        } else if((h&0xf8000000u)==0x80000000u) {
            unsigned n=(h>>16)&255,stride=m->s3d ? 8-popcount(h&0x3f) : 10-popcount(h&255);
            assert(n && n*stride<=count-at); m->triangles+=n/3; m->draws++;
            if(!state_block || !clip_block) m->delta_draws++;
            if(m->on_draw) m->on_draw(m,h,words+at,n,stride);
            at+=n*stride;
        } else if((h&0xff000000u)==0x4b000000u) {
            /* fx-q3swap: a swap is the EXA copy (E2/E3 PBD destination,
             * E4/E5 SBD source, set just before); an explicit-PBD clear
             * carries its own descriptor. Source and destination differ. */
            assert(h!=0x4bcc0cc0u);
            unsigned size=h==0x4bcc0900u?3:5;
            assert(size<=count-at);
            if(h==0x4bcc0900u) {
                assert(m->bitmap[1] && m->bitmap[3] && m->bitmap[0]!=m->bitmap[2]);m->swaps++;
                if(m->on_swap) m->on_swap(m,words+at);
            } else if(m->on_clear) m->on_clear(m,words+at,write_mask);
            at+=size;
        } else {
            if((h&0xffff0000u)!=0x98000000u && (h&0xfffcffffu)!=0xc0000000u && h!=0x40000000u) fprintf(stderr,"unexpected packet=%08x at=%u/%u\n",h,at-1,count);
            assert((h&0xffff0000u)==0x98000000u || (h&0xfffcffffu)==0xc0000000u || h==0x40000000u);
        }
    }
    m->open_state=state_block; m->open_clip=clip_block; m->open_mask=write_mask;
    if(!m->in_more) { m->fences++; m->continuing=0; }
    return 0;
}
/* fx-q3cpu round 4: mesa_drm_host.submit_more, the owner's unfenced
 * continuation; the words are decoded as part of the submission the next
 * submit call closes. */
static inline int submit_more(void *ctx,const uint32_t *words,unsigned count) {
    struct mock *m=ctx;
    m->in_more=1; int e=submit(ctx,words,count); m->in_more=0;
    m->continuing=1; m->continued++; m->submits--; /* submits: fenced ones */
    return e;
}
static int control(void *ctx,unsigned cmd,void *arg,size_t bytes) {
    struct mock *m=ctx;
    int e=mesa_drm_ioctl(m->drm,cmd,arg,bytes);
    if(e) m->rejected++;
    return e;
}
/* Packet decoding is immediate in this GL oracle; completion is a separate
 * modeled frontier. The real FIFO tests defer hardware events themselves. */
static inline uint64_t async_tail(void *ctx) { return ((struct mock *)ctx)->submits; }
static inline int async_wait(void *ctx,uint64_t ticket) {
    struct mock *m=ctx; assert(ticket<=m->submits);
    if (ticket>m->completed_ticket) { m->completion_waits++;m->completed_ticket=ticket; }
    return 0;
}
static struct mesa_drm_config layout(void) {
    return (struct mesa_drm_config){.chipset=7,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x100000,.back=0x230000,.depth=0x360000,
        .color_pitch=2560,.depth_pitch=2560,.texture=0x490000,.texture_bytes=0xb00000};
}
static drm_savage_init_t init(const struct mesa_drm_config *c) {
    return (drm_savage_init_t){.func=SAVAGE_INIT_BCI,.fb_bpp=c->color_bits,.depth_bpp=32,
        .front_offset=c->front,.back_offset=c->back,.depth_offset=c->depth,
        .front_pitch=c->color_pitch,.back_pitch=c->color_pitch,.depth_pitch=c->depth_pitch,
        .texture_offset=c->texture,.texture_size=c->texture_bytes};
}

#endif
