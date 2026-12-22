/* SPDX-License-Identifier: MIT
 * fx-hllight (owner decision 2026-12-22): host model of trial fact 3, the
 * Half-Life lightmap traffic, through the real Mesa 7.11.2 savage driver
 * (patch 0021 dirty uploads), the pinned Linux verifier (mesa_drm.c) and the
 * production staging bookkeeping (texture_stage.h).
 *
 * The GPU is a timed serial queue: a submission starts when the engine is
 * free and the CPU has queued it, and lasts a fixed time per batch and per
 * draw (and per copied byte); its packets are decoded (mesa_mock.h submit)
 * when it starts, so a draw samples the card memory of that moment. The CPU
 * clock advances by fixed costs per draw, per control (plus words), per
 * stored byte and per staged copy, and by every wait: an upload wait, an
 * event wait (Mesa's one-frame swap throttle, savageSwapBuffers) and a ring
 * credit wait (the owner's SAVAGE_DRM_RING of 64 fenced batches). The
 * kernel's upload is one of four policies:
 *   wait   the reader-ticket wait (fx-hlslow, the trial's image);
 *   stage  Part 1 (commit ce7a49cec), kept as the comparison: a pending
 *          reader -> the bytes into the ring and the EXA copy behind it as
 *          a fenced batch of its own, ring full -> the wait; no pending
 *          reader -> direct store;
 *   fold   Part 2 (review r1 section 6), savage3d_owner.c mesa_transfer and
 *          mesa_submit with texture_stage.h: a pending reader (or a pending
 *          copy on the same pages) -> the bytes into the ring and the copy
 *          kept as a pending prefix, fed in front of the next control's first
 *          submission (wait, planemask, copies, wait) and aged to that
 *          control's final ticket; a full prefix or ring sends the prefix as
 *          its own batch first (flushed), a ring still full -> the wait;
 *   early  the negative control: a direct store with no wait at all.
 * The oracle decodes, at every lightmap draw, the texels that draw samples
 * (independent tiled decoder, light_texels) and compares them with the
 * image the GL program had when it issued that draw. The constants are
 * the model's, stated with their sources in docs/validation/fx-hllight.md. */
#include "src/kernel/drivers/video/s3savage/texture_stage.h"

enum { HL_BLOCKS=8, HL_SIZE=128, HL_DRAWS=1000, HL_UPDATES=32, HL_RING=64,
       HL_WORDS=1u<<20, HL_BATCHES=1024, HL_HISTORY=64, HL_EXPECT=16384 };
enum hl_policy { HL_WAIT, HL_STAGE, HL_FOLD, HL_EARLY };
static const char *const hl_policy_name[]={"wait","stage","fold","early"};
/* Model costs in microseconds (docs/validation/fx-hllight.md, "Model"). */
#define HL_CPU_DRAW 10.0          /* game + GL per draw */
#define HL_CPU_CONTROL 350.0      /* per CMDBUF control (trial: ~350 us per DRM submission) */
#define HL_CPU_WORD 0.11          /* per word (fx-q3submit); both before the words reach the engine */
#define HL_CPU_EVENT 20.0         /* event emit/wait system call */
#define HL_CPU_BYTE 0.005         /* 200 MB/s write-combined store */
#define HL_GPU_BATCH 2.0
#define HL_GPU_BYTE 0.005         /* 2D copy */
/* fold: the owner's cost of one stored copy beyond its bytes (resume, the
 * liveness read, park; no submission); a flushed prefix costs stage_us. */
#define HL_CPU_FOLD 10.0

