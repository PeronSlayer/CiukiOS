/* fx-q3cpu: the production ntdll heap finds a block's segment by binary
 * search in an address-sorted index (heap.c owner()), checks the physical
 * neighbours against that segment, and keeps the retained-free total as a
 * running sum. The allocation, coalescing and retention decisions must be
 * those of the previous heap (heap_oracle.c, commit cbe9ce787, list walk):
 *
 *   differential: identical random operation streams on both heaps, with
 *     segments placed at random addresses (so index order differs from
 *     creation order); every result compared as (segment creation ordinal,
 *     offset in the segment), every map/unmap decision compared, foreign,
 *     interior and stale pointers rejected alike, RtlValidateHeap on both;
 *   scale: with hundreds of live segments (Quake III's process heap holds
 *     Mesa's texture images) the cost of a free no longer grows with the
 *     segment count ("timing" argument: non-sanitized build, ratio printed
 *     and bounded).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _DEFAULT_SOURCE
#include "../../../sdk/win32/ntdll/heap.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
struct ciuki_w32_compat w32_shims;
void *W32API oracle_RtlCreateHeap(ULONG, void *, uint32_t, uint32_t, void *, void *);
void *W32API oracle_RtlDestroyHeap(void *);
void *W32API oracle_RtlAllocateHeap(void *, ULONG, uint32_t);
BOOLEAN W32API oracle_RtlFreeHeap(void *, ULONG, void *);
void *W32API oracle_RtlReAllocateHeap(void *, ULONG, void *, uint32_t);
uint32_t W32API oracle_RtlSizeHeap(void *, ULONG, const void *);
BOOLEAN W32API oracle_RtlValidateHeap(void *, ULONG, const void *);
NTSTATUS W32API RtlInitializeCriticalSection(RTL_CRITICAL_SECTION *c) { (void)c; return 0; }
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *c) { (void)c; return 0; }
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *c) { (void)c; return 0; }
void W32API RtlRaiseStatus(NTSTATUS s) {
  printf("FAIL raise %lx\n", (unsigned long)s);
  exit(1);
}
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* An arena of fixed slots; a map takes a slot chosen by the arena's own
 * generator, so segment addresses are scattered and unordered. */
#define SLOT (1u << 20)
#define SLOTS 768u
#define MAPS 8192u
struct arena {
  uint8_t *base;
  uint8_t used[SLOTS];
  uint64_t rng;
  int scatter;
  struct { uint8_t *p; uint32_t bytes; int live, excluded; } maps[MAPS];
  unsigned nmaps, unmaps;
};
static struct arena new_arena, old_arena;
static unsigned lcg(uint64_t *s) { *s = *s * 6364136223846793005ull + 1442695040888963407ull; return (unsigned)(*s >> 33); }
static void *arena_map(struct arena *a, uint32_t n) {
  uint32_t bytes = (n + 4095) & ~4095u;
  CHECK(bytes <= SLOT && a->nmaps < MAPS);
  unsigned i = a->scatter ? lcg(&a->rng) % SLOTS : 0;
  for (unsigned k = 0; k < SLOTS && a->used[i]; k++)
    i = (i + 1) % SLOTS;
  CHECK(!a->used[i]);
  a->used[i] = 1;
  uint8_t *p = a->base + (size_t)i * SLOT;
  CHECK(!mprotect(p, SLOT, PROT_READ | PROT_WRITE));
  memset(p, 0, bytes);
  a->maps[a->nmaps].p = p; a->maps[a->nmaps].bytes = bytes; a->maps[a->nmaps].live = 1;
  a->maps[a->nmaps].excluded = 0;
  a->nmaps++;
  return p;
}
static void arena_unmap(struct arena *a, void *p, uint32_t n) {
  (void)n;
  size_t i = ((uint8_t *)p - a->base) / SLOT;
  CHECK((uint8_t *)p == a->base + i * SLOT && a->used[i]);
  a->used[i] = 0;
  for (unsigned k = a->nmaps; k--;)
    if (a->maps[k].live && a->maps[k].p == p) { a->maps[k].live = 0; break; }
  a->unmaps++;
  /* Released memory faults on any later access (use after release). */
  madvise(p, SLOT, MADV_DONTNEED);
  CHECK(!mprotect(p, SLOT, PROT_NONE));
}
static void *new_map(void *o, uint32_t n) { (void)o; return arena_map(&new_arena, n); }
static void new_unmap(void *o, void *p, uint32_t n) { (void)o; arena_unmap(&new_arena, p, n); }
static void *old_map(void *o, uint32_t n) { (void)o; return arena_map(&old_arena, n); }
static void old_unmap(void *o, void *p, uint32_t n) { (void)o; arena_unmap(&old_arena, p, n); }
static struct w32_services new_services = {.alloc = new_map, .free = new_unmap};
static struct w32_services old_services = {.alloc = old_map, .free = old_unmap};
const struct w32_services *w32_get_services(void) { return &new_services; }
const struct w32_services *oracle_get_services(void) { return &old_services; }

