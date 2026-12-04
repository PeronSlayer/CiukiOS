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
struct drm_submitq_batch {
    uint32_t words;     /* words of this batch still queued */
    bool fence;         /* closed: the driver writes its fence after the words */
    uint16_t tag;       /* the fence's hardware tag, issued at acceptance */
    uint64_t ticket;    /* the fence's ticket, issued at acceptance */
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
};
static inline void drm_submitq_init(struct drm_submitq *q, uint32_t *storage, uint32_t capacity)
{
    memset(q, 0, sizeof(*q));
    q->words = capacity ? storage : NULL; q->capacity = storage ? capacity : 0;
}
static inline bool drm_submitq_ready(const struct drm_submitq *q) { return q->capacity != 0; }
/* Anything waiting: words, or a fence whose words have all gone. */
static inline bool drm_submitq_pending(const struct drm_submitq *q) { return q->batch_count != 0; }
static inline uint32_t drm_submitq_words(const struct drm_submitq *q) { return q->used; }
/* The fences waiting (closed batches). */
static inline unsigned drm_submitq_fences(const struct drm_submitq *q)
{
    if (!q->batch_count) return 0;
    const struct drm_submitq_batch *tail = &q->batch[(q->batch_head + q->batch_count - 1u) % DRM_SUBMITQ_BATCHES];
    return q->batch_count - (tail->fence ? 0u : 1u);
}
/* Room for n more words, closed by a fence or not. An unfenced run joins
 * the open batch at the tail; anything behind a closed tail needs a record. */
static inline bool drm_submitq_room(const struct drm_submitq *q, uint32_t n)
{
    if (!q->capacity || n > q->capacity - q->used) return false;
    if (!q->batch_count) return true;
    const struct drm_submitq_batch *tail = &q->batch[(q->batch_head + q->batch_count - 1u) % DRM_SUBMITQ_BATCHES];
    return !tail->fence || q->batch_count < DRM_SUBMITQ_BATCHES;
}
/* Accept n words (n may be 0 for a fence alone) behind everything queued.
 * fence: the batch ends here and the driver owes its fence (ticket, tag).
 * false, nothing changed, without room. */
static inline bool drm_submitq_push(struct drm_submitq *q, const uint32_t *words, uint32_t n, bool fence,
                                    uint64_t ticket, uint16_t tag)
{
    if ((!n && !fence) || (n && !words) || !drm_submitq_room(q, n)) { q->refused++; return false; }
    struct drm_submitq_batch *tail = q->batch_count ?
        &q->batch[(q->batch_head + q->batch_count - 1u) % DRM_SUBMITQ_BATCHES] : NULL;
    if (!tail || tail->fence) {
        tail = &q->batch[(q->batch_head + q->batch_count++) % DRM_SUBMITQ_BATCHES];
        *tail = (struct drm_submitq_batch){0};
    }
    uint32_t at = (q->head + q->used) % q->capacity, first = q->capacity - at;
    if (first > n) first = n;
    if (first) memcpy(q->words + at, words, (size_t)first * sizeof(*words));
    if (n > first) memcpy(q->words, words + first, (size_t)(n - first) * sizeof(*words));
    q->used += n; tail->words += n;
    if (fence) { tail->fence = true; tail->ticket = ticket; tail->tag = tag; q->accepted_fences++; }
    q->accepted_words += n;
    if (q->used > q->high_water) q->high_water = q->used;
    return true;
}
/* The oldest batch, or NULL. Its next words are drm_submitq_span. */
static inline const struct drm_submitq_batch *drm_submitq_front(const struct drm_submitq *q)
{ return q->batch_count ? &q->batch[q->batch_head] : NULL; }
/* The oldest batch's next contiguous words (the ring may split a batch in
 * two spans); *n = 0 when its words have all gone. */
static inline const uint32_t *drm_submitq_span(const struct drm_submitq *q, uint32_t *n)
{
    const struct drm_submitq_batch *b = drm_submitq_front(q);
    uint32_t count = b ? b->words : 0;
    if (count > q->capacity - q->head) count = q->capacity - q->head;
    *n = count;
    return count ? q->words + q->head : NULL;
}
/* n words of the oldest batch reached the engine (n <= the span). */
static inline void drm_submitq_consume(struct drm_submitq *q, uint32_t n)
{
    struct drm_submitq_batch *b = q->batch_count ? &q->batch[q->batch_head] : NULL;
    if (!b || n > b->words) return;
    b->words -= n; q->used -= n; q->head = q->used ? (q->head + n) % q->capacity : 0;
}
/* The oldest batch is finished: its words have gone and, when it is closed,
 * its fence was written. An open batch without words is removed too (the
 * unfenced run has caught up with the engine). false while words remain. */
static inline bool drm_submitq_pop(struct drm_submitq *q)
{
    if (!q->batch_count || q->batch[q->batch_head].words) return false;
    q->batch_head = (q->batch_head + 1u) % DRM_SUBMITQ_BATCHES;
    if (!--q->batch_count) q->batch_head = 0;
    return true;
}
/* Everything queued is dropped (the engine was reset: no ticket of a
 * dropped fence ever completes). Counters stay. */
static inline void drm_submitq_discard(struct drm_submitq *q)
{ q->head = q->used = 0; q->batch_head = q->batch_count = 0; }
#endif
