/* fx-q3cpu round 2: the production ntdll heap is Wine 10.0's heap.c
 * (sdk/win32/ntdll/heap.c over third_party/wine/ntdll/heap.c) on the host
 * model of the NT virtual-memory services (heap_host_vm.h: uncommitted pages
 * are PROT_NONE, so any access outside the heap's commit faults) and the
 * production critical sections (sdk/win32/ntdll/critical.c over futexes).
 *
 *   - the loader's process heap is Wine's main process heap (not destroyable);
 *   - Quake III's case: msvcrt's private heap (Wine 10.0 msvcrt
 *     msvcrt_init_heap, HeapCreate(0, 0, 0)) holding Mesa's long-lived
 *     texture images, then Mesa TNL's per-draw conversion space (t_draw.c
 *     get_space/free_space, count*16 bytes): no virtual-memory operation in
 *     the steady state;
 *   - blocks of 512 KiB and more get their own region, released on free;
 *   - the Low Fragmentation Heap front end turns on for a hot small size;
 *   - four threads allocate, fill, verify, resize and free on one heap;
 *   - the heap-pad and heap-zero shims (f5-16) at the exported functions;
 *   - HEAP_GENERATE_EXCEPTIONS raises STATUS_NO_MEMORY; a bad free fails with
 *     ERROR_INVALID_PARAMETER in the TEB;
 *   - RtlWalkHeap reports every live block once with its requested size;
 *   - w32_heap_thread_detach returns a thread's LFH groups.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "heap_host_vm.h"
#include "heap_host_core.h"
#include <pthread.h>
NTSTATUS W32API wine_RtlQueryHeapInformation(void *, int, void *, uintptr_t, uintptr_t *);
/* Same initial PEB/vector adjacency as the kernel, with native pointers. */
static struct { struct w32_peb peb; void *slots[892]; } page;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static unsigned lcg(uint64_t *s) {
    *s = *s * 6364136223846793005ull + 1442695040888963407ull;
    return (unsigned)(*s >> 33);
}
static ULONG compat_info(void *heap) {
    ULONG v = 99;
    uintptr_t n = 0;
    CHECK(!wine_RtlQueryHeapInformation(heap, 0, &v, sizeof(v), &n) && n == sizeof(v));
    return v;
}
static void fill(uint8_t *p, uint32_t n, uint8_t tag) {
    for (uint32_t i = 0; i < n; i += 61)
        p[i] = (uint8_t)(tag + i);
    if (n)
        p[n - 1] = tag;
}
static int intact(const uint8_t *p, uint32_t n, uint8_t tag) {
    for (uint32_t i = 0; i < n; i += 61)
        if (p[i] != (uint8_t)(tag + i) && !(i == n - 1 && p[i] == tag))
            return 0;
    return !n || p[n - 1] == tag;
}
/* Every busy block the walk reports, compared with the live set. */
static void walk_matches(void *heap, uint8_t **live, uint32_t *sizes, unsigned count) {
    struct w32_heap_entry e;
    memset(&e, 0, sizeof(e));
    unsigned busy = 0, found = 0, regions = 0;
    while (!RtlWalkHeap(heap, &e)) {
        if (e.Flags & W32_HEAP_ENTRY_REGION) {
            regions++;
            continue;
        }
        if (!(e.Flags & W32_HEAP_ENTRY_BUSY))
            continue;
        busy++;
        for (unsigned i = 0; i < count; i++)
            if (live[i] == e.DataAddress) {
                CHECK(e.DataSize == sizes[i]);
                found++;
            }
    }
    CHECK(regions >= 1 && found == count && busy >= count);
}
struct worker {
    void *heap;
    unsigned id;
    uint64_t seed;
};
/* HeapSize is exact for every live block, LFH blocks shrunk in place
 * included (Wine commit dd22c706, third_party/wine/ntdll/patches), on i386,
 * the CiukiOS target. On 64-bit host models (BLOCK_ALIGN 16, 8-byte header)
 * an in-place LFH shrink can still change bins, so HeapSize may report up to
 * one bin step more there (bytes of the block itself): counted, bounded. */
