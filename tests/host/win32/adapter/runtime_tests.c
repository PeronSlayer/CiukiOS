/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include "linux.h"
#include <w32/shims.h> /* fx-d3dinteg: w32_shims, W32_SH_DDRAW_WINED3D */
void w32_stub_vm_teardown(void); /* services/ciuki_stub.c (fx-q3cpu) */
int w32_builtin_version(const char *, uint16_t[4]); /* ntdll/ldr_exports.c */
#ifdef W32_HOST_MODEL
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#endif
#define REQUIRE(c)                                                                                 \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            host_print("FAIL line ");                                                              \
            host_number(__LINE__);                                                                 \
            host_print("\n");                                                                      \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static struct w32_loader loader;
/* Randomised conformance: contents survive neighbours' traffic, reallocation
 * preserves prefixes, structure validates, large blocks return segments. */
static ULONG lcg_state = 0x1234567u;
static ULONG lcg(void) {
    lcg_state = lcg_state * 1103515245u + 12345u;
    return lcg_state >> 8;
}
static int heap_stress(void) {
    enum { SLOTS = 512 };
    static uint8_t *slot[SLOTS];
    static ULONG length[SLOTS];
    void *h = RtlCreateHeap(HEAP_GROWABLE, 0, 0, 0, 0, 0);
    if (!h)
        return 0;
    ULONG start = host.allocations;
    for (ULONG op = 0; op < 20000; op++) {
        ULONG i = lcg() % SLOTS, kind = lcg() % 8;
        ULONG n = kind == 7 ? 0x80000 + lcg() % 65536 : lcg() % (kind < 4 ? 64 : 4096);
        if (slot[i]) {
            for (ULONG k = 0; k < length[i]; k++)
                if (slot[i][k] != (uint8_t)(i + k))
                    return 0;
            /* Exact on i386 (the CiukiOS target, the real-i386 run). fx-q3cpu:
             * on 64-bit host models Wine's layout (BLOCK_ALIGN 16, 8-byte
             * header) lets an in-place LFH shrink keep a larger bin, so
             * HeapSize may exceed the request by less than one bin step. */
            ULONG reported = RtlSizeHeap(h, 0, slot[i]);
            if (reported != length[i] &&
                !(sizeof(void *) == 8 && reported > length[i] && reported - length[i] < 256))
                return 0;
            if (kind & 1) {
                if (!RtlFreeHeap(h, 0, slot[i]))
                    return 0;
                slot[i] = 0;
                continue;
            }
            uint8_t *q = RtlReAllocateHeap(h, 0, slot[i], n);
            if (!q)
                return 0;
            for (ULONG k = 0; k < length[i] && k < n; k++)
                if (q[k] != (uint8_t)(i + k))
                    return 0;
            slot[i] = q;
        } else if (!(slot[i] = RtlAllocateHeap(h, 0, n)) || ((uintptr_t)slot[i] & 7))
            return 0;
        length[i] = n;
        for (ULONG k = 0; k < n; k++)
            slot[i][k] = (uint8_t)(i + k);
        if (!(op % 997) && !RtlValidateHeap(h, 0, 0))
            return 0;
    }
    if (!RtlValidateHeap(h, 0, 0))
        return 0;
    for (ULONG i = 0; i < SLOTS; i++)
        if (slot[i] && !RtlFreeHeap(h, 0, slot[i]))
            return 0;
        else
            slot[i] = 0;
    /* Everything free: the initial segment plus the wholly free growth segments the production heap
     * retains (fx-q3mesa round 2, at most RETAINED_FREE = 1 MiB, so at most 256 pages-mappings);
     * RtlDestroyHeap returns all of them (heaps() checks the baseline after it). */
    if (!RtlValidateHeap(h, 0, 0) || host.allocations < start || host.allocations - start > 256)
        return 0;
    return !RtlDestroyHeap(h);
}
static int heaps(void) {
    /* fx-q3cpu: the heap is Wine 10.0's, whose first heap is the main
     * process heap (never destroyed); the loader creates it first. */
    if (!host.peb.ProcessHeap)
        host.peb.ProcessHeap = RtlCreateHeap(HEAP_GROWABLE, 0, 0x100000, 0x10000, 0, 0);
    REQUIRE(host.peb.ProcessHeap);
    ULONG baseline = host.allocations;
    void *h = RtlCreateHeap(HEAP_GROWABLE, 0, 0, 0, 0, 0);
    REQUIRE(h);
    uint8_t *a = RtlAllocateHeap(h, HEAP_ZERO_MEMORY, 17);
    REQUIRE(a && !((uintptr_t)a & 7));
    for (ULONG i = 0; i < 17; i++)
        REQUIRE(!a[i]);
    REQUIRE(RtlSizeHeap(h, 0, a) == 17);
    a[0] = 0x72;
    uint8_t *b = RtlReAllocateHeap(h, HEAP_ZERO_MEMORY, a, 170);
    REQUIRE(b && b[0] == 0x72);
    for (ULONG i = 17; i < 170; i++)
        REQUIRE(!b[i]);
    REQUIRE(RtlValidateHeap(h, 0, b));
    REQUIRE(RtlSizeHeap(h, 0, (void *)1) == 0xffffffffu);
    struct w32_heap_entry e = {0};
    REQUIRE(!RtlWalkHeap(h, &e) && e.Flags == 2);
    ULONG busy = 0, freed = 0, walked = 0;
    while (!RtlWalkHeap(h, &e) && walked++ < 1000) {
        if (e.Flags & W32_HEAP_ENTRY_BUSY) { /* Wine/NT: BUSY | BLOCK | COMMITTED */
            busy++;
            REQUIRE(e.DataAddress == b && e.DataSize == 170);
        } else if (!e.Flags)
            freed++;
    }
    REQUIRE(busy == 1 && freed >= 1 && walked < 1000);
    REQUIRE(RtlWalkHeap(h, &e) == (NTSTATUS)0x8000001a);
    /* Interior and misaligned pointers are not blocks. */
    REQUIRE(!RtlFreeHeap(h, 0, b + 8) && !RtlFreeHeap(h, 0, b + 1));
    REQUIRE(RtlSizeHeap(h, 0, b) == 170);
    REQUIRE(RtlFreeHeap(h, 0, 0));
    b[100] = 0x72;
    REQUIRE(RtlFreeHeap(h, 0, b));
    /* Freed bytes are not zeroed or poisoned; the first 8 hold the free
     * list's links (Wine's struct entry, NT's FreeList entry). */
    REQUIRE(b[100] == 0x72);
    REQUIRE(!RtlFreeHeap(h, 0, b));
    REQUIRE(!RtlReAllocateHeap(h, 0, 0, 32));
    REQUIRE(RtlValidateHeap(h, 0, 0));
    void *zero = RtlAllocateHeap(h, 0, 0);
    REQUIRE(zero && RtlSizeHeap(h, 0, zero) == 0);
    REQUIRE(RtlFreeHeap(h, 0, zero));
    REQUIRE(!RtlDestroyHeap(h));
    h = RtlCreateHeap(0, 0, 4096, 4096, 0, 0);
    REQUIRE(h);
    a = RtlAllocateHeap(h, 0, 1000);
    REQUIRE(a);
    /* fx-q3cpu: 9000 bytes exceed the bounded region on 32- and 64-bit hosts
     * (Wine rounds regions to 0x400 * sizeof(void *)). */
    REQUIRE(!RtlAllocateHeap(h, 0, 9000));
    REQUIRE(!RtlReAllocateHeap(h, HEAP_REALLOC_IN_PLACE_ONLY, a, 9000));
    REQUIRE(RtlSizeHeap(h, 0, a) == 1000);
    REQUIRE(!RtlDestroyHeap(h));
    /* Wine 10.0, as NT, takes tail and free checking from the global flags
     * only (CiukiOS has none): requested at creation they change nothing. */
    h = RtlCreateHeap(HEAP_GROWABLE | HEAP_TAIL_CHECKING_ENABLED | HEAP_FREE_CHECKING_ENABLED, 0, 0,
                      0, 0, 0);
    REQUIRE(h);
    a = RtlAllocateHeap(h, 0, 16);
    REQUIRE(a && w32_u32(a) != 0xbaadf00d);
    a[16] = 0;
    REQUIRE(RtlValidateHeap(h, 0, a));
    a[0] = 0x11;
    REQUIRE(RtlFreeHeap(h, 0, a) && w32_u32(a) != 0xfeeefeee);
    REQUIRE(!RtlDestroyHeap(h));
    h = RtlCreateHeap(HEAP_GROWABLE | HEAP_NO_SERIALIZE, 0, 0, 0, 0, 0);
    REQUIRE(h);
    REQUIRE(!RtlAllocateHeap(h, 0, 0xffffffffu));
    host.fail_after = 0;
    REQUIRE(!RtlAllocateHeap(h, 0, 100000));
    host.fail_after = -1;
    REQUIRE(RtlValidateHeap(h, 0, 0));
    REQUIRE(!RtlDestroyHeap(h));
    REQUIRE(host.allocations == baseline);
    REQUIRE(heap_stress());
    REQUIRE(host.allocations == baseline);
    host_print("PASS heaps\n");
    return 0;
}
static RTL_CRITICAL_SECTION shared_cs;
#ifdef W32_HOST_MODEL
static volatile ULONG entered, release_child;
static void *contender(void *arg) {
    (void)arg;
    RtlEnterCriticalSection(&shared_cs);
    __atomic_store_n(&entered, 1, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&release_child, __ATOMIC_ACQUIRE))
        sched_yield();
    RtlLeaveCriticalSection(&shared_cs);
    return 0;
}
/* enters the section and keeps it until the main thread has left it on its behalf */
static void *holder(void *arg) {
    (void)arg;
    RtlEnterCriticalSection(&shared_cs);
    __atomic_store_n(&entered, 1, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&release_child, __ATOMIC_ACQUIRE))
        sched_yield();
    return 0;
}
#endif
static int critical(void) {
    REQUIRE(!RtlInitializeCriticalSection(&shared_cs));
    REQUIRE(shared_cs.LockCount == -1);
    REQUIRE(!RtlEnterCriticalSection(&shared_cs));
    REQUIRE(RtlTryEnterCriticalSection(&shared_cs));
    REQUIRE(shared_cs.RecursionCount == 2 && shared_cs.LockCount == 1);
    REQUIRE(!RtlLeaveCriticalSection(&shared_cs));
    REQUIRE(!RtlLeaveCriticalSection(&shared_cs));
    REQUIRE(shared_cs.LockCount == -1 && !shared_cs.OwningThread);
#ifdef W32_HOST_MODEL
    REQUIRE(!RtlEnterCriticalSection(&shared_cs));
    pthread_t t;
    REQUIRE(!pthread_create(&t, 0, contender, 0));
    while (__atomic_load_n(&shared_cs.LockCount, __ATOMIC_RELAXED) < 1)
        sched_yield();
    REQUIRE(!__atomic_load_n(&entered, __ATOMIC_ACQUIRE));
    REQUIRE(!RtlLeaveCriticalSection(&shared_cs));
    while (!__atomic_load_n(&entered, __ATOMIC_ACQUIRE))
        sched_yield();
    REQUIRE(!RtlTryEnterCriticalSection(&shared_cs));
    __atomic_store_n(&release_child, 1, __ATOMIC_RELEASE);
    REQUIRE(!pthread_join(t, 0));
    REQUIRE(shared_cs.LockCount == -1);
    /* fx-inst-engines: a section is released by whichever thread leaves it (Windows retail and Wine 10.0
     * keep no owner check): NSIS 2.0's threaded LZMA decoder enters the section in one thread and the
     * extractor leaves it from another. */
    __atomic_store_n(&entered, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&release_child, 0, __ATOMIC_RELEASE);
    REQUIRE(!pthread_create(&t, 0, holder, 0));
    while (!__atomic_load_n(&entered, __ATOMIC_ACQUIRE))
        sched_yield();
    REQUIRE(shared_cs.RecursionCount == 1 && shared_cs.OwningThread);
    REQUIRE(!RtlLeaveCriticalSection(&shared_cs));
    REQUIRE(!shared_cs.OwningThread && shared_cs.LockCount == -1 && !shared_cs.RecursionCount);
    REQUIRE(!RtlEnterCriticalSection(&shared_cs)); /* free again */
    REQUIRE(!RtlLeaveCriticalSection(&shared_cs));
    __atomic_store_n(&release_child, 1, __ATOMIC_RELEASE);
    REQUIRE(!pthread_join(t, 0));
#endif
    REQUIRE(!RtlDeleteCriticalSection(&shared_cs));
    host_print("PASS critical\n");
    return 0;
}
static int strings(void) {
    ANSI_STRING a;
    UNICODE_STRING u;
    RtlInitAnsiString(&a, "a\x80\xe9");
    REQUIRE(!RtlAnsiStringToUnicodeString(&u, &a, 1));
    REQUIRE(u.Length == 6 && u.Buffer[1] == 0x20ac);
    ANSI_STRING back;
    REQUIRE(!RtlUnicodeStringToAnsiString(&back, &u, 1));
    REQUIRE(!w32_strcmp(back.Buffer, a.Buffer));
    UNICODE_STRING upper;
    REQUIRE(!RtlUpcaseUnicodeString(&upper, &u, 1));
    REQUIRE(upper.Buffer[0] == 'A' && upper.Buffer[2] == 0xc9);
    REQUIRE(RtlEqualUnicodeString(&upper, &u, 1));
    REQUIRE(!RtlEqualUnicodeString(&upper, &u, 0));
    RtlFreeAnsiString(&back);
    RtlFreeUnicodeString(&upper);
    RtlFreeUnicodeString(&u);
    WCHAR path[] = {'C', ':', '\\', 'f', 'o', 'o', '\\', '.', '.', '\\', 'b', 'a', 'r', 0},
          out[128], *part;
    REQUIRE(RtlGetFullPathName_U(path, sizeof(out), out, &part) == 12);
    REQUIRE(part == out + 3 && part[0] == 'b');
    REQUIRE(RtlDosPathNameToNtPathName_U(path, &u, &part, 0));
    REQUIRE(u.Buffer[0] == '\\' && u.Buffer[1] == '?' && u.Buffer[4] == 'C');
    RtlFreeUnicodeString(&u);
    WCHAR empty[1] = {0};
    RtlInitUnicodeString(&u, empty);
    REQUIRE(!u.Length && u.MaximumLength == 2);
    REQUIRE(RtlNtStatusToDosError(STATUS_DLL_NOT_FOUND) == 126);
    host_print("PASS strings\n");
    return 0;
}
static ULONG seh_calls, seh_mode, nested_seen;
static LONG W32API top_handler(struct w32_exception_pointers *p) {
    p->ContextRecord->Eax = 77;
    return -1;
}
static LONG handler(struct w32_exception *r, struct w32_seh *f, struct w32_context *c,
                    struct w32_seh **dispatch) {
    seh_calls++;
    if (seh_mode == 1)
        return ExceptionContinueExecution;
    if (seh_mode == 2)
        return 99;
    if (seh_mode == 3) {
        *dispatch = f->Prev;
        return ExceptionNestedException;
    }
    if (seh_mode == 4 && f->Prev != (void *)~(uintptr_t)0) {
        *dispatch = f->Prev;
        return ExceptionCollidedUnwind;
    }
    if (seh_mode == 5 && r->ExceptionCode == 1) {
        struct w32_exception inner = {0};
        inner.ExceptionCode = 2;
        NTSTATUS s = w32_dispatch_exception(&inner, c);
        nested_seen =
            s == STATUS_UNHANDLED_EXCEPTION && (inner.ExceptionFlags & EXCEPTION_NESTED_CALL) == 0;
    }
    return ExceptionContinueSearch;
}
static int seh(void) {
    struct w32_seh frames[3];
    struct w32_context c = {0};
    struct w32_exception r = {0};
    for (ULONG i = 0; i < 3; i++) {
        frames[i].Prev = i == 2 ? (void *)~(uintptr_t)0 : &frames[i + 1];
        frames[i].Handler = handler;
    }
    struct w32_teb *t = NtCurrentTeb();
    void *lo = t->Tib.StackLimit, *hi = t->Tib.StackBase;
    /* Include the protected-call guards on the real host C stack. */
    t->Tib.StackLimit = (void *)((uintptr_t)&frames - 65536);
    t->Tib.StackBase = (void *)((uintptr_t)&frames + 65536);
    t->Tib.ExceptionList = frames;
    seh_mode = 0;
    seh_calls = 0;
    REQUIRE(w32_dispatch_exception(&r, &c) == STATUS_UNHANDLED_EXCEPTION && seh_calls == 3);
    seh_mode = 1;
    REQUIRE(!w32_dispatch_exception(&r, &c));
    r.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
    REQUIRE(w32_dispatch_exception(&r, &c) == STATUS_NONCONTINUABLE_EXCEPTION);
    r.ExceptionFlags = 0;
    seh_mode = 2;
    REQUIRE(w32_dispatch_exception(&r, &c) == STATUS_INVALID_DISPOSITION);
    seh_mode = 0;
    frames[1].Prev = frames;
    REQUIRE(w32_dispatch_exception(&r, &c) == STATUS_BAD_STACK);
    frames[1].Prev = &frames[2];
    r.ExceptionFlags = 0;
    seh_calls = 0;
    REQUIRE(!w32_unwind(&frames[2], &r, &c) && seh_calls == 2 &&
            t->Tib.ExceptionList == &frames[2]);
    REQUIRE(r.ExceptionFlags & EXCEPTION_UNWINDING);
    t->Tib.ExceptionList = frames;
    r.ExceptionFlags = 0;
    seh_mode = 4;
    REQUIRE(!w32_unwind(&frames[1], &r, &c) && t->Tib.ExceptionList == &frames[1]);
    t->Tib.ExceptionList = frames;
    seh_mode = 4;
    seh_calls = 0;
    REQUIRE(!w32_unwind(0, &r, &c) && seh_calls == 2 &&
            t->Tib.ExceptionList == (void *)~(uintptr_t)0);
    t->Tib.ExceptionList = frames;
    seh_mode = 5;
    r.ExceptionCode = 1;
    r.ExceptionFlags = 0;
    nested_seen = 0;
    REQUIRE(w32_dispatch_exception(&r, &c) == STATUS_UNHANDLED_EXCEPTION && nested_seen);
    struct w32_exception_pointers pointers = {&r, &c};
    REQUIRE(!SetUnhandledExceptionFilter(top_handler));
    REQUIRE(UnhandledExceptionFilter(&pointers) == -1 && c.Eax == 77);
    t->CoreFilterDepth = 1;
    REQUIRE(!UnhandledExceptionFilter(&pointers));
    t->CoreFilterDepth = 0;
    REQUIRE(SetUnhandledExceptionFilter(0) == top_handler);
    t->Tib.ExceptionList = (void *)~(uintptr_t)0;
    t->Tib.StackLimit = lo;
    t->Tib.StackBase = hi;
    host_print("PASS seh-state-machine\n");
    return 0;
}
static struct {
    ULONG base, reason;
    int dll;
} callback_trace[256];
static ULONG trace_count;
static int reentrant_query;
static int quiet_invoke(void *opaque, void *proc, void *module, ULONG reason, int dll) {
    (void)proc;
    (void)module;
    struct host_state *s = opaque;
    s->invocations++;
    if (trace_count < 256) {
        callback_trace[trace_count].base = (ULONG)(uintptr_t)module;
        callback_trace[trace_count].reason = reason;
        callback_trace[trace_count++].dll = dll;
    }
    /* DllMain must observe its module and recursive loader lock. */
    if (dll && reason == 1) {
        if (!RtlTryEnterCriticalSection(&loader.lock))
            return 0;
        RtlLeaveCriticalSection(&loader.lock);
        if (reentrant_query)
            for (struct w32_module *m = loader.modules; m; m = m->next)
                if (m->pe.image == module) {
                    if (!w32_ldr_module(&loader, m->name) ||
                        w32_ldr_proc(&loader, m, "AbsentInsideDllMain", 0, 0xffffffffu))
                        return 0;
                    if (!loader.module_count)
                        return 0;
                }
    }
    if (s->fail_attach == 2 && dll && reason == 1)
        for (struct w32_module *m = loader.modules; m; m = m->next)
            if (m->pe.image == module && !w32_strcmp(m->name, "consumer-dll.dll"))
                return 0;
    return !(s->fail_attach == 1 && dll && reason == 1);
}
static int load_file(const char *directory, const char *name, ULONG flags, struct w32_module **m) {
    char path[W32_PATH_MAX];
    ULONG n = w32_strlen(directory);
    w32_copy(path, directory, n);
    path[n++] = '/';
    w32_copy_string(path + n, sizeof(path) - n, name);
    return w32_ldr_load(&loader, path, flags, m);
}
static int loaders(const char *directory) {
    host.services.invoke = quiet_invoke;
    ULONG baseline = host.allocations;
    w32_ldr_init(&loader, &host.services, &host.peb);
    w32_ldr_bind(&loader);
    w32_copy_string(loader.exe_directory, sizeof(loader.exe_directory), directory);
    REQUIRE(w32_ldr_thread_attach(&loader, &host.teb));
    struct w32_module *m, *again;
    REQUIRE(load_file(directory, "consumer.exe", 0, &m));
    REQUIRE(loader.module_count == 2);
    REQUIRE(w32_ldr_load(&loader, "provider.dll", 0, &again));
    REQUIRE(again->references == 1);
    void *fn = w32_ldr_proc(&loader, again, "FixtureValue", 0, 0);
    REQUIRE(fn);
    REQUIRE(w32_ldr_proc(&loader, again, 0, 11, 0));
    REQUIRE(!w32_ldr_proc(&loader, again, 0, 8, 0));
    REQUIRE(loader.error.code == 127);
    REQUIRE(w32_ldr_free(&loader, m));
    REQUIRE(loader.module_count == 1);
    REQUIRE(w32_ldr_free(&loader, again));
    REQUIRE(loader.module_count == 0);
    trace_count = 0;
    reentrant_query = 1;
    REQUIRE(load_file(directory, "consumer-dll.dll", 0, &m));
    reentrant_query = 0;
    REQUIRE(!loader.error.code);
    ULONG consumer_base = m->pe.base, provider_base = m->dependencies[0]->pe.base;
    REQUIRE(trace_count == 2 && callback_trace[0].base == provider_base &&
            callback_trace[1].base == consumer_base);
    REQUIRE(callback_trace[0].reason == 1 && callback_trace[1].reason == 1);
    REQUIRE(w32_ldr_free(&loader, m));
    REQUIRE(trace_count == 4 && callback_trace[2].base == consumer_base &&
            callback_trace[3].base == provider_base);
    REQUIRE(callback_trace[2].reason == 0 && callback_trace[3].reason == 0);
    host.fail_attach = 2;
    trace_count = 0;
    REQUIRE(!load_file(directory, "consumer-dll.dll", 0, &m));
    host.fail_attach = 0;
    REQUIRE(loader.error.code == 1114 && !loader.module_count && trace_count == 4);
    REQUIRE(callback_trace[0].reason == 1 && callback_trace[1].reason == 1 &&
            callback_trace[2].reason == 0 && callback_trace[3].reason == 0);
    REQUIRE(callback_trace[0].base == callback_trace[3].base &&
            callback_trace[1].base == callback_trace[2].base);
    host.fail_attach = 1;
    REQUIRE(!load_file(directory, "consumer-dll.dll", 0, &m));
    REQUIRE(loader.error.code == 1114 && loader.module_count == 0);
    host.fail_attach = 0;
    ULONG invokes = host.invocations;
    REQUIRE(load_file(directory, "resource-named.exe", W32_LOAD_DATAFILE, &m));
    REQUIRE(host.invocations == invokes);
    static WCHAR hello[] = {'H', 'E', 'L', 'L', 'O', 0};
    const void *data;
    ULONG n;
    REQUIRE(w32_pe_resource(&m->pe, (struct w32_resource_key){10, 0},
                            (struct w32_resource_key){0, hello}, 1033, &data, &n));
    REQUIRE(n == 12);
    REQUIRE(!w32_pe_resource(&m->pe, (struct w32_resource_key){10, 0},
                             (struct w32_resource_key){0, hello}, 1040, &data, &n));
    REQUIRE(w32_ldr_free(&loader, m));
    REQUIRE(load_file(directory, "tls.exe", 0, &m));
    REQUIRE(m->tls_index < W32_MAX_TLS);
    uint8_t *tls = host.teb.ThreadLocalStoragePointer[m->tls_index];
    REQUIRE(tls && tls[0] == 1 && tls[3] == 4 && !tls[4]);
    struct w32_teb other = host.teb;
    REQUIRE(w32_ldr_thread_attach(&loader, &other));
    REQUIRE(other.ThreadLocalStoragePointer[m->tls_index] != tls);
    REQUIRE(((uint8_t *)other.ThreadLocalStoragePointer[m->tls_index])[0] == 1);
    w32_ldr_thread_detach(&loader, &other);
    REQUIRE(w32_ldr_free(&loader, m));
    REQUIRE(w32_ldr_thread_attach(&loader, &other));
    REQUIRE(load_file(directory, "tls-dll.dll", 0, &m));
    REQUIRE(other.ThreadLocalStoragePointer[m->tls_index] &&
            host.teb.ThreadLocalStoragePointer[m->tls_index]);
    REQUIRE(w32_ldr_free(&loader, m));
    w32_ldr_thread_detach(&loader, &other);
    REQUIRE(load_file(directory, "reloc-highlow.exe", 0, &m));
    void *collision = host.services.map(&host, 0x00400000, 0x10000, 1);
    REQUIRE(!collision);
    REQUIRE(load_file(directory, "reloc-low.exe", 0, &again));
    REQUIRE(again->pe.base != 0x400000);
    REQUIRE(w32_ldr_free(&loader, again));
    REQUIRE(!load_file(directory, "no-reloc-dll.dll", 0, &again));
    REQUIRE(loader.error.code == 193);
    REQUIRE(w32_ldr_free(&loader, m));
    for (LONG fail = 0; fail < 6; fail++) {
        host.fail_after = fail;
        int ok = load_file(directory, "consumer.exe", 0, &m);
        host.fail_after = -1;
        if (ok)
            REQUIRE(w32_ldr_free(&loader, m));
        REQUIRE(loader.module_count == 0);
    }
    w32_ldr_shutdown(&loader);
    REQUIRE(!host.mappings && host.allocations == baseline);
    host_print("PASS loader-lifecycle\n");
    return 0;
}
/* fx-exitq3 (acc-quake3 beta-img16): Quake III's audio worker (the winmm
 * mixer thread, which owns the mixer and callback state) is terminated by
 * ExitProcess without DLL_THREAD_DETACH (kernel W32_S_EXIT_THREADS) and the
 * kernel releases its TEB. The old process detach then unmapped every image,
 * the EXE included, and wrote ThreadLocalStoragePointer in that freed TEB:
 * the fault went to the CRT's _except_handler3 in the unmapped EXE, which
 * faulted again, recursively, until the process crashed. Windows
 * (LdrShutdownProcess; Wine 10.0 process_detach) only calls the detach
 * notifications and leaves the images to process termination. The test
 * also covers a new thread that gets the released TEB address back. */
