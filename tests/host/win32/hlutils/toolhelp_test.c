/* fx-gap61 w32r3: Heap32ListFirst/Next and Heap32First/Next over the production ntdll heap
 * (sdk/win32/ntdll/heap.c, RtlWalkHeap) and the KERNEL32 heap list (heaplist.c); only the
 * kernel snapshot service and the heap pages are faked.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/ntdll/heap.c"
#define heap_lock k32_heaplist_lock     /* Wine heap.c has static heap_lock/heap_unlock too */
#define heap_unlock k32_heaplist_unlock
#include "../../../../sdk/win32/kernel32/heaplist.c"
#undef heap_lock
#undef heap_unlock
#define snapshot k32_toolhelp_snapshot
#define entry k32_toolhelp_entry
#define process k32_toolhelp_process
#define thread k32_toolhelp_thread
#define module k32_toolhelp_module
#include "../../../../sdk/win32/kernel32/toolhelp.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct ciuki_w32_compat w32_shims;
static DWORD error, snapshots_open, snapshot_flags, fake_pid = 77;
static HANDLE default_heap;
void W32API SetLastError(DWORD e) { error = e; }
DWORD W32API GetLastError(void) { return error; }
DWORD W32API GetCurrentProcessId(void) { return fake_pid; }
HANDLE W32API GetProcessHeap(void) {
  if (!default_heap) default_heap = RtlCreateHeap(HEAP_GROWABLE, 0, 0, 0, 0, 0);
  return default_heap;
}
HANDLE W32API HeapCreate(DWORD f, DWORD initial, DWORD max) {
  HANDLE h = RtlCreateHeap(f, 0, max, initial, 0, 0);
  if (h) k32_heap_register(h);
  return h;
}
BOOL W32API HeapDestroy(HANDLE h) { if (RtlDestroyHeap(h)) return 0; k32_heap_unregister(h); return 1; }
BOOL W32API CloseHandle(HANDLE h) { k32_toolhelp_forget(h); assert(snapshots_open); snapshots_open--; return 1; }
ULONG W32API RtlNtStatusToDosError(NTSTATUS s) { return s == STATUS_INVALID_PARAMETER ? 87 : 1; }
int k32_status(int32_t s) { return !s; }
void *k32_alloc(DWORD n) { return calloc(1, n); }
void k32_free(void *p, DWORD n) { (void)n; free(p); }
static unsigned next_snapshot = 0x700;
int32_t w32_ciuki_call(void *record, uint32_t size) {
  struct ciuki_w32_snapshot_args *a = record;
  assert(size == sizeof(*a) && a->action == 1);
  snapshot_flags = a->flags;
  a->result = next_snapshot++;
  snapshots_open++;
  return 0;
}
/* fx-q3cpu round 2: the heap is Wine 10.0's; its virtual memory comes from
 * the host NT model (tests/host/win32/heap_host_vm.c), its lock is a single-
 * threaded stand-in, its TEB a static one. */