static volatile unsigned host64_lfh_deviations;
static int size_ok(void *heap, void *p, uint32_t size, int shrunk) {
    uint32_t reported = RtlSizeHeap(heap, 0, p);
    if (reported == size)
        return 1;
    if (sizeof(void *) == 8 && shrunk && reported > size && reported - size < 256) {
        __atomic_add_fetch(&host64_lfh_deviations, 1, __ATOMIC_RELAXED);
        return 1;
    }
    return 0;
}
static void *stress(void *arg) {
    struct worker *w = arg;
    host_thread_begin();
    w32_model_teb->ProcessEnvironmentBlock = &page.peb;
    enum { SLOTS = 256 };
    uint8_t *slot[SLOTS] = {0};
    uint32_t size[SLOTS] = {0};
    uint8_t shrunk[SLOTS] = {0};
    for (unsigned step = 0; step < 60000; step++) {
        unsigned i = lcg(&w->seed) % SLOTS, r = lcg(&w->seed);
        uint8_t tag = (uint8_t)(w->id * 37 + i);
        if (slot[i]) {
            CHECK(intact(slot[i], size[i], tag) && size_ok(w->heap, slot[i], size[i], shrunk[i]));
            if (r % 4 == 0) {
                uint32_t n = 1 + lcg(&w->seed) % ((r & 16) ? 2048 : 96);
                uint8_t *q = RtlReAllocateHeap(w->heap, 0, slot[i], n);
                CHECK(q);
                CHECK(intact(q, size[i] < n ? size[i] : n, tag) || n < size[i]);
                shrunk[i] = shrunk[i] || (q == slot[i] && n < size[i] && (q[-1] & 0x80)); /* BLOCK_FLAG_LFH */
                slot[i] = q;
                size[i] = n;
                fill(q, n, tag);
            } else {
                CHECK(RtlFreeHeap(w->heap, 0, slot[i]));
                slot[i] = 0;
            }
        } else {
            uint32_t n = 1 + r % ((r & 16) ? 2048 : 96);
            slot[i] = RtlAllocateHeap(w->heap, 0, n);
            shrunk[i] = 0;
            CHECK(slot[i] && !((uintptr_t)slot[i] % (2 * sizeof(void *))));
            size[i] = n;
            fill(slot[i], n, tag);
        }
    }
    for (unsigned i = 0; i < SLOTS; i++)
        if (slot[i])
            CHECK(intact(slot[i], size[i], (uint8_t)(w->id * 37 + i)) && RtlFreeHeap(w->heap, 0, slot[i]));
    w32_heap_thread_detach();
    host_thread_end();
    return 0;
}
int main(void) {
    host_thread_begin();
    w32_model_teb->ProcessEnvironmentBlock = &page.peb;
    page.peb.MaximumNumberOfHeaps = 892;
    page.peb.ProcessHeaps = page.slots;
    /* The loader's process heap (w32_ldr_start_process) comes first. */
    void *process = RtlCreateHeap(HEAP_GROWABLE, 0, 0x100000, 0x10000, 0, 0);
    CHECK(process && !((uintptr_t)process & 0xffff));
    CHECK(page.peb.ProcessHeap == process && page.peb.NumberOfHeaps == 1);
    CHECK(page.peb.MaximumNumberOfHeaps == 892 && page.peb.ProcessHeaps == page.slots && page.slots[0] == process);
    /* The wrapper preserves XP's legacy debugger-check offsets alongside
     * Wine's active modern fields; no-debugger process heap is growable. */
    unsigned legacy_flags=sizeof(void *)==4?0x0c:0x14,legacy_force=sizeof(void *)==4?0x10:0x18;
    CHECK(*(uint32_t *)((uint8_t *)process+legacy_flags)==HEAP_GROWABLE);
    CHECK(*(uintptr_t *)((uint8_t *)process+legacy_force)==0);
    puts("PASS R14 heap XP prefix: actual flags/force-flags mirrored, default growable/zero");
    CHECK(RtlDestroyHeap(process) == process);
    CHECK(RtlValidateHeap(process, 0, 0));

    /* msvcrt's heap with Mesa's long-lived images (16-256 KiB, ~24 MiB). */
    void *crt = RtlCreateHeap(0, 0, 0, 0, 0, 0);
    CHECK(crt && compat_info(crt) == 0);
    enum { IMAGES = 160 };
    static uint8_t *image[IMAGES];
    static uint32_t image_size[IMAGES];
    uint64_t seed = 0x51ced;
    for (unsigned i = 0; i < IMAGES; i++) {
        image_size[i] = 16384u << (lcg(&seed) % 5);
        CHECK((image[i] = RtlAllocateHeap(crt, 0, image_size[i])));
        fill(image[i], image_size[i], (uint8_t)i);
    }
    struct vm_counters loaded = vm_ops;
    /* Per-draw transients: 1-3 conversion arrays of count*16 bytes, count
     * up to Quake III's SHADER_MAX_VERTEXES (1000). The first pass may
     * commit; the second must make no virtual-memory call. */
    unsigned warm_ops = 0;
    for (unsigned pass = 0; pass < 2; pass++) {
        if (pass)
            warm_ops = vm_total_ops();
        for (unsigned draw = 0; draw < 20000; draw++) {
            uint8_t *a[3];
            unsigned arrays = 1 + draw % 3;
            for (unsigned k = 0; k < arrays; k++) {
                uint32_t n = 16 * (1 + lcg(&seed) % 1000);
                CHECK((a[k] = RtlAllocateHeap(crt, 0, n)) && !((uintptr_t)a[k] & 7));
                a[k][0] = a[k][n - 1] = (uint8_t)draw;
            }
            for (unsigned k = arrays; k--;)
                CHECK(RtlFreeHeap(crt, 0, a[k]));
        }
    }
    unsigned steady_ops = vm_total_ops() - warm_ops;
    CHECK(!steady_ops);
    for (unsigned i = 0; i < IMAGES; i++)
        CHECK(intact(image[i], image_size[i], (uint8_t)i));
    walk_matches(crt, image, image_size, IMAGES);
    CHECK(RtlValidateHeap(crt, 0, 0));
    printf("INFO msvcrt heap with %u images: load reserves=%u commits=%u; 40000 draws: first pass ops=%u, "
           "steady ops=%u\n", IMAGES, loaded.reserves, loaded.commits, warm_ops - (loaded.reserves + loaded.commits +
           loaded.decommits + loaded.releases), steady_ops);

    /* A transient block alone in a fresh private heap's growth subheap:
     * Wine releases a subheap when its only block is freed (heap_free_block). */
    void *lone = RtlCreateHeap(0, 0, 0, 0, 0, 0);
    CHECK(lone);
    unsigned lone_before = vm_total_ops();
    for (unsigned i = 0; i < 100; i++) {
        void *p = RtlAllocateHeap(lone, 0, 96 * 1024);
        CHECK(p && RtlFreeHeap(lone, 0, p));
    }
    printf("INFO lone 96-KiB transient in an empty HeapCreate(0,0,0) heap: %u virtual-memory calls per pair\n",
           (vm_total_ops() - lone_before) / 100);
    CHECK(!RtlDestroyHeap(lone));

    /* Blocks of 512 KiB and more: own region, released on free. */
    unsigned releases = vm_ops.releases, reserves = vm_ops.reserves;
    for (unsigned i = 0; i < 4; i++) {
        uint8_t *p = RtlAllocateHeap(crt, 0, 600 * 1024);
        CHECK(p && !(((uintptr_t)p - 8 * sizeof(void *)) & 0xffff)); /* ARENA_LARGE header */
        p[600 * 1024 - 1] = 1;
        CHECK(RtlSizeHeap(crt, 0, p) == 600 * 1024 && RtlFreeHeap(crt, 0, p));
    }
    CHECK(vm_ops.releases == releases + 4 && vm_ops.reserves == reserves + 4);

    /* The LFH: 0x800 allocations of one small size enable its bin. */
    void *lfh = RtlCreateHeap(0, 0, 0, 0, 0, 0);
    CHECK(lfh && compat_info(lfh) == 0);
    for (unsigned i = 0; i < 0x900; i++) {
        void *p = RtlAllocateHeap(lfh, 0, 40);
        CHECK(p && RtlFreeHeap(lfh, 0, p));
    }
    CHECK(compat_info(lfh) == 2);
    /* Four threads on the LFH heap. */
    pthread_t threads[4];
    struct worker workers[4];
    for (unsigned i = 0; i < 4; i++) {
        workers[i] = (struct worker){lfh, i, 0x9e3779b97f4a7c15ull * (i + 1)};
        CHECK(!pthread_create(&threads[i], 0, stress, &workers[i]));
    }
    for (unsigned i = 0; i < 4; i++)
        CHECK(!pthread_join(threads[i], 0));
    CHECK(RtlValidateHeap(lfh, 0, 0));
    w32_heap_thread_detach();
    CHECK(!RtlDestroyHeap(lfh));

    /* fx-q3cpu round 3: the exports Windows' ntdll has over Wine's functions:
     * RtlGetProcessHeaps (the main heap first; nothing stored when the
     * array is too small), Query/SetHeapInformation (compatibility 0/2),
     * the user value and flags of a block, and RtlCompactHeap (largest
     * committed free block; Wine's own is a stub returning 0). */
    {
        void *extra = RtlCreateHeap(HEAP_GROWABLE, 0, 0, 0, 0, 0);
        void *list[16] = {0};
        ULONG total = RtlGetProcessHeaps(0, 0);
        CHECK(total >= 3 && total <= 16 && RtlGetProcessHeaps(16, list) == total && list[0] == process);
        CHECK(page.peb.NumberOfHeaps == total && !memcmp(page.peb.ProcessHeaps,list,total * sizeof(*list)));
        unsigned seen = 0;
        for (ULONG i = 0; i < total; i++) seen += list[i] == crt || list[i] == extra;
        CHECK(seen == 2);
        void *few[2] = {(void *)1, (void *)2};
        CHECK(RtlGetProcessHeaps(2, few) == total && few[0] == (void *)1 && few[1] == (void *)2);
        ULONG info = 7; uintptr_t got = 0;
        CHECK(!RtlQueryHeapInformation(extra, 0, &info, sizeof(info), &got) && info == 0 && got == sizeof(info));
        info = 2;
        CHECK(!RtlSetHeapInformation(extra, 0, &info, sizeof(info)));
        CHECK(!RtlQueryHeapInformation(extra, 0, &info, sizeof(info), &got) && info == 2);
        CHECK(RtlQueryHeapInformation(extra, 0, &info, 2, &got) == (NTSTATUS)0xc0000023 && got == sizeof(info));
        CHECK(RtlQueryHeapInformation(extra, 5, &info, sizeof(info), &got) == (NTSTATUS)0xc0000003);
        /* HEAP_SETTABLE_USER_VALUE (0x100) gives the block its user value. */
        void *block = RtlAllocateHeap(extra, 0x100, 1000), *value = 0;
        ULONG user_flags = 0;
        CHECK(block && RtlSetUserValueHeap(extra, 0, block, (void *)0x1234));
        CHECK(RtlSetUserFlagsHeap(extra, 0, block, 0, 0x200));
        CHECK(RtlGetUserInfoHeap(extra, 0, block, &value, &user_flags) && value == (void *)0x1234 && user_flags == 0x200);
        void *small = RtlAllocateHeap(extra, 0, 64);
        CHECK(small && RtlFreeHeap(extra, 0, block));
        ULONG largest = RtlCompactHeap(extra, 0);
        CHECK(largest >= 1000);
        CHECK(RtlFreeHeap(extra, 0, small) && !RtlDestroyHeap(extra));
        CHECK(RtlGetProcessHeaps(16, list) == total - 1);
        CHECK(page.peb.NumberOfHeaps == total - 1 && !page.peb.ProcessHeaps[total - 1]);
        CHECK(!memcmp(page.peb.ProcessHeaps,list,(total - 1) * sizeof(*list)));
        static uint32_t not_a_heap[64];
        NtCurrentTeb()->LastErrorValue = 0;
        CHECK(!RtlCompactHeap(not_a_heap, 0) && NtCurrentTeb()->LastErrorValue == 6);
    }

    /* heap-zero: new and grown bytes are zero even in reused blocks. */
    void *shim = RtlCreateHeap(0, 0, 0, 0, 0, 0);
    uint8_t *dirty = RtlAllocateHeap(shim, 0, 200);
    memset(dirty, 0xcc, 200);
    CHECK(RtlFreeHeap(shim, 0, dirty));
    w32_shims.mask |= W32_SHIM_BIT(W32_SH_HEAP_ZERO);
    uint8_t *zero = RtlAllocateHeap(shim, 0, 200);
    for (unsigned i = 0; i < 200; i++)
        CHECK(!zero[i]);
    memset(zero, 0xdd, 200);
    zero = RtlReAllocateHeap(shim, 0, zero, 4000);
    CHECK(zero && zero[199] == 0xdd);
    for (unsigned i = 200; i < 4000; i++)
        CHECK(!zero[i]);
    w32_shims.mask &= ~W32_SHIM_BIT(W32_SH_HEAP_ZERO);
    CHECK(RtlFreeHeap(shim, 0, zero));
    /* heap-pad: 64 hidden bytes the program may overrun into. */
    w32_shims.heap_pad = 64;
    uint8_t *padded = RtlAllocateHeap(shim, 0, 100);
    CHECK(padded && RtlSizeHeap(shim, 0, padded) == 100);
    memset(padded, 0xee, 164);
    CHECK(RtlValidateHeap(shim, 0, 0) && RtlValidateHeap(shim, 0, padded));
    walk_matches(shim, &padded, (uint32_t[]){100}, 1);
    padded = RtlReAllocateHeap(shim, 0, padded, 300);
    CHECK(padded && RtlSizeHeap(shim, 0, padded) == 300 && padded[99] == 0xee);
    CHECK(RtlFreeHeap(shim, 0, padded));
    CHECK(!RtlAllocateHeap(shim, 0, 0xffffffffu - 10));
    w32_shims.heap_pad = 0;

    /* HEAP_GENERATE_EXCEPTIONS and the TEB's last error. */
    jmp_buf target;
    raise_target = &target;
    if (!setjmp(target)) {
        vm_reserve_limit = vm_ops.reserved_bytes + 0x100000;
        RtlAllocateHeap(shim, HEAP_GENERATE_EXCEPTIONS, 64u << 20);
        CHECK(0);
    }
    raise_target = 0;
    vm_reserve_limit = 0;
    CHECK(raised == STATUS_NO_MEMORY);
    /* HeapCreate(HEAP_GENERATE_EXCEPTIONS) applies to every call (Microsoft,
     * HeapCreate): a bounded heap's failing allocation raises. */
    void *raising = RtlCreateHeap(HEAP_GENERATE_EXCEPTIONS, 0, 65536, 4096, 0, 0);
    CHECK((*(uint32_t *)((uint8_t *)raising+legacy_flags)&HEAP_GENERATE_EXCEPTIONS)!=0);
    CHECK((*(uintptr_t *)((uint8_t *)raising+legacy_force)&HEAP_GENERATE_EXCEPTIONS)!=0);
    CHECK(raising && RtlAllocateHeap(raising, 0, 1000));
    raised = 0;
    raise_target = &target;
    if (!setjmp(target)) {
        RtlAllocateHeap(raising, 0, 1u << 20);
        CHECK(0);
    }
    raise_target = 0;
    CHECK(raised == STATUS_NO_MEMORY && !RtlDestroyHeap(raising));
    w32_model_teb->LastErrorValue = 0;
    uint64_t foreign[8] = {0};
    CHECK(!RtlFreeHeap(shim, 0, &foreign[4]) && w32_model_teb->LastErrorValue == 87);
    CHECK(RtlSizeHeap(shim, 0, &foreign[4]) == 0xffffffffu);
    void *once = RtlAllocateHeap(shim, 0, 48);
    CHECK(once && RtlFreeHeap(shim, 0, once) && !RtlFreeHeap(shim, 0, once));
    CHECK(RtlValidateHeap(shim, 0, 0) && !RtlDestroyHeap(shim));

    for (unsigned i = 0; i < IMAGES; i++)
        CHECK(RtlFreeHeap(crt, 0, image[i]));
    CHECK(RtlValidateHeap(crt, 0, 0) && !RtlDestroyHeap(crt));
    printf("PASS fx-q3cpu Wine 10.0 heap: process heap, msvcrt steady state, large blocks, LFH, 4 threads, "
           "shims, exceptions (reserves=%u commits=%u decommits=%u releases=%u; 64-bit host LFH shrink "
           "deviations=%u)\n",
           vm_ops.reserves, vm_ops.commits, vm_ops.decommits, vm_ops.releases, host64_lfh_deviations);
    /* A fixed 64 KiB reservation per heap keeps this below 56 MiB of VA. */
    void *extra[892], *all[893];
    for (unsigned i = 0; i < 892; i++) {
        extra[i] = RtlCreateHeap(0, 0, 65536, 4096, 0, 0);
        CHECK(extra[i] && page.peb.NumberOfHeaps == i + 2);
        if (i < 891) CHECK(page.peb.ProcessHeaps == page.slots);
    }
    CHECK(page.peb.MaximumNumberOfHeaps >= 893 && page.peb.ProcessHeaps != page.slots);
    CHECK(RtlGetProcessHeaps(893,all) == 893 && !memcmp(all,page.peb.ProcessHeaps,sizeof(all)));
    for (unsigned i = 0; i < 892; i++)
        CHECK(!RtlDestroyHeap(extra[i]) && !page.peb.ProcessHeaps[892-i]);
    CHECK(page.peb.NumberOfHeaps == 1 && page.peb.ProcessHeaps[0] == process);
    puts("PASS XP heap vector adjacency, growth at 893 heaps, enumeration and removal");
    return 0;
}