static int process_exit(const char *directory) {
    host.services.invoke = quiet_invoke;
    w32_ldr_init(&loader, &host.services, &host.peb);
    w32_ldr_bind(&loader);
    w32_copy_string(loader.exe_directory, sizeof(loader.exe_directory), directory);
    REQUIRE(w32_ldr_thread_attach(&loader, &host.teb));
    /* The EXE has static TLS and TLS callbacks; the DLLs have DllMain. */
    struct w32_module *exe, *dll;
    REQUIRE(load_file(directory, "compiled-tls.exe", W32_LOAD_EXECUTABLE, &exe));
    REQUIRE(exe->tls_index < W32_MAX_TLS);
    REQUIRE(load_file(directory, "consumer-dll.dll", 0, &dll));
    ULONG slot = exe->tls_index;
    void **main_tls = host.teb.ThreadLocalStoragePointer;
    REQUIRE(main_tls && main_tls[slot]);
    /* CreateThread: the worker's TEB is its own page (kernel w32_map_system). */
    struct w32_teb *worker = host.services.alloc(&host, sizeof(*worker));
    REQUIRE(worker);
    trace_count = 0;
    REQUIRE(w32_ldr_thread_attach(&loader, worker));
    REQUIRE(worker->ThreadLocalStoragePointer && worker->ThreadLocalStoragePointer[slot]);
    ULONG thread_attaches = 0;
    for (ULONG i = 0; i < trace_count; i++)
        thread_attaches += callback_trace[i].reason == 2 && callback_trace[i].dll;
    REQUIRE(thread_attaches);
    /* TerminateThread: no DLL_THREAD_DETACH. The kernel releases the TEB and
     * maps a fresh, zero-filled one at the same address for the next thread
     * (CreateThread). It is a new thread, with its own TLS array and
     * DLL_THREAD_ATTACH, not the dead one's record. */
    w32_fill(worker, 0, sizeof(*worker));
    struct w32_teb *mixer = worker;
    trace_count = 0;
    REQUIRE(w32_ldr_thread_attach(&loader, mixer));
    REQUIRE(mixer->ThreadLocalStoragePointer && mixer->ThreadLocalStoragePointer[slot]);
    REQUIRE(((uint8_t *)mixer->ThreadLocalStoragePointer[slot])[0] ==
            ((uint8_t *)main_tls[slot])[0]);
    ULONG again = 0;
    for (ULONG i = 0; i < trace_count; i++)
        again += callback_trace[i].reason == 2 && callback_trace[i].dll;
    REQUIRE(again == thread_attaches);
    /* ExitProcess terminates the mixer thread (W32_S_EXIT_THREADS) and the
     * kernel releases its TEB before the detach runs. */
    host.services.free(&host, mixer, sizeof(*mixer));
    ULONG dlls = 0, mappings = host.mappings, modules = loader.module_count;
    for (struct w32_module *m = loader.modules; m; m = m->next)
        dlls += (m->pe.flags & 0x2000) && m->pe.entry && m->initialization_order;
    REQUIRE(dlls);
    trace_count = 0;
    w32_ldr_process_detach(&loader); /* faulted in the freed TEB before */
    ULONG detaches = 0;
    for (ULONG i = 0; i < trace_count; i++) {
        REQUIRE(callback_trace[i].reason == 0);
        REQUIRE(callback_trace[i].base != (ULONG)(uintptr_t)exe->pe.image || !callback_trace[i].dll);
        detaches += callback_trace[i].dll;
    }
    REQUIRE(detaches == dlls);
    /* The images stay mapped and listed until the process ends: the exit
     * thread's SEH frames in the EXE stay callable, a crash record still
     * names the module, and the exit thread keeps its TLS. */
    REQUIRE(host.mappings == mappings && loader.module_count == modules && loader.main == exe);
    REQUIRE(host.peb.ImageBaseAddress == exe->pe.image);
    REQUIRE(((uint8_t *)exe->pe.image)[0] == 'M' && ((uint8_t *)exe->pe.image)[1] == 'Z');
    REQUIRE(host.teb.ThreadLocalStoragePointer == main_tls && main_tls[slot]);
    /* After the detach (Wine: process_detaching stays TRUE): FreeLibrary
     * unmaps nothing, LoadLibrary attaches nothing, and a nested ExitProcess
     * notifies no module twice. */
    trace_count = 0;
    struct w32_module *provider;
    REQUIRE(w32_ldr_load(&loader, "provider.dll", 0, &provider));
    REQUIRE(w32_ldr_free(&loader, provider) && w32_ldr_free(&loader, dll));
    w32_ldr_process_detach(&loader);
    REQUIRE(!trace_count && host.mappings == mappings && loader.module_count == modules);
    /* A host teardown afterwards writes no dead thread's TEB either. */
    w32_ldr_shutdown(&loader);
    REQUIRE(!host.teb.ThreadLocalStoragePointer);
    host_print("PASS process-exit-detach: worker terminated and TEB released, images kept mapped, "
               "each DLL detached once, no dead TEB written, reused TEB attached afresh\n");
    return 0;
}
static int relocations(const char *directory) {
    const char *names[] = {"reloc-highlow.exe", "reloc-high.exe", "reloc-low.exe",
                           "reloc-highadj.exe"};
    const ULONG expected[] = {0x10414000, 0x3001, 0x4000, 0x3001};
    for (ULONG i = 0; i < 4; i++) {
        char path[W32_PATH_MAX];
        ULONG n = w32_strlen(directory);
        w32_copy(path, directory, n);
        path[n++] = '/';
        w32_copy_string(path + n, sizeof(path) - n, names[i]);
        struct w32_file f;
        struct w32_pe p;
        struct w32_error e = {0};
        REQUIRE(host.services.open(&host, path, &f));
        REQUIRE(w32_pe_parse(&p, f.bytes, f.size, &e));
        void *image = host.services.alloc(&host, p.size);
        REQUIRE(image);
        REQUIRE(w32_pe_copy_image(&p, image) && w32_pe_validate(&p));
        REQUIRE(w32_pe_relocate(&p, 0x10412000));
        REQUIRE((i == 0 ? w32_u32(p.image + 0x1001) : w32_u16(p.image + 0x1001)) == expected[i]);
        if (i == 0 || i == 2) {
            REQUIRE(w32_pe_relocate(&p, 0x400000));
            REQUIRE((i == 0 ? w32_u32(p.image + 0x1001) : w32_u16(p.image + 0x1001)) ==
                    (i == 0 ? 0x402000u : 0x2000u));
        }
        if (i == 3) {
            w32_put16(p.image + 0x1001, 0x2000);
            w32_put16(p.image + 0x270a, 0x8000);
            p.base = p.preferred;
            REQUIRE(w32_pe_relocate(&p, 0x1040f000) && w32_u16(p.image + 0x1001) == 0x3000);
        }
        host.services.free(&host, image, p.size);
        host.services.close(&host, &f);
    }
    host_print("PASS relocations\n");
    return 0;
}
#ifdef W32_HOST_MODEL
static jmp_buf stub_jump;
static ULONG diagnostic_count, termination_code;
static ULONG crash_count;
static void stub_diagnostic(void *o, const char *a, const char *b, const char *c) {
    (void)o;
    (void)b;
    (void)c;
    if (!w32_strcmp(a, "stub"))
        diagnostic_count++;
    else if (!w32_strcmp(a, "crash"))
        crash_count++;
}
static void stub_terminate(void *o, ULONG code) {
    (void)o;
    termination_code = code;
    longjmp(stub_jump, 1);
}
static int stubs_once(void) {
    host.services.diagnostic = stub_diagnostic;
    host.services.terminate = stub_terminate;
    static volatile ULONG once;
    for (ULONG i = 0; i < 2; i++) {
        if (!setjmp(stub_jump))
            w32_stub_hit(&once, "example.dll", "Unimplemented");
        REQUIRE(termination_code == (ULONG)STATUS_NOT_IMPLEMENTED);
    }
    /* One bounded stub record; each unhandled raise also leaves a crash record. */
    REQUIRE(diagnostic_count == 1 && once == 1 && crash_count == 2);
    host_print("PASS stub-first-hit\n");
    return 0;
}
static void *heap_contender(void *h) {
    void *p = RtlAllocateHeap(h, 0, 8);
    if (p)
        RtlFreeHeap(h, 0, p);
    return p;
}
static int heap_exceptions(void) {
    host.services.terminate = stub_terminate;
    if (!host.peb.ProcessHeap) /* fx-q3cpu: as the loader, before any private heap */
        host.peb.ProcessHeap = RtlCreateHeap(HEAP_GROWABLE, 0, 0x100000, 0x10000, 0, 0);
    REQUIRE(host.peb.ProcessHeap);
    void *h = RtlCreateHeap(HEAP_GENERATE_EXCEPTIONS, 0, 4096, 4096, 0, 0);
    REQUIRE(h);
    void *p = RtlAllocateHeap(h, 0, 32);
    REQUIRE(p);
    if (!setjmp(stub_jump)) {
        RtlReAllocateHeap(h, 0, p, 1024 * 1024);
        REQUIRE(0);
    }
    REQUIRE(termination_code == (ULONG)STATUS_NO_MEMORY && RtlSizeHeap(h, 0, p) == 32);
    pthread_t thread;
    void *result = 0;
    REQUIRE(!pthread_create(&thread, 0, heap_contender, h));
    REQUIRE(!pthread_join(thread, &result) && result);
    REQUIRE(RtlFreeHeap(h, 0, p));
    REQUIRE(!RtlDestroyHeap(h));
    host_print("PASS heap-exception-unlocks\n");
    return 0;
}
#endif
static int graphs(const char *directory) {
    host.services.invoke = quiet_invoke;
    w32_ldr_init(&loader, &host.services, &host.peb);
    w32_ldr_bind(&loader);
    w32_copy_string(loader.exe_directory, sizeof(loader.exe_directory), directory);
    struct w32_module *m;
    REQUIRE(load_file(directory, "cycle-a.dll", 0, &m));
    REQUIRE(loader.module_count == 2);
    REQUIRE(m->dependencies[0]->dependencies[0] == m);
    REQUIRE(w32_ldr_free(&loader, m) && !loader.module_count);
    REQUIRE(load_file(directory, "forward-depth-16.dll", 0, &m));
    REQUIRE(w32_ldr_proc(&loader, m, "FixtureValue", 0, 0));
    REQUIRE(loader.module_count == 17);
    REQUIRE(w32_ldr_free(&loader, m) && !loader.module_count);
    REQUIRE(load_file(directory, "forward-depth-17.dll", 0, &m));
    REQUIRE(!w32_ldr_proc(&loader, m, "FixtureValue", 0, 0));
    REQUIRE(loader.error.code == 127 && !w32_strcmp(loader.error.reason, "forwarder-depth"));
    REQUIRE(loader.module_count == 1);
    REQUIRE(w32_ldr_free(&loader, m));
    REQUIRE(load_file(directory, "fixture.dll", 0, &m));
    REQUIRE(!w32_ldr_proc(&loader, m, "FixtureValue", 0, 0));
    REQUIRE(loader.error.code == 127);
    REQUIRE(w32_ldr_free(&loader, m));
    w32_ldr_shutdown(&loader);
    REQUIRE(!host.allocations && !host.mappings);
    host_print("PASS cyclic-imports-forwarders\n");
    return 0;
}
/* fx-hlplay-gl: the loader's ddraw.dll records under the shim. */
static char ddraw_record[64];
static void capture_ddraw_record(void *o, const char *event, const char *module, const char *detail) {
    (void)o;
    /* The first one: locate()'s choice precedes the missing-file error. */
    if (!ddraw_record[0] && !w32_strcmp(event, "load") && !w32_stricmp(module, "ddraw.dll"))
        w32_copy_string(ddraw_record, sizeof(ddraw_record), detail);
}
/* fx-hlplay-gl round 2: every load record of the importer and of wineddraw.dll. */
static char delay_records[512];
static void capture_delay_records(void *o, const char *event, const char *module, const char *detail) {
    (void)o;
    if (w32_strcmp(event, "load") || (w32_stricmp(module, "hw.dll") && w32_stricmp(module, "wineddraw.dll")))
        return;
    ULONG n = w32_strlen(delay_records);
    if (n + w32_strlen(module) + w32_strlen(detail) + 3 < sizeof(delay_records)) {
        w32_copy_string(delay_records + n, sizeof(delay_records) - n, module);
        n = w32_strlen(delay_records);
        delay_records[n++] = '/';
        w32_copy_string(delay_records + n, sizeof(delay_records) - n, detail);
        n = w32_strlen(delay_records);
        delay_records[n++] = ';';
        delay_records[n] = 0;
    }
}
static int delay_contains(const char *text) {
    for (const char *p = delay_records; *p; p++) {
        ULONG i = 0;
        while (text[i] && p[i] == text[i]) i++;
        if (!text[i]) return 1;
    }
    return 0;
}
/* fx-hlplay-gl round 2: the ddraw-wined3d importer's DirectDraw binding is a
 * delay load. Loading the importer (hw.dll; DIRECTORY/exe/hw.dll imports
 * ddraw.dll!DirectDrawCreate) maps no Wine module; its IAT holds ntdll's
 * thunk; the thunk's first resolution loads wineddraw.dll (an exports image
 * whose one export is named DirectDrawCreate) once and returns the export;
 * without the hook (or for an import with no thunk) the binding is eager. */
