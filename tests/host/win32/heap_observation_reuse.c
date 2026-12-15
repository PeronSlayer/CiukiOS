/* A retained result can become payload after unobserved RTL reuse.
 * Exercise the production allocator and kernel observer together.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "heap_host_vm.h"
#include "heap_host_core.h"
#include <assert.h>
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/w32_core.h>

/* Translate the native heap's first committed granule to a Win32 address.
 * This keeps the observer's actual 32-bit layout on a native ASan host. */
enum { GUEST_HEAP = 0x400000, REQUEST = 0xf70,
       ALIGN = 2 * sizeof(void *), STRIDE = (REQUEST + 8 + ALIGN - 1) & ~(ALIGN - 1) };
static uint8_t *arena;
static uint32_t candidate;
static unsigned candidate_reads;
int ua_user_read_resident(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes) {
    (void)u;
    if (bytes && src < candidate && (uint64_t)src + bytes > candidate - 8) candidate_reads++;
    if (src < GUEST_HEAP || src - GUEST_HEAP > 0x10000 || bytes > 0x10000 - (src - GUEST_HEAP))
        return -EFAULT;
    memcpy(dst,arena + src - GUEST_HEAP,bytes);
    return 0;
}
struct ua_extent *ua_find(const struct uaddr *u, uint32_t address) {
    (void)u; (void)address;
    return NULL;
}
#include "../../../src/kernel/proc/win32/heap_observation.h"
static void lookup_header(struct process *p, uint32_t v[22]) {
    (void)p; (void)v;
    abort(); /* This fixture never requests caller code. */
}
static uint32_t guest(const uint8_t *ptr) {
    assert(ptr >= arena && ptr - arena < 0x10000);
    return GUEST_HEAP + (uint32_t)(ptr - arena);
}
static struct ciuki_w32_trace completion(const char *api, uint32_t third, uint32_t result) {
    struct ciuki_w32_trace r = {.event=CIUKI_W32_TRACE_LEAVE,.module="kernel32.dll"};
    strcpy(r.symbol,api);
    r.value[0]=GUEST_HEAP;r.value[2]=third;r.value[7]=result;
    r.value[4]=7;r.value[12]=1;
    return r;
}
static void replay(bool observed_frees) {
    arena=RtlCreateHeap(0,0,0,0x10000,0,0);
    assert(arena);
    uint8_t *a=RtlAllocateHeap(arena,0,REQUEST), *b=RtlAllocateHeap(arena,0,REQUEST);
    uint8_t *guard=RtlAllocateHeap(arena,0,REQUEST);
    assert(a && b==a+STRIDE && guard==b+STRIDE);
    candidate=guest(b);
    struct process p={0};
    struct heap_history history={0};
    struct ciuki_w32_trace r=completion("HeapAlloc",REQUEST,guest(a));
    heap_observe(&p,&history,&r,1);
    r=completion("HeapAlloc",REQUEST,candidate);
    heap_observe(&p,&history,&r,2);
    assert(RtlFreeHeap(arena,0,a));
    if (observed_frees) {
        r=completion("HeapFree",guest(a),1);
        heap_observe(&p,&history,&r,3);
    }
    assert(RtlFreeHeap(arena,0,b));
    if (observed_frees) {
        r=completion("HeapFree",candidate,1);
        heap_observe(&p,&history,&r,4);
    }
    /* Direct RTL reuse is deliberately absent from the observation history.
     * The old B header is now strictly inside this live allocation. */
    uint8_t *merged=RtlAllocateHeap(arena,0,2*STRIDE-8);
    assert(merged==a && b-8>merged && b<=merged+RtlSizeHeap(arena,0,merged));
    const uint32_t payload[]={0x000001ef, observed_frees ? 0x01460000 : 0x00750000};
    memcpy(b-8,payload,sizeof(payload));
    /* Confirm ownership with the heap's own walk under its lock. B's old
     * address is no longer a live base, despite the convincing payload. */
    struct w32_heap_entry entry={0};
    unsigned live=0;
    NTSTATUS status;
    assert(RtlLockHeap(arena));
    while (!(status=RtlWalkHeap(arena,&entry))) {
        if (!(entry.Flags & W32_HEAP_ENTRY_BUSY)) continue;
        assert(entry.DataAddress!=b);
        live+=entry.DataAddress==merged;
    }
    assert(status==(NTSTATUS)0x8000001a && live==1 && RtlUnlockHeap(arena));
    for (unsigned resize=0;resize<2;resize++) {
        vm_reserve_limit=vm_ops.reserved_bytes;
        assert(!(resize?RtlReAllocateHeap(arena,0,merged,candidate):RtlAllocateHeap(arena,0,candidate)));
        vm_reserve_limit=0;
        r=completion(resize?"HeapReAlloc":"HeapAlloc",resize?guest(merged):candidate,0);
        if (resize) { r.value[3]=candidate;r.value[4]=15; }
        assert(heap_boundary(&r));
        candidate_reads=0;
        struct heap_match m=heap_observe(&p,&history,&r,5+resize);
        assert(m.ptr==candidate && m.seq==2 && m.bytes==REQUEST && m.released==(observed_frees?4u:0u));
        assert(r.value[6]==candidate);
        assert(!candidate_reads); /* A plausible payload tag must not even be read. */
        assert(!(r.value[5] & (HEAP_PREFIX|HEAP_PROBED|HEAP_PLAUSIBLE)));
        assert(!r.value[16] && !r.value[17]);
        assert(!memcmp(b-8,payload,sizeof(payload)));
    }
    struct proc_thread t={.process=&p};
    struct heap_site site={0};
    uint32_t ordinary[22]={0};
    assert(!heap_origin(&t,&history,ordinary,&site));
    assert(RtlFreeHeap(arena,0,merged) && RtlFreeHeap(arena,0,guard));
    assert(RtlValidateHeap(arena,0,0) && !RtlDestroyHeap(arena));
    printf("PASS retained %s address: coalesced RTL reuse, no payload reads on failed alloc/realloc\n",
           observed_frees?"released":"unreleased");
}
int main(int argc, char **argv) {
    assert(argc==1 || (argc==2 && (!strcmp(argv[1],"released") || !strcmp(argv[1],"unreleased"))));
    host_thread_begin();
    host_peb.ProcessHeap=RtlCreateHeap(HEAP_GROWABLE,0,0x100000,0x10000,0,0);
    assert(host_peb.ProcessHeap);
    if (argc==1 || !strcmp(argv[1],"released")) replay(true);
    if (argc==1 || !strcmp(argv[1],"unreleased")) replay(false);
    host_thread_end();
    return 0;
}