struct hl_batch { uint64_t ticket; unsigned at,count,copy_bytes; double submit,finish; int started; };
/* Cumulative counters; a frame prints differences. */
struct hl_counts {
    unsigned uploads,upload_bytes,upload_waits,tail_waits,credit_waits,event_waits,staged,stage_full,direct;
    unsigned batches,copy_batches,lightmap_draws,mismatches,old_after,staged_new,pushed,words,folded,flushed;
    double upload_wait_us,credit_wait_us,event_wait_us,gpu_busy;
};
struct hl_model {
    struct light_frame f;         /* first: light_control and control() take it as ctx */
    enum hl_policy policy;
    unsigned chip;
    double gpu_draw,stage_us,cpu,gpu_free;
    uint32_t *words; unsigned used,open_at,open_copy; int open;
    struct hl_batch batch[HL_BATCHES]; unsigned first,count;
    uint64_t tail,done,started;
    struct mesa_drm_config c;
    struct savage_stage stage;
    uint32_t base[HL_BLOCKS];
    uint16_t rows[HL_BLOCKS][HL_SIZE];
    uint16_t history[HL_BLOCKS][HL_HISTORY][HL_SIZE];
    unsigned version[HL_BLOCKS];
    struct { uint8_t block; uint16_t version; } expect[HL_EXPECT];
    unsigned expect_head,expect_count;
    int copying,in_upload,in_cmdbuf,in_control,fold_emitted;
    unsigned staged_version[HL_BLOCKS];   /* last version a staged copy delivered */
    unsigned unordered;                   /* early: direct stores over a queued reader */
    struct hl_counts n;
};
static struct hl_model *hl_of(void *ctx) { return ctx; }
static void hl_start(struct hl_model *h,struct hl_batch *b)
{
    double start=h->gpu_free>b->submit ? h->gpu_free : b->submit;
    unsigned draws=h->f.m.draws;
    h->copying=b->copy_bytes!=0;
    assert(!submit(&h->f.m,h->words+b->at,b->count));
    h->copying=0;
    double busy=HL_GPU_BATCH+(h->f.m.draws-draws)*h->gpu_draw+b->copy_bytes*HL_GPU_BYTE;
    b->finish=start+busy; h->gpu_free=b->finish; h->n.gpu_busy+=busy;
    b->started=1; h->started=b->ticket;
}
static struct hl_batch *hl_batch_at(struct hl_model *h,uint64_t ticket)
{
    assert(ticket>h->tail-h->count && ticket<=h->tail);
    return &h->batch[(h->first+(unsigned)(ticket-(h->tail-h->count+1)))%HL_BATCHES];
}
/* The engine up to the CPU's present: start what it has reached, retire
 * what has finished; the word arena restarts when nothing is queued. */
static void hl_advance(struct hl_model *h)
{
    for (uint64_t t=h->started+1;t<=h->tail;t++) {
        struct hl_batch *b=hl_batch_at(h,t);
        double start=h->gpu_free>b->submit ? h->gpu_free : b->submit;
        if (start>h->cpu) break;
        hl_start(h,b);
    }
    while (h->count) {
        struct hl_batch *b=&h->batch[h->first];
        if (!b->started || b->finish>h->cpu) break;
        h->done=b->ticket; h->first=(h->first+1)%HL_BATCHES; h->count--;
    }
    if (!h->count && !h->open) h->used=0;
}
/* The CPU waits until the engine has passed `ticket`. */
static double hl_block(struct hl_model *h,uint64_t ticket)
{
    hl_advance(h);
    if (ticket<=h->done) return 0;
    for (uint64_t t=h->started+1;t<=ticket;t++) hl_start(h,hl_batch_at(h,t));
    double finish=hl_batch_at(h,ticket)->finish,waited=finish>h->cpu ? finish-h->cpu : 0;
    h->cpu+=waited; hl_advance(h);
    assert(h->done>=ticket);
    return waited;
}
static void hl_words(struct hl_model *h,const uint32_t *w,unsigned n)
{
    if (h->used+n>HL_WORDS) {
        /* Compact: live batches (and the open one) move to the arena start. */
        unsigned from=h->count ? h->batch[h->first].at : h->open_at;
        memmove(h->words,h->words+from,(h->used-from)*4u);
        for (unsigned i=0;i<h->count;i++) h->batch[(h->first+i)%HL_BATCHES].at-=from;
        h->open_at-=from; h->used-=from;
    }
    assert(h->used+n<=HL_WORDS);
    memcpy(h->words+h->used,w,n*4u); h->used+=n; h->n.words+=n;
}
/* Before a new fenced batch: the owner's 64-batch ring (credit wait). */
static void hl_credit(struct hl_model *h)
{
    hl_advance(h);
    if (h->tail-h->done>=HL_RING) {
        h->n.credit_waits++; h->n.credit_wait_us+=hl_block(h,h->tail-HL_RING+1);
    }
    assert(h->count<HL_BATCHES-1);
}
static uint64_t hl_close(struct hl_model *h,unsigned copy_bytes)
{
    struct hl_batch *b=&h->batch[(h->first+h->count)%HL_BATCHES];
    copy_bytes+=h->open_copy; h->open_copy=0;
    *b=(struct hl_batch){.ticket=++h->tail,.at=h->open_at,.count=h->used-h->open_at,.copy_bytes=copy_bytes,.submit=h->cpu};
    h->count++; h->open=0; h->n.batches++; h->n.copy_batches+=copy_bytes!=0;
    return b->ticket;
}
/* The verifier's flushes: the control's CPU cost (verification and the
 * owner's stores) precedes the moment its words reach the engine. */