static struct w32_services services;
const struct w32_services *w32_get_services(void) { return &services; }
_Thread_local struct w32_teb *w32_model_teb;
NTSTATUS W32API RtlInitializeCriticalSectionAndSpinCount(RTL_CRITICAL_SECTION *c, ULONG s) {
  return RtlInitializeCriticalSectionEx(c, s, 0x10000000u);
}
NTSTATUS W32API RtlInitializeCriticalSectionEx(RTL_CRITICAL_SECTION *c, ULONG s, ULONG flags) {
  /* The real heap names a forced debug block through Spare[0]. Allocate
   * it outside the NT heap being enumerated, preserving its busy counts.
   * This fixture has one executing thread and never contends. */
  memset(c, 0, sizeof(*c)); c->LockCount = -1; c->SpinCount = s;
  if (flags & 0x10000000u) {
    RTL_CRITICAL_SECTION_DEBUG *d = calloc(1, sizeof(*d));
    if (!d) return STATUS_NO_MEMORY;
    d->CriticalSection = c;
    d->ProcessLocksList.Flink = d->ProcessLocksList.Blink = &d->ProcessLocksList;
    c->DebugInfo = d;
  } else c->DebugInfo = (void *)(intptr_t)-1;
  return 0;
}
NTSTATUS W32API RtlDeleteCriticalSection(RTL_CRITICAL_SECTION *c) {
  if (c->DebugInfo != (void *)(intptr_t)-1) free(c->DebugInfo);
  c->DebugInfo = 0;
  return 0;
}
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *c) { (void)c; return 0; }
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *c) { (void)c; return 0; }
void W32API RtlRaiseStatus(NTSTATUS s) { printf("FAIL raise %lx\n", (unsigned long)s); exit(1); }
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s (error %u)\n", __FILE__, __LINE__, #x, error); return 1; } } while (0)
/* The blocks Heap32First/Next report for one heap; returns how many were busy, free, and the total bytes. */
static int walk(HANDLE heap, unsigned *busy, unsigned *freed, const void *want, DWORD want_size) {
  struct heap_entry e = {.size = sizeof(e)};
  *busy = *freed = 0;
  int found = 0;
  BOOL more = Heap32First(&e, 0, (uintptr_t)heap);
  while (more) {
    if (e.size != sizeof(e) || e.heap != (uintptr_t)heap || e.pid != 77 || e.handle != (HANDLE)e.address) return -1;
    if (e.flags == K32_LF32_FIXED) (*busy)++; else if (e.flags == K32_LF32_FREE) (*freed)++; else return -2;
    if ((const void *)e.address == want && e.block_size == want_size && e.flags == K32_LF32_FIXED) found = 1;
    more = Heap32Next(&e);
  }
  return error == 18 ? found + 1 : -3;
}
int main(void) {
  static struct w32_teb teb;
  w32_model_teb = &teb;
  HANDLE def = GetProcessHeap();
  CHECK(def && GetProcessHeap() == def);
  HANDLE second = HeapCreate(0, 4096, 0), third = HeapCreate(HEAP_GROWABLE, 0, 0);
  CHECK(second && third);
  /* GetProcessHeaps order: the default heap, then HeapCreate order; the count is the total. */
  HANDLE list[4];
  CHECK(k32_heap_list(4, list) == 3 && list[0] == def && list[1] == second && list[2] == third);
  CHECK(k32_heap_list(2, list) == 3 && list[1] == second);
  CHECK(k32_heap_list(0, 0) == 3);
  /* Known blocks in each heap. */
  unsigned char *a = RtlAllocateHeap(def, 0, 100), *b = RtlAllocateHeap(def, 0, 333), *c = RtlAllocateHeap(second, 0, 64);
  CHECK(a && b && c && RtlFreeHeap(def, 0, b));
  /* A snapshot without the heap flag has no heap list; the kernel never sees bit 1. */
  HANDLE plain = CreateToolhelp32Snapshot(2 | 4, 0);
  CHECK(plain != K32_INVALID && snapshot_flags == 6);
  struct heap_list_entry hl = {.size = sizeof(hl)};
  CHECK(!Heap32ListFirst(plain, &hl) && error == 18);
  /* TH32CS_SNAPHEAPLIST | TH32CS_SNAPPROCESS of the caller (pid 0 or its own). */
  HANDLE snap = CreateToolhelp32Snapshot(1 | 2, 0);
  CHECK(snap != K32_INVALID && snapshot_flags == 2);
  CHECK(Heap32ListFirst(snap, &hl) && hl.size == sizeof(hl) && hl.pid == 77 && hl.heap == (uintptr_t)def && hl.flags == K32_HF32_DEFAULT);
  CHECK(Heap32ListNext(snap, &hl) && hl.heap == (uintptr_t)second && hl.flags == 0);
  CHECK(Heap32ListNext(snap, &hl) && hl.heap == (uintptr_t)third);
  CHECK(!Heap32ListNext(snap, &hl) && error == 18);
  /* The list is the one of the snapshot: a heap created later is not in it, a restart rewinds. */
  HANDLE late = HeapCreate(HEAP_GROWABLE, 0, 0);
  CHECK(Heap32ListFirst(snap, &hl) && Heap32ListNext(snap, &hl) && Heap32ListNext(snap, &hl) && !Heap32ListNext(snap, &hl));
  CHECK(HeapDestroy(late));
  hl.size = 8; CHECK(!Heap32ListFirst(snap, &hl) && error == 24); hl.size = sizeof(hl);
  CHECK(!Heap32ListFirst(snap, 0) && error == 24);
  /* Another process's heaps are refused, before any kernel call. */
  unsigned open_before = snapshots_open;
  CHECK(CreateToolhelp32Snapshot(1, 99) == K32_INVALID && error == 5 && snapshots_open == open_before);
  CHECK(CreateToolhelp32Snapshot(1, 77) != K32_INVALID && snapshot_flags == 0);
  /* Heap32First/Next walk the real heap: every busy block of a known size is found. */
  unsigned busy, freed;
  CHECK(walk(def, &busy, &freed, a, 100) == 2 && busy >= 1 && freed >= 1);   /* a is there; b is free */
  CHECK(walk(second, &busy, &freed, c, 64) == 2 && busy == 1);
  CHECK(walk(third, &busy, &freed, 0, 0) == 1 && busy == 0);
  /* A freed block moves from busy to free; the totals match a direct RtlWalkHeap. */
  unsigned before_busy;
  walk(def, &before_busy, &freed, 0, 0);
  CHECK(RtlFreeHeap(def, 0, a));
  walk(def, &busy, &freed, 0, 0);
  CHECK(busy < before_busy);
  struct w32_heap_entry w = {0};
  unsigned direct_busy = 0, direct_free = 0;
  while (!RtlWalkHeap(def, &w)) {
    if (w.Flags & (W32_HEAP_ENTRY_REGION | W32_HEAP_ENTRY_UNCOMMITTED)) continue;
    if (w.Flags & W32_HEAP_ENTRY_BUSY) direct_busy++; else direct_free++;
  }
  CHECK(direct_busy == busy && direct_free == freed);
  /* Refusals: unknown or destroyed heap id, another pid, short entry, a block that went away. */
  struct heap_entry e = {.size = sizeof(e)};
  CHECK(!Heap32First(&e, 0, 0x1234) && error == 87);
  CHECK(!Heap32First(&e, 0, (uintptr_t)late) && error == 87);   /* destroyed above */
  CHECK(!Heap32First(&e, 99, (uintptr_t)def) && error == 5);
  e.size = 8; CHECK(!Heap32First(&e, 0, (uintptr_t)def) && error == 24); e.size = sizeof(e);
  CHECK(!Heap32First(0, 0, (uintptr_t)def) && error == 24);
  CHECK(Heap32First(&e, 77, (uintptr_t)second) && e.address == (uintptr_t)c);
  CHECK(RtlFreeHeap(second, 0, c));
  CHECK(!Heap32Next(&e) || e.flags == K32_LF32_FREE);   /* the block merged into free space or stays listed free */
  CHECK(HeapDestroy(second) && HeapDestroy(third));
  CHECK(k32_heap_list(4, list) == 1 && list[0] == def);
  /* Closing the snapshot drops its list. */
  CHECK(CloseHandle(snap) && !Heap32ListFirst(snap, &hl) && error == 18);
  puts("PASS Heap32ListFirst/Next and Heap32First/Next over the ntdll heap, GetProcessHeaps list, refusals");
  return 0;
  return 0;
}
