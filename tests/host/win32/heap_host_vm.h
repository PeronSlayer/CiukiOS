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
 * Link heap_host_vm.c. SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef HEAP_HOST_VM_H
#define HEAP_HOST_VM_H
#include <stdint.h>
struct vm_counters {
    unsigned reserves, commits, decommits, releases, failures;
    uint64_t reserved_bytes, committed_calls_bytes;
};
extern struct vm_counters vm_ops;
/* Refuse reservations once this many bytes are reserved (0: no limit). */
extern uint64_t vm_reserve_limit;
unsigned vm_total_ops(void);
#endif
