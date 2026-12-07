/* SPDX-License-Identifier: MIT
 * fx-q3submit: the deferred submission queue of a DRM family whose engine
 * takes its command words through a register window (PIO, "faked DMA").
 *
 * Upstream model. A Linux DRM driver with command DMA copies the verified
 * words into DMA pages the engine fetches by itself while the ioctl's
 * caller goes on (v6.1.100 drivers/gpu/drm/savage/savage_bci.c
 * savage_dma_alloc 381-436 and savage_dma_flush 438-520; the mga, r128 and
 * radeon modules do the same with their primary and vertex buffers), and
 * the caller waits only when every page is still owed to the engine
 * (savage_dma_wait 353-378). A chip without usable command DMA gets the
 * faked buffer instead (savage_fake_dma_flush 523-558: the same pages
 * written into the BCI by the CPU, each behind BEGIN_BCI's FIFO wait), so
 * there the caller itself waits for the engine.
 *
 * This queue is the kernel memory that stands for those DMA pages on such
 * a chip: words the engine had no room for wait here, in submission order,
 * and the family's driver hands them over later without waiting (at its
 * client's next request and from the display worker, drm.h drm_driver
 * drain). Nothing is reordered, merged across a fence or dropped: a batch
 * is a run of words optionally closed by the driver's completion fence,
 * whose ticket and tag were issued when the batch was accepted. The queue
 * is bounded (the caller's storage and DRM_SUBMITQ_BATCHES fences); a full
 * queue is the driver's back-pressure, exactly where savage_dma_wait
 * blocks.
 *
 * fx-q3net2: lent buffers. Upstream's DMA pages are written once, by the
 * verifier's emitter, and the engine fetches them from there; a page is not
 * written again until the engine has consumed it (savage_dma_wait on the
 * page's age). Copying the words the FIFO had no room for into the ring was
 * a second write of every deferred word with no upstream counterpart. With
 * chunks (drm_submitq_chunks) the emitter writes into a chunk the queue
 * hands out (drm_submitq_buffer); a batch the FIFO has no room for is lent
 * to the queue as it is (drm_submitq_lend: no copy), the emitter gets a
 * free chunk instead, and the lent chunk becomes free again only when its
 * batch has been popped (every word handed to the engine) or the queue is
 * discarded (engine reset: none of its words is ever handed over). So the
 * words a lent batch hands over are exactly the words the emitter wrote and
 * the verifier checked: between lend and pop nothing hands that chunk to a
 * writer. Words from anywhere else (or without a free chunk) are copied
 * into the ring as before (drm_submitq_accept chooses). Lent and ring
 * batches keep one submission order: each batch has its own record.
 *
 * Family neutral and header only: no allocation, no clock, no locking (the
 * owner's own exclusion covers every call). Host test:
 * tests/host/drm_submitq_test.c. */
#ifndef CIUKI_DRM_SUBMITQ_H
#define CIUKI_DRM_SUBMITQ_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
/* The kernel's and the host's memcpy/memset alike (no <string.h> in the
 * freestanding build). */
void *memcpy(void *,const void *,size_t);
void *memset(void *,int,size_t);
/* Fences that may wait at once (a batch record per fence, plus the open
 * unfenced run at the tail). */
#define DRM_SUBMITQ_BATCHES 64u
/* fx-q3net2: lendable chunks at most (a bit each in free_chunks). */
#define DRM_SUBMITQ_CHUNKS 32u
struct drm_submitq_batch {
    uint32_t words;     /* words of this batch still queued */
    bool fence;         /* closed: the driver writes its fence after the words */
    uint16_t tag;       /* the fence's hardware tag, issued at acceptance */
    uint64_t ticket;    /* the fence's ticket, issued at acceptance */
    /* fx-q3net2: a lent batch's next word (in chunk `chunk`); NULL and -1
     * for words in the ring. */
    const uint32_t *loan;
    int chunk;
};
struct drm_submitq {
    uint32_t *words;            /* ring storage, capacity words */
    uint32_t capacity, head, used;
    struct drm_submitq_batch batch[DRM_SUBMITQ_BATCHES];
    unsigned batch_head, batch_count;
    /* Since drm_submitq_init: accepted words and fences, the largest
     * number of words waiting, pushes refused for lack of room. */
    uint64_t accepted_words, accepted_fences, refused;
    uint32_t high_water;
    /* fx-q3net2: the closed batches waiting (lent and ring batches may both
     * be open, so the tail alone no longer tells); the lendable chunks of
     * chunk_words words, free ones as bits, the one the emitter writes;
     * words waiting in lent chunks; since init, words accepted by a copy
     * into the ring and by a loan. */
    unsigned fences;
    uint32_t *chunks, chunk_words;
    unsigned chunk_count, emitter;
    uint32_t free_chunks, lent_words;
    uint64_t copied_words, lent_total;
};
static inline void drm_submitq_init(struct drm_submitq *q, uint32_t *storage, uint32_t capacity)
{
    memset(q, 0, sizeof(*q));
    q->words = capacity ? storage : NULL; q->capacity = storage ? capacity : 0;
}
/* fx-q3net2: `count` (2..DRM_SUBMITQ_CHUNKS) chunks of `chunk_words` words
 * at `chunks` for the emitter, on a ready and empty queue; chunk 0 is the
 * emitter's first. false, nothing changed, otherwise. */