static unsigned hl_pending_bytes(const struct hl_model *h)
{
    unsigned bytes=0;
    for (unsigned i=0;i<h->stage.pending;i++) bytes+=h->stage.range[i].bytes;
    return bytes;
}
static int hl_submit_words(void *ctx,const uint32_t *w,unsigned n,int more)
{
    struct hl_model *h=hl_of(ctx);
    /* fold (mesa_submit/mesa_submit_more, mesa_stage_prefix): the control's
     * first submission carries the pending copies in front of its words. */
    unsigned np=0;
    if (h->policy==HL_FOLD && h->in_control && !h->fold_emitted && h->stage.pending) np=savage_stage_prefix(&h->stage,true);
    h->cpu+=(n+np)*HL_CPU_WORD;
    if (!more && h->in_cmdbuf) { h->cpu+=HL_CPU_CONTROL; h->in_cmdbuf=0; }
    if (!h->open) { hl_credit(h); h->open=1; h->open_at=h->used; }
    if (np) { hl_words(h,h->stage.prefix,np); h->open_copy+=hl_pending_bytes(h); h->fold_emitted=1; }
    hl_words(h,w,n);
    if (!more) hl_close(h,0);
    return 0;
}
static int hl_submit(void *ctx,const uint32_t *w,unsigned n) { return hl_submit_words(ctx,w,n,0); }
static int hl_submit_more(void *ctx,const uint32_t *w,unsigned n) { return hl_submit_words(ctx,w,n,1); }
static uint64_t hl_tail(void *ctx) { return hl_of(ctx)->tail; }
static int hl_wait(void *ctx,uint64_t ticket)
{
    struct hl_model *h=hl_of(ctx);
    assert(ticket<=h->tail);
    double waited=hl_block(h,ticket);
    if (!h->in_upload) { if (waited>0) h->n.event_waits++; h->n.event_wait_us+=waited; }
    return 0;
}
/* The EXA copy of a staged upload (savage_exa.c SavageCopy): E2/E3 PBD
 * destination, E4/E5 SBD source, both linear (BW_DISABLE, no tiling), copied
 * row by row; a real SWAP's copy (no staged batch) is Mesa's own. */
static void hl_copy(struct mock *m,const uint32_t *p)
{
    struct hl_model *h=(struct hl_model *)m;
    uint32_t dst=m->bitmap[0],dd=m->bitmap[1],src=m->bitmap[2],sd=m->bitmap[3];
    /* A staged copy reads the ring; Mesa's own copies (the SWAP) never do.
     * With the fold both can share a batch. */
    if (src<h->stage.base || src>=h->stage.base+h->stage.bytes) return;
    assert(h->copying);
    assert((dd&0xff000000u)==0x10000000u && (sd&0xff000000u)==0x10000000u && dd==sd);
    unsigned bpp=dd>>16&255,pixel=bpp/8u,pitch=(dd&0xffffu)*pixel;
    assert((bpp==16 || bpp==32) && pitch==SAVAGE_STAGE_ROW);
    unsigned sx=p[0]&0xffff,sy=p[0]>>16,dx=p[1]&0xffff,dy=p[1]>>16,w=p[2]&0xffff,rows=p[2]>>16;
    assert(!sx && !sy && !dx && !dy && w && rows);
    uint64_t bytes=(uint64_t)(rows-1u)*pitch+w*pixel;
    assert(src>=h->stage.base && src+bytes<=(uint64_t)h->stage.base+h->stage.bytes);
    assert(dst>=h->c.texture && dst+bytes<=(uint64_t)h->c.texture+h->c.texture_bytes);
    for (unsigned y=0;y<rows;y++) memcpy(h->f.card+dst+y*pitch,h->f.card+src+y*pitch,w*pixel);
}
static uint16_t hl_texel(const struct hl_model *h,uint32_t base,unsigned x,unsigned y)
{
    /* light_texels' independent 16-bit layout for a 128-wide texture. */
    unsigned sub=h->chip<=3 ? 4 : 8;
    unsigned tile=(y/16)*(HL_SIZE/64)+x/64,st=(y%16/8)*(64/sub)+(x%64/sub);
    unsigned at=base+tile*2048+st*sub*16+(y%8)*sub*2+(x%sub)*2;
    uint16_t value; memcpy(&value,h->f.card+at,2); return value;
}
static void hl_draw(struct mock *m,uint32_t header,const uint32_t *v,unsigned count,unsigned stride)
{
    (void)header;(void)v;(void)count;(void)stride;
    struct hl_model *h=(struct hl_model *)m;
    assert(h->expect_count);
    unsigned block=h->expect[h->expect_head].block,version=h->expect[h->expect_head].version;
    h->expect_head=(h->expect_head+1)%HL_EXPECT; h->expect_count--;
    if (block==0xff) return;
    uint32_t base=m->state[h->chip<=2 ? 0x1a : 0x22]&~7u;
    if (!h->base[block]) h->base[block]=base;   /* the block's first draw */
    assert(base==h->base[block]);
    assert(h->version[block]-version<HL_HISTORY);
    const uint16_t *rows=h->history[block][version%HL_HISTORY];
    unsigned bad=0,x0=(h->n.lightmap_draws*7u)%HL_SIZE,x1=HL_SIZE-1u-x0;
    for (unsigned y=0;y<HL_SIZE;y++) {
        if (hl_texel(h,base,x0,y)!=rows[y]) bad++;
        if (hl_texel(h,base,x1,y)!=rows[y]) bad++;
    }
    h->n.lightmap_draws++;
    if (bad) { h->n.mismatches++; if (h->policy!=HL_EARLY) fprintf(stderr,"HLLIGHT mismatch block=%u version=%u/%u bad=%u\n",block,version,h->version[block],bad); }
    assert(!bad || h->policy==HL_EARLY);
    /* Ordering evidence: a draw the GL program issued before an update,
     * executed after the CPU already handed the update over, saw the old
     * texels; a draw after a staged update saw the copy's texels. */
    if (!bad && version<h->version[block]) h->n.old_after++;
    if (!bad && h->staged_version[block] && version==h->staged_version[block]) h->n.staged_new++;
}
/* fold: the pending copies went to the engine in the batch of `ticket`
 * (mesa_stage_emitted): their pages and slots age to it. */
