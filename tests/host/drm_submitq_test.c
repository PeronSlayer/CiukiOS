/* SPDX-License-Identifier: MIT
 * fx-q3submit: the family-neutral deferred submission queue
 * (src/kernel/drivers/video/drm/submitq.h) alone: order, fence records,
 * bounds, the ring's wrap, refusal without a side effect, discard. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "src/kernel/drivers/video/drm/submitq.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x); abort(); } } while (0)

static uint32_t next_in, next_out;
static void push(struct drm_submitq *q,uint32_t n,bool fence,uint64_t ticket,uint16_t tag)
{
    uint32_t words[64];
    CHECK(n<=64);
    for (uint32_t i=0;i<n;i++) words[i]=next_in+i;
    CHECK(drm_submitq_push(q,n ? words : NULL,n,fence,ticket,tag));
    next_in+=n;
}
/* Takes up to `limit` words of the oldest batch as the engine would. */
static uint32_t take(struct drm_submitq *q,uint32_t limit)
{
    uint32_t n=0; const uint32_t *span=drm_submitq_span(q,&n);
    if (n>limit) n=limit;
    for (uint32_t i=0;i<n;i++) CHECK(span[i]==next_out+i);
    drm_submitq_consume(q,n); next_out+=n;
    return n;
}
static void basics(void)
{
    uint32_t storage[32];
    struct drm_submitq q;
    drm_submitq_init(&q,storage,32);
    CHECK(drm_submitq_ready(&q) && !drm_submitq_pending(&q) && !drm_submitq_words(&q) && !drm_submitq_fences(&q));
    CHECK(!drm_submitq_front(&q) && !drm_submitq_pop(&q));
    /* An unfenced run, continued, then closed: one batch, one fence. */
    push(&q,5,false,0,0); push(&q,7,false,0,0);
    CHECK(q.batch_count==1 && drm_submitq_words(&q)==12 && !drm_submitq_fences(&q));
    push(&q,3,true,41,0x1234);
    CHECK(q.batch_count==1 && drm_submitq_fences(&q)==1 && drm_submitq_front(&q)->words==15);
    CHECK(drm_submitq_front(&q)->fence && drm_submitq_front(&q)->ticket==41 && drm_submitq_front(&q)->tag==0x1234);
    /* Behind a closed batch a new record; a fence without words is one too. */
    push(&q,4,false,0,0); push(&q,0,true,42,0x1235); push(&q,0,true,43,0x1236);
    CHECK(q.batch_count==3 && drm_submitq_fences(&q)==3 && drm_submitq_words(&q)==19);
    /* Words leave in order; a batch is popped only once its words are gone. */
    CHECK(take(&q,6)==6 && !drm_submitq_pop(&q) && take(&q,100)==9 && drm_submitq_front(&q)->words==0);
    CHECK(drm_submitq_pop(&q) && drm_submitq_front(&q)->ticket==42 && drm_submitq_front(&q)->words==4);
    CHECK(take(&q,100)==4 && drm_submitq_pop(&q) && drm_submitq_front(&q)->ticket==43 && !drm_submitq_front(&q)->words);
    uint32_t n=7; CHECK(!drm_submitq_span(&q,&n) && !n);
    CHECK(drm_submitq_pop(&q) && !drm_submitq_pending(&q) && !drm_submitq_words(&q));
    CHECK(q.accepted_words==19 && q.accepted_fences==3 && q.high_water==19 && !q.refused);
    /* An open run whose words have gone is removed like a finished batch. */
    push(&q,2,false,0,0); CHECK(take(&q,2)==2 && drm_submitq_pending(&q) && drm_submitq_pop(&q) && !drm_submitq_pending(&q));
    puts("drm submitq: unfenced runs join, a fence closes its batch, words and fences leave in order PASS");
}
static void bounds(void)
{
    uint32_t storage[16];
    struct drm_submitq q;
    drm_submitq_init(&q,storage,16);
    next_in=next_out=1000;
    /* The ring wraps (the queue never empties here): spans split at the
     * storage's end, order and fence tickets kept. */
    push(&q,9,true,0,0);
    uint64_t popped=0; bool wrapped=false;
    for (unsigned round=1;round<=200;round++) {
        push(&q,6,true,round,(uint16_t)round);
        CHECK(drm_submitq_words(&q)==15 && !drm_submitq_room(&q,2) && drm_submitq_room(&q,1));
        for (uint32_t left=6;left;) {
            uint32_t got=take(&q,left<4 ? left : 4);
            if (!got) { CHECK(drm_submitq_front(&q)->ticket==popped && drm_submitq_pop(&q)); popped++; }
            left-=got;
            if (q.head+drm_submitq_front(&q)->words>q.capacity) wrapped=true;
        }
    }
    CHECK(wrapped && popped>=198 && take(&q,100)+take(&q,100)+take(&q,100)>0);
    while (drm_submitq_pending(&q)) { (void)take(&q,100); if (!drm_submitq_front(&q)->words) CHECK(drm_submitq_pop(&q)); }
    CHECK(next_out==next_in);
    /* Too many words: refused, nothing changed. */
    uint32_t words[17]={0};
    push(&q,10,true,7,7);
    CHECK(!drm_submitq_push(&q,words,7,true,8,8) && q.refused==1 && drm_submitq_words(&q)==10 && q.batch_count==1);
    CHECK(!drm_submitq_push(&q,words,17,false,0,0) && q.refused==2);
    /* Nothing to accept, or words without a source: refused. */
    CHECK(!drm_submitq_push(&q,words,0,false,0,0) && !drm_submitq_push(&q,NULL,2,false,0,0) && q.refused==4);
    CHECK(take(&q,100)==10 && drm_submitq_pop(&q));
    /* Too many fences: DRM_SUBMITQ_BATCHES records, then no room; an open
     * tail still takes an unfenced continuation. */
    for (unsigned i=0;i<DRM_SUBMITQ_BATCHES;i++) push(&q,0,true,100+i,(uint16_t)i);
    CHECK(drm_submitq_fences(&q)==DRM_SUBMITQ_BATCHES && !drm_submitq_room(&q,0));
    CHECK(!drm_submitq_push(&q,NULL,0,true,999,9) && drm_submitq_fences(&q)==DRM_SUBMITQ_BATCHES);
    for (unsigned i=0;i<DRM_SUBMITQ_BATCHES;i++) {
        CHECK(drm_submitq_front(&q)->ticket==100+i && drm_submitq_pop(&q));
    }
    CHECK(!drm_submitq_pending(&q));
    for (unsigned i=0;i<DRM_SUBMITQ_BATCHES-1;i++) push(&q,0,true,200+i,0);
    push(&q,1,false,0,0);
    CHECK(q.batch_count==DRM_SUBMITQ_BATCHES && drm_submitq_room(&q,1) && drm_submitq_fences(&q)==DRM_SUBMITQ_BATCHES-1);
    push(&q,1,true,300,0);
    CHECK(!drm_submitq_room(&q,0) && drm_submitq_fences(&q)==DRM_SUBMITQ_BATCHES);
    /* Discard: empty, counters kept, usable again. */
    uint64_t accepted=q.accepted_words;
    drm_submitq_discard(&q);
    CHECK(!drm_submitq_pending(&q) && !drm_submitq_words(&q) && q.accepted_words==accepted);
    next_out=next_in; push(&q,16,true,1,1); CHECK(take(&q,100)==16 && drm_submitq_pop(&q));
    /* No storage: never ready, never room. */
    struct drm_submitq none;
    drm_submitq_init(&none,NULL,0);
    CHECK(!drm_submitq_ready(&none) && !drm_submitq_room(&none,0) && !drm_submitq_push(&none,words,1,true,1,1));
    drm_submitq_init(&none,storage,0);
    CHECK(!drm_submitq_ready(&none) && !drm_submitq_room(&none,1));
    puts("drm submitq: ring wrap keeps order, word and fence bounds refuse without a side effect, discard, no storage PASS");
}
/* fx-q3net2: lent chunks. The emitter writes into drm_submitq_buffer; a
 * batch from there is lent (no copy), the emitter gets another chunk, and
 * the lent chunk is free again only after its batch is popped or the queue
 * discarded. Free chunks are poisoned after every step: a word handed over
 * from a chunk nobody owns would show the poison. */