static inline bool drm_submitq_chunks(struct drm_submitq *q, uint32_t *chunks, uint32_t chunk_words, unsigned count)
{
    if (!q->capacity || q->batch_count || !chunks || !chunk_words || count < 2 || count > DRM_SUBMITQ_CHUNKS) return false;
    q->chunks = chunks; q->chunk_words = chunk_words; q->chunk_count = count; q->emitter = 0;
    q->free_chunks = (count == 32u ? UINT32_MAX : (1u << count) - 1u) & ~1u;
    return true;
}
/* The emitter's chunk (chunk_words words), NULL without chunks. Words
 * written there reach the engine only through a lend or a push. */
static inline uint32_t *drm_submitq_buffer(const struct drm_submitq *q)
{ return q->chunk_count ? q->chunks + (size_t)q->emitter * q->chunk_words : NULL; }
static inline struct drm_submitq_batch *drm_submitq_tail(struct drm_submitq *q)
{ return q->batch_count ? &q->batch[(q->batch_head + q->batch_count - 1u) % DRM_SUBMITQ_BATCHES] : NULL; }
static inline bool drm_submitq_ready(const struct drm_submitq *q) { return q->capacity != 0; }
/* Anything waiting: words, or a fence whose words have all gone. */
static inline bool drm_submitq_pending(const struct drm_submitq *q) { return q->batch_count != 0; }
static inline uint32_t drm_submitq_words(const struct drm_submitq *q) { return q->used + q->lent_words; }
/* The fences waiting (closed batches). */
static inline unsigned drm_submitq_fences(const struct drm_submitq *q) { return q->fences; }
/* Room for n more ring words, closed by a fence or not. An unfenced run
 * joins the open ring batch at the tail (a fence alone closes any open
 * tail); anything else needs a record. */
static inline bool drm_submitq_room(const struct drm_submitq *q, uint32_t n)
{
    if (!q->capacity || n > q->capacity - q->used) return false;
    if (!q->batch_count) return true;
    const struct drm_submitq_batch *tail = &q->batch[(q->batch_head + q->batch_count - 1u) % DRM_SUBMITQ_BATCHES];
    return (!tail->fence && (!n || tail->chunk < 0)) || q->batch_count < DRM_SUBMITQ_BATCHES;
}
/* fx-q3net2: words [p, p+n) lie in the emitter's chunk, a free chunk can
 * replace it and a record is free: drm_submitq_lend takes them as they are. */
static inline bool drm_submitq_lendable(const struct drm_submitq *q, const uint32_t *p, uint32_t n)
{
    if (!q->chunk_count || !n || !p || !q->free_chunks || q->batch_count >= DRM_SUBMITQ_BATCHES) return false;
    uintptr_t base = (uintptr_t)drm_submitq_buffer(q), at = (uintptr_t)p;
    return at >= base && (at - base) / sizeof(*p) <= q->chunk_words && n <= q->chunk_words - (uint32_t)((at - base) / sizeof(*p));
}
static inline bool drm_submitq_room_for(const struct drm_submitq *q, const uint32_t *p, uint32_t n)
{ return drm_submitq_lendable(q, p, n) || drm_submitq_room(q, n); }
/* Accept n words (n may be 0 for a fence alone) behind everything queued.
 * fence: the batch ends here and the driver owes its fence (ticket, tag).
 * false, nothing changed, without room. */
static inline bool drm_submitq_push(struct drm_submitq *q, const uint32_t *words, uint32_t n, bool fence,
                                    uint64_t ticket, uint16_t tag)
{
    if ((!n && !fence) || (n && !words) || !drm_submitq_room(q, n)) { q->refused++; return false; }
    struct drm_submitq_batch *tail = drm_submitq_tail(q);
    if (!tail || tail->fence || (n && tail->chunk >= 0)) {
        tail = &q->batch[(q->batch_head + q->batch_count++) % DRM_SUBMITQ_BATCHES];
        *tail = (struct drm_submitq_batch){.chunk = -1};
    }
    uint32_t at = (q->head + q->used) % q->capacity, first = q->capacity - at;
    if (first > n) first = n;
    if (first) memcpy(q->words + at, words, (size_t)first * sizeof(*words));
    if (n > first) memcpy(q->words, words + first, (size_t)(n - first) * sizeof(*words));
    q->used += n; tail->words += n;
    if (fence) { tail->fence = true; tail->ticket = ticket; tail->tag = tag; q->accepted_fences++; q->fences++; }
    q->accepted_words += n; q->copied_words += n;
    if (q->used + q->lent_words > q->high_water) q->high_water = q->used + q->lent_words;
    return true;
}
/* fx-q3net2: accept words [p, p+n) of the emitter's chunk without copying
 * them: the batch keeps them where they are, the chunk is the queue's until
 * the batch is popped (or discarded), and the emitter writes into a free
 * chunk from now on (drm_submitq_buffer). false, nothing changed, unless
 * drm_submitq_lendable. */