static int delayed_ddraw(const char *directory, const char *absent, const char *hash) {
    char wine[W32_PATH_MAX];
    ULONG n = w32_strlen(directory);
    w32_copy(wine, directory, n);
    w32_copy_string(wine + n, sizeof(wine) - n, "/wine-ddraw.dll");
    struct w32_builtin set[2] = {{"ddraw.dll", absent, hash, 0x70020000, 0x4000, {4, 10, 0, 1}},
                                 {"wineddraw.dll", wine, hash, 0x70040000, 0x4000, {9, 0, 0, 2}}};
    loader.builtins = set;
    loader.builtin_count = 2;
    REQUIRE(w32_builtin_validate(set, 2, &loader.error));
    REQUIRE(loader.delay_import == w32_delay_import);
    const struct w32_services *saved = w32_get_services();
    struct w32_services capture = *saved;
    capture.diagnostic = capture_delay_records;
    w32_set_services(&capture);
    REQUIRE(w32_shim_list("ddraw-wined3d@1(hw.dll)", &w32_shims));
    delay_records[0] = 0;
    struct w32_module *m, *again;
    REQUIRE(w32_ldr_load(&loader, "hw.dll", 0, &m));

    /* (The module DDRAW.DLL of the alias case above is a resident builtin.) */
    REQUIRE(!w32_ldr_module(&loader, "wineddraw.dll"));
    REQUIRE(m->dependency_count == 0);
    unsigned index = w32_delay_index("wineddraw.dll", "DirectDrawCreate");
    void *thunk = w32_delay_import(&loader, "WINEDDRAW.DLL", "DirectDrawCreate");
    REQUIRE(thunk && index < 16 && w32_u32(m->pe.image + 0x2120) == (ULONG)(uintptr_t)thunk);
    REQUIRE(!w32_delay_import(&loader, "wineddraw.dll", "FixtureValue"));
    REQUIRE(!w32_delay_import(&loader, "ddraw.dll", "DirectDrawCreate"));
    REQUIRE(delay_contains("hw.dll/ddraw.dll:wineddraw.dll-delayed;"));
    REQUIRE(!delay_contains("hw.dll/ddraw.dll:wineddraw.dll;"));
    /* The first call: one load of wineddraw.dll, the export's address. */
    void *target = w32_delay_target(&loader, index);
    struct w32_module *wine_module = w32_ldr_module(&loader, "wineddraw.dll");
    REQUIRE(target && wine_module && wine_module->pe.base == 0x70040000 &&
            target == wine_module->pe.image + 0x1000 && wine_module->references == 1);
    REQUIRE(delay_contains("wineddraw.dll/delay-load:DirectDrawCreate;"));
    REQUIRE(w32_delay_target(&loader, index) == target && wine_module->references == 1);
    REQUIRE(!w32_delay_target(&loader, 99));
    /* A second importer session reuses the thunk; the loaded module stays. */
    REQUIRE(w32_ldr_free(&loader, m));
    REQUIRE(w32_ldr_module(&loader, "wineddraw.dll") == wine_module);
    /* Without the hook the importer binds wineddraw.dll at load time. */
    loader.delay_import = 0;
    delay_records[0] = 0;
    REQUIRE(w32_ldr_load(&loader, "hw.dll", 0, &again));
    REQUIRE(again->dependency_count == 1 && again->dependencies[0] == wine_module);
    REQUIRE(w32_u32(again->pe.image + 0x2120) == (ULONG)(uintptr_t)target);
    REQUIRE(delay_contains("hw.dll/ddraw.dll:wineddraw.dll;"));
    REQUIRE(w32_ldr_free(&loader, again));
    loader.delay_import = w32_delay_import;
    w32_fill(&w32_shims, 0, sizeof(w32_shims));
    w32_set_services(saved);
    host_print("PASS fx-hlplay-gl ddraw-wined3d(hw.dll) delay load: no Wine module until the first DirectDraw call, "
               "one load, cached target, eager without the hook\n");
    return 0;
}
/* fx-d3dsav: the automatic Direct3D selection. DIRECTORY/exe/d3dapp.dll is
 * the hw.dll importer image with IID_IDirect3D7 in its header page (a
 * Direct3D client); DIRECTORY/exe/app2d.dll is the same importer without it.
 * Without a ddraw-wined3d entry only the client's ddraw.dll import binds to
 * wineddraw.dll (delayed); the other importer, an explicit entry (importer
 * list, the ddraw.dll opt-out) or a store without wineddraw.dll keep the
 * authored DirectDraw: the failing load names the module ddraw.dll (its file
 * is absent, or the resident alias of the earlier case lacks the export). */
