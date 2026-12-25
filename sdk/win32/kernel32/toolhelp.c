/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include "toolhelp_types.h"
extern int k32_protect_on(void) __attribute__((weak));
extern void k32_protect_hex(const char *, unsigned, ...) __attribute__((weak));
extern DWORD W32API GetCurrentProcessId(void);
extern HANDLE W32API GetProcessHeap(void);
struct thread_entry {
  DWORD size, usage, tid, owner;
  LONG priority, delta;
  DWORD flags;
};
struct module_entry {
  DWORD size, module, pid, global_usage, process_usage;
  void *base;
  DWORD bytes;
  HANDLE handle;
  char name[256], path[260];
};
static BOOL snapshot(struct ciuki_w32_snapshot_args *a) {
  a->header = K32_HEADER(W32_SNAPSHOT, *a);
  if (!k32_status(w32_ciuki_call(a, sizeof(*a))))
    return 0;
  if (a->error) {
    SetLastError(a->error);
    return 0;
  }
  return 1;
}
/* fx-gap61 w32r3: TH32CS_SNAPHEAPLIST. The heaps of the calling process are
 * listed from the KERNEL32 heap list (GetProcessHeaps) when the snapshot is
 * taken and kept here beside the kernel's snapshot handle; Heap32ListFirst
 * and Heap32ListNext walk that list, Heap32First and Heap32Next walk a heap
 * with the ntdll heap's own RtlWalkHeap. Another process's heaps are refused
 * (ERROR_ACCESS_DENIED, as its modules are): they would need that process's
 * heap table, which no kernel service exposes (docs/validation/fx-gap61-w32r3-kmisc.md). */
#define TH32CS_SNAPHEAPLIST 1u
#define K32_SNAP_HEAPS_MAX 16u
#define K32_HEAPS_LISTED 256u
DWORD k32_heap_list(DWORD, HANDLE *);
int k32_heap_registered(HANDLE);
struct heap_snapshot {
  HANDLE snapshot;
  DWORD count, cursor;
  HANDLE heaps[K32_HEAPS_LISTED];
};
static struct heap_snapshot *heap_snapshots[K32_SNAP_HEAPS_MAX];
static volatile uint32_t heap_snapshot_busy;
static void heap_snapshot_lock(void) {
  while (__atomic_exchange_n(&heap_snapshot_busy, 1, __ATOMIC_ACQUIRE)) {}
}
static void heap_snapshot_unlock(void) { __atomic_store_n(&heap_snapshot_busy, 0, __ATOMIC_RELEASE); }
void k32_toolhelp_forget(HANDLE h) {
  struct heap_snapshot *gone = 0;
  heap_snapshot_lock();
  for (unsigned i = 0; i < K32_SNAP_HEAPS_MAX; i++)
    if (heap_snapshots[i] && heap_snapshots[i]->snapshot == h) {
      gone = heap_snapshots[i];
      heap_snapshots[i] = 0;
    }
  heap_snapshot_unlock();
  if (gone) k32_free(gone, sizeof(*gone));
}
static int own_process(DWORD pid) { return !pid || pid == GetCurrentProcessId(); }
HANDLE W32API CreateToolhelp32Snapshot(DWORD flags, DWORD pid) {
  if ((flags & TH32CS_SNAPHEAPLIST) && !own_process(pid)) {
    SetLastError(5);
    return K32_INVALID;
  }
  struct ciuki_w32_snapshot_args a = {.action = 1, .flags = flags & ~TH32CS_SNAPHEAPLIST, .pid = pid};
  if (!snapshot(&a))
    return K32_INVALID;
  HANDLE h = (HANDLE)(uintptr_t)a.result;
  if (flags & TH32CS_SNAPHEAPLIST) {
    struct heap_snapshot *s = k32_alloc(sizeof(*s));
    unsigned slot = K32_SNAP_HEAPS_MAX;
    if (s) {
      w32_fill(s, 0, sizeof(*s));
      s->snapshot = h;
      s->count = k32_heap_list(K32_HEAPS_LISTED, s->heaps);
      if (s->count > K32_HEAPS_LISTED) s->count = K32_HEAPS_LISTED;
      heap_snapshot_lock();
      for (slot = 0; slot < K32_SNAP_HEAPS_MAX && heap_snapshots[slot]; slot++) {}
      if (slot < K32_SNAP_HEAPS_MAX) heap_snapshots[slot] = s;
      heap_snapshot_unlock();
    }
    if (!s || slot == K32_SNAP_HEAPS_MAX) {
      if (s) k32_free(s, sizeof(*s));
      CloseHandle(h);
      SetLastError(8);
      return K32_INVALID;
    }
  }
  return h;
}
static BOOL heap_list(HANDLE h, struct heap_list_entry *out, BOOL first) {
  if (!out || out->size < sizeof(*out)) {
    SetLastError(24);
    return 0;
  }
  BOOL ok = 0;
  heap_snapshot_lock();
  for (unsigned i = 0; i < K32_SNAP_HEAPS_MAX; i++) {
    struct heap_snapshot *s = heap_snapshots[i];
    if (!s || s->snapshot != h)
      continue;
    if (first)
      s->cursor = 0;
    if (s->cursor < s->count) {
      DWORD n = s->cursor++;
      *out = (struct heap_list_entry){.size = sizeof(*out), .pid = GetCurrentProcessId(),
                                      .heap = (uintptr_t)s->heaps[n],
                                      .flags = n == 0 ? K32_HF32_DEFAULT : 0};
      ok = 1;
    }
    break;
  }
  heap_snapshot_unlock();
  if (!ok)
    SetLastError(18);   /* ERROR_NO_MORE_FILES: no heap list, or the list is exhausted */
  return ok;
}
BOOL W32API Heap32ListFirst(HANDLE h, struct heap_list_entry *p) { return heap_list(h, p, 1); }
BOOL W32API Heap32ListNext(HANDLE h, struct heap_list_entry *p) { return heap_list(h, p, 0); }
/* One block of the heap after `after` (NULL: the first), regions skipped.
 * RtlWalkHeap (Wine 10.0 heap_walk) finds its place from the previous
 * entry's address and kind: a busy block's data or a free block's. */
