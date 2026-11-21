/* fx-q3cpu round 2: host model of the NT virtual-memory services Wine 10.0's
 * heap (sdk/win32/ntdll/heap.c over third_party/wine/ntdll/heap.c) reaches
 * through the CiukiOS ntdll (native.c, W32_VM_ALLOC/W32_VM_FREE):
 *   - MEM_RESERVE places a region on the 64 KiB allocation granularity, as
 *     the kernel does (src/kernel/proc/win32/memory.c placement); its pages
 *     are PROT_NONE until committed, so any access the heap makes outside
 *     its committed range faults under the test;
 *   - MEM_COMMIT makes pages readable/writable (demand-zero once);
 *   - MEM_DECOMMIT discards and protects them again (they read zero when
 *     committed once more);
 *   - MEM_RELEASE requires the region's base and a zero size.
 * Counters record every operation for the steady-state checks.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <w32/ntdll.h>
#include "heap_host_vm.h"
#define VM_GRANULE 0x10000u
#define VM_REGIONS 4096u
struct vm_region {
    uintptr_t base;
    size_t bytes;
};
static struct vm_region vm_regions[VM_REGIONS];
static unsigned vm_region_count;
static volatile uint32_t vm_lock;
struct vm_counters vm_ops;
/* Refuse reservations once this many bytes are reserved (0: no limit). */
uint64_t vm_reserve_limit;
static void vm_enter(void) {
    while (__atomic_exchange_n(&vm_lock, 1, __ATOMIC_ACQUIRE)) {
    }
}
static void vm_leave(void) { __atomic_store_n(&vm_lock, 0, __ATOMIC_RELEASE); }
static struct vm_region *vm_find(uintptr_t at) {
    for (unsigned i = 0; i < vm_region_count; i++)
        if (at >= vm_regions[i].base && at - vm_regions[i].base < vm_regions[i].bytes)
            return &vm_regions[i];
    return 0;
}
NTSTATUS W32API NtAllocateVirtualMemory(void *process, void **base, ULONG zero_bits, ULONG *size, ULONG type,
                                        ULONG protect) {
    (void)zero_bits;
    if (process != (void *)(intptr_t)-1 || !base || !size || !*size)
        return STATUS_INVALID_PARAMETER;
    if (protect != 0x04 && protect != 0x40)
        return STATUS_INVALID_PARAMETER;
    vm_enter();
    NTSTATUS status = 0;
    uintptr_t at = (uintptr_t)*base;
    size_t bytes = ((size_t)*size + 4095) & ~(size_t)4095;
    if ((type & 0x2000) || !at) { /* reserve (and maybe commit) a new region */
        if (at || vm_region_count == VM_REGIONS ||
            (vm_reserve_limit && vm_ops.reserved_bytes + bytes > vm_reserve_limit)) {
            vm_ops.failures++;
            vm_leave();
            return STATUS_NO_MEMORY;
        }
        size_t span = bytes + VM_GRANULE;
        uint8_t *p = mmap(0, span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p == MAP_FAILED) {
            vm_ops.failures++;
            vm_leave();
            return STATUS_NO_MEMORY;
        }
        uintptr_t aligned = ((uintptr_t)p + VM_GRANULE - 1) & ~(uintptr_t)(VM_GRANULE - 1);
        if (aligned > (uintptr_t)p)
            munmap(p, aligned - (uintptr_t)p);
        uintptr_t end = aligned + bytes, map_end = (uintptr_t)p + span;
        if (map_end > end)
            munmap((void *)end, map_end - end);
        vm_regions[vm_region_count++] = (struct vm_region){aligned, bytes};
        vm_ops.reserves++;
        vm_ops.reserved_bytes += bytes;
        at = aligned;
        if (type & 0x1000) {
            if (mprotect((void *)at, bytes, PROT_READ | PROT_WRITE))
                status = STATUS_NO_MEMORY;
            vm_ops.commits++;
            vm_ops.committed_calls_bytes += bytes;
        }
    } else if (type == 0x1000) { /* commit into an existing region */
        uintptr_t first = at & ~(uintptr_t)4095, end = (at + *size + 4095) & ~(uintptr_t)4095;
        struct vm_region *r = vm_find(first);
        if (!r || end - r->base > r->bytes)
            status = STATUS_INVALID_PARAMETER;
        else if (mprotect((void *)first, end - first, PROT_READ | PROT_WRITE))
            status = STATUS_NO_MEMORY;
        at = first;
        bytes = end - first;
        vm_ops.commits++;
        vm_ops.committed_calls_bytes += bytes;
    } else
        status = STATUS_INVALID_PARAMETER;
    if (!status) {
        *base = (void *)at;
        *size = (ULONG)bytes;
    } else
        vm_ops.failures++;
    vm_leave();
    return status;
}
NTSTATUS W32API NtFreeVirtualMemory(void *process, void **base, ULONG *size, ULONG type) {
    if (process != (void *)(intptr_t)-1 || !base || !size)
        return STATUS_INVALID_PARAMETER;
    vm_enter();
    NTSTATUS status = 0;
    uintptr_t at = (uintptr_t)*base;
    if (type == 0x8000) {
        unsigned i = 0;
        while (i < vm_region_count && vm_regions[i].base != at)
            i++;
        if (*size || i == vm_region_count)
            status = STATUS_INVALID_PARAMETER;
        else {
            munmap((void *)at, vm_regions[i].bytes);
            vm_ops.reserved_bytes -= vm_regions[i].bytes;
            vm_regions[i] = vm_regions[--vm_region_count];
            vm_ops.releases++;
        }
    } else if (type == 0x4000) {
        uintptr_t first = at & ~(uintptr_t)4095, end = (at + *size + 4095) & ~(uintptr_t)4095;
        struct vm_region *r = vm_find(first);
        if (!*size || !r || end - r->base > r->bytes)
            status = STATUS_INVALID_PARAMETER;
        else {
            madvise((void *)first, end - first, MADV_DONTNEED);
            mprotect((void *)first, end - first, PROT_NONE);
            vm_ops.decommits++;
            *base = (void *)first;
            *size = (ULONG)(end - first);
        }
    } else
        status = STATUS_INVALID_PARAMETER;
    if (status)
        vm_ops.failures++;
    vm_leave();
    return status;
}
unsigned vm_total_ops(void) {
    return vm_ops.reserves + vm_ops.commits + vm_ops.decommits + vm_ops.releases;
}