#define CHUNK 16u
#define CHUNKS 4u
static uint32_t chunk_store[CHUNK*CHUNKS];
static void poison_free(const struct drm_submitq *q)
{
    for (unsigned c=0;c<q->chunk_count;c++)
        if (q->free_chunks&(1u<<c)) for (unsigned i=0;i<CHUNK;i++) chunk_store[c*CHUNK+i]=0xdead0000u|c;
}
/* The emitter's next n words, numbered on, in its current chunk. */
static uint32_t *emit(struct drm_submitq *q,uint32_t n)
{
    uint32_t *b=drm_submitq_buffer(q);
    CHECK(b && n<=CHUNK);
    for (uint32_t i=0;i<n;i++) b[i]=next_in+i;
    next_in+=n;
    return b;
}
static void lending(void)
{
    uint32_t ring[32];
    struct drm_submitq q;
    drm_submitq_init(&q,ring,32);
    CHECK(!drm_submitq_buffer(&q) && !drm_submitq_lendable(&q,ring,1));
    CHECK(!drm_submitq_chunks(&q,chunk_store,CHUNK,1) && !drm_submitq_chunks(&q,chunk_store,CHUNK,DRM_SUBMITQ_CHUNKS+1));
    CHECK(drm_submitq_chunks(&q,chunk_store,CHUNK,CHUNKS));
    CHECK(drm_submitq_buffer(&q)==chunk_store && q.free_chunks==0xeu);
    next_in=next_out=5000;
    /* A batch from the emitter's chunk is lent: no copy, a new emitter
     * chunk, its words handed over from where the emitter wrote them. */
    uint32_t *b=emit(&q,10);
    CHECK(drm_submitq_accept(&q,b,10,true,1,0x11));
    CHECK(q.lent_total==10 && !q.copied_words && !q.used && drm_submitq_words(&q)==10 && drm_submitq_fences(&q)==1);
    CHECK(drm_submitq_buffer(&q)!=b && !(q.free_chunks&1u));
    uint32_t n=0; CHECK(drm_submitq_span(&q,&n)==b && n==10);
    poison_free(&q);
    /* The emitter's next words go to the other chunk; the lent ones stay. */
    uint32_t *c=emit(&q,6);
    for (unsigned i=0;i<10;i++) CHECK(b[i]==5000+i);
    /* Part of a chunk (the feed took its first words) can be lent too. */
    CHECK(drm_submitq_accept(&q,c+2,4,false,0,0) && q.lent_total==14);
    next_out=5000;
    /* Words from elsewhere are copied into the ring, behind, in order. */
    push(&q,3,true,2,0x12);
    CHECK(q.copied_words==3 && q.batch_count==3 && drm_submitq_fences(&q)==2);
    poison_free(&q);
    /* Hand-over in order: the lent batch, the lent part, the ring batch. */
    CHECK(take(&q,4)==4 && !drm_submitq_pop(&q) && take(&q,100)==6 && drm_submitq_pop(&q));
    CHECK(q.free_chunks&1u);   /* chunk 0 back only now, after its last word */
    poison_free(&q);
    next_out=5012;   /* the feed wrote c[0..1] directly */
    CHECK(take(&q,100)==4 && drm_submitq_pop(&q) && take(&q,100)==3 && drm_submitq_pop(&q));
    CHECK(!drm_submitq_pending(&q) && !drm_submitq_words(&q) && !drm_submitq_fences(&q));
    CHECK(__builtin_popcount(q.free_chunks)==CHUNKS-1 && !(q.free_chunks&(1u<<q.emitter)));
    /* A fence alone closes an open lent batch (no second record). */
    b=emit(&q,5); CHECK(drm_submitq_accept(&q,b,5,false,0,0));
    CHECK(drm_submitq_push(&q,NULL,0,true,3,0x13) && q.batch_count==1 && drm_submitq_fences(&q)==1);
    /* An unfenced ring run never joins an open lent batch (its own record). */
    b=emit(&q,5); CHECK(drm_submitq_accept(&q,b,5,false,0,0) && q.batch_count==2);
    push(&q,2,false,0,0); CHECK(q.batch_count==3 && drm_submitq_fences(&q)==1);
    while (drm_submitq_pending(&q)) { (void)take(&q,100); CHECK(drm_submitq_pop(&q)); poison_free(&q); }
    CHECK(next_out==next_in && __builtin_popcount(q.free_chunks)==CHUNKS-1);
    /* No free chunk: the batch is copied, the emitter keeps its chunk. */
    for (unsigned i=0;i<CHUNKS-1;i++) { b=emit(&q,4); CHECK(drm_submitq_accept(&q,b,4,true,10+i,0)); }
    CHECK(!q.free_chunks);
    uint64_t copied=q.copied_words; b=emit(&q,4);
    CHECK(!drm_submitq_lendable(&q,b,4) && drm_submitq_room_for(&q,b,4));
    CHECK(drm_submitq_accept(&q,b,4,true,20,0) && q.copied_words==copied+4 && drm_submitq_buffer(&q)==b);
    /* Words outside the emitter's chunk, or past its end, are never lent. */
    CHECK(!drm_submitq_lendable(&q,ring,1));
    /* A fault mid-feed: discard returns every lent chunk; nothing of them
     * is handed over later. */
    CHECK(take(&q,2)==2);
    drm_submitq_discard(&q);
    CHECK(!drm_submitq_pending(&q) && !drm_submitq_words(&q) && !q.lent_words && !drm_submitq_fences(&q));
    CHECK(__builtin_popcount(q.free_chunks)==CHUNKS-1 && !(q.free_chunks&(1u<<q.emitter)));
    n=1; CHECK(!drm_submitq_span(&q,&n) && !n);
    next_out=next_in;
    b=emit(&q,CHUNK); CHECK(!drm_submitq_lendable(&q,b,CHUNK+1) && drm_submitq_lendable(&q,b+CHUNK,0)==false);
    CHECK(drm_submitq_accept(&q,b,CHUNK,true,30,0) && take(&q,100)==CHUNK && drm_submitq_pop(&q));
    /* Records: lending needs one; a full table refuses (the caller waits). */
    for (unsigned i=0;i<DRM_SUBMITQ_BATCHES;i++) push(&q,0,true,100+i,0);
    b=emit(&q,2); CHECK(!drm_submitq_lendable(&q,b,2) && !drm_submitq_room_for(&q,b,2));
    drm_submitq_discard(&q);
    puts("drm submitq: lent chunks hand over the emitter's own words without a copy, in order with ring batches; a chunk is free only after its batch or a discard; copy without a free chunk PASS");
}
int main(void)
{
    basics();
    bounds();
    lending();
    return 0;
}
