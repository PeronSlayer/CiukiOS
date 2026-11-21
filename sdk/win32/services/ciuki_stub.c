/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 *
 * CiukiOS backend of the private w32_services boundary, fail-closed until
 * the f5-03a CIUKI_SYS_W32 record header is frozen and reviewed. No syscall
 * numbers or record layouts are guessed here: every resource request fails,
 * so the loader refuses images with a named reason instead of calling through
 * a NULL pointer, and the noreturn paths stop the thread with ud2.
 * Binding plan (f5-03/f5-05 part B): alloc/free/map/protect/unmap -> the
 * virtual-memory and image-section records; open/close -> image section
 * views of VFS files; thread_id -> TEB ClientId; wait_word/wake_word -> the
 * kernel wait primitive on a user address; diagnostic -> [win32] records;
 * continue_context -> validated "continue with context"; terminate -> exit. */
#include <w32/ntdll.h>
#include <ciuki/abi.h>
static void *no_alloc(void *o, uint32_t n) {
    (void)o;
    (void)n;
    return 0;
}
static void no_free(void *o, void *p, uint32_t n) {
    (void)o;
    (void)p;
    (void)n;
}
static void *no_map(void *o, uint32_t at, uint32_t n, int exact) {
    (void)o;
    (void)at;
    (void)n;
    (void)exact;
    return 0;
}
static int no_protect(void *o, void *p, uint32_t n, uint32_t prot) {
    (void)o;
    (void)p;
    (void)n;
    (void)prot;
    return 0;
}
static int no_open(void *o, const char *name, struct w32_file *f) {
    (void)o;
    (void)name;
    (void)f;
    return 0;
}
static uint32_t teb_thread(void *o) {
    (void)o;
    struct w32_teb *t = NtCurrentTeb();
    return (uint32_t)(uintptr_t)t->ClientId.UniqueThread;
}
static void no_wait(void *o, volatile uint32_t *p, uint32_t v) {
    (void)o;
    (void)p;
    (void)v;
}
static void no_wake(void *o, volatile uint32_t *p) {
    (void)o;
    (void)p;
}
static void no_diagnostic(void *o, const char *a, const char *b, const char *c) {
    (void)o;
    (void)a;
    (void)b;
    (void)c;
}
static W32_NORETURN void stop(void) {
    for (;;)
        __builtin_trap();
}
static void no_continue(void *o, struct w32_context *c) {
    (void)o;
    (void)c;
    stop();
}
static void no_terminate(void *o, uint32_t code) {
    (void)o;
    (void)code;
    stop();
}
/* fx-q3cpu round 2: the ntdll heap (Wine 10.0 heap.c) reserves, commits,
 * decommits and releases through NtAllocateVirtualMemory/NtFreeVirtualMemory
 * (W32_VM_ALLOC/W32_VM_FREE). The host harnesses that link this stub get
 * those records over their own services table: a reservation is one zeroed
 * region of the harness on the 64 KiB granularity (its runtime allocator for
 * MEM_TOP_DOWN, else a page mapping below 0x70000000, so the record's 32-bit
 * address holds it on 64-bit hosts too),
 * commit and decommit inside it succeed without a page operation, release
 * returns it. w32_stub_vm_teardown releases what is left, as the kernel does
 * at process exit. */