static void hl_fold_emitted(struct hl_model *h,uint64_t ticket,int folded)
{
    for (unsigned i=0;i<h->stage.pending;i++)
        assert(!mesa_drm_texture_written(h->f.m.drm,false,h->stage.range[i].at,h->stage.range[i].bytes,ticket));
    unsigned n=savage_stage_emit(&h->stage,ticket);
    if (folded) h->n.folded+=n; else h->n.flushed+=n;
}
/* fold: the prefix as a fenced batch of its own (mesa_stage_flush), before
 * whatever needs the copies first. */
static void hl_fold_flush(struct hl_model *h)
{
    unsigned np=savage_stage_prefix(&h->stage,false);
    if (!np) return;
    assert(!h->open);
    h->cpu+=np*HL_CPU_WORD+h->stage_us;
    hl_credit(h); h->open=1; h->open_at=h->used;
    hl_words(h,h->stage.prefix,np); h->open_copy+=hl_pending_bytes(h);
    hl_fold_emitted(h,hl_close(h,0),0);
}
/* fold: savage3d_mesa_stage_upload with the owner's retry
 * (mesa_stage_upload): a full prefix is sent first; no ring room -> one
 * poll, then the prefix sent and one more try. 0 stored, -1 the wait. */
static int hl_fold_stage(struct hl_model *h,uint32_t offset,uint32_t at,const void *data,uint32_t bytes)
{
    if (h->stage.pending>=SAVAGE_STAGE_PREFIX_COPIES) hl_fold_flush(h);
    for (unsigned attempt=0;attempt<2;attempt++) {
        savage_stage_retire(&h->stage,h->done,h->tail);
        uint32_t src=0,w[SAVAGE_STAGE_WORDS];
        if (!savage_stage_reserve(&h->stage,bytes,&src)) {
            unsigned n=savage_stage_words(w,&h->stage,h->c.texture,h->c.texture_bytes,h->c.color_bits,src,offset,bytes);
            assert(n && !savage_stage_prefix_add(&h->stage,w,n,at,bytes));
            memcpy(h->f.card+src,data,bytes);
            h->cpu+=bytes*HL_CPU_BYTE+HL_CPU_FOLD;
            savage_stage_commit(&h->stage,src,bytes,0);
            return 0;
        }
        hl_advance(h);
        if (!attempt) hl_fold_flush(h);
    }
    return -1;
}
/* The kernel's CIUKI_DRM_UPLOAD of the card texture heap. */
static int hl_upload(void *ctx,uint32_t offset,const void *data,uint32_t bytes)
{
    struct hl_model *h=hl_of(ctx);
    hl_advance(h);
    assert(offset>=h->c.texture && bytes && offset-h->c.texture<=h->c.texture_bytes-bytes);
    uint32_t at=offset-h->c.texture;
    uint64_t ticket=0;
    assert(!mesa_drm_texture_ticket(h->f.m.drm,false,at,bytes,&ticket));
    bool pending=ticket>h->done;
    h->n.uploads++; h->n.upload_bytes+=bytes;
    if (pending && h->policy==HL_STAGE) {
        savage_stage_retire(&h->stage,h->done,h->tail);
        uint32_t src=0,w[SAVAGE_STAGE_WORDS+2]; unsigned n=0;
        if (!savage_stage_reserve(&h->stage,bytes,&src))
            n=savage_stage_words(w,&h->stage,h->c.texture,h->c.texture_bytes,h->c.color_bits,src,offset,bytes);
        if (n) {
            memcpy(h->f.card+src,data,bytes);
            h->cpu+=bytes*HL_CPU_BYTE+h->stage_us;
            hl_credit(h);
            h->open=1; h->open_at=h->used;
            w[n++]=0xc0030000u; w[n++]=0x98000000u|(uint32_t)((h->tail+1)&0xffff);
            hl_words(h,w,n);
            uint64_t copy=hl_close(h,bytes);
            assert(!mesa_drm_texture_written(h->f.m.drm,false,at,bytes,copy));
            savage_stage_commit(&h->stage,src,bytes,copy);
            h->n.staged++;
            for (unsigned b=0;b<HL_BLOCKS;b++)
                if (h->base[b] && offset>=h->base[b] && offset-h->base[b]<HL_SIZE*HL_SIZE*2u) h->staged_version[b]=h->version[b];
            return 0;
        }
        h->n.stage_full++;
    }
    if (h->policy==HL_FOLD) {
        /* Step 6a: a store on the pages of a pending copy must follow it. */
        bool overlap=savage_stage_overlaps(&h->stage,at,bytes);
        if (pending || overlap) {
            if (!hl_fold_stage(h,offset,at,data,bytes)) {
                h->n.staged++;
                for (unsigned b=0;b<HL_BLOCKS;b++)
                    if (h->base[b] && offset>=h->base[b] && offset-h->base[b]<HL_SIZE*HL_SIZE*2u) h->staged_version[b]=h->version[b];
                return 0;
            }
            h->n.stage_full++;
            if (savage_stage_overlaps(&h->stage,at,bytes)) hl_fold_flush(h);
            /* Part 3 (review r2 finding 1, as savage3d_owner.c
             * mesa_transfer): a flush here or inside hl_fold_stage (6c,
             * prefix cap or ring full) aged these pages to its batch; the
             * ticket read before staging is stale. */
            assert(!mesa_drm_texture_ticket(h->f.m.drm,false,at,bytes,&ticket));
            pending=ticket>h->done;
        }
    }
    if (pending && h->policy==HL_EARLY) h->unordered++;
    if (pending && h->policy!=HL_EARLY) {
        h->n.upload_waits++; if (ticket==h->tail) h->n.tail_waits++;
        h->in_upload=1; h->n.upload_wait_us+=hl_block(h,ticket); h->in_upload=0;
    } else h->n.direct++;
    memcpy(h->f.card+offset,data,bytes);
    h->cpu+=bytes*HL_CPU_BYTE;
    return 0;
}
static int hl_control(void *ctx,unsigned cmd,void *arg,size_t bytes)
{
    struct hl_model *h=hl_of(ctx);
    hl_advance(h);
    h->in_cmdbuf=cmd==DRM_SAVAGE_BCI_CMDBUF;
    if (!h->in_cmdbuf) h->cpu+=HL_CPU_EVENT;
    h->in_control=1;
    int e=light_control(ctx,cmd,arg,bytes);
    h->in_control=0;
    if (h->in_cmdbuf) { h->cpu+=HL_CPU_CONTROL; h->in_cmdbuf=0; }   /* a control that flushed nothing */
    /* fold (mesa_control_run): the copies its first submission carried take
     * the control's final ticket; a stream left unfenced is closed by a
     * fenced wait first. */
    if (h->fold_emitted) {
        h->fold_emitted=0;
        if (h->open) { static const uint32_t close_words[]={SAVAGE_STAGE_WAIT}; h->cpu+=HL_CPU_WORD; hl_words(h,close_words,1); hl_close(h,0); }
        hl_fold_emitted(h,h->tail,1);
    }
    return e;
}
static void hl_push(struct hl_model *h,unsigned block)
{
    assert(h->expect_count<HL_EXPECT);
    unsigned at=(h->expect_head+h->expect_count)%HL_EXPECT;
    h->expect[at].block=(uint8_t)block; h->expect[at].version=(uint16_t)(block==0xff ? 0 : h->version[block]);
    h->expect_count++; h->n.pushed++;
    light_surface(); h->cpu+=HL_CPU_DRAW;
}
/* GL_RGBA bytes k*0x11 are the ARGB4444 texel k*0x1111 (light_sparse). */
static uint16_t hl_value(unsigned version) { return (uint16_t)((version%15u+1u)*0x1111u); }
static void hl_update(struct hl_model *h,GLuint name,unsigned block,unsigned top,unsigned height)
{
    static uint32_t pixels[HL_SIZE*HL_SIZE];
    unsigned version=++h->version[block];
    uint16_t value=hl_value(version);
    memset(pixels,(int)((version%15u+1u)*0x11u),sizeof(pixels));
    glBindTexture(GL_TEXTURE_2D,name);
    /* GLQuake-lineage lightmap update: full rows of the block's dirty rectangle. */
    glTexSubImage2D(GL_TEXTURE_2D,0,0,top,HL_SIZE,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    for (unsigned y=top;y<top+height;y++) h->rows[block][y]=value;
    memcpy(h->history[block][version%HL_HISTORY],h->rows[block],sizeof(h->rows[block]));
}
struct hl_result { unsigned frames,upload_waits,staged,stage_full,credit_waits,mismatches,old_after,staged_new,unordered,
                   batches,folded,flushed;
                   double frame_ms,wait_ms,upload_kib; };
/* stage_us: the owner's CPU cost of one staged copy (savage3d_mesa_stage_upload
 * beyond the stores: resume/park, savage2d_drm_queue of 22 words, fence). */
static struct hl_result hl_run(unsigned chip,enum hl_policy policy,double gpu_draw,double stage_us,unsigned frames)
{
    static struct hl_model model;
    struct hl_model *h=&model;
    memset(h,0,sizeof(*h));
    h->f.m.s3d=chip<=2; h->policy=policy; h->chip=chip; h->gpu_draw=gpu_draw; h->stage_us=stage_us;
    h->words=malloc(HL_WORDS*4u); assert(h->words);
    /* light_frames' 1024x768x16 layout; the client's ring is carved from the
     * end of its card texture heap as savage3d_owner.c mesa_open does. */
    h->c=(struct mesa_drm_config){.chipset=chip,.width=1024,.height=768,.color_bits=16,.depth_bits=16,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x100000,.back=0x280000,.depth=0x400000,
        .color_pitch=2048,.depth_pitch=2048,.texture=0x600000,.texture_bytes=0x9ff000};
    uint32_t ring=savage_stage_size(h->c.texture_bytes,256u*1024u);
    assert(ring==SAVAGE_STAGE_MAX_BYTES);
    h->c.texture_bytes-=ring+4096u;
    savage_stage_init(&h->stage,h->c.texture+h->c.texture_bytes+4096u,ring);
    assert(h->stage.base+ring<=0x1000000u);
    struct mesa_drm_host host={h,allocate,deallocate,hl_submit,hl_tail,hl_wait,hl_submit_more,NULL,NULL};
    h->f.m.drm=mesa_drm_create(&host,&h->c); assert(h->f.m.drm && !mesa_drm_start(h->f.m.drm));
    unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000);
    h->f.card=calloc(1,0x1000000); assert(h->f.card && fb && aperture);
    struct cm_display d={.driver=1,.chipset=chip,.width=1024,.height=768,.color_bits=16,.depth_bits=16,
        .double_buffer=1,.front=h->c.front,.back=h->c.back,.depth=h->c.depth,.color_pitch=2048,.depth_pitch=2048,
        .texture=h->c.texture,.texture_bytes=h->c.texture_bytes,.framebuffer=fb,.aperture=aperture,
        .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=chip<=2?8192:4096,
        .opaque=h,.ioctl=hl_control,.upload=hl_upload};
    struct cm_context *ctx=cm_create(&d,NULL); assert(ctx);
    h->f.m.on_draw=hl_draw; h->f.m.on_swap=hl_copy;
    glViewport(0,0,1024,768); glEnable(GL_TEXTURE_2D);
    savageContextPtr sa=SAVAGE_CONTEXT(_mesa_get_current_context());
    GLuint names[HL_BLOCKS+2]; glGenTextures(HL_BLOCKS+2,names);
    static uint32_t pixels[HL_SIZE*HL_SIZE];
    memset(pixels,0x11,sizeof(pixels));
    for (unsigned i=0;i<HL_BLOCKS+2;i++) {
        glBindTexture(GL_TEXTURE_2D,names[i]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA4,HL_SIZE,HL_SIZE,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        if (i<HL_BLOCKS) {
            for (unsigned y=0;y<HL_SIZE;y++) h->rows[i][y]=hl_value(0);
            memcpy(h->history[i][0],h->rows[i],sizeof(h->rows[i]));
        }
        hl_push(h,i<HL_BLOCKS ? i : 0xff); glFinish();
        if (i<HL_BLOCKS) assert(h->base[i] && h->base[i]==((savageTexObjPtr)sa->CurrentTexObj[0])->setup.physAddr);
    }
    assert(!glGetError());
    struct hl_result r={0};
    uint32_t seed=0x2545f491u*chip;   /* the same workload for every policy */
    for (unsigned frame=0;frame<frames;frame++) {
        struct { struct hl_counts n; } before={h->n};
        double start=h->cpu;
        unsigned last=0;
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        for (unsigned draw=0,u=0;draw<HL_DRAWS;draw++) {
            if (draw && !(draw%64)) glFlush();
            if (u<HL_UPDATES && draw==(u+1)*HL_DRAWS/(HL_UPDATES+1)) {
                /* The block the draws just before read: its reader is queued. */
                seed=seed*1103515245u+12345u;
                unsigned height=2u+(seed>>16)%15u,top=(seed>>8)%(HL_SIZE-height+1u);
                hl_update(h,names[last],last,top,height); hl_push(h,last); u++;
            } else if (draw&1) {
                last=(draw/2u+frame)%HL_BLOCKS;
                glBindTexture(GL_TEXTURE_2D,names[last]); hl_push(h,last);
            } else { glBindTexture(GL_TEXTURE_2D,names[HL_BLOCKS+(draw/2u&1u)]); hl_push(h,0xff); }
        }
        assert(!cm_swap(ctx));
        hl_advance(h);
        struct cm_cost cost; cm_get_cost(ctx,&cost);
        assert(!glGetError() && !cost.error && !cost.fallback_mask && !cost.software_spans && !h->f.m.rejected);
        double frame_us=h->cpu-start;
        printf("HLLIGHT chip=%u policy=%s gpu_draw_us=%.0f stage_us=%.0f frame=%u uploads=%u upload_kib=%u upload_waits=%u tail_waits=%u "
               "staged=%u folded=%u flushed=%u stage_full=%u direct=%u credit_waits=%u event_waits=%u batches=%u copy_batches=%u "
               "upload_wait_ms=%.2f credit_wait_ms=%.2f event_wait_ms=%.2f gpu_ms=%.2f frame_ms=%.2f fps=%.1f mismatches=%u\n",
               chip,hl_policy_name[policy],gpu_draw,stage_us,frame,h->n.uploads-before.n.uploads,(h->n.upload_bytes-before.n.upload_bytes)/1024u,
               h->n.upload_waits-before.n.upload_waits,h->n.tail_waits-before.n.tail_waits,h->n.staged-before.n.staged,
               h->n.folded-before.n.folded,h->n.flushed-before.n.flushed,
               h->n.stage_full-before.n.stage_full,h->n.direct-before.n.direct,h->n.credit_waits-before.n.credit_waits,
               h->n.event_waits-before.n.event_waits,h->n.batches-before.n.batches,h->n.copy_batches-before.n.copy_batches,
               (h->n.upload_wait_us-before.n.upload_wait_us)/1000,(h->n.credit_wait_us-before.n.credit_wait_us)/1000,
               (h->n.event_wait_us-before.n.event_wait_us)/1000,(h->n.gpu_busy-before.n.gpu_busy)/1000,frame_us/1000,
               1e6/frame_us,h->n.mismatches-before.n.mismatches);
        if (frame>=2) {
            /* Steady state: every frame after the first full one. */
            r.frames++; r.upload_waits+=h->n.upload_waits-before.n.upload_waits; r.staged+=h->n.staged-before.n.staged;
            r.stage_full+=h->n.stage_full-before.n.stage_full; r.credit_waits+=h->n.credit_waits-before.n.credit_waits;
            r.frame_ms+=frame_us/1000; r.wait_ms+=(h->n.upload_wait_us-before.n.upload_wait_us)/1000;
            r.upload_kib+=(h->n.upload_bytes-before.n.upload_bytes)/1024.0;
            r.batches+=h->n.batches-before.n.batches; r.folded+=h->n.folded-before.n.folded;
            r.flushed+=h->n.flushed-before.n.flushed;
        }
    }
    /* Drain: every queued draw is checked, and the texture heap holds the
     * GL image of every block. */
    glFinish();
    hl_fold_flush(h);   /* fold: close sends what no control carried (mesa_stage_close) */
    hl_block(h,h->tail);
    assert(!h->expect_count && h->f.m.draws==h->n.pushed && !h->stage.pending);
    if (policy!=HL_EARLY) for (unsigned b=0;b<HL_BLOCKS;b++)
        for (unsigned y=0;y<HL_SIZE;y++) for (unsigned x=0;x<HL_SIZE;x+=9) assert(hl_texel(h,h->base[b],x,y)==h->rows[b][y]);
    r.mismatches=h->n.mismatches; r.old_after=h->n.old_after; r.staged_new=h->n.staged_new; r.unordered=h->unordered;
    glDeleteTextures(HL_BLOCKS+2,names); cm_destroy(ctx);
    mesa_drm_destroy(h->f.m.drm); free(h->f.card); free(aperture); free(fb); free(h->words);
    return r;
}
static void hl_light(unsigned chip,bool full)
{
    const unsigned frames=full ? 8 : 5;
    /* GPU time per draw (trial: 100-550 ms GPU busy per second at ~23 fps
     * and ~1,000 draws per frame: 4-24 us) and the owner's cost of one
     * staged copy (45 us: a retained-claim submission; 240 us: the menu's
     * whole submit_us of a control, the pessimistic bound). */
    const struct { double gpu,stage; } rows[]={{12,45},{24,45},{12,240}};
    for (unsigned s=0;s<(full ? 3u : 1u);s++) {
        struct hl_result wait=hl_run(chip,HL_WAIT,rows[s].gpu,rows[s].stage,frames);
        struct hl_result stage=hl_run(chip,HL_STAGE,rows[s].gpu,rows[s].stage,frames);
        struct hl_result fold=hl_run(chip,HL_FOLD,rows[s].gpu,rows[s].stage,frames);
        assert(!wait.mismatches && !stage.mismatches && !fold.mismatches);
        /* Steady state: the reader-ticket wait blocks on most updates; the
         * staged and folded paths never wait, never fall back, and draws
         * issued before an update still sample the old texels after the CPU
         * has handed the new ones over. The fold adds no batch for its
         * copies: every copy rides a control's first submission, so it
         * submits as many batches as the wait policy, not one more per
         * update as Part 1 does. */
        assert(wait.upload_waits>=wait.frames*HL_UPDATES/2);
        assert(!stage.upload_waits && !stage.stage_full && stage.staged>=stage.frames*HL_UPDATES/2);
        assert(stage.old_after && stage.staged_new);
        assert(!fold.upload_waits && !fold.stage_full && fold.staged>=fold.frames*HL_UPDATES/2);
        assert(fold.folded+fold.flushed==fold.staged && !fold.flushed);
        assert(fold.old_after && fold.staged_new);
        assert(fold.batches<=wait.batches && fold.batches+stage.staged<=stage.batches);
        printf("HLLIGHT_SUMMARY chip=%u gpu_draw_us=%.0f stage_us=%.0f frames=%u upload_kib/frame=%.0f "
               "wait: upload_waits/frame=%.1f upload_wait_ms/frame=%.2f batches/frame=%.1f frame_ms=%.2f fps=%.1f "
               "stage: upload_waits=%u staged/frame=%.1f stage_full=%u credit_waits/frame=%.1f batches/frame=%.1f frame_ms=%.2f fps=%.1f "
               "fold: upload_waits=%u staged/frame=%.1f folded/frame=%.1f flushed/frame=%.1f stage_full=%u batches/frame=%.1f frame_ms=%.2f fps=%.1f "
               "old_texels_after_handover stage=%u fold=%u new_texels_after_copy stage=%u fold=%u\n",
               chip,rows[s].gpu,rows[s].stage,wait.frames,wait.upload_kib/wait.frames,
               (double)wait.upload_waits/wait.frames,wait.wait_ms/wait.frames,(double)wait.batches/wait.frames,
               wait.frame_ms/wait.frames,1000.0*wait.frames/wait.frame_ms,
               stage.upload_waits,(double)stage.staged/stage.frames,stage.stage_full,
               (double)stage.credit_waits/stage.frames,(double)stage.batches/stage.frames,
               stage.frame_ms/stage.frames,1000.0*stage.frames/stage.frame_ms,
               fold.upload_waits,(double)fold.staged/fold.frames,(double)fold.folded/fold.frames,(double)fold.flushed/fold.frames,
               fold.stage_full,(double)fold.batches/fold.frames,fold.frame_ms/fold.frames,1000.0*fold.frames/fold.frame_ms,
               stage.old_after,fold.old_after,stage.staged_new,fold.staged_new);
    }
    /* Negative control: no wait and no copy. Its direct stores land while
     * readers are still queued; the oracle sees the draws that sample
     * texels the GL program had not given them yet. */
    struct hl_result early=hl_run(chip,HL_EARLY,24,45,4);
    assert(early.unordered && early.mismatches);
    printf("fx-hllight chip=%u GPU-ordered lightmap uploads (stage and fold): zero upload waits in steady state, the fold without extra batches, ordering oracle (old texels before, new after), negative control: %u unordered stores, %u draws caught PASS\n",
           chip,early.unordered,early.mismatches);
}
