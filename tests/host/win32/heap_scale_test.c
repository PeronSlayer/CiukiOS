/* fx-q3cpu round 2: the production heap (Wine 10.0 heap.c through
 * sdk/win32/ntdll/heap.c) against the frozen previous CiukiOS heap
 * (heap_oracle.c, commit cbe9ce787) as an oracle of behaviour, not of block
 * choice (lead decision 2026-11-21 15:15, item 1):
 *
 *   diagnostics: identical random streams of allocate, allocate-zeroed,
 *     resize, resize-in-place-only and free on both heaps; for every live
 *     block both heaps must agree on success, alignment (8 bytes or more),
 *     HeapSize, the preserved prefix after a resize and zeroed bytes; a
 *     foreign (zeroed) pointer is refused by both; every 4096 steps the walk
 *     of each heap must report exactly the live blocks with their sizes and
 *     RtlValidateHeap must pass;
 *   timing ("timing" argument, i686 -O2, no sanitizer): ns per free+allocate
 *     pair of small blocks while N 64-KiB-plus blocks are live (Quake III's
 *     msvcrt heap holds Mesa's texture images; each was one segment of the
 *     previous heap), printed for both heaps.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "heap_host_vm.h"
#include "heap_host_core.h"
#include <time.h>
void *W32API oracle_RtlCreateHeap(ULONG, void *, uint32_t, uint32_t, void *, void *);
void *W32API oracle_RtlDestroyHeap(void *);
void *W32API oracle_RtlAllocateHeap(void *, ULONG, uint32_t);
BOOLEAN W32API oracle_RtlFreeHeap(void *, ULONG, void *);
void *W32API oracle_RtlReAllocateHeap(void *, ULONG, void *, uint32_t);
uint32_t W32API oracle_RtlSizeHeap(void *, ULONG, const void *);
BOOLEAN W32API oracle_RtlValidateHeap(void *, ULONG, const void *);
NTSTATUS W32API oracle_RtlWalkHeap(void *, struct w32_heap_entry *);
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static unsigned lcg(uint64_t *s) {
    *s = *s * 6364136223846793005ull + 1442695040888963407ull;
    return (unsigned)(*s >> 33);
}
#define LIVE 512u
struct side {
    void *heap;
    uint8_t *p[LIVE];
    void *(W32API *alloc)(void *, ULONG, uint32_t);
    BOOLEAN(W32API *release)(void *, ULONG, void *);
    void *(W32API *resize)(void *, ULONG, void *, uint32_t);
    uint32_t(W32API *size)(void *, ULONG, const void *);
    BOOLEAN(W32API *validate)(void *, ULONG, const void *);
    NTSTATUS(W32API *walk)(void *, struct w32_heap_entry *);
};
static uint32_t sizes[LIVE];
static uint8_t tags[LIVE];
/* HeapSize is exact on both heaps on i386 (the Wine side carries commit
 * dd22c706, third_party/wine/ntdll/patches); wine_lfh_shrunk notes LFH
 * blocks shrunk in place. */
static uint8_t wine_lfh_shrunk[LIVE];
/* On 64-bit host models only, an in-place LFH shrink can change bins
 * (BLOCK_ALIGN 16, 8-byte header): bounded and counted there, exact on i386. */
static unsigned host64_deviations;
static int size_matches(struct side *s, int wine, unsigned i, uint32_t reported) {
    (void)s;
    if (reported == sizes[i])
        return 1;
    if (sizeof(void *) == 8 && wine && wine_lfh_shrunk[i] && reported > sizes[i] && reported - sizes[i] < 256) {
        host64_deviations++;
        return 1;
    }
    return 0;
}
static void pattern(uint8_t *p, uint32_t n, uint8_t tag) {
    for (uint32_t i = 0; i < n; i++)
        p[i] = (uint8_t)(tag ^ i);
}
static int has_pattern(const uint8_t *p, uint32_t n, uint8_t tag) {
    for (uint32_t i = 0; i < n; i++)
        if (p[i] != (uint8_t)(tag ^ i))
            return 0;
    return 1;
}
/* The walk reports each live block once, with its requested size. Wine
 * 10.0's heap_walk lists an LFH group as one busy block and not the small
 * blocks inside it: on the Wine side a live block the walk does not list
 * must be an LFH block (BLOCK_FLAG_LFH in its header). */