static char auto_records[512];
static void capture_auto_records(void *o, const char *event, const char *module, const char *detail) {
    (void)o;
    if (w32_strcmp(event, "load"))
        return;
    ULONG n = w32_strlen(auto_records);
    if (n + w32_strlen(module) + w32_strlen(detail) + 3 < sizeof(auto_records)) {
        w32_copy_string(auto_records + n, sizeof(auto_records) - n, module);
        n = w32_strlen(auto_records);
        auto_records[n++] = '/';
        w32_copy_string(auto_records + n, sizeof(auto_records) - n, detail);
        n = w32_strlen(auto_records);
        auto_records[n++] = ';';
        auto_records[n] = 0;
    }
}
static int auto_contains(const char *text) {
    for (const char *p = auto_records; *p; p++) {
        ULONG i = 0;
        while (text[i] && p[i] == text[i]) i++;
        if (!text[i]) return 1;
    }
    return 0;
}
static int d3d_client_scan(void) {
    static const uint8_t iids[6][16] = {
        {0x80,0x00,0xba,0x3b,0x21,0x24,0xcf,0x11,0xa3,0x1a,0x00,0xaa,0x00,0xb9,0x33,0x56},
        {0xc1,0x1e,0xae,0x6a,0x2a,0x66,0xd0,0x11,0x88,0x9d,0x00,0xaa,0x00,0xbb,0xb7,0x6a},
        {0x40,0x32,0x22,0xbb,0x2b,0xe7,0xd0,0x11,0xa9,0xb4,0x00,0xaa,0x00,0xc0,0x99,0x3e},
        {0x77,0x9e,0x04,0xf5,0x61,0x48,0xd2,0x11,0xa4,0x07,0x00,0xa0,0xc9,0x06,0x29,0xa8},
        /* IID_IDirect3D8 and IID_IDirectDraw7: not Direct3D-through-DirectDraw clients */
        {0xda,0xe8,0xd9,0x1d,0x77,0x1c,0x40,0x4d,0xb0,0xcf,0x98,0xfe,0xfd,0xff,0x95,0x12},
        {0xc0,0x5e,0xe6,0x15,0x9c,0x3b,0xd2,0x11,0xb9,0x2f,0x00,0x60,0x97,0x97,0xea,0x5b}};
    static uint8_t image[256];
    for (ULONG k = 0; k < 6; k++) {
        w32_fill(image, 0, sizeof(image));
        w32_copy(image + 64, iids[k], 16);
        REQUIRE(w32_ldr_d3d_client(image, sizeof(image)) == (k < 4));
        w32_fill(image, 0, sizeof(image));
        w32_copy(image + sizeof(image) - 16, iids[k], 16);
        REQUIRE(w32_ldr_d3d_client(image, sizeof(image)) == (k < 4));
        REQUIRE(!w32_ldr_d3d_client(image, sizeof(image) - 4)); /* truncated by the image size */
        w32_fill(image, 0, sizeof(image));
        w32_copy(image + 66, iids[k], 16); /* not DWORD-aligned: not a GUID constant */
        REQUIRE(!w32_ldr_d3d_client(image, sizeof(image)));
    }
    REQUIRE(!w32_ldr_d3d_client(0, 64) && !w32_ldr_d3d_client(image, 15));
    return 0;
}
static int auto_ddraw(const char *directory, const char *absent, const char *hash) {
    char wine[W32_PATH_MAX];
    ULONG n = w32_strlen(directory);
    w32_copy(wine, directory, n);
    w32_copy_string(wine + n, sizeof(wine) - n, "/wine-ddraw.dll");
    struct w32_builtin set[2] = {{"ddraw.dll", absent, hash, 0x70020000, 0x4000, {4, 10, 0, 1}},
                                 {"wineddraw.dll", wine, hash, 0x70040000, 0x4000, {9, 0, 0, 2}}};
    loader.builtins = set;
    loader.builtin_count = 2;
    REQUIRE(w32_builtin_validate(set, 2, &loader.error));
    REQUIRE(!d3d_client_scan());
    const struct w32_services *saved = w32_get_services();
    struct w32_services capture = *saved;
    capture.diagnostic = capture_auto_records;
    w32_set_services(&capture);
    w32_fill(&w32_shims, 0, sizeof(w32_shims));
    struct w32_module *m;
    /* The client: delayed binding to wineddraw.dll, no Wine module mapped yet. */
    auto_records[0] = 0;
    REQUIRE(w32_ldr_load(&loader, "d3dapp.dll", 0, &m));
    void *thunk = w32_delay_import(&loader, "wineddraw.dll", "DirectDrawCreate");
    REQUIRE(thunk && w32_u32(m->pe.image + 0x2120) == (ULONG)(uintptr_t)thunk);
    REQUIRE(m->dependency_count == 0);
    REQUIRE(auto_contains("d3dapp.dll/ddraw.dll:direct3d-client;"));
    REQUIRE(auto_contains("d3dapp.dll/ddraw.dll:wineddraw.dll-delayed;"));
    REQUIRE(w32_ldr_free(&loader, m));
    /* A DirectDraw-only importer keeps the authored DirectDraw (absent file). */
    auto_records[0] = 0;
    REQUIRE(!w32_ldr_load(&loader, "app2d.dll", 0, &m) && !w32_stricmp(loader.error.module, "ddraw.dll"));
    REQUIRE(!auto_contains("direct3d-client") && !auto_contains("wineddraw"));
    w32_fill(&loader.error, 0, sizeof(loader.error));
    /* Explicit entries decide: the opt-out and an importer list without the client. */
    const char *explicit_entries[] = {"ddraw-wined3d@1(ddraw.dll)", "ddraw-wined3d@1(hw.dll)"};
    for (ULONG i = 0; i < 2; i++) {
        REQUIRE(w32_shim_list(explicit_entries[i], &w32_shims));
        auto_records[0] = 0;
        REQUIRE(!w32_ldr_load(&loader, "d3dapp.dll", 0, &m) && !w32_stricmp(loader.error.module, "ddraw.dll"));
        REQUIRE(!auto_contains("direct3d-client") && !auto_contains("wineddraw"));
        w32_fill(&loader.error, 0, sizeof(loader.error));
    }
    /* An importer list naming the client binds it without the automatic record. */
    REQUIRE(w32_shim_list("ddraw-wined3d@1(d3dapp.dll)", &w32_shims));
    auto_records[0] = 0;
    REQUIRE(w32_ldr_load(&loader, "d3dapp.dll", 0, &m));
    REQUIRE(!auto_contains("direct3d-client") && auto_contains("d3dapp.dll/ddraw.dll:wineddraw.dll-delayed;"));
    REQUIRE(w32_ldr_free(&loader, m));
    /* Without wineddraw.dll in the store the client keeps the authored one. */
    w32_fill(&w32_shims, 0, sizeof(w32_shims));
    loader.builtin_count = 1;
    auto_records[0] = 0;
    REQUIRE(!w32_ldr_load(&loader, "d3dapp.dll", 0, &m) && !w32_stricmp(loader.error.module, "ddraw.dll"));
    REQUIRE(!auto_contains("direct3d-client"));
    w32_fill(&loader.error, 0, sizeof(loader.error));
    loader.builtin_count = 2;
    w32_set_services(saved);
    host_print("PASS fx-d3dsav automatic Direct3D client: IID scan, client import delayed to wineddraw.dll, "
               "DirectDraw-only importer, explicit entries and missing builtin keep the authored DirectDraw\n");
    return 0;
}
/* fx-d3dsav round 2 (lead decision 3): the process start classifies the
 * executable and its static DLL closure. DIRECTORY/exe holds d3dexe.exe and
 * ddexe.exe (ddraw.dll!DirectDrawCreate first, then d3dlib.dll / plain.dll
 * !FixtureValue: the client DLL is mapped after the ddraw.dll descriptor),
 * d3d8exe.exe (ddraw.dll, then d3d8.dll!Direct3DCreate8 from a local file),
 * d3dlib.dll (IID_IDirect3D7 in its header padding), plain.dll and d3d8.dll.
 * The store has Wine's DirectDraw (wine-ddraw.dll) and no authored file. */
