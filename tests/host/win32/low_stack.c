/* fx-hostred: run one H0 fixture on a stack below 4 GiB.
 *
 * kernel32's wait() keeps its handle array on the caller's stack and hands
 * the kernel its 32-bit address (sdk/win32/kernel32/core.c, fx-hlperf2): on
 * the i686 target that stack is user memory the kernel copies from
 * (src/kernel/proc/win32/wait.c, copy_from_user). This x86-64 harness's own
 * stack lies above 4 GiB, so K32_PTR truncates the address and the model
 * kernel answers ERROR_NOACCESS (998). The fixture runs here instead on a
 * MAP_32BIT stack (as tests/host/win32/hlperf2_wait_test.c does), on the same
 * thread so the TEB and every other thread-local stay the harness's; the
 * bridge (kernel_loader_bridge.c w32_kernel_model_call) stages a wait's
 * handle array from that stack into the model's transport page, as the
 * kernel's copy from the user stack does on the target.
 *
 * The model kernel itself cannot run there: the host copy_user
 * (tests/host/proc/proc_test.c) takes an address at or below 4 GiB for a
 * user address, so a kernel local on the low stack would read as user
 * memory. Each model call therefore runs on a stack above 4 GiB
 * (w32_model_low_stack_call), as a trap moves to the kernel stack on the
 * target, and returns to the fixture's stack.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <ucontext.h>
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define LOW_STACK_ASAN 1
#endif
#endif
#ifdef LOW_STACK_ASAN
#include <sanitizer/common_interface_defs.h>
#endif
extern void w32_kernel_model_low_stack(uint32_t base, uint32_t bytes);
static ucontext_t caller, fixture, trap, kernel;
static int (*body)(void);
static int result;
static const void *caller_bottom;
static size_t caller_size;
static uintptr_t low_base, low_end;
static void *kernel_stack;
static const size_t kernel_bytes = 8u * 1024 * 1024;
static int32_t (*kernel_fn)(void *, uint32_t);
static void *kernel_record;
static uint32_t kernel_size;
static int32_t kernel_result;
static const void *trap_bottom;
static size_t trap_size;
static void fail(const char *what) {
    fprintf(stderr, "FAIL low stack: %s\n", what);
    exit(1);
}
static void kernel_enter(void) {
#ifdef LOW_STACK_ASAN
    __sanitizer_finish_switch_fiber(0, &trap_bottom, &trap_size);
#endif
    kernel_result = kernel_fn(kernel_record, kernel_size);
#ifdef LOW_STACK_ASAN
    __sanitizer_start_switch_fiber(0, trap_bottom, trap_size);
#endif
}
/* One model call from the fixture's low stack, run on the stack above
 * 4 GiB; a call already there (a nested one) runs in place. */
int32_t w32_model_low_stack_call(int32_t (*fn)(void *, uint32_t), void *record, uint32_t size) {
    uintptr_t frame = (uintptr_t)__builtin_frame_address(0);
    if (!low_end || frame < low_base || frame >= low_end)
        return fn(record, size);
    if (!kernel_stack) {
        kernel_stack = mmap(0, kernel_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (kernel_stack == MAP_FAILED || (uintptr_t)kernel_stack <= UINT32_MAX)
            fail("no kernel stack above 4 GiB");
    }
    kernel_fn = fn;
    kernel_record = record;
    kernel_size = size;
    if (getcontext(&kernel))
        fail("getcontext");
    kernel.uc_stack.ss_sp = kernel_stack;
    kernel.uc_stack.ss_size = kernel_bytes;
    kernel.uc_link = &trap;
    makecontext(&kernel, kernel_enter, 0);
#ifdef LOW_STACK_ASAN
    void *fake = 0;
    __sanitizer_start_switch_fiber(&fake, kernel_stack, kernel_bytes);
#endif
    if (swapcontext(&trap, &kernel))
        fail("swapcontext");
#ifdef LOW_STACK_ASAN
    __sanitizer_finish_switch_fiber(fake, 0, 0);
#endif
    return kernel_result;
}
static void enter(void) {
#ifdef LOW_STACK_ASAN
    __sanitizer_finish_switch_fiber(0, &caller_bottom, &caller_size);
#endif
    result = body();
#ifdef LOW_STACK_ASAN
    __sanitizer_start_switch_fiber(0, caller_bottom, caller_size);
#endif
}
int w32_model_run_low_stack(int (*fn)(void)) {
    const size_t bytes = 1024 * 1024;
    void *stack = mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (stack == MAP_FAILED || (uintptr_t)stack + bytes > UINT32_MAX)
        fail("no MAP_32BIT stack");
    body = fn;
    if (getcontext(&fixture))
        fail("getcontext");
    fixture.uc_stack.ss_sp = stack;
    fixture.uc_stack.ss_size = bytes;
    fixture.uc_link = &caller;
    makecontext(&fixture, enter, 0);
    low_base = (uintptr_t)stack;
    low_end = low_base + bytes;
    w32_kernel_model_low_stack((uint32_t)(uintptr_t)stack, (uint32_t)bytes);
#ifdef LOW_STACK_ASAN
    void *fake = 0;
    __sanitizer_start_switch_fiber(&fake, stack, bytes);
#endif
    if (swapcontext(&caller, &fixture))
        fail("swapcontext");
#ifdef LOW_STACK_ASAN
    __sanitizer_finish_switch_fiber(fake, 0, 0);
#endif
    w32_kernel_model_low_stack(0, 0);
    low_base = low_end = 0;
    munmap(stack, bytes);
    return result;
}