static unsigned lfh_unlisted;
static void walk_live(struct side *s, int wine) {
    struct w32_heap_entry e;
    memset(&e, 0, sizeof(e));
    unsigned found = 0, live = 0, lfh = 0;
    for (unsigned i = 0; i < LIVE; i++) {
        live += !!s->p[i];
        lfh += wine && s->p[i] && (s->p[i][-1] & 0x80);
    }
    while (!s->walk(s->heap, &e)) {
        if (!(e.Flags & W32_HEAP_ENTRY_BUSY) || (e.Flags & W32_HEAP_ENTRY_REGION))
            continue;
        for (unsigned i = 0; i < LIVE; i++)
            if (s->p[i] == e.DataAddress) {
                CHECK(size_matches(s, wine, i, (uint32_t)e.DataSize));
                found++;
            }
    }
    CHECK(wine ? found + lfh == live : found == live);
    lfh_unlisted += lfh;
}
static void diagnostics(void) {
    struct side wine = {RtlCreateHeap(0, 0, 0, 0, 0, 0), {0}, RtlAllocateHeap, RtlFreeHeap, RtlReAllocateHeap,
                        RtlSizeHeap, RtlValidateHeap, RtlWalkHeap};
    struct side old = {oracle_RtlCreateHeap(HEAP_GROWABLE, 0, 0, 4096, 0, 0), {0}, oracle_RtlAllocateHeap,
                       oracle_RtlFreeHeap, oracle_RtlReAllocateHeap, oracle_RtlSizeHeap, oracle_RtlValidateHeap,
                       oracle_RtlWalkHeap};
    CHECK(wine.heap && old.heap);
    struct side *both[2] = {&wine, &old};
    uint64_t seed = 0xc1c105;
    uint64_t foreign[16] = {0};
    unsigned in_place_agree = 0, in_place_differ = 0;
    for (unsigned step = 1; step <= 120000; step++) {
        unsigned i = lcg(&seed) % LIVE, r = lcg(&seed);
        uint32_t n = r % 7 == 0 ? 1 + lcg(&seed) % (300 * 1024) : 1 + lcg(&seed) % 2048;
        if (!wine.p[i]) {
            ULONG flags = r % 5 == 0 ? HEAP_ZERO_MEMORY : 0;
            for (unsigned k = 0; k < 2; k++) {
                struct side *s = both[k];
                s->p[i] = s->alloc(s->heap, flags, n);
                CHECK(s->p[i] && !((uintptr_t)s->p[i] & 7) && s->size(s->heap, 0, s->p[i]) == n);
                if (flags)
                    for (uint32_t b = 0; b < n; b++)
                        CHECK(!s->p[i][b]);
            }
            sizes[i] = n;
            tags[i] = (uint8_t)r;
            wine_lfh_shrunk[i] = 0;
            pattern(wine.p[i], n, tags[i]);
            pattern(old.p[i], n, tags[i]);
        } else if (r % 3 == 0) {
            ULONG flags = r % 4 == 0 ? HEAP_REALLOC_IN_PLACE_ONLY : r % 4 == 1 ? HEAP_ZERO_MEMORY : 0;
            uint8_t *q[2];
            for (unsigned k = 0; k < 2; k++) {
                struct side *s = both[k];
                uint32_t prior = s->size(s->heap, 0, s->p[i]);
                int was_shrunk = !k && wine_lfh_shrunk[i];
                q[k] = s->resize(s->heap, flags, s->p[i], n);
                if (flags == HEAP_REALLOC_IN_PLACE_ONLY) {
                    /* Either heap may refuse to move; a success never moves. */
                    CHECK(!q[k] || q[k] == s->p[i]);
                    if (!q[k]) {
                        CHECK(size_matches(s, !k, i, s->size(s->heap, 0, s->p[i])) &&
                              has_pattern(s->p[i], sizes[i], tags[i]));
                        continue;
                    }
                }
                if (!k) /* BLOCK_FLAG_LFH; a moved block is a fresh, exact one */
                    wine_lfh_shrunk[i] = q[k] == s->p[i] && (was_shrunk || (n < sizes[i] && (q[k][-1] & 0x80)));
                uint32_t want = sizes[i];
                sizes[i] = n;
                CHECK(q[k] && !((uintptr_t)q[k] & 7) && size_matches(s, !k, i, s->size(s->heap, 0, q[k])));
                sizes[i] = want;
                uint32_t kept = n < sizes[i] ? n : sizes[i];
                CHECK(has_pattern(q[k], kept, tags[i]));
                if (flags == HEAP_ZERO_MEMORY) {
                    uint32_t from = kept;
                    if (sizeof(void *) == 8 && was_shrunk && prior > from) /* see size_matches */
                        from = prior < n ? prior : n;
                    for (uint32_t b = from; b < n; b++)
                        CHECK(!q[k][b]);
                }
            }
            if (flags == HEAP_REALLOC_IN_PLACE_ONLY && (!q[0] || !q[1])) {
                /* Diverging in-place decisions are block choice, not
                 * behaviour: free both so the streams stay comparable. */
                in_place_differ += !q[0] != !q[1];
                in_place_agree += !q[0] == !q[1];
                for (unsigned k = 0; k < 2; k++) {
                    struct side *s = both[k];
                    CHECK(s->release(s->heap, 0, q[k] ? q[k] : s->p[i]));
                    s->p[i] = 0;
                }
                continue;
            }
            in_place_agree += flags == HEAP_REALLOC_IN_PLACE_ONLY;
            for (unsigned k = 0; k < 2; k++) {
                both[k]->p[i] = q[k];
                pattern(q[k], n, tags[i]);
            }
            sizes[i] = n;
        } else {
            for (unsigned k = 0; k < 2; k++) {
                struct side *s = both[k];
                CHECK(has_pattern(s->p[i], sizes[i], tags[i]) && s->release(s->heap, 0, s->p[i]));
                s->p[i] = 0;
            }
        }
        if (step % 4096 == 0)
            for (unsigned k = 0; k < 2; k++) {
                struct side *s = both[k];
                CHECK(!s->release(s->heap, 0, &foreign[8]) && s->size(s->heap, 0, &foreign[8]) == 0xffffffffu);
                CHECK(s->validate(s->heap, 0, 0));
                walk_live(s, !k);
            }
    }
    for (unsigned i = 0; i < LIVE; i++)
        for (unsigned k = 0; k < 2; k++)
            if (both[k]->p[i])
                CHECK(both[k]->release(both[k]->heap, 0, both[k]->p[i]));
    CHECK(!RtlDestroyHeap(wine.heap) && !oracle_RtlDestroyHeap(old.heap));
    printf("PASS fx-q3cpu Wine heap behaves as the previous heap: 120000 steps, in-place resizes agreed %u, "
           "differed %u (block choice); LFH blocks not listed by the walk %u; 64-bit host LFH shrink deviations %u\n",
           in_place_agree, in_place_differ, lfh_unlisted, host64_deviations);
}
static uint64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + t.tv_nsec;
}
/* ns per free+allocate pair of small blocks with `images` large blocks live. */
static double pair_ns(int wine, unsigned images) {
    void *heap = wine ? RtlCreateHeap(0, 0, 0, 0, 0, 0) : oracle_RtlCreateHeap(HEAP_GROWABLE, 0, 0, 4096, 0, 0);
    void *(W32API *alloc)(void *, ULONG, uint32_t) = wine ? RtlAllocateHeap : oracle_RtlAllocateHeap;
    BOOLEAN(W32API *release)(void *, ULONG, void *) = wine ? RtlFreeHeap : oracle_RtlFreeHeap;
    static void *big[1024], *small[256];
    uint64_t seed = 7;
    for (unsigned i = 0; i < images; i++)
        CHECK((big[i] = alloc(heap, 0, 65536 + 4096 * (lcg(&seed) % 16))));
    for (unsigned i = 0; i < 256; i++)
        CHECK((small[i] = alloc(heap, 0, 16 + lcg(&seed) % 2000)));
    double best = 1e30;
    for (unsigned round = 0; round < 5; round++) {
        uint64_t start = now_ns();
        for (unsigned k = 0; k < 200000; k++) {
            unsigned i = lcg(&seed) % 256;
            CHECK(release(heap, 0, small[i]));
            CHECK((small[i] = alloc(heap, 0, 16 + lcg(&seed) % 2000)));
        }
        double ns = (double)(now_ns() - start) / 200000;
        if (ns < best)
            best = ns;
    }
    for (unsigned i = 0; i < 256; i++)
        CHECK(release(heap, 0, small[i]));
    for (unsigned i = 0; i < images; i++)
        CHECK(release(heap, 0, big[i]));
    if (wine)
        CHECK(!RtlDestroyHeap(heap));
    else
        CHECK(!oracle_RtlDestroyHeap(heap));
    return best;
}
int main(int argc, char **argv) {
    host_thread_begin();
    host_peb.ProcessHeap = RtlCreateHeap(HEAP_GROWABLE, 0, 0x100000, 0x10000, 0, 0);
    CHECK(host_peb.ProcessHeap);
    if (argc == 2 && !strcmp(argv[1], "timing")) {
        static const unsigned counts[] = {16, 128, 600};
        for (unsigned c = 0; c < 3; c++) {
            double old = pair_ns(0, counts[c]), wine = pair_ns(1, counts[c]);
            printf("HEAP_TIMING live_large=%u previous_ns=%.0f wine_ns=%.0f ratio=%.1f\n", counts[c], old, wine,
                   old / wine);
        }
        return 0;
    }
    diagnostics();
    return 0;
}
