/* fx-q3mesa: the production ntdll heap keeps wholly free growth segments
 * (up to RETAINED_FREE bytes) instead of unmapping one on every free that
 * empties it. A steady alloc/free that does not fit the initial commit maps
 * once; large blocks (VirtualAlloc threshold) are still returned at once;
 * the retained total stays bounded; destroy returns everything.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../sdk/win32/ntdll/heap.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct ciuki_w32_compat w32_shims;
static unsigned maps, unmaps;
static uint64_t mapped_bytes;
static void *map_pages(void *o, uint32_t n) {
  (void)o;
  uint32_t bytes = (n + 4095) & ~4095u;
  void *p = aligned_alloc(4096, bytes);
  if (p) {
    memset(p, 0, bytes);
    maps++;
    mapped_bytes += bytes;
  }
  return p;
}
static void unmap_pages(void *o, void *p, uint32_t n) {
  (void)o;
  unmaps++;
  mapped_bytes -= (n + 4095) & ~4095u;
  free(p);
}
static struct w32_services services = {.alloc = map_pages, .free = unmap_pages};
const struct w32_services *w32_get_services(void) { return &services; }
NTSTATUS W32API RtlInitializeCriticalSection(RTL_CRITICAL_SECTION *c) { (void)c; return 0; }
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *c) { (void)c; return 0; }
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *c) { (void)c; return 0; }
void W32API RtlRaiseStatus(NTSTATUS s) {
  printf("FAIL raise %lx\n", (unsigned long)s);
  exit(1);
}
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
int main(void) {
  void *h = RtlCreateHeap(2 /* HEAP_GROWABLE */, 0, 0, 4096, 0, 0);
  CHECK(h);
  unsigned base = maps;
  /* Mesa TNL converts a ubyte colour array into fresh float space for every
   * draw and frees it after the draw: 16 KiB never fits the 4-KiB commit. */
  for (unsigned i = 0; i < 1000; i++) {
    uint8_t *p = RtlAllocateHeap(h, 0, 16384);
    CHECK(p);
    p[0] = p[16383] = (uint8_t)i;
    CHECK(RtlFreeHeap(h, 0, p));
  }
  CHECK(maps == base + 1 && !unmaps);
  CHECK(RtlValidateHeap(h, 0, 0));
  /* The staging copy of a DRM command buffer: varying sizes up to 320 KiB.
   * The first pass may map while the kept set adapts; the second must not. */
  unsigned warm_maps = 0, warm_unmaps = 0;
  for (unsigned pass = 0; pass < 2; pass++) {
    if (pass) { warm_maps = maps; warm_unmaps = unmaps; }
    for (unsigned i = 0; i < 1000; i++) {
      uint32_t n = 4096 + (i * 7919u) % (320u * 1024u - 4096u);
      uint8_t *p = RtlAllocateHeap(h, 0, n);
      CHECK(p);
      p[n - 1] = 1;
      CHECK(RtlFreeHeap(h, 0, p));
    }
  }
  CHECK(warm_maps <= base + 64 && maps == warm_maps && unmaps == warm_unmaps);
  /* At or above the VirtualAlloc threshold every free still unmaps. */
  unsigned before = unmaps;
  for (unsigned i = 0; i < 4; i++) {
    void *p = RtlAllocateHeap(h, 0, 600 * 1024);
    CHECK(p && RtlFreeHeap(h, 0, p));
  }
  CHECK(unmaps == before + 4);
  /* Many simultaneous growth segments: those beyond the budget go back. */
  void *blocks[24];
  for (unsigned i = 0; i < 24; i++) CHECK((blocks[i] = RtlAllocateHeap(h, 0, 100 * 1024)));
  for (unsigned i = 0; i < 24; i++) CHECK(RtlFreeHeap(h, 0, blocks[i]));
  ULONG kept = 0;
  struct heap *heap = h;
  struct segment *initial = heap->segments;
  while (initial->next) initial = initial->next;
  for (struct segment *s = heap->segments; s; s = s->next)
    if (s != initial) {
      CHECK(!s->first->used && !s->first->next);
      kept += s->bytes;
    }
  CHECK(kept <= RETAINED_FREE && kept >= RETAINED_FREE / 2 && unmaps > before + 4);
  CHECK(RtlValidateHeap(h, 0, 0));
  /* Retained segments serve later requests without new mappings. */
  unsigned settled = maps;
  for (unsigned i = 0; i < 8; i++) CHECK((blocks[i] = RtlAllocateHeap(h, 0, 90 * 1024)));
  for (unsigned i = 0; i < 8; i++) CHECK(RtlFreeHeap(h, 0, blocks[i]));
  CHECK(maps == settled);
  CHECK(!RtlDestroyHeap(h) && maps == unmaps && !mapped_bytes);
  /* A bounded heap returns kept segments before it refuses a request. */
  void *bounded = RtlCreateHeap(0, 0, 256 * 1024, 4096, 0, 0);
  CHECK(bounded);
  void *first = RtlAllocateHeap(bounded, 0, 100 * 1024);
  CHECK(first && RtlFreeHeap(bounded, 0, first));
  void *second = RtlAllocateHeap(bounded, 0, 200 * 1024);
  CHECK(second && RtlFreeHeap(bounded, 0, second));
  CHECK(!RtlDestroyHeap(bounded) && maps == unmaps && !mapped_bytes);
  printf("PASS fx-q3mesa heap keeps free growth segments maps=%u kept=%lu\n", maps,
         (unsigned long)kept);
  return 0;
}
