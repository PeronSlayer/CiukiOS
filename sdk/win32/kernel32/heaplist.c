/* The heaps of the process, as Windows NT keeps them in PEB.ProcessHeaps:
 * the default heap, then every heap HeapCreate made and HeapDestroy did not
 * destroy. GetProcessHeaps and the Toolhelp heap walk read this list; the
 * walk itself is the ntdll heap's own RtlWalkHeap.
 * Microsoft Learn: GetProcessHeaps, CreateToolhelp32Snapshot, HEAPLIST32.
 * CiukiOS original code. SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#define K32_HEAPS_MAX 255u
static HANDLE heaps[K32_HEAPS_MAX];
static DWORD heap_count;
static volatile uint32_t heap_busy;
extern HANDLE W32API GetProcessHeap(void);
static void heap_lock(void) { while (__atomic_exchange_n(&heap_busy, 1, __ATOMIC_ACQUIRE)) {} }
static void heap_unlock(void) { __atomic_store_n(&heap_busy, 0, __ATOMIC_RELEASE); }
/* A heap beyond the table is still created, only not listed. */
void k32_heap_register(HANDLE h) {
  heap_lock();
  if (heap_count < K32_HEAPS_MAX) heaps[heap_count++] = h;
  heap_unlock();
}
void k32_heap_unregister(HANDLE h) {
  heap_lock();
  for (DWORD i = 0; i < heap_count; i++)
    if (heaps[i] == h) {
      heaps[i] = heaps[--heap_count];
      break;
    }
  heap_unlock();
}
/* The default heap first, then the others in creation order of the table.
 * Returns the number of heaps; at most `count` are stored (GetProcessHeaps). */
DWORD k32_heap_list(DWORD count, HANDLE *out) {
  HANDLE def = GetProcessHeap();
  DWORD n = 1;
  if (out && count) out[0] = def;
  heap_lock();
  for (DWORD i = 0; i < heap_count; i++) {
    if (heaps[i] == def) continue;
    if (out && n < count) out[n] = heaps[i];
    n++;
  }
  heap_unlock();
  return n;
}
int k32_heap_registered(HANDLE h) {
  if (!h) return 0;
  if (h == GetProcessHeap()) return 1;
  int found = 0;
  heap_lock();
  for (DWORD i = 0; i < heap_count; i++)
    if (heaps[i] == h) found = 1;
  heap_unlock();
  return found;
}
