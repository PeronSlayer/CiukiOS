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
int main(void)
{
    basics();
    bounds();
    return 0;
}