#define STUB_VM_REGIONS 1024u
static struct { uint32_t base, bytes, mapped; } stub_regions[STUB_VM_REGIONS];
static volatile uint32_t stub_vm_lock;
static void stub_vm_enter(void) { while (__atomic_exchange_n(&stub_vm_lock, 1, __ATOMIC_ACQUIRE)) {} }
static void stub_vm_leave(void) { __atomic_store_n(&stub_vm_lock, 0, __ATOMIC_RELEASE); }
static int32_t stub_vm(struct ciuki_w32_vm *a) {
    const struct w32_services *s = w32_get_services();
    if (!s || !s->map || !s->unmap)
        return -38;
    if (a->header.operation == W32_VM_ALLOC) {
        if (!a->bytes || (a->flags & ~(W32_MEM_RESERVE | W32_MEM_COMMIT | W32_MEM_TOP_DOWN)))
            return -22;
        if (a->address && !(a->flags & W32_MEM_RESERVE)) { /* commit into a reservation */
            uint32_t end = (a->address + a->bytes + 4095u) & ~4095u;
            a->address &= ~4095u;
            a->bytes = end - a->address;
            return 0;
        }
        if (a->address)
            return -22;
        uint32_t bytes = (a->bytes + 65535u) & ~65535u;
        stub_vm_enter();
        unsigned slot = 0;
        while (slot < STUB_VM_REGIONS && stub_regions[slot].bytes)
            slot++;
        /* MEM_TOP_DOWN (the heap's regions): the harness's runtime allocator,
         * away from the image region, as the kernel's top-down placement;
         * a page mapping when that allocator returns no 32-bit address. */
        void *p = 0;
        uint32_t mapped = 1;
        if (slot < STUB_VM_REGIONS && (a->flags & W32_MEM_TOP_DOWN) && s->alloc && s->free) {
            p = s->alloc(s->opaque, bytes);
            if (p && (uint64_t)(uintptr_t)p + bytes > 0xffffffffull) {
                s->free(s->opaque, p, bytes); /* not representable: map instead */
                p = 0;
            } else if (p) {
                w32_fill(p, 0, bytes);
                mapped = 0;
            } else
                slot = STUB_VM_REGIONS; /* the harness refused: the reservation fails */
        }
        if (!p && slot < STUB_VM_REGIONS)
            p = s->map(s->opaque, 0, bytes, 0);
        if (p) {
            stub_regions[slot].base = (uint32_t)(uintptr_t)p;
            stub_regions[slot].bytes = bytes;
            stub_regions[slot].mapped = mapped;
        }
        stub_vm_leave();
        if (!p)
            return -12;
        a->address = (uint32_t)(uintptr_t)p;
        a->bytes = bytes;
        return 0;
    }
    if (a->flags == W32_MEM_DECOMMIT)
        return a->bytes ? 0 : -22;
    if (a->flags != W32_MEM_RELEASE || a->bytes)
        return -22;
    stub_vm_enter();
    unsigned slot = 0;
    while (slot < STUB_VM_REGIONS && (!stub_regions[slot].bytes || stub_regions[slot].base != a->address))
        slot++;
    uint32_t bytes = slot < STUB_VM_REGIONS ? stub_regions[slot].bytes : 0;
    uint32_t mapped = bytes ? stub_regions[slot].mapped : 0;
    if (bytes)
        stub_regions[slot].bytes = 0;
    stub_vm_leave();
    if (!bytes)
        return -22;
    if (mapped)
        s->unmap(s->opaque, (void *)(uintptr_t)a->address, bytes);
    else
        s->free(s->opaque, (void *)(uintptr_t)a->address, bytes);
    return 0;
}
/* Live reservations (host harness accounting): all, and the page-mapped ones. */
unsigned w32_stub_vm_regions(void) {
    unsigned n = 0;
    for (unsigned i = 0; i < STUB_VM_REGIONS; i++)
        n += !!stub_regions[i].bytes;
    return n;
}
unsigned w32_stub_vm_mapped(void) {
    unsigned n = 0;
    for (unsigned i = 0; i < STUB_VM_REGIONS; i++)
        n += stub_regions[i].bytes && stub_regions[i].mapped;
    return n;
}
void w32_stub_vm_teardown(void) {
    const struct w32_services *s = w32_get_services();
    for (unsigned i = 0; i < STUB_VM_REGIONS; i++)
        if (stub_regions[i].bytes) {
            if (stub_regions[i].mapped)
                s->unmap(s->opaque, (void *)(uintptr_t)stub_regions[i].base, stub_regions[i].bytes);
            else
                s->free(s->opaque, (void *)(uintptr_t)stub_regions[i].base, stub_regions[i].bytes);
            stub_regions[i].bytes = 0;
        }
}
/* f5-06 exports the kernel transport from ntdll; the Linux adapter has no
 * CIUKI_SYS_W32 and answers every other record with ENOSYS (negative status). */
int32_t w32_ciuki_call(void *record, uint32_t size) {
    struct ciuki_w32_vm *a = record;
    if (record && size == sizeof(*a) && a->header.size == sizeof(*a) &&
        (a->header.operation == W32_VM_ALLOC || a->header.operation == W32_VM_FREE))
        return stub_vm(a);
    return -38;
}
static int stub_process_exit(void *o) {
    (void)o;
    return w32_process_exit_current();
}
const struct w32_services w32_ciuki_services_stub = {
    .opaque = 0,
    .alloc = no_alloc,
    .free = no_free,
    .map = no_map,
    .protect = no_protect,
    .unmap = no_free,
    .open = no_open,
    .close = 0, /* never reached: open always fails */
    .thread_id = teb_thread,
    .wait_word = no_wait,
    .wake_word = no_wake,
    .diagnostic = no_diagnostic,
    .continue_context = no_continue,
    .terminate = no_terminate,
    .invoke = 0, /* real i386 stdcall entry points */
    .process_exit = stub_process_exit,
};