static int d3d_process_case(const char *directory, const char *exe, const char *entries, NTSTATUS want,
                            struct w32_module **out) {
    host.services.invoke = quiet_invoke;
    w32_ldr_init(&loader, &host.services, &host.peb);
    w32_ldr_bind(&loader);
    static char wine[W32_PATH_MAX], absent[W32_PATH_MAX];
    static const char hash[] = "0000000000000000000000000000000000000000000000000000000000000000";
    ULONG n = w32_strlen(directory);
    w32_copy(wine, directory, n);
    w32_copy_string(wine + n, sizeof(wine) - n, "/wine-ddraw.dll");
    w32_copy(absent, directory, n);
    w32_copy_string(absent + n, sizeof(absent) - n, "/absent-ddraw.dll");
    static struct w32_builtin set[2];
    set[0] = (struct w32_builtin){"ddraw.dll", absent, hash, 0x70020000, 0x4000, {4, 10, 0, 1}};
    set[1] = (struct w32_builtin){"wineddraw.dll", wine, hash, 0x70040000, 0x4000, {9, 0, 0, 2}};
    loader.builtins = set;
    loader.builtin_count = 2;
    w32_fill(&w32_shims, 0, sizeof(w32_shims));
    if (entries)
        REQUIRE(w32_shim_list(entries, &w32_shims));
    char path[W32_PATH_MAX];
    w32_copy(path, directory, n);
    w32_copy_string(path + n, sizeof(path) - n, "/exe/");
    w32_copy_string(path + n + 5, sizeof(path) - n - 5, exe);
    auto_records[0] = 0;
    *out = 0;
    REQUIRE(w32_ldr_start_process(&loader, path, out) == want);
    return 0;
}
static void d3d_process_end(void) {
    w32_ldr_shutdown(&loader);
    w32_fill(&w32_shims, 0, sizeof(w32_shims));
    if (host.peb.ProcessHeap)
        RtlDestroyHeap(host.peb.ProcessHeap);
    host.peb.ProcessHeap = 0;
}
static int d3d_process(const char *directory) {
    const struct w32_services *saved = w32_get_services();
    struct w32_services capture = host.services;
    capture.diagnostic = capture_auto_records;
    host.services = capture;
    struct w32_module *m;
    /* The client DLL comes after the ddraw.dll descriptor: still Wine's. */
    REQUIRE(!d3d_process_case(directory, "d3dexe.exe", 0, STATUS_SUCCESS, &m) && m);
    REQUIRE(loader.d3d_process && !loader.ddraw_deferred && !loader.ddraw_deferred_count);
    REQUIRE(auto_contains("d3dlib.dll/direct3d-process:iid;") && auto_contains("d3dexe.exe/ddraw.dll:direct3d-process;"));
    void *thunk = w32_delay_import(&loader, "wineddraw.dll", "DirectDrawCreate");
    REQUIRE(thunk && w32_u32(m->pe.image + 0x2120) == (ULONG)(uintptr_t)thunk);
    REQUIRE(!w32_strcmp(w32_ldr_dynamic_name(&loader, "ddraw.dll"), "wineddraw.dll"));
    REQUIRE(!w32_strcmp(w32_ldr_dynamic_name(&loader, "DDRAW.DLL"), "wineddraw.dll"));
    REQUIRE(!w32_strcmp(w32_ldr_dynamic_name(&loader, "C:\\WINDOWS\\SYSTEM\\ddraw.dll"), "wineddraw.dll"));
    REQUIRE(!w32_strcmp(w32_ldr_dynamic_name(&loader, "user32.dll"), "user32.dll"));
    /* LoadLibrary/GetModuleHandle("ddraw.dll") name Wine's module. */
    WCHAR wide[] = {'d', 'd', 'r', 'a', 'w', '.', 'd', 'l', 'l', 0}, upper[] = {'D', 'D', 'R', 'A', 'W', '.', 'D', 'L', 'L', 0};
    UNICODE_STRING name, other;
    RtlInitUnicodeString(&name, wide);
    RtlInitUnicodeString(&other, upper);
    void *base = 0, *handle = 0;
    REQUIRE(LdrGetDllHandle(0, 0, &name, &handle) == STATUS_DLL_NOT_FOUND && !handle); /* delay-loaded, not yet */
    REQUIRE(!LdrLoadDll(0, 0, &name, &base) && base);
    REQUIRE(w32_ldr_module(&loader, "wineddraw.dll")->pe.image == base && !w32_ldr_module(&loader, "ddraw.dll"));
    REQUIRE(!LdrGetDllHandle(0, 0, &other, &handle) && handle == base);
    REQUIRE(auto_contains("ddraw.dll/direct3d-process:wineddraw.dll;"));
    /* Wine's GL-refused fallback asks for the authored module by name. */
    REQUIRE(!w32_ldr_authored_ddraw() && !w32_stricmp(loader.error.module, "ddraw.dll") && !loader.authored_ddraw);
    d3d_process_end();
    /* fx-d3dsav round 3: the IAT in a read-only section (lld-link/MSVC .rdata): the deferred slot is
     * written after load_one gave the image its final protection, through the loader's services. */
    REQUIRE(!d3d_process_case(directory, "d3dro.exe", 0, STATUS_SUCCESS, &m) && m);
    REQUIRE(loader.d3d_process && auto_contains("d3dro.exe/ddraw.dll:direct3d-process;"));
    thunk = w32_delay_import(&loader, "wineddraw.dll", "DirectDrawCreate");
    REQUIRE(thunk && w32_u32(m->pe.image + 0x2120) == (ULONG)(uintptr_t)thunk);
    d3d_process_end();
    /* A DirectDraw-only closure binds the authored DirectDraw (absent file). */
    REQUIRE(!d3d_process_case(directory, "ddexe.exe", 0, STATUS_DLL_NOT_FOUND, &m) && !m);
    REQUIRE(!loader.d3d_process && !w32_stricmp(loader.error.module, "ddraw.dll") && !auto_contains("direct3d-process"));
    REQUIRE(!w32_strcmp(w32_ldr_dynamic_name(&loader, "ddraw.dll"), "ddraw.dll"));
    d3d_process_end();
    /* An import of d3d8.dll!Direct3DCreate8 classifies the process too. */
    REQUIRE(!d3d_process_case(directory, "d3d8exe.exe", 0, STATUS_SUCCESS, &m) && m);
    REQUIRE(loader.d3d_process && auto_contains("d3d8exe.exe/direct3d-process:d3d8;") &&
            auto_contains("d3d8exe.exe/ddraw.dll:direct3d-process;"));
    d3d_process_end();
    /* An explicit entry decides: the opt-out binds the authored DirectDraw at
     * once (no deferral), so the start fails on its absent file before the
     * client DLL is even mapped; LoadLibrary keeps ddraw.dll. */
    REQUIRE(!d3d_process_case(directory, "d3dexe.exe", "ddraw-wined3d@1(ddraw.dll)", STATUS_DLL_NOT_FOUND, &m));
    REQUIRE(!w32_stricmp(loader.error.module, "ddraw.dll") && !auto_contains("ddraw.dll:direct3d-process"));
    loader.d3d_process = 1; /* even if the closure had been classified */
    REQUIRE(!w32_strcmp(w32_ldr_dynamic_name(&loader, "ddraw.dll"), "ddraw.dll"));
    d3d_process_end();
    host.services = *saved;
    w32_set_services(saved);
    host_print("PASS fx-d3dsav Direct3D process: closure classified at start (IID in a later DLL, "
               "Direct3DCreate8 import), deferred ddraw.dll binding (also into a read-only IAT), "
               "LoadLibrary/GetModuleHandle, authored load, "
               "DirectDraw-only and opt-out keep the authored DirectDraw\n");
    return 0;
}
static int search_order(const char *directory, const char *expected) {
    host.services.invoke = quiet_invoke;
    w32_ldr_init(&loader, &host.services, &host.peb);
    w32_ldr_bind(&loader);
    char dirs[5][W32_PATH_MAX];
    const char *suffix[] = {"exe", "current", "system", "windows", "path"};
    for (ULONG i = 0; i < 5; i++) {
        ULONG n = w32_strlen(directory);
        w32_copy(dirs[i], directory, n);
        dirs[i][n++] = '/';
        w32_copy_string(dirs[i] + n, W32_PATH_MAX - n, suffix[i]);
    }
    w32_copy_string(loader.exe_directory, sizeof(loader.exe_directory), dirs[0]);
    w32_copy_string(loader.current_directory, sizeof(loader.current_directory), dirs[1]);
    w32_copy_string(loader.system_directory, sizeof(loader.system_directory), dirs[2]);
    w32_copy_string(loader.windows_directory, sizeof(loader.windows_directory), dirs[3]);
    loader.path = dirs[4];
    struct w32_module *m;
    REQUIRE(w32_ldr_load(&loader, "ordinary.dll", 0, &m));
    char want[W32_PATH_MAX];
    ULONG n = w32_strlen(directory);
    w32_copy(want, directory, n);
    want[n++] = '/';
    w32_copy_string(want + n, sizeof(want) - n, expected);
    REQUIRE(!w32_strcmp(m->path, want));
    struct w32_module *same;
    REQUIRE(w32_ldr_load(&loader, "unavailable/ORDINARY.DLL", 0, &same) && same == m &&
            m->references == 2);
    REQUIRE(w32_ldr_free(&loader, same));
    REQUIRE(w32_ldr_free(&loader, m));
    static const char hash[] = "0000000000000000000000000000000000000000000000000000000000000000";
    n = w32_strlen(directory);
    w32_copy(want, directory, n);
    want[n++] = '/';
    w32_copy_string(want + n, sizeof(want) - n, "known.dll");
    struct w32_builtin builtin = {"known.dll", want, hash, 0x70010000, 0x4000, {4, 10, 0, 0}};
    loader.builtins = &builtin;
    loader.builtin_count = 1;
    REQUIRE(w32_builtin_validate(&builtin, 1, &loader.error));
    REQUIRE(w32_ldr_load(&loader, "absent/path/KNOWN.dll", 0, &m));
    REQUIRE(m->builtin && m->pe.base == 0x70010000);
    REQUIRE(w32_ldr_free(&loader, m));
    REQUIRE(loader.module_count == 1);
    struct w32_builtin bad[2] = {builtin, builtin};
    REQUIRE(!w32_builtin_validate(bad, 2, &loader.error));
    /* fx-d3dinteg: the ddraw-wined3d shim selects the builtin file
     * wineddraw.dll for module ddraw.dll. The authored record names a file
     * that does not exist, so a load succeeds only through the alias; the
     * Wine record names wine-known.dll (based 0x70030000 by the driver). */
    char absent[W32_PATH_MAX], wine[W32_PATH_MAX];
    n = w32_strlen(directory);
    w32_copy(wine, directory, n);
    w32_copy_string(wine + n, sizeof(wine) - n, "/wine-known.dll");
    n = w32_strlen(directory);
    w32_copy(absent, directory, n);
    w32_copy_string(absent + n, sizeof(absent) - n, "/no-authored-ddraw.dll");
    struct w32_builtin pair[2] = {{"ddraw.dll", absent, hash, 0x70020000, 0x4000, {4, 10, 0, 1}},
                                  {"wineddraw.dll", wine, hash, 0x70030000, 0x4000, {9, 0, 0, 2}}};
    loader.builtins = pair;
    loader.builtin_count = 2;
    REQUIRE(w32_builtin_validate(pair, 2, &loader.error));
    uint16_t version[4] = {0};
    w32_shims.mask = 0;
    REQUIRE(!w32_strcmp(w32_ldr_store_name(&loader, "ddraw.dll"), "ddraw.dll"));
    REQUIRE(w32_builtin_version("C:\\WINDOWS\\SYSTEM\\DDRAW.DLL", version) && version[0] == 4);
    REQUIRE(!w32_ldr_load(&loader, "ddraw.dll", 0, &m) && loader.error.code == 126);
    w32_fill(&loader.error, 0, sizeof(loader.error));
    {
        /* fx-hlplay-gl: with an importer list the module ddraw.dll is the
         * authored one by design (upd12a read "wined3d-unavailable" for
         * hl.exe's own import); without the Wine builtin the whole-process
         * form is really unavailable. The authored record's file is absent,
         * so both loads fail after locate() has recorded its choice. */
        const struct w32_services *saved = w32_get_services();
        struct w32_services capture = *saved;
        capture.diagnostic = capture_ddraw_record;
        w32_set_services(&capture);
        REQUIRE(w32_shim_list("ddraw-wined3d@1(hw.dll)", &w32_shims));
        ddraw_record[0] = 0;
        REQUIRE(!w32_ldr_load(&loader, "ddraw.dll", 0, &m));
        REQUIRE(!w32_strcmp(ddraw_record, "authored-ddraw-scoped"));
        w32_fill(&loader.error, 0, sizeof(loader.error));
        REQUIRE(w32_shim_list("ddraw-wined3d@1", &w32_shims));
        loader.builtin_count = 1;
        ddraw_record[0] = 0;
        REQUIRE(!w32_ldr_load(&loader, "ddraw.dll", 0, &m));
        REQUIRE(!w32_strcmp(ddraw_record, "wined3d-unavailable"));
        w32_fill(&loader.error, 0, sizeof(loader.error));
        loader.builtin_count = 2;
        w32_fill(&w32_shims, 0, sizeof(w32_shims));
        w32_set_services(saved);
    }
    w32_shims.mask = W32_SHIM_BIT(W32_SH_DDRAW_WINED3D);
    REQUIRE(!w32_strcmp(w32_ldr_store_name(&loader, "DDRAW.DLL"), "wineddraw.dll"));
    REQUIRE(!w32_strcmp(w32_ldr_store_name(&loader, "d3d8.dll"), "d3d8.dll"));
    REQUIRE(w32_builtin_version("ddraw.dll", version) && version[0] == 9 && version[3] == 2);
    REQUIRE(w32_ldr_load(&loader, "C:\\WINDOWS\\SYSTEM\\DDRAW.DLL", 0, &m));
    REQUIRE(m->builtin && !w32_stricmp(m->name, "ddraw.dll") && m->pe.base == 0x70030000);
    REQUIRE(w32_ldr_module(&loader, "DDRAW.DLL") == m && !w32_ldr_module(&loader, "wineddraw.dll"));
    REQUIRE(w32_ldr_free(&loader, m));
    /* Importer-scoped form: only hw.dll's static ddraw.dll imports bind to the
     * separate module wineddraw.dll; the executable keeps the authored one. */
    REQUIRE(w32_shim_list("ddraw-wined3d@1(hw.dll)", &w32_shims));
    REQUIRE(!w32_strcmp(w32_ldr_store_name(&loader, "ddraw.dll"), "ddraw.dll"));
    REQUIRE(!w32_strcmp(w32_ldr_import_name(&loader, "HW.DLL", "DDRAW.dll"), "wineddraw.dll"));
    REQUIRE(!w32_strcmp(w32_ldr_import_name(&loader, "hl.exe", "ddraw.dll"), "ddraw.dll"));
    REQUIRE(!w32_strcmp(w32_ldr_import_name(&loader, "hw.dll", "opengl32.dll"), "opengl32.dll"));
    REQUIRE(w32_builtin_version("ddraw.dll", version) && version[0] == 4);
    loader.builtin_count = 1; /* no wineddraw.dll in the store: the authored DirectDraw stays */
    REQUIRE(!w32_strcmp(w32_ldr_import_name(&loader, "hw.dll", "ddraw.dll"), "ddraw.dll"));
    w32_fill(&w32_shims, 0, sizeof(w32_shims));
    w32_shims.mask = W32_SHIM_BIT(W32_SH_DDRAW_WINED3D);
    REQUIRE(!w32_strcmp(w32_ldr_store_name(&loader, "ddraw.dll"), "ddraw.dll"));
    w32_shims.mask = 0;
    REQUIRE(!delayed_ddraw(directory, absent, hash));
    REQUIRE(!auto_ddraw(directory, absent, hash));
    w32_ldr_shutdown(&loader);
    REQUIRE(!host.allocations && !host.mappings);
    host_print("PASS search-order-builtin\n");
    host_print("PASS fx-d3dinteg ddraw-wined3d alias: wineddraw.dll as module ddraw.dll only under the shim\n");
    host_print("PASS fx-d3dinteg ddraw-wined3d(hw.dll): only the named importer binds wineddraw.dll\n");
    return 0;
}
/* fx-inst-engines: a builtin first mapped by a load that then fails stays registered. The production services
 * never release a builtin view (services/ciuki.c unmap); with the rollback forgetting the module, the next load of
 * that builtin found its own view in the way (relocation-base-collision). */
