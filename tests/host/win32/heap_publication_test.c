/* Race a failed PEB vector expansion against removal of another heap.
 * The host linker intercepts only the release boundary. All list, vector,
 * allocation and critical section operations use the production code.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "heap_host_vm.h"
#include "heap_host_core.h"
#include <pthread.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "heap publication line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
enum { CAPACITY = 892, ROUNDS = 64 };
static struct { struct w32_peb peb; void *slots[CAPACITY]; } page;
static pthread_barrier_t handoff;
static void *victim;
static _Thread_local int armed;
static _Thread_local unsigned failures;

static void rendezvous(void) {
    int status = pthread_barrier_wait(&handoff);
    CHECK(!status || status == PTHREAD_BARRIER_SERIAL_THREAD);
}

NTSTATUS W32API __real_RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);
NTSTATUS W32API __wrap_RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *cs) {
    /* Switch threads at the first full unlock after allocation failure.
     * Nested leaves in Wine cannot admit the other thread. */
    int hand_over = armed && vm_ops.failures > failures && cs->RecursionCount == 1;
    NTSTATUS status = __real_RtlLeaveCriticalSection(cs);
    if (hand_over) {
        armed = 0;
        rendezvous();
        rendezvous();
    }
    return status;
}

static void *destroy_worker(void *arg) {
    (void)arg;
    host_thread_begin();
    w32_model_teb->ProcessEnvironmentBlock = &page.peb;
    for (unsigned i = 0; i < ROUNDS; i++) {
        rendezvous();
        CHECK(!RtlDestroyHeap(victim));
        rendezvous();
    }
    host_thread_end();
    return 0;
}

static void check_vector(unsigned expected) {
    void *list[CAPACITY + 1];
    CHECK(RtlGetProcessHeaps(CAPACITY + 1, list) == expected);
    CHECK(page.peb.NumberOfHeaps == expected);
    CHECK(page.peb.MaximumNumberOfHeaps == CAPACITY && page.peb.ProcessHeaps == page.slots);
    CHECK(!memcmp(page.slots, list, expected * sizeof(*list)));
    if (expected < CAPACITY) CHECK(!page.slots[expected]);
}

/* Race for the last slot with the same growth failure in force. Each
 * round keeps the winning heap alive until all contenders have tried. */
static void *contend(void *arg) {
    void **result = arg;
    host_thread_begin();
    w32_model_teb->ProcessEnvironmentBlock = &page.peb;
    for (unsigned i = 0; i < ROUNDS; i++) {
        rendezvous();
        *result = RtlCreateHeap(0, 0, 65536, 4096, 0, 0);
        rendezvous();
        rendezvous();
        if (*result) CHECK(!RtlDestroyHeap(*result));
        rendezvous();
    }
    host_thread_end();
    return 0;
}

int main(void) {
    host_thread_begin();
    w32_model_teb->ProcessEnvironmentBlock = &page.peb;
    page.peb.MaximumNumberOfHeaps = CAPACITY;
    page.peb.ProcessHeaps = page.slots;
    void *process = RtlCreateHeap(HEAP_GROWABLE, 0, 0x100000, 0x10000, 0, 0);
    CHECK(process);
    void *extra[CAPACITY - 2];
    for (unsigned i = 0; i < CAPACITY - 2; i++) {
        extra[i] = RtlCreateHeap(0, 0, 65536, 4096, 0, 0);
        CHECK(extra[i]);
    }
    /* Consume the process heap's remaining vector-sized blocks. Leave
     * room in the VM model only for the victim and candidate heaps. */
    vm_reserve_limit = vm_ops.reserved_bytes;
    void *fill[256];
    unsigned used = 0;
    while (used < 256 && (fill[used] = RtlAllocateHeap(process, 0, 2 * CAPACITY * sizeof(void *)))) used++;
    CHECK(used && used < 256);
    vm_reserve_limit += 2 * 65536;
    pthread_t worker;
    CHECK(!pthread_barrier_init(&handoff, 0, 2));
    CHECK(!pthread_create(&worker, 0, destroy_worker, 0));
    for (unsigned i = 0; i < ROUNDS; i++) {
        victim = RtlCreateHeap(0, 0, 65536, 4096, 0, 0);
        CHECK(victim);
        check_vector(CAPACITY);
        unsigned reserves = vm_ops.reserves, releases = vm_ops.releases;
        failures = vm_ops.failures;
        armed = 1;
        CHECK(!RtlCreateHeap(0, 0, 65536, 4096, 0, 0));
        CHECK(!armed && vm_ops.failures > failures);
        CHECK(vm_ops.reserves == reserves + 1 && vm_ops.releases == releases + 2);
        check_vector(CAPACITY - 1);
    }
    CHECK(!pthread_join(worker, 0));
    CHECK(!pthread_barrier_destroy(&handoff));
    pthread_t contenders[3];
    void *results[3];
    CHECK(!pthread_barrier_init(&handoff, 0, 4));
    for (unsigned j = 0; j < 3; j++) CHECK(!pthread_create(&contenders[j], 0, contend, &results[j]));
    for (unsigned i = 0; i < ROUNDS; i++) {
        failures = vm_ops.failures;
        rendezvous();
        rendezvous();
        check_vector(CAPACITY);
        CHECK(vm_ops.failures >= failures + 2);
        CHECK(!!results[0] + !!results[1] + !!results[2] == 1);
        CHECK(page.slots[1] == (results[0] ? results[0] : results[1] ? results[1] : results[2]));
        rendezvous();
        rendezvous();
        check_vector(CAPACITY - 1);
    }
    for (unsigned j = 0; j < 3; j++) CHECK(!pthread_join(contenders[j], 0));
    CHECK(!pthread_barrier_destroy(&handoff));
    vm_reserve_limit = 0;
    while (used) CHECK(RtlFreeHeap(process, 0, fill[--used]));
    for (unsigned i = 0; i < CAPACITY - 2; i++) CHECK(!RtlDestroyHeap(extra[i]));
    check_vector(1);
    CHECK(RtlValidateHeap(process, 0, 0));
    host_thread_end();
    puts("PASS 64 concurrent heap destroys and 64 three-way races during failed PEB vector growth");
    return 0;
}