/* (creation ordinal among segment maps, offset); the heap header map and the
 * new heap's index arrays are not segments. */
static void mark_index(struct heap *h) {
  for (unsigned k = 0; k < new_arena.nmaps; k++)
    if (new_arena.maps[k].p == (uint8_t *)h->index && new_arena.maps[k].live)
      new_arena.maps[k].excluded = 1;
}
static void locate(struct arena *a, const void *p, long *ordinal, long *offset) {
  *ordinal = -1; *offset = 0;
  if (!p) return;
  long n = 0;
  for (unsigned k = 1; k < a->nmaps; k++) {
    if (a->maps[k].excluded) continue;
    if (a->maps[k].live && (const uint8_t *)p >= a->maps[k].p &&
        (const uint8_t *)p < a->maps[k].p + a->maps[k].bytes) {
      *ordinal = n; *offset = (const uint8_t *)p - a->maps[k].p; return;
    }
    n++;
  }
  CHECK(!"pointer outside every segment");
}
static unsigned segment_unmaps(struct arena *a) {
  unsigned n = 0;
  for (unsigned k = 1; k < a->nmaps; k++) n += !a->maps[k].live && !a->maps[k].excluded;
  return n;
}
static unsigned segment_maps(struct arena *a) {
  unsigned n = 0;
  for (unsigned k = 1; k < a->nmaps; k++) n += !a->maps[k].excluded;
  return n;
}
static uint32_t pick_size(uint64_t *rng) {
  unsigned r = lcg(rng) % 100;
  if (r < 55) return 1 + lcg(rng) % 256;            /* Mesa state, strings */
  if (r < 80) return 256 + lcg(rng) % 8192;         /* vertex/index staging */
  if (r < 93) return 8192 + lcg(rng) % 70000;       /* TNL conversion space */
  if (r < 98) return 70000 + lcg(rng) % 300000;     /* texture images */
  return 0x7f000u + lcg(rng) % 200000;              /* VirtualAlloc threshold */
}
#define LIVE 2048u
static void differential(unsigned seed, int scatter, ULONG flags, unsigned steps) {
  memset(new_arena.used, 0, sizeof(new_arena.used)); memset(old_arena.used, 0, sizeof(old_arena.used));
  new_arena.nmaps = old_arena.nmaps = new_arena.unmaps = old_arena.unmaps = 0;
  new_arena.scatter = old_arena.scatter = scatter;
  new_arena.rng = old_arena.rng = seed;
  void *hn = RtlCreateHeap(flags, 0, 0, 4096, 0, 0), *ho = oracle_RtlCreateHeap(flags, 0, 0, 4096, 0, 0);
  CHECK(hn && ho);
  mark_index(hn);
  static void *pn[LIVE], *po[LIVE];
  static uint32_t sz[LIVE];
  memset(pn, 0, sizeof(pn)); memset(po, 0, sizeof(po));
  uint64_t rng = seed * 2654435761u + 1;
  for (unsigned step = 0; step < steps; step++) {
    unsigned i = lcg(&rng) % LIVE, op = lcg(&rng) % 16;
    if (op < 7 && !pn[i]) {
      sz[i] = pick_size(&rng);
      ULONG f = lcg(&rng) % 8 == 0 ? 8u /* HEAP_ZERO_MEMORY */ : 0u;
      pn[i] = RtlAllocateHeap(hn, f, sz[i]); po[i] = oracle_RtlAllocateHeap(ho, f, sz[i]);
      CHECK(!pn[i] == !po[i]);
      if (pn[i]) { memset(pn[i], (int)i, sz[i] < 64 ? sz[i] : 64); memset(po[i], (int)i, sz[i] < 64 ? sz[i] : 64); }
    } else if (op < 12 && pn[i]) {
      CHECK(RtlFreeHeap(hn, 0, pn[i]) == oracle_RtlFreeHeap(ho, 0, po[i]));
      /* A stale pointer (double free) is refused by both. */
      if (lcg(&rng) % 64 == 0) CHECK(!RtlFreeHeap(hn, 0, pn[i]) && !oracle_RtlFreeHeap(ho, 0, po[i]));
      pn[i] = po[i] = 0;
    } else if (op < 14 && pn[i]) {
      uint32_t n = pick_size(&rng);
      ULONG f = lcg(&rng) % 6 == 0 ? 0x10u /* HEAP_REALLOC_IN_PLACE_ONLY */ : 0u;
      void *qn = RtlReAllocateHeap(hn, f, pn[i], n), *qo = oracle_RtlReAllocateHeap(ho, f, po[i], n);
      CHECK(!qn == !qo);
      if (qn) { pn[i] = qn; po[i] = qo; sz[i] = n; }
    } else if (op == 14 && pn[i]) {
      CHECK(RtlSizeHeap(hn, 0, pn[i]) == oracle_RtlSizeHeap(ho, 0, po[i]));
      /* Interior pointers are not blocks. */
      if (sz[i] > 24) CHECK(!RtlFreeHeap(hn, 0, (uint8_t *)pn[i] + 16) && !oracle_RtlFreeHeap(ho, 0, (uint8_t *)po[i] + 16));
    } else if (op == 15) {
      /* A pointer into no segment of this heap. */
      static uint64_t foreign[8];
      CHECK(!RtlFreeHeap(hn, 0, &foreign[2]) && !oracle_RtlFreeHeap(ho, 0, &foreign[2]));
      CHECK(RtlSizeHeap(hn, 0, &foreign[2]) == 0xffffffffu && oracle_RtlSizeHeap(ho, 0, &foreign[2]) == 0xffffffffu);
    }
    mark_index(hn);
    if (pn[i]) {
      long a, b, c, d;
      locate(&new_arena, pn[i], &a, &b); locate(&old_arena, po[i], &c, &d);
      if (a != c || b != d) { printf("FAIL step %u slot %u: new (%ld,%ld) old (%ld,%ld)\n", step, i, a, b, c, d); exit(1); }
    }
    CHECK(segment_unmaps(&new_arena) == segment_unmaps(&old_arena));
    CHECK(segment_maps(&new_arena) == segment_maps(&old_arena));
    if (step % 4096 == 0) CHECK(RtlValidateHeap(hn, 0, 0) && oracle_RtlValidateHeap(ho, 0, 0));
  }
  /* Every live block: same place, same size. */
  for (unsigned i = 0; i < LIVE; i++) {
    if (!pn[i]) continue;
    long a, b, c, d;
    locate(&new_arena, pn[i], &a, &b); locate(&old_arena, po[i], &c, &d);
    CHECK(a == c && b == d && RtlSizeHeap(hn, 0, pn[i]) == oracle_RtlSizeHeap(ho, 0, po[i]));
  }
  struct heap *h = hn;
  unsigned live = 0;
  for (struct segment *s = h->segments; s; s = s->next) live++;
  CHECK(live == h->count);
  for (unsigned k = 1; k < h->count; k++) CHECK((uintptr_t)h->index[k - 1] < (uintptr_t)h->index[k]);
  ULONG kept = 0;
  for (struct segment *s = h->segments; s; s = s->next)
    if (s != h->initial && !s->first->used && !s->first->next) kept += s->bytes;
  CHECK(kept == h->kept);
  CHECK(RtlValidateHeap(hn, 0, 0) && oracle_RtlValidateHeap(ho, 0, 0));
  CHECK(!RtlDestroyHeap(hn) && !oracle_RtlDestroyHeap(ho));
  for (unsigned k = 0; k < new_arena.nmaps; k++) CHECK(!new_arena.maps[k].live);
  for (unsigned k = 0; k < old_arena.nmaps; k++) CHECK(!old_arena.maps[k].live);
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
/* Free/alloc pairs of small blocks while SEGMENTS growth segments are live. */
static double timed(int oracle, unsigned segments, unsigned pairs) {
  void *(W32API *create)(ULONG, void *, uint32_t, uint32_t, void *, void *) = oracle ? oracle_RtlCreateHeap : RtlCreateHeap;
  void *(W32API *alloc)(void *, ULONG, uint32_t) = oracle ? oracle_RtlAllocateHeap : RtlAllocateHeap;
  BOOLEAN (W32API *release)(void *, ULONG, void *) = oracle ? oracle_RtlFreeHeap : RtlFreeHeap;
  void *(W32API *destroy)(void *) = oracle ? oracle_RtlDestroyHeap : RtlDestroyHeap;
  struct arena *a = oracle ? &old_arena : &new_arena;
  memset(a->used, 0, sizeof(a->used)); a->nmaps = a->unmaps = 0; a->scatter = 1; a->rng = 7;
  void *h = create(2, 0, 0, 4096, 0, 0);
  static void *big[SLOTS], *small[256];
  for (unsigned i = 0; i < segments; i++) CHECK((big[i] = alloc(h, 0, 100000)) != 0);
  for (unsigned i = 0; i < 256; i++) CHECK((small[i] = alloc(h, 0, 16 + i)) != 0);
  uint64_t rng = 3;
  double t0 = now();
  for (unsigned k = 0; k < pairs; k++) {
    unsigned i = lcg(&rng) % 256;
    CHECK(release(h, 0, small[i]));
    CHECK((small[i] = alloc(h, 0, 16 + (lcg(&rng) % 4096))) != 0);
  }
  double t = (now() - t0) / pairs * 1e9;
  destroy(h);
  return t;
}
int main(int argc, char **argv) {
  new_arena.base = mmap(0, (size_t)SLOT * SLOTS, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  old_arena.base = mmap(0, (size_t)SLOT * SLOTS, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  CHECK(new_arena.base != MAP_FAILED && old_arena.base != MAP_FAILED);
  if (argc > 1 && !strcmp(argv[1], "timing")) {
    unsigned counts[] = {16, 128, 600};
    for (unsigned c = 0; c < 3; c++) {
      double n = timed(0, counts[c], 200000), o = timed(1, counts[c], 200000);
      printf("HEAP_SCALE segments=%u new_ns_per_pair=%.1f old_ns_per_pair=%.1f ratio=%.1f\n", counts[c], n, o, o / n);
      if (counts[c] == 600) CHECK(o / n >= 3.0);
    }
    printf("PASS fx-q3cpu heap free cost independent of segment count\n");
    return 0;
  }
  for (unsigned seed = 1; seed <= 6; seed++) {
    differential(seed, seed & 1, 2 /* HEAP_GROWABLE */, 60000);
  }
  differential(11, 1, 2 | 0x20 /* HEAP_TAIL_CHECKING_ENABLED */, 20000);
  differential(12, 1, 2 | 0x40 /* HEAP_FREE_CHECKING_ENABLED */, 20000);
  printf("PASS fx-q3cpu heap matches the previous heap's decisions with a sorted segment index\n");
  return 0;
}
