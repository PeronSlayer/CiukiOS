/* Two possible histories with the same visible calls. Use the actual RTL
 * and VM model. All fills between observed calls are synthetic constraints,
 * never assertions about the missing part of the trace.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "heap_host_vm.h"
#include "heap_host_core.h"
#include <assert.h>

enum { ALIGN = 2 * sizeof(void *), STRIDE = (0xf70 + 8 + ALIGN - 1) & ~(ALIGN - 1),
       FIRST = 4 * ALIGN, TARGET = 0x56d0, REUSE = 0xe688 + (ALIGN - 8) };
static uint8_t *take(void *heap, unsigned bytes) {
    uint8_t *p = RtlAllocateHeap(heap, 0, bytes);
    assert(p && RtlSizeHeap(heap, 0, p) == bytes);
    return p;
}
static void release(void *heap, void *p) {
    assert(RtlFreeHeap(heap, 0, p));
}
static void replay(int split) {
    /* As in HeapCreate(0,4096,0). The default heap already exists. Force
     * the eighth stride to end just inside the next 64 KiB granule. */
    uint8_t *heap = RtlCreateHeap(0, 0, 0, 4096, 0, 0);
    assert(heap && heap != host_peb.ProcessHeap);
    uint8_t *start = take(heap, 32);
    uintptr_t offset = (uintptr_t)start - (uintptr_t)heap;
    /* The native heap header is larger and requires 16-byte alignment.
     * Retain the exact 32-bit offsets in the i686 build. */
    const unsigned offsets[] = {ALIGN == 8 ? 0x710 : 0x980, 0x13a0, 0x4110,
                                ALIGN == 8 ? 0x74b8 : 0x74c0, 0x85c0};
    assert(offset + 32 <= offsets[0]);
    release(heap, start);
    take(heap, offsets[0] - offset - 8);
    uint8_t *prefix[4];
    for (unsigned i = 0; i < 4; ++i) {
        prefix[i] = take(heap, offsets[i+1] - offsets[i] - 8);
        assert(prefix[i] == heap + offsets[i]);
    }
    uint8_t *series[12];
    for (unsigned i = 0; i < 8; ++i) {
        series[i] = take(heap, 0xf70);
        assert(series[i] == heap + 0x85c0 + i * STRIDE);
    }
    unsigned at = 0x85c0 + 8 * STRIDE;
    uint8_t *suffix = take(heap, 0x10000 + 0x400 * sizeof(void *) - at - 0x80);
    assert(suffix == heap + at);
    for (unsigned i = 8; i < 12; ++i) {
        series[i] = take(heap, 0xf70);
        assert(((uintptr_t)series[i] & 0xffff) == FIRST + (i - 8) * STRIDE);
        assert(!(series[i][-1] & 0x80)); /* no LFH */
    }
    /* A separate allocation accounts for the lone distant +0x20 free.
     * Its actual request and absolute placement were never recorded. */
    uint8_t *large = take(heap, 0x100000);
    assert(((uintptr_t)large & 0xffff) == FIRST);
    uint8_t *base = series[8] - FIRST;
    unsigned header[2];
    memcpy(header, series[8]-8, sizeof(header));
    assert((header[0] & 0xffff) * ALIGN == STRIDE && (header[0] >> 16) == STRIDE - 8 - 0xf70);
    assert(header[1] == 0x00750000); /* ordinary used block, base_offset 0 */
    /* In history 1 the candidate is a returned pointer. In history 0
     * it is inside a different request. Neither gap is in the capture. */
    unsigned gap = FIRST + 4 * STRIDE;
    uint8_t *fill = take(heap, (split ? TARGET : REUSE) - gap - 8);
    assert(fill == base + gap);
    uint8_t *other = split ? take(heap, REUSE - TARGET - 8) : NULL;
    if (split) assert(other == base + TARGET);
    else assert(fill < base + TARGET && fill + RtlSizeHeap(heap,0,fill) > base + TARGET);
    for (unsigned i = 0; i < 3; ++i) {
        uint8_t *probe = take(heap, 0x2660);
        assert(probe == base + REUSE);
        release(heap, probe);
    }
    /* A missing allocation can also account for the two later frees. */
    uint8_t *a = take(heap, 0xfeb0 - REUSE - 8);
    uint8_t *b = take(heap, 0x13c0);
    assert(a == base + REUSE && b == base + 0xfeb0);
    vm_reserve_limit = vm_ops.reserved_bytes;
    unsigned failures = vm_ops.failures;
    assert(!RtlAllocateHeap(heap, 0, 0x6f8756d0));
    assert(vm_ops.failures > failures && w32_model_teb->LastErrorValue == 8);
    vm_reserve_limit = 0;
    release(heap,b);
    release(heap,a);
    for (unsigned i = 0; i < 12; ++i) release(heap,series[i]);
    release(heap,suffix);
    release(heap,large);
    for (unsigned i = 4; i; --i) release(heap,prefix[i-1]);
    /* The undocumented gap has no visible free. Destroy reclaims it. */
    assert(RtlValidateHeap(heap,0,0) && !RtlDestroyHeap(heap));
    printf("PASS %u-bit history=%s stride=%x growth=%x hdr=%08x:%08x reuse=%x second=feb0 request=6f8756d0 NULL error=8\n",
           (unsigned)(sizeof(void *)*8), split ? "returned" : "interior", STRIDE, FIRST, header[0],header[1],REUSE);
}
int main(void) {
    host_thread_begin();
    host_peb.ProcessHeap = RtlCreateHeap(HEAP_GROWABLE,0,0x100000,0x10000,0,0);
    assert(host_peb.ProcessHeap);
    replay(0);
    replay(1);
    /* Production process heap lives until address-space teardown. */
    host_thread_end();
    return 0;
}