static void (*plain_unmap)(void *, void *, ULONG);
static void production_unmap(void *opaque, void *p, ULONG n) {
    if ((uintptr_t)p >= 0x70000000u && (uintptr_t)p < 0x7ffe0000u)
        return;
    plain_unmap(opaque, p, n);
}
static int builtin_rollback(const char *directory) {
    host.services.invoke = quiet_invoke;
    plain_unmap = host.services.unmap;
    host.services.unmap = production_unmap;
    w32_ldr_init(&loader, &host.services, &host.peb);
    w32_ldr_bind(&loader);
    char known[W32_PATH_MAX], consumer[W32_PATH_MAX];
    ULONG n = w32_strlen(directory);
    w32_copy(known, directory, n);
    known[n] = '/';
    w32_copy(consumer, known, n + 1);
    w32_copy_string(known + n + 1, sizeof(known) - n - 1, "known.dll");
    w32_copy_string(consumer + n + 1, sizeof(consumer) - n - 1, "consumer.exe");
    static const char hash[] = "0000000000000000000000000000000000000000000000000000000000000000";
    struct w32_builtin builtin = {"known.dll", known, hash, 0x70010000, 0x4000, {4, 10, 0, 0}};
    loader.builtins = &builtin;
    loader.builtin_count = 1;
    struct w32_module *m;
    REQUIRE(!w32_ldr_load(&loader, consumer, 0, &m));
    REQUIRE(!w32_strcmp(loader.error.reason, "missing-export"));
    if (!w32_ldr_load(&loader, "known.dll", 0, &m)) {
        host_print("FAIL reload ");
        host_print(loader.error.reason ? loader.error.reason : "-");
        host_print("\n");
        return 1;
    }
    REQUIRE(m->builtin && m->pe.base == 0x70010000);
    REQUIRE(w32_ldr_free(&loader, m));
    w32_ldr_shutdown(&loader);
    host.services.unmap = plain_unmap;
    plain_unmap(&host, (void *)(uintptr_t)0x70010000u, 0x4000);   /* the view production keeps */
    REQUIRE(!host.allocations && !host.mappings);
    host_print("PASS builtin-rollback-retained\n");
    return 0;
}
static int altered_search(const char *directory) {
    host.services.invoke=quiet_invoke;
    w32_ldr_init(&loader,&host.services,&host.peb);w32_ldr_bind(&loader);
    char image[W32_PATH_MAX],expected[W32_PATH_MAX];
    ULONG n=w32_strlen(directory);
    REQUIRE(n+32<W32_PATH_MAX);
    w32_copy(image,directory,n);w32_copy_string(image+n,sizeof(image)-n,"/other/consumer.exe");
    w32_copy(loader.exe_directory,directory,n);
    w32_copy_string(loader.exe_directory+n,sizeof(loader.exe_directory)-n,"/exe");
    for(unsigned alternate=0;alternate<2;alternate++){
        struct w32_module *m;
        REQUIRE(w32_ldr_load(&loader,image,alternate?W32_LOAD_ALTERED_SEARCH:0,&m));
        struct w32_module *provider=w32_ldr_module(&loader,"provider.dll");
        w32_copy(expected,directory,n);
        w32_copy_string(expected+n,sizeof(expected)-n,alternate?"/other/provider.dll":"/exe\\provider.dll");
        REQUIRE(provider && !w32_strcmp(provider->path,expected));
        REQUIRE(!loader.altered_directory && w32_strlen(loader.exe_directory)==n+4);
        REQUIRE(w32_ldr_free(&loader,m) && !loader.module_count);
    }
    struct w32_module *m;
    REQUIRE(!w32_ldr_load(&loader,"absent/fail.dll",W32_LOAD_ALTERED_SEARCH,&m));
    REQUIRE(!loader.altered_directory);
    REQUIRE(w32_ldr_load(&loader,"provider.dll",W32_LOAD_ALTERED_SEARCH,&m));
    w32_copy(expected,directory,n);w32_copy_string(expected+n,sizeof(expected)-n,"/exe\\provider.dll");
    REQUIRE(!w32_strcmp(m->path,expected));
    REQUIRE(w32_ldr_free(&loader,m));w32_ldr_shutdown(&loader);
    REQUIRE(!host.allocations && !host.mappings);
    host_print("PASS alternate import folder, normal/basename order, failure restoration and cleanup\n");return 0;
}
/* fx-wormsauto: a program DLL based in the builtin system-DLL region
 * (0x70000000 and up). With relocations it is relocated below that region
 * (the Worms Armageddon CD's Windows NT IMAGEHLP.DLL, base 0x76ac0000);
 * without relocations it stays refused. */
