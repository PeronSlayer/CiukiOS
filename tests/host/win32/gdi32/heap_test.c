/* fx-hlplay round 2: GDI's own memory comes from a private GDI heap.
 *
 * upd12a (Half-Life pid 23) made 100-550 W32_VM_ALLOC and as many
 * W32_VM_FREE a second during play, with 430-735 demand-zero faults: gdi32
 * took every object, region band array, clip intersection and saved DC
 * state straight from the services page allocator. This binary links the
 * production gdi32 with a counting heap service (HeapCreate, HeapDestroy,
 * HeapAlloc, HeapFree) and runs, per frame, what USER and a Quake-lineage engine ask of
 * GDI: a window DC's visible region built from rectangles (USER acquire),
 * the 640x480 RGB565 SRCCOPY frame blit, GetClipBox, SaveDC/RestoreDC and an
 * application clip. Every allocation must come from the heap (each heap
 * call here was one W32_VM_ALLOC/W32_VM_FREE pair before), none from the
 * services allocator, and the heap must be back to its level after each
 * frame.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long heap_calls, heap_frees, heap_live, heaps_created;

/* GDI creates one growable heap of its own (never the process heap). */
void *W32API HeapCreate(DWORD flags, DWORD initial, DWORD maximum) {
  assert(!flags && !initial && !maximum);
  heaps_created++;
  return (void *)0x4ea9;
}
BOOL W32API HeapDestroy(void *heap) {
  (void)heap;
  assert(!"GDI's heap lives as long as the process");
  return 0;
}
void *W32API HeapAlloc(void *heap, DWORD flags, DWORD n) {
  assert(heap == (void *)0x4ea9 && flags == 8 /* HEAP_ZERO_MEMORY */ && n);
  void *p = calloc(1, n);
  if (p) {
    heap_calls++;
    heap_live++;
  }
  return p;
}
BOOL W32API HeapFree(void *heap, DWORD flags, void *p) {
  assert(heap == (void *)0x4ea9 && !flags);
  if (p) {
    heap_frees++;
    heap_live--;
    free(p);
  }
  return 1;
}

static void no_damage(void *unused, const RECT *r) {
  (void)unused;
  (void)r;
}

int main(void) {
  static uint16_t screen[640 * 480];
  struct w32_dib target = test_dib(screen, 640, 480, 16, 0, 1);
  target.masks[0] = 0xf800;
  target.masks[1] = 0x7e0;
  target.masks[2] = 0x1f;
  HDC window = w32_gdi_surface_dc(&target, (POINT){0, 0}, no_damage, 0);
  assert(window);
  HDC memory = CreateCompatibleDC(window);
  struct {
    BITMAPINFOHEADER h;
    DWORD masks[3];
  } info = {{40, 640, -480, 1, 16, 3 /* BI_BITFIELDS */, 0, 0, 0, 0, 0}, {0xf800, 0x7e0, 0x1f}};
  void *bits = 0;
  long pages_before = test_allocations;
  HBITMAP frame = CreateDIBSection(window, (const BITMAPINFO *)&info, 0, &bits, 0, 0);
  assert(memory && frame && bits);
  /* The section's bits stay whole pages of their own (Wine 10.0
   * NtGdiCreateDIBSection: NtAllocateVirtualMemory), one allocation made
   * once, never per frame. */
  assert(test_allocations == pages_before + 1);
  HGDIOBJ old = SelectObject(memory, frame);
  assert(old);
  long services = test_allocations;
  long per_frame = -1, step[5] = {0};
  for (unsigned f = 0; f < 200; f++) {
    long live = heap_live, calls = heap_calls;
    memset(bits, (int)f, 640 * 480 * 2);
    /* USER acquire: the visible region from rectangles. */
    HRGN all = CreateRectRgn(0, 0, 0, 0), one = CreateRectRgn(0, 0, 640, 480),
         hole = CreateRectRgn(600, 0, 640, 40);
    assert(all && one && hole);
    assert(CombineRgn(all, all, one, RGN_OR) != ERROR && CombineRgn(all, all, hole, RGN_DIFF) != ERROR);
    assert(w32_gdi_set_visible_region(window, all));
    DeleteObject(one);
    DeleteObject(hole);
    DeleteObject(all);
    long mark = heap_calls;
    if (f == 1)
      step[0] = mark - calls;
    /* The engine's frame. */
    int saved = SaveDC(window);
    assert(saved);
    assert(IntersectClipRect(window, 0, 0, 640, 470) != ERROR);
    RECT box;
    assert(GetClipBox(window, &box) != ERROR && box.right == 640 && box.bottom == 470);
    if (f == 1)
      step[1] = heap_calls - mark;
    mark = heap_calls;
    assert(BitBlt(window, 0, 0, 640, 480, memory, 0, 0, SRCCOPY));
    if (f == 1)
      step[2] = heap_calls - mark;
    mark = heap_calls;
    assert(RestoreDC(window, saved));
    if (f == 1)
      step[3] = heap_calls - mark;
    /* SciTech MGL's present alone: one BitBlt on the held DC, no clip of
     * its own (Half-Life's software frame). */
    mark = heap_calls;
    assert(BitBlt(window, 0, 0, 640, 480, memory, 0, 0, SRCCOPY));
    if (f == 1)
      step[4] = heap_calls - mark;
    assert(screen[100 * 640 + 100] == (uint16_t)(f | f << 8));
    /* The first frame leaves the DC's visible region; later frames replace
     * it: nothing accumulates across frames. */
    assert(!f || heap_live == live);
    if (f == 1)
      per_frame = heap_calls - calls;
    assert(f < 1 || heap_calls - calls == per_frame);
  }
  assert(test_allocations == services); /* never the services page allocator */
  assert(heaps_created == 1);
  SelectObject(memory, old);
  DeleteObject(frame);
  DeleteDC(memory);
  DeleteDC(window);
  printf("PASS gdi heap: 200 frames, %ld heap blocks per frame (each a W32_VM_ALLOC/W32_VM_FREE pair "
         "before), 0 services allocations, heap level unchanged per frame; %ld allocations, %ld frees\n",
         per_frame, heap_calls, heap_frees);
  printf("COST gdi heap blocks per call: visible-region update=%ld SaveDC+IntersectClipRect+GetClipBox=%ld "
         "BitBlt(app clip)=%ld RestoreDC=%ld BitBlt(held DC, no app clip)=%ld\n",
         step[0], step[1], step[2], step[3], step[4]);
  test_reset();
  assert(heap_live == 0); /* process exit returns every GDI block */
  return 0;
}