static inline bool drm_submitq_lend(struct drm_submitq *q, const uint32_t *p, uint32_t n, bool fence,
                                    uint64_t ticket, uint16_t tag)
{
    if (!drm_submitq_lendable(q, p, n)) return false;
    unsigned next = 0;
    while (!(q->free_chunks & (1u << next))) next++;
    struct drm_submitq_batch *b = &q->batch[(q->batch_head + q->batch_count++) % DRM_SUBMITQ_BATCHES];
    *b = (struct drm_submitq_batch){.words = n, .loan = p, .chunk = (int)q->emitter};
    if (fence) { b->fence = true; b->ticket = ticket; b->tag = tag; q->accepted_fences++; q->fences++; }
    q->free_chunks &= ~(1u << next); q->emitter = next;
    q->lent_words += n; q->accepted_words += n; q->lent_total += n;
    if (q->used + q->lent_words > q->high_water) q->high_water = q->used + q->lent_words;
    return true;
}
/* Lend when the words are the emitter's and a chunk is free, else copy. */
static inline bool drm_submitq_accept(struct drm_submitq *q, const uint32_t *words, uint32_t n, bool fence,
                                      uint64_t ticket, uint16_t tag)
{ return drm_submitq_lend(q, words, n, fence, ticket, tag) || drm_submitq_push(q, words, n, fence, ticket, tag); }
/* The oldest batch, or NULL. Its next words are drm_submitq_span. */
static inline const struct drm_submitq_batch *drm_submitq_front(const struct drm_submitq *q)
{ return q->batch_count ? &q->batch[q->batch_head] : NULL; }
/* The oldest batch's next contiguous words (the ring may split a batch in
 * two spans); *n = 0 when its words have all gone. */
static inline const uint32_t *drm_submitq_span(const struct drm_submitq *q, uint32_t *n)
{
    const struct drm_submitq_batch *b = drm_submitq_front(q);
    uint32_t count = b ? b->words : 0;
    if (b && b->chunk >= 0) { *n = count; return count ? b->loan : NULL; }
    if (count > q->capacity - q->head) count = q->capacity - q->head;
    *n = count;
    return count ? q->words + q->head : NULL;
}
/* n words of the oldest batch reached the engine (n <= the span). */
static inline void drm_submitq_consume(struct drm_submitq *q, uint32_t n)
{
    struct drm_submitq_batch *b = q->batch_count ? &q->batch[q->batch_head] : NULL;
    if (!b || n > b->words) return;
    b->words -= n;
    if (b->chunk >= 0) { b->loan += n; q->lent_words -= n; return; }
    q->used -= n; q->head = q->used ? (q->head + n) % q->capacity : 0;
}
/* The oldest batch is finished: its words have gone and, when it is closed,
 * its fence was written. An open batch without words is removed too (the
 * unfenced run has caught up with the engine). false while words remain. */
static inline bool drm_submitq_pop(struct drm_submitq *q)
{
    if (!q->batch_count || q->batch[q->batch_head].words) return false;
    const struct drm_submitq_batch *b = &q->batch[q->batch_head];
    if (b->fence) q->fences--;
    /* fx-q3net2: every word of a lent chunk reached the engine: free again. */
    if (b->chunk >= 0) q->free_chunks |= 1u << b->chunk;
    q->batch_head = (q->batch_head + 1u) % DRM_SUBMITQ_BATCHES;
    if (!--q->batch_count) q->batch_head = 0;
    return true;
}
/* Everything queued is dropped (the engine was reset: no ticket of a
 * dropped fence ever completes). Counters stay. */
static inline void drm_submitq_discard(struct drm_submitq *q)
{
    /* fx-q3net2: lent chunks come back (their words are never handed over). */
    for (unsigned i = 0; i < q->batch_count; i++) {
        const struct drm_submitq_batch *b = &q->batch[(q->batch_head + i) % DRM_SUBMITQ_BATCHES];
        if (b->chunk >= 0) q->free_chunks |= 1u << b->chunk;
    }
    q->head = q->used = 0; q->batch_head = q->batch_count = 0; q->fences = 0; q->lent_words = 0;
}
#endif