static int reserved_base(const char *directory) {
    host.services.invoke = quiet_invoke;
    w32_ldr_init(&loader, &host.services, &host.peb);
    w32_ldr_bind(&loader);
    char path[W32_PATH_MAX];
    ULONG n = w32_strlen(directory);
    REQUIRE(n + 32 < W32_PATH_MAX);
    w32_copy(loader.exe_directory, directory, n + 1);
    struct w32_module *m;
    w32_copy(path, directory, n);
    w32_copy_string(path + n, sizeof(path) - n, "/highbase.dll");
    REQUIRE(w32_ldr_load(&loader, path, 0, &m));
    REQUIRE(m->pe.preferred == 0x76ac0000 && (uintptr_t)m->pe.image < 0x70000000u);
    REQUIRE(w32_ldr_free(&loader, m));
    w32_copy_string(path + n, sizeof(path) - n, "/highfixed.dll");
    REQUIRE(!w32_ldr_load(&loader, path, 0, &m));
    REQUIRE(loader.error.code == 193 && !w32_strcmp(loader.error.reason, "image-address-range"));
    w32_ldr_shutdown(&loader);
    REQUIRE(!host.allocations && !host.mappings);
    host_print("PASS reserved-base: relocatable program DLL relocated below the system region, fixed one refused\n");
    return 0;
}
static int invalid_relocation(const char *image) {
    w32_ldr_init(&loader, &host.services, &host.peb);
    void *occupied = host.services.map(&host, 0x01000000, 65536, 1);
    REQUIRE(occupied);
    struct w32_module *module;
    REQUIRE(!w32_ldr_load(&loader, image, 0, &module));
    REQUIRE(loader.error.code == 193 && !w32_strcmp(loader.error.reason, "rva-bounds"));
    host.services.unmap(&host, occupied, 65536);
    w32_ldr_shutdown(&loader);
    REQUIRE(!host.allocations && !host.mappings);
    host_print("PASS relocated-invalid-import-refused\n");
    return 0;
}
/* Ldr resource exports, RtlImage helpers and the process-start messages. */
struct resource_info {
    uintptr_t Type, Name, Language;
};
static int resource_bytes(void *base, uintptr_t type, uintptr_t name, ULONG lang,
                          const char *want) {
    struct resource_info info = {type, name, lang};
    void *entry, *data;
    ULONG n;
    if (LdrFindResource_U(base, (const struct w32_resource_info *)&info, 3, &entry) ||
        LdrAccessResource(base, entry, &data, &n) || n != 6)
        return 0;
    for (ULONG i = 0; i < 3; i++)
        if (((uint8_t *)data)[i * 2] != (uint8_t)want[i])
            return 0;
    return 1;
}
static int resources_and_start(const char *directory) {
    host.services.invoke = quiet_invoke;
    w32_ldr_init(&loader, &host.services, &host.peb);
    w32_ldr_bind(&loader);
    w32_copy_string(loader.exe_directory, sizeof(loader.exe_directory), directory);
    struct w32_module *m;
    REQUIRE(load_file(directory, "compiled-resources.exe", W32_LOAD_DATAFILE, &m));
    void *base = m->pe.image;
    static WCHAR named[] = {'N', 'A', 'M', 'E', 'D', 0}, none[] = {'N', 'O', 'N', 'E', 0};
    REQUIRE(resource_bytes(base, 10, 1, 1033, "\1\2\3"));
    REQUIRE(resource_bytes(base, 10, 1, 1040, "\7\10\11"));
    /* Tagged DATAFILE handle (NT style) and language fallback to 0x409. */
    REQUIRE(resource_bytes((uint8_t *)base + 1, 10, 1, 0x810, "\1\2\3"));
    REQUIRE(resource_bytes(base, 10, (uintptr_t)named, 0, "\4\5\6"));
    /* fx-l10n: a LANG_NEUTRAL request follows the UI languages kernel32
     * publishes (Wine find_entry order); explicit languages are unchanged. */
    uint16_t ui = 0;
    REQUIRE(!NtQueryDefaultUILanguage(&ui) && ui == 0x409 && !NtQueryInstallUILanguage(&ui) && ui == 0x409);
    REQUIRE(resource_bytes(base, 10, 1, 0, "\1\2\3"));
    w32_set_ui_languages(0x410, 0x409);
    REQUIRE(!NtQueryDefaultUILanguage(&ui) && ui == 0x410);
    REQUIRE(resource_bytes(base, 10, 1, 0, "\7\10\11"));
    REQUIRE(resource_bytes(base, 10, 1, 0x400, "\7\10\11"));
    REQUIRE(resource_bytes(base, 10, 1, 0x800, "\1\2\3"));   /* SUBLANG_SYS_DEFAULT: the system language */
    REQUIRE(resource_bytes(base, 10, 1, 1033, "\1\2\3"));
    REQUIRE(resource_bytes(base, 10, (uintptr_t)named, 0, "\4\5\6"));
    w32_set_ui_languages(0x409, 0x410);
    REQUIRE(resource_bytes(base, 10, 1, 0x800, "\7\10\11"));
    REQUIRE(resource_bytes(base, 10, 1, 0, "\1\2\3"));       /* the user's English before the machine's Italian */
    w32_set_ui_languages(0, 0);
    REQUIRE(!NtQueryInstallUILanguage(&ui) && ui == 0x409);
    REQUIRE(resource_bytes(base, 10, 1, 0, "\1\2\3"));
    struct resource_info info = {10, (uintptr_t)none, 0};
    void *p;
    REQUIRE(LdrFindResource_U(base, (void *)&info, 3, &p) == (NTSTATUS)0xc000008b && !p);
    info.Type = 11;
    REQUIRE(LdrFindResource_U(base, (void *)&info, 3, &p) == (NTSTATUS)0xc000008a && !p);
    info.Type = 10;
    REQUIRE(!LdrFindResourceDirectory_U(base, (void *)&info, 1, &p));
    REQUIRE(w32_u16((uint8_t *)p + 12) == 1 && w32_u16((uint8_t *)p + 14) == 1);
    uint8_t *nt = RtlImageNtHeader(base);
    REQUIRE(nt && w32_u32(nt) == 0x4550);
    ULONG size;
    uint8_t *mapped = RtlImageDirectoryEntryToData(base, 1, 2, &size);
    REQUIRE(mapped && size && mapped == (uint8_t *)base + m->pe.dirs[2].rva);
    /* The same directory through the raw file, mapped as data. */
    char path[W32_PATH_MAX];
    ULONG n = w32_strlen(directory);
    w32_copy(path, directory, n);
    path[n++] = '/';
    w32_copy_string(path + n, sizeof(path) - n, "compiled-resources.exe");
    struct w32_file f;
    REQUIRE(host.services.open(&host, path, &f));
    uint8_t *raw = RtlImageDirectoryEntryToData((void *)f.bytes, 0, 2, &size);
    REQUIRE(raw && raw != mapped && raw > f.bytes && raw < f.bytes + f.size);
    for (ULONG i = 0; i < 16; i++)
        REQUIRE(raw[i] == mapped[i]);
    host.services.close(&host, &f);
    REQUIRE(w32_ldr_free(&loader, m));
    char message[2 * W32_PATH_MAX];
    w32_copy_string(path + n, sizeof(path) - n, "missing-dll.exe");
    REQUIRE(w32_ldr_start_process(&loader, path, &m) == STATUS_DLL_NOT_FOUND && !m);
    REQUIRE(w32_ldr_start_message(&loader, path, message, sizeof(message)));
    static const char dll[] = "The dynamic link library absent.dll could not be found in the "
                              "specified path ";
    for (ULONG i = 0; dll[i]; i++)
        REQUIRE(message[i] == dll[i]);
    REQUIRE(!w32_strcmp(message + sizeof(dll) - 1 + n - 1, ";.;C:\\WINDOWS\\SYSTEM;C:\\WINDOWS."));
    w32_copy_string(path + n, sizeof(path) - n, "missing-export.exe");
    REQUIRE(w32_ldr_start_process(&loader, path, &m) == STATUS_ENTRYPOINT_NOT_FOUND);
    REQUIRE(w32_ldr_start_message(&loader, path, message, sizeof(message)));
    REQUIRE(!w32_strcmp(message, "The missing-export.exe file is linked to missing export "
                                 "provider.dll:MissingValue."));
    w32_copy_string(path + n, sizeof(path) - n, "provider.dll");
    REQUIRE(w32_ldr_start_process(&loader, path, &m) == (NTSTATUS)0xc000007b);
    REQUIRE(!w32_strcmp(loader.error.reason, "expected-executable"));
    REQUIRE(!w32_ldr_start_message(&loader, path, message, sizeof(message)));
    w32_ldr_shutdown(&loader);
    /* fx-q3cpu: Wine 10.0 never destroys the main process heap; its regions
     * go back at process exit (the stub transport's teardown). */
    REQUIRE(host.peb.ProcessHeap && RtlDestroyHeap(host.peb.ProcessHeap) == host.peb.ProcessHeap);
    host.peb.ProcessHeap = 0;
    w32_stub_vm_teardown();
    REQUIRE(!host.allocations && !host.mappings);
    host_print("PASS resources-start\n");
    return 0;
}
#ifndef W32_HOST_MODEL
/* The CiukiOS backend is fail-closed until f5-03a: named refusals, no crash. */
static int ciuki_stub(const char *directory) {
    const struct w32_services *saved = w32_get_services();
    w32_ldr_init(&loader, &w32_ciuki_services_stub, 0);
    REQUIRE(!RtlCreateHeap(HEAP_GROWABLE, 0, 0, 0, 0, 0));
    struct w32_module *m;
    REQUIRE(!load_file(directory, "console.exe", 0, &m));
    REQUIRE(loader.error.code == 126 && !w32_strcmp(loader.error.reason, "missing-dll"));
    REQUIRE(!RtlEnterCriticalSection(&loader.lock) && !RtlLeaveCriticalSection(&loader.lock));
    w32_ldr_shutdown(&loader);
    w32_set_services(saved);
    host_print("PASS ciuki-stub-fail-closed\n");
    return 0;
}
/* fx-inst-engines: the builtin ADVPACK's DoInfInstall follows the Windows 9x
 * BOOL convention (TRUE on success) although the Wine PE returns an HRESULT;
 * a copy that is not the builtin keeps its own result. Needs real i386
 * execution: the fixture's export is a stdcall function returning EXPECTED. */
