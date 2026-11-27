/* fx-q3cpu round 3 (lead decision 2026-11-21 18:30 item 4): the core's
 * __TRY/__EXCEPT_PAGE_FAULT (w32/seh_try.h, ntdll/seh_try.c) over the real
 * core dispatcher (ntdll/exception.c), and the LFH SList pop that uses it
 * (wine_heap_glue.h, Wine 10.0 sync.c 1131-1147). i386 only (-m32): a
 * SIGSEGV handler stands in for the kernel's delivery, which puts the record
 * and context on the user stack and enters KiUserExceptionDispatcher.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* sys/mman.h is not included: its PROT_* names clash with ciuki/abi.h. */
void *mmap(void *, size_t, int, int, int, long);
int mprotect(void *, size_t, int);
#define HOST_PROT_NONE 0
#define HOST_PROT_RW 3
#define HOST_MAP_PRIVATE_ANONYMOUS 0x22
#include <ucontext.h>
#include "wine_heap_glue.h"
/* The glue declares heap.c's critical-section debug hook; unused here. */
static void *wine_heap_debug_block(void) { return 0; }
_Thread_local struct w32_teb *w32_model_teb;
#define END_CHAIN ((struct w32_seh *)~(uintptr_t)0)
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
/* exception.c's other neighbours: never reached by these cases. */
int32_t w32_ciuki_call(void *a, uint32_t b) { (void)a; (void)b; return -1; }
const struct w32_services *w32_get_services(void) { return 0; }
int w32_ldr_resource_write(uintptr_t a) { (void)a; return 0; }
void w32_report_exception(struct w32_exception *r, struct w32_context *c) {
    (void)c; printf("FAIL unhandled exception %08lx\n", (unsigned long)r->ExceptionCode); exit(1);
}
W32_NORETURN void w32_terminate(uint32_t code) { printf("FAIL terminate %08x\n", code); exit(1); }
void W32API RtlRaiseException(struct w32_exception *r) {
    printf("FAIL raise %08lx\n", (unsigned long)r->ExceptionCode); exit(1);
}

/* The kernel's delivery: an access violation (read of `address`). */
static SLIST_HEADER *race_list;
static SLIST_HEADER race_after;
static unsigned faults;
static void segv(int sig, siginfo_t *info, void *uc_) {
    (void)sig;
    ucontext_t *uc = uc_;
    faults++;
    /* The race: another thread popped the entry and released its page
     * before this thread's read of entry->Next faulted. */
    if (race_list) { race_list->Alignment = race_after.Alignment; race_list = 0; }
    static struct w32_exception r;
    static struct w32_context c;
    memset(&r, 0, sizeof(r)); memset(&c, 0, sizeof(c));
    r.ExceptionCode = 0xc0000005u;
    r.ExceptionAddress = (void *)(uintptr_t)uc->uc_mcontext.gregs[REG_EIP];
    r.NumberParameters = 2;
    r.ExceptionInformation[0] = 0;
    r.ExceptionInformation[1] = (ULONG)(uintptr_t)info->si_addr;
    c.Eip = uc->uc_mcontext.gregs[REG_EIP]; c.Esp = uc->uc_mcontext.gregs[REG_ESP];
    c.Ebp = uc->uc_mcontext.gregs[REG_EBP];
    KiUserExceptionDispatcher(&r, &c);
}
/* A frame above the __TRY frame: passes the dispatch on, records its unwind. */
struct probe_counts { unsigned dispatched, unwound; };
struct probe_frame { struct w32_seh frame; struct probe_counts *counts; };
static LONG probe(struct w32_exception *r, struct w32_seh *f, struct w32_context *c, struct w32_seh **d) {
    (void)c; (void)d;
    struct probe_frame *p = (struct probe_frame *)f;
    if (r->ExceptionFlags & (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND)) p->counts->unwound++;
    else p->counts->dispatched++;
    return ExceptionContinueSearch;
}
static volatile int *volatile no_page;
static __attribute__((noinline)) int read_fault(volatile int *p) { return *p; }
/* A deeper function with its own frame, below the __TRY frame on the stack
 * as SEH requires; the jump abandons it, its frame gets the unwind call. */
