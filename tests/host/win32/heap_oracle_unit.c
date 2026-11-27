/* fx-q3cpu: the frozen previous heap (heap_oracle.c) under oracle_* names,
 * with its own services table, for heap_scale_test.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define RtlCreateHeap oracle_RtlCreateHeap
#define RtlDestroyHeap oracle_RtlDestroyHeap
#define RtlAllocateHeap oracle_RtlAllocateHeap
#define RtlFreeHeap oracle_RtlFreeHeap
#define RtlReAllocateHeap oracle_RtlReAllocateHeap
#define RtlSizeHeap oracle_RtlSizeHeap
#define RtlValidateHeap oracle_RtlValidateHeap
#define RtlLockHeap oracle_RtlLockHeap
#define RtlUnlockHeap oracle_RtlUnlockHeap
#define RtlWalkHeap oracle_RtlWalkHeap
#define w32_get_services oracle_get_services
#include "heap_oracle.c"