static int win9x_convention(const char *directory, const char *mode, const char *expected) {
    host.services.invoke = quiet_invoke;
    w32_ldr_init(&loader, &host.services, &host.peb);
    w32_ldr_bind(&loader);
    char path[W32_PATH_MAX];
    ULONG n = w32_strlen(directory);
    w32_copy(path, directory, n);
    path[n++] = '/';
    w32_copy_string(path + n, sizeof(path) - n, "advpack.dll");
    static const char hash[] = "0000000000000000000000000000000000000000000000000000000000000000";
    struct w32_builtin builtin = {"advpack.dll", path, hash, 0x70010000, 0x4000, {4, 10, 0, 0}};
    int as_builtin = !w32_strcmp(mode, "builtin");
    if (as_builtin) {
        loader.builtins = &builtin;
        loader.builtin_count = 1;
    }
    struct w32_module *m;
    REQUIRE(w32_ldr_load(&loader, path, 0, &m));
    REQUIRE(m->builtin == as_builtin);
    LONG (W32API *call)(void *) = (LONG (W32API *)(void *))w32_ldr_proc(&loader, m, "DoInfInstall", 0, 0xffffffffu);
    REQUIRE(call);
    LONG result = call(0);
    LONG want = 0;
    for (const char *c = expected; *c; c++)
        want = want * 10 + (*c - '0');
    host_print("RESULT ");
    host_number((ULONG)result);
    host_print("\n");
    REQUIRE(result == want);
    REQUIRE(w32_ldr_free(&loader, m));
    w32_ldr_shutdown(&loader);
    host_print("PASS win9x-convention\n");
    return 0;
}
#endif
int host_main(int argc, char **argv) {
    if (argc < 2)
        return 2;
    if (!w32_strcmp(argv[1], "heap"))
        return heaps();
    if (!w32_strcmp(argv[1], "critical"))
        return critical();
    if (!w32_strcmp(argv[1], "strings"))
        return strings();
    if (!w32_strcmp(argv[1], "seh"))
        return seh();
    if (!w32_strcmp(argv[1], "loader") && argc >= 3)
        return loaders(argv[2]);
    if (!w32_strcmp(argv[1], "process-exit") && argc >= 3)
        return process_exit(argv[2]);
    if (!w32_strcmp(argv[1], "relocations") && argc >= 3)
        return relocations(argv[2]);
    if (!w32_strcmp(argv[1], "graphs") && argc >= 3)
        return graphs(argv[2]);
    if (!w32_strcmp(argv[1], "invalid-reloc") && argc >= 3)
        return invalid_relocation(argv[2]);
    if (!w32_strcmp(argv[1], "resources") && argc >= 3)
        return resources_and_start(argv[2]);
    if (!w32_strcmp(argv[1], "search") && argc >= 4)
        return search_order(argv[2], argv[3]);
    if (!w32_strcmp(argv[1], "d3d-process") && argc >= 3)
        return d3d_process(argv[2]);
    if (!w32_strcmp(argv[1], "altered-search") && argc >= 3)
        return altered_search(argv[2]);
    if (!w32_strcmp(argv[1], "builtin-rollback") && argc >= 3)
        return builtin_rollback(argv[2]);
    if (!w32_strcmp(argv[1], "reserved-base") && argc >= 3)
        return reserved_base(argv[2]);
#ifndef W32_HOST_MODEL
    if (!w32_strcmp(argv[1], "ciuki-stub") && argc >= 3)
        return ciuki_stub(argv[2]);
    if (!w32_strcmp(argv[1], "win9x-convention") && argc >= 5)
        return win9x_convention(argv[2], argv[3], argv[4]);
#endif
#ifdef W32_HOST_MODEL
    if (!w32_strcmp(argv[1], "stubs"))
        return stubs_once();
    if (!w32_strcmp(argv[1], "heap-exceptions"))
        return heap_exceptions();
#endif
    return 2;
}