static __attribute__((noinline)) int read_with_frame(volatile int *p, struct probe_counts *counts) {
    struct probe_frame above = {{0, probe}, counts};
    w32_push_frame(&above.frame);
    int value = read_fault(p);
    w32_pop_frame(&above.frame);
    return value;
}
static __attribute__((noinline)) int guarded_read(volatile int *p, struct probe_counts *above, int *caught) {
    int value = -1;
    *caught = 0;
    __TRY
    {
        value = above ? read_with_frame(p, above) : read_fault(p);
    }
    __EXCEPT_PAGE_FAULT
    {
        *caught = 1;
    }
    __ENDTRY
    return value;
}
int main(void) {
    setbuf(stdout, NULL);
    struct w32_teb *teb = calloc(1, sizeof(*teb));
    CHECK(teb);
    teb->Tib.ExceptionList = END_CHAIN;
    teb->Tib.StackLimit = 0; teb->Tib.StackBase = (void *)~(uintptr_t)0xfff;
    w32_model_teb = teb;
    struct sigaction sa = {0};
    sa.sa_sigaction = segv; sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    CHECK(!sigaction(SIGSEGV, &sa, 0));
    char *page = mmap(0, 8192, HOST_PROT_RW, HOST_MAP_PRIVATE_ANONYMOUS, -1, 0);
    CHECK(page != (char *)-1);
    CHECK(!mprotect(page + 4096, 4096, HOST_PROT_NONE));
    no_page = (volatile int *)(page + 4096);
    /* 1. No fault: the body runs, the frame is pushed and popped. */
    int caught = 0;
    *(volatile int *)page = 42;
    CHECK(guarded_read((volatile int *)page, 0, &caught) == 42 && !caught && teb->Tib.ExceptionList == END_CHAIN);
    /* 2. An access violation: the __EXCEPT block runs in the __TRY's frame,
     * the frame above was dispatched and then unwound, the chain is back. */
    struct probe_counts above = {0, 0};
    CHECK(guarded_read(no_page, &above, &caught) == -1 && caught && faults == 1);
    CHECK(above.dispatched == 1 && above.unwound == 1 && teb->Tib.ExceptionList == END_CHAIN);
    /* Repeated (the signal stays deliverable after the jump). */
    for (unsigned i = 0; i < 100; i++) CHECK(guarded_read(no_page, 0, &caught) == -1 && caught);
    CHECK(faults == 101 && teb->Tib.ExceptionList == END_CHAIN);
    /* 3. Anything else is not caught, nor an unwind or nested call. */
    struct w32_exception r = {.ExceptionCode = 0xc0000094u};
    struct w32_try_frame f = {{0, w32_exception_handler_page_fault}, {0}};
    struct w32_seh *d = 0;
    CHECK(w32_exception_handler_page_fault(&r, &f.frame, 0, &d) == ExceptionContinueSearch);
    r.ExceptionCode = 0xc0000005u; r.ExceptionFlags = EXCEPTION_UNWINDING;
    CHECK(w32_exception_handler_page_fault(&r, &f.frame, 0, &d) == ExceptionContinueSearch);
    r.ExceptionFlags = EXCEPTION_NESTED_CALL;
    CHECK(w32_exception_handler_page_fault(&r, &f.frame, 0, &d) == ExceptionContinueSearch);
    /* 4. The LFH SList race (Wine sync.c): this thread read the head E, then
     * another thread popped E and released its page; the read of E->Next
     * faults, the compare-exchange fails on the changed header and the pop
     * takes the new head E2. */
    SLIST_HEADER list;
    SLIST_ENTRY *e = (SLIST_ENTRY *)(page + 4096), *e2 = (SLIST_ENTRY *)(page + 64);
    e2->Next = 0;
    list.Next.Next = e; list.Depth = 2; list.Sequence = 7;
    race_after.Next.Next = e2; race_after.Depth = 1; race_after.Sequence = 8;
    race_list = &list;
    unsigned before = faults;
    SLIST_ENTRY *popped = wine_heap_slist_pop(&list);
    CHECK(popped == e2 && faults == before + 1 && !list.Next.Next && list.Depth == 0 && list.Sequence == 9);
    CHECK(teb->Tib.ExceptionList == END_CHAIN);
    /* Without a race, push and pop as before. */
    CHECK(!mprotect(page + 4096, 4096, HOST_PROT_RW));
    wine_heap_slist_init(&list);
    wine_heap_slist_push(&list, e); wine_heap_slist_push(&list, e2);
    CHECK(wine_heap_slist_depth(&list) == 2 && wine_heap_slist_pop(&list) == e2 && wine_heap_slist_pop(&list) == e);
    CHECK(!wine_heap_slist_pop(&list) && faults == before + 1);
    puts("PASS fx-q3cpu __TRY/__EXCEPT_PAGE_FAULT over the core SEH: no-fault path, access violation caught with the frame above unwound (101 faults), other codes/unwind/nested passed on, LFH SList pop tolerates the freed-entry race");
    return 0;
}