static BOOL heap_block(HANDLE heap, DWORD pid, void *after, BOOL after_busy, struct heap_entry *out) {
  if (!out || out->size < sizeof(*out)) {
    SetLastError(24);
    return 0;
  }
  if (!own_process(pid)) {
    SetLastError(5);
    return 0;
  }
  if (!k32_heap_registered(heap)) {
    SetLastError(87);
    return 0;
  }
  struct w32_heap_entry w;
  w32_fill(&w, 0, sizeof(w));
  w.DataAddress = after;
  w.Flags = after && after_busy ? W32_HEAP_ENTRY_BUSY : 0;
  for (;;) {
    NTSTATUS status = RtlWalkHeap(heap, &w);
    if (status) {
      SetLastError((ULONG)status == 0x8000001a ? 18 : RtlNtStatusToDosError(status));
      return 0;
    }
    /* Region records open a subheap and the uncommitted range ends it;
     * only blocks are entries. */
    if (!(w.Flags & (W32_HEAP_ENTRY_REGION | W32_HEAP_ENTRY_UNCOMMITTED)))
      break;
  }
  *out = (struct heap_entry){.size = sizeof(*out), .handle = w.DataAddress,
                             .address = (uintptr_t)w.DataAddress, .block_size = w.DataSize,
                             .flags = (w.Flags & W32_HEAP_ENTRY_BUSY) ? K32_LF32_FIXED : K32_LF32_FREE,
                             .pid = GetCurrentProcessId(), .heap = (uintptr_t)heap};
  return 1;
}
BOOL W32API Heap32First(struct heap_entry *e, DWORD pid, uintptr_t heap) {
  return heap_block((HANDLE)heap, pid, 0, 0, e);
}
BOOL W32API Heap32Next(struct heap_entry *e) {
  if (!e || e->size < sizeof(*e)) {
    SetLastError(24);
    return 0;
  }
  return heap_block((HANDLE)e->heap, e->pid, (void *)e->address, e->flags == K32_LF32_FIXED, e);
}
static int entry(HANDLE h, DWORD kind, BOOL first,
                 struct ciuki_w32_snapshot_entry *e) {
  struct ciuki_w32_snapshot_entry *copy = k32_alloc(sizeof(*copy));
  if (!copy) {
    SetLastError(8);
    return 0;
  }
  struct ciuki_w32_snapshot_args a = {.action = first ? 2 : 3,
                                      .flags = kind,
                                      .handle = K32_PTR(h),
                                      .buffer = K32_PTR(copy),
                                      .bytes = sizeof(*copy)};
  int ok = snapshot(&a);
  if (ok)
    *e = *copy;
  k32_free(copy, sizeof(*copy));
  return ok;
}
static BOOL process(HANDLE h, struct process_entry *out, BOOL first) {
  if (!out || out->size < sizeof(*out)) {
    SetLastError(24);
    return 0;
  }
  struct ciuki_w32_snapshot_entry e;
  if (!entry(h, 0, first, &e))
    return 0;
  struct process_entry p = {.size = sizeof(p),
                            .pid = e.id,
                            .heap = e.id == (uint32_t)GetCurrentProcessId() ? (uintptr_t)GetProcessHeap() : 0,
                            .threads = e.threads,
                            .parent = e.parent,
                            .priority = (LONG)e.priority};
  w32_copy(p.exe, e.name, 260);
  *out = p;
  if (k32_protect_on && k32_protect_hex && k32_protect_on())
    k32_protect_hex(first ? "Process32First" : "Process32Next", 2, "pid_hex", e.id, "parent_hex", e.parent);
  return 1;
}
BOOL W32API Process32First(HANDLE h, struct process_entry *p) {
  return process(h, p, 1);
}
BOOL W32API Process32Next(HANDLE h, struct process_entry *p) {
  return process(h, p, 0);
}
BOOL W32API Process32FirstA(HANDLE h, struct process_entry *p) {
  return process(h, p, 1);
}
BOOL W32API Process32NextA(HANDLE h, struct process_entry *p) {
  return process(h, p, 0);
}
static BOOL thread(HANDLE h, struct thread_entry *out, BOOL first) {
  if (!out || out->size < sizeof(*out)) {
    SetLastError(24);
    return 0;
  }
  struct ciuki_w32_snapshot_entry e;
  if (!entry(h, 1, first, &e))
    return 0;
  *out = (struct thread_entry){.size = sizeof(*out),
                               .tid = e.id,
                               .owner = e.owner,
                               .priority = (LONG)e.priority};
  return 1;
}
BOOL W32API Thread32First(HANDLE h, struct thread_entry *p) {
  return thread(h, p, 1);
}
BOOL W32API Thread32Next(HANDLE h, struct thread_entry *p) {
  return thread(h, p, 0);
}
static BOOL module(HANDLE h, struct module_entry *out, BOOL first) {
  if (!out || out->size < sizeof(*out)) {
    SetLastError(24);
    return 0;
  }
  struct ciuki_w32_snapshot_entry e;
  if (!entry(h, 2, first, &e))
    return 0;
  struct module_entry m = {.size = sizeof(m),
                           .module = e.id,
                           .pid = e.owner,
                           .global_usage = 1,
                           .process_usage = 1,
                           .base = (void *)(uintptr_t)e.base,
                           .bytes = e.bytes,
                           .handle = (void *)(uintptr_t)e.base};
  w32_copy(m.name, e.name, 256);
  w32_copy(m.path, e.path, 260);
  *out = m;
  return 1;
}
BOOL W32API Module32First(HANDLE h, struct module_entry *p) {
  return module(h, p, 1);
}
BOOL W32API Module32Next(HANDLE h, struct module_entry *p) {
  return module(h, p, 0);
}
BOOL W32API Module32FirstA(HANDLE h, struct module_entry *p) {
  return module(h, p, 1);
}
BOOL W32API Module32NextA(HANDLE h, struct module_entry *p) {
  return module(h, p, 0);
}

#ifndef W32_HOST_MODEL
_Static_assert(sizeof(struct process_entry) == 296, "PROCESSENTRY32A");
_Static_assert(sizeof(struct thread_entry) == 28, "THREADENTRY32");
_Static_assert(sizeof(struct module_entry) == 548, "MODULEENTRY32A");
_Static_assert(sizeof(struct heap_list_entry) == 16, "HEAPLIST32");
_Static_assert(sizeof(struct heap_entry) == 36, "HEAPENTRY32");
#endif
